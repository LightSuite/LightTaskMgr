#include "process_actions.h"

#include "storage.h"
#include "util.h"

#include <algorithm>
#include <cwctype>
#include <string>
#include <tlhelp32.h>
#include <vector>
#include <wct.h>
#include <winternl.h>
#include <psapi.h>

#define DBGHELP_TRANSLATE_TCHAR
#include <dbghelp.h>
#include <shellapi.h>

extern "C" {
NTSTATUS NTAPI NtSuspendProcess(HANDLE process);
NTSTATUS NTAPI NtResumeProcess(HANDLE process);
}

namespace {

constexpr wchar_t kDevBlocked[] = L"Blocked in DEV sandbox";

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

bool is_protected_name(const std::wstring& raw_name)
{
    std::wstring n = lower_copy(raw_name);
    if (n.empty())
        return false;
    const size_t slash = n.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        n = n.substr(slash + 1);
    static const wchar_t* const names[] = {
        L"system", L"system idle process", L"idle", L"registry", L"memory compression",
        L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe",
        L"smss.exe", L"dwm.exe", L"fontdrvhost.exe"
    };
    for (const wchar_t* protected_name : names) {
        if (n == protected_name)
            return true;
    }
    return false;
}

std::wstring process_name_from_handle(HANDLE h)
{
    if (!h)
        return std::wstring();
    wchar_t buf[1024] = {};
    DWORD size = 1024;
    std::wstring result;
    if (QueryFullProcessImageNameW(h, 0, buf, &size)) {
        result = buf;
        const size_t slash = result.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            result = result.substr(slash + 1);
    }
    return result;
}

std::wstring query_process_name(uint32_t pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return std::wstring();
    const std::wstring result = process_name_from_handle(h);
    CloseHandle(h);
    return result;
}

uint64_t process_creation_time_ms(HANDLE h)
{
    if (!h)
        return 0;
    FILETIME create{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(h, &create, &exit, &kernel, &user))
        return 0;
    ULARGE_INTEGER li{};
    li.LowPart = create.dwLowDateTime;
    li.HighPart = create.dwHighDateTime;
    const uint64_t epoch = 116444736000000000ULL; // 1970-01-01 in FILETIME ticks
    if (li.QuadPart < epoch)
        return 0;
    return (li.QuadPart - epoch) / 10000ULL;
}

bool check_handle_identity(HANDLE h, uint64_t expected_start_ms, ActionResult& out)
{
    if (expected_start_ms == 0)
        return true;
    const uint64_t actual = process_creation_time_ms(h);
    if (actual == 0 || actual != expected_start_ms) {
        out = { false, L"Process exited or changed." };
        return false;
    }
    return true;
}

HANDLE open_checked(uint32_t pid, DWORD access, uint64_t expected_start_ms, ActionResult& out)
{
    HANDLE h = OpenProcess(access | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) {
        if (expected_start_ms != 0)
            out = { false, L"Process exited or changed." };
        else
            out = { false, L"Could not open process: " + format_win_error(GetLastError()) };
        return nullptr;
    }
    if (!check_handle_identity(h, expected_start_ms, out)) {
        CloseHandle(h);
        return nullptr;
    }
    return h;
}

bool mutation_guard(uint32_t pid, uint64_t expected_start_ms, ActionResult& out)
{
    if (ltm_dev_mode()) {
        out = { false, kDevBlocked };
        return false;
    }
    if (pid == 0 || pid == 4) {
        out = { false, L"Protected system process" };
        return false;
    }
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) {
        if (expected_start_ms != 0) {
            out = { false, L"Process exited or changed." };
            return false;
        }
        return true;
    }
    const std::wstring name = process_name_from_handle(h);
    if (!name.empty() && is_protected_name(name)) {
        CloseHandle(h);
        out = { false, L"Protected system process" };
        return false;
    }
    const bool identity_ok = check_handle_identity(h, expected_start_ms, out);
    CloseHandle(h);
    return identity_ok;
}

