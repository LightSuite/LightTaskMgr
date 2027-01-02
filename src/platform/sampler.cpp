#include "sampler.h"

#include "util.h"

#include <algorithm>
#include <cstddef>
#include <cwctype>
#include <iterator>
#include <dwmapi.h>
#include <map>
#include <psapi.h>
#include <sddl.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <winver.h>
#include <winternl.h>

namespace platform {
namespace {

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

uint64_t filetime_to_unix_ms(uint64_t ft)
{
    const uint64_t epoch = 116444736000000000ULL; // 1970-01-01 in FILETIME ticks
    if (ft < epoch)
        return 0;
    return (ft - epoch) / 10000ULL;
}

uint64_t now_unix_ms()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    return filetime_to_unix_ms(uli.QuadPart);
}

std::wstring basename_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

struct VersionMeta {
    std::wstring display;
    std::wstring description;
    std::wstring company;
};

VersionMeta read_version_info(const std::wstring& path)
{
    VersionMeta meta;
    if (path.empty())
        return meta;
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (size == 0)
        return meta;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return meta;

    struct LangCp {
        WORD language;
        WORD codepage;
    };
    LangCp* trans = nullptr;
    UINT trans_len = 0;
    std::vector<LangCp> langs;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                       reinterpret_cast<void**>(&trans), &trans_len) &&
        trans && trans_len >= sizeof(LangCp)) {
        const size_t count = trans_len / sizeof(LangCp);
        for (size_t i = 0; i < count; ++i)
            langs.push_back(trans[i]);
    }
    if (langs.empty()) {
        // Some resources omit VarFileInfo; try the common English tables.
        langs.push_back({ 0x0409, 0x04B0 });
        langs.push_back({ 0x0409, 0x04E4 });
    }

    auto query_one = [&](WORD language, WORD codepage, const wchar_t* field) -> std::wstring {
        wchar_t buf[128] = {};
        swprintf(buf, 128, L"\\StringFileInfo\\%04x%04x\\%ls", language, codepage, field);
        wchar_t* value = nullptr;
        UINT value_len = 0;
        if (!VerQueryValueW(data.data(), buf, reinterpret_cast<void**>(&value), &value_len) ||
            !value || value_len == 0)
            return std::wstring();
        std::wstring s(value, value_len);
        while (!s.empty() && s.back() == L'\0')
            s.pop_back();
        return trim_copy(s);
    };
    // A binary can list several translations; the first table is often not
    // the one carrying the strings, so scan all of them for each field.
    auto query = [&](const wchar_t* field) -> std::wstring {
        for (const LangCp& lc : langs) {
            std::wstring v = query_one(lc.language, lc.codepage, field);
            if (!v.empty())
                return v;
        }
        return std::wstring();
    };
    meta.description = query(L"FileDescription");
    meta.company = query(L"CompanyName");
    meta.display = meta.description;
    return meta;
}

std::wstring query_process_path(HANDLE h)
{
    wchar_t buf[2048] = {};
    DWORD size = 2048;
    if (!QueryFullProcessImageNameW(h, 0, buf, &size))
        return std::wstring();
    return std::wstring(buf, size);
}

std::wstring query_command_line(HANDLE h)
{
    std::vector<BYTE> buf(sizeof(UNICODE_STRING) + 8192);
    ULONG ret = 0;
    NTSTATUS st = NtQueryInformationProcess(h, static_cast<PROCESSINFOCLASS>(60), buf.data(),
                                            static_cast<ULONG>(buf.size()), &ret);
    if (st < 0 && ret > buf.size()) {
        buf.resize(ret + 16);
        st = NtQueryInformationProcess(h, static_cast<PROCESSINFOCLASS>(60), buf.data(),
                                       static_cast<ULONG>(buf.size()), &ret);
    }
    if (st < 0)
        return std::wstring();
    const auto* us = reinterpret_cast<const UNICODE_STRING*>(buf.data());
    if (!us->Buffer || us->Length == 0)
        return std::wstring();
    const wchar_t* text = reinterpret_cast<const wchar_t*>(buf.data() + sizeof(UNICODE_STRING));
    return std::wstring(text, us->Length / sizeof(wchar_t));
}

