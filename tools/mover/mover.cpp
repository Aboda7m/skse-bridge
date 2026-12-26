// SKSE-Bridge Mover: puts SKSE plugin DLLs in the folder that fits the game: Data\SKSE\Plugins (SKSE loads them) or
// Data\SKSE\Plugins\Legacy (SKSE-Bridge hosts them). The decision is the bridge's own (src/placement.cpp), for the game
// version that is found or picked here, in both directions: 1.6 plugins on 1.7, 1.7 plugins on 1.6, 1.6.1170 on 1.6.640.
// Works on Mod Organizer 2 mod folders, Vortex staging folders or the game's Data folder. Every change can be undone.
// Started by SKSE-Bridge with --from-bridge <list>, it waits for the game to close and ticks what the bridge found.
#include "../../src/common.h"
#include "mo2.h"
#include "vfs.h"
#include "ui.h"
#include "../../src/alprobe.h"
#include "../../src/idscan.h"

#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <algorithm>

#include <map>
#include <set>

using namespace bridge;
namespace pl = bridge::placement;
namespace vfs = mover::vfs;
namespace mo2 = mover::mo2;
namespace ui = mover::ui;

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
		IDC_SHOW,
		IDC_TICK,
		IDC_UNTICK,
		IDC_UNDO,
		IDC_APPLY,
		IDC_LOG,
		IDC_LBL_MGR,
		IDC_LBL_DET,
		IDC_LBL_GAME,
		IDC_LBL_PATH,
		IDC_TITLE,
		IDC_SUBTITLE,
		IDC_BANNER,
		IDC_SUMMARY,
		IDC_FILTER,
		IDC_LBL_SHOW,
		IDC_DET_TITLE,
		IDC_DET_BADGE,
		IDC_DET_TEXT,
		IDC_SELINFO,
		IDC_UNDOINFO,
		IDC_LOG_TOGGLE,
		IDC_SETTINGS,
		IDC_COPYLOG,
		IDM_OPEN_FOLDER = 400,
		IDM_COPY_PATH,
		IDM_TOGGLE_TICK,
		IDB_MOVE = 600,  // task dialog buttons
		IDB_UNDO,
		IDT_WAIT = 1,
		IDT_FILTER = 2,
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

	// One physical copy of a plugin DLL. Only the copy the game uses (exposed) is ever moved or ticked.
	struct Row
	{
		std::wstring file, mod, path, built;
		bool         inLegacy{ false };
		std::string  sha256;
		pl::Facts    facts;
		pl::Result   res;
		alprobe::Result probe;           // the plugin's Address Library loader, read from its code
		std::uint32_t   stamp{ 0 };      // PE TimeDateStamp and file size: the file's identity in the observation records
		std::uint64_t   fileSize{ 0 };
		int          copy{ -1 };          // index in g.state.copies
		bool         exposed{ false };    // this is the copy the game uses for its path
		bool         ambiguous{ false };  // which copy is used cannot be told
		bool         twice{ false };      // the plugin is used from both SKSE\Plugins and Legacy
		std::wstring used;                // "yes", "no: overridden by X", "no: mod disabled", "unknown"
		bool         canMove{ false };
		bool         flagged{ false };  // listed by SKSE-Bridge at game start
		bool         ticked{ false };   // ticked for Apply (kept while the list is filtered)
	};

	struct Instance
	{
		std::wstring              path, name, game;
		std::vector<std::wstring> tags;
	};

	struct FromBridge
	{
		bool          on{ false };
		std::uint32_t game{ 0 }, legacyRuntime{ 0 }, skse{ 0 };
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
		bool                    fileLoader{ true };  // [Translate] file_loader
		bool                    force{ false };
		std::wstring            bridgeMod;  // the mod whose SKSE-Bridge.dll the game uses
		bool                    scanned{ false };
		vfs::State              state;          // every plugin DLL copy of the scanned setup
		std::vector<std::wstring> setupProblems;  // while not empty, nothing is moved
		Mode                    scannedMode{ Mode::mo2 };
		std::wstring            scannedPath;
		std::uint32_t           skse{ 0 };  // installed SKSE, packed; 0 = not found (xseMinimum not checked)
		std::wstring            skseFrom;
		bool                    legacyDirOk{ true };
		bool                    underUsvfs{ false };
		FromBridge              fb;
		HANDLE                  waitProc{};
		std::wstring            undoFile;
		bool                    filling{ false };
		// look and layout
		ui::Theme theme;
		ui::Fonts fonts;
		ui::Mode  themeMode{ ui::Mode::dark };  // dark unless the user picked light in Settings (settings.ini)
		std::wstring settingsFile;
		HBRUSH    brWindow{}, brSurface{}, brInput{};
		HWND      tip{};
		std::vector<RECT> cards;    // rounded panels painted behind the controls
		std::vector<std::pair<int, RECT>> inputs;  // frames of the single-line text boxes, by control id
		RECT      segments{};       // track behind the mod-manager choice
		RECT      detailsCard{};
		bool      detailsHasRow{ false };
		RECT      actionBar{};
		RECT      statusBar{};      // strip at the bottom: statusLeft | statusRight | log buttons
		int       statusTextRight{ 0 };
		std::wstring statusLeft, statusRight;
		struct
		{
			bool         on{ false };
			ui::Tone     tone{ ui::Tone::neutral };
			ui::Icon     icon{ ui::Icon::info };
			std::wstring text;
		} banner;
		std::wstring scanError;  // the last scan failed: shown in the banner
		std::wstring doneNote;   // result of the last Apply / Undo, shown until the next scan from the Scan button
		bool         logShown{ true };
		int          sortCol{ -1 };  // -1: natural order (plugin, used copy first, source)
		bool         sortAsc{ true };
		int          selRow{ -1 };  // index in rows of the row shown in the details pane
		std::wstring selPath;       // keeps the selection across refills and scans
	} g;

	int S(int v) { return MulDiv(v, g.dpi, 96); }
	HWND C(int id) { return g.c[id]; }

	void log(const std::wstring& line)
	{
		SendMessageW(C(IDC_LOG), ui::kTextAppend, 0, reinterpret_cast<LPARAM>(line.c_str()));
	}
	void status(const std::wstring& s)
	{
		g.statusLeft = s;
		if (g.wnd) {
			InvalidateRect(g.wnd, &g.statusBar, TRUE);
			UpdateWindow(g.wnd);
		}
	}

	const wchar_t* const kAppTitle = L"SKSE-Bridge Mover";

	// "\n• a\n• b", at most `max` lines; the rest is counted (everything is also in the activity log)
	std::wstring bullets(const std::vector<std::wstring>& v, std::size_t max = 12)
	{
		std::wstring s;
		for (std::size_t i = 0; i < v.size() && i < max; ++i) {
			s += L"\n• " + v[i];
		}
		if (v.size() > max) {
			s += L"\n… and " + std::to_wstring(v.size() - max) + L" more (all are in the activity log)";
		}
		return s;
	}

	int dialog(ui::Dialog d)
	{
		if (d.title.empty()) {
			d.title = kAppTitle;
		}
		return ui::show(g.wnd, d);
	}

	void notify(ui::Icon icon, const std::wstring& instruction, const std::wstring& content, const std::wstring& expanded = {})
	{
		ui::Dialog d;
		d.icon = icon;
		d.instruction = instruction;
		d.content = content;
		d.expanded = expanded;
		d.expandLabel = L"Show details";
		d.collapseLabel = L"Hide details";
		d.ok = true;
		dialog(d);
	}

	std::wstring plural(std::size_t n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); }
	std::wstring pretty_time(std::wstring t)
	{
		std::replace(t.begin(), t.end(), L'T', L' ');
		return t;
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
	// The advice comes from placement::decide: a move is suggested only when SKSE's own rule refuses the plugin, or when the
	// game was seen stopping on it (SKSE-Bridge records what directly loaded plugins do, src/evidence.h). The code analysis of
	// the plugin's Address Library loader (src/alprobe.cpp) is shown as a note only.
	std::vector<evidence::Record> seen_records()
	{
		std::vector<std::uint8_t> b;
		std::string               err;
		if (!read_file(log_dir() + evidence::kFileName, b, err)) {
			return {};
		}
		return evidence::parse(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
	}

	void classify(Row& r, std::uint32_t game)
	{
		static const std::vector<evidence::Record> seen = seen_records();
		using V = alprobe::Verdict;
		const auto          v = r.probe.verdict;
		const std::uint32_t gv = game ? game : pl::pack(1, 7, 104);
		r.res = pl::decide(r.facts, gv, g.legacyRuntime, r.inLegacy, g.force, g.skse,
			v == V::readsV5 ? pl::Loader::readsV5 : v == V::noV5 ? pl::Loader::noV5 : pl::Loader::unknown,
			evidence::observed(evidence::lookup(seen, narrow(r.file), r.stamp, r.fileSize, gv)));
		if (!game) {
			r.res.text = "(game version not picked, 1.7.104 assumed) " + r.res.text;
		}
		// Only the copy the game uses can move, and only when the setup is understood. From the normal folder only what
		// the bridge can run; anything in Legacy can go back. vfs::plan checks the move itself before anything happens.
		// A plugin the advice leaves alone can still be moved by hand when the bridge can run it (it is never ticked).
		r.canMove = r.exposed && !r.ambiguous && g.setupProblems.empty() &&
		            (r.inLegacy || r.res.advice == pl::Advice::toLegacy || (r.res.advice == pl::Advice::ok && r.res.target.translate && r.facts.hasLoad));
		if (game && game < pl::pack(1, 6, 640)) {
			// SKSE-Bridge does not run on this game (1.5.97 and older): no advice, nothing to move.
			const bool plugin = r.res.advice != pl::Advice::none;
			r.res = {};
			r.res.advice = plugin ? pl::Advice::ok : pl::Advice::none;
			r.res.text = "Skyrim " + pl::ver_short(game) + " is not supported by SKSE-Bridge (1.6.640 to 1.7.x): no advice";
			r.canMove = false;
		}
	}

	void layout();

	// A move the placement rules ask for (strong advice, or listed by SKSE-Bridge at game start).
	bool advised(const Row& r)
	{
		return r.flagged || (r.res.strong && (r.res.advice == pl::Advice::toLegacy || r.res.advice == pl::Advice::toPlugins));
	}

	// Ticked after a scan: only what is advised and can be moved safely.
	bool suggested(const Row& r) { return r.canMove && advised(r); }

	// List sections, in display order. Presentation only: the advice itself comes from pl::place().
	enum class Cat
	{
		suggested,  // advised and movable: ticked after a scan
		blocked,    // advised, but this copy cannot be moved here (ambiguous copy or a setup problem)
		problem,    // loaded twice, or cannot run on this game
		unclear,    // offered, never ticked (weak to-Legacy)
		optional,   // works from either folder (weak to-Plugins)
		legacy,     // run by SKSE-Bridge from Legacy
		ok,         // loaded directly by SKSE
		unused,     // not the copy the game uses
		count
	};

	Cat category(const Row& r)
	{
		if (!r.exposed) {
			return Cat::unused;
		}
		if (r.twice) {
			return Cat::problem;
		}
		if (advised(r)) {
			return r.canMove ? Cat::suggested : Cat::blocked;
		}
		switch (r.res.advice) {
		case pl::Advice::unsupported: return Cat::problem;
		case pl::Advice::toLegacy: return Cat::unclear;
		case pl::Advice::toPlugins: return Cat::optional;
		default: return r.inLegacy ? Cat::legacy : Cat::ok;
		}
	}

	struct CatInfo
	{
		const wchar_t* badge;
		const wchar_t* group;
		ui::Tone       tone;
	};
	CatInfo cat_info(Cat c)
	{
		switch (c) {
		case Cat::suggested: return { L"Suggested", L"Suggested changes — ticked for you", ui::Tone::accent };
		case Cat::blocked: return { L"Blocked", L"Blocked — a change is advised, but this copy cannot be moved safely here", ui::Tone::blocked };
		case Cat::problem: return { L"Problem", L"Problems — loaded twice, or cannot run on this game", ui::Tone::error };
		case Cat::unclear: return { L"Unclear", L"Unclear — not ticked: move only if the game stops with an Address Library error", ui::Tone::warn };
		case Cat::optional: return { L"Optional", L"Optional — works from either folder", ui::Tone::neutral };
		case Cat::legacy: return { L"Via SKSE-Bridge", L"Run by SKSE-Bridge from Legacy", ui::Tone::legacy };
		case Cat::ok: return { L"OK", L"Loaded directly by SKSE", ui::Tone::ok };
		default: return { L"Not used", L"Not used by the game — overridden, disabled or unknown copies", ui::Tone::muted };
		}
	}

	std::wstring badge_text(const Row& r)
	{
		const Cat c = category(r);
		if (c == Cat::problem) {
			return r.twice ? L"Loaded twice" : L"Cannot run";
		}
		if (r.exposed && r.res.advice == pl::Advice::none) {
			return L"Not a plugin";
		}
		return cat_info(c).badge;
	}

	std::wstring used_text(const Row& r)
	{
		static const std::wstring over = L"no: overridden by ";
		if (r.exposed) {
			return L"● In use";
		}
		if (r.used.rfind(over, 0) == 0) {
			return L"Overridden by " + r.used.substr(over.size());
		}
		if (r.used == L"no: mod disabled") {
			return L"Mod disabled";
		}
		if (r.used == L"unknown") {
			return L"Unknown — cannot tell";
		}
		return L"Not used";
	}

	std::wstring folder_text(bool inLegacy) { return inLegacy ? L"Legacy" : L"SKSE\\Plugins"; }

	std::wstring change_text(const Row& r)
	{
		const std::wstring dir = r.inLegacy ? L"→ SKSE\\Plugins" : L"→ Legacy";
		if (r.canMove) {
			return dir;
		}
		return r.exposed && advised(r) ? dir + L" (blocked)" : L"";
	}

	std::wstring status_text(const Row& r)
	{
		std::wstring s = widen(r.res.text);
		if (!r.exposed) {
			s = L"[not used by the game: " + r.used + L"] " + s;
		}
		if (r.twice) {
			s = L"[used from both SKSE\\Plugins and Legacy: loaded twice] " + s;
		}
		if (r.flagged) {
			s = L"[found by SKSE-Bridge] " + s;
		}
		return s;
	}

	// Why a row has no tick box (empty when it can move).
	std::wstring move_block_reason(const Row& r)
	{
		if (r.canMove) {
			return L"";
		}
		if (!r.exposed) {
			return r.ambiguous ? L"it cannot be told which copy the game uses (a mod folder the profile does not list, or copies the mod "
			                     L"manager may deploy differently)."
			                   : L"this is not the copy the game uses; only the copy in use is ever moved (the others move along with it).";
		}
		if (!g.setupProblems.empty()) {
			return L"moves are disabled for this setup: " + g.setupProblems.front();
		}
		if (!r.inLegacy && r.res.advice != pl::Advice::toLegacy) {
			return L"no move to Legacy is advised for it, so none is offered.";
		}
		return L"";
	}

	// Show: 0 = needs attention (the old default list), 1 = every plugin the game uses, 2 = every copy (the old "also list
	// fine and unused copies").
	int show_level()
	{
		const auto i = static_cast<int>(SendMessageW(C(IDC_SHOW), CB_GETCURSEL, 0, 0));
		return i < 0 ? 0 : i;
	}

	bool visible(const Row& r)
	{
		const int lvl = show_level();
		bool      v;
		if (!r.exposed) {
			v = lvl >= 2;  // overridden, disabled or unknown copies: only on request
		} else if (r.inLegacy || r.twice || r.flagged) {
			v = true;
		} else {
			v = r.res.advice == pl::Advice::toLegacy || r.res.advice == pl::Advice::unsupported || (lvl >= 1 && r.res.advice != pl::Advice::none);
		}
		if (!v) {
			return false;
		}
		const std::wstring q = lower(trim(text_of(IDC_FILTER)));
		return q.empty() || lower(r.file).find(q) != std::wstring::npos || lower(r.mod).find(q) != std::wstring::npos;
	}

	std::wstring mode_label(Mode m) { return m == Mode::mo2 ? L"Mod Organizer 2" : m == Mode::vortex ? L"Vortex" : L"Game folder"; }

	std::wstring details_text(const Row& r)
	{
		std::wstring s;
		auto         line = [&](const std::wstring& t) { s += t + L"\r\n"; };
		auto         head = [&](const std::wstring& t) {
            if (!s.empty()) {
                s += L"\r\n";
            }
            line(t);
		};
		const auto game = chosen_game();

		head(L"WHICH COPY THE GAME USES");
		const std::wstring key = lower(r.file);
		for (std::size_t i = 0; i < g.state.copies.size(); ++i) {
			const auto&  c = g.state.copies[i];
			std::wstring f;
			bool         lg = false;
			if (!vfs::split_rel(c.rel, f, lg) || lower(f) != key) {
				continue;
			}
			const auto   ex = vfs::exposed(g.state, c.rel);
			const bool   used = !ex.ambiguous && ex.winner == static_cast<int>(i);
			std::wstring why = used                                ? L"USED BY THE GAME"
			                   : ex.ambiguous                      ? L"unknown which copy is used"
			                   : c.status == vfs::Status::disabled ? L"mod disabled"
			                   : ex.winner >= 0 ? L"overridden by " + g.state.sources[g.state.copies[static_cast<std::size_t>(ex.winner)].source].name
			                                    : L"not used";
			line(std::wstring(used ? L"  ✔ " : L"      ") + folder_text(lg) + L"  —  " + g.state.sources[c.source].name + L"  —  " + why +
				 (static_cast<int>(i) == r.copy ? L"   ◀ this row" : L""));
		}
		if (r.twice) {
			line(L"  ⚠ Used from both SKSE\\Plugins and Legacy: SKSE and SKSE-Bridge both load it.");
		}

		head(L"ASSESSMENT FOR SKYRIM " + (game ? widen(pl::ver_short(game)) : std::wstring(L"1.7.104 (ASSUMED: NO VERSION PICKED)")));
		line(L"  " + widen(r.res.text));
		line(std::wstring(L"  SKSE loads it directly: ") + (r.res.skseLoads ? L"yes" : L"no"));
		if (!r.res.target.why.empty()) {
			line(L"  SKSE-Bridge: " + widen(r.res.target.why));
		}
		if (r.flagged) {
			line(L"  Listed by SKSE-Bridge when the game started.");
		}

		head(L"ADDRESS LIBRARY LOADER (CODE ANALYSIS)");
		{
			std::wstring fm;
			for (const int v : r.probe.formats) {
				fm += (fm.empty() ? L"" : L", ") + std::to_wstring(v);
			}
			line(L"  " + widen(alprobe::verdict_name(r.probe.verdict)) + L": " + widen(r.probe.why) + L".");
			if (r.probe.checkRva) {
				wchar_t b2[96];
				swprintf(b2, std::size(b2), L"  Format check at RVA 0x%X; values it compares with: %ls", r.probe.checkRva, fm.empty() ? L"none" : fm.c_str());
				line(b2);
			}
			line(L"  The 1.7 library is format 5; 1.6 used format 2. A loader that never accepts 5 cannot run on 1.7 by itself.");
		}

		head(L"CHANGE");
		if (r.canMove) {
			const std::wstring to = r.inLegacy ? L"back to SKSE\\Plugins (SKSE loads it)" : L"to Legacy (SKSE-Bridge runs it)";
			line(r.ticked ? L"  Ticked: Apply moves it " + to + L"."
			              : L"  Not ticked. It can be moved " + to + L"; tick it to include it in Apply.");
			if (category(r) == Cat::unclear) {
				line(L"  Unclear: nothing shows it needs to move. Move it only if the game stops with an Address Library error.");
			}
		} else {
			const auto why = move_block_reason(r);
			line(why.empty() ? L"  No change is offered." : L"  Cannot be moved here: " + why);
		}

		head(L"THIS COPY");
		line(L"  Source: " + r.mod);
		line(L"  Folder: " + folder_text(r.inLegacy));
		line(L"  Path: " + r.path);
		line(L"  Used by the game: " + r.used);

		head(L"FILE");
		line(L"  Built: " + r.built + L"    SHA-256: " + widen(r.sha256.substr(0, 16)) + (r.sha256.size() > 16 ? L"…" : L""));
		const auto& f = r.facts;
		wchar_t     b[160];
		swprintf(b, std::size(b), L"  Version independence: 0x%X / 0x%X (Address Library: %ls, V5 flag: %ls)", f.versionIndependence,
			f.versionIndependenceEx, (f.versionIndependence & 1u) ? L"yes" : L"no", (f.versionIndependenceEx & 2u) ? L"yes" : L"no");
		line(b);
		line(L"  CommonLib: " + widen(f.lineage) + (f.ngImports ? L", NG loader imports" : L"") + (f.iddbShared ? L", shared IDDB" : L"") +
			 L"; markers: " + (f.newRel ? L"REL/IDDB.h " : L"") + (f.oldRel ? L"REL/Relocation.h" : L"") +
			 (!f.newRel && !f.oldRel ? L"none" : L""));
		std::wstring listed;
		std::set<std::uint32_t> seenV;
		for (const auto v : f.compatibleVersions) {
			if (v && v != pl::pack(1, 0, 0) && seenV.insert(v).second) {  // 1.0.0 = an empty slot some builds fill
				listed += (listed.empty() ? L"" : L", ") + widen(pl::ver_short(v));
			}
		}
		if (!listed.empty()) {
			line(L"  Game versions it lists: " + listed);
		}
		if (f.xseMinimum) {
			line(L"  Minimum SKSE: " + widen(pl::ver_short(f.xseMinimum)));
		}
		return s;
	}

	void layout();

	void update_details()
	{
		const bool has = g.selRow >= 0 && static_cast<std::size_t>(g.selRow) < g.rows.size();
		if (has != g.detailsHasRow) {
			g.detailsHasRow = has;
			layout();
		}
		if (!has) {
			SetWindowTextW(C(IDC_DET_TITLE), L"Details");
			ShowWindow(C(IDC_DET_BADGE), SW_HIDE);
			SetWindowTextW(C(IDC_DET_TEXT),
				g.scanned ? L"Select a plugin in the list to see every copy of it, which one the game uses, and why it is or is not moved."
				          : L"Pick your mod manager and folder above, then press Scan.\r\n\r\nScanning only reads files. Nothing changes on disk "
				            L"until you press Apply and confirm.");
			return;
		}
		const Row& r = g.rows[static_cast<std::size_t>(g.selRow)];
		SetWindowTextW(C(IDC_DET_TITLE), r.file.c_str());
		SetWindowTextW(C(IDC_DET_BADGE), badge_text(r).c_str());
		ShowWindow(C(IDC_DET_BADGE), SW_SHOW);
		InvalidateRect(C(IDC_DET_BADGE), nullptr, TRUE);
		SetWindowTextW(C(IDC_DET_TEXT), details_text(r).c_str());
	}

	void update_buttons()
	{
		std::size_t n = 0, toL = 0, toP = 0, unclear = 0, hidden = 0;
		for (const auto& r : g.rows) {
			if (!r.ticked || !r.canMove) {
				continue;
			}
			++n;
			++(r.inLegacy ? toP : toL);
			unclear += category(r) == Cat::unclear;
			hidden += !visible(r);
		}
		const bool waiting = g.waitProc != nullptr;
		EnableWindow(C(IDC_APPLY), n > 0 && !g.underUsvfs && !waiting && g.setupProblems.empty());
		const std::wstring label = n ? L"Apply " + plural(n, L"change", L"changes") + L"…" : std::wstring(L"Apply changes…");
		SetWindowTextW(C(IDC_APPLY), label.c_str());
		InvalidateRect(C(IDC_APPLY), nullptr, FALSE);

		std::wstring s;
		if (!g.scanned) {
			s = L"Not scanned yet.";
		} else if (!n) {
			s = L"Nothing ticked.";
		} else {
			s = std::to_wstring(n) + L" ticked: ";
			if (toL) {
				s += std::to_wstring(toL) + L" to Legacy";
			}
			if (toP) {
				s += std::wstring(toL ? L", " : L"") + std::to_wstring(toP) + L" back to SKSE\\Plugins";
			}
			if (unclear) {
				s += L"  •  " + std::to_wstring(unclear) + L" unclear";
			}
			if (hidden) {
				s += L"  •  " + std::to_wstring(hidden) + L" hidden by the filter";
			}
		}
		if (g.scanned && !g.setupProblems.empty()) {
			s += L"  —  moves are disabled for this setup";
		}
		SetWindowTextW(C(IDC_SELINFO), s.c_str());
	}

	void update_banner()
	{
		struct Msg
		{
			int          rank;
			ui::Tone     tone;
			ui::Icon     icon;
			std::wstring text;
		};
		std::vector<Msg> m;
		if (g.underUsvfs) {
			m.push_back({ 0, ui::Tone::error, ui::Icon::error,
				L"Started inside Mod Organizer's virtual file system: changes are disabled here. Close this window and start "
				L"SKSE-Bridge-Mover.exe from Explorer." });
		}
		if (!g.scanError.empty()) {
			m.push_back({ 0, ui::Tone::error, ui::Icon::error, L"Scan failed: " + g.scanError });
		}
		if (g.scanned && !g.setupProblems.empty()) {
			m.push_back({ 0, ui::Tone::error, ui::Icon::error,
				L"Moves are disabled for this setup: " + g.setupProblems.front() +
					(g.setupProblems.size() > 1 ? L" (and " + plural(g.setupProblems.size() - 1, L"more problem", L"more problems") + L" in the activity log)"
					                            : L"") });
		}
		if (g.waitProc) {
			m.push_back({ 1, ui::Tone::accent, ui::Icon::info,
				L"Waiting for Skyrim to close. The setup is scanned afterwards and the plugins SKSE-Bridge reported are ticked." });
		}
		if (!g.doneNote.empty()) {
			m.push_back({ 2, ui::Tone::ok, ui::Icon::info, g.doneNote });
		}
		if (g.scanned) {
			if (g.bridgeMod.empty()) {
				m.push_back({ 1, ui::Tone::warn, ui::Icon::warning,
					L"No SKSE-Bridge.dll is used by the game in this setup. Plugins in Legacy do not load without it." });
			}
			if (const auto tw = vfs::loaded_twice(g.state).size()) {
				m.push_back({ 1, ui::Tone::warn, ui::Icon::warning,
					plural(tw, L"plugin is", L"plugins are") + L" used from both SKSE\\Plugins and Legacy: SKSE and SKSE-Bridge both load " +
						(tw == 1 ? L"it" : L"them") + L" (see Problems)." });
			}
			if (chosen_game() && chosen_game() < pl::pack(1, 6, 640)) {
				m.push_back({ 0, ui::Tone::error, ui::Icon::error,
					L"Skyrim " + widen(pl::ver_short(chosen_game())) + L" is not supported by SKSE-Bridge (1.6.640 to 1.7.x). The Mover gives "
					L"no advice for it and moves nothing." });
			}
			if (!chosen_game()) {
				m.push_back({ 1, ui::Tone::warn, ui::Icon::warning,
					L"Pick the game version you play (top right): the advice depends on it. 1.7.104 is assumed until then." });
			}
		}
		std::stable_sort(m.begin(), m.end(), [](const Msg& a, const Msg& b) { return a.rank < b.rank; });
		g.banner.on = !m.empty();
		if (g.banner.on) {
			g.banner.tone = m.front().tone;
			g.banner.icon = m.front().icon;
			g.banner.text = m.front().text;
			for (std::size_t i = 1; i < m.size() && i < 3; ++i) {
				g.banner.text += L"\n" + m[i].text;
			}
			if (m.size() > 3) {
				g.banner.text += L"\n(" + plural(m.size() - 3, L"more message", L"more messages") + L" in the activity log)";
			}
			SetWindowTextW(C(IDC_BANNER), g.banner.text.c_str());
		}
		ShowWindow(C(IDC_BANNER), g.banner.on ? SW_SHOW : SW_HIDE);
		layout();
		InvalidateRect(C(IDC_BANNER), nullptr, TRUE);
	}

	void update_summary()
	{
		std::wstring s;
		if (!g.scanned) {
			s = L"Not scanned yet. Scanning only reads files.";
		} else {
			std::size_t unused = 0, attention = 0;
			for (const auto& r : g.rows) {
				const Cat c = category(r);
				unused += c == Cat::unused;
				attention += c == Cat::suggested || c == Cat::blocked || c == Cat::problem || c == Cat::unclear;
			}
			s = mode_label(g.scannedMode) + L"  •  " + plural(g.rows.size(), L"plugin DLL copy", L"plugin DLL copies") + L" (" +
			    std::to_wstring(unused) + L" not used by the game)  •  " + std::to_wstring(attention) + L" need attention  •  " + g.scannedPath;
		}
		SetWindowTextW(C(IDC_SUMMARY), s.c_str());
		const auto         game = chosen_game();
		const std::wstring right = L"Skyrim " + (game ? widen(pl::ver_short(game)) : std::wstring(L"(not picked)")) + L"   •   SKSE " +
		                           (g.skse ? widen(pl::ver_short(g.skse)) : std::wstring(L"not found")) + L"   •   legacy_runtime " +
		                           widen(pl::ver_short(g.legacyRuntime));
		g.statusRight = right;
		InvalidateRect(g.wnd, &g.statusBar, TRUE);
	}

	int compare_rows(const Row& a, const Row& b, int col)
	{
		auto cmp = [](const std::wstring& x, const std::wstring& y) { return lower(x).compare(lower(y)); };
		switch (col) {
		case 0: return static_cast<int>(category(a)) - static_cast<int>(category(b));
		case 1: return cmp(a.file, b.file);
		case 2: return cmp(used_text(a), used_text(b));
		case 3: return static_cast<int>(a.inLegacy) - static_cast<int>(b.inLegacy);
		case 4: return cmp(change_text(a), change_text(b));
		case 5: return cmp(a.mod, b.mod);
		case 6: return cmp(a.built, b.built);
		case 7: return cmp(widen(a.res.text), widen(b.res.text));
		}
		return 0;
	}

	void fill_list()
	{
		g.filling = true;
		std::vector<std::size_t> order;
		std::size_t              counts[static_cast<int>(Cat::count)]{};
		for (std::size_t i = 0; i < g.rows.size(); ++i) {
			if (visible(g.rows[i])) {
				order.push_back(i);
				++counts[static_cast<int>(category(g.rows[i]))];
			}
		}
		if (g.sortCol >= 0) {
			std::stable_sort(order.begin(), order.end(), [](std::size_t a, std::size_t b) {
				const int c = compare_rows(g.rows[a], g.rows[b], g.sortCol);
				return g.sortAsc ? c < 0 : c > 0;
			});
		}
		ui::ListData d;
		for (int k = 0; k < static_cast<int>(Cat::count); ++k) {
			if (counts[k]) {
				d.groups.push_back({ k + 1, std::wstring(cat_info(static_cast<Cat>(k)).group) + L"   (" + std::to_wstring(counts[k]) + L")",
					cat_info(static_cast<Cat>(k)).tone });
			}
		}
		g.selRow = -1;
		for (const auto i : order) {
			const Row&   r = g.rows[i];
			const Cat    c = category(r);
			const bool   moving = r.ticked && r.canMove;
			ui::ListItem it;
			it.param = static_cast<LPARAM>(i);
			it.group = static_cast<int>(c) + 1;
			it.canCheck = r.canMove;
			it.checked = r.ticked;
			it.dim = c == Cat::unused;
			const auto cell = [](std::wstring text, ui::Tone tone = ui::Tone::neutral, bool colored = false, bool pill = false, bool bold = false,
								  bool dot = false) { return ui::ListCell{ std::move(text), tone, colored, pill, bold, dot }; };
			it.cells = { cell(badge_text(r), cat_info(c).tone, false, true),
				cell(r.file, ui::Tone::neutral, false, false, r.exposed),
				cell(r.exposed ? std::wstring(L"In use") : used_text(r), r.exposed ? ui::Tone::ok : ui::Tone::muted, true, false, false, r.exposed),
				cell(folder_text(r.inLegacy)),
				cell(change_text(r), moving ? ui::Tone::accent : ui::Tone::muted, true, false, moving),
				cell(r.mod, ui::Tone::muted, true),
				cell(r.built, ui::Tone::muted, true) };
			it.note = status_text(r);
			if (!g.selPath.empty() && lower(r.path) == lower(g.selPath)) {
				d.selected = it.param;
				g.selRow = static_cast<int>(i);
			}
			d.items.push_back(std::move(it));
		}
		d.empty = !g.scanned       ? L"Pick your setup above and press Scan."
		          : g.rows.empty() ? L"No SKSE plugin DLLs were found in this setup."
		                           : L"Nothing to show here. Choose \"All plugins the game uses\" under Show, or clear the filter.";
		d.sortCol = g.sortCol;
		d.sortAsc = g.sortAsc;
		ui::list_set(C(IDC_LIST), std::move(d));
		g.filling = false;
		update_details();
		update_buttons();
	}

	void reclassify()
	{
		const auto game = chosen_game();
		for (auto& r : g.rows) {
			classify(r, game);
			r.ticked = suggested(r);
		}
		fill_list();
		update_summary();
		update_banner();
	}

	// ---------------------------------------------------------------- scanning
	bool read_text(const std::wstring& path, std::wstring& out)
	{
		std::vector<std::uint8_t> b;
		std::string               err;
		if (!read_file(path, b, err)) {
			return false;
		}
		out = widen(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
		return true;
	}

	struct Mo2Setup
	{
		std::wstring ini;
		mo2::Config  cfg;
	};

	// The ModOrganizer.ini for a picked folder: the instance folder itself, the parent of a "mods" folder, or a detected
	// instance whose mod_directory is the picked folder (global instances keep their ini under LocalAppData).
	bool find_mo2(const std::wstring& input, Mo2Setup& s)
	{
		const std::wstring        p = no_slash(input);
		std::vector<std::wstring> inis{ join(p, L"ModOrganizer.ini") };
		if (lower(leaf_of(p)) == L"mods") {
			inis.push_back(join(parent_of(p), L"ModOrganizer.ini"));
		}
		for (const auto& ini : inis) {
			std::wstring text;
			if (is_file(ini) && read_text(ini, text)) {
				s.ini = ini;
				s.cfg = mo2::parse_config(text, parent_of(ini));
				return true;
			}
		}
		for (const auto& [k, inst] : g.mo2) {
			const auto   ini = join(inst.path, L"ModOrganizer.ini");
			std::wstring text;
			if (!read_text(ini, text)) {
				continue;
			}
			const auto cfg = mo2::parse_config(text, inst.path);
			if (lower(cfg.mods) == lower(p)) {
				s.ini = ini;
				s.cfg = cfg;
				return true;
			}
		}
		return false;
	}

	bool same_file(const std::wstring& a, const std::wstring& b)
	{
		auto id = [](const std::wstring& p, BY_HANDLE_FILE_INFORMATION& fi) {
			const HANDLE h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (h == INVALID_HANDLE_VALUE) {
				return false;
			}
			const BOOL ok = GetFileInformationByHandle(h, &fi);
			CloseHandle(h);
			return ok != FALSE;
		};
		BY_HANDLE_FILE_INFORMATION x{}, y{};
		return id(a, x) && id(b, y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber && x.nFileIndexHigh == y.nFileIndexHigh &&
		       x.nFileIndexLow == y.nFileIndexLow;
	}

	bool ends_with_dll(const std::wstring& f)
	{
		const auto l = lower(f);
		return l.size() > 4 && l.compare(l.size() - 4, 4, L".dll") == 0;  // not X.dll.mohidden (MO2's hidden files)
	}

	// Plugin DLLs of one source (SKSE\Plugins and SKSE\Plugins\Legacy) into `st`, LegacyHost.ini into `ini`.
	void add_copies(vfs::State& st, vfs::State& ini, std::size_t src, vfs::Status status, long long prio)
	{
		const auto& root = st.sources[src].root;
		for (int pass = 0; pass < 2; ++pass) {
			const std::wstring sub = pass ? L"SKSE\\Plugins\\Legacy" : L"SKSE\\Plugins";
			for (const auto& f : list_dir(join(root, sub), false, L"*.dll")) {
				if (ends_with_dll(f)) {
					st.copies.push_back({ src, sub + L"\\" + f, status, prio });
				}
			}
		}
		if (is_file(join(root, L"SKSE\\Plugins\\LegacyHost.ini"))) {
			ini.copies.push_back({ src, L"SKSE\\Plugins\\LegacyHost.ini", status, prio });
		}
	}

	// MO2 mode: the source name of the game's own Data folder (the bottom layer of MO2's virtual Data folder)
	const wchar_t* const kGameDataSource = L"(game Data folder)";

	struct Setup
	{
		vfs::State                state;
		vfs::State                ini;  // LegacyHost.ini copies, same sources
		std::wstring              gameDir, gameFrom;
		std::vector<std::wstring> problems;  // moves are refused while any is present
		std::vector<std::wstring> notes;
	};

	bool build_mo2(const std::wstring& input, Setup& su, std::wstring& error)
	{
		Mo2Setup m;
		if (!find_mo2(input, m)) {
			error = L"No ModOrganizer.ini found for that folder. Pick the MO2 instance folder (the one with ModOrganizer.ini).";
			return false;
		}
		const auto& c = m.cfg;
		su.notes.push_back(L"MO2: " + m.ini + L"; mods " + c.mods + L"; overwrite " + c.overwrite + L"; profiles " + c.profiles);
		if (!is_dir(c.mods)) {
			error = L"The mods folder from ModOrganizer.ini does not exist: " + c.mods;
			return false;
		}
		if (!c.gameName.empty() && lower(c.gameName).find(L"skyrim special") == std::wstring::npos) {
			su.problems.push_back(L"This MO2 instance is for " + c.gameName + L", not Skyrim Special Edition.");
		}
		std::wstring profile = c.profile;
		if (profile.empty()) {
			const auto dirs = list_dir(c.profiles, true);
			if (dirs.size() == 1) {
				profile = dirs.front();
				su.notes.push_back(L"ModOrganizer.ini names no profile; using the only one, " + profile + L".");
			} else {
				su.problems.push_back(L"ModOrganizer.ini names no selected profile, so it cannot be told which mods are enabled.");
			}
		}
		std::vector<mo2::Entry> entries;
		if (!profile.empty()) {
			const std::wstring list = join(join(c.profiles, profile), L"modlist.txt");
			std::wstring       text;
			if (read_text(list, text)) {
				entries = mo2::parse_modlist(text);
				su.notes.push_back(L"Profile " + profile + L": " + list + L" (" + std::to_wstring(entries.size()) + L" entries).");
			} else {
				su.problems.push_back(L"The profile's mod list was not found: " + list);
			}
		}
		std::set<std::wstring> listed;
		const long long        n = static_cast<long long>(entries.size());
		for (long long i = 0; i < n; ++i) {
			const auto& e = entries[static_cast<std::size_t>(i)];
			if (e.foreign) {
				continue;
			}
			listed.insert(lower(e.name));
			const std::wstring root = join(c.mods, e.name);
			if (!is_dir(root)) {
				continue;
			}
			su.state.sources.push_back({ e.name, root });
			su.ini.sources = su.state.sources;
			add_copies(su.state, su.ini, su.state.sources.size() - 1, e.enabled ? vfs::Status::enabled : vfs::Status::disabled, n - i);
		}
		std::size_t unlisted = 0;
		for (const auto& d : list_dir(c.mods, true)) {
			if (listed.count(lower(d))) {
				continue;
			}
			su.state.sources.push_back({ d, join(c.mods, d) });
			su.ini.sources = su.state.sources;
			const auto before = su.state.copies.size();
			add_copies(su.state, su.ini, su.state.sources.size() - 1, vfs::Status::unknown, 0);
			unlisted += su.state.copies.size() > before;
		}
		if (unlisted) {
			su.notes.push_back(std::to_wstring(unlisted) + L" mod folder(s) with plugin DLLs are not in the profile's mod list: their DLLs are "
			                                               L"treated as unknown, and nothing with the same name is moved.");
		}
		// MO2's virtual Data folder is layered on the real one: files in the game's own Data folder are seen unless a mod
		// has the same path. Without them a move could uncover an older copy there, or miss a plugin served twice.
		const std::wstring gameData = c.gamePath.empty() ? std::wstring() : join(c.gamePath, L"Data");
		if (gameData.empty() || !is_dir(gameData)) {
			su.problems.push_back(L"The game folder from ModOrganizer.ini (gamePath) was not found, so DLLs in the game's own Data folder, which MO2 "
			                      L"also serves, cannot be checked.");
		} else {
			su.state.sources.push_back({ kGameDataSource, gameData });
			su.ini.sources = su.state.sources;
			add_copies(su.state, su.ini, su.state.sources.size() - 1, vfs::Status::enabled, -1);  // below every mod
		}
		if (is_dir(c.overwrite)) {
			su.state.sources.push_back({ L"(overwrite)", c.overwrite });
			su.ini.sources = su.state.sources;
			add_copies(su.state, su.ini, su.state.sources.size() - 1, vfs::Status::enabled, n + 1);
		}
		su.gameDir = c.gamePath;
		su.gameFrom = L"ModOrganizer.ini gamePath";
		return true;
	}

	bool build_raw(const std::wstring& input, Setup& su, std::wstring& error)
	{
		std::wstring root;
		for (const auto& cand : { join(input, L"Data"), input }) {
			if (is_dir(join(cand, L"SKSE\\Plugins"))) {
				root = cand;
				break;
			}
		}
		if (root.empty()) {
			error = L"No Data\\SKSE\\Plugins folder found there. Pick your Skyrim Special Edition folder.";
			return false;
		}
		su.state.sources.push_back({ L"(Skyrim Data folder)", root });
		su.ini.sources = su.state.sources;
		add_copies(su.state, su.ini, 0, vfs::Status::enabled, 0);
		if (!list_dir(root, false, L"vortex.deployment*").empty()) {
			su.problems.push_back(L"This Data folder is deployed by Vortex (vortex.deployment file found): use Vortex mode, or Vortex's next "
			                      L"deployment would undo or duplicate the moves.");
		}
		su.gameDir = lower(leaf_of(root)) == L"data" ? parent_of(root) : input;
		su.gameFrom = L"game folder";
		return true;
	}

	bool build_vortex(const std::wstring& input, Setup& su, std::wstring& error)
	{
		const auto mods = list_dir(input, true);
		if (mods.empty()) {
			error = L"No mod folders in there. Pick Vortex's staging folder for Skyrim SE.";
			return false;
		}
		std::wstring gameDir = g.fb.on ? no_slash(g.fb.gameDir) : std::wstring();
		if (gameDir.empty()) {
			const auto dirs = skyrim_dirs();
			gameDir = dirs.empty() ? std::wstring() : dirs.front();
		}
		const std::wstring data = join(gameDir, L"Data");
		// Which copy is deployed is read from the game's Data folder (Vortex deploys hard links or symlinks to the staging
		// files). Any other copy may be deployed after the next deployment, so it makes the path ambiguous.
		for (const auto& m : mods) {
			su.state.sources.push_back({ m, join(input, m) });
			su.ini.sources = su.state.sources;
			add_copies(su.state, su.ini, su.state.sources.size() - 1, vfs::Status::unknown, 0);
		}
		if (gameDir.empty() || !is_dir(data)) {
			su.problems.push_back(L"The game folder was not found, so it cannot be told which copies Vortex deployed.");
		} else {
			std::set<std::wstring> matched;
			for (auto* st : { &su.state, &su.ini }) {
				for (auto& c : st->copies) {
					if (same_file(vfs::physical(*st, c), join(data, c.rel))) {
						c.status = vfs::Status::enabled;
						c.priority = 1;
						matched.insert(lower(c.rel));
					}
				}
			}
			su.state.sources.push_back({ L"(game Data folder, not from this staging folder)", data });
			su.ini.sources = su.state.sources;
			vfs::State dataSt, dataIni;
			dataSt.sources = su.state.sources;
			add_copies(dataSt, dataIni, su.state.sources.size() - 1, vfs::Status::unknown, 0);
			for (const auto& c : dataSt.copies) {
				if (!matched.count(lower(c.rel))) {
					su.state.copies.push_back(c);  // in Data but not from this staging folder: ambiguous
				}
			}
			su.notes.push_back(L"Vortex: a plugin is moved only when its single copy in the staging folder is the deployed one. Deploy in Vortex "
			                   L"afterwards.");
		}
		su.gameDir = gameDir;
		su.gameFrom = g.fb.on ? L"reported by SKSE-Bridge" : L"Steam install";
		return true;
	}

	bool build_setup(Mode mode, const std::wstring& input, Setup& su, std::wstring& error)
	{
		switch (mode) {
		case Mode::mo2: return build_mo2(input, su, error);
		case Mode::vortex: return build_vortex(input, su, error);
		case Mode::raw: return build_raw(input, su, error);
		}
		return false;
	}

	// Detects a stale scan: the copies, their state and priority.
	std::wstring fingerprint(const vfs::State& s)
	{
		std::vector<std::wstring> v;
		for (const auto& c : s.copies) {
			v.push_back(lower(vfs::physical(s, c)) + L"|" + std::to_wstring(static_cast<int>(c.status)) + L"|" + std::to_wstring(c.priority));
		}
		std::sort(v.begin(), v.end());
		std::wstring out;
		for (const auto& x : v) {
			out += x + L"\n";
		}
		return out;
	}

	// SKSE's own version, from skse64_<game version>.dll in the game folder: its file version 0.2.3.1 is SKSE 2.3.1, packed
	// as SKSE packs it (major << 24 | minor << 16 | build << 4).
	std::uint32_t skse_version_in(const std::wstring& gameDir, std::uint32_t game, std::wstring& from)
	{
		std::vector<std::wstring> cands;
		if (game) {
			const std::wstring v = widen(pl::ver_short(game));
			std::wstring       u = v;
			std::replace(u.begin(), u.end(), L'.', L'_');
			cands.push_back(join(gameDir, L"skse64_" + u + L".dll"));
		}
		const auto any = list_dir(gameDir, false, L"skse64_*.dll");
		if (any.size() == 1) {
			cands.push_back(join(gameDir, any.front()));
		}
		for (const auto& c : cands) {
			DWORD h = 0;
			const DWORD size = c.empty() ? 0 : GetFileVersionInfoSizeW(c.c_str(), &h);
			if (!size) {
				continue;
			}
			std::vector<std::uint8_t> b(size);
			VS_FIXEDFILEINFO*         fi = nullptr;
			UINT                      len = 0;
			if (GetFileVersionInfoW(c.c_str(), 0, size, b.data()) && VerQueryValueW(b.data(), L"\\", reinterpret_cast<void**>(&fi), &len) && fi) {
				from = c;
				return pl::pack(LOWORD(fi->dwFileVersionMS), HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
			}
		}
		return 0;
	}

	void apply_bridge_ini(const Setup& su)
	{
		g.legacyRuntime = pl::pack(1, 6, 1170);
		g.force = false;
		g.fileLoader = true;
		g.legacyDirOk = true;
		const auto ex = vfs::exposed(su.ini, L"SKSE\\Plugins\\LegacyHost.ini");
		if (ex.ambiguous) {
			log(L"NOTE: it cannot be told which LegacyHost.ini the game uses; SKSE-Bridge's defaults are assumed.");
			return;
		}
		if (ex.winner < 0) {
			return;
		}
		const std::wstring ini = vfs::physical(su.ini, su.ini.copies[static_cast<std::size_t>(ex.winner)]);
		wchar_t            buf[512]{};
		GetPrivateProfileStringW(L"Translate", L"legacy_runtime", L"1.6.1170.0", buf, static_cast<DWORD>(std::size(buf)), ini.c_str());
		Version v;
		if (Version::parse(buf, v)) {
			g.legacyRuntime = v.pack();
		}
		g.force = GetPrivateProfileIntW(L"Translate", L"force", 0, ini.c_str()) != 0;
		g.fileLoader = GetPrivateProfileIntW(L"Translate", L"file_loader", 1, ini.c_str()) != 0;
		GetPrivateProfileStringW(L"General", L"legacy_dir", L"Data\\SKSE\\Plugins\\Legacy", buf, static_cast<DWORD>(std::size(buf)), ini.c_str());
		std::wstring dir = trim(buf);
		std::replace(dir.begin(), dir.end(), L'/', L'\\');
		g.legacyDirOk = lower(no_slash(dir)) == L"data\\skse\\plugins\\legacy";
		log(L"LegacyHost.ini used by the game: " + ini + L" (legacy_runtime " + widen(pl::ver_short(g.legacyRuntime)) + L")");
	}

	void build_rows()
	{
		g.rows.clear();
		const auto twice = vfs::loaded_twice(g.state);
		const auto game = chosen_game();
		for (std::size_t i = 0; i < g.state.copies.size(); ++i) {
			const auto&  c = g.state.copies[i];
			std::wstring file;
			bool         lg = false;
			if (!vfs::split_rel(c.rel, file, lg)) {
				continue;
			}
			Row r;
			r.copy = static_cast<int>(i);
			r.file = file;
			r.inLegacy = lg;
			r.mod = g.state.sources[c.source].name;
			r.path = vfs::physical(g.state, c);
			const auto ex = vfs::exposed(g.state, c.rel);
			r.ambiguous = ex.ambiguous;
			r.exposed = !ex.ambiguous && ex.winner == static_cast<int>(i);
			if (r.exposed) {
				r.used = L"yes";
			} else if (ex.ambiguous) {
				r.used = L"unknown";
			} else if (c.status == vfs::Status::disabled) {
				r.used = L"no: mod disabled";
			} else if (ex.winner >= 0) {
				r.used = L"no: overridden by " + g.state.sources[g.state.copies[static_cast<std::size_t>(ex.winner)].source].name;
			} else {
				r.used = L"no";
			}
			r.twice = std::find(twice.begin(), twice.end(), lower(file)) != twice.end();
			const PeReport rep = inspect_pe(r.path);
			r.sha256 = rep.sha256;
			r.facts = facts_of(rep, file);
			r.facts.ownReader = r.facts.ownReader && g.fileLoader;
			r.built = build_date(rep.timeDateStamp);
			r.stamp = rep.timeDateStamp;
			r.fileSize = rep.fileSize;
			{
				std::vector<std::uint8_t> bytes;
				std::string               err;
				idscan::Image             img;
				if (read_file(r.path, bytes, err) && idscan::parse(bytes, img)) {
					r.probe = alprobe::probe(img);
				}
			}
			classify(r, game);
			if (!r.inLegacy && (r.res.advice == pl::Advice::none || r.facts.isBridge)) {
				continue;  // not an SKSE plugin, or SKSE-Bridge itself where it belongs
			}
			g.rows.push_back(std::move(r));
		}
		std::sort(g.rows.begin(), g.rows.end(), [](const Row& a, const Row& b) {
			if (lower(a.file) != lower(b.file)) {
				return lower(a.file) < lower(b.file);
			}
			return a.exposed != b.exposed ? a.exposed : lower(a.mod) < lower(b.mod);
		});
	}

	void mark_flagged()
	{
		for (auto& r : g.rows) {
			r.flagged = false;
			if (!g.fb.on || !r.exposed) {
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
			g.scanError = p.empty() ? L"no folder is selected. Pick one with Browse, or a detected one." : L"the folder does not exist: " + p;
			status(L"That folder does not exist. Pick one with Browse.");
			update_banner();
			return;
		}
		SetCursor(LoadCursorW(nullptr, IDC_WAIT));
		Setup        su;
		std::wstring error;
		if (!build_setup(g.mode, p, su, error)) {
			SetCursor(LoadCursorW(nullptr, IDC_ARROW));
			status(error);
			log(error);
			g.scanError = error;
			update_banner();
			return;
		}
		g.scanError.clear();
		g.state = su.state;
		g.setupProblems = su.problems;
		g.scannedMode = g.mode;
		g.scannedPath = p;
		for (const auto& n : su.notes) {
			log(n);
		}
		for (const auto& pr : su.problems) {
			log(L"PROBLEM: " + pr + L" Nothing can be moved until this is solved.");
		}
		set_detected_game(su.gameDir, su.gameFrom);
		apply_bridge_ini(su);
		if (!g.legacyDirOk) {
			g.setupProblems.push_back(L"LegacyHost.ini sets a different legacy_dir; the Mover only handles Data\\SKSE\\Plugins\\Legacy.");
			log(L"PROBLEM: " + g.setupProblems.back());
		}
		if (g.fb.on && g.fb.skse) {
			g.skse = g.fb.skse;
			g.skseFrom = L"reported by SKSE-Bridge";
		} else {
			g.skse = skse_version_in(su.gameDir, chosen_game(), g.skseFrom);
		}
		log(g.skse ? L"SKSE " + widen(pl::ver_short(g.skse)) + L" (" + g.skseFrom + L")"
		           : L"SKSE version not found in the game folder: plugins' minimum SKSE versions are not checked.");
		if (g.mode == Mode::mo2 && !pids_named(L"ModOrganizer.exe").empty()) {
			log(L"NOTE: Mod Organizer is running. After changes, press F5 in MO2 to refresh.");
		}
		if (g.mode == Mode::vortex && !pids_named(L"Vortex.exe").empty()) {
			log(L"NOTE: Vortex is running. Deploy again in Vortex after changes.");
		}
		build_rows();
		g.scanned = true;
		mark_flagged();
		for (auto& r : g.rows) {
			r.ticked = suggested(r);
		}
		fill_list();
		SetCursor(LoadCursorW(nullptr, IDC_ARROW));

		std::size_t toL = 0, maybe = 0, toP = 0, unsup = 0, copies = 0, overridden = 0;
		std::set<std::wstring> bridgeMods;
		for (const auto& r : g.rows) {
			++copies;
			if (!r.exposed) {
				++overridden;
				continue;
			}
			toL += !r.inLegacy && r.res.advice == pl::Advice::toLegacy && r.res.strong;
			maybe += !r.inLegacy && r.res.advice == pl::Advice::toLegacy && !r.res.strong;
			toP += r.inLegacy && r.res.advice == pl::Advice::toPlugins && r.res.strong;
			unsup += r.res.advice == pl::Advice::unsupported;
		}
		const auto bex = vfs::exposed(g.state, vfs::plugins_rel(L"SKSE-Bridge.dll"));
		g.bridgeMod = bex.winner >= 0 && !bex.ambiguous ? g.state.sources[g.state.copies[static_cast<std::size_t>(bex.winner)].source].name : L"";
		const auto game = chosen_game();
		log(L"Scanned for Skyrim " + (game ? widen(pl::ver_short(game)) : L"(version not picked)") + L": " + std::to_wstring(copies) +
			L" plugin DLL copies, " + std::to_wstring(overridden) + L" of them not used by the game (overridden, disabled or unknown). Used: " +
			std::to_wstring(toL) + L" should go to Legacy, " + std::to_wstring(toP) + L" in Legacy should go back, " + std::to_wstring(maybe) +
			L" unclear (listed, not ticked), " + std::to_wstring(unsup) + L" cannot run on this game.");
		{
			std::size_t reads = 0, cannot = 0, other = 0;
			for (const auto& r : g.rows) {
				if (!r.exposed) {
					continue;
				}
				reads += r.probe.verdict == alprobe::Verdict::readsV5;
				cannot += r.probe.verdict == alprobe::Verdict::noV5;
				other += r.probe.verdict == alprobe::Verdict::inconclusive;
			}
			log(L"Code analysis of the Address Library loaders (plugins in use): " + std::to_wstring(reads) + L" read the 1.7 library (format 5), " +
				std::to_wstring(cannot) + L" cannot, " + std::to_wstring(other) + L" have a loader that could not be analysed; the rest have no "
				L"CommonLib loader.");
			for (const auto& r : g.rows) {
				if (r.exposed && r.probe.verdict == alprobe::Verdict::noV5) {
					log(L"  no format 5: " + r.file + L" (" + r.mod + L")");
				}
			}
		}
		const auto twice = vfs::loaded_twice(g.state);
		for (const auto& t : twice) {
			log(L"WARNING: " + t + L" is used from both SKSE\\Plugins and Legacy: SKSE and SKSE-Bridge both load it.");
		}
		log(!g.bridgeMod.empty() ? L"SKSE-Bridge.dll used by the game: " + g.bridgeMod
		                         : L"WARNING: no SKSE-Bridge.dll is used by the game here. Plugins in Legacy do not load without it.");
		std::wstring msg = toL + toP == 0 ? L"Nothing needs to move." : std::to_wstring(toL + toP) + L" change(s) suggested and ticked. Check the list, then press Apply.";
		if (!g.setupProblems.empty()) {
			msg = L"Moves are disabled: " + g.setupProblems.front();
		} else if (!game) {
			msg = L"Pick the game version you play: the advice depends on it.";
		}
		status(msg);
		update_summary();
		update_banner();
	}

	// ---------------------------------------------------------------- moving and undo
	std::string utf8(const std::wstring& s) { return narrow(s); }

	struct Batch
	{
		std::wstring               time, mode, action;
		std::vector<vfs::PhysMove> moves;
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
			const auto   e = text.find(L'\n', pos);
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
			if (b.moves.empty()) {
				continue;
			}
			s += "B\t" + utf8(b.time) + "\t" + utf8(b.mode) + "\t" + utf8(b.action) + "\r\n";
			for (const auto& m : b.moves) {
				s += "M\t" + utf8(m.from) + "\t" + utf8(m.to) + "\r\n";
			}
		}
		SHCreateDirectoryExW(nullptr, parent_of(g.undoFile).c_str(), nullptr);
		const std::wstring tmp = g.undoFile + L".tmp";
		const HANDLE       h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h == INVALID_HANDLE_VALUE) {
			return false;
		}
		DWORD      n = 0;
		const BOOL ok = WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &n, nullptr) && FlushFileBuffers(h);
		CloseHandle(h);
		// replace the old list only once the new one is completely written
		return ok && n == s.size() && MoveFileExW(tmp.c_str(), g.undoFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	}

	void update_undo()
	{
		const auto all = load_batches();
		EnableWindow(C(IDC_UNDO), !all.empty() && !g.underUsvfs);
		std::wstring s = L"Nothing to undo.";
		if (!all.empty()) {
			const auto& b = all.back();
			s = L"Undo would reverse: " + b.action + L", " + plural(b.moves.size(), L"file", L"files") + L", " + pretty_time(b.time) + L" (" +
			    b.mode + L")";
			if (all.size() > 1) {
				s += L"  \u2022  " + std::to_wstring(all.size()) + L" changes can be undone, newest first";
			}
		}
		SetWindowTextW(C(IDC_UNDOINFO), s.c_str());
	}

	const wchar_t* mode_name() { return g.mode == Mode::mo2 ? L"mo2" : g.mode == Mode::vortex ? L"vortex" : L"raw"; }

	bool game_running()
	{
		if (pids_named(L"SkyrimSE.exe").empty()) {
			return false;
		}
		notify(ui::Icon::warning, L"Skyrim is running", L"Close the game first, so its plugin files are not in use. Nothing was changed.");
		return true;
	}

	std::wstring next_step_text()
	{
		switch (g.mode) {
		case Mode::mo2: return L"press F5 in Mod Organizer, then start the game from MO2 and check SKSE-Bridge.log.";
		case Mode::vortex: return L"open Vortex and click Deploy Mods, then start the game through SKSE.";
		case Mode::raw: break;
		}
		return L"start the game through SKSE and check SKSE-Bridge.log.";
	}

	void next_steps() { log(L"Next: " + next_step_text()); }

	struct WinFileOps : vfs::FileOps
	{
		bool exists(const std::wstring& p) override { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
		bool ensure_dir(const std::wstring& d) override { return is_dir(d) || CreateDirectoryW(d.c_str(), nullptr) || is_dir(d); }
		bool move(const std::wstring& from, const std::wstring& to, std::wstring& err) override
		{
			// same mod folder, same volume: a rename; no copy fallback, so a failure leaves the file where it was
			if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) {
				return true;
			}
			err = L"error " + std::to_wstring(GetLastError());
			return false;
		}
		void remove_dir_if_empty(const std::wstring& d) override
		{
			if (lower(leaf_of(d)) == L"legacy") {
				RemoveDirectoryW(d.c_str());  // fails, and does nothing, unless the folder is empty
			}
		}
	};

	// The scan must still describe the disk: the same copies with the same state and priority.
	bool still_current(vfs::State& fresh)
	{
		if (!g.scanned || g.scannedMode != g.mode || lower(g.scannedPath) != lower(no_slash(trim(text_of(IDC_PATH))))) {
			notify(ui::Icon::info, L"Scan this setup first",
				L"The list does not belong to the mod manager and folder selected above. Press Scan, check the list, then apply.");
			return false;
		}
		Setup        su;
		std::wstring error;
		if (!build_setup(g.scannedMode, g.scannedPath, su, error) || fingerprint(su.state) != fingerprint(g.state)) {
			notify(ui::Icon::warning, L"The files changed since the last scan",
				L"Nothing was changed. The plugin files or the mod list changed after the list was made, so the list is scanned again "
				L"now. Check it, then try again.");
			do_scan();
			return false;
		}
		fresh = su.state;
		return true;
	}


	void record(const std::wstring& action, const std::vector<vfs::PhysMove>& moves)
	{
		if (moves.empty()) {
			return;
		}
		auto all = load_batches();
		all.push_back({ now_iso(), mode_name(), action, moves });
		if (!save_batches(all)) {
			log(L"WARNING: could not write the undo list " + g.undoFile);
		}
	}

	// One line per planned move for the confirmation: file, direction, where it is, full path.
	std::vector<std::wstring> move_lines(const vfs::State& st, const std::vector<vfs::PhysMove>& moves, bool& gameFolder)
	{
		std::vector<std::wstring> lines;
		gameFolder = false;
		for (const auto& m : moves) {
			// which source the file is in, so a move inside the game's own Data folder is named as such
			std::wstring src;
			for (const auto& c : st.copies) {
				if (lower(vfs::physical(st, c)) == lower(m.from)) {
					src = st.sources[c.source].name;
					break;
				}
			}
			const bool inGame = src == kGameDataSource;
			gameFolder |= inGame;
			const bool toLegacy = lower(leaf_of(parent_of(m.to))) == L"legacy";
			lines.push_back(leaf_of(m.from) + L"   " + (toLegacy ? L"SKSE\\Plugins → Legacy" : L"Legacy → SKSE\\Plugins") + L"   " +
							(inGame ? std::wstring(L"[GAME DATA FOLDER, not a mod]") : L"[" + src + L"]") + L"\n      " + m.from);
		}
		return lines;
	}

	std::wstring list_text(const std::vector<std::wstring>& lines, std::size_t max = 40)
	{
		std::wstring s;
		for (std::size_t i = 0; i < lines.size() && i < max; ++i) {
			s += (s.empty() ? L"" : L"\n") + lines[i];
		}
		if (lines.size() > max) {
			s += L"\n… and " + std::to_wstring(lines.size() - max) + L" more (all are in the activity log)";
		}
		return s;
	}

	void do_apply()
	{
		if (g.underUsvfs || game_running()) {
			return;
		}
		if (!g.setupProblems.empty()) {
			notify(ui::Icon::warning, L"Moves are disabled for this setup", L"Nothing was moved. Solve these first, then scan again:" + bullets(g.setupProblems));
			return;
		}
		std::vector<vfs::Request> req;
		std::size_t               risky = 0, unclear = 0, hidden = 0;
		for (const auto& r : g.rows) {
			if (!r.ticked || !r.canMove) {
				continue;
			}
			req.push_back({ r.file, !r.inLegacy });
			risky += r.inLegacy && r.res.advice == pl::Advice::ok && r.res.target.translate;
			unclear += category(r) == Cat::unclear;
			hidden += !visible(r);
		}
		if (req.empty()) {
			notify(ui::Icon::info, L"Nothing is ticked", L"Tick the plugins you want to move, then press Apply.");
			return;
		}
		vfs::State fresh;
		if (!still_current(fresh)) {
			return;
		}
		const auto p = vfs::plan(fresh, req);
		if (!p.ok) {
			for (const auto& pr : p.problems) {
				log(L"REFUSED  " + pr);
			}
			notify(ui::Icon::warning, L"Nothing was moved", L"These changes cannot be made safely as they are:" + bullets(p.problems, 10));
			return;
		}

		bool       gameFolder = false;
		const auto lines = move_lines(fresh, p.moves, gameFolder);
		std::size_t nToL = 0;
		for (const auto& m : p.moves) {
			nToL += lower(leaf_of(parent_of(m.to))) == L"legacy";
		}
		const std::size_t nToP = p.moves.size() - nToL;
		log(L"Planned: " + plural(p.moves.size(), L"move", L"moves") + L" (waiting for confirmation)");
		for (const auto& l : lines) {
			log(L"  " + replace_all(l, L"\n      ", L"  "));
		}

		std::vector<std::wstring> warns;
		if (gameFolder) {
			warns.push_back(L"Some files are in the game's own Data folder, outside MO2's mods folder. MO2 does not track them; only Undo here "
			                L"puts them back.");
		}
		if (g.bridgeMod.empty() && nToL) {
			warns.push_back(L"No SKSE-Bridge.dll is used by the game here. Plugins in Legacy do NOT load without it.");
		}
		if (risky) {
			warns.push_back(plural(risky, L"plugin", L"plugins") + L" you are taking out of Legacy " + (risky == 1 ? L"is" : L"are") +
			                L" run by SKSE-Bridge for another game version. " + (risky == 1 ? L"It" : L"They") + L" will probably stop working.");
		}
		if (unclear) {
			warns.push_back(plural(unclear, L"ticked plugin is", L"ticked plugins are") +
			                L" \"unclear\": nothing shows they need to move. Move them only if the game stops with an Address Library error.");
		}
		if (hidden) {
			warns.push_back(plural(hidden, L"ticked plugin is", L"ticked plugins are") + L" hidden by the current filter. " +
			                (hidden == 1 ? L"It is" : L"They are") + L" included and listed below.");
		}

		std::wstring content;
		if (nToL) {
			content += plural(nToL, L"file goes", L"files go") + L" to Legacy (SKSE-Bridge runs them).";
		}
		if (nToP) {
			content += std::wstring(content.empty() ? L"" : L"\n") + plural(nToP, L"file goes", L"files go") +
			           L" back to SKSE\\Plugins (SKSE loads them).";
		}
		content += L"\nEach file is renamed inside its own folder; nothing is copied or deleted.";
		if (!p.notes.empty()) {
			content += bullets(p.notes);
		}
		if (!warns.empty()) {
			content += L"\n\nWarnings:";
			for (const auto& wn : warns) {
				content += L"\n⚠ " + wn;
			}
		}

		ui::Dialog d;
		d.icon = warns.empty() ? ui::Icon::info : ui::Icon::warning;
		d.instruction = L"Move " + plural(p.moves.size(), L"file", L"files") + L"?";
		d.content = content;
		d.expanded = list_text(lines);
		d.expandedOpen = lines.size() <= 15;
		d.expandLabel = L"Show all " + plural(lines.size(), L"file", L"files");
		d.collapseLabel = L"Hide the file list";
		d.footer = L"If any move fails, the files already moved are moved back. Afterwards, Undo reverses the whole change.";
		d.footerIcon = ui::Icon::info;
		// With warnings: Cancel is the default and the button says so (no tick box: it could not be ticked on Windows).
		d.buttons = { { IDB_MOVE, (warns.empty() ? L"Move " : L"Move anyway: ") + plural(p.moves.size(), L"file", L"files") } };
		d.cancel = true;
		d.defaultId = warns.empty() ? IDB_MOVE : IDCANCEL;
		if (dialog(d) != IDB_MOVE) {
			log(L"Cancelled: nothing was moved.");
			return;
		}

		log(L"=== Applying " + std::to_wstring(p.moves.size()) + L" move(s) ===");
		WinFileOps ops;
		const auto r = vfs::execute(p.moves, ops);
		for (const auto& m : r.ok ? r.applied : std::vector<vfs::PhysMove>{}) {
			log(L"moved    " + m.from + L" -> " + m.to);
		}
		if (r.ok) {
			record(L"move", r.applied);
			log(L"Done: " + std::to_wstring(r.applied.size()) + L" file(s) moved.");
			next_steps();
		} else {
			std::vector<std::wstring> details;
			for (const auto& m : r.rolledBack) {
				log(L"moved back " + m.to + L" -> " + m.from);
				details.push_back(L"moved back: " + m.from);
			}
			for (const auto& m : r.applied) {
				log(L"STILL MOVED (could not move back) " + m.from + L" -> " + m.to);
				details.push_back(L"STILL MOVED: " + m.from + L" → " + m.to);
			}
			record(L"move (partly rolled back)", r.applied);  // what stays in effect can still be undone
			log(L"FAILED: " + r.error);
			notify(ui::Icon::error,
				r.applied.empty() ? std::wstring(L"The move failed. Nothing changed.")
				                  : L"The move failed. " + plural(r.applied.size(), L"file", L"files") + L" could not be moved back.",
				L"Error: " + r.error +
					(r.applied.empty() ? L"\n\nEvery file that had been moved was moved back."
				                       : L"\n\nThose moves are in the Undo list. Use Undo once the cause is fixed (for example a file open in "
				                         L"another program)."),
				list_text(details));
		}
		do_scan();
		update_undo();
		if (r.ok) {
			g.doneNote = L"Done: " + plural(r.applied.size(), L"file", L"files") + L" moved. Next: " + next_step_text();
			update_banner();
		}
		if (g.fb.on && r.ok) {
			notify(ui::Icon::info, L"Done: " + plural(r.applied.size(), L"file", L"files") + L" moved", next_step_text());
		}
	}

	void do_undo()
	{
		auto all = load_batches();
		if (all.empty() || g.underUsvfs || game_running()) {
			return;
		}
		const Batch last = all.back();
		vfs::State  fresh;
		if (!still_current(fresh)) {
			return;
		}
		const auto p = vfs::plan_undo(fresh, last.moves);
		if (!p.ok) {
			for (const auto& pr : p.problems) {
				log(L"UNDO REFUSED  " + pr);
			}
			notify(ui::Icon::warning, L"Undo is not possible right now",
				L"Nothing was changed; the change stays in the Undo list." + bullets(p.problems, 10));
			return;
		}
		bool       gameFolder = false;
		const auto lines = move_lines(fresh, p.moves, gameFolder);
		ui::Dialog d;
		d.icon = ui::Icon::info;
		d.instruction = L"Undo the last change?";
		d.content = L"\"" + last.action + L"\" from " + pretty_time(last.time) + L" (" + last.mode + L"): " +
		            plural(p.moves.size(), L"file goes", L"files go") + L" back to where " + (p.moves.size() == 1 ? L"it was." : L"they were.") +
		            bullets(p.notes) +
		            (gameFolder ? L"\n⚠ Some files are in the game's own Data folder, outside MO2's mods folder." : L"");
		d.expanded = list_text(lines);
		d.expandedOpen = lines.size() <= 15;
		d.expandLabel = L"Show all " + plural(lines.size(), L"file", L"files");
		d.collapseLabel = L"Hide the file list";
		d.footer = L"If a move fails, the files already moved back are returned, and the change stays in the Undo list.";
		d.footerIcon = ui::Icon::info;
		d.buttons = { { IDB_UNDO, L"Undo " + plural(p.moves.size(), L"move", L"moves") } };
		d.cancel = true;
		if (dialog(d) != IDB_UNDO) {
			log(L"Undo cancelled: nothing was changed.");
			return;
		}
		log(L"=== Undoing " + last.action + L" from " + last.time + L" ===");
		WinFileOps ops;
		const auto r = vfs::execute(p.moves, ops);
		const auto remaining = vfs::still_applied(last.moves, r);
		all.pop_back();
		if (!remaining.empty()) {
			all.push_back({ last.time, last.mode, last.action, remaining });  // what is still in effect stays undoable
		}
		if (!save_batches(all)) {
			log(L"WARNING: could not write the undo list " + g.undoFile);
		}
		if (r.ok) {
			for (const auto& m : r.applied) {
				log(L"reverted " + m.to);
			}
		} else {
			log(L"UNDO FAILED: " + r.error);
			notify(ui::Icon::error, L"Undo failed",
				L"Error: " + r.error + L"\n\n" + std::to_wstring(remaining.size()) + L" of " + std::to_wstring(last.moves.size()) +
					L" move(s) are still in effect and stay in the Undo list.");
		}
		update_undo();
		do_scan();
		if (r.ok) {
			g.doneNote = L"Undone: " + plural(r.applied.size(), L"file", L"files") + L" moved back. Next: " + next_step_text();
			update_banner();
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
		for (const int id : { IDC_MO2, IDC_VORTEX, IDC_RAW }) {
			InvalidateRect(C(id), nullptr, FALSE);  // drawn from g.mode
		}
		g.rows.clear();
		g.state = {};
		g.setupProblems.clear();
		g.scanned = false;
		g.scanError.clear();
		g.doneNote.clear();
		g.selPath.clear();
		fill_list();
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
		update_summary();
		update_banner();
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
			} else if (k == "skse" && Version::parse(widen(v), ver)) {
				g.fb.skse = ver.pack();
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
			Mo2Setup d;
			if (!mods.empty() && find_mo2(g.detected[i].second, d) && lower(no_slash(d.cfg.mods)) == lower(mods)) {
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
			update_banner();
		}
		update_buttons();
	}

	// ---------------------------------------------------------------- window
	HWND make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0)
	{
		const HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g.wnd,
			reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.inst, nullptr);
		SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.fonts.body), TRUE);
		g.c[id] = h;
		return h;
	}

	HWND make_button(const wchar_t* text, int id, DWORD style = 0)
	{
		const HWND h = make(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP | style, id);
		ui::track_hover(h);
		return h;
	}

	// Controls that sit on a card (the surface colour); the rest sits on the window colour.
	bool on_surface(int id)
	{
		switch (id) {
		case IDC_LBL_MGR:
		case IDC_LBL_DET:
		case IDC_LBL_PATH:
		case IDC_HINT:
		case IDC_DETECT:
		case IDC_FIND:
		case IDC_BROWSE:
		case IDC_SCAN:
		case IDC_LIST:
		case IDC_DET_TITLE:
		case IDC_DET_BADGE:
		case IDC_DET_TEXT:
		case IDC_LOG: return true;
		}
		return false;
	}

	void set_fonts()
	{
		for (const auto& [id, h] : g.c) {
			SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.fonts.body), FALSE);
		}
		auto f = [](int id, HFONT font) { SendMessageW(C(id), WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE); };
		f(IDC_TITLE, g.fonts.title);
		f(IDC_DET_TITLE, g.fonts.heading);
		f(IDC_SELINFO, g.fonts.bold);
		f(IDC_HINT, g.fonts.caption);
		f(IDC_UNDOINFO, g.fonts.caption);
		f(IDC_SUBTITLE, g.fonts.caption);
		f(IDC_SUMMARY, g.fonts.caption);
		if (g.tip) {
			SendMessageW(g.tip, WM_SETFONT, reinterpret_cast<WPARAM>(g.fonts.body), FALSE);
		}
	}

	void apply_fonts()
	{
		ui::Fonts old = g.fonts;
		g.fonts = ui::make_fonts(static_cast<UINT>(g.dpi));
		ui::set_context(&g.theme, &g.fonts, static_cast<UINT>(g.dpi));
		set_fonts();
		old.destroy();
	}

	void make_brushes()
	{
		for (HBRUSH* b : { &g.brWindow, &g.brSurface, &g.brInput }) {
			if (*b) {
				DeleteObject(*b);
			}
		}
		g.brWindow = CreateSolidBrush(g.theme.window);
		g.brSurface = CreateSolidBrush(g.theme.surface);
		g.brInput = CreateSolidBrush(g.theme.input);
	}

	// ---- settings (the theme): %LOCALAPPDATA%\SKSE-Bridge-Mover\settings.ini
	void load_settings()
	{
		wchar_t v[32] = L"";
		GetPrivateProfileStringW(L"UI", L"theme", L"dark", v, 32, g.settingsFile.c_str());
		g.themeMode = _wcsicmp(v, L"light") == 0 ? ui::Mode::light : ui::Mode::dark;  // dark unless light was chosen here
		g.logShown = GetPrivateProfileIntW(L"UI", L"log", 1, g.settingsFile.c_str()) != 0;
	}

	void save_settings()
	{
		const auto slash = g.settingsFile.find_last_of(L'\\');
		if (slash != std::wstring::npos) {
			SHCreateDirectoryExW(nullptr, g.settingsFile.substr(0, slash).c_str(), nullptr);
		}
		WritePrivateProfileStringW(L"UI", L"theme", g.themeMode == ui::Mode::light ? L"light" : L"dark", g.settingsFile.c_str());
		WritePrivateProfileStringW(L"UI", L"log", g.logShown ? L"1" : L"0", g.settingsFile.c_str());
	}

	void apply_theme()
	{
		g.theme = ui::make_theme(g.themeMode);
		make_brushes();
		ui::set_context(&g.theme, &g.fonts, static_cast<UINT>(g.dpi));
		if (g.wnd) {
			ui::apply_titlebar(g.wnd, g.theme);
			RedrawWindow(g.wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
		}
	}

	void settings_menu()
	{
		RECT rc{};
		GetWindowRect(C(IDC_SETTINGS), &rc);
		const bool dark = g.themeMode == ui::Mode::dark;
		SendMessageW(g.tip, TTM_POP, 0, 0);
		const int  r = ui::popup(g.wnd, rc, { { 1, L"Dark theme", dark, false }, { 2, L"Light theme", !dark, false } }, S(200));
		if (r == 1 || r == 2) {
			const ui::Mode m = r == 1 ? ui::Mode::dark : ui::Mode::light;
			if (m != g.themeMode) {
				g.themeMode = m;
				save_settings();
				apply_theme();
			}
		}
	}

	void add_tip(int id, const wchar_t* text)
	{
		TTTOOLINFOW ti{};
		ti.cbSize = sizeof(ti);
		ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
		ti.hwnd = g.wnd;
		ti.uId = reinterpret_cast<UINT_PTR>(C(id));
		ti.lpszText = const_cast<LPWSTR>(text);
		SendMessageW(g.tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
	}

	int text_height(const std::wstring& text, HFONT font, int width)
	{
		const HDC     dc = GetDC(g.wnd);
		const HGDIOBJ of = SelectObject(dc, font);
		RECT          r{ 0, 0, std::max(width, 1), 0 };
		DrawTextW(dc, text.c_str(), -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
		SelectObject(dc, of);
		ReleaseDC(g.wnd, dc);
		return r.bottom - r.top;
	}

	int line_height(HFONT font)
	{
		const HDC     dc = GetDC(g.wnd);
		const HGDIOBJ of = SelectObject(dc, font);
		TEXTMETRICW   tm{};
		GetTextMetricsW(dc, &tm);
		SelectObject(dc, of);
		ReleaseDC(g.wnd, dc);
		return tm.tmHeight;
	}

	void layout()
	{
		if (!C(IDC_LIST)) {
			return;
		}
		RECT rc{};
		GetClientRect(g.wnd, &rc);
		const int W = rc.right, H = rc.bottom;
		const int m = S(20), h = S(32), pad = S(16), lblW = S(104);
		HDWP      dwp = BeginDeferWindowPos(48);
		auto      at = [&](int id, int x, int y, int w, int hh) {
            dwp = DeferWindowPos(dwp, C(id), nullptr, x, y, std::max(w, 1), std::max(hh, 1), SWP_NOZORDER | SWP_NOACTIVATE);
		};
		// a single-line edit inside a rounded frame the window paints (g.inputs)
		const int editH = line_height(g.fonts.body) + S(2);
		g.inputs.clear();
		auto input = [&](int id, int x, int y, int w) {
			g.inputs.push_back({ id, RECT{ x, y, x + std::max(w, S(40)), y + h } });
			at(id, x + S(12), y + (h - editH) / 2, std::max(w, S(40)) - S(24), editH);
		};
		g.cards.clear();

		// ---- header: title, game version, settings
		const bool compact = H < S(780);  // short screens: no subtitle, smaller log
		int        y = S(16);
		const int  gameW = std::clamp(W / 4, S(240), S(360));
		const int  setW = S(104);
		at(IDC_SETTINGS, W - m - setW, y, setW, h);
		at(IDC_GAME, W - m - setW - S(10) - gameW, y, gameW, h);
		at(IDC_LBL_GAME, W - m - setW - S(10) - gameW - S(10) - S(110), y + S(7), S(110), S(20));
		at(IDC_TITLE, m, y - S(4), W - 2 * m - setW - gameW - S(150), S(38));
		y += S(40);
		ShowWindow(C(IDC_SUBTITLE), compact ? SW_HIDE : SW_SHOW);
		if (!compact) {
			at(IDC_SUBTITLE, m, y, W - 2 * m, S(20));
			y += S(30);
		} else {
			y += S(6);
		}

		// ---- source card: mod manager, detected setup, folder
		const int cardTop = y, ix = m + pad, iw = W - 2 * m - 2 * pad;
		y += pad;
		at(IDC_LBL_MGR, ix, y + S(7), lblW, S(20));
		int x = ix + lblW;
		g.segments = { x, y, x + S(4) + S(160) + S(100) + S(150) + S(4), y + h };
		x += S(3);
		at(IDC_MO2, x, y + S(3), S(160), h - S(6));
		x += S(160) + 1;
		at(IDC_VORTEX, x, y + S(3), S(100), h - S(6));
		x += S(100) + 1;
		at(IDC_RAW, x, y + S(3), S(150), h - S(6));
		const int segRight = g.segments.right;
		if (iw >= S(1120)) {  // wide: the detected setups share the first row
			at(IDC_LBL_DET, segRight + S(24), y + S(7), S(70), S(20));
			at(IDC_FIND, ix + iw - S(140), y, S(140), h);
			at(IDC_DETECT, segRight + S(24) + S(76), y, ix + iw - S(150) - (segRight + S(24) + S(76)), h);
		} else {
			y += h + S(10);
			at(IDC_LBL_DET, ix, y + S(7), lblW, S(20));
			at(IDC_FIND, ix + iw - S(140), y, S(140), h);
			at(IDC_DETECT, ix + lblW, y, iw - lblW - S(150), h);
		}
		y += h + S(10);
		at(IDC_LBL_PATH, ix, y + S(7), lblW, S(20));
		at(IDC_SCAN, ix + iw - S(110), y, S(110), h);
		at(IDC_BROWSE, ix + iw - S(110) - S(10) - S(110), y, S(110), h);
		input(IDC_PATH, ix + lblW, y, iw - lblW - S(240));
		y += h + S(8);
		const int hintH = std::clamp(text_height(text_of(IDC_HINT), g.fonts.caption, iw - lblW), S(16), S(48));
		at(IDC_HINT, ix + lblW, y, iw - lblW, hintH);
		y += hintH + pad - S(2);
		g.cards.push_back({ m, cardTop, W - m, y });
		y += S(12);

		// ---- banner, summary, toolbar
		if (g.banner.on) {
			const int bh = std::clamp(text_height(g.banner.text, g.fonts.body, W - 2 * m - S(64)) + S(18), S(44), S(110));
			at(IDC_BANNER, m, y, W - 2 * m, bh);
			y += bh + S(12);
		}
		at(IDC_SUMMARY, m + S(2), y, W - 2 * m - S(4), S(20));
		y += S(26);
		const int filterW = std::clamp(W / 4, S(220), S(340));
		input(IDC_FILTER, m, y, filterW);
		x = m + filterW + S(16);
		at(IDC_LBL_SHOW, x, y + S(7), S(44), S(20));
		x += S(50);
		at(IDC_SHOW, x, y, S(250), h);
		at(IDC_UNTICK, W - m - S(110), y, S(110), h);
		at(IDC_TICK, W - m - S(110) - S(10) - S(130), y, S(130), h);
		y += h + S(12);

		// ---- bottom up: status strip (with the log's buttons), activity log, action bar
		const int statusH = S(36);
		g.statusBar = { 0, H - statusH, W, H };
		const int sbY = H - statusH + (statusH - S(24)) / 2 + 1;
		at(IDC_LOG_TOGGLE, W - m - S(92), sbY, S(92), S(24));
		ShowWindow(C(IDC_COPYLOG), g.logShown ? SW_SHOW : SW_HIDE);
		at(IDC_COPYLOG, W - m - S(92) - S(8) - S(84), sbY, S(84), S(24));
		g.statusTextRight = W - m - S(92) - S(8) - (g.logShown ? S(84) + S(8) : 0) - S(8);
		int bottom = H - statusH - S(10);
		const int logH = !g.logShown ? 0 : compact ? S(66) : std::clamp(H / 7, S(100), S(170));
		if (g.logShown) {
			g.cards.push_back({ m, bottom - logH, W - m, bottom });
			at(IDC_LOG, m + S(14), bottom - logH + S(8), W - 2 * m - S(20), logH - S(16));
			bottom -= logH + S(10);
		}
		const int barH = S(48), barY = bottom - barH;
		g.actionBar = { m, barY, W - m, barY + barH };
		const int btnH = S(36), btnY = barY + (barH - btnH) / 2;
		at(IDC_APPLY, W - m - S(210), btnY, S(210), btnH);
		at(IDC_UNDO, W - m - S(210) - S(10) - S(180), btnY, S(180), btnH);
		const int infoW = W - 2 * m - S(210) - S(10) - S(180) - S(16);
		at(IDC_SELINFO, m, barY + S(4), infoW, S(20));
		at(IDC_UNDOINFO, m, barY + S(26), infoW, S(18));

		// ---- list and details cards
		const int mainBottom = barY - S(12);
		const int detW = std::clamp(W * 30 / 100, S(300), S(520));
		const int listW = W - 2 * m - detW - S(12);
		g.cards.push_back({ m, y, m + listW, mainBottom });
		at(IDC_LIST, m + S(4), y + S(4), listW - S(8), mainBottom - y - S(8));
		const int dx = W - m - detW;
		g.detailsCard = { dx, y, W - m, mainBottom };
		g.cards.push_back(g.detailsCard);
		at(IDC_DET_TITLE, dx + pad, y + pad - S(2), detW - 2 * pad, S(28));
		at(IDC_DET_BADGE, dx + pad, y + pad + S(32), detW - 2 * pad, S(24));
		const int textTop = y + pad + (g.detailsHasRow ? S(68) : S(38));  // the badge line is only there for a selected plugin
		at(IDC_DET_TEXT, dx + pad, textTop, detW - 2 * pad + S(8), std::max(mainBottom - textTop - S(10), 1));
		EndDeferWindowPos(dwp);
		InvalidateRect(g.wnd, nullptr, TRUE);
	}

	void paint_background(HDC dc)
	{
		RECT rc{};
		GetClientRect(g.wnd, &rc);
		FillRect(dc, &rc, g.brWindow);
		const int r = S(8);
		for (const RECT& c : g.cards) {
			ui::fill_round(dc, c, r, g.theme.surface, g.theme.border);
		}
		// the track behind the mod-manager choice
		ui::fill_round(dc, g.segments, S(7), g.theme.window, g.theme.border);
		// text boxes
		const HWND focus = GetFocus();
		for (const auto& [id, box] : g.inputs) {
			ui::fill_round(dc, box, S(6), g.theme.input, focus == C(id) ? g.theme.accent : g.theme.inputBorder);
		}
		// status strip: messages | game, SKSE, legacy_runtime
		const HBRUSH border = CreateSolidBrush(g.theme.border);
		RECT         line{ 0, g.statusBar.top, rc.right, g.statusBar.top + 1 };
		FillRect(dc, &line, border);
		DeleteObject(border);
		const HGDIOBJ of = SelectObject(dc, g.fonts.caption);
		SetBkMode(dc, TRANSPARENT);
		SIZE rs{};
		GetTextExtentPoint32W(dc, g.statusRight.c_str(), static_cast<int>(g.statusRight.size()), &rs);
		RECT right{ g.statusTextRight - rs.cx, g.statusBar.top + 1, g.statusTextRight, g.statusBar.bottom };
		SetTextColor(dc, g.theme.subtle);
		DrawTextW(dc, g.statusRight.c_str(), -1, &right, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
		RECT left{ S(20), g.statusBar.top + 1, std::max<LONG>(right.left - S(20), S(20)), g.statusBar.bottom };
		SetTextColor(dc, g.theme.text);
		DrawTextW(dc, g.statusLeft.c_str(), -1, &left, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
		SelectObject(dc, of);
	}

	void create_controls()
	{
		make(L"STATIC", L"SKSE-Bridge Mover", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, IDC_TITLE);
		make(L"STATIC", L"Game version", SS_RIGHT, IDC_LBL_GAME);
		make(ui::kDropdownClass, L"", WS_TABSTOP, IDC_GAME);
		make_button(L"Settings", IDC_SETTINGS);
		make(L"STATIC",
			L"Puts each SKSE plugin where it runs for your game: Data\\SKSE\\Plugins (SKSE loads it) or Data\\SKSE\\Plugins\\Legacy "
			L"(SKSE-Bridge runs it). Scanning only reads files; nothing changes until you press Apply and confirm.",
			SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, IDC_SUBTITLE);
		make(L"STATIC", L"Mod manager", 0, IDC_LBL_MGR);
		make_button(L"Mod Organizer 2", IDC_MO2, WS_GROUP);
		make_button(L"Vortex", IDC_VORTEX);
		make_button(L"Skyrim folder", IDC_RAW);
		make(L"STATIC", L"Detected", 0, IDC_LBL_DET);
		const HWND det = make(ui::kDropdownClass, L"", WS_TABSTOP | WS_GROUP, IDC_DETECT);
		SendMessageW(det, ui::kTextSetBack, 1, 0);
		make_button(L"Search drives…", IDC_FIND);
		make(L"STATIC", L"Folder", 0, IDC_LBL_PATH);
		make(WC_EDITW, L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_PATH);
		SendMessageW(C(IDC_PATH), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"The folder to scan (Browse, or pick a detected one)"));
		make_button(L"Browse…", IDC_BROWSE);
		make_button(L"Scan", IDC_SCAN);
		make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, IDC_HINT);

		const HWND banner = make(L"STATIC", L"", SS_OWNERDRAW | SS_NOPREFIX, IDC_BANNER);
		ShowWindow(banner, SW_HIDE);
		make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, IDC_SUMMARY);

		make(WC_EDITW, L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER);
		SendMessageW(C(IDC_FILTER), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Filter by plugin or mod  (Ctrl+F)"));
		make(L"STATIC", L"Show", SS_RIGHT, IDC_LBL_SHOW);
		const HWND show = make(ui::kDropdownClass, L"", WS_TABSTOP, IDC_SHOW);
		for (const wchar_t* s : { L"Needs attention", L"All plugins the game uses", L"All copies, including unused" }) {
			SendMessageW(show, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
		}
		SendMessageW(show, CB_SETCURSEL, 0, 0);
		make_button(L"Tick suggested", IDC_TICK);
		make_button(L"Untick all", IDC_UNTICK);

		const HWND lv = make(ui::kListClass, L"", WS_TABSTOP, IDC_LIST);
		// Why a row is where it is goes on the row's second line; the widest columns give way first on a narrow window.
		ui::list_set_columns(lv, { { L"Status", 132, 0, 0 }, { L"Plugin", 170, 3, 0 }, { L"Used by game", 112, 1, 3 }, { L"Folder", 104, 0, 4 },
									 { L"Change", 118, 0, 1 }, { L"Source", 130, 2, 2 }, { L"Built", 92, 0, 5 } });

		make(L"STATIC", L"Details", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, IDC_DET_TITLE);
		make(L"STATIC", L"", SS_OWNERDRAW | SS_NOPREFIX, IDC_DET_BADGE);
		const HWND det_text = make(ui::kTextClass, L"", WS_TABSTOP, IDC_DET_TEXT);
		SendMessageW(det_text, ui::kTextSetBack, 1, 0);

		make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, IDC_SELINFO);
		make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, IDC_UNDOINFO);
		make_button(L"Undo last change…", IDC_UNDO);
		make_button(L"Apply changes…", IDC_APPLY);

		make_button(L"Copy log", IDC_COPYLOG);
		make_button(g.logShown ? L"Hide log" : L"Show log", IDC_LOG_TOGGLE);
		const HWND logw = make(ui::kTextClass, L"", WS_TABSTOP, IDC_LOG);
		SendMessageW(logw, ui::kTextSetBack, 1, 0);
		ShowWindow(logw, g.logShown ? SW_SHOW : SW_HIDE);

		g.tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
			CW_USEDEFAULT, CW_USEDEFAULT, g.wnd, nullptr, g.inst, nullptr);
		SendMessageW(g.tip, TTM_SETMAXTIPWIDTH, 0, S(420));
		add_tip(IDC_SCAN, L"Read the mod list and every plugin DLL again (F5). Only reads files.");
		add_tip(IDC_FIND, L"Look for Mod Organizer folders on all fixed drives (can take a while).");
		add_tip(IDC_TICK, L"Tick exactly the suggested changes again.");
		add_tip(IDC_UNTICK, L"Untick every plugin.");
		add_tip(IDC_UNDO, L"Move the files of the last applied change back. Shows the files and asks first.");
		add_tip(IDC_APPLY, L"Shows every file that will move, with its source and destination, and asks before anything changes.");
		add_tip(IDC_SHOW, L"Needs attention: what to check or move. All plugins: also those that are fine. All copies: also copies the game does not use.");
		add_tip(IDC_SETTINGS, L"Dark or light theme.");
		add_tip(IDC_COPYLOG, L"Copy the whole activity log to the clipboard.");
		add_tip(IDC_LOG_TOGGLE, L"Show or hide the activity log: everything the Mover found and did, for reports.");
		set_fonts();
	}

	void tick_all(bool suggestedOnly)
	{
		for (auto& r : g.rows) {
			r.ticked = suggestedOnly && suggested(r);
		}
		fill_list();
	}

	bool row_ok(LPARAM i) { return i >= 0 && static_cast<std::size_t>(i) < g.rows.size(); }

	void copy_text(const std::wstring& s)
	{
		if (!OpenClipboard(g.wnd)) {
			return;
		}
		EmptyClipboard();
		const std::size_t bytes = (s.size() + 1) * sizeof(wchar_t);
		if (const HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
			if (void* p = GlobalLock(hg)) {
				memcpy(p, s.c_str(), bytes);
				GlobalUnlock(hg);
				if (!SetClipboardData(CF_UNICODETEXT, hg)) {
					GlobalFree(hg);
				}
			} else {
				GlobalFree(hg);
			}
		}
		CloseClipboard();
	}

	void set_ticked(LPARAM row, bool on)
	{
		if (!row_ok(row)) {
			return;
		}
		Row& r = g.rows[static_cast<std::size_t>(row)];
		r.ticked = r.canMove && on;
		fill_list();  // the row's Change cell follows the tick
	}

	void list_context_menu(LPARAM row, POINT pt)
	{
		if (!row_ok(row)) {
			return;
		}
		const Row& r = g.rows[static_cast<std::size_t>(row)];
		const RECT at{ pt.x, pt.y, pt.x, pt.y };
		const int  cmd = ui::popup(g.wnd, at,
			{ { IDM_TOGGLE_TICK, r.ticked ? L"Untick" : L"Tick for Apply", false, !r.canMove }, { 0, L"", false, false },
				{ IDM_OPEN_FOLDER, L"Open containing folder", false, false }, { IDM_COPY_PATH, L"Copy full path", false, false } },
			S(220));
		if (cmd == IDM_TOGGLE_TICK && r.canMove) {
			set_ticked(row, !r.ticked);
		} else if (cmd == IDM_OPEN_FOLDER) {
			const std::wstring args = L"/select,\"" + r.path + L"\"";
			ShellExecuteW(g.wnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
		} else if (cmd == IDM_COPY_PATH) {
			copy_text(r.path);
		}
	}

	LRESULT on_notify(NMHDR* nh)
	{
		if (nh->idFrom != IDC_LIST) {
			return 0;
		}
		const auto* n = reinterpret_cast<const ui::ListNotify*>(nh);
		switch (nh->code) {
		case ui::kListSelect:
			if (row_ok(n->param)) {
				g.selRow = static_cast<int>(n->param);
				g.selPath = g.rows[static_cast<std::size_t>(n->param)].path;
			} else {
				g.selRow = -1;
				g.selPath.clear();
			}
			update_details();
			break;
		case ui::kListCheck:
			if (!g.filling) {
				set_ticked(n->param, n->checked);
			}
			break;
		case ui::kListSort:
			g.sortAsc = n->column == g.sortCol ? !g.sortAsc : true;
			g.sortCol = n->column;
			fill_list();
			break;
		case ui::kListContext:
			list_context_menu(n->param, n->pt);
			break;
		}
		return 0;
	}

	void toggle_log()
	{
		g.logShown = !g.logShown;
		ShowWindow(C(IDC_LOG), g.logShown ? SW_SHOW : SW_HIDE);
		SetWindowTextW(C(IDC_LOG_TOGGLE), g.logShown ? L"Hide log" : L"Show log");
		InvalidateRect(C(IDC_LOG_TOGGLE), nullptr, FALSE);
		save_settings();
		layout();
	}

	void rescale(UINT dpi, const RECT* suggestedRect)
	{
		const UINT old = static_cast<UINT>(g.dpi);
		if (dpi == old && !suggestedRect) {
			return;
		}
		g.dpi = static_cast<int>(dpi);
		apply_fonts();
		SendMessageW(g.tip, TTM_SETMAXTIPWIDTH, 0, S(420));
		if (suggestedRect) {
			SetWindowPos(g.wnd, nullptr, suggestedRect->left, suggestedRect->top, suggestedRect->right - suggestedRect->left,
				suggestedRect->bottom - suggestedRect->top, SWP_NOZORDER | SWP_NOACTIVATE);
		}
		fill_list();
		layout();
	}

	ui::ButtonKind button_kind(int id)
	{
		switch (id) {
		case IDC_APPLY: return ui::ButtonKind::primary;
		case IDC_SCAN: return g.scanned ? ui::ButtonKind::normal : ui::ButtonKind::primary;
		case IDC_MO2: return g.mode == Mode::mo2 ? ui::ButtonKind::segmentOn : ui::ButtonKind::segment;
		case IDC_VORTEX: return g.mode == Mode::vortex ? ui::ButtonKind::segmentOn : ui::ButtonKind::segment;
		case IDC_RAW: return g.mode == Mode::raw ? ui::ButtonKind::segmentOn : ui::ButtonKind::segment;
		}
		return ui::ButtonKind::normal;
	}

	LRESULT CALLBACK wnd_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
	{
		switch (msg) {
		case WM_CREATE:
			g.wnd = w;
			ui::apply_titlebar(w, g.theme);
			create_controls();
			layout();
			update_details();
			update_summary();
			update_buttons();
			return 0;
		case WM_SIZE:
			layout();
			return 0;
		case WM_GETMINMAXINFO:
			{
				// never larger than the monitor's work area (small laptop screens at 125-150 %)
				MONITORINFO mi{};
				mi.cbSize = sizeof(mi);
				LONG maxW = S(960), maxH = S(640);
				if (GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi)) {
					maxW = mi.rcWork.right - mi.rcWork.left;
					maxH = mi.rcWork.bottom - mi.rcWork.top;
				}
				reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = { std::min<LONG>(S(960), maxW), std::min<LONG>(S(640), maxH) };
				return 0;
			}
		case WM_DPICHANGED:
			rescale(HIWORD(wp), reinterpret_cast<const RECT*>(lp));
			return 0;
		case WM_SETTINGCHANGE:
		case WM_SYSCOLORCHANGE:
			// The theme is the user's choice here, not Windows': only high-contrast mode and the system font follow the system.
			apply_theme();
			if (msg == WM_SETTINGCHANGE && wp == SPI_SETNONCLIENTMETRICS) {
				apply_fonts();
			}
			layout();
			return 0;
		case WM_ERASEBKGND:
			paint_background(reinterpret_cast<HDC>(wp));
			return 1;
		case WM_PRINTCLIENT:
			paint_background(reinterpret_cast<HDC>(wp));
			return 0;
		case WM_PAINT:
			{
				PAINTSTRUCT ps;
				BeginPaint(w, &ps);
				EndPaint(w, &ps);
				return 0;
			}
		case WM_CTLCOLORSTATIC:
			{
				const HDC  dc = reinterpret_cast<HDC>(wp);
				const int  id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
				const bool card = on_surface(id);
				SetBkColor(dc, card ? g.theme.surface : g.theme.window);
				SetTextColor(dc, id == IDC_HINT || id == IDC_SUBTITLE || id == IDC_UNDOINFO || id == IDC_SUMMARY || id == IDC_LBL_MGR || id == IDC_LBL_DET ||
				                         id == IDC_LBL_PATH || id == IDC_LBL_GAME || id == IDC_LBL_SHOW
				                     ? g.theme.subtle
				                     : g.theme.text);
				return reinterpret_cast<LRESULT>(card ? g.brSurface : g.brWindow);
			}
		case WM_CTLCOLOREDIT:
			{
				const HDC dc = reinterpret_cast<HDC>(wp);
				SetBkColor(dc, g.theme.input);
				SetTextColor(dc, g.theme.text);
				return reinterpret_cast<LRESULT>(g.brInput);
			}
		case WM_DRAWITEM:
			{
				const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
				const UINT  dpi = static_cast<UINT>(g.dpi);
				const int   id = static_cast<int>(d->CtlID);
				if (id == IDC_BANNER) {
					ui::draw_banner(d->hDC, d->rcItem, g.theme, g.banner.tone, g.banner.icon, g.banner.text, g.fonts.body, dpi, g.theme.window);
				} else if (id == IDC_DET_BADGE) {
					FillRect(d->hDC, &d->rcItem, g.brSurface);
					if (g.selRow >= 0 && static_cast<std::size_t>(g.selRow) < g.rows.size()) {
						const Row&         r = g.rows[static_cast<std::size_t>(g.selRow)];
						const std::wstring text = badge_text(r);
						SIZE               sz{};
						const HGDIOBJ      of = SelectObject(d->hDC, g.fonts.caption);
						GetTextExtentPoint32W(d->hDC, text.c_str(), static_cast<int>(text.size()), &sz);
						SelectObject(d->hDC, of);
						RECT pill = d->rcItem;
						pill.right = std::min<LONG>(pill.right, pill.left + sz.cx + S(24));
						ui::draw_pill(d->hDC, pill, g.theme, cat_info(category(r)).tone, text, g.fonts.caption, dpi);
					}
				} else if (d->CtlType == ODT_BUTTON) {
					const ui::ButtonKind kind = button_kind(id);
					const bool           seg = id == IDC_MO2 || id == IDC_VORTEX || id == IDC_RAW;
					const HFONT          font = id == IDC_COPYLOG || id == IDC_LOG_TOGGLE                                            ? g.fonts.caption
					                            : kind == ui::ButtonKind::primary || kind == ui::ButtonKind::segmentOn ? g.fonts.bold
					                                                                                                   : g.fonts.body;
					ui::draw_button(*d, g.theme, font, kind,
						seg ? g.theme.window : on_surface(id) ? g.theme.surface : g.theme.window, dpi);
				}
				return TRUE;
			}
		case WM_NOTIFY:
			return on_notify(reinterpret_cast<NMHDR*>(lp));
		case WM_TIMER:
			if (wp == IDT_WAIT && g.waitProc && WaitForSingleObject(g.waitProc, 0) != WAIT_TIMEOUT) {
				start_after_game();
			} else if (wp == IDT_FILTER) {
				KillTimer(w, IDT_FILTER);
				fill_list();
			}
			return 0;
		case WM_COMMAND:
			{
				const int id = LOWORD(wp), code = HIWORD(wp);
				if (code == CBN_DROPDOWN && (id == IDC_GAME || id == IDC_DETECT || id == IDC_SHOW)) {
					SendMessageW(g.tip, TTM_POP, 0, 0);  // no tooltip over the open list
					return 0;
				}
				if ((id == IDC_PATH || id == IDC_FILTER) && (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
					for (const auto& [box, rc] : g.inputs) {
						if (box == id) {
							RECT r = rc;
							InvalidateRect(w, &r, TRUE);  // the frame shows the focus
						}
					}
				}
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
				case IDC_SHOW:
					if (code == CBN_SELCHANGE) {
						fill_list();
					}
					break;
				case IDC_FILTER:
					if (code == EN_CHANGE) {
						SetTimer(w, IDT_FILTER, 200, nullptr);
					}
					break;
				case IDC_FIND: search_drives(); break;
				case IDC_BROWSE: browse(); break;
				case IDOK:  // Enter: scans only from the folder box
					if (GetFocus() == C(IDC_PATH)) {
						g.doneNote.clear();
						do_scan();
					}
					break;
				case IDC_SCAN:
					g.doneNote.clear();
					do_scan();
					break;
				case IDC_TICK: tick_all(true); break;
				case IDC_UNTICK: tick_all(false); break;
				case IDC_APPLY: do_apply(); break;
				case IDC_UNDO: do_undo(); break;
				case IDC_LOG_TOGGLE: toggle_log(); break;
				case IDC_COPYLOG: copy_text(text_of(IDC_LOG)); break;
				case IDC_SETTINGS: settings_menu(); break;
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
	icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES;
	InitCommonControlsEx(&icc);
	g.inst = inst;
	g.dpi = static_cast<int>(ui::dpi_of(nullptr));
	g.undoFile = join(known_folder(FOLDERID_LocalAppData), L"SKSE-Bridge-Mover\\moves.tsv");
	g.settingsFile = join(known_folder(FOLDERID_LocalAppData), L"SKSE-Bridge-Mover\\settings.ini");
	load_settings();
	ui::init(inst);
	g.fonts = ui::make_fonts(static_cast<UINT>(g.dpi));
	apply_theme();
	g.underUsvfs = GetModuleHandleW(L"usvfs_x64.dll") != nullptr;

	int          argc = 0;
	LPWSTR*      argv = CommandLineToArgvW(GetCommandLineW(), &argc);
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
	wc.hbrBackground = nullptr;  // painted in WM_ERASEBKGND
	wc.lpszClassName = L"SKSEBridgeMover";
	wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	RegisterClassExW(&wc);
	const std::wstring title = L"SKSE-Bridge Mover " + std::to_wstring(SKB_VERSION_MAJOR) + L"." + std::to_wstring(SKB_VERSION_MINOR) + L"." +
	                           std::to_wstring(SKB_VERSION_PATCH);
	RECT work{};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	const int width = std::min(S(1320), static_cast<int>(work.right - work.left));
	const int height = std::min(S(900), static_cast<int>(work.bottom - work.top));
	const HWND w = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, width,
		height, nullptr, nullptr, inst, nullptr);
	rescale(ui::dpi_of(w), nullptr);  // the window may open on a monitor with another DPI than the system's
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
			update_banner();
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
	update_banner();
	if (g.underUsvfs) {
		status(L"Started inside Mod Organizer's virtual file system: changes are disabled. Start SKSE-Bridge-Mover.exe from Explorer.");
	}

	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
		if (msg.message == WM_KEYDOWN && (msg.hwnd == w || IsChild(w, msg.hwnd))) {
			const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
			if (msg.wParam == VK_F5) {
				SendMessageW(w, WM_COMMAND, IDC_SCAN, 0);
				continue;
			}
			if (ctrl && msg.wParam == 'F') {
				SetFocus(C(IDC_FILTER));
				SendMessageW(C(IDC_FILTER), EM_SETSEL, 0, -1);
				continue;
			}
		}
		if (!IsDialogMessageW(w, &msg)) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}
	g.fonts.destroy();
	ui::shutdown();
	CoUninitialize();
	return 0;
}
