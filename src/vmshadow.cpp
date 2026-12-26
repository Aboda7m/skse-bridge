// Shadow SkyrimVM (EXPERIMENTAL, opt-in per plugin).
//
// Problem [Verified]: 1.7.99 inserted two event sinks at SkyrimVM+0x180, so every member from 0x180 on moved by
// +0x10 (allocation 0x8978 in 1.6.1170, 0x8988 in 1.7.104; CommonLibSSE-NG 16.9.0 SkyrimVM.h). A plugin built with
// the other layout reads the wrong members, most visibly the VM pointer (0x200 on 1.6, 0x210 on 1.7) used by
// VirtualMachine::GetSingleton() and by CommonLib's Papyrus argument/return conversion.
//
// What this does: the plugin gets the SkyrimVM singleton through an Address Library ID (400475 in every 1.6/1.7
// library) that the bridge answers. For a shadowed plugin that ID points at a bridge-owned global G. Reading G
// yields a pointer S to a shadow block that is never readable. Every access to S faults; the handler maps the
// plugin-layout offset to this runtime's offset, moves the instruction's base register by the difference, lets the
// plugin's own instruction run once against the real object (single step), and puts the register back. Atomic
// instructions stay atomic; nothing is emulated. G itself is also guarded so that it reads as null until the game
// has created its VM, exactly like the real global.
//
// BSInputEventQueue (0.9.1): the same mechanism for the input queue singleton (ID 407374). 1.7.99 added three event
// pools: the event arrays moved +8 and the queue head/tail from 0x380/0x388 to 0x558/0x560, so the ranges move by
// different amounts (shadow::Segment). CommonLib's AddButtonEvent is inline: the plugin writes its event into the
// array and stores a pointer to that element in the queue. That pointer is a shadow address, and the game (and other
// plugins' input handlers) read the event through it; such a pointer is mapped with the plugin's layout
// (Rule::pluginInterior). If game code was handed the whole object on that thread since the plugin last ran, an
// interior pointer may be the game's own; events start at different offsets in the two layouts, which tells them apart.
//
// Limits: only pointers that come from that ID are covered. A SkyrimVM* the game passes in (hook arguments) is the
// real object and is not translated.
//
// Game code on S (the plugin passed S, or a pointer into it, to a game function), 0.8.2: the base register's offset
// decides (shadowlogic.cpp resolve_game). The whole object, or a base both layouts place the same: the game's own
// layout. A base subobject only the plugin's layout has (PlayerCharacter's event sources on the other side of the
// insertion): the plugin passed it in, so it is moved with the plugin's layout and the game's displacement is kept.
// Anything else is logged as ambiguous. Up to 0.8.0 every interior pointer used the plugin's layout (defect D1).
//
// Safety rules (0.8.2): an instruction is redirected only when the bridge knows what it does with the pointer
// register. It is refused (left to fault, so the game stops instead of writing the wrong memory) when it stores the
// pointer register itself, exchanges it, or writes it implicitly (mul/div/cmpxchg on RAX/RDX). After the single step
// the register is put back by what the instruction did: a load into it keeps the loaded value; otherwise it returns
// to shadow space, moved by the same amount (string instructions, element by element under REP). Up to two shadow
// operands per instruction. Reads of a member that does not exist (or of an object not created yet) see zeros;
// writes to it are discarded.
#include "common.h"
#include "idscan.h"
#include "shadowlogic.h"
#include "trace.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <initializer_list>
#include <string>
#include <tuple>

namespace bridge
{
	namespace
	{
		constexpr std::size_t kPage = 0x1000;

