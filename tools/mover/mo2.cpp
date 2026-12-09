#include "mo2.h"

#include <cwctype>

namespace mover::mo2
{
	namespace
	{
		std::wstring trim(const std::wstring& s)
		{
			std::size_t a = 0, b = s.size();
			while (a < b && std::iswspace(s[a])) {
				++a;
			}
			while (b > a && std::iswspace(s[b - 1])) {
				--b;
			}
			return s.substr(a, b - a);
		}
		std::wstring lower(std::wstring s)
		{
			for (auto& c : s) {
				c = static_cast<wchar_t>(std::towlower(c));
			}
			return s;
		}
		int hexval(wchar_t c)
		{
			if (c >= L'0' && c <= L'9') {
				return c - L'0';
			}
			if (c >= L'a' && c <= L'f') {
				return c - L'a' + 10;
			}
			if (c >= L'A' && c <= L'F') {
				return c - L'A' + 10;
			}
			return -1;
		}
		std::wstring replace_ci(std::wstring s, const std::wstring& what, const std::wstring& with)
		{
			for (std::size_t p = 0; (p = lower(s).find(lower(what), p)) != std::wstring::npos; p += with.size()) {
				s.replace(p, what.size(), with);
			}
			return s;
		}
	}

	std::wstring unescape(const std::wstring& raw)
	{
		std::wstring in = trim(raw), out;
		bool         quoted = false;
		for (std::size_t i = 0; i < in.size(); ++i) {
			const wchar_t c = in[i];
			if (c == L'"') {
				quoted = !quoted;
				continue;
			}
			if (c == L'\\' && i + 1 < in.size()) {
				const wchar_t n = in[++i];
				switch (n) {
				case L'\\': out += L'\\'; break;
				case L'"': out += L'"'; break;
				case L'\'': out += L'\''; break;
				case L'n': out += L'\n'; break;
				case L't': out += L'\t'; break;
				case L'r': out += L'\r'; break;
				case L'x':
					{
						unsigned v = 0;
						int      k = 0;
						while (k < 4 && i + 1 < in.size() && hexval(in[i + 1]) >= 0) {
							v = v * 16 + static_cast<unsigned>(hexval(in[++i]));
							++k;
						}
						out += static_cast<wchar_t>(v);
						break;
					}
				default:  // Qt keeps an unknown escape's character
					out += n;
					break;
				}
				continue;
			}
			out += c;
		}
		(void)quoted;
		if (out.size() >= 12 && out.compare(0, 11, L"@ByteArray(") == 0 && out.back() == L')') {
			out = out.substr(11, out.size() - 12);
		}
		return out;
	}

	std::wstring ini_value(const std::wstring& text, const std::wstring& section, const std::wstring& key, bool* found)
	{
		if (found) {
			*found = false;
		}
		std::wstring cur;
		std::size_t  pos = 0;
		while (pos < text.size()) {
			const auto e = text.find(L'\n', pos);
			const auto line = trim(text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos));
			pos = e == std::wstring::npos ? text.size() : e + 1;
			if (line.empty() || line[0] == L';' || line[0] == L'#') {
				continue;
			}
			if (line.front() == L'[' && line.back() == L']') {
				cur = line.substr(1, line.size() - 2);
				continue;
			}
			const auto eq = line.find(L'=');
			if (eq == std::wstring::npos || lower(cur) != lower(section)) {
				continue;
			}
			if (lower(trim(line.substr(0, eq))) == lower(key)) {
				if (found) {
					*found = true;
				}
				return unescape(line.substr(eq + 1));
			}
		}
		return {};
	}

	std::wstring normalize_path(std::wstring p)
	{
		for (auto& c : p) {
			if (c == L'/') {
				c = L'\\';
			}
		}
		// collapse doubled separators, except a leading \\ (UNC)
		std::wstring o;
		for (std::size_t i = 0; i < p.size(); ++i) {
			if (p[i] == L'\\' && !o.empty() && o.back() == L'\\' && i > 1) {
				continue;
			}
			o += p[i];
		}
		while (o.size() > 3 && o.back() == L'\\') {
			o.pop_back();
		}
		return o;
	}

	Config parse_config(const std::wstring& iniText, const std::wstring& iniDir)
	{
		Config c;
		c.iniDir = normalize_path(iniDir);
		std::wstring base = normalize_path(ini_value(iniText, L"Settings", L"base_directory"));
		c.base = base.empty() ? c.iniDir : base;
		auto path = [&](const wchar_t* key, const wchar_t* def) {
			std::wstring v = ini_value(iniText, L"Settings", key);
			v = v.empty() ? std::wstring(L"%BASE_DIR%\\") + def : v;
			return normalize_path(replace_ci(v, L"%BASE_DIR%", c.base));
		};
		c.mods = path(L"mod_directory", L"mods");
		c.overwrite = path(L"overwrite_directory", L"overwrite");
		c.profiles = path(L"profiles_directory", L"profiles");
		c.profile = trim(ini_value(iniText, L"General", L"selected_profile"));
		c.gamePath = normalize_path(ini_value(iniText, L"General", L"gamePath"));
		c.gameName = trim(ini_value(iniText, L"General", L"gameName"));
		return c;
	}

	std::vector<Entry> parse_modlist(const std::wstring& text)
	{
		std::vector<Entry> out;
		std::size_t        pos = 0;
		while (pos < text.size()) {
			const auto e = text.find(L'\n', pos);
			std::wstring line = text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos);
			pos = e == std::wstring::npos ? text.size() : e + 1;
			while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) {
				line.pop_back();
			}
			if (!line.empty() && line[0] == 0xFEFF) {
				line.erase(0, 1);
			}
			if (line.empty() || line[0] == L'#') {
				continue;
			}
			Entry en;
			if (line[0] == L'-') {
				en.name = line.substr(1);
			} else if (line[0] == L'+') {
				en.name = line.substr(1);
				en.enabled = true;
			} else if (line[0] == L'*') {
				en.name = line.substr(1);
				en.enabled = true;
				en.foreign = true;
			} else {
				en.name = line;
				en.enabled = true;
			}
			if (!en.name.empty()) {
				out.push_back(std::move(en));
			}
		}
		return out;
	}
}
