// Windowless PNG render + flow harness (tests executable only, built as
// build\LightTaskMgr-render.exe by scripts\build-incremental.ps1).
//
// Paints the real UI code with fake in-memory state into PNG files. No window
// is created for any screen and no real process, service, startup entry or
// user session is enumerated: every platform call the UI makes is rewritten to
// a hermetic fake below (dialogs, storage paths, process actions, services,
// startup, users, cleaner bridge) and the sampler/performance data is injected
// directly into the MainWindow. Theme is forced to light/dark explicitly so
// renders are deterministic.
//
// Conventions match LightCleaner: `--render <dir> [screen|all]` (default lean
// light-96, `all` = light/dark x 96/144), `--flows <dir> [flow|all]`, internal
// `--render-one` per-variant self re-exec, RENDER_DONE written=<n> failures=<n>,
// FLOWS_DONE failures=<n> steps=<n>; exit code non-zero when failures > 0.
#define LIGHTTASKMGR_HARNESS 1
#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>

// Dialog + clipboard implementation stays compiled under private names; the
// harness supplies scripted dialog_message/dialog_prompt/clipboard below.
#define dialog_message render_real_dialog_message
#define dialog_prompt render_real_dialog_prompt
#define clipboard_get_text render_real_clipboard_get_text
#define clipboard_set_text render_real_clipboard_set_text

// Pre-include STL headers so `#define private public` does not break them.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Expose private members for state assertions and fake injection (test exe only).
#define private public
#define protected public
#include "../../ui/dialogs.cpp"
#undef protected
#undef private
#undef dialog_message
#undef dialog_prompt
#undef clipboard_get_text
#undef clipboard_set_text

// Public dialog/clipboard names used by the UI translation units below.
int dialog_message(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& message, const std::vector<std::wstring>& buttons,
                   int danger_button = -1, int primary_button = -1);
bool dialog_prompt(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& label, const std::wstring& initial, std::wstring& out,
                   const std::wstring& ok_label = L"OK");
std::wstring clipboard_get_text();
void clipboard_set_text(const std::wstring& text);

// Platform boundary fakes: the UI translation units below are unity-included,
// so these macros rewrite their declarations/calls to the hermetic fakes
// defined after the includes. The real platform stubs stay linked for TUs not
// compiled into this file.
#define config_path fake_config_path
#define history_path fake_history_path
#define captures_dir fake_captures_dir
#define read_text_file fake_read_text_file
#define write_text_file_atomic fake_write_text_file_atomic
#define action_is_protected fake_action_is_protected
#define action_terminate fake_action_terminate
#define action_suspend fake_action_suspend
#define action_set_priority fake_action_set_priority
#define action_set_efficiency fake_action_set_efficiency
#define action_create_dump fake_action_create_dump
#define action_open_location fake_action_open_location
#define action_open_properties fake_action_open_properties
#define action_run_task fake_action_run_task
#define action_analyze_wait_chain fake_action_analyze_wait_chain
#define action_restart_process fake_action_restart_process
#define action_bring_to_front fake_action_bring_to_front
#define action_set_affinity fake_action_set_affinity
#define action_smart_trim fake_action_smart_trim
#define enumerate_services fake_enumerate_services
#define service_start fake_service_start
#define service_stop fake_service_stop
#define service_restart fake_service_restart
#define open_services_console fake_open_services_console
#define enumerate_startup_entries fake_enumerate_startup_entries
#define startup_set_enabled fake_startup_set_enabled
#define startup_open_location fake_startup_open_location
#define startup_resolve_command_path fake_startup_resolve_command_path
#define enumerate_user_sessions fake_enumerate_user_sessions
#define cleaner_detect fake_cleaner_detect
#define cleaner_open fake_cleaner_open
#define cleaner_boost fake_cleaner_boost
#define cleaner_analyze fake_cleaner_analyze
#define cleaner_show fake_cleaner_show
#define taskmgr_replace_query fake_taskmgr_replace_query
#define taskmgr_replace_enable fake_taskmgr_replace_enable
#define taskmgr_replace_disable fake_taskmgr_replace_disable
#define task_autostart_is_enabled fake_task_autostart_is_enabled
#define task_autostart_set_enabled fake_task_autostart_set_enabled
#define shortcuts_query fake_shortcuts_query
#define shortcuts_set_desktop fake_shortcuts_set_desktop
#define shortcuts_set_start_menu fake_shortcuts_set_start_menu
#define shell_integration_query fake_shell_integration_query
#define shell_integration_set_enabled fake_shell_integration_set_enabled
#define open_external_url fake_open_external_url
#define icon_store_start fake_icon_store_start
#define icon_store_stop fake_icon_store_stop
#define icon_lookup fake_icon_lookup
#define icon_get fake_icon_get
#define shell_action_delete fake_shell_action_delete
#define shell_action_kill fake_shell_action_kill

#define private public
#define protected public
#include "../../ui/main_window.cpp"
#include "../../ui/processes_view.cpp"
#include "../../ui/performance_view.cpp"
#include "../../ui/history_view.cpp"
#include "../../ui/startup_view.cpp"
#include "../../ui/users_view.cpp"
#include "../../ui/details_view.cpp"
#include "../../ui/services_view.cpp"
#include "../../ui/cleaner_view.cpp"
#include "../../ui/settings_view.cpp"
#include "../../ui/rules_view.cpp"
#include "../../ui/finder_view.cpp"
#include "../../ui/quick_panel.cpp"
#include "../../ui/unlocker_window.cpp"
#undef protected
#undef private

#undef config_path
#undef history_path
#undef captures_dir
#undef read_text_file
#undef write_text_file_atomic
#undef action_is_protected
#undef action_terminate
#undef action_suspend
#undef action_set_priority
#undef action_set_efficiency
#undef action_create_dump
#undef action_open_location
#undef action_open_properties
#undef action_run_task
#undef action_analyze_wait_chain
#undef action_restart_process
#undef action_bring_to_front
#undef action_set_affinity
#undef action_smart_trim
#undef enumerate_services
#undef service_start
#undef service_stop
#undef service_restart
#undef open_services_console
#undef enumerate_startup_entries
#undef startup_set_enabled
#undef startup_open_location
#undef startup_resolve_command_path
#undef enumerate_user_sessions
#undef cleaner_detect
#undef cleaner_open
#undef cleaner_boost
#undef cleaner_analyze
#undef cleaner_show
#undef taskmgr_replace_query
#undef taskmgr_replace_enable
#undef taskmgr_replace_disable
#undef task_autostart_is_enabled
#undef task_autostart_set_enabled
#undef shortcuts_query
#undef shortcuts_set_desktop
#undef shortcuts_set_start_menu
#undef shell_integration_query
#undef shell_integration_set_enabled
#undef open_external_url
#undef icon_store_start
#undef icon_store_stop
#undef icon_lookup
#undef icon_get
#undef shell_action_delete
#undef shell_action_kill

// Include the platform/core headers again under their real names (their
// include guards were set above with the fakes; declarations unchanged).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ------------------------------------------------- hermetic test-side fakes

struct FakeDialogCall {
    std::wstring title;
    std::wstring message;
    std::vector<std::wstring> buttons;
};
struct FakePromptAnswer {
    bool ok = false;
    std::wstring text;
};

struct HarnessFakes {
    std::wstring config_text;
    std::vector<std::wstring> written_paths;
    std::wstring last_written_text;
    int writes = 0;
    std::function<void()> dialog_hook; // optional scripted snapshot change during modal
    int tray_add_calls = 0;
    int tray_remove_calls = 0;
    std::vector<FakeDialogCall> dialogs;
    std::vector<int> dialog_answers;
    std::vector<FakePromptAnswer> prompt_answers;
    std::wstring clipboard;
    // platform data injected through the bridge fakes
    CleanerInfo cleaner;
    std::vector<platform::ServiceEntry> services;
    std::vector<StartupEntry> startup;
    std::vector<UserSession> users;
    // action log
    std::vector<std::wstring> action_log;
    bool action_ok = true;
    int cleaner_open_calls = 0;
    int cleaner_boost_calls = 0;
    int cleaner_analyze_calls = 0;
    int cleaner_show_calls = 0;
    int open_services_console_calls = 0;
    TaskMgrReplaceInfo taskmgr_replace;
    int taskmgr_replace_enable_calls = 0;
    int taskmgr_replace_disable_calls = 0;
    bool autostart_enabled = false;
    int autostart_set_calls = 0;
    bool autostart_ok = true;
    bool desktop_shortcut_enabled = false;
    bool start_menu_shortcut_enabled = false;
    int desktop_shortcut_set_calls = 0;
    int start_menu_shortcut_set_calls = 0;
    bool shortcuts_ok = true;
    bool shell_integration_enabled = false;
    int shell_integration_set_calls = 0;
    bool shell_integration_ok = true;
    std::vector<std::wstring> opened_urls;
    // in-app update fakes
    std::wstring update_latest_version;
    bool update_available = false;
    std::wstring update_error;
    int update_check_calls = 0;
    int update_download_calls = 0;
    int update_install_calls = 0;
    // locked files finder fakes
    FileLockScanResult file_scan_result;
    std::vector<FileLockScanResult> file_scan_queue; // optional per-scan scripted results
    std::unordered_map<std::wstring, FileLockScanResult> file_scan_by_path; // keyed by normalized path
    std::vector<std::wstring> file_scan_paths;       // every scanned path, in call order
    bool file_scan_cancelled = false;
    int file_scan_calls = 0;
    int file_close_calls = 0;
    bool file_close_ok = true;
    // "Add file or folder…" picker seam: menu choice (0 cancel, 1 file, 2 folder)
    // and the paths returned by the next native dialog call.
    int finder_menu_choice = 0;
    std::vector<std::wstring> finder_pick_paths;
    int finder_pick_calls = 0;
    int finder_file_pick_calls = 0;
    int finder_folder_pick_calls = 0;
    // Unlocker file-op fakes (never touch the real filesystem).
    int file_op_delete_calls = 0;
    int file_op_rename_calls = 0;
    int file_op_move_calls = 0;
    int pick_folder_calls = 0;
    bool file_op_ok = true;
    std::wstring pick_folder_result;
    std::vector<std::wstring> file_op_log;
    // Direct shell action fakes (no real process/file changes in harness).
    int shell_action_delete_calls = 0;
    int shell_action_kill_calls = 0;
    bool shell_action_ok = true;
    std::wstring shell_action_error;
    std::vector<std::vector<std::wstring>> shell_action_arg_lists;
};
HarnessFakes g_fx;

int dialog_message(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& message, const std::vector<std::wstring>& buttons,
                   int danger_button, int primary_button)
{
    (void)owner;
    (void)theme;
    (void)dpi;
    (void)danger_button;
    (void)primary_button;
    g_fx.dialogs.push_back(FakeDialogCall{ title, message, buttons });
    if (g_fx.dialog_hook)
        g_fx.dialog_hook();
    if (!g_fx.dialog_answers.empty()) {
        const int r = g_fx.dialog_answers.front();
        g_fx.dialog_answers.erase(g_fx.dialog_answers.begin());
        return r;
    }
    return std::max(0, static_cast<int>(buttons.size()) - 1); // Cancel (last)
}

bool dialog_prompt(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& label, const std::wstring& initial, std::wstring& out,
                   const std::wstring& ok_label)
{
    (void)owner;
    (void)theme;
    (void)dpi;
    (void)label;
    (void)ok_label;
    g_fx.dialogs.push_back(FakeDialogCall{ title, initial, {} });
    if (!g_fx.prompt_answers.empty()) {
        const FakePromptAnswer a = g_fx.prompt_answers.front();
        g_fx.prompt_answers.erase(g_fx.prompt_answers.begin());
        if (a.ok && !a.text.empty()) {
            out = a.text;
            return true;
        }
    }
    return false;
}

std::wstring clipboard_get_text() { return g_fx.clipboard; }
void clipboard_set_text(const std::wstring& text) { g_fx.clipboard = text; }

// storage fakes (captured at compile time with the injected fake paths)
std::wstring fake_config_path() { return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightTaskMgr\\config.ini"; }
std::wstring fake_history_path() { return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightTaskMgr\\history.ini"; }
std::wstring fake_captures_dir() { return L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightTaskMgr\\captures"; }
bool fake_read_text_file(const std::wstring& path, std::wstring& out)
{
    (void)path;
    out = g_fx.config_text;
    return !g_fx.config_text.empty();
}
bool fake_write_text_file_atomic(const std::wstring& path, const std::wstring& text)
{
    g_fx.written_paths.push_back(path);
    g_fx.last_written_text = text;
    ++g_fx.writes;
    if (path.find(L"config.ini") != std::wstring::npos)
        g_fx.config_text = text;
    return true;
}

bool harness_tray_add(HWND owner, HICON icon, const std::wstring& tooltip)
{
    (void)owner;
    (void)icon;
    (void)tooltip;
    ++g_fx.tray_add_calls;
    return true;
}
void harness_tray_remove() { ++g_fx.tray_remove_calls; }

// process action fakes
static ActionResult fake_action(const wchar_t* label, const std::wstring& detail)
{
    g_fx.action_log.push_back(std::wstring(label) + L":" + detail);
    ActionResult r;
    r.ok = g_fx.action_ok;
    r.message = g_fx.action_ok ? std::wstring() : std::wstring(L"fake action failed");
    return r;
}
bool fake_action_is_protected(uint32_t pid, const std::wstring& name)
{
    (void)name;
    return pid == 0 || pid == 4;
}
ActionResult fake_action_terminate(uint32_t pid, bool tree, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(tree ? L"terminate_tree" : L"terminate", std::to_wstring(pid));
}
ActionResult fake_action_suspend(uint32_t pid, bool suspend, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(suspend ? L"suspend" : L"resume", std::to_wstring(pid));
}
ActionResult fake_action_set_priority(uint32_t pid, uint32_t priority_class, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"priority", std::to_wstring(pid) + L":" + std::to_wstring(priority_class));
}
ActionResult fake_action_set_efficiency(uint32_t pid, bool enable, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(enable ? L"efficiency_on" : L"efficiency_off", std::to_wstring(pid));
}
ActionResult fake_action_create_dump(uint32_t pid, const std::wstring& out_path, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"dump", std::to_wstring(pid) + L":" + out_path);
}
ActionResult fake_action_open_location(const std::wstring& path) { return fake_action(L"open_location", path); }
ActionResult fake_action_open_properties(const std::wstring& path) { return fake_action(L"properties", path); }
ActionResult fake_action_run_task(const std::wstring& command, bool elevate)
{
    return fake_action(elevate ? L"run_task_elevated" : L"run_task", command);
}
ActionResult fake_action_analyze_wait_chain(uint32_t pid, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"wait_chain", std::to_wstring(pid));
}
ActionResult fake_action_restart_process(uint32_t pid, const std::wstring& path, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"restart", std::to_wstring(pid) + L":" + path);
}
ActionResult fake_action_bring_to_front(uint32_t pid, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"bring_to_front", std::to_wstring(pid));
}
ActionResult fake_action_set_affinity(uint32_t pid, uint64_t mask, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"affinity", std::to_wstring(pid) + L":" + std::to_wstring(mask));
}
ActionResult fake_action_smart_trim(uint32_t pid, uint64_t expected_start_ms)
{
    (void)expected_start_ms;
    return fake_action(L"smart_trim", std::to_wstring(pid));
}

// Locked files finder fakes (never scan the real system in the harness).
FileLockScanResult harness_file_lock_scan(const std::wstring& path)
{
    ++g_fx.file_scan_calls;
    g_fx.file_scan_paths.push_back(path);
    if (g_fx.file_scan_cancelled) {
        FileLockScanResult r;
        r.cancelled = true;
        r.display_path = core::file_lock_display_path(path);
        return r;
    }
    FileLockScanResult r;
    bool found = false;
    const auto by_path = g_fx.file_scan_by_path.find(core::file_lock_normalize_path(path));
    if (by_path != g_fx.file_scan_by_path.end()) {
        r = by_path->second;
        found = true;
    }
    if (!found && !g_fx.file_scan_queue.empty()) {
        r = g_fx.file_scan_queue.front();
        g_fx.file_scan_queue.erase(g_fx.file_scan_queue.begin());
    } else if (!found) {
        r = g_fx.file_scan_result;
    }
    if (r.display_path.empty())
        r.display_path = core::file_lock_display_path(path);
    return r;
}

// Fake "Add file or folder…" flyout + native picker (no dialog, no disk I/O).
int harness_finder_menu_choice()
{
    return g_fx.finder_menu_choice;
}

std::vector<std::wstring> harness_finder_pick(int folders)
{
    ++g_fx.finder_pick_calls;
    if (folders)
        ++g_fx.finder_folder_pick_calls;
    else
        ++g_fx.finder_file_pick_calls;
    return g_fx.finder_pick_paths;
}

ActionResult harness_file_lock_close(uint32_t pid, uint64_t handle_value, const std::wstring& handle_type)
{
    ++g_fx.file_close_calls;
    ActionResult res = fake_action(L"close_handle",
                                   std::to_wstring(pid) + L":" + std::to_wstring(handle_value) + L":" + handle_type);
    if (!g_fx.file_close_ok) {
        res.ok = false;
        res.message = L"Could not close the handle: Access is denied";
    }
    return res;
}

// Unlocker file-operation fakes (harness never touches the real filesystem).
ActionResult harness_file_op_delete(const std::wstring& path)
{
    ++g_fx.file_op_delete_calls;
    g_fx.file_op_log.push_back(L"delete:" + path);
    g_fx.action_log.push_back(L"file_delete:" + path);
    if (!g_fx.file_op_ok) {
        ActionResult r;
        r.ok = false;
        r.message = L"The file operation failed: Access is denied";
        return r;
    }
    return ActionResult{ true, L"Moved to the Recycle Bin." };
}

ActionResult harness_file_op_rename(const std::wstring& path, const std::wstring& new_name)
{
    ++g_fx.file_op_rename_calls;
    g_fx.file_op_log.push_back(L"rename:" + path + L"->" + new_name);
    g_fx.action_log.push_back(L"file_rename:" + path + L"->" + new_name);
    if (!g_fx.file_op_ok) {
        ActionResult r;
        r.ok = false;
        r.message = L"The file operation failed: Access is denied";
        return r;
    }
    return ActionResult{ true, L"Renamed the item." };
}

ActionResult harness_file_op_move(const std::wstring& path, const std::wstring& dest_dir)
{
    ++g_fx.file_op_move_calls;
    g_fx.file_op_log.push_back(L"move:" + path + L"->" + dest_dir);
    g_fx.action_log.push_back(L"file_move:" + path + L"->" + dest_dir);
    if (!g_fx.file_op_ok) {
        ActionResult r;
        r.ok = false;
        r.message = L"The file operation failed: Access is denied";
        return r;
    }
    return ActionResult{ true, L"Moved the item." };
}

std::wstring harness_pick_folder()
{
    ++g_fx.pick_folder_calls;
    return g_fx.pick_folder_result;
}

static ActionResult fake_shell_action(const wchar_t* label, const std::vector<std::wstring>& paths)
{
    g_fx.shell_action_arg_lists.push_back(paths);
    for (const std::wstring& p : paths)
        g_fx.action_log.push_back(std::wstring(label) + L":" + p);
    ActionResult r;
    r.ok = g_fx.shell_action_ok;
    if (!r.ok)
        r.message = g_fx.shell_action_error.empty() ? std::wstring(L"fake shell action failed")
                                                    : g_fx.shell_action_error;
    return r;
}

ActionResult fake_shell_action_delete(const std::vector<std::wstring>& paths)
{
    ++g_fx.shell_action_delete_calls;
    return fake_shell_action(L"shell_delete", paths);
}

ActionResult fake_shell_action_kill(const std::vector<std::wstring>& paths)
{
    ++g_fx.shell_action_kill_calls;
    return fake_shell_action(L"shell_kill", paths);
}

// process icon fakes: deterministic synthetic app tiles (never touch real exes
// or the shell); empty-path / name-keyed rows keep the vector fallback.
namespace platform {
namespace {
ProcessIconPtr make_fake_process_icon(const std::wstring& key)
{
    static std::unordered_map<std::wstring, ProcessIconPtr> cache;
    const auto it = cache.find(key);
    if (it != cache.end())
        return it->second;
    static const uint32_t kPalette[] = {
        0x0078D4u, 0x1DB954u, 0x5865F2u, 0x6C63FFu, 0xE3A008u,
        0xD83B01u, 0x00897Bu, 0x8E44ADu, 0x2B579Au, 0xC2185Bu,
    };
    uint32_t h = 2166136261u;
    for (wchar_t ch : key)
        h = (h ^ static_cast<uint32_t>(ch)) * 16777619u;
    const uint32_t base = kPalette[h % (sizeof(kPalette) / sizeof(kPalette[0]))];
    const double br = static_cast<double>((base >> 16) & 0xFF);
    const double bg = static_cast<double>((base >> 8) & 0xFF);
    const double bb = static_cast<double>(base & 0xFF);
    constexpr int kSize = 48;
    auto icon = std::make_shared<ProcessIcon>();
    icon->size = kSize;
    icon->bgra.assign(static_cast<size_t>(kSize) * kSize, 0);
    const double half = kSize * 0.5;
    const double rad = kSize * 0.22;
    const double disc_r = kSize * 0.17;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            double tile_cov = 0.0;
            double disc_cov = 0.0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    const double px = x + (sx + 0.5) / 4.0;
                    const double py = y + (sy + 0.5) / 4.0;
                    // Rounded square (inside test with corner radius).
                    const double qx = std::fabs(px - half) - (half - 1.0 - rad);
                    const double qy = std::fabs(py - half) - (half - 1.0 - rad);
                    const double d = std::sqrt(std::max(qx, 0.0) * std::max(qx, 0.0) +
                                               std::max(qy, 0.0) * std::max(qy, 0.0)) +
                                     std::min(std::max(qx, qy), 0.0) - rad;
                    if (d <= 0.0)
                        tile_cov += 1.0;
                    const double dx = px - half;
                    const double dy = py - half;
                    if (dx * dx + dy * dy <= disc_r * disc_r)
                        disc_cov += 1.0;
                }
            }
            tile_cov /= 16.0;
            disc_cov /= 16.0;
            const double a = tile_cov;
            if (a <= 0.0)
                continue;
            const double white = std::min(disc_cov, 1.0) * 0.92 / (tile_cov > 0.0 ? tile_cov : 1.0);
            const double r = br + (255.0 - br) * white;
            const double g = bg + (255.0 - bg) * white;
            const double b = bb + (255.0 - bb) * white;
            const uint32_t ai = static_cast<uint32_t>(std::lround(a * 255.0));
            auto premul = [&](double c) -> uint32_t {
                const double v = c * a;
                return static_cast<uint32_t>(std::clamp(std::lround(v), 0L, 255L));
            };
            icon->bgra[static_cast<size_t>(y) * kSize + x] =
                (ai << 24) | (premul(r) << 16) | (premul(g) << 8) | premul(b);
        }
    }
    cache.emplace(key, icon);
    return icon;
}
} // namespace

void fake_icon_store_start(HWND) {}
void fake_icon_store_stop() {}
ProcessIconPtr fake_icon_get(const std::wstring& key, const std::wstring& exe_path, uintptr_t window)
{
    (void)window;
    if (key.empty() || exe_path.empty() || key.rfind(L"name:", 0) == 0)
        return nullptr; // vector fallback (services/unknown/empty path)
    if (key.find(L"svchost.exe") != std::wstring::npos)
        return nullptr; // generic service gear fallback
    return make_fake_process_icon(key);
}
ProcessIconPtr fake_icon_lookup(const std::wstring& key)
{
    if (key.empty() || key.rfind(L"name:", 0) == 0)
        return nullptr;
    return make_fake_process_icon(key);
}

std::vector<ServiceEntry> fake_enumerate_services() { return g_fx.services; }
ActionResult fake_service_start(const std::wstring& name) { return fake_action(L"service_start", name); }
ActionResult fake_service_stop(const std::wstring& name) { return fake_action(L"service_stop", name); }
ActionResult fake_service_restart(const std::wstring& name) { return fake_action(L"service_restart", name); }
void fake_open_services_console()
{
    ++g_fx.open_services_console_calls;
    g_fx.action_log.push_back(L"open_services_console");
}
} // namespace platform

// startup fakes
std::vector<StartupEntry> fake_enumerate_startup_entries() { return g_fx.startup; }
ActionResult fake_startup_set_enabled(const StartupEntry& entry, bool enable)
{
    return fake_action(enable ? L"startup_enable" : L"startup_disable", entry.name);
}
ActionResult fake_startup_open_location(const StartupEntry& entry) { return fake_action(L"startup_location", entry.name); }
std::wstring fake_startup_resolve_command_path(const std::wstring& command) { return command; }

// users fake
std::vector<UserSession> fake_enumerate_user_sessions(const core::Snapshot& snapshot)
{
    (void)snapshot;
    return g_fx.users;
}

// cleaner bridge fakes
CleanerInfo fake_cleaner_detect() { return g_fx.cleaner; }
ActionResult fake_cleaner_open() { ++g_fx.cleaner_open_calls; return fake_action(L"cleaner_open", L""); }
ActionResult fake_cleaner_boost() { ++g_fx.cleaner_boost_calls; return fake_action(L"cleaner_boost", L""); }
ActionResult fake_cleaner_analyze() { ++g_fx.cleaner_analyze_calls; return fake_action(L"cleaner_analyze", L""); }
ActionResult fake_cleaner_show() { ++g_fx.cleaner_show_calls; return fake_action(L"cleaner_show", L""); }

// In-app update fakes (synchronous, no network/installer).
bool harness_update_check_latest(const std::wstring& current_version, UpdateCheckResult& out)
{
    ++g_fx.update_check_calls;
    g_fx.action_log.push_back(L"update_check:" + current_version);
    out = UpdateCheckResult{};
    out.current_version = current_version;
    if (!g_fx.update_error.empty()) {
        out.error = g_fx.update_error;
        return false;
    }
    out.ok = true;
    out.latest_version = g_fx.update_latest_version.empty() ? std::wstring(L"v1.1.0") : g_fx.update_latest_version;
    out.update_available = g_fx.update_available;
    out.asset_name = L"LightTaskMgr-" + out.latest_version + L"-win64-setup.exe";
    out.setup_url = L"https://github.com/LightSuite/LightTaskMgr/releases/download/" + out.latest_version + L"/" +
                    out.asset_name;
    out.checksum_url = out.setup_url + L".sha256";
    out.release_url = L"https://github.com/LightSuite/LightTaskMgr/releases/tag/" + out.latest_version;
    return true;
}

bool harness_update_download_verified(const UpdateCheckResult& info, std::wstring& out_setup_path,
                                      std::wstring& error)
{
    ++g_fx.update_download_calls;
    g_fx.action_log.push_back(L"update_download:" + info.asset_name);
    error.clear();
    out_setup_path.clear();
    if (!g_fx.update_error.empty()) {
        error = g_fx.update_error;
        return false;
    }
    out_setup_path = L"C:\\FakeUsers\\Tester\\AppData\\Roaming\\LightTaskMgr\\updates\\" + info.asset_name;
    return true;
}

bool harness_update_launch_installer(const std::wstring& setup_path, std::wstring& error)
{
    ++g_fx.update_install_calls;
    g_fx.action_log.push_back(L"update_install:" + setup_path);
    error.clear();
    if (!g_fx.update_error.empty()) {
        error = g_fx.update_error;
        return false;
    }
    return true;
}

// Windows Task Manager IFEO redirect fakes (mutable in-memory state only).
TaskMgrReplaceInfo fake_taskmgr_replace_query(const std::wstring& our_exe)
{
    (void)our_exe;
    return g_fx.taskmgr_replace;
}
ActionResult fake_taskmgr_replace_enable(const std::wstring& our_exe)
{
    ++g_fx.taskmgr_replace_enable_calls;
    ActionResult r;
    if (g_fx.taskmgr_replace.state == TaskMgrReplaceState::Conflict) {
        r.message = g_fx.taskmgr_replace.detail.empty() ? L"Another app owns the Task Manager entry."
                                                        : g_fx.taskmgr_replace.detail;
        return r;
    }
    g_fx.taskmgr_replace.state = TaskMgrReplaceState::Enabled;
    g_fx.taskmgr_replace.debugger_value = L"\"" + our_exe + L"\" --task-manager";
    g_fx.taskmgr_replace.detail = L"Task Manager opens LightTaskMgr.";
    r.ok = true;
    r.message = L"Task Manager opens LightTaskMgr.";
    return r;
}
ActionResult fake_taskmgr_replace_disable(const std::wstring& our_exe)
{
    (void)our_exe;
    ++g_fx.taskmgr_replace_disable_calls;
    ActionResult r;
    g_fx.taskmgr_replace.state = TaskMgrReplaceState::Disabled;
    g_fx.taskmgr_replace.debugger_value.clear();
    g_fx.taskmgr_replace.detail.clear();
    r.ok = true;
    r.message = L"Task Manager still opens Windows Task Manager.";
    return r;
}

bool fake_task_autostart_is_enabled()
{
    return g_fx.autostart_enabled;
}

bool fake_task_autostart_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error)
{
    (void)exe_path;
    ++g_fx.autostart_set_calls;
    if (!g_fx.autostart_ok) {
        error = L"Startup task could not be updated.";
        return false;
    }
    g_fx.autostart_enabled = enable;
    error.clear();
    return true;
}

ShortcutState fake_shortcuts_query()
{
    ShortcutState st;
    st.desktop = g_fx.desktop_shortcut_enabled;
    st.start_menu = g_fx.start_menu_shortcut_enabled;
    return st;
}

bool fake_shortcuts_set_desktop(bool enabled, const std::wstring& exe_path, std::wstring& error)
{
    (void)exe_path;
    ++g_fx.desktop_shortcut_set_calls;
    if (!g_fx.shortcuts_ok) {
        error = L"Desktop shortcut could not be updated.";
        return false;
    }
    g_fx.desktop_shortcut_enabled = enabled;
    error.clear();
    return true;
}

bool fake_shortcuts_set_start_menu(bool enabled, const std::wstring& exe_path, std::wstring& error)
{
    (void)exe_path;
    ++g_fx.start_menu_shortcut_set_calls;
    if (!g_fx.shortcuts_ok) {
        error = L"Start Menu shortcut could not be updated.";
        return false;
    }
    g_fx.start_menu_shortcut_enabled = enabled;
    error.clear();
    return true;
}

ShellIntegrationState fake_shell_integration_query(const std::wstring& exe_path)
{
    (void)exe_path;
    ShellIntegrationState st;
    st.enabled = g_fx.shell_integration_enabled;
    st.detail = st.enabled ? L"Enabled." : L"Explorer integration is off.";
    return st;
}

bool fake_shell_integration_set_enabled(bool enable, const std::wstring& exe_path,
                                         std::wstring& error)
{
    (void)exe_path;
    ++g_fx.shell_integration_set_calls;
    if (!g_fx.shell_integration_ok) {
        error = L"Explorer integration could not be updated.";
        return false;
    }
    g_fx.shell_integration_enabled = enable;
    error.clear();
    return true;
}

bool fake_open_external_url(const std::wstring& url, std::wstring& error)
{
    g_fx.opened_urls.push_back(url);
    error.clear();
    return true;
}

// ------------------------------------------------------------- fake data

