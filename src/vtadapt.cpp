// Vtables that gained slots in 1.7.99, answered in the plugin's layout (0.8.2).
//
// Problem [Verified, docs/research/1.7-transition]: 1.7.99 inserted 2 virtual functions at slot 2 of
// PlayerInputHandler and MenuEventHandler (and 1 / 6 in BSSystemUtility / BSSaveDataSystemUtility). A plugin built
// for 1.6.1170 that hooks "ThirdPersonState vtable [1], slot 4" (ProcessButton) means the function that is now
// slot 6. Up to 0.8.0 the patch guard could only refuse such a write.
//
// What this does: the plugin finds a vtable through its Address Library ID (CommonLib VTABLE_X[n]). For the IDs of
// changed vtables the plugin references, the bridge answers with a copy laid out as the plugin expects: slot s of
// the copy holds the game's slot for s (vtchange.cpp vt_map_slot). The plugin reads its "original" from the copy, so
// it gets the right function. It writes its hook into the copy (the copy is read-only like a real vtable, so it has
// to call VirtualProtect first, which the interposer sees); the bridge then writes the same pointer into the game's
// slot for s. Slots the plugin has not written are refreshed from the game before each SKSE message reaches the
// hosted plugins, so hooks other plugins installed meanwhile are chained, not skipped.
//
// Limits: the copy is not the game's vtable. A plugin that compares an object's vtable pointer with the ID's address
// sees a mismatch; a plugin that stamps the ID's address into an object (vtable swap) gives that object the plugin's
// layout, which the game would call wrongly. Neither is common, and neither is detectable; both are logged as
// possible once per vtable. Only vtables whose insertion point is known are adapted (vtchange.cpp exactInsert).
#include "common.h"
#include "vtchange.h"

#include <cstring>
#include <memory>
#include <unordered_set>

namespace bridge
{
	namespace
	{
		constexpr std::size_t kArena = 0x10000;

		struct Copy
		{
			std::uintptr_t        realVt{ 0 };
			int                   direction{ 0 };
			const VtableChange*   change{ nullptr };
			std::string           cls;
			std::uint32_t         subobject{ 0 };
			std::uint64_t*        slots{ nullptr };  // the copy (slots[-1] is the RTTI locator pointer)
			unsigned              n{ 0 };            // slots in the plugin's layout
			std::vector<int>      map;               // game slot per plugin slot, -1 = not in this game
			std::vector<std::uint64_t> seen;         // value last copied from or to the game, per slot
			unsigned              adapted{ 0 };
			std::vector<std::string> users;
		};

		SRWLOCK                             g_lock = SRWLOCK_INIT;
		std::vector<std::unique_ptr<Copy>> g_copies;
		std::uint8_t*                       g_arena = nullptr;
		std::size_t                         g_used = 0;
		void*                               g_stub = nullptr;  // xor eax,eax; ret: for slots the game does not have

		bool executable(std::uint64_t a)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (!a || !VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) {
				return false;
			}
			const DWORD p = mbi.Protect & 0xFF;
			return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
		}

		// Slots of a game vtable: executable pointers up to the next vtable's RTTI locator.
		unsigned game_slots(std::uintptr_t vt)
		{
			unsigned n = 0;
			for (; n < 1024; ++n) {
				const auto q = *reinterpret_cast<const std::uint64_t*>(vt + 8ull * n);
				if (!executable(q)) {
					break;
				}
				GameVtableInfo vi;
				if (n > 0 && rtti_exe_vtable(vt + 8ull * n, vi)) {
					break;  // q is slot 0 of the next vtable (its locator is the qword before it, not code)
				}
			}
			return n;
		}

		void set_protect(void* p, std::size_t n, DWORD prot)
		{
			DWORD old = 0;
			VirtualProtect(p, n, prot, &old);
		}

		std::uint64_t* arena_alloc(unsigned qwords)
		{
			const std::size_t bytes = (8ull * qwords + 15) & ~std::size_t{ 15 };
			if (!g_arena || g_used + bytes > kArena) {
				if (g_arena) {
					set_protect(g_arena, kArena, PAGE_READONLY);  // full: from now on only plugins (via VirtualProtect) write it
				}
				g_arena = alloc_near_exe(kArena);
				g_used = 0;
				if (!g_arena) {
					return nullptr;
				}
			}
			auto* p = reinterpret_cast<std::uint64_t*>(g_arena + g_used);
			g_used += bytes;
			return p;
		}

