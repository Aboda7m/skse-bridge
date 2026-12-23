// SKSE-Bridge Mover UI kit: the plugin list. Rows in titled groups, a tick box per row, a sortable header and the kit's
// own scroll bar; columns share the width and the least important ones drop out when the list is narrow, so there is
// never a horizontal scroll bar. See ui.h.
#include "ui_internal.h"

#include <windowsx.h>

#include <algorithm>

namespace mover::ui
{
	using namespace detail;

	namespace
	{
		struct Row
		{
			bool group{ false };
			int  index{ 0 };  // into data.groups or data.items
			int  y{ 0 }, h{ 0 };
		};
		struct Col
		{
			int index{ 0 }, x{ 0 }, w{ 0 };
		};
		struct List
		{
			std::vector<ListColumn> cols;
			ListData                data;
			std::vector<Row>        rows;
			std::vector<Col>        vis;
			Scroll                  scroll;
			int                     hotRow{ -1 }, hotCol{ -1 };
			int                     width{ -1 };
			bool                    surface{ true };
		};

		int header_h() { return S(36); }
		int gutter() { return S(42); }

		void fill(HDC dc, const RECT& rc, COLORREF c)
		{
			const HBRUSH b = CreateSolidBrush(c);
			FillRect(dc, &rc, b);
			DeleteObject(b);
		}

		void rebuild_rows(List& l)
		{
			l.rows.clear();
			int                  y = 0;
			std::vector<bool>    placed(l.data.items.size(), false);
			const auto           add_items = [&](int group, bool any) {
                for (std::size_t i = 0; i < l.data.items.size(); ++i) {
                    if (!placed[i] && (any || l.data.items[i].group == group)) {
                        const int h = l.data.items[i].note.empty() ? S(36) : S(54);
                        l.rows.push_back({ false, static_cast<int>(i), y, h });
                        y += h;
                        placed[i] = true;
                    }
                }
			};
			for (std::size_t g = 0; g < l.data.groups.size(); ++g) {
				const int id = l.data.groups[g].id;
				if (std::none_of(l.data.items.begin(), l.data.items.end(), [&](const ListItem& it) { return it.group == id; })) {
					continue;
				}
				const int h = S(38);
				l.rows.push_back({ true, static_cast<int>(g), y, h });
				y += h;
				add_items(id, false);
			}
			add_items(0, true);  // items of a group that was not declared
			l.scroll.content = y + (y ? S(6) : 0);
		}

		void layout_cols(List& l, int width)
		{
			l.vis.clear();
			l.width = width;
			const int        avail = std::max(width - gutter() - S(16), S(60));
			std::vector<int> use;
			for (int i = 0; i < static_cast<int>(l.cols.size()); ++i) {
				use.push_back(i);
			}
			const auto sum = [&] {
				int s = 0;
				for (const int i : use) {
					s += S(l.cols[static_cast<std::size_t>(i)].width);
				}
				return s;
			};
			while (use.size() > 2 && sum() > avail) {
				auto worst = use.begin();
				for (auto it = use.begin(); it != use.end(); ++it) {
					if (l.cols[static_cast<std::size_t>(*it)].priority >= l.cols[static_cast<std::size_t>(*worst)].priority) {
						worst = it;
					}
				}
				if (l.cols[static_cast<std::size_t>(*worst)].priority <= 0) {
					break;
				}
				use.erase(worst);
			}
			int weights = 0;
			for (const int i : use) {
				weights += l.cols[static_cast<std::size_t>(i)].weight;
			}
			const int spare = std::max(avail - sum(), 0);
			int       x = 0;
			for (std::size_t k = 0; k < use.size(); ++k) {
				const ListColumn& c = l.cols[static_cast<std::size_t>(use[k])];
				int               w = S(c.width);
				if (weights > 0) {
					w += MulDiv(spare, c.weight, weights);
				} else if (k + 1 == use.size()) {
					w += spare;
				}
				l.vis.push_back({ use[k], x, w });
				x += w;
			}
		}

		void measure(HWND w, List& l)
		{
			RECT rc{};
			GetClientRect(w, &rc);
			layout_cols(l, rc.right);
			l.scroll.page = std::max<int>(rc.bottom - header_h(), 0);
			l.scroll.clamp();
		}

