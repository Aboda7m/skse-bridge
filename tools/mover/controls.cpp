// SKSE-Bridge Mover UI kit: scroll bar, pop-up menu, dropdown and text view. See ui.h.
#include "ui_internal.h"

#include <windowsx.h>

#include <algorithm>

namespace mover::ui
{
	namespace detail
	{
		// ---------------------------------------------------------------- scroll bar
		void Scroll::clamp() { pos = std::clamp(pos, 0, max_pos()); }

		RECT Scroll::track(const RECT& client, int top) const { return { client.right - S(12), top, client.right, client.bottom }; }

		RECT Scroll::thumb(const RECT& client, int top) const
		{
			const RECT tr = track(client, top);
			const int  room = tr.bottom - tr.top - S(4);
			if (!needed() || room <= 0) {
				return { 0, 0, 0, 0 };
			}
			const int len = std::clamp(MulDiv(room, page, content), std::min(S(28), room), room);
			const int y = tr.top + S(2) + (max_pos() ? MulDiv(room - len, pos, max_pos()) : 0);
			const int w = hot || drag ? S(6) : S(4);
			return { tr.right - S(3) - w, y, tr.right - S(3), y + len };
		}

		void Scroll::draw(HDC dc, const RECT& client, int top) const
		{
			if (!needed()) {
				return;
			}
			const RECT   th = thumb(client, top);
			const Theme& t = *ctx().theme;
			const COLORREF c = hot || drag ? t.scrollThumbHot : t.scrollThumb;
			fill_round(dc, th, (th.right - th.left) / 2, c, c);
		}

		bool Scroll::down(HWND w, const RECT& client, int top, POINT pt)
		{
			if (!needed()) {
				return false;
			}
			const RECT tr = track(client, top), th = thumb(client, top);
			if (!PtInRect(&tr, pt)) {
				return false;
			}
			if (pt.y >= th.top && pt.y < th.bottom) {
				drag = true;
				grab = pt.y - th.top;
				SetCapture(w);
			} else {
				pos += pt.y < th.top ? -page : page;
				clamp();
			}
			return true;
		}

		bool Scroll::move(HWND, const RECT& client, int top, POINT pt)
		{
			if (drag) {
				const RECT tr = track(client, top), th = thumb(client, top);
				const int  room = tr.bottom - tr.top - S(4) - (th.bottom - th.top);
				const int  old = pos;
				pos = room > 0 ? MulDiv(pt.y - grab - tr.top - S(2), max_pos(), room) : 0;
				clamp();
				return pos != old;
			}
			const RECT tr = track(client, top);
			const bool now = needed() && PtInRect(&tr, pt);
			if (now != hot) {
				hot = now;
				return true;
			}
			return false;
		}

		bool Scroll::up(HWND w)
		{
			if (!drag) {
				return false;
			}
			drag = false;
			if (GetCapture() == w) {
				ReleaseCapture();
			}
			return true;
		}

		bool Scroll::wheel(int delta, int line)
		{
			const int old = pos;
			pos -= MulDiv(delta, line * 3, WHEEL_DELTA);
			clamp();
			return pos != old;
		}
	}

	using namespace detail;

	namespace
	{
		void fill(HDC dc, const RECT& rc, COLORREF c)
		{
			const HBRUSH b = CreateSolidBrush(c);
			FillRect(dc, &rc, b);
			DeleteObject(b);
		}

		COLORREF back_color(bool surface) { return surface ? ctx().theme->surface : ctx().theme->window; }

		// ---------------------------------------------------------------- pop-up menu
		struct Popup
		{
			const std::vector<PopupItem>* items{ nullptr };
			int                           hot{ -1 };
			int                           result{ 0 };
			bool                          done{ false };
			bool                          armed{ false };  // the mouse has been over an item since it opened
			int                           top{ 0 };        // first item shown (long lists)
			int                           rows{ 0 };       // items that fit
		};

		int  popup_item_h(const PopupItem& it) { return it.id ? S(32) : S(9); }
		bool popup_can(const PopupItem& it) { return it.id != 0 && !it.disabled; }

