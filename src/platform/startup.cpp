#include "startup.h"

#include "util.h"

#include <algorithm>
#include <cwctype>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <vector>

namespace {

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

std::wstring path_basename(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring strip_quotes(const std::wstring& s)
{
    std::wstring t = trim_copy(s);
    if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"')
        t = t.substr(1, t.size() - 2);
    return t;
}

std::wstring expand_env(const std::wstring& input)
{
    if (input.empty())
        return input;
    const DWORD need = ExpandEnvironmentStringsW(input.c_str(), nullptr, 0);
    if (need == 0)
        return input;
    std::wstring out(need, L'\0');
    const DWORD n = ExpandEnvironmentStringsW(input.c_str(), &out[0], need);
    if (n == 0 || n > need)
        return input;
    out.resize(n > 0 ? n - 1 : 0);
    return out;
}

std::wstring version_company(const std::wstring& path)
{
    if (path.empty())
        return std::wstring();
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (size == 0)
        return std::wstring();
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return std::wstring();
    struct LangCp {
        WORD language;
        WORD codepage;
    };
    LangCp* trans = nullptr;
    UINT trans_len = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                        reinterpret_cast<void**>(&trans), &trans_len) ||
        trans_len < sizeof(LangCp) || !trans)
        return std::wstring();
    wchar_t query[128] = {};
    swprintf(query, 128, L"\\StringFileInfo\\%04x%04x\\CompanyName", trans[0].language,
             trans[0].codepage);
    wchar_t* value = nullptr;
    UINT value_len = 0;
    if (VerQueryValueW(data.data(), query, reinterpret_cast<void**>(&value), &value_len) &&
        value && value_len > 0) {
        std::wstring company(value, value_len);
        while (!company.empty() && company.back() == L'\0')
            company.pop_back();
        return trim_copy(company);
    }
    return std::wstring();
}

bool is_protected_reg_view_error(LSTATUS st)
{
    return st == ERROR_INVALID_PARAMETER || st == ERROR_CALL_NOT_IMPLEMENTED;
}

struct RegLocation {
    HKEY root;
    const wchar_t* subkey;
    REGSAM view;
    const wchar_t* location;
    const wchar_t* approval_sub;
    StartupScope scope;
};

const RegLocation kRegLocations[] = {
    {HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_64KEY,
     L"HKCU Run", L"Run", StartupScope::User},
    {HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_64KEY,
     L"HKLM Run", L"Run", StartupScope::Machine},
    {HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_32KEY,
     L"HKLM Run (32-bit)", L"Run32", StartupScope::Machine},
};

const wchar_t* kApprovedBase =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";

// First byte of the 12-byte StartupApproved blob: even = enabled, odd = disabled.
bool read_approval_enabled(const wchar_t* approval_sub, const std::wstring& value_name)
{
    if (!approval_sub || value_name.empty())
        return true;
    const std::wstring key = std::wstring(kApprovedBase) + approval_sub;
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS)
        return true;
    DWORD type = 0;
    BYTE data[64] = {};
    DWORD size = sizeof(data);
    const LSTATUS st = RegQueryValueExW(h, value_name.c_str(), nullptr, &type, data, &size);
    RegCloseKey(h);
    if (st != ERROR_SUCCESS || (type != REG_BINARY && type != REG_NONE) || size < 1)
        return true;
    return (data[0] & 1u) == 0;
}

