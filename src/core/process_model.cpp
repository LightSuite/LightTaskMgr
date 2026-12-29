#include "process_model.h"

#include <algorithm>
#include <cwctype>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace core {
namespace {

constexpr uint32_t kIdlePriority = 0x40;
constexpr uint32_t kBelowNormalPriority = 0x4000;
constexpr uint32_t kNormalPriority = 0x20;
constexpr uint32_t kAboveNormalPriority = 0x8000;
constexpr uint32_t kHighPriority = 0x80;
constexpr uint32_t kRealtimePriority = 0x100;

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (c >= L'A' && c <= L'Z')
            out.push_back(static_cast<wchar_t>(c - L'A' + L'a'));
        else if (c >= 0xC0 && c <= 0xDE)
            out.push_back(static_cast<wchar_t>(c + 0x20)); // Latin-1 supplement
        else
            out.push_back(c);
    }
    return out;
}

int icompare(const std::wstring& a, const std::wstring& b)
{
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        wchar_t ca = a[i], cb = b[i];
        if (ca >= L'A' && ca <= L'Z') ca = static_cast<wchar_t>(ca - L'A' + L'a');
        if (cb >= L'A' && cb <= L'Z') cb = static_cast<wchar_t>(cb - L'A' + L'a');
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (a.size() == b.size())
        return 0;
    return a.size() < b.size() ? -1 : 1;
}

bool is_windows_process_name(const std::wstring& raw_name)
{
    std::wstring n = lower_copy(raw_name);
    if (n.empty())
        return false;
    static const std::unordered_set<std::wstring>& kNames = [] {
        static const wchar_t* const names[] = {
            L"system", L"system idle process", L"idle", L"registry", L"memory compression",
            L"smss.exe", L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe",
            L"lsass.exe", L"lsaiso.exe", L"lsm.exe", L"svchost.exe", L"fontdrvhost.exe",
            L"dwm.exe", L"sihost.exe", L"taskhostw.exe", L"ctfmon.exe", L"wudfhost.exe",
            L"securityhealthservice.exe", L"securityhealthsystray.exe", L"winlogon",
            L"logonui.exe", L"smss", L"csrss", L"wininit", L"services", L"lsass"
        };
        std::unordered_set<std::wstring> s;
        for (const wchar_t* name : names)
            s.insert(name);
        return s;
    }();
    return kNames.count(n) != 0;
}

bool is_protected_name(const std::wstring& raw_name)
{
    std::wstring n = lower_copy(raw_name);
    if (n.empty())
        return false;
    static const std::unordered_set<std::wstring>& kNames = [] {
        static const wchar_t* const names[] = {
            L"system", L"system idle process", L"idle", L"registry", L"memory compression",
            L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe",
            L"smss.exe", L"dwm.exe", L"fontdrvhost.exe"
        };
        std::unordered_set<std::wstring> s;
        for (const wchar_t* name : names)
            s.insert(name);
        return s;
    }();
    return kNames.count(n) != 0;
}

uint32_t priority_rank(uint32_t cls)
{
    switch (cls) {
    case kIdlePriority: return 0;
    case kBelowNormalPriority: return 1;
    case kNormalPriority: return 2;
    case kAboveNormalPriority: return 3;
    case kHighPriority: return 4;
    case kRealtimePriority: return 5;
    default: return 2;
    }
}

void add_process_to_agg(Agg& a, const ProcessInfo& p)
{
    a.cpu_percent += p.cpu_percent;
    a.mem_bytes += p.working_set;
    a.disk_read_bps += p.disk_read_bps;
    a.disk_write_bps += p.disk_write_bps;
    a.net_sent_bps += p.net_sent_bps;
    a.net_recv_bps += p.net_recv_bps;
    a.gpu_percent += p.gpu_percent;
    a.process_count += 1;
    a.thread_count += p.threads;
    a.handle_count += p.handles;
}

std::wstring unique_group_key(std::unordered_set<std::wstring>& used, const std::wstring& base,
                              uint32_t pid)
{
    std::wstring key = base.empty() ? std::wstring(L"Process") : base;
    if (used.count(lower_copy(key)) == 0) {
        used.insert(lower_copy(key));
        return key;
    }
    key = (base.empty() ? std::wstring(L"Process") : base) + L" (" + std::to_wstring(pid) + L")";
    used.insert(lower_copy(key));
    return key;
}

template <typename T>
int compare_values(const T& a, const T& b)
{
    if (a < b) return -1;
    if (b < a) return 1;
    return 0;
}

} // namespace

