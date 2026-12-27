#include "idscan.h"

#include "insnlen.h"

#include <algorithm>
#include <cstring>

namespace bridge::idscan
{
	namespace
	{
		template <class T>
		bool rd(const std::vector<std::uint8_t>& b, std::size_t at, T& v)
		{
			if (at + sizeof(T) > b.size()) {
				return false;
			}
			std::memcpy(&v, b.data() + at, sizeof(T));
			return true;
		}

		std::uint32_t u32(const Image& img, std::uint32_t rva) { std::uint32_t v = 0; rd(img.mem, rva, v); return v; }
		std::uint64_t u64(const Image& img, std::uint32_t rva) { std::uint64_t v = 0; rd(img.mem, rva, v); return v; }

		bool in_list(const std::vector<std::uint64_t>& c, std::uint64_t v) { return std::binary_search(c.begin(), c.end(), v); }

		bool covered(const Image& img, std::uint32_t rva)
		{
			auto it = std::upper_bound(img.funcs.begin(), img.funcs.end(), std::make_pair(rva, 0xFFFFFFFFu));
			return it != img.funcs.begin() && rva < std::prev(it)->second;
		}

		std::uint32_t func_of(const Image& img, std::uint32_t rva)
		{
			auto it = std::upper_bound(img.funcs.begin(), img.funcs.end(), std::make_pair(rva, 0xFFFFFFFFu));
			return it != img.funcs.begin() && rva < std::prev(it)->second ? std::prev(it)->first : 0;
		}

		// The imm32 an instruction at p (length n) moves, if it is mov r32,imm32 or mov r/m,imm32 (C7 /0).
		// qword (REX.W C7 /0 to memory) stores are reported through `qword`: a VariantID built on the stack is three
		// of them in a row { se, ae, vr }, a RELOCATION_ID pair two { se, ae }.
		bool mov_imm32(const std::uint8_t* p, std::size_t n, std::uint32_t& imm, bool* qword = nullptr)
		{
			std::size_t i = 0;
			bool        rexW = false, opsz = false;
			for (; i < n; ++i) {
				const std::uint8_t b = p[i];
				if (b == 0x66) {
					opsz = true;
				} else if (b == 0x67 || b == 0xF2 || b == 0xF3 || b == 0x2E || b == 0x3E || b == 0x26 || b == 0x36 || b == 0x64 || b == 0x65) {
				} else if ((b & 0xF0) == 0x40) {
					rexW = (b & 8) != 0;
				} else {
					break;
				}
			}
			if (i >= n || opsz || n < 5) {
				return false;
			}
			const std::uint8_t op = p[i];
			const bool         movR = op >= 0xB8 && op <= 0xBF && !rexW && n == i + 5;
			const bool         movM = op == 0xC7 && i + 1 < n && ((p[i + 1] >> 3) & 7) == 0;
			if (!movR && !movM) {
				return false;
			}
			std::memcpy(&imm, p + n - 4, 4);
			if (qword) {
				*qword = movM && rexW && (p[i + 1] >> 6) != 3;
			}
			return true;
		}
	}

	bool parse(const std::vector<std::uint8_t>& f, Image& out)
	{
		out = {};
		std::uint32_t pe = 0;
		std::uint16_t mz = 0, nsec = 0, optSize = 0, magic = 0;
		if (!rd(f, 0, mz) || mz != 0x5A4D || !rd(f, 0x3C, pe) || !rd(f, pe + 6, nsec) || !rd(f, pe + 20, optSize) || !rd(f, pe + 24, magic) || magic != 0x20B) {
			return false;
		}
		std::uint32_t imageSize = 0, excRva = 0, excSize = 0;
		rd(f, pe + 24 + 56, imageSize);
		rd(f, pe + 24 + 112 + 3 * 8, excRva);  // data directory 3: exception (.pdata)
		rd(f, pe + 24 + 112 + 3 * 8 + 4, excSize);
		if (imageSize == 0 || imageSize > (256u << 20)) {
			return false;
		}
		out.mem.assign(imageSize, 0);
		const std::size_t sh = pe + 24 + optSize;
		for (unsigned i = 0; i < nsec; ++i) {
			std::uint32_t vsize = 0, rva = 0, rawSize = 0, raw = 0, ch = 0;
			const std::size_t s = sh + i * 40;
			if (!rd(f, s + 8, vsize) || !rd(f, s + 12, rva) || !rd(f, s + 16, rawSize) || !rd(f, s + 20, raw) || !rd(f, s + 36, ch)) {
				return false;
			}
			const std::size_t n = std::min<std::size_t>({ rawSize, vsize ? vsize : rawSize, f.size() > raw ? f.size() - raw : 0,
				rva < imageSize ? imageSize - rva : 0 });
			if (n) {
				std::memcpy(out.mem.data() + rva, f.data() + raw, n);
			}
			out.sections.push_back({ rva, std::max(vsize, rawSize), (ch & 0x20000000u) != 0 });
		}
		for (std::uint32_t e = excRva; excRva && e + 12 <= excRva + excSize && e + 12 <= imageSize; e += 12) {
			const std::uint32_t b = u32(out, e), en = u32(out, e + 4);
			if (b && en > b && en <= imageSize) {
				out.funcs.emplace_back(b, en);
			}
		}
		std::sort(out.funcs.begin(), out.funcs.end());

		// Import tables: each is a zero-terminated array of 8-byte entries.
		const auto add_thunks = [&](std::uint32_t t) {
			if (t == 0 || t >= imageSize) {
				return;
			}
			std::uint32_t p = t;
			while (imageSize - p >= 8 && u64(out, p) != 0) {
				p += 8;
			}
			out.imports.emplace_back(t, p);
		};
		// Data directory 1 (imports): 20-byte descriptors, name table at +0, address table at +16.
		// Data directory 13 (delay imports): 32-byte descriptors, address table at +12, name table at +16.
		const struct
		{
			unsigned      dir;
			std::uint32_t size, a, b;
		} kinds[] = { { 1, 20, 0, 16 }, { 13, 32, 12, 16 } };
		for (const auto& k : kinds) {
			std::uint32_t d = 0;
			rd(f, pe + 24 + 112 + k.dir * 8, d);
			for (; d != 0 && d < imageSize && imageSize - d >= k.size && u32(out, d + k.b) != 0; d += k.size) {
				add_thunks(u32(out, d + k.a));
				add_thunks(u32(out, d + k.b));
			}
		}
		return true;
	}

