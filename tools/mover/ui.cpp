// SKSE-Bridge Mover: UI kit - themes, fonts, drawing, buttons, banner and dialogs. See ui.h.
#include "ui_internal.h"

#include <commctrl.h>
#include <objidl.h>

#include <algorithm>
#include <iterator>

// gdiplus.h uses the min / max macros that NOMINMAX removes.
namespace Gdiplus
{
	using std::max;
	using std::min;
}
#include <gdiplus.h>

namespace mover::ui
{
	namespace detail
	{
		Context& ctx()
		{
			static Context c;
			return c;
		}

		namespace
		{
			ULONG_PTR g_gdiplus = 0;

			Gdiplus::Color gp(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }
			bool           plain() { return ctx().theme && ctx().theme->highContrast; }
		}

		void fill_ellipse(HDC dc, const RECT& rc, COLORREF fill)
		{
			Gdiplus::Graphics g(dc);
			g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
			Gdiplus::SolidBrush b(gp(fill));
			g.FillEllipse(&b, static_cast<Gdiplus::REAL>(rc.left), static_cast<Gdiplus::REAL>(rc.top), static_cast<Gdiplus::REAL>(rc.right - rc.left - 1),
				static_cast<Gdiplus::REAL>(rc.bottom - rc.top - 1));
		}

		void draw_check(HDC dc, const RECT& box, COLORREF color, int penWidth)
		{
			Gdiplus::Graphics g(dc);
			g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
			Gdiplus::Pen pen(gp(color), static_cast<Gdiplus::REAL>(penWidth));
			pen.SetStartCap(Gdiplus::LineCapRound);
			pen.SetEndCap(Gdiplus::LineCapRound);
			pen.SetLineJoin(Gdiplus::LineJoinRound);
			const Gdiplus::REAL x = static_cast<Gdiplus::REAL>(box.left), y = static_cast<Gdiplus::REAL>(box.top), w = static_cast<Gdiplus::REAL>(box.right - box.left),
			                    h = static_cast<Gdiplus::REAL>(box.bottom - box.top);
			const Gdiplus::PointF p[3] = { { x + w * 0.24f, y + h * 0.52f }, { x + w * 0.43f, y + h * 0.70f }, { x + w * 0.77f, y + h * 0.32f } };
			g.DrawLines(&pen, p, 3);
		}

		void draw_chevron(HDC dc, const RECT& box, COLORREF color, bool up, int penWidth)
		{
			Gdiplus::Graphics g(dc);
			g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
			Gdiplus::Pen pen(gp(color), static_cast<Gdiplus::REAL>(penWidth));
			pen.SetStartCap(Gdiplus::LineCapRound);
			pen.SetEndCap(Gdiplus::LineCapRound);
			pen.SetLineJoin(Gdiplus::LineJoinRound);
			const Gdiplus::REAL cx = (box.left + box.right) / 2.0f, cy = (box.top + box.bottom) / 2.0f;
			const Gdiplus::REAL a = static_cast<Gdiplus::REAL>(scale(4, ctx().dpi)), b = a * 0.55f * (up ? -1.0f : 1.0f);
			const Gdiplus::PointF p[3] = { { cx - a, cy - b }, { cx, cy + b }, { cx + a, cy - b } };
			g.DrawLines(&pen, p, 3);
		}

		void draw_text(HDC dc, const std::wstring& s, RECT rc, HFONT font, COLORREF color, UINT format)
		{
			if (s.empty() || rc.right <= rc.left) {
				return;
			}
			const HGDIOBJ of = SelectObject(dc, font);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, color);
			DrawTextW(dc, s.c_str(), static_cast<int>(s.size()), &rc, format | DT_NOPREFIX);
			SelectObject(dc, of);
		}

