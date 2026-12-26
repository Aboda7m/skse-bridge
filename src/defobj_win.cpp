// Windows side of defobj.h: the function hosted plugins get for BGSDefaultObjectManager::GetSingleton.
#include "common.h"
#include "defobj.h"

#include <algorithm>
#include <cstring>
#include <memory>

namespace bridge
{
	namespace
	{
		constexpr std::size_t kPage = 0x1000;
		using GetFn = std::uint8_t* (*)();

		// One copy per plugin layout: 364, 366 or 372 entries.
		struct Copy
		{
			std::unique_ptr<defobj::Mirror> mirror;
			std::uint8_t*                   object{ nullptr };
			std::uint64_t                   offset{ 0 };     // of the function below, from the exe base
			bool                            used{ false };  // a plugin has called it
		};
		SRWLOCK  g_lock = SRWLOCK_INIT;
		Copy     g_copies[3];
		GetFn    g_real = nullptr;
		unsigned g_logged = 0;

		void sync(Copy& c, std::uint8_t* real)  // under g_lock
		{
			if (const unsigned n = c.mirror->sync(real, c.object); n && g_logged < 16) {
				++g_logged;
				logf("[default objects] a hosted plugin changed %u entr%s: written to the game's table", n, n == 1 ? "y" : "ies");
			}
		}

		template <int I>
		std::uint8_t* get()
		{
			std::uint8_t* const real = g_real();
			if (!real) {
				return nullptr;
			}
			Copy& c = g_copies[I];
			AcquireSRWLockExclusive(&g_lock);
			const bool first = !c.used;
			c.used = true;
			sync(c, real);
			ReleaseSRWLockExclusive(&g_lock);
			if (first) {
				logf("[default objects] first use of the copy with %u entries", c.mirror->plugin_entries());
			}
			return c.object;
		}
		constexpr GetFn kGet[3] = { &get<0>, &get<1>, &get<2> };
	}

	std::uint64_t default_objects_offset(const Version& plugin, const Version& game, const std::vector<IdEntry>& gameLib)
	{
		const unsigned mine = defobj::entries(plugin.v), its = defobj::entries(game.v);
		if (vtable_direction(plugin, game) == 0) {
			return 0;
		}
		const auto it = std::lower_bound(gameLib.begin(), gameLib.end(), kDefaultObjectsId, [](const IdEntry& e, std::uint64_t v) { return e.id < v; });
		if (it == gameLib.end() || it->id != kDefaultObjectsId) {
			return 0;
		}
		const int i = mine == 364 ? 0 : (mine == 366 ? 1 : 2);
		Copy&     c = g_copies[i];
		if (!c.offset) {
			// Page 0: the copy. Page 1: a jump to get<i>, near the exe like everything an ID can point at.
			std::uint8_t* const mem = alloc_near_exe(2 * kPage);
			if (!mem) {
				return 0;
			}
			const std::uint64_t to = reinterpret_cast<std::uintptr_t>(kGet[i]);
			std::uint8_t        code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };  // mov rax,imm64; jmp rax
			std::memcpy(code + 2, &to, 8);
			std::memcpy(mem + kPage, code, sizeof(code));
			DWORD old = 0;
			if (!VirtualProtect(mem + kPage, kPage, PAGE_EXECUTE_READ, &old)) {
				VirtualFree(mem, 0, MEM_RELEASE);
				return 0;
			}
			FlushInstructionCache(GetCurrentProcess(), mem + kPage, sizeof(code));
			g_real = reinterpret_cast<GetFn>(exe_base() + it->offset);
			c.mirror = std::make_unique<defobj::Mirror>(mine, its);
			c.object = mem;
			c.offset = reinterpret_cast<std::uintptr_t>(mem) + kPage - exe_base();
		}
		return c.offset;
	}

	void default_objects_sync()
	{
		for (Copy& c : g_copies) {
			AcquireSRWLockShared(&g_lock);
			const bool used = c.used;
			ReleaseSRWLockShared(&g_lock);
			if (used) {  // else the game's object may not be constructed yet, and nobody holds the copy
				std::uint8_t* const real = g_real();
				AcquireSRWLockExclusive(&g_lock);
				sync(c, real);
				ReleaseSRWLockExclusive(&g_lock);
			}
		}
	}
}