		// One entry per shadowable class. Every member from insertAt moved by `inserted` bytes in 1.7.99.
		struct ClassDef
		{
			const char*   name;
			const char*   exeName;   // RTTI name in SkyrimSE.exe, for the base-subobject offsets
			std::uint64_t id;        // Address Library ID of the global holding the object pointer (same in 1.6 and 1.7)
			std::uint64_t insertAt;
			std::uint64_t inserted;
			std::size_t   bytes;     // shadow span (>= object size in both layouts)
			const shadow::Segment* segments;  // ranges that moved by different amounts; null = one insertion (insertAt/inserted)
			std::size_t            nSegments;
		};
		// 1.6 offset, size, 1.7 offset. 0x1C (padding in 1.6, a new count in 1.7) belongs to no range.
		constexpr shadow::Segment kInputSegments[] = {
			{ 0x00, 0x1C, 0x00 },    // dirty flag and the six event counts
			{ 0x20, 0x360, 0x28 },   // button, char, mouse, thumbstick, connect and kinect event arrays
			{ 0x380, 0x10, 0x558 },  // queue head and tail
		};
		// The six event arrays (CommonLibSSE-NG BSInputEventQueue.h; sizes unchanged in 1.7, REPORT.md 6.4).
		constexpr shadow::Array kInputArrays[] = {
			{ 0x020, 0x30, 10, 0x028 },  // button
			{ 0x200, 0x20, 5, 0x208 },   // char
			{ 0x2A0, 0x30, 1, 0x2A8 },   // mouse move
			{ 0x2D0, 0x30, 2, 0x2D8 },   // thumbstick
			{ 0x330, 0x20, 1, 0x338 },   // device connect
			{ 0x350, 0x30, 1, 0x358 },   // kinect
		};
		constexpr ClassDef kClasses[kShadowClassCount] = {
			// RELOCATION_ID(514315, 400475) SkyrimVM**; two amiibo sinks at 0x180 (alloc 0x8978 -> 0x8988) [Verified]
			{ "SkyrimVM", "SkyrimVM@@", 400475, 0x180, 0x10, 0x9000, nullptr, 0 },
			// RELOCATION_ID(517014, 403521) NiPointer<PlayerCharacter>*; BSTEventSink<BSSystemEvent> at 0x2D8, everything
			// after +8 (event sources 0x2D8/0x330/0x388 -> 0x2E0/0x338/0x390, runtime data 0x3D8 -> 0x3E0) [NG 16.9.0]
			{ "PlayerCharacter", "PlayerCharacter@@", 403521, 0x2D8, 0x8, 0x2000, nullptr, 0 },
			// RELOCATION_ID(520856, 407374) BSInputEventQueue**; three new event pools in 1.7.99. Counts 0x04-0x18 unchanged,
			// arrays 0x20-0x37F +8, queue head/tail 0x380/0x388 -> 0x558/0x560 (size 0x390 -> 0x580) [Verified in both
			// executables: functions 68685-68691 and the constructor 68616 / 524130; REPORT.md 6.4]
			{ "BSInputEventQueue", "", 407374, 0, 0, 0x1000, kInputSegments, std::size(kInputSegments) },
		};

		struct Region
		{
			// page 0: C (readable cell holding S), page 1: G, then S, then Z (zero, read-only), then W (write scratch)
			std::uint8_t*  base{ nullptr };
			std::uint8_t*  cell{ nullptr };
			std::uint8_t*  g{ nullptr };
			std::uint8_t*  s{ nullptr };
			std::uint8_t*  zero{ nullptr };
			std::uint8_t*  scratch{ nullptr };
			std::size_t    sBytes{ 0 };
			std::size_t    total{ 0 };
			std::uintptr_t realGlobal{ 0 };  // exe + offset of the class ID in the game's library
			bool           ready{ false };
			int            pluginLayout{ -1 };  // 0 = 1.6, 1 = 1.7, -2 = plugins with both layouts use this shadow
			shadow::Layout layout;
		} g_regions[kShadowClassCount];

		struct ModLayout
		{
			std::uintptr_t begin, end;
			std::string    name;
			bool           layout17;
			unsigned       classes;  // bit per ShadowClass
		};

		SRWLOCK                 g_lock = SRWLOCK_INIT;
		std::vector<ModLayout>  g_mods;
		bool                    g_game17 = false;
		PVOID                   g_veh = nullptr;
		bool                    g_ready = false;  // at least one class is ready
		volatile LONG64         g_faults = 0, g_unresolved = 0, g_gameSide = 0, g_gReads = 0;

		struct Stat
		{
			unsigned long long count{ 0 };
			std::uint64_t      realOff{ 0 };
			bool               write{ false };
			std::uintptr_t     firstRip{ 0 };
#if SKB_TRACE
			// TEST-ONLY (trace build): what the flow events need. Filled under g_lock; c/tr indexed [target][write].
			const char*        cls{ nullptr };
			std::string        plugin;  // empty = game code
			bool               layout17{ false };
			bool               whole{ false };
			unsigned long long c[3][2]{};
			unsigned long long tr[3][2]{};
			std::int64_t       lastQpc{ 0 };
#endif
		};
		struct StatKey
		{
			int           cls, mod;  // mod: index into g_mods, -1 = game code
			shadow::Rule  rule;      // game code only
			std::uint64_t off;       // in the plugin's layout
			bool          operator<(const StatKey& o) const { return std::tie(cls, mod, rule, off) < std::tie(o.cls, o.mod, o.rule, o.off); }
		};
		std::map<StatKey, Stat> g_stats;  // looked up on every access: no strings in the key

		std::string stat_name(const StatKey& s)  // under g_lock
		{
			return std::string(kClasses[s.cls].name) + " " +
			       (s.mod >= 0 ? g_mods[static_cast<std::size_t>(s.mod)].name : std::string("<game code> [") + shadow::rule_name(s.rule) + "]");
		}
		unsigned                                              g_logged = 0;

