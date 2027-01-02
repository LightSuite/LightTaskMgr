#include "main_window.h"

#include <memory>

#include <algorithm>
#include <cwchar>
#include <malloc.h>
#include <thread>

#include <objbase.h>
#include <windowsx.h>

#include "../app_version.h"
#include "../core/file_lock.h"
#include "../core/memory_trim.h"
#include "../core/ui_scale.h"
#include "../platform/lightlink.h"
#include "../platform/process_actions.h"
#include "../platform/shell_actions.h"
#include "../platform/storage.h"
#include "../platform/shell_settings.h"
#include "../platform/shortcuts.h"
#include "../platform/taskmgr_replace.h"
#include "../platform/task_scheduler.h"
#include "../platform/util.h"
#include "app_icon.h"
#include "quick_panel.h"
#include "themed_menu.h"
#include "unlocker_window.h"

namespace {

const int kNavCount = MainWindow::PageCount;
const wchar_t* kNavLabels[] = { L"Processes", L"Performance", L"App history", L"Startup apps",
                                L"Users", L"Details", L"Services", L"Cleaner", L"Settings",
                                L"Rules", L"Locked files" };
const wchar_t* kNavGlyphs[] = { L"\uE8FD", L"\uE9D9", L"\uE81C", L"\uE7E8",
                                L"\uE77B", L"\uE71D", L"\uE90F", L"\uE74D", L"\uE713",
                                L"\uE8A5", L"\uE72E" };
const wchar_t* kPageTitles[] = { L"Processes", L"Performance", L"App history", L"Startup apps",
                                 L"Users", L"Details", L"Services", L"Cleaner", L"Settings",
                                 L"Rules", L"Locked files" };
const wchar_t* kPageSubtitles[] = {
    L"Running apps, background processes and Windows processes",
    L"CPU, memory, disk, network and GPU over the last 60 seconds",
    L"Usage recorded by LightTaskMgr while it runs (not Windows SRUM data)",
    L"Programs that start with Windows \u00B7 startup impact is not measured",
    L"Signed-in sessions and their resource usage",
    L"All processes with PID, status, user, priority and path",
    L"Windows services managed through the Service Control Manager",
    L"LightCleaner integration for cleanup, boost and analysis",
    L"Appearance, refresh, tray and safety options",
    L"Persistent per-app rules and watchdogs (never terminate processes)",
    L"Find which processes are using a file or folder"
};

// Sidebar display order (page enum values stay stable for persisted nav_page).
const int kNavOrder[] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 8 };

int nav_display_pos(int page)
{
    for (int pos = 0; pos < kNavCount; ++pos) {
        if (kNavOrder[pos] == page)
            return pos;
    }
    return 0;
}

uint32_t foreground_pid_now()
{
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg)
        GetWindowThreadProcessId(fg, &pid);
    return static_cast<uint32_t>(pid);
}

constexpr int kSidebarWidth = 204;
constexpr int kNavTop = 84;
constexpr int kNavPitch = 40;
constexpr int kNavHeight = 36;

uint64_t now_unix_ms_epoch()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    const unsigned long long epoch = 116444736000000000ULL;
    if (uli.QuadPart < epoch)
        return 0;
    return static_cast<uint64_t>((uli.QuadPart - epoch) / 10000ULL);
}

std::wstring priority_label(uint32_t cls)
{
    switch (cls) {
    case 0x00000040: return L"Normal";
    case 0x00004000: return L"Below normal";
    case 0x00000080: return L"High";
    case 0x00000020: return L"Above normal";
    case 0x00000020 | 0x00000040: return L"Above normal";
    case 0x00000020 | 0x00004000: return L"Below normal";
    default: return L"priority " + std::to_wstring(cls);
    }
}

std::wstring sanitize_file_token(const std::wstring& text)
{
    std::wstring out;
    for (wchar_t ch : text) {
        bool ok = (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
                  (ch >= L'0' && ch <= L'9') || ch == L'-' || ch == L'_';
        out.push_back(ok ? ch : L'_');
    }
    if (out.empty())
        out = L"process";
    return out;
}

} // namespace

const wchar_t* MainWindow::class_name()
{
    return ltm_runtime_window_class(L"LightTaskMgr.MainWindow");
}

std::wstring MainWindow::window_title()
{
    return ltm_app_title(ltm_dev_mode());
}

RECT MainWindow::nav_item_rect(int index) const
{
    const int pos = nav_display_pos(index);
    return RECT{ s(12), s(kNavTop) + pos * s(kNavPitch), s(kSidebarWidth) - s(12),
                 s(kNavTop) + pos * s(kNavPitch) + s(kNavHeight) };
}

RECT MainWindow::nav_pill_rect(int index) const
{
    const RECT r = nav_item_rect(index);
    const int h = s(kNavPillH);
    const int top = r.top + ((r.bottom - r.top) - h) / 2;
    return RECT{ r.left, top, r.left + s(kNavPillW), top + h };
}

bool MainWindow::page_uses_search(int page) const
{
    return page == PageProcesses || page == PageDetails || page == PageServices || page == PageStartup;
}

bool MainWindow::cleaner_pill_busy() const
{
    return boost_pending_ || (cleaner_.installed && cleaner_.link_fresh && cleaner_.busy);
}

std::wstring MainWindow::cleaner_pill_state() const
{
    if (!cleaner_.installed)
        return L"Not installed";
    if (boost_pending_)
        return L"Boosting\u2026";
    if (cleaner_.link_fresh && cleaner_.busy)
        return !cleaner_.status_text.empty() ? cleaner_.status_text : std::wstring(L"Working\u2026");
    if (!cleaner_.status_text.empty())
        return cleaner_.status_text;
    return cleaner_.link_fresh ? L"Boost" : L"Open";
}

std::wstring MainWindow::cleaner_pill_label() const
{
    if (!cleaner_known_)
        return L"LightCleaner";
    return L"LightCleaner \u00B7 " + cleaner_pill_state();
}

CleanerPillAction MainWindow::cleaner_pill_action() const
{
    if (!cleaner_.installed || cleaner_pill_busy())
        return CleanerPillAction::None;
    return cleaner_pill_state() == L"Boost" ? CleanerPillAction::Boost : CleanerPillAction::Open;
}

