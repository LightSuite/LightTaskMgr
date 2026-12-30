#pragma once

#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "process_actions.h"

// Shell file operations for the compact Unlocker (IFileOperation, STA COM;
// DEV-blocked). Kept small so the render/flow harness can fake each call by
// name without touching the real filesystem.
ActionResult delete_to_recycle_bin(const std::wstring& path);
ActionResult rename_item(const std::wstring& path, const std::wstring& new_name);
ActionResult move_item(const std::wstring& path, const std::wstring& dest_dir);
// Native folder picker (IFileOpenDialog, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM).
// Returns the selected filesystem path, or empty when cancelled/failed.
std::wstring pick_folder_dialog(HWND owner);
