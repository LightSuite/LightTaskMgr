#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Pure process/group model shared by the engine and every UI page. Win32-free.
namespace core {

enum class ProcessCategory { App, Background, Windows };

struct ProcessFlags {
    static constexpr uint32_t Elevated = 1u << 0;  // token is elevated
    static constexpr uint32_t Efficient = 1u << 1; // EcoQoS / efficiency mode active
    static constexpr uint32_t Suspended = 1u << 2; // all threads suspended (NtQuerySystemInformation)
    static constexpr uint32_t Wow64 = 1u << 3;     // 32-bit process on 64-bit Windows
    static constexpr uint32_t Protected = 1u << 4; // protected system process (action guard)
};

struct ProcessInfo {
    uint32_t pid = 0;
    uint32_t ppid = 0;
    std::wstring name;         // exe file name, e.g. L"msedge.exe" (or L"System")
    std::wstring display_name; // friendly app name (file description / group name)
    std::wstring path;         // full image path when readable
    std::wstring description;
    std::wstring company;
    std::wstring user;         // DOMAIN\User or L"SYSTEM"
    std::wstring cmdline;
    uint64_t working_set = 0;       // bytes
    uint64_t peak_working_set = 0;  // bytes, lifetime peak working set (0 = unavailable)
    uint64_t private_bytes = 0;     // bytes (private working set / commit)
    double cpu_percent = 0.0;    // 0..100 * logical cores normalized to total CPU
    uint64_t cpu_time_100ns = 0; // cumulative kernel + user time
    uint64_t disk_read_bps = 0;  // bytes/sec
    uint64_t disk_write_bps = 0; // bytes/sec
    uint64_t net_sent_bps = 0;   // bytes/sec (best effort; see net_known)
    uint64_t net_recv_bps = 0;
    bool net_known = false; // false -> render "—" for network
    double gpu_percent = 0.0; // 0..100 (PDH GPU Engine; 0 when unavailable)
    uint32_t threads = 0;
    uint32_t handles = 0;
    uint32_t session = 0;
    uint32_t priority_class = 0; // Win32 priority class value (NORMAL_PRIORITY_CLASS etc.)
    uint64_t start_time_ms = 0;  // Unix epoch ms (0 when unknown)
    uint32_t flags = 0;          // ProcessFlags bitmask
    ProcessCategory category = ProcessCategory::Background;
};

// Aggregate resource usage (snapshot totals, group aggregates, user sessions).
struct Agg {
    double cpu_percent = 0.0;
    uint64_t mem_bytes = 0;
    double mem_percent = 0.0;
    double disk_percent = 0.0;
    uint64_t disk_read_bps = 0;
    uint64_t disk_write_bps = 0;
    double net_percent = 0.0;
    uint64_t net_sent_bps = 0;
    uint64_t net_recv_bps = 0;
    double gpu_percent = 0.0;
    double npu_percent = 0.0;
    bool npu_known = false;
    uint64_t peak_working_set = 0; // max member lifetime peak working set (bytes)
    uint64_t cpu_time_100ns = 0;   // sum of member cumulative kernel + user time
    uint32_t process_count = 0;
    uint32_t thread_count = 0;
    uint32_t handle_count = 0;
};

// Top-level window info (optional best-effort list used for grouping).
struct WindowInfo {
    uint32_t pid = 0;
    uintptr_t hwnd = 0;
    std::wstring title;
    std::wstring class_name;
};

// One row in the Processes/Users group tree.
struct AppGroup {
    std::wstring name;         // stable key / exe or group name
    std::wstring display_name; // friendly label
    std::wstring publisher;
    ProcessCategory category = ProcessCategory::App;
    std::vector<uint32_t> pids;
    bool expanded = false;
    Agg aggregate;
    uint32_t status_flags = 0; // OR of member ProcessFlags (efficient/suspended/elevated)
    uint32_t main_pid = 0;     // pid of the main/first member
};

struct Snapshot {
    uint64_t timestamp_ms = 0; // Unix epoch ms
    Agg totals;
    std::vector<ProcessInfo> processes;
    std::vector<AppGroup> groups;
    std::vector<WindowInfo> windows;
};

// Stable process identity across snapshots: PID alone can be reused by a new
// process after exit, so selection/actions/dialogs carry creation time too.
struct ProcessIdentity {
    uint32_t pid = 0;
    uint64_t start_time_ms = 0;
    bool empty() const { return pid == 0; }
    bool operator==(const ProcessIdentity& other) const
    {
        return pid == other.pid && start_time_ms == other.start_time_ms;
    }
    bool operator!=(const ProcessIdentity& other) const { return !(*this == other); }
};

ProcessIdentity process_identity(const ProcessInfo& p);
const ProcessInfo* find_process_identity(const Snapshot& s, const ProcessIdentity& id);

// Visible status severity rank shared by every table comparator (Suspended >
// Efficient > normal; flags without a visible status badge rank as normal).
int status_sort_rank(uint32_t flags);

// Order used by the Processes and Details tables.
enum class ProcessSortKey {
    Name,
    Pid,
    Status,
    Cpu,
    Memory,
    Disk,
    Net,
    Gpu,
    User,
    Threads,
    Handles,
    Priority,
    Path,
    PeakWorkingSet,
    CpuTime
};

// True for system-protected processes that must never be terminated/suspended
// (pid 0/4, System, Registry, Memory Compression, csrss, wininit, winlogon,
// services, lsass, smss, dwm, fontdrvhost).
bool is_protected_process(const ProcessInfo& p);

// True when `parent` is a valid structural parent of `child`: matching ppid,
// non-zero/distinct pid, and parent did not start after child (rejects stale
// ppid links created by PID reuse after the original parent exited).
bool valid_process_parent(const ProcessInfo& child, const ProcessInfo& parent);

// Human-readable label for a Win32 priority class value (Idle, Below normal,
// Normal, Above normal, High, Realtime; unknown -> "Unknown").
std::wstring priority_class_label(uint32_t priority_class);

// Assigns categories and rebuilds `groups` + `totals` from `processes`:
// Apps = windowed/grouped user apps; Background = remaining non-Windows;
// Windows = system processes. Preserves existing `expanded` flags by group name.
void rebuild_groups(Snapshot& s);

void sort_processes(std::vector<ProcessInfo>& processes, ProcessSortKey key, bool desc);
void sort_groups(std::vector<AppGroup>& groups, ProcessSortKey key, bool desc);

const ProcessInfo* find_process(const Snapshot& s, uint32_t pid);
ProcessInfo* find_process(Snapshot& s, uint32_t pid);

} // namespace core
