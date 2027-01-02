#include "performance.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "util.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <cstddef>
#include <map>
#include <netioapi.h>
#include <iphlpapi.h>
#include <iptypes.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <unordered_map>
#include <vector>
#include <winioctl.h>
#include <winternl.h>

#include <dxgi.h>

extern "C" {
NTSTATUS NTAPI NtPowerInformation(ULONG InformationClass, PVOID InputBuffer,
                                  ULONG InputBufferLength, PVOID OutputBuffer,
                                  ULONG OutputBufferLength);
}

namespace platform {
namespace {

constexpr ULONG kProcessorInformationClass = 11;

struct ProcessorPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

// IID_IDXGIFactory1 (avoid dxguid linkage).
const GUID kIidDxgiFactory1 = { 0x770aae78,
                                0xf26f,
                                0x4dba,
                                { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

template <size_t N>
void shift_history(float (&arr)[N], float newest)
{
    for (size_t i = N - 1; i > 0; --i)
        arr[i] = arr[i - 1];
    arr[0] = newest;
}

std::wstring bus_type_label(int bus)
{
    switch (bus) {
    case 1: return L"SCSI";
    case 2: return L"ATAPI";
    case 3: return L"ATA";
    case 4: return L"1394";
    case 5: return L"SSA";
    case 6: return L"Fibre";
    case 7: return L"USB";
    case 8: return L"RAID";
    case 9: return L"iSCSI";
    case 10: return L"SAS";
    case 11: return L"SATA";
    case 12: return L"SD";
    case 13: return L"MMC";
    case 14: return L"Virtual";
    case 15: return L"FileBackedVirtual";
    case 16: return L"StorageSpaces";
    case 17: return L"NVMe";
    case 18: return L"SCM";
    case 19: return L"UFS";
    default: return L"Unknown";
    }
}

bool read_counter_array(PDH_HCOUNTER counter,
                        std::vector<std::pair<std::wstring, double>>& out)
{
    out.clear();
    if (!counter)
        return false;
    DWORD buf_size = 0;
    DWORD item_count = 0;
    constexpr PDH_STATUS kMoreData = static_cast<PDH_STATUS>(0x800007D2u);
    PDH_STATUS st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &buf_size, &item_count,
                                                 nullptr);
    if (st != kMoreData || buf_size == 0 || item_count == 0)
        return false;
    std::vector<BYTE> buf(buf_size);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &buf_size, &item_count, items);
    if (st != ERROR_SUCCESS)
        return false;
    out.reserve(item_count);
    for (DWORD i = 0; i < item_count; ++i) {
        const PDH_FMT_COUNTERVALUE_ITEM_W& item = items[i];
        if (item.FmtValue.CStatus != 0 && item.FmtValue.CStatus != 1)
            continue;
        if (!item.szName)
            continue;
        out.emplace_back(item.szName, item.FmtValue.doubleValue);
    }
    return true;
}

bool parse_luid_key(const std::wstring& instance, uint64_t& key)
{
    const std::wstring low = lower_copy(instance);
    const size_t p = low.find(L"luid_0x");
    if (p == std::wstring::npos)
        return false;
    wchar_t* end = nullptr;
    const unsigned long long low_part = std::wcstoull(low.c_str() + p + 7, &end, 16);
    if (!end)
        return false;
    if (end[0] != L'_' || end[1] != L'0' || (end[2] != L'x' && end[2] != L'X'))
        return false;
    wchar_t* end2 = nullptr;
    const unsigned long long second = std::wcstoull(end + 3, &end2, 16);
    if (end2 == end + 3)
        return false;
    // PDH instance names print the LUID as 0x<HighPart>_0x<LowPart>, while
    // DXGI exposes LowPart/HighPart separately; key them as High<<32|Low.
    key = ((low_part & 0xffffffffULL) << 32) | (second & 0xffffffffULL);
    return true;
}

uint64_t luid_key_from_parts(uint32_t low, uint32_t high)
{
    return (static_cast<uint64_t>(high) << 32) | low;
}

std::wstring reg_read_string(HKEY root, const wchar_t* subkey, const wchar_t* value)
{
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &h) != ERROR_SUCCESS || !h)
        return std::wstring();
    wchar_t buf[1024] = {};
    DWORD type = 0;
    DWORD size = sizeof(buf);
    const LSTATUS st = RegQueryValueExW(h, value, nullptr, &type, reinterpret_cast<LPBYTE>(buf),
                                        &size);
    RegCloseKey(h);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return std::wstring();
    std::wstring out(buf, size / sizeof(wchar_t));
    while (!out.empty() && out.back() == L'\0')
        out.pop_back();
    return trim_copy(out);
}

uint32_t reg_read_dword(HKEY root, const wchar_t* subkey, const wchar_t* value, uint32_t fallback)
{
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &h) != ERROR_SUCCESS || !h)
        return fallback;
    DWORD data = 0;
    DWORD type = 0;
    DWORD size = sizeof(data);
    const LSTATUS st = RegQueryValueExW(h, value, nullptr, &type, reinterpret_cast<LPBYTE>(&data),
                                        &size);
    RegCloseKey(h);
    if (st != ERROR_SUCCESS)
        return fallback;
    if (type == REG_DWORD && size >= sizeof(DWORD))
        return data;
    if (type == REG_SZ) {
        wchar_t buf[64] = {};
        if (size >= sizeof(wchar_t) && size <= sizeof(buf)) {
            memcpy(buf, &data, std::min<size_t>(size, sizeof(buf) - sizeof(wchar_t)));
            return static_cast<uint32_t>(std::wcstoul(buf, nullptr, 10));
        }
    }
    return fallback;
}

std::wstring read_offset_string(const BYTE* buffer, size_t buffer_size, DWORD offset)
{
    if (offset == 0 || offset >= buffer_size)
        return std::wstring();
    const char* s = reinterpret_cast<const char*>(buffer + offset);
    const size_t max_len = buffer_size - offset;
    size_t len = 0;
    while (len < max_len && s[len] != '\0')
        ++len;
    if (len == 0)
        return std::wstring();
    std::wstring out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i)
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(s[i])));
    return trim_copy(out);
}

struct SmbiosMemory {
    uint64_t installed_bytes = 0;
    int slots_total = 0;
    int slots_used = 0;
    uint32_t speed_mts = 0;
    std::wstring type;
    std::wstring form_factor;
    bool loaded = false;
};

const wchar_t* smbios_mem_type(uint8_t code)
{
    switch (code) {
    case 0x18: return L"DDR3";
    case 0x1A: return L"DDR4";
    case 0x1B: return L"LPDDR";
    case 0x1C: return L"LPDDR2";
    case 0x1D: return L"LPDDR3";
    case 0x1E: return L"LPDDR4";
    case 0x20: return L"HBM";
    case 0x21: return L"HBM2";
    case 0x22: return L"DDR5";
    case 0x23: return L"LPDDR5";
    case 0x24: return L"HBM3";
    default: return L"";
    }
}

const wchar_t* smbios_form_factor(uint8_t code)
{
    switch (code) {
    case 0x09: return L"DIMM";
    case 0x0A: return L"TSOP";
    case 0x0D: return L"SODIMM";
    case 0x0E: return L"SRDIMM";
    case 0x10: return L"Row of chips";
    case 0x0B: return L"Row of chips";
    default: return L"";
    }
}

