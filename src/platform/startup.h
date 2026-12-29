#pragma once

#include <string>
#include <vector>

#include "../core/process_model.h"
#include "process_actions.h"

enum class StartupSource { RunRegistry, StartupFolder };
enum class StartupScope { User, Machine };

struct StartupEntry {
    std::wstring name;
    std::wstring command;
    std::wstring exe_path;
    std::wstring publisher;
    std::wstring location;   // "HKCU Run", "HKLM Run (32-bit)", "Startup folder (user)", ...
    std::wstring impact;     // always "Not measured" in v1 (honest; no boot tracing)
    StartupSource source = StartupSource::RunRegistry;
    StartupScope scope = StartupScope::User;
    bool enabled = true;
};

std::vector<StartupEntry> enumerate_startup_entries();
ActionResult startup_set_enabled(const StartupEntry& entry, bool enable);
ActionResult startup_open_location(const StartupEntry& entry);
// Resolves the executable path from a Run command line (quoted or bare path).
std::wstring startup_resolve_command_path(const std::wstring& command);
