#pragma once

#include <string>

// Per-user Task Scheduler helper (COM ITaskService). Callers must have COM
// initialized (CoInitializeEx).

// On-demand elevated launch task "LightTaskMgr Launch" (action
// "<exe_path> --elevated-launch", highest run level, interactive current
// user). Created by the elevated installer so normal GUI starts never need
// a UAC prompt. task_launch_run verifies the task points at exe_path before
// starting it; callers fall back to a runas relaunch when this returns false.
bool task_launch_run(const std::wstring& exe_path, std::wstring& error);

// "Start with Windows": elevated logon scheduled task "LightTaskMgr Autostart"
// running "<exe_path> --minimized" at sign-in (highest privileges, current
// interactive user). DEV blocks mutations; reads return false in DEV.
bool task_autostart_is_enabled();
bool task_autostart_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error);
