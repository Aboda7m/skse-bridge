// What SKSE-Bridge has seen plugins do when SKSE loaded them directly, kept between game sessions.
// Pure logic (no Windows headers): tests/ builds it natively. observe.cpp writes the records in the game;
// placecheck.cpp and SKSE-Bridge-Mover.exe read them.
//
// Why: whether a plugin in Data\SKSE\Plugins works on the running game cannot be read from the DLL with certainty
// (CommonLib loader markers and code analysis both gave wrong advice on real plugins). What the game did is certain:
//   ran      the DLL was loaded by SKSE and the session reached the main menu (kDataLoaded) with it loaded
//   message  a message box was shown from the DLL's code (CommonLib's report_and_fail shows one, then ends the game)
// A record is for one file (name, PE TimeDateStamp, file size) on one game version; another build of the plugin or
// another game version has no record. The newest record of a file wins: a plugin that showed a message and later ran
// through startup counts as ran.
//
// File: <SKSE log folder>\SKSE-Bridge-observed.txt, one record per line, fields separated by '|':
//   v1|ran|<game, packed hex>|<file name>|<TimeDateStamp hex>|<size>|<unix time>
//   v1|message|<game>|<file name>|<TimeDateStamp hex>|<size>|<unix time>|<text, with \n \r | \ escaped>
//   v1|message-nolib|...   the same, shown while no Address Library file for the game was installed
#pragma once

#include "placement.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bridge::evidence
{
	inline constexpr wchar_t kFileName[] = L"SKSE-Bridge-observed.txt";

	enum class Kind
	{
		none,
		ran,
		message,
	};

	struct Record
	{
		Kind          kind{ Kind::none };
		std::uint32_t game{ 0 };   // packed like SKSE (placement::pack)
		std::string   file;        // DLL file name, as found
		std::uint32_t stamp{ 0 };  // PE TimeDateStamp
		std::uint64_t size{ 0 };   // file size in bytes
		std::uint64_t when{ 0 };   // unix time
		std::string   text;        // message: the box's caption and text
		bool          libraryMissing{ false };  // message: no Address Library file for this game was installed at that moment,
		                                        // so an Address Library error says nothing about the plugin ("message-nolib")
	};

	[[nodiscard]] std::string line(const Record& r);             // one record, without line end
	[[nodiscard]] std::vector<Record> parse(std::string_view text);  // unknown or damaged lines are skipped

	// The newest record of that file (name compared without case) on that game; kind none when there is none.
	[[nodiscard]] Record lookup(const std::vector<Record>& all, std::string_view file, std::uint32_t stamp, std::uint64_t size, std::uint32_t game);

	// Whether a message is the plugin's Address Library / runtime detection failing, which hosting it in Legacy
	// addresses. Any other message (a missing requirement, a plugin's own warning) is not a reason to move it.
	[[nodiscard]] bool address_library_error(std::string_view text);

	// The record as placement::decide takes it.
	[[nodiscard]] placement::Observed observed(const Record& r);

	// At most `keep` newest records, one per (file, stamp, size, game); for rewriting the file when it grows.
	[[nodiscard]] std::vector<Record> compact(const std::vector<Record>& all, std::size_t keep = 2000);

	[[nodiscard]] std::string date(std::uint64_t when);  // "2026-12-23" (UTC); "" for 0
}