std::wstring sid_to_string(PSID sid)
{
    LPWSTR str = nullptr;
    if (!ConvertSidToStringSidW(sid, &str) || !str)
        return std::wstring();
    std::wstring out = str;
    LocalFree(str);
    return out;
}

std::wstring lookup_sid_account(PSID sid)
{
    wchar_t name[256] = {};
    wchar_t domain[256] = {};
    DWORD name_len = 256, domain_len = 256;
    SID_NAME_USE use = SidTypeUnknown;
    if (!LookupAccountSidW(nullptr, sid, name, &name_len, domain, &domain_len, &use))
        return std::wstring();
    const std::wstring n = name;
    const std::wstring d = domain;
    if (_wcsicmp(d.c_str(), L"NT AUTHORITY") == 0)
        return n;
    if (d.empty())
        return n;
    return d + L"\\" + n;
}

uint32_t priority_class_from_base(long base_priority)
{
    if (base_priority <= 4)
        return IDLE_PRIORITY_CLASS;
    if (base_priority <= 6)
        return BELOW_NORMAL_PRIORITY_CLASS;
    if (base_priority <= 8)
        return NORMAL_PRIORITY_CLASS;
    if (base_priority <= 10)
        return ABOVE_NORMAL_PRIORITY_CLASS;
    if (base_priority <= 15)
        return HIGH_PRIORITY_CLASS;
    return REALTIME_PRIORITY_CLASS;
}

struct WindowEnumCtx {
    std::vector<core::WindowInfo>* out = nullptr;
};

BOOL CALLBACK enum_window_proc(HWND hwnd, LPARAM lparam)
{
    auto* ctx = reinterpret_cast<WindowEnumCtx*>(lparam);
    if (!ctx || !ctx->out)
        return TRUE;
    if (!IsWindowVisible(hwnd))
        return TRUE;
    // Skip cloaked UWP shell windows before querying text.
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
        return TRUE;
    // Never call GetWindowTextLengthW/GetWindowTextW here: both are synchronous cross-process
    // messages and block this sampler (the UI thread) while any other app is busy/hung. Ask
    // with SMTO_ABORTIFHUNG + a short timeout so one stuck window cannot freeze LightTaskMgr.
    wchar_t title_buf[512] = {};
    DWORD_PTR title_result = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETTEXT, static_cast<WPARAM>(std::size(title_buf)),
                             reinterpret_cast<LPARAM>(title_buf), SMTO_ABORTIFHUNG | SMTO_BLOCK, 40,
                             &title_result) ||
        title_result == 0)
        return TRUE;
    size_t title_len = 0;
    while (title_len < std::size(title_buf) && title_buf[title_len] != L'\0')
        ++title_len;
    if (title_len == 0)
        return TRUE;
    std::wstring title(title_buf, title_len);
    wchar_t cls[256] = {};
    const int cls_len = GetClassNameW(hwnd, cls, 256);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0)
        return TRUE;
    core::WindowInfo info;
    info.pid = pid;
    info.hwnd = reinterpret_cast<uintptr_t>(hwnd);
    info.title = title;
    if (cls_len > 0)
        info.class_name.assign(cls, static_cast<size_t>(cls_len));
    ctx->out->push_back(std::move(info));
    return TRUE;
}

} // namespace

struct ProcessSampler::Impl {
    core::Snapshot snapshot;
    std::vector<BYTE> buffer;

    struct CpuBase {
        uint64_t cpu_time = 0;
        uint64_t start_ms = 0;
    };
    std::unordered_map<uint32_t, CpuBase> cpu_prev;

    struct IoBase {
        uint64_t read_bytes = 0;
        uint64_t write_bytes = 0;
        uint64_t start_ms = 0;
    };
    std::unordered_map<uint32_t, IoBase> io_prev;

    bool idle_prev_valid = false;
    uint64_t idle_prev_cpu = 0;
    uint64_t prev_wall_ms = 0;
    int logical_cpus = 1;