namespace {

int scale_px(int logical, int dpi) { return MulDiv(logical, dpi, 96); }

constexpr uint64_t kMB = 1024ULL * 1024ULL;
constexpr uint64_t kGB = 1024ULL * kMB;

core::ProcessInfo make_proc(uint32_t pid, uint32_t ppid, const wchar_t* name, const wchar_t* display,
                            const wchar_t* path, const wchar_t* company, const wchar_t* user,
                            uint64_t mem_mb, double cpu, uint64_t disk_bps, bool net_known,
                            uint64_t net_bps, double gpu, uint32_t threads, uint32_t handles,
                            uint32_t session, uint32_t priority, uint32_t flags,
                            core::ProcessCategory cat)
{
    core::ProcessInfo p;
    p.pid = pid;
    p.ppid = ppid;
    p.name = name;
    p.display_name = display;
    p.path = path;
    p.description = display;
    p.company = company;
    p.user = user;
    p.cmdline = std::wstring(L"\"") + path + L"\"";
    p.working_set = mem_mb * kMB;
    // Deterministic lifetime peak above the current working set so the Peak
    // usage column differs from Memory in renders/flows.
    p.peak_working_set = (mem_mb + 12 + (pid % 9)) * kMB;
    p.private_bytes = (mem_mb * 3 / 4) * kMB;
    p.cpu_percent = cpu;
    p.cpu_time_100ns = (static_cast<uint64_t>(pid) * 1234567ULL) + 42000000ULL;
    p.disk_read_bps = disk_bps;
    p.disk_write_bps = disk_bps / 2;
    p.net_known = net_known;
    p.net_sent_bps = net_bps / 4;
    p.net_recv_bps = net_bps - net_bps / 4;
    p.gpu_percent = gpu;
    p.threads = threads;
    p.handles = handles;
    p.session = session;
    p.priority_class = priority;
    p.start_time_ms = 1798400000000ULL;
    p.flags = flags;
    p.category = cat;
    return p;
}

core::Snapshot make_fake_snapshot()
{
    using core::ProcessCategory;
    using core::ProcessFlags;
    core::Snapshot s;
    s.timestamp_ms = 1798400000000ULL;
    const wchar_t* sys = L"NT AUTHORITY\\SYSTEM";
    const uint32_t kNormal = 0x00000020;
    const uint32_t kBelowNormal = 0x00004000;

    // Apps (user-facing, grouped)
    s.processes.push_back(make_proc(4100, 3000, L"msedge.exe", L"Microsoft Edge",
                                    L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
                                    L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 420, 6.2, 120000, true,
                                    1800000, 3.1, 42, 2800, 1, kNormal, 0, ProcessCategory::App));
    s.processes.push_back(make_proc(4120, 4100, L"msedge.exe", L"Microsoft Edge",
                                    L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
                                    L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 180, 2.1, 40000, true,
                                    600000, 0.9, 24, 1400, 1, kBelowNormal, ProcessFlags::Efficient,
                                    ProcessCategory::App));
    s.processes.push_back(make_proc(5200, 3000, L"Spotify.exe", L"Spotify",
                                    L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe",
                                    L"Spotify AB", L"DESKTOP-LIGHT\\Alex", 310, 3.4, 60000, true, 3000000, 1.6,
                                    36, 1200, 1, kNormal, 0, ProcessCategory::App));
    s.processes.push_back(make_proc(6100, 3000, L"Discord.exe", L"Discord",
                                    L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe",
                                    L"Discord Inc.", L"DESKTOP-LIGHT\\Alex", 280, 5.1, 90000, true, 2200000,
                                    4.2, 31, 980, 1, kNormal, 0, ProcessCategory::App));
    s.processes.push_back(make_proc(7000, 3000, L"LightMusic.exe", L"LightMusic",
                                    L"C:\\Program Files\\LightMusic\\LightMusic.exe", L"LightSuite",
                                    L"DESKTOP-LIGHT\\Alex", 120, 1.2, 20000, false, 0, 0.4, 14, 420, 1,
                                    kNormal, 0, ProcessCategory::App));
    s.processes.push_back(make_proc(8000, 3000, L"LightTaskMgr.exe", L"LightTaskMgr",
                                    L"C:\\Program Files\\LightTaskMgr\\LightTaskMgr.exe", L"LightSuite",
                                    L"DESKTOP-LIGHT\\Alex", 64, 0.6, 8000, false, 0, 0.2, 11, 380, 1,
                                    kNormal, ProcessFlags::Elevated, ProcessCategory::App));
    s.processes.push_back(make_proc(3000, 900, L"explorer.exe", L"Windows Explorer",
                                    L"C:\\Windows\\explorer.exe", L"Microsoft Corporation",
                                    L"DESKTOP-LIGHT\\Alex", 95, 0.8, 12000, false, 0, 0.5, 58, 2100, 1,
                                    kNormal, 0, ProcessCategory::App));
    s.processes.push_back(make_proc(9100, 3000, L"Code.exe", L"Visual Studio Code",
                                    L"C:\\Users\\Tester\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe",
                                    L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 520, 2.4, 30000, false,
                                    0, 1.8, 48, 1600, 1, kNormal, 0, ProcessCategory::App));

    // Background processes
    s.processes.push_back(make_proc(2000, 900, L"RuntimeBroker.exe", L"Runtime Broker",
                                    L"C:\\Windows\\System32\\RuntimeBroker.exe", L"Microsoft Corporation",
                                    L"DESKTOP-LIGHT\\Alex", 42, 0.3, 4000, false, 0, 0.1, 12, 360, 1,
                                    kNormal, 0, ProcessCategory::Background));
    s.processes.push_back(make_proc(2100, 900, L"SearchIndexer.exe", L"Windows Search",
                                    L"C:\\Windows\\System32\\SearchIndexer.exe", L"Microsoft Corporation",
                                    L"NT AUTHORITY\\SYSTEM", 88, 0.5, 20000, false, 0, 0.0, 28, 720, 0,
                                    kBelowNormal, ProcessFlags::Efficient, ProcessCategory::Background));
    s.processes.push_back(make_proc(2200, 3000, L"OneDrive.exe", L"Microsoft OneDrive",
                                    L"C:\\Users\\Tester\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe",
                                    L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 110, 0.4, 6000, true,
                                    120000, 0.0, 22, 640, 1, kNormal, 0, ProcessCategory::Background));
    // Steam: launched by explorer.exe (ppid 3000) and its window belongs to a
    // child steamwebhelper.exe; steam.exe must still be its own top-level app.
    s.processes.push_back(make_proc(2300, 3000, L"steam.exe", L"Steam",
                                    L"C:\\Program Files (x86)\\Steam\\steam.exe", L"Valve Corporation",
                                    L"DESKTOP-LIGHT\\Alex", 150, 0.2, 4000, true, 80000, 0.2, 24, 540, 1,
                                    kNormal, ProcessFlags::Efficient, ProcessCategory::App));
    for (uint32_t i = 0; i < 3; ++i) {
        s.processes.push_back(make_proc(2310 + i, 2300, L"steamwebhelper.exe", L"Steam Client WebHelper",
                                        L"C:\\Program Files (x86)\\Steam\\bin\\cef\\cef.win7x64\\steamwebhelper.exe",
                                        L"Valve Corporation", L"DESKTOP-LIGHT\\Alex", 80 - i * 10,
                                        0.4 - i * 0.1, 3000, false, 0, 0.1, 12 - i, 260 - i * 10, 1,
                                        kNormal, 0, ProcessCategory::App));
    }
    // Steam service spawned by services.exe (Windows): stays a Background process.
    s.processes.push_back(make_proc(2400, 640, L"SteamService.exe", L"Steam Client Service",
                                    L"C:\\Program Files (x86)\\Steam\\SteamService.exe", L"Valve Corporation",
                                    sys, 12, 0.1, 2000, false, 0, 0.0, 8, 180, 0, kNormal, 0,
                                    ProcessCategory::Background));
    // Microsoft PC Manager: packaged WindowsApps app (no visible window) with
    // its WebView2 child helpers and a same-package core process; its service
    // is spawned by services.exe and stays Background.
    const wchar_t* pc_pkg =
        L"C:\\Program Files\\WindowsApps\\Microsoft.MicrosoftPCManager_3.23.7.0_x64__8wekyb3d8bbwe\\PCManager\\";
    std::wstring pc_main = std::wstring(pc_pkg) + L"MSPCManager.exe";
    std::wstring pc_core = std::wstring(pc_pkg) + L"MSPCManagerCore.exe";
    std::wstring pc_svc = std::wstring(pc_pkg) + L"MSPCManagerService.exe";
    s.processes.push_back(make_proc(2500, 3000, L"MSPCManager.exe", L"Microsoft PC Manager",
                                    pc_main.c_str(), L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 60, 0.2,
                                    2000, false, 0, 0.0, 10, 220, 1, kNormal, 0, ProcessCategory::Background));
    s.processes.push_back(make_proc(2510, 2500, L"msedgewebview2.exe", L"Microsoft Edge WebView2",
                                    L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\Application\\159.0.4402.78\\msedgewebview2.exe",
                                    L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 45, 0.1, 1000, false, 0,
                                    0.0, 16, 180, 1, kBelowNormal, 0, ProcessCategory::Background));
    s.processes.push_back(make_proc(2511, 2510, L"msedgewebview2.exe", L"Microsoft Edge WebView2",
                                    L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\Application\\159.0.4402.78\\msedgewebview2.exe",
                                    L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 20, 0.0, 500, false, 0,
                                    0.0, 8, 90, 1, kBelowNormal, 0, ProcessCategory::Background));
    s.processes.push_back(make_proc(2520, 4444, L"MSPCManagerCore.exe", L"Microsoft PC Manager Core",
                                    pc_core.c_str(), L"Microsoft Corporation", L"DESKTOP-LIGHT\\Alex", 35, 0.1,
                                    1000, false, 0, 0.0, 9, 150, 1, kNormal, 0, ProcessCategory::Background));
    s.processes.push_back(make_proc(2530, 640, L"MSPCManagerService.exe", L"Microsoft PC Manager Service",
                                    pc_svc.c_str(), L"Microsoft Corporation", sys, 10, 0.0, 500, false, 0, 0.0,
                                    6, 120, 0, kNormal, 0, ProcessCategory::Background));

    // Windows processes
    s.processes.push_back(make_proc(4, 0, L"System", L"System", L"", L"Microsoft Corporation", sys, 0, 0.1, 0,
                                    false, 0, 0.0, 180, 0, 0, kNormal, ProcessFlags::Protected,
                                    ProcessCategory::Windows));
    s.processes.push_back(make_proc(120, 4, L"Registry", L"Registry", L"", L"Microsoft Corporation", sys, 0,
                                    0.0, 0, false, 0, 0.0, 4, 0, 0, kNormal, ProcessFlags::Protected,
                                    ProcessCategory::Windows));
    s.processes.push_back(make_proc(500, 4, L"wininit.exe", L"Windows Start-Up Application", L"",
                                    L"Microsoft Corporation", sys, 4, 0.0, 0, false, 0, 0.0, 3, 180, 0,
                                    kNormal, ProcessFlags::Protected, ProcessCategory::Windows));
    s.processes.push_back(make_proc(600, 500, L"csrss.exe", L"Client Server Runtime Process", L"",
                                    L"Microsoft Corporation", sys, 8, 0.1, 0, false, 0, 0.0, 14, 460, 0,
                                    kNormal, ProcessFlags::Protected, ProcessCategory::Windows));
    s.processes.push_back(make_proc(640, 500, L"services.exe", L"Services and Controller app", L"",
                                    L"Microsoft Corporation", sys, 12, 0.0, 0, false, 0, 0.0, 9, 420, 0,
                                    kNormal, ProcessFlags::Protected, ProcessCategory::Windows));
    s.processes.push_back(make_proc(700, 640, L"lsass.exe", L"Local Security Authority Process", L"",
                                    L"Microsoft Corporation", sys, 18, 0.1, 0, false, 0, 0.0, 16, 980, 0,
                                    kNormal, ProcessFlags::Protected, ProcessCategory::Windows));
    s.processes.push_back(make_proc(760, 500, L"fontdrvhost.exe", L"User-mode Font Driver Host", L"",
                                    L"Microsoft Corporation", sys, 6, 0.0, 0, false, 0, 0.0, 5, 190, 1,
                                    kNormal, ProcessFlags::Protected, ProcessCategory::Windows));
    s.processes.push_back(make_proc(900, 640, L"dwm.exe", L"Desktop Window Manager", L"",
                                    L"Microsoft Corporation", L"Window Manager\\DWM-1", 140, 0.9, 0, false, 0,
                                    1.1, 24, 860, 1, kNormal, ProcessFlags::Protected,
                                    ProcessCategory::Windows));
    s.processes.push_back(make_proc(1500, 4, L"Memory Compression", L"Memory Compression", L"",
                                    L"Microsoft Corporation", sys, 210, 0.2, 0, false, 0, 0.0, 0, 0, 0,
                                    kNormal, ProcessFlags::Protected, ProcessCategory::Windows));
    s.processes.push_back(make_proc(1000, 640, L"svchost.exe", L"Service Host: Audio Endpoint Builder", L"",
                                    L"Microsoft Corporation", sys, 24, 0.2, 8000, false, 0, 0.0, 18, 640, 0,
                                    kNormal, 0, ProcessCategory::Windows));
    s.processes.push_back(make_proc(1012, 640, L"svchost.exe", L"Service Host: Network Service", L"",
                                    L"Microsoft Corporation", L"NT AUTHORITY\\NETWORK SERVICE", 32, 0.3, 12000,
                                    true, 900000, 0.0, 22, 780, 0, kNormal, 0, ProcessCategory::Windows));
    s.processes.push_back(make_proc(1024, 640, L"svchost.exe", L"Service Host: Windows Update", L"",
                                    L"Microsoft Corporation", sys, 46, 0.7, 40000, true, 4000000, 0.0, 26, 720,
                                    0, kNormal, 0, ProcessCategory::Windows));

    // Best-effort top-level windows (used by grouping and "Bring to front").
    auto add_win = [&](uint32_t pid, uintptr_t hwnd, const wchar_t* title) {
        core::WindowInfo w;
        w.pid = pid;
        w.hwnd = hwnd;
        w.title = title;
        w.class_name = L"Chrome_WidgetWin_1";
        s.windows.push_back(w);
    };
    add_win(3000, 0x1000, L"Program Manager");
    add_win(4100, 0x1001, L"Microsoft Edge");
    add_win(5200, 0x1002, L"Spotify");
    add_win(6100, 0x1003, L"Discord");
    add_win(7000, 0x1004, L"LightMusic");
    add_win(8000, 0x1005, L"LightTaskMgr");
    add_win(9100, 0x1006, L"LightTaskMgr - Visual Studio Code");
    // No window for Steam (tray-only) or PC Manager (packaged): both must
    // still classify as Apps structurally.

    // Totals (~CPU 19%, 8.3 GB of 15.9 GB); rebuild_groups fills the sums and
    // derives the exact same Apps/Background/Windows groups as production.
    s.totals.cpu_percent = 15.0;
    s.totals.mem_bytes = 6200ULL * kMB;
    s.totals.mem_percent = 38.9;
    s.totals.disk_percent = 3.2;
    s.totals.disk_read_bps = 420000;
    s.totals.disk_write_bps = 210000;
    s.totals.net_percent = 0.9;
    s.totals.net_sent_bps = 900000;
    s.totals.net_recv_bps = 3100000;
    s.totals.gpu_percent = 8.4;
    s.totals.process_count = static_cast<uint32_t>(s.processes.size());
    s.totals.thread_count = 1842;
    s.totals.handle_count = 61230;
    core::rebuild_groups(s);
    return s;
}

platform::PerformanceData make_fake_perf()
{
    const uint64_t GB = 1024ULL * 1024ULL * 1024ULL;
    platform::PerformanceData p;
    p.cpu_percent = 4.0;
    p.cpu_speed_mhz = 4200;
    p.cpu_model = L"AMD Ryzen 5 3600 6-Core Processor";
    p.cpu_base_mhz = 3600;
    p.sockets = 1;
    p.cores = 6;
    p.logical = 12;
    p.l1_kb = 384;
    p.l2_kb = 3072;
    p.l3_kb = 32768;
    p.virtualization = true;
    p.virtualization_text = L"Enabled";
    p.per_core_percent = { 9.0, 7.5, 3.0, 4.5, 2.0, 5.0, 1.5, 6.0, 3.5, 2.5, 4.0, 5.5 };
    for (int i = 0; i < 12; ++i) {
        for (int k = 0; k < 60; ++k) {
            const double t = static_cast<double>(k + i * 3);
            const double base = p.per_core_percent[static_cast<size_t>(i)];
            const double v = k == 0 ? base
                                    : std::max(0.0, std::min(100.0, base + std::sin(t * 0.31) * (base * 0.6 + 1.5)));
            p.per_core_hist[i][k] = static_cast<float>(v);
        }
    }

    p.mem_total = static_cast<uint64_t>(15.9 * 1024.0 * kMB);
    p.mem_used = static_cast<uint64_t>(8.5 * 1024.0 * kMB);
    p.mem_available = static_cast<uint64_t>(7.4 * 1024.0 * kMB);
    p.mem_committed = static_cast<uint64_t>(14.1 * 1024.0 * kMB);
    p.mem_commit_limit = static_cast<uint64_t>(30.9 * 1024.0 * kMB);
    p.mem_cached = static_cast<uint64_t>(3.0 * 1024.0 * kMB);
    p.mem_hardware_reserved = static_cast<uint64_t>(74.9 * kMB);
    p.mem_paged_pool = static_cast<uint64_t>(867.0 * kMB);
    p.mem_nonpaged_pool = static_cast<uint64_t>(646.0 * kMB);
    p.mem_used_percent = 53.4;
    p.mem_speed_mhz = 3000;
    p.mem_slots = 4;
    p.mem_slots_used = 2;
    p.mem_type = L"DDR4";
    p.mem_form_factor = L"DIMM";

    p.uptime_ms = ((static_cast<uint64_t>(2 * 24 + 17) * 3600ULL) + 19ULL * 60ULL + 51ULL) * 1000ULL;
    p.process_count = 245;
    p.thread_count = 3781;
    p.handle_count = 138340;

    auto make_disk = [&](const wchar_t* label, const wchar_t* model, const wchar_t* bus,
                         const wchar_t* type_text, bool ssd, double active, uint64_t read_bps,
                         uint64_t write_bps, double avg_ms, uint64_t cap_gb, bool sys_disk, bool page,
                         double wave_amp, int wave_phase) {
        platform::DiskPerf d;
        d.label = label;
        d.model = model;
        d.bus = bus;
        d.type_text = type_text;
        d.is_ssd = ssd;
        d.capacity_bytes = cap_gb * GB;
        d.formatted_bytes = (cap_gb > 1 ? cap_gb - 1 : 1) * GB;
        d.system_disk = sys_disk;
        d.page_file = page;
        d.active_percent = active;
        d.read_bps = read_bps;
        d.write_bps = write_bps;
        d.avg_response_ms = avg_ms;
        for (int i = 0; i < 60; ++i) {
            const double t = static_cast<double>(i + wave_phase);
            const float a = i == 0 ? static_cast<float>(active)
                                   : static_cast<float>(std::max(0.0, active + std::abs(std::sin(t * 0.33)) * wave_amp));
            const float r = static_cast<float>(std::max(0.0, static_cast<double>(read_bps) / (1024.0 * 1024.0) *
                                                                (0.4 + 0.9 * std::abs(std::sin(t * 0.25)))));
            const float w = static_cast<float>(std::max(0.0, static_cast<double>(write_bps) / (1024.0 * 1024.0) *
                                                                (0.3 + 0.8 * std::abs(std::cos(t * 0.21)))));
            d.active_hist[i] = i == 0 ? static_cast<float>(active) : a;
            d.read_hist[i] = i == 0 ? static_cast<float>(static_cast<double>(read_bps) / (1024.0 * 1024.0)) : r;
            d.write_hist[i] = i == 0 ? static_cast<float>(static_cast<double>(write_bps) / (1024.0 * 1024.0)) : w;
        }
        return d;
    };
    p.disks.push_back(make_disk(L"Disk 0 (C: D:)", L"Samsung SSD 990 PRO 2TB", L"NVMe", L"SSD (NVMe)", true,
                                1.3, 5 * 1024 * 1024, 2 * 1024 * 1024, 0.4, 1863, true, true, 2.5, 3));
    p.disks.push_back(make_disk(L"Disk 1 (E:)", L"TEAM T253512GB", L"SATA", L"SSD (SATA)", true,
                                0.0, 0, 0, 0.0, 477, false, false, 0.0, 0));
    p.disks.push_back(make_disk(L"Disk 2 (F:)", L"ST2000DM008-2FR102", L"SATA", L"HDD (SATA)", false,
                                0.0, 0, 0, 0.0, 1863, false, false, 0.0, 1));

    platform::NetPerf n0;
    n0.name = L"Ethernet";
    n0.description = L"Realtek(R) PCI(e) Ethernet Controller";
    n0.connection_type = L"Ethernet";
    n0.ipv4 = L"192.168.100.2";
    n0.ipv6 = L"2803:9800:b1cb:7eb6:8adb:253c:6bbf:3749";
    n0.link_bps = 1000000000ULL;
    n0.up = true;
    n0.sent_bps = 3000;  // 24 Kbps
    n0.recv_bps = 6000;  // 48 Kbps
    n0.util_percent = 0.01;
    for (int i = 0; i < 60; ++i) {
        const double t = static_cast<double>(i);
        const double spike = (i == 16 || i == 9 || i == 6 || i == 3) ? 0.62 - (i % 5) * 0.08 : 0.0;
        n0.sent_hist[i] = i == 0 ? 0.024f : static_cast<float>(std::max(0.0, spike * 0.25 + 0.02 * std::abs(std::sin(t * 0.4))));
        n0.recv_hist[i] = i == 0 ? 0.048f : static_cast<float>(std::max(0.0, (i % 13 == 0 ? 0.35 : 0.0) +
                                                                             0.03 + spike * 0.3 + 0.08 * std::abs(std::cos(t * 0.17))));
    }
    p.nets.push_back(n0);

    platform::GpuPerf g0;
    g0.name = L"AMD Radeon RX 6600 XT";
    g0.util_percent = 19.0;
    g0.dedicated_bytes = static_cast<uint64_t>(1.2 * 1024.0 * kMB);
    g0.shared_bytes = static_cast<uint64_t>(0.2 * 1024.0 * kMB);
    g0.dedicated_total_bytes = 8ULL * GB;
    g0.shared_total_bytes = 16ULL * GB / 2;
    g0.driver_version = L"32.0.21045.35002";
    g0.driver_date = L"10-Dec-26";
    g0.temperature_c = 41.0;
    for (int i = 0; i < 60; ++i) {
        const double t = static_cast<double>(i);
        g0.util_hist[i] = i == 0 ? 19.0f : static_cast<float>(std::max(0.0, 15.0 + std::sin(t * 0.4) * 6.0));
        g0.dedicated_used_hist[i] = i == 0 ? 15.0f : static_cast<float>(std::max(0.0, 15.0 + std::sin(t * 0.3) * 1.2));
        g0.shared_used_hist[i] = i == 0 ? 2.5f : static_cast<float>(std::max(0.0, 2.5 + std::cos(t * 0.35) * 0.8));
    }
    auto make_engine = [&](const wchar_t* name, double pct, double amp, double phase) {
        platform::GpuEnginePerf e;
        e.name = name;
        e.util_percent = pct;
        for (int i = 0; i < 60; ++i) {
            const double t = static_cast<double>(i);
            e.hist[i] = i == 0 ? static_cast<float>(pct)
                               : static_cast<float>(std::max(0.0, pct + std::sin(t * 0.38 + phase) * amp));
        }
        return e;
    };
    g0.engines.push_back(make_engine(L"3D", 19.0, 7.0, 0.0));
    g0.engines.push_back(make_engine(L"Copy", 0.0, 0.4, 1.0));
    g0.engines.push_back(make_engine(L"Compute", 0.0, 0.2, 2.0));
    g0.engines.push_back(make_engine(L"Compute", 0.0, 0.2, 3.0));
    g0.engines[2].name = L"Compute 0";
    g0.engines[3].name = L"Compute 1";
    p.gpus.push_back(g0);
    p.npu_present = false;
    p.npu_percent = 0.0;

    // History rings: index 0 = newest. Plausible wave around current values.
    for (int i = 0; i < 60; ++i) {
        const double t = static_cast<double>(i);
        const float wave = static_cast<float>(std::sin(t * 0.35));
        const float cpu = static_cast<float>(std::max(2.0, 4.0 + wave * 2.0 + std::sin(t * 0.12) * 1.2));
        p.cpu_hist[i] = i == 0 ? 4.0f : cpu;
        p.mem_hist[i] = i == 0 ? 53.4f : static_cast<float>(53.4 - i * 0.03);
        p.disk_hist[i] = i == 0 ? 1.3f : static_cast<float>(std::max(0.0, 1.3 + std::cos(t * 0.5) * 1.0));
        p.net_hist[i] = i == 0 ? 0.01f : static_cast<float>(std::max(0.0, 0.01 + wave * 0.05));
        p.gpu_hist[i] = i == 0 ? 19.0f : static_cast<float>(std::max(0.0, 15.0 + std::sin(t * 0.3) * 5.0));
        p.npu_hist[i] = 0.0f;
        p.disk_read_hist[i] = i == 0 ? 5.0f : static_cast<float>(std::max(0.0, 5.0 + wave * 4.0));
        p.disk_write_hist[i] = i == 0 ? 2.0f : static_cast<float>(std::max(0.0, 2.0 + std::cos(t * 0.4) * 1.5));
        p.net_sent_hist[i] = i == 0 ? 0.024f : static_cast<float>(std::max(0.0, 0.024 + wave * 0.05));
        p.net_recv_hist[i] = i == 0 ? 0.048f : static_cast<float>(std::max(0.0, 0.048 + std::cos(t * 0.28) * 0.06));
    }
    return p;
}

} // namespace

namespace platform {
ServiceEntry make_service(const wchar_t* name, const wchar_t* display, const wchar_t* desc,
                          uint32_t pid, ServiceState state, const wchar_t* group,
                          const wchar_t* start_type, bool can_stop)
{
    ServiceEntry s;
    s.name = name;
    s.display_name = display;
    s.description = desc;
    s.pid = pid;
    s.state = state;
    s.group = group;
    s.start_type = start_type;
    s.can_stop = can_stop;
    return s;
}

std::vector<ServiceEntry> make_fake_services()
{
    using S = ServiceState;
    return {
        make_service(L"AudioSrv", L"Audio Endpoint Builder", L"Manages audio devices and effects for Windows audio sessions.",
                     1000, S::Running, L"AudioServiceGroup", L"Automatic", true),
        make_service(L"BITS", L"Background Intelligent Transfer Service", L"Transfers files in the background using idle network bandwidth.",
                     0, S::Stopped, L"NetworkService", L"Manual", false),
        make_service(L"CryptSvc", L"Cryptographic Services", L"Provides cryptography services such as catalog signing and key management.",
                     1000, S::Running, L"NetworkService", L"Automatic", true),
        make_service(L"Dhcp", L"DHCP Client", L"Registers and updates IP addresses and DNS records for this computer.",
                     1012, S::Running, L"TDI", L"Automatic", true),
        make_service(L"Dnscache", L"DNS Client", L"Caches DNS names and registers the full computer name.",
                     1012, S::Running, L"NetworkService", L"Automatic", true),
        make_service(L"EventLog", L"Windows Event Log", L"Manages events and event logs from Windows and applications.",
                     1000, S::Running, L"Event Log", L"Automatic", true),
        make_service(L"LanmanServer", L"Server", L"Supports file, print and named-pipe sharing over the network.",
                     1000, S::Running, L"NetworkService", L"Automatic", true),
        make_service(L"LanmanWorkstation", L"Workstation", L"Creates and maintains client network connections to remote servers.",
                     1012, S::Running, L"NetworkService", L"Automatic", true),
        make_service(L"Schedule", L"Task Scheduler", L"Lets users configure and schedule automated tasks on this computer.",
                     1000, S::Running, L"PlugPlay", L"Automatic", true),
        make_service(L"Spooler", L"Print Spooler", L"Loads files to memory for later printing.",
                     0, S::Stopped, L"SpoolerGroup", L"Manual", false),
        make_service(L"Themes", L"Themes", L"Provides user experience theme management.",
                     1000, S::Running, L"Session Manager", L"Automatic", true),
        make_service(L"WSearch", L"Windows Search", L"Provides content indexing and property caching for files and email.",
                     2100, S::Running, L"SearchIndexer", L"Automatic (Delayed)", true),
        make_service(L"wuauserv", L"Windows Update", L"Enables detection and download of updates for Windows.",
                     0, S::Stopped, L"NetworkService", L"Manual", false),
    };
}
} // namespace platform