bool MainWindow::create(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error)
{
    instance_ = instance;
    start_minimized_ = start_minimized;
    silent_ = start_silent;
    cleaner_known_ = false; // header pill appears once deferred init reads LightCleaner state

    load_settings();
    theme_ = load_theme(settings_.theme_mode);

    HDC screen = GetDC(nullptr);
    monitor_dpi_ = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (monitor_dpi_ < 96)
        monitor_dpi_ = 96;

    // Restore the persisted normal placement, validated against the work area
    // of the monitor it belongs to (or the primary monitor when centered).
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (settings_.window_position_set) {
        RECT saved{ MulDiv(settings_.window_x, monitor_dpi_, 96),
                    MulDiv(settings_.window_y, monitor_dpi_, 96),
                    MulDiv(settings_.window_x, monitor_dpi_, 96) + MulDiv(settings_.window_w, monitor_dpi_, 96),
                    MulDiv(settings_.window_y, monitor_dpi_, 96) + MulDiv(settings_.window_h, monitor_dpi_, 96) };
        HMONITOR mon = MonitorFromRect(&saved, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi))
            work = mi.rcWork;
    }
    // Effective UI DPI adapts to monitor work area/resolution; monitor_dpi_
    // stays the real DPI for native frame metrics.
    dpi_ = resolve_ui_dpi(monitor_dpi_, work.right - work.left, work.bottom - work.top,
                          core::kDefaultWindowW, core::kDefaultWindowH);
    rebuild_fonts();
    icon_small_ = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXSMICON));
    icon_big_ = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXICON));
    icon_sidebar_ = create_themed_app_icon(theme_, s(24));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.hIcon = icon_big_;
    wc.hIconSm = icon_small_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = class_name();
    RegisterClassExW(&wc);

    core::WindowPlacement wp;
    wp.x = settings_.window_x;
    wp.y = settings_.window_y;
    wp.w = settings_.window_w > 0 ? settings_.window_w : core::kDefaultWindowW;
    wp.h = settings_.window_h > 0 ? settings_.window_h : core::kDefaultWindowH;
    wp.position_set = settings_.window_position_set;
    wp.maximized = settings_.window_maximized;
    // Pure clamp works in logical px; convert the monitor work area (physical).
    const int work_l = MulDiv(work.left, 96, dpi_);
    const int work_t = MulDiv(work.top, 96, dpi_);
    const int work_r = MulDiv(work.right, 96, dpi_);
    const int work_b = MulDiv(work.bottom, 96, dpi_);
    wp = core::clamp_window_placement(wp, work_l, work_t, work_r, work_b);
    int w = s(wp.w), h = s(wp.h);
    if (w > work.right - work.left)
        w = work.right - work.left;
    if (h > work.bottom - work.top)
        h = work.bottom - work.top;
    int x = s(wp.x), y = s(wp.y);
    x = std::max(static_cast<int>(work.left), std::min(x, static_cast<int>(work.right) - w));
    y = std::max(static_cast<int>(work.top), std::min(y, static_cast<int>(work.bottom) - h));

    std::wstring title = window_title();
    hwnd_ = CreateWindowExW(0, class_name(), title.c_str(), WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr,
                            instance, this);
    if (!hwnd_) {
        if (error)
            *error = create_error_.empty() ? L"Could not create the main window." : create_error_;
        return false;
    }
    normal_rect_ = RECT{ x, y, x + w, y + h };
    normal_rect_valid_ = true;
    sync_ui_scale(nullptr, false);
    if (!start_minimized_ && !silent_) {
        ShowWindow(hwnd_, settings_.window_maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
        UpdateWindow(hwnd_);
    }
    apply_always_on_top();
    // Allow an unelevated launcher/second instance to wake or quit this
    // elevated instance (--quit and the single-instance show path).
    ChangeWindowMessageFilterEx(hwnd_, WM_APP_SHOW, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd_, WM_APP_QUIT, MSGFLT_ALLOW, nullptr);
    // Allow medium-IL shell launches to hand off unlocker/locked-file requests.
    ChangeWindowMessageFilterEx(hwnd_, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    return true;
}

void MainWindow::destroy()
{
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void MainWindow::open_show()
{
    if (!hwnd_)
        return;
    if (silent_) {
        silent_ = false;
        sync_tray_visibility();
    }
    if (IsIconic(hwnd_))
        ShowWindow(hwnd_, SW_RESTORE);
    else if (settings_.window_maximized)
        ShowWindow(hwnd_, SW_SHOWMAXIMIZED);
    else
        ShowWindow(hwnd_, SW_SHOW);
    // Bring to front reliably even when another process (taskbar / IFEO launcher) asked us
    // to show: plain SetForegroundWindow is often denied by the foreground lock, leaving a
    // minimized/restored window behind. Attach to the foreground input queue and fall back
    // to the shell switch if needed.
    HWND fg = GetForegroundWindow();
    const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD self_tid = GetCurrentThreadId();
    const bool attached = fg_tid && fg_tid != self_tid &&
                          AttachThreadInput(self_tid, fg_tid, TRUE) != FALSE;
    BringWindowToTop(hwnd_);
    SetForegroundWindow(hwnd_);
    SetActiveWindow(hwnd_);
    if (attached)
        AttachThreadInput(self_tid, fg_tid, FALSE);
    if (GetForegroundWindow() != hwnd_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    if (GetForegroundWindow() != hwnd_)
        SwitchToThisWindow(hwnd_, TRUE);
    // Re-apply after the foreground fallback above (which cycles topmost) and
    // after restore/show so the persisted always-on-top state stays in sync.
    apply_always_on_top();
    sync_presence();
    if (deferred_done_ && hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

#ifdef LIGHTTASKMGR_HARNESS
bool harness_tray_add(HWND owner, HICON icon, const std::wstring& tooltip);
void harness_tray_remove();
#endif

void MainWindow::sync_tray_visibility()
{
    if (!hwnd_ || silent_)
        return;
    if (settings_.show_tray && !tray_added_) {
#ifdef LIGHTTASKMGR_HARNESS
        tray_added_ = harness_tray_add(hwnd_, icon_big_, ltm_tray_tooltip(ltm_dev_mode()));
#else
        tray_added_ = tray_.add(hwnd_, icon_big_, ltm_tray_tooltip(ltm_dev_mode()));
#endif
    } else if (!settings_.show_tray && tray_added_) {
#ifdef LIGHTTASKMGR_HARNESS
        harness_tray_remove();
#else
        tray_.remove();
#endif
        tray_added_ = false;
    }
}

void MainWindow::clear_search_filter()
{
    if (!search_edit_.text.empty()) {
        search_edit_.clear();
        focus_ = FocusNone;
        search_edit_.active = false;
        sync_caret_blink(false);
    }
}

void MainWindow::sync_presence()
{
    const bool vis = interactive_visible();
    if (vis == present_)
        return;
    present_ = vis;
    if (!deferred_done_)
        return;
    if (vis) {
        // Coming back from the tray/minimized state: restore fresh data right
        // away instead of waiting for the next background tick.
        refresh_cleaner();
        sample_now();
        last_refresh_ms_ = GetTickCount64();
        last_cleaner_refresh_ms_ = last_refresh_ms_;
        warm_sample_pending_ = false;
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    } else {
        // Parked in tray or minimized: stop graphs; the throttled idle trim
        // timer compacts the heap/working set after the quiet period.
    }
    update_perf_activity();
}

void MainWindow::note_user_activity()
{
    last_activity_tick_ = GetTickCount64();
}

bool MainWindow::trim_busy() const
{
    if (finder_view_.busy)
        return true; // background file-lock scan
    if (boost_pending_ || shell_toggle_busy_)
        return true; // LightCleaner boost / Explorer integration worker
    if (update_state_ == UpdateUiState::Checking || update_state_ == UpdateUiState::Downloading ||
        update_state_ == UpdateUiState::Installing)
        return true;
    if (quick_panel_open_)
        return true; // tray flyout is visible/interactive
    // Modal dialogs, prompts and menus disable their owner window.
    if (hwnd_ && !IsWindowEnabled(hwnd_))
        return true;
    return false;
}

void MainWindow::compact_idle_buffers()
{
    // Release capacity slack only when a container is far larger than its
    // live elements, so steady-state sampling never reallocates.
    auto shrink = [](auto& v) {
        if (v.capacity() > 256 && v.capacity() > v.size() * 2 + 64)
            v.shrink_to_fit();
    };
    shrink(snapshot_.processes);
    shrink(snapshot_.groups);
    shrink(snapshot_.windows);
    shrink(processes_view_.rows);
    shrink(processes_view_.display_groups);
    shrink(processes_view_.tree.nodes);
    shrink(processes_view_.tree.rows);
    shrink(history_);
    shrink(services_);
    shrink(startup_);
    shrink(user_sessions_);
    shrink(finder_view_.entries);
    shrink(rules_view_.rows);
}

void MainWindow::trim_working_set()
{
    // Idle footprint: compact the heap and release touched pages; Windows
    // pages the UI/data back in on demand without changing behavior.
    compact_idle_buffers();
    _heapmin();
    HeapCompact(GetProcessHeap(), 0);
    HANDLE proc = GetCurrentProcess();
    SetProcessWorkingSetSize(proc, static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    last_trim_tick_ = GetTickCount64();
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if (!self)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    return self->handle_message(msg, wparam, lparam);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MOUSEWHEEL:
    case WM_KEYDOWN:
    case WM_CHAR:
    case WM_TRAYICON:
    case WM_APP_SHOW:
    case WM_APP_SHELL_REQUEST:
    case WM_APP_DIRECT_ACTION:
    case WM_DROPFILES:
        note_user_activity();
        break;
    default:
        break;
    }
    switch (msg) {
    case WM_CREATE:
        return on_create(reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd_, GWLP_HINSTANCE))) ? 0 : -1;
    case WM_DESTROY:
        on_destroy();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd_, &ps);
        on_paint(dc, &ps.rcPaint);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SIZE: {
        client_w_ = LOWORD(lparam);
        client_h_ = HIWORD(lparam);
        on_size();
        const UINT sz = static_cast<UINT>(wparam);
        if (created_ && normal_rect_valid_ && hwnd_ && !adjusting_window_) {
            if (sz == SIZE_RESTORED) {
                update_normal_rect();
                const bool max_now = IsZoomed(hwnd_) != FALSE;
                if (!in_size_move_ && max_now != settings_.window_maximized) {
                    settings_.window_maximized = max_now;
                    save_window_placement(true);
                }
            } else if (sz == SIZE_MAXIMIZED) {
                if (!in_size_move_ && !settings_.window_maximized) {
                    settings_.window_maximized = true;
                    save_window_placement(true);
                }
            }
        }
        if (created_)
            sync_presence();
        return 0;
    }
    case WM_MOVE:
        if (created_ && normal_rect_valid_ && hwnd_ && !IsZoomed(hwnd_) && !IsIconic(hwnd_))
            update_normal_rect();
        if (!adjusting_window_ && !in_size_move_ && last_monitor_ && hwnd_) {
            const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            if (monitor && monitor != last_monitor_)
                sync_ui_scale(nullptr, false);
        }
        return 0;
    case WM_ENTERSIZEMOVE:
        in_size_move_ = true;
        return 0;
    case WM_EXITSIZEMOVE:
        in_size_move_ = false;
        if (created_ && normal_rect_valid_ && hwnd_) {
            if (!IsIconic(hwnd_) && !IsZoomed(hwnd_))
                update_normal_rect();
            if (!IsIconic(hwnd_))
                settings_.window_maximized = IsZoomed(hwnd_) != FALSE;
            if (last_monitor_ && !IsIconic(hwnd_)) {
                const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
                if (monitor && monitor != last_monitor_)
                    sync_ui_scale(nullptr, false);
            }
            save_window_placement(true);
            apply_always_on_top();
        }
        return 0;
    case WM_DPICHANGED: {
        int nd = HIWORD(wparam);
        const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
        on_dpi_changed(nd, suggested);
        return 0;
    }
    case WM_DISPLAYCHANGE:
        sync_ui_scale(nullptr, true);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
        mmi->ptMinTrackSize.x = s(980);
        mmi->ptMinTrackSize.y = s(620);
        return 0;
    }
    case WM_SETTINGCHANGE:
        caret_blink_.sync_setting(hwnd_, TimerCaret);
        if (lparam && wcscmp(reinterpret_cast<const wchar_t*>(lparam), L"WorkArea") == 0) {
            sync_ui_scale(nullptr, false);
            return 0;
        }
        if (lparam && wcscmp(reinterpret_cast<const wchar_t*>(lparam), L"ImmersiveColorSet") == 0) {
            if (settings_.theme_mode == 0)
                on_theme_changed();
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT && on_setcursor())
            return TRUE;
        break;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        if (!mouse_tracking_) {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd_, 0 };
            TrackMouseEvent(&tme);
            mouse_tracking_ = true;
        }
        on_mouse_move(pt);
        return 0;
    }
    case WM_MOUSELEAVE:
        mouse_tracking_ = false;
        on_mouse_leave();
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        SetCapture(hwnd_);
        on_lbutton_down(pt);
        sync_caret_blink(true);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        SetCapture(hwnd_);
        if (on_lbutton_dblclk(pt))
            sync_caret_blink(true);
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        on_lbutton_up(pt);
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        on_rbutton_up(pt);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        ScreenToClient(hwnd_, &pt);
        on_mouse_wheel(GET_WHEEL_DELTA_WPARAM(wparam), pt);
        return 0;
    }
    case WM_KEYDOWN:
        on_key_down(static_cast<UINT>(wparam));
        sync_caret_blink(true);
        return 0;
    case WM_CHAR:
        on_char(static_cast<wchar_t>(wparam));
        sync_caret_blink(true);
        return 0;
    case WM_TIMER:
        on_timer(static_cast<UINT_PTR>(wparam));
        return 0;
    case WM_TRAYICON: {
        const UINT ev = LOWORD(lparam);
        if (ev == WM_LBUTTONUP) {
            if (GetTickCount() - last_tray_dblclick_tick_ > static_cast<DWORD>(GetDoubleClickTime())) {
                GetCursorPos(&tray_click_pt_);
                SetTimer(hwnd_, TimerTrayClick, static_cast<UINT>(GetDoubleClickTime()), nullptr);
            }
        } else if (ev == WM_LBUTTONDBLCLK) {
            KillTimer(hwnd_, TimerTrayClick);
            last_tray_dblclick_tick_ = GetTickCount();
            open_show();
        } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
            KillTimer(hwnd_, TimerTrayClick);
            POINT pt{};
            GetCursorPos(&pt);
            show_tray_menu(pt);
        }
        return 0;
    }
    case WM_APP_SHOW:
        // Taskbar / Ctrl+Alt+Del (IFEO) activation always lands on Processes;
        // shell Locked-files/Unlocker requests use WM_COPYDATA instead.
        if (page_ != PageProcesses && page_ >= 0 && page_ < PageCount)
            switch_page(PageProcesses);
        open_show();
        return 0;
    case WM_APP_QUIT:
        closing_ = true;
        DestroyWindow(hwnd_);
        return 0;
    case WM_APP_UPDATE: {
        std::unique_ptr<UpdateMessage> msg(reinterpret_cast<UpdateMessage*>(lparam));
        settings_on_update_message(std::move(msg));
        return 0;
    }
    case WM_APP_FINDER: {
        std::unique_ptr<FinderMessage> msg(reinterpret_cast<FinderMessage*>(lparam));
        finder_on_message(std::move(msg));
        return 0;
    }
    case WM_APP_ICONS: {
        // Worker extracted new process icons: repaint Processes/Details (and
        // the quick panel re-reads them when next opened).
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_APP_DEFERRED_INIT:
        if (!deferred_done_)
            run_deferred_init();
        return 0;
    case WM_APP_PERF:
        apply_perf_result();
        return 0;
    case WM_APP_SYSINFO: {
        std::unique_ptr<SysInfoMessage> msg(reinterpret_cast<SysInfoMessage*>(lparam));
        apply_sysinfo_message(std::move(msg));
        return 0;
    }
    case WM_COPYDATA: {
        const COPYDATASTRUCT* cds = reinterpret_cast<const COPYDATASTRUCT*>(lparam);
        if (cds && cds->lpData && cds->cbData >= sizeof(shell_request::Payload)) {
            const auto* p = static_cast<const shell_request::Payload*>(cds->lpData);
            if (wcsncmp(p->id, shell_request::kCopyDataId, 48) == 0) {
                const std::wstring kind = shell_request::field_string(p->kind, 16);
                const std::wstring action = shell_request::field_string(p->action, 16);
                const std::wstring path = shell_request::field_string(p->path, 16384);
                if (!path.empty()) {
                    queue_shell_request(kind, action, path);
                    PostMessageW(hwnd_, WM_APP_SHELL_REQUEST, 0, 0);
                    return TRUE;
                }
            }
        }
        return FALSE;
    }
    case WM_APP_SHELL_REQUEST:
        apply_pending_shell_request();
        return 0;
    case WM_APP_DIRECT_ACTION: {
        std::unique_ptr<DirectActionMessage> msg(reinterpret_cast<DirectActionMessage*>(lparam));
        if (msg && !msg->ok) {
            const std::wstring title = msg->title.empty() ? std::wstring(L"LightTaskMgr") : msg->title;
            const std::wstring message = msg->message.empty() ? std::wstring(L"The action could not be completed.") : msg->message;
            dialog_message(hwnd_, theme_, dpi_, title, message, { L"OK" }, -1, 0);
        }
        return 0;
    }
    case WM_APP_SHELL_TOGGLE: {
        std::unique_ptr<ShellToggleMessage> msg(reinterpret_cast<ShellToggleMessage*>(lparam));
        shell_toggle_busy_ = false;
        if (msg) {
            if (msg->ok)
                set_status(msg->target
                               ? L"Explorer integration enabled. Restart Explorer to refresh the menu."
                               : L"Explorer integration disabled.");
            else
                set_status(msg->error.empty() ? L"Could not change Explorer integration." : msg->error);
            refresh_shell_integration();
            if (hwnd_)
                InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(wparam);
        wchar_t buf[1024] = {};
        if (DragQueryFileW(drop, 0, buf, 1024) > 0) {
            finder_set_path(buf);
            switch_page(PageFinder);
            finder_start_scan();
        }
        DragFinish(drop);
        return 0;
    }
    case WM_CLOSE:
        save_window_placement(true);
        if (settings_.minimize_to_tray && tray_added_ && !closing_) {
            ShowWindow(hwnd_, SW_HIDE);
            sync_presence();
            return 0;
        }
        DestroyWindow(hwnd_);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

bool MainWindow::on_create(HINSTANCE instance)
{
    instance_ = instance;
    // Normal launches (taskbar, desktop, Ctrl+Alt+Del IFEO) always open on
    // Processes. Only an explicit shell/CLI request (--locked / --unlocker)
    // may land elsewhere; those apply after create via pending_shell_*.
    page_ = PageProcesses;

    // Only what the first frame needs runs before ShowWindow: window chrome
    // and layout (the shell/header/sidebar paint immediately). Tray icon,
    // LightCleaner pill state, history, first process sample, LightLink and
    // worker startup run from WM_APP_DEFERRED_INIT right after first paint.
    DragAcceptFiles(hwnd_, TRUE);
    apply_window_theme(hwnd_, theme_);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    client_w_ = rc.right - rc.left;
    client_h_ = rc.bottom - rc.top;
    relayout();

    const ULONGLONG now = GetTickCount64();
    last_tick_ms_ = now;
    last_refresh_ms_ = now;
    last_history_flush_ms_ = now;
    last_link_publish_ms_ = now;
    last_cleaner_refresh_ms_ = now;
    SetTimer(hwnd_, TimerTick, kTickMs, nullptr);
    created_ = true;
    PostMessageW(hwnd_, WM_APP_DEFERRED_INIT, 0, 0);
    return true;
}

bool MainWindow::interactive_visible() const
{
    return hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
}

void MainWindow::run_deferred_init()
{
    if (deferred_done_)
        return;
    deferred_done_ = true;
    if (!hwnd_)
        return;
    platform::icon_store_start(hwnd_);
    sync_tray_visibility();
    refresh_cleaner(); // header pill state (pill drawn once known)
    // Only load what the initial page displays; other pages refresh on enter.
    if (page_ == PageSettings) {
        refresh_taskmgr_replace();
        refresh_autostart();
        refresh_shortcuts();
        refresh_shell_integration();
    }
    if (page_ == PageUsers)
        refresh_users();
    if (page_ == PageServices)
        refresh_services();
    if (page_ == PageStartup)
        refresh_startup();
    {
        std::wstring text;
        if (read_text_file(history_path(), text))
            history_ = core::history_parse(text);
    }
    if (perf_data_.mem_total == 0)
        perf_data_.mem_total = platform::physical_memory_total_bytes();
    sample_now(); // first process snapshot (no PDH/GPU wait), shows the list now
    const bool vis = interactive_visible();
    warm_sample_pending_ = vis; // follow up in ~250 ms for real CPU deltas

    link_ready_ = false;
    if (!ltm_dev_mode()) {
        link_ready_ = lightlink_init(kLinkKeyTaskMgr) != 0;
        if (link_ready_)
            publish_link_state();
    }
    const ULONGLONG now = GetTickCount64();
    last_refresh_ms_ = now;
    last_history_flush_ms_ = now;
    last_link_publish_ms_ = now;
    last_cleaner_refresh_ms_ = now;
    last_activity_tick_ = now;
    last_trim_tick_ = 0;
    SetTimer(hwnd_, TimerTrim, 5000, nullptr);
    present_ = vis;
    if (vis)
        update_perf_activity();
    InvalidateRect(hwnd_, nullptr, FALSE);
    apply_pending_shell_request();
}

void MainWindow::start_perf_worker()
{
    if (perf_thread_.joinable())
        return;
    perf_stop_.store(false);
    perf_wake_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!perf_wake_event_)
        return;
    perf_active_.store(false);
    perf_force_.store(false);
    perf_interval_ms_.store(std::max(250, settings_.refresh_ms));
    perf_thread_ = std::thread(&MainWindow::perf_worker_main, this);
}

void MainWindow::stop_perf_worker()
{
    if (perf_thread_.joinable()) {
        perf_stop_.store(true);
        if (perf_wake_event_)
            SetEvent(perf_wake_event_);
        perf_thread_.join();
    }
    if (perf_wake_event_) {
        CloseHandle(perf_wake_event_);
        perf_wake_event_ = nullptr;
    }
}

void MainWindow::request_perf_refresh()
{
    if (!perf_thread_.joinable())
        start_perf_worker();
    if (!perf_thread_.joinable())
        return;
    perf_active_.store(true);
    perf_force_.store(true);
    if (perf_wake_event_)
        SetEvent(perf_wake_event_);
}

void MainWindow::park_perf()
{
    perf_active_.store(false);
    if (perf_wake_event_)
        SetEvent(perf_wake_event_);
}

void MainWindow::update_perf_activity()
{
    if (!deferred_done_)
        return;
    // Perf/GPU counters run only while something visible consumes them:
    // Performance graphs, the GPU column on process/detail/user lists, or the
    // tray quick panel. Hidden/minimized windows and passive pages park the
    // worker so it costs no CPU or PDH polling.
    const bool want = quick_panel_open_ ||
                      (interactive_visible() &&
                       (page_ == PagePerformance || page_ == PageProcesses ||
                        page_ == PageDetails || page_ == PageUsers));
    if (want)
        request_perf_refresh();
    else
        park_perf();
}

void MainWindow::perf_worker_main()
{
    // Worker-owned PerformanceSampler: the first PDH call initializes the
    // performance counter subsystem (~300 ms one-time) off the UI thread.
    platform::PerformanceSampler sampler;
    bool need_prime = true;
    while (!perf_stop_.load()) {
        if (!perf_active_.load()) {
            need_prime = true;
            WaitForSingleObject(perf_wake_event_, INFINITE);
            continue;
        }
        perf_force_.store(false);
        if (need_prime) {
            // Prime rate baselines and discard so the first delivered sample
            // carries real CPU/GPU/disk/network deltas (never placeholder 0s).
            sampler.sample();
            need_prime = false;
            const ULONGLONG prime_start = GetTickCount64();
            while (!perf_stop_.load() && perf_active_.load()) {
                const ULONGLONG elapsed = GetTickCount64() - prime_start;
                if (elapsed >= 250)
                    break;
                WaitForSingleObject(perf_wake_event_, static_cast<DWORD>(250 - elapsed));
            }
            perf_force_.store(false);
            continue;
        }
        const int interval = std::max(250, perf_interval_ms_.load());
        const platform::PerformanceData& data = sampler.sample();
        {
            std::lock_guard<std::mutex> lk(perf_mutex_);
            if (!perf_pending_)
                perf_pending_ = std::make_unique<platform::PerformanceData>();
            *perf_pending_ = data;
            perf_pending_dirty_ = true;
        }
        if (perf_stop_.load())
            break;
        if (hwnd_)
            PostMessageW(hwnd_, WM_APP_PERF, 0, 0);
        const ULONGLONG start = GetTickCount64();
        for (;;) {
            if (perf_stop_.load() || !perf_active_.load() || perf_force_.load())
                break;
            if (std::max(250, perf_interval_ms_.load()) != interval)
                break;
            const ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= static_cast<ULONGLONG>(interval))
                break;
            WaitForSingleObject(perf_wake_event_,
                                static_cast<DWORD>(static_cast<ULONGLONG>(interval) - elapsed));
        }
    }
}

