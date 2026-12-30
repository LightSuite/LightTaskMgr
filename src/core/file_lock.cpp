#include "file_lock.h"

#include <algorithm>
#include <cwctype>
#include <map>
#include <set>
#include <unordered_map>

namespace core {
namespace {

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

std::wstring clean_path(const std::wstring& raw)
{
    std::wstring s = trim_copy(raw);
    if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"')
        s = trim_copy(s.substr(1, s.size() - 2));
    for (wchar_t& c : s) {
        if (c == L'/')
            c = L'\\';
    }
    // Extended-length prefix.
    if (s.rfind(L"\\\\?\\UNC\\", 0) == 0)
        s = L"\\\\" + s.substr(8);
    else if (s.rfind(L"\\\\?\\", 0) == 0)
        s = s.substr(4);
    // Collapse duplicate separators, preserving UNC leading "\\".
    std::wstring out;
    out.reserve(s.size());
    const bool unc = s.size() >= 2 && s[0] == L'\\' && s[1] == L'\\';
    if (unc) {
        out = L"\\\\";
        s = s.substr(2);
    }
    bool prev_sep = false;
    for (wchar_t c : s) {
        if (c == L'\\') {
            if (prev_sep)
                continue;
            prev_sep = true;
        } else {
            prev_sep = false;
        }
        out.push_back(c);
    }
    // Remove trailing separators unless it is a root ("C:\" or "\\").
    while (out.size() > 1 && out.back() == L'\\') {
        const bool drive_root = out.size() == 3 && out[1] == L':' ;
        if (drive_root)
            break;
        if (out == L"\\\\")
            break;
        out.pop_back();
    }
    return out;
}

struct MergeState {
    FileLockEntry entry;
    std::set<std::wstring> types;
};

} // namespace

std::wstring file_lock_display_path(const std::wstring& raw)
{
    return clean_path(raw);
}

std::wstring file_lock_normalize_path(const std::wstring& raw)
{
    return lower_copy(clean_path(raw));
}

bool file_lock_paths_equal(const std::wstring& a, const std::wstring& b)
{
    return file_lock_normalize_path(a) == file_lock_normalize_path(b);
}

bool file_lock_object_matches(const std::wstring& object_dos_path, const std::wstring& target, bool target_is_dir)
{
    const std::wstring obj = file_lock_normalize_path(object_dos_path);
    const std::wstring tgt = file_lock_normalize_path(target);
    if (obj.empty() || tgt.empty())
        return false;
    if (obj == tgt)
        return true;
    if (!target_is_dir)
        return false;
    std::wstring prefix = tgt;
    if (prefix.back() != L'\\')
        prefix.push_back(L'\\');
    return obj.size() > prefix.size() && obj.compare(0, prefix.size(), prefix) == 0;
}

void file_lock_dedupe_sort(std::vector<FileLockEntry>& entries, size_t cap)
{
    std::vector<MergeState> merged;
    std::unordered_map<uint32_t, size_t> by_pid;
    for (const FileLockEntry& e : entries) {
        if (e.pid == 0)
            continue;
        const auto it = by_pid.find(e.pid);
        if (it == by_pid.end()) {
            MergeState st;
            st.entry = e;
            if (!e.handle_type.empty())
                st.types.insert(e.handle_type);
            by_pid.emplace(e.pid, merged.size());
            merged.push_back(std::move(st));
            continue;
        }
        FileLockEntry& dst = merged[it->second].entry;
        if (!e.handle_type.empty())
            merged[it->second].types.insert(e.handle_type);
        if (dst.name.empty())
            dst.name = e.name;
        if (dst.display_name.empty())
            dst.display_name = e.display_name;
        if (dst.user.empty())
            dst.user = e.user;
        if (dst.path.empty())
            dst.path = e.path;
        if (e.can_close && (!dst.can_close || dst.handle_value == 0)) {
            dst.can_close = true;
            dst.handle_value = e.handle_value;
        }
        if (dst.close_hint.empty())
            dst.close_hint = e.close_hint;
        if (dst.handle_type.find(L"File") == std::wstring::npos && e.handle_type == L"File")
            dst.handle_type = e.handle_type;
    }
    entries.clear();
    entries.reserve(merged.size());
    for (MergeState& m : merged) {
        std::wstring joined;
        for (const std::wstring& t : m.types) {
            if (!joined.empty())
                joined += L", ";
            joined += t;
        }
        if (!joined.empty())
            m.entry.handle_type = joined;
        entries.push_back(std::move(m.entry));
    }
    std::sort(entries.begin(), entries.end(), [](const FileLockEntry& a, const FileLockEntry& b) {
        const std::wstring na = lower_copy(a.display_name.empty() ? a.name : a.display_name);
        const std::wstring nb = lower_copy(b.display_name.empty() ? b.name : b.display_name);
        if (na != nb)
            return na < nb;
        return a.pid < b.pid;
    });
    if (cap > 0 && entries.size() > cap)
        entries.resize(cap);
}

std::wstring file_lock_join_paths(const std::vector<std::wstring>& paths)
{
    std::wstring out;
    bool first = true;
    for (const std::wstring& raw : paths) {
        const std::wstring shown = file_lock_display_path(raw);
        if (shown.empty())
            continue;
        if (!first)
            out += L"\r\n";
        out += shown;
        first = false;
    }
    return out;
}

std::vector<std::wstring> file_lock_split_paths(const std::wstring& lines)
{
    std::vector<std::wstring> out;
    constexpr size_t kMaxPaths = 1024;
    size_t start = 0;
    while (start <= lines.size()) {
        size_t end = lines.find_first_of(L"\r\n", start);
        if (end == std::wstring::npos)
            end = lines.size();
        const std::wstring shown = file_lock_display_path(lines.substr(start, end - start));
        if (!shown.empty()) {
            bool duplicate = false;
            for (const std::wstring& existing : out) {
                if (file_lock_paths_equal(existing, shown)) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate && out.size() < kMaxPaths)
                out.push_back(shown);
        }
        if (end >= lines.size())
            break;
        start = end + 1;
    }
    return out;
}

std::wstring file_lock_unlocker_status(size_t process_count, size_t path_count, bool truncated,
                                       bool needs_admin_hint)
{
    const size_t paths = path_count == 0 ? 1 : path_count;
    std::wstring line;
    if (paths > 1) {
        if (process_count == 0) {
            line = L"No processes are locking these paths.";
        } else {
            line = std::to_wstring(process_count) +
                   (process_count == 1 ? L" process is locking " : L" processes are locking ") +
                   std::to_wstring(paths) + L" paths.";
        }
    } else if (process_count == 0) {
        line = needs_admin_hint ? L"No processes are locking this path. Run as administrator to see more handles."
                                : L"No processes are locking this path.";
    } else {
        line = std::to_wstring(process_count) +
               (process_count == 1 ? L" process is locking this path." : L" processes are locking this path.");
    }
    if (process_count > 0) {
        if (truncated)
            line += L" Results limited.";
        if (needs_admin_hint)
            line += L" Run as administrator to see more.";
    }
    return line;
}

} // namespace core
