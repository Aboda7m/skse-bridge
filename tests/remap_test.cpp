// Built-in remap tests (src/remaps.cpp). Native build, see run.sh.
//
//   remap_test                         direction and version gating of every built-in pair
//   remap_test --dump <plugin> <game>  the pairs for that combination, one "old new" per line (real_remaps.py)
//   remap_test --dump-matched <p> <g>  the same for the matched pairs (src/remaps_matched.inc)
#include "../src/remaps.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace bridge;
using Pairs = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

namespace
{
	int failures = 0, checks = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		failures += !ok;
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
	}

	Pairs pairs(std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t x, std::uint16_t y, std::uint16_t z)
	{
		const RuntimeParts p{ a, b, c, 0 }, g{ x, y, z, 0 };
		return known_remap_pairs(p, g);
	}

	bool has(const Pairs& v, std::uint64_t o, std::uint64_t n) { return std::find(v.begin(), v.end(), std::make_pair(o, n)) != v.end(); }
	bool from(const Pairs& v, std::uint64_t o)
	{
		return std::any_of(v.begin(), v.end(), [&](const auto& p) { return p.first == o; });
	}

	bool parse(const char* s, RuntimeParts& out)
	{
		unsigned a = 0, b = 0, c = 0, d = 0;
		if (std::sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) < 3) {
			return false;
		}
		out[0] = static_cast<std::uint16_t>(a);
		out[1] = static_cast<std::uint16_t>(b);
		out[2] = static_cast<std::uint16_t>(c);
		out[3] = static_cast<std::uint16_t>(d);
		return true;
	}
}

