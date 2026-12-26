// Patch audit and patch guard: what hosted plugins write into SkyrimSE.exe.
//
// Why: Address Library translation makes every ID point at the right place on the new runtime, but many
// plugins patch *inside* a function: "ID + 0x7B" where 0x7B was read off the 1.6.1170 machine code. If
// 1.7.x compiled that function differently, the same offset lands in the middle of another instruction.
// The plugin then overwrites game code that is not the call it meant to hook, and the game crashes later,
// in game code, with no plugin frame on the stack. No ID table can fix that; the bridge can only see it.
//
// How (no game code is hooked; only the hosted plugin's own import table, like interpose.cpp):
//   CommonLibSSE-NG REL::safe_write / safe_fill (src/REL/Relocation.cpp:7-30, verified in lib/), the
//   trampoline and MinHook all call VirtualProtect(target, n, PAGE_EXECUTE_READWRITE) before writing and
//   VirtualProtect(target, n, old) after. The interposer sees both calls, so the bridge knows the address,
//   the size, the bytes before and the bytes after.
//
// Judgement for a write into executable code at "nearest ID + delta" (patchsite.cpp holds the site logic):
//   no Address Library ID nearby     cannot be verified: BLOCKED
//   delta == 0                       function start (MinHook, whole-function replacement): ok, unless the write
//                                    is longer than the function's region (it would run into the next function)
//   delta > 0                        the game's code is decoded from the function start to the site
//     starts inside an instruction   BLOCKED, whatever the spans say
//     cannot be decoded / runs past the function
//                                    BLOCKED
//     one whole call/jmp/jcc of exactly the size written (a hook site)
//                                    ok if the ID's span is unchanged, warned if it changed
//     starts on an instruction boundary, anything else (byte patch, NOP fill, jump over several instructions)
//                                    warned if the span is unchanged, BLOCKED if it changed
// The span is the distance to the next ID present in both Address Libraries. An equal span is weak evidence
// that the function was not recompiled; it is never enough on its own. Until 0.7.4 it was: any in-function
// write was approved when the span was equal. Counterexample (tests/patchguard_test.cpp): ID 40445 has span
// 0xAB0 in 1.6.1170 and 1.7.104, but the call at +0x282 moved to +0x268 and +0x282 is now inside a mulss.
// What stays unverifiable: that a call found at the site is the same call the plugin meant. The bridge has
// only the running exe, not the one the plugin was built for.
// A vtable write is located from SkyrimSE.exe's own RTTI. A slot at or after an index where 1.7.99 inserted
// virtual functions (rtti.cpp kChanges) now belongs to a different function: BLOCKED when patch_guard=1.
//
// Blocking = the VirtualProtect call fails. CommonLibSSE-NG's safe_write then skips the memcpy (the assert
// is compiled out in release builds), so the feature behind that patch is missing instead of corrupting game
// code. Other libraries may react differently; every refusal is logged with the plugin name.
#include "common.h"
#include "patchsite.h"
#include "sitemap.h"
#include "trace.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>

namespace bridge
{
	namespace
	{
		struct Off
		{
			std::uint64_t offset, id;
			bool operator<(const Off& o) const { return offset < o.offset; }
		};

		struct Pending
		{
			std::uintptr_t addr;
			std::size_t    size;
			std::string    module;
			std::uint8_t   before[16];
			std::size_t    n;
			std::string    where;
			std::string    note;
			// A hook-site move (see Move below): the call this 5-byte write means is at newAddr in this game.
			bool                        move{ false };
			std::uintptr_t              newAddr{ 0 };
			std::uint64_t               siteId{ 0 }, siteOld{ 0 }, siteNew{ 0 };
			std::vector<std::uint64_t*> known;
		};

		struct Counts
		{
			unsigned ok{ 0 }, warned{ 0 }, blocked{ 0 }, notRestored{ 0 }, moved{ 0 };
		};

		SRWLOCK                       g_lock = SRWLOCK_INIT;
		bool                          g_ready = false;
		bool                          g_guard = false;
		struct Target
		{
			Version                    version{};
			std::vector<Off>           cur;        // IDs present in both libraries, by current offset
			std::vector<IdEntry>       leg;        // the plugin's library, by ID
			std::vector<std::uint64_t> legCommon;  // its offsets of the same IDs, sorted
		};
		struct ModTarget
		{
			const Target* target{ nullptr };
			int           direction{ 0 };
		};
		std::vector<IdEntry>                g_current;  // the game's library, by ID
		std::deque<Target>                  g_targets;  // one per plugin target version (stable addresses)
		std::map<std::string, ModTarget>    g_modTarget;
		std::vector<Pending>          g_pending;
		std::map<std::string, Counts> g_counts;
		std::map<std::string, std::vector<std::pair<std::uint64_t, std::uint64_t>>> g_allow;  // module -> (ID, offset)
		unsigned                      g_lines = 0;
		constexpr unsigned            kMaxLines = 4000;

