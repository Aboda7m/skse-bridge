#include "alprobe.h"

#include "insnlen.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>

namespace bridge::alprobe
{
	namespace
	{
		// The few instruction forms the format check is made of. Registers are 0..15 (rax..r15); 8- and 32-bit
		// forms name the same register.
		struct Ins
		{
			enum Kind : std::uint8_t
			{
				other,
				call,    // E8 rel32: target
				movImm,  // mov r32|r8, imm (or mov r/m32, imm with a register operand)
				addImm,  // add r32|r8, imm
				subImm,  // sub r32|r8, imm
				cmpImm,  // cmp r32|r8, imm
				cmpReg,  // cmp r32, r32 / cmp dword [m], r32
				inc,
				dec,
				lea,     // lea r, [base + disp]: reg = base - (-disp)
				write,   // any other write of `reg` (the value is new)
			};
			Kind          kind{ other };
			int           reg{ -1 };
			int           base{ -1 };
			std::int64_t  imm{ 0 };
			std::uint32_t target{ 0 };  // call target, or rip-relative memory operand
			std::uint32_t len{ 0 };
		};

		std::int32_t s32(const std::uint8_t* p)
		{
			std::int32_t v;
			std::memcpy(&v, p, 4);
			return v;
		}

		// 1-byte opcodes with a ModRM byte (64-bit mode).
		bool modrm1(std::uint8_t op)
		{
			if (op < 0x40) {
				return (op & 7) < 4;
			}
			return op == 0x63 || op == 0x69 || op == 0x6B || (op >= 0x80 && op <= 0x8F) || op == 0xC0 || op == 0xC1 || op == 0xC6 ||
			       op == 0xC7 || (op >= 0xD0 && op <= 0xD3) || op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF;
		}
		// 0F-map opcodes without a ModRM byte.
		bool no_modrm2(std::uint8_t op)
		{
			return (op >= 0x80 && op <= 0x8F) || (op >= 0xC8 && op <= 0xCF) || op == 0x05 || op == 0x06 || op == 0x07 || op == 0x08 ||
			       op == 0x09 || op == 0x0B || (op >= 0x30 && op <= 0x37) || op == 0x77 || op == 0xA0 || op == 0xA1 || op == 0xA2 ||
			       op == 0xA8 || op == 0xA9 || op == 0xAA;
		}

