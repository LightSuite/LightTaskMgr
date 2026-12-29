#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "process_model.h"

// Persistent per-app rules ("Rules" page). Pure/Win32-free.
namespace core {

enum class RuleWatchAction { LowerPriority = 0, Efficiency = 1, SmartTrim = 2 };

struct Rule {
    uint64_t id = 0;
    bool enabled = true;
    std::wstring match;        // wildcard pattern on exe name or full path
    bool match_path = false;   // false = executable name, true = full path
    uint32_t priority_class = 0; // 0 = no persistent priority change
    uint64_t affinity_mask = 0;  // 0 = no persistent affinity change
    int efficiency = -1;         // -1 = no change, 0 = off, 1 = on
    bool watchdog_enabled = false;
    int cpu_threshold = 80;     // percent (1..100)
    int duration_s = 5;         // seconds sustained
    RuleWatchAction watchdog_action = RuleWatchAction::LowerPriority;
};

// Case-insensitive wildcard match ('*' = any run, '?' = one character).
bool rule_wildcard_match(const std::wstring& pattern, const std::wstring& text);
bool rule_matches(const Rule& rule, const ProcessInfo& p);

// Single-line persistence format (stored in settings.ini under `rules=`).
std::wstring rules_serialize(const std::vector<Rule>& rules);
bool rules_parse(const std::wstring& text, std::vector<Rule>& out);
uint64_t rules_next_id(const std::vector<Rule>& rules);

std::wstring rule_action_label(RuleWatchAction action);
std::wstring rule_summary(const Rule& rule);
std::wstring rule_match_status(const Rule& rule, const Snapshot& snap);

} // namespace core