		int row_at(const List& l, int clientY)
		{
			const int y = clientY - header_h() + l.scroll.pos;
			if (clientY < header_h()) {
				return -1;
			}
			for (std::size_t i = 0; i < l.rows.size(); ++i) {
				if (y >= l.rows[i].y && y < l.rows[i].y + l.rows[i].h) {
					return static_cast<int>(i);
				}
			}
			return -1;
		}

		int row_of_param(const List& l, LPARAM param)
		{
			for (std::size_t i = 0; i < l.rows.size(); ++i) {
				if (!l.rows[i].group && l.data.items[static_cast<std::size_t>(l.rows[i].index)].param == param) {
					return static_cast<int>(i);
				}
			}
			return -1;
		}

		void ensure_visible(List& l, int row)
		{
			if (row < 0 || row >= static_cast<int>(l.rows.size())) {
				return;
			}
			const Row& r = l.rows[static_cast<std::size_t>(row)];
			int        top = r.y;
			if (row > 0 && l.rows[static_cast<std::size_t>(row) - 1].group) {
				top = l.rows[static_cast<std::size_t>(row) - 1].y;  // keep the group title in view with its first row
			}
			if (top < l.scroll.pos) {
				l.scroll.pos = top;
			} else if (r.y + r.h > l.scroll.pos + l.scroll.page) {
				l.scroll.pos = r.y + r.h - l.scroll.page;
			}
			l.scroll.clamp();
		}

		void notify(HWND w, UINT code, LPARAM param, bool checked = false, int column = -1, POINT pt = {})
		{
			ListNotify n{};
			n.hdr.hwndFrom = w;
			n.hdr.idFrom = static_cast<UINT_PTR>(GetDlgCtrlID(w));
			n.hdr.code = code;
			n.param = param;
			n.checked = checked;
			n.column = column;
			n.pt = pt;
			SendMessageW(GetParent(w), WM_NOTIFY, n.hdr.idFrom, reinterpret_cast<LPARAM>(&n));
		}

		void select(HWND w, List& l, int row, bool tell)
		{
			const LPARAM p = row >= 0 && !l.rows[static_cast<std::size_t>(row)].group
			                     ? l.data.items[static_cast<std::size_t>(l.rows[static_cast<std::size_t>(row)].index)].param
			                     : -1;
			if (p == l.data.selected) {
				return;
			}
			l.data.selected = p;
			ensure_visible(l, row);
			InvalidateRect(w, nullptr, FALSE);
			if (tell) {
				notify(w, kListSelect, p);
			}
		}

		void toggle(HWND w, List& l, int row)
		{
			if (row < 0 || l.rows[static_cast<std::size_t>(row)].group) {
				return;
			}
			ListItem& it = l.data.items[static_cast<std::size_t>(l.rows[static_cast<std::size_t>(row)].index)];
			if (!it.canCheck) {
				return;
			}
			it.checked = !it.checked;
			InvalidateRect(w, nullptr, FALSE);
			notify(w, kListCheck, it.param, it.checked);
		}

		void move_selection(HWND w, List& l, int dir, bool page, bool end)
		{
			std::vector<int> items;
			int              cur = -1;
			for (std::size_t i = 0; i < l.rows.size(); ++i) {
				if (!l.rows[i].group) {
					if (l.data.items[static_cast<std::size_t>(l.rows[i].index)].param == l.data.selected) {
						cur = static_cast<int>(items.size());
					}
					items.push_back(static_cast<int>(i));
				}
			}
			if (items.empty()) {
				return;
			}
			const int n = static_cast<int>(items.size());
			int       to;
			if (end) {
				to = dir < 0 ? 0 : n - 1;
			} else if (cur < 0) {
				to = dir < 0 ? n - 1 : 0;
			} else {
				to = std::clamp(cur + dir * (page ? std::max(1, l.scroll.page / S(54)) : 1), 0, n - 1);
			}
			select(w, l, items[static_cast<std::size_t>(to)], true);
		}

