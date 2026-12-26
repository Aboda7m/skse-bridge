#include "shadowlogic.h"

#include "insnlen.h"

#include <algorithm>

namespace bridge::shadow
{
	namespace
	{
		constexpr unsigned bit(int r) { return 1u << r; }
		constexpr int      kRax = 0, kRdx = 2;
		// How far past the last plugin-layout base an interior pointer still counts as inside it (BSTEventSource<T>,
		// the usual last base of these classes, is 0x58 bytes).
		constexpr std::uint64_t kLastBaseReach = 0x60;

		// 1-byte opcodes "op r, r/m": the register operand is the destination.
		bool load_1byte(std::uint8_t op)
		{
			switch (op) {
			case 0x02: case 0x03: case 0x0A: case 0x0B: case 0x12: case 0x13: case 0x1A: case 0x1B:
			case 0x22: case 0x23: case 0x2A: case 0x2B: case 0x32: case 0x33:
			case 0x63: case 0x69: case 0x6B: case 0x8A: case 0x8B:
				return true;
			default:
				return false;
			}
		}
		// 1-byte opcodes "op r/m, r": the register is written to memory (or combined into it).
		bool store_1byte(std::uint8_t op)
		{
			switch (op) {
			case 0x00: case 0x01: case 0x08: case 0x09: case 0x10: case 0x11: case 0x18: case 0x19:
			case 0x20: case 0x21: case 0x28: case 0x29: case 0x30: case 0x31: case 0x88: case 0x89:
				return true;
			default:
				return false;
			}
		}
		// 1-byte opcodes that read the register operand only (cmp, test, bt is 0F): nothing written.
		bool read_1byte(std::uint8_t op) { return op == 0x38 || op == 0x39 || op == 0x3A || op == 0x3B || op == 0x84 || op == 0x85; }
	}

