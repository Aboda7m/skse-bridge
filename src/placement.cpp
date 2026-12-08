#include "placement.h"

#include "loadrules.h"

#include <cstdio>

namespace bridge::placement
{
	namespace
	{
		constexpr std::uint32_t kAddressLibrary = 1u << 0;  // kVersionIndependent_AddressLibraryPostAE
		constexpr std::uint32_t kSignatures = 1u << 1;      // kVersionIndependent_Signatures
		constexpr std::uint32_t kStructs629 = 1u << 2;      // kVersionIndependent_StructsPost629
		constexpr std::uint32_t kNoStructUse = 1u << 0;     // kVersionIndependentEx_NoStructUse
		constexpr std::uint32_t kV5 = 1u << 1;              // kVersionIndependentEx_AddressLibraryV5

		void unpack(std::uint32_t p, std::uint16_t (&v)[4])
		{
			v[0] = static_cast<std::uint16_t>((p >> 24) & 0xFF);
			v[1] = static_cast<std::uint16_t>((p >> 16) & 0xFF);
			v[2] = static_cast<std::uint16_t>((p >> 4) & 0xFFF);
			v[3] = static_cast<std::uint16_t>(p & 0xF);
		}

		bool lists(const Facts& f, std::uint32_t game)
		{
			for (const auto cv : f.compatibleVersions) {
				if (!cv) {
					break;
				}
				if (cv == game) {
					return true;
				}
			}
			return false;
		}

		bool independent(const Facts& f) { return f.versionIndependence & (kAddressLibrary | kSignatures); }
		bool game17(std::uint32_t game) { return game >= pack(1, 7, 99); }
	}

	std::string ver_str(std::uint32_t p)
	{
		std::uint16_t v[4];
		unpack(p, v);
		char b[48];
		std::snprintf(b, sizeof(b), "%u.%u.%u.%u", v[0], v[1], v[2], v[3]);
		return b;
	}

	std::string ver_short(std::uint32_t p)
	{
		std::uint16_t v[4];
		unpack(p, v);
		char b[48];
		std::snprintf(b, sizeof(b), "%u.%u.%u", v[0], v[1], v[2]);
		return b;
	}

	SkseCheck skse_check(const Facts& f, std::uint32_t game, std::uint32_t skseVersion)
	{
		SkseCheck r;
		if (!f.pe64) {
			r.reason = "not a 64-bit DLL";
			return r;
		}
		if (!f.hasVersion) {
			r.reason = "no version data";
			return r;
		}
		if (!f.dataVersion) {
			r.reason = "disabled, bad version data";
			return r;
		}
		if (!f.hasName) {
			r.reason = "disabled, no name specified";
			return r;
		}
		if (f.versionIndependence & ~(kAddressLibrary | kSignatures | kStructs629)) {
			r.reason = "disabled, unsupported version independence method";
			return r;
		}
		bool        indep = independent(f);
		const char* err = "disabled, incompatible with current version of the game";
		// SKSE 2.3.x: Address Library plugins without the V5 bit built between 1986-06-26 and 2025-05-26 must list the game.
		if (game17(game) && (f.versionIndependence & kAddressLibrary) && !(f.versionIndependenceEx & kV5) && f.timeDateStamp >= 520128000u &&
			f.timeDateStamp < 1748217600u) {
			err = "must be recompiled for new address library";
			indep = false;
		}
		if (indep && game >= pack(1, 6, 629) && !(f.versionIndependence & kStructs629) && !(f.versionIndependenceEx & kNoStructUse)) {
			r.reason = "disabled, only compatible with versions earlier than 1.6.629";
			return r;
		}
		if (!indep && !lists(f, game)) {
			r.reason = err;
			return r;
		}
		if (skseVersion && f.xseMinimum > skseVersion) {
			r.reason = "disabled, requires newer script extender";
			return r;
		}
		r.loads = true;
		return r;
	}

	Target target_for(const Facts& f, std::uint32_t game, std::uint32_t legacyRuntime, bool force)
	{
		Target     t;
		const bool ngLegacy = f.lineage == "A" || f.lineage == "B";
		// The imports the interposer answers decide; the strings only refine (commonlib-shared validates and maps its own
		// library, so it is never fed a translated one).
		const bool translatable = !f.iddbShared && ((f.ngImports && (ngLegacy || f.lineage == "unknown")) || (ngLegacy && force));
		t.target = game;
		std::uint16_t g[4];
		unpack(game, g);
		if (f.hasVersion && reads_own_v5_library(f.versionIndependence, f.versionIndependenceEx, g)) {
			t.why = "declares the 1.7 Address Library (AddressLibraryV5): reads its own IDs for this game, loaded natively. "
			        "SKSE can also load it directly from Data\\SKSE\\Plugins";
			return t;
		}
		if (f.hasVersion && !independent(f) && f.compatibleVersions[0]) {
			if (lists(f, game)) {
				t.why = "declares compatibility with this game version";
				return t;
			}
			t.target = f.compatibleVersions[0];
			t.translate = translatable;
			t.why = "declares compatibility with " + ver_str(t.target);
			return t;
		}
		if (translatable) {
			t.target = legacyRuntime;
			t.translate = legacyRuntime != game;
			t.why = "legacy CommonLibSSE-NG (reads its runtime from the exe): legacy_runtime";
			return t;
		}
		t.why = "lineage " + f.lineage + ": loads its own Address Library for the running game";
		return t;
	}