		void paint(HWND w, List& l, HDC dc, const RECT& rc)
		{
			const Theme&   t = *ctx().theme;
			const Fonts&   f = *ctx().fonts;
			const COLORREF back = l.surface ? t.surface : t.window;
			const bool     focus = GetFocus() == w;
			fill(dc, rc, back);
			const int H = header_h(), G = gutter();

			if (l.data.items.empty()) {
				RECT er{ S(24), H + S(24), rc.right - S(24), rc.bottom - S(24) };
				draw_text(dc, l.data.empty, er, f.body, t.subtle, DT_CENTER | DT_WORDBREAK | DT_EDITCONTROL);
			}
			for (std::size_t i = 0; i < l.rows.size(); ++i) {
				const Row& r = l.rows[i];
				const int  y = H + r.y - l.scroll.pos;
				if (y + r.h <= H || y >= rc.bottom) {
					continue;
				}
				if (r.group) {
					const ListGroup& g = l.data.groups[static_cast<std::size_t>(r.index)];
					if (r.y > 0) {
						const RECT line{ S(14), y + S(4), rc.right - S(16), y + S(4) + 1 };
						fill(dc, line, t.border);
					}
					const int  cy = y + S(10) + (r.h - S(10)) / 2;
					const RECT dot{ S(16), cy - S(4), S(24), cy + S(4) };
					fill_ellipse(dc, dot, t.highContrast ? t.text : tone(t, g.tone).text);
					const RECT tr{ S(34), y + S(10), rc.right - S(20), y + r.h };
					draw_text(dc, g.title, tr, f.bold, t.subtle, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
					continue;
				}
				const ListItem& it = l.data.items[static_cast<std::size_t>(r.index)];
				const bool      sel = it.param == l.data.selected, hot = static_cast<int>(i) == l.hotRow;
				const RECT      rr{ S(6), y + 1, rc.right - S(14), y + r.h - 1 };
				if (sel) {
					fill_round(dc, rr, S(6), t.selected, focus || t.highContrast ? t.accent : t.selected);
				} else if (hot) {
					fill_round(dc, rr, S(6), t.hover, t.hover);
				}
				const COLORREF onSel = t.highContrast && sel ? t.accentText : t.text;
				const int      lineH = S(36);
				if (it.canCheck) {
					const int  bs = S(16), by = y + (lineH - bs) / 2;
					const RECT box{ S(16), by, S(16) + bs, by + bs };
					if (it.checked) {
						fill_round(dc, box, S(4), t.accent, t.accent);
						draw_check(dc, box, t.accentText, std::max(2, S(2)));
					} else {
						fill_round(dc, box, S(4), t.input, hot || sel ? t.subtle : t.inputBorder);
					}
				}
				for (const Col& c : l.vis) {
					if (static_cast<std::size_t>(c.index) >= it.cells.size()) {
						continue;
					}
					const ListCell& cell = it.cells[static_cast<std::size_t>(c.index)];
					RECT            cr{ G + c.x, y, G + c.x + c.w - S(12), y + lineH };
					if (cell.text.empty() || cr.right <= cr.left) {
						continue;
					}
					if (cell.pill) {
						const int  pw = std::min<int>(text_width(dc, cell.text, f.caption) + S(22), cr.right - cr.left);
						const RECT pr{ cr.left, y + (lineH - S(22)) / 2, cr.left + pw, y + (lineH - S(22)) / 2 + S(22) };
						draw_pill(dc, pr, t, cell.tone, cell.text, f.caption, ctx().dpi);
						continue;
					}
					const COLORREF tc = t.highContrast ? onSel : tone(t, cell.tone).text;
					if (cell.dot) {
						const int  cy = y + lineH / 2;
						const RECT dot{ cr.left, cy - S(4), cr.left + S(8), cy + S(4) };
						fill_ellipse(dc, dot, tc);
						cr.left += S(14);
					}
					const COLORREF color = cell.colored ? tc : it.dim ? tone(t, Tone::muted).text : onSel;
					draw_text(dc, cell.text, cr, cell.bold ? f.bold : f.body, t.highContrast ? onSel : color, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
				}
				if (!it.note.empty()) {
					const int  nx = G + (l.vis.size() > 1 ? l.vis[1].x : 0);
					const RECT nr{ nx, y + S(28), rc.right - S(26), y + r.h - S(6) };
					draw_text(dc, it.note, nr, f.caption, t.highContrast ? onSel : t.subtle, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
				}
			}

			// header, over the rows
			const RECT hr{ 0, 0, rc.right, H };
			fill(dc, hr, back);
			for (std::size_t k = 0; k < l.vis.size(); ++k) {
				const Col&        c = l.vis[k];
				const ListColumn& col = l.cols[static_cast<std::size_t>(c.index)];
				const bool        sorted = c.index == l.data.sortCol, hot = static_cast<int>(k) == l.hotCol;
				RECT              tr{ G + c.x, 0, G + c.x + c.w - S(12), H };
				draw_text(dc, col.title, tr, f.caption, sorted || hot ? t.text : t.subtle, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
				if (sorted) {
					const int  tw = std::min<int>(text_width(dc, col.title, f.caption), tr.right - tr.left - S(16));
					const RECT ar{ tr.left + tw + S(4), 0, tr.left + tw + S(18), H };
					draw_chevron(dc, ar, t.text, l.data.sortAsc, std::max(1, S(3) / 2));
				}
			}
			const RECT line{ 0, H - 1, rc.right, H };
			fill(dc, line, t.border);
			l.scroll.draw(dc, rc, H);
		}

		LRESULT CALLBACK list_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
		{
			auto* l = reinterpret_cast<List*>(GetWindowLongPtrW(w, GWLP_USERDATA));
			switch (msg) {
			case WM_NCCREATE:
				SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new List));
				return DefWindowProcW(w, msg, wp, lp);
			case WM_NCDESTROY:
				delete l;
				SetWindowLongPtrW(w, GWLP_USERDATA, 0);
				return DefWindowProcW(w, msg, wp, lp);
			}
			if (!l) {
				return DefWindowProcW(w, msg, wp, lp);
			}
			RECT rc{};
			GetClientRect(w, &rc);
			const auto repaint = [&] { InvalidateRect(w, nullptr, FALSE); };
			const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
			switch (msg) {
			case kTextSetBack:
				l->surface = wp != 0;
				repaint();
				return 0;
			case WM_SIZE:
				measure(w, *l);
				repaint();
				return 0;
			case WM_ERASEBKGND: return 1;
			case WM_GETDLGCODE: return DLGC_WANTARROWS;
			case WM_SETFOCUS:
			case WM_KILLFOCUS:
				repaint();
				return 0;
			case WM_PAINT:
				{
					if (l->width != rc.right) {
						measure(w, *l);
					}
					Buffered b(w);
					paint(w, *l, b.dc, b.rc);
					return 0;
				}
			case WM_MOUSEWHEEL:
				if (l->scroll.wheel(GET_WHEEL_DELTA_WPARAM(wp), S(18))) {
					l->hotRow = -1;
					repaint();
				}
				return 0;
			case WM_MOUSEMOVE:
				{
					TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, w, 0 };
					TrackMouseEvent(&t);
					bool dirty = l->scroll.move(w, rc, header_h(), pt);
					int  hotRow = -1, hotCol = -1;
					if (!l->scroll.drag && !l->scroll.hot) {
						if (pt.y < header_h()) {
							for (std::size_t k = 0; k < l->vis.size(); ++k) {
								if (pt.x >= gutter() + l->vis[k].x && pt.x < gutter() + l->vis[k].x + l->vis[k].w) {
									hotCol = static_cast<int>(k);
								}
							}
						} else {
							hotRow = row_at(*l, pt.y);
							if (hotRow >= 0 && l->rows[static_cast<std::size_t>(hotRow)].group) {
								hotRow = -1;
							}
						}
					}
					if (hotRow != l->hotRow || hotCol != l->hotCol || dirty) {
						l->hotRow = hotRow;
						l->hotCol = hotCol;
						repaint();
					}
					return 0;
				}
			case WM_MOUSELEAVE:
				l->hotRow = l->hotCol = -1;
				l->scroll.hot = false;
				repaint();
				return 0;
			case WM_LBUTTONDOWN:
			case WM_LBUTTONDBLCLK:
				{
					SetFocus(w);
					if (l->scroll.down(w, rc, header_h(), pt)) {
						repaint();
						return 0;
					}
					if (pt.y < header_h()) {
						for (const Col& c : l->vis) {
							if (pt.x >= gutter() + c.x && pt.x < gutter() + c.x + c.w) {
								notify(w, kListSort, -1, false, c.index);
							}
						}
						return 0;
					}
					const int row = row_at(*l, pt.y);
					if (row >= 0 && !l->rows[static_cast<std::size_t>(row)].group) {
						select(w, *l, row, true);
						if (pt.x < gutter() || msg == WM_LBUTTONDBLCLK) {
							toggle(w, *l, row);
						}
					}
					return 0;
				}
			case WM_LBUTTONUP:
				if (l->scroll.up(w)) {
					repaint();
				}
				return 0;
			case WM_RBUTTONDOWN:
				{
					SetFocus(w);
					const int row = row_at(*l, pt.y);
					if (row >= 0 && !l->rows[static_cast<std::size_t>(row)].group) {
						select(w, *l, row, true);
					}
					return 0;
				}
			case WM_CONTEXTMENU:
				{
					POINT sp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
					int   row = -1;
					if (lp == -1) {  // keyboard: at the selected row
						row = row_of_param(*l, l->data.selected);
						if (row < 0) {
							return 0;
						}
						ensure_visible(*l, row);
						const Row& r = l->rows[static_cast<std::size_t>(row)];
						sp = { gutter(), header_h() + r.y - l->scroll.pos + r.h };
						ClientToScreen(w, &sp);
					} else {
						POINT cp = sp;
						ScreenToClient(w, &cp);
						row = row_at(*l, cp.y);
					}
					if (row >= 0 && !l->rows[static_cast<std::size_t>(row)].group) {
						notify(w, kListContext, l->data.items[static_cast<std::size_t>(l->rows[static_cast<std::size_t>(row)].index)].param, false, -1, sp);
					}
					return 0;
				}
			case WM_KEYDOWN:
				switch (wp) {
				case VK_UP: move_selection(w, *l, -1, false, false); return 0;
				case VK_DOWN: move_selection(w, *l, 1, false, false); return 0;
				case VK_PRIOR: move_selection(w, *l, -1, true, false); return 0;
				case VK_NEXT: move_selection(w, *l, 1, true, false); return 0;
				case VK_HOME: move_selection(w, *l, -1, false, true); return 0;
				case VK_END: move_selection(w, *l, 1, false, true); return 0;
				case VK_SPACE: toggle(w, *l, row_of_param(*l, l->data.selected)); return 0;
				}
				break;
			}
			return DefWindowProcW(w, msg, wp, lp);
		}

		List* list_of(HWND w) { return w ? reinterpret_cast<List*>(GetWindowLongPtrW(w, GWLP_USERDATA)) : nullptr; }
	}

