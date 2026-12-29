#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Performance page data: current values, static labels and 60-sample history.
namespace platform {
//
//
// History arrays are 60 samples of one value each:
//   index 0 = NEWEST sample, index 59 = OLDEST sample.
// Each sample shifts existing values toward higher indices (59 is dropped) and
// writes the fresh value at index 0. Graph painters draw from oldest (59) on
// the left to newest (0) on the right.
struct DiskPerf {
    std::wstring label;    // e.g. "Disk 0 (C: D:)"
    std::wstring model;    // e.g. "Samsung SSD 990 PRO 2TB"
    std::wstring bus;      // "NVMe", "SATA", "USB", ...
    std::wstring type_text; // e.g. "SSD (NVMe)", "SSD (SATA)", "HDD (SATA)"
    bool is_ssd = false;
    uint64_t capacity_bytes = 0;  // 0 when unknown
    uint64_t formatted_bytes = 0; // sum of formatted volumes on the disk
    bool system_disk = false;
    bool page_file = false;
    double active_percent = 0.0;
    uint64_t read_bps = 0;
    uint64_t write_bps = 0;
    double avg_response_ms = 0.0;
    // Per-disk 60-sample history (index 0 newest): active %, read MB/s, write MB/s.
    float active_hist[60] = {};
    float read_hist[60] = {};
    float write_hist[60] = {};
};

struct NetPerf {
    std::wstring name;        // e.g. "Ethernet"
    std::wstring description; // adapter description
    std::wstring connection_type; // "Ethernet", "Wi-Fi", "Other"
    std::wstring ipv4;        // first non-link-local unicast address
    std::wstring ipv6;        // first non-link-local unicast address
    uint64_t link_bps = 0;    // link speed in bits/sec
    bool up = false;          // operational link up
    uint64_t sent_bps = 0;    // bytes/sec
    uint64_t recv_bps = 0;    // bytes/sec
    double util_percent = 0.0;
    // Per-adapter 60-sample throughput history in Mbps (index 0 newest).
    float sent_hist[60] = {};
    float recv_hist[60] = {};
};

struct GpuEnginePerf {
    std::wstring name; // "3D", "Copy", "Compute", "VideoDecode", ...
    double util_percent = 0.0;
    float hist[60] = {}; // % utilization, index 0 newest
};

struct GpuPerf {
    std::wstring name;
    double util_percent = 0.0;
    uint64_t dedicated_bytes = 0;       // used dedicated memory
    uint64_t shared_bytes = 0;          // used shared memory
    uint64_t dedicated_total_bytes = 0; // total dedicated memory
    uint64_t shared_total_bytes = 0;    // total shared memory
    std::wstring driver_version;
    std::wstring driver_date;
    std::wstring directx_version; // empty when unknown
    std::wstring pci_location;    // empty when unknown
    uint64_t hardware_reserved_bytes = 0; // 0 when unknown
    double temperature_c = 0.0;           // 0 when unknown
    // Per-adapter 60-sample history (index 0 newest): utilization %,
    // dedicated used % of total, shared used % of total.
    float util_hist[60] = {};
    float dedicated_used_hist[60] = {};
    float shared_used_hist[60] = {};
    std::vector<GpuEnginePerf> engines;
};

struct PerformanceData {
    // CPU
    double cpu_percent = 0.0;
    uint32_t cpu_speed_mhz = 0; // current/effective speed
    std::vector<double> per_core_percent;
    std::wstring cpu_model;
    uint32_t cpu_base_mhz = 0;
    int sockets = 1;
    int cores = 0;
    int logical = 0;
    int l1_kb = 0;
    int l2_kb = 0;
    int l3_kb = 0;
    bool virtualization = false;
    std::wstring virtualization_text; // e.g. "Enabled" / "Disabled"

    // Memory
    uint64_t mem_total = 0;
    uint64_t mem_used = 0;
    uint64_t mem_available = 0;
    uint64_t mem_committed = 0;
    uint64_t mem_commit_limit = 0;
    uint64_t mem_cached = 0;
    uint64_t mem_hardware_reserved = 0;
    uint64_t mem_paged_pool = 0;
    uint64_t mem_nonpaged_pool = 0;
    double mem_used_percent = 0.0;
    uint32_t mem_speed_mhz = 0; // configured memory speed in MT/s, 0 when unknown
    int mem_slots = 0;          // total slots reported by SMBIOS, 0 when unknown
    int mem_slots_used = 0;
    std::wstring mem_type;        // "DDR4", "DDR5", ... empty when unknown
    std::wstring mem_form_factor; // "DIMM", "SODIMM", "Row of chips", empty when unknown

    // System
    uint64_t uptime_ms = 0;
    uint32_t process_count = 0;
    uint32_t thread_count = 0;
    uint32_t handle_count = 0;

    // Devices
    std::vector<DiskPerf> disks;
    std::vector<NetPerf> nets;
    std::vector<GpuPerf> gpus;
    bool npu_present = false;
    double npu_percent = 0.0;
    // Per-process GPU% summed across engines (PID -> 0..100), from the same
    // GPU Engine PDH sample as gpus. Empty until the first GPU sample lands.
    std::unordered_map<uint32_t, double> gpu_by_pid;

    // 60-sample history rings (index 0 = newest, index 59 = oldest; 0..100 %).
    static constexpr int kMaxCoreHistory = 64;
    float per_core_hist[kMaxCoreHistory][60] = {}; // per logical processor, % utilization
    float cpu_hist[60] = {};
    float mem_hist[60] = {};
    float disk_hist[60] = {};
    float net_hist[60] = {};
    float gpu_hist[60] = {};
    float npu_hist[60] = {};
    float disk_read_hist[60] = {};  // MB/s
    float disk_write_hist[60] = {}; // MB/s
    float net_sent_hist[60] = {};   // Mbps
    float net_recv_hist[60] = {};   // Mbps
};

// Total physical RAM in bytes (cheap; no PDH/counter work).
uint64_t physical_memory_total_bytes();

// Samples system performance for the Performance page (implemented by engine).
class PerformanceSampler {
public:
    PerformanceSampler();
    ~PerformanceSampler();
    PerformanceSampler(const PerformanceSampler&) = delete;
    PerformanceSampler& operator=(const PerformanceSampler&) = delete;

    const PerformanceData& sample();
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace platform
