#include "cleaner_bridge.h"

#include "lightlink.h"
#include "process_actions.h"
#include "startup.h"
#include "util.h"

#include <cwctype>
#include <shellapi.h>
#include <string>
#include <vector>

namespace {

std::wstring wide_from_utf8(const char* text)
{
    if (!text || !*text)
        return std::wstring();
    const int need = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (need <= 1)
        return std::wstring();
    std::wstring out(static_cast<size_t>(need - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, &out[0], need);
    return out;
}

std::string utf8_from_wide(const std::wstring& text)
{
    if (text.empty())
        return std::string();
    const int need = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1)
        return std::string();
    std::string out(static_cast<size_t>(need - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, &out[0], need, nullptr, nullptr);
    return out;
}

std::wstring read_reg_string(HKEY root, const wchar_t* subkey, const wchar_t* value)
{
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &h) != ERROR_SUCCESS || !h)
        return std::wstring();
    wchar_t buf[2048] = {};
    DWORD type = 0;
    DWORD size = sizeof(buf);
    const LSTATUS st = RegQueryValueExW(h, value, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &size);
    RegCloseKey(h);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return std::wstring();
    std::wstring out(buf, size / sizeof(wchar_t));
    while (!out.empty() && out.back() == L'\0')
        out.pop_back();
    return out;
}

std::wstring join_path(const std::wstring& dir, const wchar_t* leaf)
{
    if (dir.empty())
        return std::wstring();
    if (dir.back() == L'\\' || dir.back() == L'/')
        return dir + leaf;
    return dir + L"\\" + leaf;
}

std::wstring find_cleaner_exe()
{
    std::vector<std::wstring> candidates;

    // 1) Registry uninstall entries (per-machine 64/32 view + per-user).
    struct UninstallView {
        HKEY root;
        REGSAM view;
    };
    const UninstallView views[] = {
        {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY},
        {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY},
        {HKEY_CURRENT_USER, 0},
    };
    const wchar_t* uninstall_keys[] = {
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LightCleaner",
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LightCleaner_is1",
    };
    for (const UninstallView& v : views) {
        for (const wchar_t* key : uninstall_keys) {
            HKEY h = nullptr;
            if (RegOpenKeyExW(v.root, key, 0, KEY_READ | v.view, &h) != ERROR_SUCCESS || !h)
                continue;
            RegCloseKey(h);
            const std::wstring loc = read_reg_string(v.root, key, L"InstallLocation");
            if (!loc.empty()) {
                candidates.push_back(join_path(loc, L"LightCleaner.exe"));
            }
            const std::wstring icon = read_reg_string(v.root, key, L"DisplayIcon");
            if (!icon.empty()) {
                std::wstring p = icon;
                const size_t comma = p.find(L',');
                if (comma != std::wstring::npos)
                    p = p.substr(0, comma);
                while (!p.empty() && (p.front() == L'"' || p.front() == L' '))
                    p = p.substr(1);
                while (!p.empty() && (p.back() == L'"' || p.back() == L' '))
                    p.pop_back();
                candidates.push_back(p);
            }
            const std::wstring uninstall = read_reg_string(v.root, key, L"UninstallString");
            if (!uninstall.empty()) {
                const std::wstring exe = startup_resolve_command_path(uninstall);
                if (!exe.empty())
                    candidates.push_back(join_path(exe.substr(0, exe.find_last_of(L"\\/")),
                                                   L"LightCleaner.exe"));
            }
        }
    }

    // 2) Standard install folders.
    const std::wstring pf = program_files_dir();
    if (!pf.empty())
        candidates.push_back(join_path(pf, L"LightCleaner\\LightCleaner.exe"));
    const std::wstring pf86 = get_env_var(L"ProgramFiles(x86)");
    if (!pf86.empty())
        candidates.push_back(join_path(pf86, L"LightCleaner\\LightCleaner.exe"));
    const std::wstring local = local_appdata_dir();
    if (!local.empty())
        candidates.push_back(join_path(local, L"Programs\\LightCleaner\\LightCleaner.exe"));

    for (const std::wstring& c : candidates) {
        if (!c.empty() && file_exists(c)) {
            const std::wstring canon = canonicalize_path(c);
            return canon.empty() ? c : canon;
        }
    }
    return std::wstring();
}

bool send_cleaner_command(const char* cmd, CleanerInfo& info)
{
    if (lightlink_send_command(kLinkKeyCleaner, cmd, "")) {
        info.running = true;
        return true;
    }
    return false;
}

int launch_cleaner_exe(const CleanerInfo& info, ActionResult& out)
{
    if (info.exe_path.empty())
        return 0;
    const CleanerLaunchSpec spec = cleaner_launch_spec();
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", info.exe_path.c_str(), spec.parameters.c_str(), nullptr,
                                      spec.show_command);
    if (reinterpret_cast<INT_PTR>(r) <= 32) {
        out = { false, L"Could not launch LightCleaner: " +
                           format_win_error(static_cast<DWORD>(reinterpret_cast<INT_PTR>(r))) };
        return 0;
    }
    out = { true, L"Launched LightCleaner" };
    return 1;
}

} // namespace

CleanerLaunchSpec cleaner_launch_spec()
{
    CleanerLaunchSpec spec;
    // LightCleaner parses --minimized/--tray and starts hidden with its tray
    // icon (on_create adds the tray regardless of the initial show state).
    // When LightCleaner is already running, its single-instance path still
    // receives this flag but keeps refocusing the existing window.
    spec.parameters = L"--minimized";
    spec.show_command = SW_SHOWMINNOACTIVE;
    return spec;
}

