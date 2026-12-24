#include "vtchange.h"

namespace bridge
{
	// Insertion points of the first four: CommonLibSSE-NG 9955ae3 (kAE1799AddedVFuncCount + VersionShift),
	//   include/RE/M/MenuEventHandler.h:42-59, include/RE/P/PlayerInputHandler.h:39-52,
	//   include/RE/B/BSSystemUtility.h:53-56, include/RE/B/BSSaveDataSystemUtility.h:137. [Verified]
	// The other four (defect V2): slot counts from SkyrimSE.exe 1.6.1170 vs 1.7.104 RTTI
	//   (docs/research/1.7-transition/evidence/vtable_changes.csv). [Verified] Their insertion points cannot be read
	//   from the binaries (identical default stubs, REPORT 7.1), so every slot is treated as moved. [Unknown]
	// slots16 and the defaults of the new slots: base-class vtables of both executables. MenuEventHandler 6 -> 8, new slots
	//   2-3 `xor al,al; ret`; PlayerInputHandler 5 -> 7, new slots 2-3 `ret 0`. The two system utilities are left at 0:
	//   their new functions write through a pointer or return true. [Verified]
	const std::vector<VtableChange>& vtable_changes()
	{
		static const std::vector<VtableChange> k = {
			{ "MenuEventHandler@@", "RE::MenuEventHandler", 2, 2, true,
				"1.7.99 calls ProcessKinect/Thumbstick/MouseMove/Button at slots 4-7 (were 2-5); slots 2-3 are new (MotionGesture, Sixaxis)", 6 },
			{ "PlayerInputHandler@@", "RE::PlayerInputHandler", 2, 2, true,
				"1.7.99 calls ProcessThumbstick/MouseMove/Button at slots 4-6 (were 2-4); slots 2-3 are new (MotionGesture, Sixaxis)", 5 },
			{ "BSSystemUtility@@", "RE::BSSystemUtility", 2, 1, true, "every slot from 2 moved up by 1" },
			{ "BSSaveDataSystemUtility@@", "RE::BSSaveDataSystemUtility", 5, 6, true, "every slot from 5 moved up by 6" },
			{ "BSGamerProfile@@", "BSGamerProfile", 0, 2, false, "2 slots added (6 -> 8), position unknown: every slot treated as moved" },
			{ "MarketplaceContent@@", "MarketplaceContent", 0, 2, false, "2 slots added (13 -> 15), position unknown: every slot treated as moved" },
			{ "BSUserContentSearcherAgent@BSPlatform@@", "BSPlatform::BSUserContentSearcherAgent", 0, 3, false,
				"3 slots added (13 -> 16), position unknown: every slot treated as moved" },
			{ "download@BSBNETFile@BSPlatform@@", "BSPlatform::BSBNETFile::download", 0, 1, false,
				"1 slot added (7 -> 8), position unknown: every slot treated as moved" },
		};
		return k;
	}

	bool vt_name_matches(const std::string& name, const VtableChange& ch)
	{
		const std::string exe(ch.exeName);
		if (name == exe) {
			return true;
		}
		// CommonLib puts every game type in namespace RE: "Foo@@" in the exe is "Foo@RE@@" in a plugin.
		return exe.size() > 2 && name == exe.substr(0, exe.size() - 2) + "@RE@@";
	}

	namespace
	{
		const VtableChange* find(const VtBase& b)
		{
			for (const auto& ch : vtable_changes()) {
				if (vt_name_matches(b.name, ch)) {
					return &ch;
				}
			}
			return nullptr;
		}
	}

	const VtableChange* vt_change_for_subobject(const std::vector<VtBase>& bases, std::uint32_t subobjectOffset)
	{
		for (const auto& b : bases) {
			if (b.pdisp == -1 && b.mdisp != static_cast<std::int32_t>(subobjectOffset)) {
				continue;  // another subobject: its vtable is a different one
			}
			if (const auto* ch = find(b)) {
				return ch;
			}
		}
		return nullptr;
	}

	const VtableChange* vt_change_for_class(const std::vector<VtBase>& bases)
	{
		for (const auto& b : bases) {
			if (const auto* ch = find(b)) {
				return ch;
			}
		}
		return nullptr;
	}

	bool vt_map_slot(const VtableChange& ch, int direction, unsigned s, unsigned& out)
	{
		if (!ch.exactInsert || s < ch.insertAt || direction == 0) {
			out = s;
			return ch.exactInsert || direction == 0;
		}
		if (direction > 0) {  // 1.6 plugin on 1.7: the slots from insertAt moved up
			out = s + ch.added;
			return true;
		}
		if (s < ch.insertAt + ch.added) {  // 1.7 plugin on 1.6: a slot 1.7.99 added
			return false;
		}
		out = s - ch.added;
		return true;
	}

	unsigned vt_plugin_slot_count(const VtableChange& ch, int direction, unsigned gameSlots)
	{
		if (direction > 0) {
			return gameSlots > ch.added ? gameSlots - ch.added : 0;
		}
		return direction < 0 ? gameSlots + ch.added : gameSlots;
	}
}
