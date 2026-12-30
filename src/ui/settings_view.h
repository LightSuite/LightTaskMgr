#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Settings page state (owned by the Settings page agent; additive only).
struct SettingsViewState {
    int scroll = 0;
    bool drag_scroll = false;
    int drag_grab = 0;
    // Geometry captured by paint for hit-testing (device px).
    RECT area{};
    RECT scroll_track{};
    RECT scroll_thumb{};
    int content_h = 0;
    RECT pills_theme[3]{};
    RECT pills_refresh[3]{};
    RECT toggle_rows[5]{};
    RECT toggle_boxes[5]{};
    bool autostart_enabled = false;
    bool desktop_shortcut_enabled = false;
    bool start_menu_shortcut_enabled = false;
    bool shell_integration_enabled = false;
    RECT toggle_rows_integration[3]{};
    RECT toggle_boxes_integration[3]{};
    RECT toggle_row_taskmgr{};
    RECT toggle_box_taskmgr{};
    RECT toggle_row_probalance{};
    RECT toggle_box_probalance{};
    RECT btn_about{};
    bool btn_about_pressed = false;
    RECT pb_thr_minus{};
    RECT pb_thr_val{};
    RECT pb_thr_plus{};
    RECT btn_open_data{};
    RECT btn_update{};
};
