// SKSE-Bridge Mover: Win32 UI kit. Dark and light themes, DPI-aware fonts, and the Mover's own controls: buttons,
// dropdown, pop-up menu, text view, plugin list and dialogs are all drawn here, so both themes look the same on every
// Windows version (no system-themed control or scroll bar is left to turn up light in the dark theme).
// No application state lives here; mover.cpp owns the window and decides what is shown.
#pragma once

#ifndef _WIN32_WINNT
#	define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace mover::ui
{
	enum class Mode
	{
		dark,  // the default, whatever Windows is set to
		light
	};

	struct Theme
	{
		bool     highContrast{ false };  // system high-contrast mode: only system colours are used, whatever the mode
		bool     dark{ true };
		COLORREF window{}, text{}, subtle{}, border{};
		COLORREF surface{};                 // cards
		COLORREF input{}, inputBorder{};    // text boxes, dropdowns
		COLORREF hover{}, selected{};       // list rows, pop-up items
		COLORREF accent{}, accentHover{}, accentPressed{}, accentText{};
		COLORREF buttonFace{}, buttonHover{}, buttonPressed{}, buttonBorder{};
		COLORREF disabledFace{}, disabledText{};
		COLORREF scrollThumb{}, scrollThumbHot{};
	};
	Theme make_theme(Mode m);

	// Colour roles for badges, list cells and the banner.
	enum class Tone
	{
		neutral,
		accent,  // suggested / information
		ok,
		warn,    // unclear, needs a look
		error,   // problem, blocked by a fault
		legacy,  // run by SKSE-Bridge
		muted,   // not used by the game
		blocked  // advised but cannot be done here
	};
	struct ToneColors
	{
		COLORREF text, bg;
	};
	ToneColors tone(const Theme& t, Tone k);

	UINT dpi_of(HWND w);  // the window's monitor DPI (per-monitor v2), or the system DPI on older Windows
	inline int scale(int v, UINT dpi) { return MulDiv(v, static_cast<int>(dpi), 96); }

	struct Fonts
	{
		HFONT body{}, bold{}, caption{}, heading{}, title{};
		void  destroy();
	};
	Fonts make_fonts(UINT dpi);

	// Once at start / end of the program (GDI+ for smooth rounded shapes; window classes of the controls below).
	void init(HINSTANCE inst);
	void shutdown();
	// What the controls draw with. The pointers must stay valid; call again after the theme, fonts or DPI change.
	void set_context(const Theme* theme, const Fonts* fonts, UINT dpi);
	// Dark or light title bar to match the theme (Windows 10 2004 and later; no effect elsewhere).
	void apply_titlebar(HWND w, const Theme& t);

	// ---- drawing
	// Filled rounded rectangle with a 1 px border (border == fill: none), anti-aliased.
	void fill_round(HDC dc, const RECT& rc, int radius, COLORREF fill, COLORREF border);
	enum class ButtonKind
	{
		normal,
		primary,   // filled with the accent colour
		segment,   // one of a group, not chosen
		segmentOn  // the chosen one of a group
	};
	// Owner-drawn push button. `behind` is the colour around the rounded corners.
	void draw_button(const DRAWITEMSTRUCT& d, const Theme& t, HFONT font, ButtonKind kind, COLORREF behind, UINT dpi);
	// Makes an owner-drawn button repaint when the mouse enters and leaves it (draw_button shows the hover state).
	void track_hover(HWND button);

	enum class Icon
	{
		none,
		info,
		warning,
		error,
		shield
	};
	// Message banner: tinted background, accent bar, icon, wrapped text.
	void draw_banner(HDC dc, const RECT& rc, const Theme& t, Tone k, Icon icon, const std::wstring& text, HFONT font, UINT dpi, COLORREF behind);
	// Small rounded label ("Suggested", "OK").
	void draw_pill(HDC dc, const RECT& rc, const Theme& t, Tone k, const std::wstring& text, HFONT font, UINT dpi);

	// ---- pop-up menu (replaces system menus). Returns the chosen item's id, or 0.
	struct PopupItem
	{
		int          id{ 0 };  // 0: separator
		std::wstring text;
		bool         checked{ false };
		bool         disabled{ false };
	};
	// Opens below `anchor` (screen coordinates), at least as wide as it; above when there is no room below.
	int popup(HWND owner, const RECT& anchor, const std::vector<PopupItem>& items, int minWidth = 0);

	// ---- dropdown: answers CB_ADDSTRING, CB_RESETCONTENT, CB_SETCURSEL, CB_GETCURSEL, CB_GETCOUNT like a combo box and
	// sends CBN_SELCHANGE to its parent.
	inline constexpr wchar_t kDropdownClass[] = L"SkbDropdown";

	// ---- read-only text view with word wrap and its own scroll bar. WM_SETTEXT sets the text; kTextAppend adds a line
	// and scrolls to the end. Ctrl+C and the right-click menu copy all of it.
	inline constexpr wchar_t kTextClass[] = L"SkbText";
	inline constexpr UINT    kTextAppend = WM_APP + 40;      // lParam: const wchar_t* line
	inline constexpr UINT    kTextSetBack = WM_APP + 41;     // wParam: 0 window colour, 1 surface colour

	// ---- plugin list: rows in groups, a tick box per row, sortable header, own scroll bar.
	inline constexpr wchar_t kListClass[] = L"SkbList";
	struct ListColumn
	{
		std::wstring title;
		int          width{ 100 };   // at 96 DPI; the minimum when `weight` is set
		int          weight{ 0 };    // share of the spare width
		int          priority{ 0 };  // columns with the highest number are dropped first when the list is narrow
	};
	struct ListCell
	{
		std::wstring text;
		Tone         tone{ Tone::neutral };
		bool         colored{ false };  // text in the tone's colour
		bool         pill{ false };     // drawn as a pill in the tone's colours
		bool         bold{ false };
		bool         dot{ false };      // a small dot in the tone's colour before the text
	};
	struct ListItem
	{
		LPARAM                param{ 0 };
		int                   group{ 0 };
		bool                  canCheck{ false }, checked{ false };
		bool                  dim{ false };  // a copy the game does not use
		std::vector<ListCell> cells;         // one per column
		std::wstring          note;          // second line, under the columns after the first
	};
	struct ListGroup
	{
		int          id{ 0 };
		std::wstring title;
		Tone         tone{ Tone::neutral };
	};
	struct ListData
	{
		std::vector<ListGroup> groups;  // in display order; items keep their order inside a group
		std::vector<ListItem>  items;
		std::wstring           empty;    // shown when there are no items
		LPARAM                 selected{ -1 };
		int                    sortCol{ -1 };
		bool                   sortAsc{ true };
	};
	void   list_set_columns(HWND list, const std::vector<ListColumn>& cols);
	void   list_set(HWND list, ListData data);  // keeps the scroll position; scrolls a new selection into view
	LPARAM list_selected(HWND list);            // -1: none
	void   list_check(HWND list, LPARAM param, bool on);
	bool   list_item_rect(HWND list, LPARAM param, RECT& screen);
	// WM_NOTIFY codes sent to the parent (NMHDR is the first member of ListNotify).
	inline constexpr UINT kListSelect = 0x5001;   // param: the row, or -1
	inline constexpr UINT kListCheck = 0x5002;    // param, checked
	inline constexpr UINT kListSort = 0x5003;     // column
	inline constexpr UINT kListContext = 0x5004;  // param, pt (screen)
	struct ListNotify
	{
		NMHDR  hdr;
		LPARAM param;
		bool   checked;
		int    column;
		POINT  pt;
	};

	// ---- dialogs
	struct DialogButton
	{
		int          id;
		std::wstring text;
	};
	struct Dialog
	{
		std::wstring              title, instruction, content, expanded, footer, verification;
		std::wstring              expandLabel, collapseLabel;  // e.g. "Show the files" / "Hide the files"
		Icon                      icon{ Icon::info }, footerIcon{ Icon::none };
		std::vector<DialogButton> buttons;            // custom buttons, left to right
		bool                      cancel{ false };     // add a Cancel button
		bool                      ok{ false };         // add an OK button
		int                       defaultId{ 0 };      // 0: the first button
		bool                      expandedOpen{ false };
		bool                      requireVerification{ false };  // unused (kept for callers)
	};
	// Shows a modal dialog in the current theme. Returns the chosen button id; IDCANCEL when cancelled or closed.
	int show(HWND owner, const Dialog& d);
}
