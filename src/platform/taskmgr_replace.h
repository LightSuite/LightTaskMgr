#pragma once

#include <string>

#include "process_actions.h"

// Opt-in redirect of the Windows Task Manager entry (taskbar right-click,
// Ctrl+Shift+Esc, Ctrl+Alt+Del, taskmgr.exe) to LightTaskMgr via the standard
// Image File Execution Options Debugger hook:
//   HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\taskmgr.exe
//     Debugger (REG_SZ) = "<our_exe>" --task-manager
// Only ever writes/deletes our own value; third-party values, UseFilter or
// subkeys are reported as Conflict and never modified.
enum class TaskMgrReplaceState { Disabled, Enabled, Conflict, Error };

struct TaskMgrReplaceInfo {
    TaskMgrReplaceState state = TaskMgrReplaceState::Disabled;
    std::wstring debugger_value; // current value read back (for display/diagnostics)
    std::wstring detail;         // human-readable status/conflict/error
};

// Pure helper: true when `value` is exactly the quoted absolute path of
// `our_exe` followed by `--task-manager` (case-insensitive path/flag, no extra
// arguments). Relative paths, other executables and extra args are rejected.
bool taskmgr_replace_value_is_ours(const std::wstring& value, const std::wstring& our_exe);

// Read-only query (allowed in DEV).
TaskMgrReplaceInfo taskmgr_replace_query(const std::wstring& our_exe);

// Mutations (DEV-blocked; require an elevated HKLM write).
ActionResult taskmgr_replace_enable(const std::wstring& our_exe);
ActionResult taskmgr_replace_disable(const std::wstring& our_exe);
