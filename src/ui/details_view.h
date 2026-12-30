#pragma once

#include <cstdint>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/process_model.h"

// Details page state (owned by the Processes page agent; additive only).
struct DetailsViewState {
    core::ProcessSortKey sort_key = core::ProcessSortKey::Pid;
    bool sort_desc = false;
    uint32_t selected_pid = 0;
    uint64_t selected_start_ms = 0;
    int scroll = 0;
    bool drag_scroll = false;

    // ---- additive page-local state (geometry shared by paint + hit-test)
    bool initialized = false;
    int drag_offset = 0;
    RECT alert_rect{};
    RECT alert_view{};
    RECT btn_run{};
    RECT btn_end{};
    RECT btn_more{};
    RECT card{};
    RECT header_row{};
    RECT list_area{};
    RECT track{};
    RECT col_rects[13]{};
    // Column layout state (additive): visibility mask, logical-px width
    // overrides (0 = default), divider geometry shared by paint + hit-test.
    uint32_t col_mask = 0x1FFFu;
    int col_widths[13] = {};
    int col_order[13] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 }; // left-to-right column ids
    bool widths_custom = false;                                      // explicit widths (flow layout)
    int visible_order[13] = {};
    int visible_count = 0;
    int divider_x[13] = {};
    int divider_col[13] = {}; // column resized by that divider (its right edge)
    int divider_count = 0;
    int hover_divider = -1;
    bool cursor_sizewe = false;
    bool drag_resize = false;
    bool drag_moved = false;
    int drag_divider = -1;
    int drag_start_x = 0;
    int drag_base_px[13] = {};
    uint64_t last_divider_click_ms = 0;
    int last_divider_click_col = -1;
    // Header column reordering (press, drag horizontally, release) vs click-sort.
    int reorder_press_col = -1;
    POINT reorder_press_pt{ 0, 0 };
    int reorder_drag_col = -1;
    int pending_sort_col = -1;
    struct Row {
        uint32_t pid = 0;
        int top = 0;
        int bottom = 0;
    };
    std::vector<Row> rows;
    std::vector<core::ProcessInfo> items;
    int content_h = 0;
    int visible_h = 0;
};
