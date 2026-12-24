// Address Library file, format 2, written from a table. No Windows headers: also built by tests/.
//
// Some plugins read Data\SKSE\Plugins\versionlib-<version>.bin themselves (meh321's versionlibdb.h, or a reader of
// their own) instead of asking for the shared mapping CommonLibSSE-NG uses. The bridge cannot answer a mapping for them.
// It writes its translated table (the plugin's IDs with this game's offsets) as a file in the same format and hands the
// plugin that file when it opens the library of its own runtime (interpose.cpp). Format: tools/compare_address_library.py.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bridge::libfile
{
	struct Row
	{
		std::uint64_t id, offset;
	};

	// rows: sorted by ID, IDs unique. version: the runtime the file says it is for.
	[[nodiscard]] std::vector<std::uint8_t> encode(const std::vector<Row>& rows, const std::uint16_t version[4], const char* moduleName = "SkyrimSE.exe");
	// The reader every format 2 consumer implements. For the self-check after writing, and for tests.
	[[nodiscard]] bool decode(const std::uint8_t* data, std::size_t size, std::vector<Row>& rows, std::uint16_t version[4], std::string& moduleName,
		std::string& error);

	[[nodiscard]] std::string file_name(const std::uint16_t version[4]);  // "versionlib-1-6-1170-0.bin"
	// Does `path` (any folder, either slash, any letter case) name that file?
	[[nodiscard]] bool names_file(const char* path, const std::string& fileName) noexcept;
	[[nodiscard]] bool names_file(const wchar_t* path, const std::string& fileName) noexcept;
}
