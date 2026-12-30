#include <cwchar>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <commctrl.h>
#include <shobjidl.h>

#include "app.h"
#include "app_version.h"
#include "core/file_lock.h"
#include "core/taskmgr_cli.h"
#include "platform/shell_actions.h"
#include "platform/storage.h"
#include "platform/task_scheduler.h"
#include "platform/taskmgr_replace.h"
#include "platform/util.h"
#include "text.h"
#include "ui/main_window.h"
#include "ui/unlocker_window.h"

namespace {

struct ComScope {
    HRESULT hr;
    ComScope()
        : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
    {
    }
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

void enable_per_monitor_dpi()
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto set_context = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (set_context) {
        if (set_context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            return;
        if (GetLastError() == ERROR_ACCESS_DENIED)
            return; // Already set by the manifest.
    }
    using SetProcessDpiAwareFn = BOOL(WINAPI*)();
    auto set_aware = reinterpret_cast<SetProcessDpiAwareFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (set_aware)
        set_aware();
}

void write_console_line(const std::wstring& text)
{
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (out && out != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            std::wstring line = text + L"\r\n";
            WriteConsoleW(out, line.c_str(), static_cast<DWORD>(line.size()), &written, nullptr);
        }
        FreeConsole();
    }
}

std::wstring parameters_from_command_line(const wchar_t* cmd)
{
    if (!cmd)
        return std::wstring();
    const wchar_t* p = cmd;
    while (*p == L' ' || *p == L'\t')
        ++p;
    if (*p == L'"') {
        ++p;
        while (*p && *p != L'"')
            ++p;
        if (*p == L'"')
            ++p;
    } else {
        while (*p && *p != L' ' && *p != L'\t')
            ++p;
    }
    while (*p == L' ' || *p == L'\t')
        ++p;
    return std::wstring(p);
}

void activate_existing(HWND existing, bool start_minimized)
{
    if (!existing || start_minimized)
        return;
    DWORD pid = 0;
    GetWindowThreadProcessId(existing, &pid);
    if (pid)
        AllowSetForegroundWindow(pid);
    if (IsIconic(existing))
        ShowWindow(existing, SW_RESTORE);
    PostMessageW(existing, MainWindow::WM_APP_SHOW, 0, 0);
}

bool send_shell_request(HWND existing, const shell_request::Payload& payload)
{
    if (!existing)
        return false;
    // The shell launch (medium IL) owns the user's click; pass foreground
    // permission to the already-elevated instance so its compact window can
    // actually come to the front instead of opening behind Explorer.
    DWORD pid = 0;
    GetWindowThreadProcessId(existing, &pid);
    if (pid)
        AllowSetForegroundWindow(pid);
    COPYDATASTRUCT cds{};
    cds.dwData = 0;
    cds.cbData = sizeof(payload);
    cds.lpData = const_cast<shell_request::Payload*>(&payload);
    DWORD_PTR result = 0;
    const LRESULT ok = SendMessageTimeoutW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                                           SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &result);
    return ok != 0 && result != 0;
}

std::wstring normalize_cli_path(const std::wstring& raw)
{
    size_t a = 0, b = raw.size();
    while (a < b && (raw[a] == L' ' || raw[a] == L'\t'))
        ++a;
    while (b > a && (raw[b - 1] == L' ' || raw[b - 1] == L'\t'))
        --b;
    const std::wstring trimmed = raw.substr(a, b - a);
    return core::file_lock_display_path(trimmed);
}