	Result place(const Facts& f, std::uint32_t game, std::uint32_t legacyRuntime, bool inLegacy, bool force, std::uint32_t skseVersion)
	{
		Result r;
		if (!f.pe64 || !(f.hasLoad || f.hasVersion || f.hasQuery)) {
			r.text = f.pe64 ? "Not an SKSE plugin" : "Not a 64-bit DLL";
			return r;
		}
		if (f.isBridge) {
			if (inLegacy) {
				r.advice = Advice::toPlugins;
				r.strong = true;
				r.text = "SKSE-Bridge itself: it must be in Data\\SKSE\\Plugins, SKSE loads nothing from Legacy";
			} else {
				r.advice = Advice::ok;
				r.text = "SKSE-Bridge";
			}
			return r;
		}
		if (!f.hasVersion) {
			r.advice = Advice::unsupported;
			r.text = f.hasQuery ? "Pre-AE plugin (no SKSEPlugin_Version): SKSE for 1.6 and later does not load it, and SKSE-Bridge cannot host it"
			                    : "No SKSEPlugin_Version: SKSE does not load it, and SKSE-Bridge cannot host it";
			return r;
		}

		const SkseCheck s = skse_check(f, game, skseVersion);
		r.target = target_for(f, game, legacyRuntime, force);
		r.skseLoads = s.loads;
		const bool declaresGame = (game17(game) && (f.versionIndependence & kAddressLibrary) && (f.versionIndependenceEx & kV5)) ||
		                          (!independent(f) && lists(f, game));
		// Which CommonLibSSE-NG reads the 1.7 (format 5) Address Library: the V5 bit says so, and the REL/IDDB.h loader does
		// it without the bit (ActorValueGenerator, 2026, runs on 1.7.104). The older single REL/Relocation.h loader stops
		// with "failed to open address library file" (DynamicStealingBlockingSKSE, 2026, which SKSE does load; Bruiser 2024).
		const bool ngLoader = (f.lineage == "A" || f.lineage == "B") && f.ngImports && !f.iddbShared;
		const bool reads17 = ((f.versionIndependence & kAddressLibrary) && (f.versionIndependenceEx & kV5)) || f.newRel;
		const bool oldNg = ngLoader && !reads17;
		r.nativeOk = s.loads && !(game17(game) && oldNg && !declaresGame);
		const bool bridgeCan = r.target.translate && f.hasLoad;
		const std::string built = ver_short(r.target.target), here = ver_short(game);

		if (!inLegacy) {
			if (r.nativeOk) {
				r.advice = Advice::ok;
				r.text = "SKSE loads it directly for " + here;
			} else if (bridgeCan) {
				r.advice = Advice::toLegacy;
				r.strong = true;
				r.text = s.loads ? "SKSE loads it, but its CommonLib (REL/Relocation.h, no V5 flag) cannot open the 1.7 Address Library: "
				                   "on " + here + " it stops the game (\"failed to open address library file\"). Built for " + built +
				                       ": SKSE-Bridge runs it from Legacy"
				                 : "SKSE disables it (" + s.reason + "). Built for " + built + ": SKSE-Bridge can run it from Legacy";
			} else {
				r.advice = Advice::unsupported;
				r.text = (s.loads ? std::string("SKSE loads it, but its CommonLib cannot open the 1.7 Address Library")
				                  : "SKSE disables it (" + s.reason + ")") +
				         ". SKSE-Bridge would not translate it either (" + r.target.why + ")";
			}
			return r;
		}

		if (!f.hasLoad) {
			r.advice = Advice::unsupported;
			r.text = "No SKSEPlugin_Load: nothing for SKSE-Bridge to run";
		} else if (game17(game) && s.loads && ngLoader && reads17 && !declaresGame && bridgeCan) {
			// Reading the 1.7 library is not the same as having the 1.7 structure layouts (a plugin built for 1.6.1170 with this
			// loader still reads SkyrimVM at the 1.6 offset; in Legacy the shadow VM covers that). Offered, never preselected.
			r.advice = Advice::toPlugins;
			r.text = "Its CommonLib can read the 1.7 Address Library (REL/IDDB.h), so SKSE may also run it directly on " + here +
			         ". It works from Legacy (translated as " + built + "); move it only if the author says it supports " + here;
		} else if (bridgeCan) {
			r.advice = Advice::ok;
			r.text = "Built for " + built + ": SKSE-Bridge translates it for " + here;
		} else if (r.nativeOk) {
			r.advice = Advice::toPlugins;
			r.strong = declaresGame;
			r.text = declaresGame ? "Built for " + here + ": SKSE loads it directly, it does not need SKSE-Bridge"
			                      : "SKSE can also load it directly on " + here + "; it works from either folder";
		} else {
			r.advice = Advice::ok;
			r.text = "SKSE-Bridge loads it without translation (" + r.target.why + "); SKSE alone would not load it (" + s.reason + ")";
		}
		return r;
	}

	const char* advice_name(Advice a) noexcept
	{
		switch (a) {
		case Advice::none: return "none";
		case Advice::ok: return "ok";
		case Advice::toLegacy: return "to-legacy";
		case Advice::toPlugins: return "to-plugins";
		case Advice::unsupported: return "unsupported";
		}
		return "?";
	}
}