    struct PidMeta {
        uint64_t start_ms = 0;
        std::wstring path;
        std::wstring description;
        std::wstring company;
        std::wstring cmdline;
        std::wstring user;
        bool wow64 = false;
        bool elevated = false;
    };
    using PidMetaMap = std::unordered_map<uint32_t, PidMeta>;
    using VersionCacheMap = std::unordered_map<std::wstring, VersionMeta>;
    using SidCacheMap = std::unordered_map<std::wstring, std::wstring>;
    PidMetaMap pid_meta;
    VersionCacheMap version_cache;
    SidCacheMap sid_cache;

    // Per-process GPU% supplied by the asynchronous performance sampler.
    std::unordered_map<uint32_t, double> gpu_percent;

    void reset_baselines()
    {
        cpu_prev.clear();
        io_prev.clear();
        idle_prev_valid = false;
        idle_prev_cpu = 0;
        prev_wall_ms = 0;
    }

    std::wstring resolve_user(const std::wstring& sid_str, PSID sid)
    {
        auto cit = sid_cache.find(sid_str);
        if (cit != sid_cache.end())
            return cit->second;
        const std::wstring account = lookup_sid_account(sid);
        sid_cache[sid_str] = account;
        if (sid_cache.size() > 4096)
            SidCacheMap().swap(sid_cache); // release bucket array, not just entries
        return account;
    }