	std::vector<std::uint64_t> code_ids(const Image& img, const std::vector<std::uint64_t>& c)
	{
		std::vector<std::uint64_t> hit;
		if (c.empty()) {
			return hit;
		}
		std::vector<std::uint32_t> run;  // consecutive qword immediate stores
		const auto flush = [&] {
			// { se, ae, vr } -> ae; { se, ae } -> ae; anything else: every value
			if (run.size() == 3 || run.size() == 2) {
				if (in_list(c, run[1])) {
					hit.push_back(run[1]);
				}
			} else {
				for (auto v : run) {
					if (in_list(c, v)) {
						hit.push_back(v);
					}
				}
			}
			run.clear();
		};
		for (const auto& [b, e] : img.funcs) {
			for (std::uint32_t p = b; p < e && e <= img.mem.size();) {
				const std::size_t n = insn_length(img.mem.data() + p, e - p);
				if (n == 0) {
					break;  // unknown encoding: stop this function rather than guess
				}
				std::uint32_t imm = 0;
				bool          qword = false;
				const bool    mov = mov_imm32(img.mem.data() + p, n, imm, &qword);
				if (mov && qword) {
					run.push_back(imm);
				} else {
					flush();
					if (mov && in_list(c, imm)) {
						hit.push_back(imm);
					}
				}
				p += static_cast<std::uint32_t>(n);
			}
			flush();
		}
		// Executable bytes outside every .pdata function (leaf functions): byte patterns as before.
		for (const auto& s : img.sections) {
			if (!s.exec) {
				continue;
			}
			const std::uint32_t hi = std::min<std::uint32_t>(s.rva + s.size, static_cast<std::uint32_t>(img.mem.size()));
			for (std::uint32_t p = s.rva + 1; p + 4 <= hi; ++p) {
				const std::uint8_t* m = img.mem.data();
				const bool movImm = m[p - 1] >= 0xB8 && m[p - 1] <= 0xBF;
				const bool stackImm = p >= s.rva + 4 && m[p - 4] == 0xC7 && m[p - 3] == 0x44 && m[p - 2] == 0x24;
				if ((movImm || stackImm) && !covered(img, p) && in_list(c, u32(img, p))) {
					hit.push_back(u32(img, p));
				}
			}
		}
		std::sort(hit.begin(), hit.end());
		hit.erase(std::unique(hit.begin(), hit.end()), hit.end());
		return hit;
	}

