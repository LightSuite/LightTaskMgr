#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Process icon extraction + cache (platform seam). Extraction never runs on
// the UI thread: icon_get() returns the cached bitmap or nullptr immediately
// and queues one background job per cache key. The worker converts the shell
// or window icon into a canonical premultiplied BGRA bitmap and posts
// kProcessIconReadyMessage to the window passed to icon_store_start().
namespace platform {

// Posted to the notify window (worker thread) when a new icon bitmap is ready.
inline constexpr UINT kProcessIconReadyMessage = WM_APP + 24;

// Square icon bitmap, top-down, premultiplied BGRA packed as 0xAARRGGBB
// (little-endian bytes B, G, R, A). Max edge 48 px.
struct ProcessIcon {
    int size = 0;
    std::vector<uint32_t> bgra;
};
using ProcessIconPtr = std::shared_ptr<const ProcessIcon>;

// Starts/stops the background icon worker. stop() joins the worker and clears
// the cache (safe to call when not started).
void icon_store_start(HWND notify);
void icon_store_stop();

// Cached lookup only (nullptr while pending/failed/missing).
ProcessIconPtr icon_lookup(const std::wstring& key);

// Non-blocking: returns the cached icon when ready; otherwise queues a single
// background extraction for `key` (deduped by key, failures cached) and
// returns nullptr so the caller keeps drawing its generic fallback.
// `exe_path` may be empty when only `window` can provide an icon.
ProcessIconPtr icon_get(const std::wstring& key, const std::wstring& exe_path, uintptr_t window);

} // namespace platform