void MainWindow::apply_perf_result()
{
    bool first = false;
    bool got_gpu = false;
    {
        std::lock_guard<std::mutex> lk(perf_mutex_);
        if (!perf_pending_ || !perf_pending_dirty_)
            return;
        perf_pending_dirty_ = false;
        perf_data_ = *perf_pending_;
        first = !perf_ready_;
        perf_ready_ = true;
        last_perf_apply_ms_ = GetTickCount64();
        processes_.set_gpu_percent(perf_data_.gpu_by_pid);
        if (!gpu_map_applied_ && !perf_data_.gpu_by_pid.empty()) {
            gpu_map_applied_ = true;
            got_gpu = true;
        }
    }
    const bool shown = interactive_visible();
    if (shown && got_gpu) {
        // Per-process GPU% just became available: refresh the list right away.
        sample_now();
        last_refresh_ms_ = GetTickCount64();
        warm_sample_pending_ = false;
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (hwnd_ && shown && (first || page_ == PagePerformance))
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::start_sysinfo_worker()
{
    if (sysinfo_thread_.joinable())
        return;
    sysinfo_stop_.store(false);
    sysinfo_wake_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!sysinfo_wake_event_)
        return;
    sysinfo_thread_ = std::thread(&MainWindow::sysinfo_worker_main, this);
}

void MainWindow::stop_sysinfo_worker()
{
    if (sysinfo_thread_.joinable()) {
        sysinfo_stop_.store(true);
        if (sysinfo_wake_event_)
            SetEvent(sysinfo_wake_event_);
        sysinfo_thread_.join();
    }
    if (sysinfo_wake_event_) {
        CloseHandle(sysinfo_wake_event_);
        sysinfo_wake_event_ = nullptr;
    }
}

void MainWindow::sysinfo_worker_main()
{
    for (;;) {
        if (sysinfo_stop_.load())
            break;
        WaitForSingleObject(sysinfo_wake_event_, INFINITE);
        if (sysinfo_stop_.load())
            break;
        bool want_services = false, want_startup = false;
        uint64_t services_seq = 0, startup_seq = 0;
        {
            std::lock_guard<std::mutex> lk(sysinfo_mutex_);
            want_services = sysinfo_req_services_;
            want_startup = sysinfo_req_startup_;
            services_seq = sysinfo_req_services_seq_;
            startup_seq = sysinfo_req_startup_seq_;
            sysinfo_req_services_ = false;
            sysinfo_req_startup_ = false;
        }
        if (!want_services && !want_startup)
            continue;
        auto msg = std::make_unique<SysInfoMessage>();
        msg->services_seq = services_seq;
        msg->startup_seq = startup_seq;
        if (want_services) {
            msg->services = platform::enumerate_services();
            msg->has_services = true;
        }
        if (sysinfo_stop_.load())
            break;
        if (want_startup) {
            msg->startup = enumerate_startup_entries();
            msg->has_startup = true;
        }
        if (sysinfo_stop_.load())
            break;
        if (hwnd_) {
            if (!PostMessageW(hwnd_, WM_APP_SYSINFO, 0, reinterpret_cast<LPARAM>(msg.get())))
                continue;
            msg.release();
        }
    }
}

void MainWindow::request_services_refresh()
{
    // Harness/windowless or no window: enumerate synchronously.
    if (!hwnd_) {
        services_ = platform::enumerate_services();
        services_loaded_ = true;
        return;
    }
    if (!sysinfo_thread_.joinable())
        start_sysinfo_worker();
    if (!sysinfo_thread_.joinable()) {
        services_ = platform::enumerate_services();
        services_loaded_ = true;
        return;
    }
    {
        std::lock_guard<std::mutex> lk(sysinfo_mutex_);
        sysinfo_req_services_ = true;
        sysinfo_req_services_seq_ = ++services_seq_;
    }
    if (sysinfo_wake_event_)
        SetEvent(sysinfo_wake_event_);
}

void MainWindow::request_startup_refresh()
{
    if (!hwnd_) {
        startup_ = enumerate_startup_entries();
        startup_loaded_ = true;
        return;
    }
    if (!sysinfo_thread_.joinable())
        start_sysinfo_worker();
    if (!sysinfo_thread_.joinable()) {
        startup_ = enumerate_startup_entries();
        startup_loaded_ = true;
        return;
    }
    {
        std::lock_guard<std::mutex> lk(sysinfo_mutex_);
        sysinfo_req_startup_ = true;
        sysinfo_req_startup_seq_ = ++startup_seq_;
    }
    if (sysinfo_wake_event_)
        SetEvent(sysinfo_wake_event_);
}

void MainWindow::apply_sysinfo_message(std::unique_ptr<SysInfoMessage> msg)
{
    if (!msg)
        return;
    bool services_applied = false, startup_applied = false;
    if (msg->has_services && msg->services_seq == services_seq_) {
        services_ = std::move(msg->services);
        services_loaded_ = true;
        services_applied = true;
    }
    if (msg->has_startup && msg->startup_seq == startup_seq_) {
        startup_ = std::move(msg->startup);
        startup_loaded_ = true;
        startup_applied = true;
    }
    if (hwnd_ && interactive_visible()) {
        if ((services_applied && page_ == PageServices) || (startup_applied && page_ == PageStartup))
            InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::update_normal_rect()
{
    if (!hwnd_ || !normal_rect_valid_)
        return;
    if (IsIconic(hwnd_) || IsZoomed(hwnd_))
        return;
    RECT r{};
    if (GetWindowRect(hwnd_, &r) && r.right > r.left && r.bottom > r.top)
        normal_rect_ = r;
}

void MainWindow::save_window_placement(bool persist)
{
    if (!normal_rect_valid_)
        return;
    if (hwnd_ && created_) {
        if (!IsIconic(hwnd_) && !IsZoomed(hwnd_))
            update_normal_rect();
        if (!IsIconic(hwnd_))
            settings_.window_maximized = IsZoomed(hwnd_) != FALSE;
    }
    const int logical_w = MulDiv(normal_rect_.right - normal_rect_.left, 96, dpi_);
    const int logical_h = MulDiv(normal_rect_.bottom - normal_rect_.top, 96, dpi_);
    const int logical_x = MulDiv(normal_rect_.left, 96, dpi_);
    const int logical_y = MulDiv(normal_rect_.top, 96, dpi_);
    if (logical_w >= 900 && logical_w <= 6000)
        settings_.window_w = logical_w;
    if (logical_h >= 600 && logical_h <= 4000)
        settings_.window_h = logical_h;
    if (logical_x >= -100000 && logical_x <= 100000)
        settings_.window_x = logical_x;
    if (logical_y >= -100000 && logical_y <= 100000)
        settings_.window_y = logical_y;
    settings_.window_position_set = true;
    if (persist && created_)
        persist_settings();
}

void MainWindow::apply_always_on_top()
{
    if (!hwnd_)
        return;
    SetWindowPos(hwnd_, settings_.always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void MainWindow::set_always_on_top(bool on)
{
    settings_.always_on_top = on;
    apply_always_on_top();
    persist_settings();
    set_status(on ? L"Always on top enabled." : L"Always on top disabled.");
}

bool MainWindow::caret_field_focused() const
{
    if (lt_.search_visible && focus_ == FocusSearch && search_edit_.active)
        return true;
    if (page_ == PageFinder && finder_view_.path_focused && finder_view_.path_edit.active)
        return true;
    if (page_ == PageRules && rules_view_.form_active &&
        (rules_view_.match_edit.active || rules_view_.affinity_edit.active))
        return true;
    return false;
}

void MainWindow::sync_caret_blink(bool reset_phase)
{
    const bool focused = caret_field_focused();
    if (!focused) {
        caret_blink_.disarm(hwnd_, TimerCaret);
        return;
    }
    if (reset_phase || !caret_blink_.active || !hwnd_) {
        caret_blink_.arm(hwnd_, TimerCaret);
    } else if (caret_blink_.interval_ms != system_caret_blink_ms()) {
        caret_blink_.sync_setting(hwnd_, TimerCaret);
    }
}

void MainWindow::on_destroy()
{
    closing_ = true;
    stop_perf_worker();
    stop_sysinfo_worker();
    save_window_placement(true);
    platform::icon_store_stop();
    KillTimer(hwnd_, TimerTick);
    KillTimer(hwnd_, TimerStatus);
    KillTimer(hwnd_, TimerTrayClick);
    KillTimer(hwnd_, TimerTrim);
    caret_blink_.disarm(hwnd_, TimerCaret);
    if (finder_cancel_)
        finder_cancel_->store(true);
    apply_probalance_restore_on_exit();
    if (history_dirty_)
        flush_history();
    if (tray_added_) {
        tray_.remove();
        tray_added_ = false;
    }
    if (icon_big_) {
        DestroyIcon(icon_big_);
        icon_big_ = nullptr;
    }
    if (icon_small_) {
        DestroyIcon(icon_small_);
        icon_small_ = nullptr;
    }
    if (icon_sidebar_) {
        DestroyIcon(icon_sidebar_);
        icon_sidebar_ = nullptr;
    }
    PostQuitMessage(0);
}

void MainWindow::rebuild_fonts()
{
    fonts_ = make_ui_fonts(dpi_, 100);
}

void MainWindow::update_icons()
{
    HICON nb = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXICON));
    HICON ns = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXSMICON));
    if (nb) {
        if (icon_big_)
            DestroyIcon(icon_big_);
        icon_big_ = nb;
    }
    if (ns) {
        if (icon_small_)
            DestroyIcon(icon_small_);
        icon_small_ = ns;
    }
    if (HICON nb_side = create_themed_app_icon(theme_, s(24))) {
        if (icon_sidebar_)
            DestroyIcon(icon_sidebar_);
        icon_sidebar_ = nb_side;
    }
    if (hwnd_) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_big_));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_small_));
        SetClassLongPtrW(hwnd_, GCLP_HICON, reinterpret_cast<LONG_PTR>(icon_big_));
        SetClassLongPtrW(hwnd_, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(icon_small_));
    }
    if (tray_added_ && icon_big_)
        tray_.update_icon(icon_big_);
}

