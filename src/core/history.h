#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "process_model.h"

// App history recorded by LightTaskMgr itself while running (persisted as INI
// text under the data dir, flushed periodically). Not SRUM data.
namespace core {

struct HistoryEntry {
    std::wstring name;
    uint64_t cpu_time_100ns = 0; // cumulative CPU time observed
    uint64_t disk_bytes = 0;     // cumulative disk bytes observed
    uint64_t net_bytes = 0;      // cumulative network bytes (0 / n/a in v1)
    uint64_t last_seen_ms = 0;   // Unix epoch ms
    uint64_t first_seen_ms = 0;  // Unix epoch ms
};

enum class HistorySortKey { Name, CpuTime, Disk, Net, LastActive };

// Merges per-process usage from `snapshot` into `entries` (matched by name),
// updating last_seen_ms / first_seen_ms with `now_ms` (Unix epoch ms).
void history_merge(std::vector<HistoryEntry>& entries, const Snapshot& snapshot, uint64_t now_ms);
void history_sort(std::vector<HistoryEntry>& entries, HistorySortKey key, bool desc);

// INI text: one [section] per entry with key=value lines; round-trips losslessly.
std::wstring history_serialize(const std::vector<HistoryEntry>& entries);
std::vector<HistoryEntry> history_parse(const std::wstring& text);

// Keeps the most recently seen entries when above max_entries.
void history_trim(std::vector<HistoryEntry>& entries, size_t max_entries = 500);

} // namespace core
