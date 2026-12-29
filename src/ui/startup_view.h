#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

// Startup apps page state (owned by the Startup page agent; additive only).
struct StartupViewState {
    int sort_col = 0; // 0 Name, 1 Publisher, 2 Status
    bool sort_desc = false;
    int selected = -1;
    int scroll = 0;
    bool drag_scroll = false;
    int drag_grab = 0;
    std::wstring selected_key; // name + source + location (stable across refresh)
    // Geometry captured by paint for hit-testing (device px).
    RECT btn_toggle{};
    RECT btn_location{};
    RECT card{};
    RECT header{};
    RECT body{};
    RECT scroll_track{};
    RECT scroll_thumb{};
    RECT sort_cells[5]{};
    int content_h = 0;
};
