#pragma once

#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Performance page state (owned by the Performance page agent; additive only).
struct PerformanceViewState {
    int selected_kind = 0; // 0 CPU, 1 Memory, 2 Disk, 3 Net, 4 GPU, 5 NPU
    int selected_index = 0;

    // ---- additive page-local state (geometry shared by paint + hit-test)
    int hover_kind = -1;
    int hover_index = -1;
    int scroll = 0; // pixel offset into the left resource card list
    bool drag_scroll = false;
    int drag_offset = 0;
    RECT list_rect{};
    RECT main_rect{};
    RECT graph_rect{};
    RECT cpu_graph_rect{}; // CPU graph / per-core grid hit area (right-click menu)
    RECT track{};
    struct CardHit {
        int kind = 0;
        int index = 0;
        RECT rect{};
    };
    std::vector<CardHit> cards;
    int content_h = 0;
    int view_h = 0;
};
