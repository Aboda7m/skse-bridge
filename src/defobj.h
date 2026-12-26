// The default object table (BGSDefaultObjectManager) in a plugin's own layout.
// Pure logic on memory: no Windows headers, so tests/ builds and runs it natively. Windows side: defobj_win.cpp.
//
// Problem: CommonLib reads default forms inline, by a compiled-in index ("the dragon keyword is entry 201"). 1.7.99 added
// 6 entries in the middle: `Help Manual NX` at 188 and five help entries at 264-268. A 1.6 plugin that reads entry 201 on
// 1.7 gets another form, without any error.
//
// What this does: the plugin gets the manager only by calling BGSDefaultObjectManager::GetSingleton (ID 13894), which the
// bridge answers. It returns a copy of the manager in the plugin's layout, brought up to date at every call. An entry the
// plugin writes is written to the game's table at the next sync.
//
// Layout, from both executables [Verified]: a TESForm (0x20 bytes), then N form pointers, then N bool "is set" flags. The
// constructor clears 9 * N bytes: 0xCDE = 366 entries in 1.6.1170, 0xD14 = 372 in 1.7.104. The engine's name table of 1.7.104
// is that of 1.6.1170 with the 6 entries above added; all 366 old names are found where to17() says.
// Before 1.6.1130 the table had 364 entries: two Creation Club help entries came in front of the last one, `Mods Help
// FormList` (CommonLibSSE-NG BGSDefaultObjectManager.h) [Assumption for the version limit].
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace bridge::defobj
{
	constexpr std::size_t kHeader = 0x20;
	constexpr unsigned    kMaxEntries = 372;

	[[nodiscard]] unsigned    entries(const std::uint16_t (&version)[4]) noexcept;
	[[nodiscard]] std::size_t bytes(unsigned entries) noexcept;  // of the object, without tail padding

	[[nodiscard]] int to17(unsigned index16) noexcept;    // where an entry of 1.6 is in 1.7
	[[nodiscard]] int from17(unsigned index17) noexcept;  // the reverse; -1 for an entry 1.7.99 added

	// Where entry `index` of a table with `from` entries is in one with `to` entries; -1 when it is not there.
	[[nodiscard]] int map(unsigned index, unsigned from, unsigned to) noexcept;

	class Mirror
	{
	public:
		// Entry counts of the plugin's and the game's runtime. One of them has the 1.7 table and the other does not.
		Mirror(unsigned plugin, unsigned game);

		// Brings `copy` (plugin layout, zero before the first call) in line with `game` (the game's object). An entry of the copy
		// changed since the last call was written by the plugin: it goes to the game. Returns how many entries that were.
		unsigned sync(std::uint8_t* game, std::uint8_t* copy);

		[[nodiscard]] unsigned plugin_entries() const noexcept { return plugin_; }

	private:
		unsigned                   plugin_, game_;
		std::vector<std::uint64_t> forms_;  // the copy as the last sync left it
		std::vector<std::uint8_t>  flags_;
	};
}
