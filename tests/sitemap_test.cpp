// Hook-site map: table decoding, lookups by game address, and the arithmetic of moving a 5-byte hook.
// With "--dump" prints every site as "id oldOffset newOffset" (tests/real_sites.py checks them against the executables).
#include "../src/sitemap.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace sm = bridge::sitemap;

static int g_fail = 0, g_ok = 0;
#define CHECK(c) \
	do { \
		if (c) { ++g_ok; std::printf("ok   %s\n", #c); } else { ++g_fail; std::printf("FAIL %s (line %d)\n", #c, __LINE__); } \
	} while (0)

static const sm::Function* fn(std::uint32_t id)
{
	for (const auto& f : sm::functions()) {
		if (f.id == id) {
			return &f;
		}
	}
	return nullptr;
}

int main(int argc, char** argv)
{
	const auto& fs = sm::functions();
	if (argc > 1 && std::string(argv[1]) == "--dump") {
		for (const auto& f : fs) {
			for (std::uint32_t off = 0; off < f.oldSize; ++off) {
				const sm::Hit h = sm::find(f, off);
				if (h.state != sm::State::unlisted) {
					std::printf("%u %x %x %x %x\n", f.id, off, h.newOffset, f.oldSize, f.newSize);
				}
			}
		}
		return 0;
	}

	// The table as a whole.
	CHECK(sm::old_version()[0] == 1 && sm::old_version()[1] == 6 && sm::old_version()[2] == 1170);
	CHECK(sm::new_version()[0] == 1 && sm::new_version()[1] == 7 && sm::new_version()[2] == 104);
	CHECK(!fs.empty());
	bool        sorted = true;
	std::size_t sites = 0, moved = 0;
	for (std::size_t i = 0; i < fs.size(); ++i) {
		sorted = sorted && (i == 0 || fs[i - 1].id < fs[i].id) && fs[i].count > 0 && fs[i].oldSize >= 5 && fs[i].newSize >= 5;
		sites += fs[i].count;
	}
	CHECK(sorted);
	CHECK(sites == sm::site_count());
	for (const auto& f : fs) {
		for (std::uint32_t off = 0; off < f.oldSize; ++off) {
			moved += sm::find(f, off).state == sm::State::moved;
		}
	}
	CHECK(moved == sm::moved_count());

	// ID 40445: the call a fast-travel plugin hooks at +0x282 in 1.6.1170 is at +0x268 in 1.7.104 (tests/real_40445.py).
	const sm::Function* f = fn(40445);
	CHECK(f != nullptr);
	if (f) {
		const sm::Hit h = sm::find(*f, 0x282);
		CHECK(h.state == sm::State::moved && h.newOffset == 0x268);
		CHECK(sm::find(*f, 0x4A).state == sm::State::same && sm::find(*f, 0x4A).newOffset == 0x4A);
		CHECK(sm::find(*f, 0x283).state == sm::State::unlisted);  // inside the call
		CHECK(sm::find(*f, 0x268).state == sm::State::unlisted);  // the new offset is not an old site
		CHECK(sm::find(*f, 0).state == sm::State::unlisted);
		CHECK(sm::find(*f, 0xFFFFFF).state == sm::State::unlisted);
	}
	// Hooks of plugins whose source was read: the function changed, the call did not move.
	const struct { std::uint32_t id, off; } unmoved[] = { { 40621, 0x280 }, { 15678, 0x1EA }, { 40542, 0x17C }, { 40450, 0x18C }, { 53111, 0x21F } };
	for (const auto& u : unmoved) {
		const sm::Function* g = fn(u.id);
		CHECK(g && sm::find(*g, u.off).state == sm::State::same);
	}
	CHECK(fn(1) == nullptr);

	// Lookup by address. Two table functions placed back to back, then with the first one's old tail reaching into the second.
	if (f) {
		const sm::Function* g = fn(40450);
		sm::Index           ix{ { 0x100000, f }, { 0x200000, g } };
		sm::Query           q = sm::query(ix, 0x100000 + 0x282, 0x100000);
		CHECK(q.where == sm::Where::moved && q.f == f && q.oldOffset == 0x282 && q.newOffset == 0x268 && q.inside && q.start == 0x100000);
		q = sm::query(ix, 0x100000 + 0x4A, 0x100000);
		CHECK(q.where == sm::Where::same && q.inside);
		q = sm::query(ix, 0x100000 + 0x282, 0x100000 + 0x200);  // another ID between the function start and the address
		CHECK(q.where == sm::Where::moved && !q.inside);
		q = sm::query(ix, 0x100000 + 0x283, 0x100000);
		CHECK(q.where == sm::Where::none);
		q = sm::query(ix, 0xFFFFF, 0xFFFF0);  // below every function
		CHECK(q.where == sm::Where::none);
		q = sm::query(ix, 0x200000 + 0x18C, 0x200000);
		CHECK(q.where == sm::Where::same && q.f == g && q.inside);
		q = sm::query(ix, 0x100000 + f->oldSize + 0x18C, 0x100000);  // past the first function's old code, not in the second
		CHECK(q.where == sm::Where::none);
		// The second function starts where +0x282 of the first reads as its own +0x18C: both list the address.
		sm::Index two{ { 0x100000, f }, { 0x100000 + 0x282 - 0x18C, g } };
		q = sm::query(two, 0x100000 + 0x282, 0x100000 + 0x282 - 0x18C);
		CHECK(q.where == sm::Where::ambiguous && !q.inside);
		// Past the end of the function as it is now (it shrank), still inside its old code: listed, but not "inside".
		if (f->newSize < f->oldSize) {
			std::uint32_t tail = 0;
			for (std::uint32_t off = f->newSize; off < f->oldSize && !tail; ++off) {
				tail = sm::find(*f, off).state != sm::State::unlisted ? off : 0;
			}
			if (tail) {
				q = sm::query(ix, 0x100000 + tail, 0x100000);
				CHECK(q.where == sm::Where::moved && !q.inside);
			}
		}
	}

	// Moving a hook. The plugin read the old site, wrote "call stub" there; the same call goes to the new site.
	{
		const std::uint64_t oldAt = 0x7FF600001282, newAt = 0x7FF600001268, stub = 0x7FF5F0000010, real = 0x7FF600400000;
		std::uint8_t        game[5], hook[5], moved5[5];
		CHECK(sm::rel32_encode(0xE8, newAt, real, game));    // what the game has at the new site
		CHECK(sm::rel32_target(newAt, game) == real);        // the function the plugin's saved pointer must name
		CHECK(sm::rel32_encode(0xE8, oldAt, stub, hook));    // what the plugin wrote at the old site
		CHECK(sm::rel32_target(oldAt, hook) == stub);
		CHECK(sm::rel32_encode(hook[0], newAt, sm::rel32_target(oldAt, hook), moved5));
		CHECK(moved5[0] == 0xE8 && sm::rel32_target(newAt, moved5) == stub && std::memcmp(moved5, hook, 5) != 0);
		const std::uint8_t torn[5] = { 0x8B, 0x05, 0x10, 0x20, 0x30 };  // what the old site holds in the new build
		CHECK(sm::rel32_target(oldAt, torn) == oldAt + 5 + 0x30201005);  // the value the plugin saved as "original"
		std::uint8_t far5[5];
		CHECK(!sm::rel32_encode(0xE8, newAt, newAt + 0x90000000ull, far5));
		CHECK(!sm::rel32_encode(0xE8, newAt, newAt - 0x90000000ull, far5));
		CHECK(sm::rel32_encode(0xE9, newAt, newAt + 5 + 0x7FFFFFFF, far5) && far5[0] == 0xE9);
		const std::uint8_t nop5[5] = { 0x0F, 0x1F, 0x44, 0x00, 0x00 }, nop1[5] = { 0x90, 0x90, 0x90, 0x90, 0x90 }, mov[5] = { 0xB8, 1, 0, 0, 0 };
		CHECK(sm::classify(torn, torn) == sm::Written::nothing);
		CHECK(sm::classify(torn, hook) == sm::Written::hook);
		CHECK(sm::classify(torn, far5) == sm::Written::hook);
		CHECK(sm::classify(torn, nop5) == sm::Written::nops && sm::classify(torn, nop1) == sm::Written::nops);
		CHECK(sm::classify(torn, mov) == sm::Written::other);
	}

	std::printf("%d passed, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