ActionResult ok_msg(const std::wstring& message)
{
    return { true, message };
}

ActionResult err_msg(const std::wstring& message)
{
    return { false, message };
}

std::wstring default_dump_name(const std::wstring& proc_name, uint32_t pid)
{
    std::wstring safe;
    for (wchar_t c : proc_name) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
            c == L'-' || c == L'_')
            safe.push_back(c);
        else if (c == L'.')
            safe.push_back(L'_');
    }
    if (safe.empty())
        safe = L"process";
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32] = {};
    swprintf(stamp, 32, L"%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond);
    return std::wstring(L"LightTaskMgr-") + safe + L"-" + std::to_wstring(pid) + L"-" + stamp +
           L".dmp";
}

std::vector<uint32_t> collect_descendants(uint32_t root_pid)
{
    std::vector<uint32_t> result;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return result;
    struct ProcEntry {
        uint32_t pid;
        uint32_t ppid;
    };
    std::vector<ProcEntry> all;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            all.push_back({ pe.th32ProcessID, pe.th32ParentProcessID });
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    // BFS from root, then reverse so children are terminated before parents.
    std::vector<uint32_t> queue;
    queue.push_back(root_pid);
    for (size_t i = 0; i < queue.size(); ++i) {
        const uint32_t parent = queue[i];
        for (const ProcEntry& e : all) {
            if (e.ppid != parent || e.pid == parent || e.pid == 0)
                continue;
            if (e.pid == root_pid)
                continue;
            if (std::find(queue.begin(), queue.end(), e.pid) != queue.end())
                continue;
            queue.push_back(e.pid);
        }
    }
    for (size_t i = 1; i < queue.size(); ++i)
        result.push_back(queue[i]);
    std::reverse(result.begin(), result.end());
    return result;
}

void split_command_line(const std::wstring& command, std::wstring& exe, std::wstring& params)
{
    exe.clear();
    params.clear();
    const std::wstring cmd = trim_copy(command);
    if (cmd.empty())
        return;
    if (cmd[0] == L'"') {
        const size_t end = cmd.find(L'"', 1);
        if (end != std::wstring::npos) {
            exe = cmd.substr(1, end - 1);
            params = trim_copy(cmd.substr(end + 1));
            return;
        }
        exe = cmd.substr(1);
        return;
    }
    // Prefer a path ending at ".exe" (handles unquoted paths with spaces).
    const std::wstring low = lower_copy(cmd);
    size_t search = 0;
    size_t exe_end = std::wstring::npos;
    while (true) {
        const size_t p = low.find(L".exe", search);
        if (p == std::wstring::npos)
            break;
        const size_t after = p + 4;
        if (after == cmd.size() || cmd[after] == L' ' || cmd[after] == L'\t') {
            exe_end = after;
            break;
        }
        search = after;
    }
    if (exe_end != std::wstring::npos) {
        exe = cmd.substr(0, exe_end);
        params = trim_copy(cmd.substr(exe_end));
        return;
    }
    const size_t sp = cmd.find_first_of(L" \t");
    if (sp == std::wstring::npos) {
        exe = cmd;
    } else {
        exe = cmd.substr(0, sp);
        params = trim_copy(cmd.substr(sp));
    }
}

const wchar_t* wait_node_type_label(WCT_OBJECT_TYPE type)
{
    switch (type) {
    case WctCriticalSectionType: return L"critical section";
    case WctSendMessageType: return L"SendMessage";
    case WctMutexType: return L"mutex";
    case WctAlpcType: return L"ALPC";
    case WctComType: return L"COM";
    case WctThreadWaitType: return L"thread wait";
    case WctProcessWaitType: return L"process wait";
    case WctThreadType: return L"thread";
    case WctComActivationType: return L"COM activation";
    default: return L"object";
    }
}

} // namespace

bool action_is_dev_blocked()
{
    return ltm_dev_mode();
}

