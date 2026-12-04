// Vtable-change regression tests (defects V1 and V2). Native build, see run.sh.
//
//   vtchange_test              built-in cases (base lists copied from SkyrimSE.exe 1.7.104 RTTI)
//   vtchange_test --stdin      one vtable per line: "<offset> <name>:<mdisp>:<pdisp> ..." -> "1"/"0" (changed or not)
//                              used by real_vtables.py on the real executables
#include "../src/vtchange.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

using namespace bridge;

namespace
{
	int failures = 0;

	void check(const char* name, const std::vector<VtBase>& bases, std::uint32_t off, const char* want)
	{
		const VtableChange* ch = vt_change_for_subobject(bases, off);
		const std::string   got = ch ? ch->cls : "-";
		const bool          pass = got == want;
		failures += !pass;
		std::printf("%s  %-62s offset 0x%-3X -> %s%s%s\n", pass ? "ok  " : "FAIL", name, off, got.c_str(), pass ? "" : ", expected ",
			pass ? "" : want);
	}

	int stdin_mode()
	{
		std::string line;
		while (std::getline(std::cin, line)) {
			std::istringstream  in(line);
			std::uint32_t       off = 0;
			std::vector<VtBase> bases;
			in >> off;
			for (std::string tok; in >> tok;) {
				const auto a = tok.rfind(':'), b = tok.rfind(':', a - 1);
				bases.push_back({ tok.substr(0, b), std::atoi(tok.substr(b + 1, a - b - 1).c_str()), std::atoi(tok.substr(a + 1).c_str()) });
			}
			std::printf("%d\n", vt_change_for_subobject(bases, off) != nullptr);
		}
		return 0;
	}
}

int main(int argc, char** argv)
{
	if (argc > 1 && std::strcmp(argv[1], "--stdin") == 0) {
		return stdin_mode();
	}

	// SkyrimSE.exe 1.7.104 RTTI. ThirdPersonState: TESCameraState at 0 (16 slots in both versions),
	// PlayerInputHandler at 0x20 (5 -> 7 slots).
	const std::vector<VtBase> third{ { "ThirdPersonState@@", 0, -1 }, { "TESCameraState@@", 0, -1 },
		{ "BSIntrusiveRefCounted@@", 8, -1 }, { "PlayerInputHandler@@", 0x20, -1 } };
	check("ThirdPersonState primary (V1: unchanged)", third, 0x00, "-");
	check("ThirdPersonState PlayerInputHandler subobject", third, 0x20, "RE::PlayerInputHandler");

	// JournalMenu: IMenu at 0 (9 slots in both), MenuEventHandler at 0x30 (6 -> 8), BSTEventSink<BSSystemEvent> at 0x40 (2).
	const std::vector<VtBase> journal{ { "JournalMenu@@", 0, -1 }, { "IMenu@@", 0, -1 }, { "FxDelegateHandler@@", 0, -1 },
		{ "MenuEventHandler@@", 0x30, -1 }, { "BSIntrusiveRefCounted@@", 0x38, -1 }, { "?$BSTEventSink@VBSSystemEvent@@@@", 0x40, -1 } };
	check("JournalMenu primary (V1: unchanged)", journal, 0x00, "-");
	check("JournalMenu MenuEventHandler subobject", journal, 0x30, "RE::MenuEventHandler");
	check("JournalMenu BSTEventSink subobject", journal, 0x40, "-");

	// LookHandler: PlayerInputHandler is its primary base (5 -> 7 slots).
	const std::vector<VtBase> look{ { "LookHandler@@", 0, -1 }, { "PlayerInputHandler@@", 0, -1 } };
	check("LookHandler primary", look, 0x00, "RE::PlayerInputHandler");
	const std::vector<VtBase> mehSelf{ { "MenuEventHandler@@", 0, -1 } };
	check("MenuEventHandler itself", mehSelf, 0x00, "RE::MenuEventHandler");

	// V2: changed roots CommonLib does not document.
	check("BSWin32GamerProfile", { { "BSWin32GamerProfile@@", 0, -1 }, { "BSGamerProfile@@", 0, -1 } }, 0, "BSGamerProfile");
	check("MarketplaceBundleContent", { { "MarketplaceBundleContent@@", 0, -1 }, { "MarketplaceContent@@", 0, -1 } }, 0, "MarketplaceContent");
	check("BSUserContentSearcherAgent", { { "BSUserContentSearcherAgent@BSPlatform@@", 0, -1 } }, 0, "BSPlatform::BSUserContentSearcherAgent");
	check("marketplaceDownload", { { "marketplaceDownload@BSBNETFile@BSPlatform@@", 0, -1 }, { "download@BSBNETFile@BSPlatform@@", 0, -1 } }, 0,
		"BSPlatform::BSBNETFile::download");

	// Plugin-side names (CommonLib RE:: namespace) and a virtual base (placement unknown: conservative).
	check("plugin class deriving RE::PlayerInputHandler at 0", { { "MyHandler@@", 0, -1 }, { "PlayerInputHandler@RE@@", 0, -1 } }, 0,
		"RE::PlayerInputHandler");
	check("changed interface under a virtual base", { { "X@@", 0, -1 }, { "MenuEventHandler@@", 0, 8 } }, 0, "RE::MenuEventHandler");
	check("unrelated class", { { "TESObjectREFR@@", 0, -1 }, { "TESForm@@", 0, -1 } }, 0, "-");
	check("name that only contains a key", { { "XMenuEventHandler@@", 0, -1 } }, 0, "-");

	const VtableChange* c = vt_change_for_class(third);
	failures += !c;
	std::printf("%s  class-level report for ThirdPersonState still finds PlayerInputHandler\n", c ? "ok  " : "FAIL");

	std::printf("%s (%d failure(s))\n", failures ? "FAILED" : "passed", failures);
	return failures ? 1 : 0;
}
