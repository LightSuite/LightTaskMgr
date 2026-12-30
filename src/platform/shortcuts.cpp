#include "shortcuts.h"

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "util.h"

namespace {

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

std::wstring user_desktop_lnk() { return join_path(desktop_dir(), L"LightTaskMgr.lnk"); }
std::wstring public_desktop_lnk() { return join_path(public_desktop_dir(), L"LightTaskMgr.lnk"); }
std::wstring user_startmenu_lnk()
{
    return join_path(start_menu_programs_dir(), L"LightTaskMgr.lnk");
}
std::wstring public_startmenu_lnk()
{
    return join_path(common_start_menu_programs_dir(), L"LightTaskMgr.lnk");
}

bool delete_if_exists(const std::wstring& path)
{
    if (path.empty())
        return false;
    if (DeleteFileW(path.c_str()))
        return true;
    const DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

bool create_link(const std::wstring& lnk, const std::wstring& exe_path, std::wstring& error)
{
    const std::wstring dir = parent_dir(exe_path);
    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                  reinterpret_cast<void**>(&link));
    if (FAILED(hr) || !link) {
        error = L"Could not create the shortcut.";
        return false;
    }
    link->SetPath(exe_path.c_str());
    if (!dir.empty())
        link->SetWorkingDirectory(dir.c_str());
    link->SetDescription(L"LightTaskMgr - native Windows task manager");
    link->SetIconLocation(exe_path.c_str(), 0);
    IPersistFile* file = nullptr;
    bool ok = false;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) && file) {
        ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    if (!ok)
        error = L"Could not save the shortcut.";
    return ok;
}

bool set_shortcut(bool enable, const std::wstring& exe_path, const std::wstring& user_lnk,
                  const std::wstring& public_lnk, std::wstring& error)
{
    error.clear();
    if (ltm_dev_mode()) {
        error = L"Shortcuts are disabled in DEV mode.";
        return false;
    }
    if (enable) {
        if (exe_path.empty()) {
            error = L"Executable path is empty.";
            return false;
        }
        if (file_exists(user_lnk) || file_exists(public_lnk))
            return true; // idempotent: already present (user or installer shortcut)
        const std::wstring dir = user_lnk.substr(0, user_lnk.find_last_of(L"\\/"));
        if (!dir.empty())
            ensure_directory(dir);
        return create_link(user_lnk, exe_path, error);
    }
    // Disable: remove the per-user shortcut and our own all-users shortcut
    // best-effort. Missing files are fine (idempotent).
    bool ok = true;
    if (file_exists(user_lnk)) {
        if (!delete_if_exists(user_lnk)) {
            error = L"Could not remove the per-user shortcut.";
            ok = false;
        }
    }
    if (file_exists(public_lnk)) {
        if (!delete_if_exists(public_lnk) && file_exists(public_lnk)) {
            if (error.empty())
                error = L"Could not remove the all-users shortcut; run LightTaskMgr as administrator.";
            ok = false;
        }
    }
    return ok;
}

} // namespace

ShortcutState shortcuts_query()
{
    ShortcutState st;
    st.desktop = file_exists(user_desktop_lnk()) || file_exists(public_desktop_lnk());
    st.start_menu = file_exists(user_startmenu_lnk()) || file_exists(public_startmenu_lnk());
    return st;
}

bool shortcuts_set_desktop(bool enabled, const std::wstring& exe_path, std::wstring& error)
{
    return set_shortcut(enabled, exe_path, user_desktop_lnk(), public_desktop_lnk(), error);
}

bool shortcuts_set_start_menu(bool enabled, const std::wstring& exe_path, std::wstring& error)
{
    return set_shortcut(enabled, exe_path, user_startmenu_lnk(), public_startmenu_lnk(), error);
}
