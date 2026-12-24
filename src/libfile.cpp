#include "libfile.h"

#include <cstring>

namespace bridge::libfile
{
	namespace
	{
		void put(std::vector<std::uint8_t>& out, std::uint64_t v, unsigned bytes)
		{
			for (unsigned i = 0; i < bytes; ++i) {
				out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
			}
		}

		struct Reader
		{
			const std::uint8_t* p;
			const std::uint8_t* end;
			bool                ok{ true };

			std::uint64_t get(unsigned bytes)
			{
				std::uint64_t v = 0;
				if (static_cast<std::size_t>(end - p) < bytes) {
					ok = false;
					p = end;
					return 0;
				}
				for (unsigned i = 0; i < bytes; ++i) {
					v |= static_cast<std::uint64_t>(*p++) << (8 * i);
				}
				return v;
			}
		};

		// Bytes that follow the type byte, per encoding 0..7 (the same for IDs and offsets).
		constexpr unsigned kSize[8] = { 8, 0, 1, 1, 2, 2, 2, 4 };

		template <class Ch>
		bool names(const Ch* path, const std::string& fileName) noexcept
		{
			if (!path || fileName.empty()) {
				return false;
			}
			const Ch* base = path;
			for (const Ch* c = path; *c; ++c) {
				if (*c == Ch('\\') || *c == Ch('/') || *c == Ch(':')) {
					base = c + 1;
				}
			}
			std::size_t i = 0;
			for (; base[i] && i < fileName.size(); ++i) {
				auto a = static_cast<unsigned long>(base[i]);
				auto b = static_cast<unsigned long>(static_cast<unsigned char>(fileName[i]));
				a = a >= 'A' && a <= 'Z' ? a + 32 : a;
				b = b >= 'A' && b <= 'Z' ? b + 32 : b;
				if (a != b) {
					return false;
				}
			}
			return i == fileName.size() && !base[i];
		}
	}

	std::vector<std::uint8_t> encode(const std::vector<Row>& rows, const std::uint16_t version[4], const char* moduleName)
	{
		std::vector<std::uint8_t> out;
		const std::size_t         nameLen = std::strlen(moduleName);
		out.reserve(40 + nameLen + rows.size() * 7);
		put(out, 2, 4);
		for (int i = 0; i < 4; ++i) {
			put(out, version[i], 4);
		}
		put(out, nameLen, 4);
		out.insert(out.end(), moduleName, moduleName + nameLen);
		put(out, 8, 4);  // pointer size
		put(out, rows.size(), 4);
		std::uint64_t prevId = 0;
		for (const Row& r : rows) {
			const std::uint64_t d = r.id - prevId;  // rows are sorted: never negative
			const unsigned      lo = r.id < prevId ? 0u : d == 1 ? 1u : d < 0x100 ? 2u : d < 0x10000 ? 4u : r.id <= 0xFFFFFFFFull ? 7u : 0u;
			const unsigned      hi = r.offset <= 0xFFFFFFFFull ? 7u : 0u;  // absolute; no pointer-size scaling
			out.push_back(static_cast<std::uint8_t>(lo | (hi << 4)));
			put(out, lo == 2 || lo == 4 ? d : r.id, kSize[lo]);
			put(out, r.offset, kSize[hi]);
			prevId = r.id;
		}
		return out;
	}

	bool decode(const std::uint8_t* data, std::size_t size, std::vector<Row>& rows, std::uint16_t version[4], std::string& moduleName, std::string& error)
	{
		Reader r{ data, data + size };
		rows.clear();
		if (r.get(4) != 2 || !r.ok) {
			error = "not a format 2 file";
			return false;
		}
		for (int i = 0; i < 4; ++i) {
			version[i] = static_cast<std::uint16_t>(r.get(4));
		}
		const std::uint64_t nameLen = r.get(4);
		if (!r.ok || nameLen >= 0x10000 || static_cast<std::size_t>(r.end - r.p) < nameLen) {
			error = "bad module name";
			return false;
		}
		moduleName.assign(reinterpret_cast<const char*>(r.p), static_cast<std::size_t>(nameLen));
		r.p += nameLen;
		const std::uint64_t ptr = r.get(4);
		const std::uint64_t count = r.get(4);
		if (!r.ok || !ptr || count > size) {
			error = "bad header";
			return false;
		}
		rows.reserve(static_cast<std::size_t>(count));
		std::uint64_t prevId = 0, prevOff = 0;
		for (std::uint64_t k = 0; k < count; ++k) {
			const unsigned      type = static_cast<unsigned>(r.get(1));
			const unsigned      lo = type & 15, hi = type >> 4;
			if (lo > 7) {
				error = "bad ID encoding";
				return false;
			}
			std::uint64_t v = r.get(kSize[lo]);
			const std::uint64_t id = lo == 1 ? prevId + 1 : lo == 2 || lo == 4 ? prevId + v : lo == 3 || lo == 5 ? prevId - v : v;
			const std::uint64_t base = (hi & 8) ? prevOff / ptr : prevOff;
			const unsigned      h = hi & 7;
			v = r.get(kSize[h]);
			std::uint64_t off = h == 1 ? base + 1 : h == 2 || h == 4 ? base + v : h == 3 || h == 5 ? base - v : v;
			if (hi & 8) {
				off *= ptr;
			}
			if (!r.ok) {
				error = "file ends inside the table";
				return false;
			}
			rows.push_back({ id, off });
			prevId = id;
			prevOff = off;
		}
		return true;
	}

	std::string file_name(const std::uint16_t version[4])
	{
		return "versionlib-" + std::to_string(version[0]) + "-" + std::to_string(version[1]) + "-" + std::to_string(version[2]) + "-" +
			   std::to_string(version[3]) + ".bin";
	}

	bool names_file(const char* path, const std::string& fileName) noexcept { return names(path, fileName); }
	bool names_file(const wchar_t* path, const std::string& fileName) noexcept { return names(path, fileName); }
}
