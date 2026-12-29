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

// "Locked files" finder page state.
struct FinderViewState {
    RECT area{};
    RECT path_card{};
    RECT path_field{};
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
    std::wstring error;
    std::wstring status_line;
    std::wstring result_path;
    std::vector<core::FileLockEntry> entries;
    int selected = -1;
};
