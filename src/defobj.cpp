#include "defobj.h"

#include <cstring>

namespace bridge::defobj
{
	unsigned entries(const std::uint16_t (&v)[4]) noexcept
	{
		const auto at_least = [&](unsigned minor, unsigned patch) { return v[0] > 1 || (v[0] == 1 && (v[1] > minor || (v[1] == minor && v[2] >= patch))); };
		return at_least(7, 99) ? 372 : (at_least(6, 1130) ? 366 : 364);
	}

	std::size_t bytes(unsigned n) noexcept { return kHeader + 9 * std::size_t{ n }; }

	int to17(unsigned i) noexcept { return static_cast<int>(i + (i >= 188 ? 1 : 0) + (i >= 263 ? 5 : 0)); }

	int from17(unsigned i) noexcept
	{
		if (i == 188 || (i >= 264 && i <= 268)) {
			return -1;
		}
		return static_cast<int>(i - (i > 188 ? 1 : 0) - (i > 268 ? 5 : 0));
	}

	int map(unsigned i, unsigned from, unsigned to) noexcept
	{
		// Through the 366-entry numbering.
		const int mid = from == 372 ? from17(i) : (from == 364 && i == 363 ? 365 : static_cast<int>(i));
		if (mid < 0 || i >= from) {
			return -1;
		}
		if (to == 364) {
			return mid == 365 ? 363 : (mid >= 363 ? -1 : mid);
		}
		return to == 372 ? to17(static_cast<unsigned>(mid)) : mid;
	}

	Mirror::Mirror(unsigned plugin, unsigned game) :
		plugin_(plugin), game_(game), forms_(plugin, 0), flags_(plugin, 0)
	{}

	unsigned Mirror::sync(std::uint8_t* game, std::uint8_t* copy)
	{
		if (std::memcmp(copy, game, kHeader) != 0) {
			std::memcpy(copy, game, kHeader);
		}
		unsigned written = 0;
		for (unsigned i = 0; i < plugin_; ++i) {
			const int g = map(i, plugin_, game_);
			if (g < 0) {
				continue;  // this game has no such entry: it stays "not set"
			}
			std::uint8_t* const gameForm = game + kHeader + 8 * static_cast<std::size_t>(g);
			std::uint8_t* const gameFlag = game + kHeader + 8 * std::size_t{ game_ } + g;
			std::uint8_t* const copyForm = copy + kHeader + 8 * std::size_t{ i };
			std::uint8_t* const copyFlag = copy + kHeader + 8 * std::size_t{ plugin_ } + i;
			std::uint64_t       form = 0, now = 0;
			std::memcpy(&form, copyForm, 8);
			const std::uint8_t flag = *copyFlag;
			if (form != forms_[i] || flag != flags_[i]) {
				++written;
				if (form != forms_[i]) {
					std::memcpy(gameForm, &form, 8);
				}
				if (flag != flags_[i]) {
					*gameFlag = flag;
				}
			}
			// Written only when different: other threads read the copy meanwhile.
			std::memcpy(&now, gameForm, 8);
			if (now != form) {
				std::memcpy(copyForm, &now, 8);
			}
			if (*gameFlag != flag) {
				*copyFlag = *gameFlag;
			}
			forms_[i] = now;
			flags_[i] = *gameFlag;
		}
		return written;
	}
}
