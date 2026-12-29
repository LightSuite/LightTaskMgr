#include "format.h"

#include <cmath>
#include <cstdio>

namespace core {
namespace {

std::wstring fmt_double(const wchar_t* fmt, double value)
{
    wchar_t buf[64] = {};
    std::swprintf(buf, 64, fmt, value);
    return std::wstring(buf);
}

} // namespace

std::wstring format_bytes(uint64_t bytes)
{
    if (bytes < 1024ULL)
        return std::to_wstring(bytes) + L" B";
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0)
        return fmt_double(L"%.1f KB", kb);
    const double mb = kb / 1024.0;
    if (mb < 1024.0)
        return fmt_double(L"%.1f MB", mb);
    const double gb = mb / 1024.0;
    if (gb < 1024.0)
        return fmt_double(L"%.1f GB", gb);
    const double tb = gb / 1024.0;
    return fmt_double(L"%.1f TB", tb);
}

std::wstring format_rate(uint64_t bytes_per_sec)
{
    if (bytes_per_sec == 0)
        return L"0 MB/s";
    const double kb = static_cast<double>(bytes_per_sec) / 1024.0;
    if (kb < 1024.0)
        return fmt_double(L"%.1f KB/s", kb);
    const double mb = kb / 1024.0;
    if (mb < 1024.0)
        return fmt_double(L"%.1f MB/s", mb);
    return fmt_double(L"%.1f GB/s", mb / 1024.0);
}

std::wstring format_net_rate(uint64_t bytes_per_sec)
{
    if (bytes_per_sec == 0)
        return L"0 Kbps";
    const double bits = static_cast<double>(bytes_per_sec) * 8.0;
    if (bits >= 1024.0 * 1024.0)
        return fmt_double(L"%.1f Mbps", bits / (1024.0 * 1024.0));
    return fmt_double(L"%.1f Kbps", bits / 1024.0);
}

std::wstring format_percent(double value, int decimals)
{
    if (!(value > 0.0))
        value = 0.0;
    if (decimals < 0)
        decimals = 0;
    if (decimals > 4)
        decimals = 4;
    wchar_t fmt[16] = {};
    std::swprintf(fmt, 16, L"%%.%df%%%%", decimals);
    wchar_t buf[64] = {};
    std::swprintf(buf, 64, fmt, value);
    return std::wstring(buf);
}

std::wstring format_cpu_percent(double value)
{
    if (!(value > 0.0))
        return L"0%";
    wchar_t buf[48] = {};
    if (value < 1.0) {
        const double rounded = std::round(value * 10.0) / 10.0;
        if (rounded < 0.1)
            return L"0%";
        std::swprintf(buf, 48, L"%.1f%%", rounded);
        return std::wstring(buf);
    }
    std::swprintf(buf, 48, L"%lld%%", static_cast<long long>(std::llround(value)));
    return std::wstring(buf);
}

std::wstring format_disk_rate(uint64_t bytes_per_sec)
{
    if (bytes_per_sec == 0)
        return L"0 MB/s";
    const double mb = static_cast<double>(bytes_per_sec) / (1024.0 * 1024.0);
    const double rounded = std::round(mb * 10.0) / 10.0;
    wchar_t buf[48] = {};
    if (rounded < 0.1)
        return L"0.1 MB/s";
    if (rounded >= 1024.0)
        std::swprintf(buf, 48, L"%.1f GB/s", rounded / 1024.0);
    else
        std::swprintf(buf, 48, L"%.1f MB/s", rounded);
    return std::wstring(buf);
}

std::wstring format_duration(uint64_t ms)
{
    const uint64_t total_sec = ms / 1000ULL;
    const uint64_t days = total_sec / 86400ULL;
    const uint64_t hours = (total_sec % 86400ULL) / 3600ULL;
    const uint64_t mins = (total_sec % 3600ULL) / 60ULL;
    const uint64_t secs = total_sec % 60ULL;
    wchar_t buf[64] = {};
    if (days > 0) {
        std::swprintf(buf, 64, L"%llu:%02llu:%02llu:%02llu", static_cast<unsigned long long>(days),
                      static_cast<unsigned long long>(hours), static_cast<unsigned long long>(mins),
                      static_cast<unsigned long long>(secs));
    } else if (hours > 0) {
        std::swprintf(buf, 64, L"%llu:%02llu:%02llu", static_cast<unsigned long long>(hours),
                      static_cast<unsigned long long>(mins), static_cast<unsigned long long>(secs));
    } else {
        std::swprintf(buf, 64, L"%llu:%02llu", static_cast<unsigned long long>(mins),
                      static_cast<unsigned long long>(secs));
    }
    return std::wstring(buf);
}

std::wstring format_cpu_time(uint64_t time_100ns)
{
    const uint64_t total_sec = time_100ns / 10000000ULL;
    const uint64_t hours = total_sec / 3600ULL;
    const uint64_t mins = (total_sec % 3600ULL) / 60ULL;
    const uint64_t secs = total_sec % 60ULL;
    wchar_t buf[64] = {};
    std::swprintf(buf, 64, L"%llu:%02llu:%02llu", static_cast<unsigned long long>(hours),
                  static_cast<unsigned long long>(mins), static_cast<unsigned long long>(secs));
    return std::wstring(buf);
}

std::wstring format_uint(uint64_t value)
{
    wchar_t buf[32] = {};
    std::swprintf(buf, 32, L"%llu", static_cast<unsigned long long>(value));
    std::wstring raw(buf);
    std::wstring out;
    out.reserve(raw.size() + raw.size() / 3);
    const size_t n = raw.size();
    for (size_t i = 0; i < n; ++i) {
        if (i > 0 && (n - i) % 3 == 0)
            out.push_back(L',');
        out.push_back(raw[i]);
    }
    return out;
}

std::wstring format_freq_mhz(uint32_t mhz)
{
    wchar_t buf[64] = {};
    if (mhz >= 1000) {
        std::swprintf(buf, 64, L"%.2f GHz", static_cast<double>(mhz) / 1000.0);
    } else {
        std::swprintf(buf, 64, L"%u MHz", mhz);
    }
    return std::wstring(buf);
}

} // namespace core
