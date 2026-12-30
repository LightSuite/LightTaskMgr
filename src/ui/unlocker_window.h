#pragma once

#include <functional>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/file_lock.h"
#include "../platform/file_lock.h"
#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

// Compact App-surface Unlocker window: lists processes locking one file/folder,
// can end processes / close handles, and applies an object action (Delete to
// Recycle Bin, Rename, Move) through IFileOperation. Layout + paint + hit-test
// are windowless so the render/flow harness draws the real UI with fake state.

inline constexpr int kUnlockerWidthLogical = 760;
inline constexpr int kUnlockerHeightLogical = 460;
inline constexpr int kUnlockerMinWidthLogical = 700;
inline constexpr int kUnlockerMinHeightLogical = 360;

enum class UnlockerAction { None = 0, Delete = 1, Rename = 2, Move = 3 };

enum UnlockerHit {
    UHit_None = 0,
    UHit_Dropdown = 1,
    UHit_EndProcess = 2,
    UHit_Unlock = 3,
    UHit_UnlockAll = 4,
    UHit_Apply = 5,
    UHit_Track = 6,
    UHit_RowBase = 100,
};

struct UnlockerLayout {
    int width = 0;
    int height = 0;
    int dpi = 96;
    int row_h = 0;
    int header_h = 0;
    RECT title{};
    RECT subtitle{};
    RECT status{};
    RECT card{};
    RECT header_row{};
    RECT list_area{};
    RECT track{};
    RECT col_rects[5]{}; // Process, Locked path, PID, Handle, Process path
    RECT footer{};
    RECT dropdown{};
    RECT btn_end{};
    RECT btn_unlock{};
    RECT btn_unlock_all{};
    RECT btn_apply{};
};

UnlockerLayout unlocker_layout(int dpi, int width, int height);
// Returns UHit_* or UHit_RowBase + row index (needs the current scroll offset
// and row count to resolve row hits).
int unlocker_hit(const UnlockerLayout& layout, POINT pt, int scroll = 0, int row_count = 0);

std::wstring unlocker_action_label(UnlockerAction action);
std::wstring unlocker_apply_label(UnlockerAction action);

using UnlockerProtectedFn = bool (*)(uint32_t pid, const std::wstring& name);

struct UnlockerViewState {
    std::wstring path;                  // single path (or first path for multipath display)
    std::vector<std::wstring> paths;    // all target paths (size > 1 = multi-selection)
    std::wstring status;
    std::wstring error;
    std::vector<core::FileLockEntry> entries;
    int selected = -1;
    int scroll = 0;
    int content_h = 0;
    int visible_h = 0;
    bool busy = false;   // background scan running
    bool locked = false; // object action in progress
    bool truncated = false;
    bool needs_admin_hint = false;
    UnlockerAction action = UnlockerAction::None;
    bool can_end = false;
    bool can_unlock = false;
    bool can_unlock_all = false;
    bool can_apply = false;
    bool can_dropdown = true;
};

// Recomputes can_end / can_unlock / can_unlock_all / can_apply / can_dropdown.
// `is_protected` defaults to the platform protected-process guard; the harness
// passes its fake guard when needed.
void unlocker_compute_flags(UnlockerViewState& st, UnlockerProtectedFn is_protected = nullptr);
const core::FileLockEntry* unlocker_selected_entry(const UnlockerViewState& st);

void unlocker_paint(Canvas& c, const Theme& theme, const UiFonts& fonts, HICON icon, int dpi,
                    const UnlockerViewState& state, const UnlockerLayout& layout, int hover_hit,
                    int selected_row);

// Windowless-drivable controller used by the real window and the harness flow.
struct UnlockerSession {
    UnlockerViewState view;
    bool done = false;
    std::wstring action_arg; // "", "delete", "kill" (standalone auto behavior)
    bool auto_pending = false;
    int row_h = 0;
    int visible_h = 0;

    std::function<void()> on_changed;
    std::function<void()> on_done;
    std::function<void()> on_rescan;
    std::function<void(uint32_t pid, const std::wstring& path)> on_open_in_taskmgr;

    void notify_changed();
    void recompute();
    void sync_metrics(int row_h_px, int visible_h_px);
    void clamp_scroll();
    int max_scroll() const;

    void reset_for_scan(const std::wstring& raw_path, bool preserve_error = false);
    void reset_for_scan_paths(const std::vector<std::wstring>& raw_paths, bool preserve_error = false);
    void apply_scan(const FileLockScanResult& result, bool preserve_error = false);
    void apply_scan_data(bool ok, bool cancelled, const std::wstring& error,
                         const std::wstring& display_path, const std::vector<core::FileLockEntry>& entries,
                         bool truncated, bool needs_admin_hint, bool preserve_error = false);
    void apply_scan_results(const std::vector<FileLockScanResult>& results, bool preserve_error = false);

    void select_row(int row, bool ensure_visible = true);
    void move_selection(int delta);
    void set_action(UnlockerAction action);
    void set_scroll(int value);
    void scroll_by_pixels(int delta_px);

    const core::FileLockEntry* selected_entry() const;
    bool unlock_selected(HWND owner, const Theme& theme, int dpi);
    bool unlock_all(HWND owner, const Theme& theme, int dpi);
    bool end_selected(HWND owner, const Theme& theme, int dpi);
    int end_all_locking(HWND owner, const Theme& theme, int dpi);
    bool apply_action(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi);
    void run_auto_after_scan(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi);
};

// Real visible Unlocker window (native caption, WS_OVERLAPPEDWINDOW, local
// message loop). `owner` may be null for standalone CLI launches. The render
// harness compiles a no-op stub so no window is ever created there.
int show_unlocker_window(HINSTANCE instance, HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                         HICON icon, const std::vector<std::wstring>& paths, const std::wstring& action_arg,
                         std::function<void(uint32_t pid, const std::wstring& path)> open_in_taskmgr);

// Standalone `--unlocker` entry: loads theme/fonts/icon, runs the window
// blocking, and returns 0/1.
int unlocker_run_standalone(HINSTANCE instance, const std::vector<std::wstring>& paths,
                            const std::wstring& action_arg);
