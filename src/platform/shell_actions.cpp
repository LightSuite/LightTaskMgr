#include "shell_actions.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include "file_lock.h"
#include "file_ops.h"
#include "process_actions.h"
#include "util.h"

namespace {

struct LockingPid {
    uint32_t pid = 0;
    std::wstring name;
};

// Scans each path and collects unique, non-protected locking processes.
void collect_locking(const std::vector<std::wstring>& paths, std::vector<LockingPid>& out,
                     std::wstring& first_scan_error)
{
    for (const std::wstring& path : paths) {
        const std::wstring display = core::file_lock_display_path(path);
        if (display.empty())
            continue;
        const FileLockScanResult scan = file_lock_scan(display, nullptr);
        if (!scan.ok || !scan.error.empty()) {
            if (first_scan_error.empty())
                first_scan_error = scan.error.empty() ? (L"Could not search: " + display) : scan.error;
            continue;
        }
        for (const core::FileLockEntry& e : scan.entries) {
            if (e.pid == 0 || e.pid == 4)
                continue;
            if (action_is_protected(e.pid, e.name))
                continue;
            const bool exists = std::any_of(out.begin(), out.end(),
                                            [&](const LockingPid& p) { return p.pid == e.pid; });
            if (!exists)
                out.push_back(LockingPid{ e.pid, e.name });
        }
    }
}

void terminate_pids(const std::vector<LockingPid>& pids, bool wait_exit, int& ended, int& failed,
                    std::wstring& first_error)
{
    ended = 0;
    failed = 0;
    std::vector<HANDLE> wait_handles;
    for (const LockingPid& p : pids) {
        const ActionResult res = action_terminate(p.pid, false, 0);
        if (res.ok) {
            ++ended;
            if (wait_exit) {
                HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, p.pid);
                if (h)
                    wait_handles.push_back(h);
            }
        } else {
            ++failed;
            if (first_error.empty())
                first_error = res.message.empty() ? (L"Could not end PID " + std::to_wstring(p.pid) + L".") : res.message;
        }
    }
    if (wait_exit && !wait_handles.empty()) {
        const ULONGLONG deadline = GetTickCount64() + 2000;
        for (HANDLE h : wait_handles) {
            const ULONGLONG now = GetTickCount64();
            const DWORD wait_ms = deadline > now ? static_cast<DWORD>(deadline - now) : 0;
            WaitForSingleObject(h, wait_ms);
            CloseHandle(h);
        }
        Sleep(150);
    }
}

} // namespace

ActionResult shell_action_kill(const std::vector<std::wstring>& paths)
{
    if (ltm_dev_mode())
        return { false, L"Blocked in DEV sandbox" };
    if (paths.empty())
        return { false, L"No paths selected." };

    std::vector<LockingPid> locking;
    std::wstring first_scan_error;
    collect_locking(paths, locking, first_scan_error);
    if (locking.empty()) {
        if (!first_scan_error.empty())
            return { false, first_scan_error };
        return { true, L"No locking processes to end." };
    }

    int ended = 0;
    int failed = 0;
    std::wstring first_error;
    terminate_pids(locking, false, ended, failed, first_error);
    if (failed > 0) {
        if (first_error.empty())
            first_error = L"Some locking processes could not be ended.";
        return { false, first_error };
    }
    return { true, L"Ended " + std::to_wstring(ended) +
                       (ended == 1 ? L" locking process." : L" locking processes.") };
}

ActionResult shell_action_delete(const std::vector<std::wstring>& paths)
{
    if (ltm_dev_mode())
        return { false, L"Blocked in DEV sandbox" };
    if (paths.empty())
        return { false, L"No paths selected." };

    std::vector<std::wstring> displays;
    for (const std::wstring& raw : paths) {
        const std::wstring shown = core::file_lock_display_path(raw);
        if (!shown.empty())
            displays.push_back(shown);
    }
    if (displays.empty())
        return { false, L"No valid paths selected." };

    std::vector<LockingPid> locking;
    std::wstring first_scan_error;
    collect_locking(displays, locking, first_scan_error);
    if (!locking.empty()) {
        int ended = 0;
        int failed = 0;
        std::wstring kill_error;
        terminate_pids(locking, true, ended, failed, kill_error);
        if (first_scan_error.empty() && failed > 0)
            first_scan_error = kill_error;
    }

    int deleted = 0;
    int failed_delete = 0;
    std::wstring first_delete_error;
    for (const std::wstring& path : displays) {
        ActionResult res = delete_to_recycle_bin(path);
        if (!res.ok) {
            Sleep(500);
            res = delete_to_recycle_bin(path);
        }
        if (res.ok) {
            ++deleted;
        } else {
            ++failed_delete;
            if (first_delete_error.empty())
                first_delete_error = res.message.empty() ? (L"Could not delete: " + path) : res.message;
        }
    }
    if (failed_delete > 0)
        return { false, first_delete_error.empty() ? L"Could not delete all items." : first_delete_error };
    if (!first_scan_error.empty() && deleted == 0)
        return { false, first_scan_error };
    if (deleted == 1)
        return { true, L"Deleted 1 item to the Recycle Bin." };
    return { true, L"Deleted " + std::to_wstring(deleted) + L" items to the Recycle Bin." };
}
