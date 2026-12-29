#pragma once

#include <cstdint>
#include <string>

// Process actions with a built-in safety guard: protected system processes are
// never mutated, and DEV mode blocks all mutations (reads/open are allowed).
struct ActionResult {
    bool ok = false;
    std::wstring message;
};

// Terminates the process (or its tree when tree=true).
ActionResult action_terminate(uint32_t pid, bool tree);
ActionResult action_suspend(uint32_t pid, bool suspend);
ActionResult action_set_priority(uint32_t pid, uint32_t priority_class);
ActionResult action_set_efficiency(uint32_t pid, bool enable);
ActionResult action_create_dump(uint32_t pid, const std::wstring& out_path);
ActionResult action_open_location(const std::wstring& path);
ActionResult action_open_properties(const std::wstring& path);
ActionResult action_run_task(const std::wstring& command, bool elevate);
// Best-effort wait-chain analysis (what the process is waiting on).
ActionResult action_analyze_wait_chain(uint32_t pid);
// Ends the process and starts `path` again (DEV blocked, protected guarded).
ActionResult action_restart_process(uint32_t pid, const std::wstring& path);
// Restores and foregrounds the process's main visible top-level window.
ActionResult action_bring_to_front(uint32_t pid);
// Persistent CPU affinity mask (nonzero; silent/logged access denied).
ActionResult action_set_affinity(uint32_t pid, uint64_t affinity_mask);
// Best-effort memory trim (EmptyWorkingSet); DEV blocked, protected guarded.
ActionResult action_smart_trim(uint32_t pid);
// True when the current process is DEV (mutations are blocked).
bool action_is_dev_blocked();
// True when pid/name is protected by the safety guard (pure helper).
bool action_is_protected(uint32_t pid, const std::wstring& name);
