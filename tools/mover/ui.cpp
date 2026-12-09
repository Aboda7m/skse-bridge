// SKSE-Bridge Mover: Win32 UI helpers. See ui.h.
#include "ui.h"

#include <commctrl.h>

#include <algorithm>
#include <iterator>

namespace mover::ui
{
	namespace
	{
		template <class F>
		F proc(const wchar_t* module, const char* name)
		{
			const HMODULE m = GetModuleHandleW(module);
			return m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
		}

		bool high_contrast()
		{
			HIGHCONTRASTW hc{};
			hc.cbSize = sizeof(hc);
			return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
		}

		LPCWSTR td_icon(Icon i)
		{
			switch (i) {
			case Icon::info: return TD_INFORMATION_ICON;
			case Icon::warning: return TD_WARNING_ICON;
			case Icon::error: return TD_ERROR_ICON;
			case Icon::shield: return TD_SHIELD_ICON;
			case Icon::none: break;
			}
			return nullptr;
		}

		LPCWSTR sys_icon(Icon i)
		{
			switch (i) {
			case Icon::warning: return IDI_WARNING;
			case Icon::error: return IDI_ERROR;
			case Icon::shield: return IDI_SHIELD;
			case Icon::info: return IDI_INFORMATION;
			case Icon::none: break;
			}
			return nullptr;
		}

		struct CallbackData
		{
			const Dialog* d;
		};

		HRESULT CALLBACK td_callback(HWND w, UINT msg, WPARAM wp, LPARAM, LONG_PTR ref)
		{
			const auto* cd = reinterpret_cast<const CallbackData*>(ref);
			if (!cd || !cd->d->requireVerification) {
				return S_OK;
			}
			if (msg == TDN_CREATED || msg == TDN_VERIFICATION_CLICKED) {
				const BOOL on = msg == TDN_VERIFICATION_CLICKED ? static_cast<BOOL>(wp) : FALSE;
				for (const auto& b : cd->d->buttons) {
					SendMessageW(w, TDM_ENABLE_BUTTON, static_cast<WPARAM>(b.id), on);
				}
			}
			return S_OK;
		}
	}

	Theme make_theme()
	{
		Theme t;
		t.highContrast = high_contrast();
		t.window = GetSysColor(COLOR_WINDOW);
		t.text = GetSysColor(COLOR_WINDOWTEXT);
		if (t.highContrast) {
			t.subtle = GetSysColor(COLOR_GRAYTEXT);
			t.band = GetSysColor(COLOR_BTNFACE);
			t.border = GetSysColor(COLOR_WINDOWFRAME);
			t.accent = GetSysColor(COLOR_HIGHLIGHT);
			t.accentPressed = GetSysColor(COLOR_HIGHLIGHT);
			t.accentText = GetSysColor(COLOR_HIGHLIGHTTEXT);
			t.buttonFace = GetSysColor(COLOR_BTNFACE);
			t.buttonPressed = GetSysColor(COLOR_BTNSHADOW);
			t.buttonBorder = GetSysColor(COLOR_WINDOWFRAME);
			t.disabledFace = GetSysColor(COLOR_BTNFACE);
			t.disabledText = GetSysColor(COLOR_GRAYTEXT);
			return t;
		}
		t.subtle = RGB(96, 96, 96);
		t.band = RGB(243, 243, 243);
		t.border = RGB(224, 224, 224);
		t.accent = RGB(0, 95, 184);
		t.accentPressed = RGB(0, 70, 140);
		t.accentText = RGB(255, 255, 255);
		t.buttonFace = RGB(253, 253, 253);
		t.buttonPressed = RGB(232, 232, 232);
		t.buttonBorder = RGB(204, 204, 204);
		t.disabledFace = RGB(236, 236, 236);
		t.disabledText = RGB(150, 150, 150);
		return t;
	}

	ToneColors tone(const Theme& t, Tone k)
	{
		if (t.highContrast) {
			return { t.text, t.window };
		}
		switch (k) {
		case Tone::accent: return { RGB(0, 84, 166), RGB(224, 238, 255) };
		case Tone::ok: return { RGB(16, 110, 16), RGB(223, 246, 221) };
		case Tone::warn: return { RGB(131, 76, 0), RGB(255, 244, 206) };
		case Tone::error: return { RGB(164, 38, 44), RGB(253, 231, 233) };
		case Tone::legacy: return { RGB(92, 46, 145), RGB(240, 232, 250) };
		case Tone::muted: return { RGB(120, 120, 120), t.window };
		case Tone::blocked: return { RGB(64, 64, 64), RGB(228, 228, 228) };
		case Tone::neutral: break;
		}
		return { RGB(64, 64, 64), RGB(240, 240, 240) };
	}

	UINT dpi_of(HWND w)
	{
		using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
		static const auto fn = proc<GetDpiForWindowFn>(L"user32.dll", "GetDpiForWindow");
		if (fn && w) {
			if (const UINT d = fn(w)) {
				return d;
			}
		}
		const HDC dc = GetDC(nullptr);
		const int d = GetDeviceCaps(dc, LOGPIXELSY);
		ReleaseDC(nullptr, dc);
		return d > 0 ? static_cast<UINT>(d) : 96;
	}

