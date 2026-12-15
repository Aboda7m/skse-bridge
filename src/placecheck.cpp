// Startup check: SKSE plugins in the wrong folder for the running game (placement.h decides), before any other plugin
// runs (SKSEPlugin_Preload, SKSE 2.2.7+), else at the start of SKSEPlugin_Load. On request the game closes and
// SKSE-Bridge-Mover.exe opens with the findings; the files are moved by the Mover, never from inside the game (under
// Mod Organizer the game sees a virtual Data folder, and a move there would land in MO2's overwrite folder).
#include "common.h"
#include "alprobe.h"
#include "idscan.h"

// common.h uses WIN32_LEAN_AND_MEAN, which leaves out OLE: objbase.h defines `interface`, which exdisp.h needs (MSVC).
#include <objbase.h>
#include <shlobj.h>
#include <exdisp.h>
#include <shldisp.h>
#include <intrin.h>

namespace bridge
{
	namespace
	{
		// shlguid.h SID_STopLevelBrowser, defined here so no extra import library is needed.
		constexpr GUID kSidTopLevelBrowser = { 0x4C96BE40, 0x915C, 0x11CF, { 0x99, 0xD3, 0x00, 0xAA, 0x00, 0x4A, 0xE8, 0x37 } };

		struct Item
		{
			std::wstring      file;
			bool              inLegacy{ false };
			std::string       sha256;
			placement::Result res;
		};

		std::vector<std::wstring> dlls_in(const std::wstring& dir)
		{
			std::vector<std::wstring> out;
			WIN32_FIND_DATAW          fd{};
			const HANDLE              h = FindFirstFileW((dir + L"*.dll").c_str(), &fd);
			if (h == INVALID_HANDLE_VALUE) {
				return out;
			}
			do {
				if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
					out.emplace_back(fd.cFileName);
				}
			} while (FindNextFileW(h, &fd));
			FindClose(h);
			std::sort(out.begin(), out.end());
			return out;
		}

		std::wstring ignore_path() { return game_dir() + L"Data\\SKSE\\Plugins\\SKSE-Bridge\\placement-ignore.txt"; }