int main(int argc, char** argv)
{
	if (argc == 4 && (std::strcmp(argv[1], "--dump") == 0 || std::strcmp(argv[1], "--dump-matched") == 0)) {
		RuntimeParts p{}, g{};
		if (!parse(argv[2], p) || !parse(argv[3], g)) {
			std::fprintf(stderr, "usage: --dump <plugin version> <game version>\n");
			return 2;
		}
		for (const auto& [o, n] : (std::strcmp(argv[1], "--dump") == 0 ? known_remap_pairs(p, g) : matched_remap_pairs(p, g))) {
			std::printf("%llu %llu\n", static_cast<unsigned long long>(o), static_cast<unsigned long long>(n));
		}
		return 0;
	}

	// ItemPropertyManipulator: 19275 (1.6.1170) -> 523540 (1.7.x)
	const Pairs fwd = pairs(1, 6, 1170, 1, 7, 104);
	expect(has(fwd, 19275, 523540), "1.6.1170 plugin on 1.7.104: 19275 -> 523540");
	expect(has(pairs(1, 6, 1170, 1, 7, 99), 19275, 523540), "1.6.1170 plugin on 1.7.99: 19275 -> 523540");
	expect(has(pairs(1, 6, 640, 1, 7, 104), 19275, 523540), "1.6.640 plugin on 1.7.104: 19275 -> 523540");
	expect(has(pairs(1, 7, 104, 1, 6, 1170), 523540, 19275), "1.7.104 plugin on 1.6.1170: reversed, 523540 -> 19275");
	expect(!from(pairs(1, 7, 104, 1, 6, 1170), 19275), "reverse direction never maps 19275");
	expect(pairs(1, 6, 1170, 1, 6, 1179).empty(), "1.6.1170 plugin on 1.6.1179: no pairs (same side of every boundary)");
	expect(pairs(1, 7, 99, 1, 7, 104).empty(), "1.7.99 plugin on 1.7.104: no pairs");
	expect(pairs(1, 7, 104, 1, 7, 104).empty(), "plugin built for the running game: no pairs");
	expect(pairs(1, 5, 97, 1, 7, 104).empty() && pairs(1, 7, 104, 1, 5, 97).empty(), "1.5.97 on either side: no pairs (other ID numbering)");

	// Unrelated IDs: the neighbours of 19275 stay as they are, and no ID is remapped twice.
	expect(!from(fwd, 19274) && !from(fwd, 19276), "neighbours 19274 / 19276 are not remapped");
	std::vector<std::uint64_t> olds;
	for (const auto& p : fwd) {
		olds.push_back(p.first);
	}
	std::sort(olds.begin(), olds.end());
	expect(std::adjacent_find(olds.begin(), olds.end()) == olds.end(), "each old ID has one replacement");
	expect(fwd.size() == 6, "1.6.1170 -> 1.7.104: exactly the 6 pairs of the 1.7.99 update (got " + std::to_string(fwd.size()) + ")");
	expect(!from(fwd, 21890), "1.6.1130 pairs not applied to a 1.6.1170 plugin");
	expect(from(pairs(1, 6, 640, 1, 7, 104), 21890), "1.6.640 plugin on 1.7.104: 1.6.1130 pairs applied too");

	// Matched pairs (tools/idmatch, src/remaps_matched.inc)
	const Pairs table = matched_remap_table();
	expect(table.size() >= 500, "matched table has " + std::to_string(table.size()) + " pairs");
	{
		std::vector<std::uint64_t> o, n;
		for (const auto& [a, b] : table) {
			o.push_back(a);
			n.push_back(b);
		}
		std::sort(o.begin(), o.end());
		std::sort(n.begin(), n.end());
		expect(std::adjacent_find(o.begin(), o.end()) == o.end(), "matched: each old ID once");
		expect(std::adjacent_find(n.begin(), n.end()) == n.end(), "matched: each new ID once (the reverse direction is unambiguous)");
		expect(std::all_of(table.begin(), table.end(), [](const auto& p) { return p.first < 522615 && p.second >= 522615; }),
			"matched: old IDs are 1.6.x numbers, new IDs from the 1.7.99 range (>= 522615)");
	}
	// Where the matcher covers a verified pair it must agree with it.
	unsigned agree = 0;
	for (const auto& [vo, vn] : fwd) {
		for (const auto& [mo, mn] : table) {
			if (mo == vo || mn == vn) {
				expect(mo == vo && mn == vn, "matched pair " + std::to_string(mo) + " -> " + std::to_string(mn) + " agrees with verified " +
				                                 std::to_string(vo) + " -> " + std::to_string(vn));
				agree += mo == vo && mn == vn;
			}
		}
	}
	expect(agree >= 3, "matcher reproduces at least 3 verified 1.7.99 pairs (got " + std::to_string(agree) + ")");
	const Pairs mf = matched_remap_pairs(RuntimeParts{ 1, 6, 1170, 0 }, RuntimeParts{ 1, 7, 104, 0 });
	expect(!mf.empty() && mf.size() == table.size() - agree, "1.6.1170 on 1.7.104: every matched pair except those a verified pair covers");
	expect(std::none_of(mf.begin(), mf.end(), [&](const auto& p) { return from(fwd, p.first); }), "matched pairs never duplicate a verified old ID");
	expect(has(mf, 16388, 523531) && has(mf, 18513, 523533), "FreeCooking 16388 and SlaveTatsNG 18513 are matched");
	const Pairs mr = matched_remap_pairs(RuntimeParts{ 1, 7, 104, 0 }, RuntimeParts{ 1, 6, 1170, 0 });
	expect(has(mr, 523531, 16388) && mr.size() == mf.size(), "1.7.104 plugin on 1.6.1170: matched pairs reversed");
	expect(matched_remap_pairs(RuntimeParts{ 1, 7, 99, 0 }, RuntimeParts{ 1, 7, 104, 0 }).empty() &&
	           matched_remap_pairs(RuntimeParts{ 1, 6, 640, 0 }, RuntimeParts{ 1, 6, 1170, 0 }).empty() &&
	           matched_remap_pairs(RuntimeParts{ 1, 5, 97, 0 }, RuntimeParts{ 1, 7, 104, 0 }).empty(),
		"matched: nothing on the same side of 1.7.99, nothing for 1.5.97");
	expect(!matched_remap_pairs(RuntimeParts{ 1, 6, 640, 0 }, RuntimeParts{ 1, 7, 99, 0 }).empty(), "matched: 1.6.640 plugin on 1.7.99 gets them");

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
