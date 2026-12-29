#include "rule_engine.h"

#include <algorithm>

namespace core {
namespace {

std::wstring instance_key(uint64_t rule_id, const ProcessInfo& p)
{
    // start_time_ms distinguishes a reused PID from the original process.
    return std::to_wstring(rule_id) + L"|" + std::to_wstring(p.pid) + L"|" +
           std::to_wstring(p.start_time_ms);
}

std::wstring process_label(const ProcessInfo& p)
{
    return p.name.empty() ? (p.display_name.empty() ? (L"PID " + std::to_wstring(p.pid)) : p.display_name)
                          : p.name;
}

} // namespace

const wchar_t* rule_action_kind_label(RuleActionKind kind)
{
    switch (kind) {
    case RuleActionKind::SetPriority: return L"set priority";
    case RuleActionKind::SetAffinity: return L"set CPU affinity";
    case RuleActionKind::Efficiency: return L"efficiency mode";
    case RuleActionKind::WatchdogLowerPriority: return L"watchdog lower priority";
    case RuleActionKind::WatchdogEfficiency: return L"watchdog efficiency mode";
    case RuleActionKind::WatchdogSmartTrim: return L"watchdog SmartTrim";
    }
    return L"rule action";
}

std::vector<RuleAction> RuleEngine::tick(uint64_t now_ms, const Snapshot& snap, const std::vector<Rule>& rules)
{
    std::vector<RuleAction> actions;
    if (rules.empty())
        return actions;
    for (const Rule& rule : rules) {
        if (!rule.enabled || rule.match.empty())
            continue;
        for (const ProcessInfo& p : snap.processes) {
            if (actions.size() >= kMaxActionsPerTick)
                return actions;
            if (p.pid == 0 || !rule_matches(rule, p))
                continue;
            const std::wstring base = instance_key(rule.id, p);
            auto emit = [&](RuleActionKind kind, std::initializer_list<const wchar_t*> kinds) {
                std::wstring key = base + L"|";
                for (const wchar_t* k : kinds)
                    key += k;
                if (applied_.count(key) != 0)
                    return false;
                applied_.insert(key);
                RuleAction a;
                a.kind = kind;
                a.pid = p.pid;
                a.rule_id = rule.id;
                a.name = process_label(p);
                a.rule_label = rule_summary(rule);
                actions.push_back(std::move(a));
                return true;
            };
            // Persistent priority.
            if (rule.priority_class != 0 && p.priority_class != rule.priority_class) {
                const size_t before = actions.size();
                if (emit(RuleActionKind::SetPriority, { L"prio" }) && actions.size() > before)
                    actions.back().priority_class = rule.priority_class;
            }
            if (actions.size() >= kMaxActionsPerTick)
                return actions;
            // Persistent CPU affinity (current mask is not in the snapshot, so
            // it is applied once per process instance).
            if (rule.affinity_mask != 0) {
                const size_t before = actions.size();
                if (emit(RuleActionKind::SetAffinity, { L"aff" }) && actions.size() > before)
                    actions.back().affinity_mask = rule.affinity_mask;
            }
            if (actions.size() >= kMaxActionsPerTick)
                return actions;
            // Persistent efficiency mode.
            if (rule.efficiency == 1 && (p.flags & ProcessFlags::Efficient) == 0) {
                const size_t before = actions.size();
                if (emit(RuleActionKind::Efficiency, { L"eco1" }) && actions.size() > before)
                    actions.back().efficiency_enable = true;
            } else if (rule.efficiency == 0 && (p.flags & ProcessFlags::Efficient) != 0) {
                const size_t before = actions.size();
                if (emit(RuleActionKind::Efficiency, { L"eco0", L"eco1" }) && actions.size() > before)
                    actions.back().efficiency_enable = false;
            }
            if (actions.size() >= kMaxActionsPerTick)
                return actions;
            // Watchdog: CPU% >= threshold sustained for duration -> one action.
            if (rule.watchdog_enabled) {
                const int threshold = std::max(1, std::min(100, rule.cpu_threshold));
                const int duration_s = std::max(1, rule.duration_s);
                const std::wstring wkey = L"w|" + base;
                WatchState& ws = watch_[wkey];
                if (p.cpu_percent >= static_cast<double>(threshold)) {
                    if (!ws.active) {
                        ws.active = true;
                        ws.since_ms = now_ms;
                    }
                    const uint64_t sustained = now_ms >= ws.since_ms ? now_ms - ws.since_ms : 0;
                    const uint64_t cooldown = static_cast<uint64_t>(std::max(duration_s, 15)) * 1000ULL;
                    const bool ready = sustained >= static_cast<uint64_t>(duration_s) * 1000ULL &&
                                       (!ws.fired ||
                                        (now_ms >= ws.last_fire_ms && now_ms - ws.last_fire_ms >= cooldown));
                    if (ready) {
                        RuleAction a;
                        a.rule_id = rule.id;
                        a.pid = p.pid;
                        a.name = process_label(p);
                        a.rule_label = rule_summary(rule);
                        switch (rule.watchdog_action) {
                        case RuleWatchAction::LowerPriority:
                            a.kind = RuleActionKind::WatchdogLowerPriority;
                            a.priority_class = 0x4000; // Below normal
                            break;
                        case RuleWatchAction::Efficiency:
                            a.kind = RuleActionKind::WatchdogEfficiency;
                            a.efficiency_enable = true;
                            break;
                        case RuleWatchAction::SmartTrim:
                            a.kind = RuleActionKind::WatchdogSmartTrim;
                            break;
                        }
                        actions.push_back(std::move(a));
                        ws.fired = true;
                        ws.last_fire_ms = now_ms;
                        ws.since_ms = now_ms;
                    }
                } else {
                    ws.active = false;
                    ws.since_ms = 0;
                }
            }
        }
    }
    return actions;
}

void RuleEngine::on_result(const RuleAction& action, bool ok)
{
    if (ok)
        return;
    const std::wstring key = std::to_wstring(action.rule_id) + L"|" + std::to_wstring(static_cast<int>(action.kind));
    if (denied_.count(key) != 0)
        return;
    denied_.insert(key);
    notices_.push_back(std::wstring(L"Access denied applying rule (") + rule_action_kind_label(action.kind) +
                       L") to " + action.name +
                       L". Some processes are protected or need administrator rights.");
}

std::wstring RuleEngine::take_notice()
{
    if (notices_.empty())
        return std::wstring();
    const std::wstring n = notices_.front();
    notices_.erase(notices_.begin());
    return n;
}

void RuleEngine::reset()
{
    applied_.clear();
    watch_.clear();
    denied_.clear();
    notices_.clear();
}

} // namespace core
