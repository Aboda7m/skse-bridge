// placement (src/placement.cpp): which folder a plugin DLL belongs in for a game, and SKSE's own load check.
// Facts mirror real DLLs from the logs: InputManager 0.1.0 and AnimationLedgeBlockNG 0.3.1 (old NG, lineage B, built
// 2026), BruiserHandToHand 1.1.0 (old NG, built 2024), SlaveTatsNG 0.9.5 (NG 9955ae3, AddressLibraryV5).
#include "../src/placement.h"

#include <cstdio>
#include <string>

using namespace bridge::placement;

namespace
{
	int failures = 0, checks = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		failures += !ok;
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
	}

	constexpr std::uint32_t k640 = pack(1, 6, 640), k1170 = pack(1, 6, 1170), k1799 = pack(1, 7, 99), k17104 = pack(1, 7, 104);
	constexpr std::uint32_t k2026 = 1780000000u, k2024 = 1707000000u;  // TimeDateStamps after / before 2025-05-26

	Facts plugin()
	{
		Facts f;
		f.pe64 = f.hasLoad = f.hasVersion = true;
		f.dataVersion = 1;
		f.hasName = true;
		return f;
	}
	// Old CommonLibSSE-NG (539d4ce era): Address Library independence, NoStructUse, the interposer's imports, strings of lineage B.
	Facts old_ng(std::uint32_t ts)
	{
		Facts f = plugin();
		f.versionIndependence = 1;
		f.versionIndependenceEx = 1;
		for (auto& c : f.compatibleVersions) {
			c = pack(1, 0, 0);  // as logged for InputManager: 16 x 1.0.0.0
		}
		f.timeDateStamp = ts;
		f.lineage = "B";
		f.ngImports = true;
		f.oldRel = true;  // the single REL/Relocation.h loader's path is in the DLL (DynamicStealingBlockingSKSE, Bruiser)
		return f;
	}
	// NG with neither loader marker: nothing tells which loader it has
	Facts unknown_ng(std::uint32_t ts)
	{
		Facts f = old_ng(ts);
		f.oldRel = false;
		return f;
	}
	// CommonLibSSE-NG with the REL/IDDB.h loader, no V5 bit (ActorValueGenerator 2026)
	Facts new_ng(std::uint32_t ts)
	{
		Facts f = old_ng(ts);
		f.oldRel = false;
		f.newRel = true;
		return f;
	}
	Facts v5()
	{
		Facts f = old_ng(k2026);
		f.versionIndependenceEx = 3;
		return f;
	}
	Facts only_for(std::uint32_t v)
	{
		Facts f = old_ng(k2026);
		f.versionIndependence = 0;
		std::fill(std::begin(f.compatibleVersions), std::end(f.compatibleVersions), 0u);
		f.compatibleVersions[0] = v;
		return f;
	}

	void case_(const char* name, const Facts& f, std::uint32_t game, bool inLegacy, Advice want, bool strong)
	{
		const Result r = place(f, game, k1170, inLegacy);
		char         b[512];
		std::snprintf(b, sizeof(b), "%-58s -> %s%s: %s", name, advice_name(r.advice), r.strong ? " (strong)" : "", r.text.c_str());
		expect(r.advice == want && r.strong == strong, b);
	}
}

