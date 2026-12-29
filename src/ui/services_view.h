#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

// Services page state (owned by the Services page agent; additive only).
struct ServicesViewState {
    int sort_col = 0; // 0 Name, 1 PID, 2 Status
    bool sort_desc = false;
    int selected = -1;
    int scroll = 0;
    bool drag_scroll = false;
    int drag_grab = 0;
    std::wstring selected_name; // service key name (stable across refresh)
    // Geometry captured by paint for hit-testing (device px).
    RECT btn_start{};
    RECT btn_stop{};
    RECT btn_restart{};
    RECT btn_console{};
    RECT btn_refresh{};
    RECT card{};
    RECT header{};
    RECT body{};
    RECT scroll_track{};
    RECT scroll_thumb{};
    RECT sort_cells[6]{};
    int content_h = 0;
};
