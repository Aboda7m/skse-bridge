// Small load decisions taken from a plugin's SKSEPlugin_Version data (main.cpp plan_for).
// Pure logic (no Windows headers), so tests/ builds and checks it natively.
#pragma once

#include <cstdint>

namespace bridge
{
	// True when the plugin itself declares that it reads the 1.7.x (format 5) Address Library: Address Library
	// independence plus the AddressLibraryV5 bit SKSE 2.3 checks (CommonLibSSE-NG 9955ae3 and later set it). On a game
	// from 1.7.99 on such a plugin finds its own IDs; translating it as a 1.6.1170 plugin would make it pick 1.6 IDs
	// and 1.6 structure layouts instead. game = major, minor, patch, build.
	[[nodiscard]] bool reads_own_v5_library(std::uint32_t versionIndependence, std::uint32_t versionIndependenceEx, const std::uint16_t (&game)[4]);
}
