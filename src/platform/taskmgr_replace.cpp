#include "taskmgr_replace.h"

#include "util.h"

#include <cwctype>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

const wchar_t* const kIfeoTaskMgrKey =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\taskmgr.exe";
const wchar_t* const kDebuggerValue = L"Debugger";
const wchar_t* const kTaskManagerFlag = L"--task-manager";

std::wstring trim_ws(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

bool path_is_absolute(const std::wstring& p)
{
    if (p.size() >= 3 && std::iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/'))
        return true;
    return p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\'; // UNC
}

std::wstring build_debugger_value(const std::wstring& our_exe)
{
    return L"\"" + our_exe + L"\" " + kTaskManagerFlag;
}

bool read_debugger_value(HKEY key, bool& present, std::wstring& value, bool& bad_type)
{
    present = false;
    bad_type = false;
    value.clear();
    DWORD type = 0;
    DWORD size = 0;
    LONG r = RegQueryValueExW(key, kDebuggerValue, nullptr, &type, nullptr, &size);
    if (r != ERROR_SUCCESS)
        return r == ERROR_FILE_NOT_FOUND;
    present = true;
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        bad_type = true;
        return true;
    }
    if (size > 64 * 1024) {
        bad_type = true;
        return true;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, L'\0');
    DWORD got = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
    if (RegQueryValueExW(key, kDebuggerValue, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &got) !=
        ERROR_SUCCESS) {
        bad_type = true;
        return false;
    }
    std::wstring s(buf.data());
    while (!s.empty() && s.back() == L'\0')
        s.pop_back();
    value = s;
    return true;
}

} // namespace

bool taskmgr_replace_value_is_ours(const std::wstring& value, const std::wstring& our_exe)
{
    if (our_exe.empty() || !path_is_absolute(our_exe))
        return false;
    const std::wstring v = trim_ws(value);
    if (v.size() < 2 || v.front() != L'"')
        return false;
    const size_t close = v.find(L'"', 1);
    if (close == std::wstring::npos)
        return false;
    const std::wstring exe = v.substr(1, close - 1);
    if (!path_is_absolute(exe) || _wcsicmp(exe.c_str(), our_exe.c_str()) != 0)
        return false;
    const std::wstring rest = trim_ws(v.substr(close + 1));
    return _wcsicmp(rest.c_str(), kTaskManagerFlag) == 0;
}

TaskMgrReplaceInfo taskmgr_replace_query(const std::wstring& our_exe)
{
    TaskMgrReplaceInfo info;
    HKEY key = nullptr;
    const LONG open = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, 0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (open == ERROR_FILE_NOT_FOUND || open == ERROR_PATH_NOT_FOUND) {
        info.state = TaskMgrReplaceState::Disabled;
        return info;
    }
    if (open != ERROR_SUCCESS) {
        info.state = TaskMgrReplaceState::Error;
        info.detail =
            L"Could not read the Task Manager entry: " + format_win_error(static_cast<DWORD>(open));
        return info;
    }

    bool conflict = false;
    std::wstring conflict_detail;

    // Subkeys or a UseFilter value mean another tool manages taskmgr.exe here.
    DWORD subkeys = 0, values = 0;
    if (RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr,
                         nullptr, nullptr, nullptr) == ERROR_SUCCESS &&
        subkeys > 0) {
        conflict = true;
        conflict_detail =
            L"Another tool manages taskmgr.exe through Image File Execution Options subkeys.";
    }
    if (!conflict) {
        DWORD type = 0;
        DWORD size = 0;
        if (RegQueryValueExW(key, L"UseFilter", nullptr, &type, nullptr, &size) == ERROR_SUCCESS) {
            conflict = true;
            conflict_detail =
                L"taskmgr.exe has an Image File Execution Options filter configured by another tool.";
        }
    }

    bool present = false, bad_type = false;
    std::wstring value;
    const bool read_ok = read_debugger_value(key, present, value, bad_type);
    RegCloseKey(key);
    info.debugger_value = value;

    if (bad_type) {
        info.state = TaskMgrReplaceState::Conflict;
        info.detail = L"The taskmgr.exe Debugger value has an unexpected type set by another tool.";
        return info;
    }
    if (conflict) {
        info.state = TaskMgrReplaceState::Conflict;
        info.detail = conflict_detail;
        return info;
    }
    if (!read_ok) {
        info.state = TaskMgrReplaceState::Error;
        info.detail = L"Could not read the Task Manager Debugger value.";
        return info;
    }
    if (!present) {
        info.state = TaskMgrReplaceState::Disabled;
        return info;
    }
    if (taskmgr_replace_value_is_ours(value, our_exe)) {
        info.state = TaskMgrReplaceState::Enabled;
        info.detail = L"Task Manager opens LightTaskMgr.";
        return info;
    }
    info.state = TaskMgrReplaceState::Conflict;
    if (value.empty())
        info.detail =
            L"The taskmgr.exe Image File Execution Options key has an empty Debugger value set by another tool.";
    else
        info.detail = L"Another app currently redirects Task Manager: " + value;
    return info;
}

