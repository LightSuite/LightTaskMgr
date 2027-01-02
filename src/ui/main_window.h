#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../core/alerts.h"
#include "../core/file_lock.h"
#include "../core/history.h"
#include "../core/probalance.h"
#include "../core/process_model.h"
#include "../core/process_tree.h"
#include "../core/rule_engine.h"
#include "../core/rules.h"
#include "../core/settings.h"
#include "../platform/cleaner_bridge.h"
#include "../platform/file_lock.h"
#include "../platform/performance.h"
#include "../platform/process_icons.h"
#include "../platform/sampler.h"
#include "../platform/services.h"
#include "../platform/startup.h"
#include "../platform/taskmgr_replace.h"
#include "../platform/update.h"
#include "../platform/users.h"
#include "caret_blink.h"
#include "cleaner_view.h"
#include "details_view.h"
#include "dialogs.h"
#include "finder_view.h"
#include "gfx.h"
#include "history_view.h"
#include "performance_view.h"
#include "processes_view.h"
#include "rules_view.h"
#include "services_view.h"
#include "settings_view.h"
#include "startup_view.h"
#include "text.h"
#include "theme.h"
#include "tray.h"
#include "ui_style.h"
#include "users_view.h"
#include "widgets.h"

enum class ButtonKind { Neutral, Accent, Link, Danger, Ghost };
enum class CleanerPillAction { None, Open, Boost };

// Shell/CLI handoff payload delivered through WM_COPYDATA to the running
// elevated main window. Plain fixed-size UTF-16 POD so both the app and the
// Explorer shell extension (phase 2) can build it without shared runtime code.
namespace shell_request {
inline constexpr wchar_t kCopyDataId[] = L"LightTaskMgr.ShellRequest";
struct Payload {
    wchar_t id[48];     // kCopyDataId
    wchar_t kind[16];   // "unlocker" | "locked"
    wchar_t action[16]; // "delete" | "kill" | ""
    wchar_t path[16384]; // newline-separated paths (single path = one line)
};

inline void copy_field(wchar_t* dst, size_t cap, const std::wstring& src)
{
    if (!dst || cap == 0)
        return;
    size_t n = src.size();
    if (n >= cap)
        n = cap - 1;
    for (size_t i = 0; i < n; ++i)
        dst[i] = src[i];
    dst[n] = L'\0';
}

inline Payload make_payload(const std::wstring& kind, const std::wstring& action, const std::wstring& path)
{
    Payload p{};
    copy_field(p.id, sizeof(p.id) / sizeof(p.id[0]), kCopyDataId);
    copy_field(p.kind, sizeof(p.kind) / sizeof(p.kind[0]), kind);
    copy_field(p.action, sizeof(p.action) / sizeof(p.action[0]), action);
    copy_field(p.path, sizeof(p.path) / sizeof(p.path[0]), path);
    return p;
}

inline std::wstring field_string(const wchar_t* field, size_t cap)
{
    if (!field || cap == 0)
        return std::wstring();
    size_t n = 0;
    while (n < cap && field[n] != L'\0')
        ++n;
    return std::wstring(field, field + n);
}
} // namespace shell_request

// Service page actions passed to MainWindow::do_service_action().
enum class ServiceAction { Start = 0, Stop = 1, Restart = 2, OpenConsole = 3 };

class MainWindow {
public:
    // Runtime class name: distinct in DEV mode so a DEV instance can coexist
    // with the installed app (single-instance lookup by class).
    static const wchar_t* class_name();
    static std::wstring window_title();
    static constexpr UINT WM_APP_SHOW = WM_APP + 20;
    static constexpr UINT WM_APP_QUIT = WM_APP + 21;
    static constexpr UINT WM_APP_UPDATE = WM_APP + 22;
    static constexpr UINT WM_APP_FINDER = WM_APP + 23;
    static constexpr UINT WM_APP_ICONS = platform::kProcessIconReadyMessage;
    static constexpr UINT WM_APP_DEFERRED_INIT = WM_APP + 25;
    static constexpr UINT WM_APP_PERF = WM_APP + 26;
    static constexpr UINT WM_APP_SYSINFO = WM_APP + 27;
    static constexpr UINT WM_APP_SHELL_REQUEST = WM_APP + 28;
    static constexpr UINT WM_APP_DIRECT_ACTION = WM_APP + 29;
    static constexpr UINT WM_APP_SHELL_TOGGLE = WM_APP + 30;

