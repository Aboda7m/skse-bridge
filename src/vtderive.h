// Plugin classes that derive from a game interface whose vtable gained slots in 1.7.99.
// Pure logic on a loaded module image: no Windows headers, so tests/ builds and runs it natively (also on real plugin DLLs).
//
// Problem: a plugin class derived from RE::MenuEventHandler carries the vtable its compiler laid out: 6 slots on 1.6, with
// ProcessButton at 5. The game from 1.7.99 on calls ProcessButton at slot 7, past the end of that table. IDs do not help.
//
// What this does: for each such vtable it lays out a second table in the game's layout and points every reference the
// plugin has to its own vtable (the `lea` in constructors and destructors, and pointers stored in its data) at it, before
// those constructors run. The new slots get a stub that returns 0, which is what the game's own default functions do in
// both interfaces covered (SkyrimSE.exe 1.7.104: MenuEventHandler slots 2-3 `xor al,al; ret`, PlayerInputHandler `ret`).
// From the insertion point on, one slot number means one function to the game and another to the plugin's own code, so
// those slots hold a small thunk that looks at the return address: a call from inside the plugin gets the plugin's
// function for that slot, any other call the game's.
#pragma once

#include "vtchange.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bridge::vtderive
{
	struct Section
	{
		std::uint32_t rva{ 0 }, size{ 0 };  // size: what is readable in the loaded image
		bool          exec{ false };
	};
	struct Image
	{
		std::uint8_t*        base{ nullptr };  // where the module is loaded, relocations applied
		std::uint32_t        size{ 0 };
		std::vector<Section> sections;
	};
	[[nodiscard]] bool parse(std::uint8_t* base, Image& out);  // PE64 headers of a loaded module

	enum class State
	{
		adapt,          // laid out for the plugin's runtime, and the plugin refers to it: can be replaced
		gameLayout,     // its slot count says it already has the game's layout (or this cannot be told apart): left alone
		notCovered,     // an interface whose new slots have other defaults, or an unknown insertion point
		unreferenced    // nothing in the plugin refers to it: no object can carry it
	};
	struct Found
	{
		std::uint32_t              vt{ 0 };  // RVA of slot 0
		std::string                cls;      // stripped RTTI name of the class
		std::uint32_t              subobject{ 0 };
		const VtableChange*        change{ nullptr };
		unsigned                   slots{ 0 };
		State                      state{ State::notCovered };
		std::vector<std::uint32_t> code;  // RVAs of the 4-byte displacement of `lea r64,[rip+disp32]` that yield vt
		std::vector<std::uint32_t> data;  // RVAs of 8-byte pointers to vt outside code
	};
	// Every vtable of the module whose subobject contains a changed interface. direction: see vtable_direction (+1, -1).
	[[nodiscard]] std::vector<Found> find(const Image& img, int direction);
	[[nodiscard]] const char*        state_text(State s) noexcept;

	constexpr std::size_t kThunkBytes = 64;
	// Slots of the new table, and how many of them need a thunk.
	[[nodiscard]] unsigned table_slots(const Found& f, int direction) noexcept;
	[[nodiscard]] unsigned thunk_count(const Found& f, int direction) noexcept;
	// Fill `table` (table_slots + 1 qwords; table[0] is the RTTI locator, so the vtable starts at table + 1) and `thunks`
	// (thunk_count * kThunkBytes bytes, executable later). stub: a function that returns 0.
	void build(const Image& img, const Found& f, int direction, std::uint64_t stub, std::uint64_t* table, std::uint8_t* thunks);
	// Displacement for a reference in code; false when the new table is out of its reach.
	[[nodiscard]] bool displacement(const Image& img, std::uint32_t dispRva, std::uint64_t newVt, std::int32_t& out) noexcept;
}
