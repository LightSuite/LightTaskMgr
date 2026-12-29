#pragma once

#include <cstdint>
#include <string>

// Persisted application settings (INI text under the data dir). Pure/Win32-free.
namespace core {

struct Settings {
    int theme_mode = 0; // 0 system, 1 light, 2 dark
    int refresh_ms = 1000; // 500 / 1000 / 2000
    bool confirm_end_task = true;
    bool minimize_to_tray = true;
    bool show_tray = true;
    bool alerts_enabled = true;
    int window_w = 1180;
    int window_h = 760;
    int nav_page = 0;

    // Table state (persisted additively).
    int process_sort_key = 1; // core::ProcessSortKey value
    bool process_sort_desc = true;
    int detail_sort_key = 0;
    bool detail_sort_desc = false;
    bool perf_show_kernel = false;

    // Table column layout (persisted additively): bit i = column i visible
    // (bit 0 / Name is always visible); widths are logical-px overrides per
    // column (0 = default layout).
    uint32_t process_col_mask = 0x7Fu;
    int process_col_widths[7] = { 0, 0, 0, 0, 0, 0, 0 };
    int process_col_order[7] = { 0, 1, 2, 3, 4, 5, 6 };
    uint32_t detail_col_mask = 0x1FFFu;
    int detail_col_widths[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int detail_col_order[13] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
};

std::wstring settings_serialize(const Settings& settings);
// Parses INI text into `out` (keeps defaults for missing/invalid keys).
// Returns true when at least one known key was applied.
bool settings_parse(const std::wstring& text, Settings& out);

} // namespace core
