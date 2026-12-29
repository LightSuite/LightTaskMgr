#include "rules.h"

#include <algorithm>
#include <cwctype>
#include <cstdio>
#include <cstdlib>

namespace core {
namespace {

std::wstring lower_copy(const std::wstring& s)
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

bool parse_int(const std::wstring& text, long long& out, int base = 10)
{
    const std::wstring t = trim_copy(text);
    if (t.empty())
        return false;
    wchar_t* end = nullptr;
    const long long v = std::wcstoll(t.c_str(), &end, base);
    if (end == t.c_str() || *end != L'\0')
        return false;
    out = v;
    return true;
}

std::vector<std::wstring> split(const std::wstring& text, wchar_t sep, size_t max_parts)
{
    std::vector<std::wstring> out;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t next = text.find(sep, pos);
        if (next == std::wstring::npos || (max_parts > 0 && out.size() + 1 >= max_parts)) {
            out.push_back(text.substr(pos));
            break;
        }
        out.push_back(text.substr(pos, next - pos));
        pos = next + 1;
    }
    return out;
}

std::wstring priority_label(uint32_t cls)
{
    switch (cls) {
    case 0x40: return L"Idle";
    case 0x4000: return L"Below normal";
    case 0x20: return L"Normal";
    case 0x8000: return L"Above normal";
    case 0x80: return L"High";
    default: return std::wstring();
    }
}

} // namespace

bool rule_wildcard_match(const std::wstring& pattern, const std::wstring& text)
{
    const std::wstring p = lower_copy(pattern);
    const std::wstring t = lower_copy(text);
    if (p.empty())
        return false;
    size_t pi = 0, ti = 0, star = std::wstring::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == L'?' || p[pi] == t[ti])) {
            ++pi;
            ++ti;
        } else if (pi < p.size() && p[pi] == L'*') {
            star = pi++;
            mark = ti;
        } else if (star != std::wstring::npos) {
            pi = star + 1;
            ti = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == L'*')
        ++pi;
    return pi == p.size();
}

bool rule_matches(const Rule& rule, const ProcessInfo& p)
{
    if (rule.match.empty())
        return false;
    return rule_wildcard_match(rule.match, rule.match_path ? p.path : p.name);
}

std::wstring rules_serialize(const std::vector<Rule>& rules)
{
    std::wstring out;
    for (const Rule& r : rules) {
        std::wstring match = r.match;
        // '|' is reserved in the record separator (and invalid in Windows names).
        match.erase(std::remove(match.begin(), match.end(), L'|'), match.end());
        std::wstring line;
        line += std::to_wstring(r.id) + L";";
        line += (r.enabled ? L"1" : L"0") + std::wstring(L";");
        line += (r.match_path ? L"1" : L"0") + std::wstring(L";");
        line += std::to_wstring(r.priority_class) + L";";
        wchar_t mask_buf[32] = {};
        std::swprintf(mask_buf, 32, L"%llX", static_cast<unsigned long long>(r.affinity_mask));
        line += mask_buf + std::wstring(L";");
        line += std::to_wstring(r.efficiency) + L";";
        line += (r.watchdog_enabled ? L"1" : L"0") + std::wstring(L";");
        line += std::to_wstring(r.cpu_threshold) + L";";
        line += std::to_wstring(r.duration_s) + L";";
        line += std::to_wstring(static_cast<int>(r.watchdog_action)) + L";";
        line += match;
        if (!out.empty())
            out.push_back(L'|');
        out += line;
    }
    return out;
}

