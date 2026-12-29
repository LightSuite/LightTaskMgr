#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "ui_style.h"
#include "widgets.h"

// Compact tray quick panel (Windows 11 rounded flyout, Light family style):
// live CPU / Memory sparklines, top process, process count + uptime, and
// LightCleaner quick actions. Shared geometry for paint + hit-testing; the
// paint routine is windowless so the render/flow harness can exercise it.

struct QuickPanelData {
    double cpu_percent = 0.0;
    uint32_t cpu_speed_mhz = 0;
    uint64_t mem_used = 0;
    uint64_t mem_total = 0;
    double mem_percent = 0.0;
    std::wstring top_name;
    std::wstring top_path; // exe path for the top process icon ("" -> fallback/name key)
    std::wstring top_exe;  // exe file name (fallback key/icon family)
    double top_cpu = 0.0;
    uint32_t process_count = 0;
    uint64_t uptime_ms = 0;
    float cpu_hist[60] = {}; // index 0 = newest
    float mem_hist[60] = {}; // 0..100 %
    bool cleaner_installed = false;
    bool cleaner_ready = false; // LightLink state fresh (commands reachable)
    std::wstring cleaner_status; // "Active" / "Ready" / "Not installed" / ...
    std::wstring version;
};

struct QuickPanelCallbacks {
    std::function<QuickPanelData()> snapshot;
    std::function<void()> refresh;
    std::function<bool()> boost_cleaner;
    std::function<void()> open_cleaner;
    std::function<void()> open_main;
};

enum QuickPanelHit {
    QPHit_None = 0,
    QPHit_Boost = 1,
    QPHit_OpenCleaner = 2,
    QPHit_Refresh = 3,
    QPHit_Open = 4,
};

struct QuickPanelLayout {
    int width = 0;
    int height = 0;
    RECT header{};
    RECT card{};
    RECT cpu_label{};
    RECT cpu_graph{};
    RECT mem_label{};
    RECT mem_graph{};
    RECT top_row{};
    RECT proc_row{};
    RECT cleaner_row{};
    RECT cleaner_note{};
    RECT btn_boost{};
    RECT btn_cleaner{};
    RECT row_refresh{};
    RECT row_open{};
    int sep1_y = 0;
    int sep2_y = 0;
    bool has_cleaner_buttons = false;
};

// Logical width of the flyout (scaled by quick_panel_layout).
inline constexpr int kQuickPanelWidthLogical = 340;

QuickPanelLayout quick_panel_layout(int dpi, bool cleaner_installed);
int quick_panel_hit(const QuickPanelLayout& layout, POINT pt);

// Paints the full rounded panel (background + content + border) into `c`.
void quick_panel_paint(Canvas& c, const Theme& theme, const UiFonts& fonts, HICON icon, int dpi,
                       const QuickPanelData& data, const QuickPanelLayout& layout, int hover_hit,
                       bool boosted);

// Real flyout window anchored bottom-right of the cursor monitor's work area;
// runs a local message loop until dismissed (outside click, deactivation,
// capture loss, Escape). No-op when owner is null (render/flow harness).
void show_quick_panel(HWND owner, HICON icon, const Theme& theme, const UiFonts& fonts, int dpi,
                      const QuickPanelCallbacks& callbacks);
