// Which game vtables gained slots in 1.7.99, decided per vtable (per base subobject), for rtti.cpp.
// Pure logic on RTTI names and displacements: no Windows headers, so tests/ builds and runs it natively.
//
// A class has one vtable per polymorphic base subobject. A slot inserted into an interface moves only the
// vtable of the subobject that contains that interface. ThirdPersonState has TESCameraState at offset 0 and
// PlayerInputHandler at 0x20: its vtable at 0 is unchanged in 1.7.99 (16 slots), its vtable at 0x20 went 5 -> 7.
// Up to 0.7.4 the bridge used the whole class's base list, so it treated both as changed (defect V1).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace bridge
{
	struct VtableChange
	{
		const char* exeName;   // RTTI name in SkyrimSE.exe, without ".?AV"/".?AU" ("MenuEventHandler@@")
		const char* cls;       // display name
		unsigned    insertAt;  // first moved slot; 0 when the insertion point is not known (every slot treated as moved)
		unsigned    added;
		bool        exactInsert;
		const char* effect;
		// Slots the interface has on 1.6, set only when the functions 1.7.99 added do nothing by default (return 0 or
		// nothing), so a plugin class that lacks them can be given a stub (vtderive.h). 0 = no such class is adapted.
		unsigned slots16{ 0 };
	};

	const std::vector<VtableChange>& vtable_changes();

	// One entry of a class's base class array (MSVC RTTI BaseClassDescriptor), entry 0 being the class itself.
	struct VtBase
	{
		std::string   name;   // stripped RTTI name ("PlayerInputHandler@@", or "Foo@RE@@" in a CommonLib plugin)
		std::int32_t  mdisp;  // offset of this base in the complete object (non-virtual bases)
		std::int32_t  pdisp;  // -1 unless the base is reached through a virtual base
	};

	// True if `name` is the interface `ch`, either as the game names it or as CommonLib's RE:: type.
	[[nodiscard]] bool vt_name_matches(const std::string& name, const VtableChange& ch);

	// The change affecting the vtable of the subobject at `subobjectOffset` (the COL offset), or null.
	// A base counts when it lies in that subobject (mdisp == offset). Bases under a virtual base cannot be placed
	// statically and count, so the answer is conservative there.
	[[nodiscard]] const VtableChange* vt_change_for_subobject(const std::vector<VtBase>& bases, std::uint32_t subobjectOffset);

	// Slot mapping between the plugin's layout and the game's for a changed vtable (vtadapt.cpp).
	// direction +1: plugin built before 1.7.99, game from 1.7.99 on; -1: the reverse.
	// False when the plugin's slot does not exist in the game (a slot 1.7.99 added, on a 1.6 game).
	[[nodiscard]] bool     vt_map_slot(const VtableChange& ch, int direction, unsigned pluginSlot, unsigned& gameSlot);
	[[nodiscard]] unsigned vt_plugin_slot_count(const VtableChange& ch, int direction, unsigned gameSlots);

	// The change affecting any vtable of the class (whole base list). Used to report a plugin class once.
	[[nodiscard]] const VtableChange* vt_change_for_class(const std::vector<VtBase>& bases);
}