    struct FinderMessage {
        FileLockScanResult result;
        uint64_t seq = 0;
        std::wstring path;
    };
    struct DirectActionMessage {
        bool ok = false;
        std::wstring message;
        std::wstring title;
    };
    struct ShellToggleMessage {
        bool ok = false;
        bool target = false;
        std::wstring error;
    };
    struct SysInfoMessage {
        uint64_t services_seq = 0;
        uint64_t startup_seq = 0;
        bool has_services = false;
        bool has_startup = false;
        std::vector<platform::ServiceEntry> services;
        std::vector<StartupEntry> startup;
    };

    enum class UpdateUiState { Idle, Checking, Available, Downloading, Installing, UpToDate, Error };
    struct UpdateMessage {
        int kind = 0; // 1 = check finished, 2 = download/install finished
        bool ok = false;
        bool installing = false;
        UpdateCheckResult info;
        std::wstring error;
    };

    enum Page {
        PageProcesses = 0,
        PagePerformance,
        PageHistory,
        PageStartup,
        PageUsers,
        PageDetails,
        PageServices,
        PageCleaner,
        PageSettings,
        PageRules,
        PageFinder,
        PageCount
    };
    enum FocusField { FocusNone = 0, FocusSearch };
    enum TimerId {
        TimerTick = 1,
        TimerStatus = 2,
        TimerTrayClick = 4,
        TimerCaret = 5,
        TimerTrim = 6
    };
    static constexpr UINT_PTR kTickMs = 250;

    bool create(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error);
    void destroy();
    HWND hwnd() const { return hwnd_; }
    void open_show(); // second-instance activation

    int s(int logical) const { return MulDiv(logical, dpi_, 96); }
    int scale(int logical) const { return s(logical); }

    // Shared geometry (logical px, scaled by s()):
    //   sidebar 204 wide; nav items start at y=84, pitch 40, height 36.
    //   header: title (10..36) + subtitle (36..54); search + cleaner pill on
    //   the right; content (page viewport) from y=64 to H-30; status strip 26.
    struct Layout {
        RECT sidebar{};
        RECT content{};     // page viewport
        RECT page_area{};   // alias of content
        RECT title{};
        RECT subtitle{};
        RECT header{};
        RECT search{};
        RECT cleaner_pill{};
        RECT footer{};      // status strip
        bool search_visible = false;
    };

