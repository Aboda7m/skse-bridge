// SKSE co-save file reader (src/cosavefile.cpp): files laid out the way SKSE 2.3.1 HandleSaveGame writes them.
#include "../src/cosavefile.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace bridge;

namespace
{
	int failures = 0, checks = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		failures += !ok;
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
	}

	using Bytes = std::vector<std::uint8_t>;
	void u32(Bytes& b, std::uint32_t v)
	{
		const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
		b.insert(b.end(), p, p + 4);
	}
	constexpr std::uint32_t fourcc(const char (&s)[5])
	{
		return (std::uint32_t(std::uint8_t(s[0])) << 24) | (std::uint32_t(std::uint8_t(s[1])) << 16) | (std::uint32_t(std::uint8_t(s[2])) << 8) |
		       std::uint32_t(std::uint8_t(s[3]));
	}

	struct C
	{
		std::uint32_t type, ver;
		std::string   data;
	};

	// Header, then one block per plugin: PluginHeader { uid, numChunks, length of everything after it } + chunks.
	Bytes file(const std::vector<std::pair<std::uint32_t, std::vector<C>>>& plugins, std::uint32_t format = 1)
	{
		Bytes b;
		b.insert(b.end(), { 'S', 'K', 'S', 'E' });
		u32(b, format);
		u32(b, 0x02030010);
		u32(b, 0x01070680);
		u32(b, static_cast<std::uint32_t>(plugins.size()));
		for (const auto& [uid, chunks] : plugins) {
			Bytes body;
			for (const auto& c : chunks) {
				u32(body, c.type);
				u32(body, c.ver);
				u32(body, static_cast<std::uint32_t>(c.data.size()));
				body.insert(body.end(), c.data.begin(), c.data.end());
			}
			u32(b, uid);
			u32(b, static_cast<std::uint32_t>(chunks.size()));
			u32(b, static_cast<std::uint32_t>(body.size()));
			b.insert(b.end(), body.begin(), body.end());
		}
		return b;
	}
}

int main()
{
	const std::uint32_t wsw = fourcc("WSWT"), skbr = fourcc("SKBR");
	const Bytes         f = file({ { 0, { { fourcc("PLGN"), 1, "plugins" } } },
		{ wsw, { { fourcc("DATA"), 3, "hello" }, { fourcc("EMPT"), 1, "" }, { fourcc("MORE"), 2, std::string("\0\1\2", 3) } } },
		{ skbr, { { wsw, 3, "xxxxinner" } } } });
	cosave::File  out;
	std::string   err;
	expect(cosave::parse(f.data(), f.size(), out, err) && err.empty(), "well-formed file parses without error");
	expect(out.formatVersion == 1 && out.runtimeVersion == 0x01070680 && out.blocks.size() == 3, "header fields and 3 blocks");
	const auto* b = cosave::find(out, wsw);
	expect(b && b->chunks.size() == 3, "plugin block found by its unique ID, 3 chunks");
	expect(b && b->chunks[0].type == fourcc("DATA") && b->chunks[0].version == 3 && std::string(b->chunks[0].data.begin(), b->chunks[0].data.end()) == "hello",
		"chunk type, version and data kept");
	expect(b && b->chunks[1].data.empty() && b->chunks[2].data.size() == 3 && b->chunks[2].data[1] == 1, "empty chunk and binary data kept");
	expect(cosave::find(out, skbr) && cosave::find(out, skbr)->chunks[0].type == wsw, "the bridge's own block is a separate block");
	expect(!cosave::find(out, fourcc("NONE")), "unknown unique ID: not found");

	// Damaged files
	Bytes cut(f.begin(), f.end() - 3);
	const bool cutOk = cosave::parse(cut.data(), cut.size(), out, err) && out.blocks.size() == 2 && !err.empty();
	expect(cutOk, "file cut inside the last block: the 2 complete blocks, error reported (" + err + ")");
	Bytes bad = f;
	bad[0] = 'X';
	expect(!cosave::parse(bad.data(), bad.size(), out, err) && out.blocks.empty(), "wrong signature: rejected");
	const Bytes v2 = file({ { wsw, { { 1, 1, "a" } } } }, 2);
	expect(!cosave::parse(v2.data(), v2.size(), out, err), "unknown format version: rejected");
	expect(!cosave::parse(f.data(), 10, out, err), "shorter than the header: rejected");
	expect(!cosave::parse(nullptr, 0, out, err), "no data: rejected");

	// A chunk claiming more bytes than its block holds
	Bytes lie = file({ { wsw, { { 1, 1, "abcd" } } }, { skbr, { { 2, 1, "z" } } } });
	// block 0: header at 20, chunk header at 32; chunk length field at 40
	const std::uint32_t big = 1000;
	std::memcpy(lie.data() + 40, &big, 4);
	expect(cosave::parse(lie.data(), lie.size(), out, err) && out.blocks.empty() && !err.empty(), "chunk longer than its block: block dropped, parse stops");
	// numChunks too small for the block length
	Bytes few = file({ { wsw, { { 1, 1, "a" }, { 2, 1, "b" } } } });
	const std::uint32_t one = 1;
	std::memcpy(few.data() + 24, &one, 4);
	expect(cosave::parse(few.data(), few.size(), out, err) && out.blocks.empty() && !err.empty(), "chunk count and block length disagree: block dropped");

	// Save names and the hand-back copy
	expect(cosave::save_name("Save1.ess") == "Save1" && cosave::save_name("Save1.ESS") == "Save1" && cosave::save_name("Save1") == "Save1" &&
			   cosave::save_name("a.essx") == "a.essx" && cosave::save_name("") == "",
		"save name: a trailing .ess is taken off, as SKSE does");
	const Bytes mux = file({ { skbr, { { wsw, 3, "TYPEhello" }, { 9, 1, "TYP2x" }, { wsw, 4, "TYP3" }, { 9, 1, "abc" } } } });
	cosave::parse(mux.data(), mux.size(), out, err);
	const auto blocks = cosave::unwrap(out.blocks.at(0));
	expect(blocks.size() == 2 && blocks[0].uid == wsw && blocks[0].chunks.size() == 2 && blocks[1].uid == 9 && blocks[1].chunks.size() == 1,
		"unwrap: one block per hosted plugin; a chunk too short for a record type is skipped");
	const Bytes both = cosave::with_blocks(mux, blocks);
	cosave::File again;
	expect(cosave::parse(both.data(), both.size(), again, err) && err.empty() && again.blocks.size() == 3 && again.blocks[2].uid == skbr &&
			   again.blocks[0].uid == wsw && again.blocks[0].chunks[0].version == 3 && again.blocks[0].chunks[0].data.size() == 5 &&
			   again.blocks[2].chunks.size() == 4,
		"with_blocks: new blocks first, the original ones unchanged behind them, plugin count correct");
	const auto at = cosave::added_ranges(blocks);
	std::uint32_t t0 = 0, u1 = 0;
	std::memcpy(&t0, both.data() + at.at(0).begin, 4);
	std::memcpy(&u1, both.data() + at.at(0).end, 4);
	expect(at.size() == 2 && t0 == blocks[0].chunks[0].type && u1 == 9 && both.size() - at[1].end == mux.size() - 20,
		"added_ranges: from a block's first chunk to the next plugin header");

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
