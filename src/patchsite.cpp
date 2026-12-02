#include "patchsite.h"

#include "insnlen.h"

namespace bridge
{
	namespace
	{
		// The single instruction an n-byte hook normally replaces, validated with its decoded length.
		const char* hook_kind(const std::uint8_t* b, std::size_t len, std::size_t n) noexcept
		{
			if (len != n) {
				return nullptr;
			}
			if (n == 5 && (b[0] == 0xE8 || b[0] == 0xE9)) {
				return "call/jmp rel32";
			}
			if (n == 6 && b[0] == 0xFF && (b[1] == 0x15 || b[1] == 0x25)) {
				return "call/jmp [rip+disp32]";
			}
			if (n == 6 && b[0] == 0xFF && b[1] >= 0x90 && b[1] <= 0x97 && b[1] != 0x94) {
				return "virtual call [reg+disp32]";
			}
			if (n == 6 && b[0] == 0x0F && b[1] >= 0x80 && b[1] <= 0x8F) {
				return "conditional jump rel32";
			}
			if (n == 2 && ((b[0] >= 0x70 && b[0] <= 0x7F) || b[0] == 0xEB)) {
				return "short jump";
			}
			return nullptr;
		}
	}

	SiteInfo analyze_site(const std::uint8_t* code, std::size_t avail, std::size_t delta, std::size_t n, std::size_t limit) noexcept
	{
		SiteInfo r;
		if (!code || !n || delta > avail || n > avail - delta) {
			return r;  // undecodable: the bytes are not all there
		}
		if (limit && (delta >= limit || n > limit - delta)) {
			r.shape = SiteShape::crossesLimit;
			return r;
		}
		// Linear sweep from the anchor to the instruction that contains the first written byte.
		std::size_t pos = 0, len = 0;
		while (pos <= delta) {
			len = insn_length(code + pos, avail - pos);
			if (!len) {
				return r;
			}
			if (pos + len > delta) {
				break;
			}
			pos += len;
		}
		r.insnStart = pos;
		r.insnLen = len;
		if (pos != delta) {
			r.shape = SiteShape::midInstruction;
			return r;
		}
		if (const char* k = hook_kind(code + pos, len, n)) {
			r.shape = SiteShape::hook;
			r.hookKind = k;
			return r;
		}
		if (n < len) {
			r.shape = SiteShape::insideFirst;
			return r;
		}
		// Walk the instructions the write covers.
		std::size_t end = pos + len;
		while (end < delta + n) {
			const std::size_t l = insn_length(code + end, avail - end);
			if (!l) {
				r.shape = SiteShape::undecodable;
				return r;
			}
			end += l;
		}
		r.shape = end == delta + n ? SiteShape::wholeInsns : SiteShape::tornTail;
		return r;
	}

	SiteVerdict judge_site(const SiteInfo& s, bool spanSame) noexcept
	{
		switch (s.shape) {
		case SiteShape::hook:
			// The instruction the hook replaces is there. With a changed span the function was recompiled,
			// so it may be a different call: allowed, warned.
			return spanSame ? SiteVerdict::ok : SiteVerdict::warn;
		case SiteShape::wholeInsns:
		case SiteShape::insideFirst:
		case SiteShape::tornTail:
			// Starts on an instruction boundary but is not a recognisable hook: the bytes written were chosen
			// for the plugin's runtime and cannot be checked here. Tolerated only while nothing says the
			// function changed.
			return spanSame ? SiteVerdict::warn : SiteVerdict::block;
		case SiteShape::midInstruction:
		case SiteShape::crossesLimit:
		case SiteShape::undecodable:
		default:
			return SiteVerdict::block;  // fail closed: never allowed on the strength of an equal span
		}
	}

	const char* site_shape_name(SiteShape s) noexcept
	{
		switch (s) {
		case SiteShape::undecodable: return "undecodable";
		case SiteShape::crossesLimit: return "crossesLimit";
		case SiteShape::midInstruction: return "midInstruction";
		case SiteShape::hook: return "hook";
		case SiteShape::wholeInsns: return "wholeInsns";
		case SiteShape::insideFirst: return "insideFirst";
		case SiteShape::tornTail: return "tornTail";
		}
		return "?";
	}
}