void enumerate_run_key(const RegLocation& loc, std::vector<StartupEntry>& entries,
                       std::vector<std::wstring>& seen)
{
    HKEY h = nullptr;
    LSTATUS st = RegOpenKeyExW(loc.root, loc.subkey, 0, KEY_READ | loc.view, &h);
    if (st != ERROR_SUCCESS && is_protected_reg_view_error(st))
        st = RegOpenKeyExW(loc.root, loc.subkey, 0, KEY_READ, &h);
    if (st != ERROR_SUCCESS || !h)
        return;

    for (DWORD index = 0; index < 4096; ++index) {
        wchar_t name_buf[1024] = {};
        DWORD name_len = 1024;
        DWORD type = 0;
        BYTE data_buf[8192] = {};
        DWORD data_len = sizeof(data_buf);
        const LSTATUS es = RegEnumValueW(h, index, name_buf, &name_len, nullptr, &type, data_buf,
                                         &data_len);
        if (es == ERROR_NO_MORE_ITEMS)
            break;
        if (es != ERROR_SUCCESS)
            continue;
        if (name_len == 0)
            continue;
        if (type != REG_SZ && type != REG_EXPAND_SZ)
            continue;
        std::wstring command(reinterpret_cast<const wchar_t*>(data_buf),
                             data_len / sizeof(wchar_t));
        while (!command.empty() && command.back() == L'\0')
            command.pop_back();
        command = trim_copy(command);
        if (command.empty())
            continue;
        const std::wstring value_name(name_buf, name_len);
        const std::wstring dedupe = lower_copy(value_name) + L"|" + lower_copy(command);
        if (std::find(seen.begin(), seen.end(), dedupe) != seen.end())
            continue;
        seen.push_back(dedupe);

        StartupEntry entry;
        entry.name = value_name;
        entry.command = command;
        entry.location = loc.location;
        entry.source = StartupSource::RunRegistry;
        entry.scope = loc.scope;
        entry.exe_path = startup_resolve_command_path(command);
        entry.publisher = version_company(entry.exe_path);
        if (entry.publisher.empty())
            entry.publisher = L"Unknown";
        entry.impact = L"Not measured";
        entry.enabled = read_approval_enabled(loc.approval_sub, value_name);
        entries.push_back(std::move(entry));
    }
    RegCloseKey(h);
}

std::wstring resolve_shortcut(const std::wstring& lnk_path)
{
    std::wstring result;
    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                  reinterpret_cast<void**>(&link));
    if (FAILED(hr) || !link)
        return result;
    IPersistFile* file = nullptr;
    hr = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file));
    if (SUCCEEDED(hr) && file) {
        if (SUCCEEDED(file->Load(lnk_path.c_str(), STGM_READ))) {
            wchar_t target[MAX_PATH * 4] = {};
            if (SUCCEEDED(link->GetPath(target, MAX_PATH * 4, nullptr, 0)) && target[0]) {
                result = target;
            }
            wchar_t args[1024] = {};
            if (SUCCEEDED(link->GetArguments(args, 1024)) && args[0]) {
                if (!result.empty())
                    result += L" ";
                result += args;
            }
        }
        file->Release();
    }
    link->Release();
    return result;
}

void enumerate_startup_folder(const std::wstring& dir, const wchar_t* location, StartupScope scope,
                              std::vector<StartupEntry>& entries, std::vector<std::wstring>& seen)
{
    if (dir.empty() || !dir_exists(dir))
        return;
    const std::wstring spec = dir + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(spec.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            continue;
        if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0 || _wcsicmp(fd.cFileName, L"Thumbs.db") == 0)
            continue;
        const std::wstring full = dir + L"\\" + fd.cFileName;
        const std::wstring dedupe = lower_copy(full);
        if (std::find(seen.begin(), seen.end(), dedupe) != seen.end())
            continue;
        seen.push_back(dedupe);

        StartupEntry entry;
        const std::wstring filename = fd.cFileName;
        std::wstring display = filename;
        const size_t dot = display.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0 && _wcsicmp(display.c_str() + dot, L".lnk") == 0)
            display = display.substr(0, dot);
        entry.name = display;
        entry.command = L"\"" + full + L"\"";
        entry.location = location;
        entry.source = StartupSource::StartupFolder;
        entry.scope = scope;
        entry.impact = L"Not measured";
        std::wstring resolved;
        if (dot != std::wstring::npos && _wcsicmp(filename.c_str() + dot, L".lnk") == 0)
            resolved = resolve_shortcut(full);
        else
            resolved = full;
        const std::wstring target = strip_quotes(resolved);
        // Keep only the executable path when the shortcut carries arguments.
        if (!target.empty()) {
            std::wstring exe = target;
            if (target.front() != L'"') {
                const std::wstring low = lower_copy(target);
                const size_t p = low.find(L".exe");
                if (p != std::wstring::npos &&
                    (p + 4 == target.size() || target[p + 4] == L' '))
                    exe = target.substr(0, p + 4);
            }
            exe = strip_quotes(exe);
            if (file_exists(exe))
                entry.exe_path = canonicalize_path(exe);
        }
        entry.publisher = version_company(entry.exe_path);
        if (entry.publisher.empty())
            entry.publisher = L"Unknown";
        entry.enabled = read_approval_enabled(L"StartupFolder", filename);
        entries.push_back(std::move(entry));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

