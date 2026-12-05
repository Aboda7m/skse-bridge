#include "remaps.h"

namespace bridge
{
	namespace
	{
		struct Update
		{
			std::uint16_t                                          boundary[4];
			std::vector<std::pair<std::uint64_t, std::uint64_t>> pairs;  // old ID (before) -> new ID (from the boundary on)
		};

		bool less(const RuntimeParts& a, const std::uint16_t (&b)[4])
		{
			for (int i = 0; i < 4; ++i) {
				if (a[i] != b[i]) {
					return a[i] < b[i];
				}
			}
			return false;
		}

		const std::vector<Update>& updates()
		{
			static const std::vector<Update> k = {
				// CommonLibSSE-NG 539d4ce AE_CHECK(SKSE::RUNTIME_SSE_1_6_1130, old, new) call sites [Verified]
				{ { 1, 6, 1130, 0 }, {
					{ 21890, 441582 },
					{ 69188, 443410 },   // BSScaleformTranslator::GetCachedString (src/RE/B/BSScaleformTranslator.cpp:9)
					{ 405935, 504099 },
				} },
				// 1.7.99. Each old ID exists in the 1.6.x libraries and not in 1.7.99/1.7.104; each new ID the reverse
				// (Address Library v13; tests/real_remaps.py checks it on the files).
				{ { 1, 7, 99, 0 }, {
					// CommonLibSSE-NG 9955ae3 AE_CHECK(SKSE::RUNTIME_SSE_1_7_99, old, new) call sites [Verified]
					{ 47286, 523983 },  // CombatUtilities GetAngleToProjectedTarget  (include/RE/C/CombatUtilities.h:15)
					{ 82331, 524270 },  // BSScaleformManager::IsValidName            (src/RE/B/BSScaleformManager.cpp:21)
					{ 77235, 524254 },  // BSGraphics::Renderer::RequestWindowResize  (src/RE/R/Renderer.cpp:112)
					{ 13358, 523463 },  // TES::GetWaterHeight                        (src/RE/T/TES.cpp:209)
					// SSE Engine Fixes 1.7.99 port (aers/EngineFixesSkyrim64 9cbcdc6 -> eccbc69) (docs/research/1.7-transition, R1) [Verified]
					{ 107551, 527785 },
					// Used by ItemPropertyManipulator 0.5.2 (tester report 2026-12-05). 523540 is the only new ID between the
					// surviving neighbours 19274 and 19276 in 1.7.104, and its 32 bytes of code equal those of 19275 in 1.6.1170
					// except the 4-byte displacement of one RIP-relative lea (the data it points at moved). tests/real_remaps.py
					// compares both executables. [Verified]
					{ 19275, 523540 },
				} },
			};
			return k;
		}
	}

	std::vector<std::pair<std::uint64_t, std::uint64_t>> known_remap_pairs(const RuntimeParts& plugin, const RuntimeParts& game)
	{
		std::vector<std::pair<std::uint64_t, std::uint64_t>> out;
		if (plugin[0] != 1 || plugin[1] < 6 || game[0] != 1 || game[1] < 6) {
			return out;  // Address Library IDs of 1.5.x use a different numbering
		}
		for (const auto& u : updates()) {
			const bool forward = less(plugin, u.boundary) && !less(game, u.boundary);
			const bool reverse = less(game, u.boundary) && !less(plugin, u.boundary);
			for (const auto& [o, n] : u.pairs) {
				if (forward) {
					out.emplace_back(o, n);
				} else if (reverse) {
					out.emplace_back(n, o);
				}
			}
		}
		return out;
	}
}