		std::vector<std::string> read_lines(const std::wstring& path)
		{
			std::vector<std::string>  out;
			std::vector<std::uint8_t> b;
			std::string               err;
			if (!read_file(path, b, err)) {
				return out;
			}
			std::string line;
			for (const auto ch : b) {
				if (ch == '\n') {
					while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
						line.pop_back();
					}
					if (!line.empty()) {
						out.push_back(line);
					}
					line.clear();
				} else {
					line += static_cast<char>(ch);
				}
			}
			if (!line.empty()) {
				out.push_back(line);
			}
			return out;
		}

		bool write_text(const std::wstring& path, const std::string& text, bool append)
		{
			const auto slash = path.find_last_of(L'\\');
			if (slash != std::wstring::npos) {
				SHCreateDirectoryExW(nullptr, path.substr(0, slash).c_str(), nullptr);
			}
			const HANDLE h = CreateFileW(path.c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, nullptr,
				append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (h == INVALID_HANDLE_VALUE) {
				return false;
			}
			DWORD      n = 0;
			const BOOL ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr);
			CloseHandle(h);
			return ok && n == text.size();
		}

		std::string ignore_key(const Item& it) { return narrow(it.file) + "|" + it.sha256; }

		// This DLL's path as the loader recorded it. Under Mod Organizer that is the real file in the mod folder;
		// GetModuleFileNameW reports the virtual Data path instead. Read from the loader list (x64 PEB layout).
		std::wstring own_real_path()
		{
			HMODULE self = nullptr;
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&own_real_path), &self);
			struct UStr
			{
				USHORT Length, MaximumLength;
				PWSTR  Buffer;
			};
			const auto peb = reinterpret_cast<const std::uint8_t*>(__readgsqword(0x60));
			const auto ldr = *reinterpret_cast<const std::uint8_t* const*>(peb + 0x18);           // PEB.Ldr
			const auto head = reinterpret_cast<const LIST_ENTRY*>(ldr + 0x20);                   // InMemoryOrderModuleList
			for (auto e = head->Flink; e && e != head; e = e->Flink) {
				const auto entry = reinterpret_cast<const std::uint8_t*>(e) - 0x10;  // LDR_DATA_TABLE_ENTRY.InMemoryOrderLinks
				if (*reinterpret_cast<void* const*>(entry + 0x30) == self) {                       // DllBase
					const auto& name = *reinterpret_cast<const UStr*>(entry + 0x48);                 // FullDllName
					if (name.Buffer && name.Length) {
						return std::wstring(name.Buffer, name.Length / sizeof(wchar_t));
					}
				}
			}
			wchar_t buf[MAX_PATH * 2]{};
			GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
			return buf;
		}

		std::wstring dir_of(const std::wstring& p)
		{
			const auto s = p.find_last_of(L"\\/");
			return s == std::wstring::npos ? std::wstring() : p.substr(0, s + 1);
		}

		// Started by Explorer, not by the game: a child of the game would inherit Mod Organizer's virtual file system.
		bool launch_via_explorer(const std::wstring& exe, const std::wstring& args, std::string& err)
		{
			const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			bool          ok = false;
			IShellWindows* sw = nullptr;
			IDispatch*     desk = nullptr;
			IServiceProvider* sp = nullptr;
			IShellBrowser* sb = nullptr;
			IShellView*    sv = nullptr;
			IDispatch*     bg = nullptr;
			IShellFolderViewDual* fvd = nullptr;
			IDispatch*     app = nullptr;
			IShellDispatch2* sd = nullptr;
			HRESULT        hr = CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&sw));
			if (SUCCEEDED(hr)) {
				VARIANT loc{}, root{};
				long    hwnd = 0;
				hr = sw->FindWindowSW(&loc, &root, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desk);
				if (hr == S_FALSE || !desk) {
					hr = E_FAIL;
				}
			}
			if (SUCCEEDED(hr)) {
				hr = desk->QueryInterface(IID_PPV_ARGS(&sp));
			}
			if (SUCCEEDED(hr)) {
				hr = sp->QueryService(kSidTopLevelBrowser, IID_PPV_ARGS(&sb));
			}
			if (SUCCEEDED(hr)) {
				hr = sb->QueryActiveShellView(&sv);
			}
			if (SUCCEEDED(hr)) {
				hr = sv->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&bg));
			}
			if (SUCCEEDED(hr)) {
				hr = bg->QueryInterface(IID_PPV_ARGS(&fvd));
			}
			if (SUCCEEDED(hr)) {
				hr = fvd->get_Application(&app);
			}
			if (SUCCEEDED(hr)) {
				hr = app->QueryInterface(IID_PPV_ARGS(&sd));
			}
			if (SUCCEEDED(hr)) {
				BSTR    file = SysAllocString(exe.c_str());
				VARIANT vArgs{}, vDir{}, vOp{}, vShow{};
				vArgs.vt = VT_BSTR;
				vArgs.bstrVal = SysAllocString(args.c_str());
				vDir.vt = VT_BSTR;
				vDir.bstrVal = SysAllocString(dir_of(exe).c_str());
				vOp.vt = VT_BSTR;
				vOp.bstrVal = SysAllocString(L"open");
				vShow.vt = VT_INT;
				vShow.intVal = SW_SHOWNORMAL;
				hr = sd->ShellExecute(file, vArgs, vDir, vOp, vShow);
				SysFreeString(file);
				VariantClear(&vArgs);
				VariantClear(&vDir);
				VariantClear(&vOp);
				ok = SUCCEEDED(hr);
			}
			if (!ok) {
				char b[64];
				std::snprintf(b, sizeof(b), "Explorer launch failed (HRESULT 0x%08lX)", static_cast<unsigned long>(hr));
				err = b;
			}
			for (IUnknown* u : { static_cast<IUnknown*>(sd), static_cast<IUnknown*>(app), static_cast<IUnknown*>(fvd), static_cast<IUnknown*>(bg),
					 static_cast<IUnknown*>(sv), static_cast<IUnknown*>(sb), static_cast<IUnknown*>(sp), static_cast<IUnknown*>(desk),
					 static_cast<IUnknown*>(sw) }) {
				if (u) {
					u->Release();
				}
			}
			if (SUCCEEDED(init)) {
				CoUninitialize();
			}
			return ok;
		}

		bool launch_direct(const std::wstring& exe, const std::wstring& args, std::string& err)
		{
			std::wstring        cmd = L"\"" + exe + L"\" " + args;
			STARTUPINFOW        si{};
			si.cb = sizeof(si);
			PROCESS_INFORMATION pi{};
			if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir_of(exe).c_str(), &si, &pi)) {
				err += "; CreateProcess failed (" + std::to_string(GetLastError()) + ")";
				return false;
			}
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			return true;
		}

		std::wstring find_mover(const std::wstring& bridgeDll)
		{
			const std::wstring d = dir_of(bridgeDll);
			for (const auto& c : { d + L"SKSE-Bridge\\SKSE-Bridge-Mover.exe", d + L"SKSE-Bridge-Mover.exe" }) {
				if (file_exists(c)) {
					return c;
				}
			}
			return {};
		}

		std::string bullet_list(const std::vector<const Item*>& v)
		{
			std::string s;
			std::size_t n = 0;
			for (const auto* it : v) {
				if (++n > 10) {
					s += "    ... and " + std::to_string(v.size() - 10) + " more (see SKSE-Bridge.log)\n";
					break;
				}
				s += "  - " + narrow(it->file) + ": " + it->res.text + "\n";
			}
			return s;
		}

		int message_box(const std::string& text, UINT flags)
		{
			return MessageBoxW(nullptr, widen(text).c_str(), L"SKSE-Bridge: plugin folders", flags | MB_TOPMOST | MB_SETFOREGROUND);
		}
	}

	void placement_check(const PlacementCheck& p)
	{
		if (GetPrivateProfileIntW(L"Placement", L"check_on_startup", 1, p.ini.c_str()) == 0) {
			logf("placement: check_on_startup=0, not checked");
			return;
		}
		const std::uint32_t game = p.game.pack();
		if (!p.game.at_least(1, 6, 0)) {
			logf("placement: game version unknown, not checked");
			return;
		}
		const std::wstring root = game_dir() + L"Data\\SKSE\\Plugins\\";
		if (iequals(root, p.legacyDir)) {
			return;
		}
		const DWORD       t0 = GetTickCount();
		std::vector<Item> items;
		for (int pass = 0; pass < 2; ++pass) {
			const std::wstring dir = pass ? p.legacyDir : root;
			for (const auto& f : dlls_in(dir)) {
				const PeReport rep = inspect_pe(dir + f);
				Item           it;
				it.file = f;
				it.inLegacy = pass == 1;
				it.sha256 = rep.sha256;
				it.res = placement::place(facts_of(rep, f), game, p.legacyRuntime.pack(), it.inLegacy, p.force, p.skseVersion);
				// On 1.7, where SKSE loads the plugin but its CommonLib loader is not known from its markers, read the
				// loader's format check from its code (the same analysis as the Mover's; ~10-50 ms per DLL, only these).
				if (placement::loader_matters(it.res, game, it.inLegacy) && !it.res.strong &&
					(it.res.advice == placement::Advice::toLegacy || it.res.advice == placement::Advice::toPlugins)) {
					std::vector<std::uint8_t> bytes;
					std::string               err;
					idscan::Image             img;
					if (read_file(dir + f, bytes, err) && idscan::parse(bytes, img)) {
						const auto pr = alprobe::probe(img);
						logf("placement: %s%s loader: %s (%s)", it.inLegacy ? "Legacy\\" : "", narrow(f).c_str(), alprobe::verdict_name(pr.verdict),
							pr.why.c_str());
						placement::apply_loader(it.res,
							pr.verdict == alprobe::Verdict::readsV5 ? placement::Loader::readsV5
							: pr.verdict == alprobe::Verdict::noV5  ? placement::Loader::noV5
							                                        : placement::Loader::unknown,
							game, it.inLegacy);
					}
				}
				items.push_back(std::move(it));
			}
		}

		std::vector<const Item*> toLegacy, toPlugins;
		std::size_t              nRoot = 0, nLegacy = 0, quiet = 0;
		const auto               ignored = read_lines(ignore_path());
		for (const auto& it : items) {
			(it.inLegacy ? nLegacy : nRoot)++;
			const auto a = it.res.advice;
			if (a == placement::Advice::none || a == placement::Advice::ok) {
				continue;
			}
			logf("placement: %s%s %s [%s%s]: %s", it.inLegacy ? "Legacy\\" : "", narrow(it.file).c_str(), it.sha256.substr(0, 12).c_str(),
				it.res.strong ? "" : "unclear, not suggested: ", placement::advice_name(a), it.res.text.c_str());
			if (!it.res.strong || (a != placement::Advice::toLegacy && a != placement::Advice::toPlugins)) {
				continue;
			}
			if (std::find(ignored.begin(), ignored.end(), ignore_key(it)) != ignored.end()) {
				++quiet;
				continue;
			}
			(a == placement::Advice::toLegacy ? toLegacy : toPlugins).push_back(&it);
		}
		logf("placement: %zu DLL(s) in Data\\SKSE\\Plugins, %zu in Legacy, checked for %s at %s in %lu ms: %zu should move to Legacy, %zu "
			 "can leave Legacy%s",
			nRoot, nLegacy, p.game.str('.').c_str(), p.phase, static_cast<unsigned long>(GetTickCount() - t0), toLegacy.size(), toPlugins.size(),
			quiet ? (", " + std::to_string(quiet) + " more not asked about again (placement-ignore.txt)").c_str() : "");
		if (toLegacy.empty() && toPlugins.empty()) {
			return;
		}

		std::string text = "SKSE-Bridge found SKSE plugins in the wrong folder for Skyrim " + placement::ver_short(game) + ".\n\n";
		if (!toLegacy.empty()) {
			text += "Should be in Data\\SKSE\\Plugins\\Legacy (SKSE-Bridge runs them):\n" + bullet_list(toLegacy) + "\n";
		}
		if (!toPlugins.empty()) {
			text += "Should be back in Data\\SKSE\\Plugins (SKSE loads them itself):\n" + bullet_list(toPlugins) + "\n";
		}
		text += "Yes: close the game now and open SKSE-Bridge Mover with these plugins ticked. Start the game again from your mod "
		        "manager afterwards.\n"
		        "No: continue this time.\n"
		        "Cancel: continue, and do not ask again about these files.";
		const int choice = message_box(text, MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON1);
		if (choice == IDCANCEL) {
			std::string add;
			for (const auto* v : { &toLegacy, &toPlugins }) {
				for (const auto* it : *v) {
					add += ignore_key(*it) + "\r\n";
				}
			}
			const bool okWrite = write_text(ignore_path(), add, true);
			logf("placement: not asking again about %zu file(s)%s", toLegacy.size() + toPlugins.size(), okWrite ? "" : " (could not write placement-ignore.txt)");
			return;
		}
		if (choice != IDYES) {
			logf("placement: continuing (user chose No)");
			return;
		}

		const std::wstring self = own_real_path();
		const std::wstring list = log_dir() + L"SKSE-Bridge-placement.txt";
		std::string        out = "SKSE-Bridge placement v1\r\n";
		out += "game=" + p.game.str('.') + "\r\n";
		out += "legacy_runtime=" + p.legacyRuntime.str('.') + "\r\n";
		out += "skse=" + Version::unpack(p.skseVersion).str('.') + "\r\n";
		out += "pid=" + std::to_string(GetCurrentProcessId()) + "\r\n";
		out += "bridge_dll=" + narrow(self) + "\r\n";
		out += "game_dir=" + narrow(game_dir()) + "\r\n";
		for (const auto* v : { &toLegacy, &toPlugins }) {
			for (const auto* it : *v) {
				out += std::string("item=") + placement::advice_name(it->res.advice) + "|" + narrow(it->file) + "|" + it->sha256 + "|" + it->res.text + "\r\n";
			}
		}
		const bool         listOk = write_text(list, out, false);
		const std::wstring mover = find_mover(self);
		logf("placement: list %s %s; SKSE-Bridge.dll is %s; Mover %s", narrow(list).c_str(), listOk ? "written" : "NOT written", narrow(self).c_str(),
			mover.empty() ? "not found next to it" : narrow(mover).c_str());
		std::string err = mover.empty() ? "SKSE-Bridge-Mover.exe was not found next to SKSE-Bridge.dll" : "";
		bool        started = false;
		if (!mover.empty() && listOk) {
			const std::wstring args = L"--from-bridge \"" + list + L"\"";
			started = launch_via_explorer(mover, args, err) || launch_direct(mover, args, err);
		} else if (!listOk) {
			err = "could not write " + narrow(list);
		}
		if (started) {
			logf("placement: Mover started; closing the game");
			TerminateProcess(GetCurrentProcess(), 0);
		}
		logf("placement: Mover not started: %s", err.c_str());
		const std::string fail = "SKSE-Bridge could not open the Mover: " + err +
		                         ".\n\nClose the game and run SKSE-Bridge-Mover.exe yourself (it comes with SKSE-Bridge, in "
		                         "Data\\SKSE\\Plugins\\SKSE-Bridge).\n\nClose the game now?";
		if (message_box(fail, MB_YESNO | MB_ICONERROR) == IDYES) {
			TerminateProcess(GetCurrentProcess(), 0);
		}
	}
}
