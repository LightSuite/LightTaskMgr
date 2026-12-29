#include "services.h"

#include "util.h"

#include <algorithm>
#include <cwchar>
#include <shellapi.h>
#include <vector>
#include <winsvc.h>

namespace platform {
namespace {

std::wstring scm_error(DWORD err)
{
    if (err == 0)
        return L"Unknown error";
    wchar_t* buffer = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                       FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, err, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring msg;
    if (n > 0 && buffer) {
        msg.assign(buffer, n);
        LocalFree(buffer);
    }
    while (!msg.empty() && (msg.back() == L'\r' || msg.back() == L'\n' || msg.back() == L' ' ||
                            msg.back() == L'.'))
        msg.pop_back();
    if (msg.empty())
        msg = format_win_error(err);
    return msg;
}

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n'))
        ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n'))
        --b;
    return s.substr(a, b - a);
}

ServiceState map_state(DWORD state)
{
    switch (state) {
    case SERVICE_STOPPED: return ServiceState::Stopped;
    case SERVICE_START_PENDING: return ServiceState::StartPending;
    case SERVICE_STOP_PENDING: return ServiceState::StopPending;
    case SERVICE_RUNNING: return ServiceState::Running;
    case SERVICE_CONTINUE_PENDING: return ServiceState::ContinuePending;
    case SERVICE_PAUSE_PENDING: return ServiceState::PausePending;
    case SERVICE_PAUSED: return ServiceState::Paused;
    default: return ServiceState::Unknown;
    }
}

std::wstring start_type_label(DWORD start_type)
{
    switch (start_type) {
    case SERVICE_BOOT_START: return L"Boot";
    case SERVICE_SYSTEM_START: return L"System";
    case SERVICE_AUTO_START: return L"Automatic";
    case SERVICE_DEMAND_START: return L"Manual";
    case SERVICE_DISABLED: return L"Disabled";
    default: return L"Unknown";
    }
}

bool query_status(SC_HANDLE svc, SERVICE_STATUS_PROCESS& out)
{
    DWORD needed = 0;
    return QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&out),
                                sizeof(out), &needed) != FALSE;
}

} // namespace