		// Registers redirected for the instruction now single-stepping (at most two shadow operands per instruction).
		struct Redirect
		{
			int     reg{ -1 };
			DWORD64 orig{ 0 };
			DWORD64 expect{ 0 };
		};
		struct Pending
		{
			int            n{ 0 };
			Redirect       r[2];
			shadow::Insn   insn;
			DWORD64        rip{ 0 };
		};
		thread_local Pending      t_pending;
		thread_local int          t_lastLayout = -1;  // 0 = 1.6 layout, 1 = 1.7 layout
		thread_local std::int64_t t_hint[kShadowClassCount] = { -1, -1, -1 };  // plugin-passed base, per class (resolve_game)
		thread_local bool         t_gameWhole[kShadowClassCount] = {};  // game code used the whole object since the plugin last ran

		DWORD64* reg_ptr(CONTEXT* c, int r)
		{
			switch (r) {
			case 0: return &c->Rax;
			case 1: return &c->Rcx;
			case 2: return &c->Rdx;
			case 3: return &c->Rbx;
			case 4: return &c->Rsp;
			case 5: return &c->Rbp;
			case 6: return &c->Rsi;
			case 7: return &c->Rdi;
			case 8: return &c->R8;
			case 9: return &c->R9;
			case 10: return &c->R10;
			case 11: return &c->R11;
			case 12: return &c->R12;
			case 13: return &c->R13;
			case 14: return &c->R14;
			case 15: return &c->R15;
			default: return nullptr;
			}
		}

		int mod_for(std::uintptr_t ip)  // index into g_mods (entries are only added), -1 = none
		{
			for (std::size_t i = 0; i < g_mods.size(); ++i) {
				if (ip >= g_mods[i].begin && ip < g_mods[i].end) {
					return static_cast<int>(i);
				}
			}
			return -1;
		}

		// Readable bytes at `ip`, up to the 15 an instruction can have: never read past the end of the code's region
		// inside the exception handler.
		std::size_t code_avail(DWORD64 ip)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (!VirtualQuery(reinterpret_cast<const void*>(ip), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) {
				return 0;
			}
			const auto end = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
			return static_cast<std::size_t>(std::min<std::uintptr_t>(15, end - static_cast<std::uintptr_t>(ip)));
		}

		// The instruction at `ip`, decoded once per place and thread. The bytes are compared each time, because a hook can
		// replace the code; the instruction just ran, so its own bytes are readable.
		const shadow::Insn& decode_at(DWORD64 ip)
		{
			struct Slot
			{
				DWORD64      ip{ 0 };
				std::uint8_t bytes[15]{};
				shadow::Insn insn;
			};
			thread_local Slot t_slots[64];
			Slot&             s = t_slots[(ip ^ (ip >> 6)) & 63];
			const auto*       p = reinterpret_cast<const std::uint8_t*>(ip);
			if (s.ip != ip || !s.insn.len || std::memcmp(s.bytes, p, s.insn.len) != 0) {
				s.ip = ip;
				s.insn = shadow::decode(p, code_avail(ip));
				std::memcpy(s.bytes, p, std::min<std::size_t>(s.insn.len, sizeof(s.bytes)));
			}
			return s.insn;
		}

		// The register that holds the pointer the instruction dereferences (base, else a scale-1 index), or -1.
		int pick_reg(const shadow::Insn& d, CONTEXT* c, std::uintptr_t fault)
		{
			if (!d.ok) {
				return -1;
			}
			const auto near_fault = [&](int r) {
				if (r < 0) {
					return false;
				}
				const DWORD64 v = *reg_ptr(c, r);
				return v + 0x100000 >= fault && v <= fault + 0x100000;
			};
			const int reg = near_fault(d.base) ? d.base : (d.scale == 1 && near_fault(d.index) ? d.index : -1);
			return reg == 4 ? -1 : reg;
		}

		void log_refused(const char* what, const char* cls, CONTEXT* c, const char* why)
		{
			InterlockedIncrement64(&g_unresolved);
			const auto* b = reinterpret_cast<const std::uint8_t*>(c->Rip);
			const auto  n = std::min<std::size_t>(code_avail(c->Rip), 8);
			std::string bytes;
			for (std::size_t i = 0; i < n; ++i) {
				char t[4];
				std::snprintf(t, sizeof(t), i ? " %02X" : "%02X", b[i]);
				bytes += t;
			}
			logf("[shadow] REFUSED %s on %s at RIP %p (bytes %s): %s. Left to fault: the game stops here instead of touching the "
				 "wrong memory.",
				what, cls, reinterpret_cast<void*>(c->Rip), bytes.c_str(), why);
		}