ActionResult taskmgr_replace_enable(const std::wstring& our_exe)
{
    ActionResult res;
    if (ltm_dev_mode()) {
        res.message = L"Blocked in DEV sandbox";
        return res;
    }
    if (our_exe.empty() || !path_is_absolute(our_exe)) {
        res.message = L"LightTaskMgr could not resolve its executable path.";
        return res;
    }
    const TaskMgrReplaceInfo cur = taskmgr_replace_query(our_exe);
    if (cur.state == TaskMgrReplaceState::Enabled) {
        res.ok = true;
        res.message = L"already enabled";
        return res;
    }
    if (cur.state == TaskMgrReplaceState::Conflict) {
        res.message = cur.detail.empty() ? L"Another app owns the Task Manager entry." : cur.detail;
        return res;
    }

    HKEY key = nullptr;
    DWORD disposition = 0;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, 0, nullptr, 0,
                             KEY_READ | KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, &disposition);
    if (r != ERROR_SUCCESS) {
        res.message = (r == ERROR_ACCESS_DENIED)
                          ? L"Administrator rights are required to change the Task Manager entry."
                          : L"Could not open the Task Manager entry: " +
                                format_win_error(static_cast<DWORD>(r));
        return res;
    }
    const std::wstring wanted = build_debugger_value(our_exe);
    const DWORD bytes = static_cast<DWORD>((wanted.size() + 1) * sizeof(wchar_t));
    r = RegSetValueExW(key, kDebuggerValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(wanted.c_str()), bytes);
    if (r == ERROR_SUCCESS)
        r = RegFlushKey(key);
    RegCloseKey(key);

    const TaskMgrReplaceInfo after = taskmgr_replace_query(our_exe);
    const bool verified = r == ERROR_SUCCESS && after.state == TaskMgrReplaceState::Enabled &&
                          _wcsicmp(after.debugger_value.c_str(), wanted.c_str()) == 0;
    if (!verified) {
        // Roll back only our own value/key.
        if (after.state == TaskMgrReplaceState::Enabled ||
            (after.state == TaskMgrReplaceState::Conflict &&
             taskmgr_replace_value_is_ours(after.debugger_value, our_exe))) {
            HKEY k2 = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &k2) ==
                ERROR_SUCCESS) {
                RegDeleteValueW(k2, kDebuggerValue);
                RegFlushKey(k2);
                RegCloseKey(k2);
            }
        }
        if (disposition == REG_CREATED_NEW_KEY) {
            HKEY k3 = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, 0, KEY_READ | KEY_WOW64_64KEY, &k3) ==
                ERROR_SUCCESS) {
                DWORD subkeys = 0, values = 0;
                const bool empty =
                    RegQueryInfoKeyW(k3, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values,
                                     nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS &&
                    subkeys == 0 && values == 0;
                RegCloseKey(k3);
                if (empty)
                    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, KEY_WOW64_64KEY, 0);
            }
        }
        res.ok = false;
        if (r != ERROR_SUCCESS) {
            res.message = (r == ERROR_ACCESS_DENIED)
                              ? L"Administrator rights are required to change the Task Manager entry."
                              : L"Could not write the Task Manager entry: " +
                                    format_win_error(static_cast<DWORD>(r));
        } else {
            res.message = L"The Task Manager entry could not be verified after writing.";
        }
        return res;
    }
    res.ok = true;
    res.message = L"Task Manager opens LightTaskMgr.";
    return res;
}

ActionResult taskmgr_replace_disable(const std::wstring& our_exe)
{
    ActionResult res;
    if (ltm_dev_mode()) {
        res.message = L"Blocked in DEV sandbox";
        return res;
    }
    const TaskMgrReplaceInfo cur = taskmgr_replace_query(our_exe);
    if (cur.state == TaskMgrReplaceState::Disabled) {
        res.ok = true;
        res.message = L"Task Manager still opens Windows Task Manager.";
        return res;
    }
    if (cur.state == TaskMgrReplaceState::Conflict) {
        res.message = cur.detail.empty() ? L"Another app owns the Task Manager entry." : cur.detail;
        return res;
    }
    if (cur.state == TaskMgrReplaceState::Error) {
        res.message = cur.detail.empty() ? L"Could not read the Task Manager entry." : cur.detail;
        return res;
    }
    if (!taskmgr_replace_value_is_ours(cur.debugger_value, our_exe)) {
        res.message = L"Another app owns the Task Manager entry.";
        return res;
    }

    HKEY key = nullptr;
    LONG r = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key);
    if (r != ERROR_SUCCESS) {
        res.message = (r == ERROR_ACCESS_DENIED)
                          ? L"Administrator rights are required to change the Task Manager entry."
                          : L"Could not open the Task Manager entry: " +
                                format_win_error(static_cast<DWORD>(r));
        return res;
    }
    r = RegDeleteValueW(key, kDebuggerValue);
    if (r == ERROR_SUCCESS)
        r = RegFlushKey(key);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS) {
        res.message = (r == ERROR_ACCESS_DENIED)
                          ? L"Administrator rights are required to change the Task Manager entry."
                          : L"Could not remove the Task Manager entry: " +
                                format_win_error(static_cast<DWORD>(r));
        return res;
    }

    const TaskMgrReplaceInfo after = taskmgr_replace_query(our_exe);
    if (after.state == TaskMgrReplaceState::Enabled ||
        taskmgr_replace_value_is_ours(after.debugger_value, our_exe)) {
        res.message = L"The Task Manager entry could not be removed.";
        return res;
    }

    // Tidy up: drop the taskmgr.exe key only when it has no values or subkeys left.
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, 0, KEY_READ | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS) {
        DWORD subkeys = 0, values = 0;
        const bool empty = RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr,
                                            nullptr, nullptr, nullptr) == ERROR_SUCCESS &&
                           subkeys == 0 && values == 0;
        RegCloseKey(k);
        if (empty)
            RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrKey, KEY_WOW64_64KEY, 0);
    }
    res.ok = true;
    res.message = L"Task Manager still opens Windows Task Manager.";
    return res;
}
