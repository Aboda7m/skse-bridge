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
		return f;
	}
	// CommonLibSSE-NG with the REL/IDDB.h loader, no V5 bit (ActorValueGenerator 2026)
	Facts new_ng(std::uint32_t ts)
	{
		Facts f = old_ng(ts);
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
	// DynamicStealingBlockingSKSE: 2026, REL/Relocation.h, SKSE loads it, it stops the game ("failed to open address library file")
	case_("DynamicStealingBlocking (old NG 2026) in Plugins, 1.7.104", old_ng(k2026), k17104, false, Advice::toLegacy, true);
	// ActorValueGenerator: 2026, REL/IDDB.h, no V5 bit, runs on 1.7.104
	case_("ActorValueGenerator (IDDB NG 2026) in Plugins, 1.7.104", new_ng(k2026), k17104, false, Advice::ok, false);
	case_("ActorValueGenerator in Legacy, 1.7.104 (offered only)", new_ng(k2026), k17104, true, Advice::toPlugins, false);
	case_("IDDB NG built 2024 (SKSE refuses) in Plugins, 1.7.104", new_ng(k2024), k17104, false, Advice::toLegacy, true);
	case_("IDDB NG in Legacy, 1.6.1170 (works in either folder)", new_ng(k2026), k1170, true, Advice::toPlugins, false);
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

	expect(ver_str(k17104) == "1.7.104.0" && ver_short(k640) == "1.6.640", "ver   formatting");
	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
