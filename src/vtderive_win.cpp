// Windows side of vtderive.h: builds the new tables next to the plugin and points the plugin at them.
// Runs from the loader notification, before the plugin's static initializers and DllMain (install_interposer), so every
// object the plugin constructs gets the new table. The DLL file is not touched; this changes the loaded image only, like
// the import patches. The callback runs under the loader lock: no library is loaded here.
#include "common.h"
#include "vtderive.h"

#include <algorithm>
#include <set>

namespace bridge
{
	namespace
	{
		SRWLOCK                                    g_lock = SRWLOCK_INIT;
		std::set<std::pair<std::string, std::string>> g_settled;  // (module, class + interface) scan_rtti need not report

		constexpr std::size_t kPage = 0x1000;

		std::string key(const std::string& cls, const VtableChange& ch) { return cls + "|" + ch.exeName; }

		// Memory within reach of a rip-relative instruction anywhere in the module (2 GB, less a margin).
		std::uint8_t* alloc_near(const vtderive::Image& img, std::size_t bytes)
		{
			constexpr std::uintptr_t kReach = 0x70000000, kStep = 0x10000;
			const auto               base = reinterpret_cast<std::uintptr_t>(img.base);
			const auto               attempt = [&](std::uintptr_t a) {
				return static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(a), bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
			};
			MEMORY_BASIC_INFORMATION mbi{};
			for (std::uintptr_t a = (base + img.size + kStep - 1) & ~(kStep - 1); a < base + kReach && VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof(mbi));) {
				const auto end = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
				if (mbi.State == MEM_FREE && end - a >= bytes) {
					if (auto* p = attempt(a)) {
						return p;
					}
				}
				a = std::max(a + kStep, (end + kStep - 1) & ~(kStep - 1));
			}
			const std::uintptr_t low = base > kReach + kStep ? base - kReach : kStep;
			for (std::uintptr_t a = base & ~(kStep - 1); a > low + bytes + kStep;) {
				a -= kStep;
				if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof(mbi))) {
					break;
				}
				if (mbi.State != MEM_FREE) {
					a = std::min(a, reinterpret_cast<std::uintptr_t>(mbi.AllocationBase) & ~(kStep - 1));
					continue;
				}
				if (reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize - a >= bytes) {
					if (auto* p = attempt(a)) {
						return p;
					}
				}
			}
			return nullptr;
		}

		template <class T>
		bool put(std::uint8_t* at, const T& v, DWORD prot)
		{
			DWORD old = 0, tmp = 0;
			if (!::VirtualProtect(at, sizeof(T), prot, &old)) {
				return false;
			}
			std::memcpy(at, &v, sizeof(T));
			::VirtualProtect(at, sizeof(T), old, &tmp);
			return true;
		}
	}

	int vt_derive_apply(HMODULE mod, const std::string& module, int direction)
	{
		vtderive::Image img;
		if (!direction || !mod || !vtderive::parse(reinterpret_cast<std::uint8_t*>(mod), img)) {
			return 0;
		}
		const auto  found = vtderive::find(img, direction);
		std::size_t qwords = 0, thunks = 1;  // thunk slot 0: the stub for functions the plugin does not have
		for (const auto& f : found) {
			if (f.state == vtderive::State::adapt) {
				qwords += vtderive::table_slots(f, direction) + 1;
				thunks += vtderive::thunk_count(f, direction);
			}
		}
		std::uint8_t*     mem = nullptr;
		const std::size_t tableBytes = (qwords * 8 + kPage - 1) & ~(kPage - 1), thunkBytes = (thunks * vtderive::kThunkBytes + kPage - 1) & ~(kPage - 1);
		if (qwords && !(mem = alloc_near(img, tableBytes + thunkBytes))) {
			logf("  vtables: no free memory within 2 GB of %s: its classes stay as they are", module.c_str());
		}
		auto*         table = reinterpret_cast<std::uint64_t*>(mem);
		std::uint8_t* thunk = mem ? mem + tableBytes : nullptr;
		std::uint64_t stub = 0;
		if (mem) {
			stub = reinterpret_cast<std::uintptr_t>(thunk);
			static const std::uint8_t kStub[] = { 0x31, 0xC0, 0xC3 };  // xor eax,eax; ret
			std::memcpy(thunk, kStub, sizeof(kStub));
			thunk += vtderive::kThunkBytes;
		}

		// All tables first, executable before anything points at them.
		std::vector<std::uint64_t> newVt(found.size(), 0);
		for (std::size_t i = 0; mem && i < found.size(); ++i) {
			const auto& f = found[i];
			if (f.state != vtderive::State::adapt) {
				continue;
			}
			vtderive::build(img, f, direction, stub, table, thunk);
			newVt[i] = reinterpret_cast<std::uintptr_t>(table + 1);
			table += vtderive::table_slots(f, direction) + 1;
			thunk += vtderive::thunk_count(f, direction) * vtderive::kThunkBytes;
		}
		if (mem) {
			DWORD old = 0;
			const bool ok = ::VirtualProtect(mem, tableBytes, PAGE_READONLY, &old) && ::VirtualProtect(mem + tableBytes, thunkBytes, PAGE_EXECUTE_READ, &old);
			FlushInstructionCache(GetCurrentProcess(), mem + tableBytes, thunkBytes);
			if (!ok) {
				logf("  vtables: could not make the new tables of %s executable (GetLastError=%lu): its classes stay as they are", module.c_str(),
					static_cast<unsigned long>(GetLastError()));
				std::fill(newVt.begin(), newVt.end(), 0);
			}
		}

		int done = 0;
		for (std::size_t i = 0; i < found.size(); ++i) {
			const auto& f = found[i];
			if (f.state == vtderive::State::adapt) {
				std::vector<std::int32_t> disp(f.code.size());
				bool                      reach = newVt[i] != 0;
				for (std::size_t c = 0; reach && c < f.code.size(); ++c) {
					reach = vtderive::displacement(img, f.code[c], newVt[i], disp[c]);
				}
				if (!reach) {
					logf("  vtables: %s (+0x%X, %s) NOT adapted: its new table is not reachable", f.cls.c_str(), f.subobject, f.change->cls);
					continue;
				}
				unsigned failed = 0;
				for (std::size_t c = 0; c < f.code.size(); ++c) {
					failed += !put(img.base + f.code[c], disp[c], PAGE_EXECUTE_READWRITE);
				}
				for (const std::uint32_t d : f.data) {
					failed += !put(img.base + d, newVt[i], PAGE_READWRITE);
				}
				logf("  vtables: plugin class %s (+0x%X) derives from %s: ADAPTED. Table of %u slots in this game's layout; the plugin's own calls keep "
					 "its %u. References moved: %zu in code, %zu in data%s",
					f.cls.c_str(), f.subobject, f.change->cls, vtderive::table_slots(f, direction), f.slots, f.code.size(), f.data.size(),
					failed ? (" (" + std::to_string(failed) + " FAILED: objects built there keep the old table)").c_str() : "");
				if (failed) {
					continue;
				}
				++done;
			} else {
				logf("  vtables: plugin class %s (+0x%X, %u slots) derives from %s: %s", f.cls.c_str(), f.subobject, f.slots, f.change->cls,
					vtderive::state_text(f.state));
				if (f.state == vtderive::State::notCovered) {
					continue;  // scan_rtti reports it
				}
			}
			AcquireSRWLockExclusive(&g_lock);
			g_settled.insert({ module, key(f.cls, *f.change) });
			ReleaseSRWLockExclusive(&g_lock);
		}
		if (done) {
			FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
		}
		return done;
	}

	bool vt_derive_settled(const std::string& module, const std::string& cls, const VtableChange& ch)
	{
		AcquireSRWLockShared(&g_lock);
		const bool r = g_settled.count({ module, key(cls, ch) }) != 0;
		ReleaseSRWLockShared(&g_lock);
		return r;
	}
}