bool rules_parse(const std::wstring& text, std::vector<Rule>& out)
{
    out.clear();
    if (trim_copy(text).empty())
        return true;
    const std::vector<std::wstring> records = split(text, L'|', 0);
    for (const std::wstring& rec : records) {
        if (trim_copy(rec).empty())
            continue;
        const std::vector<std::wstring> f = split(rec, L';', 11);
        if (f.size() < 11)
            return false;
        long long id = 0, enabled = 0, match_path = 0, priority = 0, affinity = 0, efficiency = -1,
                  watchdog = 0, threshold = 0, duration = 0, action = 0;
        if (!parse_int(f[0], id, 10) || id <= 0 || !parse_int(f[1], enabled, 10) ||
            !parse_int(f[2], match_path, 10) || !parse_int(f[3], priority, 10) ||
            !parse_int(f[4], affinity, 16) || !parse_int(f[5], efficiency, 10) ||
            !parse_int(f[6], watchdog, 10) || !parse_int(f[7], threshold, 10) ||
            !parse_int(f[8], duration, 10) || !parse_int(f[9], action, 10))
            return false;
        Rule r;
        r.id = static_cast<uint64_t>(id);
        r.enabled = enabled != 0;
        r.match_path = match_path != 0;
        r.priority_class = static_cast<uint32_t>(priority);
        r.affinity_mask = static_cast<uint64_t>(affinity);
        r.efficiency = static_cast<int>(efficiency);
        r.watchdog_enabled = watchdog != 0;
        r.cpu_threshold = std::max(1, std::min(100, static_cast<int>(threshold)));
        r.duration_s = std::max(1, std::min(3600, static_cast<int>(duration)));
        r.watchdog_action = action == 1 ? RuleWatchAction::Efficiency
                                        : (action == 2 ? RuleWatchAction::SmartTrim : RuleWatchAction::LowerPriority);
        r.match = trim_copy(f[10]);
        switch (r.priority_class) {
        case 0:
        case 0x40:
        case 0x4000:
        case 0x20:
        case 0x8000:
        case 0x80:
            break;
        default:
            r.priority_class = 0;
            break;
        }
        if (r.efficiency < -1 || r.efficiency > 1)
            r.efficiency = -1;
        if (r.match.empty())
            continue;
        out.push_back(std::move(r));
    }
    return true;
}

uint64_t rules_next_id(const std::vector<Rule>& rules)
{
    uint64_t best = 0;
    for (const Rule& r : rules)
        best = std::max(best, r.id);
    return best + 1;
}

std::wstring rule_action_label(RuleWatchAction action)
{
    switch (action) {
    case RuleWatchAction::LowerPriority: return L"Lower priority";
    case RuleWatchAction::Efficiency: return L"Efficiency mode";
    case RuleWatchAction::SmartTrim: return L"SmartTrim memory";
    }
    return L"Lower priority";
}

std::wstring rule_summary(const Rule& rule)
{
    std::wstring out = (rule.match_path ? L"Path " : L"App ") + rule.match;
    out += L" \u2192 ";
    bool any = false;
    auto sep = [&]() {
        if (any)
            out += L" \u00B7 ";
        any = true;
    };
    if (rule.priority_class != 0) {
        sep();
        out += L"Priority " + priority_label(rule.priority_class);
    }
    if (rule.affinity_mask != 0) {
        sep();
        wchar_t buf[32] = {};
        std::swprintf(buf, 32, L"%llX", static_cast<unsigned long long>(rule.affinity_mask));
        out += std::wstring(L"CPU affinity 0x") + buf;
    }
    if (rule.efficiency == 1) {
        sep();
        out += L"Efficiency mode on";
    } else if (rule.efficiency == 0) {
        sep();
        out += L"Efficiency mode off";
    }
    if (rule.watchdog_enabled) {
        sep();
        out += L"If CPU \u2265 " + std::to_wstring(rule.cpu_threshold) + L"% for " +
               std::to_wstring(rule.duration_s) + L" s \u2192 " + rule_action_label(rule.watchdog_action);
    }
    if (!any)
        out += L"Watch only (no actions configured)";
    return out;
}

std::wstring rule_match_status(const Rule& rule, const Snapshot& snap)
{
    if (!rule.enabled)
        return L"Disabled";
    int count = 0;
    std::wstring first;
    for (const ProcessInfo& p : snap.processes) {
        if (!rule_matches(rule, p))
            continue;
        if (count == 0)
            first = p.name.empty() ? p.display_name : p.name;
        ++count;
    }
    if (count == 0)
        return L"No running process matches";
    if (count == 1)
        return L"Matches 1 process: " + first;
    return L"Matches " + std::to_wstring(count) + L" processes (e.g. " + first + L")";
}

} // namespace core