	void Fonts::destroy()
	{
		for (HFONT* f : { &body, &bold, &caption, &heading, &title }) {
			if (*f) {
				DeleteObject(*f);
				*f = nullptr;
			}
		}
	}

	Fonts make_fonts(UINT dpi)
	{
		NONCLIENTMETRICSW ncm{};
		ncm.cbSize = sizeof(ncm);
		using ForDpiFn = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT);
		static const auto forDpi = proc<ForDpiFn>(L"user32.dll", "SystemParametersInfoForDpi");
		if (!forDpi || !forDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi)) {
			SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
			const HDC dc = GetDC(nullptr);
			const int sys = GetDeviceCaps(dc, LOGPIXELSY);
			ReleaseDC(nullptr, dc);
			ncm.lfMessageFont.lfHeight = MulDiv(ncm.lfMessageFont.lfHeight, static_cast<int>(dpi), sys > 0 ? sys : 96);
		}
		LOGFONTW base = ncm.lfMessageFont;
		base.lfQuality = CLEARTYPE_QUALITY;
		auto make = [&](int percent, LONG weight) {
			LOGFONTW lf = base;
			lf.lfHeight = MulDiv(base.lfHeight, percent, 100);
			lf.lfWeight = weight;
			return CreateFontIndirectW(&lf);
		};
		Fonts f;
		f.body = make(100, base.lfWeight);
		f.bold = make(100, FW_SEMIBOLD);
		f.caption = make(92, base.lfWeight);
		f.heading = make(115, FW_SEMIBOLD);
		f.title = make(160, FW_SEMIBOLD);
		return f;
	}

	void draw_button(const DRAWITEMSTRUCT& d, const Theme& t, HFONT font, bool primary, COLORREF behind, UINT dpi)
	{
		const HDC  dc = d.hDC;
		RECT       rc = d.rcItem;
		const bool disabled = (d.itemState & ODS_DISABLED) != 0;
		const bool down = (d.itemState & ODS_SELECTED) != 0;
		const bool focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
		wchar_t    text[256]{};
		GetWindowTextW(d.hwndItem, text, static_cast<int>(std::size(text)));

		if (t.highContrast) {
			DrawFrameControl(dc, &rc, DFC_BUTTON, DFCS_BUTTONPUSH | (down ? DFCS_PUSHED : 0) | (disabled ? DFCS_INACTIVE : 0));
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, GetSysColor(disabled ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
			const HGDIOBJ old = SelectObject(dc, font);
			DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			SelectObject(dc, old);
			if (focus) {
				InflateRect(&rc, -scale(3, dpi), -scale(3, dpi));
				DrawFocusRect(dc, &rc);
			}
			return;
		}

		const HBRUSH back = CreateSolidBrush(behind);
		FillRect(dc, &rc, back);
		DeleteObject(back);

		COLORREF fill, border, fore;
		if (disabled) {
			fill = t.disabledFace;
			border = t.disabledFace;
			fore = t.disabledText;
		} else if (primary) {
			fill = down ? t.accentPressed : t.accent;
			border = fill;
			fore = t.accentText;
		} else {
			fill = down ? t.buttonPressed : t.buttonFace;
			border = t.buttonBorder;
			fore = t.text;
		}
		const HBRUSH  br = CreateSolidBrush(fill);
		const HPEN    pen = CreatePen(PS_SOLID, 1, border);
		const HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
		const int     r = scale(8, dpi);
		RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, r, r);
		SelectObject(dc, ob);
		SelectObject(dc, op);
		DeleteObject(br);
		DeleteObject(pen);

		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, fore);
		const HGDIOBJ of = SelectObject(dc, font);
		RECT          tr = rc;
		if (down) {
			OffsetRect(&tr, 0, 1);
		}
		DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
		SelectObject(dc, of);
		if (focus) {
			InflateRect(&rc, -scale(3, dpi), -scale(3, dpi));
			SetTextColor(dc, primary ? t.accentText : t.text);
			DrawFocusRect(dc, &rc);
		}
	}

	void draw_banner(HDC dc, const RECT& rc, const Theme& t, Tone k, Icon icon, const std::wstring& text, HFONT font, UINT dpi)
	{
		const ToneColors c = tone(t, k);
		const HBRUSH     bg = CreateSolidBrush(c.bg);
		FillRect(dc, &rc, bg);
		DeleteObject(bg);
		if (t.highContrast) {
			FrameRect(dc, &rc, GetSysColorBrush(COLOR_WINDOWTEXT));
		} else {
			RECT         bar{ rc.left, rc.top, rc.left + scale(4, dpi), rc.bottom };
			const HBRUSH b = CreateSolidBrush(c.text);
			FillRect(dc, &bar, b);
			DeleteObject(b);
		}
		int x = rc.left + scale(14, dpi);
		if (const LPCWSTR id = sys_icon(icon)) {
			const int sz = scale(20, dpi);
			HICON     h = nullptr;
			using ScaleDownFn = HRESULT(WINAPI*)(HINSTANCE, PCWSTR, int, int, HICON*);
			static const auto scaleDown = proc<ScaleDownFn>(L"comctl32.dll", "LoadIconWithScaleDown");
			const bool        owned = scaleDown && SUCCEEDED(scaleDown(nullptr, id, sz, sz, &h)) && h;
			if (!owned) {
				h = LoadIconW(nullptr, id);
			}
			if (h) {
				DrawIconEx(dc, x, rc.top + (rc.bottom - rc.top - sz) / 2, h, sz, sz, 0, nullptr, DI_NORMAL);
				if (owned) {
					DestroyIcon(h);
				}
			}
			x += sz + scale(10, dpi);
		}
		RECT tr{ x, rc.top + scale(6, dpi), rc.right - scale(10, dpi), rc.bottom - scale(6, dpi) };
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, t.text);
		const HGDIOBJ of = SelectObject(dc, font);
		// vertically centred when it fits on fewer lines
		RECT measure = tr;
		DrawTextW(dc, text.c_str(), -1, &measure, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
		const int h = measure.bottom - measure.top, room = tr.bottom - tr.top;
		if (h < room) {
			tr.top += (room - h) / 2;
		}
		DrawTextW(dc, text.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_END_ELLIPSIS);
		SelectObject(dc, of);
	}

	int show(HWND owner, const Dialog& d)
	{
		using TaskDialogIndirectFn = HRESULT(WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);
		static const auto tdi = proc<TaskDialogIndirectFn>(L"comctl32.dll", "TaskDialogIndirect");
		if (tdi) {
			std::vector<TASKDIALOG_BUTTON> btns;
			for (const auto& b : d.buttons) {
				btns.push_back({ b.id, b.text.c_str() });
			}
			TASKDIALOGCONFIG c{};
			c.cbSize = sizeof(c);
			c.hwndParent = owner;
			c.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT | (d.cancel ? TDF_ALLOW_DIALOG_CANCELLATION : 0) |
			            (d.expandedOpen ? TDF_EXPANDED_BY_DEFAULT : 0);
			c.dwCommonButtons = (d.cancel ? TDCBF_CANCEL_BUTTON : 0) | (d.ok || (btns.empty() && !d.cancel) ? TDCBF_OK_BUTTON : 0);
			c.pszWindowTitle = d.title.c_str();
			c.pszMainIcon = td_icon(d.icon);
			c.pszMainInstruction = d.instruction.empty() ? nullptr : d.instruction.c_str();
			c.pszContent = d.content.empty() ? nullptr : d.content.c_str();
			c.pszExpandedInformation = d.expanded.empty() ? nullptr : d.expanded.c_str();
			c.pszExpandedControlText = d.collapseLabel.empty() ? nullptr : d.collapseLabel.c_str();
			c.pszCollapsedControlText = d.expandLabel.empty() ? nullptr : d.expandLabel.c_str();
			c.pszFooter = d.footer.empty() ? nullptr : d.footer.c_str();
			c.pszFooterIcon = td_icon(d.footerIcon);
			c.pszVerificationText = d.verification.empty() ? nullptr : d.verification.c_str();
			c.cButtons = static_cast<UINT>(btns.size());
			c.pButtons = btns.empty() ? nullptr : btns.data();
			c.nDefaultButton = d.defaultId ? d.defaultId : (btns.empty() ? 0 : btns.front().nButtonID);
			CallbackData cd{ &d };
			c.pfCallback = td_callback;
			c.lpCallbackData = reinterpret_cast<LONG_PTR>(&cd);
			int button = 0;
			if (SUCCEEDED(tdi(&c, &button, nullptr, nullptr))) {
				return button;
			}
		}
		// Fallback: a message box with everything in its text.
		std::wstring text = d.instruction;
		for (const std::wstring* s : { &d.content, &d.expanded, &d.footer }) {
			if (!s->empty()) {
				text += (text.empty() ? L"" : L"\n\n") + *s;
			}
		}
		if (d.requireVerification && !d.verification.empty()) {
			text += L"\n\nPress OK only if: " + d.verification;
		}
		UINT flags = d.icon == Icon::error ? MB_ICONERROR : d.icon == Icon::warning ? MB_ICONWARNING : MB_ICONINFORMATION;
		flags |= d.buttons.empty() ? (d.cancel ? MB_OKCANCEL : MB_OK) : MB_OKCANCEL;
		if (!d.buttons.empty() && d.defaultId == IDCANCEL) {
			flags |= MB_DEFBUTTON2;
		}
		const int r = MessageBoxW(owner, text.c_str(), d.title.c_str(), flags);
		if (r == IDOK && !d.buttons.empty()) {
			return d.buttons.front().id;
		}
		return r == IDOK ? IDOK : IDCANCEL;
	}
}