		bool writable(DWORD p)
		{
			p &= 0xFF;
			return p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
		}

		bool executable(std::uint64_t a)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (!a || !VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) {
				return false;
			}
			const DWORD p = mbi.Protect & 0xFF;
			return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
		}

		std::string hex(const std::uint8_t* b, std::size_t n)
		{
			std::string s;
			char        t[4];
			for (std::size_t i = 0; i < n; ++i) {
				std::snprintf(t, sizeof(t), i ? " %02X" : "%02X", b[i]);
				s += t;
			}
			return s;
		}

		struct Span
		{
			bool          found{ false };
			std::uint64_t id{ 0 }, delta{ 0 }, now{ 0 }, then{ 0 };
		};

		// Nearest ID at or below `rva` that exists in both libraries, and its span in each.
		Span span_of(const Target& t, std::uint64_t rva)
		{
			Span s;
			const auto& g_cur = t.cur;
			const auto& g_leg = t.leg;
			const auto& g_legCommon = t.legCommon;
			auto it = std::upper_bound(g_cur.begin(), g_cur.end(), Off{ rva, ~0ull });
			if (it == g_cur.begin()) {
				return s;
			}
			const auto cur = std::prev(it);
			if (rva - cur->offset >= 0x10000) {
				return s;
			}
			s.found = true;
			s.id = cur->id;
			s.delta = rva - cur->offset;
			s.now = it != g_cur.end() ? it->offset - cur->offset : 0;
			const auto le = std::lower_bound(g_leg.begin(), g_leg.end(), cur->id, [](const IdEntry& e, std::uint64_t v) { return e.id < v; });
			if (le != g_leg.end() && le->id == cur->id) {
				const auto nx = std::upper_bound(g_legCommon.begin(), g_legCommon.end(), le->offset);
				s.then = nx != g_legCommon.end() ? *nx - le->offset : 0;
			}
			return s;
		}

		enum class Kind
		{
			ok,
			warn,
			block
		};