		// Which of `ids` the plugin file references: as a 32-bit immediate in code, or as the low half of a 64-bit
		// value in data (CommonLib's VTABLE_X arrays of REL::ID). One pass over the file; a chance match only costs an
		// unused copy.
		std::unordered_set<std::uint32_t> referenced(const std::vector<std::uint8_t>& file, const std::unordered_set<std::uint32_t>& ids)
		{
			std::unordered_set<std::uint32_t> out;
			for (std::size_t p = 0; p + 4 <= file.size() && out.size() < ids.size(); ++p) {
				std::uint32_t v;
				std::memcpy(&v, file.data() + p, 4);
				if (ids.count(v)) {
					out.insert(v);
				}
			}
			return out;
		}

		Copy* make_copy(std::uintptr_t vt, const GameVtableInfo& vi, int direction)
		{
			for (auto& c : g_copies) {
				if (c->realVt == vt && c->direction == direction) {
					return c.get();
				}
			}
			const VtableChange& ch = *vi.change;
			const unsigned      gameN = game_slots(vt);
			if (gameN <= ch.insertAt) {
				return nullptr;  // shorter than the insertion point: nothing to adapt (or not read correctly)
			}
			auto c = std::make_unique<Copy>();
			c->realVt = vt;
			c->direction = direction;
			c->change = &ch;
			c->cls = vi.cls;
			c->subobject = vi.subobject;
			c->n = vt_plugin_slot_count(ch, direction, gameN);
			std::uint64_t* mem = arena_alloc(c->n + 1);
			if (!mem) {
				return nullptr;
			}
			mem[0] = *reinterpret_cast<const std::uint64_t*>(vt - 8);  // RTTI locator
			c->slots = mem + 1;
			c->map.assign(c->n, -1);
			c->seen.assign(c->n, 0);
			for (unsigned s = 0; s < c->n; ++s) {
				unsigned g = 0;
				if (vt_map_slot(ch, direction, s, g) && g < gameN) {
					c->map[s] = static_cast<int>(g);
					c->slots[s] = *reinterpret_cast<const std::uint64_t*>(vt + 8ull * g);
				} else {
					c->slots[s] = reinterpret_cast<std::uint64_t>(g_stub);
				}
				c->seen[s] = c->slots[s];
			}
			g_copies.push_back(std::move(c));
			return g_copies.back().get();
		}

