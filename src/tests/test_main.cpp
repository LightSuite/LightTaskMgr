// LightTaskMgr pure tests: identity/path checks, core model/filter/format/
// history/alerts/settings, and DEV action walls (no real mutations).
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../app_version.h"
#include "../core/alerts.h"
#include "../core/caret_blink.h"
#include "../core/file_lock.h"
#include "../core/filter.h"
#include "../core/format.h"
#include "../core/memory_trim.h"
#include "../core/history.h"
#include "../core/icon_cache.h"
#include "../core/probalance.h"
#include "../core/process_model.h"
#include "../core/process_tree.h"
#include "../core/rule_engine.h"
#include "../core/rules.h"
#include "../core/settings.h"
#include "../core/taskmgr_cli.h"
#include "../core/ui_scale.h"
#include "../core/update.h"
#include "../platform/cleaner_bridge.h"
#include "../platform/file_lock.h"
#include "../platform/file_ops.h"
#include "../platform/performance.h"
#include "../platform/process_actions.h"
#include "../platform/sampler.h"
#include "../platform/shell_actions.h"
#include "../platform/services.h"
#include "../platform/startup.h"
#include "../platform/task_scheduler.h"
#include "../platform/taskmgr_replace.h"
#include "../platform/shell_settings.h"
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
    p.session = 1;
    return p;
}

