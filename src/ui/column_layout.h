#pragma once

// Shared helpers for resizable table columns (Processes / Details headers).
// Geometry is produced by each page's layout function (single source of truth
// for paint, hit-testing and divider dragging); this header only holds the
// generic hit/menu helpers and unit conversions.

#include <cstdint>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "themed_menu.h"

namespace collayout {

constexpr int kDividerGrabLogical = 5; // +/- logical px around a divider
constexpr int kMinColumnLogical = 44;
constexpr int kMinNameLogical = 120;
constexpr int kMinPathLogical = 80;
constexpr int kMaxWidthLogical = 600;

inline constexpr UINT kMenuColBase = 1000;
inline constexpr UINT kMenuAutoFitAll = 2001;
inline constexpr UINT kMenuResetDefaults = 2002;

inline int px_to_logical(int px, int dpi)
{
    if (dpi <= 0)
        dpi = 96;
    if (px >= 0)
        return (px * 96 + dpi / 2) / dpi;
    return -(((-px) * 96 + dpi / 2) / dpi);
}

// Closest divider index within the grab zone, or -1.
inline int divider_at(const int* xs, int count, int x, int grab_px)
{
    int best = -1;
    int best_d = grab_px + 1;
    for (int i = 0; i < count; ++i) {
        const int d = xs[i] > x ? xs[i] - x : x - xs[i];
        if (d <= grab_px && d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

// Custom Win11 popup listing every column (checked = visible; Name always
// checked and disabled), then Auto-fit all columns and Reset columns to default.
inline int columns_popup_menu(HWND hwnd, const Theme& theme, const UiFonts& fonts, int dpi,
                              const wchar_t* const* labels, int count, uint32_t mask, POINT screen_pt)
{
    if (!hwnd)
        return 0;
    std::vector<ThemedMenuSpec> specs;
    specs.reserve(static_cast<size_t>(count) + 3);
    for (int i = 0; i < count; ++i) {
        specs.emplace_back(labels[i], static_cast<int>(kMenuColBase) + i, false,
                           (mask & (1u << i)) != 0, i != 0);
    }
    specs.emplace_back(L"", 0, true);
    specs.emplace_back(L"Auto-fit all columns", static_cast<int>(kMenuAutoFitAll));
    specs.emplace_back(L"Reset columns to default", static_cast<int>(kMenuResetDefaults));
    return show_themed_menu(hwnd, theme, fonts, dpi, screen_pt, specs);
}

inline uint32_t sanitize_mask(uint32_t mask, uint32_t default_mask, int count)
{
    const uint32_t all = count >= 32 ? 0xFFFFFFFFu : ((1u << count) - 1u);
    mask &= all;
    mask |= 1u; // Name always visible
    if (mask == 0)
        mask = default_mask;
    return mask;
}

} // namespace collayout
