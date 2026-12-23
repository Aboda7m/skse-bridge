// Records what plugins loaded directly by SKSE do on this game (src/evidence.h), so the placement advice rests on what
// happened instead of on what the DLL looks like.
//
//   message: a WH_CBT hook on the main thread sees every message box as it is activated. The box belongs to the plugin
//            whose code is on the call stack (first module with an SKSEPlugin export that is not the bridge), or, when the
//            stack gives nothing, whose file name is the caption (CommonLib's report_and_fail uses the DLL name). The
//            record is written at once: report_and_fail ends the process when the box closes.
//   ran:     at kDataLoaded every module with an SKSEPlugin export that the bridge does not host is recorded.
//
// The hook is installed in SKSEPlugin_Preload. SKSE loads plugins without a preload export only in its load phase
// (skse64 2.3.1 PluginManager.cpp:150-170), so the hook is there before nearly every other plugin's DllMain.
// The hook only reads window text and writes a file; it never blocks, changes or answers a dialog.
#include "common.h"
#include "evidence.h"

#include <tlhelp32.h>

#include <ctime>

namespace bridge
{
	namespace
	{
		HHOOK        g_hook = nullptr;
		Version      g_game{};
		std::wstring g_legacyDir;  // lowercase, trailing backslash
		HWND         g_lastBox = nullptr;
		bool         g_ranDone = false;

		std::wstring lower_w(std::wstring s)
		{
			for (auto& c : s) {
				c = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
			}
			return s;
		}

		std::wstring module_path(HMODULE m)
		{
			std::wstring p(1024, L'\0');
			const DWORD  n = GetModuleFileNameW(m, p.data(), static_cast<DWORD>(p.size()));
			p.resize(n < p.size() ? n : 0);
			return p;
		}

