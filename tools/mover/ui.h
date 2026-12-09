// SKSE-Bridge Mover: small Win32 UI helpers (theme colours, DPI-aware fonts, owner-drawn buttons and banner, task dialogs).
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
	struct Theme
	{
		bool     highContrast{ false };  // system high-contrast mode: only system colours are used
		COLORREF window{}, text{}, subtle{}, band{}, border{};
		COLORREF accent{}, accentPressed{}, accentText{};
		COLORREF buttonFace{}, buttonPressed{}, buttonBorder{};
		COLORREF disabledFace{}, disabledText{};
	};
	Theme make_theme();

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

	// Owner-drawn push button: primary = filled with the accent colour. `behind` is the colour around the rounded corners.
	void draw_button(const DRAWITEMSTRUCT& d, const Theme& t, HFONT font, bool primary, COLORREF behind, UINT dpi);

	enum class Icon
	{
		none,
		info,
		warning,
		error,
		shield
	};
	// Message banner: tinted background, accent bar, system icon, wrapped text.
	void draw_banner(HDC dc, const RECT& rc, const Theme& t, Tone k, Icon icon, const std::wstring& text, HFONT font, UINT dpi);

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
		bool                      requireVerification{ false };  // custom buttons stay disabled until the box is ticked
	};
	// Shows a task dialog (MessageBox fallback if TaskDialogIndirect is unavailable). Returns the chosen button id;
	// IDCANCEL when cancelled or closed.
	int show(HWND owner, const Dialog& d);
}
