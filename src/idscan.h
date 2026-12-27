// How a hosted plugin's code refers to Address Library IDs. Pure logic (no Windows headers): tests/ builds it natively.
//
// Two ways a CommonLib plugin carries an ID:
//  - as an immediate in an instruction: REL::ID(x) / RELOCATION_ID(se, ae) inlined -> mov ecx, x / mov [rsp+..], x
//  - as a table in read-only data: REL::VariantID{ se, ae, vr } (and RELOCATION_ID in some CommonLib builds) is a
//    constant of three 8-byte IDs, loaded with movups/movsd by a small getter (BruiserHandToHandSKSEPlugin 1.1.0:
//    SkyrimVM and PlayerCharacter singletons). A scan of instruction immediates alone misses these.
// Immediates are taken only from decoded instructions (from the plugin's .pdata function starts), so the 4 bytes of
// a displacement such as [rsp+0x204] are no longer read as ID 132132 (they were, in BruiserHandToHand's report).
#pragma once

#include <cstdint>
#include <vector>

namespace bridge::idscan
{
	struct Section
	{
		std::uint32_t rva{ 0 };
		std::uint32_t size{ 0 };
		bool          exec{ false };
	};

	// The plugin laid out by RVA (as mapped, not as on disk), its sections and .pdata function ranges.
	struct Image
	{
		std::vector<std::uint8_t>                            mem;
		std::vector<Section>                                 sections;
		std::vector<std::pair<std::uint32_t, std::uint32_t>> funcs;  // [begin, end) RVAs, sorted
		// [begin, end) RVAs of the import name and address tables. In the file these are arrays of 8-byte RVAs, small
		// numbers side by side that code addresses (call [import]): the shape of a VariantID table, but never one.
		std::vector<std::pair<std::uint32_t, std::uint32_t>> imports;
	};

	// Parses a PE32+ file into an Image. False if it is not one.
	bool parse(const std::vector<std::uint8_t>& file, Image& out);

	// Candidates (sorted) that the code uses as an imm32 operand: mov r32, imm32 / mov r/m32|64, imm32 at decoded
	// instruction boundaries inside .pdata functions; outside them (leaf functions) the old byte patterns
	// (B8+r imm32, C7 44 24 d8 imm32).
	std::vector<std::uint64_t> code_ids(const Image& img, const std::vector<std::uint64_t>& candidates);

	// Candidates (sorted) found as the middle entry of an 8-byte-aligned triple { a, id, c } in non-executable data
	// with a and c plausible IDs too (1..2^22) and the triple's start addressed rip-relative by code: a
	// VariantID{ se, ae, vr } that the plugin loads. Import tables are left out (Image::imports).
	std::vector<std::uint64_t> table_ids(const Image& img, const std::vector<std::uint64_t>& candidates);

	// RVAs of { se, ae } at 8-byte alignment in non-executable data (start of the pair).
	std::vector<std::uint32_t> pair_rvas(const Image& img, std::uint64_t se, std::uint64_t ae);

	// A singleton reached through such a table: the getter is the function that loads the table rip-relative; at
	// every call of it, a following mov r64,[r64+disp] with disp == off16 or off17 is a layout vote.
	struct TableUse
	{
		unsigned                   tables{ 0 };
		unsigned                   getters{ 0 };
		unsigned                   votes16{ 0 };
		unsigned                   votes17{ 0 };
		std::vector<std::uint32_t> sites;  // RVAs of the voting reads
	};
	TableUse singleton_tables(const Image& img, std::uint64_t se, std::uint64_t ae, std::uint32_t off16, std::uint32_t off17);
}
