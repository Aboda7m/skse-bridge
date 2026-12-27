// src/idscan.cpp: which Address Library IDs a plugin's code really uses, and singletons reached through VariantID
// tables. Synthetic images (no Windows, no files). `idscan_test --scan <dll> <id>...` prints what a real DLL gives.
#include "../src/idscan.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace bridge::idscan;

static int fails = 0, checks = 0;
static void check(bool ok, const char* what)
{
	++checks;
	if (!ok) {
		++fails;
		std::printf("FAIL  %s\n", what);
	} else {
		std::printf("ok    %s\n", what);
	}
}

// Image with code at 0x1000 (one .pdata function covering `fn` bytes) and data at 0x8000.
static Image make(const std::vector<std::uint8_t>& code, std::uint32_t fn, const std::vector<std::uint8_t>& data)
{
	Image img;
	img.mem.assign(0x10000, 0xCC);
	std::memcpy(img.mem.data() + 0x1000, code.data(), code.size());
	std::memset(img.mem.data() + 0x8000, 0, 0x1000);
	std::memcpy(img.mem.data() + 0x8000, data.data(), data.size());
	img.sections = { { 0x1000, 0x7000, true }, { 0x8000, 0x1000, false } };
	if (fn) {
		img.funcs = { { 0x1000, 0x1000 + fn } };
	}
	return img;
}

static void put64(std::vector<std::uint8_t>& v, std::uint64_t x)
{
	for (int i = 0; i < 8; ++i) {
		v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
	}
}

static int scan(int argc, char** argv)
{
	std::ifstream f(argv[2], std::ios::binary);
	std::vector<std::uint8_t> d((std::istreambuf_iterator<char>(f)), {});
	Image img;
	if (!parse(d, img)) {
		std::printf("not a PE32+ file\n");
		return 1;
	}
	std::vector<std::uint64_t> ids;
	for (int i = 3; i < argc; ++i) {
		ids.push_back(std::strtoull(argv[i], nullptr, 0));
	}
	std::sort(ids.begin(), ids.end());
	std::printf("functions %zu\n", img.funcs.size());
	for (auto v : code_ids(img, ids)) std::printf("code  %llu\n", static_cast<unsigned long long>(v));
	for (auto v : table_ids(img, ids)) std::printf("table %llu\n", static_cast<unsigned long long>(v));
	const auto vm = singleton_tables(img, 514315, 400475, 0x200, 0x210);
	std::printf("SkyrimVM tables %u getters %u votes +0x200 %u +0x210 %u\n", vm.tables, vm.getters, vm.votes16, vm.votes17);
	const auto pc = singleton_tables(img, 517014, 403521, 0, 0);
	std::printf("PlayerCharacter tables %u getters %u\n", pc.tables, pc.getters);
	return 0;
}

