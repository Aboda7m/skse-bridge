#include "evidence.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace bridge::evidence
{
	namespace
	{
		std::string lower(std::string_view s)
		{
			std::string r(s);
			for (auto& c : r) {
				c = static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
			}
			return r;
		}

		std::string esc(std::string_view s)
		{
			std::string r;
			for (const char c : s) {
				switch (c) {
				case '\\': r += "\\\\"; break;
				case '\n': r += "\\n"; break;
				case '\r': r += "\\r"; break;
				case '|': r += "\\p"; break;
				default: r += c;
				}
			}
			return r;
		}

		std::string unesc(std::string_view s)
		{
			std::string r;
			for (std::size_t i = 0; i < s.size(); ++i) {
				if (s[i] != '\\' || i + 1 == s.size()) {
					r += s[i];
					continue;
				}
				const char c = s[++i];
				r += c == 'n' ? '\n' : c == 'r' ? '\r' : c == 'p' ? '|' : c;
			}
			return r;
		}

		bool num(std::string_view s, int base, std::uint64_t& out)
		{
			if (s.empty() || s.size() > 20) {
				return false;
			}
			const std::string t(s);
			char*             end = nullptr;
			out = std::strtoull(t.c_str(), &end, base);
			return end && *end == 0;
		}

		bool same(const Record& r, std::string_view fileLower, std::uint32_t stamp, std::uint64_t size, std::uint32_t game)
		{
			return r.stamp == stamp && r.size == size && r.game == game && lower(r.file) == fileLower;
		}
	}

	std::string line(const Record& r)
	{
		char head[96];
		std::snprintf(head, sizeof(head), "v1|%s|%08X|", r.kind == Kind::ran ? "ran" : r.libraryMissing ? "message-nolib" : "message", r.game);
		char tail[96];
		std::snprintf(tail, sizeof(tail), "|%08X|%llu|%llu", r.stamp, static_cast<unsigned long long>(r.size), static_cast<unsigned long long>(r.when));
		std::string out = head + esc(r.file) + tail;
		if (r.kind == Kind::message) {
			out += "|" + esc(r.text);
		}
		return out;
	}

	std::vector<Record> parse(std::string_view text)
	{
		std::vector<Record> out;
		std::size_t         pos = 0;
		while (pos < text.size()) {
			std::size_t end = text.find('\n', pos);
			if (end == std::string_view::npos) {
				end = text.size();
			}
			std::string_view ln = text.substr(pos, end - pos);
			pos = end + 1;
			if (!ln.empty() && ln.back() == '\r') {
				ln.remove_suffix(1);
			}
			std::vector<std::string_view> f;
			for (std::size_t a = 0;;) {
				const std::size_t b = ln.find('|', a);
				f.push_back(ln.substr(a, b == std::string_view::npos ? std::string_view::npos : b - a));
				if (b == std::string_view::npos) {
					break;
				}
				a = b + 1;
			}
			if (f.size() < 7 || f[0] != "v1") {
				continue;
			}
			Record        r;
			std::uint64_t game = 0, stamp = 0;
			r.kind = f[1] == "ran" ? Kind::ran : (f[1] == "message" || f[1] == "message-nolib") ? Kind::message : Kind::none;
			r.libraryMissing = f[1] == "message-nolib";
			if (r.kind == Kind::none || !num(f[2], 16, game) || !num(f[4], 16, stamp) || !num(f[5], 10, r.size) || !num(f[6], 10, r.when) ||
				f[3].empty() || (r.kind == Kind::message && f.size() < 8)) {
				continue;
			}
			r.game = static_cast<std::uint32_t>(game);
			r.stamp = static_cast<std::uint32_t>(stamp);
			r.file = unesc(f[3]);
			if (r.kind == Kind::message) {
				r.text = unesc(f[7]);
			}
			out.push_back(std::move(r));
		}
		return out;
	}

	Record lookup(const std::vector<Record>& all, std::string_view file, std::uint32_t stamp, std::uint64_t size, std::uint32_t game)
	{
		const std::string key = lower(file);
		Record            best;
		for (const auto& r : all) {
			// later lines win ties: the file is appended to in time order
			if (same(r, key, stamp, size, game) && (best.kind == Kind::none || r.when >= best.when)) {
				best = r;
			}
		}
		return best;
	}

	bool address_library_error(std::string_view text)
	{
		const std::string t = lower(text);
		// CommonLibSSE / NG / commonlib-shared report_and_fail texts and the source file they name (REL/ID.h, REL/IDDB.h,
		// REL/Module.h, REL/Relocation.h, REL/Version.h); the Address Library file names; SKSE-style runtime complaints.
		static constexpr const char* kMarks[] = { "address library", "versionlib-", "version-1-", "failed to find the id", "failed to find offset for",
			"failed to find the offset", "rel/id.h", "rel/iddb", "rel/module.h", "rel/relocation.h", "rel\\id.h", "rel\\iddb", "rel\\module.h",
			"rel\\relocation.h", "unsupported runtime", "unknown runtime", "failed to obtain file version", "failed to locate an offset" };
		for (const char* m : kMarks) {
			if (t.find(m) != std::string::npos) {
				return true;
			}
		}
		return false;
	}

	placement::Observed observed(const Record& r)
	{
		placement::Observed o;
		o.kind = r.kind == Kind::ran ? placement::Observed::Kind::ran : r.kind == Kind::message ? placement::Observed::Kind::message : placement::Observed::Kind::none;
		o.text = r.text;
		o.date = date(r.when);
		o.addressLibraryError = r.kind == Kind::message && !r.libraryMissing && address_library_error(r.text);
		return o;
	}

	std::vector<Record> compact(const std::vector<Record>& all, std::size_t keep)
	{
		std::vector<Record> out;
		for (auto it = all.rbegin(); it != all.rend(); ++it) {  // newest lines first
			const std::string key = lower(it->file);
			const bool        dup = std::any_of(out.begin(), out.end(), [&](const Record& r) { return same(r, key, it->stamp, it->size, it->game); });
			if (!dup) {
				out.push_back(*it);
				if (out.size() >= keep) {
					break;
				}
			}
		}
		std::reverse(out.begin(), out.end());
		return out;
	}

	std::string date(std::uint64_t when)
	{
		if (!when) {
			return {};
		}
		const std::time_t t = static_cast<std::time_t>(when);
		std::tm           tm{};
#if defined(_WIN32)
		gmtime_s(&tm, &t);
#else
		gmtime_r(&t, &tm);
#endif
		char b[48];
		std::snprintf(b, sizeof(b), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
		return b;
	}
}