		Kind judge(const std::string& module, std::uintptr_t addr, std::size_t n, const std::uint8_t* b, std::size_t have, std::string& where, std::string& note)
		{
			const std::uintptr_t eb = exe_base();
			const std::uint64_t  rva = addr - eb;
			char                 buf[512];
			const auto           mt = g_modTarget.find(module);
			const Target*        tg = mt != g_modTarget.end() ? mt->second.target : nullptr;
			const int            dir = mt != g_modTarget.end() ? mt->second.direction : 0;
			const Span           s = tg ? span_of(*tg, rva) : Span{};
			if (s.found) {
				std::snprintf(buf, sizeof(buf), "SkyrimSE.exe+0x%llX (ID %llu+0x%llX)", static_cast<unsigned long long>(rva),
					static_cast<unsigned long long>(s.id), static_cast<unsigned long long>(s.delta));
			} else {
				std::snprintf(buf, sizeof(buf), "SkyrimSE.exe+0x%llX", static_cast<unsigned long long>(rva));
			}
			where = buf;

			if (s.found) {
				if (const auto a = g_allow.find(module); a != g_allow.end()) {
					for (const auto& [id, off] : a->second) {
						if (id == s.id && off == s.delta) {
							note = "allowed by compat\\<plugin>.patches";
							return Kind::ok;
						}
					}
				}
			}

			if (!exe_rva_exec(rva)) {
				// Data. A vtable slot if an RTTI locator precedes a nearby 8-aligned address.
				// Walk back over code pointers only; the first address preceded by a valid RTTI locator is the vtable.
				for (std::uint64_t k = 0; addr % 8 == 0 && k < 512 && addr >= eb + 8 * k + 8; ++k) {
					const std::uint64_t entry = *reinterpret_cast<const std::uint64_t*>(addr - 8 * k);
					if (k > 0 && !executable(entry)) {
						break;  // not inside a vtable (slots already hooked by a plugin point at its executable code)
					}
					GameVtableInfo vi;
					if (!rtti_exe_vtable(addr - 8 * k, vi)) {
						continue;
					}
					const unsigned slot = static_cast<unsigned>(k);
					if (vi.changed && dir != 0 && !vi.exactInsert) {
						std::snprintf(buf, sizeof(buf),
							"vtable %s+0x%X slot %u. %s gained %u slot(s) in 1.7.99 at a position that is not known, so no slot can be "
							"mapped between the plugin's runtime and this game",
							vi.cls.c_str(), vi.subobject, slot, vi.base.c_str(), vi.added);
						note = buf;
						return Kind::block;
					}
					if (vi.changed && dir < 0 && slot >= vi.insertAt) {
						const int now = slot >= vi.insertAt + vi.added ? static_cast<int>(slot - vi.added) : -1;
						std::snprintf(buf, sizeof(buf),
							"vtable %s+0x%X slot %u. The plugin was built for 1.7.99+, where %s has %u more slot(s) from index %u; on this game "
							"slot %u is a different function, and the function the plugin meant is %s",
							vi.cls.c_str(), vi.subobject, slot, vi.base.c_str(), vi.added, vi.insertAt, slot,
							now >= 0 ? ("slot " + std::to_string(now)).c_str() : "not present in this runtime");
						note = buf;
						return Kind::block;
					}
					if (vi.changed && dir > 0 && slot >= vi.insertAt) {
						const int was = slot >= vi.insertAt + vi.added ? static_cast<int>(slot - vi.added) : -1;
						std::snprintf(buf, sizeof(buf),
							"vtable %s+0x%X slot %u. %s gained %u slot(s) at index %u in 1.7.99: slot %u now holds %s; a plugin built for "
							"1.6.1170 that patches slot %u meant the function that is now slot %u",
							vi.cls.c_str(), vi.subobject, slot, vi.base.c_str(), vi.added, vi.insertAt, slot,
							was >= 0 ? ("what 1.6.1170 had at slot " + std::to_string(was)).c_str() : "a function that did not exist in 1.6.1170",
							slot, slot + vi.added);
						note = buf;
						return Kind::block;
					}
					std::snprintf(buf, sizeof(buf), "vtable %s+0x%X slot %u%s", vi.cls.c_str(), vi.subobject, slot,
						vi.changed                ? " (before the inserted slots: unchanged)" :
						vi.otherSubobjectChanged  ? " (this vtable is unchanged; another base of the class gained slots)" :
													"");
					note = buf;
					return Kind::ok;
				}
				note = "data";
				return Kind::ok;
			}

			if (!tg) {
				note = "plugin built for this runtime; not judged";
				return Kind::ok;
			}
			if (!s.found) {
				note = "code with no Address Library ID within 64 KB: this site cannot be verified against the plugin's runtime";
				return Kind::block;
			}

			const bool spanSame = s.now && s.then && s.now == s.then;
			char       spans[96];
			if (s.then) {
				std::snprintf(spans, sizeof(spans), "ID span 0x%llX in the plugin's runtime, 0x%llX now", static_cast<unsigned long long>(s.then),
					static_cast<unsigned long long>(s.now));
			} else {
				std::snprintf(spans, sizeof(spans), "ID span unknown in the plugin's runtime, 0x%llX now", static_cast<unsigned long long>(s.now));
			}

			// The function this write is in: from the exe's unwind data, else from the ID (leaf functions have none).
			std::uint64_t anchor = rva - s.delta, region = s.now;
			if (std::uint64_t fb = 0, fr = 0; exe_func_region(rva, fb, fr)) {
				anchor = fb;
				region = fr;
			}

			if (s.delta == 0) {
				if (region && n > region) {
					std::snprintf(buf, sizeof(buf), "%zu-byte write at a function start whose region is 0x%llX bytes: it would run into the next function",
						n, static_cast<unsigned long long>(region));
					note = buf;
					return Kind::block;
				}
				note = "function start";
				return Kind::ok;
			}

			// Instruction boundaries are those of the code as it is in memory now. An earlier hook in the same
			// function that left torn bytes behind can make the sweep fail; that blocks (fail closed).
			constexpr std::uint64_t kMaxSweep = 0x40000;
			const std::uint64_t     left = exe_rva_exec_left(anchor);
			const std::uint64_t     off = rva - anchor;
			SiteInfo                si;
			if (left && off < kMaxSweep) {
				const std::uint64_t avail = std::min<std::uint64_t>({ left, region ? region + 16 : off + n + 16, kMaxSweep + 64 });
				si = analyze_site(reinterpret_cast<const std::uint8_t*>(eb + anchor), static_cast<std::size_t>(avail), static_cast<std::size_t>(off), n,
					static_cast<std::size_t>(region));
			}
			const SiteVerdict v = judge_site(si, spanSame);
			const std::string was = hex(b, std::min<std::size_t>(have, 8));
			switch (si.shape) {
			case SiteShape::hook:
				std::snprintf(buf, sizeof(buf), "in-function +0x%llX: the %s a %zu-byte hook replaces is there, on an instruction boundary (%s%s)",
					static_cast<unsigned long long>(s.delta), si.hookKind, n, spans,
					spanSame ? "" : "; the function changed size, so it may not be the same instruction the plugin meant");
				break;
			case SiteShape::midInstruction:
				std::snprintf(buf, sizeof(buf),
					"in-function +0x%llX is inside a %zu-byte instruction that starts %llu byte(s) earlier (the game has %s here; %s). The offset was "
					"taken from other code and misses on this runtime%s",
					static_cast<unsigned long long>(s.delta), si.insnLen, static_cast<unsigned long long>(off - si.insnStart), was.c_str(), spans,
					spanSame ? ", although the span is unchanged" : "");
				break;
			case SiteShape::crossesLimit:
				std::snprintf(buf, sizeof(buf), "%zu-byte write at in-function +0x%llX runs past the end of the function's region (0x%llX bytes)", n,
					static_cast<unsigned long long>(s.delta), static_cast<unsigned long long>(region));
				break;
			case SiteShape::undecodable:
				std::snprintf(buf, sizeof(buf),
					"in-function +0x%llX: the game's code before or under this %zu-byte write could not be decoded, so the site cannot be verified (%s)",
					static_cast<unsigned long long>(s.delta), n, spans);
				break;
			default:
				std::snprintf(buf, sizeof(buf),
					"%zu-byte write at in-function +0x%llX starts on an instruction boundary (%s; the game has %s here) but is not a call/jump hook: "
					"the bytes were chosen for the plugin's runtime and cannot be checked here (%s)",
					n, static_cast<unsigned long long>(s.delta),
					si.shape == SiteShape::wholeInsns ? "covers whole instructions" :
						(si.shape == SiteShape::insideFirst ? "inside one instruction" : "ends inside a later instruction"),
					was.c_str(), spans);
				break;
			}
			note = buf;
			return v == SiteVerdict::ok ? Kind::ok : (v == SiteVerdict::warn ? Kind::warn : Kind::block);
		}

