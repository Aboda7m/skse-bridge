#include "cosavefile.h"

#include <cstring>

namespace bridge::cosave
{
	namespace
	{
		bool u32(const std::uint8_t* d, std::size_t size, std::size_t& pos, std::uint32_t& v)
		{
			if (size - pos < 4 || pos > size) {
				return false;
			}
			std::memcpy(&v, d + pos, 4);
			pos += 4;
			return true;
		}
	}

	bool parse(const std::uint8_t* data, std::size_t size, File& out, std::string& err)
	{
		out = {};
		err.clear();
		std::size_t   pos = 0;
		std::uint32_t sig = 0, numPlugins = 0;
		if (!data || !u32(data, size, pos, sig) || !u32(data, size, pos, out.formatVersion) || !u32(data, size, pos, out.skseVersion) ||
			!u32(data, size, pos, out.runtimeVersion) || !u32(data, size, pos, numPlugins)) {
			err = "file shorter than the co-save header";
			return false;
		}
		if (std::memcmp(data, "SKSE", 4) != 0) {
			err = "not an SKSE co-save (signature)";
			return false;
		}
		if (out.formatVersion != 1) {
			err = "unknown co-save format version " + std::to_string(out.formatVersion);
			return false;
		}
		for (std::uint32_t p = 0; p < numPlugins; ++p) {
			Block         b;
			std::uint32_t numChunks = 0, length = 0;
			if (!u32(data, size, pos, b.uid) || !u32(data, size, pos, numChunks) || !u32(data, size, pos, length)) {
				err = "file ends inside plugin header " + std::to_string(p);
				return true;
			}
			if (length > size - pos) {
				err = "plugin block " + std::to_string(p) + " runs past the end of the file";
				return true;
			}
			const std::size_t end = pos + length;
			bool              ok = true;
			for (std::uint32_t c = 0; c < numChunks && ok; ++c) {
				Chunk         ch;
				std::uint32_t len = 0;
				ok = u32(data, end, pos, ch.type) && u32(data, end, pos, ch.version) && u32(data, end, pos, len) && len <= end - pos;
				if (ok) {
					ch.data.assign(data + pos, data + pos + len);
					pos += len;
					b.chunks.push_back(std::move(ch));
				}
			}
			if (!ok || pos != end) {
				err = "plugin block " + std::to_string(p) + " does not match its length";
				return true;
			}
			out.blocks.push_back(std::move(b));
		}
		return true;
	}

	const Block* find(const File& f, std::uint32_t uid)
	{
		for (const auto& b : f.blocks) {
			if (b.uid == uid) {
				return &b;
			}
		}
		return nullptr;
	}

	std::string save_name(std::string name)
	{
		const std::size_t n = name.size();
		if (n >= 4 && name[n - 4] == '.' && (name[n - 3] | 32) == 'e' && (name[n - 2] | 32) == 's' && (name[n - 1] | 32) == 's') {
			name.resize(n - 4);
		}
		return name;
	}

	std::vector<Block> unwrap(const Block& bridge)
	{
		std::vector<Block> out;
		for (const auto& c : bridge.chunks) {
			if (c.data.size() < 4) {
				continue;
			}
			Block* b = nullptr;
			for (auto& x : out) {
				b = x.uid == c.type ? &x : b;
			}
			if (!b) {
				b = &out.emplace_back();
				b->uid = c.type;
			}
			Chunk inner;
			std::memcpy(&inner.type, c.data.data(), 4);
			inner.version = c.version;
			inner.data.assign(c.data.begin() + 4, c.data.end());
			b->chunks.push_back(std::move(inner));
		}
		return out;
	}

	std::vector<std::uint8_t> with_blocks(const std::vector<std::uint8_t>& data, const std::vector<Block>& add)
	{
		constexpr std::size_t kHeader = 20, kCount = 16;
		if (data.size() < kHeader) {
			return data;
		}
		std::vector<std::uint8_t> out(data.begin(), data.begin() + kHeader);
		const auto                put = [&](std::uint32_t v) {
			const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
			out.insert(out.end(), p, p + 4);
		};
		std::uint32_t count = 0;
		std::memcpy(&count, data.data() + kCount, 4);
		count += static_cast<std::uint32_t>(add.size());
		std::memcpy(out.data() + kCount, &count, 4);
		for (const auto& b : add) {
			std::size_t length = 0;
			for (const auto& c : b.chunks) {
				length += 12 + c.data.size();
			}
			put(b.uid);
			put(static_cast<std::uint32_t>(b.chunks.size()));
			put(static_cast<std::uint32_t>(length));
			for (const auto& c : b.chunks) {
				put(c.type);
				put(c.version);
				put(static_cast<std::uint32_t>(c.data.size()));
				out.insert(out.end(), c.data.begin(), c.data.end());
			}
		}
		out.insert(out.end(), data.begin() + kHeader, data.end());
		return out;
	}

	std::vector<Range> added_ranges(const std::vector<Block>& add)
	{
		std::vector<Range> out;
		std::size_t        at = 20;
		for (const auto& b : add) {
			Range r{ b.uid, at + 12, at + 12 };
			for (const auto& c : b.chunks) {
				r.end += 12 + c.data.size();
			}
			at = r.end;
			out.push_back(r);
		}
		return out;
	}
}
