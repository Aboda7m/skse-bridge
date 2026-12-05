// reads_own_v5_library (src/loadrules.cpp): which hosted plugins the bridge leaves to their own 1.7 Address Library.
#include "../src/loadrules.h"

#include <cstdio>

static int failures = 0;

static void check(bool got, bool want, const char* what)
{
	if (got != want) {
		std::printf("FAIL %s: got %d want %d\n", what, got, want);
		++failures;
	}
}

int main()
{
	using bridge::reads_own_v5_library;
	const std::uint16_t g1704[4]{ 1, 7, 104, 0 }, g1799[4]{ 1, 7, 99, 0 }, g1798[4]{ 1, 7, 98, 0 }, g16[4]{ 1, 6, 1170, 0 }, g2[4]{ 2, 0, 0, 0 };
	// SlaveTatsNG 0.9.5 (NG 9955ae3): versionIndependence=AddressLibrary, versionIndependenceEx=0x3 (NoStructUse | V5).
	check(reads_own_v5_library(1, 3, g1704), true, "SlaveTatsNG 0.9.5 on 1.7.104");
	check(reads_own_v5_library(1, 2, g1799), true, "V5 on 1.7.99");
	check(reads_own_v5_library(1, 2, g2), true, "V5 on a later major");
	check(reads_own_v5_library(1, 3, g1798), false, "V5 before 1.7.99");
	check(reads_own_v5_library(1, 3, g16), false, "V5 on 1.6.1170 (format 2 library; existing rules decide)");
	check(reads_own_v5_library(1, 1, g1704), false, "older NG: NoStructUse only");
	check(reads_own_v5_library(0, 2, g1704), false, "V5 bit without Address Library independence");
	check(reads_own_v5_library(2, 2, g1704), false, "signatures only");
	check(reads_own_v5_library(5, 2, g1704), true, "Address Library + StructsPost629 + V5");
	if (failures) {
		return 1;
	}
	std::printf("loadrules_test: 9 checks passed\n");
	return 0;
}
