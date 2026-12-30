#pragma once

#include <string>

// Explorer integration (sparse MSIX + IExplorerCommand cascade) runtime toggle.
// The installer registers it by default; Settings can enable/disable it:
//  - enable ensures the HKLM CLSID/Approved entries point at the installed
//    ltmshellext.dll and registers the sparse package (cert trust, Add-AppxPackage
//    -ExternalLocation, 80073CFB retry) via a hidden PowerShell helper;
//  - disable removes the Appx package and deletes our CLSID/Approved keys.
// Reads are live (Appx package repository + CLSID/Approved). DEV blocks all
// mutations; logs go to %LOCALAPPDATA%\LightTaskMgr\shell-package.log.
struct ShellIntegrationState {
    bool enabled = false;
    bool package_registered = false;
    bool clsid_registered = false;
    bool approved = false;
    bool files_present = false;
    std::wstring detail;
};

ShellIntegrationState shell_integration_query(const std::wstring& exe_path);

bool shell_integration_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error);