		// Point `reg` at `target` for this one instruction (it reads/writes `fault` through `reg`).
		bool redirect(CONTEXT* c, const shadow::Insn& d, int reg, std::uintptr_t fault, std::uintptr_t target)
		{
			Pending& p = t_pending;
			if (p.n > 0 && p.rip != c->Rip) {
				p.n = 0;  // stale (the previous instruction raised something else before its single step): start over
			}
			if (p.n >= 2) {
				return false;
			}
			for (int i = 0; i < p.n; ++i) {
				if (p.r[i].reg == reg) {
					return false;  // the same register faulted twice: not something this redirect understands
				}
			}
			DWORD64* rp = reg_ptr(c, reg);
			p.r[p.n] = { reg, *rp, *rp + (target - fault) };
			*rp = p.r[p.n].expect;
			++p.n;
			p.insn = d;
			p.rip = c->Rip;
			c->EFlags |= 0x100;  // trap after this one instruction
			return true;
		}

		// A redirected read-modify-write landed on the read-only zero page: send the write to the scratch page.
		bool zero_to_scratch(CONTEXT* c, std::uintptr_t fault)
		{
			for (auto& rg : g_regions) {
				if (!rg.ready) {
					continue;
				}
				const auto z = reinterpret_cast<std::uintptr_t>(rg.zero);
				if (fault < z || fault >= z + kPage) {
					continue;
				}
				Pending& p = t_pending;
				for (int i = 0; i < p.n && p.rip == c->Rip; ++i) {
					DWORD64* rp = reg_ptr(c, p.r[i].reg);
					if (*rp + 0x1000 >= z && *rp < z + 2 * kPage) {
						const auto delta = reinterpret_cast<std::uintptr_t>(rg.scratch) - z;
						*rp += delta;
						p.r[i].expect += delta;
						return true;
					}
				}
			}
			return false;
		}

		LONG CALLBACK on_exception(EXCEPTION_POINTERS* ep)
		{
			const auto* er = ep->ExceptionRecord;
			CONTEXT*    c = ep->ContextRecord;
			if (er->ExceptionCode == EXCEPTION_SINGLE_STEP) {
				Pending& p = t_pending;
				if (p.n == 0) {
					return EXCEPTION_CONTINUE_SEARCH;
				}
				for (int i = 0; i < p.n; ++i) {
					DWORD64* rp = reg_ptr(c, p.r[i].reg);
					*rp = shadow::restore(p.insn, p.r[i].reg, p.r[i].orig, p.r[i].expect, *rp);
				}
				p.n = 0;
				c->EFlags &= ~0x100ull;
				return EXCEPTION_CONTINUE_EXECUTION;
			}
			if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2 || !g_ready) {
				return EXCEPTION_CONTINUE_SEARCH;
			}
			const auto fault = static_cast<std::uintptr_t>(er->ExceptionInformation[1]);
			const bool write = er->ExceptionInformation[0] == 1;
			if (write && zero_to_scratch(c, fault)) {
				return EXCEPTION_CONTINUE_EXECUTION;
			}
			int cls = -1;
			for (int i = 0; i < kShadowClassCount; ++i) {
				const auto rb = reinterpret_cast<std::uintptr_t>(g_regions[i].base);
				if (g_regions[i].ready && fault >= rb && fault < rb + g_regions[i].total) {
					cls = i;
					break;
				}
			}
			if (cls < 0) {
				return EXCEPTION_CONTINUE_SEARCH;
			}
			Region&            r = g_regions[cls];
			const ClassDef&    k = kClasses[cls];
			const shadow::Insn d = decode_at(c->Rip);
			int                reg = pick_reg(d, c, fault);
			if (reg < 0 && d.ok && d.base >= 0 && d.index >= 0 && fault >= reinterpret_cast<std::uintptr_t>(r.g) &&
				fault < reinterpret_cast<std::uintptr_t>(r.g) + kPage) {
				// The global read as [offset + module base] (CommonLib REL::ID): neither register is near the shadow
				// global, their sum is. Only for the global page: member accesses keep the near-the-fault rule.
				reg = shadow::pick_sum_reg(d, *reg_ptr(c, d.base), *reg_ptr(c, d.index), fault);
			}
			if (const auto why = shadow::check(d, reg); why != shadow::Refusal::none) {
				log_refused(write ? "write" : "read", k.name, c, shadow::refusal_name(why));
				return EXCEPTION_CONTINUE_SEARCH;
			}

			// G: the global as the plugin sees it.
			if (fault >= reinterpret_cast<std::uintptr_t>(r.g) && fault < reinterpret_cast<std::uintptr_t>(r.g) + kPage) {
				InterlockedIncrement64(&g_gReads);
				const bool live = *reinterpret_cast<void* volatile*>(r.realGlobal) != nullptr;
				const auto target = live ? reinterpret_cast<std::uintptr_t>(r.cell) + (fault - reinterpret_cast<std::uintptr_t>(r.g)) :
				                           r.realGlobal + (fault - reinterpret_cast<std::uintptr_t>(r.g));
				if (write) {
					log_refused("write", (std::string(k.name) + " global").c_str(), c, "a plugin may not replace the game's singleton pointer");
					return EXCEPTION_CONTINUE_SEARCH;
				}
				if (!redirect(c, d, reg, fault, target)) {
					log_refused("read", (std::string(k.name) + " global").c_str(), c, "more than two shadow operands in one instruction");
					return EXCEPTION_CONTINUE_SEARCH;
				}
				return EXCEPTION_CONTINUE_EXECUTION;
			}

