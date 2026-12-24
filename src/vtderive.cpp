#include "vtderive.h"

#include <algorithm>
#include <cstring>

namespace bridge::vtderive
{
	namespace
	{
		template <class T>
		bool get(const Image& img, std::uint64_t rva, T& out) noexcept
		{
			if (rva > img.size || sizeof(T) > img.size - rva) {
				return false;
			}
			std::memcpy(&out, img.base + rva, sizeof(T));
			return true;
		}

		bool exec(const Image& img, std::uint64_t addr) noexcept
		{
			const std::uint64_t rva = addr - reinterpret_cast<std::uintptr_t>(img.base);
			return std::any_of(img.sections.begin(), img.sections.end(), [&](const Section& s) { return s.exec && rva >= s.rva && rva - s.rva < s.size; });
		}

		std::string type_name(const Image& img, std::uint32_t td)  // ".?AVFoo@RE@@" -> "Foo@RE@@"
		{
			std::string s;
			char        c = 0;
			for (std::uint64_t p = std::uint64_t(td) + 16; s.size() < 512 && get(img, p, c) && c; ++p) {
				s += c;
			}
			return s.size() > 4 && s.compare(0, 3, ".?A") == 0 ? s.substr(4) : s;
		}

		struct Locator  // MSVC x64 RTTI complete object locator; pointers are image-relative
		{
			std::uint32_t signature, offset, cdOffset, type, hierarchy, self;
		};

		// The RTTI locator a vtable at `vt` would have in front of it.
		bool locator_before(const Image& img, std::uint32_t vt, Locator& out) noexcept
		{
			std::uint64_t p = 0;
			const auto    base = reinterpret_cast<std::uintptr_t>(img.base);
			return vt >= 8 && get(img, vt - 8, p) && p >= base && p - base < img.size && get(img, p - base, out) && out.signature == 1 &&
			       out.self == p - base;
		}

		std::vector<VtBase> bases_of(const Image& img, const Locator& col)
		{
			std::vector<VtBase> out;
			std::uint32_t       chd[4]{};  // signature, attributes, numBaseClasses, baseClassArray
			if (!get(img, col.hierarchy, chd) || chd[2] > 256) {
				return out;
			}
			for (std::uint32_t b = 0; b < chd[2]; ++b) {
				std::uint32_t entry = 0;
				struct
				{
					std::uint32_t type, contained;
					std::int32_t  mdisp, pdisp, vdisp;
				} bcd{};
				if (get(img, chd[3] + 4ull * b, entry) && get(img, entry, bcd)) {
					out.push_back({ type_name(img, bcd.type), bcd.mdisp, bcd.pdisp });
				}
			}
			return out;
		}

		// The plugin's slot the game means by its slot k (from the insertion point on); -1 = none.
		int plugin_slot(const Found& f, int direction, unsigned k) noexcept
		{
			const int s = direction > 0 ? static_cast<int>(k) - static_cast<int>(f.change->added) : static_cast<int>(k + f.change->added);
			return s >= static_cast<int>(f.change->insertAt) && s < static_cast<int>(f.slots) ? s : -1;
		}

		bool needs_thunk(const Found& f, unsigned k) noexcept { return k >= f.change->insertAt && k < f.slots; }

		void put64(std::uint8_t* p, std::uint64_t v) noexcept { std::memcpy(p, &v, 8); }
	}

