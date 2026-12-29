#pragma once

#include <cstdint>
#include <string>

// Pure display formatters (Win32-free).
namespace core {

// 1536 -> "1.5 KB", 1610612736 -> "1.5 GB" (1024-based, one decimal >= KB).
std::wstring format_bytes(uint64_t bytes);
// Bytes per second disk rate, e.g. "12.4 MB/s" (0 -> "0 MB/s").
std::wstring format_rate(uint64_t bytes_per_sec);
// Bytes per second network rate in Mbps, e.g. "1.2 Mbps" (1024*1024 bits/s).
std::wstring format_net_rate(uint64_t bytes_per_sec);
// 19.2 -> "19%" (decimals default 1? see .cpp); 0.0 -> "0%".
std::wstring format_percent(double value, int decimals = 0);
// List-column CPU% like Windows Task Manager: "0%", "0.3%" below 1%, else rounded integer ("4%").
std::wstring format_cpu_percent(double value);
// Detailed list disk rate like Task Manager: always MB/s (one decimal, 0.1 MB/s minimum for activity).
std::wstring format_disk_rate(uint64_t bytes_per_sec);
// Uptime/CPU time: "2:16:10:57" (days:hours:min:sec) when >= 1 day, else "1:02:03" / "2:16".
std::wstring format_duration(uint64_t ms);
// CPU time from 100ns units: "0:00:12" style (h:mm:ss when >= 1h).
std::wstring format_cpu_time(uint64_t time_100ns);
// Thousands separators: 1234567 -> "1,234,567".
std::wstring format_uint(uint64_t value);
// 4200 -> "4.20 GHz", 800 -> "800 MHz".
std::wstring format_freq_mhz(uint32_t mhz);

} // namespace core