		int popup_hit(const Popup& p, POINT pt, const RECT& rc)
		{
			if (!PtInRect(&rc, pt)) {
				return -1;
			}
			int y = S(4);
			for (int i = p.top; i < static_cast<int>(p.items->size()); ++i) {
				const int h = popup_item_h((*p.items)[static_cast<std::size_t>(i)]);
				if (pt.y >= y && pt.y < y + h) {
					return i;
				}
				y += h;
			}
			return -1;
		}

		void popup_step(Popup& p, int dir)
		{
			const int n = static_cast<int>(p.items->size());
			int       i = p.hot;
			for (int k = 0; k < n; ++k) {
				i = i < 0 ? (dir > 0 ? 0 : n - 1) : (i + dir + n) % n;
				if (popup_can((*p.items)[static_cast<std::size_t>(i)])) {
					p.hot = i;
					if (i < p.top) {
						p.top = i;
					} else if (p.rows > 0 && i >= p.top + p.rows) {
						p.top = i - p.rows + 1;
					}
					return;
				}
			}
		}

		LRESULT CALLBACK popup_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
		{
			auto* p = reinterpret_cast<Popup*>(GetWindowLongPtrW(w, GWLP_USERDATA));
			if (!p) {
				return DefWindowProcW(w, msg, wp, lp);
			}
			RECT rc{};
			GetClientRect(w, &rc);
			switch (msg) {
			case WM_ERASEBKGND:
				return 1;
			case WM_PAINT:
				{
					Buffered     b(w);
					const Theme& t = *ctx().theme;
					fill(b.dc, rc, t.border);
					RECT in = rc;
					InflateRect(&in, -1, -1);
					fill(b.dc, in, t.input);
					int y = S(4);
					for (int i = p->top; i < static_cast<int>(p->items->size()) && y < rc.bottom; ++i) {
						const PopupItem& it = (*p->items)[static_cast<std::size_t>(i)];
						const int        h = popup_item_h(it);
						if (!it.id) {
							const RECT line{ S(10), y + h / 2, rc.right - S(10), y + h / 2 + 1 };
							fill(b.dc, line, t.border);
						} else {
							const RECT row{ S(4), y, rc.right - S(4), y + h };
							if (i == p->hot && !it.disabled) {
								fill_round(b.dc, row, S(5), t.hover, t.highContrast ? t.text : t.hover);
							}
							if (it.checked) {
								const RECT c{ S(12), y + (h - S(14)) / 2, S(26), y + (h - S(14)) / 2 + S(14) };
								draw_check(b.dc, c, t.highContrast ? t.text : t.accent, std::max(2, S(2)));
							}
							const RECT tr{ S(36), y, rc.right - S(14), y + h };
							draw_text(b.dc, it.text, tr, ctx().fonts->body, it.disabled ? t.disabledText : t.text, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
						}
						y += h;
					}
					return 0;
				}
			case WM_MOUSEMOVE:
				{
					const int h = popup_hit(*p, { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }, rc);
					if (h >= 0) {
						p->armed = true;
					}
					const int now = h >= 0 && popup_can((*p->items)[static_cast<std::size_t>(h)]) ? h : -1;
					if (now != p->hot && (now >= 0 || h < 0)) {
						p->hot = now;
						InvalidateRect(w, nullptr, FALSE);
					}
					return 0;
				}
			case WM_LBUTTONDOWN:
			case WM_RBUTTONDOWN:
			case WM_MBUTTONDOWN:
				{
					const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
					if (!PtInRect(&rc, pt)) {
						p->done = true;
					} else {
						p->armed = true;
					}
					return 0;
				}
			case WM_LBUTTONUP:
				{
					const int h = popup_hit(*p, { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }, rc);
					if (p->armed && h >= 0 && popup_can((*p->items)[static_cast<std::size_t>(h)])) {
						p->result = (*p->items)[static_cast<std::size_t>(h)].id;
						p->done = true;
					}
					return 0;
				}
			case WM_MOUSEWHEEL:
				{
					const int n = static_cast<int>(p->items->size());
					p->top = std::clamp(p->top - (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1), 0, std::max(0, n - p->rows));
					InvalidateRect(w, nullptr, FALSE);
					return 0;
				}
			case WM_CAPTURECHANGED:
				p->done = true;
				return 0;
			case WM_MOUSEACTIVATE:
				return MA_NOACTIVATE;
			}
			return DefWindowProcW(w, msg, wp, lp);
		}
	}

