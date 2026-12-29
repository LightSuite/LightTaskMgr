#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "process_actions.h"

// Windows services (SCM) contract. Namespaced under platform; DEV blocks mutations.
namespace platform {

enum class ServiceState { Unknown, Stopped, StartPending, StopPending, Running, ContinuePending, PausePending, Paused };

struct ServiceEntry {
    std::wstring name;         // service key name
    std::wstring display_name;
    std::wstring description;
    uint32_t pid = 0;          // hosting process pid (0 when stopped)
    ServiceState state = ServiceState::Unknown;
    std::wstring group;
    std::wstring start_type;   // "Automatic", "Automatic (Delayed)", "Manual", "Disabled", "Unknown"
    bool can_stop = false;
    bool can_pause = false;
};

// SCM enumeration (sorted by display name) and control (DEV blocks mutations).
std::vector<ServiceEntry> enumerate_services();
ActionResult service_start(const std::wstring& name);
ActionResult service_stop(const std::wstring& name);
ActionResult service_restart(const std::wstring& name);
void open_services_console();
const wchar_t* service_state_label(ServiceState state);

} // namespace platform
