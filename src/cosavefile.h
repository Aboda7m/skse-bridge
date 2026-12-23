// Reader for SKSE co-save files (<save>.skse). Pure logic (no Windows headers): tests/ builds it natively.
//
// Why: a plugin's co-save data is keyed by its unique ID. A plugin that saved natively (loaded by SKSE itself) has a
// block under its own ID; once it is hosted, the bridge's multiplexer reads only the bridge's block ('SKBR'), and SKSE
// drops the plugin's own block at the next save ("plugin with signature ... not loaded", SKSE 2.3.1
// skse64/Serialization.cpp HandleLoadGame). skseproxy.cpp reads the file itself to hand such a block to the hosted
// plugin once, so moving a plugin into Legacy\ keeps its data.
//
// Format (SKSE 2.3.1 skse64/Serialization.cpp:17-55) [Verified]:
//   Header       { u32 signature 'SKSE' (bytes S K S E), u32 formatVersion (1), u32 skseVersion, u32 runtimeVersion, u32 numPlugins }
//   PluginHeader { u32 signature (the plugin's unique ID), u32 numChunks, u32 length (bytes that follow, chunk headers included) }
//   ChunkHeader  { u32 type, u32 version, u32 length } then `length` bytes of data
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bridge::cosave
{
	struct Chunk
	{
		std::uint32_t             type{ 0 };
		std::uint32_t             version{ 0 };
		std::vector<std::uint8_t> data;
	};

	struct Block
	{
		std::uint32_t      uid{ 0 };
		std::vector<Chunk> chunks;
	};

	struct File
	{
		std::uint32_t      formatVersion{ 0 };
		std::uint32_t      skseVersion{ 0 };
		std::uint32_t      runtimeVersion{ 0 };
		std::vector<Block> blocks;
	};

	// Parses a whole co-save file. False (and `err` set) when the header is not an SKSE co-save of format 1. A block
	// whose chunks do not fit its length, or a file cut short, stops the parse there: `out` keeps the blocks read
	// completely before it, the incomplete block is dropped, and `err` says where it stopped (the call still returns true).
	bool parse(const std::uint8_t* data, std::size_t size, File& out, std::string& err);

	// The block with that unique ID, or nullptr. SKSE writes one block per plugin; the first one is taken.
	const Block* find(const File& f, std::uint32_t uid);
}
