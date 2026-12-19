// Built-in Address Library remaps: IDs a function lost in a game update, paired with the ID it has after it.
// Pure data and logic (no Windows headers), so tests/ builds and checks it natively; idtable.cpp known_remaps()
// and main.cpp (matched pairs) are the only users in the DLL.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace bridge
{
	using RuntimeParts = std::uint16_t[4];  // major, minor, patch, build (as Version::v)

	// Old -> new ID pairs for a plugin built for `plugin` running on `game`. Forward when the plugin is from before an
	// update's boundary and the game from it on; the pairs reversed for the opposite direction; none otherwise.
	// Nothing for 1.5.x on either side (different ID numbering).
	[[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint64_t>> known_remap_pairs(const RuntimeParts& plugin, const RuntimeParts& game);

	// Pairs from tools/idmatch (code matching of the 1.6.1170 and 1.7.104 executables), same direction rule, for the 1.7.99
	// boundary only. Evidence, not verification: callers keep them apart from known_remap_pairs() so they can be switched
	// off ([Translate] matched_remaps) and named in the log. Pairs that touch an ID of a verified pair are left out.
	[[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint64_t>> matched_remap_pairs(const RuntimeParts& plugin, const RuntimeParts& game);

	// The generated table as written (old 1.6.x ID -> new 1.7.x ID), for the tests.
	[[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint64_t>> matched_remap_table();
}
