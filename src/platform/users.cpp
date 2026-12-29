#include "users.h"

#include "util.h"

#include <algorithm>
#include <wtsapi32.h>

namespace {

const wchar_t* connect_state_text(WTS_CONNECTSTATE_CLASS state)
{
    switch (state) {
    case WTSActive: return L"Active";
    case WTSConnected: return L"Connected";
    case WTSConnectQuery: return L"Query";
    case WTSShadow: return L"Shadow";
    case WTSDisconnected: return L"Disconnected";
    case WTSIdle: return L"Idle";
    case WTSListen: return L"Listen";
    case WTSReset: return L"Reset";
    case WTSDown: return L"Down";
    case WTSInit: return L"Init";
    default: return L"Unknown";
    }
}

std::wstring query_string(WTS_SESSION_INFO& session, WTS_INFO_CLASS info)
{
    LPWSTR value = nullptr;
    DWORD bytes = 0;
    std::wstring result;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session.SessionId, info, &value,
                                    &bytes) &&
        value) {
        result = value;
        WTSFreeMemory(value);
    }
    return result;
}

} // namespace

std::vector<UserSession> enumerate_user_sessions(const core::Snapshot& snapshot)
{
    std::vector<UserSession> sessions;
    PWTS_SESSION_INFOW raw = nullptr;
    DWORD count = 0;
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &raw, &count) || !raw)
        return sessions;

    for (DWORD i = 0; i < count; ++i) {
        WTS_SESSION_INFOW& si = raw[i];
        const DWORD session_id = si.SessionId;
        // Session 0 hosts services and is never a user session.
        if (session_id == 0)
            continue;

        const std::wstring user = query_string(si, WTSUserName);
        if (user.empty())
            continue;
        const std::wstring domain = query_string(si, WTSDomainName);

        UserSession out;
        out.session_id = static_cast<uint32_t>(session_id);
        out.user = domain.empty() ? user : domain + L"\\" + user;
        WTS_CONNECTSTATE_CLASS cs = WTSActive;
        {
            LPWSTR value = nullptr;
            DWORD bytes = 0;
            if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session_id, WTSConnectState,
                                            &value, &bytes) &&
                value && bytes >= sizeof(WTS_CONNECTSTATE_CLASS)) {
                cs = *reinterpret_cast<WTS_CONNECTSTATE_CLASS*>(value);
            }
            if (value)
                WTSFreeMemory(value);
        }
        out.state = connect_state_text(cs);
        out.active = cs == WTSActive;

        for (const core::ProcessInfo& p : snapshot.processes) {
            if (p.session != out.session_id)
                continue;
            out.pids.push_back(p.pid);
            out.cpu_percent += p.cpu_percent;
            out.mem_bytes += p.working_set;
            out.disk_read_bps += p.disk_read_bps;
            out.disk_write_bps += p.disk_write_bps;
            out.net_sent_bps += p.net_sent_bps;
            out.net_recv_bps += p.net_recv_bps;
            out.gpu_percent += p.gpu_percent;
        }
        sessions.push_back(std::move(out));
    }
    WTSFreeMemory(raw);

    std::sort(sessions.begin(), sessions.end(), [](const UserSession& a, const UserSession& b) {
        return a.session_id < b.session_id;
    });
    return sessions;
}
