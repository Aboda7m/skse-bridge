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

	Target file_target(const Facts& f, std::uint32_t game, std::uint32_t target)
	{
		Target        t;
		std::uint16_t g[4];
		unpack(game, g);
		t.target = target;
		if (f.ownReader && target != game && !(f.hasVersion && (reads_own_v5_library(f.versionIndependence, f.versionIndependenceEx, g) || lists(f, game)))) {
			t.translate = true;
			t.why = "reads the Address Library file itself (names versionlib-*.bin, no CommonLib mapping): given a translated file for " +
			        ver_str(target) + " (file_loader)";
		}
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
		if (!r.target.translate) {
			if (const Target t = file_target(f, game, r.target.target == game ? legacyRuntime : r.target.target); t.translate) {
				r.target = t;
			}
		}
		r.skseLoads = s.loads;
		const bool declaresGame = (game17(game) && (f.versionIndependence & kAddressLibrary) && (f.versionIndependenceEx & kV5)) ||
		                          (!independent(f) && lists(f, game));
		// Which CommonLibSSE-NG Address Library loader the DLL has. Only positive, consistent evidence counts as "reads 1.7":
		//   the V5 bit, or the REL/IDDB.h loader marker (REL::report_unsupported_format) without the REL/Relocation.h one.
		//   ActorValueGenerator (2026, no V5, IDDB marker) runs on 1.7.104.
		// REL/Relocation.h is only the source file name that std::source_location embeds for the loader's report_and_fail calls.
		// It is not proof of the old loader: MCM Helper 1.6.3, a build made for 1.7 (V5), still carries it. It occurs in
		// DynamicStealingBlockingSKSE, which fails on 1.7.104 ("failed to open address library file"), but one confirmed failure
		// does not make a rule. So a DLL with it, or with neither marker, is "unknown" unless V5 or its version list declares
		// the game: offered, never recommended.
		// Both markers are conflicting evidence and are "unknown" whatever else the DLL has, V5 and version list included:
		// no other marker or flag overrides them.
		const bool ngLoader = (f.lineage == "A" || f.lineage == "B") && f.ngImports && !f.iddbShared;
		const bool v5 = (f.versionIndependence & kAddressLibrary) && (f.versionIndependenceEx & kV5);
		const bool conflict = f.newRel && f.oldRel;
		const bool reads17 = !conflict && (v5 || f.newRel);
		const bool loaderUnknown = game17(game) && s.loads && (conflict || (ngLoader && !reads17 && !declaresGame));
		r.nativeOk = s.loads;
		const bool bridgeCan = r.target.translate && f.hasLoad;
		// What the bridge would run it as. Only a version list in the DLL says what it was built for; otherwise the version is
		// legacy_runtime from LegacyHost.ini, which is an assumption about the plugin, not something read from it.
		const bool        listedTarget = !independent(f) && f.compatibleVersions[0] && !lists(f, game);
		const std::string built = ver_short(r.target.target), here = ver_short(game);
		const std::string how = listedTarget ? "as a " + built + " plugin (the game version it lists)"
		                                     : "as a " + built + " plugin (legacy_runtime in LegacyHost.ini; the DLL does not say which game version it was built for)";

		// SKSE refuses it only because the installed SKSE is older than the plugin requires: neither folder fixes that.
		if (!s.loads && s.reason == "disabled, requires newer script extender") {
			r.advice = Advice::unsupported;
			r.text = "Requires a newer SKSE than the one installed (needs " + ver_short(f.xseMinimum) + "). Update SKSE; moving it does not help";
			return r;
		}

		if (!inLegacy) {
			if (loaderUnknown && bridgeCan) {
				r.advice = Advice::toLegacy;  // offered, never preselected (strong stays false)
				const std::string which = f.newRel && f.oldRel ? "has both the REL/IDDB.h and the REL/Relocation.h loader markers"
				                          : f.oldRel           ? "has the REL/Relocation.h marker, which both old and 1.7-capable builds carry"
				                                               : "is not recognised (no REL/IDDB.h or REL/Relocation.h marker)";
				r.text = "SKSE loads it. Its CommonLib Address Library loader " + which + ", so whether it can read the " + here +
				         " library is unknown. Leave it unless it stops the game with an Address Library error; SKSE-Bridge can run it from Legacy " + how;
			} else if (r.nativeOk) {
				r.advice = Advice::ok;
				r.text = loaderUnknown ? "SKSE loads it directly for " + here + "; " +
				                             (conflict ? "its CommonLib has both the REL/IDDB.h and the REL/Relocation.h loader markers, so " : "") +
				                             "whether its CommonLib reads the " + here +
				                             " Address Library is unknown, and SKSE-Bridge would not translate it (" + r.target.why + ")"
				                       : "SKSE loads it directly for " + here;
			} else if (bridgeCan) {
				r.advice = Advice::toLegacy;
				r.strong = true;
				r.text = "SKSE disables it (" + s.reason + "). SKSE-Bridge can run it from Legacy " + how;
			} else {
				r.advice = Advice::unsupported;
				r.text = "SKSE disables it (" + s.reason + "). SKSE-Bridge would not translate it either (" + r.target.why + ")";
			}
			return r;
		}

		if (!f.hasLoad) {
			r.advice = Advice::unsupported;
			r.text = "No SKSEPlugin_Load: nothing for SKSE-Bridge to run";
		} else if (bridgeCan) {
			// No offer to move back unless the plugin declares this game (V5 flag or its version list, below): a loader that
			// reads the 1.7 library is not 1.7 support (structure layouts; InputManager reads format 5 and is not 1.7-ready).
			r.advice = Advice::ok;
			r.text = "SKSE-Bridge runs it on " + here + " " + how;
		} else if (r.nativeOk) {
			r.advice = Advice::toPlugins;
			r.strong = declaresGame && !loaderUnknown;
			r.text = loaderUnknown && conflict ? "SKSE can also load it directly on " + here + ", but its CommonLib has both the REL/IDDB.h and the "
			                               "REL/Relocation.h loader markers, so whether it reads the " + here + " Address Library is unknown"
			         : declaresGame  ? "Declares " + here + " (V5 flag or its version list): SKSE loads it directly, it does not need SKSE-Bridge"
			         : loaderUnknown ? "SKSE can also load it directly on " + here + ", but whether its CommonLib reads the " + here +
			                               " Address Library is unknown"
			                         : "SKSE can also load it directly on " + here + "; it works from either folder";
		} else {
			r.advice = Advice::ok;
			r.text = "SKSE-Bridge loads it without translation (" + r.target.why + "); SKSE alone would not load it (" + s.reason + ")";
		}
		return r;
	}

	bool loader_matters(const Result& r, std::uint32_t game, bool inLegacy) noexcept
	{
		if (!game17(game) || !r.skseLoads) {
			return false;
		}
		return inLegacy ? r.advice == Advice::toPlugins && !r.strong
		                : r.advice == Advice::ok || (r.advice == Advice::toLegacy && !r.strong);
	}

	void apply_loader(Result& r, Loader l, std::uint32_t game, bool inLegacy)
	{
		if (l == Loader::unknown || !loader_matters(r, game, inLegacy)) {
			return;
		}
		const std::string here = ver_short(game);
		const std::string as = r.target.target ? " as a " + ver_short(r.target.target) + " plugin" : std::string();
		if (!inLegacy && r.advice == Advice::toLegacy) {
			if (l == Loader::noV5) {
				r.strong = true;
				r.text = "SKSE loads it, but its Address Library loader cannot read the " + here +
				         " library (code analysis: it never accepts format 5, the 1.7 format), so it stops the game with an Address Library "
				         "error. SKSE-Bridge can run it from Legacy" + as;
			} else {
				r.advice = Advice::ok;
				r.text = "SKSE loads it directly for " + here + ", and its Address Library loader reads the 1.7 library (code analysis: it "
				         "accepts format 5)";
			}
		} else if (!inLegacy && r.advice == Advice::ok && l == Loader::noV5) {
			r.text += ". Note: code analysis finds no format 5 support in its Address Library loader; if the game stops with an Address "
			          "Library error, this plugin is the cause";
		} else if (inLegacy && r.advice == Advice::toPlugins && l == Loader::noV5) {
			r.advice = Advice::ok;
			r.text = "SKSE-Bridge runs it on " + here + as + ". It cannot read the 1.7 library itself (code analysis: no format 5), so it "
			         "stays in Legacy";
		}
	}

	Result decide(const Facts& f, std::uint32_t game, std::uint32_t legacyRuntime, bool inLegacy, bool force, std::uint32_t skseVersion,
		Loader loader, const Observed& seen)
	{
		Result r = place(f, game, legacyRuntime, inLegacy, force, skseVersion);
		if (r.advice == Advice::none || f.isBridge || !f.hasVersion) {
			return r;
		}
		using K = Observed::Kind;
		const std::string here = ver_short(game);
		const std::string as = r.target.target ? " as a " + ver_short(r.target.target) + " plugin" : std::string();
		const bool        bridgeCan = r.target.translate && f.hasLoad;
		const bool        move = r.advice == Advice::toLegacy || r.advice == Advice::toPlugins;
		const std::string on = seen.date.empty() ? std::string() : " on " + seen.date;
		std::string       quoted = seen.text;
		if (quoted.size() > 300) {
			quoted = quoted.substr(0, 300) + "...";
		}
		for (auto& c : quoted) {
			c = (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
		}

		if (!inLegacy) {
			if (seen.kind == K::ran) {
				// It was loaded by SKSE and the session reached the main menu: whatever the file looks like, it loads here.
				r.advice = Advice::ok;
				r.strong = false;
				r.nativeOk = true;
				r.text = "Works where it is: SKSE loaded it on " + here + " and the game reached the main menu" + on;
				return r;
			}
			if (seen.kind == K::message && seen.addressLibraryError) {
				r.nativeOk = false;
				if (bridgeCan) {
					r.advice = Advice::toLegacy;
					r.strong = true;
					r.text = "Stopped the game on " + here + on + " with: \"" + quoted + "\". SKSE-Bridge can run it from Legacy" + as;
				} else {
					r.advice = Advice::unsupported;
					r.strong = false;
					r.text = "Stopped the game on " + here + on + " with: \"" + quoted + "\". SKSE-Bridge would not translate it either (" + r.target.why +
					         "): it needs a build for " + here;
				}
				return r;
			}
			if (move && !r.strong) {
				// place() only suspects (loader markers): not advice.
				r.advice = Advice::ok;
				r.text = "SKSE loads it directly for " + here + ". Not yet seen running on this game version: nothing to do. If it stops the game "
				         "with an Address Library error, SKSE-Bridge records that and asks to move it at the next start";
			}
			if (r.advice == Advice::ok && r.skseLoads && game17(game) && loader == Loader::noV5) {
				r.text += ". Note (code analysis, not certain): its Address Library loader shows no support for the 1.7 format";
			}
			if (seen.kind == K::message) {
				r.text += ". It showed a message" + on + ": \"" + quoted + "\" (not an Address Library problem; moving it does not help)";
			}
			return r;
		}

		if (r.advice == Advice::toPlugins && !r.strong) {
			if (seen.kind == K::ran) {
				r.strong = true;
				r.text = "SKSE loaded it directly on " + here + " and the game reached the main menu" + on +
				         "; SKSE-Bridge does not translate it, so it does not need Legacy";
			} else {
				r.advice = Advice::ok;
				r.text = "SKSE-Bridge loads it without translation (" + r.target.why + "). Leave it; whether it also works directly under SKSE on " +
				         here + " has not been seen";
			}
		}
		if (r.advice == Advice::toPlugins && seen.kind == K::message && seen.addressLibraryError) {
			r.advice = Advice::ok;
			r.strong = false;
			r.text = "Stays in Legacy: loaded directly by SKSE on " + here + on + " it stopped the game with: \"" + quoted + "\"";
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
