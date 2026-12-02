// x86-64 instruction length decoder (lengths only, no operands). No Windows headers: also built by tests/.
//
// Used by the patch guard to find instruction boundaries inside game functions. Covers legacy prefixes, REX,
// the one-byte, 0F, 0F 38 and 0F 3A maps, VEX (C4/C5) and EVEX (62). Returns 0 for anything it does not know
// or that does not fit in `avail` bytes; callers must treat 0 as "cannot verify", never as a length.
// Checked against Capstone on every .pdata function of SkyrimSE.exe 1.6.1170 and 1.7.104 (tests/README.md).
#pragma once

#include <cstddef>
#include <cstdint>

namespace bridge
{
	[[nodiscard]] std::size_t insn_length(const std::uint8_t* p, std::size_t avail) noexcept;
}
