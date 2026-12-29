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