namespace {

StartupEntry make_startup(const wchar_t* name, const wchar_t* command, const wchar_t* publisher,
                          const wchar_t* location, StartupSource source, StartupScope scope, bool enabled)
{
    StartupEntry e;
    e.name = name;
    e.command = command;
    e.exe_path = L"C:\\FakePrograms\\" + std::wstring(name) + L".exe";
    e.publisher = publisher;
    e.location = location;
    e.impact = L"Not measured";
    e.source = source;
    e.scope = scope;
    e.enabled = enabled;
    return e;
}

std::vector<StartupEntry> make_fake_startup()
{
    using SS = StartupSource;
    using SC = StartupScope;
    return {
        make_startup(L"Spotify", L"\"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe\" --autostart",
                     L"Spotify AB", L"HKCU Run", SS::RunRegistry, SC::User, true),
        make_startup(L"Discord", L"\"C:\\Users\\Tester\\AppData\\Local\\Discord\\Update.exe\" --processStart Discord.exe",
                     L"Discord Inc.", L"HKCU Run", SS::RunRegistry, SC::User, true),
        make_startup(L"Steam", L"\"C:\\Program Files (x86)\\Steam\\steam.exe\" -silent",
                     L"Valve Corporation", L"HKCU Run", SS::RunRegistry, SC::User, true),
        make_startup(L"Microsoft OneDrive", L"\"C:\\Users\\Tester\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe\" /background",
                     L"Microsoft Corporation", L"HKLM Run", SS::RunRegistry, SC::Machine, true),
        make_startup(L"SecurityHealth", L"%windir%\\system32\\SecurityHealthSystray.exe",
                     L"Microsoft Corporation", L"HKLM Run (32-bit)", SS::RunRegistry, SC::Machine, true),
        make_startup(L"Realtek Audio Console", L"\"C:\\Program Files\\Realtek\\Audio\\RtkAudUService64.exe\" -background",
                     L"Realtek Semiconductor", L"HKLM Run", SS::RunRegistry, SC::Machine, false),
        make_startup(L"Teams", L"\"C:\\Users\\Tester\\AppData\\Local\\Microsoft\\Teams\\update.exe\" --processStart \"Teams.exe\"",
                     L"Microsoft Corporation", L"Startup folder (user)", SS::StartupFolder, SC::User, true),
        make_startup(L"LightMusic", L"\"C:\\Program Files\\LightMusic\\LightMusic.exe\" --minimized",
                     L"LightSuite", L"Startup folder (user)", SS::StartupFolder, SC::User, false),
    };
}

std::vector<UserSession> make_fake_users()
{
    UserSession a;
    a.session_id = 1;
    a.user = L"DESKTOP-LIGHT\\Alex";
    a.state = L"Active";
    a.active = true;
    a.pids = { 4100, 4120, 5200, 6100, 7000, 8000, 3000, 9100, 2000, 2200, 2300 };
    a.cpu_percent = 13.9;
    a.mem_bytes = 1545ULL * kMB;
    a.disk_read_bps = 400000;
    a.disk_write_bps = 200000;
    a.net_sent_bps = 900000;
    a.net_recv_bps = 3100000;
    a.gpu_percent = 8.4;
    UserSession b;
    b.session_id = 2;
    b.user = L"DESKTOP-LIGHT\\Guest";
    b.state = L"Disconnected";
    b.active = false;
    b.pids = { 2100 };
    b.cpu_percent = 0.5;
    b.mem_bytes = 88ULL * kMB;
    b.disk_read_bps = 20000;
    b.disk_write_bps = 10000;
    b.net_sent_bps = 0;
    b.net_recv_bps = 0;
    b.gpu_percent = 0.0;
    return { a, b };
}

std::vector<core::HistoryEntry> make_fake_history()
{
    auto make = [](const wchar_t* name, uint64_t cpu_s, uint64_t disk_mb, uint64_t last_ms, uint64_t first_ms) {
        core::HistoryEntry e;
        e.name = name;
        e.cpu_time_100ns = cpu_s * 10000000ULL;
        e.disk_bytes = disk_mb * kMB;
        e.net_bytes = 0;
        e.last_seen_ms = last_ms;
        e.first_seen_ms = first_ms;
        return e;
    };
    const uint64_t now = 1798400000000ULL;
    const uint64_t hour = 3600000ULL;
    return {
        make(L"msedge.exe", 1420, 860, now - 1000, now - 30 * hour),
        make(L"Spotify.exe", 610, 120, now - 2000, now - 26 * hour),
        make(L"Discord.exe", 980, 210, now - 1500, now - 28 * hour),
        make(L"LightMusic.exe", 140, 40, now - 3000, now - 12 * hour),
        make(L"LightTaskMgr.exe", 35, 5, now - 500, now - 12 * hour),
        make(L"Code.exe", 720, 180, now - 4000, now - 30 * hour),
        make(L"explorer.exe", 95, 25, now - 800, now - 30 * hour),
        make(L"svchost.exe", 180, 60, now - 900, now - 30 * hour),
        make(L"SearchIndexer.exe", 75, 350, now - 6000, now - 30 * hour),
        make(L"steam.exe", 45, 90, now - 7000, now - 20 * hour),
    };
}

CleanerInfo make_fake_cleaner()
{
    CleanerInfo c;
    c.installed = true;
    c.exe_path = L"C:\\Program Files\\LightCleaner\\LightCleaner.exe";
    c.running = false;
    c.link_fresh = true;
    c.last_clean = L"1.1 GB";
    c.status_text = L"Boost";
    return c;
}

// ------------------------------------------------------------ case plumbing

struct RenderWindow {
    MainWindow w;
    int dpi = 96;
    int logical_w = core::kDefaultWindowW;
    int logical_h = core::kDefaultWindowH;
};

const struct {
    const wchar_t* screen;
    int page;
} kScreens[] = {
    { L"processes", MainWindow::PageProcesses },     { L"performance", MainWindow::PagePerformance },
    { L"history", MainWindow::PageHistory },         { L"startup", MainWindow::PageStartup },
    { L"users", MainWindow::PageUsers },             { L"details", MainWindow::PageDetails },
    { L"services", MainWindow::PageServices },       { L"cleaner", MainWindow::PageCleaner },
    { L"settings", MainWindow::PageSettings },
    { L"perf-memory", MainWindow::PagePerformance }, { L"perf-disk", MainWindow::PagePerformance },
    { L"perf-net", MainWindow::PagePerformance },    { L"perf-gpu", MainWindow::PagePerformance },
    { L"quick", -1 }, // tray quick-panel flyout (drawn standalone, not a page)
    { L"processes-tree", MainWindow::PageProcesses },
    { L"settings-probalance", MainWindow::PageSettings },
    { L"perf-percore", MainWindow::PagePerformance },
    { L"perf-single-core", MainWindow::PagePerformance },
    { L"performance-all", MainWindow::PagePerformance },
    { L"performance-all-scrolled", MainWindow::PagePerformance },
    { L"header-busy", MainWindow::PageProcesses },
    { L"rules", MainWindow::PageRules },
    { L"finder", MainWindow::PageFinder },
    { L"finder-results", MainWindow::PageFinder },
    { L"finder-multi", MainWindow::PageFinder },
    { L"unlocker", -1 },       // compact Unlocker window (drawn standalone)
    { L"unlocker-empty", -1 }, // Unlocker empty state (no locking processes)
};
const int kScreenCount = static_cast<int>(sizeof(kScreens) / sizeof(kScreens[0]));

int page_for_screen(const wchar_t* screen)
{
    for (int i = 0; i < kScreenCount; ++i)
        if (wcscmp(kScreens[i].screen, screen) == 0)
            return kScreens[i].page;
    return -1;
}

void seed_fakes()
{
    g_fx = HarnessFakes{};
    g_fx.cleaner = make_fake_cleaner();
    g_fx.services = platform::make_fake_services();
    g_fx.startup = make_fake_startup();
    g_fx.users = make_fake_users();
}

void init_window(RenderWindow& ctx, bool dark, int dpi)
{
    seed_fakes();
    MainWindow& w = ctx.w;
    ctx.dpi = dpi;
    w.theme_ = load_theme(dark ? 2 : 1); // forced dark/light for deterministic renders
    w.dpi_ = dpi;
    w.client_w_ = scale_px(ctx.logical_w, dpi);
    w.client_h_ = scale_px(ctx.logical_h, dpi);
    w.fonts_ = make_ui_fonts(dpi, 100);
    w.icon_sidebar_ = create_themed_app_icon(w.theme_, w.s(24));
    w.settings_ = core::Settings{};
    w.settings_.theme_mode = dark ? 2 : 1;
    w.page_ = MainWindow::PageProcesses;
    w.focus_ = MainWindow::FocusNone;
    w.search_edit_ = TextEdit{};
    w.status_.clear();
    w.status_sticky_ = false;
    w.caret_blink_ = CaretBlink{};
    w.processes_view_ = ProcessesViewState{};
    w.performance_view_ = PerformanceViewState{};
    w.history_view_ = HistoryViewState{};
    w.startup_view_ = StartupViewState{};
    w.users_view_ = UsersViewState{};
    w.details_view_ = DetailsViewState{};
    w.services_view_ = ServicesViewState{};
    w.cleaner_view_ = CleanerViewState{};
    w.settings_view_ = SettingsViewState{};
    w.rules_view_ = RulesViewState{};
    w.finder_view_ = FinderViewState{};
    w.finder_cancel_.reset();
    w.finder_scan_seq_ = 0;
    w.rule_engine_.reset();
    w.probalance_ = core::ProBalanceEngine{};
    w.probalance_cfg_ = core::ProBalanceConfig{};
    w.probalance_notice_.clear();
    w.probalance_notice_pid_ = 0;
    w.boost_pending_ = false;
    w.boost_seen_busy_ = false;
    w.boost_request_tick_ = 0;
    w.modifier_ctrl_ = false;
    w.modifier_shift_ = false;
    w.mouse_ = POINT{ -100000, -100000 };
    w.snapshot_ = make_fake_snapshot();
    w.perf_data_ = make_fake_perf();
    w.services_ = g_fx.services;
    w.startup_ = g_fx.startup;
    w.user_sessions_ = g_fx.users;
    w.history_ = make_fake_history();
    w.cleaner_ = g_fx.cleaner;
    w.taskmgr_replace_ = g_fx.taskmgr_replace;
    w.alerts_.reset();
    w.relayout();
}

core::FileLockEntry fake_lock_entry(uint32_t pid, const wchar_t* name, const wchar_t* display, const wchar_t* user,
                                    const wchar_t* path, const wchar_t* type, uint64_t handle, bool can_close,
                                    const wchar_t* hint)
{
    core::FileLockEntry e;
    e.pid = pid;
    e.name = name;
    e.display_name = display;
    e.user = user;
    e.path = path;
    e.handle_type = type;
    e.handle_value = handle;
    e.can_close = can_close;
    e.close_hint = hint;
    return e;
}

void apply_main_case(RenderWindow& ctx, const wchar_t* screen)
{
    MainWindow& w = ctx.w;
    const int page = page_for_screen(screen);
    if (page >= 0)
        w.page_ = page;
    // Performance sub-screens select a specific resource card before painting.
    struct PerfSelect { const wchar_t* screen; int kind; int index; };
    static const PerfSelect kPerfSel[] = {
        { L"perf-memory", 1, 0 }, { L"perf-disk", 2, 0 }, { L"perf-net", 3, 0 }, { L"perf-gpu", 4, 0 },
    };
    for (const PerfSelect& ps : kPerfSel) {
        if (wcscmp(screen, ps.screen) == 0) {
            w.performance_view_.selected_kind = ps.kind;
            w.performance_view_.selected_index = ps.index;
        }
    }
    if (wcscmp(screen, L"processes-tree") == 0) {
        // Tree mode, multi-selection and a ProBalance restrained notice/badge.
        w.settings_.process_tree_mode = true;
        w.settings_.process_tree_expand_set = true;
        w.settings_.process_tree_expanded = L"4,500,640,900,3000,4100";
        w.processes_view_ = ProcessesViewState{};
        w.processes_view_.tree_mode = true;
        w.processes_view_.tree_expand_initialized = true;
        w.processes_view_.tree_expanded = { 4, 500, 640, 900, 3000, 4100 };
        w.processes_view_.selected_pids = { 4100, 4120, 5200 };
        w.processes_view_.selected_pid = 5200;
        w.probalance_.restrained_[4120] = core::ProBalanceEngine::Entry{ 0x20, 1000, L"msedge.exe" };
        w.probalance_notice_ = L"ProBalance lowered msedge.exe to Below normal while CPU is busy.";
        w.probalance_notice_pid_ = 4120;
    }
    if (wcscmp(screen, L"settings-probalance") == 0) {
        w.settings_.probalance_enabled = true;
        w.settings_.probalance_threshold = 75;
        w.settings_view_.scroll = 100000; // clamps to bottom: ProBalance + About
    }
    if (wcscmp(screen, L"perf-percore") == 0) {
        w.performance_view_.selected_kind = 0;
        w.settings_.perf_cpu_mode = 1;
    }
    if (wcscmp(screen, L"perf-single-core") == 0) {
        w.performance_view_.selected_kind = 0;
        w.settings_.perf_cpu_mode = 2;
        w.settings_.perf_cpu_core = 5;
    }
    if (wcscmp(screen, L"performance-all") == 0 || wcscmp(screen, L"performance-all-scrolled") == 0) {
        w.settings_.perf_all_graphs = true;
        if (wcscmp(screen, L"performance-all-scrolled") == 0) {
            const platform::DiskPerf d0 = w.perf_data_.disks.empty() ? platform::DiskPerf{} : w.perf_data_.disks[0];
            const platform::GpuPerf g0 = w.perf_data_.gpus.empty() ? platform::GpuPerf{} : w.perf_data_.gpus[0];
            for (int i = 0; i < 6; ++i)
                w.perf_data_.disks.push_back(d0);
            for (int i = 0; i < 2; ++i)
                w.perf_data_.gpus.push_back(g0);
            w.performance_view_.all_scroll = w.s(300);
        }
    }
    if (wcscmp(screen, L"header-busy") == 0) {
        w.cleaner_.running = true;
        w.cleaner_.link_fresh = true;
        w.cleaner_.status_text = L"Boost";
        w.cleaner_.busy = false;
        w.boost_pending_ = true;
        w.boost_seen_busy_ = false;
        w.boost_request_tick_ = GetTickCount64();
    }
    if (wcscmp(screen, L"rules") == 0) {
        core::Rule r1;
        r1.id = 1;
        r1.match = L"Spotify.exe";
        r1.priority_class = 0x4000;
        r1.efficiency = 1;
        r1.watchdog_enabled = true;
        r1.cpu_threshold = 70;
        r1.duration_s = 10;
        r1.watchdog_action = core::RuleWatchAction::Efficiency;
        core::Rule r2;
        r2.id = 2;
        r2.match = L"C:\\Program Files\\LightSuite\\*.exe";
        r2.match_path = true;
        r2.enabled = false;
        r2.affinity_mask = 0xFF;
        r2.watchdog_enabled = true;
        r2.cpu_threshold = 85;
        r2.duration_s = 5;
        r2.watchdog_action = core::RuleWatchAction::SmartTrim;
        core::Rule r3;
        r3.id = 3;
        r3.match = L"msedge.exe";
        r3.priority_class = 0x40;
        w.settings_.rules = { r1, r2, r3 };
    }
    if (wcscmp(screen, L"finder-results") == 0) {
        FinderViewState& f = w.finder_view_;
        f.path_edit.set(L"C:\\Users\\Tester\\Documents\\report.xlsx");
        f.searched = true;
        f.result_path = L"C:\\Users\\Tester\\Documents\\report.xlsx";
        f.status_line = L"Found 4 processes using this path.";
        f.needs_admin_hint = true;
        f.entries.push_back(fake_lock_entry(
            5200, L"Spotify.exe", L"Spotify", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe", L"File", 0x1A4, true, L""));
        f.entries.push_back(fake_lock_entry(
            4100, L"msedge.exe", L"Microsoft Edge", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"File", 0, false,
            L"Close handle is only available for handles found by the deep handle scan; end the task instead."));
        f.entries.push_back(fake_lock_entry(
            6100, L"Discord.exe", L"Discord", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe", L"File", 0x2B0, true, L""));
        f.entries.push_back(fake_lock_entry(4, L"System", L"System", L"NT AUTHORITY\\SYSTEM", L"", L"File", 0, false,
                                            L"Protected system process"));
        f.selected = 0;
    }
    if (wcscmp(screen, L"finder-multi") == 0) {
        FinderViewState& f = w.finder_view_;
        f.multi = true;
        f.searched = true;
        FinderPathState g1;
        g1.path = L"C:\\Users\\Tester\\Documents\\report.xlsx";
        g1.done = true;
        g1.count = 2;
        FinderPathState g2;
        g2.path = L"C:\\Users\\Tester\\Downloads";
        g2.done = true;
        g2.count = 0;
        FinderPathState g3;
        g3.path = L"D:\\Archive\\Q4";
        g3.done = true;
        g3.error = L"Path not found: D:\\Archive\\Q4";
        f.paths = { g1, g2, g3 };
        core::FileLockEntry e1 = fake_lock_entry(
            5200, L"Spotify.exe", L"Spotify", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe", L"File", 0x1A4, true, L"");
        e1.matched_path = g1.path;
        core::FileLockEntry e2 = fake_lock_entry(
            4100, L"msedge.exe", L"Microsoft Edge", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"File", 0, false,
            L"Close handle is only available for handles found by the deep handle scan; end the task instead.");
        e2.matched_path = g1.path;
        f.entries = { e1, e2 };
        f.selected = 0;
        f.result_path = g1.path;
        f.status_line = L"Found 2 processes across 3 paths. 1 path could not be searched.";
        f.needs_admin_hint = true;
    }
    w.mouse_ = POINT{ -100000, -100000 };
}

// ------------------------------------------------------- unlocker fixtures

UnlockerLayout unlocker_render_layout(int dpi)
{
    return unlocker_layout(dpi, MulDiv(kUnlockerWidthLogical, dpi, 96), MulDiv(kUnlockerHeightLogical, dpi, 96));
}

UnlockerViewState make_fake_unlocker_state(bool empty)
{
    UnlockerViewState st;
    st.path = L"C:\\Users\\Tester\\Documents\\Quarterly Reports\\Final Budget 2026 - Approved Copy.xlsx";
    if (!empty) {
        st.entries.push_back(fake_lock_entry(
            5200, L"Spotify.exe", L"Spotify", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe", L"File", 0x1A4, true, L""));
        st.entries.push_back(fake_lock_entry(
            4100, L"msedge.exe", L"Microsoft Edge", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"File", 0, false,
            L"Close handle is only available for handles found by the deep handle scan; end the task instead."));
        st.entries.push_back(fake_lock_entry(
            6100, L"Discord.exe", L"Discord", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe", L"Section", 0x2B0, true, L""));
        st.entries.push_back(fake_lock_entry(
            7804, L"EXCEL.EXE", L"Microsoft Excel", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Program Files\\Microsoft Office\\root\\Office16\\EXCEL.EXE", L"File", 0x3C8, true, L""));
        st.entries.push_back(fake_lock_entry(
            9102, L"WINWORD.EXE", L"Microsoft Word", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Program Files\\Microsoft Office\\root\\Office16\\WINWORD.EXE", L"File", 0, false,
            L"Close handle is not supported for this handle type."));
        st.entries.push_back(fake_lock_entry(
            14400, L"OneDrive.exe", L"Microsoft OneDrive", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe", L"File", 0x7A0, true, L""));
        st.entries.push_back(fake_lock_entry(
            4, L"System", L"System", L"NT AUTHORITY\\SYSTEM", L"", L"File", 0, false, L"Protected system process"));
        st.entries.push_back(fake_lock_entry(
            22116, L"explorer.exe", L"Windows Explorer", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Windows\\explorer.exe", L"File", 0x90, true, L""));
        st.entries.push_back(fake_lock_entry(
            26480, L"SearchIndexer.exe", L"Windows Search Indexer", L"NT AUTHORITY\\SYSTEM",
            L"C:\\Windows\\System32\\SearchIndexer.exe", L"File", 0, false, L"Requires SYSTEM access."));
        st.entries.push_back(fake_lock_entry(
            31204, L"Teams.exe", L"Microsoft Teams", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Local\\Microsoft\\Teams\\current\\Teams.exe", L"Section", 0x4D2, true,
            L""));
        st.selected = 0;
        st.action = UnlockerAction::Delete;
        st.status = L"10 processes are locking this path.";
    } else {
        st.status = L"No processes are locking this path.";
    }
    unlocker_compute_flags(st);
    return st;
}

void render_unlocker_case(RenderWindow& ctx, HDC dc, int dpi, bool empty)
{
    const UnlockerLayout layout = unlocker_render_layout(dpi);
    UnlockerViewState state = make_fake_unlocker_state(empty);
    Canvas c;
    if (!c.begin(dc, layout.width, layout.height, ctx.w.theme_.bg, dpi, 0, 0))
        return;
    HICON icon = create_themed_app_icon(ctx.w.theme_, MulDiv(28, dpi, 96));
    unlocker_paint(c, ctx.w.theme_, ctx.w.fonts_, icon, dpi, state, layout, UHit_None,
                   empty ? -1 : state.selected);
    if (icon)
        DestroyIcon(icon);
    c.end(0, 0);
}

// Fake live data for the tray quick panel (windowless render + hit-test flow).
QuickPanelData make_fake_quick_data(const MainWindow& w)
{
    QuickPanelData d;
    const platform::PerformanceData& p = w.perf_data_;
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
    for (const core::ProcessInfo& pr : w.snapshot_.processes) {
        if (!best || pr.cpu_percent > best->cpu_percent)
            best = &pr;
    }
    if (best) {
        d.top_name = best->display_name.empty() ? best->name : best->display_name;
        d.top_path = best->path;
        d.top_exe = best->name;
        d.top_cpu = best->cpu_percent;
    }
    d.cleaner_installed = true;
    d.cleaner_ready = true;
    d.cleaner_status = L"Ready";
    d.version = LIGHTTASKMGR_VERSION_WIDE;
    return d;
}

void render_quick_case(RenderWindow& ctx, HDC dc, int dpi, int hover_hit, bool boosted)
{
    const QuickPanelLayout layout = quick_panel_layout(dpi, true);
    const QuickPanelData data = make_fake_quick_data(ctx.w);
    Canvas c;
    if (!c.begin(dc, layout.width, layout.height, ctx.w.theme_.bg, dpi, 0, 0))
        return;
    HICON icon = create_themed_app_icon(ctx.w.theme_, MulDiv(28, dpi, 96));
    quick_panel_paint(c, ctx.w.theme_, ctx.w.fonts_, icon, dpi, data, layout, hover_hit, boosted);
    if (icon)
        DestroyIcon(icon);
    c.end(0, 0);
}

// ------------------------------------------------------------------- PNG out

bool write_png_bgra(const std::wstring& path, int w, int h, const uint8_t* bgra, int stride)
{
    if (w <= 0 || h <= 0 || !bgra || stride < w * 4)
        return false;
    static const bool gdi_ok = [] {
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    if (!gdi_ok)
        return false;
    std::vector<uint8_t> argb(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = bgra + static_cast<size_t>(y) * stride;
        uint8_t* dst = argb.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 0];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 2];
            dst[x * 4 + 3] = 255;
        }
    }
    Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppARGB, argb.data());
    if (bmp.GetLastStatus() != Gdiplus::Ok)
        return false;
    static const CLSID png_clsid = { 0x557cf406, 0x1a04, 0x11d3,
                                     { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    return bmp.Save(path.c_str(), &png_clsid, nullptr) == Gdiplus::Ok;
}

struct DibDC {
    HDC mem = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ old = nullptr;
    uint8_t* bits = nullptr;
    int w = 0, h = 0;
    bool create(int width, int height, COLORREF fill)
    {
        w = width;
        h = height;
        mem = CreateCompatibleDC(nullptr);
        if (!mem)
            return false;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
        if (!dib || !bits)
            return false;
        old = SelectObject(mem, dib);
        HBRUSH bg = CreateSolidBrush(fill);
        RECT rc = { 0, 0, w, h };
        FillRect(mem, &rc, bg);
        DeleteObject(bg);
        return true;
    }
    void destroy()
    {
        if (mem) {
            if (old)
                SelectObject(mem, old);
            if (dib)
                DeleteObject(dib);
            DeleteDC(mem);
        }
        mem = nullptr;
    }
    uint32_t at(int x, int y) const
    {
        return reinterpret_cast<const uint32_t*>(bits)[static_cast<size_t>(y) * w + x];
    }
};

bool probe_text_renders(MainWindow& w, int dpi)
{
    DibDC d;
    const int pw = scale_px(360, dpi), ph = scale_px(48, dpi);
    if (!d.create(pw, ph, w.theme_.bg))
        return false;
    Canvas c;
    if (!c.begin(d.mem, pw, ph, w.theme_.bg, dpi)) {
        d.destroy();
        return false;
    }
    c.text(w.fonts_.body, L"LightTaskMgr render probe", RECT{ scale_px(4, dpi), 0, pw, ph },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, w.theme_.text);
    c.text(w.fonts_.wordmark, L"LightTaskMgr", RECT{ scale_px(4, dpi), 0, pw, ph },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, w.theme_.text);
    c.text(w.fonts_.title, L"Performance", RECT{ scale_px(4, dpi), 0, pw, ph },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, w.theme_.text);
    c.end(0, 0);
    const uint32_t bg = d.at(0, 0);
    size_t changed = 0;
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x)
            if (d.at(x, y) != bg)
                ++changed;
    d.destroy();
    return changed >= 40;
}

bool check_page_title(const MainWindow& w, const DibDC& d)
{
    const RECT t = w.lt_.title;
    const int x0 = std::max(0, static_cast<int>(t.left));
    const int y0 = std::max(0, static_cast<int>(t.top));
    const int x1 = std::min(d.w, static_cast<int>(t.right));
    const int y1 = std::min(d.h, static_cast<int>(t.bottom));
    if (x1 <= x0 || y1 <= y0)
        return false;
    const uint32_t bg = d.at(x0, y0);
    size_t changed = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (d.at(x, y) != bg)
                ++changed;
    return changed >= 40;
}

bool check_not_blank(const DibDC& d)
{
    std::vector<uint32_t> colors;
    colors.reserve(4096);
    const uint32_t bg = d.at(0, 0);
    size_t changed = 0;
    const size_t total = static_cast<size_t>(d.w) * static_cast<size_t>(d.h);
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x) {
            const uint32_t c = d.at(x, y);
            if (std::find(colors.begin(), colors.end(), c) == colors.end()) {
                colors.push_back(c);
                if (colors.size() > 4096)
                    colors.reserve(1);
            }
            if (c != bg)
                ++changed;
        }
    if (colors.size() < 16 || changed * 50 < total) {
        std::printf("RENDER_FAIL blank/poor image colors=%zu changed=%zu/%zu\n", colors.size(), changed, total);
        return false;
    }
    return true;
}

// --------------------------------------------------------------- render-one

int run_one(const std::wstring& out_dir, const wchar_t* screen, int dark, int dpi)
{
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (!text_init()) {
        std::printf("RENDER_FAIL text_init (DirectWrite unavailable)\n");
        return 1;
    }
    RenderWindow ctx;
    init_window(ctx, dark != 0, dpi);
    const int screen_page = page_for_screen(screen);
    const bool quick_screen = wcscmp(screen, L"quick") == 0;
    const bool unlocker_screen = wcscmp(screen, L"unlocker") == 0 || wcscmp(screen, L"unlocker-empty") == 0;
    if (screen_page < 0 && !quick_screen && !unlocker_screen) {
        std::printf("RENDER_FAIL unknown screen %ls\n", screen);
        std::printf("RENDER_DONE written=0 failures=1\n");
        text_shutdown();
        return 1;
    }
    if (!probe_text_renders(ctx.w, dpi)) {
        std::printf("RENDER_FAIL text probe: no glyphs drawn (DirectWrite/font init)\n");
        std::printf("RENDER_DONE written=0 failures=1\n");
        text_shutdown();
        return 1;
    }
    apply_main_case(ctx, screen);
    ctx.w.relayout();
    DibDC d;
    int out_w = ctx.w.client_w_;
    int out_h = ctx.w.client_h_;
    if (quick_screen) {
        const QuickPanelLayout ql = quick_panel_layout(dpi, true);
        out_w = ql.width;
        out_h = ql.height;
    }
    if (unlocker_screen) {
        const UnlockerLayout ul = unlocker_render_layout(dpi);
        out_w = ul.width;
        out_h = ul.height;
    }
    if (!d.create(out_w, out_h, ctx.w.theme_.bg)) {
        std::printf("RENDER_FAIL dib\n");
        std::printf("RENDER_DONE written=0 failures=1\n");
        text_shutdown();
        return 1;
    }
    if (quick_screen)
        render_quick_case(ctx, d.mem, dpi, 0, false);
    else if (unlocker_screen)
        render_unlocker_case(ctx, d.mem, dpi, wcscmp(screen, L"unlocker-empty") == 0);
    else
        ctx.w.on_paint(d.mem);
    if (!quick_screen && !unlocker_screen && !check_page_title(ctx.w, d)) {
        std::printf("RENDER_FAIL page title missing %ls\n", screen);
        d.destroy();
        std::printf("RENDER_DONE written=0 failures=1\n");
        text_shutdown();
        return 1;
    }
    if (!check_not_blank(d)) {
        d.destroy();
        std::printf("RENDER_DONE written=0 failures=1\n");
        text_shutdown();
        return 1;
    }
    const wchar_t* theme_name = dark ? L"dark" : L"light";
    const std::wstring path = out_dir + L"\\" + screen + L"_" + theme_name +
                              (dpi == 144 ? L"-144.png" : L"-96.png");
    const bool ok = write_png_bgra(path, d.w, d.h, d.bits, d.w * 4);
    d.destroy();
    if (ctx.w.icon_sidebar_)
        DestroyIcon(ctx.w.icon_sidebar_);
    ctx.w.icon_sidebar_ = nullptr;
    text_shutdown();
    std::printf(ok ? "RENDER_OK %ls\n" : "RENDER_FAIL write %ls\n", path.c_str());
    return ok ? 0 : 1;
}

std::wstring quoted(const std::wstring& s) { return L"\"" + s + L"\""; }

int spawn_one(const wchar_t* screen, int dark, int dpi, const std::wstring& out_dir)
{
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH))
        return 1;
    std::wstring cmd = quoted(exe) + L" --render-one " + quoted(out_dir) + L" " + screen + L" " +
                       std::to_wstring(dark) + L" " + std::to_wstring(dpi);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("RENDER_FAIL spawn %ls err=%lu\n", screen, GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0 ? 0 : 1;
}

int run_all(const std::wstring& out_dir, const wchar_t* only_screen, bool full)
{
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    int failures = 0, written = 0;
    // Default = one light-96 pass (fast iteration gate); `all` = full matrix.
    const int darks = full ? 2 : 1;
    const int dpis[2] = { 96, 144 };
    const int n_dpi = full ? 2 : 1;
    for (int i = 0; i < kScreenCount; ++i) {
        if (only_screen && wcscmp(kScreens[i].screen, only_screen) != 0)
            continue;
        for (int dark = 0; dark < darks; ++dark)
            for (int di = 0; di < n_dpi; ++di) {
                if (spawn_one(kScreens[i].screen, dark, dpis[di], out_dir) == 0)
                    ++written;
                else
                    ++failures;
            }
    }
    std::printf("RENDER_DONE written=%d failures=%d\n", written, failures);
    return failures == 0 ? 0 : 1;
}

// --------------------------------------------------------------- flow harness

struct UxStep {
    std::string flow;
    int n = 0;
    std::string name;
    bool ok = true;
    std::string detail;
};

struct UxCtx {
    std::wstring out_dir;
    int dpi = 96;
    RenderWindow rw;
    std::vector<UxStep> steps;
    int failures = 0;
    int step_no = 0;
};

POINT center_of(RECT r) { return POINT{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }; }

bool ux_capture(UxCtx& ux, const std::string& flow, int n, const std::string& name)
{
    ux.rw.w.relayout();
    DibDC d;
    if (!d.create(ux.rw.w.client_w_, ux.rw.w.client_h_, ux.rw.w.theme_.bg)) {
        std::printf("FLOW_STEP %s %02d %s FAIL dib\n", flow.c_str(), n, name.c_str());
        ++ux.failures;
        return false;
    }
    ux.rw.w.on_paint(d.mem);
    const bool title_ok = check_page_title(ux.rw.w, d);
    const bool blank_ok = check_not_blank(d);
    wchar_t fname[300];
    swprintf(fname, 300, L"%ls\\flow-%hs-%02d-%hs.png", ux.out_dir.c_str(), flow.c_str(), n, name.c_str());
    const bool wrote = write_png_bgra(fname, d.w, d.h, d.bits, d.w * 4);
    d.destroy();
    if (!title_ok || !blank_ok || !wrote) {
        std::printf("FLOW_STEP %s %02d %s FAIL capture title=%d blank=%d wrote=%d\n", flow.c_str(), n,
                    name.c_str(), (int)title_ok, (int)blank_ok, (int)wrote);
        ++ux.failures;
        return false;
    }
    return true;
}

void ux_check(UxCtx& ux, const std::string& flow, const std::string& name, bool cond,
              const std::string& detail)
{
    const int n = ++ux.step_no;
    const bool cap = ux_capture(ux, flow, n, name);
    const bool ok = cond && cap;
    std::printf("FLOW_STEP %s %02d %s %s %s\n", flow.c_str(), n, name.c_str(), ok ? "PASS" : "FAIL",
                detail.c_str());
    UxStep st;
    st.flow = flow;
    st.n = n;
    st.name = name;
    st.ok = ok;
    st.detail = detail;
    ux.steps.push_back(st);
    if (!ok)
        ++ux.failures;
}

void ux_click(MainWindow& w, RECT r)
{
    const POINT pt = center_of(r);
    w.on_mouse_move(pt);
    w.on_lbutton_down(pt);
    w.on_lbutton_up(pt);
}

void ux_flow_nav(UxCtx& ux)
{
    const std::string flow = "nav";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);
    ux_check(ux, flow, "start-processes", w.page_ == MainWindow::PageProcesses, "page=processes");
    {
        const RECT item = w.nav_item_rect(MainWindow::PageProcesses);
        const RECT pill = w.nav_pill_rect(MainWindow::PageProcesses);
        const bool pill_ok = pill.right - pill.left == w.s(kNavPillW) &&
                             pill.bottom - pill.top == w.s(kNavPillH) && pill.left == item.left &&
                             pill.top - item.top == (item.bottom - item.top - (pill.bottom - pill.top)) / 2 &&
                             item.bottom - item.top == w.s(36); // UI-STANDARD nav height
        ux_check(ux, flow, "nav-pill-geometry", pill_ok,
                 "pill=" + std::to_string(pill.right - pill.left) + "x" +
                     std::to_string(pill.bottom - pill.top) + " item_h=" +
                     std::to_string(item.bottom - item.top));
    }

    for (int p = 0; p < MainWindow::PageCount; ++p) {
        const int n = ++ux.step_no;
        if (p != w.page_) {
            const RECT r = w.nav_item_rect(p);
            ux_click(w, r);
        }
        w.relayout();
        char name[64];
        static const char* kSlug[] = { "processes", "performance", "history", "startup", "users",
                                       "details", "services", "cleaner", "settings", "rules", "finder" };
        std::snprintf(name, sizeof(name), "nav-%s", kSlug[p]);
        const bool on_page = w.page_ == p;
        const bool search_ok = w.lt_.search_visible ==
                               (p == MainWindow::PageProcesses || p == MainWindow::PageDetails ||
                                p == MainWindow::PageServices || p == MainWindow::PageStartup);
        const bool cap = ux_capture(ux, flow, n, name);
        const bool ok = on_page && search_ok && cap;
        std::printf("FLOW_STEP %s %02d %s %s page=%d search=%d\n", flow.c_str(), n, name, ok ? "PASS" : "FAIL",
                    w.page_, (int)w.lt_.search_visible);
        UxStep st;
        st.flow = flow;
        st.n = n;
        st.name = name;
        st.ok = ok;
        ux.steps.push_back(st);
        if (!ok)
            ++ux.failures;
    }

    // Cleaner pill: a "Boost" label must send the LightLink boost command (not
    // launch/show LightCleaner); an "Open" label launches/opens it.
    {
        const RECT pill = w.lt_.cleaner_pill;
        const int open0 = g_fx.cleaner_open_calls;
        const int boost0 = g_fx.cleaner_boost_calls;
        const bool label_boost = w.cleaner_pill_label() == L"LightCleaner \u00B7 Boost" &&
                                 w.cleaner_pill_action() == CleanerPillAction::Boost;
        ux_click(w, pill);
        const bool boost_ok = g_fx.cleaner_boost_calls == boost0 + 1 && g_fx.cleaner_open_calls == open0 &&
                              !g_fx.action_log.empty() && g_fx.action_log.back() == L"cleaner_boost:" &&
                              w.status_ == L"Asked LightCleaner to boost this PC\u2026";
        ux_check(ux, flow, "cleaner-pill-boost", label_boost && boost_ok,
                 "boost_calls=" + std::to_string(g_fx.cleaner_boost_calls - boost0) +
                     " open_calls=" + std::to_string(g_fx.cleaner_open_calls - open0));
        w.cleaner_.status_text = L"Open";
        w.cleaner_.link_fresh = false;
        w.relayout();
        const int open1 = g_fx.cleaner_open_calls;
        const int boost1 = g_fx.cleaner_boost_calls;
        const bool label_open = w.cleaner_pill_label() == L"LightCleaner \u00B7 Open" &&
                                w.cleaner_pill_action() == CleanerPillAction::Open;
        ux_click(w, pill);
        const CleanerLaunchSpec launch = cleaner_launch_spec();
        const bool launch_minimized = launch.parameters == L"--minimized" &&
                                      launch.show_command == SW_SHOWMINNOACTIVE;
        const bool open_ok = g_fx.cleaner_open_calls == open1 + 1 && g_fx.cleaner_boost_calls == boost1 &&
                             w.status_ == L"Opening LightCleaner\u2026" && launch_minimized;
        ux_check(ux, flow, "cleaner-pill-open", label_open && open_ok,
                 "open_calls=" + std::to_string(g_fx.cleaner_open_calls - open1) +
                     " boost_calls=" + std::to_string(g_fx.cleaner_boost_calls - boost1) +
                     " launch_minimized=" + std::to_string((int)launch_minimized));
    }
    // Header pill busy state: while boosting LightCleaner is working, the pill
    // shows Boosting… with a busy glyph and is disabled; it returns to Boost
    // when LightCleaner publishes idle again (busy=0 / status idle).
    {
        g_fx.cleaner.running = true;
        g_fx.cleaner.link_fresh = true;
        g_fx.cleaner.busy = false;
        g_fx.cleaner.status_text = L"Boost";
        w.cleaner_ = g_fx.cleaner;
        w.boost_pending_ = false;
        w.boost_seen_busy_ = false;
        w.relayout();
        const int boost0 = g_fx.cleaner_boost_calls;
        ux_click(w, w.lt_.cleaner_pill);
        const bool boosting = g_fx.cleaner_boost_calls == boost0 + 1 &&
                              w.cleaner_pill_busy() && w.cleaner_pill_action() == CleanerPillAction::None &&
                              w.cleaner_pill_label() == L"LightCleaner \u00B7 Boosting\u2026";
        ux_check(ux, flow, "cleaner-pill-boosting", boosting,
                 "busy=" + std::to_string((int)w.cleaner_pill_busy()) + " boost_calls=" +
                     std::to_string(g_fx.cleaner_boost_calls - boost0));
        g_fx.cleaner.busy = true;
        g_fx.cleaner.status_text = L"Cleaning";
        w.refresh_cleaner();
        const bool still_busy = w.cleaner_.busy && w.cleaner_pill_busy() &&
                                w.cleaner_pill_action() == CleanerPillAction::None &&
                                w.cleaner_pill_label() == L"LightCleaner \u00B7 Boosting\u2026";
        g_fx.cleaner.busy = false;
        g_fx.cleaner.status_text = L"Boost";
        w.refresh_cleaner();
        const bool back_idle = !w.cleaner_pill_busy() && !w.boost_pending_ &&
                               w.cleaner_pill_action() == CleanerPillAction::Boost &&
                               w.cleaner_pill_label() == L"LightCleaner \u00B7 Boost";
        // Busy reported directly by LightLink without a pending local boost.
        g_fx.cleaner.busy = true;
        g_fx.cleaner.status_text = L"Cleaning";
        w.refresh_cleaner();
        const bool linked_busy = w.cleaner_pill_busy() && w.cleaner_pill_action() == CleanerPillAction::None &&
                                 w.cleaner_pill_label() == L"LightCleaner \u00B7 Cleaning";
        g_fx.cleaner.busy = false;
        g_fx.cleaner.status_text = L"Boost";
        w.refresh_cleaner();
        ux_check(ux, flow, "cleaner-pill-busy-cycle", still_busy && back_idle && linked_busy,
                 "still=" + std::to_string((int)still_busy) + " idle=" + std::to_string((int)back_idle) +
                     " linked_busy=" + std::to_string((int)linked_busy));
    }
}

void ux_click_point(MainWindow& w, POINT pt)
{
    w.on_mouse_move(pt);
    w.on_lbutton_down(pt);
    w.on_lbutton_up(pt);
}

void ux_type_search(MainWindow& w, const std::wstring& text)
{
    // Click focuses the field; double click selects all existing text (single
    // click only places the caret), so typing replaces the old filter.
    ux_click(w, w.lt_.search);
    w.on_lbutton_dblclk(center_of(w.lt_.search));
    for (wchar_t ch : text)
        w.on_char(ch);
}

void ux_clear_search(MainWindow& w)
{
    ux_click(w, w.lt_.search);
    w.on_lbutton_dblclk(center_of(w.lt_.search));
    w.on_key_down(VK_BACK);
}

int ux_find_process_row(const MainWindow& w, uint32_t pid, int kind)
{
    const auto& rows = w.processes_view_.rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].kind == kind && rows[i].pid == pid)
            return static_cast<int>(i);
    }
    return -1;
}

POINT ux_process_row_point(const MainWindow& w, int row_index, int x_from_col_left)
{
    const ProcessesViewState& st = w.processes_view_;
    const ProcessesViewState::Row& row = st.rows[static_cast<size_t>(row_index)];
    return POINT{ st.col_rects[0].left + w.s(x_from_col_left),
                  st.list_area.top + (row.top + row.bottom) / 2 - st.scroll };
}

void ux_flow_processes(UxCtx& ux)
{
    const std::string flow = "processes";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);

    // Fixture/grouping sanity: Windows processes are individual groups (no synthetic group).
    {
        int win_groups = 0, svchost_groups = 0, synthetic = 0;
        for (const core::AppGroup& g : w.snapshot_.groups) {
            if (g.category != core::ProcessCategory::Windows)
                continue;
            ++win_groups;
            if (g.name == L"Windows processes" || g.display_name == L"Windows processes")
                ++synthetic;
            if (g.name.rfind(L"svchost.exe", 0) == 0)
                ++svchost_groups;
        }
        ux_check(ux, flow, "start-processes",
                 w.page_ == MainWindow::PageProcesses && win_groups == 12 && synthetic == 0 &&
                     svchost_groups == 3,
                 "win_groups=" + std::to_string(win_groups) + " synthetic=" + std::to_string(synthetic) +
                     " svchost=" + std::to_string(svchost_groups));
    }

    // Hover a data row with heat cells: the heat must blend over the hover
    // surface, never leave a light card-colored box behind the value.
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        const POINT hp{ st.col_rects[3].left + w.s(16), st.list_area.top + w.s(46) };
        w.on_mouse_move(hp);
        procs_build(w, st);
        ux_check(ux, flow, "row-hover-heat", rect_contains(st.list_area, hp), "hover capture");
        w.on_mouse_leave();
    }

    // Steam (launched by explorer) is its own top-level App group; the
    // SteamService child of services.exe stays a separate Background process.
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        const core::AppGroup* steam = nullptr;
        const core::AppGroup* explorer = nullptr;
        const core::AppGroup* svc = nullptr;
        for (const core::AppGroup& g : st.display_groups) {
            if (g.category == core::ProcessCategory::App && g.main_pid == 2300)
                steam = &g;
            if (g.category == core::ProcessCategory::App && g.main_pid == 3000)
                explorer = &g;
            if (g.category == core::ProcessCategory::Background && g.main_pid == 2400)
                svc = &g;
        }
        const bool steam_ok = steam && steam->display_name == L"Steam" && steam->pids.size() == 4;
        const bool explorer_ok = explorer && explorer->pids.size() == 1;
        const bool svc_ok = svc && svc->pids.size() == 1;
        ux_check(ux, flow, "steam-app-root", steam_ok && explorer_ok && svc_ok,
                 "steam=" + std::to_string((int)steam_ok) + " explorer=" +
                     std::to_string((int)explorer_ok) + " svc=" + std::to_string((int)svc_ok));
    }

    // Expand the Microsoft Edge group through its chevron hit zone.
    {
        const int edge_row = ux_find_process_row(w, 4100, 1);
        if (edge_row >= 0)
            ux_click_point(w, ux_process_row_point(w, edge_row, 10));
        procs_build(w, w.processes_view_); // next paint would rebuild rows with the expanded child
        const bool expanded_ok = w.processes_view_.expanded.count(4100) != 0;
        const bool child_ok = ux_find_process_row(w, 4120, 2) >= 0;
        ux_check(ux, flow, "expand-edge", edge_row >= 0 && expanded_ok && child_ok,
                 "row=" + std::to_string(edge_row) + " expanded=" + std::to_string((int)expanded_ok) +
                     " child=" + std::to_string((int)child_ok));
    }

    // Process icons: path-keyed dedupe, window handle passed, fake tile drawn,
    // vector fallback families (svchost gear / generic tile), shared geometry.
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        const core::Snapshot& snap = w.snapshot_;
        const core::AppGroup* edge_g = nullptr;
        for (const core::AppGroup& g : st.display_groups) {
            if (g.main_pid == 4100) {
                edge_g = &g;
                break;
            }
        }
        const core::ProcessInfo* p4100 = core::find_process(snap, 4100);
        const core::ProcessInfo* p4120 = core::find_process(snap, 4120);
        const core::ProcessInfo* svc = core::find_process(snap, 1000);
        const core::ProcessInfo* sys = core::find_process(snap, 4);
        const ProcsIconInfo edge_i = edge_g ? procs_icon_for_group(snap, *edge_g) : ProcsIconInfo{};
        const ProcsIconInfo a = p4100 ? procs_icon_for_process(snap, *p4100) : ProcsIconInfo{};
        const ProcsIconInfo b = p4120 ? procs_icon_for_process(snap, *p4120) : ProcsIconInfo{};
        const ProcsIconInfo svc_i = svc ? procs_icon_for_process(snap, *svc) : ProcsIconInfo{};
        const ProcsIconInfo sys_i = sys ? procs_icon_for_process(snap, *sys) : ProcsIconInfo{};
        const platform::ProcessIconPtr edge_icon =
            platform::fake_icon_get(edge_i.key, edge_i.path, edge_i.window);
        const platform::ProcessIconPtr svc_icon =
            platform::fake_icon_get(svc_i.key, svc_i.path, svc_i.window);
        const bool keys_ok = !edge_i.key.empty() && edge_i.key == a.key && a.key == b.key &&
                             edge_i.window == 0x1001 && edge_i.path == a.path &&
                             edge_i.fallback == core::ProcessIconFallback::GenericProcess;
        const bool fallback_ok = svc_i.fallback == core::ProcessIconFallback::Service &&
                                 sys_i.fallback == core::ProcessIconFallback::GenericProcess &&
                                 svc_icon == nullptr && edge_icon != nullptr && edge_icon->size == 48 &&
                                 edge_icon->bgra.size() == 48u * 48u;
        const int col_left = static_cast<int>(st.col_rects[0].left);
        const ProcsNameLayout g_chev =
            procs_name_layout(w, col_left, 0, w.s(34), false, 0, true, false);
        const ProcsNameLayout g_plain =
            procs_name_layout(w, col_left, 0, w.s(34), false, 0, false, false);
        const ProcsNameLayout t0 = procs_name_layout(w, col_left, 0, w.s(34), true, 0, true, false);
        const ProcsNameLayout t2 = procs_name_layout(w, col_left, 0, w.s(34), true, 2, true, false);
        const bool geom_ok =
            g_chev.icon.right - g_chev.icon.left == w.s(16) &&
            g_chev.icon.left == col_left + w.s(8) + w.s(20) &&
            g_chev.text_left == g_chev.icon.right + w.s(8) &&
            g_chev.chevron_hit.left == col_left + w.s(4) && g_chev.chevron_hit.right == col_left + w.s(28) &&
            g_plain.icon.left == col_left + w.s(8) &&
            t0.icon.left == col_left + w.s(12) + w.s(20) &&
            t2.icon.left == t0.icon.left + 2 * w.s(18) &&
            t2.text_left == t2.icon.right + w.s(8) &&
            t2.chevron_hit.left == col_left + w.s(12) + 2 * w.s(18);
        int icon_changed = 0;
        if (edge_g) {
            const int row_index = ux_find_process_row(w, 4100, 1);
            DibDC d;
            if (row_index >= 0 && d.create(w.client_w_, w.client_h_, w.theme_.bg)) {
                w.on_paint(d.mem);
                const ProcessesViewState::Row& row = st.rows[static_cast<size_t>(row_index)];
                const int y = st.list_area.top + row.top - st.scroll;
                const int h = row.bottom - row.top;
                const ProcsNameLayout nl = procs_name_layout(w, col_left, y, h, false, 0, true, false);
                if (col_left + w.s(2) >= 0 && col_left + w.s(2) < d.w && y + h / 2 >= 0 && y + h / 2 < d.h) {
                    const uint32_t row_bg = d.at(col_left + w.s(2), y + h / 2);
                    for (int yy = nl.icon.top; yy < nl.icon.bottom; ++yy) {
                        for (int xx = nl.icon.left; xx < nl.icon.right; ++xx) {
                            if (xx >= 0 && yy >= 0 && xx < d.w && yy < d.h && d.at(xx, yy) != row_bg)
                                ++icon_changed;
                        }
                    }
                }
                d.destroy();
            }
        }
        ux_check(ux, flow, "process-icons", keys_ok && fallback_ok && geom_ok && icon_changed > 40,
                 "keys=" + std::to_string((int)keys_ok) + " fallback=" + std::to_string((int)fallback_ok) +
                     " geom=" + std::to_string((int)geom_ok) + " icon_px=" + std::to_string(icon_changed));
    }

    // Tree indentation geometry shares the same icon/text layout as paint + hit-test.
    {
        ProcessesViewState& st = w.processes_view_;
        w.settings_.process_tree_mode = true;
        st.tree_mode = true;
        st.model_valid = false;
        procs_build(w, st);
        const int col_left = static_cast<int>(st.col_rects[0].left);
        bool indent_ok = false;
        int checked = 0;
        for (const ProcessesViewState::Row& row : st.rows) {
            if (row.kind != 3)
                continue;
            const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(row.tree_node)];
            const ProcsNameLayout nl = procs_name_layout(w, col_left, 0, w.s(34), true, row.depth,
                                                         node.has_children, false);
            const int base = col_left + w.s(12) + w.s(18) * std::max(0, row.depth);
            if (nl.icon.left != base + (node.has_children ? w.s(20) : w.s(4)) ||
                nl.text_left != nl.icon.right + w.s(8) || nl.icon.right - nl.icon.left != w.s(16)) {
                indent_ok = false;
                break;
            }
            indent_ok = true;
            ++checked;
        }
        // Restore flat grouped mode for later steps in this flow.
        st.tree_mode = false;
        w.settings_.process_tree_mode = false;
        st.model_valid = false;
        procs_build(w, st);
        ux_check(ux, flow, "tree-icon-indent", indent_ok && checked > 3, "rows=" + std::to_string(checked));
    }

    // CPU header: same key toggles sort direction (desc -> asc) and persists.
    {
        ux_click(w, w.processes_view_.col_rects[2]);
        const bool ok = w.processes_view_.sort_key == core::ProcessSortKey::Cpu && !w.processes_view_.sort_desc &&
                        w.settings().process_sort_key == static_cast<int>(core::ProcessSortKey::Cpu) &&
                        w.settings().process_sort_desc == false;
        ux_check(ux, flow, "sort-cpu-toggle", ok,
                 "key=" + std::to_string(static_cast<int>(w.processes_view_.sort_key)) + " desc=" +
                     std::to_string((int)w.processes_view_.sort_desc));
    }

    // Name header: switches sort key to Name (asc) and persists.
    {
        ux_click(w, w.processes_view_.col_rects[0]);
        const bool ok = w.processes_view_.sort_key == core::ProcessSortKey::Name && !w.processes_view_.sort_desc &&
                        w.settings().process_sort_key == static_cast<int>(core::ProcessSortKey::Name) &&
                        w.settings().process_sort_desc == false;
        ux_check(ux, flow, "sort-name", ok,
                 "key=" + std::to_string(static_cast<int>(w.processes_view_.sort_key)) + " desc=" +
                     std::to_string((int)w.processes_view_.sort_desc));
    }

    // A plain click on a divider (no drag past threshold) must not materialize
    // widths, mark custom layout or persist anything; responsive fill remains.
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        int di = -1;
        for (int i = 0; i < st.divider_count; ++i)
            if (st.divider_col[i] == 2)
                di = i;
        bool ok = false;
        if (di >= 0) {
            const int name_before = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
            const int cpu_before = static_cast<int>(st.col_rects[2].right - st.col_rects[2].left);
            const int writes0 = g_fx.writes;
            const POINT p{ st.divider_x[di], (st.header_row.top + st.header_row.bottom) / 2 };
            w.on_mouse_move(p);
            w.on_lbutton_down(p);
            w.on_mouse_move(POINT{ p.x + 1, p.y });
            w.on_lbutton_up(p);
            bool zero_widths = true;
            for (int i = 0; i < 9; ++i)
                if (st.col_widths[i] != 0 || w.settings().process_col_widths[i] != 0)
                    zero_widths = false;
            const int name_click = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
            const int cpu_click = static_cast<int>(st.col_rects[2].right - st.col_rects[2].left);
            const int old_w = w.client_w_;
            w.client_w_ = old_w + w.s(120);
            w.relayout();
            procs_build(w, st);
            const int name_wide = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
            w.client_w_ = old_w;
            w.relayout();
            procs_build(w, st);
            ok = !st.widths_custom && zero_widths && name_click == name_before && cpu_click == cpu_before &&
                 name_wide > name_before + w.s(100) && g_fx.writes == writes0;
            st.last_divider_click_ms = 0;
            st.last_divider_click_col = -1;
            ux_check(ux, flow, "column-click-no-materialize", ok,
                     "custom=" + std::to_string((int)st.widths_custom) + " name=" +
                         std::to_string(name_before) + "->" + std::to_string(name_wide));
        } else {
            ux_check(ux, flow, "column-click-no-materialize", false, "divider not found");
        }
    }

    // Column divider drag: CPU right edge +30 px grows ONLY CPU and shifts the
    // columns after it right by 30 (flow layout, independent widths).
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        int di = -1;
        for (int i = 0; i < st.divider_count; ++i)
            if (st.divider_col[i] == 2)
                di = i;
        const int before_cpu = di >= 0 ? static_cast<int>(st.col_rects[2].right - st.col_rects[2].left) : 0;
        const int before_mem = di >= 0 ? static_cast<int>(st.col_rects[3].right - st.col_rects[3].left) : 0;
        const int before_mem_left = di >= 0 ? static_cast<int>(st.col_rects[3].left) : 0;
        const int before_name = di >= 0 ? static_cast<int>(st.col_rects[0].right - st.col_rects[0].left) : 0;
        bool ok = false;
        if (di >= 0) {
            const POINT p{ st.divider_x[di], (st.header_row.top + st.header_row.bottom) / 2 };
            w.on_mouse_move(p);
            const bool hover = st.cursor_sizewe && st.hover_divider == di;
            w.on_lbutton_down(p);
            const bool down_ok = st.drag_resize && st.drag_divider == di && !st.widths_custom && !st.drag_moved;
            const POINT p2{ p.x + 30, p.y };
            w.on_mouse_move(p2);
            const bool dragging = st.drag_moved && st.widths_custom;
            const int mid_cpu = static_cast<int>(st.col_rects[2].right - st.col_rects[2].left);
            w.on_lbutton_up(p2);
            const int after_cpu = static_cast<int>(st.col_rects[2].right - st.col_rects[2].left);
            const int after_mem = static_cast<int>(st.col_rects[3].right - st.col_rects[3].left);
            const int after_mem_left = static_cast<int>(st.col_rects[3].left);
            const int after_name = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
            ok = hover && down_ok && dragging && !st.drag_resize && mid_cpu == before_cpu + 30 &&
                 after_cpu == before_cpu + 30 && after_mem == before_mem &&
                 after_mem_left == before_mem_left + 30 && after_name == before_name &&
                 w.settings().process_col_widths[2] > 0 && w.settings().process_col_widths[3] > 0;
            ux_check(ux, flow, "column-drag-resize", ok,
                     "cpu=" + std::to_string(before_cpu) + "->" + std::to_string(after_cpu) + " mem=" +
                         std::to_string(before_mem) + "->" + std::to_string(after_mem) + " hover=" +
                         std::to_string((int)hover));
        } else {
            ux_check(ux, flow, "column-drag-resize", false, "divider not found");
        }
    }

    // Double-click on the Peak usage divider auto-fits that column (clamped).
    {
        ProcessesViewState& st = w.processes_view_;
        int di = -1;
        for (int i = 0; i < st.divider_count; ++i)
            if (st.divider_col[i] == 7)
                di = i;
        const int before = di >= 0 ? static_cast<int>(st.col_rects[7].right - st.col_rects[7].left) : 0;
        if (di >= 0) {
            const POINT p{ st.divider_x[di], (st.header_row.top + st.header_row.bottom) / 2 };
            w.on_mouse_move(p);
            w.on_lbutton_down(p);
            w.on_lbutton_up(p);
            w.on_mouse_move(p);
            w.on_lbutton_down(p);
            w.on_lbutton_up(p);
            const int after = static_cast<int>(st.col_rects[7].right - st.col_rects[7].left);
            const int logical = w.settings().process_col_widths[7];
            const bool ok = before > 0 && after != before && logical >= kProcsMinWidths[7] && logical <= 600 &&
                            std::abs(after - w.s(logical)) <= 1 && !st.drag_resize;
            ux_check(ux, flow, "column-autofit-dblclick", ok,
                     "peak_px=" + std::to_string(before) + "->" + std::to_string(after) + " logical=" +
                         std::to_string(logical));
        } else {
            ux_check(ux, flow, "column-autofit-dblclick", false, "divider not found");
        }
    }

    // Hide/show a column (same path as the header right-click menu), auto-fit all, reset defaults.
    {
        ProcessesViewState& st = w.processes_view_;
        procs_toggle_column(w, st, 3); // hide Memory
        const bool hidden = (w.settings().process_col_mask & (1u << 3)) == 0 && (st.col_mask & (1u << 3)) == 0 &&
                            st.col_rects[3].right <= st.col_rects[3].left &&
                            st.col_rects[2].right == st.col_rects[4].left && st.col_rects[4].left > 0;
        procs_toggle_column(w, st, 3); // show Memory again
        const bool shown = (w.settings().process_col_mask & (1u << 3)) != 0 && st.col_rects[3].right > st.col_rects[3].left;
        procs_autofit_all(w, st);
        bool fit_ok = true;
        for (int i = 1; i < 9; ++i) {
            if (i == 1)
                continue; // retired Status slot
            if (w.settings().process_col_widths[i] < kProcsMinWidths[i] ||
                w.settings().process_col_widths[i] > collayout::kMaxWidthLogical)
                fit_ok = false;
        }
        procs_reset_columns(w, st);
        bool reset_ok = st.col_mask == kProcsDefaultMask && w.settings().process_col_mask == kProcsDefaultMask;
        reset_ok = reset_ok && (st.col_mask & (1u << 1)) == 0 && st.col_rects[1].right == st.col_rects[1].left;
        for (int i = 0; i < 9; ++i) {
            if (st.col_widths[i] != 0 || w.settings().process_col_widths[i] != 0)
                reset_ok = false;
        }
        const int exp[9] = { 0, 0, 64, 104, 84, 76, 58, 92, 84 };
        for (int i = 2; i < 9; ++i) {
            if (static_cast<int>(st.col_rects[i].right - st.col_rects[i].left) != w.s(exp[i]))
                reset_ok = false;
        }
        ux_check(ux, flow, "column-visibility-reset", hidden && shown && fit_ok && reset_ok,
                 "hidden=" + std::to_string((int)hidden) + " shown=" + std::to_string((int)shown) +
                     " fit=" + std::to_string((int)fit_ok) + " reset=" + std::to_string((int)reset_ok));
    }
    // New columns: Peak usage (max) + CPU time (sum) visible by default, Status
    // gone from headers/menu/mask, formatted cells, sortable headers, hide/show.
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        const bool defaults_ok = st.col_mask == kProcsDefaultMask && (st.col_mask & (1u << 1)) == 0 &&
                                 (st.col_mask & ((1u << 7) | (1u << 8))) == ((1u << 7) | (1u << 8)) &&
                                 st.visible_count == 8 && kProcsHeaders[1][0] == L'\0' &&
                                 kProcsMenuLabels[1][0] == L'\0' &&
                                 st.col_rects[7].right > st.col_rects[7].left &&
                                 st.col_rects[8].right > st.col_rects[8].left;
        const core::ProcessInfo* p4100 = core::find_process(w.snapshot_, 4100);
        const core::ProcessInfo* p4120 = core::find_process(w.snapshot_, 4120);
        const core::AppGroup* edge = nullptr;
        for (const core::AppGroup& g : st.display_groups) {
            if (g.main_pid == 4100)
                edge = &g;
        }
        bool cells_ok = false, agg_ok = false;
        if (p4100 && p4120 && edge) {
            const std::wstring peak_txt = procs_proc_cell(w, *p4100, 7).text;
            const std::wstring cpu_txt = procs_proc_cell(w, *p4120, 8).text;
            cells_ok = peak_txt == core::format_bytes(p4100->peak_working_set) &&
                       peak_txt != core::format_bytes(p4100->working_set) &&
                       cpu_txt == core::format_cpu_time(p4120->cpu_time_100ns) &&
                       procs_group_cell(w, *edge, false, 7).text == core::format_bytes(edge->aggregate.peak_working_set) &&
                       procs_group_cell(w, *edge, false, 8).text == core::format_cpu_time(edge->aggregate.cpu_time_100ns);
            const uint64_t exp_peak = std::max(p4100->peak_working_set, p4120->peak_working_set);
            const uint64_t exp_cpu = p4100->cpu_time_100ns + p4120->cpu_time_100ns;
            agg_ok = edge->aggregate.peak_working_set == exp_peak && edge->aggregate.cpu_time_100ns == exp_cpu &&
                     edge->pids.size() == 2;
        }
        ux_click(w, st.col_rects[7]);
        const bool peak_sort = st.sort_key == core::ProcessSortKey::PeakWorkingSet && st.sort_desc;
        ux_click(w, st.col_rects[8]);
        const bool cpu_sort = st.sort_key == core::ProcessSortKey::CpuTime && st.sort_desc;
        procs_toggle_column(w, st, 8);
        const bool hidden_new = (st.col_mask & (1u << 8)) == 0 && st.col_rects[8].right <= st.col_rects[8].left &&
                                (w.settings().process_col_mask & (1u << 8)) == 0;
        procs_toggle_column(w, st, 8);
        const bool shown_new = (st.col_mask & (1u << 8)) != 0 && st.col_rects[8].right > st.col_rects[8].left;
        procs_toggle_column(w, st, 1); // retired Status cannot be turned on
        const bool status_off = (st.col_mask & (1u << 1)) == 0 && (w.settings().process_col_mask & (1u << 1)) == 0;
        procs_reset_columns(w, st);
        // Restore default CPU-desc sort expected by later steps.
        ux_click(w, st.col_rects[2]);
        if (!(st.sort_key == core::ProcessSortKey::Cpu && st.sort_desc)) {
            st.sort_key = core::ProcessSortKey::Cpu;
            st.sort_desc = true;
            w.settings().process_sort_key = static_cast<int>(core::ProcessSortKey::Cpu);
            w.settings().process_sort_desc = true;
            w.settings().process_sort_explicit = true;
            procs_build(w, st);
        }
        ux_check(ux, flow, "peak-cpu-time-columns",
                 defaults_ok && cells_ok && agg_ok && peak_sort && cpu_sort && hidden_new && shown_new &&
                     status_off,
                 "defaults=" + std::to_string((int)defaults_ok) + " cells=" + std::to_string((int)cells_ok) +
                     " agg=" + std::to_string((int)agg_ok) + " sort=" + std::to_string((int)peak_sort) +
                     "/" + std::to_string((int)cpu_sort) + " hide=" + std::to_string((int)hidden_new) +
                     " show=" + std::to_string((int)shown_new) + " status_off=" +
                     std::to_string((int)status_off));
    }

