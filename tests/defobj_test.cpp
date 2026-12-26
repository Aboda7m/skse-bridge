// The default object table in a plugin's layout (src/defobj.cpp). With "--map": prints the index map, for real_defobj.py.
#include "../src/defobj.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace bridge::defobj;

namespace
{
	int failures = 0, checks = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		failures += !ok;
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
	}

	struct Table  // the engine's object: header, N forms, N flags
	{
		explicit Table(unsigned n) : n(n), mem(bytes(n), 0) {}
		std::uint64_t form(unsigned i) const
		{
			std::uint64_t v = 0;
			std::memcpy(&v, mem.data() + kHeader + 8 * i, 8);
			return v;
		}
		void set(unsigned i, std::uint64_t v, bool on = true)
		{
			std::memcpy(mem.data() + kHeader + 8 * i, &v, 8);
			mem[kHeader + 8 * n + i] = on;
		}
		bool flag(unsigned i) const { return mem[kHeader + 8 * n + i] != 0; }

		unsigned                  n;
		std::vector<std::uint8_t> mem;
	};
}

int main(int argc, char** argv)
{
	if (argc > 1 && std::strcmp(argv[1], "--map") == 0) {
		for (unsigned i = 0; i < 366; ++i) {
			std::printf("%u %d\n", i, to17(i));
		}
		return 0;
	}
	const std::uint16_t v640[4] = { 1, 6, 640, 0 }, v1130[4] = { 1, 6, 1130, 0 }, v1170[4] = { 1, 6, 1170, 0 }, v1799[4] = { 1, 7, 99, 0 }, v17104[4] = { 1, 7, 104, 0 };
	expect(entries(v640) == 364 && entries(v1130) == 366 && entries(v1170) == 366 && entries(v1799) == 372 && entries(v17104) == 372, "entry counts per version");
	expect(bytes(366) - kHeader == 0xCDE && bytes(372) - kHeader == 0xD14, "sizes the constructors clear (0xCDE, 0xD14)");
	expect(to17(187) == 187 && to17(188) == 189 && to17(262) == 263 && to17(263) == 269 && to17(365) == 371, "map at the edges of the inserted entries");
	bool back = true;
	for (unsigned i = 0; i < 366; ++i) {
		back = back && from17(static_cast<unsigned>(to17(i))) == static_cast<int>(i);
	}
	unsigned added = 0;
	for (unsigned i = 0; i < 372; ++i) {
		added += from17(i) < 0;
	}
	expect(back && added == 6, "the reverse map undoes it, and 6 entries exist in 1.7 only");

	// 1.6.1170 plugin on 1.7. Forms are 1000 + index.
	Table game(372), copy(366);
	for (unsigned i = 0; i < 372; ++i) {
		game.set(i, 1000 + i, i % 7 != 0);
	}
	game.mem[3] = 0x55;
	Mirror m(366, 372);
	expect(m.sync(game.mem.data(), copy.mem.data()) == 0, "first sync: nothing counted as written by the plugin");
	bool same = true;
	for (unsigned i = 0; i < 366; ++i) {
		same = same && copy.form(i) == 1000u + static_cast<unsigned>(to17(i)) && copy.flag(i) == (to17(i) % 7 != 0);
	}
	expect(same && copy.mem[3] == 0x55, "all 366 forms and flags, and the form header, are where a 1.6 plugin reads them");
	expect(copy.form(201) == 1202, "entry 201 (dragon keyword) is the game's 202");
	const auto before = game.mem;
	m.sync(game.mem.data(), copy.mem.data());
	expect(game.mem == before, "a sync without changes leaves the game's table alone");

	copy.set(201, 77);
	copy.set(10, 88, false);
	expect(m.sync(game.mem.data(), copy.mem.data()) == 2 && game.form(202) == 77 && game.form(201) == 1201 && game.form(10) == 88 && !game.flag(10),
		"entries the plugin writes reach the game's table at the right place");
	expect(m.sync(game.mem.data(), copy.mem.data()) == 0, "... once");
	game.set(202, 99);
	m.sync(game.mem.data(), copy.mem.data());
	expect(copy.form(201) == 99, "a later change by the game reaches the plugin");
	unsigned untouched = 0;
	for (unsigned i : { 188u, 264u, 265u, 266u, 267u, 268u }) {
		untouched += game.form(i) == 1000 + i;
	}
	expect(untouched == 6, "the entries only 1.7 has are never written");

	// 1.7 plugin on 1.6.1170
	Table g16(366), c17(372);
	for (unsigned i = 0; i < 366; ++i) {
		g16.set(i, 5000 + i);
	}
	Mirror r(372, 366);
	r.sync(g16.mem.data(), c17.mem.data());
	expect(c17.form(202) == 5201 && c17.form(371) == 5365 && c17.form(188) == 0 && !c17.flag(188) && !c17.flag(266), "1.7 plugin on 1.6: moved back; entries 1.6 lacks are not set");

	// 1.6.640 plugin on 1.7
	Table c640(364);
	Mirror o(364, 372);
	o.sync(game.mem.data(), c640.mem.data());
	expect(c640.form(263) == 1269 && c640.flag(263) == (269 % 7 != 0) && c640.form(362) == 1368, "1.6.640 plugin: 364 entries, flags at 0xB80");
	expect(c640.form(363) == 1371 && map(371, 372, 364) == 363 && map(369, 372, 364) == -1 && map(370, 372, 364) == -1, "... its last entry (Mods Help FormList) is the game's last");

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
