#include "sitemap.h"

#include <algorithm>
#include <cstring>

// Table format (tools/idmatch/sites.py). A stream of LEB128 unsigned integers:
//   per function: ID - previous ID, old size, new size, number of sites, then per site:
//     old offset - previous old offset, zigzag((new - old) - previous (new - old))
namespace bridge::sitemap
{
	namespace
	{
		const std::uint8_t kData[] = {
#include "sitemap_data.inc"
		};
		const std::uint16_t kOld[4] = { SKB_SITEMAP_OLD };
		const std::uint16_t kNew[4] = { SKB_SITEMAP_NEW };

		std::uint64_t varint(const std::uint8_t*& p, const std::uint8_t* end) noexcept
		{
			std::uint64_t v = 0;
			for (unsigned shift = 0; p < end && shift < 64; shift += 7) {
				const std::uint8_t b = *p++;
				v |= static_cast<std::uint64_t>(b & 0x7F) << shift;
				if (!(b & 0x80)) {
					break;
				}
			}
			return v;
		}

		std::int64_t unzigzag(std::uint64_t v) noexcept
		{
			return static_cast<std::int64_t>(v >> 1) ^ -static_cast<std::int64_t>(v & 1);
		}

		struct Decoded
		{
			std::vector<Function> functions;
			std::uint32_t         maxOld{ 0 };
		};

		const Decoded& decoded()
		{
			static const Decoded d = [] {
				Decoded              r;
				const std::uint8_t*  p = kData;
				const std::uint8_t*  end = kData + sizeof(kData);
				std::uint64_t        id = 0;
				r.functions.reserve(SKB_SITEMAP_FUNCTIONS);
				while (p < end) {
					Function f;
					id += varint(p, end);
					f.id = static_cast<std::uint32_t>(id);
					f.oldSize = static_cast<std::uint32_t>(varint(p, end));
					f.newSize = static_cast<std::uint32_t>(varint(p, end));
					f.count = static_cast<std::uint32_t>(varint(p, end));
					f.sites = p;
					for (std::uint32_t k = 0; k < f.count; ++k) {
						(void)varint(p, end);
						(void)varint(p, end);
					}
					r.maxOld = std::max(r.maxOld, f.oldSize);
					r.functions.push_back(f);
				}
				return r;
			}();
			return d;
		}
	}

	const std::uint16_t*         old_version() noexcept { return kOld; }
	const std::uint16_t*         new_version() noexcept { return kNew; }
	const std::vector<Function>& functions() { return decoded().functions; }
	std::uint32_t                max_old_size() { return decoded().maxOld; }
	std::size_t                  site_count() noexcept { return SKB_SITEMAP_SITES; }
	std::size_t                  moved_count() noexcept { return SKB_SITEMAP_MOVED; }

	Hit find(const Function& f, std::uint32_t oldOffset) noexcept
	{
		const std::uint8_t* p = f.sites;
		const std::uint8_t* end = kData + sizeof(kData);
		std::uint64_t       off = 0;
		std::int64_t        shift = 0;
		for (std::uint32_t k = 0; k < f.count; ++k) {
			off += varint(p, end);
			shift += unzigzag(varint(p, end));
			if (off == oldOffset) {
				const std::int64_t now = static_cast<std::int64_t>(off) + shift;
				if (now < 0 || static_cast<std::uint64_t>(now) + 5 > f.newSize) {
					return {};  // not a table this code can trust
				}
				return { shift ? State::moved : State::same, static_cast<std::uint32_t>(now) };
			}
			if (off > oldOffset) {
				break;
			}
		}
		return {};
	}

	Query query(const Index& index, std::uint64_t rva, std::uint64_t idStart)
	{
		Query               q;
		const std::uint64_t reach = max_old_size();
		auto                it = std::upper_bound(index.begin(), index.end(), rva, [](std::uint64_t v, const Placed& e) { return v < e.start; });
		unsigned            listed = 0;
		while (it != index.begin()) {
			--it;
			const std::uint64_t off = rva - it->start;
			if (off >= reach) {
				break;
			}
			if (off >= it->f->oldSize) {
				continue;
			}
			const Hit h = find(*it->f, static_cast<std::uint32_t>(off));
			if (h.state == State::unlisted) {
				continue;
			}
			if (++listed > 1) {
				q.where = Where::ambiguous;
				q.inside = false;
				return q;
			}
			q.where = h.state == State::same ? Where::same : Where::moved;
			q.f = it->f;
			q.start = it->start;
			q.oldOffset = static_cast<std::uint32_t>(off);
			q.newOffset = h.newOffset;
			q.inside = off < it->f->newSize && idStart == it->start;
		}
		return q;
	}

	std::uint64_t rel32_target(std::uint64_t at, const std::uint8_t* insn) noexcept
	{
		std::int32_t d;
		std::memcpy(&d, insn + 1, 4);
		return at + 5 + static_cast<std::int64_t>(d);
	}

	bool rel32_encode(std::uint8_t opcode, std::uint64_t at, std::uint64_t target, std::uint8_t out[5]) noexcept
	{
		const std::int64_t d = static_cast<std::int64_t>(target - (at + 5));
		if (d < INT32_MIN || d > INT32_MAX) {
			return false;
		}
		const std::int32_t d32 = static_cast<std::int32_t>(d);
		out[0] = opcode;
		std::memcpy(out + 1, &d32, 4);
		return true;
	}

	Written classify(const std::uint8_t* before, const std::uint8_t* after) noexcept
	{
		static const std::uint8_t nop5[5] = { 0x0F, 0x1F, 0x44, 0x00, 0x00 };
		static const std::uint8_t nop1[5] = { 0x90, 0x90, 0x90, 0x90, 0x90 };
		if (!std::memcmp(before, after, 5)) {
			return Written::nothing;
		}
		if (after[0] == 0xE8 || after[0] == 0xE9) {
			return Written::hook;
		}
		if (!std::memcmp(after, nop5, 5) || !std::memcmp(after, nop1, 5)) {
			return Written::nops;
		}
		return Written::other;
	}
}