    // Hold-and-drag a column header horizontally reorders the columns (live).
    {
        ProcessesViewState& st = w.processes_view_;
        procs_build(w, st);
        const RECT cpu = st.col_rects[2];
        const POINT p{ (cpu.left + cpu.right) / 2, (st.header_row.top + st.header_row.bottom) / 2 };
        w.on_mouse_move(p);
        w.on_lbutton_down(p);
        const POINT pl{ st.col_rects[0].left + w.s(2), p.y };
        w.on_mouse_move(pl);
        const bool dragging = st.reorder_drag_col == 2;
        w.on_lbutton_up(pl);
        // Slot 1 is retired Status (hidden), so visible order is [CPU, Name, ...]
        // while col_order keeps the hidden slot in place.
        const bool reordered = st.col_order[0] == 2 && st.col_order[2] == 0 && st.col_order[1] == 1 &&
                               w.settings().process_col_order[0] == 2 && st.reorder_drag_col < 0;
        procs_reset_columns(w, st);
        const bool reset_order = st.col_order[0] == 0 && w.settings().process_col_order[0] == 0;
        ux_check(ux, flow, "column-reorder-drag", dragging && reordered && reset_order,
                 "drag=" + std::to_string((int)dragging) + " order0=" + std::to_string(st.col_order[0]) +
                     " reset=" + std::to_string((int)reset_order));
    }

    // Editable search field: single click places the caret under the pointer
    // and arms visible blinking immediately, double click selects all, single
    // click after selection clears it, typing replaces the selection.
    {
        w.search_edit_.set(L"abcdefgh");
        w.search_edit_.active = false;
        w.focus_ = MainWindow::FocusNone;
        w.sync_caret_blink(false);
        const int mid_y = (w.lt_.search.top + w.lt_.search.bottom) / 2;
        const int inner_l = w.lt_.search.left + w.s(10);
        const POINT pr{ w.lt_.search.right - w.s(6), mid_y };
        w.on_mouse_move(pr);
        w.on_lbutton_down(pr);
        w.on_lbutton_up(pr);
        const bool click_right = w.focus_ == MainWindow::FocusSearch && w.search_edit_.active &&
                                 w.search_edit_.caret == 8 && !w.search_edit_.has_selection();
        const bool blink_on = w.caret_blink_.active && w.caret_blink_.visible &&
                              w.caret_blink_.interval_ms > 0;
        const int x3 = inner_l + static_cast<int>(text_measure(w.fonts().body, L"abc").cx);
        w.on_lbutton_down(POINT{ x3, mid_y });
        w.on_lbutton_up(POINT{ x3, mid_y });
        const bool click_mid = w.search_edit_.caret == 3 && w.search_edit_.anchor == 3 &&
                               !w.search_edit_.has_selection();
        const bool dbl = w.on_lbutton_dblclk(POINT{ x3, mid_y });
        const bool dbl_sel = dbl && w.search_edit_.has_selection() && w.search_edit_.caret == 8 &&
                             w.search_edit_.anchor == 0 && w.caret_blink_.active && w.caret_blink_.visible;
        w.on_lbutton_down(POINT{ inner_l, mid_y });
        w.on_lbutton_up(POINT{ inner_l, mid_y });
        const bool clear_sel = !w.search_edit_.has_selection() && w.search_edit_.caret == 0 &&
                               w.search_edit_.anchor == 0 && w.caret_blink_.active && w.caret_blink_.visible;
        w.on_lbutton_dblclk(POINT{ inner_l, mid_y });
        w.on_char(L'x');
        const bool replace = w.search_edit_.text == L"x" && w.search_edit_.caret == 1 &&
                             w.search_edit_.anchor == 1;
        // Blink timer phase flips on advance, stays visible/reset on input.
        w.caret_blink_.advance(nullptr, 0);
        const bool phase_off = !w.caret_blink_.visible;
        w.sync_caret_blink(true);
        const bool phase_reset = w.caret_blink_.visible;
        w.on_lbutton_dblclk(POINT{ inner_l, mid_y });
        w.search_edit_.clear();
        w.search_edit_.active = false;
        w.focus_ = MainWindow::FocusNone;
        w.sync_caret_blink(false);
        ux_check(ux, flow, "search-caret-click-dblclick",
                 click_right && blink_on && click_mid && dbl_sel && clear_sel && replace &&
                     phase_off && phase_reset,
                 "click=" + std::to_string((int)click_right) + " blink=" + std::to_string((int)blink_on) +
                     " mid=" + std::to_string((int)click_mid) + " dbl=" + std::to_string((int)dbl_sel) +
                     " clear=" + std::to_string((int)clear_sel) + " replace=" +
                     std::to_string((int)replace) + " phase=" + std::to_string((int)phase_off) +
                     "/" + std::to_string((int)phase_reset));
    }

    // Free-text search "edge": Microsoft Edge + the PC Manager group's matching
    // msedgewebview2 children (context root retained); no other apps.
    {
        ux_type_search(w, L"edge");
        procs_build(w, w.processes_view_);
        const int groups = static_cast<int>(w.processes_view_.display_groups.size());
        bool has_edge = false, has_pc = false, other = false;
        for (const core::AppGroup& g : w.processes_view_.display_groups) {
            if (g.main_pid == 4100 && g.pids.size() == 2)
                has_edge = true;
            else if (g.main_pid == 2510 && g.pids.size() == 2)
                has_pc = true;
            else
                other = true;
        }
        const bool child_ok = ux_find_process_row(w, 4120, 2) >= 0 &&
                              ux_find_process_row(w, 2510, 1) >= 0 &&
                              ux_find_process_row(w, 2511, 2) >= 0 &&
                              ux_find_process_row(w, 6100, 1) < 0;
        ux_check(ux, flow, "search-edge",
                 w.search_text() == L"edge" && groups == 2 && has_edge && has_pc && !other && child_ok,
                 "groups=" + std::to_string(groups) + " text_len=" + std::to_string(w.search_text().size()));
    }

    // Numeric filter "cpu>5": fewer groups (Edge 6.2%, Discord 5.1%).
    {
        ux_type_search(w, L"cpu>5");
        procs_build(w, w.processes_view_);
        const int groups = static_cast<int>(w.processes_view_.display_groups.size());
        bool has_discord = false, has_edge = false;
        for (const core::AppGroup& g : w.processes_view_.display_groups) {
            if (g.main_pid == 6100)
                has_discord = true;
            if (g.main_pid == 4100)
                has_edge = true;
        }
        ux_check(ux, flow, "search-cpu-filter",
                 w.search_text() == L"cpu>5" && groups == 2 && has_discord && has_edge,
                 "groups=" + std::to_string(groups));
    }

    // Clear the search box: all groups are back.
    {
        ux_clear_search(w);
        procs_build(w, w.processes_view_);
        const int groups = static_cast<int>(w.processes_view_.display_groups.size());
        ux_check(ux, flow, "search-clear", w.search_text().empty() && groups == 26,
                 "groups=" + std::to_string(groups));
    }

    // Filter "steam": only the Steam app group (with its helpers) + the
    // SteamService Background row; no unrelated apps, counts match groups.
    {
        ux_type_search(w, L"steam");
        procs_build(w, w.processes_view_);
        const auto& dg = w.processes_view_.display_groups;
        const core::AppGroup* steam = nullptr;
        const core::AppGroup* svc = nullptr;
        bool unrelated = false;
        for (const core::AppGroup& g : dg) {
            if (g.main_pid == 2300 && g.category == core::ProcessCategory::App)
                steam = &g;
            else if (g.main_pid == 2400 && g.category == core::ProcessCategory::Background)
                svc = &g;
            else if (g.main_pid != 2310 && g.main_pid != 2311 && g.main_pid != 2312 && g.main_pid != 2500 &&
                     g.main_pid != 2510 && g.main_pid != 2511 && g.main_pid != 2520 && g.main_pid != 2530 &&
                     g.main_pid != 4100 && g.main_pid != 6100 && g.main_pid != 3000)
                unrelated = true;
        }
        const bool rows_ok = ux_find_process_row(w, 2310, 2) >= 0 && ux_find_process_row(w, 4100, 1) < 0 &&
                             ux_find_process_row(w, 6100, 1) < 0 && ux_find_process_row(w, 3000, 1) < 0;
        ux_check(ux, flow, "filter-steam",
                 dg.size() == 2 && steam && steam->pids.size() == 4 && svc && svc->pids.size() == 1 &&
                     !unrelated && rows_ok && w.processes_view_.category_counts[0] == 1 &&
                     w.processes_view_.category_counts[1] == 1 && w.processes_view_.category_counts[2] == 0,
                 "groups=" + std::to_string(dg.size()) + " apps=" +
                     std::to_string(w.processes_view_.category_counts[0]) + " bg=" +
                     std::to_string(w.processes_view_.category_counts[1]));
        ux_clear_search(w);
        procs_build(w, w.processes_view_);
    }

    // Filter "pc manager": packaged PC Manager app group (with WebView2 helper
    // context) + its Background service; no other apps.
    {
        ux_type_search(w, L"pc manager");
        procs_build(w, w.processes_view_);
        const auto& dg = w.processes_view_.display_groups;
        const core::AppGroup* pc = nullptr;
        const core::AppGroup* svc = nullptr;
        bool unrelated = false;
        for (const core::AppGroup& g : dg) {
            if (g.main_pid == 2500 && g.category == core::ProcessCategory::App)
                pc = &g;
            else if (g.main_pid == 2530 && g.category == core::ProcessCategory::Background)
                svc = &g;
            else
                unrelated = true;
        }
        ux_check(ux, flow, "filter-pcmanager",
                 dg.size() == 2 && pc && pc->pids.size() == 4 && svc && svc->pids.size() == 1 &&
                     !unrelated && ux_find_process_row(w, 2510, 2) >= 0 &&
                     w.processes_view_.category_counts[0] == 1 &&
                     w.processes_view_.category_counts[1] == 1 &&
                     w.processes_view_.category_counts[2] == 0,
                 "groups=" + std::to_string(dg.size()));
        ux_clear_search(w);
        procs_build(w, w.processes_view_);
    }