std::wstring lower_ascii(std::wstring s)
{
    for (wchar_t& ch : s) {
        if (ch >= L'A' && ch <= L'Z')
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return s;
}

// Relaunches this production GUI process elevated via the standard UAC "runas"
// verb, preserving the original arguments. Returns false after showing a clear
// message when the user declines or elevation is unavailable.
bool relaunch_elevated(bool start_minimized)
{
    const std::wstring self = exe_path();
    if (self.empty()) {
        MessageBoxW(nullptr, L"LightTaskMgr could not resolve its executable path.",
                    L"LightTaskMgr", MB_ICONERROR | MB_OK);
        return false;
    }
    std::wstring params = parameters_from_command_line(GetCommandLineW());
    if (!params.empty())
        params += L' ';
    params += L"--relaunch-elevated";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = start_minimized ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        const DWORD err = GetLastError();
        std::wstring msg;
        if (err == ERROR_CANCELLED) {
            msg = L"LightTaskMgr needs administrator rights to manage all processes and services.\n\n"
                  L"Run it again and accept the User Account Control prompt.";
        } else {
            msg = L"LightTaskMgr could not start with administrator rights:\n\n" + format_win_error(err);
        }
        MessageBoxW(nullptr, msg.c_str(), L"LightTaskMgr", MB_ICONWARNING | MB_OK);
        return false;
    }
    if (sei.hProcess)
        CloseHandle(sei.hProcess);
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    enable_per_monitor_dpi();
    ComScope com;
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    bool start_minimized = false;
    bool quit_flag = false;
    bool version_flag = false;
    bool relaunch_attempted = false;
    bool dev_mode = ltm_exe_name_is_dev(exe_path());
    std::wstring dev_root_arg;
    std::vector<std::wstring> cli_args;
    bool unlocker_flag = false;
    std::wstring unlocker_action;
    bool locked_flag = false;
    std::vector<std::wstring> shell_cli_paths;
    std::wstring list_file;
    bool missing_action_value = false;
    bool missing_list_value = false;
    std::vector<std::wstring> positionals;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            cli_args.push_back(arg);
            if (arg == L"--minimized" || arg == L"--tray") {
                start_minimized = true;
            } else if (arg == L"--quit") {
                quit_flag = true;
            } else if (arg == L"--version") {
                version_flag = true;
            } else if (arg == L"--dev") {
                dev_mode = true;
            } else if (arg == L"--dev-root" && i + 1 < argc) {
                dev_root_arg = argv[++i];
            } else if (arg == L"--relaunch-elevated") {
                relaunch_attempted = true;
            } else if (arg == L"--elevated-launch") {
                relaunch_attempted = true;
            } else if (arg == L"--task-manager") {
                // Launched from the Task Manager entry (IFEO Debugger hook); normal
                // start and elevation path apply. Unknown trailing args (such as the
                // original taskmgr.exe path) are ignored below.
            } else if (arg == L"--unlocker") {
                unlocker_flag = true;
            } else if (arg == L"--locked") {
                locked_flag = true;
            } else if (arg == L"--action" || arg == L"--unlocker-action") {
                if (i + 1 < argc) {
                    unlocker_action = argv[++i];
                    cli_args.push_back(unlocker_action);
                } else {
                    missing_action_value = true;
                }
            } else if (arg == L"--list") {
                if (i + 1 < argc) {
                    list_file = argv[++i];
                    cli_args.push_back(list_file);
                } else {
                    missing_list_value = true;
                }
            } else if (!arg.empty() && arg[0] != L'-') {
                positionals.push_back(arg);
            }
        }
        LocalFree(argv);
    }
    if (unlocker_flag || locked_flag) {
        if (unlocker_flag && !unlocker_action.empty())
            unlocker_action = lower_ascii(unlocker_action);
        if (missing_action_value ||
            (!unlocker_action.empty() && unlocker_action != L"delete" && unlocker_action != L"kill")) {
            const std::wstring msg = missing_action_value
                                         ? std::wstring(L"LightTaskMgr: --action requires delete or kill.")
                                         : (L"LightTaskMgr: unsupported --action \u201C" + unlocker_action +
                                            L"\u201D. Use delete or kill.");
            write_console_line(msg);
            MessageBoxW(nullptr, msg.c_str(), L"LightTaskMgr", MB_ICONWARNING | MB_OK);
            return 2;
        }
        if (missing_list_value) {
            const std::wstring msg = L"LightTaskMgr: --list requires a file path.";
            write_console_line(msg);
            MessageBoxW(nullptr, msg.c_str(), L"LightTaskMgr", MB_ICONWARNING | MB_OK);
            return 2;
        }
        std::vector<std::wstring> raw_paths;
        for (const std::wstring& p : positionals)
            raw_paths.push_back(p);
        if (!list_file.empty()) {
            std::wstring text;
            if (!read_text_file(list_file, text)) {
                const std::wstring msg = L"LightTaskMgr: could not read the path list file:\n\n" + list_file;
                write_console_line(msg);
                MessageBoxW(nullptr, msg.c_str(), L"LightTaskMgr", MB_ICONWARNING | MB_OK);
                return 2;
            }
            for (const std::wstring& p : core::file_lock_split_paths(text))
                raw_paths.push_back(p);
        }
        for (const std::wstring& raw : raw_paths) {
            const std::wstring normalized = normalize_cli_path(raw);
            if (normalized.empty())
                continue;
            bool duplicate = false;
            for (const std::wstring& existing : shell_cli_paths) {
                if (core::file_lock_paths_equal(existing, normalized)) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate)
                shell_cli_paths.push_back(normalized);
        }
        if (shell_cli_paths.empty()) {
            const std::wstring msg = unlocker_flag ? L"LightTaskMgr: --unlocker requires a file or folder path."
                                                   : L"LightTaskMgr: --locked requires a file or folder path.";
            write_console_line(msg);
            MessageBoxW(nullptr, msg.c_str(), L"LightTaskMgr", MB_ICONWARNING | MB_OK);
            return 2;
        }
    }

    ltm_set_dev_mode(dev_mode);

    if (dev_mode) {
        // Refuse to run elevated in dev: the harness must never be elevated.
        if (is_user_elevated()) {
            MessageBoxW(nullptr, L"LightTaskMgr DEV must not run elevated. Aborting.",
                        L"LightTaskMgr DEV", MB_ICONERROR | MB_OK);
            return 1;
        }
        // Resolve the sandbox root (mandatory in dev).
        std::wstring root = dev_root_arg;
        if (root.empty())
            root = ltm_dev_sandbox_path(temp_dir());
        ltm_set_dev_root(root);
        std::wstring canon_root = ltm_dev_root();
        if (canon_root.empty()) {
            MessageBoxW(nullptr,
                        L"LightTaskMgr DEV could not resolve a valid sandbox root (--dev-root). Aborting.",
                        L"LightTaskMgr DEV", MB_ICONERROR | MB_OK);
            return 1;
        }
        ensure_directory(canon_root);

        // Fail closed: isolated storage must resolve to the DEV leaf.
        const std::wstring appdata = appdata_dir();
        const std::wstring expected = ltm_data_root_path(appdata, true);
        const std::wstring roaming = appdata.empty() ? std::wstring() : storage_root();
        if (appdata.empty() || _wcsicmp(roaming.c_str(), expected.c_str()) != 0) {
            MessageBoxW(nullptr,
                        L"LightTaskMgr DEV could not resolve its isolated data folders. "
                        L"Aborting instead of touching the installed app's data.",
                        L"LightTaskMgr DEV", MB_ICONERROR | MB_OK);
            return 1;
        }
    }

    SetCurrentProcessExplicitAppUserModelID(ltm_app_user_model_id(dev_mode));

    if (version_flag) {
        write_console_line(L"LightTaskMgr v" LIGHTTASKMGR_VERSION_WIDE);
        return 0;
    }

    if (quit_flag) {
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        if (existing)
            PostMessageW(existing, MainWindow::WM_APP_QUIT, 0, 0);
        return 0;
    }

    // Quick integration toggles (Start Menu shortcuts / CLI): enable or disable
    // the Task Manager IFEO redirect and exit without opening the main UI.
    // Production self-elevates via the standard runas relaunch (preserving the
    // flag); DEV reports the block cleanly with exit code 2.
    const core::TaskMgrCliAction taskmgr_action = core::parse_taskmgr_cli_action(cli_args);
    if (taskmgr_action != core::TaskMgrCliAction::None) {
        if (dev_mode) {
            const core::TaskMgrCliResult r = core::taskmgr_cli_result(taskmgr_action, false, true, L"");
            write_console_line(L"LightTaskMgr DEV: " + r.message);
            return r.exit_code;
        }
        if (!is_user_elevated()) {
            if (relaunch_attempted) {
                const core::TaskMgrCliResult r = core::taskmgr_cli_result(
                    taskmgr_action, false, false,
                    L"LightTaskMgr still does not have administrator rights after the elevation request.");
                write_console_line(r.message);
                MessageBoxW(nullptr, r.message.c_str(), L"LightTaskMgr", MB_ICONERROR | MB_OK);
                return r.exit_code;
            }
            if (relaunch_elevated(false))
                return 0;
            return 1;
        }
        const std::wstring self = exe_path();
        const ActionResult res = taskmgr_action == core::TaskMgrCliAction::Enable
                                     ? taskmgr_replace_enable(self)
                                     : taskmgr_replace_disable(self);
        const core::TaskMgrCliResult r = core::taskmgr_cli_result(taskmgr_action, res.ok, false, res.message);
        write_console_line(r.message);
        MessageBoxW(nullptr, r.message.c_str(), L"LightTaskMgr",
                    (res.ok ? MB_ICONINFORMATION : MB_ICONWARNING) | MB_OK);
        return r.exit_code;
    }

    // Shell/CLI handoff: --unlocker <path> [--action delete|kill] and
    // --locked <path>. Existing instances are reached via WM_COPYDATA; a fresh
    // elevated process either runs the compact Unlocker standalone (blocking)
    // or starts the normal app with a pending Locked-files request.
    std::wstring pending_kind;
    std::wstring pending_action;
    std::wstring pending_path;
    if (unlocker_flag || locked_flag) {
        const std::wstring kind = unlocker_flag ? L"unlocker" : L"locked";
        const std::wstring action = unlocker_flag ? unlocker_action : L"";
        const bool direct_action = unlocker_flag && !action.empty();
        const std::wstring joined_paths = core::file_lock_join_paths(shell_cli_paths);
        const shell_request::Payload payload = shell_request::make_payload(kind, action, joined_paths);
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        if (existing && send_shell_request(existing, payload))
            return 0;
        if (dev_mode) {
            if (direct_action) {
                write_console_line(L"LightTaskMgr DEV: shell actions are blocked in the DEV sandbox.");
                return 2;
            }
            if (unlocker_flag) {
                if (!text_init()) {
                    MessageBoxW(nullptr, L"LightTaskMgr DEV could not initialize DirectWrite text rendering.",
                                L"LightTaskMgr DEV", MB_ICONERROR | MB_OK);
                    return 1;
                }
                const int rc = unlocker_run_standalone(instance, shell_cli_paths, action);
                text_shutdown();
                return rc;
            }
            pending_kind = L"locked";
            pending_path = joined_paths;
        } else {
            if (!is_user_elevated()) {
                if (relaunch_attempted) {
                    MessageBoxW(nullptr,
                                L"LightTaskMgr still does not have administrator rights after the elevation "
                                L"request.\n\nSign in with an administrator account or ask an administrator to "
                                L"allow LightTaskMgr.",
                                L"LightTaskMgr", MB_ICONERROR | MB_OK);
                    return 1;
                }
                if (relaunch_elevated(false))
                    return 0;
                return 1;
            }
            if (direct_action) {
                const ActionResult res = action == L"kill" ? shell_action_kill(shell_cli_paths)
                                                           : shell_action_delete(shell_cli_paths);
                if (!res.ok) {
                    const std::wstring msg =
                        res.message.empty() ? std::wstring(L"The action could not be completed.") : res.message;
                    write_console_line(msg);
                    MessageBoxW(nullptr, msg.c_str(), action == L"kill" ? L"End locking processes" : L"Delete",
                                MB_ICONWARNING | MB_OK);
                    return 1;
                }
                return 0;
            }
            if (unlocker_flag) {
                if (!text_init()) {
                    MessageBoxW(nullptr, L"LightTaskMgr could not initialize DirectWrite text rendering.",
                                L"LightTaskMgr", MB_ICONERROR | MB_OK);
                    return 1;
                }
                const int rc = unlocker_run_standalone(instance, shell_cli_paths, action);
                text_shutdown();
                return rc;
            }
            pending_kind = L"locked";
            pending_path = joined_paths;
        }
    }

    // Production GUI runs elevated by default. Precheck for an existing window
    // first so a second elevated instance is never spawned. The installer
    // registers an on-demand elevated launch task; starting it avoids a UAC
    // prompt on every launch. If the task is missing or stale, fall back to a
    // one-time runas relaunch. DEV never takes this path.
    if (!dev_mode) {
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        if (existing) {
            activate_existing(existing, start_minimized);
            return 0;
        }
        if (!is_user_elevated()) {
            if (relaunch_attempted) {
                MessageBoxW(nullptr,
                            L"LightTaskMgr still does not have administrator rights after the elevation "
                            L"request.\n\nSign in with an administrator account or ask an administrator to "
                            L"allow LightTaskMgr.",
                            L"LightTaskMgr", MB_ICONERROR | MB_OK);
                return 1;
            }
            std::wstring task_error;
            if (task_launch_run(exe_path(), task_error))
                return 0;
            if (relaunch_elevated(start_minimized))
                return 0;
            return 1;
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, ltm_single_instance_mutex(dev_mode));
    if (dev_mode && !mutex) {
        // Fail closed: a DEV instance whose isolated mutex cannot be created
        // must abort, never fall through toward the prod single-instance path.
        MessageBoxW(nullptr,
                    L"LightTaskMgr DEV could not create its single-instance mutex. "
                    L"Aborting instead of risking the installed app's instance.",
                    L"LightTaskMgr DEV", MB_ICONERROR | MB_OK);
        return 1;
    }
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        activate_existing(existing, start_minimized);
        CloseHandle(mutex);
        return 0;
    }

    if (!text_init()) {
        MessageBoxW(nullptr, L"LightTaskMgr could not initialize DirectWrite text rendering.",
                    L"LightTaskMgr", MB_ICONERROR | MB_OK);
        if (mutex) {
            ReleaseMutex(mutex);
            CloseHandle(mutex);
        }
        return 1;
    }

    int exit_code = 0;
    {
        App app;
        if (!pending_kind.empty())
            app.set_pending_request(pending_kind, pending_action, pending_path);
        std::wstring error;
        if (app.init(instance, start_minimized, false, &error)) {
            app.run();
            app.shutdown();
        } else {
            std::wstring msg = L"LightTaskMgr could not start:\n\n" + error;
            MessageBoxW(nullptr, msg.c_str(), L"LightTaskMgr", MB_ICONERROR | MB_OK);
            exit_code = 1;
        }
    }
    text_shutdown();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exit_code;
}