void MainWindow::on_size()
{
    if (client_w_ <= 0 || client_h_ <= 0)
        return;
    relayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::sync_ui_scale(const RECT* suggested, bool recenter)
{
    if (!hwnd_)
        return;
    const int window_dpi = static_cast<int>(GetDpiForWindow(hwnd_));
    if (window_dpi > 0)
        monitor_dpi_ = window_dpi > 96 ? window_dpi : 96;
    const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    RECT work{};
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (monitor && GetMonitorInfoW(monitor, &mi))
        work = mi.rcWork;
    else
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (work.right <= work.left || work.bottom <= work.top)
        return;
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    const int new_dpi = resolve_ui_dpi(monitor_dpi_, work_w, work_h,
                                       core::kDefaultWindowW, core::kDefaultWindowH);
    const int old_dpi = dpi_ > 0 ? dpi_ : 96;
    const bool scale_changed = new_dpi != dpi_;
    dpi_ = new_dpi;
    last_monitor_ = monitor;
    if (scale_changed) {
        rebuild_fonts();
        update_icons();
    }

    RECT cur{};
    GetWindowRect(hwnd_, &cur);
    int outer_w = cur.right - cur.left;
    int outer_h = cur.bottom - cur.top;
    if (scale_changed) {
        // Preserve the user's logical window size across resolution/DPI changes.
        const int logical_w = MulDiv(outer_w, 96, old_dpi);
        const int logical_h = MulDiv(outer_h, 96, old_dpi);
        outer_w = MulDiv(logical_w, dpi_, 96);
        outer_h = MulDiv(logical_h, dpi_, 96);
    }
    if (outer_w > work_w)
        outer_w = work_w;
    if (outer_h > work_h)
        outer_h = work_h;
    int x = suggested ? suggested->left : cur.left;
    int y = suggested ? suggested->top : cur.top;
    if (recenter || (!suggested && scale_changed)) {
        x = work.left + (work_w - outer_w) / 2;
        y = work.top + (work_h - outer_h) / 2;
    }
    x = std::max<int>(work.left, std::min<int>(x, work.right - outer_w));
    y = std::max<int>(work.top, std::min<int>(y, work.bottom - outer_h));

    const bool resize = scale_changed || recenter || suggested;
    if (resize && !IsIconic(hwnd_) && !IsZoomed(hwnd_)) {
        adjusting_window_ = true;
        SetWindowPos(hwnd_, nullptr, x, y, outer_w, outer_h, SWP_NOZORDER | SWP_NOACTIVATE);
        adjusting_window_ = false;
        normal_rect_ = RECT{ x, y, x + outer_w, y + outer_h };
        normal_rect_valid_ = true;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    client_w_ = rc.right - rc.left;
    client_h_ = rc.bottom - rc.top;
    relayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_dpi_changed(int new_dpi, const RECT* suggested)
{
    if (new_dpi >= 96)
        monitor_dpi_ = new_dpi;
    sync_ui_scale(suggested, false);
}

void MainWindow::on_theme_changed()
{
    theme_ = load_theme(settings_.theme_mode);
    update_icons();
    apply_window_theme(hwnd_, theme_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::relayout()
{
    const int W = client_w_, H = client_h_;
    lt_ = Layout{};
    lt_.sidebar = RECT{ 0, 0, s(kSidebarWidth), H };
    const int cx0 = s(kSidebarWidth) + s(16);
    const int cx1 = W - s(16);
    lt_.header = RECT{ cx0, 0, cx1, s(60) };
    lt_.title = RECT{ cx0, s(10), cx1, s(36) };
    lt_.subtitle = RECT{ cx0, s(36), cx1, s(54) };

    // LightCleaner pill sits on the right of the header; the search box is
    // placed to its left when the current page supports searching.
    const std::wstring pill_label = cleaner_pill_label();
    const int pill_text_w = static_cast<int>(text_measure(fonts_.small_strong, pill_label).cx);
    // Busy pills carry a leading sync glyph, so they need a little more width.
    const int pill_extra = cleaner_.installed ? (cleaner_pill_busy() ? 46 : 34) : 34;
    const int pill_w = std::min(s(260), std::max(s(110), pill_text_w + s(pill_extra)));
    const int pill_h = s(28), pill_y = s(12);
    lt_.cleaner_pill = RECT{ cx1 - pill_w, pill_y, cx1, pill_y + pill_h };

    lt_.search_visible = page_uses_search(page_);
    if (lt_.search_visible) {
        const int avail = lt_.cleaner_pill.left - s(10) - cx0;
        const int sw = std::min(s(260), std::max(s(120), avail));
        lt_.search = RECT{ lt_.cleaner_pill.left - s(10) - sw, s(11), lt_.cleaner_pill.left - s(10),
                           s(11) + s(30) };
    } else {
        lt_.search = RECT{};
    }
    const int hdr_right = std::max(cx0 + s(120),
                                   static_cast<int>(lt_.search_visible ? lt_.search.left : lt_.cleaner_pill.left) - s(12));
    lt_.title.right = hdr_right;
    lt_.subtitle.right = hdr_right;

    lt_.content = RECT{ cx0, s(64), cx1, std::max(s(64), H - s(30)) };
    lt_.page_area = lt_.content;
    lt_.footer = RECT{ s(kSidebarWidth), std::max(0, H - s(26)), W, H };
}

void MainWindow::switch_page(int page)
{
    if (page < 0 || page >= PageCount || page == page_)
        return;
    page_ = page;
    focus_ = FocusNone;
    search_edit_.active = false;
    settings_.nav_page = page;
    persist_settings();
    if (page == PageServices)
        refresh_services();
    else if (page == PageStartup)
        refresh_startup();
    else if (page == PageUsers)
        refresh_users();
    else if (page == PageCleaner)
        refresh_cleaner();
    else if (page == PageSettings) {
        refresh_taskmgr_replace();
        refresh_autostart();
        refresh_shortcuts();
        refresh_shell_integration();
    }
    update_perf_activity();
    relayout();
    sync_caret_blink(false);
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::apply_theme_mode(int theme_mode)
{
    if (theme_mode < 0 || theme_mode > 2)
        theme_mode = 0;
    settings_.theme_mode = theme_mode;
    theme_ = load_theme(theme_mode);
    if (hwnd_) {
        update_icons();
        apply_window_theme(hwnd_, theme_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    persist_settings();
}

void MainWindow::set_status(const std::wstring& text, bool sticky)
{
    status_ = text;
    status_sticky_ = sticky;
    if (hwnd_) {
        KillTimer(hwnd_, TimerStatus);
        if (!sticky && !text.empty())
            SetTimer(hwnd_, TimerStatus, 5000, nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::load_settings()
{
    settings_ = core::Settings{};
    std::wstring text;
    if (read_text_file(config_path(), text))
        settings_parse(text, settings_);
    if (settings_.refresh_ms != 500 && settings_.refresh_ms != 1000 && settings_.refresh_ms != 2000)
        settings_.refresh_ms = 1000;
    if (settings_.theme_mode < 0 || settings_.theme_mode > 2)
        settings_.theme_mode = 0;
    if (settings_.window_w < 900 || settings_.window_w > 6000)
        settings_.window_w = core::kDefaultWindowW;
    if (settings_.window_h < 600 || settings_.window_h > 4000)
        settings_.window_h = core::kDefaultWindowH;
    // Backward-compatible migration: older configs only ever stored the old
    // factory default height (760) and had no saved placement.
    if (!settings_.window_position_set && settings_.window_h == 760)
        settings_.window_h = core::kDefaultWindowH;
    if (settings_.window_x < -100000 || settings_.window_x > 100000 || settings_.window_y < -100000 ||
        settings_.window_y > 100000) {
        settings_.window_x = 0;
        settings_.window_y = 0;
        settings_.window_position_set = false;
    }
    if (settings_.perf_cpu_mode < 0 || settings_.perf_cpu_mode > 2)
        settings_.perf_cpu_mode = 0;
    if (settings_.perf_cpu_core < 0 || settings_.perf_cpu_core >= 64)
        settings_.perf_cpu_core = 0;
    if (settings_.nav_page < 0 || settings_.nav_page >= PageCount)
        settings_.nav_page = PageProcesses;
}

void MainWindow::persist_settings()
{
    settings_.nav_page = page_;
    write_text_file_atomic(config_path(), settings_serialize(settings_));
}

void MainWindow::flush_history()
{
    if (write_text_file_atomic(history_path(), core::history_serialize(history_)))
        history_dirty_ = false;
}

void MainWindow::sample_now()
{
    snapshot_ = processes_.take();
    // While perf/GPU sampling is parked (passive pages, tray, minimized), keep
    // the summary values fresh from the process snapshot for ProBalance,
    // LightLink and the quick panel; graphs/detail stay at their last sample.
    if (!perf_active_.load() || !perf_ready_) {
        perf_data_.cpu_percent = snapshot_.totals.cpu_percent;
        perf_data_.mem_used_percent = snapshot_.totals.mem_percent;
        if (perf_data_.mem_total > 0)
            perf_data_.mem_used = static_cast<uint64_t>(
                static_cast<double>(perf_data_.mem_total) * snapshot_.totals.mem_percent / 100.0);
        perf_data_.uptime_ms = GetTickCount64();
        perf_data_.process_count = snapshot_.totals.process_count;
    }
    const uint64_t now_ms = now_unix_ms_epoch();
    core::history_merge(history_, snapshot_, now_ms);
    history_dirty_ = true;
    if (settings_.alerts_enabled)
        alerts_.tick(snapshot_, now_ms);
    else
        alerts_.reset();
    automation_tick(now_ms, foreground_pid_now());
    sampled_once_ = true;
}

void MainWindow::publish_link_state()
{
    if (!link_ready_ || ltm_dev_mode())
        return;
    platform::TaskMgrLinkSummary sum;
    sum.cpu_percent = snapshot_.totals.cpu_percent;
    sum.mem_percent = snapshot_.totals.mem_percent;
    sum.uptime_ms = GetTickCount64();
    sum.process_count = static_cast<uint32_t>(snapshot_.processes.size());
    double best = -1.0;
    for (const core::ProcessInfo& p : snapshot_.processes) {
        if (p.cpu_percent > best) {
            best = p.cpu_percent;
            sum.top_process = p.display_name.empty() ? p.name : p.display_name;
            sum.top_process_cpu = p.cpu_percent;
        }
    }
    platform::publish_taskmgr_state(sum);
}

bool MainWindow::on_setcursor()
{
    bool sizewe = false;
    switch (page_) {
    case PageProcesses: sizewe = processes_view_.drag_resize || processes_view_.cursor_sizewe; break;
    case PageDetails: sizewe = details_view_.drag_resize || details_view_.cursor_sizewe; break;
    default: break;
    }
    if (!sizewe)
        return false;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    return true;
}

void MainWindow::on_mouse_move(POINT pt)
{
    mouse_ = pt;
    switch (page_) {
    case PageProcesses: mouse_processes_move(pt); break;
    case PagePerformance: mouse_performance_move(pt); break;
    case PageHistory: mouse_history_move(pt); break;
    case PageStartup: mouse_startup_move(pt); break;
    case PageUsers: mouse_users_move(pt); break;
    case PageDetails: mouse_details_move(pt); break;
    case PageServices: mouse_services_move(pt); break;
    case PageCleaner: mouse_cleaner_move(pt); break;
    case PageSettings: mouse_settings_move(pt); break;
    case PageRules: mouse_rules_move(pt); break;
    case PageFinder: mouse_finder_move(pt); break;
    default: break;
    }
    if (hwnd_) {
        on_setcursor();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::on_lbutton_down(POINT pt)
{
    mouse_ = pt;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    modifier_ctrl_ = ctrl;
    modifier_shift_ = shift;

    // Sidebar navigation.
    if (rect_contains(lt_.sidebar, pt)) {
        for (int i = 0; i < kNavCount; ++i) {
            if (rect_contains(nav_item_rect(i), pt)) {
                switch_page(i);
                return;
            }
        }
        return;
    }

    // Header: search box and LightCleaner pill.
    if (lt_.search_visible && rect_contains(lt_.search, pt)) {
        focus_ = FocusSearch;
        search_edit_.active = true;
        // Single click places the caret under the pointer (clearing any
        // selection); double click selects all (see on_lbutton_dblclk).
        const size_t c = text_edit_caret_from_x(fonts_.body, search_edit_, lt_.search, pt.x, dpi_);
        search_edit_.caret = search_edit_.anchor = c;
        // Show the caret immediately in its visible phase on the first click.
        sync_caret_blink(true);
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (rect_contains(lt_.cleaner_pill, pt)) {
        switch (cleaner_pill_action()) {
        case CleanerPillAction::Boost: do_cleaner_boost(); break;
        case CleanerPillAction::Open: do_cleaner_open(); break;
        default:
            set_status(cleaner_.installed ? L"LightCleaner is busy\u2026" : L"LightCleaner is not installed.");
            break;
        }
        return;
    }
    switch (page_) {
    case PageProcesses: mouse_processes_down(pt, false); break;
    case PagePerformance: mouse_performance_down(pt, false); break;
    case PageHistory: mouse_history_down(pt, false); break;
    case PageStartup: mouse_startup_down(pt, false); break;
    case PageUsers: mouse_users_down(pt, false); break;
    case PageDetails: mouse_details_down(pt, false); break;
    case PageServices: mouse_services_down(pt, false); break;
    case PageCleaner: mouse_cleaner_down(pt, false); break;
    case PageSettings: mouse_settings_down(pt, false); break;
    case PageRules: mouse_rules_down(pt, false); break;
    case PageFinder: mouse_finder_down(pt, false); break;
    default: break;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::on_lbutton_dblclk(POINT pt)
{
    // Double click in any editable field selects its entire text; the single
    // click that preceded it already focused the field and placed the caret.
    if (lt_.search_visible && rect_contains(lt_.search, pt)) {
        focus_ = FocusSearch;
        search_edit_.active = true;
        search_edit_.select_all_text();
        sync_caret_blink(true);
        return true;
    }
    if (page_ == PageFinder) {
        FinderViewState& st = finder_view_;
        if (st.path_field.right > st.path_field.left && rect_contains(st.path_field, pt)) {
            st.path_focused = true;
            st.path_edit.active = true;
            st.path_edit.select_all_text();
            sync_caret_blink(true);
            return true;
        }
    } else if (page_ == PageRules) {
        RulesViewState& st = rules_view_;
        if (st.form_active) {
            if (st.field_match.right > st.field_match.left && rect_contains(st.field_match, pt)) {
                st.form_focus = 0;
                st.match_edit.active = true;
                st.affinity_edit.active = false;
                st.match_edit.select_all_text();
                sync_caret_blink(true);
                return true;
            }
            if (st.field_affinity.right > st.field_affinity.left && rect_contains(st.field_affinity, pt)) {
                st.form_focus = 1;
                st.affinity_edit.active = true;
                st.match_edit.active = false;
                st.affinity_edit.select_all_text();
                sync_caret_blink(true);
                return true;
            }
        }
    }
    // Non-field double clicks reuse the normal press handling so divider
    // auto-fit and row actions keep working.
    on_lbutton_down(pt);
    return false;
}

void MainWindow::on_lbutton_up(POINT pt)
{
    mouse_ = pt;
    switch (page_) {
    case PageProcesses: mouse_processes_up(pt); break;
    case PagePerformance: mouse_performance_up(pt); break;
    case PageHistory: mouse_history_up(pt); break;
    case PageStartup: mouse_startup_up(pt); break;
    case PageUsers: mouse_users_up(pt); break;
    case PageDetails: mouse_details_up(pt); break;
    case PageServices: mouse_services_up(pt); break;
    case PageCleaner: mouse_cleaner_up(pt); break;
    case PageSettings: mouse_settings_up(pt); break;
    case PageRules: mouse_rules_up(pt); break;
    case PageFinder: mouse_finder_up(pt); break;
    default: break;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_rbutton_up(POINT pt)
{
    mouse_ = pt;
    switch (page_) {
    case PageProcesses: mouse_processes_down(pt, true); break;
    case PagePerformance: mouse_performance_down(pt, true); break;
    case PageHistory: mouse_history_down(pt, true); break;
    case PageStartup: mouse_startup_down(pt, true); break;
    case PageUsers: mouse_users_down(pt, true); break;
    case PageDetails: mouse_details_down(pt, true); break;
    case PageServices: mouse_services_down(pt, true); break;
    case PageCleaner: mouse_cleaner_down(pt, true); break;
    case PageSettings: mouse_settings_down(pt, true); break;
    case PageRules: mouse_rules_down(pt, true); break;
    case PageFinder: mouse_finder_down(pt, true); break;
    default: break;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_mouse_wheel(int delta, POINT pt)
{
    if (delta / WHEEL_DELTA == 0)
        return;
    bool handled = false;
    switch (page_) {
    case PageProcesses: handled = wheel_processes(delta, pt); break;
    case PagePerformance: handled = wheel_performance(delta, pt); break;
    case PageHistory: handled = wheel_history(delta, pt); break;
    case PageStartup: handled = wheel_startup(delta, pt); break;
    case PageUsers: handled = wheel_users(delta, pt); break;
    case PageDetails: handled = wheel_details(delta, pt); break;
    case PageServices: handled = wheel_services(delta, pt); break;
    case PageCleaner: handled = wheel_cleaner(delta, pt); break;
    case PageSettings: handled = wheel_settings(delta, pt); break;
    case PageRules: handled = wheel_rules(delta, pt); break;
    case PageFinder: handled = wheel_finder(delta, pt); break;
    default: break;
    }
    if (handled && hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_mouse_leave()
{
    mouse_ = POINT{ -100000, -100000 };
    processes_view_.hover_divider = -1;
    processes_view_.cursor_sizewe = false;
    details_view_.hover_divider = -1;
    details_view_.cursor_sizewe = false;
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_key_down(UINT vk)
{
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    // Ctrl+F is the global entry point for the "Locked files" finder.
    if ((vk == 'F' || vk == 'f') && ctrl) {
        do_open_finder();
        return;
    }
    if (page_ == PageFinder) {
        if (key_finder_down(vk, ctrl, shift) && hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (page_ == PageRules) {
        if (key_rules_down(vk, ctrl, shift) && hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (vk == VK_ESCAPE && focus_ == FocusSearch) {
        focus_ = FocusNone;
        search_edit_.active = false;
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (focus_ == FocusSearch && search_edit_.active) {
        if (ctrl && (vk == 'V' || vk == 'v')) {
            std::wstring clip = clipboard_get_text();
            std::wstring single;
            for (wchar_t ch : clip) {
                if (ch == L'\r' || ch == L'\n')
                    continue;
                single.push_back(ch);
            }
            search_edit_.insert(single);
            if (hwnd_)
                InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (ctrl && (vk == 'C' || vk == 'c')) {
            if (search_edit_.has_selection()) {
                size_t lo = std::min(search_edit_.caret, search_edit_.anchor);
                size_t hi = std::max(search_edit_.caret, search_edit_.anchor);
                clipboard_set_text(search_edit_.text.substr(lo, hi - lo));
            }
            return;
        }
        if (vk == VK_RETURN) {
            bool handled = false;
            switch (page_) {
            case PageProcesses: handled = key_processes_down(vk, ctrl, shift); break;
            case PageDetails: handled = key_details_down(vk, ctrl, shift); break;
            case PageServices: handled = key_services_down(vk, ctrl, shift); break;
            case PageStartup: handled = key_startup_down(vk, ctrl, shift); break;
            default: break;
            }
            if (handled && hwnd_)
                InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (search_edit_.handle_key(vk, ctrl, shift)) {
            if (hwnd_)
                InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    bool handled = false;
    switch (page_) {
    case PageProcesses: handled = key_processes_down(vk, ctrl, shift); break;
    case PagePerformance: handled = key_performance_down(vk, ctrl, shift); break;
    case PageHistory: handled = key_history_down(vk, ctrl, shift); break;
    case PageStartup: handled = key_startup_down(vk, ctrl, shift); break;
    case PageUsers: handled = key_users_down(vk, ctrl, shift); break;
    case PageDetails: handled = key_details_down(vk, ctrl, shift); break;
    case PageServices: handled = key_services_down(vk, ctrl, shift); break;
    case PageCleaner: handled = key_cleaner_down(vk, ctrl, shift); break;
    case PageSettings: handled = key_settings_down(vk, ctrl, shift); break;
    case PageRules: handled = key_rules_down(vk, ctrl, shift); break;
    case PageFinder: handled = key_finder_down(vk, ctrl, shift); break;
    default: break;
    }
    if (handled && hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_char(wchar_t ch)
{
    if (ch < 0x20 && ch != L'\t')
        return;
    if (page_ == PageFinder) {
        char_finder(ch);
        return;
    }
    if (page_ == PageRules) {
        char_rules(ch);
        return;
    }
    if (focus_ == FocusSearch && search_edit_.active) {
        search_edit_.handle_char(ch, 256);
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::on_timer(UINT_PTR id)
{
    if (id == TimerCaret) {
        caret_blink_.advance(hwnd_, TimerCaret);
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (id == TimerStatus) {
        if (!status_sticky_ && !status_.empty()) {
            status_.clear();
            if (hwnd_)
                InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (id == TimerTrayClick) {
        KillTimer(hwnd_, TimerTrayClick);
        if (GetTickCount() - last_tray_dblclick_tick_ > static_cast<DWORD>(GetDoubleClickTime())) {
            last_tray_dblclick_tick_ = GetTickCount();
            // Single click on the tray icon opens the compact quick panel
            // (Light family pattern); double click opens the main window.
            show_tray_quick_panel();
        }
        return;
    }
    if (id == TimerTrim) {
        // Idle footprint: hidden/minimized after ~3-5 s, visible after 15 s
        // without input, at most once per 30 s and never while busy.
        const ULONGLONG now = GetTickCount64();
        const bool hidden = !hwnd_ || !IsWindowVisible(hwnd_) || IsIconic(hwnd_) != FALSE;
        if (core::should_trim_working_set(now, last_activity_tick_, last_trim_tick_, hidden, trim_busy()))
            trim_working_set();
        return;
    }
    if (id != TimerTick)
        return;
    const ULONGLONG now = GetTickCount64();
    last_tick_ms_ = now;
    const bool shown = interactive_visible();
    const bool quick = quick_panel_open_;
    const ULONGLONG refresh = static_cast<ULONGLONG>(std::max(250, settings_.refresh_ms));
    perf_interval_ms_.store(std::max(250, settings_.refresh_ms));
    // Hidden/minimized: lower cadence, still fresh enough for alerts,
    // ProBalance/watchdogs (CPU deltas) and LightLink (<4 s publish).
    const ULONGLONG sample_every = (shown || quick) ? refresh : std::max<ULONGLONG>(2000, refresh);
    bool repaint = false;
    if (!sampled_once_ || now - last_refresh_ms_ >= sample_every) {
        sample_now();
        last_refresh_ms_ = now;
        warm_sample_pending_ = false;
        repaint = true;
    } else if (warm_sample_pending_ && now - last_refresh_ms_ >= 250) {
        sample_now();
        last_refresh_ms_ = now;
        warm_sample_pending_ = false;
        publish_link_state(); // first publish with real CPU/memory deltas
        last_link_publish_ms_ = now;
        repaint = true;
    }
    if ((shown || quick) && now - last_cleaner_refresh_ms_ >= 2000) {
        refresh_cleaner();
        last_cleaner_refresh_ms_ = now;
        repaint = true;
    }
    if (now - last_link_publish_ms_ >= 2000) {
        publish_link_state();
        last_link_publish_ms_ = now;
    }
    if (now - last_history_flush_ms_ >= 60000) {
        if (history_dirty_)
            flush_history();
        last_history_flush_ms_ = now;
    }
    // Keep the caret timer in sync with focus changes and system settings.
    sync_caret_blink(false);
    if (hwnd_ && (shown || quick) && repaint)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_tray_event()
{
}

void MainWindow::show_tray_menu(POINT screen_pt)
{
    std::vector<ThemedMenuSpec> specs;
    specs.emplace_back(L"Open LightTaskMgr", 1);
    specs.emplace_back(L"Quick panel", 3);
    specs.emplace_back(L"Start with Windows", 4, false, task_autostart_is_enabled());
    specs.emplace_back(L"", 0, true);
    specs.emplace_back(L"Exit", 2);
    const int id = show_themed_menu(hwnd_, theme_, fonts_, dpi_, screen_pt, specs);
    if (id == 3) {
        show_tray_quick_panel();
    } else if (id == 1) {
        open_show();
    } else if (id == 4) {
        const bool target = !task_autostart_is_enabled();
        std::wstring err;
        if (task_autostart_set_enabled(target, exe_path(), err))
            set_status(target ? L"Start with Windows enabled (LightTaskMgr starts minimized in the tray)."
                              : L"Start with Windows disabled.");
        else
            set_status(err.empty() ? L"Could not change Start with Windows." : err);
        refresh_autostart();
    } else if (id == 2) {
        closing_ = true;
        DestroyWindow(hwnd_);
    }
}

// Compact system-tray quick panel (Light family flyout style, Windows 11
// rounded surface): live CPU/Memory sparklines, top process, process count +
// uptime, LightCleaner Boost/Open quick actions, Refresh and Open rows.
void MainWindow::show_tray_quick_panel()
{
    if (!hwnd_)
        return;
    QuickPanelCallbacks cb;
    cb.snapshot = [this]() {
        QuickPanelData d;
        const platform::PerformanceData& p = perf_data_;
        d.cpu_percent = p.cpu_percent;
        d.cpu_speed_mhz = p.cpu_speed_mhz;
        d.mem_used = p.mem_used;
        d.mem_total = p.mem_total;
        d.mem_percent = p.mem_used_percent;
        for (int i = 0; i < 60; ++i) {
            d.cpu_hist[i] = p.cpu_hist[i];
            d.mem_hist[i] = p.mem_hist[i];
        }
        d.process_count = p.process_count;
        d.uptime_ms = p.uptime_ms;
        const core::ProcessInfo* best = nullptr;
        for (const core::ProcessInfo& pr : snapshot_.processes) {
            if (!best || pr.cpu_percent > best->cpu_percent)
                best = &pr;
        }
        if (best) {
            d.top_name = best->display_name.empty() ? best->name : best->display_name;
            d.top_path = best->path;
            d.top_exe = best->name;
            d.top_cpu = best->cpu_percent;
        }
        d.cleaner_installed = cleaner_.installed;
        d.cleaner_ready = cleaner_.link_fresh;
        d.cleaner_status = !cleaner_.status_text.empty()
                               ? cleaner_.status_text
                               : (cleaner_.installed ? (cleaner_.link_fresh ? L"Active" : L"Ready") : L"Not installed");
        d.version = LIGHTTASKMGR_VERSION_WIDE;
        return d;
    };
    cb.refresh = [this]() {
        sample_now();
        refresh_cleaner();
        request_perf_refresh();
    };
    cb.boost_cleaner = [this]() {
        const ActionResult r = cleaner_boost();
        if (r.ok)
            refresh_cleaner();
        return r.ok;
    };
    cb.open_cleaner = [this]() { do_cleaner_open(); };
    cb.open_main = [this]() { open_show(); };
    // The flyout consumes perf/memory graphs while open: wake the perf worker
    // and refresh cleaner state before the first paint.
    quick_panel_open_ = true;
    refresh_cleaner();
    request_perf_refresh();
    show_quick_panel(hwnd_, icon_big_, theme_, fonts_, dpi_, cb); // effective UI dpi
    quick_panel_open_ = false;
    update_perf_activity();
}

void MainWindow::on_paint(HDC dc, const RECT* dirty)
{
    if (client_w_ <= 0 || client_h_ <= 0)
        return;
    Canvas c;
    (void)dirty;
    if (!c.begin(dc, client_w_, client_h_, theme_.bg, dpi_, 0, 0))
        return;
    draw_frame(c);
    switch (page_) {
    case PageProcesses: paint_processes(c); break;
    case PagePerformance: paint_performance(c); break;
    case PageHistory: paint_history(c); break;
    case PageStartup: paint_startup(c); break;
    case PageUsers: paint_users(c); break;
    case PageDetails: paint_details(c); break;
    case PageServices: paint_services(c); break;
    case PageCleaner: paint_cleaner(c); break;
    case PageSettings: paint_settings(c); break;
    case PageRules: paint_rules(c); break;
    case PageFinder: paint_finder(c); break;
    default: break;
    }
    c.end(0, 0);
}

void MainWindow::draw_frame(Canvas& c)
{
    draw_sidebar(c);
    draw_header(c);

    // 1px divider between sidebar and content.
    const int sx = lt_.sidebar.right - 1;
    c.fill_rect(sx, 0, sx + 1, client_h_, theme_.border);
    draw_status_strip(c);
}

void MainWindow::draw_sidebar(Canvas& c)
{
    const int right = lt_.sidebar.right - s(12);
    if (icon_sidebar_)
        DrawIconEx(c.dc(), s(20) - c.origin_x(), s(18) - c.origin_y(), icon_sidebar_, s(24), s(24), 0, nullptr, DI_NORMAL);
    c.text(fonts_.wordmark, L"LightTaskMgr", RECT{ s(52), s(15), lt_.sidebar.right - s(8), s(45) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    c.text(fonts_.section, L"MONITOR", RECT{ s(20), s(58), right, s(72) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);

    for (int pos = 0; pos < kNavCount; ++pos) {
        const int i = kNavOrder[pos];
        const RECT r = nav_item_rect(i);
        const bool selected = (page_ == i);
        const bool hover = rect_contains(r, mouse_);
        if (selected) {
            c.round_fill(r.left, r.top, r.right, r.bottom, s(7), style_nav_selected(theme_));
            const RECT pill = nav_pill_rect(i);
            c.round_fill(pill.left, pill.top, pill.right, pill.bottom, s(kNavPillRadius), theme_.accent);
        } else if (hover) {
            c.round_fill(r.left, r.top, r.right, r.bottom, s(7), style_hover_fill(theme_));
        }
        const COLORREF fg = selected ? theme_.text : (hover ? theme_.text : theme_.text2);
        c.text(fonts_.icons, kNavGlyphs[i], RECT{ r.left + s(12), r.top, r.left + s(36), r.bottom },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, selected ? theme_.accent : fg);
        c.text(selected ? fonts_.body_strong : fonts_.body, kNavLabels[i],
               RECT{ r.left + s(44), r.top, r.right - s(6), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }

    c.text(fonts_.small, L"v" LIGHTTASKMGR_VERSION_WIDE,
           RECT{ s(20), lt_.sidebar.bottom - s(34), right, lt_.sidebar.bottom - s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
}

void MainWindow::draw_header(Canvas& c)
{
    c.text(fonts_.title, kPageTitles[page_], lt_.title,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    c.text(fonts_.small, kPageSubtitles[page_], lt_.subtitle,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);

    if (lt_.search_visible) {
        draw_text_edit(c, fonts_.body, search_edit_, lt_.search, theme_.text, theme_.text2,
                       L"Search name, PID, cpu>20, mem>500 \u2026", focus_ == FocusSearch,
                       theme_.control, focus_ == FocusSearch ? theme_.accent : theme_.border, theme_.accent,
                       caret_blink_.visible);
    }

    // LightCleaner pill (accent chip; busy state shows a sync glyph and is
    // disabled until LightCleaner reports idle again; disabled when missing).
    // Not drawn until deferred init has read LightCleaner's real state.
    if (!cleaner_known_)
        return;
    const RECT r = lt_.cleaner_pill;
    const bool installed = cleaner_.installed;
    const bool busy = cleaner_pill_busy();
    const bool hover = installed && !busy && rect_contains(r, mouse_);
    const COLORREF bg = busy ? style_hover_fill(theme_)
                             : (installed ? (hover ? style_chip_hover(theme_) : style_chip_bg(theme_))
                                          : style_hover_fill(theme_));
    const COLORREF edge = busy ? theme_.border
                               : (installed ? blend_color(theme_.accent, theme_.bg, 0.55) : theme_.border);
    const COLORREF fg = busy ? theme_.text2 : (installed ? theme_.text : style_disabled(theme_));
    c.boxed(r.left, r.top, r.right, r.bottom, (r.bottom - r.top) / 2, bg, edge);
    const int text_left = r.left + (installed ? (busy ? s(28) : s(24)) : s(12));
    if (installed) {
        if (busy)
            c.text(fonts_.icons_small, L"\uE895", RECT{ r.left + s(8), r.top, r.left + s(26), r.bottom },
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.accent);
        else
            c.fill_circle(r.left + s(13), (r.top + r.bottom) / 2, s(3), theme_.accent);
    }
    c.text(fonts_.small_strong, cleaner_pill_label(),
           RECT{ text_left, r.top, r.right - s(10), r.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
}

void MainWindow::draw_status_strip(Canvas& c)
{
    const RECT& f = lt_.footer;
    if (f.bottom <= f.top)
        return;
    c.fill_rect(f.left, f.top, f.right, f.top + 1, theme_.border);
    if (status_.empty())
        return;
    c.text(fonts_.small, status_, RECT{ f.left + s(16), f.top + 1, f.right - s(16), f.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
}

// ---------------------------------------------------------------- painters

void MainWindow::paint_btn(Canvas& c, RECT r, const std::wstring& label, ButtonKind kind, bool hovered,
                           bool disabled, bool pressed, bool focused)
{
    if (disabled) {
        hovered = false;
        pressed = false;
        focused = false;
    }
    COLORREF fill = theme_.control, edge = theme_.border, fg = theme_.text;
    switch (kind) {
    case ButtonKind::Accent:
        fill = pressed && hovered ? style_accent_pressed(theme_)
                                 : (hovered ? style_accent_hover(theme_) : theme_.accent);
        edge = fill;
        fg = theme_.on_accent;
        break;
    case ButtonKind::Neutral:
        fill = pressed && hovered ? style_press_fill(theme_)
                                 : (hovered ? theme_.hover : theme_.control);
        edge = focused ? theme_.accent : theme_.border;
        fg = theme_.text;
        break;
    case ButtonKind::Danger:
        fill = hovered ? blend_color(theme_.bad, theme_.text, 0.12) : theme_.bad;
        edge = fill;
        fg = theme_.dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
        break;
    case ButtonKind::Link:
        if (hovered)
            c.round_fill(r.left, r.top, r.right, r.bottom, s(6), style_hover_fill(theme_));
        c.text(fonts_.button, label, inset_rect(r, s(6), 0),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               disabled ? style_disabled(theme_) : theme_.accent);
        return;
    case ButtonKind::Ghost:
        fill = hovered ? style_hover_fill(theme_) : theme_.bg;
        edge = hovered ? theme_.border : theme_.bg;
        fg = theme_.text2;
        break;
    }
    if (disabled) {
        fill = theme_.control;
        edge = theme_.border;
        fg = style_disabled(theme_);
    }
    c.boxed(r.left, r.top, r.right, r.bottom, s(6), fill, edge);
    if (focused && !disabled && kind != ButtonKind::Link)
        c.ring(r.left, r.top, r.right, r.bottom, s(6), std::max(1, s(1)), theme_.accent, theme_.bg);
    c.text(fonts_.button, label, inset_rect(r, s(6), 0),
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
}

void MainWindow::paint_check(Canvas& c, RECT box, bool checked, bool tri_mid, bool disabled, bool hovered)
{
    const int rad = s(4);
    COLORREF bg = theme_.bg, edge = blend_color(theme_.bg, theme_.text2, 0.65);
    if (checked || tri_mid) {
        bg = theme_.accent;
        edge = theme_.accent;
    }
    if (hovered && !disabled && !checked && !tri_mid)
        edge = theme_.accent;
    if (disabled) {
        bg = theme_.control;
        edge = theme_.border;
    }
    c.boxed(box.left, box.top, box.right, box.bottom, rad, bg, edge);
    int cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
    if (disabled)
        return;
    if (checked) {
        c.text(fonts_.icons_small, L"\uE73E", box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               theme_.on_accent);
    } else if (tri_mid) {
        int h = std::max(2, s(2)), w = std::max(6, static_cast<int>(box.right - box.left) / 2 - s(1));
        c.fill_rect(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, theme_.on_accent);
    }
}

void MainWindow::paint_check_row(Canvas& c, RECT row, RECT box, const std::wstring& label, bool checked,
                                 bool disabled)
{
    bool hovered = rect_contains(row, mouse_);
    // DirectWrite centers the line box, whose descent leaves the visible glyph
    // center a pixel lower; nudge the box to sit optically centered with the text.
    RECT aligned = box;
    const int dy = std::max(1, s(1));
    aligned.top += dy;
    aligned.bottom += dy;
    paint_check(c, aligned, checked, false, disabled, hovered);
    c.text(fonts_.body, label, RECT{ box.right + s(10), row.top, row.right, row.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           disabled ? style_disabled(theme_) : theme_.text);
}

void MainWindow::paint_switch(Canvas& c, RECT box, bool on, bool disabled, bool hovered, bool pressed,
                              bool focused)
{
    if (disabled) {
        hovered = false;
        pressed = false;
        focused = false;
    }
    const int h = box.bottom - box.top;
    if (focused) {
        const int grow = std::max(1, s(2));
        c.ring(box.left - grow, box.top - grow, box.right + grow, box.bottom + grow, h / 2 + grow,
               std::max(1, s(1)), theme_.accent, theme_.bg);
    }
    const COLORREF track = style_switch_track(theme_, on, hovered, pressed, disabled);
    const COLORREF edge = disabled ? theme_.border : (on ? track : blend_color(theme_.track, theme_.bg, 0.35));
    c.boxed(box.left, box.top, box.right, box.bottom, h / 2, track, edge);
    const int knob_r = std::max(1, h * 3 / 10);
    const int cx = on ? box.right - h / 2 : box.left + h / 2;
    const COLORREF knob =
        disabled ? blend_color(theme_.bg, theme_.text2, 0.45) : style_switch_knob(theme_);
    c.fill_circle(cx, (box.top + box.bottom) / 2, knob_r, knob);
}

void MainWindow::paint_toggle_row(Canvas& c, RECT row, RECT box, const std::wstring& label, bool checked,
                                  bool disabled)
{
    const bool hovered = !disabled && rect_contains(row, mouse_);
    const bool pressed = hovered && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    c.text(fonts_.body, label, RECT{ row.left, row.top, box.left - s(12), row.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           disabled ? style_disabled(theme_) : theme_.text);
    paint_switch(c, box, checked, disabled, hovered, pressed);
}

int MainWindow::badge_width(Canvas& c, const std::wstring& text) const
{
    const SIZE ts = c.text_size(fonts_.small_strong, text);
    return static_cast<int>(ts.cx) + s(16);
}

void MainWindow::paint_badge(Canvas& c, int right_x, int mid_y, const std::wstring& text, COLORREF fg, COLORREF bg,
                             int* left_out)
{
    const int w = badge_width(c, text);
    const int h = s(20);
    RECT r{ right_x - w, mid_y - h / 2, right_x, mid_y + h / 2 };
    const COLORREF edge = blend_color(bg, fg, theme_.dark ? 0.30 : 0.20);
    c.boxed(r.left, r.top, r.right, r.bottom, s(4), bg, edge);
    c.text(fonts_.small_strong, text, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, fg);
    if (left_out)
        *left_out = r.left;
}

void MainWindow::paint_segmented(Canvas& c, const std::vector<RECT>& pills, const std::vector<std::wstring>& labels,
                                 int active_idx, POINT mouse_pt)
{
    for (size_t i = 0; i < pills.size() && i < labels.size(); ++i) {
        RECT r = pills[i];
        bool active = static_cast<int>(i) == active_idx;
        bool hover = rect_contains(r, mouse_pt);
        COLORREF fill = active ? theme_.accent : (hover ? style_hover_fill(theme_) : theme_.bg);
        COLORREF edge = active ? theme_.accent : theme_.border;
        COLORREF fg = active ? theme_.on_accent : (hover ? theme_.text : theme_.text2);
        c.boxed(r.left, r.top, r.right, r.bottom, s(6), fill, edge);
        c.text(active ? fonts_.small_strong : fonts_.small, labels[i], inset_rect(r, s(4), 0),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }
}

void MainWindow::paint_empty(Canvas& c, RECT area, const std::wstring& title, const std::wstring& hint)
{
    int cy = (area.top + area.bottom) / 2;
    RECT tr{ area.left + s(24), cy - s(26), area.right - s(24), cy - s(2) };
    c.text(fonts_.body_strong, title, tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           theme_.text2);
    RECT hr{ area.left + s(24), cy, area.right - s(24), cy + s(22) };
    c.text(fonts_.small, hint, hr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           style_disabled(theme_));
}

void MainWindow::paint_stepper(Canvas& c, RECT minus_r, RECT val_r, RECT plus_r, const std::wstring& value,
                               POINT mouse_pt, bool enabled)
{
    auto draw_step = [&](RECT r, const wchar_t* glyph) {
        bool hover = enabled && rect_contains(r, mouse_pt);
        COLORREF fill = hover ? theme_.hover : theme_.control;
        COLORREF edge = theme_.border;
        c.boxed(r.left, r.top, r.right, r.bottom, s(5), fill, edge);
        c.text(fonts_.icons_small, glyph, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               enabled ? theme_.text : style_disabled(theme_));
    };
    draw_step(minus_r, L"\uE738"); // Remove (minus)
    draw_step(plus_r, L"\uE710");  // Add (plus)
    c.text(fonts_.body_strong, value, val_r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
           enabled ? theme_.text : style_disabled(theme_));
}

void MainWindow::paint_card(Canvas& c, RECT r, bool hovered)
{
    c.boxed(r.left, r.top, r.right, r.bottom, s(8), hovered ? style_hover_card(theme_) : theme_.card,
            theme_.border);
}

void MainWindow::paint_page_stub(Canvas& c, const std::wstring& title, const std::wstring& hint)
{
    RECT area = lt_.content;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    paint_card(c, area);
    c.text(fonts_.title, title,
           RECT{ area.left + s(18), area.top + s(14), area.right - s(18), area.top + s(44) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    c.text(fonts_.small, hint,
           RECT{ area.left + s(18), area.top + s(46), area.right - s(18), area.top + s(68) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    paint_empty(c, RECT{ area.left, area.top + s(76), area.right, area.bottom }, L"Page placeholder",
                L"The full page lands in the next build phase.");
}

// ------------------------------------------------------------- actions

namespace {

const wchar_t* const kTargetChanged = L"The process exited or changed before the action could run.";

core::ProcessIdentity identity_current(const core::Snapshot& snap, uint32_t pid)
{
    const core::ProcessInfo* p = core::find_process(snap, pid);
    return core::ProcessIdentity{ pid, p ? p->start_time_ms : 0 };
}

const core::ProcessInfo* target_current(const core::Snapshot& snap, const core::ProcessIdentity& id)
{
    return core::find_process_identity(snap, id);
}

} // namespace

void MainWindow::do_end_task_id(core::ProcessIdentity target, const std::wstring& name, bool tree)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    if (target.pid == 0 || core::is_protected_process(*p) || action_is_protected(target.pid, p->name)) {
        set_status(L"This is a protected system process and cannot be ended.");
        return;
    }
    const std::wstring shown = name.empty() ? (L"PID " + std::to_wstring(target.pid)) : name;
    if (settings_.confirm_end_task) {
        const std::wstring title = tree ? L"End process tree" : L"End task";
        const int tree_total = tree ? std::max(1, core::process_tree_count(snapshot_, target.pid)) : 1;
        const std::wstring message =
            tree ? (L"End \u201C" + shown + L"\u201D and its process tree?\n\nThis will end " +
                    std::to_wstring(tree_total) + (tree_total == 1 ? L" process" : L" processes") +
                    L" (the process and its children). Unsaved data will be lost.")
                 : (L"End \u201C" + shown + L"\u201D?\n\nUnsaved data in this app will be lost.");
        const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                     { tree ? L"End tree" : L"End task", L"Cancel" }, 0, 1);
        if (r != 0)
            return;
    }
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_terminate(target.pid, tree, target.start_time_ms);
    if (!res.ok) {
        set_status(res.message.empty() ? L"Could not end the task." : res.message);
        return;
    }
    set_status(tree ? (L"Ended process tree of " + shown + L".") : (L"Ended " + shown + L"."));
    if (hwnd_)
        sample_now();
}

void MainWindow::do_efficiency_id(core::ProcessIdentity target, bool enable)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    const std::wstring shown = !p->name.empty() ? p->name : (L"PID " + std::to_wstring(target.pid));
    const std::wstring title = enable ? L"Enable efficiency mode" : L"Disable efficiency mode";
    const std::wstring message =
        enable ? (L"Put \u201C" + shown + L"\u201D into efficiency mode?\n\nWindows lowers its priority and throttles background CPU usage.")
               : (L"Take \u201C" + shown + L"\u201D out of efficiency mode?\n\nIt will run at normal priority again.");
    const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                 { enable ? L"Enable" : L"Disable", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_set_efficiency(target.pid, enable, target.start_time_ms);
    set_status(res.ok ? (enable ? (L"Efficiency mode enabled for " + shown + L".")
                                : (L"Efficiency mode disabled for " + shown + L"."))
                      : (res.message.empty() ? L"Could not change efficiency mode." : res.message));
    if (res.ok && hwnd_)
        sample_now();
}

void MainWindow::do_suspend_id(core::ProcessIdentity target, bool suspend)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    const std::wstring shown = !p->name.empty() ? p->name : (L"PID " + std::to_wstring(target.pid));
    const std::wstring title = suspend ? L"Suspend process" : L"Resume process";
    const std::wstring message = suspend
        ? (L"Suspend \u201C" + shown + L"\u201D?\n\nIts threads stop running until you resume it.")
        : (L"Resume \u201C" + shown + L"\u201D?\n\nIts threads continue running.");
    const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                 { suspend ? L"Suspend" : L"Resume", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_suspend(target.pid, suspend, target.start_time_ms);
    set_status(res.ok ? (suspend ? (L"Suspended " + shown + L".") : (L"Resumed " + shown + L"."))
                      : (res.message.empty() ? L"Could not change the process state." : res.message));
    if (res.ok && hwnd_)
        sample_now();
}

void MainWindow::do_priority_id(core::ProcessIdentity target, uint32_t cls)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    const std::wstring shown = !p->name.empty() ? p->name : (L"PID " + std::to_wstring(target.pid));
    const std::wstring label = priority_label(cls);
    const std::wstring message = L"Set the priority of \u201C" + shown + L"\u201D to " + label + L"?";
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Set priority", message,
                                 { L"Change priority", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_set_priority(target.pid, cls, target.start_time_ms);
    set_status(res.ok ? (L"Priority of " + shown + L" set to " + label + L".")
                      : (res.message.empty() ? L"Could not change the priority." : res.message));
    if (res.ok && hwnd_)
        sample_now();
}

void MainWindow::do_dump_id(core::ProcessIdentity target)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    const std::wstring shown = !p->name.empty() ? p->name : (L"PID " + std::to_wstring(target.pid));
    if (target.pid == 0 || core::is_protected_process(*p) || action_is_protected(target.pid, p->name)) {
        set_status(L"This is a protected system process and cannot be dumped.");
        return;
    }
    const std::wstring file = captures_dir() + L"\\" + sanitize_file_token(shown) + L"_" +
                              std::to_wstring(target.pid) + L".dmp";
    const std::wstring message = L"Create a memory dump of \u201C" + shown + L"\u201D?\n\nIt will be saved to:\n" + file;
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Create dump file", message,
                                 { L"Create dump", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_create_dump(target.pid, file, target.start_time_ms);
    set_status(res.ok ? (L"Dump created: " + file)
                      : (res.message.empty() ? L"Could not create the dump file." : res.message));
}

void MainWindow::do_dump(uint32_t pid)
{
    do_dump_id(identity_current(snapshot_, pid));
}

void MainWindow::do_efficiency(uint32_t pid, bool enable)
{
    do_efficiency_id(identity_current(snapshot_, pid), enable);
}

void MainWindow::do_suspend(uint32_t pid, bool suspend)
{
    do_suspend_id(identity_current(snapshot_, pid), suspend);
}

void MainWindow::do_priority(uint32_t pid, uint32_t cls)
{
    do_priority_id(identity_current(snapshot_, pid), cls);
}

void MainWindow::do_end_task(uint32_t pid, const std::wstring& name, bool tree)
{
    do_end_task_id(identity_current(snapshot_, pid), name, tree);
}

void MainWindow::do_open_location(const std::wstring& path)
{
    if (path.empty()) {
        set_status(L"This process has no accessible file path.");
        return;
    }
    const ActionResult res = action_open_location(path);
    if (!res.ok)
        set_status(res.message.empty() ? L"Could not open the file location." : res.message);
}

void MainWindow::do_properties(const std::wstring& path)
{
    if (path.empty()) {
        set_status(L"This process has no accessible file path.");
        return;
    }
    const ActionResult res = action_open_properties(path);
    if (!res.ok)
        set_status(res.message.empty() ? L"Could not open the file properties." : res.message);
}

void MainWindow::do_run_task()
{
    std::wstring command;
    if (!dialog_prompt(hwnd_, theme_, dpi_, L"Run new task",
                       L"Program or command to run (for example cmd.exe or notepad):", L"", command, L"Run"))
        return;
    // Trim leading/trailing whitespace before validating.
    size_t b = command.find_first_not_of(L" \t\r\n");
    size_t e = command.find_last_not_of(L" \t\r\n");
    if (b == std::wstring::npos) {
        set_status(L"No command entered.");
        return;
    }
    command = command.substr(b, e - b + 1);
    const ActionResult res = action_run_task(command, true);
    set_status(res.ok ? (L"Started: " + command)
                      : (res.message.empty() ? L"Could not start the task." : res.message));
}

void MainWindow::do_service_action(const std::wstring& name, ServiceAction act)
{
    if (act == ServiceAction::OpenConsole) {
        platform::open_services_console();
        return;
    }
    if (name.empty())
        return;
    if (act == ServiceAction::Start) {
        const ActionResult res = platform::service_start(name);
        set_status(res.ok ? (L"Starting service " + name + L"\u2026")
                          : (res.message.empty() ? L"Could not start the service." : res.message));
        refresh_services();
        return;
    }
    const bool restart = act == ServiceAction::Restart;
    const std::wstring title = restart ? L"Restart service" : L"Stop service";
    const std::wstring message = restart
        ? (L"Restart service \u201C" + name + L"\u201D?\n\nAnything depending on it may stop working until it starts again.")
        : (L"Stop service \u201C" + name + L"\u201D?\n\nAnything depending on it may stop working.");
    const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                 { restart ? L"Restart" : L"Stop", L"Cancel" }, 0, 1);
    if (r != 0)
        return;
    bool still_present = services_.empty();
    for (const platform::ServiceEntry& s : services_) {
        if (s.name == name) {
            still_present = true;
            break;
        }
    }
    if (!still_present) {
        set_status(L"The service is no longer available.");
        refresh_services();
        return;
    }
    const ActionResult res = restart ? platform::service_restart(name) : platform::service_stop(name);
    set_status(res.ok ? ((restart ? L"Restarting service " : L"Stopping service ") + name + L"\u2026")
                      : (res.message.empty() ? L"The service action failed." : res.message));
    refresh_services();
}

void MainWindow::do_startup_toggle(const StartupEntry& entry, bool enable)
{
    const std::wstring shown = entry.name.empty() ? L"this item" : (L"\u201C" + entry.name + L"\u201D");
    const std::wstring title = enable ? L"Enable startup app" : L"Disable startup app";
    const std::wstring message = enable
        ? (L"Enable " + shown + L" to start automatically when you sign in?")
        : (L"Disable " + shown + L" from starting automatically when you sign in?");
    const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                 { enable ? L"Enable" : L"Disable", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    const ActionResult res = startup_set_enabled(entry, enable);
    set_status(res.ok ? ((enable ? L"Enabled " : L"Disabled ") + shown + L".")
                      : (res.message.empty() ? L"Could not change the startup entry." : res.message));
    refresh_startup();
}

void MainWindow::do_cleaner_open()
{
    const ActionResult res = cleaner_open();
    set_status(res.ok ? L"Opening LightCleaner\u2026"
                      : (res.message.empty() ? L"Could not open LightCleaner." : res.message));
    refresh_cleaner();
}

void MainWindow::do_cleaner_boost()
{
    const ActionResult res = cleaner_boost();
    if (res.ok) {
        boost_pending_ = true;
        boost_seen_busy_ = false;
        boost_request_tick_ = GetTickCount64();
    } else {
        boost_pending_ = false;
        boost_seen_busy_ = false;
    }
    set_status(res.ok ? L"Asked LightCleaner to boost this PC\u2026"
                      : (res.message.empty() ? L"Could not reach LightCleaner." : res.message));
    refresh_cleaner();
}

void MainWindow::do_cleaner_analyze()
{
    const ActionResult res = cleaner_analyze();
    set_status(res.ok ? L"Asked LightCleaner to analyze junk files\u2026"
                      : (res.message.empty() ? L"Could not reach LightCleaner." : res.message));
    refresh_cleaner();
}

void MainWindow::do_cleaner_show()
{
    const ActionResult res = cleaner_show();
    set_status(res.ok ? L"Opening LightCleaner\u2026"
                      : (res.message.empty() ? L"Could not reach LightCleaner." : res.message));
    refresh_cleaner();
}

void MainWindow::do_taskmgr_replace(bool enable)
{
    const std::wstring self = exe_path();
    const TaskMgrReplaceInfo before = taskmgr_replace_query(self);
    if (before.state == TaskMgrReplaceState::Conflict) {
        const std::wstring detail =
            before.detail.empty() ? L"Another app currently owns the Task Manager entry." : before.detail;
        set_status(detail);
        dialog_message(hwnd_, theme_, dpi_, L"Task Manager entry in use", detail, { L"OK" }, 0, 0);
        refresh_taskmgr_replace();
        return;
    }
    if (before.state == TaskMgrReplaceState::Error) {
        const std::wstring detail =
            before.detail.empty() ? L"Could not read the Task Manager entry." : before.detail;
        set_status(detail);
        dialog_message(hwnd_, theme_, dpi_, L"Task Manager entry", detail, { L"OK" }, 0, 0);
        refresh_taskmgr_replace();
        return;
    }
    const ActionResult res = enable ? taskmgr_replace_enable(self) : taskmgr_replace_disable(self);
    if (res.ok) {
        if (enable && res.message == L"already enabled")
            set_status(L"Task Manager already opens LightTaskMgr.");
        else
            set_status(res.message.empty() ? (enable ? L"Task Manager opens LightTaskMgr."
                                                     : L"Task Manager still opens Windows Task Manager.")
                                           : res.message);
    } else {
        set_status(res.message.empty() ? L"Could not change the Task Manager entry." : res.message);
    }
    refresh_taskmgr_replace();
}

void MainWindow::refresh_taskmgr_replace()
{
    taskmgr_replace_ = taskmgr_replace_query(exe_path());
}

void MainWindow::refresh_autostart()
{
    settings_view_.autostart_enabled = task_autostart_is_enabled();
}

void MainWindow::do_autostart_toggle()
{
    const bool target = !settings_view_.autostart_enabled;
    std::wstring err;
    if (task_autostart_set_enabled(target, exe_path(), err))
        set_status(target ? L"Start with Windows enabled (LightTaskMgr starts minimized in the tray)."
                          : L"Start with Windows disabled.");
    else
        set_status(err.empty() ? L"Could not change Start with Windows." : err);
    refresh_autostart();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::refresh_shortcuts()
{
    const ShortcutState st = shortcuts_query();
    settings_view_.desktop_shortcut_enabled = st.desktop;
    settings_view_.start_menu_shortcut_enabled = st.start_menu;
}

void MainWindow::do_shortcut_toggle(bool desktop)
{
    const bool target = desktop ? !settings_view_.desktop_shortcut_enabled
                                : !settings_view_.start_menu_shortcut_enabled;
    std::wstring err;
    const bool ok = desktop ? shortcuts_set_desktop(target, exe_path(), err)
                            : shortcuts_set_start_menu(target, exe_path(), err);
    const wchar_t* name = desktop ? L"Desktop shortcut" : L"Start Menu shortcut";
    if (ok)
        set_status(std::wstring(name) + (target ? L" created." : L" removed."));
    else
        set_status(err.empty() ? std::wstring(L"Could not change the ") + name + L"." : err);
    refresh_shortcuts();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::refresh_shell_integration()
{
    const ShellIntegrationState st = shell_integration_query(exe_path());
    settings_view_.shell_integration_enabled = st.enabled;
}

void MainWindow::do_shell_integration_toggle()
{
    if (shell_toggle_busy_)
        return;
    const bool target = !settings_view_.shell_integration_enabled;
    const std::wstring exe = exe_path();
    if (!hwnd_) {
        // Windowless harness/test seam: synchronous, no message loop.
        std::wstring err;
        const bool ok = shell_integration_set_enabled(target, exe, err);
        if (ok)
            set_status(target ? L"Explorer integration enabled. Restart Explorer to refresh the menu."
                              : L"Explorer integration disabled.");
        else
            set_status(err.empty() ? L"Could not change Explorer integration." : err);
        refresh_shell_integration();
        return;
    }
    // Sparse-package registration runs hidden PowerShell (can take seconds):
    // keep the UI responsive and settle through WM_APP_SHELL_TOGGLE.
    shell_toggle_busy_ = true;
    set_status(target ? L"Enabling Explorer integration\u2026"
                      : L"Disabling Explorer integration\u2026");
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
    const HWND hwnd = hwnd_;
    std::thread([hwnd, target, exe]() {
        std::wstring err;
        const bool ok = shell_integration_set_enabled(target, exe, err);
        auto* msg = new ShellToggleMessage{ ok, target, std::move(err) };
        if (!hwnd || !PostMessageW(hwnd, MainWindow::WM_APP_SHELL_TOGGLE, 0,
                                   reinterpret_cast<LPARAM>(msg)))
            delete msg;
    }).detach();
}

void MainWindow::refresh_services()
{
    // Live window: enumerate off the UI thread; harness (no window): sync.
    if (hwnd_) {
        request_services_refresh();
        return;
    }
    services_ = platform::enumerate_services();
    services_loaded_ = true;
}

void MainWindow::refresh_startup()
{
    if (hwnd_) {
        request_startup_refresh();
        return;
    }
    startup_ = enumerate_startup_entries();
    startup_loaded_ = true;
}

void MainWindow::refresh_users()
{
    user_sessions_ = enumerate_user_sessions(snapshot_);
}

void MainWindow::refresh_cleaner()
{
    const std::wstring before = cleaner_pill_label();
    cleaner_ = cleaner_detect();
    cleaner_known_ = true;
    if (boost_pending_) {
        const ULONGLONG now = GetTickCount64();
        if (!cleaner_.installed || !cleaner_.running || !cleaner_.link_fresh) {
            // Boost fell back to launching LightCleaner (or it exited): the
            // pending boost state no longer applies; the normal Open/Starting
            // state takes over until LightCleaner publishes again.
            boost_pending_ = false;
            boost_seen_busy_ = false;
        } else if (cleaner_.busy) {
            boost_seen_busy_ = true;
        } else if (boost_seen_busy_ || now - boost_request_tick_ > 6000) {
            boost_pending_ = false;
            boost_seen_busy_ = false;
        }
    }
    if (cleaner_pill_label() != before && hwnd_)
        relayout();
}

void MainWindow::delete_history()
{
    const std::wstring message =
        L"Delete all usage history recorded by LightTaskMgr?\n\n"
        L"This only clears the usage stats LightTaskMgr saved on this PC and cannot be undone.";
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Delete usage history", message,
                                 { L"Delete history", L"Cancel" }, 0, 1);
    if (r != 0)
        return;
    history_.clear();
    history_.shrink_to_fit();
    history_dirty_ = true;
    flush_history();
    set_status(L"Usage history deleted.");
}

// ------------------------------------------------------- batch + new actions

namespace {

std::wstring action_process_name(const core::Snapshot& snap, uint32_t pid)
{
    const core::ProcessInfo* p = core::find_process(snap, pid);
    if (!p)
        return L"PID " + std::to_wstring(pid);
    return p->name.empty() ? (p->display_name.empty() ? (L"PID " + std::to_wstring(pid)) : p->display_name)
                           : p->name;
}

std::vector<core::ProcessIdentity> filter_actionable_ids(const core::Snapshot& snap,
                                                         const std::vector<core::ProcessIdentity>& ids, bool& stale)
{
    std::vector<core::ProcessIdentity> out;
    for (const core::ProcessIdentity& id : ids) {
        if (id.pid == 0)
            continue;
        const core::ProcessInfo* p = core::find_process_identity(snap, id);
        if (!p) {
            stale = true;
            continue;
        }
        if (core::is_protected_process(*p) || action_is_protected(id.pid, p->name))
            continue;
        bool dup = false;
        for (const core::ProcessIdentity& existing : out)
            if (existing.pid == id.pid)
                dup = true;
        if (!dup)
            out.push_back(id);
    }
    return out;
}

bool all_targets_current(const core::Snapshot& snap, const std::vector<core::ProcessIdentity>& ids)
{
    for (const core::ProcessIdentity& id : ids)
        if (!core::find_process_identity(snap, id))
            return false;
    return true;
}

std::vector<core::ProcessIdentity> identities_from_pids(const core::Snapshot& snap, const std::vector<uint32_t>& pids)
{
    std::vector<core::ProcessIdentity> out;
    for (uint32_t pid : pids) {
        const core::ProcessInfo* p = core::find_process(snap, pid);
        out.push_back(core::ProcessIdentity{ pid, p ? p->start_time_ms : 0 });
    }
    return out;
}

} // namespace

void MainWindow::do_end_many_ids(const std::vector<core::ProcessIdentity>& ids, bool tree,
                                 const std::wstring& group_label)
{
    bool stale = false;
    const std::vector<core::ProcessIdentity> allowed = filter_actionable_ids(snapshot_, ids, stale);
    if (stale) {
        set_status(kTargetChanged);
        return;
    }
    if (allowed.empty()) {
        set_status(L"Protected system processes cannot be ended.");
        return;
    }
    if (allowed.size() == 1 && group_label.empty()) {
        const core::ProcessInfo* p = core::find_process_identity(snapshot_, allowed[0]);
        const std::wstring label = p && !p->display_name.empty() ? p->display_name
                                                                  : action_process_name(snapshot_, allowed[0].pid);
        do_end_task_id(allowed[0], label, tree);
        return;
    }
    if (allowed.size() == 1) {
        const core::ProcessInfo* p = core::find_process_identity(snapshot_, allowed[0]);
        const std::wstring label = p && !p->display_name.empty() ? p->display_name : group_label;
        do_end_task_id(allowed[0], label, tree);
        return;
    }
    std::wstring title;
    std::wstring message;
    std::wstring confirm_label;
    if (tree) {
        size_t total = 0;
        for (const core::ProcessIdentity& id : allowed)
            total += static_cast<size_t>(std::max(1, core::process_tree_count(snapshot_, id.pid)));
        title = L"End process tree";
        confirm_label = L"End trees";
        message = L"End the process trees of " + std::to_wstring(allowed.size()) + L" selected processes?\n\n" +
                  L"This will end up to " + std::to_wstring(total) +
                  L" processes (selected processes and their children). Unsaved data will be lost.";
    } else if (!group_label.empty()) {
        title = L"End tasks";
        confirm_label = L"End tasks";
        message = L"End all " + std::to_wstring(allowed.size()) + L" processes in \u201C" + group_label +
                  L"\u201D?\n\nUnsaved data in this app will be lost.";
    } else {
        title = L"End tasks";
        confirm_label = L"End tasks";
        message = L"End " + std::to_wstring(allowed.size()) + L" selected processes?\n\nUnsaved data in these apps will be lost.";
    }
    if (settings_.confirm_end_task) {
        const int r = dialog_message(hwnd_, theme_, dpi_, title, message, { confirm_label, L"Cancel" }, 0, 1);
        if (r != 0)
            return;
    }
    if (!all_targets_current(snapshot_, allowed)) {
        set_status(kTargetChanged);
        return;
    }
    size_t ok = 0, failed = 0;
    std::wstring first_error;
    for (const core::ProcessIdentity& id : allowed) {
        const ActionResult res = action_terminate(id.pid, tree, id.start_time_ms);
        if (res.ok) {
            ++ok;
        } else {
            ++failed;
            if (first_error.empty())
                first_error = res.message.empty() ? L"Access denied" : res.message;
        }
    }
    if (ok == 0) {
        set_status(first_error.empty() ? L"Could not end the selected processes." : first_error);
        return;
    }
    std::wstring msg = L"Ended " + std::to_wstring(ok) + (ok == 1 ? L" process." : L" processes.");
    if (failed > 0)
        msg += L" " + std::to_wstring(failed) + L" could not be ended (" + first_error + L").";
    set_status(msg);
    if (hwnd_)
        sample_now();
}

void MainWindow::do_efficiency_many_ids(const std::vector<core::ProcessIdentity>& ids, bool enable)
{
    bool stale = false;
    const std::vector<core::ProcessIdentity> allowed = filter_actionable_ids(snapshot_, ids, stale);
    if (stale) {
        set_status(kTargetChanged);
        return;
    }
    if (allowed.empty()) {
        set_status(L"Protected system processes cannot be changed.");
        return;
    }
    if (allowed.size() == 1) {
        do_efficiency_id(allowed[0], enable);
        return;
    }
    const std::wstring title = enable ? L"Enable efficiency mode" : L"Disable efficiency mode";
    const std::wstring message =
        enable ? (L"Put " + std::to_wstring(allowed.size()) +
                  L" selected processes into efficiency mode?\n\nWindows lowers their priority and throttles background CPU usage.")
               : (L"Take " + std::to_wstring(allowed.size()) +
                  L" selected processes out of efficiency mode?\n\nThey will run at normal priority again.");
    const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                 { enable ? L"Enable" : L"Disable", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!all_targets_current(snapshot_, allowed)) {
        set_status(kTargetChanged);
        return;
    }
    size_t ok = 0, failed = 0;
    for (const core::ProcessIdentity& id : allowed) {
        const ActionResult res = action_set_efficiency(id.pid, enable, id.start_time_ms);
        if (res.ok)
            ++ok;
        else
            ++failed;
    }
    if (ok == 0)
        set_status(L"Could not change efficiency mode for the selected processes.");
    else {
        std::wstring msg = std::wstring(enable ? L"Efficiency mode enabled for " : L"Efficiency mode disabled for ") +
                           std::to_wstring(ok) + (ok == 1 ? L" process." : L" processes.");
        if (failed > 0)
            msg += L" " + std::to_wstring(failed) + L" could not be changed.";
        set_status(msg);
    }
    if (ok > 0 && hwnd_)
        sample_now();
}

void MainWindow::do_suspend_many_ids(const std::vector<core::ProcessIdentity>& ids, bool suspend)
{
    bool stale = false;
    const std::vector<core::ProcessIdentity> allowed = filter_actionable_ids(snapshot_, ids, stale);
    if (stale) {
        set_status(kTargetChanged);
        return;
    }
    if (allowed.empty()) {
        set_status(L"Protected system processes cannot be changed.");
        return;
    }
    if (allowed.size() == 1) {
        do_suspend_id(allowed[0], suspend);
        return;
    }
    const std::wstring title = suspend ? L"Suspend processes" : L"Resume processes";
    const std::wstring message =
        suspend ? (L"Suspend " + std::to_wstring(allowed.size()) + L" selected processes?\n\nTheir threads stop running until you resume them.")
                : (L"Resume " + std::to_wstring(allowed.size()) + L" selected processes?\n\nTheir threads continue running.");
    const int r = dialog_message(hwnd_, theme_, dpi_, title, message,
                                 { suspend ? L"Suspend" : L"Resume", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!all_targets_current(snapshot_, allowed)) {
        set_status(kTargetChanged);
        return;
    }
    size_t ok = 0, failed = 0;
    for (const core::ProcessIdentity& id : allowed) {
        const ActionResult res = action_suspend(id.pid, suspend, id.start_time_ms);
        if (res.ok)
            ++ok;
        else
            ++failed;
    }
    if (ok == 0)
        set_status(L"Could not change the state of the selected processes.");
    else {
        std::wstring msg = std::wstring(suspend ? L"Suspended " : L"Resumed ") + std::to_wstring(ok) +
                           (ok == 1 ? L" process." : L" processes.");
        if (failed > 0)
            msg += L" " + std::to_wstring(failed) + L" could not be changed.";
        set_status(msg);
    }
    if (ok > 0 && hwnd_)
        sample_now();
}

void MainWindow::do_priority_many_ids(const std::vector<core::ProcessIdentity>& ids, uint32_t cls)
{
    bool stale = false;
    const std::vector<core::ProcessIdentity> allowed = filter_actionable_ids(snapshot_, ids, stale);
    if (stale) {
        set_status(kTargetChanged);
        return;
    }
    if (allowed.empty()) {
        set_status(L"Protected system processes cannot be changed.");
        return;
    }
    if (allowed.size() == 1) {
        do_priority_id(allowed[0], cls);
        return;
    }
    const std::wstring label = priority_label(cls);
    const std::wstring message = L"Set the priority of " + std::to_wstring(allowed.size()) + L" selected processes to " +
                                 label + L"?";
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Set priority", message,
                                 { L"Change priority", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!all_targets_current(snapshot_, allowed)) {
        set_status(kTargetChanged);
        return;
    }
    size_t ok = 0, failed = 0;
    for (const core::ProcessIdentity& id : allowed) {
        const ActionResult res = action_set_priority(id.pid, cls, id.start_time_ms);
        if (res.ok)
            ++ok;
        else
            ++failed;
    }
    if (ok == 0)
        set_status(L"Could not change the priority of the selected processes.");
    else {
        std::wstring msg = L"Priority of " + std::to_wstring(ok) + (ok == 1 ? L" process" : L" processes") + L" set to " +
                           label + L".";
        if (failed > 0)
            msg += L" " + std::to_wstring(failed) + L" could not be changed.";
        set_status(msg);
    }
    if (ok > 0 && hwnd_)
        sample_now();
}

void MainWindow::do_end_many(const std::vector<uint32_t>& pids, bool tree)
{
    do_end_many_ids(identities_from_pids(snapshot_, pids), tree);
}

void MainWindow::do_efficiency_many(const std::vector<uint32_t>& pids, bool enable)
{
    do_efficiency_many_ids(identities_from_pids(snapshot_, pids), enable);
}

void MainWindow::do_suspend_many(const std::vector<uint32_t>& pids, bool suspend)
{
    do_suspend_many_ids(identities_from_pids(snapshot_, pids), suspend);
}

void MainWindow::do_priority_many(const std::vector<uint32_t>& pids, uint32_t cls)
{
    do_priority_many_ids(identities_from_pids(snapshot_, pids), cls);
}

void MainWindow::do_restart_process_id(core::ProcessIdentity target, const std::wstring& name, const std::wstring& path)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    if (target.pid == 0 || core::is_protected_process(*p) || action_is_protected(target.pid, p->name)) {
        set_status(L"This is a protected system process and cannot be restarted.");
        return;
    }
    const std::wstring shown = name.empty() ? (L"PID " + std::to_wstring(target.pid)) : name;
    const std::wstring message = L"Restart \u201C" + shown +
                                 L"\u201D?\n\nThe process will be ended and started again; unsaved data will be lost.";
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Restart process", message,
                                 { L"Restart", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_restart_process(target.pid, path, target.start_time_ms);
    set_status(res.ok ? (L"Restarted " + shown + L".") : (res.message.empty() ? L"Could not restart the process." : res.message));
    if (res.ok && hwnd_)
        sample_now();
}

void MainWindow::do_restart_process(uint32_t pid, const std::wstring& name, const std::wstring& path)
{
    do_restart_process_id(identity_current(snapshot_, pid), name, path);
}

void MainWindow::do_bring_to_front_id(core::ProcessIdentity target)
{
    if (target.pid == 0)
        return;
    if (!target_current(snapshot_, target)) {
        set_status(kTargetChanged);
        return;
    }
    const ActionResult res = action_bring_to_front(target.pid, target.start_time_ms);
    set_status(res.message.empty() ? (res.ok ? L"Brought window to the front." : L"Could not bring the window to the front.")
                                    : res.message);
}

void MainWindow::do_bring_to_front(uint32_t pid)
{
    do_bring_to_front_id(identity_current(snapshot_, pid));
}

void MainWindow::do_add_rule_for_process_id(core::ProcessIdentity target)
{
    const core::ProcessInfo* p = target_current(snapshot_, target);
    if (!p) {
        set_status(kTargetChanged);
        return;
    }
    const std::wstring pattern = p->name.empty() ? p->display_name : p->name;
    if (pattern.empty()) {
        set_status(L"This process has no executable name to match.");
        return;
    }
    rules_open_new(pattern, false);
    if (page_ != PageRules)
        switch_page(PageRules);
    set_status(L"Editing a new rule for " + pattern + L".");
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::do_add_rule_for_process(uint32_t pid)
{
    do_add_rule_for_process_id(identity_current(snapshot_, pid));
}

void MainWindow::do_show_in_processes(uint32_t pid)
{
    clear_search_filter();
    if (page_ != PageProcesses)
        switch_page(PageProcesses);
    reveal_process_pid(pid);
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::do_open_finder()
{
    if (page_ != PageFinder)
        switch_page(PageFinder);
    finder_view_.path_focused = true;
    finder_view_.path_edit.active = true;
    finder_view_.path_edit.select_all_text();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::open_unlocker_window(const std::wstring& path, const std::wstring& action)
{
    open_unlocker_window(std::vector<std::wstring>{ path }, action);
}

void MainWindow::open_unlocker_window(const std::vector<std::wstring>& paths, const std::wstring& action)
{
    std::vector<std::wstring> display_paths;
    for (const std::wstring& raw : paths) {
        const std::wstring display = core::file_lock_display_path(raw);
        if (display.empty())
            continue;
        bool duplicate = false;
        for (const std::wstring& existing : display_paths) {
            if (core::file_lock_paths_equal(existing, display)) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate)
            display_paths.push_back(display);
    }
    if (display_paths.empty())
        return;
    auto open_cb = [this](uint32_t pid, const std::wstring&) {
        if (core::find_process(snapshot_, pid)) {
            do_show_in_processes(pid);
        } else {
            if (page_ != PageDetails)
                switch_page(PageDetails);
            details_view_.selected_pid = pid;
            details_view_.selected_start_ms = 0;
            open_show();
        }
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    };
    show_unlocker_window(instance_, hwnd_, theme_, fonts_, dpi_, icon_big_, display_paths, action, open_cb);
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::open_locked_path(const std::wstring& path)
{
    open_locked_paths(std::vector<std::wstring>{ path });
}

void MainWindow::open_locked_paths(const std::vector<std::wstring>& paths)
{
    if (paths.empty())
        return;
    open_show();
    do_open_finder();
    if (paths.size() == 1) {
        finder_set_path(paths.front());
        finder_start_scan();
    } else {
        finder_start_batch(paths, true);
    }
}

void MainWindow::run_direct_shell_action(const std::vector<std::wstring>& paths, const std::wstring& action)
{
    if (paths.empty())
        return;
    const HWND hwnd = hwnd_;
    const bool kill = _wcsicmp(action.c_str(), L"kill") == 0;
    const std::wstring title = kill ? std::wstring(L"End locking processes") : std::wstring(L"Delete");
    std::thread([paths, kill, hwnd, title]() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const ActionResult res = kill ? shell_action_kill(paths) : shell_action_delete(paths);
        if (SUCCEEDED(hr))
            CoUninitialize();
        auto* msg = new DirectActionMessage{ res.ok, res.message, title };
        if (!hwnd || !PostMessageW(hwnd, MainWindow::WM_APP_DIRECT_ACTION, 0, reinterpret_cast<LPARAM>(msg)))
            delete msg;
    }).detach();
}

void MainWindow::queue_shell_request(const std::wstring& kind, const std::wstring& action, const std::wstring& path)
{
    pending_shell_kind_ = kind;
    pending_shell_action_ = action;
    pending_shell_path_ = path;
}

void MainWindow::apply_pending_shell_request()
{
    if (pending_shell_kind_.empty() || pending_shell_path_.empty())
        return;
    const std::wstring kind = pending_shell_kind_;
    const std::wstring action = pending_shell_action_;
    const std::wstring path = pending_shell_path_;
    pending_shell_kind_.clear();
    pending_shell_action_.clear();
    pending_shell_path_.clear();
    const std::vector<std::wstring> paths = core::file_lock_split_paths(path);
    if (paths.empty())
        return;
    if (kind == L"unlocker" && (_wcsicmp(action.c_str(), L"delete") == 0 || _wcsicmp(action.c_str(), L"kill") == 0)) {
        run_direct_shell_action(paths, action);
        return;
    }
    if (kind == L"unlocker")
        open_unlocker_window(paths, action);
    else if (kind == L"locked")
        open_locked_paths(paths);
}

void MainWindow::do_probalance_exclude(uint32_t pid)
{
    const std::wstring name = probalance_notice_pid_ == pid && !probalance_notice_.empty() ? action_process_name(snapshot_, pid)
                                                                                       : action_process_name(snapshot_, pid);
    const std::vector<core::ProBalanceAction> restore = probalance_.exclude(pid);
    bool restored = false;
    for (const core::ProBalanceAction& a : restore) {
        if (action_set_priority(a.pid, a.priority_class).ok)
            restored = true;
    }
    if (probalance_notice_pid_ == pid) {
        probalance_notice_.clear();
        probalance_notice_pid_ = 0;
    }
    set_status(L"Excluded " + name + L" from ProBalance" + (restored ? L"; priority restored." : L"."));
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::automation_tick(uint64_t now_ms, uint32_t foreground_pid)
{
    if (ltm_dev_mode())
        return;
    // 1) Persistent rules + watchdogs.
    const std::vector<core::RuleAction> rule_actions = rule_engine_.tick(now_ms, snapshot_, settings_.rules);
    for (const core::RuleAction& a : rule_actions) {
        ActionResult res;
        switch (a.kind) {
        case core::RuleActionKind::SetPriority:
        case core::RuleActionKind::WatchdogLowerPriority:
            res = action_set_priority(a.pid, a.priority_class);
            break;
        case core::RuleActionKind::SetAffinity:
            res = action_set_affinity(a.pid, a.affinity_mask);
            break;
        case core::RuleActionKind::Efficiency:
        case core::RuleActionKind::WatchdogEfficiency:
            res = action_set_efficiency(a.pid, a.efficiency_enable);
            break;
        case core::RuleActionKind::WatchdogSmartTrim:
            res = action_smart_trim(a.pid);
            break;
        }
        rule_engine_.on_result(a, res.ok);
    }
    const std::wstring rule_notice = rule_engine_.take_notice();
    if (!rule_notice.empty())
        set_status(rule_notice);

    // 2) ProBalance (temporary priority only; restores when load drops).
    probalance_cfg_.system_threshold = static_cast<double>(
        std::max(core::kProbalanceThresholdMin, std::min(core::kProbalanceThresholdMax, settings_.probalance_threshold)));
    const std::vector<core::ProBalanceAction> pb =
        probalance_.tick(now_ms, snapshot_, perf_data_.cpu_percent, foreground_pid, GetCurrentProcessId(),
                         probalance_cfg_, settings_.probalance_enabled);
    for (const core::ProBalanceAction& a : pb) {
        const ActionResult res = action_set_priority(a.pid, a.priority_class);
        if (a.kind == core::ProBalanceActionKind::LowerPriority) {
            if (!res.ok) {
                probalance_.drop(a.pid);
                continue;
            }
            if (probalance_notice_.empty() ||
                (probalance_notice_pid_ != 0 && !probalance_.is_restrained(probalance_notice_pid_))) {
                probalance_notice_pid_ = a.pid;
                probalance_notice_ = L"ProBalance lowered " + a.name + L" to Below normal while CPU is busy.";
            }
        } else {
            if (probalance_notice_pid_ == a.pid) {
                probalance_notice_.clear();
                probalance_notice_pid_ = 0;
            }
        }
    }
    if (probalance_notice_pid_ != 0 && !probalance_.is_restrained(probalance_notice_pid_)) {
        probalance_notice_.clear();
        probalance_notice_pid_ = 0;
    }
}

void MainWindow::apply_probalance_restore_on_exit()
{
    const std::vector<core::ProBalanceAction> restore = probalance_.restore_all();
    for (const core::ProBalanceAction& a : restore)
        action_set_priority(a.pid, a.priority_class);
}
