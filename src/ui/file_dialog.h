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

// Multi-select native Windows picker (IFileOpenDialog). `folders` selects folders only
// (FOS_PICKFOLDERS); otherwise files (FOS_FILEMUSTEXIST). Both allow multi-select and return
// filesystem paths in dialog order. Cancel/empty returns an empty vector. Must be called on an
// STA thread (main.cpp initializes COM); DEV/harness never reach this (harness fakes the picker
// seam because owner HWND is null).
inline std::vector<std::wstring> pick_locked_paths(HWND owner, bool folders, const wchar_t* title)
{
    std::vector<std::wstring> out;
    if (!owner)
        return out;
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