	Insn decode(const std::uint8_t* ip, std::size_t avail) noexcept
	{
		Insn d;
		d.len = insn_length(ip, avail);
		if (!d.len) {
			return d;
		}
		const std::uint8_t* p = ip;
		const std::uint8_t* end = ip + d.len;
		bool                opsize = false;
		for (; p < end; ++p) {
			const std::uint8_t b = *p;
			if (b == 0xF2 || b == 0xF3) {
				d.rep = true;
				continue;
			}
			if (b == 0x66) {
				opsize = true;
				continue;
			}
			if (b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65 || b == 0x67 || b == 0xF0) {
				continue;
			}
			break;
		}
		std::uint8_t rex = 0;
		if (p < end && (*p & 0xF0) == 0x40) {
			rex = *p++;
		}
		if (p >= end) {
			return d;
		}
		bool rexB = rex & 1, rexX = rex & 2, rexR = rex & 4, rexW = rex & 8;
		int  map = 0;  // 0 = 1-byte, 1 = 0F, 2 = 0F38, 3 = 0F3A, 4 = VEX
		std::uint8_t op = 0;
		if (*p == 0xC5 || *p == 0xC4 || *p == 0x62) {
			if (*p == 0xC5) {
				rexR = !(p[1] & 0x80);
				rexB = rexX = false;
				p += 2;
			} else if (*p == 0xC4) {
				rexR = !(p[1] & 0x80);
				rexX = !(p[1] & 0x40);
				rexB = !(p[1] & 0x20);
				p += 3;
			} else {  // EVEX
				rexR = !(p[1] & 0x80);
				rexX = !(p[1] & 0x40);
				rexB = !(p[1] & 0x20);
				p += 4;
			}
			map = 4;
			op = *p++;
		} else if (*p == 0x0F) {
			++p;
			if (*p == 0x38 || *p == 0x3A) {
				map = *p == 0x38 ? 2 : 3;
				++p;
			} else {
				map = 1;
			}
			op = *p++;
		} else {
			op = *p++;
			if ((op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF)) {
				d.string = true;
				d.ok = true;
				d.base = 6;   // RSI (movs/cmps/lods)
				d.index = 7;  // RDI (movs/cmps/stos/scas)
				if (op == 0xAC || op == 0xAD) {
					d.implicitWrites |= bit(kRax);
				}
				if (op == 0xAA || op == 0xAB || op == 0xAE || op == 0xAF) {
					d.base = -1;  // stos/scas: RDI only
				}
				if (op == 0xAC || op == 0xAD) {
					d.index = -1;  // lods: RSI only
				}
				return d;
			}
			if (op >= 0xA0 && op <= 0xA3) {
				return d;  // moffs: absolute address
			}
		}
		(void)opsize;
		(void)rexW;
		if (p >= end) {
			return d;
		}
		const std::uint8_t modrm = *p++;
		const int          mod = modrm >> 6, rm = modrm & 7, reg = ((modrm >> 3) & 7) | (rexR ? 8 : 0);
		if (mod == 3) {
			return d;  // register operand: no memory access
		}
		if (rm == 4) {
			if (p >= end) {
				return d;
			}
			const std::uint8_t sib = *p++;
			const int          sbase = (sib & 7) | (rexB ? 8 : 0), sidx = ((sib >> 3) & 7) | (rexX ? 8 : 0);
			d.scale = 1 << (sib >> 6);
			d.index = sidx == 4 ? -1 : sidx;
			d.base = ((sib & 7) == 5 && mod == 0) ? -1 : sbase;
		} else if (rm == 5 && mod == 0) {
			return d;  // RIP-relative
		} else {
			d.base = rm | (rexB ? 8 : 0);
		}
		if (mod == 1 && p + 1 <= end) {
			d.disp = static_cast<std::int8_t>(*p);
		} else if ((mod == 2 || (mod == 0 && d.base < 0)) && p + 4 <= end) {
			d.disp = static_cast<std::int32_t>(static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
			                                   (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24));
		}
		d.ok = d.base >= 0 || d.index >= 0;

		// What the instruction does with ModRM.reg (only where it is a general-purpose register).
		if (map == 0) {
			if (load_1byte(op)) {
				d.gpr = reg;
				d.gprWritten = true;
			} else if (store_1byte(op)) {
				d.gpr = reg;
				d.gprStored = true;
			} else if (read_1byte(op)) {
				d.gpr = reg;
			} else if (op == 0x86 || op == 0x87) {  // xchg [m], r
				d.gpr = reg;
				d.gprWritten = d.gprStored = true;
			} else if ((op == 0xF6 || op == 0xF7) && ((modrm >> 3) & 7) >= 4) {  // mul/imul/div/idiv [m]
				d.implicitWrites |= bit(kRax) | bit(kRdx);
			}
		} else if (map == 1) {
			if ((op >= 0x40 && op <= 0x4F) || op == 0xAF || op == 0xB6 || op == 0xB7 || op == 0xBE || op == 0xBF || op == 0xBC || op == 0xBD ||
				op == 0xB8) {
				d.gpr = reg;
				d.gprWritten = true;
			} else if (op == 0xB0 || op == 0xB1) {  // cmpxchg [m], r: RAX implicit
				d.gpr = reg;
				d.gprStored = true;
				d.implicitWrites |= bit(kRax);
			} else if (op == 0xC0 || op == 0xC1) {  // xadd [m], r
				d.gpr = reg;
				d.gprWritten = d.gprStored = true;
			} else if (op == 0xC7 && ((modrm >> 3) & 7) == 1) {  // cmpxchg8b/16b
				d.implicitWrites |= bit(kRax) | bit(kRdx);
			} else if (op == 0xA3 || op == 0xAB || op == 0xB3 || op == 0xBB) {  // bt* [m], r: r is a bit index
				d.gpr = reg;
			} else if (op == 0xA4 || op == 0xA5 || op == 0xAC || op == 0xAD) {  // shld/shrd [m], r
				d.gpr = reg;
				d.gprStored = true;
			} else if (op == 0xC3) {  // movnti [m], r
				d.gpr = reg;
				d.gprStored = true;
			}
		} else if (map == 2) {
			if (op == 0xF0) {  // movbe r, [m]
				d.gpr = reg;
				d.gprWritten = true;
			} else if (op == 0xF1) {  // movbe [m], r
				d.gpr = reg;
				d.gprStored = true;
			}
		}
		// VEX/EVEX and the rest of 0F/0F38/0F3A: ModRM.reg is a vector register or an opcode extension.
		return d;
	}

	Refusal check(const Insn& d, int reg) noexcept
	{
		if (!d.ok || reg < 0 || reg == 4) {
			return Refusal::noRegister;
		}
		if (d.implicitWrites & bit(reg)) {
			return Refusal::implicitWrite;
		}
		if (d.gpr == reg && d.gprWritten && d.gprStored) {
			return Refusal::exchange;
		}
		if (d.gpr == reg && d.gprStored) {
			return Refusal::storesPointer;
		}
		return Refusal::none;
	}