std::vector<ServiceEntry> enumerate_services()
{
    std::vector<ServiceEntry> result;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm)
        return result;

    std::vector<BYTE> buffer(256 * 1024);
    DWORD bytes_needed = 0;
    DWORD returned = 0;
    DWORD resume = 0;
    struct RawItem {
        std::wstring name;
        std::wstring display;
        SERVICE_STATUS_PROCESS sp{};
    };
    std::vector<RawItem> raw;

    for (int guard = 0; guard < 64; ++guard) {
        returned = 0;
        const BOOL ok = EnumServicesStatusExW(
            scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, buffer.data(),
            static_cast<DWORD>(buffer.size()), &bytes_needed, &returned, &resume, nullptr);
        const DWORD enum_err = ok ? 0 : GetLastError();
        if (ok || enum_err == ERROR_MORE_DATA) {
            // On ERROR_MORE_DATA the returned items are valid for this chunk;
            // copy strings out of the buffer before resuming.
            const auto* items =
                reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
            for (DWORD i = 0; i < returned; ++i) {
                if (!items[i].lpServiceName)
                    continue;
                RawItem it;
                it.name = items[i].lpServiceName;
                it.display = items[i].lpDisplayName ? items[i].lpDisplayName : it.name;
                it.sp = items[i].ServiceStatusProcess;
                raw.push_back(std::move(it));
            }
        }
        if (ok)
            break;
        if (enum_err == ERROR_MORE_DATA) {
            buffer.resize(std::max<size_t>(buffer.size() * 2, static_cast<size_t>(bytes_needed) + 4096));
            continue;
        }
        break;
    }

    // Deduplicate by service name (resume chunks should not overlap, but be safe).
    std::vector<std::wstring> seen;
    result.reserve(raw.size());
    for (const RawItem& item : raw) {
        const std::wstring name = item.name;
        bool dup = false;
        for (const std::wstring& s : seen) {
            if (_wcsicmp(s.c_str(), name.c_str()) == 0) {
                dup = true;
                break;
            }
        }
        if (dup)
            continue;
        seen.push_back(name);

        ServiceEntry entry;
        entry.name = name;
        entry.display_name = item.display;
        entry.pid = item.sp.dwProcessId;
        entry.state = map_state(item.sp.dwCurrentState);
        entry.can_stop = (item.sp.dwControlsAccepted & SERVICE_ACCEPT_STOP) != 0;
        entry.can_pause = (item.sp.dwControlsAccepted & SERVICE_ACCEPT_PAUSE_CONTINUE) != 0;

        SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS);
        if (svc) {
            DWORD needed = 0;
            QueryServiceConfigW(svc, nullptr, 0, &needed);
            if (needed > 0) {
                std::vector<BYTE> cfg_buf(needed);
                auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cfg_buf.data());
                if (QueryServiceConfigW(svc, cfg, needed, &needed)) {
                    entry.group = cfg->lpLoadOrderGroup ? cfg->lpLoadOrderGroup : L"";
                    entry.start_type = start_type_label(cfg->dwStartType);
                    if (cfg->dwStartType == SERVICE_AUTO_START) {
                        SERVICE_DELAYED_AUTO_START_INFO delayed{};
                        DWORD got = 0;
                        if (QueryServiceConfig2W(svc, SERVICE_CONFIG_DELAYED_AUTO_START_INFO,
                                                 reinterpret_cast<LPBYTE>(&delayed), sizeof(delayed),
                                                 &got) &&
                            delayed.fDelayedAutostart)
                            entry.start_type = L"Automatic (Delayed)";
                    }
                }
            }
            DWORD desc_needed = 0;
            QueryServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, nullptr, 0, &desc_needed);
            if (desc_needed > 0) {
                std::vector<BYTE> desc_buf(desc_needed);
                auto* desc = reinterpret_cast<SERVICE_DESCRIPTIONW*>(desc_buf.data());
                if (QueryServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, desc_buf.data(), desc_needed,
                                         &desc_needed) &&
                    desc->lpDescription)
                    entry.description = trim_copy(desc->lpDescription);
            }
            SERVICE_STATUS_PROCESS sp{};
            if (query_status(svc, sp)) {
                entry.state = map_state(sp.dwCurrentState);
                entry.pid = sp.dwProcessId;
                entry.can_stop = (sp.dwControlsAccepted & SERVICE_ACCEPT_STOP) != 0;
                entry.can_pause = (sp.dwControlsAccepted & SERVICE_ACCEPT_PAUSE_CONTINUE) != 0;
            }
            CloseServiceHandle(svc);
        }
        if (entry.start_type.empty())
            entry.start_type = L"Unknown";
        result.push_back(std::move(entry));
    }
    CloseServiceHandle(scm);

    std::sort(result.begin(), result.end(), [](const ServiceEntry& a, const ServiceEntry& b) {
        const wchar_t* da = a.display_name.empty() ? a.name.c_str() : a.display_name.c_str();
        const wchar_t* db = b.display_name.empty() ? b.name.c_str() : b.display_name.c_str();
        const int c = _wcsicmp(da, db);
        if (c != 0)
            return c < 0;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return result;
}

ActionResult service_start(const std::wstring& name)
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    if (name.empty())
        return { false, L"Service name is empty" };
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm)
        return { false, L"Could not open Service Control Manager: " + scm_error(GetLastError()) };
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(scm);
        return { false, L"Could not open service: " + scm_error(err) };
    }
    SERVICE_STATUS_PROCESS sp{};
    if (query_status(svc, sp) && sp.dwCurrentState == SERVICE_RUNNING) {
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        return { true, L"Service " + name + L" is already running" };
    }
    if (!StartServiceW(svc, 0, nullptr)) {
        const DWORD err = GetLastError();
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        if (err == ERROR_SERVICE_ALREADY_RUNNING)
            return { true, L"Service " + name + L" is already running" };
        return { false, L"Could not start service: " + scm_error(err) };
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return { true, L"Started service " + name };
}

