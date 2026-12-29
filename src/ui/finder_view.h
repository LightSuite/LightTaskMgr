#pragma once

#include <cstdint>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/file_lock.h"
#include "widgets.h"

// One selected path in a picker batch (results are grouped per path).
struct FinderPathState {
    std::wstring path; // normalized display path
    bool done = false;
    bool scanning = false;
    bool cancelled = false;
    bool needs_admin_hint = false;
    bool truncated = false;
    std::wstring error;
    int count = 0;
};

// "Locked files" finder page state.
struct FinderViewState {
    RECT area{};
    RECT path_card{};
    RECT path_field{};
    RECT btn_add{};
    RECT btn_search{};
    RECT btn_cancel{};
    RECT status_rect{};
    RECT hint_rect{};

    RECT actions_row{};
    RECT btn_close{};
    RECT btn_open{};
    RECT btn_end{};
    RECT btn_copy{};
    RECT btn_show{};

    RECT results_card{};
    RECT header_row{};
    RECT list_area{};
    RECT track{};
    RECT col_rects[5]{}; // Name, PID, User, Handle, Path
    int scroll = 0;
    bool drag_scroll = false;
    int drag_offset = 0;
    int content_h = 0;
    int visible_h = 0;

    TextEdit path_edit;
    bool path_focused = false;
    bool busy = false;
    bool searched = false;
    bool cancelled = false;
    bool needs_admin_hint = false;
    bool truncated = false;
    bool multi = false; // picker batch: results are grouped per selected path
    std::vector<FinderPathState> paths;
    std::vector<std::wstring> queue;
    std::wstring scanning_path;
    std::wstring error;
    std::wstring status_line;
    std::wstring result_path;
    std::vector<core::FileLockEntry> entries;
    int selected = -1;
};