		// Copy -> game for every slot the plugin changed since the last look. Caller holds g_lock exclusively.
		void sync(Copy& c, const std::string& module)
		{
			for (unsigned s = 0; s < c.n; ++s) {
				const std::uint64_t now = c.slots[s];
				if (now == c.seen[s]) {
					continue;
				}
				c.seen[s] = now;
				if (c.map[s] < 0) {
					logf("[patch] %s: vtable %s+0x%X slot %u (plugin's layout) exists only in the plugin's runtime: kept in the copy, "
						 "this game never calls it",
						module.c_str(), c.cls.c_str(), c.subobject, s);
					continue;
				}
				auto* real = reinterpret_cast<std::uint64_t*>(c.realVt + 8ull * static_cast<unsigned>(c.map[s]));
				const std::uint64_t before = *real;
				DWORD old = 0;
				if (!VirtualProtect(real, 8, PAGE_READWRITE, &old)) {
					logf("[patch] %s: vtable %s+0x%X slot %u -> game slot %d: could not make the game's vtable writable (GetLastError=%lu)",
						module.c_str(), c.cls.c_str(), c.subobject, s, c.map[s], static_cast<unsigned long>(GetLastError()));
					continue;
				}
				*real = now;
				VirtualProtect(real, 8, old, &old);
				++c.adapted;
				logf("[patch] %s: vtable %s+0x%X slot %u (plugin's layout) -> slot %d on this game: ADAPTED (%p -> %p)%s", module.c_str(),
					c.cls.c_str(), c.subobject, s, c.map[s], reinterpret_cast<void*>(before), reinterpret_cast<void*>(now),
					s != static_cast<unsigned>(c.map[s]) ? "" : " (before the inserted slots: same index)");
			}
		}
	}

	int vt_adapt_table(std::vector<IdEntry>& table, int direction, const std::wstring& pluginPath, const std::string& module)
	{
		if (direction == 0) {
			return 0;
		}
		std::vector<std::uint8_t> file;
		std::string               err;
		if (!read_file(pluginPath, file, err)) {
			logf("  vtables: plugin file not readable (%s); changed vtables stay guarded only", err.c_str());
			return 0;
		}
		AcquireSRWLockExclusive(&g_lock);
		if (!g_stub) {
			if (auto* p = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))) {
				p[0] = 0x31;  // xor eax, eax
				p[1] = 0xC0;
				p[2] = 0xC3;  // ret
				set_protect(p, 0x1000, PAGE_EXECUTE_READ);
				g_stub = p;
			}
		}
		if (g_arena) {
			set_protect(g_arena, kArena, PAGE_READWRITE);  // new copies go into it; read-only again below
		}
		const std::uintptr_t eb = exe_base();
		const std::uint32_t  es = exe_size();
		// Pass 1: IDs of changed vtables (insertion point known).
		struct Cand
		{
			std::size_t    row;
			std::uintptr_t vt;
			GameVtableInfo vi;
		};
		std::vector<Cand>                 cands;
		std::unordered_set<std::uint32_t> ids;
		for (std::size_t i = 0; i < table.size(); ++i) {
			const auto& e = table[i];
			if ((e.offset & kMissingOffset) == kMissingOffset || e.offset < 8 || e.offset >= es || (e.offset & 7) || e.id > 0xFFFFFFFFull) {
				continue;
			}
			const std::uintptr_t vt = eb + e.offset;
			const std::uint64_t  col = *reinterpret_cast<const std::uint64_t*>(vt - 8);
			if (col < eb || col - eb >= es) {
				continue;  // cheap pre-check: not preceded by a pointer into the exe, not a vtable
			}
			GameVtableInfo vi;
			if (!rtti_exe_vtable(vt, vi) || !vi.changed || !vi.change || !vi.exactInsert) {
				continue;
			}
			cands.push_back({ i, vt, vi });
			ids.insert(static_cast<std::uint32_t>(e.id));
		}
		// Pass 2: which of them the plugin references. Pass 3: answer those with copies.
		const auto           used = cands.empty() ? std::unordered_set<std::uint32_t>{} : referenced(file, ids);
		int                  redirected = 0;
		std::string          names;
		for (const auto& cd : cands) {
			auto& e = table[cd.row];
			if (!used.count(static_cast<std::uint32_t>(e.id))) {
				continue;
			}
			Copy* c = make_copy(cd.vt, cd.vi, direction);
			if (!c) {
				continue;
			}
			e.offset = reinterpret_cast<std::uintptr_t>(c->slots) - eb;
			c->users.push_back(module);
			++redirected;
			if (names.size() < 600) {
				char b[128];
				std::snprintf(b, sizeof(b), "%s%s+0x%X (ID %llu)", names.empty() ? "" : ", ", c->cls.c_str(), c->subobject, static_cast<unsigned long long>(e.id));
				names += b;
			}
		}
		// The copies are read-only like the game's vtables: a plugin has to call VirtualProtect to write one.
		if (g_arena) {
			set_protect(g_arena, kArena, PAGE_READONLY);
		}
		ReleaseSRWLockExclusive(&g_lock);
		if (redirected) {
			logf("  vtables: %d changed vtable(s) answered in the plugin's layout: %s", redirected, names.c_str());
			logf("  vtables: writes to them are moved to the game's slots (logged as ADAPTED). A plugin that compares an object's vtable "
				 "with these IDs, or puts one into an object, sees the copy instead of the game's vtable.");
		}
		return redirected;
	}

	void vt_adapt_protect(const std::string& module, const void* addr, std::size_t size)
	{
		const auto a = reinterpret_cast<std::uintptr_t>(addr);
		AcquireSRWLockExclusive(&g_lock);
		for (auto& c : g_copies) {
			const auto b = reinterpret_cast<std::uintptr_t>(c->slots), e = b + 8ull * c->n;
			if (a < e && a + size > b) {
				sync(*c, module);
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
	}

	void vt_adapt_refresh()
	{
		AcquireSRWLockExclusive(&g_lock);
		bool  writable = false;
		DWORD prev = PAGE_READONLY;
		for (auto& c : g_copies) {
			for (unsigned s = 0; s < c->n; ++s) {
				if (c->map[s] < 0 || c->slots[s] != c->seen[s]) {
					continue;  // not in the game, or written by the plugin and not synced yet
				}
				const std::uint64_t game = *reinterpret_cast<const std::uint64_t*>(c->realVt + 8ull * static_cast<unsigned>(c->map[s]));
				if (game == c->seen[s]) {
					continue;
				}
				if (!writable) {
					VirtualProtect(reinterpret_cast<std::uint8_t*>(c->slots) - 8, 8ull * (c->n + 1), PAGE_READWRITE, &prev);
					writable = true;
				}
				c->slots[s] = game;
				c->seen[s] = game;
			}
			if (writable) {
				DWORD ignored = 0;  // back to what it was (a plugin may have it writable right now)
				VirtualProtect(reinterpret_cast<std::uint8_t*>(c->slots) - 8, 8ull * (c->n + 1), prev, &ignored);
				writable = false;
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
	}

	void vt_adapt_sync_all(const char* when)
	{
		AcquireSRWLockExclusive(&g_lock);
		for (auto& c : g_copies) {
			sync(*c, c->users.empty() ? std::string("?") : c->users.front());
		}
		for (auto& c : g_copies) {
			if (c->adapted) {
				logf("[patch] vtables (%s): %s+0x%X: %u slot(s) adapted", when, c->cls.c_str(), c->subobject, c->adapted);
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
	}
}
