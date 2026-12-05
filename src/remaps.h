// Built-in Address Library remaps: IDs a function lost in a game update, paired with the ID it has after it.
// Pure data and logic (no Windows headers), so tests/ builds and checks it natively; idtable.cpp known_remaps()
// is the only user in the DLL.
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
}