		void line(const char* fmt, ...)
		{
			if (g_lines >= kMaxLines) {
				return;
			}
			if (++g_lines == kMaxLines) {
				logf("[patch] log limit reached; further writes are counted only");
				return;
			}
			char    buf[1400];
			va_list ap;
			va_start(ap, fmt);
			std::vsnprintf(buf, sizeof(buf), fmt, ap);
			va_end(ap);
			logf("%s", buf);
		}

		// ---- hook-site moves (sitemap.h) ----
		// A plugin built for the table's older build writes a 5-byte hook at "ID + offset" inside a function that
		// changed, and the table says the call it means is at another offset in this game. The plugin cannot be told
		// to write elsewhere, so its write is let through, undone as soon as its protection call for the place comes
		// (or at the next settle), and the same hook is written at the call's place in this game once the plugin's
		// handler has returned (patch_audit_settle). The plugin also read "the function this call goes to" from the
		// old place, which is not a call here: that value is found in the plugin's own data and corrected.
		struct Move
		{
			std::string                 module, where;
			std::uintptr_t              oldAddr{ 0 }, newAddr{ 0 };
			std::uint64_t               id{ 0 }, oldOff{ 0 }, newOff{ 0 };
			std::uint8_t                wrote[5]{};
			sitemap::Written            kind{ sitemap::Written::nothing };
			std::uint64_t               saved{ 0 };  // what the plugin read at the old place as the call's target
			std::vector<std::uint64_t*> known;       // places in the plugin that held that value before the hook
		};
		bool              g_sites = false;
		sitemap::Index    g_siteIndex;
		std::vector<Move> g_moves;

		// A saved "original function" that is not code and was not found in the plugin's data (kept on the heap): a call
		// to it faults at that address, and this sends it on to the function the plugin meant.
		struct Redirect
		{
			std::atomic<std::uint64_t> from{ 0 }, to{ 0 };
		};
		Redirect              g_redirect[64];
		std::atomic<unsigned> g_redirects{ 0 };
		PVOID                 g_redirectVeh = nullptr;