int location_order(const std::wstring& location)
{
    if (location == L"HKCU Run")
        return 0;
    if (location == L"HKLM Run")
        return 1;
    if (location == L"HKLM Run (32-bit)")
        return 2;
    if (location == L"Startup folder (user)")
        return 3;
    if (location == L"Startup folder (common)")
        return 4;
    return 5;
}

} // namespace

std::wstring startup_resolve_command_path(const std::wstring& command)
{
    std::wstring cmd = trim_copy(command);
    if (cmd.empty())
        return std::wstring();
    cmd = trim_copy(expand_env(cmd));
    if (cmd.empty())
        return std::wstring();

    std::wstring token;
    if (cmd.front() == L'"') {
        const size_t end = cmd.find(L'"', 1);
        token = end == std::wstring::npos ? cmd.substr(1) : cmd.substr(1, end - 1);
    } else if (file_exists(canonicalize_path(cmd))) {
        token = cmd;
    } else {
        // Unquoted path with spaces: try progressively shorter prefixes split at spaces.
        token = cmd;
        bool found = false;
        for (size_t pos = cmd.find_last_of(L' '); pos != std::wstring::npos && pos > 0;
             pos = cmd.find_last_of(L' ', pos - 1)) {
            const std::wstring candidate = trim_copy(cmd.substr(0, pos));
            if (candidate.empty())
                break;
            const std::wstring canon = canonicalize_path(candidate);
            if (!canon.empty() && file_exists(canon)) {
                token = candidate;
                found = true;
                break;
            }
        }
        if (!found) {
            const size_t sp = cmd.find_first_of(L" \t");
            token = sp == std::wstring::npos ? cmd : cmd.substr(0, sp);
        }
    }
    token = trim_copy(token);
    if (token.size() >= 2 && token.front() == L'"' && token.back() == L'"')
        token = trim_copy(token.substr(1, token.size() - 2));
    if (token.empty())
        return std::wstring();

    auto try_path = [](const std::wstring& p) -> std::wstring {
        if (p.empty())
            return std::wstring();
        const std::wstring canon = canonicalize_path(p);
        if (!canon.empty() && file_exists(canon))
            return canon;
        return std::wstring();
    };

    std::wstring result = try_path(token);
    if (!result.empty())
        return result;

    const bool has_sep = token.find(L'\\') != std::wstring::npos || token.find(L'/') != std::wstring::npos;
    if (has_sep) {
        const DWORD need = GetFullPathNameW(token.c_str(), 0, nullptr, nullptr);
        if (need > 0) {
            std::wstring full(need, L'\0');
            const DWORD n = GetFullPathNameW(token.c_str(), need, &full[0], nullptr);
            if (n > 0 && n < need) {
                full.resize(n);
                result = try_path(full);
                if (!result.empty())
                    return result;
            }
        }
        return std::wstring();
    }

    wchar_t buf[32768] = {};
    DWORD n = SearchPathW(nullptr, token.c_str(), nullptr, 32768, buf, nullptr);
    if (n == 0 && token.find(L'.') == std::wstring::npos)
        n = SearchPathW(nullptr, token.c_str(), L".exe", 32768, buf, nullptr);
    if (n == 0 || n >= 32768)
        return std::wstring();
    return try_path(std::wstring(buf, n));
}

