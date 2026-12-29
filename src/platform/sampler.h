#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>

#include "../core/process_model.h"

namespace platform {

// Samples the live system into a core::Snapshot (processes, CPU%, memory, disk,
// network best effort, GPU best effort, grouping). Implemented by the engine.
// Construction is cheap: no sampling happens until sample()/take() is called.
class ProcessSampler {
public:
    ProcessSampler();
    ~ProcessSampler();
    ProcessSampler(const ProcessSampler&) = delete;
    ProcessSampler& operator=(const ProcessSampler&) = delete;

    // Returns the latest snapshot (sampling on the caller's thread).
    const core::Snapshot& sample();
    // Samples and moves the snapshot out (avoids copying all process strings).
    core::Snapshot take();
    // Supplies the per-process GPU utilization map (PID -> %, 0..100) from the
    // asynchronous performance sampler. The sampler itself never blocks on PDH.
    void set_gpu_percent(const std::unordered_map<uint32_t, double>& map);
    // Drops cached rate baselines so the next sample starts fresh.
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace platform
