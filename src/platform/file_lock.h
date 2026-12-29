#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "../core/file_lock.h"
#include "process_actions.h"

// Real "What's using this file?" scan (background-thread safe; never called by
// the test harness, which injects fake results instead).
struct FileLockScanResult {
    bool ok = false;
    bool cancelled = false;
    std::wstring error;
    std::wstring display_path; // cleaned path shown to the user
    std::vector<core::FileLockEntry> entries;
    bool truncated = false;
    bool needs_admin_hint = false;
    bool elevated = false;
    bool rm_available = false;   // Restart Manager answered
    bool handle_scan_ran = false; // NtQuerySystemInformation fallback ran
};

// Scans for processes holding `path` (file or folder). Restart Manager first,
// handle-table fallback when needed; cancellable and capped.
FileLockScanResult file_lock_scan(const std::wstring& path, const std::atomic<bool>* cancel);

// Best-effort close of a handle discovered by the handle scan via
// DuplicateHandle(DUPLICATE_CLOSE_SOURCE); DEV blocked, protected guarded.
ActionResult file_lock_close_handle(uint32_t pid, uint64_t handle_value, const std::wstring& handle_type);