SmbiosMemory read_smbios_memory()
{
    SmbiosMemory out;
    const DWORD sig = 0x52534D42; // 'RSMB' (Raw SMBIOS firmware table provider)
    const UINT size = GetSystemFirmwareTable(sig, 0, nullptr, 0);
    if (size < 8 + 4)
        return out;
    std::vector<BYTE> buf(size);
    if (GetSystemFirmwareTable(sig, 0, buf.data(), size) != size)
        return out;
    const DWORD used = *reinterpret_cast<const DWORD*>(buf.data() + 4);
    const size_t start = 8;
    const size_t end = std::min<size_t>(size, start + used);
    size_t p = start;
    while (p + 4 <= end) {
        const uint8_t type = buf[p];
        const uint8_t len = buf[p + 1];
        if (type == 127)
            break;
        if (len < 4 || p + len > end)
            break;
        const BYTE* d = buf.data() + p;
        if (type == 17) {
            ++out.slots_total;
            uint64_t bytes = 0;
            if (len > 0x0D) {
                const uint16_t sz = static_cast<uint16_t>(d[0x0C] | (d[0x0D] << 8));
                if (sz == 0xFFFF)
                    bytes = 0; // unknown
                else if (sz & 0x8000)
                    bytes = static_cast<uint64_t>(sz & 0x7FFF) * 1024ULL;
                else
                    bytes = static_cast<uint64_t>(sz) * 1024ULL * 1024ULL;
            }
            if (bytes > 0) {
                ++out.slots_used;
                out.installed_bytes += bytes;
                if (len > 0x0E && out.form_factor.empty())
                    out.form_factor = smbios_form_factor(d[0x0E]);
                if (len > 0x12 && out.type.empty())
                    out.type = smbios_mem_type(d[0x12]);
                uint32_t speed = 0;
                if (len > 0x21)
                    speed = static_cast<uint32_t>(d[0x20] | (d[0x21] << 8));
                if (speed == 0 && len > 0x16)
                    speed = static_cast<uint32_t>(d[0x15] | (d[0x16] << 8));
                if (speed > 0)
                    out.speed_mts = std::max(out.speed_mts, speed);
            }
        }
        // Skip formatted area then the string-set (ends with an empty string).
        size_t q = p + len;
        while (q < end) {
            if (buf[q] == 0) {
                ++q;
                if (q >= end || buf[q] == 0) {
                    ++q;
                    break;
                }
            } else {
                ++q;
            }
        }
        if (q <= p)
            break;
        p = q;
    }
    out.loaded = true;
    return out;
}

std::wstring sockaddr_to_string(const SOCKADDR* sa)
{
    if (!sa)
        return std::wstring();
    wchar_t buf[80] = {};
    DWORD len = sizeof(buf) / sizeof(buf[0]);
    const INT family = sa->sa_family;
    if (family == AF_INET) {
        const auto* sin = reinterpret_cast<const SOCKADDR_IN*>(sa);
        if (InetNtopW(AF_INET, const_cast<IN_ADDR*>(&sin->sin_addr), buf, len))
            return buf;
    } else if (family == AF_INET6) {
        const auto* sin6 = reinterpret_cast<const SOCKADDR_IN6*>(sa);
        if (sin6->sin6_addr.s6_addr[0] == 0xFE && (sin6->sin6_addr.s6_addr[1] & 0xC0) == 0x80)
            return std::wstring(); // link-local
        if (InetNtopW(AF_INET6, const_cast<IN6_ADDR*>(&sin6->sin6_addr), buf, len))
            return buf;
    }
    return std::wstring();
}

} // namespace

struct PerformanceSampler::Impl {
    PerformanceData data;
    bool initialized = false;

    // CPU
    struct CoreTimes {
        LARGE_INTEGER idle{};
        LARGE_INTEGER kernel{};
        LARGE_INTEGER user{};
    };
    std::vector<CoreTimes> prev_cores;
    bool cpu_primed = false;

    // Disks
    struct DiskBase {
        uint64_t wall_ms = 0;
        LARGE_INTEGER bytes_read{};
        LARGE_INTEGER bytes_written{};
        LARGE_INTEGER idle_time{};
        LARGE_INTEGER query_time{};
        LARGE_INTEGER read_time{};
        LARGE_INTEGER write_time{};
        uint32_t read_count = 0;
        uint32_t write_count = 0;
    };
    std::unordered_map<int, DiskBase> disk_prev;
    struct DiskHistory {
        float active[60] = {};
        float read[60] = {};
        float write[60] = {};
    };
    std::unordered_map<int, DiskHistory> disk_histories;
    struct DiskStaticInfo {
        std::wstring type_text;
        bool is_ssd = false;
        uint64_t capacity_bytes = 0;
        uint64_t formatted_bytes = 0;
        bool system_disk = false;
        bool page_file = false;
    };
    std::unordered_map<int, DiskStaticInfo> disk_static;

    // Network
    struct NetBase {
        uint64_t in_octets = 0;
        uint64_t out_octets = 0;
    };
    std::unordered_map<ULONG, NetBase> net_prev;
    struct NetHistory {
        float sent[60] = {};
        float recv[60] = {};
    };
    std::unordered_map<ULONG, NetHistory> net_histories;
    bool net_addr_loaded = false;
    std::unordered_map<ULONG, std::pair<std::wstring, std::wstring>> net_addresses; // ifIndex -> (v4, v6)

    // GPU histories (keyed by adapter LUID key)
    struct GpuHistory {
        float util[60] = {};
        float dedicated[60] = {};
        float shared[60] = {};
    };
    std::unordered_map<uint64_t, GpuHistory> gpu_histories;
    struct EngineHistory {
        float hist[60] = {};
    };
    std::unordered_map<uint64_t, std::unordered_map<std::wstring, EngineHistory>> engine_histories;

    // Static memory facts from SMBIOS (cached once).
    SmbiosMemory smbios_mem;

    // PDH
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER gpu_engine = nullptr;
    PDH_HCOUNTER gpu_memory = nullptr;
    PDH_HCOUNTER gpu_memory_shared = nullptr;
    PDH_HCOUNTER npu_engine = nullptr;
    PDH_HCOUNTER pool_paged = nullptr;
    PDH_HCOUNTER pool_nonpaged = nullptr;
    bool pdh_gpu_engine_ok = false;
    bool pdh_gpu_memory_ok = false;
    bool pdh_gpu_memory_shared_ok = false;
    bool pdh_npu_ok = false;
    bool pdh_pool_paged_ok = false;
    bool pdh_pool_nonpaged_ok = false;
    uint64_t prev_wall_ms = 0;

    ~Impl()
    {
        if (query)
            PdhCloseQuery(query);
    }

    void reset_baselines()
    {
        prev_cores.clear();
        cpu_primed = false;
        disk_prev.clear();
        disk_histories.clear();
        net_prev.clear();
        net_histories.clear();
        net_addr_loaded = false;
        net_addresses.clear();
        gpu_histories.clear();
        engine_histories.clear();
        prev_wall_ms = 0;
    }

