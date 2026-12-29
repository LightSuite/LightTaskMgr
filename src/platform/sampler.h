#pragma once

#include <memory>

#include "../core/process_model.h"

namespace platform {

// Samples the live system into a core::Snapshot (processes, CPU%, memory, disk,
// network best effort, GPU best effort, grouping). Implemented by the engine.
class ProcessSampler {
public:
    ProcessSampler();
    ~ProcessSampler();
    ProcessSampler(const ProcessSampler&) = delete;
    ProcessSampler& operator=(const ProcessSampler&) = delete;

    // Returns the latest snapshot (sampling on the caller's thread).
    const core::Snapshot& sample();
    // Drops cached rate baselines so the next sample starts fresh.
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace platform
