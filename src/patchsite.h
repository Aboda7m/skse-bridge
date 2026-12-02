// Structural check of one write into game code, for the patch guard (patchaudit.cpp).
// Pure logic on a byte buffer: no Windows headers, so tests/ builds and runs it natively.
//
// What it can establish: where the instruction boundaries of the *running* game are, and whether the bytes a
// plugin is about to overwrite are whole instructions of the kind such a write normally replaces.
// What it cannot establish: that the code is the same as in the runtime the plugin was built for. The bridge
// only has the running exe. An offset that still lands on a call can be a call to something else.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace bridge
{
	enum class SiteShape
	{
		undecodable,     // the bytes between the anchor and the end of the write could not be decoded
		crossesLimit,    // the write runs past the end of the function's region
		midInstruction,  // the write starts inside an instruction
		hook,            // starts on a boundary; exactly one instruction of the kind an n-byte hook replaces
		wholeInsns,      // starts and ends on boundaries (one or more whole instructions), not a hook shape
		insideFirst,     // starts on a boundary and stays inside that one instruction (opcode/operand patch)
		tornTail,        // starts on a boundary, ends inside a later instruction
	};

	struct SiteInfo
	{
		SiteShape   shape{ SiteShape::undecodable };
		std::size_t insnStart{ 0 };  // offset (from the anchor) of the instruction containing the first written byte
		std::size_t insnLen{ 0 };    // its length, 0 if unknown
		const char* hookKind{ nullptr };  // for SiteShape::hook
	};

	// code/avail: bytes starting at an instruction boundary at or before the site (a function start).
	// delta: offset of the first written byte from that anchor. n: bytes written.
	// limit: bytes from the anchor that belong to this function's region (0 = unknown, not checked).
	[[nodiscard]] SiteInfo analyze_site(const std::uint8_t* code, std::size_t avail, std::size_t delta, std::size_t n, std::size_t limit) noexcept;

	enum class SiteVerdict
	{
		ok,
		warn,
		block
	};

	// Verdict for an in-function write (delta > 0) by a plugin built for another runtime.
	// spanSame: the Address Library span of the function is the same in the plugin's runtime and now
	// (weak evidence that the function was not recompiled; never sufficient on its own).
	[[nodiscard]] SiteVerdict judge_site(const SiteInfo& s, bool spanSame) noexcept;

	[[nodiscard]] const char* site_shape_name(SiteShape s) noexcept;
}
