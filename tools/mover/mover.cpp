// SKSE-Bridge Mover: puts SKSE plugin DLLs in the folder that fits the game: Data\SKSE\Plugins (SKSE loads them) or
// Data\SKSE\Plugins\Legacy (SKSE-Bridge hosts them). The decision is the bridge's own (src/placement.cpp), for the game
// version that is found or picked here, in both directions: 1.6 plugins on 1.7, 1.7 plugins on 1.6, 1.6.1170 on 1.6.640.
// Works on Mod Organizer 2 mod folders, Vortex staging folders or the game's Data folder. Every change can be undone.
// Started by SKSE-Bridge with --from-bridge <list>, it waits for the game to close and ticks what the bridge found.
#include "../../src/common.h"

#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <map>
#include <set>

using namespace bridge;
namespace pl = bridge::placement;

namespace bridge
{
	// util.cpp's alloc_near_exe refers to these (verify.cpp in the bridge); the Mover never calls it.
	std::uintptr_t exe_base() { return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)); }
	std::uint32_t  exe_size() { return 0; }
}

namespace
{
	// ---------------------------------------------------------------- small helpers
	enum : int
	{
		IDC_MO2 = 100,
		IDC_VORTEX,
		IDC_RAW,
		IDC_DETECT,
		IDC_FIND,
		IDC_PATH,
		IDC_BROWSE,
		IDC_SCAN,
		IDC_GAME,
		IDC_HINT,
		IDC_LIST,
		IDC_SHOWALL,
		IDC_TICK,
		IDC_UNTICK,
		IDC_UNDO,
		IDC_APPLY,
		IDC_LOG,
		IDC_STATUS,
		IDC_LBL_MGR,
		IDC_LBL_DET,
		IDC_LBL_GAME,
		IDT_WAIT = 1,
	};

	std::wstring trim(std::wstring s)
	{
		while (!s.empty() && iswspace(s.back())) {
			s.pop_back();
		}
		std::size_t i = 0;
		while (i < s.size() && iswspace(s[i])) {
			++i;
		}
		return s.substr(i);
	}

	std::wstring lower(std::wstring s)
	{
		for (auto& c : s) {
			c = static_cast<wchar_t>(towlower(c));
		}
		return s;
	}

	bool starts_with_i(const std::wstring& s, const std::wstring& prefix)
	{
		return s.size() >= prefix.size() && lower(s.substr(0, prefix.size())) == lower(prefix);
	}

