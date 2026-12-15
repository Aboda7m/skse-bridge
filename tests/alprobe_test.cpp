// Address Library loader probe (src/alprobe.cpp) on real plugin DLLs, when they are on this machine
// (example-sources/ is not in the repository). Each expectation is the loader's format check as read by hand in a
// disassembler. Usage: alprobe_test <repo root>
#include "../src/alprobe.h"
#include "../src/idscan.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace bridge;

namespace
{
	int failures = 0, checks = 0, skipped = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		if (!ok) {
			++failures;
		}
		std::printf("%s  %s\n", ok ? "ok   " : "FAIL ", what.c_str());
	}

	void run(const std::string& root, const char* rel, alprobe::Verdict want, const char* note)
	{
		std::ifstream f(root + "/" + rel, std::ios::binary);
		if (!f) {
			++skipped;
			std::printf("skip   %s (not on this machine)\n", rel);
			return;
		}
		const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		idscan::Image img;
		if (!idscan::parse(bytes, img)) {
			expect(false, std::string(rel) + ": not a PE32+ file");
			return;
		}
		const auto r = alprobe::probe(img);
		std::string fm;
		for (int v : r.formats) {
			fm += (fm.empty() ? "" : ",") + std::to_string(v);
		}
		expect(r.verdict == want, std::string(note) + " -> " + alprobe::verdict_name(r.verdict) + " [" + fm + "]");
	}
}

int main(int argc, char** argv)
{
	const std::string root = argc > 1 ? argv[1] : ".";
	using V = alprobe::Verdict;
	run(root, "example-sources/MCM Helper-53000-1-6-2-1777219181/SkyrimSE/SKSE/Plugins/MCMHelper.dll", V::noV5,
		"MCM Helper 1.6.2 (cmp eax, 2 only)");
	run(root, "example-sources/MCM Helper 53000 1.6.3 2026-08-26T18-07Z kATsMWjPO/SkyrimSE/SKSE/Plugins/MCMHelper.dll", V::readsV5,
		"MCM Helper 1.6.3 (patched old loader: 1, 2, 5)");
	run(root, "example-sources/ActorValueGenerator/ActorValueGenerator.dll", V::readsV5, "ActorValueGenerator (IDDB loader, no V5 flag)");
	run(root, "example-sources/SlaveTatsNG/SKSE/Plugins/SlaveTatsNG.dll", V::readsV5, "SlaveTatsNG (IDDB loader)");
	run(root, "example-sources/Dynamic Stealing Blocking SKSE/SKSE/Plugins/DynamicStealingBlockingSKSE.dll", V::noV5,
		"DynamicStealingBlockingSKSE (old loader; fails on 1.7.104)");
	run(root, "example-sources/Bruiser Hand-to-Hand Core Files-/SKSE/Plugins/BruiserHandToHandSKSEPlugin.dll", V::noV5,
		"BruiserHandToHand (old loader)");
	run(root, "example-sources/Improved Camera SE-93962-1-1-2-1757468263/skse/plugins/ImprovedCameraSE.dll", V::noV5,
		"ImprovedCameraSE 1.1.2 (old loader)");
	run(root, "example-sources/Cooking Skill Overhaul 199590 1.0.0 2026-11-18T05-00Z gbrZ4ybKj/SKSE/Plugins/FreeCooking.dll",
		V::inconclusive, "FreeCooking (libxse: shared message, not analysed)");
	run(root, "example-sources/Rain Extinguishes Fires -/SKSE/Plugins/RainExtinguishesFires.dll", V::inconclusive,
		"RainExtinguishesFires (libxse: shared message, not analysed)");
	// Nexus report 2026-12-15 (both run on 1.7.104 per the reporter)
	run(root, "example-sources/STB Hotkey System 191157 1.6/SKSE/Plugins/STB_HotkeySystem.dll", V::readsV5,
		"STB_HotkeySystem 1.6 (MIT NG 3.7, author-patched check: 2 or 5)");
	run(root, "example-sources/Skyrim Cheat Menu/SKSE/Plugins/SkyrimCheatMenu.dll", V::readsV5,
		"SkyrimCheatMenu (FetchContent CommonLibSSE, accepts 2 and 5)");
	std::printf("%d checks, %d failed, %d skipped\n", checks, failures, skipped);
	return failures ? 1 : 0;
}
