#include "process_tree.h"

#include <algorithm>
#include <cwctype>
#include <functional>
#include <unordered_map>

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

int icompare(const std::wstring& a, const std::wstring& b)
{
    const std::wstring la = lower_copy(a);
    const std::wstring lb = lower_copy(b);
    if (la < lb)
        return -1;
    if (la > lb)
        return 1;
    return 0;
}

template <typename T> int compare_values(const T& a, const T& b)
{
    if (a < b)
        return -1;
    if (b < a)
        return 1;
    return 0;
}

uint32_t priority_rank(uint32_t cls)
{
    switch (cls) {
    case 0x40: return 0;
    case 0x4000: return 1;
    case 0x20: return 2;
    case 0x8000: return 3;
    case 0x80: return 4;
    case 0x100: return 5;
    default: return 2;
    }
}

int compare_process(const ProcessInfo& a, const ProcessInfo& b, ProcessSortKey key)
{
    switch (key) {
    case ProcessSortKey::Name: {
        const std::wstring na = a.display_name.empty() ? a.name : a.display_name;
        const std::wstring nb = b.display_name.empty() ? b.name : b.display_name;
        int c = icompare(na, nb);
        if (c == 0)
            c = icompare(a.name, b.name);
        return c;
    }
    case ProcessSortKey::Pid: return compare_values(a.pid, b.pid);
    case ProcessSortKey::Status:
        return compare_values(status_sort_rank(a.flags), status_sort_rank(b.flags));
    case ProcessSortKey::Cpu: return compare_values(a.cpu_percent, b.cpu_percent);
    case ProcessSortKey::Memory: return compare_values(a.working_set, b.working_set);
    case ProcessSortKey::Disk:
        return compare_values(a.disk_read_bps + a.disk_write_bps, b.disk_read_bps + b.disk_write_bps);
    case ProcessSortKey::Net:
        return compare_values(a.net_sent_bps + a.net_recv_bps, b.net_sent_bps + b.net_recv_bps);
    case ProcessSortKey::Gpu: return compare_values(a.gpu_percent, b.gpu_percent);
    case ProcessSortKey::User: return icompare(a.user, b.user);
    case ProcessSortKey::Threads: return compare_values(a.threads, b.threads);
    case ProcessSortKey::Handles: return compare_values(a.handles, b.handles);
    case ProcessSortKey::Priority: return compare_values(priority_rank(a.priority_class), priority_rank(b.priority_class));
    case ProcessSortKey::Path: return icompare(a.path, b.path);
    case ProcessSortKey::PeakWorkingSet: return compare_values(a.peak_working_set, b.peak_working_set);
    case ProcessSortKey::CpuTime: return compare_values(a.cpu_time_100ns, b.cpu_time_100ns);
    }
    return 0;
}

} // namespace

void rebuild_tree_rows(ProcessTree& tree)
{
    tree.rows.clear();
    tree.rows.reserve(tree.nodes.size());
    std::vector<int> stack;
    stack.reserve(tree.nodes.size());
    // Push roots in reverse so the first root is visited first.
    for (int i = static_cast<int>(tree.nodes.size()) - 1; i >= 0; --i) {
        if (tree.nodes[static_cast<size_t>(i)].parent < 0)
            stack.push_back(i);
    }
    while (!stack.empty()) {
        const int ni = stack.back();
        stack.pop_back();
        const TreeNode& n = tree.nodes[static_cast<size_t>(ni)];
        if (n.keep) {
            int depth = 0;
            for (int p = n.parent; p >= 0; p = tree.nodes[static_cast<size_t>(p)].parent)
                if (tree.nodes[static_cast<size_t>(p)].keep)
                    ++depth; // depth among displayed (kept) ancestors only
            tree.rows.push_back(TreeRow{ ni, depth });
        }
        // Traverse children even when this node is hidden by a filter so
        // matching descendants of non-matching ancestors still appear.
        for (int c = static_cast<int>(n.children.size()) - 1; c >= 0; --c)
            stack.push_back(n.children[static_cast<size_t>(c)]);
    }
}

