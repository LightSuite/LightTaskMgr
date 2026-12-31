#pragma once

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "theme.h"
#include "ui_style.h"

// Custom Windows 11 popup menus: a rounded WS_POPUP surface painted with the
// active Theme (flat near-white/dark token surface, 1 px hairline border, soft
// drop shadow), 32 px logical rows, hover pill, accent check, right-aligned
// accelerators/chevrons and 150 ms fade/slide. Keyboard navigation, submenus,
// monitor work-area clamping and capture/click-outside dismissal are handled
// by the component itself (no native TrackPopupMenu / owner-draw HMENU).

struct ThemedMenuSpec {
    ThemedMenuSpec() = default;
    ThemedMenuSpec(std::wstring item_text, int item_id, bool item_separator = false,
                   bool item_checked = false, bool item_enabled = true,
                   std::wstring item_accel = std::wstring())
        : text(std::move(item_text)), id(item_id), separator(item_separator),
          checked(item_checked), enabled(item_enabled), accel(std::move(item_accel))
    {
    }

    std::wstring text;
    int id = 0;
    bool separator = false;
    bool checked = false;
    bool enabled = true;
    bool is_default = false;
    std::wstring accel;
    std::vector<ThemedMenuSpec> submenu; // non-empty: popup submenu
};

// Shows a custom Win11 popup menu at screen_pt (clamped to the monitor work
// area); returns the chosen item id, or 0 when dismissed.
int show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, POINT screen_pt,
                     const std::vector<ThemedMenuSpec>& specs);
