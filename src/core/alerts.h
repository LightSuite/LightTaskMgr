#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "process_model.h"

// Sustained-usage alert tracker (pure, deterministic).
// Rule: a process above 80% CPU for 10 s, or above 2 GB working set for 10 s,
// produces one active Alert; it clears when the value drops below the
// threshold. `since_ms` is the time the sustained condition started.
namespace core {

enum class AlertKind { Cpu, Memory };

struct Alert {
    AlertKind kind = AlertKind::Cpu;
    std::wstring name;
    uint32_t pid = 0; // 0 = group/aggregate alert without a single pid
    double value = 0.0;
    double threshold = 0.0;
    uint64_t since_ms = 0;
};

class AlertTracker {
public:
    static constexpr double kCpuThreshold = 80.0;       // percent
    static constexpr double kMemThresholdBytes = 2.0 * 1024.0 * 1024.0 * 1024.0; // 2 GB
    static constexpr uint64_t kSustainMs = 10000;       // 10 s

    void tick(const Snapshot& snapshot, uint64_t now_ms);
    std::vector<Alert> active() const;
    void dismiss(uint32_t pid, AlertKind kind);
    void reset();

private:
    struct Track {
        AlertKind kind = AlertKind::Cpu;
        std::wstring name;
        uint32_t pid = 0;
        uint64_t since_ms = 0;
        double value = 0.0;
        double threshold = 0.0;
    };
    std::vector<Track> tracks_; // candidates currently above threshold
    std::vector<Alert> active_;
};

} // namespace core