bool is_protected_process(const ProcessInfo& p)
{
    if (p.pid == 0 || p.pid == 4)
        return true;
    if ((p.flags & ProcessFlags::Protected) != 0)
        return true;
    return is_protected_name(p.name);
}

std::wstring priority_class_label(uint32_t priority_class)
{
    switch (priority_class) {
    case kIdlePriority: return L"Idle";
    case kBelowNormalPriority: return L"Below normal";
    case kNormalPriority: return L"Normal";
    case kAboveNormalPriority: return L"Above normal";
    case kHighPriority: return L"High";
    case kRealtimePriority: return L"Realtime";
    default: return L"Unknown";
    }
}

void rebuild_groups(Snapshot& s)
{
    // Preserve expanded flags by group name from the previous build.
    std::unordered_map<std::wstring, bool> expanded_prev;
    for (const AppGroup& g : s.groups)
        expanded_prev[lower_copy(g.name)] = g.expanded;

    // Index processes by pid.
    std::unordered_map<uint32_t, size_t> by_pid;
    by_pid.reserve(s.processes.size() * 2 + 1);
    for (size_t i = 0; i < s.processes.size(); ++i)
        by_pid[s.processes[i].pid] = i;

    // PIDs owning a visible window (from snapshot.windows, non-empty title).
    std::unordered_set<uint32_t> windowed;
    for (const WindowInfo& w : s.windows) {
        if (!w.title.empty() && by_pid.count(w.pid) != 0)
            windowed.insert(w.pid);
    }

    // For each windowed process, find the top-most ancestor that is itself
    // windowed or has no living parent; descendant chains group under the
    // windowed ancestor. Walk up from each windowed pid until parent is either
    // not windowed (stop at first windowed ancestor? Task Manager groups
    // children under their windowed ancestor, and a windowed child with a
    // non-windowed parent still roots its own group).
    // Resolve owner of every pid: nearest windowed ancestor (walking ppid).
    std::unordered_map<uint32_t, uint32_t> owner; // pid -> windowed ancestor pid
    std::function<uint32_t(uint32_t, int)> resolve = [&](uint32_t pid, int depth) -> uint32_t {
        if (windowed.count(pid) != 0)
            return pid;
        if (depth > 64)
            return 0;
        auto it = by_pid.find(pid);
        if (it == by_pid.end())
            return 0;
        const uint32_t ppid = s.processes[it->second].ppid;
        if (ppid == 0 || ppid == pid || by_pid.count(ppid) == 0)
            return 0;
        return resolve(ppid, depth + 1);
    };
    for (size_t i = 0; i < s.processes.size(); ++i) {
        const ProcessInfo& p = s.processes[i];
        if (windowed.count(p.pid) != 0) {
            owner[p.pid] = p.pid;
            continue;
        }
        const uint32_t anc = resolve(p.pid, 0);
        if (anc != 0)
            owner[p.pid] = anc;
    }

    // Assign categories.
    for (ProcessInfo& p : s.processes) {
        if (is_windows_process_name(p.name) || p.pid == 4) {
            p.category = ProcessCategory::Windows;
        } else if (owner.count(p.pid) != 0) {
            p.category = ProcessCategory::App;
        } else {
            p.category = ProcessCategory::Background;
        }
    }

    // Build groups.
    std::vector<AppGroup> groups;
    std::unordered_map<uint32_t, size_t> app_group_by_ancestor; // ancestor pid -> group index
    std::unordered_map<std::wstring, size_t> app_group_by_name; // lower name -> group index
    std::unordered_set<std::wstring> used_app_names;
    std::unordered_set<std::wstring> used_other_names;

    for (size_t i = 0; i < s.processes.size(); ++i) {
        const ProcessInfo& p = s.processes[i];
        if (p.category == ProcessCategory::App) {
            const uint32_t anc_pid = owner.count(p.pid) ? owner[p.pid] : p.pid;
            const ProcessInfo* anc = nullptr;
            auto ait = by_pid.find(anc_pid);
            if (ait != by_pid.end())
                anc = &s.processes[ait->second];
            const std::wstring base_name =
                anc && !anc->display_name.empty() ? anc->display_name
                                                  : (anc ? anc->name : p.name);
            const std::wstring base_display = base_name;
            const std::wstring publisher = anc ? anc->company : p.company;

            size_t gidx = groups.size();
            auto git = app_group_by_ancestor.find(anc_pid);
            if (git != app_group_by_ancestor.end()) {
                gidx = git->second;
            } else {
                const std::wstring key_low = lower_copy(base_name);
                auto nit = app_group_by_name.find(key_low);
                if (nit != app_group_by_name.end()) {
                    gidx = nit->second;
                    app_group_by_ancestor[anc_pid] = gidx;
                } else {
                    AppGroup g;
                    g.name = base_name.empty() ? p.name : base_name;
                    g.display_name = base_display.empty() ? g.name : base_display;
                    g.publisher = publisher;
                    g.category = ProcessCategory::App;
                    g.main_pid = anc_pid;
                    g.expanded = false;
                    auto eit = expanded_prev.find(lower_copy(g.name));
                    if (eit != expanded_prev.end())
                        g.expanded = eit->second;
                    gidx = groups.size();
                    groups.push_back(std::move(g));
                    app_group_by_ancestor[anc_pid] = gidx;
                    app_group_by_name[key_low] = gidx;
                    used_app_names.insert(key_low);
                }
            }
            groups[gidx].pids.push_back(p.pid);
            add_process_to_agg(groups[gidx].aggregate, p);
            groups[gidx].status_flags |= p.flags;
            continue;
        }

        // Windows and Background processes are listed individually.
        AppGroup g;
        const std::wstring base = p.name.empty() ? std::wstring(L"Unknown") : p.name;
        if (p.category == ProcessCategory::Windows)
            g.name = unique_group_key(used_other_names, base, p.pid);
        else
            g.name = unique_group_key(used_other_names, base, p.pid);
        g.display_name = p.display_name.empty() ? base : p.display_name;
        g.publisher = p.company;
        g.category = p.category;
        g.main_pid = p.pid;
        g.pids.push_back(p.pid);
        g.status_flags = p.flags;
        add_process_to_agg(g.aggregate, p);
        auto eit = expanded_prev.find(lower_copy(g.name));
        if (eit != expanded_prev.end())
            g.expanded = eit->second;
        groups.push_back(std::move(g));
    }

    s.groups = std::move(groups);

    // Recompute totals.
    Agg totals = s.totals;
    double sum_cpu = 0.0;
    uint64_t sum_mem = 0, sum_dr = 0, sum_dw = 0, sum_ns = 0, sum_nr = 0;
    double sum_gpu = 0.0;
    uint32_t sum_proc = 0, sum_threads = 0, sum_handles = 0;
    for (const ProcessInfo& p : s.processes) {
        sum_cpu += p.cpu_percent;
        sum_mem += p.working_set;
        sum_dr += p.disk_read_bps;
        sum_dw += p.disk_write_bps;
        sum_ns += p.net_sent_bps;
        sum_nr += p.net_recv_bps;
        sum_gpu += p.gpu_percent;
        sum_proc += 1;
        sum_threads += p.threads;
        sum_handles += p.handles;
    }
    if (totals.cpu_percent <= 0.0)
        totals.cpu_percent = sum_cpu;
    totals.mem_bytes = sum_mem;
    totals.disk_read_bps = sum_dr;
    totals.disk_write_bps = sum_dw;
    totals.net_sent_bps = sum_ns;
    totals.net_recv_bps = sum_nr;
    totals.gpu_percent = sum_gpu;
    totals.process_count = sum_proc;
    totals.thread_count = sum_threads;
    totals.handle_count = sum_handles;

    // Group memory percentages from the known physical-memory total, when available.
    if (totals.mem_percent > 0.0 && totals.mem_bytes > 0) {
        const double total_mem = static_cast<double>(totals.mem_bytes) / (totals.mem_percent / 100.0);
        if (total_mem > 0.0) {
            for (AppGroup& g : s.groups) {
                g.aggregate.mem_percent =
                    std::min(100.0, static_cast<double>(g.aggregate.mem_bytes) / total_mem * 100.0);
            }
        }
    }
    s.totals = totals;
}