			const auto sb = reinterpret_cast<std::uintptr_t>(r.s);
			if (fault < sb || fault >= sb + r.sBytes) {
				return EXCEPTION_CONTINUE_SEARCH;
			}
			InterlockedIncrement64(&g_faults);
			const std::uint64_t o = fault - sb;
			AcquireSRWLockShared(&g_lock);
			const int  mod = mod_for(static_cast<std::uintptr_t>(c->Rip));
			const bool m = mod >= 0;
			const bool mod17 = m && g_mods[static_cast<std::size_t>(mod)].layout17;
			ReleaseSRWLockShared(&g_lock);

			bool                 plugin17 = false;
			std::uint64_t        ro = 0;
			bool                 exists = true;
			shadow::Rule         rule = shadow::Rule::sameLayout;
			if (m) {
				plugin17 = mod17;
				t_lastLayout = plugin17 ? 1 : 0;
				t_hint[cls] = -1;  // the plugin is running again: a subobject it passed earlier is no longer in use
				t_gameWhole[cls] = false;
				exists = shadow::map_offset(r.layout, o, plugin17, g_game17, ro);
			} else {
				InterlockedIncrement64(&g_gameSide);
				const int layout = t_lastLayout >= 0 ? t_lastLayout : r.pluginLayout;
				if (layout < 0) {
					log_refused(write ? "write" : "read", k.name, c,
						"game code on a shadow pointer, and the plugins using this shadow have different layouts (D2)");
					return EXCEPTION_CONTINUE_SEARCH;
				}
				plugin17 = layout == 1;
				const auto regOff = static_cast<std::int64_t>(*reg_ptr(c, reg) - sb);
				const auto a = shadow::resolve_game(r.layout, plugin17, g_game17, regOff, o, t_hint[cls], t_gameWhole[cls], write);
				if (regOff == 0) {
					t_gameWhole[cls] = true;
				}
				rule = a.rule;
				exists = a.exists;
				ro = a.real;
				if (a.rule == shadow::Rule::pluginBase) {
					t_hint[cls] = static_cast<std::int64_t>(a.pluginBase);
				}
			}
			const auto real = *reinterpret_cast<std::uint8_t* volatile*>(r.realGlobal);
			const auto page_off = static_cast<std::uintptr_t>(o & 0x7FF);  // keeps the alignment; leaves room for 64-byte accesses
			std::uintptr_t target;
			if (!real || !exists) {
				target = reinterpret_cast<std::uintptr_t>(write ? r.scratch : r.zero) + page_off;
			} else {
				target = reinterpret_cast<std::uintptr_t>(real) + ro;
			}

