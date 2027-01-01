#include "shell_settings.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

#include "../app_version.h"
#include "util.h"

namespace {

constexpr wchar_t kPackageName[] = L"LightTaskMgr.ShellExtension";
constexpr wchar_t kClsidString[] = L"{B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}";
constexpr wchar_t kShellExtDll[] = L"ltmshellext.dll";

std::wstring join_path(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\' || a.back() == L'/')
        return a + b;
    return a + L"\\" + b;
}

std::wstring parent_dir(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

std::wstring lower_ws(std::wstring s)
{
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::wstring current_exe_path()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring ext_dir_for(const std::wstring& exe_path)
{
    return parent_dir(exe_path.empty() ? current_exe_path() : exe_path);
}

std::wstring shell_log_path()
{
    const std::wstring local = local_appdata_dir();
    if (local.empty())
        return std::wstring();
    return join_path(join_path(local, L"LightTaskMgr"), L"shell-package.log");
}

void log_shell_package(const wchar_t* what, DWORD exit_code)
{
    const std::wstring path = shell_log_path();
    if (path.empty())
        return;
    const std::wstring dir = parent_dir(path);
    if (!dir.empty())
        ensure_directory(dir);
    HANDLE f = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return;
    wchar_t line[256] = L"";
    swprintf(line, std::size(line), L"%ls exit=%lu\r\n", what, exit_code);
    DWORD wrote = 0;
    WriteFile(f, line, static_cast<DWORD>(wcslen(line) * sizeof(wchar_t)), &wrote, nullptr);
    CloseHandle(f);
}

bool reg_get_string(HKEY root, const wchar_t* subkey, const wchar_t* name, std::wstring& out)
{
    wchar_t buf[MAX_PATH * 4] = L"";
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf,
                     &size) != ERROR_SUCCESS)
        return false;
    out = buf;
    return true;
}

bool reg_set_string(HKEY root, const wchar_t* subkey, const wchar_t* name,
                    const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return false;
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG r =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool approved_value_exists()
{
    wchar_t buf[512] = L"";
    DWORD size = sizeof(buf);
    return RegGetValueW(HKEY_LOCAL_MACHINE,
                        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
                        kClsidString, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf,
                        &size) == ERROR_SUCCESS;
}

bool package_registered_any()
{
    const wchar_t* path =
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    bool found = false;
    for (DWORD index = 0;; ++index) {
        wchar_t name[512] = L"";
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS rc =
            RegEnumKeyExW(key, index, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_SUCCESS &&
            _wcsnicmp(name, L"LightTaskMgr.ShellExtension_",
                      std::size(L"LightTaskMgr.ShellExtension_") - 1) == 0) {
            found = true;
            break;
        }
    }
    RegCloseKey(key);
    return found;
}

bool package_registered_for(const std::wstring& dir)
{
    const wchar_t* path =
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    bool found = false;
    for (DWORD index = 0;; ++index) {
        wchar_t name[512] = L"";
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS rc =
            RegEnumKeyExW(key, index, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc != ERROR_SUCCESS ||
            !shell_package_name_matches_version(name, LIGHTTASKMGR_VERSION_WIDE))
            continue;
        if (dir.empty()) {
            found = true;
            break;
        }
        std::wstring root;
        if (!reg_get_string(HKEY_CURRENT_USER, (std::wstring(path) + L"\\" + name).c_str(),
                            L"PackageRootFolder", root))
            continue;
        if (shell_package_root_matches(root, dir)) {
            found = true;
            break;
        }
    }
    RegCloseKey(key);
    return found;
}

bool clsid_points_to(const std::wstring& dll)
{
    std::wstring value;
    const std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString +
                             L"\\InprocServer32";
    if (!reg_get_string(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, value))
        return false;
    if (lower_ws(value) != lower_ws(dll))
        return false;
    std::wstring threading;
    if (!reg_get_string(HKEY_LOCAL_MACHINE, key.c_str(), L"ThreadingModel", threading))
        return false;
    return _wcsicmp(threading.c_str(), L"Apartment") == 0;
}

void reg_delete_tree(HKEY root, const wchar_t* subkey)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY, &key) ==
        ERROR_SUCCESS) {
        RegDeleteTreeW(key, nullptr);
        RegCloseKey(key);
    }
}

void reg_delete_value(HKEY root, const wchar_t* subkey, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, name);
        RegCloseKey(key);
    }
}

void stop_shell_surrogate()
{
    // Only the COM surrogate hosting our shell extension, never explorer.exe.
    wchar_t cmd[] = L"taskkill.exe /F /FI \"MODULES eq ltmshellext.dll\" /IM dllhost.exe";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &si, &pi))
        return;
    WaitForSingleObject(pi.hProcess, 8000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

DWORD run_powershell(const std::wstring& script)
{
    const std::wstring cmdline =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" + script +
        L"\"";
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi))
        return ERROR_FILE_NOT_FOUND;
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

std::wstring dll_path_for(const std::wstring& dir)
{
    return join_path(dir, kShellExtDll);
}

} // namespace

std::wstring shell_package_name_prefix_for(const std::wstring& version)
{
    return L"LightTaskMgr.ShellExtension_" + version + L".0_";
}