	int pick_sum_reg(const Insn& d, std::uint64_t baseVal, std::uint64_t indexVal, std::uint64_t fault) noexcept
	{
		if (!d.ok || d.string || d.base < 0 || d.index < 0 || d.base == d.index) {
			return -1;
		}
		const std::uint64_t addr = baseVal + indexVal * static_cast<std::uint64_t>(d.scale) + static_cast<std::uint64_t>(d.disp);
		if (addr != fault) {
			return -1;  // the registers do not add up to the faulting address: not understood
		}
		if (check(d, d.base) == Refusal::none) {
			return d.base;
		}
		if (d.scale == 1 && check(d, d.index) == Refusal::none) {
			return d.index;
		}
		return -1;
	}

	const char* refusal_name(Refusal r) noexcept
	{
		switch (r) {
		case Refusal::none: return "none";
		case Refusal::noRegister: return "no register base near the fault (RIP-relative, absolute or unknown form)";
		case Refusal::storesPointer: return "the instruction stores the pointer register itself";
		case Refusal::implicitWrite: return "the instruction implicitly writes the pointer register";
		case Refusal::exchange: return "exchange with the pointer register";
		}
		return "?";
	}

	std::uint64_t restore(const Insn& d, int reg, std::uint64_t orig, std::uint64_t expect, std::uint64_t now) noexcept
	{
		if (d.gpr == reg && d.gprWritten) {
			return now;  // loaded into that register: the new value is data
		}
		return orig + (now - expect);  // unchanged: orig; advanced (string ops): advanced in shadow space
	}

	bool map_offset(const Layout& k, std::uint64_t o, bool plugin17, bool game17, std::uint64_t& out) noexcept
	{
		if (!k.segments.empty() && plugin17 != game17) {
			for (const Segment& s : k.segments) {
				const std::uint64_t from = plugin17 ? s.to17 : s.from16, to = plugin17 ? s.from16 : s.to17;
				if (o >= from && o - from < s.size) {
					out = to + (o - from);
					return !k.span || out < k.span;
				}
			}
			return false;  // a member only the plugin's layout has (padding, or a pool the other runtime lacks)
		}
		if (plugin17 == game17 || o < k.insertAt) {
			out = o;
		} else if (!plugin17) {
			out = o + k.inserted;  // 1.6 plugin on 1.7: everything from insertAt moved up
		} else if (o < k.insertAt + k.inserted) {
			return false;  // 1.7 plugin on 1.6: the inserted member does not exist
		} else {
			out = o - k.inserted;
		}
		return !k.span || out < k.span;
	}