			{
				AcquireSRWLockExclusive(&g_lock);
				Stat& st = g_stats[{ cls, mod, rule, o }];
				const bool first = st.count++ == 0;
				st.realOff = ro;
				st.write = st.write || write;
				if (first) {
					st.firstRip = static_cast<std::uintptr_t>(c->Rip);
				}
#if SKB_TRACE
				if (trace::want_flows()) {
					if (first) {
						st.cls = k.name;
						st.plugin = m ? g_mods[static_cast<std::size_t>(mod)].name : std::string();
						st.layout17 = plugin17;
						st.whole = !m && rule == shadow::Rule::gameLayout;
					}
					LARGE_INTEGER q{};
					QueryPerformanceCounter(&q);
					st.lastQpc = q.QuadPart;
					++st.c[!real ? 1 : (!exists ? 2 : 0)][write ? 1 : 0];
				}
#endif
				const bool doLog = first && g_logged < 400;
				std::string who;
				if (doLog) {
					++g_logged;
					who = m ? g_mods[static_cast<std::size_t>(mod)].name : std::string("<game code>");
				}
				ReleaseSRWLockExclusive(&g_lock);
				if (doLog) {
					char ro_s[32];
					std::snprintf(ro_s, sizeof(ro_s), "real +0x%llX", static_cast<unsigned long long>(ro));
					logf("[shadow] %s %s %s+0x%llX (%s layout%s%s) -> %s at RIP %p", who.c_str(), write ? "writes" : "reads", k.name, static_cast<unsigned long long>(o),
						plugin17 ? "1.7" : "1.6", m ? "" : ", ", m ? "" : shadow::rule_name(rule),
						!real ? (write ? "discarded (object not created yet)" : "zeros (object not created yet)") :
						!exists ? (write ? "discarded (member does not exist in this runtime)" : "zeros (member does not exist in this runtime)") : ro_s,
						reinterpret_cast<void*>(c->Rip));
				}
			}
			if (!redirect(c, d, reg, fault, target)) {
				log_refused(write ? "write" : "read", k.name, c, "more than two shadow operands in one instruction");
				return EXCEPTION_CONTINUE_SEARCH;
			}
			return EXCEPTION_CONTINUE_EXECUTION;
		}

	}

	bool shadow_init(ShadowClass cls, const Version& game, const std::vector<IdEntry>& gameLib)
	{
		Region&         r = g_regions[cls];
		const ClassDef& k = kClasses[cls];
		if (r.ready) {
			return true;
		}
		const auto it = std::lower_bound(gameLib.begin(), gameLib.end(), k.id, [](const IdEntry& e, std::uint64_t v) { return e.id < v; });
		if (it == gameLib.end() || it->id != k.id) {
			logf("[shadow] %s: ID %llu not in this game's Address Library; shadow unavailable", k.name, static_cast<unsigned long long>(k.id));
			SKB_TRACE_DO(trace::emit("shadow_ready", {}, trace::Fields().s("class", k.name).b("ok", false).s("why", "ID not in this game's Address Library")));
			return false;
		}
		g_game17 = game.at_least(1, 7, 99);
		r.realGlobal = exe_base() + it->offset;
		r.sBytes = (k.bytes + kPage - 1) & ~(kPage - 1);
		r.total = kPage * 2 + r.sBytes + kPage * 2;
		r.base = alloc_near_exe(r.total);
		if (!r.base) {
			logf("[shadow] %s: could not reserve memory near the game image; shadow unavailable", k.name);
			SKB_TRACE_DO(trace::emit("shadow_ready", {}, trace::Fields().s("class", k.name).b("ok", false).s("why", "no memory near the game image")));
			return false;
		}
		r.cell = r.base;
		r.g = r.base + kPage;
		r.s = r.base + 2 * kPage;
		r.zero = r.s + r.sBytes;
		r.scratch = r.zero + kPage;
		*reinterpret_cast<std::uint8_t**>(r.cell) = r.s;
		DWORD old = 0;
		const bool prot = VirtualProtect(r.g, kPage + r.sBytes, PAGE_NOACCESS, &old) && VirtualProtect(r.zero, kPage, PAGE_READONLY, &old);
		if (!prot) {
			logf("[shadow] %s: could not protect the shadow pages (GetLastError=%lu); shadow unavailable", k.name, static_cast<unsigned long>(GetLastError()));
			return false;
		}
		r.layout.insertAt = k.insertAt;
		r.layout.inserted = k.inserted;
		r.layout.span = k.bytes;
		r.layout.segments.assign(k.segments, k.segments + k.nSegments);
		r.layout.interiorIsPlugin = k.nSegments != 0;
		if (cls == kShadowInputQueue) {
			r.layout.arrays.assign(std::begin(kInputArrays), std::end(kInputArrays));
		}
		if (k.nSegments) {
			r.layout.gameBases = { 0 };  // no base subobjects: an interior pointer is judged by who computed it (resolve_game)
		} else if (!rtti_exe_class_bases(k.exeName, r.layout.gameBases)) {
			r.layout.gameBases = { 0 };
			logf("[shadow] %s: RTTI of the class not found in SkyrimSE.exe; game code on interior pointers will be logged as ambiguous", k.name);
		} else {
			logf("[shadow] %s: %zu base subobject(s) in the game's layout (for game-code accesses through the shadow)", k.name, r.layout.gameBases.size());
		}
		if (!g_veh) {
			g_veh = AddVectoredExceptionHandler(1, &on_exception);
		}
		r.ready = g_veh != nullptr;
		g_ready = g_ready || r.ready;
		logf("[shadow] EXPERIMENTAL shadow %s ready: game layout %s, global %p (real global SkyrimSE.exe+0x%llX), shadow %p (+0x%zX)", k.name,
			g_game17 ? "1.7" : "1.6", static_cast<void*>(r.g), static_cast<unsigned long long>(it->offset), static_cast<void*>(r.s), r.sBytes);
		SKB_TRACE_DO(trace::emit("shadow_ready", {},
			trace::Fields().s("class", k.name).b("ok", r.ready).s("game_layout", g_game17 ? "1.7" : "1.6").x("real_global", it->offset).u("bytes", r.sBytes)));
		return r.ready;
	}

	std::uint64_t shadow_global_offset(ShadowClass cls)
	{
		return g_regions[cls].ready ? reinterpret_cast<std::uintptr_t>(g_regions[cls].g) - exe_base() : 0;
	}

	std::uint64_t shadow_id(ShadowClass cls) { return kClasses[cls].id; }
	const char*   shadow_name(ShadowClass cls) { return kClasses[cls].name; }

	void shadow_add_module(HMODULE mod, const std::string& name, bool layout17, unsigned classes)
	{
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod);
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const std::uint8_t*>(mod) + dos->e_lfanew);
		AcquireSRWLockExclusive(&g_lock);
		g_mods.push_back({ reinterpret_cast<std::uintptr_t>(mod), reinterpret_cast<std::uintptr_t>(mod) + nt->OptionalHeader.SizeOfImage, name, layout17, classes });
		bool mixed = false;
		for (int i = 0; i < kShadowClassCount; ++i) {
			if (classes & (1u << i)) {
				const int l = layout17 ? 1 : 0;
				if (g_regions[i].pluginLayout == -1) {
					g_regions[i].pluginLayout = l;
				} else if (g_regions[i].pluginLayout != l) {
					g_regions[i].pluginLayout = -2;  // D2: no single plugin layout; game-side accesses need the thread's own
					mixed = true;
				}
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
		if (mixed) {
			logf("[shadow] WARNING: plugins with both the 1.6 and the 1.7 layout now use the same shadow. Game code on a shadow pointer "
				 "is mapped with the layout of the plugin that last ran on that thread; where none did, the access is refused.");
		}
		if (classes & (1u << kShadowPlayer)) {
			logf("[shadow] NOTE: %s gets a shadow player pointer. Game code comparing it with the real player (actor == player) "
				 "sees two different actors (D3); features that depend on that comparison can misbehave.", name.c_str());
		}
		logf("[shadow] %s uses the shadow(s)%s%s%s with the %s layout", name.c_str(), (classes & 1) ? " SkyrimVM" : "", (classes & 2) ? " PlayerCharacter" : "",
			(classes & 4) ? " BSInputEventQueue" : "",
			layout17 ? "1.7" : "1.6");
		SKB_TRACE_DO(trace::emit("shadow_attach", name,
			trace::Fields().s("classes", std::string((classes & 1) ? "SkyrimVM" : "") + ((classes & 1) && (classes & 2) ? "," : "") + ((classes & 2) ? "PlayerCharacter" : ""))
				.s("layout", layout17 ? "1.7" : "1.6")));
	}

#if SKB_TRACE
	// TEST-ONLY. Called by the trace writer thread: one "vm_access" event per (member, target, read/write) that gained
	// accesses since the last call. n = total so far, d = new since the previous event for that key.
	void vm_trace_flush()
	{
		if (!g_ready || !trace::want_flows()) {
			return;
		}
		struct Ev
		{
			std::string        cls, plugin;
			bool               layout17, whole, write;
			int                target;
			std::uint64_t      off, real;
			unsigned long long n, d;
			std::int64_t       qpc;
		};
		std::vector<Ev> out;
		AcquireSRWLockExclusive(&g_lock);
		for (auto& [key, st] : g_stats) {
			for (int tg = 0; tg < 3; ++tg) {
				for (int w = 0; w < 2; ++w) {
					if (st.c[tg][w] != st.tr[tg][w]) {
						out.push_back({ st.cls ? st.cls : "", st.plugin, st.layout17, st.whole, w == 1, tg, key.off, st.realOff, st.c[tg][w],
							st.c[tg][w] - st.tr[tg][w], st.lastQpc });
						st.tr[tg][w] = st.c[tg][w];
					}
				}
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
		static const char* const kTarget[3] = { "real", "pending", "absent" };  // pending: game object not created yet; absent: member does not exist in this runtime
		for (const auto& e : out) {
			trace::emit_at(trace::ms_from_qpc(e.qpc), "vm_access", e.plugin,
				trace::Fields().s("class", e.cls).b("game", e.plugin.empty()).b("whole", e.whole).x("off", e.off).x("real", e.real).b("write", e.write)
					.s("layout", e.layout17 ? "1.7" : "1.6").s("target", kTarget[e.target]).u("n", e.n).u("d", e.d));
		}
	}
#endif

	void vm_shadow_report(const char* when, bool onlyIfChanged)
	{
		if (!g_ready) {
			return;
		}
		// onlyIfChanged: called on frequent events (save, pre-load); stay silent while nothing new was redirected
		static long long s_lastTotal = -1;
		const long long  total = static_cast<long long>(g_faults) + g_gReads + g_gameSide + g_unresolved;
		if (onlyIfChanged && total == s_lastTotal) {
			return;
		}
		s_lastTotal = total;
		logf("[shadow] summary (%s): %lld member access(es), %lld global read(s), %lld from game code, %lld unresolved", when,
			static_cast<long long>(g_faults), static_cast<long long>(g_gReads), static_cast<long long>(g_gameSide), static_cast<long long>(g_unresolved));
		AcquireSRWLockShared(&g_lock);
		for (const auto& [key, st] : g_stats) {
			logf("[shadow]   %s +0x%llX -> +0x%llX %s x%llu (first at %p)", stat_name(key).c_str(), static_cast<unsigned long long>(key.off),
				static_cast<unsigned long long>(st.realOff), st.write ? "written" : "read", st.count, reinterpret_cast<void*>(st.firstRip));
		}
		ReleaseSRWLockShared(&g_lock);
	}

	// Static evidence: an immediate 400475 (the SkyrimVM singleton ID) in code, followed within 256 bytes by
	// mov r64,[r64+0x200] (1.6 layout) or [r64+0x210] (1.7 layout). Heuristic; the log shows each site.
	VmScan scan_vm_layout(const std::wstring& path)
	{
		VmScan out;
		std::vector<std::uint8_t> d;
		std::string               err;
		if (!read_file(path, d, err) || d.size() < 0x400) {
			return out;
		}
		const auto pe = *reinterpret_cast<const std::uint32_t*>(&d[0x3C]);
		if (pe + 0x108 > d.size()) {
			return out;
		}
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(&d[pe]);
		const auto* sec = IMAGE_FIRST_SECTION(nt);
		for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
			if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
				continue;
			}
			const std::size_t lo = sec[i].PointerToRawData, hi = std::min<std::size_t>(d.size(), lo + sec[i].SizeOfRawData);
			const std::uint8_t idb[4] = { 0x5B, 0x1C, 0x06, 0x00 };  // 400475
			for (std::size_t p = lo; p + 4 <= hi; ++p) {
				if (std::memcmp(&d[p], idb, 4) != 0) {
					continue;
				}
				out.idRefs++;
				for (std::size_t q = p + 4; q + 7 <= std::min(hi, p + 260); ++q) {
					const std::uint8_t rex = d[q], op = d[q + 1], modrm = d[q + 2];
					if ((rex & 0xF8) != 0x48 || op != 0x8B || (modrm >> 6) != 2 || (modrm & 7) == 4) {
						continue;
					}
					const auto disp = *reinterpret_cast<const std::uint32_t*>(&d[q + 3]);
					if (disp == 0x200 || disp == 0x210) {
						(disp == 0x210 ? out.votes17 : out.votes16)++;
						out.sites.push_back(static_cast<std::uint32_t>(q - lo + sec[i].VirtualAddress));
						break;
					}
				}
			}
		}
		// Singletons reached through a VariantID table in read-only data instead of an immediate (idscan.h):
		// RELOCATION_ID(514315, 400475) SkyrimVM, RELOCATION_ID(517014, 403521) PlayerCharacter.
		idscan::Image img;
		if (idscan::parse(d, img)) {
			const auto vm = idscan::singleton_tables(img, 514315, 400475, 0x200, 0x210);
			out.idRefs += vm.tables;
			out.votes16 += vm.votes16;
			out.votes17 += vm.votes17;
			out.sites.insert(out.sites.end(), vm.sites.begin(), vm.sites.end());
			out.idTables = vm.tables;
			out.playerRefs += idscan::singleton_tables(img, 517014, 403521, 0, 0).tables;
			out.inputQueueRefs += idscan::singleton_tables(img, 520856, 407374, 0, 0).tables;
		}
		out.layout = out.votes17 > out.votes16 ? 17 : (out.votes16 > out.votes17 ? 16 : 0);
		// PlayerCharacter: singleton ID 403521 in code, and RTTI of sinks for the event sources that moved in 1.7.99.
		// Code sections only: the 4 bytes occur by chance in data (D4). Also BGSDefaultObjectManager::GetSingleton (13894,
		// RELOCATION_ID(10878, 13894)): default objects from index 188 moved in 1.7.99 (G1, detection only).
		const std::uint8_t dob[4] = { 0x46, 0x36, 0x00, 0x00 };  // 13894
		const std::uint8_t pid[4] = { 0x41, 0x28, 0x06, 0x00 };  // 403521
		const std::uint8_t qid[4] = { 0x4E, 0x37, 0x06, 0x00 };  // 407374 (BSInputEventQueue singleton)
		for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
			if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
				continue;
			}
			const std::size_t lo = sec[i].PointerToRawData, hi = std::min<std::size_t>(d.size(), lo + sec[i].SizeOfRawData);
			for (std::size_t p = lo; p + 4 <= hi; ++p) {
				if (std::memcmp(&d[p], pid, 4) == 0) {
					out.playerRefs++;
				}
				if (std::memcmp(&d[p], qid, 4) == 0) {
					out.inputQueueRefs++;
				}
				if (p > lo && d[p - 1] >= 0xB8 && d[p - 1] <= 0xBF && std::memcmp(&d[p], dob, 4) == 0) {  // mov r32, imm32 (small value: avoid chance matches)
					out.defaultObjectRefs++;
				}
			}
		}
		// As the complete RTTI type name of a sink class (D4: a bare substring also matched unrelated names).
		const std::string text(d.begin(), d.end());
		for (const char* ev : { "BGSActorCellEvent", "BGSActorDeathEvent", "PositionPlayerEvent" }) {
			const std::string td = std::string(".?AV?$BSTEventSink@U") + ev + "@RE@@@RE@@";
			if (text.find(td + '\0') != std::string::npos) {
				out.playerSinks.push_back(ev);
			}
		}
		return out;
	}
}
