#pragma once

#include <algorithm>

#include "../core/icon_cache.h"
#include "../platform/process_icons.h"
#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

// Shared process-icon painter (Processes rows, Details rows, quick panel).
// Draws the extracted bitmap when available; otherwise paints a crisp
// theme-aware vector fallback: a gear glyph for service hosts and a generic
// blue/white window-tile process icon for everything else.
inline void paint_process_icon(Canvas& c, const Theme& th, const UiFonts& fonts, RECT box,
                               const platform::ProcessIconPtr& icon, core::ProcessIconFallback fallback)
{
    const int w = static_cast<int>(box.right - box.left);
    const int h = static_cast<int>(box.bottom - box.top);
    if (w <= 0 || h <= 0)
        return;
    if (icon && icon->size > 0 && icon->bgra.size() == static_cast<size_t>(icon->size) * icon->size) {
        c.draw_bitmap(icon->bgra.data(), icon->size, icon->size, box.left, box.top, w, h);
        return;
    }
    if (fallback == core::ProcessIconFallback::Service) {
        // Generic service-host icon: gear glyph, theme-aware blue-grey.
        const COLORREF gear = th.dark ? RGB(154, 192, 234) : RGB(72, 102, 142);
        c.text(fonts.icons, L"\uE713", box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, gear);
        return;
    }
    // Generic process icon: blue rounded tile with a white four-pane window.
    const int u = std::min(w, h);
    const int x0 = box.left + (w - u) / 2;
    const int y0 = box.top + (h - u) / 2;
    const auto pt = [u](int n) { return (u * n + 8) / 16; };
    const int m = pt(1);
    const COLORREF tile = th.dark ? RGB(86, 170, 255) : RGB(0, 120, 212);
    const COLORREF glass = th.dark ? RGB(244, 249, 255) : RGB(255, 255, 255);
    c.round_fill(x0 + m, y0 + m, x0 + u - m, y0 + u - m, std::max(1, pt(3)), tile);
    const int wx0 = x0 + pt(4);
    const int wy0 = y0 + pt(4);
    const int wx1 = x0 + u - pt(4);
    const int wy1 = y0 + u - pt(4);
    c.round_fill(wx0, wy0, wx1, wy1, std::max(1, pt(1)), glass);
    const int bar = std::max(1, pt(1));
    const int cx = (wx0 + wx1) / 2;
    const int cy = (wy0 + wy1) / 2;
    c.fill_rect(cx, wy0, cx + bar, wy1, tile);
    c.fill_rect(wx0, cy, wx1, cy + bar, tile);
}