		LONG CALLBACK on_redirect(EXCEPTION_POINTERS* ep)
		{
			if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) {
				return EXCEPTION_CONTINUE_SEARCH;
			}
			const std::uint64_t ip = ep->ContextRecord->Rip;
			const unsigned      n = g_redirects.load(std::memory_order_acquire);
			for (unsigned i = 0; i < n; ++i) {
				if (g_redirect[i].from.load(std::memory_order_relaxed) == ip) {
					ep->ContextRecord->Rip = g_redirect[i].to.load(std::memory_order_relaxed);
					return EXCEPTION_CONTINUE_EXECUTION;
				}
			}
			return EXCEPTION_CONTINUE_SEARCH;
		}

		bool add_redirect(std::uint64_t from, std::uint64_t to)
		{
			const unsigned n = g_redirects.load(std::memory_order_relaxed);
			if (n >= std::size(g_redirect)) {
				return false;
			}
			if (!g_redirectVeh && !(g_redirectVeh = AddVectoredExceptionHandler(1, &on_redirect))) {
				return false;
			}
			// Keep the address from ever becoming code: reserve its 64 KB block when nothing is there.
			MEMORY_BASIC_INFORMATION mbi{};
			if (VirtualQuery(reinterpret_cast<const void*>(from), &mbi, sizeof(mbi)) && mbi.State == MEM_FREE) {
				VirtualAlloc(reinterpret_cast<void*>(from & ~0xFFFFull), 0x10000, MEM_RESERVE, PAGE_NOACCESS);
			}
			g_redirect[n].from.store(from, std::memory_order_relaxed);
			g_redirect[n].to.store(to, std::memory_order_relaxed);
			g_redirects.store(n + 1, std::memory_order_release);
			return true;
		}

		bool poke(std::uintptr_t at, const std::uint8_t* bytes, std::size_t n)
		{
			DWORD old = 0, tmp = 0;
			if (!::VirtualProtect(reinterpret_cast<void*>(at), n, PAGE_EXECUTE_READWRITE, &old)) {
				return false;
			}
			std::memcpy(reinterpret_cast<void*>(at), bytes, n);
			::VirtualProtect(reinterpret_cast<void*>(at), n, old, &tmp);
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(at), n);
			return true;
		}

		// Every 8-byte place in the plugin's writable sections that holds `value`.
		std::vector<std::uint64_t*> find_saved(const std::string& module, std::uint64_t value)
		{
			std::vector<std::uint64_t*> out;
			const HMODULE               mod = GetModuleHandleA(module.c_str());
			if (!mod) {
				return out;
			}
			auto* const base = reinterpret_cast<std::uint8_t*>(mod);
			const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
			const auto* sec = IMAGE_FIRST_SECTION(nt);
			for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
				if (!(sec[i].Characteristics & IMAGE_SCN_MEM_WRITE)) {
					continue;
				}
				std::uint8_t*       p = base + sec[i].VirtualAddress;
				std::uint8_t* const end = p + (sec[i].Misc.VirtualSize & ~7u);
				while (p < end) {
					MEMORY_BASIC_INFORMATION mbi{};
					if (!VirtualQuery(p, &mbi, sizeof(mbi))) {
						break;
					}
					std::uint8_t* const stop = (std::min)(end, static_cast<std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize);
					if (mbi.State == MEM_COMMIT && writable(mbi.Protect) && !(mbi.Protect & PAGE_GUARD)) {
						for (auto* q = reinterpret_cast<std::uint64_t*>(p); reinterpret_cast<std::uint8_t*>(q + 1) <= stop; ++q) {
							if (*q == value) {
								out.push_back(q);
							}
						}
					}
					p = stop;
				}
			}
			return out;
		}

		// What the hook-site table says about a 5-byte write: confirm it, refuse it, or turn it into a move.
		void site_check(const std::string& module, std::uintptr_t addr, std::size_t size, Kind& k, Pending& pd)
		{
			if (!g_sites || !g_guard || size != 5 || pd.n < 5 || pd.note.rfind("allowed by compat", 0) == 0) {
				return;
			}
			const auto mt = g_modTarget.find(module);
			if (mt == g_modTarget.end() || !mt->second.target ||
				std::memcmp(mt->second.target->version.v, sitemap::old_version(), sizeof(mt->second.target->version.v)) != 0) {
				return;
			}
			const std::uint64_t rva = addr - exe_base();
			if (!exe_rva_exec(rva)) {
				return;
			}
			const Span           s = span_of(*mt->second.target, rva);
			const sitemap::Query q = sitemap::query(g_siteIndex, rva, s.found ? rva - s.delta : ~0ull);
			char                 buf[512];
			switch (q.where) {
			case sitemap::Where::none:
				return;
			case sitemap::Where::ambiguous:
				k = Kind::block;
				pd.note = "this address is a listed call of two different functions of the plugin's runtime (hook-site map): "
						  "which one the plugin means cannot be told";
				return;
			case sitemap::Where::same:
				if (q.inside && (pd.before[0] == 0xE8 || pd.before[0] == 0xE9)) {
					std::snprintf(buf, sizeof(buf),
						"in-function +0x%X: the same call/jmp as in the plugin's runtime, at the same offset (hook-site map; the function "
						"changed elsewhere)",
						q.oldOffset);
					pd.note = buf;
					k = Kind::ok;
				}
				return;
			case sitemap::Where::moved:
				if (!q.inside && k != Kind::block) {
					k = Kind::block;
					pd.note = "this address is a call that moved in the function before it (hook-site map) and also a hook site of "
							  "the code that is here now: which one the plugin means cannot be told";
					return;
				}
				pd.move = true;
				pd.newAddr = exe_base() + q.start + q.newOffset;
				pd.siteId = q.f->id;
				pd.siteOld = q.oldOffset;
				pd.siteNew = q.newOffset;
				std::snprintf(buf, sizeof(buf),
					"in the plugin's runtime this is the call/jmp at ID %u+0x%X; in this game that call is at +0x%X (hook-site map)",
					q.f->id, q.oldOffset, q.newOffset);
				pd.note = buf;
				k = Kind::ok;
				return;
			}
		}

		// The plugin has written at the old place. Put the game's bytes back and queue the hook for the new place.
		// False: nothing was written yet.
		bool move_written(const Pending& pd, const std::uint8_t* after)
		{
			const sitemap::Written w = sitemap::classify(pd.before, after);
			if (w == sitemap::Written::nothing) {
				return false;
			}
			const bool back = poke(pd.addr, pd.before, 5);
			if (w == sitemap::Written::other || !back) {
				++g_counts[pd.module].blocked;
				line("[patch] %s: BLOCKED 5-byte write at %s (%s -> %s): %s. Only a call/jmp hook or a NOP fill can be moved there. %s; "
					 "the plugin feature behind this patch will not work.",
					pd.module.c_str(), pd.where.c_str(), hex(pd.before, 5).c_str(), hex(after, 5).c_str(), pd.note.c_str(),
					back ? "The game's bytes were put back" : "The game's bytes could NOT be put back");
				return true;
			}
			Move m;
			m.module = pd.module;
			m.where = pd.where;
			m.oldAddr = pd.addr;
			m.newAddr = pd.newAddr;
			m.id = pd.siteId;
			m.oldOff = pd.siteOld;
			m.newOff = pd.siteNew;
			std::memcpy(m.wrote, after, 5);
			m.kind = w;
			m.saved = sitemap::rel32_target(pd.addr, pd.before);
			m.known = pd.known;
			g_moves.push_back(std::move(m));
			line("[patch] %s: 5 bytes at %s: %s -> %s, undone: %s. The hook is written there when the plugin's handler returns.",
				pd.module.c_str(), pd.where.c_str(), hex(pd.before, 5).c_str(), hex(after, 5).c_str(), pd.note.c_str());
			return true;
		}

		void settle_moves()
		{
			// Writes at a moved site whose protection was never restored: the plugin has returned, so they are complete.
			for (auto it = g_pending.begin(); it != g_pending.end();) {
				std::uint8_t now[5]{};
				if (it->move) {
					std::memcpy(now, reinterpret_cast<const void*>(it->addr), 5);
				}
				it = it->move && move_written(*it, now) ? g_pending.erase(it) : it + 1;
			}
			const std::uintptr_t eb = exe_base();
			std::vector<Move>    moves;
			moves.swap(g_moves);
			for (const Move& m : moves) {
				auto&        c = g_counts[m.module];
				std::uint8_t cur[5], out[5];
				char         at[96];
				std::memcpy(cur, reinterpret_cast<const void*>(m.newAddr), 5);
				std::snprintf(at, sizeof(at), "SkyrimSE.exe+0x%llX (ID %llu+0x%llX)", static_cast<unsigned long long>(m.newAddr - eb),
					static_cast<unsigned long long>(m.id), static_cast<unsigned long long>(m.newOff));
				if (cur[0] != 0xE8 && cur[0] != 0xE9) {
					++c.blocked;
					line("[patch] %s: moved hook NOT written at %s: the game's call is not there any more (%s; another patch replaced it). "
						 "The plugin feature behind this hook will not work.",
						m.module.c_str(), at, hex(cur, 5).c_str());
					continue;
				}
				if (m.kind == sitemap::Written::nops) {
					const bool ok = poke(m.newAddr, m.wrote, 5);
					++(ok ? c.moved : c.blocked);
					line("[patch] %s: NOP fill %s at %s: %s -> %s (the plugin wrote it at +0x%llX, where that call was in its runtime).",
						m.module.c_str(), ok ? "MOVED, written" : "NOT written (the page could not be made writable)", at, hex(cur, 5).c_str(),
						hex(m.wrote, 5).c_str(), static_cast<unsigned long long>(m.oldOff));
					continue;
				}
				const std::uint64_t real = sitemap::rel32_target(m.newAddr, cur);    // where the game's call goes
				const std::uint64_t stub = sitemap::rel32_target(m.oldAddr, m.wrote);  // where the plugin's hook goes
				if (!sitemap::rel32_encode(m.wrote[0], m.newAddr, stub, out)) {
					++c.blocked;
					line("[patch] %s: moved hook NOT written at %s: the plugin's code is out of reach from there.", m.module.c_str(), at);
					continue;
				}
				unsigned fixed = 0;
				for (std::uint64_t* slot : find_saved(m.module, m.saved)) {
					if (std::find(m.known.begin(), m.known.end(), slot) == m.known.end()) {
						*slot = real;
						++fixed;
					}
				}
				const bool code = executable(m.saved);
				if (!fixed && code) {
					++c.blocked;
					line("[patch] %s: moved hook NOT written at %s: the plugin read 0x%llX at the old place as the function this call goes "
						 "to, that address is other code, and where the plugin keeps it was not found in its data. A hook that calls it "
						 "would run the wrong function. The plugin feature behind this hook will not work.",
						m.module.c_str(), at, static_cast<unsigned long long>(m.saved));
					continue;
				}
				const bool redirect = !code && add_redirect(m.saved, real);
				if (!fixed && !redirect) {
					++c.blocked;
					line("[patch] %s: moved hook NOT written at %s: the plugin read 0x%llX at the old place as the function this call goes "
						 "to, where the plugin keeps it was not found in its data, and no redirect could be set up for it. A hook that calls it "
						 "would crash. The plugin feature behind this hook will not work.",
						m.module.c_str(), at, static_cast<unsigned long long>(m.saved));
					continue;
				}
				if (!poke(m.newAddr, out, 5)) {
					++c.blocked;
					line("[patch] %s: moved hook NOT written at %s: the page could not be made writable.", m.module.c_str(), at);
					continue;
				}
				++c.moved;
				line("[patch] %s: hook MOVED, written at %s: %s -> %s (the plugin wrote it at +0x%llX, where that call was in its runtime). "
					 "The function the call goes to is SkyrimSE.exe+0x%llX; the plugin had read 0x%llX at the old place: corrected in %u "
					 "place(s) of its data%s.",
					m.module.c_str(), at, hex(cur, 5).c_str(), hex(out, 5).c_str(), static_cast<unsigned long long>(m.oldOff),
					static_cast<unsigned long long>(real - eb), static_cast<unsigned long long>(m.saved), fixed,
					redirect ? "; a call to the old value is sent on to the right function" :
					(code ? "" : "; no redirect could be set up for the old value"));
			}
		}
	}

	void patch_audit_init(const std::vector<IdEntry>& current, bool guard)
	{
		AcquireSRWLockExclusive(&g_lock);
		g_current = current;
		g_guard = guard;
		g_ready = !g_current.empty();
		ReleaseSRWLockExclusive(&g_lock);
		logf("patch audit: %zu IDs in the game's library; patch_guard=%d", g_current.size(), guard ? 1 : 0);
	}

	void patch_audit_sites(const Version& game, bool enabled)
	{
		const std::uint16_t* const o = sitemap::old_version();
		const std::uint16_t* const n = sitemap::new_version();
		const bool                 forGame = std::memcmp(game.v, n, sizeof(game.v)) == 0;
		AcquireSRWLockExclusive(&g_lock);
		g_siteIndex.clear();
		if (enabled && g_ready && forGame) {
			for (const auto& f : sitemap::functions()) {
				const auto it = std::lower_bound(g_current.begin(), g_current.end(), f.id, [](const IdEntry& e, std::uint64_t v) { return e.id < v; });
				if (it != g_current.end() && it->id == f.id) {
					g_siteIndex.push_back({ it->offset, &f });
				}
			}
			std::sort(g_siteIndex.begin(), g_siteIndex.end(), [](const sitemap::Placed& a, const sitemap::Placed& b) { return a.start < b.start; });
		}
		g_sites = !g_siteIndex.empty();
		const std::size_t placed = g_siteIndex.size();
		ReleaseSRWLockExclusive(&g_lock);
		logf("hook-site map: %s (move_hooks=%d; table %u.%u.%u -> %u.%u.%u: %zu sites in %zu changed functions, %zu of them moved; %zu functions placed)",
			placed ? "on" : (!forGame ? "off: the table is not for this game version" : "off"), enabled ? 1 : 0, o[0], o[1], o[2], n[0], n[1], n[2],
			sitemap::site_count(), sitemap::functions().size(), sitemap::moved_count(), placed);
	}

	void patch_audit_settle()
	{
		if (!g_ready || !g_sites) {
			return;
		}
		AcquireSRWLockExclusive(&g_lock);
		settle_moves();
		ReleaseSRWLockExclusive(&g_lock);
	}

	void patch_audit_target(const std::string& module, const Version& target, const std::vector<IdEntry>& plugin, int direction)
	{
		AcquireSRWLockExclusive(&g_lock);
		const Target* t = nullptr;
		for (const auto& x : g_targets) {
			if (x.version == target) {
				t = &x;
			}
		}
		if (!t) {
			Target& n = g_targets.emplace_back();
			n.version = target;
			n.leg = plugin;
			for (const auto& e : g_current) {
				const auto it = std::lower_bound(n.leg.begin(), n.leg.end(), e.id, [](const IdEntry& x, std::uint64_t v) { return x.id < v; });
				if (it != n.leg.end() && it->id == e.id) {
					n.cur.push_back({ e.offset, e.id });
					n.legCommon.push_back(it->offset);
				}
			}
			std::sort(n.cur.begin(), n.cur.end());
			std::sort(n.legCommon.begin(), n.legCommon.end());
			t = &n;
			logf("patch audit: %s vs this game: %zu IDs in both", target.str('.').c_str(), n.cur.size());
		}
		g_modTarget[module] = { t, direction };
		ReleaseSRWLockExclusive(&g_lock);
	}

	bool patch_audit_protect(const std::string& module, void* p, std::size_t size, DWORD newProtect)
	{
		const auto addr = reinterpret_cast<std::uintptr_t>(p);
		const auto eb = exe_base();
		if (!g_ready || !p || addr < eb || addr - eb >= exe_size()) {
			return true;
		}
		AcquireSRWLockExclusive(&g_lock);
		bool allow = true;
		if (writable(newProtect)) {
			// The page was already writable before the plugin came (another mod left it so): "put the old protection back" is
			// then a writable one too. For a hook being moved, this call closes the write; taken for a new write, it would
			// put the hook back at the old place.
			const auto open = std::find_if(g_pending.begin(), g_pending.end(), [&](const Pending& x) { return x.move && x.addr == addr && x.module == module; });
			if (open != g_pending.end()) {
				std::uint8_t now[5];
				std::memcpy(now, p, sizeof(now));
				const bool closed = move_written(*open, now);
				g_pending.erase(open);
				if (closed) {
					ReleaseSRWLockExclusive(&g_lock);
					return true;
				}
			}
			Pending pd{};
			pd.addr = addr;
			pd.size = size;
			pd.module = module;
			pd.n = std::min<std::size_t>({ size, sizeof(pd.before), static_cast<std::size_t>(exe_size() - (addr - eb)) });
			std::memcpy(pd.before, p, pd.n);
			Kind k = judge(module, addr, size, pd.before, pd.n, pd.where, pd.note);
			site_check(module, addr, size, k, pd);
			auto&      c = g_counts[module];
			if (k == Kind::block && g_guard) {
				++c.blocked;
				line("[patch] %s: BLOCKED %zu-byte write at %s: %s. Refused so game code stays intact; the plugin feature behind this patch "
					 "will not work. (patch_guard=0 allows it.)",
					module.c_str(), size, pd.where.c_str(), pd.note.c_str());
				allow = false;
				SKB_TRACE_DO(if (trace::want_patches()) trace::emit("patch", module,
					trace::Fields().s("verdict", "blocked").u("size", size).s("where", pd.where).s("note", pd.note)));
			} else {
				pd.note = (k == Kind::block ? "UNSAFE (patch_guard=0, allowed): " : (k == Kind::warn ? "WARNING: " : "")) + pd.note;
				if (pd.move) {
					pd.known = find_saved(module, sitemap::rel32_target(addr, pd.before));
				} else {
					(k == Kind::ok ? c.ok : c.warned)++;
				}
				g_pending.push_back(std::move(pd));
			}
		} else {
			for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
				if (it->addr != addr) {
					continue;
				}
				std::uint8_t after[16]{};
				std::memcpy(after, p, it->n);
				if (it->move) {
					move_written(*it, after);  // nothing written: nothing to move, and the place is closed again
					g_pending.erase(it);
					break;
				}
				line("[patch] %s: %zu bytes at %s: %s -> %s. %s", it->module.c_str(), it->size, it->where.c_str(), hex(it->before, it->n).c_str(),
					hex(after, it->n).c_str(), it->note.c_str());
				SKB_TRACE_DO(if (trace::want_patches()) trace::emit("patch", it->module,
					trace::Fields().s("verdict", it->note.rfind("WARNING", 0) == 0 ? "warned" : (it->note.rfind("UNSAFE", 0) == 0 ? "unsafe" : "ok"))
						.u("size", it->size).s("where", it->where).s("before", hex(it->before, it->n)).s("after", hex(after, it->n)).s("note", it->note)));
				g_pending.erase(it);
				break;
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
		return allow;
	}

	void patch_audit_allow(const std::string& module, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& sites)
	{
		AcquireSRWLockExclusive(&g_lock);
		g_allow[module] = sites;
		ReleaseSRWLockExclusive(&g_lock);
	}

	void patch_audit_after(void* p, DWORD newProtect, BOOL ok)
	{
		if (ok || !writable(newProtect)) {
			return;
		}
		AcquireSRWLockExclusive(&g_lock);
		const auto addr = reinterpret_cast<std::uintptr_t>(p);
		for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
			if (it->addr == addr) {
				g_pending.erase(it);
				break;
			}
		}
		ReleaseSRWLockExclusive(&g_lock);
	}

	void patch_audit_flush(const char* when, const std::string& only)
	{
		if (!g_ready) {
			return;
		}
		AcquireSRWLockExclusive(&g_lock);
		settle_moves();
		for (const auto& pd : g_pending) {
			if (pd.move) {
				continue;  // made writable, nothing written yet
			}
			std::uint8_t now[16]{};
			std::memcpy(now, reinterpret_cast<const void*>(pd.addr), pd.n);
			++g_counts[pd.module].notRestored;
			line("[patch] %s: %zu bytes at %s made writable and not restored (yet): %s -> %s. %s", pd.module.c_str(), pd.size, pd.where.c_str(),
				hex(pd.before, pd.n).c_str(), hex(now, pd.n).c_str(), pd.note.c_str());
		}
		g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(), [](const Pending& pd) { return !pd.move; }), g_pending.end());
		for (const auto& [m, c] : g_counts) {
			if (!only.empty() && m != only) {
				continue;
			}
			logf("[patch] summary %s (%s): %u ok, %u warned, %u blocked, %u left writable, %u moved", m.c_str(), when, c.ok, c.warned, c.blocked,
				c.notRestored, c.moved);
		}
		ReleaseSRWLockExclusive(&g_lock);
	}
}