    // Expand all / Collapse all toggle in List (mixed manual state) and Tree.
    {
        ProcessesViewState& st = w.processes_view_;
        st.expanded.clear();
        st.expanded.insert(4100); // mixed: only Edge expanded
        st.model_valid = false;
        procs_build(w, st);
        const bool mixed = !st.all_expanded && st.expandable_count > st.expanded_count;
        ux_click(w, st.toggle_expand_all);
        const bool expanded_all = st.all_expanded && st.expanded_count == st.expandable_count &&
                                  st.expanded.count(4100) != 0 && st.expanded.count(2500) != 0 &&
                                  st.expanded.count(2300) != 0 && ux_find_process_row(w, 2310, 2) >= 0;
        const RECT btn = st.toggle_expand_all;
        ux_click(w, btn);
        const bool collapsed_all = !st.all_expanded && st.expanded.empty() &&
                                   st.expanded_count == 0 && ux_find_process_row(w, 2310, 2) < 0 &&
                                   ux_find_process_row(w, 2300, 1) >= 0;
        ux_check(ux, flow, "expand-collapse-all-list", mixed && expanded_all && collapsed_all,
                 "mixed=" + std::to_string((int)mixed) + " exp=" + std::to_string((int)expanded_all) +
                     " col=" + std::to_string((int)collapsed_all));
    }
    {
        ProcessesViewState& st = w.processes_view_;
        ux_click(w, st.toggle_tree);
        procs_build(w, st);
        st.tree_expanded.clear();
        st.tree_expanded.insert(4100);
        st.model_valid = false;
        procs_build(w, st);
        const bool mixed = st.tree_mode && !st.all_expanded && st.expandable_count > st.expanded_count;
        ux_click(w, st.toggle_expand_all);
        const bool expanded_all = st.all_expanded && st.expanded_count == st.expandable_count &&
                                  st.tree_expanded.count(2600) == 0 && st.tree_expanded.count(2300) != 0 &&
                                  ux_find_process_row(w, 4120, 3) >= 0 && ux_find_process_row(w, 2310, 3) >= 0;
        ux_click(w, st.toggle_expand_all);
        const bool collapsed_all = !st.all_expanded && st.tree_expanded.empty() &&
                                   st.expanded_count == 0 && ux_find_process_row(w, 4120, 3) < 0 &&
                                   ux_find_process_row(w, 4100, 3) >= 0 && ux_find_process_row(w, 2300, 3) >= 0;
        ux_click(w, st.toggle_list);
        procs_build(w, st);
        ux_check(ux, flow, "expand-collapse-all-tree", mixed && expanded_all && collapsed_all && !st.tree_mode,
                 "mixed=" + std::to_string((int)mixed) + " exp=" + std::to_string((int)expanded_all) +
                     " col=" + std::to_string((int)collapsed_all));
    }

    // Select Discord (not efficient) and toggle Efficiency mode through the confirm dialog.
    {
        const int row = ux_find_process_row(w, 6100, 1);
        if (row >= 0)
            ux_click_point(w, ux_process_row_point(w, row, 80));
        const bool selected = w.processes_view_.selected_pid == 6100 &&
                              w.processes_view_.selected_group == L"Discord";
        const size_t log_before = g_fx.action_log.size();
        const size_t dlg_before = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0); // confirm "Enable"
        ux_click(w, w.processes_view_.btn_eff);
        const bool acted = g_fx.action_log.size() == log_before + 1 &&
                           g_fx.action_log.back() == L"efficiency_on:6100" &&
                           g_fx.dialogs.size() == dlg_before + 1 &&
                           g_fx.dialogs.back().title == L"Enable efficiency mode";
        ux_check(ux, flow, "efficiency-mode",
                 row >= 0 && selected && acted && w.status_ == L"Efficiency mode enabled for Discord.exe.",
                 "selected=" + std::to_string(w.processes_view_.selected_pid) + " calls=" +
                     std::to_string(g_fx.action_log.size() - log_before));
    }

    // Select Spotify and End task through the confirm dialog.
    {
        const int row = ux_find_process_row(w, 5200, 1);
        if (row >= 0)
            ux_click_point(w, ux_process_row_point(w, row, 80));
        const bool selected = w.processes_view_.selected_pid == 5200 &&
                              w.processes_view_.selected_group == L"Spotify";
        const size_t log_before = g_fx.action_log.size();
        const size_t dlg_before = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0); // confirm "End task"
        ux_click(w, w.processes_view_.btn_end);
        const bool acted = g_fx.action_log.size() == log_before + 1 &&
                           g_fx.action_log.back() == L"terminate:5200" &&
                           g_fx.dialogs.size() == dlg_before + 1 && g_fx.dialogs.back().title == L"End task";
        ux_check(ux, flow, "end-task", row >= 0 && selected && acted && w.status_ == L"Ended Spotify.",
                 "selected=" + std::to_string(w.processes_view_.selected_pid) + " calls=" +
                     std::to_string(g_fx.action_log.size() - log_before));
    }

    // More menu: Always on top page toggle (checked state, persistence, default off).
    {
        ProcessesViewState& st = w.processes_view_;
        const ProcsSel sel = procs_resolve_selection(w, st);
        const std::vector<ProcsSel> list = procs_resolve_selection_list(w, st);
        auto find_item = [](const std::vector<ThemedMenuSpec>& specs, int id) -> const ThemedMenuSpec* {
            for (const ThemedMenuSpec& e : specs) {
                if (!e.separator && e.id == id)
                    return &e;
            }
            return nullptr;
        };
        const int writes0 = g_fx.writes;
        const std::vector<ThemedMenuSpec> specs = procs_menu_specs(w, sel, list);
        const ThemedMenuSpec* item = find_item(specs, 30);
        const bool default_off = item && item->text == L"Always on top" && !item->checked && item->enabled;
        procs_handle_action(w, st, 30, sel, &list);
        const bool on_ok = w.settings_.always_on_top && w.status_ == L"Always on top enabled." &&
                           g_fx.writes == writes0 + 1 &&
                           g_fx.last_written_text.find(L"always_on_top=1") != std::wstring::npos;
        const std::vector<ThemedMenuSpec> specs_on = procs_menu_specs(w, sel, list);
        const ThemedMenuSpec* item_on = find_item(specs_on, 30);
        const bool checked_ok = item_on && item_on->checked;
        procs_handle_action(w, st, 30, sel, &list);
        const bool off_ok = !w.settings_.always_on_top && w.status_ == L"Always on top disabled." &&
                            g_fx.writes == writes0 + 2 &&
                            g_fx.last_written_text.find(L"always_on_top=0") != std::wstring::npos;
        const std::vector<ThemedMenuSpec> specs_off = procs_menu_specs(w, sel, list);
        const ThemedMenuSpec* item_off = find_item(specs_off, 30);
        ProcsSel none;
        std::vector<ProcsSel> no_list;
        const std::vector<ThemedMenuSpec> specs_empty = procs_menu_specs(w, none, no_list);
        const bool empty_ok = find_item(specs_empty, 30) != nullptr &&
                              !specs_empty.empty() && !specs_empty.front().separator;
        ux_check(ux, flow, "more-always-on-top",
                 default_off && on_ok && checked_ok && off_ok && item_off && !item_off->checked && empty_ok,
                 "default=" + std::to_string((int)default_off) + " on=" + std::to_string((int)on_ok) +
                     " checked=" + std::to_string((int)checked_ok) + " off=" + std::to_string((int)off_ok) +
                     " empty=" + std::to_string((int)empty_ok));
    }
}

void ux_flow_details(UxCtx& ux)
{
    const std::string flow = "details";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);
    ux_click(w, w.nav_item_rect(MainWindow::PageDetails));
    w.relayout();
    dets_build(w, w.details_view_);
    const int default_name_w =
        static_cast<int>(w.details_view_.col_rects[0].right - w.details_view_.col_rects[0].left);
    const int default_path_w =
        static_cast<int>(w.details_view_.col_rects[12].right - w.details_view_.col_rects[12].left);

    // Defaults match the v1.0.0 look: 12 dividers, fixed widths, Path fills to content_right.
    {
        DetailsViewState& st = w.details_view_;
        const int content_right = st.track.left - w.s(10);
        const bool ok = w.page_ == MainWindow::PageDetails && st.divider_count == 13 && default_name_w >= w.s(120) &&
                        default_path_w >= w.s(80) && static_cast<int>(st.col_rects[12].right) == content_right &&
                        static_cast<int>(st.col_rects[2].right - st.col_rects[2].left) == w.s(66) &&
                        static_cast<int>(st.col_rects[11].right - st.col_rects[11].left) == w.s(78);
        ux_check(ux, flow, "details-defaults", ok,
                 "divs=" + std::to_string(st.divider_count) + " path_right=" +
                     std::to_string(st.col_rects[12].right) + " content_right=" + std::to_string(content_right));
    }

    // Plain divider click (no drag) must leave responsive defaults untouched.
    {
        DetailsViewState& st = w.details_view_;
        int di = -1;
        for (int i = 0; i < st.divider_count; ++i)
            if (st.divider_col[i] == 1)
                di = i;
        bool ok = false;
        if (di >= 0) {
            const int writes0 = g_fx.writes;
            const POINT p{ st.divider_x[di], (st.header_row.top + st.header_row.bottom) / 2 };
            w.on_mouse_move(p);
            w.on_lbutton_down(p);
            w.on_mouse_move(POINT{ p.x + 1, p.y });
            w.on_lbutton_up(p);
            bool zero_widths = true;
            for (int i = 0; i < 13; ++i)
                if (st.col_widths[i] != 0 || w.settings().detail_col_widths[i] != 0)
                    zero_widths = false;
            const int name_after = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
            ok = !st.widths_custom && zero_widths && name_after == default_name_w && g_fx.writes == writes0;
            st.last_divider_click_ms = 0;
            st.last_divider_click_col = -1;
            ux_check(ux, flow, "details-click-no-materialize", ok,
                     "custom=" + std::to_string((int)st.widths_custom) + " zero=" +
                         std::to_string((int)zero_widths));
        } else {
            ux_check(ux, flow, "details-click-no-materialize", false, "divider not found");
        }
    }

    // Drag the PID column's right edge +20 px: only PID grows, Status keeps its
    // width and shifts right by 20 (flow layout, independent widths).
    {
        DetailsViewState& st = w.details_view_;
        int di = -1;
        for (int i = 0; i < st.divider_count; ++i)
            if (st.divider_col[i] == 1)
                di = i;
        const int before_pid = di >= 0 ? static_cast<int>(st.col_rects[1].right - st.col_rects[1].left) : 0;
        const int before_status = di >= 0 ? static_cast<int>(st.col_rects[2].right - st.col_rects[2].left) : 0;
        const int before_status_left = di >= 0 ? static_cast<int>(st.col_rects[2].left) : 0;
        if (di >= 0) {
            const POINT p{ st.divider_x[di], (st.header_row.top + st.header_row.bottom) / 2 };
            w.on_mouse_move(p);
            const bool hover = st.cursor_sizewe && st.hover_divider == di;
            w.on_lbutton_down(p);
            const POINT p2{ p.x + 20, p.y };
            w.on_mouse_move(p2);
            w.on_lbutton_up(p2);
            const int after_pid = static_cast<int>(st.col_rects[1].right - st.col_rects[1].left);
            const int after_status = static_cast<int>(st.col_rects[2].right - st.col_rects[2].left);
            const int after_status_left = static_cast<int>(st.col_rects[2].left);
            const bool ok = hover && !st.drag_resize && after_pid == before_pid + 20 &&
                            after_status == before_status && after_status_left == before_status_left + 20 &&
                            st.widths_custom && w.settings().detail_col_widths[1] > 0 &&
                            w.settings().detail_col_widths[2] > 0;
            ux_check(ux, flow, "details-drag-resize", ok,
                     "pid=" + std::to_string(before_pid) + "->" + std::to_string(after_pid) + " status=" +
                         std::to_string(before_status) + "->" + std::to_string(after_status));
        } else {
            ux_check(ux, flow, "details-drag-resize", false, "divider not found");
        }
    }

    // Double-click the Status column's right edge auto-fits Status; Name is untouched.
    {
        DetailsViewState& st = w.details_view_;
        int di = -1;
        for (int i = 0; i < st.divider_count; ++i)
            if (st.divider_col[i] == 2)
                di = i;
        const int before_status = di >= 0 ? static_cast<int>(st.col_rects[2].right - st.col_rects[2].left) : 0;
        const int before_name = di >= 0 ? static_cast<int>(st.col_rects[0].right - st.col_rects[0].left) : 0;
        if (di >= 0) {
            const POINT p{ st.divider_x[di], (st.header_row.top + st.header_row.bottom) / 2 };
            w.on_mouse_move(p);
            w.on_lbutton_down(p);
            w.on_lbutton_up(p);
            w.on_mouse_move(p);
            w.on_lbutton_down(p);
            w.on_lbutton_up(p);
            const int after_status = static_cast<int>(st.col_rects[2].right - st.col_rects[2].left);
            const int after_name = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
            const int logical = w.settings().detail_col_widths[2];
            const bool ok = before_status > 0 && after_status != before_status &&
                            logical >= kDetsMinWidths[2] && logical <= 600 &&
                            std::abs(after_status - w.s(logical)) <= 1 && after_name == before_name;
            ux_check(ux, flow, "details-autofit-dblclick", ok,
                     "status_px=" + std::to_string(before_status) + "->" + std::to_string(after_status) + " name=" +
                         std::to_string(before_name) + "->" + std::to_string(after_name));
        } else {
            ux_check(ux, flow, "details-autofit-dblclick", false, "divider not found");
        }
    }

    // Hide User (same path as the header menu), hide Path (default layout: Name fills), restore + reset defaults.
    {
        DetailsViewState& st = w.details_view_;
        dets_reset_columns(w, st); // back to responsive defaults (Name/Path flexible)
        const int content_right = st.track.left - w.s(10);
        const int name_before = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
        dets_toggle_column(w, st, 3); // hide User
        const bool hidden = (w.settings().detail_col_mask & (1u << 3)) == 0 && (st.col_mask & (1u << 3)) == 0 &&
                            st.col_rects[3].right <= st.col_rects[3].left &&
                            st.col_rects[2].right + w.s(kDetsColGap) == st.col_rects[4].left;
        dets_toggle_column(w, st, 3); // show User again
        const bool shown = (st.col_mask & (1u << 3)) != 0 && st.col_rects[3].right > st.col_rects[3].left;
        dets_toggle_column(w, st, 12); // hide Path -> Name fills the freed space
        const int name_after = static_cast<int>(st.col_rects[0].right - st.col_rects[0].left);
        const bool path_hidden_ok = (st.col_mask & (1u << 12)) == 0 && static_cast<int>(st.col_rects[11].right) == content_right &&
                                    name_after > name_before;
        dets_toggle_column(w, st, 12);
        dets_reset_columns(w, st);
        const bool reset_ok = st.col_mask == kDetsDefaultMask && static_cast<int>(st.col_rects[12].right) == content_right &&
                              static_cast<int>(st.col_rects[12].right - st.col_rects[12].left) == default_path_w &&
                              static_cast<int>(st.col_rects[0].right - st.col_rects[0].left) == default_name_w;
        bool zero = true;
        for (int i = 0; i < 13; ++i) {
            if (st.col_widths[i] != 0 || w.settings().detail_col_widths[i] != 0)
                zero = false;
        }
        ux_check(ux, flow, "details-hide-path-reset", hidden && shown && path_hidden_ok && reset_ok && zero,
                 "hidden=" + std::to_string((int)hidden) + " path_hidden=" + std::to_string((int)path_hidden_ok) +
                     " reset=" + std::to_string((int)reset_ok) + " name=" + std::to_string(name_before) + "->" +
                     std::to_string(name_after));
    }
}

void ux_flow_quick(UxCtx& ux)
{
    const std::string flow = "quick";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);
    (void)w;
    const QuickPanelLayout lop = quick_panel_layout(96, true);
    const QuickPanelLayout nolop = quick_panel_layout(96, false);
    const bool ok1 = quick_panel_hit(lop, center_of(lop.btn_boost)) == QPHit_Boost &&
                     quick_panel_hit(lop, center_of(lop.btn_cleaner)) == QPHit_OpenCleaner &&
                     quick_panel_hit(lop, center_of(lop.row_refresh)) == QPHit_Refresh &&
                     quick_panel_hit(lop, center_of(lop.row_open)) == QPHit_Open &&
                     quick_panel_hit(lop, POINT{ 2, 2 }) == QPHit_None && lop.has_cleaner_buttons &&
                     lop.height > lop.width * 3 / 4;
    ux_check(ux, flow, "quick-layout-hit-test", ok1,
             "w=" + std::to_string(lop.width) + " h=" + std::to_string(lop.height));
    const bool ok2 = !nolop.has_cleaner_buttons &&
                     quick_panel_hit(nolop, center_of(nolop.row_open)) == QPHit_Open &&
                     quick_panel_hit(nolop, center_of(nolop.row_refresh)) == QPHit_Refresh &&
                     nolop.height < lop.height;
    ux_check(ux, flow, "quick-no-cleaner-layout", ok2, "h=" + std::to_string(nolop.height));
    const QuickPanelLayout lop144 = quick_panel_layout(144, true);
    const bool ok3 = lop144.width > lop.width && lop144.height > lop.height &&
                     quick_panel_hit(lop144, center_of(lop144.btn_boost)) == QPHit_Boost &&
                     quick_panel_hit(lop144, center_of(lop144.row_open)) == QPHit_Open;
    ux_check(ux, flow, "quick-dpi-scale", ok3, "w=" + std::to_string(lop144.width));
}

void ux_flow_pages(UxCtx& ux)
{
    const std::string flow = "pages";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);

    // ---- App history: header sort toggle + Delete usage history (fake confirm).
    ux_click(w, w.nav_item_rect(MainWindow::PageHistory));
    ux_check(ux, flow, "history-page",
             w.page_ == MainWindow::PageHistory && w.history_.size() == 10 &&
                 w.history_view_.sort_key == core::HistorySortKey::CpuTime && w.history_view_.sort_desc,
             "entries=" + std::to_string(w.history_.size()));
    {
        ux_click(w, w.history_view_.sort_cells[1]); // CPU time header
        ux_check(ux, flow, "history-sort-toggle",
                 w.history_view_.sort_key == core::HistorySortKey::CpuTime && !w.history_view_.sort_desc,
                 "desc=" + std::to_string((int)w.history_view_.sort_desc));
    }
    {
        const int writes0 = g_fx.writes;
        g_fx.dialog_answers.push_back(0); // confirm "Delete history"
        ux_click(w, w.history_view_.btn_delete);
        const bool wrote_history = g_fx.writes == writes0 + 1 && !g_fx.written_paths.empty() &&
                                   g_fx.written_paths.back() == fake_history_path();
        const bool dlg_ok = !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Delete usage history";
        ux_check(ux, flow, "history-delete",
                 w.history_.empty() && wrote_history && dlg_ok && w.status_ == L"Usage history deleted." &&
                     !w.history_dirty_,
                 "entries=" + std::to_string(w.history_.size()) + " writes=" +
                     std::to_string(g_fx.writes - writes0));
    }

    // ---- Startup apps: select first row (Discord) and toggle Disable.
    ux_click(w, w.nav_item_rect(MainWindow::PageStartup));
    ux_check(ux, flow, "startup-page",
             w.page_ == MainWindow::PageStartup && w.startup_.size() == 8 && w.startup_view_.selected == -1,
             "entries=" + std::to_string(w.startup_.size()));
    {
        const RECT body = w.startup_view_.body;
        ux_click_point(w, POINT{ body.left + w.s(160), body.top + w.s(2) + w.s(10) });
        const bool selected = w.startup_view_.selected == 0 &&
                              w.startup_view_.selected_key == L"Discord|reg|HKCU Run";
        const size_t log_before = g_fx.action_log.size();
        const size_t dlg_before = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0); // confirm "Disable"
        ux_click(w, w.startup_view_.btn_toggle);
        const bool acted = g_fx.action_log.size() == log_before + 1 &&
                           g_fx.action_log.back() == L"startup_disable:Discord" &&
                           g_fx.dialogs.size() == dlg_before + 1 &&
                           g_fx.dialogs.back().title == L"Disable startup app";
        ux_check(ux, flow, "startup-toggle",
                 selected && acted && w.status_ == L"Disabled \u201CDiscord\u201D.",
                 "selected=" + std::to_string(w.startup_view_.selected) + " calls=" +
                     std::to_string(g_fx.action_log.size() - log_before));
    }

    // ---- Services: select first running row (AudioSrv), Stop, then Open Services.
    ux_click(w, w.nav_item_rect(MainWindow::PageServices));
    ux_check(ux, flow, "services-page",
             w.page_ == MainWindow::PageServices && w.services_.size() == 13 &&
                 w.services_view_.selected_name.empty(),
             "entries=" + std::to_string(w.services_.size()));
    {
        const RECT body = w.services_view_.body;
        ux_click_point(w, POINT{ body.left + w.s(160), body.top + w.s(2) + w.s(10) });
        const bool selected = w.services_view_.selected == 0 && w.services_view_.selected_name == L"AudioSrv";
        const size_t log_before = g_fx.action_log.size();
        const size_t dlg_before = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0); // confirm "Stop"
        ux_click(w, w.services_view_.btn_stop);
        const bool acted = g_fx.action_log.size() == log_before + 1 &&
                           g_fx.action_log.back() == L"service_stop:AudioSrv" &&
                           g_fx.dialogs.size() == dlg_before + 1 && g_fx.dialogs.back().title == L"Stop service";
        ux_check(ux, flow, "services-stop", selected && acted && w.status_ == L"Stopping service AudioSrv\u2026",
                 "selected=" + std::to_string(w.services_view_.selected));
    }
    {
        const int calls0 = g_fx.open_services_console_calls;
        const size_t log_before = g_fx.action_log.size();
        const size_t dlg_before = g_fx.dialogs.size();
        ux_click(w, w.services_view_.btn_console);
        const bool ok = g_fx.open_services_console_calls == calls0 + 1 &&
                        g_fx.action_log.size() == log_before + 1 &&
                        g_fx.action_log.back() == L"open_services_console" && g_fx.dialogs.size() == dlg_before;
        ux_check(ux, flow, "services-open-console", ok,
                 "console_calls=" + std::to_string(g_fx.open_services_console_calls));
    }

    // ---- Cleaner bridge: Boost, Analyze, Open LightCleaner via fake bridge counters.
    ux_click(w, w.nav_item_rect(MainWindow::PageCleaner));
    ux_check(ux, flow, "cleaner-page",
             w.page_ == MainWindow::PageCleaner && w.cleaner_.installed && w.cleaner_.link_fresh,
             "installed=" + std::to_string((int)w.cleaner_.installed));
    {
        const int calls0 = g_fx.cleaner_boost_calls;
        const size_t log_before = g_fx.action_log.size();
        ux_click(w, w.cleaner_view_.btn_boost);
        const bool ok = g_fx.cleaner_boost_calls == calls0 + 1 && g_fx.action_log.size() == log_before + 1 &&
                        g_fx.action_log.back() == L"cleaner_boost:" &&
                        w.status_ == L"Asked LightCleaner to boost this PC\u2026";
        ux_check(ux, flow, "cleaner-boost", ok,
                 "boost_calls=" + std::to_string(g_fx.cleaner_boost_calls));
    }
    {
        const int analyze0 = g_fx.cleaner_analyze_calls;
        const int open0 = g_fx.cleaner_open_calls;
        ux_click(w, w.cleaner_view_.btn_analyze);
        const bool analyze_ok = g_fx.cleaner_analyze_calls == analyze0 + 1 &&
                                g_fx.action_log.back() == L"cleaner_analyze:" &&
                                w.status_ == L"Asked LightCleaner to analyze junk files\u2026";
        ux_click(w, w.cleaner_view_.btn_open);
        const bool open_ok = g_fx.cleaner_open_calls == open0 + 1 && g_fx.action_log.back() == L"cleaner_open:" &&
                             w.status_ == L"Opening LightCleaner\u2026";
        ux_check(ux, flow, "cleaner-analyze-open", analyze_ok && open_ok,
                 "analyze_calls=" + std::to_string(g_fx.cleaner_analyze_calls) + " open_calls=" +
                     std::to_string(g_fx.cleaner_open_calls));
    }

    // ---- Settings: N1 Task Manager integration first/top, then appearance,
    // refresh, behavior, ProBalance and data; Updates second-to-last and About last.
    ux_click(w, w.nav_item_rect(MainWindow::PageSettings));
    ux_check(ux, flow, "settings-page",
             w.page_ == MainWindow::PageSettings && w.settings_.theme_mode == 1 && w.settings_.refresh_ms == 1000 &&
                 w.settings_.confirm_end_task,
             "theme_mode=" + std::to_string(w.settings_.theme_mode));
    {
        const SettingsViewState& st = w.settings_view_;
        const bool card_ok = st.toggle_row_taskmgr.right > st.toggle_row_taskmgr.left &&
                             st.toggle_row_taskmgr.top >= st.area.top &&
                             st.toggle_row_taskmgr.top < st.area.top + w.s(80) &&
                             st.pills_theme[0].right > st.pills_theme[0].left &&
                             st.toggle_row_taskmgr.top < st.pills_theme[0].top;
        ux_check(ux, flow, "settings-taskmgr-top", card_ok,
                 "tm_top=" + std::to_string(st.toggle_row_taskmgr.top) + " theme_top=" +
                     std::to_string(st.pills_theme[0].top) + " area_top=" + std::to_string(st.area.top));
    }
    // ---- Windows Task Manager toggle (N1 top card; fake IFEO calls).
    {
        ux_click(w, w.settings_view_.toggle_row_taskmgr);
        const bool ok = g_fx.taskmgr_replace_enable_calls == 1 && g_fx.taskmgr_replace_disable_calls == 0 &&
                        w.taskmgr_replace_.state == TaskMgrReplaceState::Enabled &&
                        g_fx.taskmgr_replace.state == TaskMgrReplaceState::Enabled &&
                        w.status_ == L"Task Manager opens LightTaskMgr.";
        ux_check(ux, flow, "settings-taskmgr-enable", ok,
                 "enable_calls=" + std::to_string(g_fx.taskmgr_replace_enable_calls) +
                     " state=" + std::to_string(static_cast<int>(w.taskmgr_replace_.state)));
    }
    {
        ux_click(w, w.settings_view_.toggle_row_taskmgr);
        const bool ok = g_fx.taskmgr_replace_enable_calls == 1 && g_fx.taskmgr_replace_disable_calls == 1 &&
                        w.taskmgr_replace_.state == TaskMgrReplaceState::Disabled &&
                        g_fx.taskmgr_replace.state == TaskMgrReplaceState::Disabled &&
                        w.status_ == L"Task Manager still opens Windows Task Manager.";
        ux_check(ux, flow, "settings-taskmgr-disable", ok,
                 "disable_calls=" + std::to_string(g_fx.taskmgr_replace_disable_calls) +
                     " state=" + std::to_string(static_cast<int>(w.taskmgr_replace_.state)));
    }
    {
        // N2: Appearance (theme segments) + Refresh interval.
        ux_click(w, w.settings_view_.pills_theme[2]); // Dark
        const bool dark_ok = w.settings_.theme_mode == 2 && w.theme_.dark;
        ux_click(w, w.settings_view_.pills_theme[0]); // System
        const Theme sys = load_theme(0);
        const bool system_ok = w.settings_.theme_mode == 0 && w.theme_.dark == sys.dark && w.theme_.bg == sys.bg;
        ux_click(w, w.settings_view_.pills_theme[1]); // Light (deterministic for later captures)
        const bool light_ok = w.settings_.theme_mode == 1 && !w.theme_.dark &&
                              g_fx.config_text.find(L"theme_mode=1") != std::wstring::npos;
        ux_click(w, w.settings_view_.pills_refresh[2]); // 2 s
        const bool refresh_ok = w.settings_.refresh_ms == 2000 &&
                                g_fx.config_text.find(L"refresh_ms=2000") != std::wstring::npos;
        ux_check(ux, flow, "settings-theme-refresh", dark_ok && system_ok && light_ok && refresh_ok,
                 "dark=" + std::to_string((int)dark_ok) + " system=" + std::to_string((int)system_ok) +
                     " light=" + std::to_string((int)light_ok) + " refresh=" + std::to_string((int)refresh_ok));
    }
    {
        // N3: Behavior toggles are 40x20 switches at the right edge of their rows.
        const SettingsViewState& st3 = w.settings_view_;
        bool toggle_geo_ok = st3.toggle_box_taskmgr.right - st3.toggle_box_taskmgr.left == w.s(kToggleSwitchW) &&
                             st3.toggle_box_taskmgr.bottom - st3.toggle_box_taskmgr.top == w.s(kToggleSwitchH) &&
                             st3.toggle_box_taskmgr.right == st3.toggle_row_taskmgr.right;
        for (int i = 0; i < 4 && toggle_geo_ok; ++i) {
            const RECT& b = st3.toggle_boxes[i];
            const RECT& r = st3.toggle_rows[i];
            toggle_geo_ok = b.right - b.left == w.s(kToggleSwitchW) &&
                            b.bottom - b.top == w.s(kToggleSwitchH) && b.right == r.right &&
                            b.left > r.left && b.top >= r.top && b.bottom <= r.bottom;
        }
        ux_check(ux, flow, "settings-toggle-geometry", toggle_geo_ok,
                 "box0=" + std::to_string(st3.toggle_boxes[0].right - st3.toggle_boxes[0].left) + "x" +
                     std::to_string(st3.toggle_boxes[0].bottom - st3.toggle_boxes[0].top));
        const int writes0 = g_fx.writes;
        ux_click(w, w.settings_view_.toggle_boxes[0]); // switch itself: Confirm -> off
        const bool off_ok = !w.settings_.confirm_end_task && g_fx.writes == writes0 + 1 &&
                            g_fx.config_text.find(L"confirm_end_task=0") != std::wstring::npos;
        ux_click(w, w.settings_view_.toggle_rows[0]); // restore on
        const bool on_ok = w.settings_.confirm_end_task && g_fx.writes == writes0 + 2 &&
                           g_fx.config_text.find(L"confirm_end_task=1") != std::wstring::npos;
        ux_check(ux, flow, "settings-toggle-confirm", off_ok && on_ok,
                 "off=" + std::to_string((int)off_ok) + " on=" + std::to_string((int)on_ok) + " writes=" +
                     std::to_string(g_fx.writes - writes0));
    }
    {
        // Show tray icon toggle applies immediately (add/remove) and persists.
        const int add0 = g_fx.tray_add_calls;
        const int rem0 = g_fx.tray_remove_calls;
        w.hwnd_ = reinterpret_cast<HWND>(static_cast<uintptr_t>(1));
        w.tray_added_ = true;
        ux_click(w, w.settings_view_.toggle_rows[2]); // Show tray icon -> off
        const bool off_ok = !w.settings_.show_tray && !w.tray_added_ && g_fx.tray_remove_calls == rem0 + 1 &&
                            g_fx.tray_add_calls == add0 &&
                            g_fx.config_text.find(L"show_tray=0") != std::wstring::npos;
        ux_click(w, w.settings_view_.toggle_rows[2]); // -> on
        const bool on_ok = w.settings_.show_tray && w.tray_added_ && g_fx.tray_add_calls == add0 + 1 &&
                           g_fx.tray_remove_calls == rem0 + 1 &&
                           g_fx.config_text.find(L"show_tray=1") != std::wstring::npos;
        w.hwnd_ = nullptr;
        ux_check(ux, flow, "settings-tray-runtime", off_ok && on_ok,
                 "off=" + std::to_string((int)off_ok) + " on=" + std::to_string((int)on_ok) +
                     " add=" + std::to_string(g_fx.tray_add_calls - add0) +
                     " rem=" + std::to_string(g_fx.tray_remove_calls - rem0));
    }
    {
        // Integration card: Desktop/Start Menu shortcut toggles + Explorer shell toggle.
        w.on_mouse_wheel(-WHEEL_DELTA * 7, center_of(w.settings_view_.area));
        const bool scrolled = w.settings_view_.scroll > 0;
        ux_check(ux, flow, "settings-integration-visible", scrolled,
                 "scroll=" + std::to_string(w.settings_view_.scroll));
        const SettingsViewState& st = w.settings_view_;
        bool geo_ok = true;
        for (int i = 0; i < 3; ++i) {
            const RECT& b = st.toggle_boxes_integration[i];
            const RECT& r = st.toggle_rows_integration[i];
            geo_ok = geo_ok && b.right > b.left && b.bottom > b.top &&
                     b.right - b.left == w.s(kToggleSwitchW) &&
                     b.bottom - b.top == w.s(kToggleSwitchH) && b.right == r.right &&
                     b.left > r.left && b.top >= r.top && b.bottom <= r.bottom;
        }
        const int d0 = g_fx.desktop_shortcut_set_calls;
        const int m0 = g_fx.start_menu_shortcut_set_calls;
        const int s0 = g_fx.shell_integration_set_calls;
        ux_click(w, st.toggle_rows_integration[0]);
        const bool desktop_ok = g_fx.desktop_shortcut_set_calls == d0 + 1 &&
                                g_fx.desktop_shortcut_enabled &&
                                w.settings_view_.desktop_shortcut_enabled &&
                                w.status_ == L"Desktop shortcut created.";
        ux_click(w, st.toggle_rows_integration[1]);
        const bool menu_ok = g_fx.start_menu_shortcut_set_calls == m0 + 1 &&
                             g_fx.start_menu_shortcut_enabled &&
                             w.settings_view_.start_menu_shortcut_enabled &&
                             w.status_ == L"Start Menu shortcut created.";
        ux_click(w, st.toggle_rows_integration[2]);
        const bool shell_ok = g_fx.shell_integration_set_calls == s0 + 1 &&
                              g_fx.shell_integration_enabled &&
                              w.settings_view_.shell_integration_enabled &&
                              w.status_.find(L"Explorer integration enabled") != std::wstring::npos;
        ux_check(ux, flow, "settings-integration-toggles",
                 geo_ok && desktop_ok && menu_ok && shell_ok,
                 "geo=" + std::to_string((int)geo_ok) + " desktop=" + std::to_string((int)desktop_ok) +
                     " menu=" + std::to_string((int)menu_ok) + " shell=" + std::to_string((int)shell_ok));
    }
    {
        // Scroll to the bottom: Updates must sit above About and below the other cards.
        w.on_mouse_wheel(-WHEEL_DELTA * 20, center_of(w.settings_view_.area));
        ux_check(ux, flow, "settings-scrolled-bottom",
                 w.page_ == MainWindow::PageSettings && w.settings_view_.scroll > 0,
                 "scroll=" + std::to_string(w.settings_view_.scroll));
        const SettingsViewState& st = w.settings_view_;
        const bool order_ok = st.btn_update.right > st.btn_update.left &&
                              rect_contains(st.area, center_of(st.btn_update)) &&
                              st.btn_about.right > st.btn_about.left &&
                              st.btn_update.top > w.lt_.page_area.top &&
                              st.btn_update.bottom < st.btn_about.top &&
                              st.btn_about.bottom < st.area.bottom;
        ux_check(ux, flow, "settings-updates-before-about", order_ok,
                 "update_top=" + std::to_string(st.btn_update.top) + " about_top=" +
                     std::to_string(st.btn_about.top) + " area_bottom=" +
                     std::to_string(st.area.bottom));
    }
    {
        const SettingsViewState& st = w.settings_view_;
        const size_t before = g_fx.opened_urls.size();
        ux_click(w, st.btn_about);
        const bool ok = st.btn_about.bottom - st.btn_about.top == w.s(32) &&
                        g_fx.opened_urls.size() == before + 1 &&
                        g_fx.opened_urls.back() == L"https://github.com/LightSuite/LightTaskMgr";
        ux_check(ux, flow, "settings-about-button", ok,
                 "url=" + (g_fx.opened_urls.empty() ? std::string("(none)")
                                                    : std::string(g_fx.opened_urls.back().begin(),
                                                                  g_fx.opened_urls.back().end())));
    }
    {
        // Updates card (second-to-last, immediately above About): check -> available -> download & install.
        g_fx.update_latest_version = L"v1.1.0";
        g_fx.update_available = false;
        ux_click(w, w.settings_view_.btn_update);
        const bool uptodate_ok = g_fx.update_check_calls == 1 &&
                                 w.update_state_ == MainWindow::UpdateUiState::UpToDate &&
                                 w.update_status_.find(L"up to date") != std::wstring::npos;
        ux_check(ux, flow, "settings-update-uptodate", uptodate_ok,
                 "checks=" + std::to_string(g_fx.update_check_calls));
        g_fx.update_available = true;
        ux_click(w, w.settings_view_.btn_update);
        const bool available_ok = g_fx.update_check_calls == 2 &&
                                  w.update_state_ == MainWindow::UpdateUiState::Available &&
                                  w.update_status_.find(L"v1.1.0") != std::wstring::npos;
        ux_check(ux, flow, "settings-update-available", available_ok,
                 "checks=" + std::to_string(g_fx.update_check_calls));
        ux_click(w, w.settings_view_.btn_update);
        const bool install_ok = g_fx.update_download_calls == 1 && g_fx.update_install_calls == 1 &&
                                w.update_state_ == MainWindow::UpdateUiState::Installing &&
                                w.update_status_.find(L"Installing") != std::wstring::npos;
        ux_check(ux, flow, "settings-update-install", install_ok,
                 "downloads=" + std::to_string(g_fx.update_download_calls) +
                     " installs=" + std::to_string(g_fx.update_install_calls));
        // Reset to Idle so later settings steps/captures are unaffected.
        w.update_state_ = MainWindow::UpdateUiState::Idle;
        w.update_status_.clear();
        w.update_info_ = UpdateCheckResult{};
    }
}

