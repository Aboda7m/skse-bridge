// Read-only RTTI scan of a loaded legacy module (MSVC x64 RTTI layout).
//
// Why: a legacy plugin class that derives from a game interface carries a vtable laid out for 1.6.1170.
// If 1.7.99 inserted virtual functions into that interface, the game now calls the wrong slots of the
// plugin's vtable. This cannot be fixed by ID translation. The scan finds such classes from the plugin's
// own RTTI, so the report names the class instead of guessing.
//
// Which interfaces changed, and the per-subobject rule: vtchange.h / vtchange.cpp.
#include "common.h"
#include "vtchange.h"

#include <algorithm>

namespace bridge
{
	namespace
	{
		struct Image
		{
			std::uintptr_t base{ 0 };
			std::uint32_t  size{ 0 };
			struct Sec
			{
				std::uint32_t rva, size;
				bool          exec;
			};
			std::vector<Sec> secs;

			bool in(std::uint64_t rva, std::size_t n) const { return rva < size && n <= size - rva; }
			template <class T>
			const T* at(std::uint64_t rva) const { return in(rva, sizeof(T)) ? reinterpret_cast<const T*>(base + rva) : nullptr; }
			bool exec(std::uint64_t rva) const
			{
				for (const auto& s : secs) {
					if (s.exec && rva >= s.rva && rva - s.rva < s.size) {
						return true;
					}
				}
				return false;
			}
			std::string name_at(std::uint64_t rva) const
			{
				std::string out;
				for (; in(rva, 1) && out.size() < 256; ++rva) {
					const char c = *reinterpret_cast<const char*>(base + rva);
					if (!c) {
						break;
					}
					out += c;
				}
				return out;
			}
		};

		// MSVC x64 RTTI records (all pointers are image-relative).
		struct COL
		{
			std::uint32_t signature;  // 1 on x64
			std::uint32_t offset;     // offset of this vtable's subobject in the complete object
			std::uint32_t cdOffset;
			std::int32_t  typeDescriptor;
			std::int32_t  classDescriptor;
			std::int32_t  self;
		};
		struct CHD
		{
			std::uint32_t signature;
			std::uint32_t attributes;
			std::uint32_t numBaseClasses;
			std::int32_t  baseClassArray;
		};
		struct BCD
		{
			std::int32_t  typeDescriptor;
			std::uint32_t numContainedBases;
			std::int32_t  mdisp, pdisp, vdisp;
			std::uint32_t attributes;
			std::int32_t  classDescriptor;
		};

		std::string strip(const std::string& rtti)
		{
			// ".?AVFoo@RE@@" -> "Foo@RE@@"
			return rtti.size() > 4 && rtti.compare(0, 3, ".?A") == 0 ? rtti.substr(4) : rtti;
		}

		// "Foo@Bar@@" -> "Bar::Foo" (simple names only; templates are left as they are)
		std::string pretty(const std::string& s)
		{
			if (s.find('?') != std::string::npos || s.size() < 3 || s.compare(s.size() - 2, 2, "@@") != 0) {
				return s;
			}
			std::vector<std::string> parts;
			std::size_t              pos = 0;
			const std::string        body = s.substr(0, s.size() - 2);
			while (pos <= body.size()) {
				const auto at = body.find('@', pos);
				parts.push_back(body.substr(pos, at == std::string::npos ? std::string::npos : at - pos));
				pos = at == std::string::npos ? body.size() + 1 : at + 1;
			}
			std::string out;
			for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
				out += (out.empty() ? "" : "::") + *it;
			}
			return out;
		}

