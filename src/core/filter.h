#pragma once

#include <cstdint>
#include <string>

#include "process_model.h"

// Shared search/filter language for Processes, Details, Services and Startup:
//   plain text        matches name/display/company/path/pid (case-insensitive)
//   cpu>N             cpu_percent greater than N (also cpu>=N)
//   mem>N             working set greater than N MB
//   pid:N             exact pid
//   user:X            user contains X
//   disk>N            disk read+write bytes/sec greater than N MB/s
//   gpu>N             gpu_percent greater than N
//   net>N             network sent+recv greater than N Mbps
// Invalid tokens are ignored gracefully (treated as plain text).
struct ProcessFilter {
    std::wstring text;
    bool has_cpu = false;
    double min_cpu = 0.0;
    bool has_mem = false;
    uint64_t min_mem_bytes = 0;
    bool has_pid = false;
    uint32_t pid = 0;
    bool has_user = false;
    std::wstring user;
    bool has_disk = false;
    uint64_t min_disk_bps = 0;
    bool has_gpu = false;
    double min_gpu = 0.0;
    bool has_net = false;
    uint64_t min_net_bps = 0;

    bool empty() const;
};

ProcessFilter parse_filter(const std::wstring& query);

// Full process match (text + numeric clauses).
bool matches_process(const ProcessFilter& f, const core::ProcessInfo& p);

// Text clause against explicit fields (name/display/company/path/pid).
bool matches_text(const ProcessFilter& f, const std::wstring& name, const std::wstring& display,
                  const std::wstring& company, const std::wstring& path, uint32_t pid);

// Text clause against one haystack (services, startup entries); numeric clauses
// are ignored.
bool matches_plain(const ProcessFilter& f, const std::wstring& haystack);
