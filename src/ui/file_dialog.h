#pragma once

// Native "Save as" helper shared by the CSV exporters. Header-only so the
// windowless harness (owner HWND is null there) never links a dialog call.

#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>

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

} // namespace uidialog