    PidMeta& meta_for(uint32_t pid, uint64_t start_ms, HANDLE h, uint64_t now_wall_ms)
    {
        (void)now_wall_ms;
        auto it = pid_meta.find(pid);
        if (it != pid_meta.end() && it->second.start_ms == start_ms)
            return it->second;

        PidMeta meta;
        meta.start_ms = start_ms;
        if (h) {
            meta.path = query_process_path(h);
            if (!meta.path.empty()) {
                const std::wstring key = lower_copy(meta.path);
                auto vit = version_cache.find(key);
                if (vit == version_cache.end()) {
                    if (version_cache.size() > 4096)
                        VersionCacheMap().swap(version_cache);
                    vit = version_cache.emplace(key, read_version_info(meta.path)).first;
                }
                meta.description = vit->second.description;
                meta.company = vit->second.company;
            }
            meta.cmdline = query_command_line(h);

            HANDLE token = nullptr;
            if (OpenProcessToken(h, TOKEN_QUERY, &token) && token) {
                DWORD needed = 0;
                GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
                if (needed > 0) {
                    std::vector<BYTE> tbuf(needed);
                    if (GetTokenInformation(token, TokenUser, tbuf.data(), needed, &needed)) {
                        const auto* tu = reinterpret_cast<const TOKEN_USER*>(tbuf.data());
                        const std::wstring sid_str = sid_to_string(tu->User.Sid);
                        if (!sid_str.empty())
                            meta.user = resolve_user(sid_str, tu->User.Sid);
                    }
                }
                TOKEN_ELEVATION elev{};
                DWORD elev_size = sizeof(elev);
                if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &elev_size))
                    meta.elevated = elev.TokenIsElevated != 0;
                CloseHandle(token);
            }
            USHORT proc_machine = 0, native_machine = 0;
            if (IsWow64Process2(h, &proc_machine, &native_machine))
                meta.wow64 = proc_machine != IMAGE_FILE_MACHINE_UNKNOWN;
        }
        it = pid_meta.insert_or_assign(pid, std::move(meta)).first;
        return it->second;
    }

    void sample_once()
    {
        const uint64_t wall_ms = GetTickCount64();
        const uint64_t unix_ms = now_unix_ms();
        const bool have_prev = prev_wall_ms != 0 && wall_ms > prev_wall_ms;
        const double dt_sec = have_prev ? static_cast<double>(wall_ms - prev_wall_ms) / 1000.0 : 0.0;

        if (logical_cpus <= 0)
            logical_cpus = 1;
        const double cpu_scale = dt_sec > 0.0
                                     ? 100.0 / (dt_sec * 10000000.0 * static_cast<double>(logical_cpus))
                                     : 0.0;

        // ---- Query process list ----
        if (buffer.size() < 512 * 1024)
            buffer.resize(512 * 1024);
        NTSTATUS status = 0;
        ULONG needed = 0;
        for (int attempt = 0; attempt < 12; ++attempt) {
            status = NtQuerySystemInformation(SystemProcessInformation, buffer.data(),
                                              static_cast<ULONG>(buffer.size()), &needed);
            if (status != static_cast<NTSTATUS>(0xC0000004L))
                break;
            const size_t new_size =
                std::max<size_t>(buffer.size() * 2, static_cast<size_t>(needed) + 65536);
            if (new_size > 128ULL * 1024 * 1024)
                break;
            buffer.resize(new_size);
        }
        if (status < 0)
            return;

        // ---- Windows ----
        std::vector<core::WindowInfo> windows;
        WindowEnumCtx wctx;
        wctx.out = &windows;
        EnumWindows(enum_window_proc, reinterpret_cast<LPARAM>(&wctx));
        const std::unordered_map<uint32_t, double>& gpu_map = gpu_percent;

        std::vector<core::ProcessInfo> processes;
        std::unordered_map<uint32_t, CpuBase> next_cpu;
        std::unordered_map<uint32_t, IoBase> next_io;
        std::unordered_set<uint32_t> live_pids;
        double idle_delta = 0.0;
        bool idle_seen = false;

        const size_t threads_offset =
            offsetof(SYSTEM_PROCESS_INFORMATION, IoCounters) + sizeof(IO_COUNTERS);

        BYTE* ptr = buffer.data();
        for (int guard = 0; guard < 1000000; ++guard) {
            auto* spi = reinterpret_cast<SYSTEM_PROCESS_INFORMATION*>(ptr);
            const uint32_t pid = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(spi->UniqueProcessId));
            const uint32_t ppid =
                static_cast<uint32_t>(reinterpret_cast<uintptr_t>(spi->InheritedFromUniqueProcessId));
            const uint64_t cpu_time = static_cast<uint64_t>(spi->KernelTime.QuadPart) +
                                      static_cast<uint64_t>(spi->UserTime.QuadPart);
            const uint64_t create_ft =
                spi->CreateTime.QuadPart > 0 ? static_cast<uint64_t>(spi->CreateTime.QuadPart) : 0;
            const uint64_t start_ms = filetime_to_unix_ms(create_ft);

            if (pid == 0) {
                // Idle process: used only for total CPU%.
                if (idle_prev_valid && cpu_time >= idle_prev_cpu && have_prev) {
                    idle_delta = static_cast<double>(cpu_time - idle_prev_cpu) * cpu_scale;
                    idle_seen = true;
                }
                idle_prev_cpu = cpu_time;
                idle_prev_valid = true;
            } else {
                live_pids.insert(pid);

                std::wstring name;
                if (spi->ImageName.Buffer && spi->ImageName.Length > 0) {
                    name.assign(spi->ImageName.Buffer, spi->ImageName.Length / sizeof(wchar_t));
                    name = basename_of(name);
                }
                if (name.empty()) {
                    if (pid == 4)
                        name = L"System";
                    else
                        name = L"Unknown";
                }

                // PROCESS_VM_READ enables GetProcessMemoryInfo (lifetime peak
                // working set); fall back to the limited query handle when the
                // extra right is denied so every other field still works.
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
                bool memory_query_ok = h != nullptr;
                if (!h)
                    h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                PidMeta& meta = meta_for(pid, start_ms, h, wall_ms);

                // CPU%.
                double cpu_pct = 0.0;
                if (have_prev) {
                    auto cit = cpu_prev.find(pid);
                    if (cit != cpu_prev.end() && cit->second.start_ms == start_ms &&
                        cpu_time >= cit->second.cpu_time) {
                        cpu_pct = static_cast<double>(cpu_time - cit->second.cpu_time) * cpu_scale;
                        cpu_pct = std::max(0.0, std::min(100.0, cpu_pct));
                    }
                }
                next_cpu[pid] = { cpu_time, start_ms };

                // Disk IO rates from cumulative transfer counters.
                const uint64_t read_bytes =
                    static_cast<uint64_t>(std::max<LONGLONG>(0, spi->IoCounters.ReadTransferCount));
                const uint64_t write_bytes =
                    static_cast<uint64_t>(std::max<LONGLONG>(0, spi->IoCounters.WriteTransferCount));
                uint64_t read_bps = 0, write_bps = 0;
                auto iit = io_prev.find(pid);
                if (have_prev && iit != io_prev.end() && iit->second.start_ms == start_ms) {
                    if (read_bytes >= iit->second.read_bytes)
                        read_bps = static_cast<uint64_t>(
                            static_cast<double>(read_bytes - iit->second.read_bytes) / dt_sec);
                    if (write_bytes >= iit->second.write_bytes)
                        write_bps = static_cast<uint64_t>(
                            static_cast<double>(write_bytes - iit->second.write_bytes) / dt_sec);
                }
                next_io[pid] = { read_bytes, write_bytes, start_ms };

                // Suspended: every thread waiting with WaitReason == Suspended.
                bool suspended = false;
                if (spi->NumberOfThreads > 0) {
                    bool all_suspended = true;
                    const auto* threads =
                        reinterpret_cast<const SYSTEM_THREAD_INFORMATION*>(ptr + threads_offset);
                    for (ULONG t = 0; t < spi->NumberOfThreads; ++t) {
                        if (threads[t].ThreadState != StateWait ||
                            threads[t].WaitReason != Suspended) {
                            all_suspended = false;
                            break;
                        }
                    }
                    suspended = all_suspended;
                }

                uint32_t flags = 0;
                if (meta.elevated)
                    flags |= core::ProcessFlags::Elevated;
                if (meta.wow64)
                    flags |= core::ProcessFlags::Wow64;
                if (suspended)
                    flags |= core::ProcessFlags::Suspended;

                uint32_t priority_class = 0;
                if (h) {
                    priority_class = GetPriorityClass(h);
                    PROCESS_POWER_THROTTLING_STATE pt{};
                    DWORD pt_size = sizeof(pt);
                    if (GetProcessInformation(h, ProcessPowerThrottling, &pt, pt_size) &&
                        (pt.ControlMask & PROCESS_POWER_THROTTLING_EXECUTION_SPEED) &&
                        (pt.StateMask & PROCESS_POWER_THROTTLING_EXECUTION_SPEED))
                        flags |= core::ProcessFlags::Efficient;
                }
                if (priority_class == 0)
                    priority_class = priority_class_from_base(spi->BasePriority);

                core::ProcessInfo p;
                p.pid = pid;
                p.ppid = ppid;
                p.name = name;
                p.display_name = meta.description.empty() ? name : meta.description;
                p.path = meta.path;
                p.description = meta.description;
                p.company = meta.company;
                p.user = meta.user;
                p.cmdline = meta.cmdline;
                // Memory column: private working set, matching Windows Task
                // Manager (SYSTEM_PROCESS_INFORMATION.WorkingSetPrivateSize lives
                // in the first Reserved LARGE_INTEGER slot of the public layout).
                const uint64_t private_ws =
                    static_cast<uint64_t>(std::max<LONGLONG>(0, spi->Reserved[0].QuadPart));
                p.working_set = private_ws > 0
                                    ? private_ws
                                    : static_cast<uint64_t>(spi->VirtualMemoryCounters.WorkingSetSize);
                p.private_bytes = static_cast<uint64_t>(spi->PrivatePageCount);
                // Lifetime peak working set: best effort, 0 means unavailable
                // (access denied or protected process) and renders as "—".
                if (memory_query_ok) {
                    PROCESS_MEMORY_COUNTERS pmc{};
                    pmc.cb = sizeof(pmc);
                    if (GetProcessMemoryInfo(h, &pmc, sizeof(pmc)))
                        p.peak_working_set = static_cast<uint64_t>(pmc.PeakWorkingSetSize);
                }
                p.cpu_percent = cpu_pct;
                p.cpu_time_100ns = cpu_time;
                p.disk_read_bps = read_bps;
                p.disk_write_bps = write_bps;
                p.net_sent_bps = 0;
                p.net_recv_bps = 0;
                p.net_known = false;
                auto git = gpu_map.find(pid);
                p.gpu_percent = git != gpu_map.end() ? git->second : 0.0;
                p.threads = spi->NumberOfThreads;
                p.handles = spi->HandleCount;
                p.session = spi->SessionId;
                p.priority_class = priority_class;
                p.start_time_ms = start_ms;
                p.flags = flags;
                if (core::is_protected_process(p))
                    p.flags |= core::ProcessFlags::Protected;
                if (h)
                    CloseHandle(h);
                processes.push_back(std::move(p));
            }

            if (spi->NextEntryOffset == 0)
                break;
            ptr += spi->NextEntryOffset;
        }

        // Drop baselines and metadata for exited PIDs.
        for (auto it = pid_meta.begin(); it != pid_meta.end();) {
            if (live_pids.count(it->first) == 0)
                it = pid_meta.erase(it);
            else
                ++it;
        }
        if (pid_meta.size() > 8192) {
            PidMetaMap().swap(pid_meta); // release oversized metadata bucket array
        }
        // A transiently huge process table must not keep its scratch buffer
        // allocated forever; the normal working size is 512 KB.
        if (buffer.size() > 2ULL * 1024 * 1024) {
            std::vector<BYTE> fresh(512 * 1024);
            buffer.swap(fresh);
        }

        cpu_prev.swap(next_cpu);
        io_prev.swap(next_io);
        prev_wall_ms = wall_ms;

        // Totals: total CPU% = 100 - idle% (Task Manager convention).
        double total_cpu = 0.0;
        if (have_prev && idle_seen)
            total_cpu = std::max(0.0, std::min(100.0, 100.0 - idle_delta));

        MEMORYSTATUSEX mem{};
        mem.dwLength = sizeof(mem);
        double mem_pct = 0.0;
        if (GlobalMemoryStatusEx(&mem)) {
            mem_pct = static_cast<double>(mem.dwMemoryLoad);
            if (mem_pct <= 0.0 && mem.ullTotalPhys > 0)
                mem_pct = static_cast<double>(mem.ullTotalPhys - mem.ullAvailPhys) * 100.0 /
                          static_cast<double>(mem.ullTotalPhys);
        }

        core::Snapshot snap;
        snap.timestamp_ms = unix_ms;
        snap.processes = std::move(processes);
        snap.windows = std::move(windows);
        snap.totals.cpu_percent = total_cpu;
        snap.totals.mem_percent = mem_pct;
        core::rebuild_groups(snap);
        snapshot = std::move(snap);
    }
};

ProcessSampler::ProcessSampler()
    : impl_(std::make_unique<Impl>())
{
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    impl_->logical_cpus = static_cast<int>(si.dwNumberOfProcessors);
    if (impl_->logical_cpus <= 0)
        impl_->logical_cpus = 1;
}

ProcessSampler::~ProcessSampler() = default;

const core::Snapshot& ProcessSampler::sample()
{
    impl_->sample_once();
    return impl_->snapshot;
}

core::Snapshot ProcessSampler::take()
{
    impl_->sample_once();
    return std::move(impl_->snapshot);
}

void ProcessSampler::set_gpu_percent(const std::unordered_map<uint32_t, double>& map)
{
    impl_->gpu_percent = map;
}

void ProcessSampler::reset()
{
    impl_->reset_baselines();
    ProcessSampler::Impl::PidMetaMap().swap(impl_->pid_meta);
    ProcessSampler::Impl::VersionCacheMap().swap(impl_->version_cache);
    ProcessSampler::Impl::SidCacheMap().swap(impl_->sid_cache);
    impl_->snapshot = core::Snapshot{};
    std::vector<BYTE>().swap(impl_->buffer);
}

} // namespace platform