    // ---- window plumbing (main_window.cpp)
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);
    bool on_create(HINSTANCE instance);
    void on_destroy();
    void on_paint(HDC dc, const RECT* dirty = nullptr);
    void on_size();
    void on_dpi_changed(int new_dpi, const RECT* suggested);
    void sync_ui_scale(const RECT* suggested, bool recenter);
    void on_theme_changed();
    void on_mouse_move(POINT pt);
    bool on_setcursor(); // true when a page custom cursor (column resize) is active
    void on_lbutton_down(POINT pt);
    bool on_lbutton_dblclk(POINT pt);
    void on_lbutton_up(POINT pt);
    void on_rbutton_up(POINT pt);
    void on_mouse_wheel(int delta, POINT pt);
    void on_mouse_leave();
    void on_key_down(UINT vk);
    void on_char(wchar_t ch);
    void on_timer(UINT_PTR id);
    void on_tray_event();
    void show_tray_menu(POINT screen_pt);
    void show_tray_quick_panel();

    void rebuild_fonts();
    void update_icons();
    void relayout();
    void switch_page(int page);
    void apply_theme_mode(int theme_mode);
    void set_status(const std::wstring& text, bool sticky = false);
    void load_settings();
    void persist_settings();
    void apply_always_on_top();
    void set_always_on_top(bool on);
    void trim_working_set();
    bool trim_busy() const;
    void compact_idle_buffers();
    void note_user_activity();
    void sample_now();
    void publish_link_state();
    void flush_history();
    void sync_tray_visibility();
    void clear_search_filter();
    // Deferred startup work (runs after the window is shown and first painted).
    void run_deferred_init();
    bool interactive_visible() const;
    void sync_presence();
    // Asynchronous performance sampling (worker thread owns PDH/GPU counters),
    // active only while a page or the quick panel actually displays perf data.
    void start_perf_worker();
    void stop_perf_worker();
    void perf_worker_main();
    void apply_perf_result();
    void request_perf_refresh();
    void park_perf();
    void update_perf_activity();
    // Asynchronous services/startup enumeration (worker thread keeps the UI free).
    void start_sysinfo_worker();
    void stop_sysinfo_worker();
    void sysinfo_worker_main();
    void request_services_refresh();
    void request_startup_refresh();
    void apply_sysinfo_message(std::unique_ptr<SysInfoMessage> msg);
    RECT nav_item_rect(int index) const;
    RECT nav_pill_rect(int index) const; // 3x16 accent pill, left + vertically centered
    bool page_uses_search(int page) const;
    std::wstring cleaner_pill_label() const;
    std::wstring cleaner_pill_state() const;
    bool cleaner_pill_busy() const;
    // Single source of truth for the header pill: label and click action are
    // both derived from the same LightCleaner state ("Boost" -> boost command,
    // "Open"/"Starting" -> open/show, busy/Boosting -> disabled None).
    CleanerPillAction cleaner_pill_action() const;
    void draw_frame(Canvas& c);
    void draw_sidebar(Canvas& c);
    void draw_header(Canvas& c);
    void draw_status_strip(Canvas& c);

    // ---- generic painters used by all page views
    void paint_btn(Canvas& c, RECT r, const std::wstring& label, ButtonKind kind, bool hovered,
                   bool disabled = false, bool pressed = false, bool focused = false);
    void paint_check(Canvas& c, RECT box, bool checked, bool tri_mid = false, bool disabled = false,
                     bool hovered = false);
    void paint_check_row(Canvas& c, RECT row, RECT box, const std::wstring& label, bool checked,
                         bool disabled = false);
    // Win11 toggle switch (40x20 logical) for real on/off settings only;
    // list/multi-select options stay on paint_check/paint_check_row.
    void paint_switch(Canvas& c, RECT box, bool on, bool disabled = false, bool hovered = false,
                      bool pressed = false, bool focused = false);
    void paint_toggle_row(Canvas& c, RECT row, RECT box, const std::wstring& label, bool checked,
                          bool disabled = false);
    int badge_width(Canvas& c, const std::wstring& text) const;
    void paint_badge(Canvas& c, int right_x, int mid_y, const std::wstring& text, COLORREF fg, COLORREF bg,
                     int* left_out = nullptr);
    void paint_segmented(Canvas& c, const std::vector<RECT>& pills, const std::vector<std::wstring>& labels,
                         int active_idx, POINT mouse_pt);
    void paint_empty(Canvas& c, RECT area, const std::wstring& title, const std::wstring& hint);
    void paint_stepper(Canvas& c, RECT minus_r, RECT val_r, RECT plus_r, const std::wstring& value,
                       POINT mouse_pt, bool enabled = true);
    void paint_card(Canvas& c, RECT r, bool hovered = false);
    // Phase-1 placeholder: card filling the page viewport with title + hint.
    void paint_page_stub(Canvas& c, const std::wstring& title, const std::wstring& hint);

    // ---- page accessors (stable contract for every view)
    const core::Snapshot& snapshot() const { return snapshot_; }
    const platform::PerformanceData& perf() const { return perf_data_; }
    const std::vector<platform::ServiceEntry>& services() const { return services_; }
    const std::vector<StartupEntry>& startup_entries() const { return startup_; }
    const std::vector<UserSession>& user_sessions() const { return user_sessions_; }
    const std::vector<core::HistoryEntry>& history_entries() const { return history_; }
    const CleanerInfo& cleaner() const { return cleaner_; }
    const TaskMgrReplaceInfo& taskmgr_replace() const { return taskmgr_replace_; }
    core::Settings& settings() { return settings_; }
    const core::Settings& settings() const { return settings_; }
    const std::wstring& search_text() const { return search_edit_.text; }
    Theme& theme() { return theme_; }
    const Theme& theme() const { return theme_; }
    const UiFonts& fonts() const { return fonts_; }
    int dpi() const { return dpi_; }
    const Layout& layout() const { return lt_; }
    int current_page() const { return page_; }
    std::vector<core::Alert> active_alerts() const { return alerts_.active(); }
    bool mouse_over(RECT r) const { return rect_contains(r, mouse_); }
    POINT mouse_pos() const { return mouse_; }

    // ---- action wrappers (confirmations via themed dialog_*; platform calls)
    // Identity-aware variants carry pid + creation time so reused PIDs and
    // modal message-loop refreshes can never redirect an action.
    void do_end_task_id(core::ProcessIdentity target, const std::wstring& name, bool tree);
    void do_efficiency_id(core::ProcessIdentity target, bool enable);
    void do_suspend_id(core::ProcessIdentity target, bool suspend);
    void do_priority_id(core::ProcessIdentity target, uint32_t cls);
    void do_end_many_ids(const std::vector<core::ProcessIdentity>& ids, bool tree,
                         const std::wstring& group_label = L"");
    void do_efficiency_many_ids(const std::vector<core::ProcessIdentity>& ids, bool enable);
    void do_suspend_many_ids(const std::vector<core::ProcessIdentity>& ids, bool suspend);
    void do_priority_many_ids(const std::vector<core::ProcessIdentity>& ids, uint32_t cls);
    void do_restart_process_id(core::ProcessIdentity target, const std::wstring& name, const std::wstring& path);
    void do_bring_to_front_id(core::ProcessIdentity target);
    void do_add_rule_for_process_id(core::ProcessIdentity target);
    void do_dump_id(core::ProcessIdentity target);
    // Legacy pid-only wrappers (resolve identity from the current snapshot).
    void do_end_task(uint32_t pid, const std::wstring& name, bool tree);
    void do_efficiency(uint32_t pid, bool enable);
    void do_suspend(uint32_t pid, bool suspend);
    void do_priority(uint32_t pid, uint32_t cls);
    // Batch variants: a single PID delegates to the single-item flow above.
    void do_end_many(const std::vector<uint32_t>& pids, bool tree);
    void do_efficiency_many(const std::vector<uint32_t>& pids, bool enable);
    void do_suspend_many(const std::vector<uint32_t>& pids, bool suspend);
    void do_priority_many(const std::vector<uint32_t>& pids, uint32_t cls);
    void do_restart_process(uint32_t pid, const std::wstring& name, const std::wstring& path);
    void do_bring_to_front(uint32_t pid);
    void do_add_rule_for_process(uint32_t pid);
    void do_show_in_processes(uint32_t pid);
    void do_open_finder();
    // Shell/CLI handoff: compact Unlocker window and Locked files page prefill.
    void open_unlocker_window(const std::wstring& path, const std::wstring& action = L"");
    void open_unlocker_window(const std::vector<std::wstring>& paths, const std::wstring& action = L"");
    void open_locked_path(const std::wstring& path);
    void open_locked_paths(const std::vector<std::wstring>& paths);
    void run_direct_shell_action(const std::vector<std::wstring>& paths, const std::wstring& action);
    void queue_shell_request(const std::wstring& kind, const std::wstring& action, const std::wstring& path);
    void apply_pending_shell_request();
    void do_probalance_exclude(uint32_t pid);
    void reveal_process_pid(uint32_t pid);
    // Automation (persistent rules + ProBalance) evaluated on refresh ticks.
    void automation_tick(uint64_t now_ms, uint32_t foreground_pid);
    void apply_probalance_restore_on_exit();
    const std::wstring& automation_notice() const { return probalance_notice_; }
    uint32_t automation_notice_pid() const { return probalance_notice_pid_; }
    bool probalance_restrained(uint32_t pid) const { return probalance_.is_restrained(pid); }
    // Finder helpers used by the finder page / drag-drop.
    void finder_set_path(const std::wstring& path);
    void finder_start_scan();
    void finder_cancel_scan();
    void finder_apply_result(const FileLockScanResult& result);
    void finder_on_message(std::unique_ptr<FinderMessage> msg);
    void finder_add_clicked();
    void finder_pick_and_add(bool folders);
    void finder_add_paths(const std::vector<std::wstring>& raw_paths);
    void finder_start_batch(const std::vector<std::wstring>& paths, bool grouped);
    void finder_scan_next();
    void finder_apply_path_result(const std::wstring& path, const FileLockScanResult& result);
    void finder_finish_batch();
    // Rules editor helpers.
    void rules_open_new(const std::wstring& match, bool match_path);
    void rules_open_edit(uint64_t rule_id);
    void rules_commit_form();
    void rules_persist_and_reset();
    void do_dump(uint32_t pid);
    void do_open_location(const std::wstring& path);
    void do_properties(const std::wstring& path);
    void do_run_task();
    void do_service_action(const std::wstring& name, ServiceAction act);
    void do_startup_toggle(const StartupEntry& entry, bool enable);
    void do_cleaner_open();
    void do_cleaner_boost();
    void do_cleaner_analyze();
    void do_cleaner_show();
    void do_taskmgr_replace(bool enable);
    void refresh_taskmgr_replace();
    void do_autostart_toggle();
    void refresh_autostart();
    void refresh_shortcuts();
    void do_shortcut_toggle(bool desktop);
    void refresh_shell_integration();
    void do_shell_integration_toggle();
    void refresh_services();
    void refresh_startup();
    void refresh_users();
    void refresh_cleaner();
    void delete_history();

    // ---- processes page (processes_view.cpp)
    void paint_processes(Canvas& c);
    bool mouse_processes_down(POINT pt, bool right_button);
    bool mouse_processes_up(POINT pt);
    bool mouse_processes_move(POINT pt);
    bool wheel_processes(int delta, POINT pt);
    bool key_processes_down(UINT vk, bool ctrl, bool shift);

    // ---- performance page (performance_view.cpp)
    void paint_performance(Canvas& c);
    bool mouse_performance_down(POINT pt, bool right_button);
    bool mouse_performance_up(POINT pt);
    bool mouse_performance_move(POINT pt);
    bool wheel_performance(int delta, POINT pt);
    bool key_performance_down(UINT vk, bool ctrl, bool shift);

    // ---- app history page (history_view.cpp)
    void paint_history(Canvas& c);
    bool mouse_history_down(POINT pt, bool right_button);
    bool mouse_history_up(POINT pt);
    bool mouse_history_move(POINT pt);
    bool wheel_history(int delta, POINT pt);
    bool key_history_down(UINT vk, bool ctrl, bool shift);

    // ---- startup page (startup_view.cpp)
    void paint_startup(Canvas& c);
    bool mouse_startup_down(POINT pt, bool right_button);
    bool mouse_startup_up(POINT pt);
    bool mouse_startup_move(POINT pt);
    bool wheel_startup(int delta, POINT pt);
    bool key_startup_down(UINT vk, bool ctrl, bool shift);

    // ---- users page (users_view.cpp)
    void paint_users(Canvas& c);
    bool mouse_users_down(POINT pt, bool right_button);
    bool mouse_users_up(POINT pt);
    bool mouse_users_move(POINT pt);
    bool wheel_users(int delta, POINT pt);
    bool key_users_down(UINT vk, bool ctrl, bool shift);

    // ---- details page (details_view.cpp)
    void paint_details(Canvas& c);
    bool mouse_details_down(POINT pt, bool right_button);
    bool mouse_details_up(POINT pt);
    bool mouse_details_move(POINT pt);
    bool wheel_details(int delta, POINT pt);
    bool key_details_down(UINT vk, bool ctrl, bool shift);

    // ---- services page (services_view.cpp)
    void paint_services(Canvas& c);
    bool mouse_services_down(POINT pt, bool right_button);
    bool mouse_services_up(POINT pt);
    bool mouse_services_move(POINT pt);
    bool wheel_services(int delta, POINT pt);
    bool key_services_down(UINT vk, bool ctrl, bool shift);

    // ---- cleaner page (cleaner_view.cpp)
    void paint_cleaner(Canvas& c);
    bool mouse_cleaner_down(POINT pt, bool right_button);
    bool mouse_cleaner_up(POINT pt);
    bool mouse_cleaner_move(POINT pt);
    bool wheel_cleaner(int delta, POINT pt);
    bool key_cleaner_down(UINT vk, bool ctrl, bool shift);

    // ---- settings page (settings_view.cpp)
    void paint_settings(Canvas& c);
    bool mouse_settings_down(POINT pt, bool right_button);
    bool mouse_settings_up(POINT pt);
    bool mouse_settings_move(POINT pt);
    bool wheel_settings(int delta, POINT pt);
    bool key_settings_down(UINT vk, bool ctrl, bool shift);
    void settings_update_action();
    void settings_start_update_check();
    void settings_start_update_install();
    void settings_apply_update_check(bool ok, const UpdateCheckResult& info, const std::wstring& error);
    void settings_apply_update_install(bool ok, const std::wstring& error);
    void settings_on_update_message(std::unique_ptr<UpdateMessage> msg);

    // ---- rules page (rules_view.cpp)
    void paint_rules(Canvas& c);
    bool mouse_rules_down(POINT pt, bool right_button);
    bool mouse_rules_up(POINT pt);
    bool mouse_rules_move(POINT pt);
    bool wheel_rules(int delta, POINT pt);
    bool key_rules_down(UINT vk, bool ctrl, bool shift);
    void char_rules(wchar_t ch);

    // ---- locked files finder page (finder_view.cpp)
    void paint_finder(Canvas& c);
    bool mouse_finder_down(POINT pt, bool right_button);
    bool mouse_finder_up(POINT pt);
    bool mouse_finder_move(POINT pt);
    bool wheel_finder(int delta, POINT pt);
    bool key_finder_down(UINT vk, bool ctrl, bool shift);
    void char_finder(wchar_t ch);