	std::wstring no_slash(std::wstring p)
	{
		while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
			p.pop_back();
		}
		return p;
	}

	std::wstring join(const std::wstring& a, const std::wstring& b) { return a.empty() ? b : no_slash(a) + L"\\" + b; }
	std::wstring parent_of(const std::wstring& p)
	{
		const auto q = no_slash(p);
		const auto s = q.find_last_of(L"\\/");
		return s == std::wstring::npos ? std::wstring() : q.substr(0, s);
	}
	std::wstring leaf_of(const std::wstring& p)
	{
		const auto q = no_slash(p);
		const auto s = q.find_last_of(L"\\/");
		return s == std::wstring::npos ? q : q.substr(s + 1);
	}

	bool is_dir(const std::wstring& p)
	{
		const DWORD a = GetFileAttributesW(p.c_str());
		return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
	}
	bool is_file(const std::wstring& p)
	{
		const DWORD a = GetFileAttributesW(p.c_str());
		return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
	}

	std::vector<std::wstring> list_dir(const std::wstring& dir, bool dirs, const wchar_t* pattern = L"*")
	{
		std::vector<std::wstring> out;
		WIN32_FIND_DATAW          fd{};
		const HANDLE              h = FindFirstFileW(join(dir, pattern).c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE) {
			return out;
		}
		do {
			const bool d = fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
			if (d != dirs || !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) {
				continue;
			}
			if (!dirs && (fd.nFileSizeHigh || fd.nFileSizeLow > 64u * 1024 * 1024)) {
				continue;
			}
			out.emplace_back(fd.cFileName);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
		std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) { return lower(a) < lower(b); });
		return out;
	}

	std::wstring read_ini(const std::wstring& file, const wchar_t* sec, const wchar_t* key)
	{
		// MO2 writes UTF-8 without BOM, which GetPrivateProfileString would read as ANSI: parse it here.
		std::vector<std::uint8_t> b;
		std::string               err;
		if (!read_file(file, b, err)) {
			return {};
		}
		const std::wstring text = widen(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
		std::wstring       cur;
		std::size_t        pos = 0;
		while (pos < text.size()) {
			auto       e = text.find(L'\n', pos);
			const auto line = trim(text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos));
			pos = e == std::wstring::npos ? text.size() : e + 1;
			if (line.size() > 2 && line.front() == L'[' && line.back() == L']') {
				cur = line.substr(1, line.size() - 2);
				continue;
			}
			const auto eq = line.find(L'=');
			if (eq != std::wstring::npos && lower(cur) == lower(sec) && lower(trim(line.substr(0, eq))) == lower(key)) {
				return trim(line.substr(eq + 1));
			}
		}
		return {};
	}

	// @ByteArray(...), quotes, doubled backslashes and forward slashes, as MO2 stores paths.
	std::wstring clean_ini_path(std::wstring v)
	{
		v = trim(v);
		if (starts_with_i(v, L"@ByteArray(") && !v.empty() && v.back() == L')') {
			v = v.substr(11, v.size() - 12);
		}
		if (v.size() >= 2 && v.front() == L'"' && v.back() == L'"') {
			v = v.substr(1, v.size() - 2);
		}
		std::wstring o;
		for (std::size_t i = 0; i < v.size(); ++i) {
			wchar_t c = v[i] == L'/' ? L'\\' : v[i];
			if (c == L'\\' && !o.empty() && o.back() == L'\\' && o.size() > 1) {
				continue;
			}
			o += c;
		}
		return trim(o);
	}

	std::wstring replace_all(std::wstring s, const std::wstring& what, const std::wstring& with)
	{
		for (std::size_t p = 0; (p = lower(s).find(lower(what), p)) != std::wstring::npos; p += with.size()) {
			s.replace(p, what.size(), with);
		}
		return s;
	}

	std::wstring reg_string(HKEY root, const wchar_t* key, const wchar_t* value)
	{
		wchar_t buf[2048]{};
		DWORD   size = sizeof(buf);
		if (RegGetValueW(root, key, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &size) != ERROR_SUCCESS) {
			return {};
		}
		return buf;
	}

	std::wstring known_folder(REFKNOWNFOLDERID id)
	{
		PWSTR        p = nullptr;
		std::wstring s;
		if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
			s = p;
		}
		CoTaskMemFree(p);
		return s;
	}

	std::wstring env(const wchar_t* name)
	{
		wchar_t buf[1024]{};
		const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
		return n && n < std::size(buf) ? buf : L"";
	}

	bool file_version(const std::wstring& path, std::uint32_t& packed)
	{
		DWORD      h = 0;
		const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &h);
		if (!size) {
			return false;
		}
		std::vector<std::uint8_t> b(size);
		VS_FIXEDFILEINFO*         fi = nullptr;
		UINT                      len = 0;
		if (!GetFileVersionInfoW(path.c_str(), 0, size, b.data()) || !VerQueryValueW(b.data(), L"\\", reinterpret_cast<void**>(&fi), &len) || !fi) {
			return false;
		}
		packed = pl::pack(HIWORD(fi->dwProductVersionMS), LOWORD(fi->dwProductVersionMS), HIWORD(fi->dwProductVersionLS), LOWORD(fi->dwProductVersionLS));
		return true;
	}

	std::vector<DWORD> pids_named(const wchar_t* exe)
	{
		std::vector<DWORD> out;
		const HANDLE       snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (snap == INVALID_HANDLE_VALUE) {
			return out;
		}
		PROCESSENTRY32W pe{};
		pe.dwSize = sizeof(pe);
		for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
			if (!_wcsicmp(pe.szExeFile, exe)) {
				out.push_back(pe.th32ProcessID);
			}
		}
		CloseHandle(snap);
		return out;
	}

	std::wstring process_path(DWORD pid)
	{
		std::wstring s;
		if (const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
			wchar_t buf[MAX_PATH * 2]{};
			DWORD   n = static_cast<DWORD>(std::size(buf));
			if (QueryFullProcessImageNameW(h, 0, buf, &n)) {
				s = buf;
			}
			CloseHandle(h);
		}
		return s;
	}

	std::wstring now_iso()
	{
		SYSTEMTIME st{};
		GetLocalTime(&st);
		wchar_t b[32];
		swprintf(b, std::size(b), L"%04u-%02u-%02uT%02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
		return b;
	}

	std::wstring build_date(std::uint32_t ts)
	{
		// Some linkers write a hash here: only dates that can be real are shown.
		if (ts < 1356998400u) {  // 2013-01-01
			return L"-";
		}
		FILETIME   now{};
		GetSystemTimeAsFileTime(&now);
		const auto nowUnix = ((static_cast<std::uint64_t>(now.dwHighDateTime) << 32 | now.dwLowDateTime) / 10000000ull) - 11644473600ull;
		if (ts > nowUnix + 2 * 86400) {
			return L"-";
		}
		const std::uint64_t ft = (static_cast<std::uint64_t>(ts) + 11644473600ull) * 10000000ull;
		FILETIME            f{ static_cast<DWORD>(ft), static_cast<DWORD>(ft >> 32) };
		SYSTEMTIME          st{};
		FileTimeToSystemTime(&f, &st);
		wchar_t b[16];
		swprintf(b, std::size(b), L"%04u-%02u-%02u", st.wYear, st.wMonth, st.wDay);
		return b;
	}

	// Full paths ending in `exe` inside any text (registry value names, ini files, command lines).
	std::vector<std::wstring> exe_paths_in(const std::wstring& text, const wchar_t* exe)
	{
		std::vector<std::wstring> out;
		const std::wstring        lt = lower(text), le = lower(exe);
		for (std::size_t p = lt.find(le); p != std::wstring::npos; p = lt.find(le, p + 1)) {
			std::size_t s = p;
			while (s > 0 && !wcschr(L"\"<>|*?\r\n", text[s - 1])) {
				--s;
			}
			// the path starts at the last drive letter before the exe name
			std::size_t drive = std::wstring::npos;
			for (std::size_t i = s; i + 2 < p; ++i) {
				if (iswalpha(text[i]) && text[i + 1] == L':' && (text[i + 2] == L'\\' || text[i + 2] == L'/')) {
					drive = i;
				}
			}
			if (drive == std::wstring::npos) {
				continue;
			}
			std::wstring path = text.substr(drive, p + le.size() - drive);
			std::replace(path.begin(), path.end(), L'/', L'\\');
			out.push_back(path);
		}
		return out;
	}

	// ---------------------------------------------------------------- data
	enum class Mode
	{
		mo2,
		vortex,
		raw
	};

	struct Source
	{
		std::wstring name;
		std::wstring pluginsDir;
	};

	struct Row
	{
		std::wstring file, mod, path, built;
		bool         inLegacy{ false };
		std::string  sha256;
		pl::Facts    facts;
		pl::Result   res;
		bool         canMove{ false };
		bool         conflict{ false };  // a file with this name is already where it would go
		bool         flagged{ false };   // listed by SKSE-Bridge at game start
	};

	struct Instance
	{
		std::wstring              path, name, game;
		std::vector<std::wstring> tags;
	};

	struct FromBridge
	{
		bool          on{ false };
		std::uint32_t game{ 0 }, legacyRuntime{ 0 };
		DWORD         pid{ 0 };
		std::wstring  bridgeDll, gameDir;
		struct Item
		{
			std::string  advice, sha256;
			std::wstring file;
		};
		std::vector<Item> items;
	};

	struct GameChoice
	{
		std::wstring  label;
		std::uint32_t version{ 0 };
	};

	struct App
	{
		HINSTANCE inst{};
		HWND      wnd{};
		HFONT     font{};
		int       dpi{ 96 };
		std::map<int, HWND> c;
		Mode      mode{ Mode::mo2 };
		std::vector<std::pair<std::wstring, std::wstring>> detected;  // label, path
		std::map<std::wstring, Instance>                     mo2;      // key: lower-case path
		std::vector<Row>        rows;
		std::vector<GameChoice> games;
		std::uint32_t           detectedGame{ 0 };
		std::wstring            detectedGameFrom;
		std::uint32_t           legacyRuntime{ pl::pack(1, 6, 1170) };
		bool                    force{ false };
		std::wstring            bridgeMod;  // where SKSE-Bridge.dll was seen in the last scan
		bool                    scanned{ false };
		bool                    underUsvfs{ false };
		FromBridge              fb;
		HANDLE                  waitProc{};
		std::wstring            undoFile;
		bool                    filling{ false };
	} g;

	int S(int v) { return MulDiv(v, g.dpi, 96); }
	HWND C(int id) { return g.c[id]; }

	void log(const std::wstring& line)
	{
		const HWND e = C(IDC_LOG);
		const int  n = GetWindowTextLengthW(e);
		SendMessageW(e, EM_SETSEL, n, n);
		const std::wstring l = line + L"\r\n";
		SendMessageW(e, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(l.c_str()));
	}
	void status(const std::wstring& s)
	{
		SetWindowTextW(C(IDC_STATUS), s.c_str());
		UpdateWindow(C(IDC_STATUS));
	}
	int ask(const std::wstring& text, const wchar_t* title, UINT flags = MB_YESNO | MB_ICONQUESTION)
	{
		return MessageBoxW(g.wnd, text.c_str(), title, flags);
	}
	std::wstring text_of(int id)
	{
		const HWND   h = C(id);
		std::wstring s(static_cast<std::size_t>(GetWindowTextLengthW(h)) + 1, L'\0');
		GetWindowTextW(h, s.data(), static_cast<int>(s.size()));
		s.resize(wcslen(s.c_str()));
		return s;
	}

	// ---------------------------------------------------------------- detection
	void add_instance(const std::wstring& rawPath, const std::wstring& tag, const std::wstring& name = {})
	{
		const std::wstring p = no_slash(trim(rawPath));
		if (p.empty() || !is_dir(p)) {
			return;
		}
		const std::wstring ini = join(p, L"ModOrganizer.ini");
		if (!is_file(ini)) {
			return;
		}
		const std::wstring game = clean_ini_path(read_ini(ini, L"General", L"gameName"));
		if (!game.empty() && lower(game).find(L"skyrim special") == std::wstring::npos) {
			return;
		}
		auto& e = g.mo2[lower(p)];
		if (e.path.empty()) {
			e.path = p;
			e.name = name.empty() ? leaf_of(p) : name;
			e.game = game;
		}
		if (std::find(e.tags.begin(), e.tags.end(), tag) == e.tags.end()) {
			e.tags.push_back(tag);
		}
	}

	void scan_links(const std::wstring& dir, int depth, std::vector<std::pair<std::wstring, std::wstring>>& hints)
	{
		if (dir.empty() || depth > 4) {
			return;
		}
		for (const auto& sub : list_dir(dir, true)) {
			scan_links(join(dir, sub), depth + 1, hints);
		}
		IShellLinkW* link = nullptr;
		if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
			return;
		}
		IPersistFile* pf = nullptr;
		if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&pf)))) {
			for (const auto& f : list_dir(dir, false, L"*.lnk")) {
				wchar_t target[MAX_PATH * 2]{};
				if (FAILED(pf->Load(join(dir, f).c_str(), STGM_READ)) ||
					FAILED(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH)) || !target[0]) {
					continue;
				}
				const std::wstring t = target;
				if (lower(t).ends_with(L"modorganizer.exe")) {
					hints.emplace_back(parent_of(t), L"shortcut");
				} else if (is_dir(t)) {
					std::wstring q = t;
					for (int i = 0; i < 5 && !q.empty(); ++i, q = parent_of(q)) {
						if (is_file(join(q, L"ModOrganizer.ini"))) {
							hints.emplace_back(q, L"recent folder");
							break;
						}
					}
				}
			}
			pf->Release();
		}
		link->Release();
	}

	void detect_mo2()
	{
		g.mo2.clear();
		// global instances (MO2's instance manager keeps them under LocalAppData)
		const std::wstring root = join(known_folder(FOLDERID_LocalAppData), L"ModOrganizer");
		for (const auto& d : list_dir(root, true)) {
			add_instance(join(root, d), L"global instance", d);
		}
		std::vector<std::pair<std::wstring, std::wstring>> hints;
		// 1. MO2 running now
		for (const auto pid : pids_named(L"ModOrganizer.exe")) {
			const auto p = process_path(pid);
			if (!p.empty()) {
				hints.emplace_back(parent_of(p), L"running now");
			}
		}
		// 2. run history Windows keeps per user
		for (const wchar_t* k : { L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache",
				 L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Compatibility Assistant\\Store",
				 L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FeatureUsage\\AppSwitched",
				 L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FeatureUsage\\AppLaunch" }) {
			HKEY h{};
			if (RegOpenKeyExW(HKEY_CURRENT_USER, k, 0, KEY_READ, &h) != ERROR_SUCCESS) {
				continue;
			}
			for (DWORD i = 0;; ++i) {
				wchar_t name[2048];
				DWORD      n = static_cast<DWORD>(std::size(name));
				const LONG rc = RegEnumValueW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr);
				if (rc == ERROR_NO_MORE_ITEMS || i > 100000) {
					break;
				}
				if (rc != ERROR_SUCCESS) {
					continue;  // a name longer than the buffer: not a path we look for
				}
				for (const wchar_t* exe : { L"ModOrganizer.exe", L"nxmhandler.exe" }) {
					for (const auto& p : exe_paths_in(name, exe)) {
						hints.emplace_back(parent_of(p), L"run history");
					}
				}
			}
			RegCloseKey(h);
		}
		// 3. Nexus "download with manager" link handler (nxmhandler.exe sits in the MO2 folder and lists MO2 executables)
		std::vector<std::wstring> inis{ join(root, L"nxmhandler.ini") };
		for (const auto& p : exe_paths_in(reg_string(HKEY_CLASSES_ROOT, L"nxm\\shell\\open\\command", nullptr), L"nxmhandler.exe")) {
			hints.emplace_back(parent_of(p), L"nxm link handler");
			inis.push_back(join(parent_of(p), L"nxmhandler.ini"));
		}
		for (const auto& ini : inis) {
			std::vector<std::uint8_t> b;
			std::string               err;
			if (read_file(ini, b, err)) {
				const auto text = widen(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
				for (const auto& p : exe_paths_in(text, L"ModOrganizer.exe")) {
					hints.emplace_back(parent_of(p), L"nxm handler list");
				}
			}
		}
		// 4. installer entries
		for (auto [hive, key] : { std::pair{ HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall" },
				 std::pair{ HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall" },
				 std::pair{ HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall" } }) {
			HKEY h{};
			if (RegOpenKeyExW(hive, key, 0, KEY_READ, &h) != ERROR_SUCCESS) {
				continue;
			}
			for (DWORD i = 0;; ++i) {
				wchar_t sub[256];
				DWORD      n = static_cast<DWORD>(std::size(sub));
				const LONG rc = RegEnumKeyExW(h, i, sub, &n, nullptr, nullptr, nullptr, nullptr);
				if (rc == ERROR_NO_MORE_ITEMS || i > 100000) {
					break;
				}
				if (rc != ERROR_SUCCESS) {
					continue;
				}
				const std::wstring full = std::wstring(key) + L"\\" + sub;
				if (lower(reg_string(hive, full.c_str(), L"DisplayName")).find(L"mod organizer") != std::wstring::npos) {
					const auto loc = reg_string(hive, full.c_str(), L"InstallLocation");
					if (!loc.empty()) {
						hints.emplace_back(loc, L"installer entry");
					}
				}
			}
			RegCloseKey(h);
		}
		// 5. shortcuts and recently opened folders
		for (const auto& d : { known_folder(FOLDERID_Desktop), known_folder(FOLDERID_PublicDesktop), known_folder(FOLDERID_StartMenu),
				 known_folder(FOLDERID_CommonStartMenu), known_folder(FOLDERID_Recent),
				 join(known_folder(FOLDERID_RoamingAppData), L"Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar") }) {
			scan_links(d, 0, hints);
		}
		for (const auto& [p, tag] : hints) {
			add_instance(p, tag);
		}
	}

	std::vector<std::pair<std::wstring, std::wstring>> mo2_labels()
	{
		std::vector<const Instance*> v;
		for (const auto& [k, e] : g.mo2) {
			v.push_back(&e);
		}
		std::stable_sort(v.begin(), v.end(), [](const Instance* a, const Instance* b) { return a->tags.size() > b->tags.size(); });
		std::vector<std::pair<std::wstring, std::wstring>> out;
		for (const auto* e : v) {
			std::wstring tags;
			for (const auto& t : e->tags) {
				tags += (tags.empty() ? L"" : L", ") + t;
			}
			out.emplace_back(e->name + (e->game.empty() ? L"" : L"  [" + e->game + L"]") + L"  (" + tags + L")  " + e->path, e->path);
		}
		return out;
	}

	std::vector<std::wstring> skyrim_dirs()
	{
		std::vector<std::wstring> found;
		const auto                reg = reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Bethesda Softworks\\Skyrim Special Edition", L"Installed Path");
		if (!reg.empty()) {
			found.push_back(no_slash(reg));
		}
		std::wstring steam = reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
		if (steam.empty()) {
			steam = join(env(L"ProgramFiles(x86)"), L"Steam");
		}
		std::replace(steam.begin(), steam.end(), L'/', L'\\');
		std::vector<std::wstring> libs{ steam };
		std::vector<std::uint8_t> b;
		std::string               err;
		if (read_file(join(steam, L"steamapps\\libraryfolders.vdf"), b, err)) {
			const auto  text = widen(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
			std::size_t p = 0;
			while ((p = text.find(L"\"path\"", p)) != std::wstring::npos) {
				p += 6;
				const auto q1 = text.find(L'"', p);
				const auto q2 = q1 == std::wstring::npos ? q1 : text.find(L'"', q1 + 1);
				if (q2 == std::wstring::npos) {
					break;
				}
				libs.push_back(replace_all(text.substr(q1 + 1, q2 - q1 - 1), L"\\\\", L"\\"));
				p = q2 + 1;
			}
		}
		for (const auto& l : libs) {
			found.push_back(join(l, L"steamapps\\common\\Skyrim Special Edition"));
		}
		std::vector<std::wstring> out;
		for (const auto& f : found) {
			if (is_file(join(f, L"SkyrimSE.exe")) &&
				std::none_of(out.begin(), out.end(), [&](const std::wstring& o) { return lower(o) == lower(f); })) {
				out.push_back(f);
			}
		}
		return out;
	}

	std::vector<std::wstring> vortex_staging()
	{
		std::vector<std::wstring> c{ join(known_folder(FOLDERID_RoamingAppData), L"Vortex\\skyrimse\\mods") };
		wchar_t drives[512]{};
		GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)), drives);
		for (const wchar_t* d = drives; *d; d += wcslen(d) + 1) {
			if (GetDriveTypeW(d) == DRIVE_FIXED) {
				for (const wchar_t* s : { L"Vortex Mods\\skyrimse", L"Vortex\\skyrimse", L"Vortex\\skyrimse\\mods" }) {
					c.push_back(std::wstring(d) + s);
				}
			}
		}
		std::vector<std::wstring> out;
		for (const auto& p : c) {
			if (is_dir(p)) {
				out.push_back(p);
			}
		}
		return out;
	}

	struct Mo2Dirs
	{
		std::wstring mods, overwrite, gamePath;
	};

	bool resolve_mo2(const std::wstring& input, Mo2Dirs& r)
	{
		const std::wstring p = no_slash(input);
		if (p.empty() || !is_dir(p)) {
			return false;
		}
		const std::wstring ini = join(p, L"ModOrganizer.ini");
		if (is_file(ini)) {
			std::wstring base = clean_ini_path(read_ini(ini, L"Settings", L"base_directory"));
			if (base.empty()) {
				base = p;
			}
			r.mods = clean_ini_path(read_ini(ini, L"Settings", L"mod_directory"));
			r.mods = r.mods.empty() ? join(base, L"mods") : replace_all(r.mods, L"%BASE_DIR%", base);
			r.overwrite = clean_ini_path(read_ini(ini, L"Settings", L"overwrite_directory"));
			r.overwrite = r.overwrite.empty() ? join(base, L"overwrite") : replace_all(r.overwrite, L"%BASE_DIR%", base);
			r.gamePath = clean_ini_path(read_ini(ini, L"General", L"gamePath"));
		} else if (lower(leaf_of(p)) == L"mods") {
			r.mods = p;
			r.overwrite = join(parent_of(p), L"overwrite");
			const std::wstring pini = join(parent_of(p), L"ModOrganizer.ini");
			if (is_file(pini)) {
				r.gamePath = clean_ini_path(read_ini(pini, L"General", L"gamePath"));
			}
		} else if (is_dir(join(p, L"mods"))) {
			r.mods = join(p, L"mods");
			r.overwrite = join(p, L"overwrite");
		}
		return !r.mods.empty() && is_dir(r.mods);
	}

	// ---------------------------------------------------------------- game version
	void fill_games()
	{
		g.filling = true;
		const HWND cb = C(IDC_GAME);
		SendMessageW(cb, CB_RESETCONTENT, 0, 0);
		g.games.clear();
		if (g.detectedGame) {
			g.games.push_back({ L"Skyrim " + widen(pl::ver_short(g.detectedGame)) + L"  (" + g.detectedGameFrom + L")", g.detectedGame });
		} else {
			g.games.push_back({ L"Not found: pick the version you play", 0 });
		}
		for (const auto v : { pl::pack(1, 6, 640), pl::pack(1, 6, 1170), pl::pack(1, 7, 99), pl::pack(1, 7, 104) }) {
			g.games.push_back({ L"Skyrim " + widen(pl::ver_short(v)), v });
		}
		for (const auto& gc : g.games) {
			SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(gc.label.c_str()));
		}
		SendMessageW(cb, CB_SETCURSEL, 0, 0);
		g.filling = false;
	}

	std::uint32_t chosen_game()
	{
		const auto i = static_cast<int>(SendMessageW(C(IDC_GAME), CB_GETCURSEL, 0, 0));
		return i >= 0 && i < static_cast<int>(g.games.size()) ? g.games[i].version : 0;
	}

	void set_detected_game(const std::wstring& gameDir, const std::wstring& from)
	{
		if (g.fb.on) {
			return;  // the game itself told us
		}
		std::uint32_t v = 0;
		const auto    exe = join(gameDir, L"SkyrimSE.exe");
		if (!gameDir.empty() && file_version(exe, v)) {
			g.detectedGame = v;
			g.detectedGameFrom = from + L": " + exe;
		} else {
			g.detectedGame = 0;
			g.detectedGameFrom.clear();
		}
		fill_games();
	}

	// ---------------------------------------------------------------- list and classification
	void classify(Row& r, std::uint32_t game)
	{
		r.res = pl::place(r.facts, game ? game : pl::pack(1, 7, 104), g.legacyRuntime, r.inLegacy, g.force);
		if (!game) {
			r.res.text = "(game version not picked, 1.7.104 assumed) " + r.res.text;
		}
		// Anything in a Legacy folder can go back; from the normal folder only what the bridge can run.
		r.canMove = !r.conflict && (r.inLegacy || r.res.advice == pl::Advice::toLegacy);
	}

	bool visible(const Row& r)
	{
		if (r.inLegacy) {
			return true;  // everything in a Legacy folder is listed, so any of it can be moved back
		}
		const bool all = SendMessageW(C(IDC_SHOWALL), BM_GETCHECK, 0, 0) == BST_CHECKED;
		return r.res.advice == pl::Advice::toLegacy || r.res.advice == pl::Advice::unsupported || r.flagged ||
		       (all && r.res.advice != pl::Advice::none);
	}

	bool suggested(const Row& r)
	{
		return r.canMove && (r.flagged || (r.res.strong && (r.res.advice == pl::Advice::toLegacy || r.res.advice == pl::Advice::toPlugins)));
	}

	std::wstring change_text(const Row& r)
	{
		if (!r.canMove) {
			return r.conflict ? L"(name taken)" : L"";
		}
		return r.inLegacy ? L"→ Plugins" : L"→ Legacy";
	}

	std::wstring status_text(const Row& r)
	{
		std::wstring s = widen(r.res.text);
		if (r.conflict) {
			s = L"Cannot move: a file with this name is already in the other folder. " + s;
		}
		if (r.flagged) {
			s = L"[found by SKSE-Bridge] " + s;
		}
		return s;
	}

	void update_buttons()
	{
		int checked = 0;
		const HWND lv = C(IDC_LIST);
		for (int i = 0, n = ListView_GetItemCount(lv); i < n; ++i) {
			checked += ListView_GetCheckState(lv, i) ? 1 : 0;
		}
		const bool waiting = g.waitProc != nullptr;
		EnableWindow(C(IDC_APPLY), checked > 0 && !g.underUsvfs && !waiting);
		std::wstring label = checked ? L"Apply " + std::to_wstring(checked) + L" change(s)" : L"Apply ticked changes";
		SetWindowTextW(C(IDC_APPLY), label.c_str());
	}

	void fill_list(bool keepChecks)
	{
		const HWND        lv = C(IDC_LIST);
		std::set<std::wstring> wasChecked;
		if (keepChecks) {
			for (int i = 0, n = ListView_GetItemCount(lv); i < n; ++i) {
				LVITEMW it{};
				it.mask = LVIF_PARAM;
				it.iItem = i;
				ListView_GetItem(lv, &it);
				if (ListView_GetCheckState(lv, i)) {
					wasChecked.insert(lower(g.rows[static_cast<std::size_t>(it.lParam)].path));
				}
			}
		}
		g.filling = true;
		SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
		ListView_DeleteAllItems(lv);
		int idx = 0, nTo = 0, nBack = 0;
		for (std::size_t i = 0; i < g.rows.size(); ++i) {
			const Row& r = g.rows[i];
			if (!visible(r)) {
				continue;
			}
			LVITEMW it{};
			it.mask = LVIF_TEXT | LVIF_PARAM;
			it.iItem = idx;
			std::wstring ch = change_text(r);
			it.pszText = ch.data();
			it.lParam = static_cast<LPARAM>(i);
			const int at = ListView_InsertItem(lv, &it);
			std::wstring cols[] = { r.file, r.mod, r.inLegacy ? L"Legacy" : L"Plugins", r.built, status_text(r) };
			for (int k = 0; k < 5; ++k) {
				ListView_SetItemText(lv, at, k + 1, cols[k].data());
			}
			const bool tick = keepChecks ? wasChecked.count(lower(r.path)) > 0 && r.canMove : suggested(r);
			ListView_SetCheckState(lv, at, tick);
			nTo += !r.inLegacy && r.res.advice == pl::Advice::toLegacy;
			nBack += r.inLegacy && r.res.advice == pl::Advice::toPlugins && r.res.strong;
			++idx;
		}
		SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
		InvalidateRect(lv, nullptr, TRUE);
		g.filling = false;
		update_buttons();
		(void)nTo;
		(void)nBack;
	}

	void reclassify()
	{
		const auto game = chosen_game();
		for (auto& r : g.rows) {
			classify(r, game);
		}
		fill_list(false);
	}

	// ---------------------------------------------------------------- scanning
	void read_bridge_ini(const std::wstring& pluginsDir)
	{
		const std::wstring ini = join(pluginsDir, L"LegacyHost.ini");
		if (!is_file(ini)) {
			return;
		}
		wchar_t buf[64]{};
		GetPrivateProfileStringW(L"Translate", L"legacy_runtime", L"1.6.1170.0", buf, static_cast<DWORD>(std::size(buf)), ini.c_str());
		Version v;
		if (Version::parse(buf, v)) {
			g.legacyRuntime = v.pack();
		}
		g.force = GetPrivateProfileIntW(L"Translate", L"force", 0, ini.c_str()) != 0;
	}

	std::vector<Row> scan_sources(const std::vector<Source>& sources, std::size_t& ignored)
	{
		std::vector<Row> rows;
		ignored = 0;
		g.bridgeMod.clear();
		// LegacyHost.ini next to SKSE-Bridge.dll decides legacy_runtime / force, as in the game
		g.legacyRuntime = pl::pack(1, 6, 1170);
		g.force = false;
		for (const auto& s : sources) {
			if (is_file(join(s.pluginsDir, L"SKSE-Bridge.dll"))) {
				g.bridgeMod = s.name;
				read_bridge_ini(s.pluginsDir);
			}
		}
		std::size_t n = 0;
		for (const auto& s : sources) {
			if (++n % 10 == 0) {
				status(L"Scanning... " + std::to_wstring(n) + L" / " + std::to_wstring(sources.size()));
			}
			for (int pass = 0; pass < 2; ++pass) {
				const std::wstring dir = pass ? join(s.pluginsDir, L"Legacy") : s.pluginsDir;
				for (const auto& f : list_dir(dir, false, L"*.dll")) {
					Row r;
					r.file = f;
					r.mod = s.name;
					r.path = join(dir, f);
					r.inLegacy = pass == 1;
					const PeReport rep = inspect_pe(r.path);
					r.sha256 = rep.sha256;
					r.facts = facts_of(rep, f);
					r.built = build_date(rep.timeDateStamp);
					r.conflict = is_file(r.inLegacy ? join(s.pluginsDir, f) : join(join(s.pluginsDir, L"Legacy"), f));
					classify(r, chosen_game());
					if (!r.inLegacy && (r.res.advice == pl::Advice::none || r.facts.isBridge)) {
						ignored += r.res.advice == pl::Advice::none;
						continue;
					}
					rows.push_back(std::move(r));
				}
			}
		}
		std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
			return lower(a.mod) != lower(b.mod) ? lower(a.mod) < lower(b.mod) : lower(a.file) < lower(b.file);
		});
		return rows;
	}

	void mark_flagged()
	{
		for (auto& r : g.rows) {
			r.flagged = false;
			if (!g.fb.on) {
				continue;
			}
			for (const auto& it : g.fb.items) {
				const bool wantLegacy = it.advice == pl::advice_name(pl::Advice::toLegacy);
				if (lower(it.file) == lower(r.file) && wantLegacy != r.inLegacy && (it.sha256.empty() || it.sha256 == r.sha256)) {
					r.flagged = true;
				}
			}
		}
	}

	void do_scan()
	{
		const std::wstring p = no_slash(trim(text_of(IDC_PATH)));
		if (p.empty() || !is_dir(p)) {
			status(L"That folder does not exist. Pick one with Browse.");
			return;
		}
		std::vector<Source> sources;
		switch (g.mode) {
		case Mode::mo2:
			{
				Mo2Dirs d;
				if (!resolve_mo2(p, d)) {
					status(L"No MO2 mods folder found there. Pick the MO2 instance folder (with ModOrganizer.ini) or its mods folder.");
					return;
				}
				log(L"MO2 mods folder: " + d.mods);
				for (const auto& m : list_dir(d.mods, true)) {
					const auto pd = join(join(d.mods, m), L"SKSE\\Plugins");
					if (is_dir(pd)) {
						sources.push_back({ m, pd });
					}
				}
				const auto opd = join(d.overwrite, L"SKSE\\Plugins");
				if (!d.overwrite.empty() && is_dir(opd)) {
					sources.push_back({ L"(overwrite)", opd });
				}
				set_detected_game(d.gamePath, L"from ModOrganizer.ini");
				if (!pids_named(L"ModOrganizer.exe").empty()) {
					log(L"NOTE: Mod Organizer is running. After changes, press F5 in MO2 to refresh.");
				}
				break;
			}
		case Mode::vortex:
			{
				log(L"Vortex staging folder: " + p);
				for (const auto& m : list_dir(p, true)) {
					const auto pd = join(join(p, m), L"SKSE\\Plugins");
					if (is_dir(pd)) {
						sources.push_back({ m, pd });
					}
				}
				const auto dirs = skyrim_dirs();
				set_detected_game(dirs.empty() ? std::wstring() : dirs.front(), L"Steam install");
				if (!pids_named(L"Vortex.exe").empty()) {
					log(L"NOTE: Vortex is running. Deploy again in Vortex after changes.");
				}
				break;
			}
		case Mode::raw:
			{
				std::wstring pd;
				for (const auto& cand : { join(p, L"Data\\SKSE\\Plugins"), join(p, L"SKSE\\Plugins") }) {
					if (is_dir(cand)) {
						pd = cand;
						break;
					}
				}
				if (pd.empty()) {
					status(L"No Data\\SKSE\\Plugins folder found there. Pick your Skyrim Special Edition folder.");
					return;
				}
				log(L"Plugins folder: " + pd);
				sources.push_back({ L"(Skyrim Data folder)", pd });
				set_detected_game(is_file(join(p, L"SkyrimSE.exe")) ? p : parent_of(parent_of(parent_of(pd))), L"game folder");
				break;
			}
		}
		if (sources.empty()) {
			status(L"No SKSE\\Plugins folders found in any mod.");
			log(L"Nothing to scan.");
			return;
		}
		SetCursor(LoadCursorW(nullptr, IDC_WAIT));
		std::size_t ignored = 0;
		g.rows = scan_sources(sources, ignored);
		g.scanned = true;
		mark_flagged();
		fill_list(false);
		SetCursor(LoadCursorW(nullptr, IDC_ARROW));

		std::size_t toL = 0, toP = 0, unsup = 0, inLeg = 0, maybe = 0;
		for (const auto& r : g.rows) {
			inLeg += r.inLegacy;
			toL += !r.inLegacy && r.res.advice == pl::Advice::toLegacy && r.res.strong;
			maybe += !r.inLegacy && r.res.advice == pl::Advice::toLegacy && !r.res.strong;
			toP += r.inLegacy && r.res.advice == pl::Advice::toPlugins && r.res.strong;
			unsup += r.res.advice == pl::Advice::unsupported;
		}
		const auto game = chosen_game();
		log(L"Scanned " + std::to_wstring(sources.size()) + L" folder(s) for Skyrim " + (game ? widen(pl::ver_short(game)) : L"(version not picked)") +
			L": " + std::to_wstring(toL + maybe) + L" plugin(s) should go to Legacy, " + std::to_wstring(toP) + L" in Legacy should go back, " +
			std::to_wstring(unsup) + L" cannot run on this game, " + std::to_wstring(inLeg) + L" DLL(s) in Legacy folders, " +
			std::to_wstring(ignored) + L" non-plugin DLL(s) ignored. legacy_runtime " + widen(pl::ver_short(g.legacyRuntime)) + L".");
		if (!g.bridgeMod.empty()) {
			log(L"SKSE-Bridge.dll found in: " + g.bridgeMod);
		} else {
			log(L"WARNING: SKSE-Bridge.dll was not found here. Plugins in Legacy do not load without it.");
		}
		std::wstring msg = toL + toP == 0 ? L"Nothing needs to move." : std::to_wstring(toL + toP) + L" change(s) suggested and ticked. Check the list, then press Apply.";
		if (!game) {
			msg = L"Pick the game version you play: the advice depends on it.";
		}
		status(msg);
	}

	// ---------------------------------------------------------------- moving and undo
	struct Move
	{
		std::wstring from, to;
	};

	void remove_empty_legacy(const std::wstring& dir)
	{
		if (lower(leaf_of(dir)) == L"legacy") {
			RemoveDirectoryW(dir.c_str());  // fails (and does nothing) unless the folder is empty
		}
	}

	std::string utf8(const std::wstring& s) { return narrow(s); }

	struct Batch
	{
		std::wstring      time, mode, action;
		std::vector<Move> moves;
	};

	std::vector<Batch> load_batches()
	{
		std::vector<Batch>        out;
		std::vector<std::uint8_t> b;
		std::string               err;
		if (!read_file(g.undoFile, b, err)) {
			return out;
		}
		const auto  text = widen(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
		std::size_t pos = 0;
		while (pos < text.size()) {
			const auto e = text.find(L'\n', pos);
			std::wstring line = text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos);
			pos = e == std::wstring::npos ? text.size() : e + 1;
			if (!line.empty() && line.back() == L'\r') {
				line.pop_back();
			}
			std::vector<std::wstring> f;
			for (std::size_t s = 0;;) {
				const auto t = line.find(L'\t', s);
				f.push_back(line.substr(s, t == std::wstring::npos ? std::wstring::npos : t - s));
				if (t == std::wstring::npos) {
					break;
				}
				s = t + 1;
			}
			if (f.size() == 4 && f[0] == L"B") {
				out.push_back({ f[1], f[2], f[3], {} });
			} else if (f.size() == 3 && f[0] == L"M" && !out.empty()) {
				out.back().moves.push_back({ f[1], f[2] });
			}
		}
		return out;
	}

	bool save_batches(const std::vector<Batch>& v)
	{
		std::string s;
		for (const auto& b : v) {
			s += "B\t" + utf8(b.time) + "\t" + utf8(b.mode) + "\t" + utf8(b.action) + "\r\n";
			for (const auto& m : b.moves) {
				s += "M\t" + utf8(m.from) + "\t" + utf8(m.to) + "\r\n";
			}
		}
		SHCreateDirectoryExW(nullptr, parent_of(g.undoFile).c_str(), nullptr);
		const HANDLE h = CreateFileW(g.undoFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h == INVALID_HANDLE_VALUE) {
			return false;
		}
		DWORD n = 0;
		const BOOL ok = WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &n, nullptr);
		CloseHandle(h);
		return ok && n == s.size();
	}

	void update_undo() { EnableWindow(C(IDC_UNDO), !load_batches().empty() && !g.underUsvfs); }

	const wchar_t* mode_name() { return g.mode == Mode::mo2 ? L"mo2" : g.mode == Mode::vortex ? L"vortex" : L"raw"; }

	bool game_running()
	{
		if (pids_named(L"SkyrimSE.exe").empty()) {
			return false;
		}
		ask(L"Skyrim is running. Close the game first, so its files are not in use.", L"SKSE-Bridge Mover", MB_OK | MB_ICONWARNING);
		return true;
	}

	void next_steps()
	{
		switch (g.mode) {
		case Mode::mo2: log(L"Next: press F5 in Mod Organizer, then start the game from MO2 and check SKSE-Bridge.log."); break;
		case Mode::vortex: log(L"Next: open Vortex and click Deploy Mods, then start the game through SKSE."); break;
		case Mode::raw: log(L"Next: start the game through SKSE and check SKSE-Bridge.log."); break;
		}
	}

	void do_apply()
	{
		if (g.underUsvfs || game_running()) {
			return;
		}
		const HWND        lv = C(IDC_LIST);
		std::vector<Row*> sel;
		for (int i = 0, n = ListView_GetItemCount(lv); i < n; ++i) {
			if (!ListView_GetCheckState(lv, i)) {
				continue;
			}
			LVITEMW it{};
			it.mask = LVIF_PARAM;
			it.iItem = i;
			ListView_GetItem(lv, &it);
			Row& r = g.rows[static_cast<std::size_t>(it.lParam)];
			if (r.canMove) {
				sel.push_back(&r);
			}
		}
		if (sel.empty()) {
			ask(L"Tick at least one plugin first.", L"SKSE-Bridge Mover", MB_OK | MB_ICONINFORMATION);
			return;
		}
		std::size_t toL = 0, toP = 0, risky = 0;
		for (const auto* r : sel) {
			(r->inLegacy ? toP : toL)++;
			risky += r->inLegacy && r->res.advice == pl::Advice::ok && r->res.target.translate;
		}
		std::wstring text = L"Move " + std::to_wstring(toL) + L" plugin(s) into Legacy and " + std::to_wstring(toP) +
		                    L" plugin(s) back into the normal SKSE\\Plugins folder, each next to where it is now?";
		if (toL && g.bridgeMod.empty()) {
			text += L"\n\nWARNING: SKSE-Bridge.dll was not found. Plugins in Legacy will NOT load until you install it.";
		}
		if (risky) {
			text += L"\n\nWARNING: " + std::to_wstring(risky) +
			        L" of the plugins you are taking out of Legacy are built for another game version and need SKSE-Bridge. They will "
			        L"probably stop working.";
		}
		text += L"\n\nYou can undo this afterwards.";
		if (ask(text, L"Apply changes") != IDYES) {
			return;
		}
		Batch b{ now_iso(), mode_name(), toP && !toL ? L"restore" : L"move", {} };
		log(L"=== Applying " + std::to_wstring(sel.size()) + L" change(s) ===");
		for (const auto* r : sel) {
			const std::wstring dir = parent_of(r->path);
			const std::wstring dstDir = r->inLegacy ? parent_of(dir) : join(dir, L"Legacy");
			const std::wstring dst = join(dstDir, r->file);
			const std::wstring what = r->mod + L" / " + r->file;
			if (!is_file(r->path)) {
				log(L"missing  " + what);
				continue;
			}
			if (is_file(dst)) {
				log(L"skip     " + what + L" (a file with this name is already there)");
				continue;
			}
			if (!r->inLegacy) {
				CreateDirectoryW(dstDir.c_str(), nullptr);
			}
			if (!MoveFileExW(r->path.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
				log(L"FAILED   " + what + L" (error " + std::to_wstring(GetLastError()) + L")");
				continue;
			}
			b.moves.push_back({ r->path, dst });
			log((r->inLegacy ? L"restored " : L"moved    ") + what);
			if (r->inLegacy) {
				remove_empty_legacy(dir);
			}
		}
		if (!b.moves.empty()) {
			auto all = load_batches();
			all.push_back(b);
			if (!save_batches(all)) {
				log(L"WARNING: could not write the undo list " + g.undoFile);
			}
		}
		log(L"Done: " + std::to_wstring(b.moves.size()) + L" file(s) moved.");
		next_steps();
		do_scan();
		update_undo();
		if (g.fb.on && !b.moves.empty()) {
			const wchar_t* how = g.mode == Mode::mo2 ? L"Press F5 in Mod Organizer, then start the game from MO2 again."
			                     : g.mode == Mode::vortex ? L"Click Deploy Mods in Vortex, then start the game again."
			                                              : L"Start the game again through SKSE.";
			ask(std::wstring(L"Done: ") + std::to_wstring(b.moves.size()) + L" plugin(s) moved.\n\n" + how, L"SKSE-Bridge Mover", MB_OK | MB_ICONINFORMATION);
		}
	}

	void do_undo()
	{
		auto all = load_batches();
		if (all.empty() || g.underUsvfs || game_running()) {
			return;
		}
		const Batch last = all.back();
		if (ask(L"Undo the last " + last.action + L" (" + std::to_wstring(last.moves.size()) + L" plugin(s), " + last.time + L")?", L"Undo") != IDYES) {
			return;
		}
		log(L"=== Undoing " + last.action + L" from " + last.time + L" ===");
		for (auto it = last.moves.rbegin(); it != last.moves.rend(); ++it) {
			if (!is_file(it->to)) {
				log(L"missing  " + it->to);
				continue;
			}
			if (is_file(it->from)) {
				log(L"skip     " + it->from + L" exists already");
				continue;
			}
			CreateDirectoryW(parent_of(it->from).c_str(), nullptr);
			if (!MoveFileExW(it->to.c_str(), it->from.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
				log(L"FAILED   " + it->from + L" (error " + std::to_wstring(GetLastError()) + L")");
				continue;
			}
			log(L"reverted " + it->from);
			remove_empty_legacy(parent_of(it->to));
		}
		all.pop_back();
		save_batches(all);
		update_undo();
		if (!trim(text_of(IDC_PATH)).empty()) {
			do_scan();
		}
	}

	// ---------------------------------------------------------------- modes and the bridge list
	void set_hint(const wchar_t* t) { SetWindowTextW(C(IDC_HINT), t); }

	void fill_detected()
	{
		const HWND cb = C(IDC_DETECT);
		SendMessageW(cb, CB_RESETCONTENT, 0, 0);
		for (const auto& [label, path] : g.detected) {
			SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
		}
		if (!g.detected.empty()) {
			SendMessageW(cb, CB_SETCURSEL, 0, 0);
			SetWindowTextW(C(IDC_PATH), g.detected.front().second.c_str());
		}
	}

	void set_mode(Mode m, bool detect = true)
	{
		g.mode = m;
		CheckRadioButton(g.wnd, IDC_MO2, IDC_RAW, m == Mode::mo2 ? IDC_MO2 : m == Mode::vortex ? IDC_VORTEX : IDC_RAW);
		g.rows.clear();
		g.scanned = false;
		fill_list(false);
		SetWindowTextW(C(IDC_PATH), L"");
		EnableWindow(C(IDC_FIND), m == Mode::mo2);
		g.detected.clear();
		switch (m) {
		case Mode::mo2:
			set_hint(L"Pick your MO2 instance folder (the one with ModOrganizer.ini) or its mods folder. Plugins move inside each mod, "
			         L"e.g. mods\\SomeMod\\SKSE\\Plugins\\Legacy. Press F5 in MO2 afterwards.");
			if (detect) {
				status(L"Looking for Mod Organizer instances...");
				SetCursor(LoadCursorW(nullptr, IDC_WAIT));
				detect_mo2();
				SetCursor(LoadCursorW(nullptr, IDC_ARROW));
				g.detected = mo2_labels();
				log(L"MO2 detection: " + std::to_wstring(g.detected.size()) + L" Skyrim SE instance(s) found.");
			}
			break;
		case Mode::vortex:
			set_hint(L"Pick Vortex's staging folder for Skyrim SE (one folder per mod). Tip: Purge in Vortex first, apply the changes "
			         L"here, then Deploy.");
			for (const auto& v : vortex_staging()) {
				g.detected.emplace_back(v, v);
			}
			break;
		case Mode::raw:
			set_hint(L"Pick your Skyrim Special Edition folder. Plugins move between Data\\SKSE\\Plugins and Data\\SKSE\\Plugins\\Legacy.");
			for (const auto& v : skyrim_dirs()) {
				g.detected.emplace_back(v, v);
			}
			break;
		}
		fill_detected();
		status(g.detected.empty() ? (m == Mode::mo2 ? L"Nothing detected automatically. Try Search drives, or Browse."
		                                            : L"Nothing detected automatically. Use Browse to pick the folder.")
		                          : L"Press Scan.");
	}

	void search_drives()
	{
		static const std::set<std::wstring> skip{ L"windows", L"windows.old", L"program files", L"program files (x86)", L"programdata",
			L"$recycle.bin", L"system volume information", L"recovery", L"appdata", L"node_modules", L".git", L"steamapps" };
		const std::size_t before = g.mo2.size();
		std::size_t       count = 0, programs = 0;
		SetCursor(LoadCursorW(nullptr, IDC_WAIT));
		wchar_t drives[512]{};
		GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)), drives);
		for (const wchar_t* d = drives; *d && count < 80000; d += wcslen(d) + 1) {
			if (GetDriveTypeW(d) != DRIVE_FIXED) {
				continue;
			}
			log(std::wstring(L"Searching ") + d + L" ...");
			std::vector<std::pair<std::wstring, int>> stack{ { no_slash(d), 0 } };
			while (!stack.empty() && count < 80000) {
				auto [dir, depth] = stack.back();
				stack.pop_back();
				if (++count % 500 == 0) {
					status(L"Searching drives... " + std::to_wstring(count) + L" folders checked, " + std::to_wstring(programs) + L" MO2 folder(s) found");
				}
				if (is_file(join(dir, L"ModOrganizer.exe"))) {
					++programs;
					add_instance(dir, L"drive search");
					continue;
				}
				if (depth >= 4) {
					continue;
				}
				for (const auto& sub : list_dir(dir, true)) {
					if (!skip.count(lower(sub))) {
						stack.emplace_back(join(dir, sub), depth + 1);
					}
				}
			}
		}
		SetCursor(LoadCursorW(nullptr, IDC_ARROW));
		g.detected = mo2_labels();
		fill_detected();
		log(L"Drive search: " + std::to_wstring(count) + L" folders checked, " + std::to_wstring(programs) + L" MO2 folder(s) found, " +
			std::to_wstring(g.mo2.size() - before) + L" new instance(s).");
		status(L"Drive search done: " + std::to_wstring(g.mo2.size() - before) + L" new instance(s) found.");
	}

	void browse()
	{
		IFileOpenDialog* d = nullptr;
		if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
			return;
		}
		DWORD opts = 0;
		d->GetOptions(&opts);
		d->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
		d->SetTitle(L"Select the folder");
		if (SUCCEEDED(d->Show(g.wnd))) {
			IShellItem* item = nullptr;
			if (SUCCEEDED(d->GetResult(&item))) {
				PWSTR p = nullptr;
				if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
					SetWindowTextW(C(IDC_PATH), p);
					CoTaskMemFree(p);
				}
				item->Release();
			}
		}
		d->Release();
	}

	bool read_bridge_list(const std::wstring& path)
	{
		std::vector<std::uint8_t> b;
		std::string               err;
		if (!read_file(path, b, err)) {
			return false;
		}
		const std::string text(b.begin(), b.end());
		std::size_t       pos = 0;
		while (pos < text.size()) {
			const auto e = text.find('\n', pos);
			std::string line = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
			pos = e == std::string::npos ? text.size() : e + 1;
			while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
				line.pop_back();
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
			Version           ver;
			if (k == "game" && Version::parse(widen(v), ver)) {
				g.fb.game = ver.pack();
			} else if (k == "legacy_runtime" && Version::parse(widen(v), ver)) {
				g.fb.legacyRuntime = ver.pack();
			} else if (k == "pid") {
				g.fb.pid = static_cast<DWORD>(std::strtoul(v.c_str(), nullptr, 10));
			} else if (k == "bridge_dll") {
				g.fb.bridgeDll = widen(v);
			} else if (k == "game_dir") {
				g.fb.gameDir = widen(v);
			} else if (k == "item") {
				FromBridge::Item it;
				const auto       a = v.find('|'), f = a == std::string::npos ? a : v.find('|', a + 1),
				           s = f == std::string::npos ? f : v.find('|', f + 1);
				if (s == std::string::npos) {
					continue;
				}
				it.advice = v.substr(0, a);
				it.file = widen(v.substr(a + 1, f - a - 1));
				it.sha256 = v.substr(f + 1, s - f - 1);
				g.fb.items.push_back(std::move(it));
			}
		}
		g.fb.on = g.fb.game != 0;
		return g.fb.on;
	}

	// Where SKSE-Bridge.dll really is tells which mod manager placed it.
	void choose_source_from_bridge()
	{
		const std::wstring dll = g.fb.bridgeDll, data = join(g.fb.gameDir, L"Data");
		if (!dll.empty() && starts_with_i(dll, data + L"\\")) {
			bool vortex = false;
			for (const auto& f : list_dir(data, false, L"vortex.deployment*")) {
				vortex |= !f.empty();
			}
			if (vortex) {
				set_mode(Mode::vortex);
				log(L"SKSE-Bridge.dll is in the game's Data folder, deployed by Vortex: the changes go to Vortex's staging folder.");
			} else {
				set_mode(Mode::raw, false);
				g.detected = { { no_slash(g.fb.gameDir), no_slash(g.fb.gameDir) } };
				fill_detected();
			}
			return;
		}
		set_mode(Mode::mo2);
		// the mods folder that holds the bridge: ...\mods\<mod>\SKSE\Plugins\SKSE-Bridge.dll
		std::wstring mods;
		for (std::wstring q = parent_of(dll); !q.empty(); q = parent_of(q)) {
			if (lower(leaf_of(q)) == L"mods") {
				mods = q;
				break;
			}
			if (q.size() <= 3) {
				break;
			}
		}
		for (std::size_t i = 0; i < g.detected.size(); ++i) {
			Mo2Dirs d;
			if (!mods.empty() && resolve_mo2(g.detected[i].second, d) && lower(no_slash(d.mods)) == lower(mods)) {
				SendMessageW(C(IDC_DETECT), CB_SETCURSEL, i, 0);
				SetWindowTextW(C(IDC_PATH), g.detected[i].second.c_str());
				return;
			}
		}
		if (!mods.empty()) {
			const std::wstring inst = is_file(join(parent_of(mods), L"ModOrganizer.ini")) ? parent_of(mods) : mods;
			SetWindowTextW(C(IDC_PATH), inst.c_str());
			log(L"SKSE-Bridge.dll is in " + dll + L": using " + inst);
		} else {
			log(L"SKSE-Bridge.dll is in " + dll + L", which is not inside a mods folder. Pick the folder yourself.");
		}
	}

	void start_after_game()
	{
		if (g.waitProc) {
			CloseHandle(g.waitProc);
			g.waitProc = nullptr;
		}
		KillTimer(g.wnd, IDT_WAIT);
		log(L"The game has closed.");
		if (!trim(text_of(IDC_PATH)).empty()) {
			do_scan();
		} else {
			status(L"Pick the folder, then press Scan.");
		}
	}

	// ---------------------------------------------------------------- window
	HWND make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0)
	{
		const HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g.wnd,
			reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.inst, nullptr);
		SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.font), TRUE);
		g.c[id] = h;
		return h;
	}

	void layout()
	{
		RECT rc{};
		GetClientRect(g.wnd, &rc);
		const int W = rc.right, H = rc.bottom, m = S(12), h = S(24), gap = S(8);
		auto      at = [](int id, int x, int y, int w, int hh) { MoveWindow(C(id), x, y, std::max(w, 1), std::max(hh, 1), TRUE); };
		int       y = m;
		at(IDC_LBL_MGR, m, y + S(4), S(100), S(18));
		at(IDC_MO2, m + S(104), y, S(150), h);
		at(IDC_VORTEX, m + S(260), y, S(90), h);
		at(IDC_RAW, m + S(356), y, S(260), h);
		y += h + gap;
		at(IDC_LBL_DET, m, y + S(4), S(100), S(18));
		at(IDC_FIND, W - m - S(130), y, S(130), h);
		at(IDC_DETECT, m + S(104), y, W - 2 * m - S(104) - S(138), S(300));
		y += h + gap;
		at(IDC_SCAN, W - m - S(90), y, S(90), h);
		at(IDC_BROWSE, W - m - S(188), y, S(90), h);
		at(IDC_PATH, m, y, W - 2 * m - S(196), h);
		y += h + gap;
		at(IDC_LBL_GAME, m, y + S(4), S(100), S(18));
		at(IDC_GAME, m + S(104), y, S(420), S(300));
		y += h + gap;
		at(IDC_HINT, m, y, W - 2 * m, S(34));
		y += S(34) + gap / 2;
		const int logH = S(110), statusH = S(20), btnH = S(28);
		const int listBottom = H - m - statusH - gap - logH - gap - btnH - gap;
		at(IDC_LIST, m, y, W - 2 * m, listBottom - y);
		y = listBottom + gap;
		at(IDC_SHOWALL, m, y + S(4), S(230), S(20));
		at(IDC_TICK, m + S(236), y, S(120), btnH);
		at(IDC_UNTICK, m + S(362), y, S(100), btnH);
		at(IDC_APPLY, W - m - S(190), y, S(190), btnH);
		at(IDC_UNDO, W - m - S(190) - S(8) - S(140), y, S(140), btnH);
		y += btnH + gap;
		at(IDC_LOG, m, y, W - 2 * m, logH);
		y += logH + gap;
		at(IDC_STATUS, m, y, W - 2 * m, statusH);
	}

	void create_controls()
	{
		make(L"STATIC", L"Mod manager:", 0, IDC_LBL_MGR);
		make(L"BUTTON", L"Mod Organizer 2", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, IDC_MO2);
		make(L"BUTTON", L"Vortex", BS_AUTORADIOBUTTON, IDC_VORTEX);
		make(L"BUTTON", L"No mod manager (Skyrim folder)", BS_AUTORADIOBUTTON, IDC_RAW);
		make(L"STATIC", L"Detected:", 0, IDC_LBL_DET);
		make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP | WS_GROUP, IDC_DETECT);
		make(L"BUTTON", L"Search drives...", BS_PUSHBUTTON | WS_TABSTOP, IDC_FIND);
		make(WC_EDITW, L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, IDC_PATH, WS_EX_CLIENTEDGE);
		make(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, IDC_BROWSE);
		make(L"BUTTON", L"Scan", BS_DEFPUSHBUTTON | WS_TABSTOP, IDC_SCAN);
		make(L"STATIC", L"Game version:", 0, IDC_LBL_GAME);
		make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_GAME);
		make(L"STATIC", L"", 0, IDC_HINT);
		const HWND lv = make(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP | WS_BORDER, IDC_LIST, WS_EX_CLIENTEDGE);
		ListView_SetExtendedListViewStyle(lv, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
		const std::pair<const wchar_t*, int> cols[] = { { L"Change", 100 }, { L"Plugin", 200 }, { L"Mod", 210 }, { L"Folder", 64 }, { L"Built", 84 },
			{ L"Why", 640 } };
		for (int i = 0; i < 6; ++i) {
			LVCOLUMNW col{};
			col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
			col.pszText = const_cast<LPWSTR>(cols[i].first);
			col.cx = S(cols[i].second);
			col.iSubItem = i;
			ListView_InsertColumn(lv, i, &col);
		}
		make(L"BUTTON", L"Also list plugins that are fine", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SHOWALL);
		make(L"BUTTON", L"Tick suggested", BS_PUSHBUTTON | WS_TABSTOP, IDC_TICK);
		make(L"BUTTON", L"Untick all", BS_PUSHBUTTON | WS_TABSTOP, IDC_UNTICK);
		make(L"BUTTON", L"Undo last change", BS_PUSHBUTTON | WS_TABSTOP, IDC_UNDO);
		make(L"BUTTON", L"Apply ticked changes", BS_PUSHBUTTON | WS_TABSTOP, IDC_APPLY);
		make(WC_EDITW, L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL | WS_BORDER, IDC_LOG, WS_EX_CLIENTEDGE);
		make(L"STATIC", L"", SS_LEFTNOWORDWRAP, IDC_STATUS);
	}

	void tick_all(bool suggestedOnly)
	{
		const HWND lv = C(IDC_LIST);
		g.filling = true;
		for (int i = 0, n = ListView_GetItemCount(lv); i < n; ++i) {
			LVITEMW it{};
			it.mask = LVIF_PARAM;
			it.iItem = i;
			ListView_GetItem(lv, &it);
			ListView_SetCheckState(lv, i, suggestedOnly && suggested(g.rows[static_cast<std::size_t>(it.lParam)]));
		}
		g.filling = false;
		update_buttons();
	}

	LRESULT on_notify(NMHDR* nh)
	{
		if (nh->idFrom != IDC_LIST) {
			return 0;
		}
		if (nh->code == LVN_ITEMCHANGING) {
			const auto* nm = reinterpret_cast<NMLISTVIEW*>(nh);
			// a tick on a row that cannot move is refused (state image 2 = checked)
			if (!g.filling && (nm->uChanged & LVIF_STATE) && ((nm->uNewState & LVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2)) &&
				nm->lParam >= 0 && static_cast<std::size_t>(nm->lParam) < g.rows.size() && !g.rows[static_cast<std::size_t>(nm->lParam)].canMove) {
				return TRUE;
			}
		} else if (nh->code == LVN_ITEMCHANGED) {
			const auto* nm = reinterpret_cast<NMLISTVIEW*>(nh);
			if (!g.filling && (nm->uChanged & LVIF_STATE) && ((nm->uNewState ^ nm->uOldState) & LVIS_STATEIMAGEMASK)) {
				update_buttons();
			}
		} else if (nh->code == LVN_GETINFOTIPW) {
			auto*   tip = reinterpret_cast<NMLVGETINFOTIPW*>(nh);
			LVITEMW it{};
			it.mask = LVIF_PARAM;
			it.iItem = tip->iItem;
			ListView_GetItem(C(IDC_LIST), &it);
			if (it.lParam >= 0 && static_cast<std::size_t>(it.lParam) < g.rows.size()) {
				const Row&         r = g.rows[static_cast<std::size_t>(it.lParam)];
				const std::wstring t = r.path + L"\n" + status_text(r) + L"\nBridge: " + widen(r.res.target.why);
				wcsncpy_s(tip->pszText, tip->cchTextMax, t.c_str(), _TRUNCATE);
			}
		}
		return 0;
	}

	LRESULT CALLBACK wnd_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
	{
		switch (msg) {
		case WM_CREATE:
			g.wnd = w;
			create_controls();
			layout();
			return 0;
		case WM_SIZE:
			layout();
			return 0;
		case WM_GETMINMAXINFO:
			reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = { S(860), S(620) };
			return 0;
		case WM_NOTIFY:
			return on_notify(reinterpret_cast<NMHDR*>(lp));
		case WM_TIMER:
			if (wp == IDT_WAIT && g.waitProc && WaitForSingleObject(g.waitProc, 0) != WAIT_TIMEOUT) {
				start_after_game();
			}
			return 0;
		case WM_COMMAND:
			{
				const int id = LOWORD(wp), code = HIWORD(wp);
				switch (id) {
				case IDC_MO2:
				case IDC_VORTEX:
				case IDC_RAW:
					if (code == BN_CLICKED) {
						const Mode m = id == IDC_MO2 ? Mode::mo2 : id == IDC_VORTEX ? Mode::vortex : Mode::raw;
						if (m != g.mode || g.detected.empty()) {
							set_mode(m);
						}
					}
					break;
				case IDC_DETECT:
					if (code == CBN_SELCHANGE) {
						const auto i = static_cast<int>(SendMessageW(C(IDC_DETECT), CB_GETCURSEL, 0, 0));
						if (i >= 0 && i < static_cast<int>(g.detected.size())) {
							SetWindowTextW(C(IDC_PATH), g.detected[static_cast<std::size_t>(i)].second.c_str());
						}
					}
					break;
				case IDC_GAME:
					if (code == CBN_SELCHANGE && !g.filling) {
						reclassify();
						status(L"Advice updated for Skyrim " + widen(pl::ver_short(chosen_game())) + L".");
					}
					break;
				case IDC_FIND: search_drives(); break;
				case IDC_BROWSE: browse(); break;
				case IDOK:  // Enter in the path box
				case IDC_SCAN: do_scan(); break;
				case IDC_SHOWALL: fill_list(true); break;
				case IDC_TICK: tick_all(true); break;
				case IDC_UNTICK: tick_all(false); break;
				case IDC_APPLY: do_apply(); break;
				case IDC_UNDO: do_undo(); break;
				}
				return 0;
			}
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		}
		return DefWindowProcW(w, msg, wp, lp);
	}
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	INITCOMMONCONTROLSEX icc{};
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
	InitCommonControlsEx(&icc);
	g.inst = inst;
	{
		const HDC dc = GetDC(nullptr);
		g.dpi = GetDeviceCaps(dc, LOGPIXELSY);
		ReleaseDC(nullptr, dc);
	}
	NONCLIENTMETRICSW ncm{};
	ncm.cbSize = sizeof(ncm);
	SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
	g.font = CreateFontIndirectW(&ncm.lfMessageFont);
	g.undoFile = join(known_folder(FOLDERID_LocalAppData), L"SKSE-Bridge-Mover\\moves.tsv");
	g.underUsvfs = GetModuleHandleW(L"usvfs_x64.dll") != nullptr;

	int    argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	std::wstring listPath;
	for (int i = 1; argv && i + 1 < argc; ++i) {
		if (!_wcsicmp(argv[i], L"--from-bridge")) {
			listPath = argv[++i];
		}
	}
	if (argv) {
		LocalFree(argv);
	}

	WNDCLASSEXW wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
	wc.lpszClassName = L"SKSEBridgeMover";
	wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	RegisterClassExW(&wc);
	const std::wstring title = L"SKSE-Bridge Mover " + std::to_wstring(SKB_VERSION_MAJOR) + L"." + std::to_wstring(SKB_VERSION_MINOR) + L"." +
	                           std::to_wstring(SKB_VERSION_PATCH);
	const HWND w = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, S(1180), S(800), nullptr,
		nullptr, inst, nullptr);
	ShowWindow(w, show);
	UpdateWindow(w);

	log(L"SKSE-Bridge Mover: puts each SKSE plugin where it runs for your game version. Data\\SKSE\\Plugins: SKSE loads it. "
	    L"Data\\SKSE\\Plugins\\Legacy: SKSE-Bridge runs it (plugins built for another game version). Nothing changes until you press Apply.");
	fill_games();
	if (g.underUsvfs) {
		log(L"WARNING: this window runs inside Mod Organizer's virtual file system (it was started from MO2 or from the game). Moves "
		    L"made here would not reach the real mod folders. Close it and start SKSE-Bridge-Mover.exe directly, from Explorer.");
	}
	if (!listPath.empty() && read_bridge_list(listPath)) {
		g.detectedGame = g.fb.game;
		g.detectedGameFrom = L"reported by SKSE-Bridge at game start";
		fill_games();
		log(L"Opened by SKSE-Bridge: " + std::to_wstring(g.fb.items.size()) + L" plugin(s) in the wrong folder for Skyrim " +
			widen(pl::ver_short(g.fb.game)) + L". They will be ticked after the scan.");
		choose_source_from_bridge();
		if (g.fb.pid) {
			g.waitProc = OpenProcess(SYNCHRONIZE, FALSE, g.fb.pid);
		}
		if (g.waitProc && WaitForSingleObject(g.waitProc, 0) == WAIT_TIMEOUT) {
			status(L"Waiting for Skyrim to close...");
			update_buttons();
			SetTimer(w, IDT_WAIT, 300, nullptr);
		} else {
			start_after_game();
		}
	} else {
		if (!listPath.empty()) {
			log(L"Could not read " + listPath + L"; continuing without it.");
		}
		set_mode(Mode::mo2);
	}
	update_undo();
	if (g.underUsvfs) {
		status(L"Started inside Mod Organizer's virtual file system: changes are disabled. Start SKSE-Bridge-Mover.exe from Explorer.");
	}

	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
		if (!IsDialogMessageW(w, &msg)) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}
	DeleteObject(g.font);
	CoUninitialize();
	return 0;
}