void sort_processes(std::vector<ProcessInfo>& processes, ProcessSortKey key, bool desc)
{
    auto cmp = [key](const ProcessInfo& a, const ProcessInfo& b) -> int {
        switch (key) {
        case ProcessSortKey::Name: {
            std::wstring na = a.display_name.empty() ? a.name : a.display_name;
            std::wstring nb = b.display_name.empty() ? b.name : b.display_name;
            int c = icompare(na, nb);
            if (c == 0)
                c = icompare(a.name, b.name);
            return c;
        }
        case ProcessSortKey::Pid: return compare_values(a.pid, b.pid);
        case ProcessSortKey::Status: return compare_values(a.flags, b.flags);
        case ProcessSortKey::Cpu: return compare_values(a.cpu_percent, b.cpu_percent);
        case ProcessSortKey::Memory: return compare_values(a.working_set, b.working_set);
        case ProcessSortKey::Disk: {
            const uint64_t da = a.disk_read_bps + a.disk_write_bps;
            const uint64_t db = b.disk_read_bps + b.disk_write_bps;
            return compare_values(da, db);
        }
        case ProcessSortKey::Net: {
            const uint64_t na = a.net_sent_bps + a.net_recv_bps;
            const uint64_t nb = b.net_sent_bps + b.net_recv_bps;
            return compare_values(na, nb);
        }
        case ProcessSortKey::Gpu: return compare_values(a.gpu_percent, b.gpu_percent);
        case ProcessSortKey::User: return icompare(a.user, b.user);
        case ProcessSortKey::Threads: return compare_values(a.threads, b.threads);
        case ProcessSortKey::Handles: return compare_values(a.handles, b.handles);
        case ProcessSortKey::Priority:
            return compare_values(priority_rank(a.priority_class), priority_rank(b.priority_class));
        case ProcessSortKey::Path: return icompare(a.path, b.path);
        }
        return 0;
    };
    std::stable_sort(processes.begin(), processes.end(),
                     [&](const ProcessInfo& a, const ProcessInfo& b) {
                         const int c = cmp(a, b);
                         if (c != 0)
                             return desc ? c > 0 : c < 0;
                         return a.pid < b.pid;
                     });
}

