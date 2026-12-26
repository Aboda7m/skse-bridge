// Decisions of the shadow objects (vmshadow.cpp) that do not need the running game: which register an access
// uses, what the instruction does with that register, and which real offset an access means.
// Pure logic on bytes and numbers: no Windows headers, so tests/ builds and runs it natively.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace bridge::shadow
{
	// The memory operand and register use of one instruction.
	struct Insn
	{
		bool        ok{ false };       // decoded, and it has a memory operand with a register base or index
		std::size_t len{ 0 };          // instruction length (0 = unknown)
		int         base{ -1 };        // memory operand base register (0..15), -1 none
		int         index{ -1 };       // index register, -1 none
		int         scale{ 1 };
		std::int64_t disp{ 0 };        // memory operand displacement (sign-extended)
		int         gpr{ -1 };         // ModRM.reg when the opcode uses it as a general-purpose register, else -1
		bool        gprWritten{ false };  // the instruction writes `gpr` (mov r,[m]; add r,[m]; movzx; cmovcc ...)
		bool        gprStored{ false };   // the instruction writes `gpr` (or a value made from it) to memory
		unsigned    implicitWrites{ 0 };  // bit per register the instruction writes without naming it (mul: RAX|RDX ...)
		bool        string{ false };      // movs/stos/lods/cmps/scas (RSI/RDI)
		bool        rep{ false };         // with a REP/REPE/REPNE prefix
	};

	[[nodiscard]] Insn decode(const std::uint8_t* ip, std::size_t avail) noexcept;

	// Why an access cannot be redirected safely; none = it can.
	enum class Refusal
	{
		none,
		noRegister,      // no register base/index near the fault (RIP-relative, absolute, unknown form)
		storesPointer,   // the instruction stores the pointer register itself; the store would leak the real address
		implicitWrite,   // the instruction writes the pointer register implicitly (mul/div/cmpxchg on RAX/RDX)
		exchange,        // xchg/xadd/cmpxchg with the pointer register as the exchanged value
	};
	[[nodiscard]] Refusal check(const Insn& d, int reg) noexcept;

	// A [base+index*scale+disp] operand where neither register alone is near the fault, but the sum is exactly the
	// fault: CommonLib's REL::ID reads `mov rax,[rax+rbx]` (rax = the ID's offset, rbx = the game's module base).
	// Returns the register that can carry the redirect (the whole delta, so base, or index when scale is 1), or -1.
	[[nodiscard]] int pick_sum_reg(const Insn& d, std::uint64_t baseVal, std::uint64_t indexVal, std::uint64_t fault) noexcept;
	[[nodiscard]] const char* refusal_name(Refusal r) noexcept;

	// After the single step: the value to put back in a redirected register. `orig` was its value (shadow space),
	// `expect` what the bridge set (real space), `now` its value after the instruction.
	//  - the instruction loaded into that register: keep `now` (it is data, not the pointer)
	//  - otherwise: move it back to shadow space by the same amount the instruction moved it (string ops, rep)
	[[nodiscard]] std::uint64_t restore(const Insn& d, int reg, std::uint64_t orig, std::uint64_t expect, std::uint64_t now) noexcept;

	// A range of members that moved as a block: [from16, from16 + size) in the 1.6 layout is at to17 in the 1.7 layout.
	struct Segment
	{
		std::uint64_t from16, size, to17;
	};

	// An array of `count` objects of `stride` bytes at from16 in the 1.6 layout (to17 in the 1.7 layout).
	struct Array
	{
		std::uint64_t from16, stride, count, to17;
	};

	// One class whose members from `insertAt` on moved by `inserted` bytes in 1.7.99.
	struct Layout
	{
		std::uint64_t              insertAt{ 0 };
		std::uint64_t              inserted{ 0 };
		std::uint64_t              span{ 0 };       // bytes the shadow covers; real offsets at or past it are refused
		std::vector<std::uint64_t> gameBases;       // base-subobject offsets in the running game's layout (RTTI), incl. 0
		// A class whose ranges moved by different amounts (BSInputEventQueue). Not empty: used instead of insertAt/inserted.
		// A member outside every range exists in one layout only.
		std::vector<Segment>       segments{};
		// The class has no base subobjects, and the plugin's own (inline) code hands the game pointers to its members:
		// an interior pointer game code holds was computed by the plugin, with the plugin's layout (resolve_game).
		bool                       interiorIsPlugin{ false };
		std::vector<Array>         arrays{};  // with interiorIsPlugin: the objects such pointers point at
	};

	// Plugin-layout offset -> game offset. False when the member does not exist in the running game.
	[[nodiscard]] bool map_offset(const Layout& k, std::uint64_t o, bool plugin17, bool game17, std::uint64_t& out) noexcept;

	// Base-subobject offsets in the plugin's layout (the game's, moved back), sorted.
	[[nodiscard]] std::vector<std::uint64_t> plugin_bases(const Layout& k, bool plugin17, bool game17);

	enum class Rule
	{
		sameLayout,   // plugin and game use the same layout
		gameLayout,   // whole object, a base below the insertion point, or a game-layout base: the game's own offsets
		pluginBase,   // the register is a base subobject only the plugin's layout has: the plugin passed it in
		nested,       // inside the plugin-passed subobject this thread saw last
		ambiguous,    // interior pointer at or past the insertion point that is no known base: game layout assumed
		pluginInterior,  // interiorIsPlugin: a pointer to a member that the plugin computed; moved with the plugin's layout
	};
	struct GameAccess
	{
		Rule          rule{ Rule::gameLayout };
		bool          exists{ true };
		std::uint64_t real{ 0 };
		std::uint64_t pluginBase{ 0 };  // for pluginBase/nested: the subobject offset in the plugin's layout
	};
	// Game code dereferences a shadow pointer: `regOff` = the register's offset from the shadow start, `o` = the
	// accessed offset. `hint` = plugin-layout base offset the same thread passed in last (-1 none).
	// `gameHoldsObject` (interiorIsPlugin only): game code on this thread used the whole object since the plugin last ran,
	// so an interior pointer may be the game's own: the game's layout is used, unless the register is where an array element
	// starts in the plugin's layout and in no array of the game's. `write`: the access writes.
	[[nodiscard]] GameAccess resolve_game(const Layout& k, bool plugin17, bool game17, std::int64_t regOff, std::uint64_t o, std::int64_t hint,
		bool gameHoldsObject = false, bool write = false);
	[[nodiscard]] const char* rule_name(Rule r) noexcept;
}
