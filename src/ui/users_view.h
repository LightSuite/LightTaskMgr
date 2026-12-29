#pragma once

#include <cstdint>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Users page state (owned by the Processes page agent; additive only).
struct UsersViewState {
    int selected = -1;
    std::vector<uint32_t> expanded_sessions;
    int scroll = 0;

    // ---- additive page-local state (geometry shared by paint + hit-test)
    bool drag_scroll = false;
    int drag_offset = 0;
    RECT card{};
    RECT caption_row{};
    RECT header_row{};
    RECT list_area{};
    RECT track{};
    RECT col_rects[6]{};
    struct Row {
        int kind = 0; // 1 session, 2 child process
        int session_index = -1;
        uint32_t session_id = 0;
        uint32_t pid = 0;
        int top = 0;
        int bottom = 0;
    };
    std::vector<Row> rows;
    int content_h = 0;
    int visible_h = 0;
    bool has_selection = false;
    uint32_t selected_session_id = 0;
    uint32_t selected_pid = 0;
    bool selected_child = false;
    uint64_t last_click_ms = 0;
    uint32_t last_click_session = 0;
};