void sort_groups(std::vector<AppGroup>& groups, ProcessSortKey key, bool desc)
{
    auto cmp = [key](const AppGroup& a, const AppGroup& b) -> int {
        switch (key) {
        case ProcessSortKey::Name: {
            std::wstring na = a.display_name.empty() ? a.name : a.display_name;
            std::wstring nb = b.display_name.empty() ? b.name : b.display_name;
            int c = icompare(na, nb);
            if (c == 0)
                c = icompare(a.name, b.name);
            return c;
        }
        case ProcessSortKey::Pid: return compare_values(a.main_pid, b.main_pid);
        case ProcessSortKey::Status: return compare_values(a.status_flags, b.status_flags);
        case ProcessSortKey::Cpu: return compare_values(a.aggregate.cpu_percent, b.aggregate.cpu_percent);
        case ProcessSortKey::Memory: return compare_values(a.aggregate.mem_bytes, b.aggregate.mem_bytes);
        case ProcessSortKey::Disk: {
            const uint64_t da = a.aggregate.disk_read_bps + a.aggregate.disk_write_bps;
            const uint64_t db = b.aggregate.disk_read_bps + b.aggregate.disk_write_bps;
            return compare_values(da, db);
        }
        case ProcessSortKey::Net: {
            const uint64_t na = a.aggregate.net_sent_bps + a.aggregate.net_recv_bps;
            const uint64_t nb = b.aggregate.net_sent_bps + b.aggregate.net_recv_bps;
            return compare_values(na, nb);
        }
        case ProcessSortKey::Gpu: return compare_values(a.aggregate.gpu_percent, b.aggregate.gpu_percent);
        case ProcessSortKey::User: return icompare(a.publisher, b.publisher);
        case ProcessSortKey::Threads: return compare_values(a.aggregate.thread_count, b.aggregate.thread_count);
        case ProcessSortKey::Handles: return compare_values(a.aggregate.handle_count, b.aggregate.handle_count);
        case ProcessSortKey::Priority: return compare_values(a.status_flags, b.status_flags);
        case ProcessSortKey::Path: return icompare(a.name, b.name);
        }
        return 0;
    };
    std::stable_sort(groups.begin(), groups.end(),
                     [&](const AppGroup& a, const AppGroup& b) {
                         const int c = cmp(a, b);
                         if (c != 0)
                             return desc ? c > 0 : c < 0;
                         return a.main_pid < b.main_pid;
                     });
}

const ProcessInfo* find_process(const Snapshot& s, uint32_t pid)
{
    for (const ProcessInfo& p : s.processes)
        if (p.pid == pid)
            return &p;
    return nullptr;
}

ProcessInfo* find_process(Snapshot& s, uint32_t pid)
{
    for (ProcessInfo& p : s.processes)
        if (p.pid == pid)
            return &p;
    return nullptr;
}

} // namespace core