bool action_is_protected(uint32_t pid, const std::wstring& name)
{
    if (pid == 0 || pid == 4)
        return true;
    return is_protected_name(name);
}

ActionResult action_terminate(uint32_t pid, bool tree, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;

    if (!tree) {
        HANDLE h = open_checked(pid, PROCESS_TERMINATE, expected_start_ms, fail);
        if (!h)
            return fail;
        const std::wstring name = process_name_from_handle(h);
        const BOOL ok = TerminateProcess(h, 1);
        const DWORD err = ok ? 0 : GetLastError();
        CloseHandle(h);
        if (!ok)
            return err_msg(L"Could not end process: " + format_win_error(err));
        std::wstring label = name.empty() ? std::wstring(L"process") : name;
        return ok_msg(L"Ended " + label + L" (PID " + std::to_wstring(pid) + L")");
    }

    // Open and identity-check the root before walking children so a reused PID
    // is rejected even if the process exits while the tree is collected.
    HANDLE root = open_checked(pid, PROCESS_TERMINATE, expected_start_ms, fail);
    if (!root)
        return fail;
    const std::vector<uint32_t> descendants = collect_descendants(pid);
    uint32_t ended = 0;
    uint32_t failed = 0;
    std::wstring first_error;
    for (uint32_t child : descendants) {
        if (action_is_protected(child, query_process_name(child)))
            continue;
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, child);
        if (!h) {
            ++failed;
            if (first_error.empty())
                first_error = format_win_error(GetLastError());
            continue;
        }
        if (TerminateProcess(h, 1))
            ++ended;
        else {
            ++failed;
            if (first_error.empty())
                first_error = format_win_error(GetLastError());
        }
        CloseHandle(h);
    }
    const BOOL ok = TerminateProcess(root, 1);
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(root);
    if (!ok)
        return err_msg(L"Could not end process: " + format_win_error(err));
    ++ended;
    std::wstring msg = L"Ended " + std::to_wstring(ended) + L" process(es)";
    if (failed > 0)
        msg += L" (" + std::to_wstring(failed) + L" failed: " + first_error + L")";
    return ok_msg(msg);
}

ActionResult action_suspend(uint32_t pid, bool suspend, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;
    HANDLE h = open_checked(pid, PROCESS_SUSPEND_RESUME, expected_start_ms, fail);
    if (!h)
        return fail;
    const NTSTATUS status = suspend ? NtSuspendProcess(h) : NtResumeProcess(h);
    CloseHandle(h);
    if (status < 0)
        return err_msg(std::wstring(suspend ? L"Could not suspend process" : L"Could not resume process") +
                       L" (NTSTATUS 0x" + [&] {
                           wchar_t buf[16] = {};
                           swprintf(buf, 16, L"%08lX", static_cast<unsigned long>(status));
                           return std::wstring(buf);
                       }() + L")");
    return ok_msg(std::wstring(suspend ? L"Suspended" : L"Resumed") + L" PID " +
                  std::to_wstring(pid));
}

ActionResult action_set_priority(uint32_t pid, uint32_t priority_class, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;
    switch (priority_class) {
    case IDLE_PRIORITY_CLASS:
    case BELOW_NORMAL_PRIORITY_CLASS:
    case NORMAL_PRIORITY_CLASS:
    case ABOVE_NORMAL_PRIORITY_CLASS:
    case HIGH_PRIORITY_CLASS:
    case REALTIME_PRIORITY_CLASS:
        break;
    default:
        return err_msg(L"Unsupported priority class");
    }
    HANDLE h = open_checked(pid, PROCESS_SET_INFORMATION, expected_start_ms, fail);
    if (!h)
        return fail;
    const BOOL ok = SetPriorityClass(h, priority_class);
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok)
        return err_msg(L"Could not set priority: " + format_win_error(err));
    const wchar_t* label = L"Normal";
    switch (priority_class) {
    case IDLE_PRIORITY_CLASS: label = L"Idle"; break;
    case BELOW_NORMAL_PRIORITY_CLASS: label = L"Below normal"; break;
    case NORMAL_PRIORITY_CLASS: label = L"Normal"; break;
    case ABOVE_NORMAL_PRIORITY_CLASS: label = L"Above normal"; break;
    case HIGH_PRIORITY_CLASS: label = L"High"; break;
    case REALTIME_PRIORITY_CLASS: label = L"Realtime"; break;
    default: break;
    }
    return ok_msg(std::wstring(L"Priority set to ") + label);
}

