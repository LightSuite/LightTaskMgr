#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

#include "rules.h"

// Pure rule evaluator: turns persistent rules + watchdogs into concrete
// actions. Never emits a terminate action. Win32-free.
namespace core {

enum class RuleActionKind { SetPriority, SetAffinity, Efficiency, WatchdogLowerPriority, WatchdogEfficiency, WatchdogSmartTrim };

struct RuleAction {
    RuleActionKind kind = RuleActionKind::SetPriority;
    uint32_t pid = 0;
    uint64_t rule_id = 0;
    uint32_t priority_class = 0;
    uint64_t affinity_mask = 0;
    bool efficiency_enable = false;
    std::wstring name;        // process exe/display name
    std::wstring rule_label;  // human description for notices
};

const wchar_t* rule_action_kind_label(RuleActionKind kind);

class RuleEngine {
public:
    static constexpr size_t kMaxActionsPerTick = 8;

    // Evaluates all rules once against a snapshot. Persistent actions fire once
    // per (rule, process instance, kind); watchdogs fire after the CPU threshold
    // is sustained for the configured duration and then cool down.
    std::vector<RuleAction> tick(uint64_t now_ms, const Snapshot& snap, const std::vector<Rule>& rules);

    // Report the platform result of an emitted action. Access-denied failures
    // enqueue at most one notice per rule and kind.
    void on_result(const RuleAction& action, bool ok);

    // Pops the oldest pending notice (empty when none).
    std::wstring take_notice();

    void reset();

private:
    std::unordered_set<std::wstring> applied_;
    struct WatchState {
        bool active = false;
        bool fired = false;
        uint64_t since_ms = 0;
        uint64_t last_fire_ms = 0;
    };
    std::map<std::wstring, WatchState> watch_;
    std::unordered_set<std::wstring> denied_;
    std::vector<std::wstring> notices_;
};

} // namespace core
