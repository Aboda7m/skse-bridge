#include "insnlen.h"

namespace bridge
{
	namespace
	{
		// One-byte opcode map, 64-bit mode. Low nibble of the entry = immediate kind, 0x10 = has ModRM, 0x80 = invalid.
		enum : std::uint8_t
		{
			kNone = 0,
			kI8 = 1,     // imm8 / rel8
			kIz = 2,     // imm16 with 66, else imm32
			kI16 = 3,    // imm16
			kIv = 4,     // B8+r: imm64 with REX.W, imm16 with 66, else imm32
			kMoffs = 5,  // A0-A3: 8-byte offset (4 with 67)
			kI16I8 = 6,  // ENTER
			kRel32 = 7,  // always 4 bytes in 64-bit mode
			kGrp3 = 8,   // F6/F7: immediate only for /0 and /1
			kM = 0x10,
			kBad = 0x80,
		};

		constexpr std::uint8_t M = kM, X = kBad;

		constexpr std::uint8_t kOne[256] = {
			// 00
			M, M, M, M, kI8, kIz, X, X, M, M, M, M, kI8, kIz, X, X /*0F: escape, handled*/,
			// 10
			M, M, M, M, kI8, kIz, X, X, M, M, M, M, kI8, kIz, X, X,
			// 20
			M, M, M, M, kI8, kIz, X /*26 prefix*/, X, M, M, M, M, kI8, kIz, X /*2E prefix*/, X,
			// 30
			M, M, M, M, kI8, kIz, X /*36 prefix*/, X, M, M, M, M, kI8, kIz, X /*3E prefix*/, X,
			// 40 (REX: handled as prefixes)
			X, X, X, X, X, X, X, X, X, X, X, X, X, X, X, X,
			// 50
			0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
			// 60
			X, X, X /*62 EVEX*/, M, X /*64*/, X /*65*/, X /*66*/, X /*67*/, kIz, M | kIz, kI8, M | kI8, 0, 0, 0, 0,
			// 70
			kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8,
			// 80
			M | kI8, M | kIz, X, M | kI8, M, M, M, M, M, M, M, M, M, M, M, M,
			// 90
			0, 0, 0, 0, 0, 0, 0, 0, 0, 0, X, 0, 0, 0, 0, 0,
			// A0
			kMoffs, kMoffs, kMoffs, kMoffs, 0, 0, 0, 0, kI8, kIz, 0, 0, 0, 0, 0, 0,
			// B0
			kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kIv, kIv, kIv, kIv, kIv, kIv, kIv, kIv,
			// C0
			M | kI8, M | kI8, kI16, 0, X /*C4 VEX*/, X /*C5 VEX*/, M | kI8, M | kIz, kI16I8, 0, kI16, 0, 0, kI8, X, 0,
			// D0
			M, M, M, M, X, X, X, 0, M, M, M, M, M, M, M, M,
			// E0
			kI8, kI8, kI8, kI8, kI8, kI8, kI8, kI8, kRel32, kRel32, X, kI8, 0, 0, 0, 0,
			// F0
			X /*F0 prefix*/, 0, X /*F2*/, X /*F3*/, 0, 0, M | kGrp3, M | kGrp3, 0, 0, 0, 0, 0, 0, M, M,
		};

		// 0F map: does the opcode take a ModRM byte, and an immediate?
		std::uint8_t two_byte(std::uint8_t op) noexcept
		{
			if (op >= 0x80 && op <= 0x8F) {
				return kRel32;  // jcc rel32
			}
			switch (op) {
			case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0B: case 0x0E:
			case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x37:
			case 0x77: case 0xA0: case 0xA1: case 0xA2: case 0xA8: case 0xA9: case 0xAA:
			case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF:
				return kNone;
			case 0x70: case 0x71: case 0x72: case 0x73: case 0xA4: case 0xAC: case 0xBA:
			case 0xC2: case 0xC4: case 0xC5: case 0xC6:
				return M | kI8;
			case 0x04: case 0x0A: case 0x0C: case 0x24: case 0x25: case 0x26: case 0x27: case 0x36:
			case 0x39: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F:
			case 0x7A: case 0x7B: case 0xA6: case 0xA7:
				return X;
			default:
				return M;
			}
		}