ActionResult action_set_efficiency(uint32_t pid, bool enable, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;
    HANDLE h = open_checked(pid, PROCESS_SET_INFORMATION, expected_start_ms, fail);
    if (!h)
        return fail;
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = enable ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0UL;
    const BOOL ok = SetProcessInformation(h, ProcessPowerThrottling, &pt, sizeof(pt));
    const DWORD err = ok ? 0 : GetLastError();
    if (ok) {
        // EcoQoS pairs execution-speed throttling with Idle priority; clearing
        // it restores Normal priority (matching Windows Task Manager).
        SetPriorityClass(h, enable ? IDLE_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
    }
    CloseHandle(h);
    if (!ok)
        return err_msg(L"Could not set efficiency mode: " + format_win_error(err));
    return ok_msg(enable ? L"Efficiency mode enabled" : L"Efficiency mode disabled");
}

ActionResult action_create_dump(uint32_t pid, const std::wstring& out_path, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;

    std::wstring target = trim_copy(out_path);
    if (target.empty()) {
        const std::wstring dir = storage_root() + L"\\dumps";
        if (!ensure_directory(dir))
            return err_msg(L"Could not create dumps directory: " + dir);
        target = dir + L"\\" + default_dump_name(query_process_name(pid), pid);
    }

    HANDLE h = open_checked(pid, PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, expected_start_ms, fail);
    if (!h)
        return fail;
    HANDLE file = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        CloseHandle(h);
        return err_msg(L"Could not create dump file: " + format_win_error(err));
    }
    const BOOL ok = MiniDumpWriteDump(h, pid, file, MiniDumpWithDataSegs, nullptr, nullptr, nullptr);
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(file);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(target.c_str());
        return err_msg(L"Could not create dump: " + format_win_error(err));
    }
    return ok_msg(L"Saved dump to " + target);
}

ActionResult action_open_location(const std::wstring& path)
{
    const std::wstring p = trim_copy(path);
    if (p.empty())
        return err_msg(L"No file location available");
    if (!file_or_dir_exists(p))
        return err_msg(L"Path not found: " + p);
    if (path_is_directory(p)) {
        const HINSTANCE r = ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + p + L"\"").c_str(),
                                          nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(r) <= 32)
            return err_msg(L"Could not open folder: " + format_win_error(static_cast<DWORD>(reinterpret_cast<INT_PTR>(r))));
        return ok_msg(L"Opened " + p);
    }
    const std::wstring args = L"/select,\"" + p + L"\"";
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr,
                                      SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32)
        return err_msg(L"Could not open file location: " +
                       format_win_error(static_cast<DWORD>(reinterpret_cast<INT_PTR>(r))));
    return ok_msg(L"Opened location of " + p);
}

ActionResult action_open_properties(const std::wstring& path)
{
    const std::wstring p = trim_copy(path);
    if (p.empty())
        return err_msg(L"No file path available");
    if (!file_or_dir_exists(p))
        return err_msg(L"Path not found: " + p);
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_INVOKEIDLIST;
    sei.lpVerb = L"properties";
    sei.lpFile = p.c_str();
    sei.nShow = SW_SHOW;
    if (!ShellExecuteExW(&sei))
        return err_msg(L"Could not open properties: " + format_win_error(GetLastError()));
    return ok_msg(L"Opened properties for " + p);
}