bool shell_package_name_matches_version(const std::wstring& name, const std::wstring& version)
{
    const std::wstring prefix = shell_package_name_prefix_for(version);
    return name.size() >= prefix.size() &&
           _wcsnicmp(name.c_str(), prefix.c_str(), prefix.size()) == 0;
}

bool shell_package_root_matches(const std::wstring& root, const std::wstring& dir)
{
    auto normalize = [](std::wstring s) {
        for (wchar_t& c : s) {
            if (c == L'/')
                c = L'\\';
        }
        while (s.size() > 1 && s.back() == L'\\')
            s.pop_back();
        return s;
    };
    const std::wstring a = normalize(root);
    const std::wstring b = normalize(dir);
    return !a.empty() && !b.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}

ShellIntegrationState shell_integration_query(const std::wstring& exe_path)
{
    ShellIntegrationState st;
    const std::wstring dir = ext_dir_for(exe_path);
    const std::wstring dll = dll_path_for(dir);
    st.files_present = file_exists(dll);
    st.package_registered = package_registered_for(dir);
    st.clsid_registered = clsid_points_to(dll);
    st.approved = approved_value_exists();
    st.enabled = st.package_registered && st.clsid_registered && st.approved;
    if (!st.enabled) {
        if (!st.files_present)
            st.detail = L"Shell extension files are missing next to LightTaskMgr.";
        else if (!st.package_registered && st.clsid_registered && st.approved)
            st.detail = L"Explorer integration update required.";
        else if (!st.package_registered || !st.clsid_registered || !st.approved)
            st.detail = L"Explorer integration is off.";
        else
            st.detail = L"Enabled.";
    } else {
        st.detail = L"Enabled.";
    }
    return st;
}

bool shell_integration_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error)
{
    error.clear();
    if (ltm_dev_mode()) {
        error = L"Explorer integration is disabled in DEV mode.";
        return false;
    }
    if (!is_user_elevated()) {
        error = L"Run LightTaskMgr as administrator to change Explorer integration.";
        return false;
    }
    const std::wstring dir = ext_dir_for(exe_path);
    const std::wstring dll = dll_path_for(dir);
    const std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    const wchar_t* approved_key =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved";

    stop_shell_surrogate();

    if (enable) {
        if (!file_exists(dll)) {
            error = L"Shell extension files are missing next to LightTaskMgr.";
            return false;
        }
        if (!reg_set_string(HKEY_LOCAL_MACHINE, clsid_key.c_str(), nullptr, L"LightTaskMgr") ||
            !reg_set_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(), nullptr,
                            dll) ||
            !reg_set_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(),
                            L"ThreadingModel", L"Apartment") ||
            !reg_set_string(HKEY_LOCAL_MACHINE, approved_key, kClsidString, L"LightTaskMgr")) {
            error = L"Could not register the Explorer shell extension keys.";
            return false;
        }
        if (!package_registered_for(dir)) {
            const std::wstring msix = join_path(dir, L"LightTaskMgr.identity.msix");
            const std::wstring cer = join_path(dir, L"ltm-sign.cer");
            if (!file_exists(msix)) {
                error = L"The Explorer integration package is missing next to LightTaskMgr.";
                return false;
            }
            const std::wstring script =
                L"if (Test-Path '" + cer +
                L"') { Import-Certificate -FilePath '" + cer +
                L"' -CertStoreLocation 'Cert:\\CurrentUser\\TrustedPeople' -ErrorAction SilentlyContinue | Out-Null; "
                L"Import-Certificate -FilePath '" + cer +
                L"' -CertStoreLocation 'Cert:\\LocalMachine\\TrustedPeople' -ErrorAction SilentlyContinue | Out-Null }; "
                L"try { Add-AppxPackage -Path '" + msix + L"' -ExternalLocation '" + dir +
                L"' -ErrorAction Stop } catch { "
                L"if ($_.Exception.Message -match '80073CFB') { "
                L"Get-AppxPackage -Name '" + std::wstring(kPackageName) +
                L"' | Remove-AppxPackage -ErrorAction SilentlyContinue; "
                L"Add-AppxPackage -Path '" + msix + L"' -ExternalLocation '" + dir +
                L"' -ErrorAction Stop } else { exit 1 } }";
            const DWORD code = run_powershell(script);
            log_shell_package(L"register-sparse-signed", code);
            if (code != 0) {
                wchar_t buf[32] = L"";
                swprintf(buf, std::size(buf), L"%lu", code);
                error = L"Explorer integration registration failed (exit " + std::wstring(buf) +
                        L").";
                return false;
            }
        }
        return true;
    }

    bool ok = true;
    if (package_registered_any()) {
        const std::wstring script =
            L"$p = Get-AppxPackage -Name '" + std::wstring(kPackageName) +
            L"' -ErrorAction SilentlyContinue; "
            L"if ($p) { Remove-AppxPackage -Package $p.PackageFullName -ErrorAction SilentlyContinue }";
        const DWORD code = run_powershell(script);
        log_shell_package(L"deregister-sparse", code);
        if (code != 0) {
            error = L"The Explorer integration package could not be removed.";
            ok = false;
        }
    }
    reg_delete_tree(HKEY_LOCAL_MACHINE, clsid_key.c_str());
    reg_delete_value(HKEY_LOCAL_MACHINE, approved_key, kClsidString);
    return ok;
}
