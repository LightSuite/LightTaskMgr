#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "../core/process_model.h"

// WTS session (Users page) aggregated from the latest process snapshot.
struct UserSession {
    uint32_t session_id = 0;
    std::wstring user;   // DOMAIN\User
    std::wstring state;  // "Active", "Connected", "Disconnected", ...
    bool active = false;
    std::vector<uint32_t> pids;
    double cpu_percent = 0.0;
    uint64_t mem_bytes = 0;
    uint64_t disk_read_bps = 0;
    uint64_t disk_write_bps = 0;
    uint64_t net_sent_bps = 0;
    uint64_t net_recv_bps = 0;
    double gpu_percent = 0.0;
};

// Enumerates interactive WTS sessions and aggregates the given process list.
std::vector<UserSession> enumerate_user_sessions(const core::Snapshot& snapshot);
