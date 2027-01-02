#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "rules.h"

// Persisted application settings (INI text under the data dir). Pure/Win32-free.
namespace core {

// Default outer window size (logical/DIP px). Height fits the Performance
// resource column through the GPU card (CPU, Memory, up to 4 disks, Ethernet,
// GPU = 8 cards: 8*74 + 7*8 = 648) plus page top (64), status strip (30), a
// small bottom margin and the window frame. Clamped to the monitor work area.
constexpr int kDefaultWindowW = 1180;
constexpr int kDefaultWindowH = 820;

// ProBalance contention threshold range/step shared by settings parsing, the
// Settings stepper and the automation clamp (copy says 30-99%).
constexpr int kProbalanceThresholdMin = 30;
constexpr int kProbalanceThresholdMax = 99;
constexpr int kProbalanceThresholdStep = 5;

struct Settings {
    int theme_mode = 0; // 0 system, 1 light, 2 dark
    int refresh_ms = 1000; // 500 / 1000 / 2000
    bool confirm_end_task = true;
    bool minimize_to_tray = true;
    bool show_tray = true;
    bool alerts_enabled = true;
    bool always_on_top = false;
    int window_w = kDefaultWindowW;
    int window_h = kDefaultWindowH;
    int window_x = 0; // normal outer rect, logical px (valid when window_position_set)
    int window_y = 0;
    bool window_position_set = false;
    bool window_maximized = false;
    int nav_page = 0;

    // Table state (persisted additively).
    int process_sort_key = 1; // core::ProcessSortKey value
    bool process_sort_desc = true;
    bool process_sort_explicit = false; // user changed process sort (disables legacy migration)
    int detail_sort_key = 0;
    bool detail_sort_desc = false;
    bool perf_show_kernel = false;
    // CPU graph display mode: 0 overall utilization, 1 per-logical-processor
    // grid, 2 single logical processor (perf_cpu_core = 0-based index).
    int perf_cpu_mode = 0;
    int perf_cpu_core = 0;
    // Performance page: show all resource graphs + stats together (default off
    // keeps the resource list + selected detail layout).
    bool perf_all_graphs = false;

    // Table column layout (persisted additively): bit i = column i visible
    // (bit 0 / Name is always visible; bit 1 is the retired Status slot and
    // must stay clear; bits 7/8 = Peak usage / CPU time); widths are
    // logical-px overrides per column (0 = default layout). Legacy files with
    // 7-entry layouts are migrated so Status disappears and the two new
    // columns start visible.
    uint32_t process_col_mask = 0x1FDu;
    int process_col_widths[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int process_col_order[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
    uint32_t detail_col_mask = 0x1FFFu;
    int detail_col_widths[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int detail_col_order[13] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };

    // Processes tree view (additive): tree/list mode + expanded tree PIDs.
    bool process_tree_mode = false;
    bool process_tree_expand_set = false; // distinguishes "never initialized" from "all collapsed"
    std::wstring process_tree_expanded;

    // ProBalance + persistent rules (additive). ProBalance defaults OFF
    // (conservative: opt-in from Settings -> ProBalance).
    bool probalance_enabled = false;
    int probalance_threshold = 70; // system CPU% contention threshold
    std::vector<Rule> rules;
};

// Pure window placement validation against a monitor work area (logical px):
// sizes are clamped into the work area, positions that would be off-screen are
// pulled inside, and unset/invalid positions are centered.
struct WindowPlacement {
    int x = 0;
    int y = 0;
    int w = kDefaultWindowW;
    int h = kDefaultWindowH;
    bool position_set = false;
    bool maximized = false;
};
WindowPlacement clamp_window_placement(WindowPlacement p, int work_left, int work_top, int work_right,
                                       int work_bottom);

std::wstring settings_serialize(const Settings& settings);
// Parses INI text into `out` (keeps defaults for missing/invalid keys).
// Returns true when at least one known key was applied.
bool settings_parse(const std::wstring& text, Settings& out);

} // namespace core
