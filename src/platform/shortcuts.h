#pragma once

#include <string>

// Per-user shortcut toggles for Settings (Desktop / Start Menu).
// Reads are live and include the all-users shortcuts created by the installer;
// mutations create/remove the per-user .lnk via IShellLinkW and also remove
// our own all-users shortcut best-effort. DEV blocks mutations; callers must
// have COM initialized (CoInitializeEx).
struct ShortcutState {
    bool desktop = false;
    bool start_menu = false;
};

ShortcutState shortcuts_query();

bool shortcuts_set_desktop(bool enabled, const std::wstring& exe_path, std::wstring& error);
bool shortcuts_set_start_menu(bool enabled, const std::wstring& exe_path, std::wstring& error);