int ux_count_action(const std::vector<std::wstring>& log, size_t from, const std::wstring& prefix)
{
    int n = 0;
    for (size_t i = from; i < log.size(); ++i) {
        if (log[i].rfind(prefix, 0) == 0)
            ++n;
    }
    return n;
}

void ux_flow_features(UxCtx& ux)
{
    const std::string flow = "features";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);
    ProcessesViewState& pst = w.processes_view_;

    // ---- Tree view: toggle, aggregates, indentation.
    procs_build(w, pst); // fills toolbar geometry before the first click
    ux_click(w, pst.toggle_tree);
    procs_build(w, pst);
    {
        const int r4100 = ux_find_process_row(w, 4100, 3);
        const int r4120 = ux_find_process_row(w, 4120, 3);
        bool agg_ok = false, depth_ok = false;
        if (r4100 >= 0) {
            const auto& row = pst.rows[static_cast<size_t>(r4100)];
            const auto& node = pst.tree.nodes[static_cast<size_t>(row.tree_node)];
            agg_ok = node.aggregate.process_count == 2 &&
                     node.aggregate.mem_bytes == (420ULL + 180ULL) * kMB &&
                     node.aggregate.cpu_percent > 8.29 && node.aggregate.cpu_percent < 8.31;
        }
        if (r4120 >= 0) {
            const auto& row = pst.rows[static_cast<size_t>(r4120)];
            depth_ok = row.depth > 0 && row.depth == pst.tree.nodes[static_cast<size_t>(row.tree_node)].depth;
        }
        ux_check(ux, flow, "tree-toggle-aggregate",
                 pst.tree_mode && w.settings_.process_tree_mode && w.settings_.process_tree_expand_set &&
                     r4100 >= 0 && r4120 >= 0 && agg_ok && depth_ok &&
                     pst.rows[static_cast<size_t>(r4120)].top > pst.rows[static_cast<size_t>(r4100)].top,
                 "tree=" + std::to_string((int)pst.tree_mode) + " r4100=" + std::to_string(r4100) +
                     " r4120=" + std::to_string(r4120) + " agg=" + std::to_string((int)agg_ok) +
                     " depth=" + std::to_string((int)depth_ok));
    }
    // ---- Tree search keeps app root + matching descendants; the windowed app
    // root is detached from explorer.exe (top-level like Windows Task Manager).
    {
        ux_type_search(w, L"msedge");
        procs_build(w, pst);
        const bool ancestors = ux_find_process_row(w, 4100, 3) >= 0 && ux_find_process_row(w, 4120, 3) >= 0 &&
                               ux_find_process_row(w, 2500, 3) >= 0 && ux_find_process_row(w, 2510, 3) >= 0 &&
                               ux_find_process_row(w, 2511, 3) >= 0;
        const bool absent = ux_find_process_row(w, 5200, 3) < 0 && ux_find_process_row(w, 3000, 3) < 0 &&
                            ux_find_process_row(w, 900, 3) < 0;
        const int rows_n = static_cast<int>(pst.rows.size());
        ux_check(ux, flow, "tree-search-ancestors", ancestors && absent && rows_n == 5,
                 "ancestors=" + std::to_string((int)ancestors) + " absent=" + std::to_string((int)absent) +
                     " rows=" + std::to_string(rows_n));
        ux_clear_search(w);
        procs_build(w, pst);
    }
    {
        const int r4100 = ux_find_process_row(w, 4100, 3);
        bool collapsed = false, reexpanded = false;
        if (r4100 >= 0) {
            auto chevron_pt = [&]() {
                const auto& row = pst.rows[static_cast<size_t>(ux_find_process_row(w, 4100, 3))];
                return POINT{ pst.col_rects[0].left + w.s(12 + 18 * row.depth + 5),
                              pst.list_area.top + (row.top + row.bottom) / 2 - pst.scroll };
            };
            ux_click_point(w, chevron_pt());
            procs_build(w, pst);
            collapsed = ux_find_process_row(w, 4120, 3) < 0 && pst.tree_expanded.count(4100) == 0 &&
                        w.settings_.process_tree_expanded.find(L"4100") == std::wstring::npos;
            if (ux_find_process_row(w, 4100, 3) >= 0)
                ux_click_point(w, chevron_pt());
            procs_build(w, pst);
            reexpanded = ux_find_process_row(w, 4120, 3) >= 0 && pst.tree_expanded.count(4100) != 0;
        }
        ux_check(ux, flow, "tree-collapse-expand", r4100 >= 0 && collapsed && reexpanded,
                 "collapsed=" + std::to_string((int)collapsed) + " reexpanded=" + std::to_string((int)reexpanded));
    }
    // ---- Back to flat List, multi-selection.
    ux_click(w, pst.toggle_list);
    procs_build(w, pst);
    {
        const int r5200 = ux_find_process_row(w, 5200, 1);
        const int r6100 = ux_find_process_row(w, 6100, 1);
        const int r7000 = ux_find_process_row(w, 7000, 1);
        bool single = false, ctrl_two = false, shift_range = false;
        if (r5200 >= 0) {
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
            single = pst.selected_pids.size() == 1 && pst.selected_pids.count(5200) == 1 &&
                     pst.selected_pid == 5200;
        }
        if (r6100 >= 0) {
            const POINT pt = ux_process_row_point(w, r6100, 80);
            w.modifier_ctrl_ = true;
            w.mouse_processes_down(pt, false);
            w.mouse_processes_up(pt);
            w.modifier_ctrl_ = false;
            ctrl_two = pst.selected_pids.size() == 2 && pst.selected_pids.count(5200) == 1 &&
                       pst.selected_pids.count(6100) == 1;
        }
        if (r7000 >= 0 && r6100 >= 0) {
            const POINT pt = ux_process_row_point(w, r7000, 80);
            w.modifier_shift_ = true;
            w.mouse_processes_down(pt, false);
            w.mouse_processes_up(pt);
            w.modifier_shift_ = false;
            shift_range = pst.selected_pids.size() == 4 && pst.selected_pids.count(6100) == 1 &&
                          pst.selected_pids.count(5200) == 1 && pst.selected_pids.count(9100) == 1 &&
                          pst.selected_pids.count(7000) == 1 && pst.selected_pids.count(4100) == 0;
        }
        ux_check(ux, flow, "multi-select",
                 !pst.tree_mode && single && ctrl_two && shift_range && w.settings_.process_tree_mode == false,
                 "single=" + std::to_string((int)single) + " ctrl=" + std::to_string((int)ctrl_two) +
                     " shift=" + std::to_string((int)shift_range) + " sel=" + std::to_string(pst.selected_pids.size()));
    }
    {
        // Empty-space click clears the selection (with a one-row search result).
        ux_type_search(w, L"spotify");
        procs_build(w, pst);
        const POINT blank{ pst.list_area.left + w.s(80), pst.list_area.top + w.s(220) };
        w.on_mouse_move(blank);
        w.on_lbutton_down(blank);
        w.on_lbutton_up(blank);
        const bool cleared = pst.selected_pids.empty() && pst.selected_pid == 0 && pst.selected_group.empty();
        ux_check(ux, flow, "click-empty-clears", cleared, "selected=" + std::to_string(pst.selected_pids.size()));
        ux_clear_search(w);
        procs_build(w, pst);
    }
    // ---- Batch toolbar actions (Efficiency mode + End tasks).
    {
        const int r5200 = ux_find_process_row(w, 5200, 1);
        const int r6100 = ux_find_process_row(w, 6100, 1);
        if (r5200 >= 0) {
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
            if (r6100 >= 0) {
                const POINT pt = ux_process_row_point(w, r6100, 80);
                w.modifier_ctrl_ = true;
                w.mouse_processes_down(pt, false);
                w.mouse_processes_up(pt);
                w.modifier_ctrl_ = false;
            }
        }
        const size_t log0 = g_fx.action_log.size();
        const size_t dlg0 = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0);
        ux_click(w, pst.btn_eff);
        const bool eff_ok = pst.selected_pids.size() == 2 &&
                            ux_count_action(g_fx.action_log, log0, L"efficiency_on:5200") == 1 &&
                            ux_count_action(g_fx.action_log, log0, L"efficiency_on:6100") == 1 &&
                            g_fx.dialogs.size() == dlg0 + 1 && g_fx.dialogs.back().title == L"Enable efficiency mode" &&
                            w.status_ == L"Efficiency mode enabled for 2 processes.";
        ux_check(ux, flow, "multi-efficiency", eff_ok,
                 "actions=" + std::to_string(g_fx.action_log.size() - log0) + " status_ok=" +
                     std::to_string((int)(w.status_ == L"Efficiency mode enabled for 2 processes.")));
        const size_t log1 = g_fx.action_log.size();
        const size_t dlg1 = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0);
        ux_click(w, pst.btn_end);
        const bool end_ok = ux_count_action(g_fx.action_log, log1, L"terminate:5200") == 1 &&
                            ux_count_action(g_fx.action_log, log1, L"terminate:6100") == 1 &&
                            g_fx.dialogs.size() == dlg1 + 1 && g_fx.dialogs.back().title == L"End tasks" &&
                            w.status_ == L"Ended 2 processes.";
        ux_check(ux, flow, "multi-end-tasks", end_ok,
                 "actions=" + std::to_string(g_fx.action_log.size() - log1) + " status=" +
                     std::to_string(w.status_ == L"Ended 2 processes."));
    }
    // ---- Tree end (count), restart, bring to front, always-for-this-app.
    {
        const int r4100 = ux_find_process_row(w, 4100, 1);
        if (r4100 >= 0)
            ux_click_point(w, ux_process_row_point(w, r4100, 80));
        ProcsSel sel = procs_resolve_selection(w, pst);
        const size_t dlg0 = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0);
        const size_t log0 = g_fx.action_log.size();
        procs_handle_action(w, pst, 3, sel);
        const bool tree_ok = g_fx.dialogs.size() == dlg0 + 1 && g_fx.dialogs.back().title == L"End process tree" &&
                             g_fx.dialogs.back().message.find(L"2 processes") != std::wstring::npos &&
                             ux_count_action(g_fx.action_log, log0, L"terminate_tree:4100") == 1 &&
                             w.status_.find(L"Ended process tree") != std::wstring::npos;
        ux_check(ux, flow, "end-process-tree-count", tree_ok,
                 "dialog=" + std::to_string(g_fx.dialogs.size() - dlg0) + " actions=" +
                     std::to_string(g_fx.action_log.size() - log0));
    }
    {
        const int r5200 = ux_find_process_row(w, 5200, 1);
        if (r5200 >= 0)
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
        ProcsSel sel = procs_resolve_selection(w, pst);
        g_fx.dialog_answers.push_back(0);
        const size_t log0 = g_fx.action_log.size();
        procs_handle_action(w, pst, 11, sel);
        const bool restart_ok = ux_count_action(g_fx.action_log, log0,
                                               L"restart:5200:C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe") == 1 &&
                                w.status_ == L"Restarted Spotify.";
        const size_t log1 = g_fx.action_log.size();
        procs_handle_action(w, pst, 12, sel);
        const bool front_ok = ux_count_action(g_fx.action_log, log1, L"bring_to_front:5200") == 1 &&
                              w.status_ == L"Brought window to the front.";
        ux_check(ux, flow, "restart-bring-front", restart_ok && front_ok,
                 "restart=" + std::to_string((int)restart_ok) + " front=" + std::to_string((int)front_ok));
    }
    // ---- Add from process context menu ("Always for this app...").
    {
        const int r5200 = ux_find_process_row(w, 5200, 1);
        if (r5200 >= 0)
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
        ProcsSel sel = procs_resolve_selection(w, pst);
        procs_handle_action(w, pst, 13, sel);
        const bool prefill = w.page_ == MainWindow::PageRules && w.rules_view_.form_active &&
                             !w.rules_view_.form_editing && w.rules_view_.draft.match == L"Spotify.exe" &&
                             w.rules_view_.match_edit.text == L"Spotify.exe";
        ux_check(ux, flow, "rule-from-process", prefill,
                 "page=" + std::to_string(w.page_) + " active=" + std::to_string((int)w.rules_view_.form_active) +
                     " match_ok=" + std::to_string((int)(w.rules_view_.draft.match == L"Spotify.exe")));
    }
    // ---- Rules page: edit form controls, save, toggle, edit, delete, manual add.
    {
        RulesViewState& rs = w.rules_view_;
        ux_click(w, rs.pill_priority[2]); // Below normal
        ux_click(w, rs.pill_eff[2]);      // On
        ux_click(w, rs.chk_watchdog_row); // watchdog on
        ux_click(w, rs.pill_watch[1]);    // Efficiency
        ux_click(w, rs.st_thr_plus);      // 85
        ux_click(w, rs.st_dur_plus);      // 6 s
        ux_click(w, rs.btn_save);
        const bool saved = w.settings_.rules.size() == 1 && !rs.form_active &&
                           w.settings_.rules[0].match == L"Spotify.exe" && w.settings_.rules[0].priority_class == 0x4000 &&
                           w.settings_.rules[0].efficiency == 1 && w.settings_.rules[0].watchdog_enabled &&
                           w.settings_.rules[0].cpu_threshold == 85 && w.settings_.rules[0].duration_s == 6 &&
                           w.settings_.rules[0].watchdog_action == core::RuleWatchAction::Efficiency &&
                           w.status_ == L"Rule saved." &&
                           g_fx.config_text.find(L"rules=1;1;0;16384") != std::wstring::npos;
        ux_check(ux, flow, "rules-save", saved,
                 "rules=" + std::to_string(w.settings_.rules.size()) + " active=" +
                     std::to_string((int)rs.form_active));
    }
    {
        RulesViewState& rs = w.rules_view_;
        ux_click(w, rs.rows[0].toggle_hit);
        const bool off = !w.settings_.rules[0].enabled && w.status_ == L"Rule disabled." &&
                         g_fx.config_text.find(L"rules=1;0;") != std::wstring::npos;
        ux_click(w, rs.rows[0].toggle_hit);
        const bool on = w.settings_.rules[0].enabled && w.status_ == L"Rule enabled.";
        ux_check(ux, flow, "rules-toggle", off && on,
                 "off=" + std::to_string((int)off) + " on=" + std::to_string((int)on));
        ux_click(w, rs.rows[0].btn_edit);
        const bool editing = rs.form_active && rs.form_editing && rs.match_edit.text == L"Spotify.exe";
        ux_check(ux, flow, "rules-edit-open", editing, "editing=" + std::to_string((int)editing));
    }
    {
        RulesViewState& rs = w.rules_view_;
        ux_click(w, rs.pill_priority[5]); // High
        ux_click(w, rs.btn_save);
        const bool ok = !rs.form_active && w.settings_.rules.size() == 1 &&
                        w.settings_.rules[0].priority_class == 0x80 && w.settings_.rules[0].id == 1;
        ux_check(ux, flow, "rules-edit-save", ok,
                 "prio=" + std::to_string(w.settings_.rules.empty() ? 0 : w.settings_.rules[0].priority_class));
    }
    {
        RulesViewState& rs = w.rules_view_;
        ux_click(w, rs.rows[0].btn_delete);
        const bool deleted = w.settings_.rules.empty() && w.status_ == L"Rule deleted.";
        ux_check(ux, flow, "rules-delete", deleted,
                 "deleted=" + std::to_string((int)deleted) + " rules=" + std::to_string(w.settings_.rules.size()));
    }
    {
        RulesViewState& rs = w.rules_view_;
        ux_click(w, rs.btn_add);
        for (wchar_t ch : std::wstring(L"notepad.exe"))
            w.on_char(ch);
        ux_check(ux, flow, "rules-add-form", rs.form_active && rs.match_edit.text == L"notepad.exe",
                 "form=" + std::to_string((int)rs.form_active) + " text=" + std::to_string(rs.match_edit.text.size()));
        // Rules match/affinity fields: single click caret under pointer,
        // double click select all, visible blink armed immediately.
        {
            const int my = (rs.field_match.top + rs.field_match.bottom) / 2;
            const POINT mp{ rs.field_match.left + w.s(10) +
                                static_cast<int>(text_measure(w.fonts().body, L"note").cx),
                            my };
            w.on_mouse_move(mp);
            w.on_lbutton_down(mp);
            w.on_lbutton_up(mp);
            const bool m_click = rs.form_focus == 0 && rs.match_edit.active && rs.match_edit.caret == 4 &&
                                 !rs.match_edit.has_selection() && w.caret_blink_.active &&
                                 w.caret_blink_.visible;
            const bool m_dbl = w.on_lbutton_dblclk(mp) && rs.match_edit.caret == rs.match_edit.text.size() &&
                               rs.match_edit.anchor == 0 && rs.match_edit.has_selection();
            rs.affinity_edit.set(L"0xFF");
            const int ay = (rs.field_affinity.top + rs.field_affinity.bottom) / 2;
            const POINT ap{ rs.field_affinity.left + w.s(10), ay };
            w.on_mouse_move(ap);
            w.on_lbutton_down(ap);
            w.on_lbutton_up(ap);
            const bool a_click = rs.form_focus == 1 && rs.affinity_edit.active &&
                                 rs.affinity_edit.caret == 0 && !rs.affinity_edit.has_selection() &&
                                 w.caret_blink_.active && w.caret_blink_.visible;
            const bool a_dbl = w.on_lbutton_dblclk(ap) && rs.affinity_edit.caret == 4 &&
                               rs.affinity_edit.anchor == 0 && rs.affinity_edit.has_selection();
            rs.affinity_edit.clear();
            rs.form_focus = 0;
            rs.match_edit.active = true;
            rs.affinity_edit.active = false;
            rs.match_edit.anchor = rs.match_edit.caret = rs.match_edit.text.size();
            ux_check(ux, flow, "rules-fields-caret-click-dblclick",
                     m_click && m_dbl && a_click && a_dbl,
                     "match=" + std::to_string((int)m_click) + "/" + std::to_string((int)m_dbl) +
                         " affinity=" + std::to_string((int)a_click) + "/" + std::to_string((int)a_dbl));
        }
        ux_click(w, rs.btn_save);
        const bool added = w.settings_.rules.size() == 1 && w.settings_.rules[0].match == L"notepad.exe" &&
                           w.settings_.rules[0].enabled && w.settings_.rules[0].watchdog_enabled == false;
        ux_check(ux, flow, "rules-add-manual", added,
                 "rules=" + std::to_string(w.settings_.rules.size()));
    }
    // ---- Settings ProBalance card: toggle + threshold stepper, persisted.
    {
        ux_click(w, w.nav_item_rect(MainWindow::PageSettings));
        ux_check(ux, flow, "settings-probalance-page", w.page_ == MainWindow::PageSettings, "page=settings");
        w.on_mouse_wheel(-WHEEL_DELTA * 6, center_of(w.settings_view_.area));
        ux_check(ux, flow, "settings-probalance-card",
                 w.page_ == MainWindow::PageSettings && !w.settings_.probalance_enabled &&
                     w.settings_view_.scroll > 0,
                 "scroll=" + std::to_string(w.settings_view_.scroll));
        const int writes0 = g_fx.writes;
        ux_click(w, w.settings_view_.toggle_row_probalance);
        const bool on = w.settings_.probalance_enabled && g_fx.writes == writes0 + 1 &&
                        g_fx.config_text.find(L"probalance_enabled=1") != std::wstring::npos;
        ux_click(w, w.settings_view_.pb_thr_plus);
        const bool plus = w.settings_.probalance_threshold == 75 &&
                          g_fx.config_text.find(L"probalance_threshold=75") != std::wstring::npos;
        ux_click(w, w.settings_view_.pb_thr_minus);
        const bool minus = w.settings_.probalance_threshold == 70;
        // Max is 99 (copy says 30-99%), last step clamps 95 -> 99.
        w.settings_.probalance_threshold = 95;
        const int writes_hi = g_fx.writes;
        ux_click(w, w.settings_view_.pb_thr_plus);
        const bool max_ok = w.settings_.probalance_threshold == 99 && g_fx.writes == writes_hi + 1 &&
                            g_fx.config_text.find(L"probalance_threshold=99") != std::wstring::npos;
        ux_click(w, w.settings_view_.pb_thr_plus);
        const bool clamp_ok = w.settings_.probalance_threshold == 99 && g_fx.writes == writes_hi + 1;
        ux_click(w, w.settings_view_.toggle_row_probalance);
        const bool off = !w.settings_.probalance_enabled &&
                         g_fx.config_text.find(L"probalance_enabled=0") != std::wstring::npos &&
                         w.status_.find(L"ProBalance disabled") != std::wstring::npos;
        // Painted disabled => clicks on the stepper are consumed without change.
        w.settings_.probalance_threshold = 70;
        const int writes_off = g_fx.writes;
        ux_click(w, w.settings_view_.pb_thr_plus);
        const bool disabled_ok = w.settings_.probalance_threshold == 70 && g_fx.writes == writes_off;
        ux_check(ux, flow, "settings-probalance-controls",
                 on && plus && minus && max_ok && clamp_ok && off && disabled_ok,
                 "on=" + std::to_string((int)on) + " plus=" + std::to_string((int)plus) +
                     " minus=" + std::to_string((int)minus) + " max=" + std::to_string((int)max_ok) +
                     " off=" + std::to_string((int)off) + " disabled=" + std::to_string((int)disabled_ok));
    }
    // ---- ProBalance: restrain, exclude, restore, disable, critical skip.
    ux_click(w, w.nav_item_rect(MainWindow::PageProcesses));
    w.settings_.rules.clear();
    w.rule_engine_.reset();
    w.probalance_ = core::ProBalanceEngine{};
    w.probalance_notice_.clear();
    w.probalance_notice_pid_ = 0;
    {
        auto set_proc = [&](uint32_t pid, double cpu, uint32_t prio) {
            for (core::ProcessInfo& p : w.snapshot_.processes) {
                if (p.pid == pid) {
                    p.cpu_percent = cpu;
                    p.priority_class = prio;
                }
            }
        };
        for (core::ProcessInfo& p : w.snapshot_.processes) {
            if (p.pid != 5200 && p.pid != 6100 && p.pid != 4 && p.pid != 900 && p.pid != 7000 &&
                p.pid != 3000 && p.pid != 2100 && p.pid != 8000)
                p.cpu_percent = 0.5;
        }
        set_proc(4, 95.0, 0x20);    // System (pid 4 / protected)
        set_proc(900, 95.0, 0x20);  // dwm (protected)
        set_proc(7000, 90.0, 0x20); // LightMusic (Light family)
        set_proc(8000, 90.0, 0x20); // LightTaskMgr (Light family)
        set_proc(3000, 95.0, 0x20); // explorer = foreground
        set_proc(2100, 90.0, 0x4000); // SearchIndexer already Below normal
        set_proc(5200, 60.0, 0x20);
        set_proc(6100, 50.0, 0x20);
        w.perf_data_.cpu_percent = 90.0;
        w.settings_.probalance_enabled = true;
        w.settings_.probalance_threshold = 70;
        const size_t log0 = g_fx.action_log.size();
        w.automation_tick(1000, 3000);
        auto list = w.probalance_.restrained_list();
        const bool only_two = list.size() == 2 && w.probalance_.is_restrained(5200) &&
                              w.probalance_.is_restrained(6100);
        const bool skipped = !w.probalance_.is_restrained(4) && !w.probalance_.is_restrained(900) &&
                             !w.probalance_.is_restrained(7000) && !w.probalance_.is_restrained(8000) &&
                             !w.probalance_.is_restrained(3000) && !w.probalance_.is_restrained(2100);
        const bool acted = ux_count_action(g_fx.action_log, log0, L"priority:5200:16384") == 1 &&
                           ux_count_action(g_fx.action_log, log0, L"priority:6100:16384") == 1 &&
                           g_fx.action_log.size() == log0 + 2;
        const bool notice = w.probalance_notice_pid_ == 5200 &&
                            w.probalance_notice_.find(L"Spotify.exe") != std::wstring::npos;
        ux_check(ux, flow, "probalance-restrain", only_two && skipped && acted && notice,
                 "restrained=" + std::to_string(list.size()) + " acted=" + std::to_string(g_fx.action_log.size() - log0) +
                     " skipped=" + std::to_string((int)skipped) + " notice=" + std::to_string((int)notice));
    }
    {
        const size_t log0 = g_fx.action_log.size();
        ux_click(w, pst.notice_exclude);
        const bool ok = !w.probalance_.is_restrained(5200) && w.probalance_.is_restrained(6100) &&
                        w.probalance_notice_.empty() && w.probalance_notice_pid_ == 0 &&
                        ux_count_action(g_fx.action_log, log0, L"priority:5200:32") == 1 &&
                        w.status_.find(L"Excluded Spotify.exe from ProBalance") != std::wstring::npos;
        ux_check(ux, flow, "probalance-exclude", ok,
                 "restrained6100=" + std::to_string((int)w.probalance_.is_restrained(6100)) +
                     " status=" + std::to_string(w.status_.find(L"Excluded") != std::wstring::npos));
    }
    {
        w.perf_data_.cpu_percent = 40.0;
        const size_t log0 = g_fx.action_log.size();
        w.automation_tick(2000, 3000);
        const bool ok = w.probalance_.restrained_list().empty() &&
                        ux_count_action(g_fx.action_log, log0, L"priority:6100:32") == 1 &&
                        w.probalance_notice_.empty();
        ux_check(ux, flow, "probalance-restore", ok,
                 "actions=" + std::to_string(g_fx.action_log.size() - log0));
    }
    {
        w.perf_data_.cpu_percent = 90.0;
        w.automation_tick(3000, 3000);
        const bool restrained = w.probalance_.is_restrained(6100);
        w.settings_.probalance_enabled = false;
        const size_t log0 = g_fx.action_log.size();
        w.automation_tick(4000, 3000);
        const bool restored = restrained && w.probalance_.restrained_list().empty() &&
                              ux_count_action(g_fx.action_log, log0, L"priority:6100:32") == 1;
        ux_check(ux, flow, "probalance-disable-restores", restored,
                 "restrained=" + std::to_string((int)restrained) + " actions=" +
                     std::to_string(g_fx.action_log.size() - log0));
    }
    {
        // Only protected / light / non-Normal / foreground processes are busy:
        // ProBalance must not touch any of them.
        w.probalance_ = core::ProBalanceEngine{};
        w.settings_.probalance_enabled = true;
        for (core::ProcessInfo& p : w.snapshot_.processes) {
            if (p.pid != 4 && p.pid != 900 && p.pid != 7000 && p.pid != 3000 && p.pid != 2100 && p.pid != 8000)
                p.cpu_percent = 0.5;
        }
        const size_t log0 = g_fx.action_log.size();
        w.automation_tick(5000, 3000);
        const bool ok = w.probalance_.restrained_list().empty() && g_fx.action_log.size() == log0;
        ux_check(ux, flow, "probalance-critical-skip", ok,
                 "restrained=" + std::to_string(w.probalance_.restrained_list().size()) + " actions=" +
                     std::to_string(g_fx.action_log.size() - log0));
    }
    // ---- Rule engine actions (persistent priority + watchdog) via automation tick.
    {
        w.settings_.probalance_enabled = false;
        w.rule_engine_.reset();
        core::Rule rp;
        rp.id = 10;
        rp.match = L"Spotify.exe";
        rp.priority_class = 0x4000;
        core::Rule rw;
        rw.id = 11;
        rw.match = L"Discord.exe";
        rw.watchdog_enabled = true;
        rw.cpu_threshold = 40;
        rw.duration_s = 2;
        rw.watchdog_action = core::RuleWatchAction::Efficiency;
        w.settings_.rules = { rp, rw };
        for (core::ProcessInfo& p : w.snapshot_.processes) {
            if (p.pid == 5200)
                p.priority_class = 0x20;
            if (p.pid == 6100) {
                p.cpu_percent = 60.0;
                p.priority_class = 0x20;
            }
        }
        const size_t log0 = g_fx.action_log.size();
        w.automation_tick(7000, 3000);
        const bool first = ux_count_action(g_fx.action_log, log0, L"priority:5200:16384") == 1 &&
                           ux_count_action(g_fx.action_log, log0, L"efficiency_on:6100") == 0;
        w.automation_tick(9500, 3000);
        const bool second = ux_count_action(g_fx.action_log, log0, L"priority:5200:16384") == 1 &&
                            ux_count_action(g_fx.action_log, log0, L"efficiency_on:6100") == 1;
        ux_check(ux, flow, "rules-engine-actions", first && second,
                 "first=" + std::to_string((int)first) + " second=" + std::to_string((int)second));
        w.settings_.rules.clear();
        w.rule_engine_.reset();
    }
    // ---- Locked files finder (fake scan; never touches the real system).
    {
        w.settings_.probalance_enabled = false;
        w.relayout();
        // Locked files is reachable from the sidebar nav item and Ctrl+F (no header button).
        ux_click(w, w.nav_item_rect(MainWindow::PageFinder));
        const bool nav_ok = w.page_ == MainWindow::PageFinder;
        w.do_open_finder();
        const bool opened = nav_ok && w.page_ == MainWindow::PageFinder && w.finder_view_.path_focused;
        ux_check(ux, flow, "finder-open", opened,
                 "page=" + std::to_string(w.page_) + " focused=" + std::to_string((int)w.finder_view_.path_focused));
    }
    {
        // Finder path field: click caret respects horizontal scroll at the
        // scrolled end, double click selects all, click after clears selection.
        FinderViewState& fv = w.finder_view_;
        const std::wstring longp =
            L"C:\\Users\\Tester\\Documents\\Quarterly Reports\\Very Long Folder Name For Scrolling\\Final Budget 2026 - Approved Copy.xlsx";
        fv.path_edit.set(longp);
        fv.path_focused = true;
        fv.path_edit.active = true;
        const int py = (fv.path_field.top + fv.path_field.bottom) / 2;
        const POINT pr{ fv.path_field.right - w.s(8), py };
        w.on_mouse_move(pr);
        w.on_lbutton_down(pr);
        w.on_lbutton_up(pr);
        const bool right_ok = fv.path_focused && fv.path_edit.active &&
                              fv.path_edit.caret == longp.size() && !fv.path_edit.has_selection();
        const POINT pl{ fv.path_field.left + w.s(11), py };
        w.on_mouse_move(pl);
        w.on_lbutton_down(pl);
        w.on_lbutton_up(pl);
        const size_t left_idx = fv.path_edit.caret;
        const bool left_scrolled = left_idx > 0 && left_idx < longp.size() &&
                                   !fv.path_edit.has_selection() && w.caret_blink_.active &&
                                   w.caret_blink_.visible;
        const bool dbl = w.on_lbutton_dblclk(pr) && fv.path_edit.anchor == 0 &&
                         fv.path_edit.caret == longp.size() && fv.path_edit.has_selection() &&
                         w.caret_blink_.active && w.caret_blink_.visible;
        w.on_lbutton_down(pl);
        w.on_lbutton_up(pl);
        const bool cleared = !fv.path_edit.has_selection() && fv.path_edit.caret == left_idx;
        ux_check(ux, flow, "finder-path-caret-click-dblclick",
                 right_ok && left_scrolled && dbl && cleared,
                 "right=" + std::to_string((int)right_ok) + " left_idx=" +
                     std::to_string(left_idx) + "/" + std::to_string(longp.size()) +
                     " dbl=" + std::to_string((int)dbl) + " cleared=" + std::to_string((int)cleared));
    }
    {
        FinderViewState& fv = w.finder_view_;
        g_fx.file_scan_result = FileLockScanResult{};
        g_fx.file_scan_result.ok = true;
        g_fx.file_scan_result.display_path = L"C:\\Users\\Tester\\Documents\\report.xlsx";
        g_fx.file_scan_result.entries.push_back(fake_lock_entry(
            5200, L"Spotify.exe", L"Spotify", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe", L"File", 0x1A4, true, L""));
        g_fx.file_scan_result.entries.push_back(fake_lock_entry(
            4100, L"msedge.exe", L"Microsoft Edge", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"File", 0, false,
            L"Close handle is only available for handles found by the deep handle scan; end the task instead."));
        w.finder_set_path(L"C:/Users/Tester/Documents/report.xlsx");
        const int calls0 = g_fx.file_scan_calls;
        ux_click(w, fv.btn_search);
        const bool ok = g_fx.file_scan_calls == calls0 + 1 && !fv.busy && fv.searched && !fv.cancelled &&
                        fv.error.empty() && fv.entries.size() == 2 && fv.selected == 0 &&
                        fv.result_path == L"C:\\Users\\Tester\\Documents\\report.xlsx" &&
                        fv.status_line.find(L"Found 2 processes") != std::wstring::npos;
        ux_check(ux, flow, "finder-results", ok,
                 "calls=" + std::to_string(g_fx.file_scan_calls - calls0) + " entries=" +
                     std::to_string(fv.entries.size()) + " selected=" + std::to_string(fv.selected));
    }
    {
        FinderViewState& fv = w.finder_view_;
        ux_click(w, fv.btn_copy);
        const bool copied = g_fx.clipboard == L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe" &&
                            w.status_.find(L"Copied path") != std::wstring::npos;
        ux_click(w, fv.btn_show);
        procs_build(w, pst);
        const bool shown = w.page_ == MainWindow::PageProcesses && w.processes_view_.selected_pid == 5200 &&
                           w.processes_view_.selected_pids.count(5200) == 1 &&
                           w.status_.find(L"Showing PID 5200") != std::wstring::npos;
        ux_check(ux, flow, "finder-copy-show", copied && shown,
                 "copied=" + std::to_string((int)copied) + " shown=" + std::to_string((int)shown) +
                     " page=" + std::to_string(w.page_));
    }
    {
        w.do_open_finder();
        FinderViewState& fv = w.finder_view_;
        // Next capture paints the finder page (and fills button geometry).
        const int calls0 = g_fx.file_close_calls;
        const size_t log0 = g_fx.action_log.size();
        const size_t dlg0 = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0);
        ux_check(ux, flow, "finder-return", w.page_ == MainWindow::PageFinder && fv.selected == 0 &&
                 fv.entries.size() == 2, "entries=" + std::to_string(fv.entries.size()));
        ux_click(w, fv.btn_close);
        const bool closed = g_fx.file_close_calls == calls0 + 1 && g_fx.dialogs.size() == dlg0 + 1 &&
                            g_fx.dialogs.back().title == L"Close handle" &&
                            ux_count_action(g_fx.action_log, log0, L"close_handle:5200:420:File") == 1 &&
                            w.status_ == L"Closed handle in Spotify.exe." && !fv.entries[0].can_close;
        ux_check(ux, flow, "finder-close-handle", closed,
                 "close_calls=" + std::to_string(g_fx.file_close_calls - calls0) + " status_ok=" +
                     std::to_string((int)(w.status_ == L"Closed handle in Spotify.exe.")));
    }
    {
        FinderViewState& fv = w.finder_view_;
        const int calls0 = g_fx.file_close_calls;
        const POINT row1{ fv.list_area.left + w.s(120), fv.list_area.top + w.s(34 + 12) };
        ux_click_point(w, row1);
        const bool selected1 = fv.selected == 1;
        const size_t dlg0 = g_fx.dialogs.size();
        ux_click(w, fv.btn_close);
        const bool unsupported = selected1 && g_fx.file_close_calls == calls0 && g_fx.dialogs.size() == dlg0 &&
                                 w.status_.find(L"Close handle is only available") != std::wstring::npos;
        ux_check(ux, flow, "finder-close-unsupported", unsupported,
                 "selected=" + std::to_string(fv.selected) + " calls=" +
                     std::to_string(g_fx.file_close_calls - calls0));
    }
    {
        FinderViewState& fv = w.finder_view_;
        g_fx.file_scan_cancelled = true;
        const int calls0 = g_fx.file_scan_calls;
        ux_click(w, fv.btn_search);
        const bool cancelled = g_fx.file_scan_calls == calls0 + 1 && fv.cancelled && fv.entries.empty() &&
                               fv.status_line == L"Search cancelled.";
        g_fx.file_scan_cancelled = false;
        g_fx.file_scan_result = FileLockScanResult{};
        g_fx.file_scan_result.ok = false;
        g_fx.file_scan_result.error = L"Path not found: Z:\\missing.txt";
        g_fx.file_scan_result.display_path = L"Z:\\missing.txt";
        w.finder_set_path(L"Z:\\missing.txt");
        ux_click(w, fv.btn_search);
        const bool errored = !fv.cancelled && fv.error == L"Path not found: Z:\\missing.txt" &&
                             fv.entries.empty() && fv.selected == -1;
        ux_check(ux, flow, "finder-cancel-error", cancelled && errored,
                 "cancelled=" + std::to_string((int)cancelled) + " errored=" + std::to_string((int)errored));
    }
    // ---- Locked files "Add file or folder…" (fake flying menu + native picker).
    {
        w.do_open_finder();
        FinderViewState& fv = w.finder_view_;
        const std::vector<ThemedMenuSpec> specs = finder_add_menu_specs();
        const bool specs_ok = specs.size() == 2 && specs[0].text == L"Add file\u2026" && specs[0].id == 1 &&
                              specs[1].text == L"Add folder\u2026" && specs[1].id == 2;
        g_fx.finder_menu_choice = 1; // Add file…
        g_fx.finder_pick_paths = { L"C:/Data/Report.TXT", L"", L"   ", L"c:\\data\\report.txt",
                                   L"\"C:\\Data\\Folder\\\"" };
        g_fx.file_scan_queue.clear();
        FileLockScanResult r1;
        r1.ok = true;
        r1.entries.push_back(fake_lock_entry(
            5200, L"Spotify.exe", L"Spotify", L"DESKTOP-LIGHT\\Alex",
            L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe", L"File", 0x1A4, true, L""));
        g_fx.file_scan_queue.push_back(r1);
        FileLockScanResult r2;
        r2.ok = true;
        g_fx.file_scan_queue.push_back(r2);
        const int pick0 = g_fx.finder_pick_calls;
        const int file_pick0 = g_fx.finder_file_pick_calls;
        const int scans0 = g_fx.file_scan_calls;
        const size_t paths0 = g_fx.file_scan_paths.size();
        ux_click(w, fv.btn_add);
        const std::vector<std::wstring> scanned(g_fx.file_scan_paths.begin() + paths0, g_fx.file_scan_paths.end());
        const bool order_ok = scanned.size() == 2 && scanned[0] == L"C:\\Data\\Report.TXT" &&
                              scanned[1] == L"C:\\Data\\Folder";
        const bool ok = specs_ok && g_fx.finder_pick_calls == pick0 + 1 &&
                        g_fx.finder_file_pick_calls == file_pick0 + 1 && g_fx.file_scan_calls == scans0 + 2 &&
                        order_ok && fv.multi && fv.paths.size() == 2 &&
                        fv.paths[0].path == L"C:\\Data\\Report.TXT" &&
                        fv.paths[1].path == L"C:\\Data\\Folder" && fv.entries.size() == 1 &&
                        fv.entries[0].pid == 5200 && fv.entries[0].matched_path == L"C:\\Data\\Report.TXT" &&
                        fv.selected == 0 && !fv.busy && fv.searched &&
                        finder_group_summary(fv.paths[0]) == L"1 process" &&
                        finder_group_summary(fv.paths[1]) == L"No processes are locking this path." &&
                        fv.status_line.find(L"Found 1 process across 2 paths.") != std::wstring::npos;
        ux_check(ux, flow, "finder-add-files", ok,
                 "order=" + std::to_string((int)order_ok) + " scanned=" + std::to_string(scanned.size()) +
                     " paths=" + std::to_string(fv.paths.size()) + " entries=" +
                     std::to_string(fv.entries.size()));
    }
    {
        FinderViewState& fv = w.finder_view_;
        g_fx.finder_menu_choice = 2; // Add folder…
        g_fx.finder_pick_paths = { L"C:\\Users\\Tester\\Downloads" };
        g_fx.file_scan_queue.clear();
        FileLockScanResult r;
        r.ok = true;
        g_fx.file_scan_queue.push_back(r);
        const int folder0 = g_fx.finder_folder_pick_calls;
        const int scans0 = g_fx.file_scan_calls;
        ux_click(w, fv.btn_add);
        const bool ok = g_fx.finder_folder_pick_calls == folder0 + 1 && g_fx.file_scan_calls == scans0 + 1 &&
                        fv.paths.size() == 1 && fv.paths[0].path == L"C:\\Users\\Tester\\Downloads" &&
                        finder_group_summary(fv.paths[0]) == L"No processes are locking this path." &&
                        fv.entries.empty() && fv.path_edit.text == L"C:\\Users\\Tester\\Downloads" &&
                        fv.status_line.find(L"Found 0 processes using this path.") != std::wstring::npos;
        ux_check(ux, flow, "finder-add-folder", ok,
                 "folder_calls=" + std::to_string(g_fx.finder_folder_pick_calls - folder0) +
                     " scans=" + std::to_string(g_fx.file_scan_calls - scans0) +
                     " entries=" + std::to_string(fv.entries.size()));
    }
    {
        FinderViewState& fv = w.finder_view_;
        const std::wstring status_before = fv.status_line;
        const size_t entries_before = fv.entries.size();
        const int pick0 = g_fx.finder_pick_calls;
        const int folder0 = g_fx.finder_folder_pick_calls;
        const int scans0 = g_fx.file_scan_calls;
        g_fx.finder_menu_choice = 0; // dismissed flyout
        g_fx.finder_pick_paths = { L"C:\\ShouldNotScan.txt" };
        ux_click(w, fv.btn_add);
        const bool dismissed_noop = g_fx.finder_pick_calls == pick0 && g_fx.file_scan_calls == scans0;
        g_fx.finder_menu_choice = 2; // Add folder… then cancel/empty dialog
        g_fx.finder_pick_paths.clear();
        ux_click(w, fv.btn_add);
        const bool cancel_noop = g_fx.finder_pick_calls == pick0 + 1 &&
                                 g_fx.finder_folder_pick_calls == folder0 + 1 && g_fx.file_scan_calls == scans0 &&
                                 fv.status_line == status_before && fv.entries.size() == entries_before &&
                                 fv.paths.size() == 1;
        g_fx.finder_menu_choice = 0;
        g_fx.finder_pick_paths.clear();
        g_fx.file_scan_queue.clear();
        g_fx.file_scan_result = FileLockScanResult{};
        ux_check(ux, flow, "finder-add-cancel", dismissed_noop && cancel_noop,
                 "dismissed=" + std::to_string((int)dismissed_noop) + " cancel=" +
                     std::to_string((int)cancel_noop) + " scans=" + std::to_string(g_fx.file_scan_calls - scans0));
    }
    // ---- Users page hover: heat cells must not leave white pills on a hovered row.
    {
        ux_click(w, w.nav_item_rect(MainWindow::PageUsers));
        ux_check(ux, flow, "users-page", w.page_ == MainWindow::PageUsers, "page=users");
        const UsersViewState& us = w.users_view_;
        bool hover_ok = false;
        if (!us.rows.empty()) {
            const UsersViewState::Row& row = us.rows[0];
            const POINT hp{ (us.col_rects[2].left + us.col_rects[2].right) / 2,
                            us.list_area.top + (row.top + row.bottom) / 2 - us.scroll };
            w.on_mouse_move(hp);
            hover_ok = rect_contains(us.list_area, hp);
        }
        ux_check(ux, flow, "users-hover", hover_ok, "hover=" + std::to_string((int)hover_ok));
        w.on_mouse_leave();
    }
    // ---- CPU graph right-click menu: overall (default) <-> per-core grid <-> single core.
    ux_click(w, w.nav_item_rect(MainWindow::PagePerformance));
    {
        const std::vector<ThemedMenuSpec> specs =
            perfs_cpu_menu_specs(w.perf_data_, w.settings_.perf_cpu_mode, w.settings_.perf_cpu_core);
        platform::PerformanceData empty = w.perf_data_;
        empty.per_core_percent.clear();
        const std::vector<ThemedMenuSpec> degraded = perfs_cpu_menu_specs(empty, 0, 0);
        bool overall_checked = false, grid_unchecked = false, grid_enabled = false, sep_ok = false;
        bool sub_ok = false;
        if (specs.size() >= 4) {
            overall_checked = specs[0].text == L"Overall utilization" && specs[0].id == kPerfCpuMenuOverall &&
                              specs[0].checked && specs[0].enabled;
            grid_unchecked = specs[1].text == L"Logical processors (grid)" && specs[1].id == kPerfCpuMenuGrid &&
                             !specs[1].checked;
            grid_enabled = specs[1].enabled;
            sep_ok = specs[2].separator;
            sub_ok = specs[3].submenu.size() == 12 && specs[3].submenu[0].text == L"CPU 0" &&
                     specs[3].submenu[11].text == L"CPU 11" && specs[3].submenu[0].id == kPerfCpuMenuCoreBase &&
                     specs[3].submenu[11].id == kPerfCpuMenuCoreBase + 11 && !specs[3].submenu[0].checked &&
                     specs[3].submenu[0].enabled;
        }
        const bool degraded_ok = degraded.size() >= 4 && degraded[0].checked && !degraded[1].enabled &&
                                  !degraded[1].checked && degraded[3].submenu.size() == 1 &&
                                  !degraded[3].submenu[0].enabled &&
                                  degraded[3].submenu[0].text.find(L"unavailable") != std::wstring::npos;
        ux_check(ux, flow, "cpu-menu-options",
                 w.page_ == MainWindow::PagePerformance && w.settings_.perf_cpu_mode == 0 && overall_checked &&
                     grid_unchecked && grid_enabled && sep_ok && sub_ok && degraded_ok,
                 "overall=" + std::to_string((int)overall_checked) + " grid=" + std::to_string((int)grid_enabled) +
                     " sub=" + std::to_string((int)sub_ok) + " degraded=" + std::to_string((int)degraded_ok));
    }
    {
        perfs_cpu_menu_apply(w, kPerfCpuMenuGrid);
        const std::vector<ThemedMenuSpec> specs =
            perfs_cpu_menu_specs(w.perf_data_, w.settings_.perf_cpu_mode, w.settings_.perf_cpu_core);
        const bool ok = w.settings_.perf_cpu_mode == 1 && specs.size() >= 2 && specs[1].checked &&
                        !specs[0].checked && g_fx.config_text.find(L"perf_cpu_mode=1") != std::wstring::npos &&
                        w.performance_view_.cpu_graph_rect.right > w.performance_view_.cpu_graph_rect.left;
        ux_check(ux, flow, "cpu-percore-grid", ok,
                 "mode=" + std::to_string(w.settings_.perf_cpu_mode) + " rect_ok=" +
                     std::to_string((int)(w.performance_view_.cpu_graph_rect.right >
                                          w.performance_view_.cpu_graph_rect.left)));
    }
    {
        perfs_cpu_menu_apply(w, kPerfCpuMenuCoreBase + 3);
        const std::vector<ThemedMenuSpec> specs =
            perfs_cpu_menu_specs(w.perf_data_, w.settings_.perf_cpu_mode, w.settings_.perf_cpu_core);
        const bool ok = w.settings_.perf_cpu_mode == 2 && w.settings_.perf_cpu_core == 3 && specs.size() >= 4 &&
                        specs[3].submenu.size() == 12 && specs[3].submenu[3].checked &&
                        g_fx.config_text.find(L"perf_cpu_mode=2") != std::wstring::npos &&
                        g_fx.config_text.find(L"perf_cpu_core=3") != std::wstring::npos;
        ux_check(ux, flow, "cpu-single-core", ok,
                 "mode=" + std::to_string(w.settings_.perf_cpu_mode) + " core=" +
                     std::to_string(w.settings_.perf_cpu_core));
    }
    {
        perfs_cpu_menu_apply(w, kPerfCpuMenuOverall);
        const std::vector<ThemedMenuSpec> specs =
            perfs_cpu_menu_specs(w.perf_data_, w.settings_.perf_cpu_mode, w.settings_.perf_cpu_core);
        const bool ok = w.settings_.perf_cpu_mode == 0 && specs.size() >= 4 && specs[0].checked &&
                        !specs[1].checked && g_fx.config_text.find(L"perf_cpu_mode=0") != std::wstring::npos;
        ux_check(ux, flow, "cpu-back-overall", ok,
                 "mode=" + std::to_string(w.settings_.perf_cpu_mode));
    }

    // ---- v1.2.7 edge fixes: identity, confirm setting, grouping targets, alerts,
    // tree expansion/filter, CSV own values.
    ux_click(w, w.nav_item_rect(MainWindow::PageProcesses));
    w.clear_search_filter();
    if (pst.tree_mode) {
        pst.tree_mode = false;
        w.settings_.process_tree_mode = false;
    }
    pst.model_valid = false;
    procs_build(w, pst);
    const core::Snapshot base_snapshot = w.snapshot_;
    {
        // Selection is pruned when a filter hides it and the toolbar disables.
        const int r5200 = ux_find_process_row(w, 5200, 1);
        if (r5200 >= 0)
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
        const bool selected_first = pst.selected_pid == 5200 && pst.selected_pids.count(5200) == 1;
        ux_type_search(w, L"notepad");
        procs_build(w, pst);
        const bool pruned = pst.selected_pids.empty() && pst.selected_pid == 0 &&
                            pst.selected_group.empty() &&
                            procs_resolve_selection_list(w, pst).empty();
        ux_clear_search(w);
        procs_build(w, pst);
        ux_check(ux, flow, "selection-pruned-by-filter", selected_first && pruned,
                 "first=" + std::to_string((int)selected_first) + " pruned=" + std::to_string((int)pruned) +
                     " sel=" + std::to_string(pst.selected_pids.size()));
    }
    {
        // PID reuse: a new process on the same PID (different start time) must
        // not inherit the old selection and must not be auto-selected.
        const int r5200 = ux_find_process_row(w, 5200, 1);
        if (r5200 >= 0)
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
        core::Snapshot reused = base_snapshot;
        for (core::ProcessInfo& p : reused.processes)
            if (p.pid == 5200)
                p.start_time_ms += 5000;
        w.snapshot_ = reused;
        pst.model_valid = false;
        procs_build(w, pst);
        const bool cleared = pst.selected_pids.empty() && pst.selected_pid == 0 &&
                             procs_resolve_selection(w, pst).valid == false;
        w.snapshot_ = base_snapshot;
        pst.model_valid = false;
        procs_build(w, pst);
        ux_check(ux, flow, "selection-pid-reuse-cleared", cleared,
                 "selected=" + std::to_string(pst.selected_pid));
    }
    {
        // Modal TOCTOU: snapshot swaps the target to a reused PID while the
        // confirmation dialog is open; confirming must abort with no action.
        const int r5200 = ux_find_process_row(w, 5200, 1);
        if (r5200 >= 0)
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
        const size_t log0 = g_fx.action_log.size();
        const size_t dlg0 = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0);
        g_fx.dialog_hook = [&]() {
            core::Snapshot swapped = base_snapshot;
            for (core::ProcessInfo& p : swapped.processes)
                if (p.pid == 5200)
                    p.start_time_ms += 9000;
            w.snapshot_ = swapped;
            g_fx.dialog_hook = nullptr;
        };
        ux_click(w, pst.btn_end);
        const bool aborted = g_fx.dialogs.size() == dlg0 + 1 && g_fx.action_log.size() == log0 &&
                             w.status_.find(L"exited or changed") != std::wstring::npos;
        w.snapshot_ = base_snapshot;
        g_fx.dialog_hook = nullptr;
        pst.model_valid = false;
        procs_build(w, pst);
        ux_check(ux, flow, "modal-toctou-aborts", aborted,
                 "dialog=" + std::to_string(g_fx.dialogs.size() - dlg0) + " actions=" +
                     std::to_string(g_fx.action_log.size() - log0) + " status_changed=" +
                     std::to_string((int)(w.status_.find(L"exited or changed") != std::wstring::npos)));
    }
    {
        // Confirm-before-ending off: End task acts without a dialog; protected
        // rules still refuse and the setting is restored afterwards.
        const int r5200 = ux_find_process_row(w, 5200, 1);
        if (r5200 >= 0)
            ux_click_point(w, ux_process_row_point(w, r5200, 80));
        w.settings_.confirm_end_task = false;
        const size_t log0 = g_fx.action_log.size();
        const size_t dlg0 = g_fx.dialogs.size();
        ux_click(w, pst.btn_end);
        const bool acted = g_fx.action_log.size() == log0 + 1 &&
                           g_fx.action_log.back() == L"terminate:5200" &&
                           g_fx.dialogs.size() == dlg0 && w.status_ == L"Ended Spotify.";
        w.settings_.confirm_end_task = true;
        ux_check(ux, flow, "confirm-off-skips-dialog", acted,
                 "actions=" + std::to_string(g_fx.action_log.size() - log0) + " dialogs=" +
                     std::to_string(g_fx.dialogs.size() - dlg0));
    }
    {
        // Alert View clears an active filter so the alerted process is visible
        // and selected (Processes and Details).
        core::Snapshot alert_snap = base_snapshot;
        for (core::ProcessInfo& p : alert_snap.processes) {
            p.cpu_percent = 0.1;
            p.working_set = 1024ULL * 1024ULL;
        }
        for (core::ProcessInfo& p : alert_snap.processes)
            if (p.pid == 5200)
                p.cpu_percent = 95.0;
        w.snapshot_ = alert_snap;
        w.alerts_.reset();
        w.alerts_.tick(w.snapshot_, 1000);
        w.alerts_.tick(w.snapshot_, 11000);
        pst.model_valid = false;
        ux_type_search(w, L"notepad");
        procs_build(w, pst);
        ux_click(w, pst.alert_view);
        procs_build(w, pst);
        const bool proc_ok = w.search_text().empty() && pst.selected_pid == 5200 &&
                             pst.selected_pids.count(5200) == 1 &&
                             ux_find_process_row(w, 5200, 1) >= 0;
        w.switch_page(MainWindow::PageDetails);
        w.clear_search_filter();
        ux_type_search(w, L"notepad");
        dets_build(w, w.details_view_);
        ux_click(w, w.details_view_.alert_view);
        dets_build(w, w.details_view_);
        const bool dets_ok = w.search_text().empty() && w.details_view_.selected_pid == 5200 &&
                             dets_row_for_pid(w.details_view_, 5200) >= 0;
        w.snapshot_ = base_snapshot;
        w.alerts_.reset();
        w.clear_search_filter();
        w.switch_page(MainWindow::PageProcesses);
        pst.model_valid = false;
        procs_build(w, pst);
        ux_check(ux, flow, "alert-view-clears-filter", proc_ok && dets_ok,
                 "proc=" + std::to_string((int)proc_ok) + " dets=" + std::to_string((int)dets_ok));
    }
    {
        // PID descending sort persists across reload (explicit flag disables
        // the legacy 1/true default migration).
        w.settings_.process_sort_key = static_cast<int>(core::ProcessSortKey::Pid);
        w.settings_.process_sort_desc = true;
        w.settings_.process_sort_explicit = false;
        pst.initialized = false;
        procs_build(w, pst);
        const bool legacy_ok = pst.sort_key == core::ProcessSortKey::Cpu && pst.sort_desc;
        w.settings_.process_sort_key = static_cast<int>(core::ProcessSortKey::Pid);
        w.settings_.process_sort_desc = true;
        w.settings_.process_sort_explicit = true;
        pst.initialized = false;
        procs_build(w, pst);
        const bool pid_desc_ok = pst.sort_key == core::ProcessSortKey::Pid && pst.sort_desc;
        w.settings_.process_sort_key = static_cast<int>(core::ProcessSortKey::Cpu);
        w.settings_.process_sort_desc = true;
        w.settings_.process_sort_explicit = true;
        pst.initialized = false;
        procs_build(w, pst);
        ux_check(ux, flow, "pid-desc-sort-persists", legacy_ok && pid_desc_ok,
                 "legacy=" + std::to_string((int)legacy_ok) + " pid_desc=" + std::to_string((int)pid_desc_ok));
    }
    {
        // Group header End task targets all visible group members (not just the
        // root PID); a filtered child-only group never targets a hidden root.
        procs_clear_selection(pst);
        const int steam_row = ux_find_process_row(w, 2300, 1);
        if (steam_row >= 0)
            ux_click_point(w, ux_process_row_point(w, steam_row, 80));
        const size_t log0 = g_fx.action_log.size();
        const size_t dlg0 = g_fx.dialogs.size();
        g_fx.dialog_answers.push_back(0);
        ux_click(w, pst.btn_end);
        bool all_members = ux_count_action(g_fx.action_log, log0, L"terminate:2300") == 1 &&
                           ux_count_action(g_fx.action_log, log0, L"terminate:2310") == 1 &&
                           ux_count_action(g_fx.action_log, log0, L"terminate:2311") == 1 &&
                           ux_count_action(g_fx.action_log, log0, L"terminate:2312") == 1 &&
                           g_fx.dialogs.size() == dlg0 + 1 &&
                           g_fx.dialogs.back().message.find(L"Steam") != std::wstring::npos &&
                           g_fx.dialogs.back().message.find(L"4 processes") != std::wstring::npos;
        ux_type_search(w, L"steamwebhelper");
        procs_build(w, pst);
        int child_group_row = -1;
        bool main_visible = false;
        for (size_t i = 0; i < pst.rows.size(); ++i) {
            const ProcessesViewState::Row& row = pst.rows[i];
            if (row.kind != 1)
                continue;
            const core::AppGroup& g = pst.display_groups[static_cast<size_t>(row.group_index)];
            if (g.pids.size() != 3)
                continue;
            child_group_row = static_cast<int>(i);
            main_visible = g.main_pid != 2300 &&
                           std::find(g.pids.begin(), g.pids.end(), g.main_pid) != g.pids.end();
        }
        bool filtered_ok = false;
        if (child_group_row >= 0) {
            ux_click_point(w, ux_process_row_point(w, child_group_row, 80));
            const size_t log1 = g_fx.action_log.size();
            const size_t dlg1 = g_fx.dialogs.size();
            g_fx.dialog_answers.push_back(0);
            ux_click(w, pst.btn_end);
            filtered_ok = ux_count_action(g_fx.action_log, log1, L"terminate:2300") == 0 &&
                          ux_count_action(g_fx.action_log, log1, L"terminate:2310") == 1 &&
                          ux_count_action(g_fx.action_log, log1, L"terminate:2311") == 1 &&
                          ux_count_action(g_fx.action_log, log1, L"terminate:2312") == 1 &&
                          g_fx.dialogs.size() == dlg1 + 1 &&
                          g_fx.dialogs.back().message.find(L"3 processes") != std::wstring::npos;
        }
        ux_clear_search(w);
        procs_build(w, pst);
        ux_check(ux, flow, "group-end-targets", all_members && main_visible && filtered_ok,
                 "all=" + std::to_string((int)all_members) + " visible_root=" +
                     std::to_string((int)main_visible) + " filtered=" + std::to_string((int)filtered_ok));
    }
    {
        // Tree mode: stale expansion PIDs are pruned; reveal expands actual tree
        // parents (not raw PPID shell ancestors); filter expansion is transient.
        pst.tree_mode = true;
        w.settings_.process_tree_mode = true;
        w.settings_.process_tree_expand_set = true;
        pst.tree_expanded.clear();
        pst.tree_expanded.insert(4100);
        pst.model_valid = false;
        procs_build(w, pst);
        core::Snapshot no4100 = base_snapshot;
        for (size_t i = 0; i < no4100.processes.size(); ++i) {
            if (no4100.processes[i].pid == 4100) {
                no4100.processes.erase(no4100.processes.begin() + static_cast<long long>(i));
                break;
            }
        }
        w.snapshot_ = no4100;
        pst.model_valid = false;
        procs_build(w, pst);
        const bool pruned = pst.tree_expanded.count(4100) == 0 &&
                            w.settings_.process_tree_expanded.find(L"4100") == std::wstring::npos;
        w.snapshot_ = base_snapshot;
        pst.tree_expanded.clear();
        pst.model_valid = false;
        procs_build(w, pst);
        procs_reveal_pid(w, pst, 4120);
        procs_build(w, pst);
        const bool revealed = pst.tree_expanded.count(4100) != 0 && pst.tree_expanded.count(3000) == 0 &&
                              pst.selected_pid == 4120 && ux_find_process_row(w, 4120, 3) >= 0 &&
                              w.settings_.process_tree_expanded.find(L"4100") != std::wstring::npos &&
                              w.settings_.process_tree_expanded.find(L"3000") == std::wstring::npos;
        pst.tree_expanded.clear();
        pst.tree_filter_expanded.clear();
        pst.tree_filter_collapsed.clear();
        w.settings_.process_tree_expanded.clear();
        pst.model_valid = false;
        procs_build(w, pst);
        const int writes0 = g_fx.writes;
        ux_type_search(w, L"msedge");
        procs_build(w, pst);
        const bool auto_expanded = procs_tree_effective_expanded(w, pst, 4100) &&
                                   pst.tree_expanded.empty() && g_fx.writes == writes0 &&
                                   ux_find_process_row(w, 4120, 3) >= 0 &&
                                   w.settings_.process_tree_expanded.empty();
        int trow = ux_find_process_row(w, 4100, 3);
        bool collapsed_ok = false;
        if (trow >= 0) {
            const auto& row = pst.rows[static_cast<size_t>(trow)];
            const POINT cp{ pst.col_rects[0].left + w.s(12 + 18 * row.depth + 5),
                            pst.list_area.top + (row.top + row.bottom) / 2 - pst.scroll };
            ux_click_point(w, cp);
            procs_build(w, pst);
            collapsed_ok = !procs_tree_effective_expanded(w, pst, 4100) &&
                           ux_find_process_row(w, 4120, 3) < 0 && pst.tree_expanded.empty() &&
                           g_fx.writes == writes0;
        }
        ux_clear_search(w);
        procs_build(w, pst);
        const bool cleared_ok = pst.tree_filter_expanded.empty() && pst.tree_filter_collapsed.empty() &&
                                pst.tree_expanded.empty() && !procs_tree_effective_expanded(w, pst, 4100) &&
                                g_fx.writes == writes0;
        ux_check(ux, flow, "tree-expansion-prune-reveal",
                 pruned && revealed && auto_expanded && collapsed_ok && cleared_ok,
                 "pruned=" + std::to_string((int)pruned) + " reveal=" + std::to_string((int)revealed) +
                     " auto=" + std::to_string((int)auto_expanded) + " collapse=" +
                     std::to_string((int)collapsed_ok) + " clear=" + std::to_string((int)cleared_ok) +
                     " writes=" + std::to_string(g_fx.writes - writes0));
    }
    {
        // Tree CSV exports each process's own values (no subtree double count).
        pst.tree_expanded.clear();
        pst.tree_expanded.insert(4100);
        pst.model_valid = false;
        procs_build(w, pst);
        procs_export_csv(w, pst);
        const std::wstring& csv = g_fx.last_written_text;
        const std::wstring own_parent = L"," + std::to_wstring(420ULL * kMB) + L",";
        const std::wstring own_child = L"," + std::to_wstring(180ULL * kMB) + L",";
        const std::wstring agg_parent = L"," + std::to_wstring(600ULL * kMB) + L",";
        size_t line_parent = csv.find(L",4100,");
        size_t line_child = csv.find(L",4120,");
        const bool parent_ok = line_parent != std::wstring::npos && csv.find(own_parent, line_parent) != std::wstring::npos &&
                               csv.find(agg_parent) == std::wstring::npos;
        const bool child_ok = line_child != std::wstring::npos && csv.find(own_child, line_child) != std::wstring::npos;
        const core::ProcessInfo* p4100 = core::find_process(w.snapshot_, 4100);
        const std::wstring own_cpu =
            L"," + (p4100 ? core::format_percent(p4100->cpu_percent, 1) : std::wstring(L"0%")) + L",";
        const bool cpu_ok = line_parent != std::wstring::npos && csv.find(own_cpu, line_parent) != std::wstring::npos;
        pst.tree_mode = false;
        w.settings_.process_tree_mode = false;
        pst.model_valid = false;
        procs_build(w, pst);
        ux_check(ux, flow, "tree-csv-own-values", parent_ok && child_ok && cpu_ok,
                 "parent=" + std::to_string((int)parent_ok) + " child=" + std::to_string((int)child_ok) +
                     " cpu=" + std::to_string((int)cpu_ok));
    }
}

void ux_flow_unlocker(UxCtx& ux)
{
    const std::string flow = "unlocker";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);
    const int dpi = 96;
    const UnlockerLayout l = unlocker_layout(dpi, kUnlockerWidthLogical, kUnlockerHeightLogical);
    const std::wstring path = L"C:\\Users\\Tester\\Documents\\Quarterly Reports\\Final Budget 2026 - Approved Copy.xlsx";

    auto entry_spotify = [&]() {
        return fake_lock_entry(5200, L"Spotify.exe", L"Spotify", L"DESKTOP-LIGHT\\Alex",
                               L"C:\\Users\\Tester\\AppData\\Roaming\\Spotify\\Spotify.exe", L"File", 0x1A4, true, L"");
    };
    auto entry_edge = [&]() {
        return fake_lock_entry(4100, L"msedge.exe", L"Microsoft Edge", L"DESKTOP-LIGHT\\Alex",
                               L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"File", 0, false,
                               L"Close handle is only available for handles found by the deep handle scan; end the task instead.");
    };
    auto entry_discord = [&]() {
        return fake_lock_entry(6100, L"Discord.exe", L"Discord", L"DESKTOP-LIGHT\\Alex",
                               L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe", L"Section", 0x2B0,
                               true, L"");
    };
    auto entry_system = [&]() {
        return fake_lock_entry(4, L"System", L"System", L"NT AUTHORITY\\SYSTEM", L"", L"File", 0x99, true, L"");
    };
    auto make_scan = [&](const std::vector<core::FileLockEntry>& entries) {
        g_fx.file_scan_result = FileLockScanResult{};
        g_fx.file_scan_result.ok = true;
        g_fx.file_scan_result.display_path = path;
        g_fx.file_scan_result.entries = entries;
        FileLockScanResult copy = g_fx.file_scan_result;
        return copy;
    };

    // 1) Scan shows rows; layout rects/buttons/hit-test; capability flags.
    {
        g_fx.file_scan_calls = 0;
        make_scan({ entry_spotify(), entry_edge(), entry_discord(), entry_system() });
        UnlockerSession s;
        s.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s.reset_for_scan(path);
        s.apply_scan(harness_file_lock_scan(s.view.path));
        bool layout_ok = l.width == 760 && l.height == 460 && l.card.top < l.footer.top &&
                         l.card.top > l.status.bottom && l.dropdown.right < l.btn_end.left &&
                         l.btn_end.right < l.btn_unlock.left && l.btn_unlock.right < l.btn_unlock_all.left &&
                         l.btn_unlock_all.right < l.btn_apply.left && l.btn_apply.right == l.footer.right &&
                         l.btn_apply.left >= l.footer.left && l.col_rects[0].left < l.col_rects[1].left &&
                         l.col_rects[1].left < l.col_rects[2].left && l.col_rects[2].left < l.col_rects[3].left &&
                         l.col_rects[3].left < l.col_rects[4].left && l.col_rects[4].right <= l.track.left &&
                         l.row_h == 32;
        const int row_pt_y = static_cast<int>(l.list_area.top) + 5;
        const int row_x = l.col_rects[0].left + 4;
        layout_ok = layout_ok &&
                    unlocker_hit(l, center_of(l.dropdown), 0, 4) == UHit_Dropdown &&
                    unlocker_hit(l, center_of(l.btn_end), 0, 4) == UHit_EndProcess &&
                    unlocker_hit(l, center_of(l.btn_unlock), 0, 4) == UHit_Unlock &&
                    unlocker_hit(l, center_of(l.btn_unlock_all), 0, 4) == UHit_UnlockAll &&
                    unlocker_hit(l, center_of(l.btn_apply), 0, 4) == UHit_Apply &&
                    unlocker_hit(l, center_of(l.track), 0, 4) == UHit_Track &&
                    unlocker_hit(l, POINT{ row_x, row_pt_y }, 0, 4) == UHit_RowBase + 0 &&
                    unlocker_hit(l, POINT{ row_x, row_pt_y + l.row_h }, 0, 4) == UHit_RowBase + 1 &&
                    unlocker_hit(l, POINT{ 2, 2 }, 0, 4) == UHit_None;
        bool state_ok = s.view.entries.size() == 4 && s.view.selected == 0 && s.view.can_end &&
                        s.view.can_unlock && s.view.can_unlock_all && !s.view.can_apply &&
                        s.view.status.find(L"4 processes") != std::wstring::npos && s.view.error.empty() &&
                        g_fx.file_scan_calls == 1 && s.view.path == path;
        s.select_row(1);
        const bool edge_ok = !s.view.can_unlock && s.view.can_end;
        s.select_row(3); // System (PID 4): protected
        const bool system_ok = !s.view.can_end && !s.view.can_unlock;
        const bool protected_sel_ok = system_ok && s.view.can_unlock_all;
        s.select_row(0);
        ux_check(ux, flow, "unlocker-scan-layout",
                 layout_ok && state_ok && edge_ok && system_ok && protected_sel_ok,
                 "rows=" + std::to_string(s.view.entries.size()) + " cols=" +
                     std::to_string(l.col_rects[4].right - l.col_rects[0].left) + " layout=" +
                     std::to_string((int)layout_ok) + " state=" + std::to_string((int)state_ok) +
                     " edge=" + std::to_string((int)edge_ok) + " sys=" + std::to_string((int)system_ok));
    }

    // 2) Select + Unlock closes one handle through confirm; cancel / hints guard.
    {
        make_scan({ entry_spotify(), entry_edge(), entry_discord(), entry_system() });
        UnlockerSession s;
        s.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s.reset_for_scan(path);
        s.apply_scan(harness_file_lock_scan(path));
        g_fx.dialogs.clear();
        g_fx.dialog_answers.clear();
        g_fx.file_close_calls = 0;
        s.select_row(0);
        g_fx.dialog_answers.push_back(1); // Cancel
        const bool cancel_ok = !s.unlock_selected(nullptr, w.theme_, dpi) && g_fx.file_close_calls == 0;
        g_fx.dialog_answers.push_back(0); // Unlock
        const bool unlocked = s.unlock_selected(nullptr, w.theme_, dpi);
        const bool close_ok = unlocked && g_fx.file_close_calls == 1 && !s.view.entries[0].can_close &&
                              s.view.status.find(L"Closed handle") != std::wstring::npos && s.view.error.empty() &&
                              !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"Unlock";
        s.select_row(1); // non-closable Edge
        const size_t dialogs_before = g_fx.dialogs.size();
        const int closes_before = g_fx.file_close_calls;
        const bool hint_ret = s.unlock_selected(nullptr, w.theme_, dpi);
        const bool hint_ok = !hint_ret && g_fx.dialogs.size() == dialogs_before &&
                             g_fx.file_close_calls == closes_before &&
                             s.view.status.find(L"Close handle is only available") != std::wstring::npos;
        s.select_row(3); // protected System
        const bool prot_ret = s.unlock_selected(nullptr, w.theme_, dpi);
        const bool prot_ok = !prot_ret && g_fx.file_close_calls == closes_before &&
                             s.view.status.find(L"Protected") != std::wstring::npos;
        // Unlock all closes remaining closable handles (Discord only; System skipped).
        s.select_row(0);
        g_fx.dialog_answers.push_back(0);
        const bool all_ok = s.unlock_all(nullptr, w.theme_, dpi) && g_fx.file_close_calls == closes_before + 1 &&
                            s.view.entries[2].handle_value == 0 && s.view.error.empty();
        ux_check(ux, flow, "unlocker-unlock-confirm",
                 cancel_ok && close_ok && hint_ok && prot_ok && all_ok,
                 "closes=" + std::to_string(g_fx.file_close_calls) + " close=" + std::to_string((int)close_ok) +
                     " hint=" + std::to_string((int)hint_ok) + " prot=" + std::to_string((int)prot_ok) +
                     " all=" + std::to_string((int)all_ok));
    }

    // 3) Apply Delete (with locks / no locks / failure+rescan) + Rename + Move.
    {
        make_scan({ entry_spotify(), entry_edge(), entry_discord(), entry_system() });
        UnlockerSession s;
        s.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s.reset_for_scan(path);
        s.apply_scan(harness_file_lock_scan(path));
        s.set_action(UnlockerAction::Delete);
        const bool armed_ok = s.view.can_apply && unlocker_apply_label(s.view.action) == L"Delete" &&
                              unlocker_action_label(s.view.action) == L"Delete";
        g_fx.file_op_delete_calls = g_fx.file_op_rename_calls = g_fx.file_op_move_calls = 0;
        g_fx.file_close_calls = 0;
        g_fx.dialogs.clear();
        g_fx.dialog_answers.clear();
        g_fx.dialog_answers.push_back(0);
        const bool del_ok = s.apply_action(nullptr, w.theme_, w.fonts_, dpi);
        const bool del_checks =
            del_ok && s.done && s.view.error.empty() && s.view.locked == false &&
            g_fx.file_close_calls == 2 && g_fx.file_op_delete_calls == 1 &&
            !g_fx.file_op_log.empty() && g_fx.file_op_log.back() == L"delete:" + path &&
            !g_fx.dialogs.empty() && g_fx.dialogs.back().message.find(L"Recycle Bin") != std::wstring::npos &&
            g_fx.dialogs.back().message.find(L"locking handles will be released first") != std::wstring::npos;

        // No locks: Delete still confirms then calls the file op directly.
        make_scan({});
        UnlockerSession s_empty;
        s_empty.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s_empty.reset_for_scan(path);
        s_empty.apply_scan(harness_file_lock_scan(path));
        s_empty.set_action(UnlockerAction::Delete);
        g_fx.dialog_answers.push_back(0);
        const int closes_before = g_fx.file_close_calls;
        const bool empty_del = s_empty.apply_action(nullptr, w.theme_, w.fonts_, dpi) && s_empty.done &&
                               g_fx.file_op_delete_calls == 2 && g_fx.file_close_calls == closes_before;

        // Failure: error status + rescan callback, window stays open/unlocked.
        make_scan({ entry_spotify() });
        UnlockerSession s_fail;
        s_fail.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s_fail.reset_for_scan(path);
        s_fail.apply_scan(harness_file_lock_scan(path));
        s_fail.set_action(UnlockerAction::Delete);
        int rescans = 0;
        s_fail.on_rescan = [&]() { ++rescans; };
        g_fx.file_op_ok = false;
        g_fx.dialog_answers.push_back(0);
        const bool fail_ret = s_fail.apply_action(nullptr, w.theme_, w.fonts_, dpi);
        g_fx.file_op_ok = true;
        const bool fail_ok = !fail_ret && !s_fail.done && !s_fail.view.locked &&
                             s_fail.view.error.find(L"Access is denied") != std::wstring::npos && rescans == 1;

        // Rename via prompt + IFileOperation fake.
        make_scan({});
        UnlockerSession s_ren;
        s_ren.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s_ren.reset_for_scan(path);
        s_ren.apply_scan(harness_file_lock_scan(path));
        s_ren.set_action(UnlockerAction::Rename);
        g_fx.prompt_answers.push_back(FakePromptAnswer{ true, L"Renamed Budget.xlsx" });
        const bool ren_ok = s_ren.apply_action(nullptr, w.theme_, w.fonts_, dpi) && s_ren.done &&
                            g_fx.file_op_rename_calls == 1 && !g_fx.file_op_log.empty() &&
                            g_fx.file_op_log.back() == L"rename:" + path + L"->Renamed Budget.xlsx";

        // Move via folder picker fake + IFileOperation fake.
        make_scan({});
        UnlockerSession s_mov;
        s_mov.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s_mov.reset_for_scan(path);
        s_mov.apply_scan(harness_file_lock_scan(path));
        s_mov.set_action(UnlockerAction::Move);
        g_fx.pick_folder_result = L"D:\\Archive";
        const bool mov_ok = s_mov.apply_action(nullptr, w.theme_, w.fonts_, dpi) && s_mov.done &&
                            g_fx.pick_folder_calls == 1 && g_fx.file_op_move_calls == 1 &&
                            !g_fx.file_op_log.empty() &&
                            g_fx.file_op_log.back() == L"move:" + path + L"->D:\\Archive";
        ux_check(ux, flow, "unlocker-apply-fileops",
                 armed_ok && del_checks && empty_del && fail_ok && ren_ok && mov_ok,
                 "delete=" + std::to_string((int)del_checks) + " empty=" + std::to_string((int)empty_del) +
                     " fail=" + std::to_string((int)fail_ok) + " rename=" + std::to_string((int)ren_ok) +
                     " move=" + std::to_string((int)mov_ok) + " closes=" + std::to_string(g_fx.file_close_calls));
    }

    // 4) Kill action confirms, skips protected PIDs, dedupes; locked handoff.
    {
        make_scan({ entry_system(), entry_spotify(), entry_spotify(), entry_discord() });
        UnlockerSession s;
        s.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s.reset_for_scan(path);
        s.apply_scan(harness_file_lock_scan(path));
        s.action_arg = L"kill";
        g_fx.action_log.clear();
        g_fx.dialogs.clear();
        g_fx.dialog_answers.clear();
        g_fx.dialog_answers.push_back(1); // Cancel: no kills
        s.run_auto_after_scan(nullptr, w.theme_, w.fonts_, dpi);
        const bool cancel_ok = g_fx.action_log.empty() && !s.done;
        g_fx.dialog_answers.push_back(0);
        s.run_auto_after_scan(nullptr, w.theme_, w.fonts_, dpi);
        auto has_log = [&](const std::wstring& want) {
            return std::find(g_fx.action_log.begin(), g_fx.action_log.end(), want) != g_fx.action_log.end();
        };
        int terminate_count = 0;
        for (const std::wstring& line : g_fx.action_log) {
            if (line.rfind(L"terminate:", 0) == 0)
                ++terminate_count;
        }
        const bool kill_ok = cancel_ok && s.done && terminate_count == 2 && has_log(L"terminate:5200") &&
                             has_log(L"terminate:6100") && !has_log(L"terminate:4") &&
                             !g_fx.dialogs.empty() && g_fx.dialogs.back().title == L"End locking processes" &&
                             s.view.status.find(L"Ended 2 locking processes") != std::wstring::npos;

        // Pending locked request opens Locked files prefilled + scanned.
        const std::wstring locked_path = L"C:\\Users\\Tester\\Documents\\report.xlsx";
        make_scan({ entry_spotify() });
        g_fx.file_scan_calls = 0;
        g_fx.file_scan_result.display_path = locked_path;
        w.queue_shell_request(L"locked", L"", locked_path);
        w.apply_pending_shell_request();
        const bool handoff_ok = w.page_ == MainWindow::PageFinder && w.finder_view_.path_edit.text == locked_path &&
                                w.finder_view_.searched && w.finder_view_.entries.size() == 1 &&
                                g_fx.file_scan_calls >= 1;
        ux_check(ux, flow, "unlocker-kill-handoff", kill_ok && handoff_ok,
                 "kills=" + std::to_string(terminate_count) + " kill=" + std::to_string((int)kill_ok) +
                     " handoff=" + std::to_string((int)handoff_ok) + " status=" +
                     std::to_string(s.view.status.size()));
    }

    // 5) Multi-path selection: sequential per-path scan, merged/deduped entries,
    // combined status, multi Delete applies to every path, Rename/Move disabled,
    // and the multi empty state clearly reports no locking processes.
    {
        const std::wstring p1 = L"C:\\Users\\Tester\\Documents\\a.txt";
        const std::wstring p2 = L"D:\\Archive\\b c.log";
        const std::wstring p3 = L"C:\\Temp\\empty.dat";
        auto mk = [](const std::wstring& display, const std::vector<core::FileLockEntry>& entries) {
            FileLockScanResult r;
            r.ok = true;
            r.display_path = display;
            r.entries = entries;
            return r;
        };
        g_fx.file_scan_by_path.clear();
        g_fx.file_scan_by_path[core::file_lock_normalize_path(p1)] = mk(p1, { entry_spotify(), entry_edge() });
        g_fx.file_scan_by_path[core::file_lock_normalize_path(p2)] = mk(p2, { entry_discord() });
        g_fx.file_scan_by_path[core::file_lock_normalize_path(p3)] = mk(p3, {});

        UnlockerSession s;
        s.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s.reset_for_scan_paths({ p1, p2, p3 });
        std::vector<FileLockScanResult> results;
        for (const std::wstring& p : s.view.paths)
            results.push_back(harness_file_lock_scan(p));
        s.apply_scan_results(results);
        int matched_p1 = 0, matched_p2 = 0;
        for (const core::FileLockEntry& e : s.view.entries) {
            if (e.matched_path == p1)
                ++matched_p1;
            else if (e.matched_path == p2)
                ++matched_p2;
        }
        const bool scan_ok = s.view.entries.size() == 3 && s.view.paths.size() == 3 &&
                             matched_p1 == 2 && matched_p2 == 1 &&
                             s.view.status == L"3 processes are locking 3 paths." && s.view.error.empty();
        s.set_action(UnlockerAction::Rename);
        const bool rename_blocked = s.view.action == UnlockerAction::None;
        s.set_action(UnlockerAction::Move);
        const bool move_blocked = s.view.action == UnlockerAction::None;
        s.set_action(UnlockerAction::Delete);
        g_fx.file_op_delete_calls = 0;
        g_fx.file_op_log.clear();
        g_fx.dialogs.clear();
        g_fx.dialog_answers.clear();
        g_fx.dialog_answers.push_back(0);
        const bool del_ok = s.apply_action(nullptr, w.theme_, w.fonts_, dpi);
        auto logged = [&](const std::wstring& want) {
            return std::find(g_fx.file_op_log.begin(), g_fx.file_op_log.end(), want) != g_fx.file_op_log.end();
        };
        const bool multi_del_ok = del_ok && s.done && g_fx.file_op_delete_calls == 3 &&
                                  logged(L"delete:" + p1) && logged(L"delete:" + p2) &&
                                  logged(L"delete:" + p3) && !g_fx.dialogs.empty() &&
                                  g_fx.dialogs.back().message.find(L"Delete 3 items?") != std::wstring::npos;

        UnlockerSession s_empty;
        s_empty.sync_metrics(l.row_h, l.list_area.bottom - l.list_area.top);
        s_empty.reset_for_scan_paths({ p1, p3 });
        s_empty.apply_scan_results({ mk(p1, {}), mk(p3, {}) });
        s_empty.set_action(UnlockerAction::Delete);
        const bool empty_ok = s_empty.view.entries.empty() && !s_empty.view.busy &&
                              s_empty.view.status == L"No processes are locking these paths." &&
                              s_empty.view.error.empty() && s_empty.view.can_apply &&
                              s_empty.view.paths.size() == 2;
        g_fx.file_op_delete_calls = 0;
        g_fx.file_op_log.clear();
        g_fx.dialog_answers.push_back(0);
        const bool empty_del_ok = s_empty.apply_action(nullptr, w.theme_, w.fonts_, dpi) &&
                                  g_fx.file_op_delete_calls == 2 && s_empty.done;
        ux_check(ux, flow, "unlocker-multipath",
                 scan_ok && rename_blocked && move_blocked && multi_del_ok && empty_ok && empty_del_ok,
                 "entries=" + std::to_string(s.view.entries.size()) + " scan=" +
                     std::to_string((int)scan_ok) + " del=" + std::to_string((int)multi_del_ok) + " empty=" +
                     std::to_string((int)empty_ok) + " empty_del=" + std::to_string((int)empty_del_ok));
    }

    // 6) Direct shell actions (--action delete/kill) run in the background
    // without creating/opening the Unlocker window or switching pages.
    {
        const std::wstring dp1 = L"C:\\Users\\Tester\\Documents\\direct a.txt";
        const std::wstring dp2 = L"C:\\Users\\Tester\\Documents\\direct b.txt";
        const std::wstring joined = core::file_lock_join_paths({ dp1, dp2 });
        const int page_before = w.page_;
        const int unlocker_before = g_harness_unlocker_window_calls;
        g_fx.shell_action_delete_calls = 0;
        g_fx.shell_action_kill_calls = 0;
        g_fx.shell_action_arg_lists.clear();
        g_fx.action_log.clear();
        g_fx.shell_action_ok = true;

        w.queue_shell_request(L"unlocker", L"delete", joined);
        w.apply_pending_shell_request();
        for (int i = 0; i < 200 && g_fx.shell_action_delete_calls == 0; ++i)
            Sleep(5);
        const bool delete_ok = g_fx.shell_action_delete_calls == 1 &&
                               g_fx.shell_action_arg_lists.size() == 1 &&
                               g_fx.shell_action_arg_lists[0].size() == 2 &&
                               g_fx.shell_action_arg_lists[0][0] == dp1 &&
                               g_fx.shell_action_arg_lists[0][1] == dp2;

        w.queue_shell_request(L"unlocker", L"kill", joined);
        w.apply_pending_shell_request();
        for (int i = 0; i < 200 && g_fx.shell_action_kill_calls == 0; ++i)
            Sleep(5);
        const bool kill_ok = g_fx.shell_action_kill_calls == 1 && g_fx.shell_action_arg_lists.size() == 2 &&
                             g_fx.shell_action_arg_lists[1].size() == 2 &&
                             g_fx.shell_action_arg_lists[1][0] == dp1 &&
                             g_fx.shell_action_arg_lists[1][1] == dp2;
        const bool no_ui = w.page_ == page_before && g_harness_unlocker_window_calls == unlocker_before;
        ux_check(ux, flow, "unlocker-direct-shell-actions", delete_ok && kill_ok && no_ui,
                 "del=" + std::to_string((int)delete_ok) + " kill=" + std::to_string((int)kill_ok) +
                     " ui=" + std::to_string((int)no_ui) + " calls=" +
                     std::to_string(g_fx.shell_action_delete_calls + g_fx.shell_action_kill_calls));
    }
}