void build_process_tree(const Snapshot& snap, const std::vector<bool>& matches, ProcessTree& out)
{
    const int n = static_cast<int>(snap.processes.size());
    out.nodes.clear();
    out.rows.clear();
    out.nodes.resize(static_cast<size_t>(n));
    std::unordered_map<uint32_t, int> by_pid;
    by_pid.reserve(static_cast<size_t>(n) * 2 + 1);
    for (int i = 0; i < n; ++i)
        by_pid.emplace(snap.processes[static_cast<size_t>(i)].pid, i);

    // App group membership (from rebuild_groups): app roots form top-level tree
    // roots instead of nesting under the shell/launcher that spawned them.
    std::unordered_map<uint32_t, int> app_group_of_pid;
    for (size_t gi = 0; gi < snap.groups.size(); ++gi) {
        const AppGroup& g = snap.groups[gi];
        if (g.category != ProcessCategory::App)
            continue;
        for (uint32_t pid : g.pids)
            app_group_of_pid.emplace(pid, static_cast<int>(gi));
    }

    for (int i = 0; i < n; ++i) {
        const ProcessInfo& p = snap.processes[static_cast<size_t>(i)];
        TreeNode& node = out.nodes[static_cast<size_t>(i)];
        node.pid = p.pid;
        node.ppid = p.ppid;
        node.process_index = i;
        node.parent = -1;
        node.children.clear();
        node.depth = 0;
        node.subtree_count = 1;
        node.keep = matches.empty() || static_cast<size_t>(i) >= matches.size() || matches[static_cast<size_t>(i)];
        node.has_children = false;
        node.aggregate = Agg{};
        node.aggregate.cpu_percent = p.cpu_percent;
        node.aggregate.mem_bytes = p.working_set;
        node.aggregate.disk_read_bps = p.disk_read_bps;
        node.aggregate.disk_write_bps = p.disk_write_bps;
        node.aggregate.net_sent_bps = p.net_sent_bps;
        node.aggregate.net_recv_bps = p.net_recv_bps;
        node.aggregate.gpu_percent = p.gpu_percent;
        node.aggregate.process_count = 1;
        node.aggregate.thread_count = p.threads;
        node.aggregate.handle_count = p.handles;
        node.aggregate.cpu_time_100ns = p.cpu_time_100ns;
        node.aggregate.peak_working_set = p.peak_working_set;
        node.status_flags = p.flags;
        node.net_known = p.net_known;
        const auto it = by_pid.find(p.ppid);
        if (it != by_pid.end() && it->second != i &&
            valid_process_parent(p, snap.processes[static_cast<size_t>(it->second)])) {
            bool link = true;
            const auto cg = app_group_of_pid.find(p.pid);
            if (cg != app_group_of_pid.end()) {
                const auto pg = app_group_of_pid.find(p.ppid);
                if (pg == app_group_of_pid.end() || pg->second != cg->second)
                    link = false; // app root / cross-app child -> top-level tree root
            }
            if (link)
                node.parent = it->second;
        }
    }

    // Break parent cycles so traversal is always a forest.
    for (int i = 0; i < n; ++i) {
        int cur = i;
        bool cycle = false;
        for (int step = 0; step <= n; ++step) {
            const int parent = out.nodes[static_cast<size_t>(cur)].parent;
            if (parent < 0) {
                cur = -1;
                break;
            }
            cur = parent;
            if (cur == i) {
                cycle = true;
                break;
            }
        }
        if (cycle)
            out.nodes[static_cast<size_t>(i)].parent = -1;
    }

    for (int i = 0; i < n; ++i) {
        const int parent = out.nodes[static_cast<size_t>(i)].parent;
        if (parent >= 0)
            out.nodes[static_cast<size_t>(parent)].children.push_back(i);
    }

    // Iterative pre-order gives parent-before-child order; reverse pass
    // aggregates children into parents in O(n).
    std::vector<int> order;
    order.reserve(static_cast<size_t>(n));
    std::vector<int> stack;
    stack.reserve(static_cast<size_t>(n));
    for (int i = n - 1; i >= 0; --i) {
        if (out.nodes[static_cast<size_t>(i)].parent < 0)
            stack.push_back(i);
    }
    while (!stack.empty()) {
        const int ni = stack.back();
        stack.pop_back();
        order.push_back(ni);
        TreeNode& node = out.nodes[static_cast<size_t>(ni)];
        node.has_children = !node.children.empty();
        for (int c = static_cast<int>(node.children.size()) - 1; c >= 0; --c) {
            const int ci = node.children[static_cast<size_t>(c)];
            out.nodes[static_cast<size_t>(ci)].depth = node.depth + 1;
            stack.push_back(ci);
        }
    }
    for (int k = static_cast<int>(order.size()) - 1; k >= 0; --k) {
        const int ni = order[static_cast<size_t>(k)];
        TreeNode& node = out.nodes[static_cast<size_t>(ni)];
        const int parent = node.parent;
        if (parent < 0)
            continue;
        TreeNode& par = out.nodes[static_cast<size_t>(parent)];
        par.aggregate.cpu_percent += node.aggregate.cpu_percent;
        par.aggregate.mem_bytes += node.aggregate.mem_bytes;
        par.aggregate.disk_read_bps += node.aggregate.disk_read_bps;
        par.aggregate.disk_write_bps += node.aggregate.disk_write_bps;
        par.aggregate.net_sent_bps += node.aggregate.net_sent_bps;
        par.aggregate.net_recv_bps += node.aggregate.net_recv_bps;
        par.aggregate.gpu_percent += node.aggregate.gpu_percent;
        par.aggregate.process_count += node.aggregate.process_count;
        par.aggregate.thread_count += node.aggregate.thread_count;
        par.aggregate.handle_count += node.aggregate.handle_count;
        par.aggregate.cpu_time_100ns += node.aggregate.cpu_time_100ns;
        par.aggregate.peak_working_set = std::max(par.aggregate.peak_working_set, node.aggregate.peak_working_set);
        par.status_flags |= node.status_flags;
        par.net_known = par.net_known || node.net_known;
        // Filter context: keep a non-matching ancestor only when it is the
        // same App group as the matching node (app root/helper hierarchy).
        // Unrelated shell/system parents are not kept under a filter. Without
        // grouping info (bare snapshot) fall back to keeping all ancestors.
        if (node.keep) {
            if (app_group_of_pid.empty()) {
                par.keep = true;
            } else {
                const auto cg = app_group_of_pid.find(node.pid);
                if (cg != app_group_of_pid.end()) {
                    const auto pg = app_group_of_pid.find(par.pid);
                    if (pg != app_group_of_pid.end() && pg->second == cg->second)
                        par.keep = true;
                }
            }
        }
        par.subtree_count += node.subtree_count;
    }
    rebuild_tree_rows(out);
}