	bool parse(std::uint8_t* base, Image& out)
	{
		out = {};
		std::uint32_t pe = 0, sig = 0;
		std::uint16_t mz = 0, count = 0, optSize = 0, magic = 0;
		std::memcpy(&mz, base, 2);
		std::memcpy(&pe, base + 0x3C, 4);
		if (mz != 0x5A4D || pe > 0x1000) {
			return false;
		}
		std::memcpy(&sig, base + pe, 4);
		std::memcpy(&count, base + pe + 6, 2);
		std::memcpy(&optSize, base + pe + 20, 2);
		std::memcpy(&magic, base + pe + 24, 2);
		if (sig != 0x4550 || magic != 0x20B) {
			return false;
		}
		out.base = base;
		std::memcpy(&out.size, base + pe + 24 + 56, 4);
		for (unsigned i = 0; i < count; ++i) {
			const std::uint8_t* h = base + pe + 24 + optSize + 40ull * i;
			std::uint32_t       vsize = 0, rva = 0, raw = 0, flags = 0;
			std::memcpy(&vsize, h + 8, 4);
			std::memcpy(&rva, h + 12, 4);
			std::memcpy(&raw, h + 16, 4);
			std::memcpy(&flags, h + 36, 4);
			const std::uint32_t n = vsize ? vsize : raw;
			if ((flags & 0x02000000) || !(flags & 0x40000000) || rva >= out.size) {  // discardable (relocations), or not readable
				continue;
			}
			out.sections.push_back({ rva, std::min(n, out.size - rva), (flags & 0x20000000) != 0 });
		}
		return !out.sections.empty();
	}

	std::vector<Found> find(const Image& img, int direction)
	{
		std::vector<Found> out;
		if (direction == 0) {
			return out;
		}
		const auto base = reinterpret_cast<std::uintptr_t>(img.base);
		for (const Section& s : img.sections) {
			if (s.exec) {
				continue;
			}
			for (std::uint32_t at = (s.rva + 7) & ~7u; at + 16ull <= std::uint64_t(s.rva) + s.size; at += 8) {
				Locator       col{};
				std::uint64_t first = 0;
				if (!locator_before(img, at + 8, col) || !get(img, at + 8, first) || !exec(img, first)) {
					continue;
				}
				const auto bases = bases_of(img, col);
				const auto* ch = vt_change_for_subobject(bases, col.offset);
				if (!ch) {
					continue;
				}
				Found f;
				f.vt = at + 8;
				f.cls = type_name(img, col.type);
				f.subobject = col.offset;
				f.change = ch;
				std::uint64_t q = 0;
				while (f.slots < 512 && get(img, f.vt + 8ull * f.slots, q) && exec(img, q)) {
					++f.slots;
				}
				out.push_back(std::move(f));
			}
		}
		for (Found& f : out) {
			const VtableChange& ch = *f.change;
			if (!ch.exactInsert || !ch.slots16) {
				f.state = State::notCovered;
				continue;
			}
			// Which layout the plugin was compiled with. A class that adds no virtual function to this subobject has exactly
			// the interface's slots. So one table in the module shorter than the 1.7 interface proves the 1.6 layout for all
			// of them; without one, a longer table is a 1.7 one, or a 1.6 one of a class that adds that many: not told apart.
			const bool old16 = std::any_of(out.begin(), out.end(), [&](const Found& o) { return o.change == f.change && o.slots < ch.slots16 + ch.added; });
			const bool whole = f.slots >= ch.slots16 + (old16 ? 0 : ch.added);
			f.state = whole && old16 == (direction > 0) ? State::unreferenced : State::gameLayout;  // unreferenced until one is found below
		}
		if (std::none_of(out.begin(), out.end(), [](const Found& f) { return f.state == State::unreferenced; })) {
			return out;
		}
		std::sort(out.begin(), out.end(), [](const Found& a, const Found& b) { return a.vt < b.vt; });
		const auto at_vt = [&](std::uint64_t rva) -> Found* {
			const auto it = std::lower_bound(out.begin(), out.end(), rva, [](const Found& f, std::uint64_t v) { return f.vt < v; });
			return it != out.end() && it->vt == rva && (it->state == State::adapt || it->state == State::unreferenced) ? &*it : nullptr;
		};
		for (const Section& s : img.sections) {
			const std::uint8_t* p = img.base + s.rva;
			if (s.exec) {
				// lea r64,[rip+disp32]: REX.W (48/4C), 8D, modrm mod=00 rm=101. The target has to be the exact start of one of
				// these vtables, so a chance match inside other instructions needs a 32-bit coincidence.
				for (std::uint32_t i = 0; i + 7ull <= s.size; ++i) {
					if ((p[i] != 0x48 && p[i] != 0x4C) || p[i + 1] != 0x8D || (p[i + 2] & 0xC7) != 0x05) {
						continue;
					}
					std::int32_t d = 0;
					std::memcpy(&d, p + i + 3, 4);
					if (Found* f = at_vt(static_cast<std::uint64_t>(std::int64_t(s.rva) + i + 7 + d))) {
						f->code.push_back(s.rva + i + 3);
						f->state = State::adapt;
					}
				}
			} else {
				for (std::uint32_t at = (s.rva + 7) & ~7u; at + 8ull <= std::uint64_t(s.rva) + s.size; at += 8) {
					std::uint64_t q = 0;
					std::memcpy(&q, img.base + at, 8);
					if (q < base || q - base >= img.size) {
						continue;
					}
					if (Found* f = at_vt(q - base)) {
						f->data.push_back(at);
						f->state = State::adapt;
					}
				}
			}
		}
		return out;
	}

