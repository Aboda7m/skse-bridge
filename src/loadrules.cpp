#include "loadrules.h"

namespace bridge
{
	bool reads_own_v5_library(std::uint32_t versionIndependence, std::uint32_t versionIndependenceEx, const std::uint16_t (&game)[4])
	{
		constexpr std::uint32_t kAddressLibrary = 1u << 0;  // kVersionIndependent_AddressLibraryPostAE
		constexpr std::uint32_t kV5 = 1u << 1;              // kVersionIndependentEx_AddressLibraryV5
		const bool game17 = game[0] > 1 || (game[0] == 1 && (game[1] > 7 || (game[1] == 7 && game[2] >= 99)));
		return game17 && (versionIndependence & kAddressLibrary) && (versionIndependenceEx & kV5);
	}
}