void ux_flow_performance(UxCtx& ux)
{
    const std::string flow = "performance";
    MainWindow& w = ux.rw.w;
    init_window(ux.rw, false, 96);
    ux_click(w, w.nav_item_rect(MainWindow::PagePerformance));
    PerformanceViewState& st = w.performance_view_;
    perfs_build(w, st);
    const RECT page = w.lt_.page_area;

    // 1) Default OFF: unchanged normal layout (left list + selected detail),
    // header toggle present with standard button geometry, CPU right-click works.
    {
        const bool off_default = !w.settings_.perf_all_graphs;
        const int btn_w = static_cast<int>(st.all_btn.right - st.all_btn.left);
        const int btn_h = static_cast<int>(st.all_btn.bottom - st.all_btn.top);
        const bool btn_geom = btn_h == w.s(32) && btn_w >= w.s(96) &&
                              st.all_btn.right <= static_cast<int>(w.lt_.cleaner_pill.left) &&
                              st.all_btn.left >= static_cast<int>(page.left) &&
                              st.all_btn.top >= 0 && st.all_btn.bottom <= w.s(60);
        const bool normal = st.list_rect.right - st.list_rect.left == w.s(260) && st.cards.size() == 7 &&
                            st.all_tiles.empty() && st.main_rect.left == st.list_rect.right + w.s(12);
        ux_check(ux, flow, "all-graphs-default-normal", off_default && btn_geom && normal,
                 "off=" + std::to_string((int)off_default) + " btn=" + std::to_string(btn_w) + "x" +
                     std::to_string(btn_h) + " cards=" + std::to_string(st.cards.size()));
    }

    // 2) Click toggles ON: persisted, full-width tile grid (CPU, Memory, 3 disks,
    // GPU = 6 tiles), stats cards below, no overlap, fits default window.
    bool persisted_on = false;
    {
        // The previous capture painted the normal layout, so the CPU graph
        // right-click target is populated; it must remain active when OFF.
        const bool cpu_rc = w.mouse_performance_down(center_of(st.cpu_graph_rect), true);
        ux_click(w, st.all_btn);
        persisted_on = w.settings_.perf_all_graphs &&
                       g_fx.config_text.find(L"perf_all_graphs=1") != std::wstring::npos;
        perfs_build(w, st);
        bool tiles_ok = st.all_tiles.size() == 6;
        const int expect_kinds[6] = { 0, 1, 2, 2, 2, 4 };
        int max_tile_bottom = page.top;
        for (size_t i = 0; i < st.all_tiles.size(); ++i) {
            const auto& t = st.all_tiles[i];
            if (i < 6 && t.kind != expect_kinds[i])
                tiles_ok = false;
            if (t.rect.left < page.left || t.rect.right > page.right || t.rect.top < page.top ||
                t.rect.bottom > page.bottom)
                tiles_ok = false;
            max_tile_bottom = std::max(max_tile_bottom, static_cast<int>(t.rect.bottom));
            for (size_t j = 0; j < i; ++j) {
                const RECT& o = st.all_tiles[j].rect;
                if (t.rect.left < o.right && o.left < t.rect.right && t.rect.top < o.bottom && o.top < t.rect.bottom)
                    tiles_ok = false;
            }
        }
        const bool stats_ok = st.all_cpu_stats.top >= max_tile_bottom + w.s(8) &&
                              st.all_mem_stats.top == st.all_cpu_stats.top &&
                              st.all_cpu_stats.right <= st.all_mem_stats.left &&
                              st.all_disk_stats.top >= st.all_cpu_stats.bottom + w.s(8) &&
                              st.all_gpu_stats.top == st.all_disk_stats.top &&
                              st.all_gpu_stats.right == page.right &&
                              st.all_content_h <= st.all_view_h &&
                              st.all_track.right <= st.all_track.left;
        const bool right_ignored = !w.mouse_performance_down(center_of(st.all_tiles[0].rect), true);
        ux_check(ux, flow, "all-graphs-toggle-on",
                 persisted_on && tiles_ok && stats_ok && right_ignored && cpu_rc &&
                     st.list_rect.right <= st.list_rect.left,
                 "tiles=" + std::to_string(st.all_tiles.size()) + " content_h=" +
                     std::to_string(st.all_content_h) + " view_h=" + std::to_string(st.all_view_h) +
                     " persisted=" + std::to_string((int)persisted_on) + " stats=" +
                     std::to_string((int)stats_ok) + " cpu_rc=" + std::to_string((int)cpu_rc));
    }

    // 3) Click again toggles OFF: exact normal layout restored, persisted 0.
    {
        ux_click(w, st.all_btn);
        const bool off = !w.settings_.perf_all_graphs &&
                         g_fx.config_text.find(L"perf_all_graphs=0") != std::wstring::npos;
        perfs_build(w, st);
        const bool normal_restored = off && st.all_tiles.empty() && st.cards.size() == 7 &&
                                     st.list_rect.right - st.list_rect.left == w.s(260) &&
                                     st.main_rect.left == st.list_rect.right + w.s(12) &&
                                     st.main_rect.right == page.right;
        ux_check(ux, flow, "all-graphs-toggle-off", normal_restored && persisted_on,
                 "off=" + std::to_string((int)off) + " cards=" + std::to_string(st.cards.size()) +
                     " restored=" + std::to_string((int)normal_restored));
    }

    // 4) Keyboard: Tab focuses the toggle (focus ring), Enter/Space toggles,
    // Escape clears focus; focus click clears it.
    {
        w.on_key_down(VK_TAB);
        const bool focused = st.all_btn_focus;
        w.on_key_down(VK_RETURN);
        perfs_build(w, st);
        const bool on_key = w.settings_.perf_all_graphs && st.all_tiles.size() == 6;
        w.on_key_down(VK_SPACE);
        perfs_build(w, st);
        const bool off_key = !w.settings_.perf_all_graphs && st.cards.size() == 7;
        w.on_key_down(VK_ESCAPE);
        const bool cleared = !st.all_btn_focus;
        ux_check(ux, flow, "all-graphs-keyboard", focused && on_key && off_key && cleared,
                 "focus=" + std::to_string((int)focused) + " on=" + std::to_string((int)on_key) +
                     " off=" + std::to_string((int)off_key) + " cleared=" + std::to_string((int)cleared));
    }

    // 5) Edge data: 0 disks/0 GPUs + NPU present, then many disks/GPUs with
    // vertical scroll (wheel + track); tile/stats geometry stays ordered.
    {
        const platform::PerformanceData base = w.perf_data_;
        platform::PerformanceData minimal;
        minimal.cpu_percent = 12.0;
        minimal.mem_total = base.mem_total;
        minimal.mem_used = base.mem_used;
        minimal.mem_used_percent = base.mem_used_percent;
        minimal.npu_present = true;
        minimal.npu_percent = 42.0;
        w.perf_data_ = minimal;
        w.settings_.perf_all_graphs = true;
        st.all_scroll = 0;
        perfs_build(w, st);
        const size_t minimal_tiles = st.all_tiles.size();
        const bool minimal_ok = minimal_tiles == 3 && st.all_tiles[0].kind == 0 &&
                                st.all_tiles[1].kind == 1 && st.all_tiles[2].kind == 5 &&
                                st.all_content_h <= st.all_view_h;
        platform::PerformanceData many = base;
        for (int i = 0; i < 3; ++i) {
            many.disks.push_back(base.disks[static_cast<size_t>(i % base.disks.size())]);
            many.disks.back().label = L"Disk " + std::to_wstring(many.disks.size() - 1);
        }
        many.gpus.push_back(base.gpus[0]);
        many.gpus.back().name = L"GPU B";
        w.perf_data_ = many;
        st.all_scroll = 0;
        perfs_build(w, st);
        const size_t expect_tiles = 2 + many.disks.size() + many.gpus.size();
        const size_t many_tiles = st.all_tiles.size();
        const int many_content_h = st.all_content_h;
        const int many_view_h = st.all_view_h;
        const bool many_layout = many_tiles == expect_tiles && st.all_content_h > st.all_view_h &&
                                 st.all_track.right > st.all_track.left &&
                                 st.all_gpu_stats.bottom == page.top + st.all_content_h &&
                                 st.all_gpu_stats.top >= st.all_cpu_stats.bottom;
        const bool wheel_ok = w.wheel_performance(-WHEEL_DELTA, center_of(page)) && st.all_scroll > 0;
        const int max_off = scroll_max(st.all_content_h, st.all_view_h);
        const bool clamp_ok = w.wheel_performance(-WHEEL_DELTA * 100, center_of(page)) &&
                              st.all_scroll == max_off;
        w.perf_data_ = base;
        w.settings_.perf_all_graphs = false;
        st.all_scroll = 0;
        perfs_build(w, st);
        ux_check(ux, flow, "all-graphs-edge-devices",
                 minimal_ok && many_layout && wheel_ok && clamp_ok,
                 "minimal=" + std::to_string(minimal_tiles) + " many_tiles=" +
                     std::to_string(many_tiles) + " content_h=" + std::to_string(many_content_h) +
                     " view_h=" + std::to_string(many_view_h) +
                     " wheel=" + std::to_string((int)wheel_ok));
    }
}