	int popup(HWND owner, const RECT& anchor, const std::vector<PopupItem>& items, int minWidth)
	{
		if (items.empty()) {
			return 0;
		}
		Popup p;
		p.items = &items;
		const HDC dc = GetDC(owner);
		int       w = std::max(minWidth, static_cast<int>(anchor.right - anchor.left)), h = S(8);
		for (std::size_t i = 0; i < items.size(); ++i) {
			w = std::max(w, text_width(dc, items[i].text, ctx().fonts->body) + S(36) + S(22));
			if (items[i].checked && p.hot < 0) {
				p.hot = static_cast<int>(i);
			}
		}
		ReleaseDC(owner, dc);
		RECT        work{ 0, 0, 1280, 800 };
		MONITORINFO mi{};
		mi.cbSize = sizeof(mi);
		const POINT at{ anchor.left, anchor.bottom };
		if (GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi)) {
			work = mi.rcWork;
		}
		w = std::min<int>(w, work.right - work.left - S(16));
		const int below = work.bottom - anchor.bottom - S(8), above = anchor.top - work.top - S(8);
		const int room = std::max(below, above);
		for (const auto& it : items) {
			if (h + popup_item_h(it) > room) {
				break;
			}
			h += popup_item_h(it);
			++p.rows;
		}
		if (p.hot >= p.rows) {
			p.top = std::min(p.hot, static_cast<int>(items.size()) - p.rows);
		}
		const bool up = h > below && above > below;
		const int  x = std::clamp<int>(anchor.left, work.left + S(4), std::max<int>(work.left + S(4), work.right - w - S(4)));
		const int  y = up ? anchor.top - h - S(2) : anchor.bottom + S(2);
		const HWND pw = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"SkbPopup", L"", WS_POPUP, x, y, w, h, owner, nullptr,
			ctx().inst, nullptr);
		if (!pw) {
			return 0;
		}
		SetWindowLongPtrW(pw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&p));
		ShowWindow(pw, SW_SHOWNOACTIVATE);
		SetCapture(pw);
		MSG msg;
		while (!p.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
			if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
				switch (msg.wParam) {
				case VK_ESCAPE:
				case VK_MENU:
				case VK_F10:
				case VK_TAB: p.done = true; break;
				case VK_UP: popup_step(p, -1); break;
				case VK_DOWN: popup_step(p, 1); break;
				case VK_RETURN:
				case VK_SPACE:
					if (p.hot >= 0 && popup_can(items[static_cast<std::size_t>(p.hot)])) {
						p.result = items[static_cast<std::size_t>(p.hot)].id;
					}
					p.done = true;
					break;
				}
				InvalidateRect(pw, nullptr, FALSE);
				continue;
			}
			if (msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP || msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
				continue;
			}
			if (msg.message == WM_QUIT) {
				PostQuitMessage(static_cast<int>(msg.wParam));
				break;
			}
			DispatchMessageW(&msg);
			if (GetCapture() != pw || GetForegroundWindow() != GetAncestor(owner, GA_ROOT)) {
				p.done = true;
			}
		}
		SetWindowLongPtrW(pw, GWLP_USERDATA, 0);
		if (GetCapture() == pw) {
			ReleaseCapture();
		}
		DestroyWindow(pw);
		return p.result;
	}

	namespace
	{
		// ---------------------------------------------------------------- dropdown
		struct Dropdown
		{
			std::vector<std::wstring> items;
			int                       sel{ -1 };
			bool                      hot{ false }, surface{ false };
		};

		void dropdown_notify(HWND w)
		{
			SendMessageW(GetParent(w), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(w), CBN_SELCHANGE), reinterpret_cast<LPARAM>(w));
		}

		void dropdown_open(HWND w, Dropdown& d)
		{
			if (d.items.empty()) {
				return;
			}
			std::vector<PopupItem> items;
			for (std::size_t i = 0; i < d.items.size(); ++i) {
				items.push_back({ static_cast<int>(i) + 1, d.items[i], static_cast<int>(i) == d.sel, false });
			}
			SendMessageW(GetParent(w), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(w), CBN_DROPDOWN), reinterpret_cast<LPARAM>(w));
			RECT rc{};
			GetWindowRect(w, &rc);
			const int r = popup(w, rc, items);
			if (r > 0 && r - 1 != d.sel && IsWindow(w)) {
				d.sel = r - 1;
				InvalidateRect(w, nullptr, FALSE);
				dropdown_notify(w);
			}
		}

		LRESULT CALLBACK dropdown_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
		{
			auto* d = reinterpret_cast<Dropdown*>(GetWindowLongPtrW(w, GWLP_USERDATA));
			switch (msg) {
			case WM_NCCREATE:
				SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new Dropdown));
				return DefWindowProcW(w, msg, wp, lp);
			case WM_NCDESTROY:
				delete d;
				SetWindowLongPtrW(w, GWLP_USERDATA, 0);
				return DefWindowProcW(w, msg, wp, lp);
			}
			if (!d) {
				return DefWindowProcW(w, msg, wp, lp);
			}
			switch (msg) {
			case CB_ADDSTRING:
				d->items.emplace_back(reinterpret_cast<const wchar_t*>(lp));
				InvalidateRect(w, nullptr, FALSE);
				return static_cast<LRESULT>(d->items.size()) - 1;
			case CB_RESETCONTENT:
				d->items.clear();
				d->sel = -1;
				InvalidateRect(w, nullptr, FALSE);
				return 0;
			case CB_SETCURSEL:
				d->sel = static_cast<int>(wp) >= 0 && static_cast<std::size_t>(wp) < d->items.size() ? static_cast<int>(wp) : -1;
				InvalidateRect(w, nullptr, FALSE);
				return d->sel;
			case CB_GETCURSEL: return d->sel;
			case CB_GETCOUNT: return static_cast<LRESULT>(d->items.size());
			case kTextSetBack:
				d->surface = wp != 0;
				return 0;
			case WM_GETDLGCODE: return DLGC_WANTARROWS;
			case WM_ERASEBKGND: return 1;
			case WM_ENABLE:
			case WM_SETFOCUS:
			case WM_KILLFOCUS:
				InvalidateRect(w, nullptr, FALSE);
				return 0;
			case WM_MOUSEMOVE:
				if (!d->hot) {
					d->hot = true;
					TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, w, 0 };
					TrackMouseEvent(&t);
					InvalidateRect(w, nullptr, FALSE);
				}
				return 0;
			case WM_MOUSELEAVE:
				d->hot = false;
				InvalidateRect(w, nullptr, FALSE);
				return 0;
			case WM_LBUTTONDOWN:
			case WM_LBUTTONDBLCLK:
				SetFocus(w);
				dropdown_open(w, *d);
				return 0;
			case WM_KEYDOWN:
			case WM_SYSKEYDOWN:
				if (wp == VK_SPACE || wp == VK_F4 || wp == VK_RETURN || (wp == VK_DOWN && (GetKeyState(VK_MENU) & 0x8000))) {
					dropdown_open(w, *d);
					return 0;
				}
				if ((wp == VK_UP || wp == VK_DOWN) && !d->items.empty()) {
					const int n = std::clamp(d->sel + (wp == VK_UP ? -1 : 1), 0, static_cast<int>(d->items.size()) - 1);
					if (n != d->sel) {
						d->sel = n;
						InvalidateRect(w, nullptr, FALSE);
						dropdown_notify(w);
					}
					return 0;
				}
				break;
			case WM_PAINT:
				{
					Buffered     b(w);
					const Theme& t = *ctx().theme;
					const bool   off = !IsWindowEnabled(w), focus = GetFocus() == w;
					fill(b.dc, b.rc, back_color(d->surface));
					fill_round(b.dc, b.rc, S(6), off ? t.disabledFace : d->hot ? t.buttonHover : t.input, focus ? t.accent : off ? t.disabledFace : t.inputBorder);
					const RECT tr{ S(12), 0, b.rc.right - S(30), b.rc.bottom };
					if (d->sel >= 0) {
						draw_text(b.dc, d->items[static_cast<std::size_t>(d->sel)], tr, ctx().fonts->body, off ? t.disabledText : t.text,
							DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
					}
					const RECT ch{ b.rc.right - S(30), 0, b.rc.right - S(6), b.rc.bottom };
					draw_chevron(b.dc, ch, off ? t.disabledText : t.subtle, false, std::max(1, S(3) / 2));
					return 0;
				}
			}
			return DefWindowProcW(w, msg, wp, lp);
		}

		// ---------------------------------------------------------------- text view
		struct TextView
		{
			Scroll scroll;
			bool   surface{ false };
			int    width{ -1 };  // the width `scroll.content` was measured for
		};

		std::wstring window_text(HWND w)
		{
			std::wstring s(static_cast<std::size_t>(GetWindowTextLengthW(w)), L'\0');
			if (!s.empty()) {
				GetWindowTextW(w, s.data(), static_cast<int>(s.size()) + 1);
			}
			return s;
		}

		int line_height(HWND w)
		{
			const HDC     dc = GetDC(w);
			const HGDIOBJ of = SelectObject(dc, ctx().fonts->body);
			TEXTMETRICW   tm{};
			GetTextMetricsW(dc, &tm);
			SelectObject(dc, of);
			ReleaseDC(w, dc);
			return tm.tmHeight + tm.tmExternalLeading;
		}

		void text_measure(HWND w, TextView& v)
		{
			RECT rc{};
			GetClientRect(w, &rc);
			const int          tw = std::max<int>(rc.right - S(14), 1);
			const std::wstring s = window_text(w);
			const HDC          dc = GetDC(w);
			const HGDIOBJ      of = SelectObject(dc, ctx().fonts->body);
			RECT               r{ 0, 0, tw, 0 };
			if (!s.empty()) {
				DrawTextW(dc, s.c_str(), static_cast<int>(s.size()), &r, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
			}
			SelectObject(dc, of);
			ReleaseDC(w, dc);
			v.scroll.content = r.bottom;
			v.scroll.page = rc.bottom;
			v.width = rc.right;
			v.scroll.clamp();
		}

		LRESULT CALLBACK text_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
		{
			auto* v = reinterpret_cast<TextView*>(GetWindowLongPtrW(w, GWLP_USERDATA));
			switch (msg) {
			case WM_NCCREATE:
				SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new TextView));
				return DefWindowProcW(w, msg, wp, lp);
			case WM_NCDESTROY:
				delete v;
				SetWindowLongPtrW(w, GWLP_USERDATA, 0);
				return DefWindowProcW(w, msg, wp, lp);
			}
			if (!v) {
				return DefWindowProcW(w, msg, wp, lp);
			}
			RECT rc{};
			GetClientRect(w, &rc);
			const auto repaint = [&] { InvalidateRect(w, nullptr, FALSE); };
			switch (msg) {
			case WM_SETTEXT:
				{
					const LRESULT r = DefWindowProcW(w, msg, wp, lp);
					v->scroll.pos = 0;
					text_measure(w, *v);
					repaint();
					return r;
				}
			case kTextAppend:
				{
					std::wstring s = window_text(w);
					s += reinterpret_cast<const wchar_t*>(lp);
					s += L"\r\n";
					DefWindowProcW(w, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(s.c_str()));
					text_measure(w, *v);
					v->scroll.pos = v->scroll.max_pos();
					repaint();
					return 0;
				}
			case kTextSetBack:
				v->surface = wp != 0;
				repaint();
				return 0;
			case WM_SIZE:
				{
					const bool atEnd = v->scroll.needed() && v->scroll.pos >= v->scroll.max_pos();
					text_measure(w, *v);
					if (atEnd) {
						v->scroll.pos = v->scroll.max_pos();
					}
					repaint();
					return 0;
				}
			case WM_ERASEBKGND: return 1;
			case WM_GETDLGCODE: return DLGC_WANTARROWS;
			case WM_SETFOCUS:
			case WM_KILLFOCUS:
				repaint();
				return 0;
			case WM_PAINT:
				{
					if (v->width != rc.right) {
						text_measure(w, *v);
					}
					Buffered           b(w);
					const Theme&       t = *ctx().theme;
					const std::wstring s = window_text(w);
					fill(b.dc, b.rc, back_color(v->surface));
					const RECT tr{ 0, -v->scroll.pos, b.rc.right - S(14), std::max<LONG>(b.rc.bottom, v->scroll.content - v->scroll.pos) };
					draw_text(b.dc, s, tr, ctx().fonts->body, t.text, DT_WORDBREAK | DT_EDITCONTROL);
					v->scroll.draw(b.dc, b.rc, 0);
					return 0;
				}
			case WM_MOUSEWHEEL:
				if (v->scroll.wheel(GET_WHEEL_DELTA_WPARAM(wp), line_height(w))) {
					repaint();
				}
				return 0;
			case WM_LBUTTONDOWN:
				SetFocus(w);
				if (v->scroll.down(w, rc, 0, { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) })) {
					repaint();
				}
				return 0;
			case WM_MOUSEMOVE:
				{
					TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, w, 0 };
					TrackMouseEvent(&t);
					if (v->scroll.move(w, rc, 0, { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) })) {
						repaint();
					}
					return 0;
				}
			case WM_MOUSELEAVE:
				if (v->scroll.hot) {
					v->scroll.hot = false;
					repaint();
				}
				return 0;
			case WM_LBUTTONUP:
				if (v->scroll.up(w)) {
					repaint();
				}
				return 0;
			case WM_KEYDOWN:
				{
					const int lh = line_height(w), old = v->scroll.pos;
					switch (wp) {
					case VK_UP: v->scroll.pos -= lh; break;
					case VK_DOWN: v->scroll.pos += lh; break;
					case VK_PRIOR: v->scroll.pos -= rc.bottom; break;
					case VK_NEXT: v->scroll.pos += rc.bottom; break;
					case VK_HOME: v->scroll.pos = 0; break;
					case VK_END: v->scroll.pos = v->scroll.max_pos(); break;
					case 'C':
					case VK_INSERT:
						if (GetKeyState(VK_CONTROL) & 0x8000) {
							copy_to_clipboard(w, window_text(w));
						}
						break;
					}
					v->scroll.clamp();
					if (v->scroll.pos != old) {
						repaint();
					}
					return 0;
				}
			case WM_CONTEXTMENU:
				{
					POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
					if (lp == -1) {
						pt = { 0, 0 };
						ClientToScreen(w, &pt);
					}
					const RECT a{ pt.x, pt.y, pt.x, pt.y };
					if (popup(w, a, { { 1, L"Copy all", false, false } }) == 1) {
						copy_to_clipboard(w, window_text(w));
					}
					return 0;
				}
			}
			return DefWindowProcW(w, msg, wp, lp);
		}
	}

	void detail::register_controls(HINSTANCE inst)
	{
		WNDCLASSEXW wc{};
		wc.cbSize = sizeof(wc);
		wc.hInstance = inst;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.lpfnWndProc = popup_proc;
		wc.style = CS_DROPSHADOW;
		wc.lpszClassName = L"SkbPopup";
		RegisterClassExW(&wc);
		wc.style = CS_DBLCLKS;
		wc.lpfnWndProc = dropdown_proc;
		wc.lpszClassName = kDropdownClass;
		RegisterClassExW(&wc);
		wc.style = 0;
		wc.lpfnWndProc = text_proc;
		wc.lpszClassName = kTextClass;
		RegisterClassExW(&wc);
	}
}