		// Bytes taken by ModRM + SIB + displacement starting at p, or 0 if they do not fit.
		std::size_t modrm_len(const std::uint8_t* p, std::size_t avail) noexcept
		{
			if (avail < 1) {
				return 0;
			}
			const std::uint8_t modrm = p[0];
			const int          mod = modrm >> 6, rm = modrm & 7;
			std::size_t        n = 1;
			if (mod == 3) {
				return n;
			}
			int base = rm;
			if (rm == 4) {
				if (avail < 2) {
					return 0;
				}
				base = p[1] & 7;
				++n;
			}
			if (mod == 1) {
				n += 1;
			} else if (mod == 2 || (mod == 0 && base == 5)) {
				n += 4;
			}
			return n <= avail ? n : 0;
		}

		std::size_t imm_len(std::uint8_t kind, bool opsize16, bool rexW, bool addr32, std::uint8_t modrm) noexcept
		{
			switch (kind & 0x0F) {
			case kI8: return 1;
			case kIz: return (opsize16 && !rexW) ? 2 : 4;
			case kI16: return 2;
			case kIv: return rexW ? 8 : (opsize16 ? 2 : 4);
			case kMoffs: return addr32 ? 4 : 8;
			case kI16I8: return 3;
			case kRel32: return 4;
			case kGrp3: return ((modrm >> 3) & 7) <= 1 ? ((kind & 0x40) ? 1 : ((opsize16 && !rexW) ? 2 : 4)) : 0;
			default: return 0;
			}
		}
	}

	std::size_t insn_length(const std::uint8_t* p, std::size_t avail) noexcept
	{
		if (!p || !avail) {
			return 0;
		}
		constexpr std::size_t kMax = 15;
		if (avail > kMax) {
			avail = kMax;
		}
		std::size_t i = 0;
		bool        opsize16 = false, addr32 = false, rexW = false;

		// Legacy prefixes.
		for (; i < avail; ++i) {
			const std::uint8_t b = p[i];
			if (b == 0x66) {
				opsize16 = true;
			} else if (b == 0x67) {
				addr32 = true;
			} else if (b != 0xF0 && b != 0xF2 && b != 0xF3 && b != 0x2E && b != 0x36 && b != 0x3E && b != 0x26 && b != 0x64 && b != 0x65) {
				break;
			}
		}
		if (i >= avail) {
			return 0;
		}

		std::uint8_t kind = 0;
		std::uint8_t op = p[i];

		if (op == 0xC4 || op == 0xC5 || op == 0x62) {
			// VEX / EVEX. In 64-bit mode these bytes are always the prefix forms.
			std::size_t  hdr;
			std::uint8_t map;
			if (op == 0xC5) {
				hdr = 2;
				map = 1;
			} else if (op == 0xC4) {
				hdr = 3;
				if (i + 1 >= avail) {
					return 0;
				}
				map = p[i + 1] & 0x1F;
			} else {
				hdr = 4;
				if (i + 1 >= avail) {
					return 0;
				}
				map = p[i + 1] & 0x07;
			}
			if (i + hdr >= avail) {
				return 0;
			}
			op = p[i + hdr];
			i += hdr + 1;
			if (map == 1) {
				if (op == 0x77) {
					return i;  // vzeroupper / vzeroall
				}
				kind = (op == 0x70 || op == 0x71 || op == 0x72 || op == 0x73 || op == 0xC2 || op == 0xC4 || op == 0xC5 || op == 0xC6) ? (M | kI8) : M;
			} else if (map == 2) {
				kind = M;
			} else if (map == 3) {
				kind = M | kI8;
			} else {
				return 0;
			}
		} else {
			if ((op & 0xF0) == 0x40) {
				rexW = (op & 0x08) != 0;
				if (++i >= avail) {
					return 0;
				}
				op = p[i];
			}
			++i;
			if (op == 0x0F) {
				if (i >= avail) {
					return 0;
				}
				op = p[i++];
				if (op == 0x38) {
					if (i >= avail) {
						return 0;
					}
					++i;
					kind = M;
				} else if (op == 0x3A) {
					if (i >= avail) {
						return 0;
					}
					++i;
					kind = M | kI8;
				} else if (op == 0x0F) {
					kind = M | kI8;  // 3DNow!: suffix byte after the operand
				} else {
					kind = two_byte(op);
				}
			} else {
				kind = kOne[op];
				if (op == 0xF6) {
					kind |= 0x40;  // group 3 byte form: imm8
				}
			}
		}

		if (kind & kBad) {
			return 0;
		}
		std::uint8_t modrm = 0;
		if (kind & kM) {
			const std::size_t m = modrm_len(p + i, avail - i);
			if (!m) {
				return 0;
			}
			modrm = p[i];
			i += m;
		}
		i += imm_len(kind, opsize16, rexW, addr32, modrm);
		return i <= avail ? i : 0;
	}
}
