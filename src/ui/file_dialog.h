#pragma once

// Native file/folder picker helpers (Save as for CSV exports, multi-select
// locked-path picker). Header-only so the windowless harness (owner HWND is
// null there) never links a dialog call.

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace uidialog {

inline std::wstring default_documents_dir()
{
    wchar_t path[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, 0, path)) && path[0])
        return path;
    return std::wstring();
}

// Shows the standard Windows Save dialog for a .csv file. Returns false when
// the user cancels or the dialog cannot be shown. `out` receives the chosen
// absolute path.
inline bool pick_csv_save_path(HWND owner, const std::wstring& suggested_name, const wchar_t* title,
                               std::wstring& out)
{
    if (!owner)
        return false;
    wchar_t file[MAX_PATH] = {};
    wcsncpy(file, suggested_name.c_str(), MAX_PATH - 1);
    const std::wstring docs = default_documents_dir();
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"CSV file (*.csv)\0*.csv\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = docs.empty() ? nullptr : docs.c_str();
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&ofn))
        return false;
    out = file;
    return true;
}

inline std::wstring lightexplorer_exe_path()
{
    wchar_t local[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return std::wstring();
    std::wstring path = std::wstring(local, n) + L"\\Programs\\LightExplorer\\LightExplorer.exe";
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ? path : std::wstring();
}

inline std::vector<std::wstring> run_lightexplorer_picker(bool folders)
{
    std::vector<std::wstring> out;
    const std::wstring exe = lightexplorer_exe_path();
    if (exe.empty())
        return out;
    wchar_t temp_dir[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, temp_dir) == 0)
        return out;
    static unsigned seq = 0;
    const std::wstring outfile = std::wstring(temp_dir) + L"LightTaskMgr-pick-" +
                                 std::to_wstring(GetCurrentProcessId()) + L"-" +
                                 std::to_wstring(GetTickCount64()) + L"-" +
                                 std::to_wstring(++seq) + L".txt";
    std::wstring cmd = L"\"" + exe + L"\" " + (folders ? L"--pick-folder" : L"--pick-files") +
                       L" \"" + outfile + L"\"";
    std::vector<wchar_t> cmdline(cmd.begin(), cmd.end());
    cmdline.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                        &si, &pi))
        return out;  // caller falls back to the native dialog
    const DWORD waited = WaitForSingleObject(pi.hProcess, 300000);
    if (waited == WAIT_TIMEOUT)
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    HANDLE f = CreateFileW(outfile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        const DWORD size = GetFileSize(f, nullptr);
        if (size >= 2 && size < 8 * 1024 * 1024) {
            std::vector<unsigned char> bytes(size);
            DWORD read = 0;
            if (ReadFile(f, bytes.data(), size, &read, nullptr) && read >= 2 &&
                bytes[0] == 0xFF && bytes[1] == 0xFE) {
                const size_t chars = (read - 2) / sizeof(wchar_t);
                const wchar_t* p = reinterpret_cast<const wchar_t*>(bytes.data() + 2);
                std::wstring line;
                for (size_t i = 0; i < chars; ++i) {
                    const wchar_t c = p[i];
                    if (c == L'\r' || c == L'\n') {
                        if (!line.empty()) {
                            out.push_back(line);
                            line.clear();
                        }
                    } else {
                        line.push_back(c);
                    }
                }
                if (!line.empty())
                    out.push_back(line);
            }
        }
        CloseHandle(f);
        DeleteFileW(outfile.c_str());
        return out;  // launched picker: empty means user cancelled (no fallback dialog)
    }
    return out;
}

// Multi-select picker: LightExplorer's own window (--pick-folder/--pick-files) when installed;
// otherwise falls back to the native Windows IFileOpenDialog. `folders` selects folders only
// (FOS_PICKFOLDERS); otherwise files (FOS_FILEMUSTEXIST). Both allow multi-select and return
// filesystem paths in dialog order. Cancel/empty returns an empty vector. Must be called on an
// STA thread (main.cpp initializes COM); DEV/harness never reach this (harness fakes the picker
// seam because owner HWND is null).
inline std::vector<std::wstring> pick_locked_paths(HWND owner, bool folders, const wchar_t* title)
{
    std::vector<std::wstring> out;
    if (!owner)
        return out;
    if (!lightexplorer_exe_path().empty())
        return run_lightexplorer_picker(folders);
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                                reinterpret_cast<void**>(&dlg))) ||
        !dlg)
        return out;
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        opts |= FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT | FOS_NOCHANGEDIR;
        opts |= folders ? (FOS_PICKFOLDERS | FOS_PATHMUSTEXIST) : FOS_FILEMUSTEXIST;
        dlg->SetOptions(opts);
    }
    if (title)
        dlg->SetTitle(title);
    if (!folders) {
        const COMDLG_FILTERSPEC spec = { L"All files", L"*.*" };
        dlg->SetFileTypes(1, &spec);
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItemArray* items = nullptr;
        if (SUCCEEDED(dlg->GetResults(&items)) && items) {
            DWORD count = 0;
            items->GetCount(&count);
            out.reserve(count);
            for (DWORD i = 0; i < count; ++i) {
                IShellItem* item = nullptr;
                if (FAILED(items->GetItemAt(i, &item)) || !item)
                    continue;
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    out.emplace_back(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
            items->Release();
        }
    }
    dlg->Release();
    return out;
}

} // namespace uidialog
