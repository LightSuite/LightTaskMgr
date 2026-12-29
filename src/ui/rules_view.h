#pragma once

#include <cstdint>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/rules.h"
#include "widgets.h"

// Rules page state (geometry is filled by paint and reused by hit-testing).
struct RulesViewState {
    RECT area{};
    RECT scroll_track{};
    RECT scroll_thumb{};
    int scroll = 0;
    bool drag_scroll = false;
    int drag_grab = 0;
    int content_h = 0;

    RECT btn_add{};
    struct RuleRowRects {
        RECT row{};
        RECT toggle_box{};
        RECT toggle_hit{};
        RECT btn_edit{};
        RECT btn_delete{};
    };
    std::vector<RuleRowRects> rows;

    // Add/Edit form (inline card above the list).
    bool form_active = false;
    bool form_editing = false;
    uint64_t form_id = 0;
    core::Rule draft;
    TextEdit match_edit;
    TextEdit affinity_edit;
    int form_focus = 0; // 0 = match pattern, 1 = affinity mask

    RECT form_card{};
    RECT field_match{};
    RECT field_affinity{};
    RECT chk_path_row{};
    RECT chk_path_box{};
    RECT chk_watchdog_row{};
    RECT chk_watchdog_box{};
    RECT pill_priority[6]{};
    RECT pill_eff[3]{};
    RECT st_thr_minus{};
    RECT st_thr_val{};
    RECT st_thr_plus{};
    RECT st_dur_minus{};
    RECT st_dur_val{};
    RECT st_dur_plus{};
    RECT pill_watch[3]{};
    RECT btn_save{};
    RECT btn_cancel{};
    RECT list_top{}; // first list y (after form when active)
};
