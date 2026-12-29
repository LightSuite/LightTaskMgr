#include "icon_cache.h"

#include <cwctype>

namespace core {

namespace {

std::wstring trim_copy(const std::wstring& text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && std::iswspace(text[begin]))
        ++begin;
    while (end > begin && std::iswspace(text[end - 1]))
        --end;
    return text.substr(begin, end - begin);
}

std::wstring lower_copy(const std::wstring& text)
{
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t ch : text)
        out.push_back(static_cast<wchar_t>(std::towlower(ch)));
    return out;
}

bool starts_with(const std::wstring& text, const wchar_t* prefix)
{
    const size_t n = wcslen(prefix);
    return text.size() >= n && text.compare(0, n, prefix) == 0;
}

} // namespace

ProcessIconFallback icon_fallback_for(const std::wstring& exe_name, const std::wstring& display_name)
{
    const std::wstring exe = lower_copy(trim_copy(exe_name));
    const std::wstring display = lower_copy(trim_copy(display_name));
    if (starts_with(exe, L"svchost.exe") || starts_with(display, L"service host"))
        return ProcessIconFallback::Service;
    return ProcessIconFallback::GenericProcess;
}

std::wstring icon_cache_key(const std::wstring& exe_path, const std::wstring& exe_name)
{
    std::wstring path = lower_copy(trim_copy(exe_path));
    if (!path.empty()) {
        if (path.rfind(L"\\\\?\\", 0) == 0)
            path = path.substr(4);
        return path;
    }
    const std::wstring name = lower_copy(trim_copy(exe_name));
    if (name.empty())
        return std::wstring();
    return L"name:" + name;
}

WindowIconSource pick_window_icon_source(bool window_big, bool window_small, bool class_big, bool class_small)
{
    if (window_big)
        return WindowIconSource::WindowBig;
    if (window_small)
        return WindowIconSource::WindowSmall;
    if (class_big)
        return WindowIconSource::ClassBig;
    if (class_small)
        return WindowIconSource::ClassSmall;
    return WindowIconSource::None;
}

bool IconRequestCache::request(const std::wstring& key)
{
    if (key.empty())
        return false;
    const auto it = entries_.find(key);
    if (it != entries_.end())
        return false;
    entries_.emplace(key, State::Pending);
    return true;
}

void IconRequestCache::complete(const std::wstring& key, bool ok)
{
    const auto it = entries_.find(key);
    if (it == entries_.end())
        return;
    it->second = ok ? State::Ready : State::Failed;
}

bool IconRequestCache::is_pending(const std::wstring& key) const
{
    const auto it = entries_.find(key);
    return it != entries_.end() && it->second == State::Pending;
}

bool IconRequestCache::is_ready(const std::wstring& key) const
{
    const auto it = entries_.find(key);
    return it != entries_.end() && it->second == State::Ready;
}

bool IconRequestCache::is_failed(const std::wstring& key) const
{
    const auto it = entries_.find(key);
    return it != entries_.end() && it->second == State::Failed;
}

} // namespace core
