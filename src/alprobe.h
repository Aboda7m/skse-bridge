// Which Address Library file formats a plugin's own loader accepts, read from its machine code.
// Pure logic (no Windows headers): tests/ builds it natively and runs it on real plugin DLLs.
//
// Why this decides 1.7 support: Skyrim 1.7.x ships its Address Library as format 5; 1.6 used format 2 (AE) and
// 1.5 format 1 (SE). A CommonLib loader that never accepts format 5 cannot resolve any ID on 1.7: it either opens
// versionlib-1-7-x.bin and stops at "Unsupported address library format", or (older NG, which classes 1.7 as SE)
// looks for version-1-7-x.bin and stops at "failed to open address library file" (DynamicStealingBlockingSKSE).
//
// How: CommonLib (Ryan's, NG and its forks) reports a wrong header with "Unsupported address library format".
// The function that references that message is the header check; it and its callers (two levels) hold the
// comparison of the header's format field. Every loader that reads format 5 compares against 5 there, directly
// (cmp r32, 5) or as a chain (sub 1 / sub 1 / cmp 3, MSVC's switch over 1, 2, 5), or passes 5 as the expected
// format. Checked on MCM Helper 1.6.2 (format 2 only) and 1.6.3 (1, 2, 5), ActorValueGenerator and SlaveTatsNG
// (IDDB loader: 1, 2, 5), DynamicStealingBlockingSKSE, BruiserHandToHand and ImprovedCameraSE (old loader: the
// format passed in is 1 or 2).
#pragma once

#include "idscan.h"

#include <cstdint>
#include <string>
#include <vector>

namespace bridge::alprobe
{
	enum class Verdict
	{
		notFound,      // no CommonLib-style loader message: another loader, or no Address Library at all
		inconclusive,  // a loader is there but its format check could not be isolated (shared message, many callers)
		readsV5,       // the format check accepts 5: the loader reads the 1.7 Address Library
		noV5,          // the format check never accepts 5: the loader cannot read the 1.7 Address Library
	};

	struct Result
	{
		Verdict                    verdict{ Verdict::notFound };
		std::vector<int>           formats;    // small values (1..6) the format check compares with, sorted
		std::uint32_t              checkRva{ 0 };  // start of the function that reports the wrong format
		std::string                why;        // one line for the log / details
	};

	[[nodiscard]] Result probe(const idscan::Image& img);
	[[nodiscard]] const char* verdict_name(Verdict v) noexcept;
}