	std::vector<std::uint64_t> plugin_bases(const Layout& k, bool plugin17, bool game17)
	{
		std::vector<std::uint64_t> out;
		if (!k.segments.empty()) {
			return { 0 };  // no base subobjects
		}
		for (const auto g : k.gameBases) {
			if (plugin17 == game17 || g < k.insertAt) {
				out.push_back(g);
			} else if (game17) {  // game 1.7, plugin 1.6: bases inside the inserted range do not exist for the plugin
				if (g >= k.insertAt + k.inserted) {
					out.push_back(g - k.inserted);
				}
			} else {  // game 1.6, plugin 1.7
				out.push_back(g + k.inserted);
			}
		}
		if (plugin17 && !game17) {
			out.push_back(k.insertAt);  // the inserted subobject exists in the plugin's layout only
		}
		std::sort(out.begin(), out.end());
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	namespace
	{
		bool element_start(const Layout& k, std::uint64_t off, bool as17) noexcept
		{
			for (const Array& a : k.arrays) {
				const std::uint64_t first = as17 ? a.to17 : a.from16;
				if (off >= first && off - first < a.stride * a.count && (off - first) % a.stride == 0) {
					return true;
				}
			}
			return false;
		}
	}

	GameAccess resolve_game(const Layout& k, bool plugin17, bool game17, std::int64_t regOff, std::uint64_t o, std::int64_t hint, bool gameHoldsObject, bool write)
	{
		GameAccess a;
		const auto in = [](const std::vector<std::uint64_t>& v, std::uint64_t x) { return std::binary_search(v.begin(), v.end(), x); };
		const auto via_plugin_base = [&](std::uint64_t pb, Rule rule) {
			a.rule = rule;
			a.pluginBase = pb;
			std::uint64_t m = 0;
			a.exists = map_offset(k, pb, plugin17, game17, m);
			a.real = m + (o - pb);
			if (k.span && a.real >= k.span) {
				a.exists = false;
			}
		};
		if (plugin17 == game17) {
			a.rule = Rule::sameLayout;
			a.real = o;
			return a;
		}
		if (k.interiorIsPlugin) {
			// An event in the queue starts at a different offset in each layout, so a pointer to one shows who computed it.
			// Not for a write to the element's first bytes: that is an event's vtable pointer, which game code using an event
			// never writes, but the first element of the 1.6 layout is where 1.7 has event counts.
			const bool pluginElement = regOff > 0 && element_start(k, static_cast<std::uint64_t>(regOff), plugin17) &&
			                           !element_start(k, static_cast<std::uint64_t>(regOff), game17) &&
			                           !(write && o < static_cast<std::uint64_t>(regOff) + 8);
			if (regOff <= 0 || (gameHoldsObject && !pluginElement)) {
				a.rule = Rule::gameLayout;  // the object itself, or a member pointer the game may have made from it
				a.real = o;
				a.exists = !k.span || o < k.span;
			} else {
				// A pointer to a member, and game code never got the object: the plugin computed it (an event in one of
				// the queue's arrays). The member moves with the plugin's layout; the game's displacement is kept.
				const auto    r = static_cast<std::uint64_t>(regOff);
				std::uint64_t m = 0;
				a.rule = Rule::pluginInterior;
				a.pluginBase = r;
				a.exists = map_offset(k, r, plugin17, game17, m);
				a.real = m + (o - r);
				if (k.span && a.real >= k.span) {
					a.exists = false;
				}
			}
			return a;
		}
		if (regOff < 0 || static_cast<std::uint64_t>(regOff) < k.insertAt) {
			a.rule = Rule::gameLayout;  // whole object or a base the two layouts share
			a.real = o;
			a.exists = !k.span || o < k.span;
			return a;
		}
		const auto r = static_cast<std::uint64_t>(regOff);
		std::vector<std::uint64_t> game(k.gameBases);
		std::sort(game.begin(), game.end());
		const auto plugin = plugin_bases(k, plugin17, game17);
		// A base only the plugin's layout has: the plugin passed that subobject in. A base both layouts have at an
		// offset inside the range 1.7.99 inserted is, on 1.7, the game's new subobject (PlayerCharacter+0x2D8 is the
		// BSSystemEvent sink on 1.7 and the BGSActorCellEvent source on 1.6). Game code reaches its own new subobject
		// through the real object, not through the plugin's shadow pointer, so the plugin's meaning wins there.
		const bool tie = in(plugin, r) && in(game, r);
		if ((in(plugin, r) && !in(game, r)) || (tie && game17 && r < k.insertAt + k.inserted)) {
			via_plugin_base(r, Rule::pluginBase);
			return a;
		}
		if (hint >= 0 && static_cast<std::uint64_t>(hint) <= r) {
			// Inside the subobject this thread's plugin passed in last: up to the next plugin-layout base. Checked
			// before the game's bases: an offset inside that subobject can equal a game-layout base by chance.
			// The last base has no successor: its size is not known, so only a short range (kLastBaseReach) counts.
			const auto          next = std::upper_bound(plugin.begin(), plugin.end(), static_cast<std::uint64_t>(hint));
			const std::uint64_t limit = next != plugin.end() ? *next : static_cast<std::uint64_t>(hint) + kLastBaseReach;
			if (r < limit) {
				via_plugin_base(static_cast<std::uint64_t>(hint), Rule::nested);
				return a;
			}
		}
		if (in(game, r)) {
			a.rule = Rule::gameLayout;
			a.real = o;
			a.exists = !k.span || o < k.span;
			return a;
		}
		a.rule = Rule::ambiguous;
		a.real = o;
		a.exists = !k.span || o < k.span;
		return a;
	}

	const char* rule_name(Rule r) noexcept
	{
		switch (r) {
		case Rule::sameLayout: return "same layout";
		case Rule::gameLayout: return "game layout";
		case Rule::pluginBase: return "plugin-passed base";
		case Rule::nested: return "inside plugin-passed base";
		case Rule::ambiguous: return "ambiguous, game layout assumed";
		case Rule::pluginInterior: return "pointer the plugin computed";
		}
		return "?";
	}
}