		Ins decode(const std::uint8_t* code, std::size_t avail, std::uint32_t rva)
		{
			Ins d;
			d.len = static_cast<std::uint32_t>(insn_length(code, avail));
			if (!d.len) {
				return d;
			}
			const std::uint8_t* p = code;
			const std::uint8_t* end = code + d.len;
			bool                opsz = false;
			while (p < end && (*p == 0x66 || *p == 0x67 || *p == 0xF2 || *p == 0xF3 || *p == 0xF0 || *p == 0x2E || *p == 0x3E ||
								  *p == 0x26 || *p == 0x36 || *p == 0x64 || *p == 0x65)) {
				opsz |= *p == 0x66;
				++p;
			}
			std::uint8_t rex = 0;
			if (p < end && (*p & 0xF0) == 0x40) {
				rex = *p++;
			}
			if (p >= end) {
				return d;
			}
			const bool w = (rex & 8) != 0, rb = (rex & 1) != 0, rr = (rex & 4) != 0;
			const std::uint8_t op = *p++;
			const std::uint32_t next = rva + d.len;
			if (op == 0xC4 || op == 0xC5 || op == 0x62) {
				return d;  // VEX/EVEX: never part of the format check
			}
			if (op == 0xE8 && p + 4 <= end) {
				d.kind = Ins::call;
				d.target = next + static_cast<std::uint32_t>(s32(p));
				return d;
			}
			// short forms
			if (!w && !opsz) {
				if (op >= 0xB8 && op <= 0xBF && p + 4 <= end) {
					d.kind = Ins::movImm;
					d.reg = (op & 7) | (rb ? 8 : 0);
					d.imm = s32(p);
					return d;
				}
				if (op == 0x3D || op == 0x2D || op == 0x05) {
					d.kind = op == 0x3D ? Ins::cmpImm : op == 0x2D ? Ins::subImm : Ins::addImm;
					d.reg = 0;
					d.imm = s32(p);
					return d;
				}
			}
			if (op >= 0xB0 && op <= 0xB7 && p < end && (rex || (op & 7) < 4)) {
				d.kind = Ins::movImm;
				d.reg = (op & 7) | (rb ? 8 : 0);
				d.imm = *p;
				return d;
			}
			if ((op == 0x3C || op == 0x2C || op == 0x04) && p < end) {
				d.kind = op == 0x3C ? Ins::cmpImm : op == 0x2C ? Ins::subImm : Ins::addImm;
				d.reg = 0;
				d.imm = static_cast<std::int8_t>(*p);
				return d;
			}
			int          map = 0;
			std::uint8_t op2 = 0;
			if (op == 0x0F) {
				if (p >= end) {
					return d;
				}
				op2 = *p++;
				if (op2 == 0x38 || op2 == 0x3A) {
					map = 2;
					++p;
				} else {
					map = 1;
					if (no_modrm2(op2)) {
						return d;
					}
				}
			} else if (!modrm1(op)) {
				return d;
			}
			if (p >= end) {
				return d;
			}
			const std::uint8_t m = *p++;
			const int          mod = m >> 6, regf = ((m >> 3) & 7) | (rr ? 8 : 0), rmLow = m & 7;
			const int          rm = rmLow | (rb ? 8 : 0);
			if (mod == 0 && rmLow == 5 && p + 4 <= end) {
				d.target = next + static_cast<std::uint32_t>(s32(p));  // rip-relative operand
			}
			if (map == 0) {
				const bool byteOp = op == 0x80 || op == 0xC6 || op == 0xFE;  // 8-bit forms
				if (mod == 3 && (op == 0x80 || op == 0x81 || op == 0x83) && (!w || byteOp)) {
					const int sub = (m >> 3) & 7;
					if (sub == 0 || sub == 5 || sub == 7) {
						d.kind = sub == 0 ? Ins::addImm : sub == 5 ? Ins::subImm : Ins::cmpImm;
						d.reg = rm;
						d.imm = op == 0x81 ? static_cast<std::int64_t>(s32(end - 4)) : static_cast<std::int8_t>(end[-1]);
						return d;
					}
					if (sub != 7) {
						d.kind = Ins::write;
						d.reg = rm;
					}
					return d;
				}
				if (mod == 3 && (op == 0xC6 || op == 0xC7) && ((m >> 3) & 7) == 0) {
					d.kind = !w || byteOp ? Ins::movImm : Ins::write;
					d.reg = rm;
					d.imm = op == 0xC7 ? static_cast<std::int64_t>(s32(end - 4)) : end[-1];
					return d;
				}
				if (mod == 3 && (op == 0xFE || op == 0xFF) && ((m >> 3) & 7) <= 1 && (!w || byteOp)) {
					d.kind = ((m >> 3) & 7) == 0 ? Ins::inc : Ins::dec;
					d.reg = rm;
					return d;
				}
				if (op == 0x8D && (mod == 1 || mod == 2) && rmLow != 4) {
					d.kind = Ins::lea;
					d.reg = regf;
					d.base = rm;
					d.imm = mod == 1 ? static_cast<std::int8_t>(*p) : static_cast<std::int64_t>(s32(p));
					return d;
				}
				if (!w && !opsz && (op == 0x39 || op == 0x3B)) {  // cmp r32, r32 or cmp dword [m], r32 (format vs expected)
					d.kind = Ins::cmpReg;
					return d;
				}
				switch (op) {
				case 0x8B: case 0x8A: case 0x03: case 0x02: case 0x0B: case 0x0A: case 0x13: case 0x1B: case 0x23: case 0x22:
				case 0x2B: case 0x2A: case 0x33: case 0x32: case 0x63: case 0x69: case 0x6B: case 0x8D:
					d.kind = Ins::write;
					d.reg = regf;
					return d;
				case 0x89: case 0x88: case 0x01: case 0x00: case 0x09: case 0x08: case 0x11: case 0x19: case 0x21: case 0x20:
				case 0x29: case 0x28: case 0x31: case 0x30: case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3:
				case 0xF7: case 0xF6:
					if (mod == 3) {
						d.kind = Ins::write;
						d.reg = rm;
					}
					return d;
				default: return d;
				}
			}
			if (map == 1) {
				if (op2 == 0xB6 || op2 == 0xB7 || op2 == 0xBE || op2 == 0xBF || op2 == 0xAF || (op2 >= 0x40 && op2 <= 0x4F)) {
					d.kind = Ins::write;
					d.reg = regf;
				} else if (op2 >= 0x90 && op2 <= 0x9F && mod == 3) {
					d.kind = Ins::write;  // setcc
					d.reg = rm;
				}
			}
			return d;
		}

