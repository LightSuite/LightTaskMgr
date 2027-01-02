#include "history.h"

#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace core {
namespace {

struct ProcessBaseline {
    uint64_t start_time_ms = 0;
    uint64_t cpu_time_100ns = 0;
};

// Per-PID cumulative baselines for this process's lifetime. ProcessInfo only
// carries rates for disk/net, so those deltas use the elapsed sample interval.
std::unordered_map<uint32_t, ProcessBaseline> g_baselines;
uint64_t g_last_merge_ms = 0;

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

int icompare(const std::wstring& a, const std::wstring& b)
{
    const std::wstring la = lower_copy(a);
    const std::wstring lb = lower_copy(b);
    if (la < lb) return -1;
    if (lb < la) return 1;
    return 0;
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

bool parse_u64(const std::wstring& text, uint64_t& out)
{
    const std::wstring t = trim_copy(text);
    if (t.empty())
        return false;
    wchar_t* end = nullptr;
    const unsigned long long v = std::wcstoull(t.c_str(), &end, 10);
    if (end == t.c_str() || *end != L'\0')
        return false;
    out = static_cast<uint64_t>(v);
    return true;
}

} // namespace

void history_merge(std::vector<HistoryEntry>& entries, const Snapshot& snapshot, uint64_t now_ms)
{
    double dt_sec = 0.0;
    if (g_last_merge_ms > 0 && now_ms > g_last_merge_ms)
        dt_sec = static_cast<double>(now_ms - g_last_merge_ms) / 1000.0;

    std::unordered_map<uint32_t, ProcessBaseline> next_baselines;
    next_baselines.reserve(snapshot.processes.size() * 2 + 1);

    for (const ProcessInfo& p : snapshot.processes) {
        if (p.name.empty() || p.pid == 0)
            continue;

        // Match an existing entry by name (case-insensitive).
        HistoryEntry* entry = nullptr;
        const std::wstring low_name = lower_copy(p.name);
        for (HistoryEntry& e : entries) {
            if (lower_copy(e.name) == low_name) {
                entry = &e;
                break;
            }
        }
        if (!entry) {
            HistoryEntry fresh;
            fresh.name = p.name;
            fresh.first_seen_ms = now_ms;
            fresh.last_seen_ms = now_ms;
            entries.push_back(fresh);
            entry = &entries.back();
        }

        uint64_t cpu_delta = 0;
        auto bit = g_baselines.find(p.pid);
        const bool same_instance =
            bit != g_baselines.end() && bit->second.start_time_ms == p.start_time_ms;
        if (same_instance) {
            cpu_delta = p.cpu_time_100ns >= bit->second.cpu_time_100ns
                            ? p.cpu_time_100ns - bit->second.cpu_time_100ns
                            : p.cpu_time_100ns;
        } else {
            // New process (or PID reused with a new start time): add its current totals.
            cpu_delta = p.cpu_time_100ns;
        }
        entry->cpu_time_100ns += cpu_delta;

        // Disk/net only expose per-second rates: integrate over the sample interval.
        if (dt_sec > 0.0) {
            const double disk = static_cast<double>(p.disk_read_bps) +
                                static_cast<double>(p.disk_write_bps);
            if (disk > 0.0)
                entry->disk_bytes += static_cast<uint64_t>(disk * dt_sec);
            if (p.net_known) {
                const double net =
                    static_cast<double>(p.net_sent_bps) + static_cast<double>(p.net_recv_bps);
                if (net > 0.0)
                    entry->net_bytes += static_cast<uint64_t>(net * dt_sec);
            }
        }

        entry->last_seen_ms = now_ms;
        if (entry->first_seen_ms == 0)
            entry->first_seen_ms = now_ms;

        ProcessBaseline b;
        b.start_time_ms = p.start_time_ms;
        b.cpu_time_100ns = p.cpu_time_100ns;
        next_baselines[p.pid] = b;
    }

    g_baselines.swap(next_baselines);
    g_last_merge_ms = now_ms;
}

void history_sort(std::vector<HistoryEntry>& entries, HistorySortKey key, bool desc)
{
    auto cmp = [key](const HistoryEntry& a, const HistoryEntry& b) -> int {
        switch (key) {
        case HistorySortKey::Name: return icompare(a.name, b.name);
        case HistorySortKey::CpuTime:
            if (a.cpu_time_100ns < b.cpu_time_100ns) return -1;
            if (b.cpu_time_100ns < a.cpu_time_100ns) return 1;
            return 0;
        case HistorySortKey::Disk:
            if (a.disk_bytes < b.disk_bytes) return -1;
            if (b.disk_bytes < a.disk_bytes) return 1;
            return 0;
        case HistorySortKey::Net:
            if (a.net_bytes < b.net_bytes) return -1;
            if (b.net_bytes < a.net_bytes) return 1;
            return 0;
        case HistorySortKey::LastActive:
            if (a.last_seen_ms < b.last_seen_ms) return -1;
            if (b.last_seen_ms < a.last_seen_ms) return 1;
            return 0;
        }
        return 0;
    };
    std::stable_sort(entries.begin(), entries.end(), [&](const HistoryEntry& a, const HistoryEntry& b) {
        const int c = cmp(a, b);
        if (c != 0)
            return desc ? c > 0 : c < 0;
        return icompare(a.name, b.name) < 0;
    });
}

std::wstring history_serialize(const std::vector<HistoryEntry>& entries)
{
    std::wstring out;
    for (const HistoryEntry& e : entries) {
        out += L"[entry]\r\n";
        out += L"name=" + e.name + L"\r\n";
        out += L"cpu_time_100ns=" + std::to_wstring(e.cpu_time_100ns) + L"\r\n";
        out += L"disk_bytes=" + std::to_wstring(e.disk_bytes) + L"\r\n";
        out += L"net_bytes=" + std::to_wstring(e.net_bytes) + L"\r\n";
        out += L"last_seen_ms=" + std::to_wstring(e.last_seen_ms) + L"\r\n";
        out += L"first_seen_ms=" + std::to_wstring(e.first_seen_ms) + L"\r\n";
        out += L"\r\n";
    }
    return out;
}

std::vector<HistoryEntry> history_parse(const std::wstring& text)
{
    std::vector<HistoryEntry> entries;
    size_t pos = 0;
    bool in_entry = false;
    HistoryEntry cur;

    auto flush = [&]() {
        if (in_entry && !cur.name.empty())
            entries.push_back(cur);
        cur = HistoryEntry{};
    };

    while (pos <= text.size()) {
        size_t nl = text.find(L'\n', pos);
        if (nl == std::wstring::npos)
            nl = text.size();
        std::wstring line = text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        pos = nl + 1;
        if (nl == text.size())
            break;

        const std::wstring trimmed = trim_copy(line);
        if (trimmed.empty() || trimmed[0] == L';' || trimmed[0] == L'#')
            continue;
        if (trimmed.front() == L'[' && trimmed.back() == L']') {
            flush();
            in_entry = true;
            continue;
        }
        const size_t eq = trimmed.find(L'=');
        if (eq == std::wstring::npos)
            continue;
        const std::wstring key = lower_copy(trim_copy(trimmed.substr(0, eq)));
        const std::wstring value = trim_copy(trimmed.substr(eq + 1));
        if (!in_entry) {
            in_entry = true;
            cur = HistoryEntry{};
        }
        uint64_t num = 0;
        if (key == L"name") {
            cur.name = value;
        } else if (key == L"cpu_time_100ns" && parse_u64(value, num)) {
            cur.cpu_time_100ns = num;
        } else if (key == L"disk_bytes" && parse_u64(value, num)) {
            cur.disk_bytes = num;
        } else if (key == L"net_bytes" && parse_u64(value, num)) {
            cur.net_bytes = num;
        } else if (key == L"last_seen_ms" && parse_u64(value, num)) {
            cur.last_seen_ms = num;
        } else if (key == L"first_seen_ms" && parse_u64(value, num)) {
            cur.first_seen_ms = num;
        }
    }
    flush();
    return entries;
}

void history_trim(std::vector<HistoryEntry>& entries, size_t max_entries)
{
    if (entries.size() <= max_entries)
        return;
    std::stable_sort(entries.begin(), entries.end(), [](const HistoryEntry& a, const HistoryEntry& b) {
        if (a.last_seen_ms != b.last_seen_ms)
            return a.last_seen_ms > b.last_seen_ms;
        return a.first_seen_ms > b.first_seen_ms;
    });
    entries.resize(max_entries);
    if (entries.capacity() > entries.size() * 2 + 32)
        entries.shrink_to_fit();
}

} // namespace core