int main()
{
	// ---- SKSE's own check ----
	expect(skse_check(old_ng(k2026), k17104).loads, "skse  old NG built 2026 on 1.7.104: SKSE loads it");
	expect(skse_check(old_ng(k2024), k17104).reason == "must be recompiled for new address library", "skse  old NG built 2024 on 1.7.104: must be recompiled");
	expect(skse_check(old_ng(k2024), k1170).loads, "skse  old NG built 2024 on 1.6.1170 (SKSE 2.2: no date rule)");
	expect(skse_check(v5(), k17104).loads, "skse  V5 on 1.7.104");
	{
		Facts f = old_ng(k2024);
		f.compatibleVersions[0] = k17104;
		f.compatibleVersions[1] = 0;
		expect(skse_check(f, k17104).loads, "skse  built 2024 without V5 but lists 1.7.104");
	}
	{
		Facts f = old_ng(k2026);
		f.versionIndependenceEx = 0;
		expect(skse_check(f, k1170).reason == "disabled, only compatible with versions earlier than 1.6.629", "skse  no StructsPost629, no NoStructUse");
		expect(skse_check(f, pack(1, 6, 353)).loads, "skse  ... loads on 1.6.353");
	}
	expect(skse_check(only_for(k17104), k1170).reason == "disabled, incompatible with current version of the game", "skse  1.7-only build on 1.6.1170");
	{
		Facts f = v5();
		f.xseMinimum = pack(2, 3, 2);
		expect(!skse_check(f, k17104, pack(2, 3, 1)).loads && skse_check(f, k17104, 0).loads, "skse  xseMinimum (checked only when the SKSE version is known)");
		f.versionIndependence |= 8;
		expect(skse_check(f, k17104).reason == "disabled, unsupported version independence method", "skse  unknown independence bit");
	}

	// ---- bridge target (main.cpp plan_for without [Targets]) ----
	{
		const auto t = target_for(old_ng(k2026), k17104, k1170, false);
		expect(t.translate && t.target == k1170, "target old NG on 1.7.104: translated from legacy_runtime 1.6.1170");
		const auto t2 = target_for(v5(), k17104, k1170, false);
		expect(!t2.translate && t2.target == k17104, "target V5 on 1.7.104: native");
		const auto t3 = target_for(only_for(k17104), k1170, k1170, false);
		expect(t3.translate && t3.target == k17104, "target 1.7-only build on 1.6.1170: translated from 1.7.104");
		Facts cs = v5();
		cs.lineage = "commonlib-shared";
		cs.iddbShared = true;
		expect(!target_for(cs, k17104, k1170, false).translate, "target commonlib-shared: never translated");
		Facts ab = old_ng(k2026);
		ab.ngImports = false;
		expect(!target_for(ab, k17104, k1170, false).translate && target_for(ab, k17104, k1170, true).translate, "target lineage B without imports: only with force");
	}

	// ---- placement: game 1.7.104 ----
	// SKSE loads it, and such 2026 builds run natively (CrashLogger 1.27, LexiconSKSE, ActorValueGenerator on 1.7.104)
	// DynamicStealingBlockingSKSE: 2026, REL/Relocation.h, SKSE loads it, it stops the game ("failed to open address library file").
	// The marker alone is not proof (MCM Helper 1.6.3 for 1.7 carries it too): offered only, never preselected.
	case_("DynamicStealingBlocking (Relocation.h, 2026) in Plugins, 1.7.104", old_ng(k2026), k17104, false, Advice::toLegacy, false);
	{
		const Result d = place(old_ng(k2026), k17104, k1170, false);
		expect(d.nativeOk && d.text.find("unknown") != std::string::npos && d.text.find("cannot open") == std::string::npos,
			"place REL/Relocation.h alone: unknown, not 'cannot open'");
		// MCM Helper 1.6.2 (fork, lineage A, REL/Relocation.h, no V5) and 1.6.3 (same fork, V5, REL/Relocation.h still there)
		Facts mcm162 = old_ng(k2026);
		mcm162.lineage = "A";
		case_("MCM Helper 1.6.2-like (lineage A, Relocation.h) in Plugins, 1.7.104", mcm162, k17104, false, Advice::toLegacy, false);
		Facts mcm163 = mcm162;
		mcm163.versionIndependenceEx = 3;
		case_("MCM Helper 1.6.3-like (V5 + Relocation.h) in Plugins, 1.7.104", mcm163, k17104, false, Advice::ok, false);
		case_("MCM Helper 1.6.3-like in Legacy, 1.7.104", mcm163, k17104, true, Advice::toPlugins, true);
	}
	// ActorValueGenerator: 2026, REL/IDDB.h, no V5 bit, runs on 1.7.104
	case_("ActorValueGenerator (IDDB NG 2026) in Plugins, 1.7.104", new_ng(k2026), k17104, false, Advice::ok, false);
	case_("ActorValueGenerator in Legacy, 1.7.104 (reads format 5 but does not declare 1.7: no offer)", new_ng(k2026), k17104, true, Advice::ok, false);
	case_("IDDB NG built 2024 (SKSE refuses) in Plugins, 1.7.104", new_ng(k2024), k17104, false, Advice::toLegacy, true);
	case_("IDDB NG in Legacy, 1.6.1170 (works in either folder)", new_ng(k2026), k1170, true, Advice::toPlugins, false);
	// no loader marker: absence of the IDDB marker is not proof of the old loader -> offered only, never preselected
	case_("unknown loader (no marker) 2026 in Plugins, 1.7.104", unknown_ng(k2026), k17104, false, Advice::toLegacy, false);
	{
		const Result u = place(unknown_ng(k2026), k17104, k1170, false);
		expect(u.nativeOk && u.text.find("unknown") != std::string::npos, "place unknown loader: SKSE's verdict stands, text says unknown");
		Facts both = old_ng(k2026);
		both.newRel = true;  // both markers: conflicting evidence is unknown, not "newer"
		case_("both markers 2026 in Plugins, 1.7.104 (unknown, offered only)", both, k17104, false, Advice::toLegacy, false);
		case_("both markers 2026 in Legacy, 1.7.104 (no offer to move back)", both, k17104, true, Advice::ok, false);
		const Result bt = place(both, k17104, k1170, false);
		expect(bt.text.find("both") != std::string::npos && bt.text.find("unknown") != std::string::npos, "place both markers: text says both, unknown");
		Facts bothV5 = both;
		bothV5.versionIndependenceEx = 3;
		// conflicting markers stay unknown even with V5 (or a version list): nothing overrides them
		case_("both markers + V5 in Plugins, 1.7.104 (still unknown)", bothV5, k17104, false, Advice::ok, false);
		case_("both markers + V5 in Legacy, 1.7.104 (no strong move back)", bothV5, k17104, true, Advice::toPlugins, false);
		for (const bool legacy : { false, true }) {
			const Result u = place(bothV5, k17104, k1170, legacy);
			expect(u.text.find("both") != std::string::npos && u.text.find("unknown") != std::string::npos && u.text.find("Declares") == std::string::npos,
				legacy ? "place both markers + V5 in Legacy: text says both, unknown, not 'Declares'"
				       : "place both markers + V5 in Plugins: text says both, unknown");
		}
		Facts bothList = only_for(k17104);
		bothList.newRel = true;  // only_for keeps oldRel from old_ng
		case_("both markers + lists 1.7.104 in Legacy (no strong move back)", bothList, k17104, true, Advice::toPlugins, false);
		case_("unknown loader built 2024 (SKSE refuses) in Plugins, 1.7.104", unknown_ng(k2024), k17104, false, Advice::toLegacy, true);
	}
	// code analysis of the plugin's own loader (alprobe) settles the unclear cases on 1.7
	{
		Result d = place(old_ng(k2026), k17104, k1170, false);  // DynamicStealingBlocking: SKSE loads it, unclear
		expect(loader_matters(d, k17104, false), "loader matters for an unclear to-Legacy on 1.7");
		apply_loader(d, Loader::noV5, k17104, false);
		expect(d.advice == Advice::toLegacy && d.strong && d.text.find("format 5") != std::string::npos,
			"loader noV5 (DynamicStealingBlocking): strong to-Legacy");
		Result m = place(old_ng(k2026), k17104, k1170, false);
		apply_loader(m, Loader::readsV5, k17104, false);
		expect(m.advice == Advice::ok && !m.strong, "loader readsV5 (MCM Helper 1.6.3-like without V5): ok");
		Result u = place(old_ng(k2026), k17104, k1170, false);
		apply_loader(u, Loader::unknown, k17104, false);
		expect(u.advice == Advice::toLegacy && !u.strong, "loader unknown: stays unclear");
		Result l = place(new_ng(k2026), k17104, k1170, true);  // InputManager-like: in Legacy, loader reads format 5
		apply_loader(l, Loader::readsV5, k17104, true);
		expect(l.advice == Advice::ok, "loader readsV5 in Legacy, no 1.7 declared (InputManager): no offer to move back");
		Result s16 = place(old_ng(k2026), k1170, k1170, false);
		expect(!loader_matters(s16, k1170, false), "loader analysis not used on 1.6");
		Result refused = place(old_ng(k2024), k17104, k1170, false);  // SKSE refuses: already certain
		expect(!loader_matters(refused, k17104, false), "loader analysis not used when SKSE refuses the plugin");
	}
	// texts: the version comes from legacy_runtime unless the DLL lists one
	{
		const Result a = place(old_ng(k2024), k17104, k1170, false);
		expect(a.text.find("Built for") == std::string::npos && a.text.find("legacy_runtime") != std::string::npos,
			"text  legacy_runtime is named as the source, not 'built for'");
		const Result b = place(only_for(k17104), k1170, k1170, false);
		expect(b.text.find("the game version it lists") != std::string::npos, "text  a listed version is named as listed");
	}
	// SKSE version requirement (xseMinimum)
	{
		Facts x = new_ng(k2026);  // passes SKSE's other checks
		x.xseMinimum = pack(2, 3, 2);
		const Result r1 = place(x, k17104, k1170, false, false, pack(2, 3, 1));
		expect(r1.advice == Advice::unsupported && !r1.strong && r1.text.find("newer SKSE") != std::string::npos,
			"xse   requires SKSE 2.3.2 on 2.3.1: update SKSE, no move suggested");
		Facts y = v5();
		y.xseMinimum = pack(2, 3, 1);
		expect(place(y, k17104, k1170, false, false, pack(2, 3, 1)).advice == Advice::ok, "xse   requirement met: unchanged");
	}
	case_("DynamicStealingBlocking in Plugins, 1.6.1170", old_ng(k2026), k1170, false, Advice::ok, false);
	case_("Bruiser (old NG 2024) in Plugins, 1.7.104", old_ng(k2024), k17104, false, Advice::toLegacy, true);
	case_("InputManager in Legacy, 1.7.104", old_ng(k2026), k17104, true, Advice::ok, false);
	case_("SlaveTatsNG (V5) in Legacy, 1.7.104", v5(), k17104, true, Advice::toPlugins, true);
	case_("SlaveTatsNG (V5) in Plugins, 1.7.99", v5(), k1799, false, Advice::ok, false);
	{
		Facts cs = old_ng(k2024);
		cs.lineage = "commonlib-shared";
		cs.iddbShared = true;
		case_("commonlib-shared built 2024 without V5, Plugins, 1.7.104", cs, k17104, false, Advice::unsupported, false);
		cs.versionIndependenceEx = 3;
		case_("commonlib-shared V5, Plugins, 1.7.104", cs, k17104, false, Advice::ok, false);
	}
	case_("build listing only 1.7.104, Legacy, 1.7.104", only_for(k17104), k17104, true, Advice::toPlugins, true);

	// ---- placement: games 1.6.x (newer plugins on an older game) ----
	case_("1.7-only build in Plugins, 1.6.1170", only_for(k17104), k1170, false, Advice::toLegacy, true);
	case_("1.7-only build in Legacy, 1.6.1170", only_for(k17104), k1170, true, Advice::ok, false);
	case_("1.6.1170-only build in Plugins, 1.6.640", only_for(k1170), k640, false, Advice::toLegacy, true);
	case_("old NG in Plugins, 1.6.1170 (reads 1.6 library itself)", old_ng(k2024), k1170, false, Advice::ok, false);
	case_("old NG in Legacy, 1.6.1170 (works in either folder)", old_ng(k2024), k1170, true, Advice::toPlugins, false);
	case_("old NG in Legacy, 1.6.640 (translated from 1.6.1170)", old_ng(k2024), k640, true, Advice::ok, false);
	case_("V5 in Plugins, 1.6.1170", v5(), k1170, false, Advice::ok, false);

	// ---- special files ----
	{
		Facts b = v5();
		b.isBridge = true;
		case_("SKSE-Bridge in Legacy", b, k17104, true, Advice::toPlugins, true);
		case_("SKSE-Bridge in Plugins", b, k17104, false, Advice::ok, false);
		Facts q;
		q.pe64 = q.hasLoad = q.hasQuery = true;
		case_("pre-AE plugin (SKSEPlugin_Query only)", q, k17104, false, Advice::unsupported, false);
		Facts n;
		n.pe64 = true;
		case_("DLL that is not an SKSE plugin", n, k17104, false, Advice::none, false);
	}

	// decide(): the advice shown to users. Moves only on certain grounds; suspicion is never advice.
	{
		const Observed none, ran{ Observed::Kind::ran, false, "", "2026-12-23" };
		const Observed al{ Observed::Kind::message, true, "X.dll: REL/Relocation.h(613): failed to open address library file", "2026-12-23" };
		const Observed other{ Observed::Kind::message, false, "X.dll: PapyrusExtender is required", "2026-12-23" };
		const auto     d = [&](const Facts& f, std::uint32_t game, bool leg, Loader l, const Observed& o) { return decide(f, game, k1170, leg, false, 0, l, o); };
		const auto     is = [&](const Result& r, Advice a, bool strong) { return r.advice == a && r.strong == strong; };
		const auto     weak = [](const Result& r) { return (r.advice == Advice::toLegacy || r.advice == Advice::toPlugins) && !r.strong; };

		// Never a non-strong move, whatever the facts, loader verdict and observation
		bool anyWeak = false;
		for (const Facts& f : { old_ng(k2026), old_ng(k2024), unknown_ng(k2026), new_ng(k2026), v5(), only_for(k1170), only_for(k17104) }) {
			for (const auto game : { k640, k1170, k1799, k17104 }) {
				for (const bool leg : { false, true }) {
					for (const auto l : { Loader::unknown, Loader::readsV5, Loader::noV5 }) {
						for (const Observed* o : { &none, &ran, &al, &other }) {
							anyWeak = anyWeak || weak(d(f, game, leg, l, *o));
						}
					}
				}
			}
		}
		expect(!anyWeak, "decide never returns an unclear (non-strong) move: 7 plugins x 4 games x 2 folders x 3 loaders x 4 observations");

		// The reported false positives: SKSE loads the plugin, the loader only looks old
		expect(is(d(old_ng(k2026), k17104, false, Loader::unknown, none), Advice::ok, false), "decide old NG 2026, never seen: leave it");
		expect(is(d(old_ng(k2026), k17104, false, Loader::noV5, none), Advice::ok, false), "decide old NG 2026, code analysis says no format 5: still leave it (note only)");
		expect(d(old_ng(k2026), k17104, false, Loader::noV5, none).text.find("not certain") != std::string::npos, "decide the code analysis appears as a note");
		expect(is(d(unknown_ng(k2026), k17104, false, Loader::unknown, none), Advice::ok, false), "decide NG without loader markers, never seen: leave it");
		expect(is(d(old_ng(k2026), k17104, false, Loader::noV5, ran), Advice::ok, false) &&
		           d(old_ng(k2026), k17104, false, Loader::noV5, ran).text.find("not certain") == std::string::npos,
			"decide seen running: works where it is, and no note from the code analysis");
		// Certain grounds
		expect(is(d(old_ng(k2024), k17104, false, Loader::unknown, none), Advice::toLegacy, true), "decide SKSE refuses it (must be recompiled): to Legacy");
		expect(is(d(only_for(k1170), k17104, false, Loader::unknown, none), Advice::toLegacy, true), "decide lists only 1.6.1170: to Legacy");
		const Result stopped = d(old_ng(k2026), k17104, false, Loader::unknown, al);
		expect(is(stopped, Advice::toLegacy, true) && stopped.text.find("failed to open address library file") != std::string::npos,
			"decide stopped the game with an Address Library error: to Legacy, quoting the error");
		expect(is(d(old_ng(k2026), k17104, false, Loader::unknown, other), Advice::ok, false) &&
		           d(old_ng(k2026), k17104, false, Loader::unknown, other).text.find("moving it does not help") != std::string::npos,
			"decide a message that is not an Address Library error: no move");
		{
			Facts shared = old_ng(k2026);
			shared.iddbShared = true;  // the bridge would not translate it
			expect(is(d(shared, k17104, false, Loader::unknown, al), Advice::unsupported, false), "decide Address Library error, bridge cannot translate it: unsupported, no move");
		}
		expect(is(d(old_ng(k2024), k17104, false, Loader::unknown, ran), Advice::ok, false), "decide seen running wins over the modelled SKSE rule");
		// In Legacy
		expect(is(d(old_ng(k2026), k17104, true, Loader::readsV5, none), Advice::ok, false), "decide Legacy, translated: stays (reading format 5 is no reason to move back)");
		expect(is(d(v5(), k17104, true, Loader::unknown, none), Advice::toPlugins, true), "decide Legacy, declares 1.7 (V5): back to Plugins");
		expect(is(d(v5(), k17104, true, Loader::unknown, al), Advice::ok, false), "decide Legacy, V5 but it stopped the game when loaded directly: stays");
		{
			Facts shared = old_ng(k2026);
			shared.iddbShared = true;
			expect(is(d(shared, k17104, true, Loader::unknown, none), Advice::ok, false), "decide Legacy, untranslated, never seen directly: leave it");
			expect(is(d(shared, k17104, true, Loader::unknown, ran), Advice::toPlugins, true), "decide Legacy, untranslated, ran directly before: back to Plugins");
		}
		expect(is(d(old_ng(k2026), k1170, false, Loader::unknown, none), Advice::ok, false), "decide 1.6.1170 game: nothing to do");
	}

	expect(ver_str(k17104) == "1.7.104.0" && ver_short(k640) == "1.6.640", "ver   formatting");
	// ---- plugins that read versionlib-*.bin themselves ([Translate] file_loader) ----
	{
		Facts own = plugin();  // skse64-style: Address Library flag, no CommonLib mapping
		own.versionIndependence = 1;
		own.versionIndependenceEx = 1;
		own.timeDateStamp = k2024;
		own.ownReader = true;
		const Result refused = decide(own, k17104, k1170, false, false, 0, Loader::unknown, {});
		expect(refused.advice == Advice::toLegacy && refused.strong && refused.target.target == k1170, "own reader refused by SKSE: move to Legacy");
		own.timeDateStamp = k2026;
		expect(decide(own, k17104, k1170, false, false, 0, Loader::unknown, {}).advice == Advice::ok, "own reader SKSE loads, nothing seen: leave it");
		Observed failed;
		failed.kind = Observed::Kind::message;
		failed.addressLibraryError = true;
		failed.text = "x.dll: could not load the address library";
		const Result f = decide(own, k17104, k1170, false, false, 0, Loader::unknown, failed);
		expect(f.advice == Advice::toLegacy && f.strong && f.text.find("needs a build") == std::string::npos, "own reader that failed on this game: move to Legacy");
		Observed ran;
		ran.kind = Observed::Kind::ran;
		expect(decide(own, k17104, k1170, false, false, 0, Loader::unknown, ran).advice == Advice::ok, "own reader that ran on this game: leave it");
		expect(place(own, k17104, k1170, true).advice == Advice::ok, "own reader in Legacy: stays");
		own.ownReader = false;  // file_loader=0
		expect(decide(own, k17104, k1170, false, false, 0, Loader::unknown, failed).advice == Advice::unsupported, "same plugin with file_loader=0: unsupported");
		Facts decl = v5();
		decl.ownReader = true;
		expect(!file_target(decl, k17104, k1170).translate && !file_target(only_for(k17104), k17104, k1170).translate, "a DLL that declares this game is never given a translated file");
	}

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
