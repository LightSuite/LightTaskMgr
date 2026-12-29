#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Cleaner page state (owned by the Cleaner page agent; additive only).
struct CleanerViewState {
    bool action_busy = false;
    // Geometry captured by paint for hit-testing (device px).
    RECT btn_open{};
    RECT btn_boost{};
    RECT btn_analyze{};
    RECT btn_show{};
};
