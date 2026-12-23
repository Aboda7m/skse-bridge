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
}