		bool readable_exec(std::uint64_t addr)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) {
				return false;
			}
			const DWORD p = mbi.Protect & 0xFF;
			return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
		}
	}

	// RTTI of a vtable inside SkyrimSE.exe: class name, and whether this vtable's subobject gained slots in 1.7.99.
	bool rtti_exe_vtable(std::uintptr_t vtable, GameVtableInfo& out)
	{
		Image img;
		img.base = exe_base();
		img.size = exe_size();
		if (vtable < img.base + 8 || vtable - img.base >= img.size) {
			return false;
		}
		const std::uint64_t colPtr = *reinterpret_cast<const std::uint64_t*>(vtable - 8);
		if (colPtr < img.base || colPtr - img.base >= img.size) {
			return false;
		}
		const std::uint64_t colRva = colPtr - img.base;
		const COL*          col = img.at<COL>(colRva);
		if (!col || col->signature != 1 || static_cast<std::uint64_t>(col->self) != colRva) {
			return false;
		}
		const std::string cls = strip(img.name_at(static_cast<std::uint32_t>(col->typeDescriptor) + 16));
		out.cls = pretty(cls);
		// Bases with their displacement, so only the bases inside this vtable's subobject count (V1).
		std::vector<VtBase> bases{ { cls, 0, -1 } };
		if (const CHD* chd = img.at<CHD>(static_cast<std::uint32_t>(col->classDescriptor)); chd && chd->numBaseClasses <= 256) {
			for (std::uint32_t b = 1; b < chd->numBaseClasses; ++b) {
				const auto* entry = img.at<std::int32_t>(static_cast<std::uint32_t>(chd->baseClassArray) + 4ull * b);
				const BCD*  bcd = entry ? img.at<BCD>(static_cast<std::uint32_t>(*entry)) : nullptr;
				if (bcd) {
					bases.push_back({ strip(img.name_at(static_cast<std::uint32_t>(bcd->typeDescriptor) + 16)), bcd->mdisp, bcd->pdisp });
				}
			}
		}
		out.subobject = col->offset;
		if (const VtableChange* ch = vt_change_for_subobject(bases, col->offset)) {
			out.changed = true;
			out.change = ch;
			out.base = ch->cls;
			out.insertAt = ch->insertAt;
			out.added = ch->added;
			out.exactInsert = ch->exactInsert;
		} else if (vt_change_for_class(bases)) {
			out.otherSubobjectChanged = true;
		}
		return true;
	}

	// Base-subobject offsets of a game class (mdisp of every base, the class itself = 0), from SkyrimSE.exe RTTI.
	// exeName is the stripped RTTI name ("PlayerCharacter@@"). Scans the exe's data sections once per call.
	bool rtti_exe_class_bases(const char* exeName, std::vector<std::uint64_t>& out)
	{
		out.clear();
		Image img;
		img.base = exe_base();
		img.size = exe_size();
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(img.base);
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(img.base + dos->e_lfanew);
		const auto* sec = IMAGE_FIRST_SECTION(nt);
		const std::string want = std::string(".?AV") + exeName, wantU = std::string(".?AU") + exeName;
		for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
			const auto& s = sec[i];
			if ((s.Characteristics & IMAGE_SCN_MEM_EXECUTE) || !(s.Characteristics & IMAGE_SCN_CNT_INITIALIZED_DATA)) {
				continue;
			}
			const std::uint32_t end = s.VirtualAddress + s.Misc.VirtualSize;
			for (std::uint32_t rva = (s.VirtualAddress + 3) & ~3u; rva + sizeof(COL) <= end; rva += 4) {
				const COL* col = img.at<COL>(rva);
				if (!col || col->signature != 1 || col->offset != 0 || static_cast<std::uint64_t>(col->self) != rva) {
					continue;
				}
				const std::string n = img.name_at(static_cast<std::uint32_t>(col->typeDescriptor) + 16);
				if (n != want && n != wantU) {
					continue;
				}
				const CHD* chd = img.at<CHD>(static_cast<std::uint32_t>(col->classDescriptor));
				if (!chd || chd->numBaseClasses > 256) {
					return false;
				}
				for (std::uint32_t b = 0; b < chd->numBaseClasses; ++b) {
					const auto* entry = img.at<std::int32_t>(static_cast<std::uint32_t>(chd->baseClassArray) + 4ull * b);
					const BCD*  bcd = entry ? img.at<BCD>(static_cast<std::uint32_t>(*entry)) : nullptr;
					if (bcd && bcd->pdisp == -1 && bcd->mdisp >= 0) {
						out.push_back(static_cast<std::uint64_t>(bcd->mdisp));
					}
				}
				std::sort(out.begin(), out.end());
				out.erase(std::unique(out.begin(), out.end()), out.end());
				return !out.empty();
			}
		}
		return false;
	}

	int scan_rtti(HMODULE mod, const std::string& modName, int direction)
	{
		Image img;
		img.base = reinterpret_cast<std::uintptr_t>(mod);
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(img.base);
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(img.base + dos->e_lfanew);
		img.size = nt->OptionalHeader.SizeOfImage;
		const auto* sec = IMAGE_FIRST_SECTION(nt);
		for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
			img.secs.push_back({ sec[i].VirtualAddress, std::max(sec[i].Misc.VirtualSize, sec[i].SizeOfRawData),
				(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0 });
		}

		// A vtable is preceded by a pointer to its COL. Find COLs by their self-RVA, in non-executable
		// initialized-data sections only.
		int         vtables = 0, gameDerived = 0, affected = 0;
		std::string derivedNames;
		for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
			const auto& s = sec[i];
			if ((s.Characteristics & IMAGE_SCN_MEM_EXECUTE) || !(s.Characteristics & IMAGE_SCN_CNT_INITIALIZED_DATA)) {
				continue;
			}
			const std::uint32_t end = s.VirtualAddress + std::min(s.Misc.VirtualSize, s.SizeOfRawData);
			for (std::uint32_t rva = (s.VirtualAddress + 7) & ~7u; rva + 16 <= end; rva += 8) {
				const std::uint64_t p = *reinterpret_cast<const std::uint64_t*>(img.base + rva);
				if (p < img.base || p - img.base >= img.size) {
					continue;
				}
				const std::uint64_t colRva = p - img.base;
				const COL*          col = img.at<COL>(colRva);
				if (!col || col->signature != 1 || static_cast<std::uint64_t>(col->self) != colRva) {
					continue;
				}
				const std::uint64_t vtRva = rva + 8;
				const std::uint64_t first = *reinterpret_cast<const std::uint64_t*>(img.base + vtRva);
				if (!readable_exec(first)) {
					continue;  // not a vtable (COL referenced from elsewhere)
				}
				++vtables;
				const std::string cls = strip(img.name_at(static_cast<std::uint32_t>(col->typeDescriptor) + 16));
				const CHD*        chd = img.at<CHD>(static_cast<std::uint32_t>(col->classDescriptor));
				if (!chd || chd->numBaseClasses > 256) {
					continue;
				}
				std::vector<std::string> bases;
				for (std::uint32_t b = 1; b < chd->numBaseClasses; ++b) {  // [0] is the class itself
					const auto* entry = img.at<std::int32_t>(static_cast<std::uint32_t>(chd->baseClassArray) + 4ull * b);
					const BCD*  bcd = entry ? img.at<BCD>(static_cast<std::uint32_t>(*entry)) : nullptr;
					if (bcd) {
						bases.push_back(strip(img.name_at(static_cast<std::uint32_t>(bcd->typeDescriptor) + 16)));
					}
				}
				const bool ownClass = cls.find("@RE@@") == std::string::npos;
				const bool fromGame = std::any_of(bases.begin(), bases.end(), [](const std::string& b) { return b.find("@RE@@") != std::string::npos; });
				if (!ownClass || !fromGame || col->offset != 0) {
					continue;  // report each plugin class once, from its primary vtable
				}
				++gameDerived;
				if (derivedNames.size() < 1200) {
					derivedNames += pretty(cls) + " ";
				}
				for (const auto& ch : vtable_changes()) {
					if (std::none_of(bases.begin(), bases.end(), [&](const std::string& b) { return vt_name_matches(b, ch); })) {
						continue;
					}
					unsigned slots = 0;
					for (; slots < 512; ++slots) {
						const auto* q = img.at<std::uint64_t>(vtRva + 8ull * slots);
						if (!q || !readable_exec(*q)) {
							break;
						}
					}
					if (direction == 0 || vt_derive_settled(modName, cls, ch)) {
						continue;  // plugin and game on the same side of 1.7.99, or the class was given a table that fits (vtderive_win.cpp)
					}
					++affected;
					const std::string where = ch.exactInsert ? "at index " + std::to_string(ch.insertAt) : std::string("at an unknown index");
					if (direction > 0) {
						logf("  RTTI: INCOMPATIBLE VTABLE: plugin class %s derives from %s, whose vtable gained %u slot(s) %s in 1.7.99. "
							 "Its vtable (%s+0x%llX, %u slots) is laid out for 1.6. %s. The game will call the wrong functions of this class.",
							pretty(cls).c_str(), ch.cls, ch.added, where.c_str(), modName.c_str(), static_cast<unsigned long long>(vtRva), slots, ch.effect);
					} else {
						logf("  RTTI: INCOMPATIBLE VTABLE: plugin class %s derives from %s. The plugin was built for 1.7.99+, where that vtable "
							 "has %u more slot(s) %s; this game does not. Its vtable (%s+0x%llX, %u slots) is laid out for 1.7, so the game "
							 "calls the wrong functions of this class from that point on.",
							pretty(cls).c_str(), ch.cls, ch.added, where.c_str(), modName.c_str(), static_cast<unsigned long long>(vtRva), slots);
					}
				}
			}
		}
		logf("  RTTI: %d vtables, %d plugin classes derive from CommonLib RE:: types%s%s", vtables, gameDerived,
			gameDerived ? ": " : "", derivedNames.c_str());
		logf("  RTTI: %d class(es) with a vtable change the bridge cannot adapt", affected);
		return affected;
	}
}
