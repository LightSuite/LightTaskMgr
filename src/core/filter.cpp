#include "filter.h"

#include <cwctype>

namespace {

std::wstring to_lower(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

bool contains_ci(const std::wstring& haystack, const std::wstring& needle_lower)
{
    if (needle_lower.empty())
        return true;
    if (haystack.empty())
        return false;
    const std::wstring low = to_lower(haystack);
    return low.find(needle_lower) != std::wstring::npos;
}

bool parse_double_value(const std::wstring& text, double& out)
{
    if (text.empty())
        return false;
    wchar_t* end = nullptr;
    const double v = std::wcstod(text.c_str(), &end);
    if (end == text.c_str() || *end != L'\0')
        return false;
    if (!(v >= 0.0) || v > 1e12)
        return false;
    out = v;
    return true;
}

bool parse_uint_value(const std::wstring& text, uint64_t& out)
{
    if (text.empty())
        return false;
    for (wchar_t c : text) {
        if (c < L'0' || c > L'9')
            return false;
    }
    wchar_t* end = nullptr;
    const unsigned long long v = std::wcstoull(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != L'\0')
        return false;
    out = static_cast<uint64_t>(v);
    return true;
}

// Parses "key>N" / "key>=N". Returns true when token is a valid numeric clause.
bool split_clause(const std::wstring& token_lower, std::wstring& key, bool& inclusive,
                  std::wstring& value)
{
    const size_t pos_ge = token_lower.find(L">=");
    if (pos_ge != std::wstring::npos && pos_ge > 0) {
        key = token_lower.substr(0, pos_ge);
        inclusive = true;
        value = token_lower.substr(pos_ge + 2);
        return !value.empty();
    }
    const size_t pos_gt = token_lower.find(L'>');
    if (pos_gt != std::wstring::npos && pos_gt > 0) {
        key = token_lower.substr(0, pos_gt);
        inclusive = false;
        value = token_lower.substr(pos_gt + 1);
        return !value.empty();
    }
    return false;
}

} // namespace

bool ProcessFilter::empty() const
{
    return text.empty() && !has_cpu && !has_mem && !has_pid && !has_user && !has_disk && !has_gpu &&
           !has_net;
}

ProcessFilter parse_filter(const std::wstring& query)
{
    ProcessFilter f;
    std::wstring plain;
    size_t i = 0;
    while (i < query.size()) {
        while (i < query.size() && std::iswspace(query[i]))
            ++i;
        if (i >= query.size())
            break;
        size_t j = i;
        while (j < query.size() && !std::iswspace(query[j]))
            ++j;
        const std::wstring token = query.substr(i, j - i);
        i = j;
        if (token.empty())
            continue;
        const std::wstring low = to_lower(token);

        std::wstring key, value;
        bool inclusive = false;
        uint64_t uv = 0;
        if (split_clause(low, key, inclusive, value)) {
            double dv = 0.0;
            bool handled = false;
            if (key == L"cpu" && parse_double_value(value, dv)) {
                f.has_cpu = true;
                f.min_cpu = inclusive ? (dv > 0.0 ? dv - 1e-9 : 0.0) : dv;
                handled = true;
            } else if (key == L"mem" && parse_double_value(value, dv)) {
                const double bytes = dv * 1024.0 * 1024.0;
                if (bytes >= 0.0 && bytes < 1.8e19) {
                    f.has_mem = true;
                    f.min_mem_bytes = static_cast<uint64_t>(inclusive && bytes >= 1.0 ? bytes - 1.0 : bytes);
                    handled = true;
                }
            } else if (key == L"disk" && parse_double_value(value, dv)) {
                const double bytes = dv * 1024.0 * 1024.0;
                if (bytes >= 0.0 && bytes < 1.8e19) {
                    f.has_disk = true;
                    f.min_disk_bps = static_cast<uint64_t>(inclusive && bytes >= 1.0 ? bytes - 1.0 : bytes);
                    handled = true;
                }
            } else if (key == L"gpu" && parse_double_value(value, dv)) {
                f.has_gpu = true;
                f.min_gpu = inclusive ? (dv > 0.0 ? dv - 1e-9 : 0.0) : dv;
                handled = true;
            } else if (key == L"net" && parse_double_value(value, dv)) {
                // Mbps -> bytes/sec: bits/s / 8, 1 Mbit = 1024*1024 bits.
                const double bytes = dv * 1024.0 * 1024.0 / 8.0;
                if (bytes >= 0.0 && bytes < 1.8e19) {
                    f.has_net = true;
                    f.min_net_bps = static_cast<uint64_t>(inclusive && bytes >= 1.0 ? bytes - 1.0 : bytes);
                    handled = true;
                }
            }
            if (handled)
                continue;
        }

        // pid:N / user:X
        const size_t colon = low.find(L':');
        if (colon != std::wstring::npos && colon > 0) {
            const std::wstring ckey = low.substr(0, colon);
            const std::wstring cval = low.substr(colon + 1);
            if (ckey == L"pid" && parse_uint_value(cval, uv) && uv <= 0xFFFFFFFFULL) {
                f.has_pid = true;
                f.pid = static_cast<uint32_t>(uv);
                continue;
            }
            if (ckey == L"user" && !cval.empty()) {
                f.has_user = true;
                f.user = cval;
                continue;
            }
        }

        if (!plain.empty())
            plain.push_back(L' ');
        plain += token;
    }
    f.text = plain;
    return f;
}

bool matches_text(const ProcessFilter& f, const std::wstring& name, const std::wstring& display,
                  const std::wstring& company, const std::wstring& path, uint32_t pid)
{
    if (f.text.empty())
        return true;
    const std::wstring needle = to_lower(f.text);
    const std::wstring pid_text = std::to_wstring(pid);
    if (contains_ci(name, needle) || contains_ci(display, needle) || contains_ci(company, needle) ||
        contains_ci(path, needle) || contains_ci(pid_text, needle))
        return true;
    // Multi-word plain query ("pc manager"): require every word to appear in
    // any searchable field so spaced names match compound names/paths too.
    size_t i = 0;
    bool have_word = false;
    while (i < needle.size()) {
        while (i < needle.size() && std::iswspace(needle[i]))
            ++i;
        size_t j = i;
        while (j < needle.size() && !std::iswspace(needle[j]))
            ++j;
        if (j > i) {
            have_word = true;
            const std::wstring word = needle.substr(i, j - i);
            if (!contains_ci(name, word) && !contains_ci(display, word) &&
                !contains_ci(company, word) && !contains_ci(path, word) &&
                !contains_ci(pid_text, word))
                return false;
        }
        i = j;
    }
    return have_word;
}

bool matches_plain(const ProcessFilter& f, const std::wstring& haystack)
{
    if (f.text.empty())
        return true;
    return contains_ci(haystack, to_lower(f.text));
}

bool matches_process(const ProcessFilter& f, const core::ProcessInfo& p)
{
    if (!matches_text(f, p.name, p.display_name, p.company, p.path, p.pid))
        return false;
    if (f.has_cpu && !(p.cpu_percent > f.min_cpu))
        return false;
    if (f.has_mem && !(p.working_set > f.min_mem_bytes))
        return false;
    if (f.has_disk && !(p.disk_read_bps + p.disk_write_bps > f.min_disk_bps))
        return false;
    if (f.has_gpu && !(p.gpu_percent > f.min_gpu))
        return false;
    if (f.has_net) {
        const uint64_t total = p.net_sent_bps + p.net_recv_bps;
        if (!(total > f.min_net_bps))
            return false;
    }
    if (f.has_pid && p.pid != f.pid)
        return false;
    if (f.has_user && !contains_ci(p.user, to_lower(f.user)))
        return false;
    return true;
}