		HMODULE own_module()
		{
			HMODULE m = nullptr;
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&own_module), &m);
			return m;
		}

		bool is_plugin(HMODULE m)
		{
			return m && m != own_module() && m != GetModuleHandleW(nullptr) &&
			       (GetProcAddress(m, "SKSEPlugin_Load") || GetProcAddress(m, "SKSEPlugin_Version") || GetProcAddress(m, "SKSEPlugin_Query"));
		}

		// Hosted by the bridge (or sitting in the Legacy folder): not a plugin SKSE loaded.
		bool is_hosted(HMODULE m, const std::wstring& path)
		{
			const std::wstring p = lower_w(path);
			return skse_proxy_hosts(m) || (!g_legacyDir.empty() && p.size() > g_legacyDir.size() && p.compare(0, g_legacyDir.size(), g_legacyDir) == 0);
		}

		std::wstring file_part(const std::wstring& path)
		{
			const auto s = path.find_last_of(L"\\/");
			return s == std::wstring::npos ? path : path.substr(s + 1);
		}

		bool library_installed()
		{
			const std::wstring dir = game_dir() + L"Data\\SKSE\\Plugins\\";
			const std::wstring v = g_game.wstr(L'-');
			return file_exists(dir + L"versionlib-" + v + L".bin") || file_exists(dir + L"version-" + v + L".bin");
		}

		evidence::Record record_of(HMODULE m, const std::wstring& path, evidence::Kind kind)
		{
			evidence::Record r;
			r.kind = kind;
			r.game = g_game.pack();
			r.file = narrow(file_part(path));
			const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(m);
			const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const std::uint8_t*>(m) + dos->e_lfanew);
			r.stamp = nt->FileHeader.TimeDateStamp;
			WIN32_FILE_ATTRIBUTE_DATA fa{};
			if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
				r.size = (static_cast<std::uint64_t>(fa.nFileSizeHigh) << 32) | fa.nFileSizeLow;
			}
			r.when = static_cast<std::uint64_t>(std::time(nullptr));
			return r;
		}

		std::wstring ledger_path() { return log_dir() + evidence::kFileName; }

		bool write_text(const std::wstring& path, const std::string& text, bool append)
		{
			const HANDLE h = CreateFileW(path.c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, nullptr, append ? OPEN_ALWAYS : CREATE_ALWAYS,
				FILE_ATTRIBUTE_NORMAL, nullptr);
			if (h == INVALID_HANDLE_VALUE) {
				return false;
			}
			DWORD      done = 0;
			const bool ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &done, nullptr) && done == text.size();
			CloseHandle(h);
			return ok;
		}

		void on_box(HWND box)
		{
			wchar_t cap[256] = L"", body[1024] = L"";
			GetWindowTextW(box, cap, 256);
			GetDlgItemTextW(box, 0xFFFF, body, 1024);  // the text control of a MessageBox dialog
			HMODULE culprit = nullptr;
			void*   frames[62]{};
			const USHORT n = CaptureStackBackTrace(0, 62, frames, nullptr);
			for (USHORT i = 0; i < n && !culprit; ++i) {
				HMODULE m = nullptr;
				if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(frames[i]), &m) &&
					is_plugin(m)) {
					culprit = m;
				}
			}
			const char* how = "call stack";
			if (!culprit && cap[0]) {
				HMODULE m = GetModuleHandleW(cap);  // CommonLib: the caption is the plugin's file name
				if (is_plugin(m)) {
					culprit = m;
					how = "caption";
				}
			}
			std::string text = narrow(cap);
			text += text.empty() ? "" : ": ";
			text += narrow(body);
			if (text.size() > 700) {
				text.resize(700);
			}
			if (!culprit) {
				logf("[observe] message box \"%s\" (no SKSE plugin on the call stack; not recorded)", text.c_str());
				return;
			}
			const std::wstring path = module_path(culprit);
			if (is_hosted(culprit, path)) {
				logf("[observe] message box from hosted plugin %s: \"%s\" (not recorded: SKSE did not load it)", narrow(file_part(path)).c_str(), text.c_str());
				return;
			}
			evidence::Record r = record_of(culprit, path, evidence::Kind::message);
			r.text = text;
			r.libraryMissing = !library_installed();
			const bool ok = write_text(ledger_path(), evidence::line(r) + "\r\n", true);
			logf("[observe] message box from %s (found by %s), loaded directly by SKSE: \"%s\"%s%s%s", r.file.c_str(), how, text.c_str(),
				evidence::address_library_error(text) ? " [Address Library error]" : "",
				r.libraryMissing ? " [no Address Library file for this game is installed]" : "", ok ? "; recorded" : "; could NOT be recorded");
		}

		LRESULT CALLBACK cbt_proc(int code, WPARAM wp, LPARAM lp)
		{
			if (code == HCBT_ACTIVATE) {
				const HWND w = reinterpret_cast<HWND>(wp);
				wchar_t    cls[16] = L"";
				if (w != g_lastBox && GetClassNameW(w, cls, 16) && std::wcscmp(cls, L"#32770") == 0) {
					g_lastBox = w;
					on_box(w);
				}
			}
			return CallNextHookEx(nullptr, code, wp, lp);
		}
	}

	void observe_install(const std::wstring& legacyDir, const Version& game)
	{
		if (g_hook) {
			return;
		}
		g_game = game;
		g_legacyDir = lower_w(legacyDir);
		g_hook = SetWindowsHookExW(WH_CBT, &cbt_proc, nullptr, GetCurrentThreadId());
		logf("[observe] %s (records to %s)", g_hook ? "watching message boxes of directly loaded plugins on this thread" : "could not install the hook",
			narrow(ledger_path()).c_str());
	}

	std::vector<evidence::Record> observe_read()
	{
		std::vector<std::uint8_t> b;
		std::string               err;
		if (!read_file(log_dir() + evidence::kFileName, b, err)) {
			return {};
		}
		return evidence::parse(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
	}

	void observe_ran()
	{
		if (g_ranDone || !g_game.pack()) {
			return;
		}
		g_ranDone = true;
		auto         all = observe_read();
		std::size_t  count = 0;
		const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
		if (snap == INVALID_HANDLE_VALUE) {
			logf("[observe] module list unavailable (%lu); nothing recorded", static_cast<unsigned long>(GetLastError()));
			return;
		}
		MODULEENTRY32W me{};
		me.dwSize = sizeof(me);
		for (BOOL more = Module32FirstW(snap, &me); more; more = Module32NextW(snap, &me)) {
			const HMODULE m = me.hModule;
			if (!is_plugin(m)) {
				continue;
			}
			const std::wstring path = module_path(m);
			if (path.empty() || is_hosted(m, path)) {
				continue;
			}
			all.push_back(record_of(m, path, evidence::Kind::ran));
			++count;
		}
		CloseHandle(snap);
		std::string out;
		for (const auto& r : evidence::compact(all)) {
			out += evidence::line(r) + "\r\n";
		}
		const bool ok = write_text(ledger_path(), out, false);
		logf("[observe] main menu reached: %zu plugin(s) loaded directly by SKSE recorded as running on %s%s", count, g_game.str('.').c_str(),
			ok ? "" : " (could NOT write the record file)");
	}
}