CleanerInfo cleaner_detect()
{
    CleanerInfo info;
    info.exe_path = find_cleaner_exe();
    info.installed = !info.exe_path.empty();
    info.running = is_process_running(L"LightCleaner.exe");

    LightLinkState st{};
    if (lightlink_read_state(kLinkKeyCleaner, &st)) {
        const long long updated = lightlink_get_int(&st, "updated", 0);
        const long long now = lightlink_now_ms();
        // A state file left behind by a LightCleaner that has just exited stays
        // "recent" for a few seconds; only treat it as fresh while the process
        // is actually alive, otherwise Open would queue a command nobody
        // consumes and feel like a multi-second delay.
        if (info.running && updated > 0 && now >= updated && now - updated <= 6000)
            info.link_fresh = true;
        const char* last = lightlink_get_value(&st, "last_clean");
        if (last && *last)
            info.last_clean = wide_from_utf8(last);
        const char* busy = lightlink_get_value(&st, "busy");
        if (info.link_fresh && busy) {
            const std::string b(busy);
            if (b == "1" || b == "true" || b == "yes")
                info.busy = true;
        }
        const char* status = lightlink_get_value(&st, "status");
        if (info.link_fresh && status) {
            const std::string s(status);
            if (s == "cleaning") {
                info.status_text = L"Cleaning";
                info.busy = true;
            } else if (s == "scanning") {
                info.status_text = L"Scanning";
                info.busy = true;
            }
        }
    }

    if (!info.installed) {
        info.status_text = L"Not installed";
        return info;
    }
    if (info.link_fresh) {
        if (info.busy && info.status_text.empty())
            info.status_text = L"Working";
        if (info.status_text.empty())
            info.status_text = L"Boost";
    } else {
        info.status_text = info.running ? L"Starting" : L"Open";
    }
    return info;
}

ActionResult cleaner_open()
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    CleanerInfo info = cleaner_detect();
    if (!info.installed)
        return { false, L"LightCleaner is not installed" };
    if (info.link_fresh && info.running) {
        if (send_cleaner_command("show_window", info))
            return { true, L"Showing LightCleaner" };
    }
    // Not running (or its state is stale): launch immediately instead of
    // writing a show_window command into a dead LightLink mailbox.
    ActionResult out;
    launch_cleaner_exe(info, out);
    return out;
}

ActionResult cleaner_boost()
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    CleanerInfo info = cleaner_detect();
    if (!info.installed)
        return { false, L"LightCleaner is not installed" };
    if (info.link_fresh && info.running) {
        if (send_cleaner_command("boost", info))
            return { true, L"Sent boost to LightCleaner" };
        return { false, L"Could not send boost command to LightCleaner" };
    }
    if (!info.running) {
        // Fall back to launching LightCleaner when it is not running.
        ActionResult out;
        if (launch_cleaner_exe(info, out))
            return { true, L"LightCleaner was not running; launched it" };
        return out;
    }
    return { false, L"LightCleaner is not linked (state is stale)" };
}

ActionResult cleaner_analyze()
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    CleanerInfo info = cleaner_detect();
    if (!info.installed)
        return { false, L"LightCleaner is not installed" };
    if (info.link_fresh && info.running) {
        if (send_cleaner_command("analyze", info))
            return { true, L"Sent analyze to LightCleaner" };
        return { false, L"Could not send analyze command to LightCleaner" };
    }
    if (!info.running) {
        ActionResult out;
        if (launch_cleaner_exe(info, out))
            return { true, L"LightCleaner was not running; launched it" };
        return out;
    }
    return { false, L"LightCleaner is not linked (state is stale)" };
}

ActionResult cleaner_show()
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    CleanerInfo info = cleaner_detect();
    if (!info.installed)
        return { false, L"LightCleaner is not installed" };
    if (info.link_fresh && info.running) {
        if (send_cleaner_command("show_window", info))
            return { true, L"Showing LightCleaner" };
    }
    // Running-but-stale or not running: launching reuses the single instance
    // and brings its window forward immediately (no waiting for a stale link).
    ActionResult out;
    launch_cleaner_exe(info, out);
    return out;
}

namespace platform {

bool publish_taskmgr_state(const TaskMgrLinkSummary& summary)
{
    if (ltm_dev_mode())
        return false;
    if (!lightlink_init(kLinkKeyTaskMgr))
        return false;
    LightLinkState st;
    lightlink_state_clear(&st);
    lightlink_state_set_int(&st, "cpu_percent", static_cast<long long>(summary.cpu_percent + 0.5));
    lightlink_state_set_int(&st, "mem_percent", static_cast<long long>(summary.mem_percent + 0.5));
    const std::string top = utf8_from_wide(summary.top_process);
    lightlink_state_set(&st, "top_process", top.c_str());
    lightlink_state_set_int(&st, "top_process_cpu",
                            static_cast<long long>(summary.top_process_cpu + 0.5));
    lightlink_state_set_int(&st, "uptime_ms", static_cast<long long>(summary.uptime_ms));
    lightlink_state_set_int(&st, "process_count", static_cast<long long>(summary.process_count));
    return lightlink_publish(kLinkKeyTaskMgr, &st) != 0;
}

} // namespace platform