	void list_set_columns(HWND list, const std::vector<ListColumn>& cols)
	{
		if (List* l = list_of(list)) {
			l->cols = cols;
			measure(list, *l);
			InvalidateRect(list, nullptr, FALSE);
		}
	}

	void list_set(HWND list, ListData data)
	{
		List* l = list_of(list);
		if (!l) {
			return;
		}
		const LPARAM before = l->data.selected;
		l->data = std::move(data);
		l->hotRow = -1;
		rebuild_rows(*l);
		measure(list, *l);
		if (l->data.selected != before) {
			ensure_visible(*l, row_of_param(*l, l->data.selected));
		}
		InvalidateRect(list, nullptr, FALSE);
	}

	LPARAM list_selected(HWND list)
	{
		const List* l = list_of(list);
		return l ? l->data.selected : -1;
	}

	void list_check(HWND list, LPARAM param, bool on)
	{
		if (List* l = list_of(list)) {
			for (auto& it : l->data.items) {
				if (it.param == param && it.canCheck) {
					it.checked = on;
				}
			}
			InvalidateRect(list, nullptr, FALSE);
		}
	}

	bool list_item_rect(HWND list, LPARAM param, RECT& screen)
	{
		const List* l = list_of(list);
		const int   row = l ? row_of_param(*l, param) : -1;
		if (row < 0) {
			return false;
		}
		const Row& r = l->rows[static_cast<std::size_t>(row)];
		POINT      p{ 0, header_h() + r.y - l->scroll.pos };
		ClientToScreen(list, &p);
		RECT rc{};
		GetClientRect(list, &rc);
		screen = { p.x, p.y, p.x + rc.right, p.y + r.h };
		return true;
	}

	void detail::register_list(HINSTANCE inst)
	{
		WNDCLASSEXW wc{};
		wc.cbSize = sizeof(wc);
		wc.hInstance = inst;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.style = CS_DBLCLKS;
		wc.lpfnWndProc = list_proc;
		wc.lpszClassName = kListClass;
		RegisterClassExW(&wc);
	}
}
