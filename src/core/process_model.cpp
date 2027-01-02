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
    a.cpu_time_100ns += p.cpu_time_100ns;
    // Lifetime peak is a high-water mark per process; a group shows the
    // largest member peak instead of summing peaks (which would double count
    // memory that was never resident at the same time).
    a.peak_working_set = std::max(a.peak_working_set, p.peak_working_set);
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

std::wstring normalize_path_lower(const std::wstring& path)
{
    std::wstring out;
    out.reserve(path.size());
    for (wchar_t c : path) {
        if (c == L'/')
            out.push_back(L'\\');
        else if (c >= L'A' && c <= L'Z')
            out.push_back(static_cast<wchar_t>(c - L'A' + L'a'));
        else
            out.push_back(c);
    }
    return out;
}

std::wstring dir_of_lower(const std::wstring& path_lower)
{
    const size_t pos = path_lower.find_last_of(L'\\');
    return pos == std::wstring::npos ? std::wstring() : path_lower.substr(0, pos);
}

// Shared directories that must never make an unrelated launcher look like the
// app family root (e.g. explorer.exe in C:\Windows parenting System32 tools).
bool is_generic_app_dir(const std::wstring& dir_lower)
{
    if (dir_lower.size() <= 3)
        return true;
    const size_t pos = dir_lower.find_last_of(L'\\');
    const std::wstring base = pos == std::wstring::npos ? dir_lower : dir_lower.substr(pos + 1);
    static const std::unordered_set<std::wstring>& kGeneric = [] {
        static const wchar_t* const names[] = {
            L"windows", L"system32", L"syswow64", L"winsxs", L"program files",
            L"program files (x86)", L"users", L"appdata", L"local", L"roaming",
            L"programdata", L"temp", L"common files", L"windowsapps"
        };
        std::unordered_set<std::wstring> s;
        for (const wchar_t* name : names)
            s.insert(name);
        return s;
    }();
    return kGeneric.count(base) != 0;
}

// Packaged/UWP app identity from the path: the ...\WindowsApps\<PackageDir>
// folder is the package root shared by every executable in that package.
std::wstring packaged_root_lower(const std::wstring& path)
{
    const std::wstring p = normalize_path_lower(path);
    static const std::wstring kMarker = L"\\windowsapps\\";
    const size_t pos = p.find(kMarker);
    if (pos == std::wstring::npos)
        return std::wstring();
    const size_t start = pos + kMarker.size();
    const size_t end = p.find(L'\\', start);
    if (end == std::wstring::npos || end == start)
        return std::wstring();
    return p.substr(0, end);
}

// A non-windowed process may fold into a windowed process's app group only
// when it belongs to the same app installation: same directory, or an
// ancestor directory inside that installation (Steam\steam.exe ->
// Steam\bin\cef\...\steamwebhelper.exe), never a generic shell/system dir.
// Packaged executables in the same WindowsApps package dir are one family.
bool same_app_family(const ProcessInfo& parent, const ProcessInfo& child)
{
    if (parent.session != child.session)
        return false;
    const std::wstring ppkg = packaged_root_lower(parent.path);
    if (!ppkg.empty() && ppkg == packaged_root_lower(child.path))
        return true;
    if (!parent.path.empty() && !child.path.empty()) {
        const std::wstring pd = dir_of_lower(normalize_path_lower(parent.path));
        const std::wstring cp = normalize_path_lower(child.path);
        const std::wstring cd = dir_of_lower(cp);
        if (pd.empty() || is_generic_app_dir(pd))
            return false;
        if (pd == cd)
            return true;
        return cp.size() > pd.size() + 1 && cp.compare(0, pd.size(), pd) == 0 &&
               cp[pd.size()] == L'\\';
    }
    return !parent.name.empty() && icompare(parent.name, child.name) == 0;
}

