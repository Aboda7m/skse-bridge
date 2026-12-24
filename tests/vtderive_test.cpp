// Plugin classes that derive from a changed game interface (src/vtderive.cpp), on a small module image built here: RTTI,
// a 1.6-layout vtable, a constructor, and functions that return their own number. The new table and its thunks are run,
// called from inside the module and from outside.
// With "--scan <dll>..." loads real plugin DLLs (sections and relocations only, no code is run) and prints what is found.
#include "../src/vtderive.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#ifdef _WIN32
#	include <windows.h>
static std::uint8_t* pages(std::size_t n) { return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)); }
#else
#	include <sys/mman.h>
static std::uint8_t* pages(std::size_t n)
{
	void* p = mmap(nullptr, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return p == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(p);
}
#endif

namespace vd = bridge::vtderive;
using vd::State;

static int g_fail = 0, g_ok = 0;
static void check(bool c, const std::string& what)
{
	c ? ++g_ok : ++g_fail;
	std::printf("%s %s\n", c ? "ok  " : "FAIL", what.c_str());
}

namespace
{
	constexpr std::uint32_t kText = 0x1000, kData = 0x2000, kModule = 0x4000;

	// Function number n: mov eax,n; ret. Caller of slot k: the plugin's own virtual call, sub rsp,40; mov rax,[rcx];
	// call [rax+8k]; add rsp,40; ret, in both calling conventions (the object is passed in rcx and rdi).
	struct Module
	{
		std::uint8_t* b;
		std::uint32_t text{ kText }, data{ kData };
		void          p32(std::uint32_t at, std::uint32_t v) { std::memcpy(b + at, &v, 4); }
		void          p64(std::uint32_t at, std::uint64_t v) { std::memcpy(b + at, &v, 8); }
		std::uint64_t va(std::uint32_t rva) const { return reinterpret_cast<std::uintptr_t>(b) + rva; }
		std::uint32_t code(std::initializer_list<int> bytes)
		{
			const std::uint32_t at = text;
			for (int x : bytes) {
				b[text++] = static_cast<std::uint8_t>(x);
			}
			text = (text + 15) & ~15u;
			return at;
		}
		std::uint32_t fn(int n) { return code({ 0xB8, n & 0xFF, n >> 8, 0, 0, 0xC3 }); }
		std::uint32_t type(const char* name)
		{
			const std::uint32_t at = data;
			std::strcpy(reinterpret_cast<char*>(b + at + 16), name);
			data = (data + 16 + static_cast<std::uint32_t>(std::strlen(name)) + 16) & ~15u;
			return at;
		}
		// Class `self` with the given bases (type, offset in the object); vtable for the subobject at `sub`.
		std::uint32_t vtable(std::uint32_t self, std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> bases, std::uint32_t sub, int firstFn, unsigned slots)
		{
			std::uint32_t entries[8]{}, n = 0;
			auto          bcd = [&](std::uint32_t t, std::uint32_t off) {
				p32(data, t), p32(data + 8, off), p32(data + 12, 0xFFFFFFFF);
				entries[n++] = data;
				data += 32;
			};
			bcd(self, 0);
			for (const auto& [t, off] : bases) {
				bcd(t, off);
			}
			const std::uint32_t arr = data;
			for (std::uint32_t i = 0; i < n; ++i) {
				p32(arr + 4 * i, entries[i]);
			}
			data += 32;
			const std::uint32_t chd = data;
			p32(chd + 8, n), p32(chd + 12, arr);
			data += 16;
			const std::uint32_t col = data;
			p32(col, 1), p32(col + 4, sub), p32(col + 12, self), p32(col + 16, chd), p32(col + 20, col);
			data += 32;
			p64(data, va(col));
			const std::uint32_t vt = data + 8;
			for (unsigned k = 0; k < slots; ++k) {
				p64(vt + 8 * k, va(fn(firstFn + static_cast<int>(k))));
			}
			data = vt + 8 * slots + 8;
			data = (data + 15) & ~15u;
			return vt;
		}
		std::uint32_t lea(std::uint32_t vt)  // lea rax,[rip+vt]; ret
		{
			const std::uint32_t at = code({ 0x48, 0x8D, 0x05, 0, 0, 0, 0, 0xC3 });
			p32(at + 3, vt - (at + 7));
			return at;
		}
		std::uint32_t caller(unsigned slot)
		{
			return code({ 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x07, 0xFF, 0x50, static_cast<int>(8 * slot), 0x48, 0x83, 0xC4, 0x28, 0xC3 });
		}
	};

	Module make()
	{
		Module m{ pages(kModule) };
		std::memcpy(m.b, "MZ", 2);
		m.p32(0x3C, 0x80);
		m.p32(0x80, 0x4550);
		m.p32(0x84, 0x00028664);  // x64, 2 sections
		m.p32(0x94, 0xF0);        // optional header size
		m.p32(0x98, 0x20B);
		m.p32(0x98 + 56, kModule);
		const std::uint32_t h = 0x98 + 0xF0;
		m.p32(h + 8, 0x1000), m.p32(h + 12, kText), m.p32(h + 16, 0x1000), m.p32(h + 36, 0x60000020);
		m.p32(h + 40 + 8, 0x2000), m.p32(h + 40 + 12, kData), m.p32(h + 40 + 16, 0x2000), m.p32(h + 40 + 36, 0x40000040);
		return m;
	}

	const vd::Found* by_vt(const std::vector<vd::Found>& v, std::uint32_t vt)
	{
		for (const auto& f : v) {
			if (f.vt == vt) {
				return &f;
			}
		}
		return nullptr;
	}

	using Fn = int (*)();
	int outside(std::uint64_t target)  // a call whose return address is not in the module
	{
		volatile int r = reinterpret_cast<Fn>(target)();
		return r;
	}
	int inside(const Module& m, std::uint32_t caller, const std::uint64_t* vt)  // the module's own virtual call
	{
		const std::uint64_t* obj = vt;
		return reinterpret_cast<int (*)(const void*)>(m.va(caller))(&obj);
	}

	int scan(int argc, char** argv)
	{
		for (int i = 2; i < argc; ++i) {
			std::ifstream             in(argv[i], std::ios::binary);
			std::vector<std::uint8_t> f((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (f.size() < 0x400) {
				std::printf("%s: not readable\n", argv[i]);
				continue;
			}
			const auto    u32 = [&](std::size_t p) { std::uint32_t v; std::memcpy(&v, &f[p], 4); return v; };
			const auto    u64 = [&](std::size_t p) { std::uint64_t v; std::memcpy(&v, &f[p], 8); return v; };
			const auto    pe = u32(0x3C), size = u32(pe + 24 + 56), hdr = u32(pe + 24 + 60);
			const auto    want = u64(pe + 24 + 24);
			std::uint8_t* b = pages(size);
			std::memcpy(b, f.data(), hdr);
			for (unsigned s = 0, n = u32(pe + 4) >> 16, h = pe + 24 + (u32(pe + 20) & 0xFFFF); s < n; ++s, h += 40) {
				std::memcpy(b + u32(h + 12), &f[u32(h + 20)], std::min<std::size_t>(u32(h + 16), f.size() - u32(h + 20)));
			}
			const std::uint64_t delta = reinterpret_cast<std::uintptr_t>(b) - want;
			for (std::uint32_t p = u32(pe + 24 + 112 + 40), end = p + u32(pe + 24 + 112 + 44); p < end;) {
				std::uint32_t page, bytes;
				std::memcpy(&page, b + p, 4), std::memcpy(&bytes, b + p + 4, 4);
				for (std::uint32_t q = p + 8; bytes && q < p + bytes; q += 2) {
					std::uint16_t e;
					std::memcpy(&e, b + q, 2);
					if (e >> 12 == 10) {
						std::uint64_t v;
						std::memcpy(&v, b + page + (e & 0xFFF), 8);
						v += delta;
						std::memcpy(b + page + (e & 0xFFF), &v, 8);
					}
				}
				p += bytes ? bytes : end;
			}
			vd::Image  img;
			const bool ok = vd::parse(b, img);
			const auto found = ok ? vd::find(img, 1) : std::vector<vd::Found>{};
			const std::string path = argv[i];
			std::printf("%s: %zu\n", path.substr(path.find_last_of("/\\") + 1).c_str(), found.size());
			for (const auto& x : found) {
				std::printf("  %s +0x%X: %s, %u slots, %zu code / %zu data reference(s): %s\n", x.cls.c_str(), x.subobject, x.change->cls, x.slots,
					x.code.size(), x.data.size(), vd::state_text(x.state));
			}
		}
		return 0;
	}
}

int main(int argc, char** argv)
{
	if (argc > 1 && std::string(argv[1]) == "--scan") {
		return scan(argc, argv);
	}
	const std::uint64_t stub = [] {
		std::uint8_t* p = pages(0x1000);
		std::memcpy(p, "\x31\xC0\xC3", 3);
		return reinterpret_cast<std::uint64_t>(p);
	}();

	// ---- 1.6 plugin on a 1.7 game ----
	{
		Module     m = make();
		const auto tMenu = m.type(".?AVMenuEventHandler@RE@@"), tPlayer = m.type(".?AVPlayerInputHandler@RE@@"), tIMenu = m.type(".?AVIMenu@RE@@");
		const auto tHandler = m.type(".?AVMyHandler@@"), tMenuCls = m.type(".?AVMyMenu@@"), tBig = m.type(".?AVBigHandler@@"), tDead = m.type(".?AVDead@@"),
		           tLook = m.type(".?AVMyLook@@"), tUtil = m.type(".?AVBSSystemUtility@RE@@"), tMyUtil = m.type(".?AVMyUtil@@");
		const auto vHandler = m.vtable(tHandler, { { tMenu, 0 } }, 0, 100, 6);
		const auto vMenu0 = m.vtable(tMenuCls, { { tIMenu, 0 }, { tMenu, 0x30 } }, 0, 200, 9);
		const auto vMenu30 = m.vtable(tMenuCls, { { tIMenu, 0 }, { tMenu, 0x30 } }, 0x30, 300, 6);
		const auto vBig = m.vtable(tBig, { { tMenu, 0 } }, 0, 400, 9);  // three virtual functions of its own
		const auto vDead = m.vtable(tDead, { { tMenu, 0 } }, 0, 500, 6);
		const auto vLook = m.vtable(tLook, { { tPlayer, 0 } }, 0, 600, 5);
		const auto vUtil = m.vtable(tMyUtil, { { tUtil, 0 } }, 0, 700, 19);
		const auto ctor = m.lea(vHandler), dtor = m.lea(vHandler);
		(void)m.lea(vMenu0), (void)m.lea(vMenu30), (void)m.lea(vBig), (void)m.lea(vUtil);
		const auto stat = m.data;  // a constant-initialised object: its vtable pointer is in the module's data
		m.p64(stat, m.va(vLook));
		m.data += 16;
		std::uint32_t call[9];
		for (unsigned k = 0; k < 9; ++k) {
			call[k] = m.caller(k);
		}

		vd::Image img;
		check(vd::parse(m.b, img) && img.size == kModule && img.sections.size() == 2, "headers of the module read");
		const auto found = vd::find(img, 1);
		check(found.size() == 6, "six vtables contain a changed interface");
		check(!by_vt(found, vMenu0), "the IMenu vtable of a menu that is also a MenuEventHandler is not touched");
		const auto *h = by_vt(found, vHandler), *mn = by_vt(found, vMenu30), *big = by_vt(found, vBig), *dead = by_vt(found, vDead), *look = by_vt(found, vLook),
		           *util = by_vt(found, vUtil);
		check(h && h->state == State::adapt && h->slots == 6 && h->cls == "MyHandler@@" && h->code.size() == 2 && h->data.empty(), "handler: 6 slots, constructor and destructor found");
		check(h && h->code[0] == ctor + 3 && h->code[1] == dtor + 3, "handler: the references are the two lea displacements");
		check(mn && mn->state == State::adapt && mn->subobject == 0x30, "menu: its handler subobject at +0x30 is adapted");
		check(big && big->state == State::adapt && big->slots == 9, "class with 3 virtual functions of its own: known as 1.6 from the other tables");
		check(dead && dead->state == State::unreferenced, "vtable nothing refers to: left alone");
		check(look && look->state == State::adapt && look->code.empty() && look->data.size() == 1 && look->data[0] == stat, "static object: the pointer in data is found");
		check(util && util->state == State::notCovered, "system utility: not adapted");

		if (h) {
			std::uint8_t* mem = pages(0x2000);
			auto*         table = reinterpret_cast<std::uint64_t*>(mem);
			check(vd::table_slots(*h, 1) == 8 && vd::thunk_count(*h, 1) == 4, "handler: 8 slots, 4 thunks");
			vd::build(img, *h, 1, stub, table, mem + 0x1000);
			const std::uint64_t* vt = table + 1;
			std::uint64_t        col = 0;
			std::memcpy(&col, m.b + vHandler - 8, 8);
			check(table[0] == col, "handler: same RTTI locator");
			const int game[8] = { 100, 101, 0, 0, 102, 103, 104, 105 };
			for (unsigned k = 0; k < 8; ++k) {
				check(outside(vt[k]) == game[k], "game calls slot " + std::to_string(k) + " -> " + (game[k] ? "plugin function " + std::to_string(game[k] - 100) : std::string("nothing (new in 1.7)")));
			}
			for (unsigned k = 0; k < 6; ++k) {
				check(inside(m, call[k], vt) == 100 + static_cast<int>(k), "plugin calls slot " + std::to_string(k) + " -> its own function " + std::to_string(k));
			}
			std::int32_t d = 0;
			const auto   nv = m.va(kModule) + 0x10008;
			check(vd::displacement(img, h->code[0], nv, d), "new table in reach");
			std::memcpy(m.b + h->code[0], &d, 4);
			check(reinterpret_cast<std::uint64_t (*)()>(m.va(ctor))() == nv, "rewritten constructor yields the new table");
			check(!vd::displacement(img, h->code[0], m.va(0) + 0x90000000ull, d), "a table more than 2 GB away is refused");
		}
		if (big) {
			std::uint8_t* mem = pages(0x2000);
			auto*         table = reinterpret_cast<std::uint64_t*>(mem);
			vd::build(img, *big, 1, stub, table, mem + 0x1000);
			bool own = true;
			for (unsigned k = 0; k < 9; ++k) {
				own = own && inside(m, call[k], table + 1) == 400 + static_cast<int>(k);
			}
			check(own, "class with its own virtual functions: the plugin reaches all nine");
			check(outside(table[1 + 7]) == 405 && outside(table[1 + 4]) == 402, "class with its own virtual functions: the game reaches Button and Kinect");
		}
		if (look) {
			std::uint8_t* mem = pages(0x2000);
			auto*         table = reinterpret_cast<std::uint64_t*>(mem);
			vd::build(img, *look, 1, stub, table, mem + 0x1000);
			check(outside(table[1 + 4]) == 602 && outside(table[1 + 5]) == 603 && outside(table[1 + 6]) == 604 && outside(table[1 + 2]) == 0,
				"player input handler: Thumbstick/MouseMove/Button at 4-6");
		}
		check(vd::find(img, 0).empty(), "same side of 1.7.99: nothing to do");
		for (const auto& f : vd::find(img, -1)) {
			check(f.state != State::adapt, "1.6 tables on a 1.6 game (claimed 1.7 plugin): " + f.cls + " left alone");
		}
	}

	// ---- plugin already built with the 1.7 layout ----
	{
		Module     m = make();
		const auto tMenu = m.type(".?AVMenuEventHandler@RE@@"), tHandler = m.type(".?AVMyHandler@@");
		const auto v = m.vtable(tHandler, { { tMenu, 0 } }, 0, 100, 8);
		(void)m.lea(v);
		std::uint32_t call[8];
		for (unsigned k = 0; k < 8; ++k) {
			call[k] = m.caller(k);
		}
		vd::Image img;
		(void)vd::parse(m.b, img);
		const auto up = vd::find(img, 1);
		check(up.size() == 1 && up[0].state == State::gameLayout, "8-slot handler on a 1.7 game: already right, left alone");
		const auto down = vd::find(img, -1);
		check(down.size() == 1 && down[0].state == State::adapt, "8-slot handler on a 1.6 game: adapted");
		if (down.size() == 1) {
			std::uint8_t* mem = pages(0x2000);
			auto*         table = reinterpret_cast<std::uint64_t*>(mem);
			vd::build(img, down[0], -1, stub, table, mem + 0x1000);
			const int game[6] = { 100, 101, 104, 105, 106, 107 };
			bool      g = true, p = true;
			for (unsigned k = 0; k < 6; ++k) {
				g = g && outside(table[1 + k]) == game[k];
			}
			for (unsigned k = 0; k < 8; ++k) {
				p = p && inside(m, call[k], table + 1) == 100 + static_cast<int>(k);
			}
			check(g, "1.6 game calls slots 2-5 -> the plugin's 4-7");
			check(p, "the plugin's own calls keep its numbering");
		}
	}
	std::printf("%d passed, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