int main(int argc, char** argv)
{
	if (argc >= 3 && std::strcmp(argv[1], "--scan") == 0) {
		return scan(argc, argv);
	}
	const std::vector<std::uint64_t> ids = { 132132, 400475, 403521 };

	// BruiserHandToHand 1.1.0: mov qword [rsp+0x204], r15 = 4C 89 BC 24 04 02 00 00. Bytes "BC 24 04 02 00" look like
	// mov esp, 0x20424 (132132) to a byte scan.
	{
		const std::vector<std::uint8_t> code = { 0x4C, 0x89, 0xBC, 0x24, 0x04, 0x02, 0x00, 0x00, 0xC3 };
		check(code_ids(make(code, 9, {}), ids).empty(), "displacement [rsp+0x204] inside a decoded function is not ID 132132");
	}
	{
		const std::vector<std::uint8_t> code = { 0xB9, 0x24, 0x04, 0x02, 0x00, 0xC3 };  // mov ecx, 132132
		auto r = code_ids(make(code, 6, {}), ids);
		check(r.size() == 1 && r[0] == 132132, "mov ecx, 132132 is a use");
	}
	{
		const std::vector<std::uint8_t> code = { 0x41, 0xB8, 0x5B, 0x1C, 0x06, 0x00, 0xC3 };  // mov r8d, 400475
		auto r = code_ids(make(code, 7, {}), ids);
		check(r.size() == 1 && r[0] == 400475, "mov r8d, 400475 (REX.B) is a use");
	}
	{
		// mov qword [rsp+0x70], 403521 (48 C7 44 24 70 imm32): how CommonLib builds a VariantID on the stack
		const std::vector<std::uint8_t> code = { 0x48, 0xC7, 0x44, 0x24, 0x70, 0x41, 0x28, 0x06, 0x00, 0xC3 };
		auto r = code_ids(make(code, 10, {}), ids);
		check(r.size() == 1 && r[0] == 403521, "mov qword [rsp+0x70], 403521 is a use");
	}
	{
		// VariantID{ 508778 (SE), 403521 (AE), 508778 (VR) } built on the stack: only the AE entry is this runtime's ID.
		const std::vector<std::uint8_t> code = { 0x48, 0xC7, 0x44, 0x24, 0x70, 0x6A, 0xC3, 0x07, 0x00,  // [rsp+0x70] = 508778
			0x48, 0xC7, 0x44, 0x24, 0x78, 0x41, 0x28, 0x06, 0x00,                                      // [rsp+0x78] = 403521
			0x48, 0xC7, 0x45, 0x80, 0x6A, 0xC3, 0x07, 0x00,                                            // [rbp-0x80] = 508778
			0xC3 };
		const std::vector<std::uint64_t> c2 = { 403521, 508778 };
		auto r = code_ids(make(code, static_cast<std::uint32_t>(code.size()), {}), c2);
		check(r.size() == 1 && r[0] == 403521, "VariantID on the stack: AE entry only, not the SE/VR IDs");
	}
	{
		// Outside .pdata (leaf code): byte patterns still apply.
		const std::vector<std::uint8_t> code = { 0xB9, 0x24, 0x04, 0x02, 0x00, 0xC3 };
		auto r = code_ids(make(code, 0, {}), ids);
		check(r.size() == 1, "mov ecx, imm32 outside .pdata found by byte pattern");
	}
	{
		std::vector<std::uint8_t> data;
		put64(data, 514315), put64(data, 400475), put64(data, 514315);
		check(table_ids(make({ 0xC3 }, 1, data), ids).empty(), "VariantID that no code loads is not a use");
		const std::uint32_t disp = 0x8000 - (0x1000 + 7);  // movups xmm0, [rip -> 0x8000]
		const std::vector<std::uint8_t> code = { 0x0F, 0x10, 0x05, static_cast<std::uint8_t>(disp), static_cast<std::uint8_t>(disp >> 8),
            static_cast<std::uint8_t>(disp >> 16), static_cast<std::uint8_t>(disp >> 24), 0xC3 };
		auto r = table_ids(make(code, 8, data), ids);
		check(r.size() == 1 && r[0] == 400475, "VariantID { 514315, 400475, 514315 } loaded by code is a use");
	}
	{
		std::vector<std::uint8_t> data;
		put64(data, 0xFFFF00001234ull), put64(data, 400475), put64(data, 0);
		check(table_ids(make({ 0xC3 }, 1, data), ids).empty(), "400475 between non-IDs in data is not a use");
	}
	{
		// Import address table as it is in the file: 8-byte RVAs of the import names, addressed by call [rip -> 0x8000].
		// SkeletonAutoPatch 1.0.0: 116 "missing IDs", all of them entries of this table.
		std::vector<std::uint8_t> data;
		put64(data, 400449), put64(data, 400475), put64(data, 400501), put64(data, 0);
		put64(data, 514315), put64(data, 403521), put64(data, 514315);  // a VariantID right behind it
		const std::uint32_t call = 0x8000 - (0x1000 + 6), load = 0x8020 - (0x1006 + 7);
		std::vector<std::uint8_t> code = { 0xFF, 0x15 };
		for (int i = 0; i < 4; ++i) code.push_back(static_cast<std::uint8_t>(call >> (8 * i)));
		code.insert(code.end(), { 0x0F, 0x10, 0x05 });
		for (int i = 0; i < 4; ++i) code.push_back(static_cast<std::uint8_t>(load >> (8 * i)));
		code.push_back(0xC3);
		Image img = make(code, static_cast<std::uint32_t>(code.size()), data);
		check(table_ids(img, ids).size() == 2, "without the import ranges the import table is taken for a VariantID");
		img.imports = { { 0x8000, 0x8018 } };
		auto r = table_ids(img, ids);
		check(r.size() == 1 && r[0] == 403521, "import table entries are not IDs; the VariantID behind it still is");
	}
	{
		// parse() finds the import ranges: a PE32+ file with one section, one import and one delay import descriptor.
		std::vector<std::uint8_t> f(0x800, 0);
		const auto p16 = [&](std::size_t at, std::uint16_t v) { std::memcpy(&f[at], &v, 2); };
		const auto p32 = [&](std::size_t at, std::uint32_t v) { std::memcpy(&f[at], &v, 4); };
		const std::size_t pe = 0x80, opt = pe + 24, sec = opt + 240, raw = 0x400;  // raw 0x400 = RVA 0x1000
		p16(0, 0x5A4D), p32(0x3C, pe), p32(pe, 0x4550), p16(pe + 6, 1), p16(pe + 20, 240), p16(opt, 0x20B), p32(opt + 56, 0x2000);
		p32(opt + 112 + 1 * 8, 0x1000), p32(opt + 112 + 13 * 8, 0x1040);
		p32(sec + 8, 0x400), p32(sec + 12, 0x1000), p32(sec + 16, 0x400), p32(sec + 20, raw), p32(sec + 36, 0x40000040);
		p32(raw + 0, 0x1100), p32(raw + 12, 0x1300), p32(raw + 16, 0x1140);            // imports: names 0x1100, addresses 0x1140
		p32(raw + 0x44, 0x1300), p32(raw + 0x4C, 0x1180), p32(raw + 0x50, 0x11C0);     // delay: addresses 0x1180, names 0x11C0
		for (std::size_t t : { 0x100, 0x140, 0x180, 0x1C0 }) p32(raw + t, 0x1310), p32(raw + t + 8, 0x1320);
		Image img;
		const std::vector<std::pair<std::uint32_t, std::uint32_t>> want = { { 0x1100, 0x1110 }, { 0x1140, 0x1150 }, { 0x1180, 0x1190 }, { 0x11C0, 0x11D0 } };
		check(parse(f, img) && img.imports == want, "parse: import and delay import tables found");
		p32(raw + 16, 0xFFFFFFF0u), p32(raw, 0x1FFC);  // damaged file: tables outside the image
		check(parse(f, img), "parse: import table outside the image is ignored");
	}
	{
		// Bruiser's shape: getter at 0x1000 loads the table at 0x8000 (movups xmm0,[rip+..]); a caller at 0x1100 calls it
		// and reads [rax+0x200].
		std::vector<std::uint8_t> code(0x200, 0xCC);
		const std::uint32_t disp = 0x8000 - (0x1000 + 7);
		const std::uint8_t  getter[] = { 0x0F, 0x10, 0x05, static_cast<std::uint8_t>(disp), static_cast<std::uint8_t>(disp >> 8),
            static_cast<std::uint8_t>(disp >> 16), static_cast<std::uint8_t>(disp >> 24), 0xC3 };
		std::memcpy(code.data(), getter, sizeof(getter));
		const std::int32_t  rel = 0x1000 - (0x1100 + 5);
		const std::uint8_t  caller[] = { 0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16),
            static_cast<std::uint8_t>(rel >> 24), 0x48, 0x85, 0xC0, 0x74, 0x07, 0x48, 0x8B, 0x80, 0x00, 0x02, 0x00, 0x00, 0xC3 };
		std::memcpy(code.data() + 0x100, caller, sizeof(caller));
		std::vector<std::uint8_t> data;
		put64(data, 514315), put64(data, 400475), put64(data, 514315);
		Image img = make(code, 0, data);
		img.funcs = { { 0x1000, 0x1008 }, { 0x1100, 0x1100 + sizeof(caller) } };
		const auto u = singleton_tables(img, 514315, 400475, 0x200, 0x210);
		check(u.tables == 1 && u.getters == 1, "SkyrimVM VariantID table and its getter found");
		check(u.votes16 == 1 && u.votes17 == 0 && u.sites.size() == 1 && u.sites[0] == 0x110A, "caller's read at +0x200 votes for the 1.6 layout");
	}
	std::printf("%d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
