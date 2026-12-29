#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

#include "../core/history.h"

// App history page state (owned by the History page agent; additive only).
struct HistoryViewState {
    core::HistorySortKey sort_key = core::HistorySortKey::CpuTime;
    bool sort_desc = true;
    int selected = -1;
    int scroll = 0;
    std::wstring selected_name; // selection resolved by name (stable across refresh/sort)
    bool drag_scroll = false;
    int drag_grab = 0;
    // Geometry captured by paint for hit-testing (device px).
    RECT btn_delete{};
    RECT card{};
    RECT header{};
    RECT body{};
    RECT scroll_track{};
    RECT scroll_thumb{};
    RECT sort_cells[5]{};
    int content_h = 0;
};