void sort_process_tree(ProcessTree& tree, const Snapshot& snap, ProcessSortKey key, bool desc)
{
    auto less = [&](int a, int b) {
        const ProcessInfo& pa = snap.processes[static_cast<size_t>(tree.nodes[static_cast<size_t>(a)].process_index)];
        const ProcessInfo& pb = snap.processes[static_cast<size_t>(tree.nodes[static_cast<size_t>(b)].process_index)];
        const int c = compare_process(pa, pb, key);
        if (c != 0)
            return desc ? c > 0 : c < 0;
        return pa.pid < pb.pid;
    };
    std::vector<int> roots;
    roots.reserve(tree.nodes.size());
    for (int i = 0; i < static_cast<int>(tree.nodes.size()); ++i) {
        if (tree.nodes[static_cast<size_t>(i)].parent < 0)
            roots.push_back(i);
    }
    std::sort(roots.begin(), roots.end(), less);
    for (TreeNode& node : tree.nodes) {
        if (node.children.size() > 1)
            std::sort(node.children.begin(), node.children.end(), less);
    }
    // Rebuild the root order by relinking root siblings is not stored; rows are
    // produced directly from the sorted root list below.
    tree.rows.clear();
    tree.rows.reserve(tree.nodes.size());
    std::vector<int> stack;
    stack.reserve(tree.nodes.size());
    for (int i = static_cast<int>(roots.size()) - 1; i >= 0; --i)
        stack.push_back(roots[static_cast<size_t>(i)]);
    while (!stack.empty()) {
        const int ni = stack.back();
        stack.pop_back();
        const TreeNode& n = tree.nodes[static_cast<size_t>(ni)];
        if (n.keep) {
            int depth = 0;
            for (int p = n.parent; p >= 0; p = tree.nodes[static_cast<size_t>(p)].parent)
                if (tree.nodes[static_cast<size_t>(p)].keep)
                    ++depth;
            tree.rows.push_back(TreeRow{ ni, depth });
        }
        for (int c = static_cast<int>(n.children.size()) - 1; c >= 0; --c)
            stack.push_back(n.children[static_cast<size_t>(c)]);
    }
}

int process_tree_count(const Snapshot& snap, uint32_t root_pid)
{
    if (root_pid == 0)
        return 0;
    std::unordered_map<uint32_t, std::vector<uint32_t>> children;
    std::unordered_map<uint32_t, const ProcessInfo*> by_pid;
    for (const ProcessInfo& p : snap.processes)
        by_pid.emplace(p.pid, &p);
    bool root_found = false;
    for (const ProcessInfo& p : snap.processes) {
        if (p.pid == root_pid)
            root_found = true;
        if (p.ppid == 0 || p.ppid == p.pid)
            continue;
        const auto pit = by_pid.find(p.ppid);
        if (pit != by_pid.end() && pit->second != &p && valid_process_parent(p, *pit->second))
            children[p.ppid].push_back(p.pid);
    }
    if (!root_found)
        return 0;
    std::vector<uint32_t> queue;
    queue.push_back(root_pid);
    for (size_t i = 0; i < queue.size(); ++i) {
        const auto it = children.find(queue[i]);
        if (it == children.end())
            continue;
        for (uint32_t c : it->second) {
            if (c == root_pid)
                continue;
            if (std::find(queue.begin(), queue.end(), c) != queue.end())
                continue;
            queue.push_back(c);
        }
    }
    return static_cast<int>(queue.size());
}

} // namespace core