		struct Func
		{
			std::uint32_t    begin{ 0 }, end{ 0 };
			std::vector<Ins> ins;
		};

		bool literal_at(const std::vector<std::uint8_t>& mem, std::size_t at, const char* s)
		{
			const std::size_t n = std::strlen(s);
			return at + n <= mem.size() && std::memcmp(mem.data() + at, s, n) == 0;
		}

		// Values (amount subtracted since the register was loaded + compared constant) the function tests.
		void tested(const Func& f, std::set<int>& out)
		{
			std::int64_t acc[16]{};
			for (const auto& i : f.ins) {
				switch (i.kind) {
				case Ins::movImm:
				case Ins::write:
					if (i.reg >= 0) {
						acc[i.reg] = 0;
					}
					break;
				case Ins::subImm: acc[i.reg] += i.imm; break;
				case Ins::addImm: acc[i.reg] -= i.imm; break;
				case Ins::dec: acc[i.reg] += 1; break;
				case Ins::inc: acc[i.reg] -= 1; break;
				case Ins::lea: acc[i.reg] = (i.base >= 0 ? acc[i.base] : 0) - i.imm; break;
				case Ins::cmpImm:
					{
						const std::int64_t v = acc[i.reg] + i.imm;
						if (v >= 1 && v <= 6) {
							out.insert(static_cast<int>(v));
						}
						break;
					}
				default: break;
				}
			}
		}

		// Small immediates put in an argument register (rcx, rdx, r8, r9) shortly before a call into `targets`.
		void passed(const Func& f, const std::set<std::uint32_t>& targets, std::set<int>& out)
		{
			for (std::size_t k = 0; k < f.ins.size(); ++k) {
				if (f.ins[k].kind != Ins::call || !targets.count(f.ins[k].target)) {
					continue;
				}
				for (std::size_t j = k > 8 ? k - 8 : 0; j < k; ++j) {
					const Ins& a = f.ins[j];
					if (a.kind == Ins::movImm && (a.reg == 1 || a.reg == 2 || a.reg == 8 || a.reg == 9) && a.imm >= 1 && a.imm <= 6) {
						out.insert(static_cast<int>(a.imm));
					}
				}
			}
		}
	}

	const char* verdict_name(Verdict v) noexcept
	{
		switch (v) {
		case Verdict::notFound: return "no CommonLib loader";
		case Verdict::inconclusive: return "inconclusive";
		case Verdict::readsV5: return "reads format 5";
		case Verdict::noV5: return "no format 5";
		}
		return "?";
	}