	const char* state_text(State s) noexcept
	{
		switch (s) {
		case State::adapt: return "can be adapted";
		case State::gameLayout: return "its slot count does not fit the plugin's runtime (built with the other layout, or the class adds virtual functions): left alone";
		case State::notCovered: return "the slots 1.7.99 added to this interface have no known neutral default: not adapted";
		case State::unreferenced: return "nothing in the plugin refers to this vtable: no object uses it";
		}
		return "?";
	}

	unsigned table_slots(const Found& f, int direction) noexcept { return direction > 0 ? f.slots + f.change->added : f.slots; }

	unsigned thunk_count(const Found& f, int) noexcept { return f.slots > f.change->insertAt ? f.slots - f.change->insertAt : 0; }

	void build(const Image& img, const Found& f, int direction, std::uint64_t stub, std::uint64_t* table, std::uint8_t* thunks)
	{
		const std::uint64_t* old = reinterpret_cast<const std::uint64_t*>(img.base + f.vt);
		table[0] = old[-1];  // the same RTTI locator: dynamic_cast and typeid keep working
		std::uint64_t* const vt = table + 1;
		const unsigned       n = table_slots(f, direction);
		std::uint8_t*        t = thunks;
		for (unsigned k = 0; k < n; ++k) {
			if (k < f.change->insertAt) {
				vt[k] = old[k];
				continue;
			}
			const int           s = plugin_slot(f, direction, k);
			const std::uint64_t forGame = s >= 0 ? old[s] : stub;
			if (!needs_thunk(f, k)) {
				vt[k] = forGame;
				continue;
			}
			// Uses rax and r10 only: volatile, and not argument registers of a member function call.
			std::memset(t, 0xCC, kThunkBytes);
			static const std::uint8_t kLoad[] = { 0x48, 0x8B, 0x04, 0x24, 0x49, 0xBA };  // mov rax,[rsp]; mov r10,imm64
			std::memcpy(t, kLoad, sizeof(kLoad));
			put64(t + 6, reinterpret_cast<std::uintptr_t>(img.base));
			static const std::uint8_t kCmp[] = { 0x4C, 0x29, 0xD0, 0x48, 0x3D };  // sub rax,r10; cmp rax,imm32
			std::memcpy(t + 14, kCmp, sizeof(kCmp));
			std::memcpy(t + 19, &img.size, 4);
			static const std::uint8_t kJb[] = { 0x72, 0x0E };  // jb: the return address is in the plugin
			std::memcpy(t + 23, kJb, sizeof(kJb));
			static const std::uint8_t kJmp[] = { 0xFF, 0x25, 0, 0, 0, 0 };  // jmp [rip+0]
			std::memcpy(t + 25, kJmp, sizeof(kJmp));
			put64(t + 31, forGame);
			std::memcpy(t + 39, kJmp, sizeof(kJmp));
			put64(t + 45, old[k]);
			vt[k] = reinterpret_cast<std::uintptr_t>(t);
			t += kThunkBytes;
		}
	}

	bool displacement(const Image& img, std::uint32_t dispRva, std::uint64_t newVt, std::int32_t& out) noexcept
	{
		const std::int64_t d = static_cast<std::int64_t>(newVt - (reinterpret_cast<std::uintptr_t>(img.base) + dispRva + 4));
		out = static_cast<std::int32_t>(d);
		return d == out;
	}
}
