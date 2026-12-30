#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Pure helpers for the "Locked files" finder (Win32-free).
namespace core {

struct FileLockEntry {
    uint32_t pid = 0;
    std::wstring name;        // exe file name
    std::wstring display_name; // friendly app name
    std::wstring user;        // DOMAIN\User
    std::wstring path;        // full executable path
    std::wstring handle_type; // "File", "Section", "Folder" (merged, comma separated)
    uint64_t handle_value = 0; // remote handle value when discovered by handle scan
    bool can_close = false;    // safely closable via DuplicateHandle(DUPLICATE_CLOSE_SOURCE)
    std::wstring close_hint;   // explanation when closing is unavailable
    std::wstring matched_path; // finder batch: selected path that this process is locking
};

// Canonical lowercase comparison form: trimmed, quotes removed, forward
// slashes normalized to backslashes, \\?\ prefix stripped, duplicate
// separators collapsed, trailing backslash removed (except drive/UNC roots).
std::wstring file_lock_normalize_path(const std::wstring& raw);
// Human-readable path for display (original case, prefix/quotes/trailing slash cleaned).
std::wstring file_lock_display_path(const std::wstring& raw);
bool file_lock_paths_equal(const std::wstring& a, const std::wstring& b);
// True when `object_dos_path` refers to `target` (exact, or inside when target_is_dir).
bool file_lock_object_matches(const std::wstring& object_dos_path, const std::wstring& target, bool target_is_dir);
// Merges duplicate PIDs (union of handle types, prefers closable handle), sorts
// by display name then PID and caps the result count.
void file_lock_dedupe_sort(std::vector<FileLockEntry>& entries, size_t cap = 256);

// Shell/CLI multi-path helpers: newline-separated list (one display path per
// line). Split trims, normalizes, drops empties and case-insensitive duplicates.
std::wstring file_lock_join_paths(const std::vector<std::wstring>& paths);
std::vector<std::wstring> file_lock_split_paths(const std::wstring& lines);

// Combined Unlocker scan status line for one or multiple target paths.
std::wstring file_lock_unlocker_status(size_t process_count, size_t path_count, bool truncated,
                                       bool needs_admin_hint);

} // namespace core
