// SKSE-Bridge Mover UI kit: shared between ui.cpp, controls.cpp and list.cpp. Not for mover.cpp.
#pragma once

#include "ui.h"

namespace mover::ui::detail
{
	struct Context
	{
		const Theme* theme{ nullptr };
		const Fonts* fonts{ nullptr };
		UINT         dpi{ 96 };
		HINSTANCE    inst{ nullptr };
	};
	Context& ctx();
	inline int S(int v) { return scale(v, ctx().dpi); }

	void register_controls(HINSTANCE inst);  // controls.cpp
	void register_list(HINSTANCE inst);      // list.cpp

	// Shapes (anti-aliased; plain GDI in high-contrast mode)
	void fill_ellipse(HDC dc, const RECT& rc, COLORREF fill);
	void draw_check(HDC dc, const RECT& box, COLORREF color, int penWidth);
	void draw_chevron(HDC dc, const RECT& box, COLORREF color, bool up, int penWidth);  // open "v" or "^" centred in box
	void draw_text(HDC dc, const std::wstring& s, RECT rc, HFONT font, COLORREF color, UINT format);
	int  text_width(HDC dc, const std::wstring& s, HFONT font);
	void copy_to_clipboard(HWND owner, const std::wstring& s);

	// Paints through a memory bitmap: no flicker. Use as: Buffered b(wnd); ... draw on b.dc ...; (blits in the destructor)
	struct Buffered
	{
		explicit Buffered(HWND w);
		~Buffered();
		Buffered(const Buffered&) = delete;
		Buffered& operator=(const Buffered&) = delete;
		HWND        wnd;
		PAINTSTRUCT ps{};
		HDC         target{}, dc{};
		HBITMAP     bmp{};
		HGDIOBJ     old{};
		RECT        rc{};
	};

	// The controls' own vertical scroll bar: a thin thumb at the right edge, shown only when the content is taller.
	struct Scroll
	{
		int  pos{ 0 }, content{ 0 }, page{ 0 };
		bool hot{ false }, drag{ false };
		int  grab{ 0 };  // where inside the thumb the drag started

		[[nodiscard]] int  max_pos() const { return content > page ? content - page : 0; }
		[[nodiscard]] bool needed() const { return content > page && page > 0; }
		void               clamp();
		[[nodiscard]] RECT track(const RECT& client, int top) const;  // top: where the scrolled area starts
		[[nodiscard]] RECT thumb(const RECT& client, int top) const;
		void               draw(HDC dc, const RECT& client, int top) const;
		// Mouse handling; each returns true when the control must repaint. `pt` is in client coordinates.
		bool down(HWND w, const RECT& client, int top, POINT pt);
		bool move(HWND w, const RECT& client, int top, POINT pt);
		bool up(HWND w);
		bool wheel(int delta, int line);
	};
}
