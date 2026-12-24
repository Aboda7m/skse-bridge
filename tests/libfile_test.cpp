// Address Library file writer (src/libfile.cpp): what it writes must read back as the same table, through its own reader
// and, with "--write <out> <in>", through tools/compare_address_library.py (tests/real_libfile.py).
#include "../src/libfile.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

namespace lf = bridge::libfile;

static int g_fail = 0, g_ok = 0;
#define CHECK(c) \
	do { \
		if (c) { ++g_ok; std::printf("ok   %s\n", #c); } else { ++g_fail; std::printf("FAIL %s (line %d)\n", #c, __LINE__); } \
	} while (0)

static bool same(const std::vector<lf::Row>& a, const std::vector<lf::Row>& b)
{
	if (a.size() != b.size()) {
		return false;
	}
	for (std::size_t i = 0; i < a.size(); ++i) {
		if (a[i].id != b[i].id || a[i].offset != b[i].offset) {
			return false;
		}
	}
	return true;
}

int main(int argc, char** argv)
{
	const std::uint16_t ver[4] = { 1, 6, 1170, 0 };
	if (argc == 4 && !std::strcmp(argv[1], "--write")) {
		// Re-encode a real format 2 library: <in> -> <out>. The two must hold the same table.
		std::ifstream             in(argv[3], std::ios::binary);
		std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		std::vector<lf::Row>      rows;
		std::uint16_t             v[4]{};
		std::string               name, err;
		if (!lf::decode(raw.data(), raw.size(), rows, v, name, err)) {
			std::printf("FAIL decode %s: %s\n", argv[3], err.c_str());
			return 1;
		}
		const auto    out = lf::encode(rows, v, name.c_str());
		std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
		std::printf("%zu rows, module %s, %zu -> %zu bytes\n", rows.size(), name.c_str(), raw.size(), out.size());
		return 0;
	}

	// Every ID step the writer distinguishes, 32- and 64-bit offsets, and a first ID of 0 and of 1.
	const std::vector<lf::Row> rows = {
		{ 1, 0x1000 }, { 2, 0x10 }, { 3, 0xFFFFFFFF }, { 200, 0x100000000ull }, { 455, 0 }, { 456, 0x7FF6123456789ull },
		{ 70000, 0x35F2000 }, { 70001, 0x35F2008 }, { 4000000, 5 }, { 0x100000005ull, 0x1FD3000 },
	};
	std::vector<lf::Row> back;
	std::uint16_t        v[4]{};
	std::string          name, err;
	auto                 bytes = lf::encode(rows, ver);
	CHECK(lf::decode(bytes.data(), bytes.size(), back, v, name, err));
	CHECK(same(rows, back));
	CHECK(v[0] == 1 && v[1] == 6 && v[2] == 1170 && v[3] == 0 && name == "SkyrimSE.exe");
	CHECK(bytes[0] == 2 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0);
	const std::vector<lf::Row> zero = { { 0, 0x20 }, { 1, 0x30 } };
	bytes = lf::encode(zero, ver, "X.exe");
	CHECK(lf::decode(bytes.data(), bytes.size(), back, v, name, err) && same(zero, back) && name == "X.exe");
	bytes = lf::encode({}, ver);
	CHECK(lf::decode(bytes.data(), bytes.size(), back, v, name, err) && back.empty());
	// Damaged input is refused, never read past the end.
	bytes = lf::encode(rows, ver);
	for (std::size_t cut : { std::size_t(0), std::size_t(3), std::size_t(20), std::size_t(30), bytes.size() - 1 }) {
		CHECK(!lf::decode(bytes.data(), cut, back, v, name, err));
	}
	bytes[0] = 5;
	CHECK(!lf::decode(bytes.data(), bytes.size(), back, v, name, err));

	// File names.
	const std::string fn = lf::file_name(ver);
	CHECK(fn == "versionlib-1-6-1170-0.bin");
	CHECK(lf::names_file("Data\\SKSE\\Plugins\\versionlib-1-6-1170-0.bin", fn));
	CHECK(lf::names_file(L"C:/Games/Skyrim/Data/SKSE/Plugins/VersionLib-1-6-1170-0.BIN", fn));
	CHECK(lf::names_file("versionlib-1-6-1170-0.bin", fn));
	CHECK(!lf::names_file("Data\\SKSE\\Plugins\\versionlib-1-7-104-0.bin", fn));
	CHECK(!lf::names_file("Data\\SKSE\\Plugins\\versionlib-1-6-1170-0.bin.bak", fn));
	CHECK(!lf::names_file("Data\\SKSE\\Plugins\\xversionlib-1-6-1170-0.bin", fn));
	CHECK(!lf::names_file(L"Data\\SKSE\\Plugins\\version-1-6-1170-0.bin", fn));
	CHECK(!lf::names_file(static_cast<const char*>(nullptr), fn) && !lf::names_file("", fn) && !lf::names_file("x", ""));

	std::printf("%d passed, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
