#pragma once

#include <string>
#include <vector>

#include "process_actions.h"

// Direct shell-menu actions that run without opening any UI layout:
//   - shell_action_kill: end the processes locking the selected paths.
//   - shell_action_delete: end locking processes, then delete the paths to the
//     Recycle Bin (retrying once after a short wait).
// DEV mode blocks both before touching any process or file.
ActionResult shell_action_kill(const std::vector<std::wstring>& paths);
ActionResult shell_action_delete(const std::vector<std::wstring>& paths);
