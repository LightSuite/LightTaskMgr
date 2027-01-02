#include "memory_trim.h"

namespace core {

bool should_trim_working_set(uint64_t now_ms, uint64_t last_activity_ms, uint64_t last_trim_ms,
                             bool hidden, bool busy)
{
    if (busy)
        return false;
    // Timestamps in the future (clock change/wrap) mean we cannot prove idle.
    if (last_activity_ms > now_ms)
        return false;
    const uint64_t idle_ms = now_ms - last_activity_ms;
    const uint64_t quiet_ms = hidden ? kTrimHiddenQuietMs : kTrimVisibleQuietMs;
    if (idle_ms < quiet_ms)
        return false;
    if (last_trim_ms != 0) {
        if (last_trim_ms > now_ms)
            return false;
        if (now_ms - last_trim_ms < kTrimMinIntervalMs)
            return false;
    }
    return true;
}

} // namespace core
