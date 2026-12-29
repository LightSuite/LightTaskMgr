#pragma once

#include <cstdint>
#include <string>

#include "process_actions.h"

// Bridge to LightCleaner: detect install/running/LightLink freshness, launch it
// with LightLink commands, never write its files. App keys: "taskmgr" (us),
// "cleaner" (LightCleaner). Commands sent: "boost", "analyze", "show_window".
struct CleanerInfo {
    bool installed = false;
    std::wstring exe_path;    // resolved LightCleaner.exe path when installed
    bool running = false;
    bool link_fresh = false;  // LightCleaner state file updated recently
    std::wstring last_clean;  // last clean summary when published by LightCleaner
    std::wstring status_text; // pill text after the dot, e.g. "Boost", "Open", "Not installed"
};

constexpr const char* kLinkKeyTaskMgr = "taskmgr";
constexpr const char* kLinkKeyCleaner = "cleaner";

CleanerInfo cleaner_detect();
ActionResult cleaner_open();    // launch (or focus) LightCleaner
ActionResult cleaner_boost();   // LightLink "boost" (falls back to launch)
ActionResult cleaner_analyze(); // LightLink "analyze" (falls back to launch)
ActionResult cleaner_show();    // LightLink "show_window" (falls back to launch)

namespace platform {

// Publishes our LightTaskMgr summary state under LightLink key "taskmgr"
// (cpu/mem/top process/uptime). Called by the main window every ~2 s.
struct TaskMgrLinkSummary {
    double cpu_percent = 0.0;
    double mem_percent = 0.0;
    std::wstring top_process;
    double top_process_cpu = 0.0;
    uint64_t uptime_ms = 0;
    uint32_t process_count = 0;
};
bool publish_taskmgr_state(const TaskMgrLinkSummary& summary);

} // namespace platform
