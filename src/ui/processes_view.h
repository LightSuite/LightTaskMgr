#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/process_model.h"
#include "../core/process_tree.h"

// Processes page state (owned by the Processes page agent; additive only).
struct ProcessesViewState {
    core::ProcessSortKey sort_key = core::ProcessSortKey::Cpu;
    bool sort_desc = true;
    uint32_t selected_pid = 0;     // selected process row (0 = none)
    std::wstring selected_group;   // selected group header key ("" = none)
    int scroll = 0;                // pixel offset into the row list
    bool drag_scroll = false;

    // ---- additive page-local state (geometry shared by paint + hit-test)
    bool initialized = false;
    int drag_offset = 0;
    std::unordered_set<uint32_t> expanded; // group main_pid (survives snapshot rebuilds)
    RECT alert_rect{};
    RECT alert_view{};
    RECT btn_run{};
    RECT btn_end{};
    RECT btn_eff{};
    RECT btn_more{};
    RECT card{};
    RECT header_row{};
    RECT list_area{};
    RECT track{};
    RECT col_rects[9]{};
    // Column layout state (additive): visibility mask, logical-px width
    // overrides (0 = default), divider geometry shared by paint + hit-test.
    // Slot 1 is the retired Status column (kept so persisted IDs stay stable;
    // its mask bit is always clear and it is never rendered or offered in the
    // column menu).
    uint32_t col_mask = 0x1FDu;
    int col_widths[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int col_order[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 }; // left-to-right column ids
    bool widths_custom = false;                       // explicit widths (flow layout, no fill)
    int visible_order[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int visible_count = 0;
    int divider_x[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };   // pixel x of each column's right edge
    int divider_col[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 }; // column resized by that divider
    int divider_count = 0;
    int hover_divider = -1; // index into divider_* (-1 none)
    bool cursor_sizewe = false;
    bool drag_resize = false;
    bool drag_moved = false;
    int drag_divider = -1;
    int drag_start_x = 0;
    int drag_base_col_px[9] = {};
    uint64_t last_divider_click_ms = 0;
    int last_divider_click_col = -1;
    // Header column reordering (press, drag horizontally, release) vs click-sort.
    int reorder_press_col = -1;
    POINT reorder_press_pt{ 0, 0 };
    int reorder_drag_col = -1;
    int pending_sort_col = -1;
    struct Row {
        int kind = 0; // 0 category header, 1 group row, 2 expanded child process, 3 process-tree node
        int group_index = -1;
        int category = 0; // 0 Apps, 1 Background, 2 Windows
        uint32_t pid = 0;
        uint32_t group_main = 0;
        int top = 0;
        int bottom = 0;
        int tree_node = -1; // index into tree.nodes when kind == 3
        int depth = 0;      // indentation depth for tree rows
    };
    std::vector<Row> rows;
    std::vector<core::AppGroup> display_groups;
    int category_counts[3] = { 0, 0, 0 };
    int content_h = 0;
    int visible_h = 0;
    uint64_t last_click_ms = 0;
    uint32_t last_click_group = 0;

    // ---- tree view + multi-selection (additive)
    bool tree_mode = false;
    std::unordered_set<uint32_t> tree_expanded;
    // Transient filter-only tree expansion (never persisted) so typing a
    // filter cannot mutate or grow the saved expansion set.
    std::unordered_set<uint32_t> tree_filter_expanded;
    std::unordered_set<uint32_t> tree_filter_collapsed;
    uint64_t expand_version = 0; // bumped on any expand/collapse change
    uint64_t tree_set_version = 0; // bumped on tree expanded/default changes
    bool tree_expand_initialized = false;
    std::unordered_set<uint32_t> selected_pids;
    std::unordered_map<uint32_t, uint64_t> selected_starts; // pid -> identity start_time_ms
    int sel_anchor_row = -1;
    RECT toggle_list{};
    RECT toggle_tree{};
    RECT toggle_expand_all{};
    bool all_expanded = false;
    int expandable_count = 0;
    int expanded_count = 0;
    RECT notice_rect{};
    RECT notice_exclude{};
    // Cached model (rows/display_groups/tree) rebuilt once per snapshot/filter/sort/expand.
    bool model_valid = false;
    uint64_t model_snapshot_ts = 0;
    size_t model_process_count = 0;
    std::wstring model_search;
    core::ProcessSortKey model_sort_key = core::ProcessSortKey::Cpu;
    bool model_sort_desc = true;
    bool model_tree_mode = false;
    uint64_t model_expand_version = 0;
    core::ProcessTree tree;
};