static void test_identity_and_dev()
{
    // Version single source.
    CHECK(std::string(LIGHTTASKMGR_VERSION_ANSI) == "1.3.6");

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

static void test_process_identity_and_status_sort()
{
    // Identity is pid + creation time; reused PIDs do not match.
    core::ProcessInfo p = make_proc(5200, 0, L"app.exe");
    p.start_time_ms = 1111;
    const core::ProcessIdentity id = core::process_identity(p);
    CHECK(id.pid == 5200 && id.start_time_ms == 1111);
    core::Snapshot snap;
    snap.processes.push_back(p);
    CHECK(core::find_process_identity(snap, id) == &snap.processes[0]);
    CHECK(core::find_process_identity(snap, core::ProcessIdentity{ 5200, 2222 }) == nullptr);
    CHECK(core::find_process_identity(snap, core::ProcessIdentity{ 5201, 1111 }) == nullptr);

    // Status sort uses visible severity rank (Suspended > Efficient > normal)
    // rather than the raw flag bitmask (Elevated must not outrank them).
    CHECK(core::status_sort_rank(core::ProcessFlags::Elevated) == 0);
    CHECK(core::status_sort_rank(core::ProcessFlags::Efficient) == 1);
    CHECK(core::status_sort_rank(core::ProcessFlags::Suspended) == 2);
    CHECK(core::status_sort_rank(core::ProcessFlags::Suspended | core::ProcessFlags::Efficient) == 2);

    core::Snapshot st;
    auto add = [&](uint32_t pid, uint32_t flags) {
        core::ProcessInfo q = make_proc(pid, 0, L"x.exe");
        q.flags = flags;
        st.processes.push_back(q);
    };
    add(10, 0);                                    // normal
    add(11, core::ProcessFlags::Elevated);         // elevated, no visible badge
    add(12, core::ProcessFlags::Efficient);        // Eco
    add(13, core::ProcessFlags::Suspended);        // Suspended
    core::sort_processes(st.processes, core::ProcessSortKey::Status, false);
    CHECK(st.processes[0].pid == 10 && st.processes[1].pid == 11 && st.processes[2].pid == 12 &&
          st.processes[3].pid == 13);
    core::sort_processes(st.processes, core::ProcessSortKey::Status, true);
    CHECK(st.processes[0].pid == 13 && st.processes[1].pid == 12 && st.processes[2].pid == 10 &&
          st.processes[3].pid == 11);

    core::Snapshot gs;
    auto addg = [&](uint32_t main_pid, uint32_t flags) {
        core::AppGroup g;
        g.name = L"g" + std::to_wstring(main_pid);
        g.main_pid = main_pid;
        g.status_flags = flags;
        gs.groups.push_back(g);
    };
    addg(1, core::ProcessFlags::Elevated);
    addg(2, core::ProcessFlags::Suspended);
    addg(3, core::ProcessFlags::Efficient);
    core::sort_groups(gs.groups, core::ProcessSortKey::Status, false);
    CHECK(gs.groups[0].main_pid == 1 && gs.groups[1].main_pid == 3 && gs.groups[2].main_pid == 2);

    core::ProcessTree tree;
    core::build_process_tree(st, {}, tree);
    core::sort_process_tree(tree, st, core::ProcessSortKey::Status, false);
    CHECK(tree.rows.size() == 4);
    CHECK(tree.nodes[static_cast<size_t>(tree.rows[0].node)].pid == 10);
    CHECK(tree.nodes[static_cast<size_t>(tree.rows[1].node)].pid == 11);
    CHECK(tree.nodes[static_cast<size_t>(tree.rows[2].node)].pid == 12);
    CHECK(tree.nodes[static_cast<size_t>(tree.rows[3].node)].pid == 13);
}

static void test_peak_and_cpu_time()
{
    // Peak usage and CPU time: per-process values sort, group/tree aggregates
    // keep peak as the group maximum and CPU time as the member sum.
    core::Snapshot s;
    core::ProcessInfo root = make_proc(100, 0, L"app.exe");
    root.display_name = L"App";
    root.path = L"C:\\Apps\\app.exe";
    root.session = 1;
    root.peak_working_set = 300ULL * 1024 * 1024;
    root.cpu_time_100ns = 120000000ULL; // 12 s
    core::ProcessInfo child = make_proc(101, 100, L"app.exe");
    child.display_name = L"App";
    child.path = L"C:\\Apps\\app.exe";
    child.session = 1;
    child.peak_working_set = 500ULL * 1024 * 1024;
    child.cpu_time_100ns = 300000000ULL; // 30 s
    core::ProcessInfo other = make_proc(200, 0, L"other.exe");
    other.peak_working_set = 200ULL * 1024 * 1024;
    other.cpu_time_100ns = 500000000ULL; // 50 s
    s.processes = { root, child, other };
    core::WindowInfo wi;
    wi.pid = 100;
    wi.title = L"App Window";
    s.windows.push_back(wi);
    core::rebuild_groups(s);
    const core::AppGroup* app = nullptr;
    for (const core::AppGroup& g : s.groups) {
        if (g.name == L"App")
            app = &g;
    }
    CHECK(app != nullptr && app->pids.size() == 2);
    if (app) {
        CHECK(app->aggregate.peak_working_set == 500ULL * 1024 * 1024); // max, not sum
        CHECK(app->aggregate.cpu_time_100ns == 420000000ULL);           // sum of members
    }
    CHECK(s.totals.peak_working_set == 500ULL * 1024 * 1024);
    CHECK(s.totals.cpu_time_100ns == 920000000ULL);

    std::vector<core::ProcessInfo> procs = s.processes;
    core::sort_processes(procs, core::ProcessSortKey::PeakWorkingSet, true);
    CHECK(procs[0].pid == 101 && procs[1].pid == 100 && procs[2].pid == 200);
    core::sort_processes(procs, core::ProcessSortKey::PeakWorkingSet, false);
    CHECK(procs[0].pid == 200 && procs[2].pid == 101);
    core::sort_processes(procs, core::ProcessSortKey::CpuTime, true);
    CHECK(procs[0].pid == 200 && procs[1].pid == 101 && procs[2].pid == 100);
    core::sort_processes(procs, core::ProcessSortKey::CpuTime, false);
    CHECK(procs[0].pid == 100 && procs[2].pid == 200);

    std::vector<core::AppGroup> groups = s.groups;
    core::sort_groups(groups, core::ProcessSortKey::PeakWorkingSet, true);
    CHECK(groups.front().name == L"App"); // 500 MB peak beats other's 200 MB
    core::sort_groups(groups, core::ProcessSortKey::CpuTime, true);
    CHECK(groups.front().name == L"other.exe"); // 50 s > App 42 s sum

    core::ProcessTree tree;
    core::build_process_tree(s, {}, tree);
    const core::TreeNode* root_node = nullptr;
    for (const core::TreeNode& n : tree.nodes) {
        if (n.pid == 100)
            root_node = &n;
    }
    CHECK(root_node != nullptr);
    if (root_node) {
        CHECK(root_node->aggregate.peak_working_set == 500ULL * 1024 * 1024);
        CHECK(root_node->aggregate.cpu_time_100ns == 420000000ULL);
    }
    core::sort_process_tree(tree, s, core::ProcessSortKey::PeakWorkingSet, false);
    CHECK(tree.nodes[static_cast<size_t>(tree.rows.front().node)].pid == 200);
    core::sort_process_tree(tree, s, core::ProcessSortKey::CpuTime, true);
    CHECK(tree.nodes[static_cast<size_t>(tree.rows.front().node)].pid == 200);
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
    original.always_on_top = true;
    original.window_w = 1500;
    original.window_h = 900;
    original.nav_page = 5;
    original.process_sort_key = 4;
    original.process_sort_desc = false;
    original.process_sort_explicit = true;
    original.detail_sort_key = 6;
    original.detail_sort_desc = true;
    original.perf_show_kernel = true;
    original.perf_all_graphs = true;
    original.process_col_mask = 0x1D5u; // Name + CPU + Disk + GPU + Peak + CPU time
    const int pw[9] = { 0, 0, 70, 0, 90, 0, 60, 88, 76 };
    for (int i = 0; i < 9; ++i)
        original.process_col_widths[i] = pw[i];
    const int po[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
    for (int i = 0; i < 9; ++i)
        original.process_col_order[i] = po[i];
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
    CHECK(parsed.always_on_top == original.always_on_top);
    CHECK(parsed.window_w == original.window_w);
    CHECK(parsed.window_h == original.window_h);
    CHECK(parsed.nav_page == original.nav_page);
    CHECK(parsed.process_sort_key == original.process_sort_key);
    CHECK(parsed.process_sort_desc == original.process_sort_desc);
    CHECK(parsed.process_sort_explicit == original.process_sort_explicit);
    CHECK(parsed.detail_sort_key == original.detail_sort_key);
    CHECK(parsed.detail_sort_desc == original.detail_sort_desc);
    CHECK(parsed.perf_show_kernel == original.perf_show_kernel);
    CHECK(parsed.perf_all_graphs == original.perf_all_graphs);
    CHECK(parsed.process_col_mask == original.process_col_mask);
    CHECK(parsed.detail_col_mask == original.detail_col_mask);
    for (int i = 0; i < 9; ++i) {
        CHECK(parsed.process_col_widths[i] == pw[i]);
        CHECK(parsed.process_col_order[i] == po[i]);
    }
    for (int i = 0; i < 13; ++i)
        CHECK(parsed.detail_col_widths[i] == dw[i]);

    // Column layout parsing validation: Name bit is forced on; malformed lists keep defaults.
    core::Settings defaults;
    CHECK(!defaults.always_on_top); // default off
    CHECK(!defaults.perf_all_graphs); // performance combined view default off
    core::Settings allgraphs;
    CHECK(core::settings_parse(L"perf_all_graphs=yes\r\n", allgraphs));
    CHECK(allgraphs.perf_all_graphs);
    core::Settings allgraphs_off;
    allgraphs_off.perf_all_graphs = true;
    CHECK(core::settings_parse(L"perf_all_graphs=0\r\n", allgraphs_off));
    CHECK(!allgraphs_off.perf_all_graphs);
    core::Settings allgraphs_bad;
    CHECK(!core::settings_parse(L"perf_all_graphs=maybe\r\n", allgraphs_bad));
    CHECK(!allgraphs_bad.perf_all_graphs);
    core::Settings atop;
    CHECK(core::settings_parse(L"always_on_top=yes\r\n", atop));
    CHECK(atop.always_on_top);
    core::Settings atop_bad;
    CHECK(!core::settings_parse(L"always_on_top=maybe\r\n", atop_bad));
    CHECK(!atop_bad.always_on_top);
    // Legacy 7-column Processes layout migrates: old Status bit (bit 1) is
    // dropped, widths/order remap to the stable 9-slot ids and the two new
    // columns (Peak usage bit 7, CPU time bit 8) start visible.
    CHECK(defaults.process_col_mask == 0x1FDu);
    CHECK((defaults.process_col_mask & (1u << 1)) == 0);
    CHECK((defaults.process_col_mask & (1u << 7)) != 0);
    CHECK((defaults.process_col_mask & (1u << 8)) != 0);
    core::Settings cols = defaults;
    CHECK(core::settings_parse(L"process_col_mask=6\r\ndetail_col_mask=8190\r\n"
                               L"process_col_widths=0,120,64,104,84,76,58\r\n"
                               L"process_col_order=0,2,1,3,4,5,6\r\n"
                               L"detail_col_widths=1,2,3\r\n",
                               cols));
    CHECK((cols.process_col_mask & 1u) != 0);
    CHECK((cols.process_col_mask & (1u << 1)) == 0);
    CHECK((cols.process_col_mask & (1u << 2)) != 0);
    CHECK((cols.process_col_mask & ((1u << 7) | (1u << 8))) == ((1u << 7) | (1u << 8)));
    CHECK(cols.process_col_mask == ((1u << 0) | (1u << 2) | (1u << 7) | (1u << 8)));
    CHECK((cols.detail_col_mask & 1u) != 0);
    CHECK(cols.detail_col_mask == 0x1FFFu);
    CHECK(cols.process_col_widths[0] == 0 && cols.process_col_widths[1] == 0);
    CHECK(cols.process_col_widths[2] == 64 && cols.process_col_widths[3] == 104);
    CHECK(cols.process_col_widths[6] == 58 && cols.process_col_widths[7] == 0 &&
          cols.process_col_widths[8] == 0);
    CHECK(cols.process_col_order[0] == 0 && cols.process_col_order[1] == 2 &&
          cols.process_col_order[2] == 1 && cols.process_col_order[6] == 6 &&
          cols.process_col_order[7] == 7 && cols.process_col_order[8] == 8);
    CHECK(cols.detail_col_widths[0] == 0 && cols.detail_col_widths[12] == 0);
    // A current 9-slot layout preserves user-hidden Peak/CPU time and still
    // forces Status off even if an old mask bit sneaks in.
    core::Settings current;
    CHECK(core::settings_parse(L"process_col_mask=7\r\n"
                               L"process_col_widths=0,0,64,104,84,76,58,92,84\r\n"
                               L"process_col_order=0,1,2,3,4,5,6,7,8\r\n",
                               current));
    CHECK(current.process_col_mask == 0x5u); // Name + CPU; Status cleared, new cols stay hidden
    core::Settings legacy_mask_only = defaults;
    CHECK(core::settings_parse(L"process_col_mask=3\r\n", legacy_mask_only));
    CHECK((legacy_mask_only.process_col_mask & (1u << 1)) == 0);
    CHECK((legacy_mask_only.process_col_mask & ((1u << 7) | (1u << 8))) == ((1u << 7) | (1u << 8)));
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

static void test_memory_trim()
{
    using namespace core;
    CHECK(kTrimHiddenQuietMs == 3000);
    CHECK(kTrimVisibleQuietMs == 15000);
    CHECK(kTrimMinIntervalMs == 30000);
    // Visible window: requires 15 s without input.
    CHECK(!should_trim_working_set(24999, 10000, 0, false, false));
    CHECK(should_trim_working_set(25000, 10000, 0, false, false));
    // Hidden/minimized window: requires only 3 s.
    CHECK(!should_trim_working_set(12999, 10000, 0, true, false));
    CHECK(should_trim_working_set(13000, 10000, 0, true, false));
    // Busy (scan/action/dialog/update) always blocks trimming.
    CHECK(!should_trim_working_set(100000, 0, 0, true, true));
    CHECK(!should_trim_working_set(100000, 0, 0, false, true));
    // At most one trim per 30 s.
    CHECK(should_trim_working_set(100000, 0, 0, true, false));
    CHECK(!should_trim_working_set(129999, 0, 100000, true, false));
    CHECK(should_trim_working_set(130000, 0, 100000, true, false));
    // Fresh activity restarts the quiet period, even after a previous trim.
    CHECK(!should_trim_working_set(130000, 129000, 0, true, false));
    // Future timestamps fail closed instead of trimming immediately.
    CHECK(!should_trim_working_set(5000, 6000, 0, true, false));
    CHECK(!should_trim_working_set(5000, 0, 6000, true, false));
}

static void test_caret_blink()
{
    // System caret blink mapping: positive values pass through, failures (0)
    // and INFINITE fall back to the shared default.
    CHECK(core::kDefaultCaretBlinkMs == 500);
    CHECK(core::caret_blink_interval_ms(0) == 500);
    CHECK(core::caret_blink_interval_ms(0xFFFFFFFFu) == 500);
    CHECK(core::caret_blink_interval_ms(530) == 530);
    CHECK(core::caret_blink_interval_ms(1200) == 1200);
    CHECK(core::caret_blink_interval_ms(200) == 200);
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
    const ActionResult rs = action_restart_process(999999, L"C:\\Fake\\app.exe");
    CHECK(!rs.ok && rs.message == L"Blocked in DEV sandbox");
    const ActionResult af = action_set_affinity(999999, 0x3);
    CHECK(!af.ok && af.message == L"Blocked in DEV sandbox");
    const ActionResult st = action_smart_trim(999999);
    CHECK(!st.ok && st.message == L"Blocked in DEV sandbox");
    const ActionResult ch = file_lock_close_handle(999999, 0x10, L"File");
    CHECK(!ch.ok && ch.message == L"Blocked in DEV sandbox");
    const ActionResult fo_del = delete_to_recycle_bin(L"C:\\Fake\\item.txt");
    CHECK(!fo_del.ok && fo_del.message == L"Blocked in DEV sandbox");
    const ActionResult fo_ren = rename_item(L"C:\\Fake\\item.txt", L"other.txt");
    CHECK(!fo_ren.ok && fo_ren.message == L"Blocked in DEV sandbox");
    const ActionResult fo_mov = move_item(L"C:\\Fake\\item.txt", L"C:\\Fake\\dest");
    CHECK(!fo_mov.ok && fo_mov.message == L"Blocked in DEV sandbox");
    CHECK(pick_folder_dialog(nullptr).empty());
    const ActionResult sa_del = shell_action_delete({ L"C:\\Fake\\item.txt", L"C:\\Fake\\two.txt" });
    CHECK(!sa_del.ok && sa_del.message == L"Blocked in DEV sandbox");
    const ActionResult sa_kill = shell_action_kill({ L"C:\\Fake\\item.txt" });
    CHECK(!sa_kill.ok && sa_kill.message == L"Blocked in DEV sandbox");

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
    // Burn a little CPU so this process always has non-zero kernel/user time
    // (a freshly started process can report 0 ticks and flake the self check).
    {
        volatile uint64_t spin = 0;
        const ULONGLONG spin_until = GetTickCount64() + 80;
        while (GetTickCount64() < spin_until)
            spin += 1;
        (void)spin;
    }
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
    // LightCleaner fresh launches from LightTaskMgr request the tray/minimized mode.
    {
        const CleanerLaunchSpec spec = cleaner_launch_spec();
        CHECK(spec.parameters == L"--minimized");
        CHECK(spec.show_command == SW_SHOWMINNOACTIVE);
    }
    CHECK(perf.per_core_percent.size() == static_cast<size_t>(perf.logical));
    {
        const size_t tracked = std::min<size_t>(perf.per_core_percent.size(),
                                                static_cast<size_t>(platform::PerformanceData::kMaxCoreHistory));
        bool hist_ok = true;
        for (size_t i = 0; i < tracked; ++i) {
            if (perf.per_core_hist[i][0] < 0.0f || perf.per_core_hist[i][0] > 100.0f)
                hist_ok = false;
        }
        CHECK(hist_ok);
    }
    CHECK(!perf.cpu_model.empty());
    CHECK(perf.virtualization_text == L"\u2014");
    perf_sampler.reset();
    CHECK(perf.mem_hist[59] == 0.0f);
}

static core::ProcessInfo make_tree_proc(uint32_t pid, uint32_t ppid, const wchar_t* name, double cpu,
                                        uint64_t mem_mb, uint32_t flags)
{
    core::ProcessInfo p = make_proc(pid, ppid, name);
    p.cpu_percent = cpu;
    p.working_set = mem_mb * 1024ULL * 1024ULL;
    p.disk_read_bps = 1000;
    p.disk_write_bps = 500;
    p.net_sent_bps = 10;
    p.net_recv_bps = 20;
    p.net_known = true;
    p.gpu_percent = 1.0;
    p.flags = flags;
    p.priority_class = 0x20;
    return p;
}

static std::vector<uint32_t> tree_pids(const core::ProcessTree& tree)
{
    std::vector<uint32_t> out;
    for (const core::TreeRow& r : tree.rows)
        out.push_back(tree.nodes[static_cast<size_t>(r.node)].pid);
    return out;
}

static void test_process_tree()
{
    core::Snapshot s;
    s.processes.push_back(make_tree_proc(1, 0, L"root.exe", 1.0, 10, 0));
    s.processes.push_back(make_tree_proc(2, 1, L"child.exe", 2.0, 20, core::ProcessFlags::Efficient));
    s.processes.push_back(make_tree_proc(3, 2, L"grand.exe", 3.0, 30, 0));
    s.processes.push_back(make_tree_proc(4, 1, L"other.exe", 5.0, 40, core::ProcessFlags::Suspended));
    s.processes.push_back(make_tree_proc(5, 999, L"orphan.exe", 1.0, 5, 0));
    s.processes.push_back(make_tree_proc(6, 5, L"orphanchild.exe", 1.0, 6, 0));
    s.processes.push_back(make_tree_proc(7, 8, L"cycleA.exe", 1.0, 7, 0));
    s.processes.push_back(make_tree_proc(8, 7, L"cycleB.exe", 1.0, 8, 0));
    s.processes.push_back(make_tree_proc(9, 9, L"self.exe", 1.0, 9, 0));

    core::ProcessTree tree;
    core::build_process_tree(s, {}, tree);
    CHECK(tree.nodes.size() == 9);
    CHECK(tree.rows.size() == 9); // cycle-safe: every node is reachable
    // Aggregates: root 1 owns 1,2,3,4 (cpu 11, mem 100, count 4).
    const core::TreeNode& n1 = tree.nodes[0];
    CHECK(n1.subtree_count == 4);
    CHECK(n1.aggregate.process_count == 4);
    CHECK(n1.aggregate.mem_bytes == 100ULL * 1024ULL * 1024ULL);
    CHECK(n1.aggregate.cpu_percent > 10.99 && n1.aggregate.cpu_percent < 11.01);
    CHECK(n1.aggregate.disk_read_bps == 4000 && n1.aggregate.disk_write_bps == 2000);
    CHECK(n1.aggregate.net_sent_bps == 40 && n1.aggregate.net_recv_bps == 80);
    CHECK(n1.aggregate.gpu_percent > 3.99 && n1.aggregate.gpu_percent < 4.01);
    CHECK((n1.status_flags & core::ProcessFlags::Efficient) != 0);
    CHECK((n1.status_flags & core::ProcessFlags::Suspended) != 0);
    CHECK(tree.nodes[2].depth == 2 && tree.nodes[3].depth == 1);
    CHECK(tree.nodes[0].has_children && !tree.nodes[2].has_children);

    // Subtree counts (root included) and missing root.
    CHECK(core::process_tree_count(s, 1) == 4);
    CHECK(core::process_tree_count(s, 2) == 2);
    CHECK(core::process_tree_count(s, 5) == 2);
    CHECK(core::process_tree_count(s, 999) == 0);

    // Filter keeps matching nodes plus ancestors; unrelated branches drop.
    std::vector<bool> match(s.processes.size(), false);
    match[2] = true; // pid 3
    core::build_process_tree(s, match, tree);
    CHECK((tree_pids(tree) == std::vector<uint32_t>{ 1, 2, 3 }));
    CHECK(tree.rows.size() == 3 && tree.rows[0].depth == 0 && tree.rows[1].depth == 1 && tree.rows[2].depth == 2);
    match.assign(s.processes.size(), false);
    match[3] = true; // pid 4
    core::build_process_tree(s, match, tree);
    CHECK((tree_pids(tree) == std::vector<uint32_t>{ 1, 4 }));
    CHECK(tree.rows.size() == 2 && tree.rows[1].depth == 1);

    // Sorting reorders siblings by the table key (CPU desc -> pid 4 before pid 2).
    core::build_process_tree(s, {}, tree);
    core::sort_process_tree(tree, s, core::ProcessSortKey::Cpu, true);
    std::vector<uint32_t> pids = tree_pids(tree);
    CHECK(pids.size() == 9 && pids[0] == 1 && pids[1] == 4 && pids[2] == 2 && pids[3] == 3);
}

static void test_process_grouping_and_tree()
{
    core::Snapshot s;
    auto add = [&](uint32_t pid, uint32_t ppid, const wchar_t* name, const wchar_t* disp,
                   const wchar_t* path, const wchar_t* company, uint64_t start, double cpu,
                   uint64_t mem_mb) -> core::ProcessInfo& {
        core::ProcessInfo p = make_proc(pid, ppid, name);
        p.display_name = disp ? disp : L"";
        p.path = path ? path : L"";
        p.company = company ? company : L"";
        p.start_time_ms = start;
        p.cpu_percent = cpu;
        p.working_set = mem_mb * 1024ULL * 1024ULL;
        s.processes.push_back(std::move(p));
        return s.processes.back();
    };
    add(4, 0, L"System", L"System", L"", L"Microsoft", 10, 0.0, 1);
    add(500, 4, L"wininit.exe", L"Windows Start-Up Application", L"C:\\Windows\\System32\\wininit.exe",
        L"Microsoft", 100, 0.0, 2);
    add(640, 500, L"services.exe", L"Services and Controller app", L"C:\\Windows\\System32\\services.exe",
        L"Microsoft", 200, 0.0, 3);
    add(3000, 9999, L"explorer.exe", L"Windows Explorer", L"C:\\Windows\\explorer.exe", L"Microsoft",
        300, 0.5, 60);
    add(2300, 3000, L"steam.exe", L"Steam", L"C:\\Program Files (x86)\\Steam\\steam.exe", L"Valve", 400,
        0.2, 100);
    add(2310, 2300, L"steamwebhelper.exe", L"Steam Client WebHelper",
        L"C:\\Program Files (x86)\\Steam\\bin\\cef\\cef.win7x64\\steamwebhelper.exe", L"Valve", 410, 0.5, 50);
    add(2311, 2300, L"steamwebhelper.exe", L"Steam Client WebHelper",
        L"C:\\Program Files (x86)\\Steam\\bin\\cef\\cef.win7x64\\steamwebhelper.exe", L"Valve", 411, 0.3, 20);
    add(2312, 2310, L"steamwebhelper.exe", L"Steam Client WebHelper",
        L"C:\\Program Files (x86)\\Steam\\bin\\cef\\cef.win7x64\\steamwebhelper.exe", L"Valve", 412, 0.2, 10);
    add(2400, 640, L"SteamService.exe", L"Steam Client Service",
        L"C:\\Program Files (x86)\\Steam\\SteamService.exe", L"Valve", 250, 0.1, 15);
    add(4100, 3000, L"msedge.exe", L"Microsoft Edge",
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"Microsoft", 420, 2.0, 200);
    add(4110, 4100, L"msedge.exe", L"Microsoft Edge",
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"Microsoft", 421, 1.0, 100);
    add(4111, 4110, L"msedge.exe", L"Microsoft Edge",
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"Microsoft", 422, 0.5, 50);
    add(6100, 3000, L"Discord.exe", L"Discord",
        L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe", L"Discord Inc.", 500, 1.0, 80);
    add(6110, 6100, L"Discord.exe", L"Discord",
        L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe", L"Discord Inc.", 501, 0.4, 30);
    add(6111, 6100, L"Discord.exe", L"Discord",
        L"C:\\Users\\Tester\\AppData\\Local\\Discord\\app-1.0.9\\Discord.exe", L"Discord Inc.", 502, 0.3, 20);
    // Stale PPID/PID reuse: pid 7000 started before its supposed parent (6100).
    add(7000, 6100, L"stale.exe", L"Stale App", L"C:\\Old\\stale.exe", L"Old", 100, 0.1, 5);
    add(7010, 7000, L"stalechild.exe", L"Stale Child", L"C:\\Other\\stalechild.exe", L"Old", 110, 0.0, 1);
    // Orphan whose parent already exited.
    add(8000, 4242, L"orphan.exe", L"Orphan", L"C:\\Misc\\orphan.exe", L"Other", 600, 0.0, 1);

    auto add_window = [&](uint32_t pid, const wchar_t* title) {
        core::WindowInfo w;
        w.pid = pid;
        w.hwnd = 0x1000 + pid;
        w.title = title;
        s.windows.push_back(w);
    };
    add_window(3000, L"Program Manager");
    add_window(2310, L"Steam");
    add_window(4100, L"Microsoft Edge");
    add_window(6100, L"Discord");

    core::rebuild_groups(s);

    CHECK(core::find_process(s, 2300)->category == core::ProcessCategory::App);
    CHECK(core::find_process(s, 2312)->category == core::ProcessCategory::App);
    CHECK(core::find_process(s, 2400)->category == core::ProcessCategory::Background);
    CHECK(core::find_process(s, 2400)->category != core::ProcessCategory::App);
    CHECK(core::find_process(s, 640)->category == core::ProcessCategory::Windows);
    CHECK(core::find_process(s, 3000)->category == core::ProcessCategory::App);
    CHECK(core::find_process(s, 7000)->category == core::ProcessCategory::Background);
    CHECK(core::find_process(s, 8000)->category == core::ProcessCategory::Background);

    auto find_group = [&](const wchar_t* name) -> const core::AppGroup* {
        for (const core::AppGroup& g : s.groups)
            if (g.name == name)
                return &g;
        return nullptr;
    };
    auto group_of_pid = [&](uint32_t pid) -> const core::AppGroup* {
        for (const core::AppGroup& g : s.groups)
            for (uint32_t p : g.pids)
                if (p == pid)
                    return &g;
        return nullptr;
    };
    auto sorted_pids = [](std::vector<uint32_t> v) {
        std::sort(v.begin(), v.end());
        return v;
    };

    const core::AppGroup* steam = find_group(L"Steam");
    const core::AppGroup* explorer = find_group(L"Windows Explorer");
    const core::AppGroup* edge = find_group(L"Microsoft Edge");
    const core::AppGroup* discord = find_group(L"Discord");
    const core::AppGroup* svc = find_group(L"SteamService.exe");
    CHECK(steam && explorer && edge && discord && svc);
    if (steam) {
        CHECK(steam->category == core::ProcessCategory::App);
        CHECK(steam->main_pid == 2300);
        CHECK((sorted_pids(steam->pids) == std::vector<uint32_t>{ 2300, 2310, 2311, 2312 }));
        CHECK(steam->aggregate.process_count == 4);
        CHECK(steam->aggregate.mem_bytes == 180ULL * 1024ULL * 1024ULL);
        CHECK(steam->aggregate.cpu_percent > 1.19 && steam->aggregate.cpu_percent < 1.21);
    }
    if (explorer) {
        CHECK((sorted_pids(explorer->pids) == std::vector<uint32_t>{ 3000 }));
        CHECK(explorer->aggregate.process_count == 1);
    }
    if (edge) {
        CHECK(edge->main_pid == 4100);
        CHECK((sorted_pids(edge->pids) == std::vector<uint32_t>{ 4100, 4110, 4111 }));
        CHECK(edge->aggregate.process_count == 3);
        CHECK(edge->aggregate.mem_bytes == 350ULL * 1024ULL * 1024ULL);
        CHECK(edge->aggregate.cpu_percent > 3.49 && edge->aggregate.cpu_percent < 3.51);
    }
    if (discord) {
        CHECK(discord->main_pid == 6100);
        CHECK((sorted_pids(discord->pids) == std::vector<uint32_t>{ 6100, 6110, 6111 }));
        CHECK(group_of_pid(7000) != discord);
    }
    if (svc) {
        CHECK(svc->category == core::ProcessCategory::Background);
        CHECK((svc->pids == std::vector<uint32_t>{ 2400 }));
        CHECK(svc->main_pid == 2400);
    }

    // Every PID appears exactly once across all groups; aggregates equal sum.
    std::vector<uint32_t> group_pids;
    double group_cpu = 0.0;
    uint64_t group_mem = 0;
    uint32_t group_count = 0;
    for (const core::AppGroup& g : s.groups) {
        for (uint32_t pid : g.pids)
            group_pids.push_back(pid);
        group_cpu += g.aggregate.cpu_percent;
        group_mem += g.aggregate.mem_bytes;
        group_count += g.aggregate.process_count;
    }
    std::vector<uint32_t> all_pids;
    double total_cpu = 0.0;
    uint64_t total_mem = 0;
    for (const core::ProcessInfo& p : s.processes) {
        all_pids.push_back(p.pid);
        total_cpu += p.cpu_percent;
        total_mem += p.working_set;
    }
    CHECK(group_pids.size() == s.processes.size());
    CHECK((sorted_pids(group_pids) == sorted_pids(all_pids)));
    CHECK(group_count == s.processes.size());
    CHECK(group_mem == total_mem);
    CHECK(group_cpu > total_cpu - 1e-6 && group_cpu < total_cpu + 1e-6);

    core::ProcessTree tree;
    core::build_process_tree(s, {}, tree);
    auto node_of = [&](uint32_t pid) -> const core::TreeNode* {
        for (const core::TreeNode& n : tree.nodes)
            if (n.pid == pid)
                return &n;
        return nullptr;
    };
    CHECK(tree.rows.size() == s.processes.size());
    std::vector<uint32_t> row_pids = tree_pids(tree);
    CHECK((sorted_pids(row_pids) == sorted_pids(all_pids)));
    const core::TreeNode* n_steam = node_of(2300);
    const core::TreeNode* n_web = node_of(2310);
    const core::TreeNode* n_web_child = node_of(2312);
    const core::TreeNode* n_svc = node_of(2400);
    const core::TreeNode* n_services = node_of(640);
    const core::TreeNode* n_wininit = node_of(500);
    const core::TreeNode* n_explorer = node_of(3000);
    const core::TreeNode* n_edge = node_of(4100);
    const core::TreeNode* n_discord = node_of(6100);
    const core::TreeNode* n_stale = node_of(7000);
    const core::TreeNode* n_stale_child = node_of(7010);
    const core::TreeNode* n_orphan = node_of(8000);
    CHECK(n_steam && n_web && n_web_child && n_svc && n_services && n_wininit && n_explorer &&
          n_edge && n_discord && n_stale && n_stale_child && n_orphan);
    if (n_steam && n_web && n_web_child && n_svc && n_services && n_wininit && n_explorer && n_edge &&
        n_discord && n_stale && n_stale_child && n_orphan) {
        CHECK(n_steam->parent < 0 && n_steam->depth == 0);
        CHECK(tree.nodes[static_cast<size_t>(n_web->parent)].pid == 2300);
        CHECK(tree.nodes[static_cast<size_t>(n_web_child->parent)].pid == 2310);
        CHECK(n_explorer->parent < 0);
        CHECK(n_edge->parent < 0);
        CHECK(tree.nodes[static_cast<size_t>(node_of(4110)->parent)].pid == 4100);
        CHECK(n_discord->parent < 0);
        CHECK(n_svc->parent >= 0 && tree.nodes[static_cast<size_t>(n_svc->parent)].pid == 640);
        CHECK(tree.nodes[static_cast<size_t>(n_services->parent)].pid == 500);
        CHECK(tree.nodes[static_cast<size_t>(n_wininit->parent)].pid == 4);
        CHECK(n_stale->parent < 0);                                   // stale pid-reuse link rejected
        CHECK(tree.nodes[static_cast<size_t>(n_stale_child->parent)].pid == 7000);
        CHECK(n_orphan->parent < 0);
    }
    CHECK(core::process_tree_count(s, 2300) == 4);
    CHECK(core::process_tree_count(s, 6100) == 3); // stale 7000/7010 not counted under Discord
    CHECK(core::process_tree_count(s, 7000) == 2);
    CHECK(core::process_tree_count(s, 3000) == 11);

    // ---- Tray-only Steam (no visible window) + packaged PC Manager ----------
    core::Snapshot t;
    auto add_t = [&](uint32_t pid, uint32_t ppid, const wchar_t* name, const wchar_t* disp,
                     const wchar_t* path, uint64_t start, uint32_t session) -> core::ProcessInfo& {
        core::ProcessInfo p = make_proc(pid, ppid, name);
        p.display_name = disp ? disp : L"";
        p.path = path ? path : L"";
        p.start_time_ms = start;
        p.session = session;
        p.cpu_percent = 0.1;
        p.working_set = 10ULL * 1024ULL * 1024ULL;
        t.processes.push_back(std::move(p));
        return t.processes.back();
    };
    add_t(4, 0, L"System", L"System", L"", 10, 0);
    add_t(500, 4, L"wininit.exe", L"Windows Start-Up Application", L"C:\\Windows\\System32\\wininit.exe", 100, 0);
    add_t(640, 500, L"services.exe", L"Services and Controller app", L"C:\\Windows\\System32\\services.exe", 200, 0);
    add_t(3000, 9999, L"explorer.exe", L"Windows Explorer", L"C:\\Windows\\explorer.exe", 300, 1);
    add_t(2300, 3000, L"steam.exe", L"Steam", L"D:\\STEAM\\steam.exe", 400, 1);
    add_t(2310, 2300, L"steamwebhelper.exe", L"Steam Client WebHelper",
          L"D:\\STEAM\\bin\\cef\\cef.win64\\steamwebhelper.exe", 410, 1);
    add_t(2311, 2310, L"steamwebhelper.exe", L"Steam Client WebHelper",
          L"D:\\STEAM\\bin\\cef\\cef.win64\\steamwebhelper.exe", 411, 1);
    add_t(2400, 640, L"SteamService.exe", L"Steam Client Service", L"D:\\STEAM\\SteamService.exe", 420, 0);
    const wchar_t* pc_pkg =
        L"C:\\Program Files\\WindowsApps\\Microsoft.MicrosoftPCManager_3.23.7.0_x64__8wekyb3d8bbwe\\PCManager\\";
    add_t(5000, 3000, L"MSPCManager.exe", L"Microsoft PC Manager",
          (std::wstring(pc_pkg) + L"MSPCManager.exe").c_str(), 500, 1);
    add_t(5010, 5000, L"msedgewebview2.exe", L"Microsoft Edge WebView2",
          L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\Application\\159.0.4402.78\\msedgewebview2.exe",
          510, 1);
    add_t(5020, 7777, L"MSPCManagerCore.exe", L"Microsoft PC Manager Core",
          (std::wstring(pc_pkg) + L"MSPCManagerCore.exe").c_str(), 520, 1);
    add_t(5030, 640, L"MSPCManagerService.exe", L"Microsoft PC Manager Service",
          (std::wstring(pc_pkg) + L"MSPCManagerService.exe").c_str(), 530, 0);
    {
        core::WindowInfo w;
        w.pid = 3000;
        w.hwnd = 0x3000;
        w.title = L"Program Manager";
        t.windows.push_back(w);
    }
    core::rebuild_groups(t);

    const core::AppGroup* t_steam = nullptr;
    const core::AppGroup* t_pc = nullptr;
    const core::AppGroup* t_steam_svc = nullptr;
    const core::AppGroup* t_pc_svc = nullptr;
    const core::AppGroup* t_explorer = nullptr;
    for (const core::AppGroup& g : t.groups) {
        if (g.category == core::ProcessCategory::App && g.main_pid == 2300)
            t_steam = &g;
        if (g.category == core::ProcessCategory::App && g.main_pid == 5000)
            t_pc = &g;
        if (g.category == core::ProcessCategory::Background && g.main_pid == 2400)
            t_steam_svc = &g;
        if (g.category == core::ProcessCategory::Background && g.main_pid == 5030)
            t_pc_svc = &g;
        if (g.category == core::ProcessCategory::App && g.main_pid == 3000)
            t_explorer = &g;
    }
    CHECK(t_steam && t_pc && t_steam_svc && t_pc_svc && t_explorer);
    if (t_steam) {
        CHECK(t_steam->display_name == L"Steam");
        CHECK((sorted_pids(t_steam->pids) == std::vector<uint32_t>{ 2300, 2310, 2311 }));
    }
    if (t_pc) {
        CHECK(t_pc->display_name == L"Microsoft PC Manager");
        CHECK(t_pc->main_pid == 5000);
        CHECK((sorted_pids(t_pc->pids) == std::vector<uint32_t>{ 5000, 5010, 5020 }));
    }
    if (t_steam_svc)
        CHECK((t_steam_svc->pids == std::vector<uint32_t>{ 2400 }));
    if (t_pc_svc)
        CHECK((t_pc_svc->pids == std::vector<uint32_t>{ 5030 }));
    if (t_explorer)
        CHECK((t_explorer->pids == std::vector<uint32_t>{ 3000 }));
    CHECK(core::find_process(t, 2400)->category == core::ProcessCategory::Background);
    CHECK(core::find_process(t, 5030)->category == core::ProcessCategory::Background);

    // Filters: "steam" matches only steam processes; "pc manager" matches the
    // compound MSPCManager name/path through tokenized plain-text matching.
    {
        const ProcessFilter fs = parse_filter(L"steam");
        CHECK(matches_process(fs, *core::find_process(t, 2300)));
        CHECK(matches_process(fs, *core::find_process(t, 2310)));
        CHECK(matches_process(fs, *core::find_process(t, 2400)));
        CHECK(!matches_process(fs, *core::find_process(t, 3000)));
        CHECK(!matches_process(fs, *core::find_process(t, 5000)));
        const ProcessFilter fp = parse_filter(L"pc manager");
        CHECK(matches_process(fp, *core::find_process(t, 5000)));
        CHECK(matches_process(fp, *core::find_process(t, 5020)));
        CHECK(!matches_process(fp, *core::find_process(t, 3000)));
        CHECK(matches_process(parse_filter(L"mspc"), *core::find_process(t, 5000)));
    }

    // Tree: tray-only Steam and packaged PC Manager are top-level app roots;
    // filtered tree keeps only matches + same-app context, never explorer.
    core::ProcessTree ttree;
    core::build_process_tree(t, {}, ttree);
    auto tnode = [&](uint32_t pid) -> const core::TreeNode* {
        for (const core::TreeNode& n : ttree.nodes)
            if (n.pid == pid)
                return &n;
        return nullptr;
    };
    const core::TreeNode* tn_steam = tnode(2300);
    const core::TreeNode* tn_web = tnode(2310);
    const core::TreeNode* tn_pc = tnode(5000);
    const core::TreeNode* tn_pc_web = tnode(5010);
    const core::TreeNode* tn_pc_core = tnode(5020);
    const core::TreeNode* tn_pc_svc = tnode(5030);
    CHECK(tn_steam && tn_web && tn_pc && tn_pc_web && tn_pc_core && tn_pc_svc);
    if (tn_steam && tn_web && tn_pc && tn_pc_web && tn_pc_core && tn_pc_svc) {
        CHECK(tn_steam->parent < 0);
        CHECK(ttree.nodes[static_cast<size_t>(tn_web->parent)].pid == 2300);
        CHECK(tn_pc->parent < 0);
        CHECK(ttree.nodes[static_cast<size_t>(tn_pc_web->parent)].pid == 5000);
        CHECK(tn_pc_core->parent < 0);
        CHECK(tn_pc_svc->parent >= 0 && ttree.nodes[static_cast<size_t>(tn_pc_svc->parent)].pid == 640);
    }
    {
        std::vector<bool> fmatch;
        const ProcessFilter fs = parse_filter(L"steam");
        for (const core::ProcessInfo& p : t.processes)
            fmatch.push_back(matches_process(fs, p));
        core::build_process_tree(t, fmatch, ttree);
        std::vector<uint32_t> rp = tree_pids(ttree);
        std::sort(rp.begin(), rp.end());
        CHECK((rp == std::vector<uint32_t>{ 2300, 2310, 2311, 2400 }));
        CHECK(std::find(rp.begin(), rp.end(), 3000u) == rp.end());
        CHECK(std::find(rp.begin(), rp.end(), 5000u) == rp.end());
        CHECK(std::find(rp.begin(), rp.end(), 640u) == rp.end());
    }
}

static void test_file_lock_core()
{
    CHECK(core::file_lock_normalize_path(L"  \"C:/Program Files/App/\"  ") == L"c:\\program files\\app");
    CHECK(core::file_lock_normalize_path(L"\\\\?\\C:\\Windows\\System32\\drivers\\etc\\hosts") ==
          L"c:\\windows\\system32\\drivers\\etc\\hosts");
    CHECK(core::file_lock_normalize_path(L"\\\\?\\UNC\\server\\share\\file.txt") == L"\\\\server\\share\\file.txt");
    CHECK(core::file_lock_normalize_path(L"C:\\") == L"c:\\");
    CHECK(core::file_lock_normalize_path(L"C:\\\\Windows\\\\notepad.exe") == L"c:\\windows\\notepad.exe");
    CHECK(core::file_lock_display_path(L"\"C:/Program Files/App/\"") == L"C:\\Program Files\\App");
    CHECK(core::file_lock_paths_equal(L"C:/Data/File.TXT", L"c:\\data\\file.txt"));
    CHECK(!core::file_lock_paths_equal(L"C:\\data\\a.txt", L"C:\\data\\b.txt"));

    CHECK(core::file_lock_object_matches(L"C:\\Data\\File.TXT", L"c:\\data\\file.txt", false));
    CHECK(!core::file_lock_object_matches(L"C:\\Data\\file.txt.bak", L"C:\\Data\\file.txt", false));
    CHECK(core::file_lock_object_matches(L"C:\\Data\\Sub\\child.txt", L"C:\\Data", true));
    CHECK(!core::file_lock_object_matches(L"C:\\Data2\\child.txt", L"C:\\Data", true));
    CHECK(!core::file_lock_object_matches(L"C:\\Data\\Sub\\child.txt", L"C:\\Data", false));

    std::vector<core::FileLockEntry> entries;
    core::FileLockEntry a;
    a.pid = 10;
    a.name = L"edge.exe";
    a.display_name = L"Zeta";
    a.handle_type = L"File";
    a.can_close = false;
    entries.push_back(a);
    core::FileLockEntry b;
    b.pid = 20;
    b.name = L"alpha.exe";
    b.display_name = L"alpha";
    b.handle_type = L"Section";
    b.can_close = true;
    b.handle_value = 42;
    entries.push_back(b);
    core::FileLockEntry c = a;
    c.handle_type = L"Section";
    c.can_close = true;
    c.handle_value = 77;
    entries.push_back(c);
    core::FileLockEntry d = b;
    d.handle_type = L"File";
    entries.push_back(d);
    core::FileLockEntry z;
    z.pid = 0;
    z.name = L"ignored.exe";
    entries.push_back(z);
    core::file_lock_dedupe_sort(entries, 10);
    CHECK(entries.size() == 2);
    CHECK(entries[0].pid == 20 && entries[0].display_name == L"alpha");
    CHECK(entries[0].can_close && entries[0].handle_value == 42);
    CHECK(entries[0].handle_type == L"File, Section");
    CHECK(entries[1].pid == 10 && entries[1].display_name == L"Zeta");
    CHECK(entries[1].can_close && entries[1].handle_value == 77);
    CHECK(entries[1].handle_type == L"File, Section");
    core::file_lock_dedupe_sort(entries, 1);
    CHECK(entries.size() == 1);

    // Multi-path list join/split (trim, normalize, dedupe case-insensitively).
    CHECK(core::file_lock_join_paths({ L"C:\\a.txt", L"D:\\b c.txt" }) == L"C:\\a.txt\r\nD:\\b c.txt");
    CHECK(core::file_lock_join_paths({ L"", L"C:/a.txt" }) == L"C:\\a.txt");
    const std::vector<std::wstring> split = core::file_lock_split_paths(
        L" C:\\a.txt \r\n\r\nD:/b c.txt\nc:\\A.TXT\r\n");
    CHECK(split.size() == 2 && split[0] == L"C:\\a.txt" && split[1] == L"D:\\b c.txt");
    CHECK(core::file_lock_split_paths(L"\r\n  \n").empty());

    // Combined single/multi status wording.
    CHECK(core::file_lock_unlocker_status(0, 1, false, false) == L"No processes are locking this path.");
    CHECK(core::file_lock_unlocker_status(0, 1, false, true) ==
          L"No processes are locking this path. Run as administrator to see more handles.");
    CHECK(core::file_lock_unlocker_status(0, 2, false, false) == L"No processes are locking these paths.");
    CHECK(core::file_lock_unlocker_status(1, 1, false, false) == L"1 process is locking this path.");
    CHECK(core::file_lock_unlocker_status(4, 1, false, false) == L"4 processes are locking this path.");
    CHECK(core::file_lock_unlocker_status(3, 2, false, false) == L"3 processes are locking 2 paths.");
    CHECK(core::file_lock_unlocker_status(1, 2, true, true) ==
          L"1 process is locking 2 paths. Results limited. Run as administrator to see more.");
}

static core::Rule make_rule(uint64_t id, const wchar_t* match)
{
    core::Rule r;
    r.id = id;
    r.match = match;
    return r;
}

static void test_rules_core()
{
    CHECK(core::rule_wildcard_match(L"msedge*", L"MSEDGE.EXE"));
    CHECK(core::rule_wildcard_match(L"*.exe", L"notepad.exe"));
    CHECK(core::rule_wildcard_match(L"a?c", L"abc"));
    CHECK(!core::rule_wildcard_match(L"a?c", L"ac"));
    CHECK(!core::rule_wildcard_match(L"", L"anything"));
    CHECK(core::rule_wildcard_match(L"*", L"x"));
    CHECK(core::rule_wildcard_match(L"C:\\Program Files\\*\\app.exe", L"c:\\program files\\test\\app.exe"));
    CHECK(!core::rule_wildcard_match(L"C:\\Program Files\\*\\app.exe", L"c:\\other\\app.exe"));

    core::ProcessInfo p = make_proc(50, 0, L"msedge.exe");
    p.path = L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe";
    core::Rule exe_rule = make_rule(1, L"msedge.exe");
    CHECK(core::rule_matches(exe_rule, p));
    core::Rule path_rule = make_rule(2, L"*\\Edge\\Application\\*.exe");
    CHECK(!core::rule_matches(path_rule, p));
    path_rule.match_path = true;
    CHECK(core::rule_matches(path_rule, p));
    CHECK(!core::rule_matches(make_rule(3, L"chrome.exe"), p));

    core::Rule full;
    full.id = 7;
    full.enabled = false;
    full.match = L"C:\\a;b\\*.exe";
    full.match_path = true;
    full.priority_class = 0x80;
    full.affinity_mask = 0xFF;
    full.efficiency = 1;
    full.watchdog_enabled = true;
    full.cpu_threshold = 85;
    full.duration_s = 7;
    full.watchdog_action = core::RuleWatchAction::SmartTrim;
    core::Rule second = make_rule(9, L"spotify.exe");
    second.priority_class = 0x4000;
    second.efficiency = 0;
    const std::wstring text = core::rules_serialize({ full, second });
    std::vector<core::Rule> parsed;
    CHECK(core::rules_parse(text, parsed));
    CHECK(parsed.size() == 2);
    if (parsed.size() == 2) {
        CHECK(parsed[0].id == 7 && !parsed[0].enabled && parsed[0].match_path);
        CHECK(parsed[0].match == L"C:\\a;b\\*.exe");
        CHECK(parsed[0].priority_class == 0x80 && parsed[0].affinity_mask == 0xFF);
        CHECK(parsed[0].efficiency == 1 && parsed[0].watchdog_enabled);
        CHECK(parsed[0].cpu_threshold == 85 && parsed[0].duration_s == 7);
        CHECK(parsed[0].watchdog_action == core::RuleWatchAction::SmartTrim);
        CHECK(parsed[1].id == 9 && parsed[1].priority_class == 0x4000 && parsed[1].efficiency == 0);
        CHECK(parsed[1].watchdog_action == core::RuleWatchAction::LowerPriority);
    }
    std::vector<core::Rule> bad;
    CHECK(!core::rules_parse(L"1;1;only_three_fields", bad));
    CHECK(core::rules_next_id(parsed) == 10);
    CHECK(core::rules_next_id({}) == 1);

    const std::wstring summary = core::rule_summary(full);
    CHECK(contains(summary, L"Path C:\\a;b\\*.exe"));
    CHECK(contains(summary, L"Priority High"));
    CHECK(contains(summary, L"CPU affinity 0xFF"));
    CHECK(contains(summary, L"Efficiency mode on"));
    CHECK(contains(summary, L"CPU \u2265 85% for 7 s"));
    CHECK(contains(summary, L"SmartTrim memory"));

    core::Snapshot snap;
    snap.processes.push_back(p);
    CHECK(core::rule_match_status(exe_rule, snap) == L"Matches 1 process: msedge.exe");
    CHECK(core::rule_match_status(make_rule(4, L"chrome.exe"), snap) == L"No running process matches");
    core::Rule disabled = exe_rule;
    disabled.enabled = false;
    CHECK(core::rule_match_status(disabled, snap) == L"Disabled");

    // Settings round-trip for ProBalance/tree/rule/CPU-mode/window fields.
    core::Settings cfg;
    cfg.probalance_enabled = true;
    cfg.probalance_threshold = 85;
    cfg.process_tree_mode = true;
    cfg.process_tree_expand_set = true;
    cfg.process_tree_expanded = L"4,500,3000";
    cfg.perf_cpu_mode = 2;
    cfg.perf_cpu_core = 5;
    cfg.window_x = 120;
    cfg.window_y = 80;
    cfg.window_w = 1400;
    cfg.window_h = 900;
    cfg.window_position_set = true;
    cfg.window_maximized = true;
    cfg.rules = { full, second };
    const std::wstring ini = core::settings_serialize(cfg);
    core::Settings back;
    CHECK(core::settings_parse(ini, back));
    CHECK(back.probalance_enabled && back.probalance_threshold == 85);
    CHECK(back.process_tree_mode && back.process_tree_expand_set);
    CHECK(back.process_tree_expanded == L"4,500,3000");
    CHECK(back.perf_cpu_mode == 2 && back.perf_cpu_core == 5);
    CHECK(back.window_x == 120 && back.window_y == 80 && back.window_w == 1400 && back.window_h == 900);
    CHECK(back.window_position_set && back.window_maximized);
    CHECK(back.rules.size() == 2);
    if (back.rules.size() == 2) {
        CHECK(back.rules[0].match == L"C:\\a;b\\*.exe" && back.rules[0].watchdog_action == core::RuleWatchAction::SmartTrim);
        CHECK(back.rules[1].match == L"spotify.exe" && back.rules[1].priority_class == 0x4000);
    }
    core::Settings def;
    CHECK(def.probalance_enabled == false); // conservative default OFF
    CHECK(def.perf_cpu_mode == 0 && def.window_h == core::kDefaultWindowH);
    CHECK(core::kDefaultWindowH > 760); // taller default shows the GPU resource card

    // Window placement validation: off-screen rects are pulled inside the
    // work area, oversized sizes shrink, unset positions are centered, and a
    // valid rect is preserved (including negative multi-monitor coordinates).
    core::WindowPlacement wp_ts;
    wp_ts.w = 1200;
    wp_ts.h = 800;
    wp_ts.position_set = true;
    wp_ts.x = 5000;
    wp_ts.y = -5000;
    core::WindowPlacement c1 = core::clamp_window_placement(wp_ts, 0, 0, 1920, 1040);
    CHECK(c1.x == 720 && c1.y == 0 && c1.w == 1200 && c1.h == 800);
    wp_ts.w = 4000;
    wp_ts.h = 3000;
    core::WindowPlacement c2 = core::clamp_window_placement(wp_ts, 0, 0, 1920, 1040);
    CHECK(c2.w == 1920 && c2.h == 1040 && c2.x == 0 && c2.y == 0);
    core::WindowPlacement centered;
    centered.position_set = false;
    centered.w = 1200;
    centered.h = 800;
    core::WindowPlacement c3 = core::clamp_window_placement(centered, 0, 0, 1920, 1040);
    CHECK(c3.position_set && c3.x == 360 && c3.y == 120);
    core::WindowPlacement left_mon;
    left_mon.position_set = true;
    left_mon.x = -1500;
    left_mon.y = 40;
    left_mon.w = 1200;
    left_mon.h = 800;
    core::WindowPlacement c4 = core::clamp_window_placement(left_mon, -1920, 0, 0, 1040);
    CHECK(c4.x == -1500 && c4.y == 40 && c4.w == 1200 && c4.h == 800);
    core::WindowPlacement tiny = core::clamp_window_placement(centered, 0, 0, 800, 500);
    CHECK(tiny.w == 800 && tiny.h == 500 && tiny.x == 0 && tiny.y == 0);
    // Resolution-adaptive UI scale: 1080p/96 baseline stays 96, larger screens
    // grow with work height, small notebooks clamp down to fit, real monitor
    // scaling is a floor, and invalid dimensions fall back to monitor DPI.
    CHECK(resolve_ui_dpi(96, 1920, 1040, 1180, 820) == 96);
    CHECK(resolve_ui_dpi(96, 2560, 1400, 1180, 820) == 129);
    CHECK(resolve_ui_dpi(96, 3840, 2120, 1180, 820) == 196);
    CHECK(resolve_ui_dpi(144, 3840, 2120, 1180, 820) == 196);
    CHECK(resolve_ui_dpi(240, 3840, 2120, 1180, 820) == 224);
    CHECK(resolve_ui_dpi(96, 1366, 728, 1180, 820) == 76);
    CHECK(resolve_ui_dpi(144, 1920, 1040, 1180, 820) == 108);
    CHECK(resolve_ui_dpi(0, 1920, 1040, 1180, 820) == 96);
    CHECK(resolve_ui_dpi(120, 0, 0, 1180, 820) == 120);

    core::Settings bad_cfg;
    CHECK(!core::settings_parse(L"rules=not-valid-data", bad_cfg));
    CHECK(bad_cfg.rules.empty());
    core::Settings bad_thr;
    CHECK(!core::settings_parse(L"probalance_threshold=5", bad_thr));
    CHECK(bad_thr.probalance_threshold == 70);
    CHECK(core::kProbalanceThresholdMin == 30 && core::kProbalanceThresholdMax == 99);
    core::Settings hi_thr;
    CHECK(core::settings_parse(L"probalance_threshold=99", hi_thr));
    CHECK(hi_thr.probalance_threshold == 99);
    core::Settings too_hi_thr;
    CHECK(!core::settings_parse(L"probalance_threshold=100", too_hi_thr));
    CHECK(too_hi_thr.probalance_threshold == 70);
}

static void test_rule_engine()
{
    core::Snapshot snap;
    core::ProcessInfo app = make_proc(100, 0, L"app.exe");
    app.start_time_ms = 1000;
    app.priority_class = 0x20;
    app.cpu_percent = 10.0;
    core::ProcessInfo hot1 = make_proc(101, 0, L"hot.exe");
    hot1.start_time_ms = 2000;
    hot1.priority_class = 0x20;
    hot1.cpu_percent = 80.0;
    core::ProcessInfo hot2 = make_proc(102, 0, L"hot.exe");
    hot2.start_time_ms = 3000;
    hot2.priority_class = 0x20;
    hot2.cpu_percent = 90.0;
    snap.processes = { app, hot1, hot2 };

    core::Rule r = make_rule(1, L"app.exe");
    r.priority_class = 0x4000;
    r.affinity_mask = 0x3;
    r.efficiency = 1;
    core::RuleEngine eng;
    auto acts = eng.tick(1000, snap, { r });
    CHECK(acts.size() == 3);
    int prio = 0, aff = 0, eco = 0;
    for (const auto& a : acts) {
        if (a.kind == core::RuleActionKind::SetPriority && a.priority_class == 0x4000)
            ++prio;
        if (a.kind == core::RuleActionKind::SetAffinity && a.affinity_mask == 0x3)
            ++aff;
        if (a.kind == core::RuleActionKind::Efficiency && a.efficiency_enable)
            ++eco;
    }
    CHECK(prio == 1 && aff == 1 && eco == 1);
    CHECK(eng.tick(2000, snap, { r }).empty()); // applied once per process instance
    // A reused PID with a new start time gets the rule again.
    snap.processes[0].start_time_ms = 9999;
    CHECK(!eng.tick(3000, snap, { r }).empty());
    // Access denied -> notice once per rule+kind.
    core::RuleAction failed = acts[0];
    eng.on_result(failed, false);
    eng.on_result(failed, false);
    const std::wstring notice = eng.take_notice();
    CHECK(!notice.empty() && contains(notice, L"Access denied"));
    CHECK(eng.take_notice().empty());
    eng.on_result(failed, true); // success adds no notice

    // Watchdog: sustained CPU >= threshold for duration -> one action, cooldown.
    core::Rule wd = make_rule(2, L"hot.exe");
    wd.watchdog_enabled = true;
    wd.cpu_threshold = 70;
    wd.duration_s = 3;
    wd.watchdog_action = core::RuleWatchAction::LowerPriority;
    core::RuleEngine weng;
    CHECK(weng.tick(1000, snap, { wd }).empty()); // starts timers
    CHECK(weng.tick(3500, snap, { wd }).empty());  // < 3 s sustained
    auto wat = weng.tick(4000, snap, { wd });
    CHECK(wat.size() == 2);
    for (const auto& a : wat)
        CHECK(a.kind == core::RuleActionKind::WatchdogLowerPriority && a.priority_class == 0x4000);
    CHECK(weng.tick(5000, snap, { wd }).empty()); // cooldown / not yet sustained again
    CHECK(weng.tick(20000, snap, { wd }).size() == 2); // sustained + cooldown elapsed
    // Dropping below threshold resets the sustain window.
    snap.processes[1].cpu_percent = 10.0;
    snap.processes[2].cpu_percent = 10.0;
    CHECK(weng.tick(21000, snap, { wd }).empty());
    snap.processes[1].cpu_percent = 80.0;
    CHECK(weng.tick(22000, snap, { wd }).empty()); // restart timer
    CHECK(weng.tick(25000, snap, { wd }).empty()); // 3s but cooldown from 20000 not elapsed
    CHECK(weng.tick(36000, snap, { wd }).size() == 1);

    // Watchdog efficiency + SmartTrim action kinds; disabled rules do nothing.
    core::Rule we = make_rule(3, L"hot.exe");
    we.watchdog_enabled = true;
    we.cpu_threshold = 70;
    we.duration_s = 1;
    we.watchdog_action = core::RuleWatchAction::Efficiency;
    core::RuleEngine eeng;
    CHECK(eeng.tick(0, snap, { we }).empty());
    auto eacts = eeng.tick(1000, snap, { we });
    CHECK(eacts.size() >= 1 && eacts[0].kind == core::RuleActionKind::WatchdogEfficiency && eacts[0].efficiency_enable);
    core::Rule ws = make_rule(4, L"app.exe");
    ws.watchdog_enabled = true;
    ws.cpu_threshold = 5;
    ws.duration_s = 1;
    ws.watchdog_action = core::RuleWatchAction::SmartTrim;
    core::RuleEngine seng;
    CHECK(seng.tick(0, snap, { ws }).empty());
    auto sacts = seng.tick(1500, snap, { ws });
    CHECK(sacts.size() == 1 && sacts[0].kind == core::RuleActionKind::WatchdogSmartTrim);
    core::Rule off = make_rule(5, L"hot.exe");
    off.enabled = false;
    off.priority_class = 0x40;
    core::RuleEngine offeng;
    CHECK(offeng.tick(1000, snap, { off }).empty());
}

static void test_probalance()
{
    auto mk = [](uint32_t pid, const wchar_t* name, double cpu, uint32_t prio, uint32_t flags) {
        core::ProcessInfo p = make_proc(pid, 0, name);
        p.cpu_percent = cpu;
        p.priority_class = prio;
        p.flags = flags;
        return p;
    };
    core::Snapshot snap;
    snap.processes = {
        mk(4, L"System", 99.0, 0x20, core::ProcessFlags::Protected),
        mk(500, L"dwm.exe", 95.0, 0x20, core::ProcessFlags::Protected),
        mk(7000, L"LightMusic.exe", 95.0, 0x20, 0),
        mk(7001, L"LightTaskMgr.exe", 95.0, 0x20, 0),
        mk(800, L"self.exe", 95.0, 0x20, 0),
        mk(200, L"fg.exe", 95.0, 0x20, 0),
        mk(300, L"below.exe", 95.0, 0x4000, 0),
        mk(301, L"high.exe", 95.0, 0x80, 0),
        mk(100, L"noisy.exe", 60.0, 0x20, 0),
        mk(101, L"mid.exe", 20.0, 0x20, 0),
        mk(102, L"edge.exe", 15.0, 0x20, 0),
        mk(103, L"calm.exe", 1.0, 0x20, 0),
    };
    core::ProBalanceConfig cfg;
    core::ProBalanceEngine eng;
    auto acts = eng.tick(1000, snap, 90.0, 200, 800, cfg, true);
    CHECK(acts.size() == 2); // capped at max_actions_per_tick
    CHECK(acts[0].kind == core::ProBalanceActionKind::LowerPriority && acts[0].pid == 100 &&
          acts[0].priority_class == 0x4000);
    CHECK(acts[1].pid == 101);
    CHECK(eng.is_restrained(100) && eng.is_restrained(101));
    for (uint32_t pid : { 4u, 500u, 7000u, 7001u, 800u, 200u, 300u, 301u, 103u })
        CHECK(!eng.is_restrained(pid));
    auto list = eng.restrained_list();
    CHECK(list.size() == 2 && list[0].pid == 100 && list[0].original_priority == 0x20);
    // Next tick restrains the next candidate only; already restrained stay.
    auto acts2 = eng.tick(2000, snap, 90.0, 200, 800, cfg, true);
    CHECK(acts2.size() == 1 && acts2[0].pid == 102);
    CHECK(eng.tick(3000, snap, 90.0, 200, 800, cfg, true).empty());
    // System load drops -> all restored to original Normal priority.
    auto restored = eng.tick(4000, snap, 50.0, 200, 800, cfg, true);
    CHECK(restored.size() == 3);
    for (const auto& a : restored) {
        CHECK(a.kind == core::ProBalanceActionKind::RestorePriority && a.priority_class == 0x20);
    }
    CHECK(eng.restrained_list().empty());

    // Process becomes quiet -> only that process restored; disable restores the rest.
    core::ProBalanceEngine eng2;
    eng2.tick(1000, snap, 90.0, 200, 800, cfg, true);
    snap.processes[8].cpu_percent = 1.0; // noisy.exe (pid 100) quiet
    auto r1 = eng2.tick(2000, snap, 90.0, 200, 800, cfg, true);
    bool restored100 = false, restored101 = false, lowered102 = false;
    for (const auto& a : r1) {
        if (a.kind == core::ProBalanceActionKind::RestorePriority && a.pid == 100)
            restored100 = true;
        if (a.kind == core::ProBalanceActionKind::RestorePriority && a.pid == 101)
            restored101 = true;
        if (a.kind == core::ProBalanceActionKind::LowerPriority && a.pid == 102)
            lowered102 = true;
    }
    CHECK(restored100 && !restored101 && lowered102);
    CHECK(!eng2.is_restrained(100) && eng2.is_restrained(101) && eng2.is_restrained(102));
    auto r2 = eng2.tick(3000, snap, 90.0, 200, 800, cfg, false);
    CHECK(r2.size() == 2 && eng2.restrained_list().empty());
    for (const auto& a : r2)
        CHECK(a.kind == core::ProBalanceActionKind::RestorePriority && a.priority_class == 0x20);

    // Exclude restores the process and prevents it from being restrained again.
    snap.processes[8].cpu_percent = 60.0;
    core::ProBalanceEngine eng3;
    eng3.tick(1000, snap, 90.0, 200, 800, cfg, true);
    CHECK(eng3.is_restrained(100));
    auto ex = eng3.exclude(100);
    CHECK(ex.size() == 1 && ex[0].kind == core::ProBalanceActionKind::RestorePriority && ex[0].pid == 100 &&
          ex[0].priority_class == 0x20);
    CHECK(eng3.is_excluded(100) && !eng3.is_restrained(100));
    auto after_ex = eng3.tick(2000, snap, 90.0, 200, 800, cfg, true);
    bool re_lowered = false;
    for (const auto& a : after_ex)
        if (a.pid == 100)
            re_lowered = true;
    CHECK(!re_lowered && !eng3.is_restrained(100));

    // A process that changes its own priority is forgotten without override.
    core::ProBalanceEngine eng4;
    eng4.tick(1000, snap, 90.0, 200, 800, cfg, true);
    CHECK(eng4.is_restrained(100) && eng4.is_restrained(101));
    snap.processes[8].priority_class = 0x80; // app raised itself to High
    auto self_changed = eng4.tick(2000, snap, 90.0, 200, 800, cfg, true);
    bool override100 = false, restore100 = false;
    for (const auto& a : self_changed) {
        if (a.pid == 100 && a.kind == core::ProBalanceActionKind::LowerPriority)
            override100 = true;
        if (a.pid == 100 && a.kind == core::ProBalanceActionKind::RestorePriority)
            restore100 = true;
    }
    CHECK(!override100 && !restore100 && !eng4.is_restrained(100));
    auto all = eng4.restore_all();
    bool has101 = false;
    for (const auto& a : all)
        if (a.pid == 101 && a.kind == core::ProBalanceActionKind::RestorePriority && a.priority_class == 0x20)
            has101 = true;
    CHECK(all.size() == 2 && has101 && eng4.restrained_list().empty());

    CHECK(core::probalance_is_light_name(L"LightCleaner.exe"));
    CHECK(core::probalance_is_light_name(L"lightapo-dev.exe"));
    CHECK(!core::probalance_is_light_name(L"chrome.exe"));
    // Drop on failed action removes restraint without scheduling a restore.
    core::ProBalanceEngine eng5;
    eng5.tick(1000, snap, 90.0, 200, 800, cfg, true);
    eng5.drop(100);
    CHECK(!eng5.is_restrained(100));
}

static void test_process_icons()
{
    using core::ProcessIconFallback;
    using core::WindowIconSource;

    // Fallback selection: service hosts get the gear, everything else the generic tile.
    CHECK(core::icon_fallback_for(L"svchost.exe", L"Service Host: Audio Endpoint Builder") ==
          ProcessIconFallback::Service);
    CHECK(core::icon_fallback_for(L"SVCHOST.EXE", L"") == ProcessIconFallback::Service);
    CHECK(core::icon_fallback_for(L"", L"Service Host: Windows Update") == ProcessIconFallback::Service);
    CHECK(core::icon_fallback_for(L"svchost.exe (1024)", L"Service Host: Network Service") ==
          ProcessIconFallback::Service);
    CHECK(core::icon_fallback_for(L"msedge.exe", L"Microsoft Edge") == ProcessIconFallback::GenericProcess);
    CHECK(core::icon_fallback_for(L"System", L"System") == ProcessIconFallback::GenericProcess);
    CHECK(core::icon_fallback_for(L"dwm.exe", L"Desktop Window Manager") == ProcessIconFallback::GenericProcess);
    CHECK(core::icon_fallback_for(L"warp-svc.exe", L"Cloudflare WARP") == ProcessIconFallback::GenericProcess);
    CHECK(core::icon_fallback_for(L"", L"") == ProcessIconFallback::GenericProcess);

    // Path-keyed cache keys: normalized, deduped across PIDs, name fallback without a path.
    const std::wstring path = L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe";
    const std::wstring key1 = core::icon_cache_key(path, L"msedge.exe");
    const std::wstring key2 = core::icon_cache_key(L"  c:\\program files (x86)\\microsoft\\edge\\application\\MSEDGE.EXE  ",
                                                   L"msedge.exe");
    CHECK(!key1.empty() && key1 == key2);
    CHECK(key1.find(L"msedge.exe") != std::wstring::npos);
    CHECK(core::icon_cache_key(L"\\\\?\\C:\\Windows\\System32\\svchost.exe", L"svchost.exe") ==
          L"c:\\windows\\system32\\svchost.exe");
    CHECK(core::icon_cache_key(L"", L"svchost.exe") == L"name:svchost.exe");
    CHECK(core::icon_cache_key(L"  ", L"  DWM.EXE ") == L"name:dwm.exe");
    CHECK(core::icon_cache_key(L"", L"").empty());
    // Same exe path always keys the same cache entry regardless of display name.
    CHECK(core::icon_cache_key(path, L"Microsoft Edge") == key1);

    // Window icon priority: WM_GETICON big > small > class big > class small > none.
    CHECK(core::pick_window_icon_source(true, true, true, true) == WindowIconSource::WindowBig);
    CHECK(core::pick_window_icon_source(false, true, true, true) == WindowIconSource::WindowSmall);
    CHECK(core::pick_window_icon_source(false, false, true, true) == WindowIconSource::ClassBig);
    CHECK(core::pick_window_icon_source(false, false, false, true) == WindowIconSource::ClassSmall);
    CHECK(core::pick_window_icon_source(false, false, false, false) == WindowIconSource::None);

    // Request cache: one extraction per key, ready/failed states stop retries.
    core::IconRequestCache cache;
    CHECK(!cache.request(L""));
    CHECK(cache.request(key1));
    CHECK(cache.is_pending(key1) && cache.request(key1) == false && cache.size() == 1);
    cache.complete(key1, true);
    CHECK(cache.is_ready(key1) && !cache.is_pending(key1) && !cache.request(key1));
    const std::wstring svc_key = core::icon_cache_key(L"", L"svchost.exe");
    CHECK(cache.request(svc_key));
    cache.complete(svc_key, false);
    CHECK(cache.is_failed(svc_key) && !cache.request(svc_key));
    cache.complete(L"never-requested", true);
    CHECK(cache.size() == 2 && !cache.is_ready(L"never-requested"));
    cache.clear();
    CHECK(cache.size() == 0 && cache.request(key1));
    // Distinct exe paths are distinct entries even with identical exe names.
    const std::wstring other = core::icon_cache_key(L"C:\\Apps\\Other\\msedge.exe", L"msedge.exe");
    CHECK(other != key1 && cache.request(other) && cache.size() == 2);
}

static void test_taskmgr_cli_and_shortcuts()
{
    using core::TaskMgrCliAction;
    CHECK(std::wstring(core::kTaskMgrOnFlag) == L"--taskmgr-on");
    CHECK(std::wstring(core::kTaskMgrOffFlag) == L"--taskmgr-off");
    CHECK(std::wstring(core::kTaskMgrOnShortcutName) == L"LightTaskMgr (ON)");
    CHECK(std::wstring(core::kTaskMgrOffShortcutName) == L"LightTaskMgr (OFF)");

    // CLI parsing: case-insensitive flags, unknown args ignored, last flag wins.
    CHECK(core::parse_taskmgr_cli_action({}) == TaskMgrCliAction::None);
    CHECK(core::parse_taskmgr_cli_action({ L"--minimized", L"--dev" }) == TaskMgrCliAction::None);
    CHECK(core::parse_taskmgr_cli_action({ L"--taskmgr-on" }) == TaskMgrCliAction::Enable);
    CHECK(core::parse_taskmgr_cli_action({ L"--taskmgr-off" }) == TaskMgrCliAction::Disable);
    CHECK(core::parse_taskmgr_cli_action({ L"--TASKMGR-ON" }) == TaskMgrCliAction::Enable);
    CHECK(core::parse_taskmgr_cli_action({ L" --TaskMgr-Off " }) == TaskMgrCliAction::Disable);
    CHECK(core::parse_taskmgr_cli_action({ L"--taskmgr-on", L"--unknown" }) == TaskMgrCliAction::Enable);
    CHECK(core::parse_taskmgr_cli_action({ L"--taskmgr-on", L"--taskmgr-off" }) == TaskMgrCliAction::Disable);
    CHECK(core::parse_taskmgr_cli_action({ L"--taskmgr-off", L"--taskmgr-on" }) == TaskMgrCliAction::Enable);
    CHECK(std::wstring(core::taskmgr_cli_flag(TaskMgrCliAction::Enable)) == L"--taskmgr-on");
    CHECK(std::wstring(core::taskmgr_cli_flag(TaskMgrCliAction::Disable)) == L"--taskmgr-off");

    // Deterministic CLI results and exit codes (idempotent success, conflict failure, DEV block).
    auto en_ok = core::taskmgr_cli_result(TaskMgrCliAction::Enable, true, false, L"already enabled");
    CHECK(en_ok.ok && !en_ok.dev_blocked && en_ok.exit_code == 0 && en_ok.message == L"already enabled");
    auto en_default = core::taskmgr_cli_result(TaskMgrCliAction::Enable, true, false, L"");
    CHECK(en_default.ok && en_default.exit_code == 0 &&
          en_default.message == L"Task Manager opens LightTaskMgr.");
    auto off_ok = core::taskmgr_cli_result(TaskMgrCliAction::Disable, true, false, L"");
    CHECK(off_ok.ok && off_ok.exit_code == 0 &&
          off_ok.message == L"Task Manager still opens Windows Task Manager.");
    auto fail = core::taskmgr_cli_result(TaskMgrCliAction::Enable, false, false, L"Another app owns the entry.");
    CHECK(!fail.ok && fail.exit_code == 1 && fail.message == L"Another app owns the entry.");
    auto fail_default = core::taskmgr_cli_result(TaskMgrCliAction::Disable, false, false, L"");
    CHECK(!fail_default.ok && fail_default.exit_code == 1 && !fail_default.message.empty());
    auto blocked = core::taskmgr_cli_result(TaskMgrCliAction::Enable, true, true, L"");
    CHECK(!blocked.ok && blocked.dev_blocked && blocked.exit_code == 2 &&
          blocked.message.find(L"DEV") != std::wstring::npos);
    auto none = core::taskmgr_cli_result(TaskMgrCliAction::None, true, false, L"x");
    CHECK(!none.ok && none.exit_code == 0 && none.message.empty());

    // Setup shortcut specs: exact names + ON/OFF flags, ON first then OFF.
    const std::vector<core::IntegrationShortcut> sc = core::integration_shortcuts();
    CHECK(sc.size() == 2);
    if (sc.size() == 2) {
        CHECK(sc[0].name == L"LightTaskMgr (ON)" && sc[0].arguments == L"--taskmgr-on" &&
              !sc[0].description.empty());
        CHECK(sc[1].name == L"LightTaskMgr (OFF)" && sc[1].arguments == L"--taskmgr-off" &&
              !sc[1].description.empty());
        CHECK(sc[0].arguments == core::taskmgr_cli_flag(TaskMgrCliAction::Enable));
        CHECK(sc[1].arguments == core::taskmgr_cli_flag(TaskMgrCliAction::Disable));
    }
}

int main()
{
    test_identity_and_dev();
    test_process_model();
    test_process_identity_and_status_sort();
    test_peak_and_cpu_time();
    test_filter();
    test_format();
    test_history();
    test_alerts();
    test_settings();
    test_memory_trim();
    test_caret_blink();
    test_dev_walls();
    test_taskmgr_replace();
    test_update_core();
    test_process_tree();
    test_process_grouping_and_tree();
    test_file_lock_core();
    test_rules_core();
    test_rule_engine();
    test_probalance();
    test_process_icons();
    test_taskmgr_cli_and_shortcuts();
    // Shell package identity helpers: version-exact prefix + external root.
    CHECK(shell_package_name_prefix_for(L"1.3.6") ==
          L"LightTaskMgr.ShellExtension_1.3.6.0_");
    CHECK(shell_package_name_matches_version(
        L"LightTaskMgr.ShellExtension_1.3.6.0_x64__dzx76phksm21m", L"1.3.6"));
    CHECK(!shell_package_name_matches_version(
        L"LightTaskMgr.ShellExtension_1.3.5.0_x64__dzx76phksm21m", L"1.3.6"));
    CHECK(!shell_package_name_matches_version(
        L"LightTaskMgr.ShellExtension_1.3.60.0_x64__x", L"1.3.6"));
    CHECK(!shell_package_name_matches_version(L"Other_1.3.6.0_x64", L"1.3.6"));
    CHECK(shell_package_root_matches(L"C:\\Program Files\\LightTaskMgr\\",
                                     L"c:/program files/lighttaskmgr"));
    CHECK(!shell_package_root_matches(L"C:\\Program Files\\Other",
                                      L"C:\\Program Files\\LightTaskMgr"));
    CHECK(!shell_package_root_matches(L"", L"C:\\Program Files\\LightTaskMgr"));
    test_live_samplers();

    if (g_failures == 0)
        std::printf("TEST_OK %d checks\n", g_checks);
    else
        std::printf("TEST_FAIL %d/%d checks failed\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