ActionResult action_run_task(const std::wstring& command, bool elevate)
{
    if (ltm_dev_mode())
        return { false, kDevBlocked };
    const std::wstring cmd = trim_copy(command);
    if (cmd.empty())
        return err_msg(L"Enter a program or command to run");

    if (elevate) {
        std::wstring exe, params;
        split_command_line(cmd, exe, params);
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        sei.lpVerb = L"runas";
        sei.lpFile = exe.c_str();
        sei.lpParameters = params.empty() ? nullptr : params.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei)) {
            const DWORD err = GetLastError();
            if (err == ERROR_CANCELLED)
                return err_msg(L"Elevation was cancelled");
            return err_msg(L"Could not run task: " + format_win_error(err));
        }
        if (sei.hProcess)
            CloseHandle(sei.hProcess);
        return ok_msg(L"Started (elevated): " + cmd);
    }

    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                        &pi))
        return err_msg(L"Could not run task: " + format_win_error(GetLastError()));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ok_msg(L"Started: " + cmd);
}

ActionResult action_analyze_wait_chain(uint32_t pid, uint64_t expected_start_ms)
{
    if (pid == 0)
        return err_msg(L"No process selected");
    if (expected_start_ms != 0) {
        ActionResult fail;
        HANDLE h = open_checked(pid, 0, expected_start_ms, fail);
        if (!h)
            return fail;
        CloseHandle(h);
    }

    // Collect thread ids of the target process.
    std::vector<DWORD> tids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        if (Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID == pid)
                    tids.push_back(te.th32ThreadID);
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
    }
    if (tids.empty())
        return err_msg(L"Process has no running threads");

    HWCT session = OpenThreadWaitChainSession(0, nullptr);
    if (!session)
        return err_msg(L"Could not open wait chain session: " + format_win_error(GetLastError()));

    std::wstring details;
    int blocked = 0;
    bool cycle = false;
    size_t examined = 0;
    for (DWORD tid : tids) {
        if (examined >= 16)
            break;
        ++examined;
        WAITCHAIN_NODE_INFO nodes[16] = {};
        DWORD count = 16;
        BOOL is_cycle = FALSE;
        // Flags 0 = synchronous wait chain query.
        if (!GetThreadWaitChain(session, 0, 0, tid, &count, nodes, &is_cycle)) {
            continue;
        }
        if (is_cycle)
            cycle = true;
        // Node 0 describes the thread being inspected; remaining nodes describe
        // what it is blocked on.
        for (DWORD i = 0; i < count && i < 16; ++i) {
            const WAITCHAIN_NODE_INFO& n = nodes[i];
            if (n.ObjectType == WctThreadType) {
                if (n.ObjectStatus == WctStatusBlocked || n.ObjectStatus == WctStatusRunning) {
                    if (n.ObjectStatus == WctStatusBlocked)
                        ++blocked;
                }
                continue;
            }
            if (n.ObjectStatus == WctStatusBlocked || n.ObjectStatus == WctStatusOwned ||
                n.ObjectStatus == WctStatusAbandoned) {
                ++blocked;
                if (!details.empty())
                    details += L"; ";
                details += L"thread " + std::to_wstring(tid) + L" waits on " +
                           wait_node_type_label(n.ObjectType);
                if (n.ObjectType != WctThreadWaitType && n.ObjectType != WctProcessWaitType) {
                    const std::wstring obj_name = n.LockObject.ObjectName;
                    if (!obj_name.empty())
                        details += L" \"" + obj_name + L"\"";
                }
            }
        }
        if (blocked > 0)
            break;
    }
    CloseThreadWaitChainSession(session);

    if (blocked == 0 && !cycle)
        return ok_msg(std::wstring(L"No wait chain (no blocking waits found for PID ") +
                      std::to_wstring(pid) + L")");
    std::wstring msg;
    if (cycle)
        msg += L"Wait chain cycle detected: ";
    else
        msg += L"Wait chain: ";
    msg += details.empty() ? (L"PID " + std::to_wstring(pid)) : details;
    return ok_msg(msg);
}