    void init_pdh()
    {
        if (initialized)
            return;
        initialized = true;
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS || !query) {
            query = nullptr;
            return;
        }
        if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0,
                                  &gpu_engine) == ERROR_SUCCESS &&
            gpu_engine)
            pdh_gpu_engine_ok = true;
        if (PdhAddEnglishCounterW(query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0,
                                  &gpu_memory) == ERROR_SUCCESS &&
            gpu_memory)
            pdh_gpu_memory_ok = true;
        if (PdhAddEnglishCounterW(query, L"\\GPU Adapter Memory(*)\\Shared Usage", 0,
                                  &gpu_memory_shared) == ERROR_SUCCESS &&
            gpu_memory_shared)
            pdh_gpu_memory_shared_ok = true;
        if (PdhAddEnglishCounterW(query, L"\\NPU Engine(*)\\Utilization Percentage", 0,
                                  &npu_engine) == ERROR_SUCCESS &&
            npu_engine)
            pdh_npu_ok = true;
        if (PdhAddEnglishCounterW(query, L"\\Memory\\Pool Paged Bytes", 0, &pool_paged) ==
                ERROR_SUCCESS &&
            pool_paged)
            pdh_pool_paged_ok = true;
        if (PdhAddEnglishCounterW(query, L"\\Memory\\Pool Nonpaged Bytes", 0, &pool_nonpaged) ==
                ERROR_SUCCESS &&
            pool_nonpaged)
            pdh_pool_nonpaged_ok = true;
        PdhCollectQueryData(query);
    }

    static bool read_single_counter(PDH_HCOUNTER counter, double& out)
    {
        if (!counter)
            return false;
        PDH_FMT_COUNTERVALUE val{};
        if (PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, nullptr, &val) != ERROR_SUCCESS)
            return false;
        if (val.CStatus != 0 && val.CStatus != 1)
            return false;
        out = val.doubleValue;
        return true;
    }

    void sample_static_cpu()
    {
        // CPU model + base speed from registry.
        std::wstring model = reg_read_string(HKEY_LOCAL_MACHINE,
                                             L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                                             L"ProcessorNameString");
        data.cpu_model = model.empty() ? L"Unknown" : model;
        data.cpu_base_mhz =
            reg_read_dword(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                           L"~MHz", 0);

        // Topology via GetLogicalProcessorInformationEx.
        int cores = 0, l1_kb = 0, l2_kb = 0, l3_kb = 0;
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationAll, nullptr, &len);
        if (len > 0) {
            std::vector<BYTE> buf(len);
            if (GetLogicalProcessorInformationEx(
                    RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()),
                    &len)) {
                BYTE* p = buf.data();
                const BYTE* end = buf.data() + len;
                while (p + sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) <= end) {
                    auto* e = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(p);
                    if (e->Size == 0)
                        break;
                    if (e->Relationship == RelationProcessorCore) {
                        ++cores;
                    } else if (e->Relationship == RelationCache) {
                        const DWORD size = e->Cache.CacheSize;
                        if (e->Cache.Level == 1)
                            l1_kb += static_cast<int>(size / 1024);
                        else if (e->Cache.Level == 2)
                            l2_kb += static_cast<int>(size / 1024);
                        else if (e->Cache.Level == 3)
                            l3_kb += static_cast<int>(size / 1024);
                    }
                    p += e->Size;
                }
            }
        }
        if (cores > 0)
            data.cores = cores;
        data.l1_kb = l1_kb;
        data.l2_kb = l2_kb;
        data.l3_kb = l3_kb;

        // Sockets via RelationProcessorPackage.
        DWORD pkg_len = 0;
        GetLogicalProcessorInformationEx(RelationProcessorPackage, nullptr, &pkg_len);
        if (pkg_len > 0) {
            std::vector<BYTE> buf(pkg_len);
            if (GetLogicalProcessorInformationEx(
                    RelationProcessorPackage,
                    reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &pkg_len)) {
                int sockets = 0;
                BYTE* p = buf.data();
                const BYTE* end = buf.data() + pkg_len;
                while (p + sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) <= end) {
                    auto* e = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(p);
                    if (e->Size == 0)
                        break;
                    ++sockets;
                    p += e->Size;
                }
                if (sockets > 0)
                    data.sockets = sockets;
            }
        }

        int logical = static_cast<int>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
        if (logical <= 0) {
            SYSTEM_INFO si{};
            GetSystemInfo(&si);
            logical = static_cast<int>(si.dwNumberOfProcessors);
        }
        data.logical = std::max(1, logical);
        if (data.cores <= 0)
            data.cores = data.logical;

        data.virtualization = false;
        data.virtualization_text = L"\u2014"; // not measured
    }

    void sample_cpu(uint64_t wall_ms)
    {
        (void)wall_ms;
        const int max_cores = std::max(64, data.logical);
        std::vector<SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION> times(
            static_cast<size_t>(max_cores));
        ULONG ret = 0;
        const NTSTATUS st = NtQuerySystemInformation(
            SystemProcessorPerformanceInformation, times.data(),
            static_cast<ULONG>(times.size() * sizeof(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION)),
            &ret);
        if (st < 0)
            return;
        const size_t count = ret / sizeof(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION);
        if (count == 0)
            return;
        times.resize(count);

        data.per_core_percent.assign(count, 0.0);
        if (cpu_primed && prev_cores.size() == count) {
            LARGE_INTEGER total_idle{}, total_kernel{}, total_user{};
            for (size_t i = 0; i < count; ++i) {
                const long long idle =
                    times[i].IdleTime.QuadPart - prev_cores[i].idle.QuadPart;
                const long long kernel =
                    times[i].KernelTime.QuadPart - prev_cores[i].kernel.QuadPart;
                const long long user = times[i].UserTime.QuadPart - prev_cores[i].user.QuadPart;
                const long long total = kernel + user;
                if (total > 0) {
                    const long long busy = (kernel - idle) + user;
                    const double pct = std::max(0.0, std::min(100.0, static_cast<double>(busy) * 100.0 /
                                                                          static_cast<double>(total)));
                    data.per_core_percent[i] = pct;
                }
                total_idle.QuadPart += idle;
                total_kernel.QuadPart += kernel;
                total_user.QuadPart += user;
            }
            const long long total = total_kernel.QuadPart + total_user.QuadPart;
            if (total > 0) {
                const long long busy = (total_kernel.QuadPart - total_idle.QuadPart) + total_user.QuadPart;
                data.cpu_percent = std::max(0.0, std::min(100.0, static_cast<double>(busy) * 100.0 /
                                                                      static_cast<double>(total)));
            }
        }
        prev_cores.resize(count);
        for (size_t i = 0; i < count; ++i) {
            prev_cores[i].idle = times[i].IdleTime;
            prev_cores[i].kernel = times[i].KernelTime;
            prev_cores[i].user = times[i].UserTime;
        }
        cpu_primed = true;

        // Effective speed.
        const int logical = std::max(1, data.logical);
        std::vector<ProcessorPowerInfo> power(static_cast<size_t>(logical));
        const NTSTATUS ps = NtPowerInformation(
            kProcessorInformationClass, nullptr, 0, power.data(),
            static_cast<ULONG>(power.size() * sizeof(ProcessorPowerInfo)));
        if (ps >= 0) {
            uint64_t sum = 0;
            int n = 0;
            for (const ProcessorPowerInfo& pi : power) {
                if (pi.CurrentMhz > 0) {
                    sum += pi.CurrentMhz;
                    ++n;
                }
            }
            data.cpu_speed_mhz = n > 0 ? static_cast<uint32_t>(sum / static_cast<uint64_t>(n)) : 0;
        }
    }

    void sample_static_memory()
    {
        smbios_mem = read_smbios_memory();
        data.mem_type = smbios_mem.type;
        data.mem_form_factor = smbios_mem.form_factor;
        data.mem_speed_mhz = smbios_mem.speed_mts;
        data.mem_slots = smbios_mem.slots_total;
        data.mem_slots_used = smbios_mem.slots_used;
    }

    void sample_memory_and_counts()
    {
        MEMORYSTATUSEX mem{};
        mem.dwLength = sizeof(mem);
        if (GlobalMemoryStatusEx(&mem)) {
            data.mem_total = mem.ullTotalPhys;
            data.mem_available = mem.ullAvailPhys;
            data.mem_used = mem.ullTotalPhys >= mem.ullAvailPhys ? mem.ullTotalPhys - mem.ullAvailPhys : 0;
            data.mem_used_percent =
                data.mem_total > 0 ? static_cast<double>(data.mem_used) * 100.0 /
                                         static_cast<double>(data.mem_total)
                                   : 0.0;
        }
        PERFORMANCE_INFORMATION pi{};
        if (GetPerformanceInfo(&pi, sizeof(pi))) {
            const uint64_t page = pi.PageSize;
            data.mem_committed = static_cast<uint64_t>(pi.CommitTotal) * page;
            data.mem_commit_limit = static_cast<uint64_t>(pi.CommitLimit) * page;
            data.mem_cached = static_cast<uint64_t>(pi.SystemCache) * page;
            data.process_count = pi.ProcessCount;
            data.thread_count = pi.ThreadCount;
            data.handle_count = pi.HandleCount;
        }
        double pool = 0.0;
        if (query && pdh_pool_paged_ok && read_single_counter(pool_paged, pool) && pool > 0.0)
            data.mem_paged_pool = static_cast<uint64_t>(pool);
        if (query && pdh_pool_nonpaged_ok && read_single_counter(pool_nonpaged, pool) && pool > 0.0)
            data.mem_nonpaged_pool = static_cast<uint64_t>(pool);
        data.mem_hardware_reserved =
            smbios_mem.installed_bytes > data.mem_total ? smbios_mem.installed_bytes - data.mem_total : 0;
        data.uptime_ms = GetTickCount64();
    }

    DiskStaticInfo collect_disk_static(int index, HANDLE h, const std::wstring& bus,
                                       const std::vector<std::wstring>& letters)
    {
        (void)index;
        DiskStaticInfo info;
        // Capacity from the physical drive.
        GET_LENGTH_INFORMATION gli{};
        DWORD bytes = 0;
        if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &gli, sizeof(gli), &bytes, nullptr))
            info.capacity_bytes = static_cast<uint64_t>(gli.Length.QuadPart);
        // Formatted capacity: sum of the volumes that live on this disk.
        for (const std::wstring& letter : letters) {
            if (letter.size() < 2)
                continue;
            const std::wstring root = letter.substr(0, 2) + L"\\";
            ULARGE_INTEGER avail{}, total{}, free_total{};
            if (GetDiskFreeSpaceExW(root.c_str(), &avail, &total, &free_total))
                info.formatted_bytes += static_cast<uint64_t>(total.QuadPart);
        }
        // System disk: the Windows directory drive is one of this disk's letters.
        wchar_t windir[MAX_PATH] = {};
        if (GetWindowsDirectoryW(windir, MAX_PATH) >= 2) {
            const std::wstring sys = std::wstring(1, windir[0]) + L":";
            for (const std::wstring& letter : letters) {
                if (_wcsicmp(letter.c_str(), sys.c_str()) == 0)
                    info.system_disk = true;
            }
        }
        // Page file: any paging file configured on one of this disk's volumes.
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", 0,
                          KEY_READ, &hk) == ERROR_SUCCESS &&
            hk) {
            DWORD type = 0;
            DWORD sz = 0;
            if (RegQueryValueExW(hk, L"PagingFiles", nullptr, &type, nullptr, &sz) == ERROR_SUCCESS &&
                (type == REG_MULTI_SZ || type == REG_SZ) && sz >= sizeof(wchar_t)) {
                std::vector<wchar_t> buf(sz / sizeof(wchar_t) + 2, L'\0');
                if (RegQueryValueExW(hk, L"PagingFiles", nullptr, &type,
                                     reinterpret_cast<LPBYTE>(buf.data()), &sz) == ERROR_SUCCESS) {
                    const wchar_t* s = buf.data();
                    while (*s) {
                        const std::wstring entry(s);
                        if (entry.size() >= 2 && entry[1] == L':') {
                            const std::wstring drv = entry.substr(0, 2);
                            for (const std::wstring& letter : letters) {
                                if (_wcsicmp(letter.c_str(), drv.c_str()) == 0)
                                    info.page_file = true;
                            }
                        }
                        s += entry.size() + 1;
                    }
                }
            }
            RegCloseKey(hk);
        }
        // Media kind: seek-penalty descriptor (SSD does not incur seek penalty).
        bool seek_known = false;
        bool incurs_seek = false;
        STORAGE_PROPERTY_QUERY q{};
        q.PropertyId = StorageDeviceSeekPenaltyProperty;
        q.QueryType = PropertyStandardQuery;
        DEVICE_SEEK_PENALTY_DESCRIPTOR spd{};
        bytes = 0;
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &spd, sizeof(spd), &bytes,
                            nullptr) &&
            bytes >= sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR)) {
            seek_known = true;
            incurs_seek = spd.IncursSeekPenalty != FALSE;
        }
        const bool nvme = _wcsicmp(bus.c_str(), L"NVMe") == 0;
        info.is_ssd = seek_known ? !incurs_seek : nvme;
        const std::wstring kind = info.is_ssd ? L"SSD" : L"HDD";
        info.type_text = bus.empty() || bus == L"Unknown" ? kind : (kind + L" (" + bus + L")");
        return info;
    }

    void sample_disks(uint64_t wall_ms)
    {
        std::map<int, DiskPerf> disks; // ordered by disk number
        std::map<int, std::vector<std::wstring>> letters_by_disk;

        // Map drive letters to physical disks.
        for (wchar_t letter = L'A'; letter <= L'Z'; ++letter) {
            wchar_t path[16] = {};
            swprintf(path, 16, L"\\\\.\\%c:", static_cast<wchar_t>(letter));
            HANDLE vh = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, 0, nullptr);
            if (vh == INVALID_HANDLE_VALUE)
                continue;
            BYTE buf[sizeof(VOLUME_DISK_EXTENTS) + sizeof(DISK_EXTENT) * 8] = {};
            DWORD bytes = 0;
            if (DeviceIoControl(vh, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, buf,
                                sizeof(buf), &bytes, nullptr)) {
                const auto* ext = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(buf);
                if (ext->NumberOfDiskExtents >= 1) {
                    const int disk = static_cast<int>(ext->Extents[0].DiskNumber);
                    if (disk >= 0 && disk < 32) {
                        wchar_t label[4] = { letter, L':', L'\0', L'\0' };
                        letters_by_disk[disk].push_back(label);
                    }
                }
            }
            CloseHandle(vh);
        }

        std::unordered_map<int, DiskBase> next_prev;
        for (int i = 0; i < 32; ++i) {
            wchar_t path[32] = {};
            swprintf(path, 32, L"\\\\.\\PhysicalDrive%d", i);
            HANDLE h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                   nullptr);
            if (h == INVALID_HANDLE_VALUE)
                h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                0, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                continue;

            std::wstring model;
            std::wstring bus = L"Unknown";
            {
                STORAGE_PROPERTY_QUERY q{};
                q.PropertyId = StorageDeviceProperty;
                q.QueryType = PropertyStandardQuery;
                BYTE buf[1024] = {};
                DWORD bytes = 0;
                if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), buf,
                                    sizeof(buf), &bytes, nullptr) &&
                    bytes >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
                    const auto* desc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf);
                    const std::wstring vendor = read_offset_string(buf, bytes, desc->VendorIdOffset);
                    const std::wstring product = read_offset_string(buf, bytes, desc->ProductIdOffset);
                    model = trim_copy(vendor + (vendor.empty() || product.empty() ? L"" : L" ") +
                                      product);
                    bus = bus_type_label(static_cast<int>(desc->BusType));
                }
            }

            DiskPerf dp;
            dp.label = L"Disk " + std::to_wstring(i);
            auto lit = letters_by_disk.find(i);
            if (lit != letters_by_disk.end() && !lit->second.empty()) {
                std::wstring list;
                for (size_t k = 0; k < lit->second.size(); ++k) {
                    if (k > 0)
                        list += L" ";
                    list += lit->second[k];
                }
                dp.label += L" (" + list + L")";
            }
            dp.model = model.empty() ? L"Unknown" : model;
            dp.bus = bus;

            auto sit = disk_static.find(i);
            if (sit == disk_static.end()) {
                std::vector<std::wstring> letters;
                if (lit != letters_by_disk.end())
                    letters = lit->second;
                sit = disk_static.emplace(i, collect_disk_static(i, h, bus, letters)).first;
            }
            dp.type_text = sit->second.type_text;
            dp.is_ssd = sit->second.is_ssd;
            dp.capacity_bytes = sit->second.capacity_bytes;
            dp.formatted_bytes = sit->second.formatted_bytes;
            dp.system_disk = sit->second.system_disk;
            dp.page_file = sit->second.page_file;

            DISK_PERFORMANCE perf{};
            DWORD bytes = 0;
            if (DeviceIoControl(h, IOCTL_DISK_PERFORMANCE, nullptr, 0, &perf, sizeof(perf), &bytes,
                                nullptr)) {
                DiskBase base;
                base.wall_ms = wall_ms;
                base.bytes_read = perf.BytesRead;
                base.bytes_written = perf.BytesWritten;
                base.idle_time = perf.IdleTime;
                base.query_time = perf.QueryTime;
                base.read_time = perf.ReadTime;
                base.write_time = perf.WriteTime;
                base.read_count = perf.ReadCount;
                base.write_count = perf.WriteCount;
                auto pit = disk_prev.find(i);
                if (pit != disk_prev.end()) {
                    const DiskBase& prev = pit->second;
                    const double dt = wall_ms > prev.wall_ms
                                          ? static_cast<double>(wall_ms - prev.wall_ms) / 1000.0
                                          : 0.0;
                    const long long dr = perf.BytesRead.QuadPart - prev.bytes_read.QuadPart;
                    const long long dw = perf.BytesWritten.QuadPart - prev.bytes_written.QuadPart;
                    if (dt > 0.0) {
                        if (dr > 0)
                            dp.read_bps = static_cast<uint64_t>(static_cast<double>(dr) / dt);
                        if (dw > 0)
                            dp.write_bps = static_cast<uint64_t>(static_cast<double>(dw) / dt);
                    }
                    const long long qd = perf.QueryTime.QuadPart - prev.query_time.QuadPart;
                    const long long id = perf.IdleTime.QuadPart - prev.idle_time.QuadPart;
                    if (qd > 0) {
                        const double idle_ratio =
                            std::max(0.0, std::min(1.0, static_cast<double>(id) / static_cast<double>(qd)));
                        dp.active_percent = (1.0 - idle_ratio) * 100.0;
                    }
                    const uint32_t drc = perf.ReadCount - prev.read_count;
                    const uint32_t dwc = perf.WriteCount - prev.write_count;
                    const uint64_t ops = static_cast<uint64_t>(drc) + static_cast<uint64_t>(dwc);
                    if (ops > 0) {
                        const long long rt = perf.ReadTime.QuadPart - prev.read_time.QuadPart;
                        const long long wt = perf.WriteTime.QuadPart - prev.write_time.QuadPart;
                        const long long total_t = std::max<long long>(0, rt) + std::max<long long>(0, wt);
                        dp.avg_response_ms = static_cast<double>(total_t) / static_cast<double>(ops) / 10000.0;
                    }
                }
                next_prev[i] = base;
            }
            // Per-disk history ring (newest first): active %, read MB/s, write MB/s.
            {
                DiskHistory& dh = disk_histories[i];
                for (int k = 59; k > 0; --k) {
                    dh.active[k] = dh.active[k - 1];
                    dh.read[k] = dh.read[k - 1];
                    dh.write[k] = dh.write[k - 1];
                }
                dh.active[0] = static_cast<float>(dp.active_percent);
                dh.read[0] = static_cast<float>(static_cast<double>(dp.read_bps) / (1024.0 * 1024.0));
                dh.write[0] = static_cast<float>(static_cast<double>(dp.write_bps) / (1024.0 * 1024.0));
                for (int k = 0; k < 60; ++k) {
                    dp.active_hist[k] = dh.active[k];
                    dp.read_hist[k] = dh.read[k];
                    dp.write_hist[k] = dh.write[k];
                }
            }
            CloseHandle(h);
            disks[i] = std::move(dp);
        }
        disk_prev.swap(next_prev);
        // Drop history for disks that disappeared from the machine.
        for (auto hit = disk_histories.begin(); hit != disk_histories.end();) {
            if (disks.find(hit->first) == disks.end())
                hit = disk_histories.erase(hit);
            else
                ++hit;
        }
        data.disks.clear();
        data.disks.reserve(disks.size());
        for (auto& kv : disks)
            data.disks.push_back(std::move(kv.second));
    }

    void sample_net_addresses()
    {
        net_addresses.clear();
        ULONG size = 16 * 1024;
        std::vector<BYTE> buf(size);
        const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &size);
        if (rc == ERROR_BUFFER_OVERFLOW) {
            buf.resize(size);
            rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                      reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &size);
        }
        if (rc != NO_ERROR)
            return;
        for (const IP_ADAPTER_ADDRESSES* a = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buf.data());
             a; a = a->Next) {
            std::wstring v4, v6;
            for (const IP_ADAPTER_UNICAST_ADDRESS* ua = a->FirstUnicastAddress; ua; ua = ua->Next) {
                const SOCKADDR* sa = ua->Address.lpSockaddr;
                if (!sa)
                    continue;
                std::wstring s = sockaddr_to_string(sa);
                if (s.empty())
                    continue;
                if (sa->sa_family == AF_INET && v4.empty()) {
                    if (s.rfind(L"169.254.", 0) != 0)
                        v4 = s;
                } else if (sa->sa_family == AF_INET6 && v6.empty()) {
                    v6 = s;
                }
            }
            net_addresses[a->IfIndex] = std::make_pair(v4, v6);
        }
        net_addr_loaded = true;
    }

    static bool pseudo_adapter(const MIB_IF_ROW2& row)
    {
        const std::wstring desc = lower_copy(row.Description);
        const std::wstring alias = lower_copy(row.Alias);
        auto has = [](const std::wstring& s, const wchar_t* needle) {
            return s.find(needle) != std::wstring::npos;
        };
        if (has(desc, L"wfp") || has(desc, L"qos packet") || has(desc, L"pacer"))
            return true;
        if (has(desc, L"wi-fi direct") || has(desc, L"virtual") || has(desc, L"pseudo") ||
            has(desc, L"hyper-v") || has(desc, L"vmware") || has(desc, L"virtualbox") ||
            has(desc, L"loopback") || has(desc, L"kernel debug") || has(desc, L"teredo") ||
            has(desc, L"isatap") || has(desc, L"miniport") || has(desc, L"lightweight"))
            return true;
        if (alias.find(L'*') != std::wstring::npos)
            return true;
        return false;
    }

    void sample_networks(uint64_t wall_ms)
    {
        data.nets.clear();
        PMIB_IF_TABLE2 table = nullptr;
        if (GetIfTable2(&table) != NO_ERROR || !table)
            return;
        if (!net_addr_loaded)
            sample_net_addresses();
        const double dt = prev_wall_ms != 0 && wall_ms > prev_wall_ms
                              ? static_cast<double>(wall_ms - prev_wall_ms) / 1000.0
                              : 0.0;
        std::unordered_map<ULONG, NetBase> next_prev;
        std::vector<NetPerf> found;
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const MIB_IF_ROW2& row = table->Table[i];
            // Only real, operational physical LAN/WLAN adapters: Windows Task
            // Manager hides NDIS lightweight-filter pseudo interfaces (WFP,
            // QoS Packet Scheduler), Wi-Fi Direct adapters and tunnels.
            if (row.Type != IF_TYPE_ETHERNET_CSMACD && row.Type != IF_TYPE_IEEE80211)
                continue;
            if (row.OperStatus != IfOperStatusUp)
                continue;
            if (row.InterfaceAndOperStatusFlags.FilterInterface)
                continue;
            if (!row.InterfaceAndOperStatusFlags.HardwareInterface)
                continue;
            if (row.Description[0] == L'\0' && row.Alias[0] == L'\0')
                continue;
            if (pseudo_adapter(row))
                continue;

            NetPerf net;
            net.name = row.Alias[0] ? row.Alias : row.Description;
            net.description = row.Description;
            net.connection_type = row.Type == IF_TYPE_IEEE80211 ? L"Wi-Fi" : L"Ethernet";
            net.link_bps = std::max<uint64_t>(row.TransmitLinkSpeed, row.ReceiveLinkSpeed);
            net.up = true;
            auto ait = net_addresses.find(row.InterfaceIndex);
            if (ait != net_addresses.end()) {
                net.ipv4 = ait->second.first;
                net.ipv6 = ait->second.second;
            }

            NetBase base;
            base.in_octets = row.InOctets;
            base.out_octets = row.OutOctets;
            auto pit = net_prev.find(row.InterfaceIndex);
            if (pit != net_prev.end() && dt > 0.0) {
                if (row.InOctets >= pit->second.in_octets)
                    net.recv_bps = static_cast<uint64_t>(
                        static_cast<double>(row.InOctets - pit->second.in_octets) / dt);
                if (row.OutOctets >= pit->second.out_octets)
                    net.sent_bps = static_cast<uint64_t>(
                        static_cast<double>(row.OutOctets - pit->second.out_octets) / dt);
            }
            if (net.link_bps > 0)
                net.util_percent = std::max(
                    0.0, std::min(100.0, static_cast<double>(net.sent_bps + net.recv_bps) * 8.0 * 100.0 /
                                            static_cast<double>(net.link_bps)));
            next_prev[row.InterfaceIndex] = base;

            // Per-adapter throughput history in Mbps (newest first).
            NetHistory& nh = net_histories[row.InterfaceIndex];
            for (int k = 59; k > 0; --k) {
                nh.sent[k] = nh.sent[k - 1];
                nh.recv[k] = nh.recv[k - 1];
            }
            nh.sent[0] = static_cast<float>(static_cast<double>(net.sent_bps) * 8.0 / 1000000.0);
            nh.recv[0] = static_cast<float>(static_cast<double>(net.recv_bps) * 8.0 / 1000000.0);
            for (int k = 0; k < 60; ++k) {
                net.sent_hist[k] = nh.sent[k];
                net.recv_hist[k] = nh.recv[k];
            }
            found.push_back(std::move(net));
        }
        net_prev.swap(next_prev);
        FreeMibTable(table);
        // Drop history for adapters that disappeared.
        for (auto hit = net_histories.begin(); hit != net_histories.end();) {
            if (next_prev.find(hit->first) == next_prev.end())
                hit = net_histories.erase(hit);
            else
                ++hit;
        }
        std::stable_sort(found.begin(), found.end(), [](const NetPerf& a, const NetPerf& b) {
            return a.name < b.name;
        });
        data.nets = std::move(found);
    }

    static std::wstring format_driver_date(const std::wstring& raw)
    {
        int a = 0, b = 0, c = 0;
        if (swscanf(raw.c_str(), L"%d-%d-%d", &a, &b, &c) != 3 &&
            swscanf(raw.c_str(), L"%d/%d/%d", &a, &b, &c) != 3)
            return raw;
        // INF DriverDate is M-D-YYYY (sometimes YYYY-MM-DD is not used here).
        int month = a, day = b, year = c;
        if (month > 12 && day <= 12) {
            std::swap(month, day);
        }
        static const wchar_t* kMonths[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
                                            L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
        if (month < 1 || month > 12 || day < 1 || day > 31)
            return raw;
        wchar_t out[32];
        swprintf(out, 32, L"%02d-%ls-%02d", day, kMonths[month - 1], year % 100);
        return out;
    }

    static std::wstring parse_pci_location_value(const std::wstring& raw)
    {
        // Example: "@System32\drivers\pci.sys,#65536;PCI bus %1, device %2, function %3;(12,0,0)"
        const size_t l = raw.rfind(L'(');
        const size_t r = raw.rfind(L')');
        if (l == std::wstring::npos || r == std::wstring::npos || r <= l)
            return std::wstring();
        int bus = -1, dev = -1, fn = -1;
        if (swscanf(raw.c_str() + l + 1, L"%d,%d,%d", &bus, &dev, &fn) != 3 || bus < 0 || dev < 0 || fn < 0)
            return std::wstring();
        wchar_t out[96];
        swprintf(out, 96, L"PCI bus %d, device %d, function %d", bus, dev, fn);
        return out;
    }

    static std::wstring read_gpu_pci_location(const std::wstring& class_subkey)
    {
        const std::wstring dev_id = reg_read_string(HKEY_LOCAL_MACHINE, class_subkey.c_str(),
                                                    L"MatchingDeviceId");
        if (dev_id.empty())
            return std::wstring();
        const wchar_t* leaf = wcsrchr(class_subkey.c_str(), L'\\');
        const std::wstring expected_driver =
            std::wstring(L"{4d36e968-e325-11ce-bfc1-08002be10318}\\") + (leaf ? leaf + 1 : L"");
        const std::wstring enum_root = L"SYSTEM\\CurrentControlSet\\Enum\\" + dev_id;
        HKEY root = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, enum_root.c_str(), 0, KEY_READ, &root) != ERROR_SUCCESS || !root)
            return std::wstring();
        std::wstring fallback;
        std::wstring result;
        for (DWORD idx = 0;; ++idx) {
            wchar_t name[256] = {};
            DWORD len = 256;
            if (RegEnumKeyExW(root, idx, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                break;
            const std::wstring inst = enum_root + L"\\" + name;
            const std::wstring loc = reg_read_string(HKEY_LOCAL_MACHINE, inst.c_str(),
                                                     L"LocationInformation");
            if (loc.empty())
                continue;
            const std::wstring parsed = parse_pci_location_value(loc);
            if (parsed.empty())
                continue;
            if (fallback.empty())
                fallback = parsed;
            const std::wstring drv = reg_read_string(HKEY_LOCAL_MACHINE, inst.c_str(), L"Driver");
            if (!drv.empty() && _wcsicmp(drv.c_str(), expected_driver.c_str()) == 0) {
                result = parsed;
                break;
            }
        }
        RegCloseKey(root);
        return !result.empty() ? result : fallback;
    }

    static std::wstring read_gpu_directx_version()
    {
        const uint32_t d3d12 = reg_read_dword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX",
                                              L"D3D12MaxFeatureLevel", 0);
        const uint32_t max_fl = reg_read_dword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX",
                                               L"MaxFeatureLevel", 0);
        const uint32_t fl = d3d12 ? d3d12 : max_fl;
        if (fl == 0)
            return std::wstring();
        auto fmt = [](const wchar_t* major, const wchar_t* fl_text) {
            return std::wstring(major) + L" (FL " + fl_text + L")";
        };
        switch (fl) {
        case 0xC200: return fmt(L"12", L"12.2");
        case 0xC100: return fmt(L"12", L"12.1");
        case 0xC000: return fmt(L"12", L"12.0");
        case 0xB100: return fmt(L"11", L"11.1");
        case 0xB000: return fmt(L"11", L"11.0");
        case 0xA100: return fmt(L"10", L"10.1");
        case 0xA000: return fmt(L"10", L"10.0");
        case 0x9300: return fmt(L"9", L"9.3");
        case 0x9200: return fmt(L"9", L"9.2");
        case 0x9100: return fmt(L"9", L"9.1");
        default: return std::wstring();
        }
    }

    static void read_gpu_driver_info(const std::wstring& gpu_name, std::wstring& version,
                                     std::wstring& date, std::wstring& pci_location)
    {
        const wchar_t* base = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
        std::wstring fallback_ver, fallback_date, fallback_sub;
        for (int i = 0; i < 32; ++i) {
            wchar_t sub[200];
            swprintf(sub, 200, L"%ls\\%04d", base, i);
            const std::wstring desc = reg_read_string(HKEY_LOCAL_MACHINE, sub, L"DriverDesc");
            if (desc.empty())
                continue;
            const std::wstring ver = reg_read_string(HKEY_LOCAL_MACHINE, sub, L"DriverVersion");
            const std::wstring dt = reg_read_string(HKEY_LOCAL_MACHINE, sub, L"DriverDate");
            if (ver.empty())
                continue;
            if (fallback_ver.empty()) {
                fallback_ver = ver;
                fallback_date = dt;
                fallback_sub = sub;
            }
            if (_wcsicmp(desc.c_str(), gpu_name.c_str()) == 0) {
                version = ver;
                date = dt;
                pci_location = read_gpu_pci_location(sub);
                return;
            }
        }
        version = fallback_ver;
        date = fallback_date;
        if (!fallback_sub.empty())
            pci_location = read_gpu_pci_location(fallback_sub);
    }

    static int engine_order(const std::wstring& type)
    {
        if (_wcsicmp(type.c_str(), L"3D") == 0)
            return 0;
        if (_wcsicmp(type.c_str(), L"Copy") == 0)
            return 1;
        if (_wcsicmp(type.c_str(), L"Compute") == 0)
            return 2;
        if (_wcsicmp(type.c_str(), L"VideoDecode") == 0)
            return 3;
        if (_wcsicmp(type.c_str(), L"VideoEncode") == 0)
            return 4;
        return 5;
    }

    static std::wstring engine_type_from_instance(const std::wstring& instance)
    {
        const std::wstring low = lower_copy(instance);
        const size_t p = low.rfind(L"_engtype_");
        if (p == std::wstring::npos)
            return std::wstring();
        return instance.substr(p + 9);
    }

    void sample_gpus(uint64_t wall_ms, double dt_sec)
    {
        data.gpus.clear();
        data.npu_percent = 0.0;
        data.npu_present = pdh_npu_ok;

        init_pdh();
        std::vector<std::pair<std::wstring, double>> engine_items;
        std::vector<std::pair<std::wstring, double>> memory_items;
        std::vector<std::pair<std::wstring, double>> shared_items;
        std::vector<std::pair<std::wstring, double>> npu_items;
        if (query) {
            if (pdh_gpu_engine_ok)
                read_counter_array(gpu_engine, engine_items);
            if (pdh_gpu_memory_ok)
                read_counter_array(gpu_memory, memory_items);
            if (pdh_gpu_memory_shared_ok)
                read_counter_array(gpu_memory_shared, shared_items);
            if (pdh_npu_ok)
                read_counter_array(npu_engine, npu_items);
        }

        // Per adapter LUID -> per engine-type summed utilization, and the
        // per-process GPU% map (PID summed across engines, clamped to 100).
        std::unordered_map<uint64_t, std::map<std::wstring, double>> engines_by_luid;
        std::unordered_map<uint32_t, double> gpu_by_pid;
        for (const auto& item : engine_items) {
            const std::wstring low = lower_copy(item.first);
            const size_t pid_pos = low.find(L"pid_");
            if (pid_pos != std::wstring::npos) {
                wchar_t* end = nullptr;
                const unsigned long pid = std::wcstoul(low.c_str() + pid_pos + 4, &end, 10);
                if (pid != 0)
                    gpu_by_pid[static_cast<uint32_t>(pid)] += item.second;
            }
            uint64_t key = 0;
            if (!parse_luid_key(item.first, key))
                continue;
            std::wstring etype = engine_type_from_instance(item.first);
            if (etype.empty())
                etype = L"3D";
            engines_by_luid[key][etype] += item.second;
        }
        for (auto& kv : gpu_by_pid)
            kv.second = std::max(0.0, std::min(100.0, kv.second));
        data.gpu_by_pid = std::move(gpu_by_pid);
        std::unordered_map<uint64_t, double> util_by_luid;
        for (auto& kv : engines_by_luid) {
            double best = 0.0;
            for (auto& e : kv.second) {
                e.second = std::max(0.0, std::min(100.0, e.second));
                best = std::max(best, e.second);
            }
            util_by_luid[kv.first] = best;
        }

        std::unordered_map<uint64_t, double> mem_by_luid;
        for (const auto& item : memory_items) {
            uint64_t key = 0;
            if (!parse_luid_key(item.first, key))
                continue;
            if (item.second > mem_by_luid[key])
                mem_by_luid[key] = item.second;
        }
        std::unordered_map<uint64_t, double> shared_by_luid;
        for (const auto& item : shared_items) {
            uint64_t key = 0;
            if (!parse_luid_key(item.first, key))
                continue;
            if (item.second > shared_by_luid[key])
                shared_by_luid[key] = item.second;
        }

        double npu_sum = 0.0;
        for (const auto& item : npu_items)
            npu_sum += item.second;
        data.npu_percent = std::max(0.0, std::min(100.0, npu_sum));

        std::unordered_map<uint64_t, std::unordered_map<std::wstring, EngineHistory>> next_engine_hist;
        std::unordered_map<uint64_t, GpuHistory> next_histories;

        IDXGIFactory1* factory = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(kIidDxgiFactory1, reinterpret_cast<void**>(&factory))) &&
            factory) {
            for (UINT idx = 0;; ++idx) {
                IDXGIAdapter1* adapter = nullptr;
                if (factory->EnumAdapters1(idx, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter)
                    break;
                DXGI_ADAPTER_DESC1 desc{};
                if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                    if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
                        GpuPerf gpu;
                        gpu.name = desc.Description;
                        const uint64_t key =
                            luid_key_from_parts(desc.AdapterLuid.LowPart, desc.AdapterLuid.HighPart);
                        auto uit = util_by_luid.find(key);
                        gpu.util_percent = uit != util_by_luid.end() ? uit->second : 0.0;
                        gpu.dedicated_total_bytes = static_cast<uint64_t>(desc.DedicatedVideoMemory);
                        gpu.shared_total_bytes = static_cast<uint64_t>(desc.SharedSystemMemory);
                        auto mit = mem_by_luid.find(key);
                        gpu.dedicated_bytes =
                            mit != mem_by_luid.end() && mit->second > 0.0
                                ? static_cast<uint64_t>(mit->second)
                                : 0;
                        if (gpu.dedicated_bytes > gpu.dedicated_total_bytes && gpu.dedicated_total_bytes > 0)
                            gpu.dedicated_bytes = gpu.dedicated_total_bytes;
                        auto sit2 = shared_by_luid.find(key);
                        gpu.shared_bytes = sit2 != shared_by_luid.end() && sit2->second > 0.0
                                               ? static_cast<uint64_t>(sit2->second)
                                               : 0;
                        if (gpu.shared_bytes > gpu.shared_total_bytes && gpu.shared_total_bytes > 0)
                            gpu.shared_bytes = gpu.shared_total_bytes;

                        // Driver version/date, PCI location and DirectX feature
                        // level (same sources Windows Settings/Task Manager use).
                        std::wstring raw_date;
                        read_gpu_driver_info(gpu.name, gpu.driver_version, raw_date,
                                             gpu.pci_location);
                        gpu.driver_date = raw_date.empty() ? std::wstring() : format_driver_date(raw_date);
                        gpu.directx_version = read_gpu_directx_version();
                        gpu.hardware_reserved_bytes = 0;
                        gpu.temperature_c = 0.0; // not exposed by a stable Win32 API here

                        // Adapter history ring.
                        GpuHistory& gh = gpu_histories[key];
                        for (int k = 59; k > 0; --k) {
                            gh.util[k] = gh.util[k - 1];
                            gh.dedicated[k] = gh.dedicated[k - 1];
                            gh.shared[k] = gh.shared[k - 1];
                        }
                        gh.util[0] = static_cast<float>(gpu.util_percent);
                        gh.dedicated[0] = gpu.dedicated_total_bytes > 0
                                              ? static_cast<float>(static_cast<double>(gpu.dedicated_bytes) *
                                                                   100.0 / static_cast<double>(gpu.dedicated_total_bytes))
                                              : 0.0f;
                        gh.shared[0] = gpu.shared_total_bytes > 0
                                           ? static_cast<float>(static_cast<double>(gpu.shared_bytes) * 100.0 /
                                                                static_cast<double>(gpu.shared_total_bytes))
                                           : 0.0f;
                        for (int k = 0; k < 60; ++k) {
                            gpu.util_hist[k] = gh.util[k];
                            gpu.dedicated_used_hist[k] = gh.dedicated[k];
                            gpu.shared_used_hist[k] = gh.shared[k];
                        }
                        next_histories[key] = gh;

                        // Engines: ordered list with per-engine history rings.
                        auto eit = engines_by_luid.find(key);
                        if (eit != engines_by_luid.end() && !eit->second.empty()) {
                            std::vector<std::pair<std::wstring, double>> eng(eit->second.begin(),
                                                                             eit->second.end());
                            std::stable_sort(eng.begin(), eng.end(),
                                             [](const std::pair<std::wstring, double>& a,
                                                const std::pair<std::wstring, double>& b) {
                                                 const int oa = engine_order(a.first);
                                                 const int ob = engine_order(b.first);
                                                 if (oa != ob)
                                                     return oa < ob;
                                                 return a.first < b.first;
                                             });
                            const auto old_it = engine_histories.find(key);
                            for (const auto& e : eng) {
                                GpuEnginePerf ep;
                                ep.name = e.first;
                                ep.util_percent = e.second;
                                EngineHistory eh;
                                if (old_it != engine_histories.end()) {
                                    auto oh = old_it->second.find(e.first);
                                    if (oh != old_it->second.end())
                                        eh = oh->second;
                                }
                                for (int k = 59; k > 0; --k)
                                    eh.hist[k] = eh.hist[k - 1];
                                eh.hist[0] = static_cast<float>(ep.util_percent);
                                for (int k = 0; k < 60; ++k)
                                    ep.hist[k] = eh.hist[k];
                                next_engine_hist[key][e.first] = eh;
                                gpu.engines.push_back(std::move(ep));
                            }
                        }
                        data.gpus.push_back(std::move(gpu));
                    }
                }
                adapter->Release();
            }
            factory->Release();
        }
        gpu_histories.swap(next_histories);
        engine_histories.swap(next_engine_hist);
        (void)wall_ms;
        (void)dt_sec;
    }

    void push_history()
    {
        double max_disk_active = 0.0;
        double total_read = 0.0, total_write = 0.0;
        for (const DiskPerf& d : data.disks) {
            max_disk_active = std::max(max_disk_active, d.active_percent);
            total_read += static_cast<double>(d.read_bps);
            total_write += static_cast<double>(d.write_bps);
        }
        double net_util = 0.0;
        double total_sent = 0.0, total_recv = 0.0;
        uint64_t total_link = 0;
        double max_net_util = 0.0;
        for (const NetPerf& n : data.nets) {
            total_sent += static_cast<double>(n.sent_bps);
            total_recv += static_cast<double>(n.recv_bps);
            total_link += n.link_bps;
            max_net_util = std::max(max_net_util, n.util_percent);
        }
        if (total_link > 0)
            net_util = std::max(0.0, std::min(100.0, (total_sent + total_recv) * 8.0 * 100.0 /
                                                        static_cast<double>(total_link)));
        else
            net_util = max_net_util;

        double max_gpu = 0.0;
        for (const GpuPerf& g : data.gpus)
            max_gpu = std::max(max_gpu, g.util_percent);

        shift_history(data.cpu_hist, static_cast<float>(data.cpu_percent));
        {
            const size_t cores = std::min<size_t>(data.per_core_percent.size(),
                                                  static_cast<size_t>(PerformanceData::kMaxCoreHistory));
            for (size_t i = 0; i < cores; ++i)
                shift_history(data.per_core_hist[i], static_cast<float>(data.per_core_percent[i]));
            for (size_t i = cores; i < static_cast<size_t>(PerformanceData::kMaxCoreHistory); ++i)
                shift_history(data.per_core_hist[i], 0.0f);
        }
        shift_history(data.mem_hist, static_cast<float>(data.mem_used_percent));
        shift_history(data.disk_hist, static_cast<float>(max_disk_active));
        shift_history(data.net_hist, static_cast<float>(net_util));
        shift_history(data.gpu_hist, static_cast<float>(max_gpu));
        shift_history(data.npu_hist, static_cast<float>(data.npu_present ? data.npu_percent : 0.0));
        shift_history(data.disk_read_hist,
                      static_cast<float>(total_read / (1024.0 * 1024.0)));
        shift_history(data.disk_write_hist,
                      static_cast<float>(total_write / (1024.0 * 1024.0)));
        shift_history(data.net_sent_hist,
                      static_cast<float>(total_sent * 8.0 / (1024.0 * 1024.0)));
        shift_history(data.net_recv_hist,
                      static_cast<float>(total_recv * 8.0 / (1024.0 * 1024.0)));
    }

    bool static_loaded = false;

    void sample_once()
    {
        const uint64_t wall_ms = GetTickCount64();
        const double dt_sec = prev_wall_ms != 0 && wall_ms > prev_wall_ms
                                  ? static_cast<double>(wall_ms - prev_wall_ms) / 1000.0
                                  : 0.0;

        if (!static_loaded) {
            sample_static_cpu();
            sample_static_memory();
            static_loaded = true;
        }
        init_pdh();
        if (query)
            PdhCollectQueryData(query);
        sample_cpu(wall_ms);
        sample_memory_and_counts();
        sample_disks(wall_ms);
        sample_networks(wall_ms);
        sample_gpus(wall_ms, dt_sec);
        push_history();
        prev_wall_ms = wall_ms;
    }
};

PerformanceSampler::PerformanceSampler()
    : impl_(std::make_unique<Impl>())
{
    // Construction stays cheap (no PDH/wildcard initialization); the first
    // sample() primes the baselines and later samples report real deltas.
}

PerformanceSampler::~PerformanceSampler() = default;

uint64_t physical_memory_total_bytes()
{
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    return GlobalMemoryStatusEx(&mem) ? static_cast<uint64_t>(mem.ullTotalPhys) : 0;
}

const PerformanceData& PerformanceSampler::sample()
{
    impl_->sample_once();
    return impl_->data;
}

void PerformanceSampler::reset()
{
    impl_->reset_baselines();
    impl_->static_loaded = false;
    impl_->data = PerformanceData{};
}

} // namespace platform
