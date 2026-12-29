#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "process_model.h"

// Pure, conservative ProBalance engine. It only temporarily lowers priority
// (Normal -> Below normal) for noisy background processes while the system is
// under CPU contention, and restores it when load drops, the process becomes
// quiet, the user excludes it, ProBalance is disabled, or the app exits.
// Never touches the foreground process, the calling process, protected or
// Light-family processes, or processes that already run at a non-Normal priority.
namespace core {

struct ProBalanceConfig {
    double system_threshold = 70.0;      // total CPU% that counts as contention
    double process_threshold = 15.0;     // per-process CPU% needed to restrain
    double restore_margin = 10.0;        // restore when CPU% <= threshold - margin
    double restore_process_below = 3.0;  // restore when process CPU% drops below this
    size_t max_actions_per_tick = 2;    // cap work per refresh tick
};

struct ProBalanceRestrained {
    uint32_t pid = 0;
    uint32_t original_priority = 0x20;
    uint32_t applied_priority = 0x4000;
    std::wstring name;
};

enum class ProBalanceActionKind { LowerPriority, RestorePriority };

struct ProBalanceAction {
    ProBalanceActionKind kind = ProBalanceActionKind::LowerPriority;
    uint32_t pid = 0;
    uint32_t priority_class = 0;
    std::wstring name;
};

bool probalance_is_light_name(const std::wstring& exe_name);

class ProBalanceEngine {
public:
    static constexpr uint32_t kNormalPriority = 0x20;
    static constexpr uint32_t kBelowNormalPriority = 0x4000;

    // Evaluates one refresh tick. `enabled == false` restores everything.
    std::vector<ProBalanceAction> tick(uint64_t now_ms, const Snapshot& snap, double system_cpu,
                                       uint32_t foreground_pid, uint32_t self_pid, const ProBalanceConfig& cfg,
                                       bool enabled);

    // Drop a restrained entry after its action failed (e.g. access denied).
    void drop(uint32_t pid);
    // Exclude a PID: removes restraint and returns its restore action (if any).
    std::vector<ProBalanceAction> exclude(uint32_t pid);
    bool is_excluded(uint32_t pid) const { return excluded_.count(pid) != 0; }
    void clear_exclusions() { excluded_.clear(); }
    bool is_restrained(uint32_t pid) const { return restrained_.count(pid) != 0; }
    std::vector<ProBalanceRestrained> restrained_list() const;
    // Restore actions for every restrained process (app exit).
    std::vector<ProBalanceAction> restore_all();

private:
    struct Entry {
        uint32_t original_priority = kNormalPriority;
        uint64_t restrained_since_ms = 0;
        std::wstring name;
    };
    std::unordered_map<uint32_t, Entry> restrained_;
    std::unordered_set<uint32_t> excluded_;
};

} // namespace core
