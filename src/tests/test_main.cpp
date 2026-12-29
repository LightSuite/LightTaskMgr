// LightTaskMgr pure tests: identity/path checks, core model/filter/format/
// history/alerts/settings, and DEV action walls (no real mutations).
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../app_version.h"
#include "../core/alerts.h"
#include "../core/filter.h"
#include "../core/format.h"
#include "../core/history.h"
#include "../core/process_model.h"
#include "../core/settings.h"
#include "../core/update.h"
#include "../platform/cleaner_bridge.h"
#include "../platform/performance.h"
#include "../platform/process_actions.h"
#include "../platform/sampler.h"
#include "../platform/services.h"
#include "../platform/startup.h"
#include "../platform/task_scheduler.h"
#include "../platform/taskmgr_replace.h"
#include "../platform/util.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                 \
    do {                                                                                            \
        ++g_checks;                                                                                 \
        if (!(cond)) {                                                                              \
            ++g_failures;                                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                             \
        }                                                                                           \
    } while (0)

static bool ends_with(const std::wstring& s, const std::wstring& tail)
{
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

static bool contains(const std::wstring& s, const std::wstring& part)
{
    return s.find(part) != std::wstring::npos;
}

static core::ProcessInfo make_proc(uint32_t pid, uint32_t ppid, const wchar_t* name)
{
    core::ProcessInfo p;
    p.pid = pid;
    p.ppid = ppid;
    p.name = name;
    p.start_time_ms = 1000;
    return p;
}

static void test_identity_and_dev()
{
    // Version single source.
    CHECK(std::string(LIGHTTASKMGR_VERSION_ANSI) == "1.1.1");

    // DEV exe name detection.
    CHECK(ltm_exe_name_is_dev(L"C:\\Apps\\LightTaskMgr-DEV.exe"));
    CHECK(ltm_exe_name_is_dev(L"lighttaskmgr-dev.exe"));
    CHECK(!ltm_exe_name_is_dev(L"C:\\Apps\\LightTaskMgr.exe"));
    CHECK(!ltm_exe_name_is_dev(L"C:\\Apps\\LightTaskMgrSetup.exe"));

    // Data roots.
    const std::wstring prod_root = ltm_data_root_path(L"C:\\Users\\Tester\\AppData\\Roaming", false);
    const std::wstring dev_root = ltm_data_root_path(L"C:\\Users\\Tester\\AppData\\Roaming", true);
    CHECK(ends_with(prod_root, L"\\LightTaskMgr"));
    CHECK(ends_with(dev_root, L"\\LightTaskMgr-DEV"));
    CHECK(prod_root != dev_root);

    ltm_set_dev_mode(false);
    CHECK(std::wstring(ltm_data_folder_name()) == L"LightTaskMgr");
    ltm_set_dev_mode(true);
    CHECK(std::wstring(ltm_data_folder_name()) == L"LightTaskMgr-DEV");
    ltm_set_dev_mode(false);

    // DEV sandbox path.
    CHECK(ends_with(ltm_dev_sandbox_path(L"C:\\Temp"), L"\\LightTaskMgr-dev-sandbox"));
    CHECK(ends_with(ltm_dev_sandbox_path(L"C:\\Temp\\"), L"\\LightTaskMgr-dev-sandbox"));

    // Window class, mutex and AUMID are distinct between prod and DEV.
    const std::wstring cls_prod = ltm_window_class(L"LightTaskMgr.MainWindow", false);
    const std::wstring cls_dev = ltm_window_class(L"LightTaskMgr.MainWindow", true);
    CHECK(cls_prod == L"LightTaskMgr.MainWindow");
    CHECK(cls_dev != cls_prod);
    CHECK(contains(cls_dev, L"-DEV"));
    CHECK(std::wstring(ltm_single_instance_mutex(false)) != std::wstring(ltm_single_instance_mutex(true)));
    CHECK(std::wstring(ltm_app_user_model_id(false)) != std::wstring(ltm_app_user_model_id(true)));
    CHECK(contains(ltm_app_title(false), L"LightTaskMgr v" LIGHTTASKMGR_VERSION_WIDE));
    CHECK(contains(ltm_app_title(true), L"(DEV)"));

    // Path canonicalization helpers used by the DEV wall.
    CHECK(canonicalize_path(L"C:/A/B/../C/") == L"C:\\A\\C");
    CHECK(path_is_within(L"C:\\A\\B", L"C:\\A"));
    CHECK(!path_is_within(L"C:\\AB", L"C:\\A"));
}

static void test_process_model()
{
    // Protected process rules.
    CHECK(core::is_protected_process(make_proc(0, 0, L"System Idle Process")));
    CHECK(core::is_protected_process(make_proc(4, 0, L"System")));
    CHECK(core::is_protected_process(make_proc(500, 4, L"csrss.exe")));
    CHECK(core::is_protected_process(make_proc(501, 4, L"LSASS.EXE")));
    CHECK(core::is_protected_process(make_proc(502, 4, L"Memory Compression")));
    CHECK(!core::is_protected_process(make_proc(600, 500, L"svchost.exe")));
    CHECK(!core::is_protected_process(make_proc(601, 4, L"notepad.exe")));
    core::ProcessInfo flagged = make_proc(700, 4, L"unknown.exe");
    flagged.flags |= core::ProcessFlags::Protected;
    CHECK(core::is_protected_process(flagged));
    CHECK(action_is_protected(4, L"") && action_is_protected(9, L"lsass.exe"));
    CHECK(!action_is_protected(600, L"svchost.exe"));

    // Priority labels.
    CHECK(core::priority_class_label(0x40) == L"Idle");
    CHECK(core::priority_class_label(0x4000) == L"Below normal");
    CHECK(core::priority_class_label(0x20) == L"Normal");
    CHECK(core::priority_class_label(0x8000) == L"Above normal");
    CHECK(core::priority_class_label(0x80) == L"High");
    CHECK(core::priority_class_label(0x100) == L"Realtime");
    CHECK(core::priority_class_label(0) == L"Unknown");
    CHECK(core::priority_class_label(12345) == L"Unknown");

    core::Snapshot s;
    s.totals.cpu_percent = 42.0; // preserved when > 0
    s.totals.mem_percent = 50.0;

    auto add = [&](core::ProcessInfo p) -> core::ProcessInfo& {
        s.processes.push_back(std::move(p));
        return s.processes.back();
    };

    // Windowed app ancestor + descendants (ppid chain) -> single App group.
    {
        core::ProcessInfo p = make_proc(100, 1, L"chrome.exe");
        p.display_name = L"Google Chrome";
        p.company = L"Google LLC";
        p.working_set = 1000;
        p.cpu_percent = 5.0;
        p.threads = 10;
        p.handles = 20;
        p.disk_read_bps = 100;
        p.disk_write_bps = 50;
        p.net_sent_bps = 10;
        p.net_recv_bps = 20;
        p.gpu_percent = 2.0;
        p.flags = core::ProcessFlags::Elevated;
        add(p);
    }
    {
        core::ProcessInfo p = make_proc(101, 100, L"chrome.exe");
        p.working_set = 500;
        p.cpu_percent = 3.0;
        p.threads = 5;
        p.handles = 7;
        p.flags = core::ProcessFlags::Efficient;
        add(p);
    }
    {
        core::ProcessInfo p = make_proc(102, 101, L"chrome.exe");
        p.working_set = 250;
        p.cpu_percent = 1.0;
        p.threads = 2;
        p.handles = 3;
        p.flags = core::ProcessFlags::Suspended;
        add(p);
    }
    // Second windowed instance of the same app merges into the same group.
    {
        core::ProcessInfo p = make_proc(110, 1, L"chrome.exe");
        p.display_name = L"Google Chrome";
        p.company = L"Google LLC";
        p.working_set = 750;
        p.cpu_percent = 4.0;
        p.threads = 4;
        p.handles = 5;
        add(p);
    }
    {
        core::ProcessInfo p = make_proc(111, 110, L"chrome.exe");
        p.working_set = 125;
        p.cpu_percent = 2.0;
        add(p);
    }
    // Windowless background process.
    {
        core::ProcessInfo p = make_proc(200, 1, L"notepad.exe");
        p.working_set = 400;
        p.cpu_percent = 1.5;
        p.threads = 1;
        p.handles = 4;
        p.disk_read_bps = 25;
        p.flags = core::ProcessFlags::Wow64;
        add(p);
    }
    // Windows processes (svchost must NOT be protected; System is).
    {
        core::ProcessInfo p = make_proc(300, 500, L"svchost.exe");
        p.working_set = 300;
        p.cpu_percent = 0.5;
        p.threads = 6;
        p.handles = 9;
        add(p);
    }
    {
        core::ProcessInfo p = make_proc(4, 0, L"System");
        p.working_set = 100;
        add(p);
    }

    s.windows.push_back({ 100, 0x1001, L"Google Chrome", L"Chrome_WidgetWin_1" });
    s.windows.push_back({ 110, 0x1002, L"Google Chrome", L"Chrome_WidgetWin_1" });
    s.windows.push_back({ 200, 0x1003, L"", L"IgnoredNoTitle" }); // empty title

    core::rebuild_groups(s);

    // Categories assigned.
    CHECK(core::find_process(s, 100)->category == core::ProcessCategory::App);
    CHECK(core::find_process(s, 102)->category == core::ProcessCategory::App);
    CHECK(core::find_process(s, 200)->category == core::ProcessCategory::Background);
    CHECK(core::find_process(s, 300)->category == core::ProcessCategory::Windows);
    CHECK(core::find_process(s, 4)->category == core::ProcessCategory::Windows);

    // Find the Chrome app group.
    const core::AppGroup* chrome = nullptr;
    const core::AppGroup* notepad = nullptr;
    const core::AppGroup* svchost = nullptr;
    const core::AppGroup* system = nullptr;
    for (const core::AppGroup& g : s.groups) {
        if (g.category == core::ProcessCategory::App && g.name == L"Google Chrome")
            chrome = &g;
        if (g.name == L"notepad.exe")
            notepad = &g;
        if (g.name == L"svchost.exe")
            svchost = &g;
        if (g.name == L"System")
            system = &g;
    }
    CHECK(chrome != nullptr);
    CHECK(notepad != nullptr);
    CHECK(svchost != nullptr);
    CHECK(system != nullptr);
    if (chrome) {
        CHECK(chrome->display_name == L"Google Chrome");
        CHECK(chrome->publisher == L"Google LLC");
        CHECK(chrome->main_pid == 100);
        CHECK(chrome->pids.size() == 5);
        CHECK(chrome->aggregate.cpu_percent == 15.0);
        CHECK(chrome->aggregate.mem_bytes == 2625);
        CHECK(chrome->aggregate.disk_read_bps == 100);
        CHECK(chrome->aggregate.disk_write_bps == 50);
        CHECK(chrome->aggregate.net_sent_bps == 10);
        CHECK(chrome->aggregate.net_recv_bps == 20);
        CHECK(chrome->aggregate.gpu_percent == 2.0);
        CHECK(chrome->aggregate.process_count == 5);
        CHECK(chrome->aggregate.thread_count == 21);
        CHECK(chrome->aggregate.handle_count == 35);
        CHECK(chrome->status_flags == (core::ProcessFlags::Elevated | core::ProcessFlags::Efficient |
                                       core::ProcessFlags::Suspended));
    }
    if (notepad) {
        CHECK(notepad->category == core::ProcessCategory::Background);
        CHECK(notepad->pids.size() == 1 && notepad->pids[0] == 200);
        CHECK(notepad->status_flags == core::ProcessFlags::Wow64);
    }
    if (svchost) {
        CHECK(svchost->category == core::ProcessCategory::Windows);
        CHECK(svchost->pids.size() == 1 && svchost->pids[0] == 300);
    }
    CHECK(s.groups.size() == 4);

    // Totals: cpu preserved, other sums recomputed.
    CHECK(s.totals.cpu_percent == 42.0);
    CHECK(s.totals.mem_bytes == 3425);
    CHECK(s.totals.process_count == 8);
    CHECK(s.totals.thread_count == 28);
    CHECK(s.totals.handle_count == 48);
    CHECK(s.totals.disk_read_bps == 125);
    CHECK(s.totals.disk_write_bps == 50);
    CHECK(s.totals.net_sent_bps == 10);
    CHECK(s.totals.net_recv_bps == 20);
    CHECK(s.totals.gpu_percent == 2.0);
    CHECK(s.totals.mem_percent == 50.0);
    if (chrome) {
        // mem_percent derived from totals.mem_bytes / (mem_percent/100).
        CHECK(chrome->aggregate.mem_percent > 30.0 && chrome->aggregate.mem_percent < 45.0);
    }

    // Preserves expanded flags by group name.
    for (core::AppGroup& g : s.groups) {
        if (g.name == L"Google Chrome")
            g.expanded = true;
    }
    core::rebuild_groups(s);
    for (const core::AppGroup& g : s.groups) {
        if (g.name == L"Google Chrome")
            CHECK(g.expanded);
        else
            CHECK(!g.expanded);
    }

    // Totals CPU summed when existing total is 0.
    s.totals.cpu_percent = 0.0;
    core::rebuild_groups(s);
    CHECK(s.totals.cpu_percent > 16.0 && s.totals.cpu_percent < 18.0);

    // Sorting: processes by CPU desc.
    std::vector<core::ProcessInfo> procs = s.processes;
    core::sort_processes(procs, core::ProcessSortKey::Cpu, true);
    CHECK(procs.front().pid == 100);
    core::sort_processes(procs, core::ProcessSortKey::Cpu, false);
    CHECK(procs.front().pid == 4);

    // Name sort is case-insensitive.
    core::ProcessInfo a = make_proc(10, 0, L"beta.exe");
    a.display_name = L"beta";
    core::ProcessInfo b = make_proc(11, 0, L"Alpha.exe");
    b.display_name = L"Alpha";
    std::vector<core::ProcessInfo> two = { a, b };
    core::sort_processes(two, core::ProcessSortKey::Name, false);
    CHECK(two[0].pid == 11);
    core::sort_processes(two, core::ProcessSortKey::Pid, true);
    CHECK(two[0].pid == 11);

    // Groups by memory desc.
    std::vector<core::AppGroup> groups = s.groups;
    core::sort_groups(groups, core::ProcessSortKey::Memory, true);
    CHECK(!groups.empty() && groups.front().name == L"Google Chrome");
    core::sort_groups(groups, core::ProcessSortKey::Name, false);
    CHECK(groups.front().name == L"Google Chrome"); // G < S < n (case-insensitive: chrome, notepad, svchost, System)
    // "Google Chrome" (g) < "notepad.exe" (n) < "svchost.exe" (s) < "System" (s)
    CHECK(groups[1].name == L"notepad.exe");
}

static void test_filter()
{
    ProcessFilter empty = parse_filter(L"   ");
    CHECK(empty.empty());
    CHECK(matches_process(empty, make_proc(1, 0, L"anything.exe")));

    ProcessFilter f =
        parse_filter(L"chrome cpu>20 mem>500 pid:1234 user:alice disk>1 gpu>5 net>1");
    CHECK(f.text == L"chrome");
    CHECK(f.has_cpu && f.min_cpu == 20.0);
    CHECK(f.has_mem && f.min_mem_bytes == 500ULL * 1024 * 1024);
    CHECK(f.has_pid && f.pid == 1234);
    CHECK(f.has_user && f.user == L"alice");
    CHECK(f.has_disk && f.min_disk_bps == 1024ULL * 1024);
    CHECK(f.has_gpu && f.min_gpu == 5.0);
    CHECK(f.has_net && f.min_net_bps == 1024ULL * 1024 / 8);
    CHECK(!f.empty());

    // Clause-only filter.
    ProcessFilter cpu = parse_filter(L"CPU>20");
    CHECK(cpu.has_cpu && cpu.text.empty());
    ProcessFilter ge = parse_filter(L"cpu>=20");
    CHECK(ge.has_cpu);
    core::ProcessInfo low = make_proc(9, 0, L"x.exe");
    low.cpu_percent = 20.0;
    CHECK(matches_process(cpu, low) == false);
    CHECK(matches_process(ge, low) == true);

    // Invalid clause falls through to plain text.
    ProcessFilter bad = parse_filter(L"cpu>abc");
    CHECK(!bad.has_cpu);
    CHECK(bad.text == L"cpu>abc");

    core::ProcessInfo p = make_proc(1234, 4, L"chrome.exe");
    p.display_name = L"Google Chrome";
    p.company = L"Google LLC";
    p.path = L"C:\\Program Files\\Google\\Chrome\\chrome.exe";
    p.user = L"CORP\\Alice";
    p.cpu_percent = 25.0;
    p.working_set = 600ULL * 1024 * 1024;
    p.disk_read_bps = 600ULL * 1024;
    p.disk_write_bps = 600ULL * 1024;
    p.gpu_percent = 7.5;
    p.net_sent_bps = 100000;
    p.net_recv_bps = 100000;
    p.net_known = true;
    CHECK(matches_process(f, p));

    ProcessFilter by_user = parse_filter(L"user:ALICE");
    CHECK(matches_process(by_user, p));
    ProcessFilter by_pid = parse_filter(L"pid:1234");
    CHECK(matches_process(by_pid, p));
    ProcessFilter by_pid_miss = parse_filter(L"pid:99");
    CHECK(!matches_process(by_pid_miss, p));
    ProcessFilter by_path = parse_filter(L"program files");
    CHECK(matches_process(by_path, p));
    ProcessFilter by_company = parse_filter(L"google llc");
    CHECK(matches_process(by_company, p));
    ProcessFilter by_pid_text = parse_filter(L"1234");
    CHECK(matches_process(by_pid_text, p));

    ProcessFilter too_high = parse_filter(L"cpu>30");
    CHECK(!matches_process(too_high, p));
    ProcessFilter mem_big = parse_filter(L"mem>700");
    CHECK(!matches_process(mem_big, p));
    ProcessFilter disk_miss = parse_filter(L"disk>2");
    CHECK(!matches_process(disk_miss, p));
    ProcessFilter net_miss = parse_filter(L"net>5");
    CHECK(!matches_process(net_miss, p));
    p.net_known = false;
    p.net_sent_bps = 0;
    p.net_recv_bps = 0;
    CHECK(!matches_process(parse_filter(L"net>0"), p));

    // Plain text matching for services/startup.
    ProcessFilter plain = parse_filter(L"defender");
    CHECK(matches_plain(plain, L"Windows Defender Antivirus Service"));
    CHECK(!matches_plain(plain, L"Spooler"));
    CHECK(matches_plain(parse_filter(L""), L"anything"));
    CHECK(matches_plain(parse_filter(L"cpu>99"), L"anything")); // numeric ignored
}

static void test_format()
{
    CHECK(core::format_bytes(0) == L"0 B");
    CHECK(core::format_bytes(1023) == L"1023 B");
    CHECK(core::format_bytes(1536) == L"1.5 KB");
    CHECK(core::format_bytes(1610612736ULL) == L"1.5 GB");
    CHECK(core::format_bytes(1024ULL * 1024 * 1024 * 1024) == L"1.0 TB");

    CHECK(core::format_rate(0) == L"0 MB/s");
    CHECK(core::format_rate(12ULL * 1024 * 1024 + 400 * 1024) == L"12.4 MB/s");
    CHECK(core::format_rate(1024) == L"1.0 KB/s");

    CHECK(core::format_net_rate(0) == L"0 Kbps");
    CHECK(core::format_net_rate(131072) == L"1.0 Mbps"); // 1 Mbit/s
    CHECK(core::format_net_rate(1024) == L"8.0 Kbps");

    CHECK(core::format_percent(0.0) == L"0%");
    CHECK(core::format_percent(19.2) == L"19%");
    CHECK(core::format_percent(19.2, 1) == L"19.2%");

    CHECK(core::format_duration(136000) == L"2:16");
    CHECK(core::format_duration(3661000) == L"1:01:01");
    CHECK(core::format_duration(90061000) == L"1:01:01:01"); // D:HH:MM:SS

    CHECK(core::format_cpu_time(0) == L"0:00:00");
    CHECK(core::format_cpu_time(120000000) == L"0:00:12");
    CHECK(core::format_cpu_time(36610000000ULL) == L"1:01:01");

    CHECK(core::format_uint(0) == L"0");
    CHECK(core::format_uint(999) == L"999");
    CHECK(core::format_uint(1234567) == L"1,234,567");

    CHECK(core::format_freq_mhz(4200) == L"4.20 GHz");
    CHECK(core::format_freq_mhz(800) == L"800 MHz");
}

static void test_history()
{
    std::vector<core::HistoryEntry> entries;
    core::Snapshot s1;
    core::ProcessInfo a = make_proc(4242, 0, L"hist_test_a.exe");
    a.start_time_ms = 111;
    a.cpu_time_100ns = 50000000; // 5 s cumulative on first sight
    a.disk_read_bps = 1024 * 1024;
    s1.processes.push_back(a);
    core::ProcessInfo b = make_proc(4243, 0, L"hist_test_b.exe");
    b.start_time_ms = 222;
    b.cpu_time_100ns = 10000000;
    s1.processes.push_back(b);

    core::history_merge(entries, s1, 1000000);
    CHECK(entries.size() == 2);
    auto find = [&](const wchar_t* name) -> core::HistoryEntry* {
        for (core::HistoryEntry& e : entries) {
            if (e.name == name)
                return &e;
        }
        return nullptr;
    };
    core::HistoryEntry* ea = find(L"hist_test_a.exe");
    CHECK(ea != nullptr);
    if (ea) {
        CHECK(ea->cpu_time_100ns == 50000000);
        CHECK(ea->first_seen_ms == 1000000);
        CHECK(ea->last_seen_ms == 1000000);
    }

    // Second snapshot after 1 s: cumulative CPU delta added, disk integrated.
    core::Snapshot s2;
    core::ProcessInfo a2 = a;
    a2.cpu_time_100ns = 90000000; // +4 s
    s2.processes.push_back(a2);
    core::ProcessInfo c = make_proc(4244, 0, L"hist_test_c.exe");
    c.start_time_ms = 333;
    c.cpu_time_100ns = 7000000;
    s2.processes.push_back(c);
    core::history_merge(entries, s2, 1001000);
    CHECK(entries.size() == 3);
    ea = find(L"hist_test_a.exe");
    CHECK(ea && ea->cpu_time_100ns == 90000000);
    CHECK(ea && ea->last_seen_ms == 1001000);
    CHECK(ea && ea->first_seen_ms == 1000000);
    CHECK(ea && ea->disk_bytes == 1024ULL * 1024); // ~1 MB/s for 1 s
    core::HistoryEntry* eb = find(L"hist_test_b.exe");
    CHECK(eb && eb->cpu_time_100ns == 10000000); // process exited -> no new delta
    core::HistoryEntry* ec = find(L"hist_test_c.exe");
    CHECK(ec && ec->cpu_time_100ns == 7000000 && ec->first_seen_ms == 1001000);

    // PID reuse / new start_time resets baseline and adds current total.
    core::Snapshot s3;
    core::ProcessInfo a3 = a;
    a3.start_time_ms = 999; // restarted instance
    a3.cpu_time_100ns = 20000000;
    s3.processes.push_back(a3);
    core::history_merge(entries, s3, 1002000);
    ea = find(L"hist_test_a.exe");
    CHECK(ea && ea->cpu_time_100ns == 110000000); // 90s + new 2s total

    // Serialize / parse roundtrip.
    const std::wstring text = core::history_serialize(entries);
    std::vector<core::HistoryEntry> parsed = core::history_parse(text);
    CHECK(parsed.size() == entries.size());
    if (parsed.size() == entries.size()) {
        for (size_t i = 0; i < entries.size(); ++i) {
            CHECK(parsed[i].name == entries[i].name);
            CHECK(parsed[i].cpu_time_100ns == entries[i].cpu_time_100ns);
            CHECK(parsed[i].disk_bytes == entries[i].disk_bytes);
            CHECK(parsed[i].net_bytes == entries[i].net_bytes);
            CHECK(parsed[i].last_seen_ms == entries[i].last_seen_ms);
            CHECK(parsed[i].first_seen_ms == entries[i].first_seen_ms);
        }
    }
    CHECK(core::history_parse(L"").empty());
    CHECK(core::history_parse(L"garbage without sections").empty());

    // Sort + trim keep most recent.
    core::history_sort(entries, core::HistorySortKey::CpuTime, true);
    CHECK(entries.front().name == L"hist_test_a.exe");
    for (int i = 0; i < 10; ++i) {
        core::HistoryEntry e;
        e.name = L"trim_" + std::to_wstring(i) + L".exe";
        e.last_seen_ms = static_cast<uint64_t>(5000 + i);
        entries.push_back(e);
    }
    core::history_trim(entries, 5);
    CHECK(entries.size() == 5);
    bool has_newest = false;
    for (const core::HistoryEntry& e : entries) {
        if (e.name == L"trim_9.exe")
            has_newest = true;
    }
    CHECK(has_newest);

    // Default trim cap.
    std::vector<core::HistoryEntry> many;
    for (int i = 0; i < 600; ++i) {
        core::HistoryEntry e;
        e.name = L"cap_" + std::to_wstring(i);
        e.last_seen_ms = static_cast<uint64_t>(i);
        many.push_back(e);
    }
    core::history_trim(many);
    CHECK(many.size() == 500);
}

static void test_alerts()
{
    core::AlertTracker tracker;
    core::Snapshot s;
    core::ProcessInfo hot = make_proc(777, 4, L"hot.exe");
    hot.cpu_percent = 50.0;
    hot.working_set = 100 * 1024 * 1024;
    s.processes.push_back(hot);

    tracker.tick(s, 1000);
    CHECK(tracker.active().empty());

    s.processes[0].cpu_percent = 90.0;
    tracker.tick(s, 2000);
    tracker.tick(s, 11999);
    CHECK(tracker.active().empty());
    tracker.tick(s, 12000);
    auto active = tracker.active();
    CHECK(active.size() == 1);
    if (!active.empty()) {
        CHECK(active[0].kind == core::AlertKind::Cpu);
        CHECK(active[0].pid == 777);
        CHECK(active[0].name == L"hot.exe");
        CHECK(active[0].threshold == 80.0);
        CHECK(active[0].since_ms == 2000);
        CHECK(active[0].value == 90.0);
    }

    // Dismiss suppresses until the condition clears.
    tracker.dismiss(777, core::AlertKind::Cpu);
    CHECK(tracker.active().empty());
    tracker.tick(s, 30000);
    CHECK(tracker.active().empty());

    // Drop below clears the track; rising again needs a fresh 10 s.
    s.processes[0].cpu_percent = 10.0;
    tracker.tick(s, 31000);
    CHECK(tracker.active().empty());
    s.processes[0].cpu_percent = 95.0;
    tracker.tick(s, 32000);
    tracker.tick(s, 41999);
    CHECK(tracker.active().empty());
    tracker.tick(s, 42000);
    CHECK(tracker.active().size() == 1);

    // Memory alert: > 2 GB sustained 10 s.
    tracker.reset();
    CHECK(tracker.active().empty());
    s.processes[0].cpu_percent = 5.0;
    s.processes[0].working_set = 3ULL * 1024 * 1024 * 1024;
    tracker.tick(s, 100000);
    tracker.tick(s, 109999);
    CHECK(tracker.active().empty());
    tracker.tick(s, 110000);
    active = tracker.active();
    CHECK(active.size() == 1);
    if (!active.empty()) {
        CHECK(active[0].kind == core::AlertKind::Memory);
        CHECK(active[0].threshold == core::AlertTracker::kMemThresholdBytes);
    }
    // Exactly at threshold does not alert.
    tracker.reset();
    s.processes[0].working_set = static_cast<uint64_t>(core::AlertTracker::kMemThresholdBytes);
    tracker.tick(s, 200000);
    tracker.tick(s, 220000);
    CHECK(tracker.active().empty());
}

static void test_settings()
{
    core::Settings original;
    original.theme_mode = 2;
    original.refresh_ms = 2000;
    original.confirm_end_task = false;
    original.minimize_to_tray = false;
    original.show_tray = false;
    original.alerts_enabled = false;
    original.window_w = 1500;
    original.window_h = 900;
    original.nav_page = 5;
    original.process_sort_key = 4;
    original.process_sort_desc = false;
    original.detail_sort_key = 6;
    original.detail_sort_desc = true;
    original.perf_show_kernel = true;
    original.process_col_mask = 0x5Bu; // Name + Status + Disk + Network
    const int pw[7] = { 0, 120, 70, 0, 90, 0, 60 };
    for (int i = 0; i < 7; ++i)
        original.process_col_widths[i] = pw[i];
    original.detail_col_mask = 0x1A55u;
    const int dw[13] = { 150, 40, 0, 0, 36, 0, 0, 0, 0, 0, 0, 88, 0 };
    for (int i = 0; i < 13; ++i)
        original.detail_col_widths[i] = dw[i];

    const std::wstring text = core::settings_serialize(original);
    core::Settings parsed;
    CHECK(core::settings_parse(text, parsed));
    CHECK(parsed.theme_mode == original.theme_mode);
    CHECK(parsed.refresh_ms == original.refresh_ms);
    CHECK(parsed.confirm_end_task == original.confirm_end_task);
    CHECK(parsed.minimize_to_tray == original.minimize_to_tray);
    CHECK(parsed.show_tray == original.show_tray);
    CHECK(parsed.alerts_enabled == original.alerts_enabled);
    CHECK(parsed.window_w == original.window_w);
    CHECK(parsed.window_h == original.window_h);
    CHECK(parsed.nav_page == original.nav_page);
    CHECK(parsed.process_sort_key == original.process_sort_key);
    CHECK(parsed.process_sort_desc == original.process_sort_desc);
    CHECK(parsed.detail_sort_key == original.detail_sort_key);
    CHECK(parsed.detail_sort_desc == original.detail_sort_desc);
    CHECK(parsed.perf_show_kernel == original.perf_show_kernel);
    CHECK(parsed.process_col_mask == original.process_col_mask);
    CHECK(parsed.detail_col_mask == original.detail_col_mask);
    for (int i = 0; i < 7; ++i)
        CHECK(parsed.process_col_widths[i] == pw[i]);
    for (int i = 0; i < 13; ++i)
        CHECK(parsed.detail_col_widths[i] == dw[i]);

    // Column layout parsing validation: Name bit is forced on; malformed lists keep defaults.
    core::Settings defaults;
    core::Settings cols = defaults;
    CHECK(core::settings_parse(L"process_col_mask=6\r\ndetail_col_mask=8190\r\n"
                               L"process_col_widths=0,120,64,104,84,76,58\r\ndetail_col_widths=1,2,3\r\n",
                               cols));
    CHECK((cols.process_col_mask & 1u) != 0);
    CHECK(cols.process_col_mask == 7u);
    CHECK((cols.detail_col_mask & 1u) != 0);
    CHECK(cols.detail_col_mask == 0x1FFFu);
    CHECK(cols.process_col_widths[1] == 120);
    CHECK(cols.detail_col_widths[0] == 0 && cols.detail_col_widths[12] == 0);
    core::Settings bad_cols = defaults;
    CHECK(!core::settings_parse(L"process_col_mask=0\r\nprocess_col_widths=0,1,2\r\ndetail_col_widths=0,1,2,3,4,5,6,7,8,9,10,11,abc\r\n",
                                bad_cols));
    CHECK(bad_cols.process_col_mask == defaults.process_col_mask);
    CHECK(bad_cols.process_col_widths[1] == 0);

    // Unknown keys ignored; partial parse returns true; defaults preserved.
    core::Settings partial = defaults;
    CHECK(core::settings_parse(L"[settings]\r\nunknown_key=42\r\ntheme_mode=1\r\n", partial));
    CHECK(partial.theme_mode == 1);
    CHECK(partial.refresh_ms == defaults.refresh_ms);

    // Invalid values keep defaults and report no known key applied.
    core::Settings invalid = defaults;
    CHECK(!core::settings_parse(L"refresh_ms=123\ntheme_mode=9\nwindow_w=abc\n", invalid));
    CHECK(invalid.refresh_ms == defaults.refresh_ms);
    CHECK(invalid.theme_mode == defaults.theme_mode);
    CHECK(invalid.window_w == defaults.window_w);

    // Tolerant bool spellings and comments/blank lines.
    core::Settings tolerant = defaults;
    CHECK(core::settings_parse(L"; comment\n\nconfirm_end_task=false\nshow_tray=no\n"
                               L"minimize_to_tray=0\nalerts_enabled=off\n",
                               tolerant));
    CHECK(!tolerant.confirm_end_task);
    CHECK(!tolerant.show_tray);
    CHECK(!tolerant.minimize_to_tray);
    CHECK(!tolerant.alerts_enabled);
}

static void test_dev_walls()
{
    ltm_set_dev_mode(true);
    CHECK(action_is_dev_blocked());

    const ActionResult t1 = action_terminate(999999, false);
    CHECK(!t1.ok && t1.message == L"Blocked in DEV sandbox");
    const ActionResult t2 = action_terminate(999999, true);
    CHECK(!t2.ok && t2.message == L"Blocked in DEV sandbox");
    const ActionResult su = action_suspend(999999, true);
    CHECK(!su.ok && su.message == L"Blocked in DEV sandbox");
    const ActionResult pr = action_set_priority(999999, 0x20);
    CHECK(!pr.ok && pr.message == L"Blocked in DEV sandbox");
    const ActionResult ef = action_set_efficiency(999999, true);
    CHECK(!ef.ok && ef.message == L"Blocked in DEV sandbox");
    const ActionResult du = action_create_dump(999999, L"");
    CHECK(!du.ok && du.message == L"Blocked in DEV sandbox");
    const ActionResult rt = action_run_task(L"cmd.exe", false);
    CHECK(!rt.ok && rt.message == L"Blocked in DEV sandbox");

    const ActionResult sv1 = platform::service_start(L"ltm_nonexistent_test_service");
    CHECK(!sv1.ok && sv1.message == L"Blocked in DEV sandbox");
    const ActionResult sv2 = platform::service_stop(L"ltm_nonexistent_test_service");
    CHECK(!sv2.ok && sv2.message == L"Blocked in DEV sandbox");
    const ActionResult sv3 = platform::service_restart(L"ltm_nonexistent_test_service");
    CHECK(!sv3.ok && sv3.message == L"Blocked in DEV sandbox");

    StartupEntry entry;
    entry.name = L"LtmTest";
    entry.command = L"LtmTest.exe";
    entry.location = L"HKCU Run";
    entry.source = StartupSource::RunRegistry;
    entry.scope = StartupScope::User;
    const ActionResult se = startup_set_enabled(entry, false);
    CHECK(!se.ok && se.message == L"Blocked in DEV sandbox");

    const ActionResult co = cleaner_open();
    CHECK(!co.ok && co.message == L"Blocked in DEV sandbox");
    const ActionResult cb = cleaner_boost();
    CHECK(!cb.ok && cb.message == L"Blocked in DEV sandbox");
    const ActionResult ca = cleaner_analyze();
    CHECK(!ca.ok && ca.message == L"Blocked in DEV sandbox");
    const ActionResult cs = cleaner_show();
    CHECK(!cs.ok && cs.message == L"Blocked in DEV sandbox");

    // LightLink publishing is disabled in DEV.
    platform::TaskMgrLinkSummary summary;
    summary.cpu_percent = 10.0;
    CHECK(!platform::publish_taskmgr_state(summary));

    ltm_set_dev_mode(false);
    CHECK(!action_is_dev_blocked());

    // Reads stay available in DEV: command path resolution (pure filesystem).
    const std::wstring resolved = startup_resolve_command_path(L"cmd.exe /c echo hi");
    CHECK(!resolved.empty() && file_exists(resolved));
    CHECK(startup_resolve_command_path(L"").empty());
}

static void test_taskmgr_replace()
{
    const std::wstring exe = L"C:\\Program Files\\LightTaskMgr\\LightTaskMgr.exe";
    // Our exact value and tolerated variations (case, flag case, surrounding spaces).
    CHECK(taskmgr_replace_value_is_ours(L"\"" + exe + L"\" --task-manager", exe));
    CHECK(taskmgr_replace_value_is_ours(
        L"\"c:\\program files\\lighttaskmgr\\lighttaskmgr.exe\" --TASK-MANAGER",
        L"C:\\Program Files\\LightTaskMgr\\LightTaskMgr.exe"));
    CHECK(taskmgr_replace_value_is_ours(L"  \"" + exe + L"\"   --task-manager  ", exe));

    // Reject other exe, missing/wrong flag, extra args, relative path, unquoted, empty.
    CHECK(!taskmgr_replace_value_is_ours(L"\"C:\\Other\\LightTaskMgr.exe\" --task-manager", exe));
    CHECK(!taskmgr_replace_value_is_ours(L"\"" + exe + L"\"", exe));
    CHECK(!taskmgr_replace_value_is_ours(L"\"" + exe + L"\" --other", exe));
    CHECK(!taskmgr_replace_value_is_ours(L"\"" + exe + L"\" --task-manager --extra", exe));
    CHECK(!taskmgr_replace_value_is_ours(L"\"" + exe + L"\" --task-manager C:\\Windows\\System32\\taskmgr.exe",
                                         exe));
    CHECK(!taskmgr_replace_value_is_ours(exe + L" --task-manager", exe));
    CHECK(!taskmgr_replace_value_is_ours(L"", exe));
    CHECK(!taskmgr_replace_value_is_ours(L"\"" + exe + L"\" --task-manager", L""));
    CHECK(!taskmgr_replace_value_is_ours(L"\"" + exe + L"\" --task-manager", L"LightTaskMgr.exe"));
    CHECK(!taskmgr_replace_value_is_ours(L"\"LightTaskMgr.exe\" --task-manager", L"LightTaskMgr.exe"));

    // DEV blocks mutations without touching HKLM; query stays read-only.
    ltm_set_dev_mode(true);
    const ActionResult er = taskmgr_replace_enable(exe);
    CHECK(!er.ok && er.message == L"Blocked in DEV sandbox");
    const ActionResult dr = taskmgr_replace_disable(exe);
    CHECK(!dr.ok && dr.message == L"Blocked in DEV sandbox");
    const TaskMgrReplaceInfo qi = taskmgr_replace_query(exe);
    CHECK(qi.state != TaskMgrReplaceState::Enabled || taskmgr_replace_value_is_ours(qi.debugger_value, exe));
    ltm_set_dev_mode(false);
}

// Read-only live smoke: real samplers must return self-consistent data and
// include this test process; no system state is modified.
static void test_update_core()
{
    // Version parsing and comparison.
    CHECK(compare_versions(L"v1.1.0", L"1.0.3") > 0);
    CHECK(compare_versions(L"1.0.3", L"v1.1.0") < 0);
    CHECK(compare_versions(L"v1.1.0", L"1.1.0") == 0);
    CHECK(compare_versions(L"v1.10.0", L"1.9.9") > 0);
    CHECK(compare_versions(L"v2", L"1.9.9") > 0);
    int maj = 0, min = 0, pat = 0;
    CHECK(parse_version_int(L"v1.2.3-rc1", maj, min, pat) && maj == 1 && min == 2 && pat == 3);
    CHECK(!parse_version_int(L"not-a-version", maj, min, pat));

    const std::wstring prefix = L"https://github.com/LightSuite/LightTaskMgr/releases/";
    const std::wstring json =
        LR"({"tag_name":"v1.1.0","html_url":"https://github.com/LightSuite/LightTaskMgr/releases/tag/v1.1.0",)"
        LR"("assets":[{"name":"LightTaskMgr-v1.1.0-win64.zip","browser_download_url":"https://github.com/LightSuite/LightTaskMgr/releases/download/v1.1.0/LightTaskMgr-v1.1.0-win64.zip","size":123},)"
        LR"({"name":"LightTaskMgr-v1.1.0-win64-setup.exe","browser_download_url":"https://github.com/LightSuite/LightTaskMgr/releases/download/v1.1.0/LightTaskMgr-v1.1.0-win64-setup.exe","size":456},)"
        LR"({"name":"LightTaskMgr-v1.1.0-win64-setup.exe.sha256","browser_download_url":"https://github.com/LightSuite/LightTaskMgr/releases/download/v1.1.0/LightTaskMgr-v1.1.0-win64-setup.exe.sha256","size":90}]})";
    const UpdateReleaseInfo rel = parse_latest_release_json(json, prefix);
    CHECK(rel.valid);
    CHECK(rel.tag == L"v1.1.0");
    const UpdateAsset* setup = pick_setup_asset(rel);
    CHECK(setup != nullptr && setup->name == L"LightTaskMgr-v1.1.0-win64-setup.exe");
    const UpdateAsset* checksum = setup ? find_checksum_asset(rel, *setup) : nullptr;
    CHECK(checksum != nullptr && checksum->name == L"LightTaskMgr-v1.1.0-win64-setup.exe.sha256");

    // Wrong repository / untrusted hosts are rejected.
    CHECK(!parse_latest_release_json(json, L"https://github.com/LightSuite/LightCleaner/releases/").valid);
    const std::wstring evil =
        LR"({"tag_name":"v9.9.9","html_url":"https://github.com/LightSuite/LightTaskMgr/releases/tag/v9.9.9",)"
        LR"("assets":[{"name":"LightTaskMgr-v9.9.9-win64-setup.exe","browser_download_url":"https://evil.example/LightTaskMgr-setup.exe"}]})";
    CHECK(!parse_latest_release_json(evil, prefix).valid);
    CHECK(is_allowed_update_url(L"https://github.com/LightSuite/LightTaskMgr/releases/download/v1.1.0/x.exe"));
    CHECK(!is_allowed_update_url(L"https://github.com/LightSuite/LightCleaner/releases/download/v1.7.0/x.exe"));
    CHECK(!is_allowed_update_url(L"http://github.com/LightSuite/LightTaskMgr/x"));

    // Checksum extraction and constant-time hex comparison.
    const std::wstring hash = L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const std::wstring sidecar = L"0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789ABCDEF  LightTaskMgr-v1.1.0-win64-setup.exe\n";
    CHECK(extract_sha256_hex(sidecar) == hash);
    CHECK(sha256_equal_hex(extract_sha256_hex(sidecar), hash));
    CHECK(!sha256_equal_hex(hash, L"1123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    CHECK(extract_sha256_hex(L"too short").empty());

    // DEV mode blocks the launch task without touching Task Scheduler.
    ltm_set_dev_mode(true);
    std::wstring err;
    CHECK(!task_launch_run(L"C:\\Program Files\\LightTaskMgr\\LightTaskMgr.exe", err));
    CHECK(err.find(L"DEV") != std::wstring::npos);
    ltm_set_dev_mode(false);
}

static void test_live_samplers()
{
    platform::ProcessSampler sampler;
    Sleep(120);
    const core::Snapshot& snap = sampler.sample();
    CHECK(snap.timestamp_ms > 0);
    CHECK(snap.processes.size() > 5);
    CHECK(snap.totals.process_count == snap.processes.size());
    CHECK(snap.totals.cpu_percent >= 0.0 && snap.totals.cpu_percent <= 100.0);
    CHECK(snap.totals.mem_percent > 0.0 && snap.totals.mem_percent <= 100.0);
    CHECK(!snap.groups.empty());
    uint32_t group_members = 0;
    for (const core::AppGroup& g : snap.groups)
        group_members += static_cast<uint32_t>(g.pids.size());
    CHECK(group_members == snap.processes.size());

    const core::ProcessInfo* self = core::find_process(snap, GetCurrentProcessId());
    CHECK(self != nullptr);
    if (self) {
        CHECK(!self->name.empty());
        CHECK(self->working_set > 0);
        CHECK(self->threads > 0);
        CHECK(self->cpu_time_100ns > 0);
        CHECK(self->start_time_ms > 0);
        CHECK(self->priority_class != 0);
        CHECK(!self->path.empty());
        CHECK(self->session != 0);
    }
    CHECK(core::find_process(snap, 0) == nullptr); // idle process is not listed

    platform::PerformanceSampler perf_sampler;
    Sleep(120);
    const platform::PerformanceData& perf = perf_sampler.sample();
    CHECK(perf.logical >= 1);
    CHECK(perf.cores >= 1);
    CHECK(perf.sockets >= 1);
    CHECK(perf.mem_total > 0);
    CHECK(perf.mem_used > 0 && perf.mem_used <= perf.mem_total);
    CHECK(perf.uptime_ms > 0);
    CHECK(perf.process_count > 5);
    CHECK(perf.thread_count > 0);
    CHECK(perf.handle_count > 0);
    CHECK(perf.cpu_percent >= 0.0 && perf.cpu_percent <= 100.0);
    CHECK(perf.cpu_hist[0] >= 0.0f && perf.cpu_hist[0] <= 100.0f);
    CHECK(perf.mem_hist[0] > 0.0f && perf.mem_hist[0] <= 100.0f);
    CHECK(perf.per_core_percent.size() == static_cast<size_t>(perf.logical));
    CHECK(!perf.cpu_model.empty());
    CHECK(perf.virtualization_text == L"\u2014");
    perf_sampler.reset();
    CHECK(perf.mem_hist[59] == 0.0f);
}

int main()
{
    test_identity_and_dev();
    test_process_model();
    test_filter();
    test_format();
    test_history();
    test_alerts();
    test_settings();
    test_dev_walls();
    test_taskmgr_replace();
    test_update_core();
    test_live_samplers();

    if (g_failures == 0)
        std::printf("TEST_OK %d checks\n", g_checks);
    else
        std::printf("TEST_FAIL %d/%d checks failed\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