	Result probe(const idscan::Image& img)
	{
		Result r;
		const auto& mem = img.mem;
		// the message, as its own string literal
		std::set<std::uint32_t> lits;
		bool                    shared = false;
		for (const char* key : { "Unsupported address library format", "Unsupported Address Library format" }) {
			const std::size_t n = std::strlen(key);
			for (std::size_t at = 0; at + n <= mem.size(); ++at) {
				if (mem[at] != 'U' || !literal_at(mem, at, key)) {
					continue;
				}
				if (at == 0 || mem[at - 1] == 0) {
					lits.insert(static_cast<std::uint32_t>(at));
				} else {
					shared = true;
				}
			}
		}
		if (lits.empty()) {
			r.verdict = shared ? Verdict::inconclusive : Verdict::notFound;
			r.why = shared ? "the loader's format message is part of a longer text (commonlib-shared / libxse style loader)"
			               : "no CommonLib Address Library loader message in the file";
			return r;
		}

		// decode every .pdata function once
		std::vector<Func> funcs;
		funcs.reserve(img.funcs.size());
		for (const auto& [b, e] : img.funcs) {
			if (e > mem.size()) {
				continue;
			}
			Func f{ b, e, {} };
			for (std::uint32_t p = b; p < e;) {
				Ins i = decode(mem.data() + p, e - p, p);
				if (!i.len) {
					break;
				}
				p += i.len;
				f.ins.push_back(i);
			}
			funcs.push_back(std::move(f));
		}
		auto callers_of = [&](const std::set<std::uint32_t>& starts) {
			std::set<std::size_t> out;
			for (std::size_t k = 0; k < funcs.size(); ++k) {
				for (const auto& i : funcs[k].ins) {
					if (i.kind == Ins::call && starts.count(i.target)) {
						out.insert(k);
						break;
					}
				}
			}
			return out;
		};
		std::set<std::size_t> F;
		for (std::size_t k = 0; k < funcs.size(); ++k) {
			for (const auto& i : funcs[k].ins) {
				if (i.target && i.kind != Ins::call && lits.count(i.target)) {
					F.insert(k);
					break;
				}
			}
		}
		if (F.empty()) {
			r.verdict = Verdict::inconclusive;
			r.why = "the loader's format message is not referenced by code that could be decoded";
			return r;
		}
		std::set<std::uint32_t> fStarts, l1Starts;
		for (auto k : F) {
			fStarts.insert(funcs[k].begin);
		}
		const auto L1 = callers_of(fStarts);
		for (auto k : L1) {
			l1Starts.insert(funcs[k].begin);
		}
		const auto L2 = callers_of(l1Starts);
		r.checkRva = funcs[*F.begin()].begin;
		if (L1.empty() || F.size() > 2 || L1.size() > 4 || L2.size() > 8) {
			r.verdict = Verdict::inconclusive;
			r.why = L1.empty() ? "the format check has no direct caller" : "the format check is not isolated (shared by many functions)";
			return r;
		}
		// The function that reports the format must hold the comparison itself: against a value passed in
		// (cmp r32, r32: older NG, header_t::read(in, expected)) or against constants (cmp r32, 1|2|5, or a chain).
		std::set<int> v, own;
		bool          regCompare = false;
		for (auto k : F) {
			tested(funcs[k], own);
			for (const auto& i : funcs[k].ins) {
				regCompare |= i.kind == Ins::cmpReg;
			}
		}
		const bool formatCheck = regCompare || own.count(1) || own.count(2) || own.count(5);
		v = own;
		for (auto k : L1) {
			tested(funcs[k], v);
			passed(funcs[k], fStarts, v);
		}
		for (auto k : L2) {
			tested(funcs[k], v);
			passed(funcs[k], l1Starts, v);
		}
		r.formats.assign(v.begin(), v.end());
		if (!v.count(5) && !formatCheck) {
			r.verdict = Verdict::inconclusive;
			r.why = "no comparison of the header's format was found next to the format message";
			return r;
		}
		r.verdict = v.count(5) ? Verdict::readsV5 : Verdict::noV5;
		r.why = r.verdict == Verdict::readsV5 ? "its Address Library loader accepts format 5, the format of the 1.7 library"
		                                      : "its Address Library loader never accepts format 5, the format of the 1.7 library";
		return r;
	}
}
