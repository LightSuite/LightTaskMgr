#include "probalance.h"

#include <algorithm>
#include <cwctype>

namespace core {
namespace {

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

std::wstring process_label(const ProcessInfo& p)
{
    return p.name.empty() ? (p.display_name.empty() ? (L"PID " + std::to_wstring(p.pid)) : p.display_name)
                          : p.name;
}

} // namespace

bool probalance_is_light_name(const std::wstring& exe_name)
{
    const std::wstring n = lower_copy(exe_name);
    if (n.empty())
        return false;
    // Every Light family app (LightTaskMgr, LightCleaner, LightAPO, LightMusic,
    // LightCompressor, LightMonitor, LightSuite, LightAPM, LightLink, ...) plus
    // its DEV build is protected from ProBalance.
    if (n.rfind(L"light", 0) == 0)
        return true;
    return n.find(L"lightlink") != std::wstring::npos;
}

std::vector<ProBalanceRestrained> ProBalanceEngine::restrained_list() const
{
    std::vector<ProBalanceRestrained> out;
    out.reserve(restrained_.size() + restrained_.size());
    for (const auto& kv : restrained_) {
        ProBalanceRestrained r;
        r.pid = kv.first;
        r.original_priority = kv.second.original_priority;
        r.applied_priority = kBelowNormalPriority;
        r.name = kv.second.name;
        out.push_back(std::move(r));
    }
    std::sort(out.begin(), out.end(), [](const ProBalanceRestrained& a, const ProBalanceRestrained& b) {
        return a.pid < b.pid;
    });
    return out;
}

void ProBalanceEngine::drop(uint32_t pid)
{
    restrained_.erase(pid);
}

std::vector<ProBalanceAction> ProBalanceEngine::exclude(uint32_t pid)
{
    std::vector<ProBalanceAction> out;
    const auto it = restrained_.find(pid);
    if (it != restrained_.end()) {
        ProBalanceAction a;
        a.kind = ProBalanceActionKind::RestorePriority;
        a.pid = pid;
        a.priority_class = it->second.original_priority;
        a.name = it->second.name;
        out.push_back(std::move(a));
        restrained_.erase(it);
    }
    excluded_.insert(pid);
    return out;
}

std::vector<ProBalanceAction> ProBalanceEngine::restore_all()
{
    std::vector<ProBalanceAction> out;
    out.reserve(restrained_.size() + restrained_.size());
    for (auto& kv : restrained_) {
        ProBalanceAction a;
        a.kind = ProBalanceActionKind::RestorePriority;
        a.pid = kv.first;
        a.priority_class = kv.second.original_priority;
        a.name = kv.second.name;
        out.push_back(std::move(a));
    }
    restrained_.clear();
    return out;
}

std::vector<ProBalanceAction> ProBalanceEngine::tick(uint64_t now_ms, const Snapshot& snap, double system_cpu,
                                                     uint32_t foreground_pid, uint32_t self_pid,
                                                     const ProBalanceConfig& cfg, bool enabled)
{
    std::vector<ProBalanceAction> actions;
    if (!enabled)
        return restore_all();

    std::unordered_map<uint32_t, const ProcessInfo*> by_pid;
    by_pid.reserve(snap.processes.size() * 2 + 1);
    for (const ProcessInfo& p : snap.processes)
        by_pid.emplace(p.pid, &p);

    // 1) Restore restrained processes when the system or the process calms down,
    //    when the process exits, or when it changed its own priority.
    for (auto it = restrained_.begin(); it != restrained_.end();) {
        const uint32_t pid = it->first;
        const Entry entry = it->second;
        const auto pit = by_pid.find(pid);
        if (pit == by_pid.end()) {
            it = restrained_.erase(it);
            continue;
        }
        const ProcessInfo& p = *pit->second;
        // If the process no longer runs at the priority we applied, it changed
        // its own priority: forget it without overriding the new choice.
        if (p.priority_class != kBelowNormalPriority && p.priority_class != entry.original_priority) {
            it = restrained_.erase(it);
            continue;
        }
        const bool load_dropped = system_cpu <= cfg.system_threshold - cfg.restore_margin;
        const bool quiet = p.cpu_percent < cfg.restore_process_below;
        if (load_dropped || quiet) {
            ProBalanceAction a;
            a.kind = ProBalanceActionKind::RestorePriority;
            a.pid = pid;
            a.priority_class = entry.original_priority;
            a.name = entry.name;
            actions.push_back(std::move(a));
            it = restrained_.erase(it);
            continue;
        }
        ++it;
    }

    // 2) Restrain noisy background processes only while system CPU is high.
    if (system_cpu >= cfg.system_threshold && actions.size() < cfg.max_actions_per_tick) {
        std::vector<const ProcessInfo*> candidates;
        for (const ProcessInfo& p : snap.processes) {
            if (p.pid == 0 || p.pid == 4)
                continue;
            if (p.pid == foreground_pid || p.pid == self_pid)
                continue;
            if (p.cpu_percent < cfg.process_threshold)
                continue;
            if (p.priority_class != kNormalPriority)
                continue; // never touch processes with a non-Normal priority
            if ((p.flags & ProcessFlags::Protected) != 0 || is_protected_process(p))
                continue;
            if (probalance_is_light_name(p.name))
                continue;
            if (restrained_.count(p.pid) != 0 || excluded_.count(p.pid) != 0)
                continue;
            candidates.push_back(&p);
        }
        std::sort(candidates.begin(), candidates.end(), [](const ProcessInfo* a, const ProcessInfo* b) {
            if (a->cpu_percent != b->cpu_percent)
                return a->cpu_percent > b->cpu_percent;
            return a->pid < b->pid;
        });
        for (const ProcessInfo* p : candidates) {
            if (actions.size() >= cfg.max_actions_per_tick)
                break;
            Entry e;
            e.original_priority = p->priority_class;
            e.restrained_since_ms = now_ms;
            e.name = process_label(*p);
            restrained_.emplace(p->pid, e);
            ProBalanceAction a;
            a.kind = ProBalanceActionKind::LowerPriority;
            a.pid = p->pid;
            a.priority_class = kBelowNormalPriority;
            a.name = e.name;
            actions.push_back(std::move(a));
        }
    }
    return actions;
}

} // namespace core