		int text_width(HDC dc, const std::wstring& s, HFONT font)
		{
			const HGDIOBJ of = SelectObject(dc, font);
			SIZE          sz{};
			GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &sz);
			SelectObject(dc, of);
			return sz.cx;
		}

		void copy_to_clipboard(HWND owner, const std::wstring& s)
		{
			if (!OpenClipboard(owner)) {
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

		Buffered::Buffered(HWND w) : wnd(w)
		{
			target = BeginPaint(w, &ps);
			GetClientRect(w, &rc);
			dc = CreateCompatibleDC(target);
			bmp = CreateCompatibleBitmap(target, std::max<LONG>(rc.right, 1), std::max<LONG>(rc.bottom, 1));
			old = SelectObject(dc, bmp);
		}

		Buffered::~Buffered()
		{
			BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
			SelectObject(dc, old);
			DeleteObject(bmp);
			DeleteDC(dc);
			EndPaint(wnd, &ps);
		}
	}

	using namespace detail;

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

		void fill(HDC dc, const RECT& rc, COLORREF c)
		{
			const HBRUSH b = CreateSolidBrush(c);
			FillRect(dc, &rc, b);
			DeleteObject(b);
		}

		// A round badge with a glyph instead of the system icons, so both themes get the same look.
		void draw_icon(HDC dc, const RECT& rc, const Theme& t, Icon icon, HFONT font)
		{
			if (icon == Icon::none) {
				return;
			}
			const Tone      k = icon == Icon::warning ? Tone::warn : icon == Icon::error ? Tone::error : Tone::accent;
			const COLORREF  c = t.highContrast ? t.text : tone(t, k).text;
			fill_ellipse(dc, rc, c);
			const wchar_t* g = icon == Icon::info ? L"i" : icon == Icon::shield ? L"\x2713" : L"!";
			if (icon == Icon::shield) {
				RECT in = rc;
				InflateRect(&in, -(rc.right - rc.left) / 6, -(rc.bottom - rc.top) / 6);
				draw_check(dc, in, t.window, std::max(2, static_cast<int>(rc.right - rc.left) / 10));
			} else if (icon == Icon::error) {
				draw_text(dc, L"\x00D7", rc, font, t.window, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			} else {
				draw_text(dc, g, rc, font, t.window, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			}
		}
	}

	Theme make_theme(Mode m)
	{
		Theme t;
		t.highContrast = high_contrast();
		t.dark = m == Mode::dark;
		if (t.highContrast) {
			t.window = t.surface = t.input = GetSysColor(COLOR_WINDOW);
			t.text = GetSysColor(COLOR_WINDOWTEXT);
			t.subtle = GetSysColor(COLOR_WINDOWTEXT);
			t.border = t.inputBorder = t.buttonBorder = GetSysColor(COLOR_WINDOWTEXT);
			t.hover = GetSysColor(COLOR_WINDOW);
			t.selected = GetSysColor(COLOR_HIGHLIGHT);
			t.accent = t.accentHover = t.accentPressed = GetSysColor(COLOR_HIGHLIGHT);
			t.accentText = GetSysColor(COLOR_HIGHLIGHTTEXT);
			t.buttonFace = t.buttonHover = t.buttonPressed = t.disabledFace = GetSysColor(COLOR_BTNFACE);
			t.disabledText = GetSysColor(COLOR_GRAYTEXT);
			t.scrollThumb = t.scrollThumbHot = GetSysColor(COLOR_WINDOWTEXT);
			const DWORD w = t.window;
			t.dark = (GetRValue(w) * 299 + GetGValue(w) * 587 + GetBValue(w) * 114) / 1000 < 128;
			return t;
		}
		if (t.dark) {
			// Soft dark: no pure black, no pure white; the accent is the only saturated colour.
			t.window = RGB(24, 26, 30);
			t.surface = RGB(32, 35, 40);
			t.text = RGB(226, 229, 233);
			t.subtle = RGB(150, 157, 167);
			t.border = RGB(52, 56, 64);
			t.input = RGB(40, 44, 51);
			t.inputBorder = RGB(66, 71, 81);
			t.hover = RGB(42, 46, 54);
			t.selected = RGB(38, 52, 78);
			t.accent = RGB(66, 133, 244);
			t.accentHover = RGB(92, 152, 250);
			t.accentPressed = RGB(48, 108, 210);
			t.accentText = RGB(255, 255, 255);
			t.buttonFace = RGB(46, 50, 58);
			t.buttonHover = RGB(56, 61, 71);
			t.buttonPressed = RGB(38, 42, 49);
			t.buttonBorder = RGB(70, 75, 86);
			t.disabledFace = RGB(36, 39, 45);
			t.disabledText = RGB(104, 110, 120);
			t.scrollThumb = RGB(78, 84, 96);
			t.scrollThumbHot = RGB(112, 119, 133);
			return t;
		}
		t.window = RGB(246, 247, 249);
		t.surface = RGB(255, 255, 255);
		t.text = RGB(28, 31, 36);
		t.subtle = RGB(96, 103, 114);
		t.border = RGB(222, 225, 230);
		t.input = RGB(255, 255, 255);
		t.inputBorder = RGB(198, 203, 211);
		t.hover = RGB(240, 243, 247);
		t.selected = RGB(222, 235, 255);
		t.accent = RGB(26, 102, 216);
		t.accentHover = RGB(46, 120, 232);
		t.accentPressed = RGB(18, 82, 180);
		t.accentText = RGB(255, 255, 255);
		t.buttonFace = RGB(255, 255, 255);
		t.buttonHover = RGB(240, 243, 247);
		t.buttonPressed = RGB(228, 232, 238);
		t.buttonBorder = RGB(198, 203, 211);
		t.disabledFace = RGB(238, 240, 243);
		t.disabledText = RGB(160, 166, 175);
		t.scrollThumb = RGB(196, 201, 209);
		t.scrollThumbHot = RGB(160, 166, 176);
		return t;
	}

	ToneColors tone(const Theme& t, Tone k)
	{
		if (t.highContrast) {
			return { t.text, t.window };
		}
		if (t.dark) {
			switch (k) {
			case Tone::accent: return { RGB(130, 177, 255), RGB(30, 46, 74) };
			case Tone::ok: return { RGB(116, 204, 142), RGB(28, 52, 38) };
			case Tone::warn: return { RGB(236, 190, 104), RGB(60, 48, 24) };
			case Tone::error: return { RGB(248, 136, 136), RGB(68, 34, 36) };
			case Tone::legacy: return { RGB(190, 162, 255), RGB(48, 38, 76) };
			case Tone::muted: return { RGB(124, 131, 142), t.surface };
			case Tone::blocked: return { RGB(178, 184, 193), RGB(54, 58, 66) };
			case Tone::neutral: break;
			}
			return { RGB(196, 201, 208), RGB(48, 52, 60) };
		}
		switch (k) {
		case Tone::accent: return { RGB(0, 84, 166), RGB(224, 238, 255) };
		case Tone::ok: return { RGB(16, 110, 16), RGB(223, 246, 221) };
		case Tone::warn: return { RGB(131, 76, 0), RGB(255, 244, 206) };
		case Tone::error: return { RGB(164, 38, 44), RGB(253, 231, 233) };
		case Tone::legacy: return { RGB(92, 46, 145), RGB(240, 232, 250) };
		case Tone::muted: return { RGB(120, 120, 120), t.surface };
		case Tone::blocked: return { RGB(64, 64, 64), RGB(228, 228, 228) };
		case Tone::neutral: break;
		}
		return { RGB(64, 64, 64), RGB(236, 238, 241) };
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

	void init(HINSTANCE inst)
	{
		ctx().inst = inst;
		Gdiplus::GdiplusStartupInput in;
		Gdiplus::GdiplusStartup(&g_gdiplus, &in, nullptr);
		register_controls(inst);
		register_list(inst);
	}

	void shutdown()
	{
		if (g_gdiplus) {
			Gdiplus::GdiplusShutdown(g_gdiplus);
			g_gdiplus = 0;
		}
	}

	void set_context(const Theme* theme, const Fonts* fonts, UINT dpi)
	{
		ctx().theme = theme;
		ctx().fonts = fonts;
		ctx().dpi = dpi;
	}

	void apply_titlebar(HWND w, const Theme& t)
	{
		// Documented DWM attributes only, loaded by name so nothing is needed on Windows versions without them:
		// 20 DWMWA_USE_IMMERSIVE_DARK_MODE (19 before Windows 10 2004), 35 DWMWA_CAPTION_COLOR (Windows 11).
		const HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
		if (!dwm) {
			return;
		}
		using SetFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
		if (const auto set = reinterpret_cast<SetFn>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")))) {
			const BOOL dark = t.dark && !t.highContrast;
			if (FAILED(set(w, 20, &dark, sizeof(dark)))) {
				set(w, 19, &dark, sizeof(dark));
			}
			const COLORREF caption = t.highContrast ? 0xFFFFFFFF : t.window;  // 0xFFFFFFFF: the system default
			set(w, 35, &caption, sizeof(caption));
		}
		FreeLibrary(dwm);
	}

	void fill_round(HDC dc, const RECT& rc, int radius, COLORREF fillColor, COLORREF border)
	{
		if (rc.right - rc.left < 2 || rc.bottom - rc.top < 2) {
			return;
		}
		if (plain()) {
			const HBRUSH  br = CreateSolidBrush(fillColor);
			const HPEN    pen = CreatePen(PS_SOLID, 1, border);
			const HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
			Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
			SelectObject(dc, ob);
			SelectObject(dc, op);
			DeleteObject(br);
			DeleteObject(pen);
			return;
		}
		Gdiplus::Graphics g(dc);
		g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
		const Gdiplus::REAL x = rc.left + 0.5f, y = rc.top + 0.5f, w = static_cast<Gdiplus::REAL>(rc.right - rc.left - 1),
		                    h = static_cast<Gdiplus::REAL>(rc.bottom - rc.top - 1);
		const Gdiplus::REAL d = std::min({ static_cast<Gdiplus::REAL>(radius * 2), w, h });
		Gdiplus::GraphicsPath p;
		if (d < 1.0f) {
			p.AddRectangle(Gdiplus::RectF(x, y, w, h));
		} else {
			p.AddArc(x, y, d, d, 180, 90);
			p.AddArc(x + w - d, y, d, d, 270, 90);
			p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
			p.AddArc(x, y + h - d, d, d, 90, 90);
			p.CloseFigure();
		}
		Gdiplus::SolidBrush b(gp(fillColor));
		g.FillPath(&b, &p);
		Gdiplus::Pen pen(gp(border), 1.0f);
		g.DrawPath(&pen, &p);
	}

	namespace
	{
		const wchar_t kHot[] = L"SkbHot";

		LRESULT CALLBACK hover_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
		{
			switch (msg) {
			case WM_MOUSEMOVE:
				if (!GetPropW(w, kHot)) {
					SetPropW(w, kHot, reinterpret_cast<HANDLE>(1));
					TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, w, 0 };
					TrackMouseEvent(&t);
					InvalidateRect(w, nullptr, FALSE);
				}
				break;
			case WM_MOUSELEAVE:
				RemovePropW(w, kHot);
				InvalidateRect(w, nullptr, FALSE);
				break;
			case WM_LBUTTONDBLCLK:  // an owner-drawn button turns a fast second click into a double click and drops it
				return DefSubclassProc(w, WM_LBUTTONDOWN, wp, lp);
			case WM_ERASEBKGND:
				return 1;
			case WM_NCDESTROY:
				RemovePropW(w, kHot);
				RemoveWindowSubclass(w, hover_proc, id);
				break;
			}
			return DefSubclassProc(w, msg, wp, lp);
		}
	}

	void track_hover(HWND button) { SetWindowSubclass(button, hover_proc, 1, 0); }

	void draw_button(const DRAWITEMSTRUCT& d, const Theme& t, HFONT font, ButtonKind kind, COLORREF behind, UINT dpi)
	{
		const HDC  dc = d.hDC;
		RECT       rc = d.rcItem;
		const bool disabled = (d.itemState & ODS_DISABLED) != 0;
		const bool down = (d.itemState & ODS_SELECTED) != 0;
		const bool focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
		const bool hot = GetPropW(d.hwndItem, kHot) != nullptr;
		wchar_t    text[256]{};
		GetWindowTextW(d.hwndItem, text, static_cast<int>(std::size(text)));

		if (t.highContrast) {
			DrawFrameControl(dc, &rc, DFC_BUTTON, DFCS_BUTTONPUSH | (down || kind == ButtonKind::segmentOn ? DFCS_PUSHED : 0) | (disabled ? DFCS_INACTIVE : 0));
			draw_text(dc, text, rc, font, GetSysColor(disabled ? COLOR_GRAYTEXT : COLOR_BTNTEXT), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			if (focus) {
				InflateRect(&rc, -scale(3, dpi), -scale(3, dpi));
				DrawFocusRect(dc, &rc);
			}
			return;
		}

		fill(dc, rc, behind);
		COLORREF face, border, fore;
		if (disabled) {
			face = kind == ButtonKind::segment ? behind : t.disabledFace;
			border = face;
			fore = t.disabledText;
		} else if (kind == ButtonKind::primary) {
			face = down ? t.accentPressed : hot ? t.accentHover : t.accent;
			border = face;
			fore = t.accentText;
		} else if (kind == ButtonKind::segmentOn) {
			face = t.selected;
			border = t.accent;
			fore = t.text;
		} else if (kind == ButtonKind::segment) {
			face = down ? t.buttonPressed : hot ? t.buttonHover : behind;
			border = face;
			fore = hot ? t.text : t.subtle;
		} else {
			face = down ? t.buttonPressed : hot ? t.buttonHover : t.buttonFace;
			border = t.buttonBorder;
			fore = t.text;
		}
		fill_round(dc, rc, scale(6, dpi), face, focus && kind != ButtonKind::primary ? t.accent : border);
		if (focus && kind == ButtonKind::primary) {
			RECT in = rc;
			InflateRect(&in, -scale(2, dpi), -scale(2, dpi));
			fill_round(dc, in, scale(4, dpi), face, t.accentText);
		}
		RECT tr = rc;
		InflateRect(&tr, -scale(8, dpi), 0);
		draw_text(dc, text, tr, font, fore, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
	}

	void draw_pill(HDC dc, const RECT& rc, const Theme& t, Tone k, const std::wstring& text, HFONT font, UINT dpi)
	{
		const ToneColors c = tone(t, k);
		// a soft outline in the tone's own colour keeps the pill readable on a selected row
		const auto mix = [](COLORREF a, COLORREF b) {
			return RGB((GetRValue(a) * 2 + GetRValue(b)) / 3, (GetGValue(a) * 2 + GetGValue(b)) / 3, (GetBValue(a) * 2 + GetBValue(b)) / 3);
		};
		fill_round(dc, rc, (rc.bottom - rc.top) / 2, c.bg, t.highContrast ? t.text : mix(c.bg, c.text));
		RECT tr = rc;
		InflateRect(&tr, -scale(8, dpi), 0);
		draw_text(dc, text, tr, font, c.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
	}

	void draw_banner(HDC dc, const RECT& rc, const Theme& t, Tone k, Icon icon, const std::wstring& text, HFONT font, UINT dpi, COLORREF behind)
	{
		const ToneColors c = tone(t, k);
		fill(dc, rc, behind);
		fill_round(dc, rc, scale(8, dpi), c.bg, t.highContrast ? t.text : c.bg);
		int x = rc.left + scale(14, dpi);
		if (icon != Icon::none) {
			const int sz = scale(20, dpi);
			const RECT ir{ x, rc.top + (rc.bottom - rc.top - sz) / 2, x + sz, rc.top + (rc.bottom - rc.top - sz) / 2 + sz };
			// the glyph is cut out in the banner's own colour
			const Tone ik = icon == Icon::warning ? Tone::warn : icon == Icon::error ? Tone::error : k;
			fill_ellipse(dc, ir, tone(t, ik).text);
			if (icon == Icon::shield) {
				RECT in = ir;
				InflateRect(&in, -sz / 6, -sz / 6);
				draw_check(dc, in, c.bg, std::max(2, sz / 10));
			} else {
				draw_text(dc, icon == Icon::info ? L"i" : icon == Icon::error ? L"\x00D7" : L"!", ir, ctx().fonts ? ctx().fonts->bold : font, c.bg,
					DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			}
			x += sz + scale(10, dpi);
		}
		RECT tr{ x, rc.top + scale(6, dpi), rc.right - scale(12, dpi), rc.bottom - scale(6, dpi) };
		// vertically centred when it fits on fewer lines
		const HGDIOBJ of = SelectObject(dc, font);
		RECT          measure = tr;
		DrawTextW(dc, text.c_str(), -1, &measure, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
		SelectObject(dc, of);
		const int h = measure.bottom - measure.top, room = tr.bottom - tr.top;
		if (h < room) {
			tr.top += (room - h) / 2;
		}
		draw_text(dc, text, tr, font, t.text, DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS);
	}

	// ---------------------------------------------------------------- dialog
	namespace
	{
		constexpr int kExpandId = 0x7001, kExpandTextId = 0x7002;

		struct Dlg
		{
			const Dialog* d{ nullptr };
			HWND          wnd{ nullptr }, expandBtn{ nullptr }, expandText{ nullptr };
			std::vector<HWND> buttons;
			UINT          dpi{ 96 };
			bool          open{ false };
			int           result{ 0 };
			bool          done{ false };
			int           width{ 0 };
			RECT          icon{}, instruction{}, content{}, footer{}, bar{};
			int           defId{ 0 };
		};

		int text_h(HDC dc, const std::wstring& s, HFONT font, int width)
		{
			if (s.empty()) {
				return 0;
			}
			const HGDIOBJ of = SelectObject(dc, font);
			RECT          r{ 0, 0, std::max(width, 1), 0 };
			DrawTextW(dc, s.c_str(), -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
			SelectObject(dc, of);
			return r.bottom - r.top;
		}

		// Lays the dialog out for its current state and resizes the window (client height depends on the texts).
		void dlg_layout(Dlg& s)
		{
			const Fonts& f = *ctx().fonts;
			const auto   sc = [&](int v) { return scale(v, s.dpi); };
			const Dialog& d = *s.d;
			const HDC     dc = GetDC(s.wnd);
			const int     m = sc(20), W = s.width;
			const bool    hasIcon = d.icon != Icon::none;
			const int     tx = m + (hasIcon ? sc(32) + sc(14) : 0), tw = W - tx - m;
			int           y = m;
			s.icon = { m, y, m + sc(32), y + sc(32) };
			int h = text_h(dc, d.instruction, f.heading, tw);
			s.instruction = { tx, y, tx + tw, y + h };
			y += h ? h + sc(8) : 0;
			h = text_h(dc, d.content, f.body, tw);
			s.content = { tx, y, tx + tw, y + h };
			y += h ? h + sc(10) : 0;
			if (hasIcon) {
				y = std::max(y, m + sc(32) + sc(10));
			}
			if (s.expandBtn) {
				const std::wstring& label = s.open ? d.collapseLabel : d.expandLabel;
				const int           bw = text_width(dc, label.empty() ? L"Details" : label, f.body) + sc(44);
				SetWindowPos(s.expandBtn, nullptr, tx - sc(8), y, bw, sc(28), SWP_NOZORDER | SWP_NOACTIVATE);
				y += sc(28) + sc(8);
				if (s.open) {
					const int lines = static_cast<int>(std::count(d.expanded.begin(), d.expanded.end(), L'\n')) + 1;
					const int eh = std::clamp(text_h(dc, d.expanded, f.body, W - 2 * m - sc(34)) + sc(20), sc(60), sc(lines > 12 ? 300 : 240));
					SetWindowPos(s.expandText, nullptr, m + sc(10), y + sc(8), W - 2 * m - sc(20), eh - sc(16), SWP_NOZORDER | SWP_NOACTIVATE);
					ShowWindow(s.expandText, SW_SHOW);
					s.footer = { m, y, W - m, y + eh };  // reused below as the frame of the expanded box
					y += eh + sc(10);
				} else {
					ShowWindow(s.expandText, SW_HIDE);
				}
			}
			const RECT box = s.open ? s.footer : RECT{};
			h = text_h(dc, d.footer, f.caption, W - 2 * m);
			s.footer = { m, y, W - m, y + h };
			y += h ? h + sc(10) : 0;
			y += sc(6);
			const int barH = sc(60);
			s.bar = { 0, y, W, y + barH };
			int x = W - m;
			for (auto it = s.buttons.rbegin(); it != s.buttons.rend(); ++it) {
				wchar_t t[128]{};
				GetWindowTextW(*it, t, 128);
				const int bw = std::max(text_width(dc, t, f.body) + sc(36), sc(96));
				x -= bw;
				SetWindowPos(*it, nullptr, x, y + (barH - sc(32)) / 2, bw, sc(32), SWP_NOZORDER | SWP_NOACTIVATE);
				x -= sc(8);
			}
			ReleaseDC(s.wnd, dc);
			SetPropW(s.wnd, L"SkbBoxTop", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(box.top)));
			SetPropW(s.wnd, L"SkbBoxBottom", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(box.bottom)));
			RECT wr{ 0, 0, W, y + barH };
			AdjustWindowRectEx(&wr, static_cast<DWORD>(GetWindowLongPtrW(s.wnd, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongPtrW(s.wnd, GWL_EXSTYLE)));
			SetWindowPos(s.wnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
			InvalidateRect(s.wnd, nullptr, TRUE);
		}

		void dlg_paint(Dlg& s, HDC dc)
		{
			const Theme&  t = *ctx().theme;
			const Fonts&  f = *ctx().fonts;
			const Dialog& d = *s.d;
			RECT          rc{};
			GetClientRect(s.wnd, &rc);
			fill(dc, rc, t.surface);
			fill(dc, s.bar, t.window);
			const RECT line{ 0, s.bar.top, rc.right, s.bar.top + 1 };
			fill(dc, line, t.border);
			draw_icon(dc, s.icon, t, d.icon, f.heading);
			draw_text(dc, d.instruction, s.instruction, f.heading, t.text, DT_WORDBREAK | DT_EDITCONTROL);
			draw_text(dc, d.content, s.content, f.body, t.text, DT_WORDBREAK | DT_EDITCONTROL);
			draw_text(dc, d.footer, s.footer, f.caption, t.subtle, DT_WORDBREAK | DT_EDITCONTROL);
			if (s.open) {
				const int  m = scale(20, s.dpi);
				const RECT box{ m, static_cast<LONG>(reinterpret_cast<INT_PTR>(GetPropW(s.wnd, L"SkbBoxTop"))), rc.right - m,
					static_cast<LONG>(reinterpret_cast<INT_PTR>(GetPropW(s.wnd, L"SkbBoxBottom"))) };
				fill_round(dc, box, scale(8, s.dpi), t.window, t.border);
			}
		}

		LRESULT CALLBACK dlg_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
		{
			auto* s = reinterpret_cast<Dlg*>(GetWindowLongPtrW(w, GWLP_USERDATA));
			switch (msg) {
			case WM_ERASEBKGND:
				return 1;
			case WM_PAINT:
				if (s) {
					Buffered b(w);
					dlg_paint(*s, b.dc);
					return 0;
				}
				break;
			case WM_DRAWITEM:
				if (s) {
					const auto* di = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
					const Theme& t = *ctx().theme;
					if (di->CtlID == kExpandId) {
						DRAWITEMSTRUCT c = *di;
						draw_button(c, t, ctx().fonts->body, ButtonKind::segment, t.surface, s->dpi);
						RECT ch = di->rcItem;
						ch.right = ch.left + scale(24, s->dpi);
						draw_chevron(di->hDC, ch, t.subtle, s->open, std::max(1, scale(3, s->dpi) / 2));
					} else {
						const bool primary = static_cast<int>(di->CtlID) == s->defId && s->defId != IDCANCEL;
						draw_button(*di, t, primary ? ctx().fonts->bold : ctx().fonts->body, primary ? ButtonKind::primary : ButtonKind::normal, t.window, s->dpi);
					}
					return TRUE;
				}
				break;
			case WM_COMMAND:
				if (s && HIWORD(wp) == BN_CLICKED) {
					const int id = LOWORD(wp);
					if (id == kExpandId) {
						s->open = !s->open;
						SetWindowTextW(s->expandBtn, ((s->open ? s->d->collapseLabel : s->d->expandLabel).empty() ? std::wstring(L"Details")
						                                                                                        : (s->open ? s->d->collapseLabel : s->d->expandLabel))
						                                 .c_str());
						dlg_layout(*s);
					} else {
						s->result = id;
						s->done = true;
					}
					return 0;
				}
				break;
			case DM_GETDEFID:
				if (s) {
					const HWND f = GetFocus();
					int        id = s->defId;
					for (const HWND b : s->buttons) {
						if (b == f) {
							id = GetDlgCtrlID(b);
						}
					}
					return MAKELRESULT(id, DC_HASDEFID);
				}
				break;
			case WM_CLOSE:
				if (s) {
					s->result = IDCANCEL;
					s->done = true;
				}
				return 0;
			}
			return DefWindowProcW(w, msg, wp, lp);
		}
	}

	int show(HWND owner, const Dialog& d)
	{
		static bool registered = false;
		if (!registered) {
			WNDCLASSEXW wc{};
			wc.cbSize = sizeof(wc);
			wc.lpfnWndProc = dlg_proc;
			wc.hInstance = ctx().inst;
			wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
			wc.lpszClassName = L"SkbDialog";
			RegisterClassExW(&wc);
			registered = true;
		}
		Dlg s;
		s.d = &d;
		s.dpi = owner ? dpi_of(owner) : ctx().dpi;
		s.open = d.expandedOpen && !d.expanded.empty();
		const auto sc = [&](int v) { return scale(v, s.dpi); };
		// wide when it lists files (long paths)
		std::size_t longest = 0, run = 0;
		for (const wchar_t c : d.expanded) {
			run = c == L'\n' ? 0 : run + 1;
			longest = std::max(longest, run);
		}
		s.width = sc(longest > 70 ? 760 : 560);
		RECT work{ 0, 0, 1280, 800 };
		MONITORINFO mi{};
		mi.cbSize = sizeof(mi);
		if (GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi)) {
			work = mi.rcWork;
		}
		s.width = std::min<int>(s.width, work.right - work.left - sc(40));
		const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, ex = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
		s.wnd = CreateWindowExW(ex, L"SkbDialog", d.title.c_str(), style, 0, 0, s.width, sc(200), owner, nullptr, ctx().inst, nullptr);
		if (!s.wnd) {
			return IDCANCEL;
		}
		SetWindowLongPtrW(s.wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&s));
		apply_titlebar(s.wnd, *ctx().theme);
		const auto button = [&](int id, const wchar_t* text) {
			const HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, s.wnd,
				reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), ctx().inst, nullptr);
			track_hover(b);
			return b;
		};
		if (!d.expanded.empty()) {
			const std::wstring& label = s.open ? d.collapseLabel : d.expandLabel;
			s.expandBtn = button(kExpandId, (label.empty() ? std::wstring(L"Details") : label).c_str());
			s.expandText = CreateWindowExW(0, kTextClass, d.expanded.c_str(), WS_CHILD | WS_TABSTOP, 0, 0, 10, 10, s.wnd,
				reinterpret_cast<HMENU>(static_cast<INT_PTR>(kExpandTextId)), ctx().inst, nullptr);
		}
		for (const auto& b : d.buttons) {
			s.buttons.push_back(button(b.id, b.text.c_str()));
		}
		if (d.ok || (d.buttons.empty() && !d.cancel)) {
			s.buttons.push_back(button(IDOK, L"OK"));
		}
		if (d.cancel) {
			s.buttons.push_back(button(IDCANCEL, L"Cancel"));
		}
		s.defId = d.defaultId ? d.defaultId : GetDlgCtrlID(s.buttons.front());
		dlg_layout(s);

		// centred on the owner, inside the work area
		RECT wr{}, orc = work;
		GetWindowRect(s.wnd, &wr);
		if (owner) {
			GetWindowRect(owner, &orc);
		}
		const int w = wr.right - wr.left, h = wr.bottom - wr.top;
		const int x = std::clamp<int>(orc.left + (orc.right - orc.left - w) / 2, work.left, std::max<int>(work.left, work.right - w));
		const int y = std::clamp<int>(orc.top + (orc.bottom - orc.top - h) / 2, work.top, std::max<int>(work.top, work.bottom - h));
		SetWindowPos(s.wnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
		if (owner) {
			EnableWindow(owner, FALSE);
		}
		ShowWindow(s.wnd, SW_SHOW);
		for (const HWND b : s.buttons) {
			if (GetDlgCtrlID(b) == s.defId) {
				SetFocus(b);
			}
		}
		MSG msg;
		while (!s.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
			if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && (msg.hwnd == s.wnd || IsChild(s.wnd, msg.hwnd))) {
				s.result = IDCANCEL;
				s.done = true;
				continue;
			}
			if (!IsDialogMessageW(s.wnd, &msg)) {
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
		}
		if (owner) {
			EnableWindow(owner, TRUE);
			SetForegroundWindow(owner);
		}
		RemovePropW(s.wnd, L"SkbBoxTop");
		RemovePropW(s.wnd, L"SkbBoxBottom");
		DestroyWindow(s.wnd);
		return s.result ? s.result : IDCANCEL;
	}
}
