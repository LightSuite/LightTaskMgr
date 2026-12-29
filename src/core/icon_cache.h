#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>

// Pure process-icon selection and request-cache logic (Win32-free).
namespace core {

// Generic fallback family for a process without an extractable icon:
// service hosts (svchost.exe / "Service Host: ...") use the gear-style
// service icon; everything else uses the generic window-tile process icon.
enum class ProcessIconFallback { GenericProcess, Service };

ProcessIconFallback icon_fallback_for(const std::wstring& exe_name, const std::wstring& display_name);

// Cache key for icon extraction: normalized (trimmed, lowercase) image path,
// or a name-based key when the image path is not readable. Two PIDs running
// the same exe share one key and therefore one cached icon.
std::wstring icon_cache_key(const std::wstring& exe_path, const std::wstring& exe_name);

// Priority order for a process window's icon: WM_GETICON big/small first, then
// the window class big/small icons.
enum class WindowIconSource { None, WindowBig, WindowSmall, ClassBig, ClassSmall };
WindowIconSource pick_window_icon_source(bool window_big, bool window_small, bool class_big, bool class_small);

// Pure keyed request cache: one extraction per key (dedupe across PIDs and
// repeated paints), with ready/failed states so missing icons are not retried
// on every frame.
class IconRequestCache {
public:
    enum class State { Pending, Ready, Failed };

    // Returns true when the key is new and an extraction job should be queued.
    bool request(const std::wstring& key);
    // Records the extraction outcome; unknown keys are ignored.
    void complete(const std::wstring& key, bool ok);
    bool is_pending(const std::wstring& key) const;
    bool is_ready(const std::wstring& key) const;
    bool is_failed(const std::wstring& key) const;
    size_t size() const { return entries_.size(); }
    void clear() { entries_.clear(); }

private:
    std::unordered_map<std::wstring, State> entries_;
};

} // namespace core