private:
    // ---- data
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    Tray tray_;
    HICON icon_big_ = nullptr;
    HICON icon_small_ = nullptr;
    HICON icon_sidebar_ = nullptr; // exact pixel size for the sidebar wordmark
    bool tray_added_ = false;
    POINT tray_click_pt_{ 0, 0 };
    DWORD last_tray_dblclick_tick_ = 0;
    Theme theme_;
    UiFonts fonts_;
    int dpi_ = 96;         // effective UI DPI (resolution-adaptive; used by s()/paint/fonts)
    int monitor_dpi_ = 96; // real monitor DPI (native frame metrics)
    HMONITOR last_monitor_ = nullptr;
    bool adjusting_window_ = false;
    int client_w_ = 0;
    int client_h_ = 0;
    bool start_minimized_ = false;
    bool silent_ = false; // --silent startup: no window, no tray until open_show
    bool created_ = false;
    bool closing_ = false;
    std::wstring create_error_;
    POINT mouse_{ -100000, -100000 };
    bool mouse_tracking_ = false;
    Layout lt_;
    RECT normal_rect_{}; // tracked normal (un-maximized) outer window rect, physical px
    bool normal_rect_valid_ = false;
    bool in_size_move_ = false;
    void update_normal_rect();
    void save_window_placement(bool persist);
    bool caret_field_focused() const;
    void sync_caret_blink(bool reset_phase);
    CaretBlink caret_blink_;
    std::wstring status_;
    bool status_sticky_ = false;
    int page_ = PageProcesses;
    int nav_hover_ = -1;
    int focus_ = FocusNone;
    TextEdit search_edit_;

    // sampled state
    core::Settings settings_;
    platform::ProcessSampler processes_;
    core::Snapshot snapshot_;
    platform::PerformanceData perf_data_;
    bool perf_ready_ = false;
    ULONGLONG last_perf_apply_ms_ = 0;
    bool gpu_map_applied_ = false;
    std::thread perf_thread_;
    HANDLE perf_wake_event_ = nullptr;
    std::atomic<bool> perf_stop_{ false };
    std::atomic<bool> perf_active_{ false };
    std::atomic<bool> perf_force_{ false };
    std::atomic<int> perf_interval_ms_{ 1000 };
    std::mutex perf_mutex_;
    std::unique_ptr<platform::PerformanceData> perf_pending_;
    bool perf_pending_dirty_ = false;
    std::thread sysinfo_thread_;
    HANDLE sysinfo_wake_event_ = nullptr;
    std::atomic<bool> sysinfo_stop_{ false };
    std::mutex sysinfo_mutex_;
    bool sysinfo_req_services_ = false;
    bool sysinfo_req_startup_ = false;
    uint64_t sysinfo_req_services_seq_ = 0;
    uint64_t sysinfo_req_startup_seq_ = 0;
    uint64_t services_seq_ = 0;
    uint64_t startup_seq_ = 0;
    bool services_loaded_ = false;
    bool startup_loaded_ = false;
    bool quick_panel_open_ = false;
    bool deferred_done_ = false;
    bool present_ = false;
    bool cleaner_known_ = true;
    bool warm_sample_pending_ = false;
    std::vector<platform::ServiceEntry> services_;
    std::vector<StartupEntry> startup_;
    std::vector<UserSession> user_sessions_;
    std::vector<core::HistoryEntry> history_;
    CleanerInfo cleaner_;
    TaskMgrReplaceInfo taskmgr_replace_;
    core::AlertTracker alerts_;
    core::RuleEngine rule_engine_;
    core::ProBalanceEngine probalance_;
    core::ProBalanceConfig probalance_cfg_;
    std::wstring probalance_notice_;
    uint32_t probalance_notice_pid_ = 0;
    bool shell_toggle_busy_ = false;
    bool boost_pending_ = false;
    bool boost_seen_busy_ = false;
    ULONGLONG boost_request_tick_ = 0;
    bool modifier_ctrl_ = false;
    bool modifier_shift_ = false;
    bool history_dirty_ = false;
    bool sampled_once_ = false;
    bool link_ready_ = false;
    ULONGLONG last_tick_ms_ = 0;
    ULONGLONG last_refresh_ms_ = 0;
    ULONGLONG last_history_flush_ms_ = 0;
    ULONGLONG last_link_publish_ms_ = 0;
    ULONGLONG last_cleaner_refresh_ms_ = 0;
    ULONGLONG last_activity_tick_ = 0; // last mouse/key/tray/command interaction
    ULONGLONG last_trim_tick_ = 0;     // last idle heap/working-set trim

    // page state (each page owns its struct in its own view header)
    ProcessesViewState processes_view_;
    PerformanceViewState performance_view_;
    HistoryViewState history_view_;
    StartupViewState startup_view_;
    UsersViewState users_view_;
    DetailsViewState details_view_;
    ServicesViewState services_view_;
    CleanerViewState cleaner_view_;
    SettingsViewState settings_view_;
    RulesViewState rules_view_;
    FinderViewState finder_view_;
    std::shared_ptr<std::atomic<bool>> finder_cancel_;
    uint64_t finder_scan_seq_ = 0;
    std::wstring pending_shell_kind_;
    std::wstring pending_shell_action_;
    std::wstring pending_shell_path_;

    // in-app update state
    UpdateUiState update_state_ = UpdateUiState::Idle;
    std::wstring update_status_;
    UpdateCheckResult update_info_;
};