// Shell/console launchers are never app-family roots for a separate windowed app.
bool is_shell_or_launcher_name(const std::wstring& raw_name)
{
    const std::wstring n = lower_copy(raw_name);
    if (n.empty())
        return false;
    static const std::unordered_set<std::wstring>& kNames = [] {
        static const wchar_t* const names[] = {
            L"explorer.exe", L"cmd.exe", L"powershell.exe", L"pwsh.exe",
            L"conhost.exe", L"windowsterminal.exe", L"openconsole.exe",
            L"wscript.exe", L"cscript.exe", L"rundll32.exe", L"dllhost.exe"
        };
        std::unordered_set<std::wstring> s;
        for (const wchar_t* name : names)
            s.insert(name);
        return s;
    }();
    return kNames.count(n) != 0;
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

bool valid_process_parent(const ProcessInfo& child, const ProcessInfo& parent)
{
    if (child.ppid == 0 || child.ppid == child.pid)
        return false;
    if (parent.pid != child.ppid)
        return false;
    if (child.start_time_ms != 0 && parent.start_time_ms != 0 &&
        parent.start_time_ms > child.start_time_ms)
        return false;
    return true;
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

    const int n = static_cast<int>(s.processes.size());

    // Index processes by pid (first occurrence wins; snapshot pids are unique).
    std::unordered_map<uint32_t, int> by_pid;
    by_pid.reserve(static_cast<size_t>(n) * 2 + 1);
    for (int i = 0; i < n; ++i)
        by_pid.emplace(s.processes[static_cast<size_t>(i)].pid, i);

    // Structural parent links: valid ppid present in this snapshot and not a
    // stale link caused by PID reuse (parent started after child).
    std::vector<int> parent(static_cast<size_t>(n), -1);
    for (int i = 0; i < n; ++i) {
        const ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        auto it = by_pid.find(p.ppid);
        if (it != by_pid.end() && it->second != i &&
            valid_process_parent(p, s.processes[static_cast<size_t>(it->second)]))
            parent[static_cast<size_t>(i)] = it->second;
    }

    auto is_windows_static = [](const ProcessInfo& p) {
        return p.pid == 0 || p.pid == 4 || is_windows_process_name(p.name);
    };

    // True when the direct parent is a Windows/system host (services.exe,
    // wininit, svchost, ...): such children are services/background, never a
    // user-facing app root.
    auto is_service_context = [&](int idx) {
        const int par = parent[static_cast<size_t>(idx)];
        if (par < 0)
            return false;
        const ProcessInfo& pp = s.processes[static_cast<size_t>(par)];
        return is_windows_static(pp) || is_protected_process(pp);
    };

    std::vector<int> child_count(static_cast<size_t>(n), 0);
    for (int i = 0; i < n; ++i) {
        const int par = parent[static_cast<size_t>(i)];
        if (par >= 0)
            ++child_count[static_cast<size_t>(par)];
    }
    auto has_family_descendant = [&](int root) {
        for (int i = 0; i < n; ++i) {
            if (i == root)
                continue;
            if (!same_app_family(s.processes[static_cast<size_t>(root)],
                                 s.processes[static_cast<size_t>(i)]))
                continue;
            int cur = i;
            for (int step = 0; step < n; ++step) {
                const int par = parent[static_cast<size_t>(cur)];
                if (par < 0)
                    break;
                if (par == root)
                    return true;
                cur = par;
            }
        }
        return false;
    };

    // PIDs owning a visible titled window (from snapshot.windows).
    std::unordered_set<uint32_t> windowed;
    for (const WindowInfo& w : s.windows) {
        if (!w.title.empty() && by_pid.count(w.pid) != 0)
            windowed.insert(w.pid);
    }

    std::vector<int> owner_root(static_cast<size_t>(n), -1);
    std::vector<std::wstring> root_key(static_cast<size_t>(n));

    // 1) Windowed app roots: climb through valid, non-windowed same-family
    // ancestors (steamwebhelper.exe -> steam.exe) but stop at any other
    // windowed app, shell/launcher, system process, generic dir or
    // cross-family parent. A windowed app launched by explorer.exe roots its
    // own group instead of nesting under explorer.
    for (int i = 0; i < n; ++i) {
        const ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        if (windowed.count(p.pid) == 0)
            continue;
        int cur = i;
        for (int step = 0; step < n; ++step) {
            const int par = parent[static_cast<size_t>(cur)];
            if (par < 0)
                break;
            const ProcessInfo& pp = s.processes[static_cast<size_t>(par)];
            const bool packaged_parent = !packaged_root_lower(pp.path).empty();
            if (windowed.count(pp.pid) != 0 && !packaged_parent)
                break;
            if (is_windows_static(pp) || is_protected_process(pp) || is_shell_or_launcher_name(pp.name))
                break;
            if (!same_app_family(pp, s.processes[static_cast<size_t>(cur)]) && !packaged_parent)
                break;
            cur = par;
        }
        const int root = cur;
        for (int c = i;; c = parent[static_cast<size_t>(c)]) {
            owner_root[static_cast<size_t>(c)] = root;
            if (c == root)
                break;
            const int next = parent[static_cast<size_t>(c)];
            if (next < 0)
                break;
        }
    }

    // 2) Packaged apps (path under ...\WindowsApps\<PackageDir>): all
    // executables from the same package are one app identity, even when they
    // have no visible window or their parent already exited. Children spawned
    // by services/Windows hosts stay Background services.
    std::unordered_map<std::wstring, int> pkg_root;
    std::vector<std::wstring> pkg_of(static_cast<size_t>(n));
    auto pkg_score = [&](int i) {
        return (windowed.count(s.processes[static_cast<size_t>(i)].pid) != 0 ? 100000 : 0) +
               child_count[static_cast<size_t>(i)];
    };
    for (int i = 0; i < n; ++i) {
        const ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        if (is_windows_static(p) || is_protected_process(p))
            continue;
        const std::wstring pkg = packaged_root_lower(p.path);
        if (pkg.empty() || p.session == 0 || is_service_context(i))
            continue;
        pkg_of[static_cast<size_t>(i)] = pkg;
        auto it = pkg_root.find(pkg);
        if (it == pkg_root.end() ||
            pkg_score(i) > pkg_score(it->second))
            pkg_root[pkg] = i;
    }
    // Assign every non-service packaged process to its package root and tag
    // the group key so separate package processes always merge together.
    for (const auto& kv : pkg_root) {
        const int r = kv.second;
        root_key[static_cast<size_t>(r)] = L"pkg:" + kv.first;
    }
    for (int i = 0; i < n; ++i) {
        if (pkg_of[static_cast<size_t>(i)].empty())
            continue;
        owner_root[static_cast<size_t>(i)] =
            pkg_root[pkg_of[static_cast<size_t>(i)]];
    }

    // 3) Tray-only / unwindowed apps: a non-windowed user-session process that
    // roots a same-install-family process (Steam -> steamwebhelper) is its own
    // app even without a visible titled window. Services and session-0
    // processes never qualify, and a same-family child stays under its parent.
    for (int i = 0; i < n; ++i) {
        if (owner_root[static_cast<size_t>(i)] >= 0)
            continue;
        const ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        if (is_windows_static(p) || is_protected_process(p) || p.session == 0 ||
            is_shell_or_launcher_name(p.name) || !packaged_root_lower(p.path).empty())
            continue;
        if (is_service_context(i))
            continue;
        const int par = parent[static_cast<size_t>(i)];
        if (par >= 0 &&
            same_app_family(s.processes[static_cast<size_t>(par)], p))
            continue;
        if (par >= 0 && owner_root[static_cast<size_t>(par)] >= 0) {
            const int r = owner_root[static_cast<size_t>(par)];
            // A non-shell app root (e.g. a packaged app) absorbs its child
            // helpers; only shell/launcher parents leave a tray app separate.
            if (!is_shell_or_launcher_name(s.processes[static_cast<size_t>(r)].name))
                continue;
        }
        if (!has_family_descendant(i))
            continue;
        owner_root[static_cast<size_t>(i)] = i;
    }

    // 4) Membership propagation for descendants: same-family steps always
    // inherit; a non-shell app root (installed/packaged app) also absorbs its
    // non-packaged child helpers (e.g. PC Manager -> msedgewebview2.exe).
    // Shell roots (explorer.exe) only absorb same-family children, never
    // unrelated background apps or services.
    for (int i = 0; i < n; ++i) {
        if (owner_root[static_cast<size_t>(i)] >= 0)
            continue;
        const ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        if (is_windows_static(p) || is_protected_process(p) || p.session == 0)
            continue;
        if (!packaged_root_lower(p.path).empty())
            continue; // packaged service/background stays out of non-pkg apps
        int cur = i;
        for (int step = 0; step < n; ++step) {
            const int par = parent[static_cast<size_t>(cur)];
            if (par < 0)
                break;
            const ProcessInfo& pp = s.processes[static_cast<size_t>(par)];
            const ProcessInfo& cp = s.processes[static_cast<size_t>(cur)];
            if (is_windows_static(pp) || is_protected_process(pp))
                break;
            const bool samefam = same_app_family(pp, cp);
            if (owner_root[static_cast<size_t>(par)] >= 0) {
                const int r = owner_root[static_cast<size_t>(par)];
                if (samefam) {
                    owner_root[static_cast<size_t>(i)] = r;
                } else if (!is_shell_or_launcher_name(s.processes[static_cast<size_t>(r)].name)) {
                    owner_root[static_cast<size_t>(i)] = r;
                }
                break;
            }
            if (!samefam)
                break;
            cur = par;
        }
    }

    // Assign categories.
    for (int i = 0; i < n; ++i) {
        ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        if (is_windows_static(p)) {
            p.category = ProcessCategory::Windows;
            owner_root[static_cast<size_t>(i)] = -1; // Windows processes stay individual
        } else if (owner_root[static_cast<size_t>(i)] >= 0) {
            p.category = ProcessCategory::App;
        } else {
            p.category = ProcessCategory::Background;
        }
    }

    // Build groups: each process index lands in exactly one group.
    std::vector<AppGroup> groups;
    std::unordered_map<std::wstring, size_t> app_group_by_name; // group key -> group index
    std::unordered_set<std::wstring> used_other_names;

    for (int i = 0; i < n; ++i) {
        const ProcessInfo& p = s.processes[static_cast<size_t>(i)];
        if (p.category == ProcessCategory::App) {
            const int r = owner_root[static_cast<size_t>(i)];
            const ProcessInfo& rootp =
                r >= 0 ? s.processes[static_cast<size_t>(r)] : p;
            std::wstring label = rootp.display_name.empty() ? rootp.name : rootp.display_name;
            if (label.empty())
                label = p.name.empty() ? std::wstring(L"Process") : p.name;
            const std::wstring key_low =
                (r >= 0 && !root_key[static_cast<size_t>(r)].empty())
                    ? root_key[static_cast<size_t>(r)]
                    : lower_copy(label);
            auto nit = app_group_by_name.find(key_low);
            size_t gidx = 0;
            if (nit == app_group_by_name.end()) {
                AppGroup g;
                g.name = label;
                g.display_name = label;
                g.publisher = rootp.company;
                g.category = ProcessCategory::App;
                g.main_pid = rootp.pid;
                g.expanded = false;
                auto eit = expanded_prev.find(lower_copy(g.name));
                if (eit != expanded_prev.end())
                    g.expanded = eit->second;
                gidx = groups.size();
                groups.push_back(std::move(g));
                app_group_by_name[key_low] = gidx;
            } else {
                gidx = nit->second;
            }
            groups[gidx].pids.push_back(p.pid);
            add_process_to_agg(groups[gidx].aggregate, p);
            groups[gidx].status_flags |= p.flags;
            continue;
        }

        // Windows and Background processes are listed individually.
        AppGroup g;
        const std::wstring base = p.name.empty() ? std::wstring(L"Unknown") : p.name;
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
    uint64_t sum_cpu_time = 0, max_peak = 0;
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
        sum_cpu_time += p.cpu_time_100ns;
        max_peak = std::max(max_peak, p.peak_working_set);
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
    totals.cpu_time_100ns = sum_cpu_time;
    totals.peak_working_set = max_peak;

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
        case ProcessSortKey::Status:
            return compare_values(status_sort_rank(a.flags), status_sort_rank(b.flags));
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
        case ProcessSortKey::PeakWorkingSet: return compare_values(a.peak_working_set, b.peak_working_set);
        case ProcessSortKey::CpuTime: return compare_values(a.cpu_time_100ns, b.cpu_time_100ns);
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
        case ProcessSortKey::Status:
            return compare_values(status_sort_rank(a.status_flags), status_sort_rank(b.status_flags));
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
        case ProcessSortKey::PeakWorkingSet:
            return compare_values(a.aggregate.peak_working_set, b.aggregate.peak_working_set);
        case ProcessSortKey::CpuTime: return compare_values(a.aggregate.cpu_time_100ns, b.aggregate.cpu_time_100ns);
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

ProcessIdentity process_identity(const ProcessInfo& p)
{
    return ProcessIdentity{ p.pid, p.start_time_ms };
}

const ProcessInfo* find_process_identity(const Snapshot& s, const ProcessIdentity& id)
{
    if (id.pid == 0)
        return nullptr;
    for (const ProcessInfo& p : s.processes) {
        if (p.pid != id.pid)
            continue;
        return p.start_time_ms == id.start_time_ms ? &p : nullptr;
    }
    return nullptr;
}

int status_sort_rank(uint32_t flags)
{
    if ((flags & ProcessFlags::Suspended) != 0)
        return 2;
    if ((flags & ProcessFlags::Efficient) != 0)
        return 1;
    return 0;
}

} // namespace core
