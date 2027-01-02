#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/caret_blink.h"

// Live system caret blink interval (GetCaretBlinkTime mapped through the
// shared pure fallback). Re-evaluated on focus, timer tick and
// WM_SETTINGCHANGE so Windows blink-speed changes apply without restart.
inline unsigned int system_caret_blink_ms()
{
    return core::caret_blink_interval_ms(static_cast<unsigned int>(GetCaretBlinkTime()));
}

// Blink phase for one focused editable field. The owning window arms it when
// an editable field gains focus / receives input (resetting the phase so the
// caret stays visible while typing), advances it on its timer, and disarms it
// when no field is focused. Only the focused field draws the caret.
struct CaretBlink {
    bool visible = true;
    bool active = false;
    unsigned int interval_ms = core::kDefaultCaretBlinkMs;

    void refresh_interval() { interval_ms = system_caret_blink_ms(); }

    void arm(HWND hwnd, UINT_PTR id)
    {
        refresh_interval();
        visible = true;
        active = true;
        if (hwnd)
            SetTimer(hwnd, id, interval_ms, nullptr);
    }

    void disarm(HWND hwnd, UINT_PTR id)
    {
        if (hwnd && active)
            KillTimer(hwnd, id);
        active = false;
        visible = true;
    }

    // System setting changed: re-read and restart at the new interval.
    void sync_setting(HWND hwnd, UINT_PTR id)
    {
        if (!active)
            return;
        refresh_interval();
        visible = true;
        if (hwnd)
            SetTimer(hwnd, id, interval_ms, nullptr);
    }

    void advance(HWND hwnd, UINT_PTR id)
    {
        refresh_interval();
        visible = !visible;
        if (hwnd)
            SetTimer(hwnd, id, interval_ms, nullptr);
    }
};