ActionResult action_restart_process(uint32_t pid, const std::wstring& path, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;
    const std::wstring exe = trim_copy(path);
    if (exe.empty())
        return err_msg(L"This process has no accessible executable path to restart.");
    HANDLE h = open_checked(pid, PROCESS_TERMINATE | SYNCHRONIZE, expected_start_ms, fail);
    if (!h)
        return fail;
    const std::wstring name = process_name_from_handle(h);
    TerminateProcess(h, 1);
    WaitForSingleObject(h, 2000);
    const DWORD term_err = GetLastError();
    CloseHandle(h);
    (void)term_err;
    std::wstring workdir;
    const size_t slash = exe.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        workdir = exe.substr(0, slash);
    std::wstring cmdline = L"\"" + exe + L"\"";
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                        workdir.empty() ? nullptr : workdir.c_str(), &si, &pi);
    const DWORD start_err = started ? 0 : GetLastError();
    if (started) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    const std::wstring label = name.empty() ? exe : name;
    if (!started)
        return err_msg(L"Stopped " + label + L" but could not restart it: " + format_win_error(start_err));
    return ok_msg(L"Restarted " + label);
}

ActionResult action_bring_to_front(uint32_t pid, uint64_t expected_start_ms)
{
    if (pid == 0)
        return err_msg(L"No process selected");
    if (expected_start_ms != 0) {
        ActionResult fail;
        HANDLE h = open_checked(pid, 0, expected_start_ms, fail);
        if (!h)
            return fail;
        CloseHandle(h);
    }
    struct FindData {
        DWORD pid = 0;
        HWND best = nullptr;
        int best_area = -1;
    } data;
    data.pid = pid;
    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            FindData* d = reinterpret_cast<FindData*>(lp);
            DWORD wpid = 0;
            GetWindowThreadProcessId(hwnd, &wpid);
            if (wpid != d->pid || !IsWindowVisible(hwnd))
                return TRUE;
            RECT rc{};
            if (!GetWindowRect(hwnd, &rc))
                return TRUE;
            const int w = rc.right - rc.left, h = rc.bottom - rc.top;
            if (w <= 0 || h <= 0)
                return TRUE;
            if (GetWindow(hwnd, GW_OWNER) != nullptr)
                return TRUE;
            const int area = w * h;
            if (area > d->best_area) {
                d->best_area = area;
                d->best = hwnd;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&data));
    if (!data.best)
        return err_msg(L"This process has no visible window to bring to the front.");
    if (IsIconic(data.best))
        ShowWindow(data.best, SW_RESTORE);
    else
        ShowWindow(data.best, SW_SHOW);
    SetForegroundWindow(data.best);
    return ok_msg(L"Brought the window of PID " + std::to_wstring(pid) + L" to the front.");
}

ActionResult action_set_affinity(uint32_t pid, uint64_t affinity_mask, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;
    if (affinity_mask == 0)
        return err_msg(L"CPU affinity mask cannot be empty");
    HANDLE h = open_checked(pid, PROCESS_SET_INFORMATION, expected_start_ms, fail);
    if (!h)
        return fail;
    const BOOL ok = SetProcessAffinityMask(h, static_cast<DWORD_PTR>(affinity_mask));
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok)
        return err_msg(L"Could not set CPU affinity: " + format_win_error(err));
    return ok_msg(L"CPU affinity updated");
}

ActionResult action_smart_trim(uint32_t pid, uint64_t expected_start_ms)
{
    ActionResult fail;
    if (!mutation_guard(pid, expected_start_ms, fail))
        return fail;
    HANDLE h = open_checked(pid, PROCESS_QUERY_INFORMATION | PROCESS_SET_QUOTA, expected_start_ms, fail);
    if (!h)
        return fail;
    const BOOL ok = EmptyWorkingSet(h);
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok)
        return err_msg(L"Could not trim working set: " + format_win_error(err));
    return ok_msg(L"Trimmed working set");
}
