#include "alerts.h"

#include <algorithm>
#include <limits>

namespace core {

void AlertTracker::tick(const Snapshot& snapshot, uint64_t now_ms)
{
    std::vector<Track> next;
    next.reserve(snapshot.processes.size() * 2);

    auto find_old = [&](uint32_t pid, AlertKind kind) -> const Track* {
        for (const Track& t : tracks_) {
            if (t.pid == pid && t.kind == kind)
                return &t;
        }
        return nullptr;
    };

    auto consider = [&](const ProcessInfo& p, AlertKind kind, double value, double threshold) {
        if (!(value > threshold))
            return;
        Track t;
        t.kind = kind;
        t.name = p.name;
        t.pid = p.pid;
        t.value = value;
        t.threshold = threshold;
        const Track* old = find_old(p.pid, kind);
        if (old) {
            t.since_ms = old->since_ms;
        } else {
            t.since_ms = now_ms;
        }
        next.push_back(std::move(t));
    };

    for (const ProcessInfo& p : snapshot.processes) {
        consider(p, AlertKind::Cpu, p.cpu_percent, kCpuThreshold);
        consider(p, AlertKind::Memory, static_cast<double>(p.working_set), kMemThresholdBytes);
    }

    tracks_ = std::move(next);

    active_.clear();
    for (const Track& t : tracks_) {
        if (t.since_ms == std::numeric_limits<uint64_t>::max() / 2)
            continue; // dismissed while still sustained
        if (now_ms >= t.since_ms && now_ms - t.since_ms >= kSustainMs) {
            Alert a;
            a.kind = t.kind;
            a.name = t.name;
            a.pid = t.pid;
            a.value = t.value;
            a.threshold = t.threshold;
            a.since_ms = t.since_ms;
            active_.push_back(std::move(a));
        }
    }
}

std::vector<Alert> AlertTracker::active() const
{
    return active_;
}

void AlertTracker::dismiss(uint32_t pid, AlertKind kind)
{
    for (Track& t : tracks_) {
        if (t.pid == pid && t.kind == kind) {
            // Snooze until the condition clears: setting since_ms far in the
            // future suppresses re-alerting while the process stays above the
            // threshold; the track is dropped when the value falls below it.
            t.since_ms = std::numeric_limits<uint64_t>::max() / 2;
            t.value = 0.0;
        }
    }
    active_.erase(std::remove_if(active_.begin(), active_.end(),
                                 [&](const Alert& a) { return a.pid == pid && a.kind == kind; }),
                  active_.end());
}

void AlertTracker::reset()
{
    tracks_.clear();
    active_.clear();
}

} // namespace core