namespace {

ActionResult stop_service_impl(const std::wstring& name)
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm)
        return { false, L"Could not open Service Control Manager: " + scm_error(GetLastError()) };
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(scm);
        return { false, L"Could not open service: " + scm_error(err) };
    }
    SERVICE_STATUS_PROCESS sp{};
    if (query_status(svc, sp) && sp.dwCurrentState == SERVICE_STOPPED) {
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        return { true, L"Service " + name + L" is already stopped" };
    }
    SERVICE_STATUS status{};
    if (!ControlService(svc, SERVICE_CONTROL_STOP, &status)) {
        const DWORD err = GetLastError();
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        if (err == ERROR_SERVICE_NOT_ACTIVE)
            return { true, L"Service " + name + L" is already stopped" };
        return { false, L"Could not stop service: " + scm_error(err) };
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return { true, L"Stop requested for service " + name };
}

} // namespace

ActionResult service_stop(const std::wstring& name)
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    if (name.empty())
        return { false, L"Service name is empty" };
    return stop_service_impl(name);
}

ActionResult service_restart(const std::wstring& name)
{
    if (action_is_dev_blocked())
        return { false, L"Blocked in DEV sandbox" };
    if (name.empty())
        return { false, L"Service name is empty" };

    // Stop (tolerating an already stopped service), wait for SERVICE_STOPPED,
    // then start.
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm)
        return { false, L"Could not open Service Control Manager: " + scm_error(GetLastError()) };
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_STOP | SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(scm);
        return { false, L"Could not open service: " + scm_error(err) };
    }
    SERVICE_STATUS_PROCESS sp{};
    if (!query_status(svc, sp)) {
        const DWORD err = GetLastError();
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        return { false, L"Could not query service status: " + scm_error(err) };
    }
    if (sp.dwCurrentState != SERVICE_STOPPED) {
        SERVICE_STATUS status{};
        if (!ControlService(svc, SERVICE_CONTROL_STOP, &status)) {
            const DWORD err = GetLastError();
            if (err != ERROR_SERVICE_NOT_ACTIVE) {
                CloseServiceHandle(svc);
                CloseServiceHandle(scm);
                return { false, L"Could not stop service: " + scm_error(err) };
            }
        }
        bool stopped = false;
        for (int i = 0; i < 80; ++i) {
            if (query_status(svc, sp) && sp.dwCurrentState == SERVICE_STOPPED) {
                stopped = true;
                break;
            }
            Sleep(100);
        }
        if (!stopped) {
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return { false, L"Timed out waiting for service " + name + L" to stop" };
        }
    }
    if (!StartServiceW(svc, 0, nullptr)) {
        const DWORD err = GetLastError();
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        if (err == ERROR_SERVICE_ALREADY_RUNNING)
            return { true, L"Restarted service " + name };
        return { false, L"Could not start service: " + scm_error(err) };
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return { true, L"Restarted service " + name };
}

void open_services_console()
{
    ShellExecuteW(nullptr, L"open", L"services.msc", nullptr, nullptr, SW_SHOWNORMAL);
}

const wchar_t* service_state_label(ServiceState state)
{
    switch (state) {
    case ServiceState::Stopped: return L"Stopped";
    case ServiceState::StartPending: return L"Starting";
    case ServiceState::StopPending: return L"Stopping";
    case ServiceState::Running: return L"Running";
    case ServiceState::ContinuePending: return L"Continuing";
    case ServiceState::PausePending: return L"Pausing";
    case ServiceState::Paused: return L"Paused";
    default: return L"Unknown";
    }
}

} // namespace platform