int run_ux(const std::wstring& out_dir, const std::wstring& only)
{
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (!text_init()) {
        std::printf("FLOW_FAIL text_init (DirectWrite unavailable)\n");
        return 1;
    }
    auto want = [&](const char* name) {
        return only.empty() || only == L"all" || only == std::wstring(name, name + strlen(name));
    };
    bool matched = false;
    UxCtx ux;
    ux.out_dir = out_dir;
    // Probe the DirectWrite path once before exercising flows.
    seed_fakes();
    {
        RenderWindow probe_ctx;
        init_window(probe_ctx, false, 96);
        if (!probe_text_renders(probe_ctx.w, 96)) {
            std::printf("FLOW_FAIL text probe: no glyphs drawn (DirectWrite/font init)\n");
            if (probe_ctx.w.icon_sidebar_)
                DestroyIcon(probe_ctx.w.icon_sidebar_);
            text_shutdown();
            return 1;
        }
        if (probe_ctx.w.icon_sidebar_)
            DestroyIcon(probe_ctx.w.icon_sidebar_);
        probe_ctx.w.icon_sidebar_ = nullptr;
    }

    if (want("nav")) {
        matched = true;
        ux_flow_nav(ux);
    }
    if (want("processes")) {
        matched = true;
        ux_flow_processes(ux);
    }
    if (want("details")) {
        matched = true;
        ux_flow_details(ux);
    }
    if (want("quick")) {
        matched = true;
        ux_flow_quick(ux);
    }
    if (want("pages")) {
        matched = true;
        ux_flow_pages(ux);
    }
    if (want("features")) {
        matched = true;
        ux_flow_features(ux);
    }
    if (want("unlocker")) {
        matched = true;
        ux_flow_unlocker(ux);
    }
    if (want("performance")) {
        matched = true;
        ux_flow_performance(ux);
    }

    std::printf("FLOWS_NOT_COVERED real process/service/startup/user enumeration and real mutations, UAC, live HWND inputs\n");
    std::printf("FLOWS_NOT_COVERED right-click column header popup (custom WS_POPUP themed menu needs HWND), real mouse capture/WM_SETCURSOR sizing cursor\n");
    std::printf("FLOWS_NOT_COVERED modal dialog HWND loop, real tray flyout window (WM_ACTIVATE/capture/live refresh; quick panel render + hit-test covered), LightLink publish, CSV file dialog\n");
    std::printf("FLOWS_NOT_COVERED real HKLM IFEO Task Manager registry writes (DEV blocked; manual admin smoke)\n");
    if (!matched) {
        std::printf("FLOW_FAIL unknown flow name\n");
        text_shutdown();
        return 1;
    }
    if (ux.rw.w.icon_sidebar_)
        DestroyIcon(ux.rw.w.icon_sidebar_);
    ux.rw.w.icon_sidebar_ = nullptr;
    text_shutdown();
    std::printf("FLOWS_DONE failures=%d steps=%d\n", ux.failures, static_cast<int>(ux.steps.size()));
    return ux.failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    auto wide = [](const char* s) {
        std::wstring r;
        for (const char* p = s; *p; ++p)
            r.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*p)));
        return r;
    };
    if (argc >= 6 && std::string(argv[1]) == "--render-one") {
        return run_one(wide(argv[2]), wide(argv[3]).c_str(), std::atoi(argv[4]), std::atoi(argv[5]));
    }
    if (argc >= 3 && std::string(argv[1]) == "--render") {
        const std::wstring dir = wide(argv[2]);
        std::wstring only = argc >= 4 ? wide(argv[3]) : std::wstring();
        bool full = false;
        if (only == L"all") {
            only.clear();
            full = true;
        }
        return run_all(dir, only.empty() ? nullptr : only.c_str(), full);
    }
    if (argc >= 3 && (std::string(argv[1]) == "--flows" || std::string(argv[1]) == "--ux")) {
        const std::wstring dir = wide(argv[2]);
        const std::wstring only = argc >= 4 ? wide(argv[3]) : std::wstring();
        return run_ux(dir, only);
    }
    std::printf("usage: LightTaskMgr-render.exe --render <out_dir> [screen|all]\n");
    std::printf("       LightTaskMgr-render.exe --flows <out_dir> [flow|all]\n");
    return 1;
}