	std::vector<std::uint64_t> table_ids(const Image& img, const std::vector<std::uint64_t>& c)
	{
		std::vector<std::uint64_t> hit;
		const auto plausible = [](std::uint64_t v) { return v >= 1 && v < (1u << 22); };
		// A table is loaded from its start by rip-relative code: only triples whose start some instruction addresses
		// (otherwise the VR entry of one VariantID and the SE entry of the next look like a triple too).
		std::vector<std::uint32_t> refs;
		for (const auto& s : img.sections) {
			if (!s.exec) {
				continue;
			}
			const std::uint32_t hi = std::min<std::uint32_t>(s.rva + s.size, static_cast<std::uint32_t>(img.mem.size()));
			for (std::uint32_t p = s.rva; p + 4 <= hi; ++p) {
				const auto          disp = static_cast<std::int32_t>(u32(img, p));
				const std::int64_t  t = static_cast<std::int64_t>(p) + 4 + disp;
				if (t > 0 && t + 24 <= static_cast<std::int64_t>(img.mem.size()) && (t & 7) == 0) {
					refs.push_back(static_cast<std::uint32_t>(t));
				}
			}
		}
		std::sort(refs.begin(), refs.end());
		const auto in_imports = [&](std::uint32_t b, std::uint32_t e) {
			return std::any_of(img.imports.begin(), img.imports.end(), [&](const auto& r) { return b < r.second && e > r.first; });
		};
		for (const auto& s : img.sections) {
			if (s.exec) {
				continue;
			}
			const std::uint32_t lo = (s.rva + 7) & ~7u, hi = std::min<std::uint32_t>(s.rva + s.size, static_cast<std::uint32_t>(img.mem.size()));
			for (std::uint32_t p = lo + 8; p + 16 <= hi; p += 8) {
				const std::uint64_t v = u64(img, p);
				if (plausible(v) && in_list(c, v) && plausible(u64(img, p - 8)) && plausible(u64(img, p + 8)) &&
					std::binary_search(refs.begin(), refs.end(), p - 8) && !in_imports(p - 8, p + 16)) {
					hit.push_back(v);
				}
			}
		}
		std::sort(hit.begin(), hit.end());
		hit.erase(std::unique(hit.begin(), hit.end()), hit.end());
		return hit;
	}

	std::vector<std::uint32_t> pair_rvas(const Image& img, std::uint64_t se, std::uint64_t ae)
	{
		std::vector<std::uint32_t> out;
		for (const auto& s : img.sections) {
			if (s.exec) {
				continue;
			}
			const std::uint32_t lo = (s.rva + 7) & ~7u, hi = std::min<std::uint32_t>(s.rva + s.size, static_cast<std::uint32_t>(img.mem.size()));
			for (std::uint32_t p = lo; p + 16 <= hi; p += 8) {
				if (u64(img, p) == se && u64(img, p + 8) == ae) {
					out.push_back(p);
				}
			}
		}
		return out;
	}

	TableUse singleton_tables(const Image& img, std::uint64_t se, std::uint64_t ae, std::uint32_t off16, std::uint32_t off17)
	{
		TableUse u;
		const auto tables = pair_rvas(img, se, ae);
		u.tables = static_cast<unsigned>(tables.size());
		if (tables.empty()) {
			return u;
		}
		// Getters: functions with a rip-relative reference (disp32 ending the instruction) to a table.
		std::vector<std::uint32_t> getters;
		for (const auto& s : img.sections) {
			if (!s.exec) {
				continue;
			}
			const std::uint32_t hi = std::min<std::uint32_t>(s.rva + s.size, static_cast<std::uint32_t>(img.mem.size()));
			for (std::uint32_t p = s.rva; p + 4 <= hi; ++p) {
				const auto          disp = static_cast<std::int32_t>(u32(img, p));
				const std::uint32_t target = static_cast<std::uint32_t>(static_cast<std::int64_t>(p) + 4 + disp);
				if (std::find(tables.begin(), tables.end(), target) != tables.end()) {
					if (const auto f = func_of(img, p)) {
						getters.push_back(f);
					}
				}
			}
		}
		std::sort(getters.begin(), getters.end());
		getters.erase(std::unique(getters.begin(), getters.end()), getters.end());
		u.getters = static_cast<unsigned>(getters.size());
		// Calls of a getter (E8 rel32), then within 24 bytes: REX.W 8B /r with mod=10, no SIB, disp32 off16/off17.
		for (const auto& s : img.sections) {
			if (!s.exec || getters.empty()) {
				continue;
			}
			const std::uint32_t hi = std::min<std::uint32_t>(s.rva + s.size, static_cast<std::uint32_t>(img.mem.size()));
			for (std::uint32_t p = s.rva; p + 5 <= hi; ++p) {
				if (img.mem[p] != 0xE8) {
					continue;
				}
				const auto          rel = static_cast<std::int32_t>(u32(img, p + 1));
				const std::uint32_t to = static_cast<std::uint32_t>(static_cast<std::int64_t>(p) + 5 + rel);
				if (!std::binary_search(getters.begin(), getters.end(), to)) {
					continue;
				}
				for (std::uint32_t q = p + 5; q + 7 <= std::min(hi, p + 5 + 24); ++q) {
					const std::uint8_t rex = img.mem[q], op = img.mem[q + 1], modrm = img.mem[q + 2];
					if ((rex & 0xF8) != 0x48 || op != 0x8B || (modrm >> 6) != 2 || (modrm & 7) == 4) {
						continue;
					}
					const std::uint32_t disp = u32(img, q + 3);
					if (disp == off16 || disp == off17) {
						(disp == off17 ? u.votes17 : u.votes16)++;
						u.sites.push_back(q);
						break;
					}
				}
			}
		}
		return u;
	}
}