std::vector<StartupEntry> enumerate_startup_entries()
{
    std::vector<StartupEntry> entries;
    std::vector<std::wstring> seen;

    for (const RegLocation& loc : kRegLocations)
        enumerate_run_key(loc, entries, seen);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool should_uninit = SUCCEEDED(hr);
    if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
        enumerate_startup_folder(startup_user_dir(), L"Startup folder (user)", StartupScope::User,
                                 entries, seen);
        enumerate_startup_folder(startup_common_dir(), L"Startup folder (common)",
                                 StartupScope::Machine, entries, seen);
    }
    if (should_uninit)
        CoUninitialize();

    std::sort(entries.begin(), entries.end(), [](const StartupEntry& a, const StartupEntry& b) {
        const int oa = location_order(a.location);
        const int ob = location_order(b.location);
        if (oa != ob)
            return oa < ob;
        const int c = _wcsicmp(a.name.c_str(), b.name.c_str());
        if (c != 0)
            return c < 0;
        return _wcsicmp(a.command.c_str(), b.command.c_str()) < 0;
    });
    return entries;
}

ActionResult startup_set_enabled(const StartupEntry& entry, bool enable)
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };

    const wchar_t* sub = nullptr;
    std::wstring value_name;
    if (entry.source == StartupSource::StartupFolder) {
        sub = L"StartupFolder";
        const std::wstring raw = strip_quotes(entry.command);
        value_name = path_basename(raw);
        if (value_name.empty())
            value_name = entry.name;
    } else {
        const bool is32 = entry.location.find(L"32-bit") != std::wstring::npos;
        sub = is32 ? L"Run32" : L"Run";
        value_name = entry.name;
    }
    if (value_name.empty())
        return { false, L"Startup entry has no name" };

    const std::wstring key = std::wstring(kApprovedBase) + sub;
    HKEY h = nullptr;
    const LSTATUS st = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0,
                                       KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &h, nullptr);
    if (st != ERROR_SUCCESS || !h)
        return { false, L"Could not open StartupApproved key: " + format_win_error(static_cast<DWORD>(st)) };
    BYTE data[12] = {};
    data[0] = enable ? 0x02 : 0x03;
    const LSTATUS ws =
        RegSetValueExW(h, value_name.c_str(), 0, REG_BINARY, data, sizeof(data));
    RegCloseKey(h);
    if (ws != ERROR_SUCCESS)
        return { false, L"Could not update startup approval state: " +
                            format_win_error(static_cast<DWORD>(ws)) };
    return { true, (enable ? L"Enabled " : L"Disabled ") + entry.name };
}

ActionResult startup_open_location(const StartupEntry& entry)
{
    std::wstring path = trim_copy(entry.exe_path);
    if (entry.source == StartupSource::StartupFolder && (path.empty() || !file_exists(path)))
        path = strip_quotes(entry.command);
    if (path.empty())
        return { false, L"No file location available for this startup entry" };
    if (entry.source == StartupSource::StartupFolder) {
        if (!file_exists(path) && entry.exe_path.empty())
            return { false, L"Startup file not found: " + path };
        const std::wstring args = L"/select,\"" + path + L"\"";
        const HINSTANCE r =
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(r) <= 32)
            return { false, L"Could not open file location" };
        return { true, L"Opened location of " + path };
    }
    if (!file_exists(path))
        return { false, L"File location not available: " + path };
    const std::wstring args = L"/select,\"" + path + L"\"";
    const HINSTANCE r =
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32)
        return { false, L"Could not open file location" };
    return { true, L"Opened location of " + path };
}
