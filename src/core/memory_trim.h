#pragma once

#include <cstdint>

// Pure idle-memory trim policy shared by the UI timer and tests. Win32-free.
namespace core {

// Hidden/minimized windows are trimmed after 3 s of quiet, a visible window
// only after 15 s without mouse/key/tray/command activity; consecutive trims
// are at least 30 s apart.
constexpr uint64_t kTrimHiddenQuietMs = 3000;
constexpr uint64_t kTrimVisibleQuietMs = 15000;
constexpr uint64_t kTrimMinIntervalMs = 30000;

// True when the working set/heap should be compacted now. `busy` covers
// scanning, user actions, update work and open modal dialogs.
bool should_trim_working_set(uint64_t now_ms, uint64_t last_activity_ms, uint64_t last_trim_ms,
                             bool hidden, bool busy);

} // namespace core
