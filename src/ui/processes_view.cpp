#include "main_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <unordered_set>
#include <vector>

#include "../core/filter.h"
#include "../core/format.h"
#include "../core/icon_cache.h"
#include "../platform/process_actions.h"
#include "../platform/process_icons.h"
#include "../platform/storage.h"
#include "column_layout.h"
#include "file_dialog.h"
#include "process_icon_paint.h"

namespace {

const wchar_t* const kProcsCatNames[3] = { L"Apps", L"Background processes", L"Windows processes" };

// Processes table column model (9 slots, index = stable column id).
// Name (0) is always visible and fills the leftover width; columns 2..8 are
// numeric, right-aligned with fixed logical widths (overridable per column).
// Slot 1 is the retired Status column: its id stays reserved so old persisted
// masks/orders/widths keep mapping to the same columns; it is never visible.
constexpr int kProcsColCount = 9;
constexpr int kProcsStatusCol = 1; // retired; mask bit must stay clear
const wchar_t* const kProcsHeaders[kProcsColCount] = {
    L"NAME", L"", L"CPU", L"MEMORY", L"DISK", L"NETWORK", L"GPU", L"PEAK USAGE", L"CPU TIME"
};
const wchar_t* const kProcsMenuLabels[kProcsColCount] = {
    L"Name", L"", L"CPU", L"Memory", L"Disk", L"Network", L"GPU", L"Peak usage", L"CPU time"
};
const int kProcsDefaultWidths[kProcsColCount] = { 0, 0, 64, 104, 84, 76, 58, 92, 84 };
// Generous minimums: every column can be shrunk well below its default.
const int kProcsMinWidths[kProcsColCount] = { 76, 44, 30, 44, 36, 44, 30, 44, 44 };
// Name + CPU..GPU + Peak usage + CPU time (Status slot 1 stays clear).
const uint32_t kProcsDefaultMask = 0x1FDu;
const core::ProcessSortKey kProcsSortKeys[kProcsColCount] = {
    core::ProcessSortKey::Name,        core::ProcessSortKey::Status, core::ProcessSortKey::Cpu,
    core::ProcessSortKey::Memory,      core::ProcessSortKey::Disk,   core::ProcessSortKey::Net,
    core::ProcessSortKey::Gpu,         core::ProcessSortKey::PeakWorkingSet,
    core::ProcessSortKey::CpuTime
};

uint32_t procs_sanitize_mask(uint32_t mask)
{
    // Status slot can never come back from persisted settings.
    mask &= ~(1u << kProcsStatusCol);
    mask &= 0x1FFu;
    if (mask == 0)
        return kProcsDefaultMask;
    return mask | 1u;
}

int procs_col_min_px(const MainWindow& w, int col)
{
    return w.s(kProcsMinWidths[col]);
}

// Shared row name geometry (chevron, 16 px icon, name text): single source of
// truth for paint, chevron hit-testing and column auto-fit.
struct ProcsNameLayout {
    RECT chevron_glyph{};
    RECT chevron_hit{};
    RECT icon{};
    int text_left = 0;
    bool has_chevron = false;
};

ProcsNameLayout procs_name_layout(const MainWindow& w, int col_left, int y, int row_h, bool tree_row,
                                  int depth, bool has_chevron, bool child_row)
{
    ProcsNameLayout l;
    l.has_chevron = has_chevron;
    const int icon_sz = w.s(16);
    int x = 0;
    if (tree_row) {
        const int indent = col_left + w.s(12) + w.s(18) * std::max(0, depth);
        if (has_chevron) {
            l.chevron_glyph = RECT{ indent, y, indent + w.s(18), y + row_h };
            l.chevron_hit = RECT{ indent, y, indent + w.s(22), y + row_h };
        }
        x = indent + (has_chevron ? w.s(20) : w.s(4));
    } else if (child_row) {
        x = col_left + w.s(8) + w.s(20);
    } else {
        const int base = col_left + w.s(8);
        if (has_chevron) {
            l.chevron_glyph = RECT{ base, y, base + w.s(16), y + row_h };
            l.chevron_hit = RECT{ col_left + w.s(4), y, col_left + w.s(28), y + row_h };
        }
        x = base + (has_chevron ? w.s(20) : 0);
    }
    l.icon = RECT{ x, y + (row_h - icon_sz) / 2, x + icon_sz, y + (row_h - icon_sz) / 2 + icon_sz };
    l.text_left = l.icon.right + w.s(8);
    return l;
}

struct ProcsIconInfo {
    std::wstring key;
    std::wstring path;
    uintptr_t window = 0;
    core::ProcessIconFallback fallback = core::ProcessIconFallback::GenericProcess;
};

uintptr_t procs_window_for_pid(const core::Snapshot& snap, uint32_t pid)
{
    for (const core::WindowInfo& wi : snap.windows) {
        if (wi.pid == pid && wi.hwnd != 0)
            return wi.hwnd;
    }
    return 0;
}

ProcsIconInfo procs_icon_for_process(const core::Snapshot& snap, const core::ProcessInfo& p)
{
    ProcsIconInfo info;
    info.key = core::icon_cache_key(p.path, p.name);
    info.path = p.path;
    info.fallback = core::icon_fallback_for(p.name, p.display_name);
    info.window = procs_window_for_pid(snap, p.pid);
    return info;
}

ProcsIconInfo procs_icon_for_group(const core::Snapshot& snap, const core::AppGroup& g)
{
    ProcsIconInfo info;
    const core::ProcessInfo* main_p = core::find_process(snap, g.main_pid);
    if (!main_p) {
        for (uint32_t pid : g.pids) {
            if (const core::ProcessInfo* q = core::find_process(snap, pid)) {
                main_p = q;
                break;
            }
        }
    }
    if (main_p) {
        info.key = core::icon_cache_key(main_p->path, main_p->name);
        info.path = main_p->path;
        info.fallback = core::icon_fallback_for(main_p->name, main_p->display_name);
    } else {
        info.key = core::icon_cache_key(L"", g.name);
        info.fallback = core::icon_fallback_for(g.name, g.display_name);
    }
    // Main/first child window icon wins so packaged/Chromium/UWP windows resolve.
    for (uint32_t pid : g.pids) {
        const uintptr_t h = procs_window_for_pid(snap, pid);
        if (h != 0) {
            info.window = h;
            break;
        }
    }
    return info;
}

void procs_sync_settings(MainWindow& w, const ProcessesViewState& st)
{
    w.settings().process_col_mask = procs_sanitize_mask(st.col_mask);
    for (int i = 0; i < kProcsColCount; ++i) {
        w.settings().process_col_widths[i] = st.col_widths[i];
        w.settings().process_col_order[i] = st.col_order[i];
    }
}

void procs_build(MainWindow& w, ProcessesViewState& st);
void procs_sync_tree_settings(MainWindow& w, const ProcessesViewState& st);
bool procs_group_has_children(const core::AppGroup& g);

void procs_reset_columns(MainWindow& w, ProcessesViewState& st)
{
    st.col_mask = kProcsDefaultMask;
    for (int i = 0; i < kProcsColCount; ++i) {
        st.col_widths[i] = 0;
        st.col_order[i] = i;
    }
    st.widths_custom = false;
    st.drag_resize = false;
    st.drag_divider = -1;
    st.hover_divider = -1;
    st.cursor_sizewe = false;
    st.reorder_press_col = -1;
    st.reorder_drag_col = -1;
    st.pending_sort_col = -1;
    procs_sync_settings(w, st);
    w.persist_settings();
    procs_build(w, st);
}

// Materialize the responsive default layout into explicit logical widths so a
// drag can move one boundary freely (ListView-style flow layout: resizing a
// column only changes that column, columns after it shift, free space stays at
// the right; columns past the content edge are clipped at the scrollbar gutter).
void procs_materialize_widths(MainWindow& w, ProcessesViewState& st)
{
    if (st.widths_custom)
        return;
    procs_build(w, st);
    for (int i = 0; i < kProcsColCount; ++i) {
        if ((st.col_mask & (1u << i)) == 0)
            continue;
        const int px = static_cast<int>(st.col_rects[i].right - st.col_rects[i].left);
        st.col_widths[i] = std::max(kProcsMinWidths[i], collayout::px_to_logical(px, w.dpi()));
    }
    st.widths_custom = true;
}

// Pixel layout for the Processes header/columns (flow left-to-right in
// st.col_order). Single source of truth for paint, sort hit-test, divider
// hover/drag, reordering and auto-fit.
void procs_layout(MainWindow& w, ProcessesViewState& st)
{
    for (int i = 0; i < kProcsColCount; ++i)
        st.col_rects[i] = RECT{ 0, 0, 0, 0 };
    st.divider_count = 0;
    st.visible_count = 0;
    const int content_left = st.card.left + w.s(16);
    const int content_right = st.track.left - w.s(10);
    const int htop = st.header_row.top;
    const int hbot = st.header_row.bottom;
    const int total_w = std::max(0, content_right - content_left);
    for (int k = 0; k < kProcsColCount; ++k) {
        const int id = st.col_order[k];
        if (id >= 0 && id < kProcsColCount && (st.col_mask & (1u << id)) != 0)
            st.visible_order[st.visible_count++] = id;
    }
    if (st.visible_count == 0) {
        st.visible_order[st.visible_count++] = 0;
        st.col_mask |= 1u;
    }
    int widths_px[kProcsColCount] = {};
    if (!st.widths_custom) {
        int fixed_sum = 0;
        for (int k = 0; k < st.visible_count; ++k) {
            const int col = st.visible_order[k];
            if (col == 0)
                continue;
            const int px = w.s(kProcsDefaultWidths[col]);
            widths_px[col] = px;
            fixed_sum += px;
        }
        widths_px[0] = std::max(w.s(kProcsMinWidths[0]), total_w - fixed_sum);
        for (int k = 0; k < st.visible_count; ++k) {
            const int col = st.visible_order[k];
            if (col != 0)
                widths_px[col] = std::max(w.s(kProcsMinWidths[col]), widths_px[col]);
        }
    } else {
        for (int k = 0; k < st.visible_count; ++k) {
            const int col = st.visible_order[k];
            int logical = st.col_widths[col] > 0
                              ? st.col_widths[col]
                              : (col == 0 ? kProcsMinWidths[0] : kProcsDefaultWidths[col]);
            logical = std::max(kProcsMinWidths[col], std::min(collayout::kMaxWidthLogical, logical));
            widths_px[col] = w.s(logical);
        }
    }
    int cx = content_left;
    for (int k = 0; k < st.visible_count; ++k) {
        const int col = st.visible_order[k];
        st.col_rects[col] = RECT{ cx, htop, cx + widths_px[col], hbot };
        cx += widths_px[col];
        st.divider_x[k] = static_cast<int>(st.col_rects[col].right);
        st.divider_col[k] = col;
    }
    st.divider_count = st.visible_count;
    if (st.hover_divider >= st.divider_count)
        st.hover_divider = -1;
    (void)content_right;
}

struct ProcsSel {
    bool valid = false;
    uint32_t pid = 0;
    uint64_t start_time_ms = 0;
    std::wstring name;
    std::wstring path;
    bool is_protected = false;
    bool suspended = false;
    bool efficient = false;
    core::ProcessIdentity identity() const { return core::ProcessIdentity{ pid, start_time_ms }; }
};

struct ProcsCell {
    std::wstring text;
    double pct = 0.0;
    bool known = true;
};

COLORREF procs_heat_color(const Theme& t, int col)
{
    switch (col) {
    case 2: return t.accent;                         // CPU
    case 3: return t.accent;                         // Memory
    case 4: return t.good;                           // Disk
    case 5: return t.warn;                           // Network
    case 6: return blend_color(t.accent, t.bad, 0.5); // GPU
    case 7: return t.accent;                         // Peak usage
    default: return t.accent;
    }
}

COLORREF procs_warn_fg(const Theme& t) { return t.dark ? t.warn : blend_color(t.warn, t.text, 0.42); }

std::wstring procs_alert_text(const core::Alert& a)
{
    const std::wstring name = a.name.empty() ? (L"PID " + std::to_wstring(a.pid)) : a.name;
    if (a.kind == core::AlertKind::Cpu) {
        return name + L" \u2014 high CPU " + core::format_percent(a.value, 0) + L" (> " +
               core::format_percent(a.threshold, 0) + L" for 10 s)";
    }
    return name + L" \u2014 high memory " + core::format_bytes(static_cast<uint64_t>(a.value < 0 ? 0 : a.value)) +
           L" (> " + core::format_bytes(static_cast<uint64_t>(a.threshold < 0 ? 0 : a.threshold)) + L" for 10 s)";
}

bool procs_net_known(const core::Snapshot& snap, const core::AppGroup& g)
{
    for (uint32_t pid : g.pids) {
        const core::ProcessInfo* p = core::find_process(snap, pid);
        if (p && p->net_known)
            return true;
    }
    return false;
}

double procs_mem_pct(const MainWindow& w, uint64_t bytes)
{
    const uint64_t total = w.perf().mem_total;
    if (total == 0 || bytes == 0)
        return 0.0;
    return static_cast<double>(bytes) * 100.0 / static_cast<double>(total);
}

double procs_rate_pct(uint64_t bytes_per_sec)
{
    const double full = 100.0 * 1024.0 * 1024.0; // 100 MB/s full heat
    return std::min(100.0, static_cast<double>(bytes_per_sec) * 100.0 / full);
}

double procs_net_pct(uint64_t bytes_per_sec)
{
    return std::min(100.0, static_cast<double>(bytes_per_sec) * 8.0 / 1e6); // 100 Mbps full heat
}

ProcsCell procs_group_cell(const MainWindow& w, const core::AppGroup& g, bool net_known, int col)
{
    ProcsCell out;
    const core::Agg& a = g.aggregate;
    switch (col) {
    case 2:
        out.text = core::format_cpu_percent(a.cpu_percent);
        out.pct = a.cpu_percent;
        break;
    case 3:
        out.text = core::format_bytes(a.mem_bytes);
        out.pct = procs_mem_pct(w, a.mem_bytes);
        break;
    case 4: {
        const uint64_t rate = a.disk_read_bps + a.disk_write_bps;
        out.text = core::format_disk_rate(rate);
        out.pct = procs_rate_pct(rate);
        break;
    }
    case 5:
        if (!net_known) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            const uint64_t rate = a.net_sent_bps + a.net_recv_bps;
            out.text = core::format_net_rate(rate);
            out.pct = procs_net_pct(rate);
        }
        break;
    case 6:
        out.text = core::format_percent(a.gpu_percent, 0);
        out.pct = a.gpu_percent;
        break;
    case 7:
        if (a.peak_working_set == 0) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            out.text = core::format_bytes(a.peak_working_set);
            out.pct = procs_mem_pct(w, a.peak_working_set);
        }
        break;
    case 8:
        out.text = core::format_cpu_time(a.cpu_time_100ns);
        break;
    default:
        break;
    }
    return out;
}

ProcsCell procs_proc_cell(const MainWindow& w, const core::ProcessInfo& p, int col)
{
    ProcsCell out;
    switch (col) {
    case 2:
        out.text = core::format_cpu_percent(p.cpu_percent);
        out.pct = p.cpu_percent;
        break;
    case 3:
        out.text = core::format_bytes(p.working_set);
        out.pct = procs_mem_pct(w, p.working_set);
        break;
    case 4: {
        const uint64_t rate = p.disk_read_bps + p.disk_write_bps;
        out.text = core::format_disk_rate(rate);
        out.pct = procs_rate_pct(rate);
        break;
    }
    case 5:
        if (!p.net_known) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            const uint64_t rate = p.net_sent_bps + p.net_recv_bps;
            out.text = core::format_net_rate(rate);
            out.pct = procs_net_pct(rate);
        }
        break;
    case 6:
        out.text = core::format_percent(p.gpu_percent, 0);
        out.pct = p.gpu_percent;
        break;
    case 7:
        if (p.peak_working_set == 0) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            out.text = core::format_bytes(p.peak_working_set);
            out.pct = procs_mem_pct(w, p.peak_working_set);
        }
        break;
    case 8:
        out.text = core::format_cpu_time(p.cpu_time_100ns);
        break;
    default:
        break;
    }
    return out;
}

bool procs_filter_active(const MainWindow& w)
{
    return !parse_filter(w.search_text()).empty();
}

bool procs_node_expandable(const ProcessesViewState& st, const core::TreeNode& node)
{
    if (!node.keep || !node.has_children)
        return false;
    for (int c : node.children) {
        if (c >= 0 && c < static_cast<int>(st.tree.nodes.size()) && st.tree.nodes[static_cast<size_t>(c)].keep)
            return true;
    }
    return false;
}

bool procs_tree_expanded_state(const ProcessesViewState& st, uint32_t pid, bool filtering)
{
    if (!filtering)
        return st.tree_expanded.count(pid) != 0;
    if (st.tree_filter_collapsed.count(pid) != 0)
        return false;
    return st.tree_expanded.count(pid) != 0 || st.tree_filter_expanded.count(pid) != 0;
}

bool procs_tree_effective_expanded(const MainWindow& w, const ProcessesViewState& st, uint32_t pid)
{
    return procs_tree_expanded_state(st, pid, procs_filter_active(w));
}

ProcsCell procs_tree_cell(const MainWindow& w, const core::TreeNode& node, int col)
{
    ProcsCell out;
    const core::Agg& a = node.aggregate;
    switch (col) {
    case 2:
        out.text = core::format_cpu_percent(a.cpu_percent);
        out.pct = a.cpu_percent;
        break;
    case 3:
        out.text = core::format_bytes(a.mem_bytes);
        out.pct = procs_mem_pct(w, a.mem_bytes);
        break;
    case 4: {
        const uint64_t rate = a.disk_read_bps + a.disk_write_bps;
        out.text = core::format_disk_rate(rate);
        out.pct = procs_rate_pct(rate);
        break;
    }
    case 5:
        if (!node.net_known) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            const uint64_t rate = a.net_sent_bps + a.net_recv_bps;
            out.text = core::format_net_rate(rate);
            out.pct = procs_net_pct(rate);
        }
        break;
    case 6:
        out.text = core::format_percent(a.gpu_percent, 0);
        out.pct = a.gpu_percent;
        break;
    case 7:
        if (a.peak_working_set == 0) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            out.text = core::format_bytes(a.peak_working_set);
            out.pct = procs_mem_pct(w, a.peak_working_set);
        }
        break;
    case 8:
        out.text = core::format_cpu_time(a.cpu_time_100ns);
        break;
    default:
        break;
    }
    return out;
}

uint32_t procs_row_pid(const ProcessesViewState& st, const ProcessesViewState::Row& row)
{
    if (row.kind == 1 && row.group_index >= 0 &&
        row.group_index < static_cast<int>(st.display_groups.size()))
        return st.display_groups[static_cast<size_t>(row.group_index)].main_pid;
    if (row.kind == 2 || row.kind == 3)
        return row.pid;
    return 0;
}

bool procs_pid_selected(const ProcessesViewState& st, uint32_t pid)
{
    if (pid == 0)
        return false;
    if (!st.selected_pids.empty())
        return st.selected_pids.count(pid) != 0;
    if (!st.selected_group.empty()) {
        for (const core::AppGroup& g : st.display_groups) {
            if (g.name == st.selected_group)
                return g.main_pid == pid;
        }
    }
    return st.selected_pid != 0 && st.selected_pid == pid;
}

void procs_sync_primary(MainWindow& w, ProcessesViewState& st, int prefer_row);

void procs_record_selected_identity(MainWindow& w, ProcessesViewState& st, uint32_t pid)
{
    if (pid == 0) {
        st.selected_starts.erase(pid);
        return;
    }
    const core::ProcessInfo* p = core::find_process(w.snapshot(), pid);
    if (!p) {
        st.selected_starts.erase(pid);
        return;
    }
    st.selected_starts[pid] = p->start_time_ms;
}

// The selection identifies exactly one App group row (not a multi-selection).
const core::AppGroup* procs_selected_group(const ProcessesViewState& st)
{
    if (st.selected_group.empty() || st.selected_pids.size() > 1)
        return nullptr;
    for (const core::AppGroup& g : st.display_groups) {
        if (g.name == st.selected_group)
            return &g;
    }
    return nullptr;
}

void procs_reconcile_selection(MainWindow& w, ProcessesViewState& st)
{
    const core::Snapshot& snap = w.snapshot();
    std::unordered_set<uint32_t> visible;
    visible.reserve(st.rows.size());
    for (const ProcessesViewState::Row& row : st.rows) {
        if (row.kind == 0)
            continue;
        const uint32_t pid = procs_row_pid(st, row);
        if (pid != 0)
            visible.insert(pid);
    }
    for (auto it = st.selected_pids.begin(); it != st.selected_pids.end();) {
        const uint32_t pid = *it;
        const core::ProcessInfo* p = core::find_process(snap, pid);
        bool keep = p != nullptr;
        if (keep) {
            auto sit = st.selected_starts.find(pid);
            if (sit == st.selected_starts.end()) {
                // Legacy/fixture selections without a recorded start: bind to
                // the current process once; later reuse is rejected by identity.
                st.selected_starts[pid] = p->start_time_ms;
            } else if (sit->second != p->start_time_ms) {
                keep = false; // PID was reused by a different process
            }
            if (keep && visible.count(pid) == 0)
                keep = false; // hidden by filter/collapse: never actionable
        }
        if (!keep) {
            st.selected_starts.erase(pid);
            it = st.selected_pids.erase(it);
        } else {
            ++it;
        }
    }
    if (st.selected_pids.empty()) {
        st.selected_starts.clear();
        st.selected_pid = 0;
        st.selected_group.clear();
        st.sel_anchor_row = -1;
        return;
    }
    // Re-derive the primary row/group from the live visible selection.
    procs_sync_primary(w, st, -1);
}

void procs_sync_primary(MainWindow& w, ProcessesViewState& st, int prefer_row)
{
    if (st.selected_pids.empty()) {
        st.selected_pid = 0;
        st.selected_group.clear();
        return;
    }
    auto apply_row = [&](const ProcessesViewState::Row& row) {
        const uint32_t pid = procs_row_pid(st, row);
        if (row.kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
            st.selected_group = g.name;
            st.selected_pid = pid;
        } else {
            st.selected_group.clear();
            st.selected_pid = pid;
        }
    };
    if (prefer_row >= 0 && prefer_row < static_cast<int>(st.rows.size()) &&
        st.rows[static_cast<size_t>(prefer_row)].kind != 0 &&
        st.selected_pids.count(procs_row_pid(st, st.rows[static_cast<size_t>(prefer_row)])) != 0) {
        apply_row(st.rows[static_cast<size_t>(prefer_row)]);
        return;
    }
    for (const ProcessesViewState::Row& row : st.rows) {
        if (row.kind == 0)
            continue;
        if (st.selected_pids.count(procs_row_pid(st, row)) != 0) {
            apply_row(row);
            return;
        }
    }
    // Selection is not visible in the current rows (e.g. filtered out): keep PID.
    if (st.selected_pid == 0 || st.selected_pids.count(st.selected_pid) == 0) {
        st.selected_pid = *st.selected_pids.begin();
        st.selected_group.clear();
    }
    (void)w;
}

void procs_clear_selection(ProcessesViewState& st)
{
    st.selected_pids.clear();
    st.selected_starts.clear();
    st.selected_pid = 0;
    st.selected_group.clear();
    st.sel_anchor_row = -1;
}

void procs_toggle_tree_expand(MainWindow& w, ProcessesViewState& st, uint32_t pid)
{
    const bool filtering = procs_filter_active(w);
    const bool was_expanded = procs_tree_expanded_state(st, pid, filtering);
    bool persistent_changed = false;
    if (was_expanded) {
        if (filtering) {
            st.tree_filter_expanded.erase(pid);
            st.tree_filter_collapsed.insert(pid);
        }
        if (st.tree_expanded.erase(pid) != 0)
            persistent_changed = true;
    } else {
        if (filtering) {
            st.tree_filter_collapsed.erase(pid);
            st.tree_filter_expanded.erase(pid);
        }
        if (st.tree_expanded.insert(pid).second)
            persistent_changed = true;
    }
    st.tree_expand_initialized = true;
    ++st.expand_version;
    if (persistent_changed) {
        w.settings().process_tree_expand_set = true;
        procs_sync_tree_settings(w, st);
        w.persist_settings();
    }
}

void procs_draw_cell(Canvas& c, const Theme& th, const UiFont& font, RECT cell, int y, int h, int col,
                     const ProcsCell& v, COLORREF row_base)
{
    if (v.known && v.pct > 0.3) {
        const double max_a = th.dark ? 0.35 : 0.30;
        const double pct = std::max(0.0, std::min(100.0, v.pct));
        // Blend the heat over the actual row surface (card, hover or selected row)
        // so hovering never paints a light box behind the value.
        const COLORREF heat = blend_color(row_base, procs_heat_color(th, col), pct / 100.0 * max_a);
        c.round_fill(cell.left + c.s(2), y + c.s(4), cell.right - c.s(2), y + h - c.s(4), c.s(3), heat);
    }
    c.text(font, v.text, RECT{ cell.left + c.s(4), y, cell.right - c.s(8), y + h },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           v.known ? th.text : th.text2);
}

void procs_sync_tree_settings(MainWindow& w, const ProcessesViewState& st)
{
    w.settings().process_tree_mode = st.tree_mode;
    std::vector<uint32_t> pids(st.tree_expanded.begin(), st.tree_expanded.end());
    std::sort(pids.begin(), pids.end());
    std::wstring out;
    for (size_t i = 0; i < pids.size(); ++i) {
        if (i > 0)
            out.push_back(L',');
        out += std::to_wstring(pids[i]);
    }
    w.settings().process_tree_expanded = out;
}

void procs_parse_expanded(const std::wstring& text, std::unordered_set<uint32_t>& out)
{
    out.clear();
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t comma = text.find(L',', pos);
        if (comma == std::wstring::npos)
            comma = text.size();
        const std::wstring token = text.substr(pos, comma - pos);
        if (!token.empty()) {
            wchar_t* end = nullptr;
            const unsigned long v = std::wcstoul(token.c_str(), &end, 10);
            if (end && *end == L'\0' && v != 0)
                out.insert(static_cast<uint32_t>(v));
        }
        if (comma == text.size())
            break;
        pos = comma + 1;
    }
}

void procs_build_model(MainWindow& w, ProcessesViewState& st)
{
    const RECT area = w.layout().page_area;
    const core::Snapshot& snap = w.snapshot();
    const ProcessFilter filter = parse_filter(w.search_text());
    const bool filtering = !filter.empty();
    const bool search_changed = st.model_search != w.search_text();
    const int row_h = w.s(34);
    st.display_groups.clear();
    st.category_counts[0] = st.category_counts[1] = st.category_counts[2] = 0;
    st.rows.clear();
    st.expandable_count = 0;
    st.expanded_count = 0;
    int ry = 0;

    // Prune expansion state/stale selections to the live snapshot so dead PIDs
    // never grow settings or leak expansion to a later reused PID.
    {
        std::unordered_set<uint32_t> live;
        live.reserve(snap.processes.size());
        for (const core::ProcessInfo& p : snap.processes)
            live.insert(p.pid);
        for (auto it = st.expanded.begin(); it != st.expanded.end();) {
            if (live.count(*it) != 0)
                ++it;
            else
                it = st.expanded.erase(it);
        }
        bool tree_pruned = false;
        for (auto it = st.tree_expanded.begin(); it != st.tree_expanded.end();) {
            if (live.count(*it) != 0) {
                ++it;
            } else {
                it = st.tree_expanded.erase(it);
                tree_pruned = true;
            }
        }
        for (auto it = st.tree_filter_expanded.begin(); it != st.tree_filter_expanded.end();) {
            if (live.count(*it) != 0)
                ++it;
            else
                it = st.tree_filter_expanded.erase(it);
        }
        for (auto it = st.tree_filter_collapsed.begin(); it != st.tree_filter_collapsed.end();) {
            if (live.count(*it) != 0)
                ++it;
            else
                it = st.tree_filter_collapsed.erase(it);
        }
        if (tree_pruned) {
            procs_sync_tree_settings(w, st);
            w.persist_settings();
        }
    }

    if (st.tree_mode) {
        std::vector<bool> matches;
        if (filtering) {
            matches.reserve(snap.processes.size());
            for (const core::ProcessInfo& p : snap.processes)
                matches.push_back(matches_process(filter, p));
        }
        core::build_process_tree(snap, matches, st.tree);
        core::sort_process_tree(st.tree, snap, st.sort_key, st.sort_desc);
        if (!w.settings().process_tree_expand_set) {
            st.tree_expanded.clear();
            for (const core::TreeNode& node : st.tree.nodes) {
                if (node.has_children)
                    st.tree_expanded.insert(node.pid);
            }
            w.settings().process_tree_expand_set = true;
            procs_sync_tree_settings(w, st);
            w.persist_settings();
            st.tree_expand_initialized = true;
            ++st.expand_version;
        }
        if (search_changed) {
            // Filter auto-expansion is transient: it lives outside the saved
            // tree_expanded set and is dropped as soon as the filter clears.
            st.tree_filter_expanded.clear();
            st.tree_filter_collapsed.clear();
            if (filtering) {
                for (const core::TreeNode& node : st.tree.nodes) {
                    if (procs_node_expandable(st, node))
                        st.tree_filter_expanded.insert(node.pid);
                }
            }
        }
        int skip_depth = -1;
        for (const core::TreeRow& tr : st.tree.rows) {
            if (skip_depth >= 0) {
                if (tr.depth > skip_depth)
                    continue;
                skip_depth = -1;
            }
            const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(tr.node)];
            const core::ProcessInfo& p = snap.processes[static_cast<size_t>(node.process_index)];
            const bool expanded = procs_tree_expanded_state(st, node.pid, filtering);
            const bool expandable = procs_node_expandable(st, node);
            ProcessesViewState::Row r;
            r.kind = 3;
            r.pid = node.pid;
            r.group_main = node.pid;
            r.tree_node = tr.node;
            r.depth = tr.depth;
            r.category = p.category == core::ProcessCategory::App ? 0
                         : (p.category == core::ProcessCategory::Background ? 1 : 2);
            r.top = ry;
            r.bottom = ry + row_h;
            st.rows.push_back(r);
            ry += row_h;
            if (expandable) {
                ++st.expandable_count;
                if (expanded)
                    ++st.expanded_count;
                if (!expanded)
                    skip_depth = tr.depth;
            }
        }
    } else {
        // ---- grouped model: filtered groups per category (+ synthesized orphans)
        std::vector<core::AppGroup> cats[3];
        std::unordered_set<uint32_t> covered;
        auto add_to_agg = [](core::Agg& a, const core::ProcessInfo& p) {
            a.cpu_percent += p.cpu_percent;
            a.mem_bytes += p.working_set;
            a.disk_read_bps += p.disk_read_bps;
            a.disk_write_bps += p.disk_write_bps;
            a.net_sent_bps += p.net_sent_bps;
            a.net_recv_bps += p.net_recv_bps;
            a.gpu_percent += p.gpu_percent;
            a.process_count += 1;
            a.thread_count += p.threads;
            a.handle_count += p.handles;
            a.cpu_time_100ns += p.cpu_time_100ns;
            a.peak_working_set = std::max(a.peak_working_set, p.peak_working_set);
        };
        for (const core::AppGroup& g : snap.groups) {
            if (g.pids.empty())
                continue;
            const core::ProcessInfo* rootp = core::find_process(snap, g.main_pid);
            const bool root_matches = filtering && rootp && matches_process(filter, *rootp);
            std::vector<uint32_t> matched;
            for (uint32_t pid : g.pids) {
                const core::ProcessInfo* p = core::find_process(snap, pid);
                if (!p)
                    continue;
                covered.insert(pid);
                if (!filtering || root_matches || matches_process(filter, *p))
                    matched.push_back(pid);
            }
            if (matched.empty())
                continue;
            const int ci = g.category == core::ProcessCategory::App ? 0
                           : (g.category == core::ProcessCategory::Background ? 1 : 2);
            if (filtering) {
                // Show only the matching members (or the whole group when its
                // root/group identity matches) with aggregates over those rows.
                core::AppGroup shown = g;
                shown.pids = matched;
                if (std::find(shown.pids.begin(), shown.pids.end(), shown.main_pid) == shown.pids.end())
                    shown.main_pid = shown.pids.front(); // never expose a hidden root PID
                shown.aggregate = core::Agg{};
                shown.status_flags = 0;
                for (uint32_t pid : shown.pids) {
                    const core::ProcessInfo* p = core::find_process(snap, pid);
                    if (!p)
                        continue;
                    add_to_agg(shown.aggregate, *p);
                    shown.status_flags |= p->flags;
                }
                cats[ci].push_back(std::move(shown));
            } else {
                cats[ci].push_back(g);
            }
        }
        for (const core::ProcessInfo& p : snap.processes) {
            if (covered.count(p.pid) != 0)
                continue;
            if (filtering && !matches_process(filter, p))
                continue;
            core::AppGroup g;
            g.name = L"pid:" + std::to_wstring(p.pid);
            g.display_name = p.display_name.empty()
                                 ? (p.name.empty() ? (L"PID " + std::to_wstring(p.pid)) : p.name)
                                 : p.display_name;
            g.category = p.category;
            g.pids = { p.pid };
            g.main_pid = p.pid;
            g.status_flags = p.flags;
            g.aggregate.cpu_percent = p.cpu_percent;
            g.aggregate.mem_bytes = p.working_set;
            g.aggregate.disk_read_bps = p.disk_read_bps;
            g.aggregate.disk_write_bps = p.disk_write_bps;
            g.aggregate.net_sent_bps = p.net_sent_bps;
            g.aggregate.net_recv_bps = p.net_recv_bps;
            g.aggregate.gpu_percent = p.gpu_percent;
            g.aggregate.process_count = 1;
            g.aggregate.thread_count = p.threads;
            g.aggregate.handle_count = p.handles;
            g.aggregate.cpu_time_100ns = p.cpu_time_100ns;
            g.aggregate.peak_working_set = p.peak_working_set;
            const int ci = p.category == core::ProcessCategory::App ? 0
                           : (p.category == core::ProcessCategory::Background ? 1 : 2);
            cats[ci].push_back(g);
        }
        for (int ci = 0; ci < 3; ++ci)
            core::sort_groups(cats[ci], st.sort_key, st.sort_desc);

        // On a new filter, auto-expand matching groups so their children are
        // visible; the user can still collapse/expand all or individual groups.
        if (filtering && search_changed) {
            for (int ci = 0; ci < 3; ++ci) {
                for (const core::AppGroup& g : cats[ci]) {
                    bool has_child = false;
                    for (uint32_t pid : g.pids)
                        if (pid != g.main_pid)
                            has_child = true;
                    if (has_child)
                        st.expanded.insert(g.main_pid);
                }
            }
        }

        const int cat_h = w.s(28);
        for (int ci = 0; ci < 3; ++ci) {
            if (cats[ci].empty())
                continue;
            st.category_counts[ci] = static_cast<int>(cats[ci].size());
            ProcessesViewState::Row cr;
            cr.kind = 0;
            cr.category = ci;
            cr.top = ry;
            cr.bottom = ry + cat_h;
            st.rows.push_back(cr);
            ry += cat_h;
            for (const core::AppGroup& g : cats[ci]) {
                const int gi = static_cast<int>(st.display_groups.size());
                st.display_groups.push_back(g);
                bool has_child = false;
                for (uint32_t pid : g.pids)
                    if (pid != g.main_pid)
                        has_child = true;
                if (has_child) {
                    ++st.expandable_count;
                    if (st.expanded.count(g.main_pid) != 0)
                        ++st.expanded_count;
                }
                ProcessesViewState::Row gr;
                gr.kind = 1;
                gr.group_index = gi;
                gr.category = ci;
                gr.pid = g.main_pid;
                gr.group_main = g.main_pid;
                gr.top = ry;
                gr.bottom = ry + row_h;
                st.rows.push_back(gr);
                ry += row_h;
                if (has_child && st.expanded.count(g.main_pid) != 0) {
                    for (uint32_t pid : g.pids) {
                        if (pid == g.main_pid)
                            continue;
                        const core::ProcessInfo* p = core::find_process(snap, pid);
                        if (!p)
                            continue;
                        ProcessesViewState::Row ch;
                        ch.kind = 2;
                        ch.group_index = gi;
                        ch.category = ci;
                        ch.pid = pid;
                        ch.group_main = g.main_pid;
                        ch.top = ry;
                        ch.bottom = ry + row_h;
                        st.rows.push_back(ch);
                        ry += row_h;
                    }
                }
            }
        }
        (void)area;
    }
    st.all_expanded = st.expandable_count == 0 || st.expanded_count == st.expandable_count;
    procs_reconcile_selection(w, st);
    st.content_h = ry;
    st.model_valid = true;
    st.model_snapshot_ts = snap.timestamp_ms;
    st.model_process_count = snap.processes.size();
    st.model_search = w.search_text();
    st.model_sort_key = st.sort_key;
    st.model_sort_desc = st.sort_desc;
    st.model_tree_mode = st.tree_mode;
    st.model_expand_version = st.expand_version;
}

bool procs_model_needs_build(const MainWindow& w, const ProcessesViewState& st)
{
    if (!st.model_valid)
        return true;
    const core::Snapshot& snap = w.snapshot();
    return st.model_snapshot_ts != snap.timestamp_ms || st.model_process_count != snap.processes.size() ||
           st.model_search != w.search_text() || st.model_sort_key != st.sort_key ||
           st.model_sort_desc != st.sort_desc || st.model_tree_mode != st.tree_mode ||
           st.model_expand_version != st.expand_version;
}

void procs_build(MainWindow& w, ProcessesViewState& st)
{
    if (!st.initialized) {
        st.initialized = true;
        int k = w.settings().process_sort_key;
        bool desc = w.settings().process_sort_desc;
        // Legacy factory default (1/true) predates the finalized ProcessSortKey
        // enum and migrates to CPU descending; once the user has explicitly
        // chosen a sort (including PID descending) it is preserved verbatim.
        if (!w.settings().process_sort_explicit && k == 1 && desc)
            k = static_cast<int>(core::ProcessSortKey::Cpu);
        // The Status column was removed: a persisted Status sort has no
        // selectable header, so fall back to the default CPU descending view.
        if (k == static_cast<int>(core::ProcessSortKey::Status)) {
            k = static_cast<int>(core::ProcessSortKey::Cpu);
            desc = true;
        }
        if (k >= 0 && k <= static_cast<int>(core::ProcessSortKey::CpuTime)) {
            st.sort_key = static_cast<core::ProcessSortKey>(k);
            st.sort_desc = desc;
        } else {
            st.sort_key = core::ProcessSortKey::Cpu;
            st.sort_desc = true;
        }
        st.col_mask = procs_sanitize_mask(w.settings().process_col_mask);
        st.widths_custom = false;
        for (int i = 0; i < kProcsColCount; ++i) {
            const int v = w.settings().process_col_widths[i];
            st.col_widths[i] = v > 0 ? std::min(v, collayout::kMaxWidthLogical) : 0;
            if (st.col_widths[i] > 0)
                st.widths_custom = true;
            st.col_order[i] = i;
        }
        bool order_ok = true;
        bool seen[kProcsColCount] = {};
        for (int i = 0; i < kProcsColCount; ++i) {
            const int id = w.settings().process_col_order[i];
            if (id < 0 || id >= kProcsColCount || seen[id]) {
                order_ok = false;
                break;
            }
            seen[id] = true;
        }
        if (order_ok)
            for (int i = 0; i < kProcsColCount; ++i)
                st.col_order[i] = w.settings().process_col_order[i];
        st.tree_mode = w.settings().process_tree_mode;
        st.tree_expand_initialized = w.settings().process_tree_expand_set;
        procs_parse_expanded(w.settings().process_tree_expanded, st.tree_expanded);
    }

    const RECT area = w.layout().page_area;
    int y = area.top;
    const std::vector<core::Alert> alerts =
        w.settings().alerts_enabled ? w.active_alerts() : std::vector<core::Alert>{};
    if (!alerts.empty() && area.right - area.left > w.s(360)) {
        st.alert_rect = RECT{ area.left, y, area.right, y + w.s(34) };
        st.alert_view = RECT{ st.alert_rect.right - w.s(10) - w.s(48), st.alert_rect.top + w.s(5),
                              st.alert_rect.right - w.s(10), st.alert_rect.bottom - w.s(5) };
        y = st.alert_rect.bottom + w.s(8);
    } else {
        st.alert_rect = RECT{};
        st.alert_view = RECT{};
    }
    if (!w.automation_notice().empty() && w.automation_notice_pid() != 0 && area.right - area.left > w.s(420)) {
        st.notice_rect = RECT{ area.left, y, area.right, y + w.s(34) };
        st.notice_exclude = RECT{ st.notice_rect.right - w.s(10) - w.s(64), st.notice_rect.top + w.s(5),
                                  st.notice_rect.right - w.s(10), st.notice_rect.bottom - w.s(5) };
        y = st.notice_rect.bottom + w.s(8);
    } else {
        st.notice_rect = RECT{};
        st.notice_exclude = RECT{};
    }

    // Toolbar (right aligned) + List/Tree view toggle on the left.
    auto measured = [&](const std::wstring& label) {
        return std::max(w.s(64), static_cast<int>(text_measure(w.fonts().button, label).cx) + w.s(28));
    };
    const int btn_h = w.s(30);
    const int btn_top = y + w.s(4);
    const int w_run = measured(L"Run new task");
    const int w_end = measured(L"End task");
    const int w_eff = measured(L"Efficiency mode");
    const int w_more = measured(L"More \u25BE");
    int bx = area.right;
    st.btn_more = RECT{ bx - w_more, btn_top, bx, btn_top + btn_h };
    bx -= w_more + w.s(8);
    st.btn_eff = RECT{ bx - w_eff, btn_top, bx, btn_top + btn_h };
    bx -= w_eff + w.s(8);
    st.btn_end = RECT{ bx - w_end, btn_top, bx, btn_top + btn_h };
    bx -= w_end + w.s(8);
    st.btn_run = RECT{ bx - w_run, btn_top, bx, btn_top + btn_h };
    {
        const int pill_gap = w.s(4);
        int pill_w = w.s(64);
        pill_w = std::max(pill_w, static_cast<int>(text_measure(w.fonts().small_strong, L"List").cx) + w.s(28));
        pill_w = std::max(pill_w, static_cast<int>(text_measure(w.fonts().small_strong, L"Tree").cx) + w.s(28));
        const int tx = area.left;
        st.toggle_list = RECT{ tx, btn_top, tx + pill_w, btn_top + btn_h };
        st.toggle_tree = RECT{ tx + pill_w + pill_gap, btn_top, tx + 2 * pill_w + pill_gap, btn_top + btn_h };
        const int ex_w = measured(L"Collapse all");
        const int ex_l = st.toggle_tree.right + w.s(8);
        st.toggle_expand_all = RECT{ ex_l, btn_top, ex_l + ex_w, btn_top + btn_h };
    }

    st.card = RECT{ area.left, y + w.s(40), area.right, std::max(static_cast<int>(area.bottom), y + w.s(120)) };
    st.header_row = RECT{ st.card.left + 1, st.card.top + 1, st.card.right - 1, st.card.top + 1 + w.s(28) };
    st.list_area = RECT{ st.card.left + 1, st.header_row.bottom + 1, st.card.right - 1,
                         std::max(static_cast<int>(st.header_row.bottom) + 1, static_cast<int>(st.card.bottom) - 1) };
    const int trk_r = st.card.right - w.s(kScrollTrackInset);
    const int trk_l = trk_r - w.s(kScrollTrackWidth);
    st.track = RECT{ trk_l, st.list_area.top + w.s(4), trk_r,
                     std::max(static_cast<int>(st.list_area.top) + w.s(4), static_cast<int>(st.list_area.bottom) - w.s(4)) };

    procs_layout(w, st);

    if (procs_model_needs_build(w, st))
        procs_build_model(w, st);

    st.visible_h = std::max(0, static_cast<int>(st.list_area.bottom - st.list_area.top));
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (st.scroll < 0)
        st.scroll = 0;
    if (st.scroll > max_off)
        st.scroll = max_off;
}

int procs_measure_col_px(MainWindow& w, const ProcessesViewState& st, int col)
{
    const UiFonts& f = w.fonts();
    int need = static_cast<int>(text_measure(f.column, kProcsHeaders[col]).cx) + w.s(16);
    if (st.sort_key == kProcsSortKeys[col])
        need += w.s(14);
    const core::Snapshot& snap = w.snapshot();
    for (const ProcessesViewState::Row& row : st.rows) {
        if (row.kind == 0)
            continue;
        if (col == 0) {
            int extra = w.s(8) + w.s(6);
            const int col_left = static_cast<int>(st.col_rects[0].left);
            if (row.kind == 1) {
                const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
                const ProcsNameLayout nl =
                    procs_name_layout(w, col_left, 0, 0, false, 0, procs_group_has_children(g), false);
                const std::wstring label = g.display_name.empty() ? g.name : g.display_name;
                need = std::max(need, static_cast<int>(text_measure(f.body, label).cx) + (nl.text_left - col_left) +
                                          w.s(6));
            } else if (row.kind == 3) {
                const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(row.tree_node)];
                const core::ProcessInfo& p = snap.processes[static_cast<size_t>(node.process_index)];
                const std::wstring label = p.name.empty() ? p.display_name : p.name;
                const ProcsNameLayout nl = procs_name_layout(w, col_left, 0, 0, true, row.depth,
                                                             procs_node_expandable(st, node), false);
                need = std::max(need, static_cast<int>(text_measure(f.small, label).cx) + (nl.text_left - col_left) +
                                          w.s(6));
            } else {
                const core::ProcessInfo* p = core::find_process(snap, row.pid);
                if (!p)
                    continue;
                const std::wstring label = p->name.empty() ? p->display_name : p->name;
                const ProcsNameLayout nl = procs_name_layout(w, col_left, 0, 0, false, 0, false, true);
                need = std::max(need, static_cast<int>(text_measure(f.small, label).cx) + (nl.text_left - col_left) +
                                          w.s(6));
            }
            (void)extra;
        } else if (col == kProcsStatusCol) {
            continue; // retired Status column: never visible
        } else if (row.kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
            const std::wstring text = procs_group_cell(w, g, procs_net_known(snap, g), col).text;
            need = std::max(need, static_cast<int>(text_measure(f.body, text).cx) + w.s(12));
        } else if (row.kind == 3) {
            const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(row.tree_node)];
            const std::wstring text = procs_tree_cell(w, node, col).text;
            need = std::max(need, static_cast<int>(text_measure(f.small, text).cx) + w.s(12));
        } else {
            const core::ProcessInfo* p = core::find_process(snap, row.pid);
            if (!p)
                continue;
            const std::wstring text = procs_proc_cell(w, *p, col).text;
            need = std::max(need, static_cast<int>(text_measure(f.small, text).cx) + w.s(12));
        }
    }
    return std::max(need, w.s(kProcsMinWidths[col]));
}

// Double-click on a divider auto-fits the column that divider resizes (its
// right edge belongs to that column in the flow layout).
void procs_autofit_column(MainWindow& w, ProcessesViewState& st, int col)
{
    procs_build(w, st);
    if (col < 0 || col >= kProcsColCount || col == kProcsStatusCol)
        return;
    if (col == 0 && (st.col_mask & 1u) == 0)
        return;
    procs_materialize_widths(w, st);
    int logical = collayout::px_to_logical(procs_measure_col_px(w, st, col), w.dpi());
    logical = std::max(kProcsMinWidths[col], std::min(collayout::kMaxWidthLogical, logical));
    st.col_widths[col] = logical;
    procs_sync_settings(w, st);
    w.persist_settings();
    procs_build(w, st);
}

void procs_autofit_all(MainWindow& w, ProcessesViewState& st)
{
    procs_build(w, st);
    procs_materialize_widths(w, st);
    for (int i = 0; i < kProcsColCount; ++i) {
        if ((st.col_mask & (1u << i)) == 0)
            continue;
        int logical = collayout::px_to_logical(procs_measure_col_px(w, st, i), w.dpi());
        logical = std::max(kProcsMinWidths[i], std::min(collayout::kMaxWidthLogical, logical));
        st.col_widths[i] = logical;
    }
    procs_sync_settings(w, st);
    w.persist_settings();
    procs_build(w, st);
}

void procs_toggle_column(MainWindow& w, ProcessesViewState& st, int col)
{
    if (col <= 0 || col >= kProcsColCount || col == kProcsStatusCol)
        return; // Name is always visible; Status is retired
    st.col_mask ^= (1u << col);
    st.col_mask |= 1u;
    procs_sync_settings(w, st);
    w.persist_settings();
    procs_build(w, st);
}

void procs_show_columns_menu(MainWindow& w, ProcessesViewState& st, POINT screen_pt)
{
    HWND hwnd = w.hwnd();
    if (!hwnd)
        return;
    // Build a menu without the retired Status slot; menu indices map back to
    // the stable column ids so persisted masks/orders stay compatible.
    const wchar_t* labels[kProcsColCount] = {};
    int col_of_item[kProcsColCount] = {};
    int item_count = 0;
    for (int i = 0; i < kProcsColCount; ++i) {
        if (i == kProcsStatusCol || !kProcsMenuLabels[i] || kProcsMenuLabels[i][0] == L'\0')
            continue;
        labels[item_count] = kProcsMenuLabels[i];
        col_of_item[item_count] = i;
        ++item_count;
    }
    const int cmd = collayout::columns_popup_menu(hwnd, w.theme(), w.fonts(), w.dpi(), labels,
                                                  item_count, st.col_mask, screen_pt);
    if (cmd == 0)
        return;
    if (cmd >= static_cast<int>(collayout::kMenuColBase) &&
        cmd < static_cast<int>(collayout::kMenuColBase) + item_count) {
        procs_toggle_column(w, st, col_of_item[cmd - static_cast<int>(collayout::kMenuColBase)]);
    } else if (cmd == static_cast<int>(collayout::kMenuAutoFitAll)) {
        procs_autofit_all(w, st);
    } else if (cmd == static_cast<int>(collayout::kMenuResetDefaults)) {
        procs_reset_columns(w, st);
    }
}

bool procs_row_selected(const ProcessesViewState& st, const ProcessesViewState::Row& row)
{
    if (row.kind == 0)
        return false;
    return procs_pid_selected(st, procs_row_pid(st, row));
}

int procs_selected_row_index(const ProcessesViewState& st)
{
    for (size_t i = 0; i < st.rows.size(); ++i) {
        if (st.rows[i].kind != 0 && procs_row_selected(st, st.rows[i]))
            return static_cast<int>(i);
    }
    return -1;
}

bool procs_selectable_row(const ProcessesViewState& st, int idx)
{
    return idx >= 0 && idx < static_cast<int>(st.rows.size()) && st.rows[static_cast<size_t>(idx)].kind != 0;
}

int procs_row_at(const ProcessesViewState& st, POINT pt)
{
    if (!rect_contains(st.list_area, pt))
        return -1;
    const int cy = pt.y - st.list_area.top + st.scroll;
    for (size_t i = 0; i < st.rows.size(); ++i) {
        if (cy >= st.rows[i].top && cy < st.rows[i].bottom)
            return static_cast<int>(i);
    }
    return -1;
}

void procs_ensure_visible(ProcessesViewState& st, int row_index)
{
    if (row_index < 0 || row_index >= static_cast<int>(st.rows.size()))
        return;
    const ProcessesViewState::Row& r = st.rows[static_cast<size_t>(row_index)];
    if (r.top - st.scroll < 0)
        st.scroll = r.top;
    else if (r.bottom - st.scroll > st.visible_h)
        st.scroll = r.bottom - st.visible_h;
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (st.scroll < 0)
        st.scroll = 0;
    if (st.scroll > max_off)
        st.scroll = max_off;
}

void procs_select_row(MainWindow& w, ProcessesViewState& st, const ProcessesViewState::Row& row)
{
    const uint32_t pid = procs_row_pid(st, row);
    if (pid == 0)
        return;
    st.selected_pids.clear();
    st.selected_starts.clear();
    st.selected_pids.insert(pid);
    procs_record_selected_identity(w, st, pid);
    if (row.kind == 1) {
        const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
        st.selected_group = g.name;
        st.selected_pid = g.main_pid;
    } else {
        st.selected_group.clear();
        st.selected_pid = row.pid;
    }
}

bool procs_group_has_children(const core::AppGroup& g)
{
    for (uint32_t pid : g.pids)
        if (pid != g.main_pid)
            return true;
    return false;
}

void procs_toggle_expand(ProcessesViewState& st, uint32_t main_pid)
{
    if (st.expanded.count(main_pid) != 0)
        st.expanded.erase(main_pid);
    else
        st.expanded.insert(main_pid);
    ++st.expand_version;
}

ProcsSel procs_make_sel(MainWindow& w, uint32_t pid, const std::wstring& fallback_name,
                        const uint64_t* expected_start = nullptr)
{
    ProcsSel out;
    const core::ProcessInfo* p = core::find_process(w.snapshot(), pid);
    if (!p)
        return out;
    if (expected_start && *expected_start != p->start_time_ms)
        return out; // PID reused by a different process
    out.valid = true;
    out.pid = pid;
    out.start_time_ms = p->start_time_ms;
    out.name = p->display_name.empty() ? p->name : p->display_name;
    if (out.name.empty())
        out.name = fallback_name;
    out.path = p->path;
    out.is_protected = core::is_protected_process(*p) || action_is_protected(pid, p->name);
    out.suspended = (p->flags & core::ProcessFlags::Suspended) != 0;
    out.efficient = (p->flags & core::ProcessFlags::Efficient) != 0;
    return out;
}

ProcsSel procs_resolve_selection(MainWindow& w, const ProcessesViewState& st)
{
    ProcsSel out;
    const core::AppGroup* grp = procs_selected_group(st);
    if (!grp && st.selected_pid != 0) {
        for (const core::AppGroup& g : st.display_groups) {
            if (g.main_pid == st.selected_pid) {
                grp = &g;
                break;
            }
        }
    }
    uint32_t pid = 0;
    std::wstring fallback;
    if (grp) {
        pid = grp->main_pid;
        fallback = grp->display_name.empty() ? grp->name : grp->display_name;
    } else if (st.selected_pid != 0) {
        pid = st.selected_pid;
    }
    if (pid == 0) {
        for (const ProcessesViewState::Row& row : st.rows) {
            if (row.kind == 0)
                continue;
            const uint32_t rp = procs_row_pid(st, row);
            if (rp != 0 && st.selected_pids.count(rp) != 0) {
                pid = rp;
                break;
            }
        }
    }
    if (pid == 0 && !st.selected_pids.empty())
        pid = *st.selected_pids.begin();
    if (pid == 0)
        return out;
    const auto sit = st.selected_starts.find(pid);
    const uint64_t* expected = sit != st.selected_starts.end() ? &sit->second : nullptr;
    out = procs_make_sel(w, pid, fallback, expected);
    if (out.valid && out.name.empty())
        out.name = fallback;
    return out;
}

std::vector<ProcsSel> procs_resolve_selection_list(MainWindow& w, const ProcessesViewState& st)
{
    std::vector<ProcsSel> out;
    // Group row selection targets the app group's members (in a filtered view
    // display_groups holds only the visible/matching members, never hidden roots).
    if (const core::AppGroup* group = procs_selected_group(st)) {
        for (uint32_t pid : group->pids) {
            ProcsSel sel = procs_make_sel(w, pid, std::wstring());
            if (!sel.valid)
                continue;
            bool dup = false;
            for (const ProcsSel& existing : out)
                if (existing.pid == sel.pid)
                    dup = true;
            if (!dup)
                out.push_back(std::move(sel));
        }
        if (!out.empty())
            return out;
    }
    std::vector<uint32_t> pids;
    if (!st.selected_pids.empty()) {
        for (const ProcessesViewState::Row& row : st.rows) {
            if (row.kind == 0)
                continue;
            const uint32_t pid = procs_row_pid(st, row);
            if (pid != 0 && st.selected_pids.count(pid) != 0 &&
                std::find(pids.begin(), pids.end(), pid) == pids.end())
                pids.push_back(pid);
        }
    } else if (st.selected_pid != 0) {
        pids.push_back(st.selected_pid);
    }
    for (uint32_t pid : pids) {
        const auto sit = st.selected_starts.find(pid);
        const uint64_t* expected = sit != st.selected_starts.end() ? &sit->second : nullptr;
        ProcsSel sel = procs_make_sel(w, pid, std::wstring(), expected);
        if (sel.valid)
            out.push_back(std::move(sel));
    }
    if (out.empty() && st.selected_pid != 0) {
        const auto sit = st.selected_starts.find(st.selected_pid);
        const uint64_t* expected = sit != st.selected_starts.end() ? &sit->second : nullptr;
        ProcsSel sel = procs_make_sel(w, st.selected_pid, std::wstring(), expected);
        if (sel.valid)
            out.push_back(std::move(sel));
    }
    return out;
}

std::wstring procs_csv_field(const std::wstring& text)
{
    if (text.find_first_of(L",\"\r\n") == std::wstring::npos)
        return text;
    std::wstring out = L"\"";
    for (wchar_t ch : text) {
        if (ch == L'"')
            out += L"\"\"";
        else
            out.push_back(ch);
    }
    out.push_back(L'"');
    return out;
}

std::wstring procs_timestamp()
{
    SYSTEMTIME stt{};
    GetLocalTime(&stt);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%04d%02d%02d-%02d%02d%02d", static_cast<int>(stt.wYear), static_cast<int>(stt.wMonth),
                  static_cast<int>(stt.wDay), static_cast<int>(stt.wHour), static_cast<int>(stt.wMinute),
                  static_cast<int>(stt.wSecond));
    return buf;
}

std::wstring procs_join_flags(uint32_t flags)
{
    std::wstring out;
    if ((flags & core::ProcessFlags::Efficient) != 0)
        out = L"Eco";
    if ((flags & core::ProcessFlags::Suspended) != 0) {
        if (!out.empty())
            out += L" | ";
        out += L"Suspended";
    }
    return out;
}

void procs_export_csv(MainWindow& w, ProcessesViewState& st)
{
    procs_build(w, st);
    std::wstring csv;
    csv += L"Category,Name,PID,Status,CPU %,Memory bytes,Disk bytes/s,Network known,Network bytes/s,GPU %,Peak usage bytes,CPU time 100ns\r\n";
    const core::Snapshot& snap = w.snapshot();
    for (const ProcessesViewState::Row& row : st.rows) {
        if (row.kind == 0)
            continue;
        std::wstring cat;
        std::wstring name;
        uint32_t pid = row.pid;
        std::wstring status;
        double cpu = 0.0, gpu = 0.0;
        uint64_t mem = 0, disk = 0, net = 0, peak = 0, cpu_time = 0;
        bool net_known = false;
        if (row.kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
            cat = kProcsCatNames[row.category < 0 ? 0 : (row.category > 2 ? 2 : row.category)];
            name = g.display_name.empty() ? g.name : g.display_name;
            pid = g.main_pid;
            status = procs_join_flags(g.status_flags);
            cpu = g.aggregate.cpu_percent;
            mem = g.aggregate.mem_bytes;
            disk = g.aggregate.disk_read_bps + g.aggregate.disk_write_bps;
            net = g.aggregate.net_sent_bps + g.aggregate.net_recv_bps;
            net_known = procs_net_known(snap, g);
            gpu = g.aggregate.gpu_percent;
            peak = g.aggregate.peak_working_set;
            cpu_time = g.aggregate.cpu_time_100ns;
        } else if (row.kind == 3) {
            // Export each process's own values; aggregated parent-row metrics
            // would double-count descendants when summed in a spreadsheet.
            const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(row.tree_node)];
            const core::ProcessInfo& p = snap.processes[static_cast<size_t>(node.process_index)];
            cat = kProcsCatNames[p.category == core::ProcessCategory::App ? 0
                                  : (p.category == core::ProcessCategory::Background ? 1 : 2)];
            name = p.display_name.empty() ? p.name : p.display_name;
            pid = row.pid;
            status = procs_join_flags(p.flags);
            cpu = p.cpu_percent;
            mem = p.working_set;
            disk = p.disk_read_bps + p.disk_write_bps;
            net = p.net_sent_bps + p.net_recv_bps;
            net_known = p.net_known;
            gpu = p.gpu_percent;
            peak = p.peak_working_set;
            cpu_time = p.cpu_time_100ns;
        } else {
            const core::ProcessInfo* p = core::find_process(snap, row.pid);
            if (!p)
                continue;
            cat = kProcsCatNames[row.category < 0 ? 0 : (row.category > 2 ? 2 : row.category)];
            name = p->display_name.empty() ? p->name : p->display_name;
            status = procs_join_flags(p->flags);
            cpu = p->cpu_percent;
            mem = p->working_set;
            disk = p->disk_read_bps + p->disk_write_bps;
            net = p->net_sent_bps + p->net_recv_bps;
            net_known = p->net_known;
            gpu = p->gpu_percent;
            peak = p->peak_working_set;
            cpu_time = p->cpu_time_100ns;
        }
        csv += procs_csv_field(cat) + L"," + procs_csv_field(name) + L"," + std::to_wstring(pid) + L"," +
               procs_csv_field(status) + L"," + core::format_percent(cpu, 1) + L"," + std::to_wstring(mem) + L"," +
               std::to_wstring(disk) + L"," + (net_known ? L"1" : L"0") + L"," +
               (net_known ? std::to_wstring(net) : std::wstring()) + L"," + core::format_percent(gpu, 1) + L"," +
               std::to_wstring(peak) + L"," + std::to_wstring(cpu_time) + L"\r\n";
    }
    const std::wstring file_name = L"processes_" + procs_timestamp() + L".csv";
    std::wstring path;
    if (w.hwnd()) {
        // Standard Save-as dialog (defaults to Documents); cancelling writes nothing.
        if (!uidialog::pick_csv_save_path(w.hwnd(), file_name, L"Export processes to CSV", path))
            return;
    } else {
        path = captures_dir() + L"\\" + file_name; // headless/harness fallback
    }
    if (write_text_file_atomic(path, csv)) {
        w.set_status(L"CSV exported: " + path, true);
        w.do_open_location(path); // reveal the saved file in Explorer
    } else {
        w.set_status(L"Could not export the process list.", true);
    }
}

bool procs_has_window(const MainWindow& w, const std::vector<ProcsSel>& list)
{
    for (const ProcsSel& sel : list) {
        for (const core::WindowInfo& wi : w.snapshot().windows) {
            if (wi.pid == sel.pid)
                return true;
        }
    }
    return false;
}

void procs_handle_action(MainWindow& w, ProcessesViewState& st, int cmd, const ProcsSel& sel,
                         const std::vector<ProcsSel>* captured_list = nullptr)
{
    // Use the selection captured before any modal popup/dialog so a timer
    // refresh during the message loop cannot re-resolve a reused PID.
    const std::vector<ProcsSel> list = captured_list ? *captured_list : procs_resolve_selection_list(w, st);
    std::vector<core::ProcessIdentity> ids;
    for (const ProcsSel& s : list)
        ids.push_back(s.identity());
    if (ids.empty() && sel.valid)
        ids.push_back(sel.identity());
    const core::AppGroup* group = procs_selected_group(st);
    const std::wstring group_label =
        group ? (group->display_name.empty() ? group->name : group->display_name) : std::wstring();
    auto all_suspended = [&]() {
        if (list.empty())
            return false;
        for (const ProcsSel& s : list) {
            if (!s.suspended)
                return false;
        }
        return true;
    };
    switch (cmd) {
    case 1:
        if (!ids.empty())
            w.do_suspend_many_ids(ids, !all_suspended());
        break;
    case 21:
        if (!ids.empty())
            w.do_priority_many_ids(ids, 0x20);
        break;
    case 22:
        if (!ids.empty())
            w.do_priority_many_ids(ids, 0x4000);
        break;
    case 23:
        if (!ids.empty())
            w.do_priority_many_ids(ids, 0x80);
        break;
    case 24:
        if (!ids.empty())
            w.do_priority_many_ids(ids, 0x40);
        break;
    case 25:
        if (!ids.empty())
            w.do_priority_many_ids(ids, 0x8000);
        break;
    case 9:
        if (!ids.empty())
            w.do_end_many_ids(ids, false, group_label);
        break;
    case 3:
        // End process tree on a group header targets the visible group root's
        // tree (one tree), never a hidden root PID.
        if (group && sel.valid)
            w.do_end_task_id(sel.identity(), sel.name, true);
        else if (!ids.empty())
            w.do_end_many_ids(ids, true);
        break;
    case 10:
        if (!ids.empty())
            w.do_end_many_ids(ids, false, group_label);
        break;
    case 4:
        if (sel.valid && !sel.is_protected)
            w.do_dump_id(sel.identity());
        break;
    case 5:
        if (sel.valid) {
            if (!core::find_process_identity(w.snapshot(), sel.identity())) {
                w.set_status(L"The process exited or changed before the action could run.");
            } else {
                const ActionResult res = action_analyze_wait_chain(sel.pid, sel.start_time_ms);
                if (!res.message.empty())
                    w.set_status(res.message);
                else if (res.ok)
                    w.set_status(L"Wait chain analysis completed for " + sel.name + L".");
                else
                    w.set_status(L"Could not analyze the wait chain.");
            }
        }
        break;
    case 6:
        if (sel.valid)
            w.do_open_location(sel.path);
        break;
    case 7:
        if (sel.valid)
            w.do_properties(sel.path);
        break;
    case 8:
        procs_export_csv(w, st);
        break;
    case 11:
        if (sel.valid)
            w.do_restart_process_id(sel.identity(), sel.name, sel.path);
        break;
    case 12:
        if (sel.valid)
            w.do_bring_to_front_id(sel.identity());
        break;
    case 13:
        if (sel.valid)
            w.do_add_rule_for_process_id(sel.identity());
        break;
    case 30:
        w.set_always_on_top(!w.settings().always_on_top);
        break;
    default:
        break;
    }
}

std::vector<ThemedMenuSpec> procs_menu_specs(MainWindow& w, const ProcsSel& sel,
                                             const std::vector<ProcsSel>& list)
{
    bool any_actionable = false;
    for (const ProcsSel& s : list) {
        if (!s.is_protected)
            any_actionable = true;
    }
    const bool all_protected = list.empty() ? true : !any_actionable;
    const bool prot = sel.valid && all_protected;
    const bool has_window = procs_has_window(w, list);
    std::vector<ThemedMenuSpec> specs;
    if (sel.valid) {
        specs.emplace_back(sel.suspended ? L"Resume" : L"Suspend", 1, false, false, !prot);
        std::vector<ThemedMenuSpec> prio;
        prio.emplace_back(L"Normal", 21);
        prio.emplace_back(L"Below normal", 22);
        prio.emplace_back(L"High", 23);
        prio.emplace_back(L"Idle", 24);
        prio.emplace_back(L"Above normal", 25);
        specs.emplace_back(L"Priority", 0);
        specs.back().submenu = std::move(prio);
        specs.emplace_back(L"End task", 10, false, false, !prot);
        specs.emplace_back(L"End process tree", 3, false, false, !prot);
        specs.emplace_back(L"Restart process", 11, false, false, !prot);
        specs.emplace_back(has_window ? L"Bring to front" : L"Bring to front (no window)", 12,
                           false, false, has_window);
        specs.emplace_back(L"Always for this app\u2026", 13);
        specs.emplace_back(L"Create dump", 4, false, false, !prot);
        specs.emplace_back(L"Analyze wait chain", 5);
        specs.emplace_back(L"", 0, true);
        specs.emplace_back(L"Open file location", 6);
        specs.emplace_back(L"Properties", 7);
        specs.emplace_back(L"", 0, true);
    }
    specs.emplace_back(L"Export CSV", 8);
    if (!specs.empty())
        specs.emplace_back(L"", 0, true);
    specs.emplace_back(L"Always on top", 30, false, w.settings().always_on_top);
    return specs;
}

void procs_show_popup(MainWindow& w, ProcessesViewState& st, POINT screen_pt)
{
    HWND hwnd = w.hwnd();
    if (!hwnd)
        return;
    const ProcsSel sel = procs_resolve_selection(w, st);
    const std::vector<ProcsSel> list = procs_resolve_selection_list(w, st);
    const std::vector<ThemedMenuSpec> specs = procs_menu_specs(w, sel, list);
    const int cmd = show_themed_menu(hwnd, w.theme(), w.fonts(), w.dpi(), screen_pt, specs);
    if (cmd != 0)
        procs_handle_action(w, st, cmd, sel, &list);
}

void procs_sort_by(MainWindow& w, ProcessesViewState& st, int col)
{
    core::ProcessSortKey key = core::ProcessSortKey::Name;
    switch (col) {
    case 0: key = core::ProcessSortKey::Name; break;
    case kProcsStatusCol: return; // retired Status column is not clickable
    case 2: key = core::ProcessSortKey::Cpu; break;
    case 3: key = core::ProcessSortKey::Memory; break;
    case 4: key = core::ProcessSortKey::Disk; break;
    case 5: key = core::ProcessSortKey::Net; break;
    case 6: key = core::ProcessSortKey::Gpu; break;
    case 7: key = core::ProcessSortKey::PeakWorkingSet; break;
    case 8: key = core::ProcessSortKey::CpuTime; break;
    default: return;
    }
    if (st.sort_key == key) {
        st.sort_desc = !st.sort_desc;
    } else {
        st.sort_key = key;
        st.sort_desc = !(key == core::ProcessSortKey::Name || key == core::ProcessSortKey::Status);
    }
    w.settings().process_sort_key = static_cast<int>(st.sort_key);
    w.settings().process_sort_desc = st.sort_desc;
    w.settings().process_sort_explicit = true;
    w.persist_settings();
}

void procs_reveal_pid(MainWindow& w, ProcessesViewState& st, uint32_t pid)
{
    st.selected_pid = pid;
    st.selected_group.clear();
    st.selected_pids.clear();
    st.selected_starts.clear();
    st.selected_pids.insert(pid);
    procs_record_selected_identity(w, st, pid);
    st.sel_anchor_row = -1;
    bool changed_expand = false;
    for (const core::AppGroup& g : w.snapshot().groups) {
        if (g.main_pid == pid)
            break;
        bool member = false;
        for (uint32_t q : g.pids) {
            if (q == pid) {
                member = true;
                break;
            }
        }
        if (member && g.pids.size() > 1) {
            if (st.expanded.insert(g.main_pid).second)
                changed_expand = true;
            break;
        }
    }
    if (st.tree_mode) {
        // Expand the actual tree parent chain (app-grouped, validated ppid
        // links) rather than raw PPIDs that may not be tree ancestors.
        const core::Snapshot& snap = w.snapshot();
        const ProcessFilter filter = parse_filter(w.search_text());
        std::vector<bool> matches;
        if (!filter.empty()) {
            matches.reserve(snap.processes.size());
            for (const core::ProcessInfo& p : snap.processes)
                matches.push_back(matches_process(filter, p));
        }
        core::ProcessTree tmp;
        core::build_process_tree(snap, matches, tmp);
        int node_index = -1;
        for (size_t i = 0; i < tmp.nodes.size(); ++i) {
            if (tmp.nodes[i].pid == pid) {
                node_index = static_cast<int>(i);
                break;
            }
        }
        for (int cur = node_index >= 0 ? tmp.nodes[static_cast<size_t>(node_index)].parent : -1;
             cur >= 0; cur = tmp.nodes[static_cast<size_t>(cur)].parent) {
            const core::TreeNode& par = tmp.nodes[static_cast<size_t>(cur)];
            if (!par.keep || !par.has_children)
                continue;
            if (st.tree_expanded.insert(par.pid).second)
                changed_expand = true;
            if (st.tree_filter_collapsed.erase(par.pid) != 0)
                changed_expand = true;
        }
    }
    if (changed_expand) {
        ++st.expand_version;
        if (st.tree_mode) {
            w.settings().process_tree_expand_set = true;
            procs_sync_tree_settings(w, st);
            w.persist_settings();
        }
    }
    procs_build(w, st);
    const int idx = procs_selected_row_index(st);
    if (idx >= 0)
        procs_ensure_visible(st, idx);
}

void procs_jump_alert(MainWindow& w, ProcessesViewState& st)
{
    const std::vector<core::Alert> alerts = w.active_alerts();
    if (alerts.empty())
        return;
    const core::Alert& a = alerts.front();
    st.sort_key = a.kind == core::AlertKind::Cpu ? core::ProcessSortKey::Cpu : core::ProcessSortKey::Memory;
    st.sort_desc = true;
    w.settings().process_sort_key = static_cast<int>(st.sort_key);
    w.settings().process_sort_desc = true;
    w.settings().process_sort_explicit = true;
    w.persist_settings();
    w.clear_search_filter(); // make sure an active filter cannot hide the target
    if (a.pid != 0 && core::find_process(w.snapshot(), a.pid))
        procs_reveal_pid(w, st, a.pid);
    else {
        st.model_valid = false;
        procs_build(w, st);
        w.set_status(L"The alerted process is no longer running.");
    }
}

} // namespace

void MainWindow::reveal_process_pid(uint32_t pid)
{
    procs_reveal_pid(*this, processes_view_, pid);
}

void MainWindow::paint_processes(Canvas& c)
{
    auto& st = processes_view_;
    procs_build(*this, st);
    const Theme& th = theme_;

    // Alerts strip.
    const std::vector<core::Alert> alerts =
        settings_.alerts_enabled ? active_alerts() : std::vector<core::Alert>{};
    if (!alerts.empty() && st.alert_rect.right > st.alert_rect.left) {
        const COLORREF bg = blend_color(th.card, th.warn, 0.18);
        const COLORREF edge = blend_color(bg, th.warn, th.dark ? 0.30 : 0.38);
        c.boxed(st.alert_rect.left, st.alert_rect.top, st.alert_rect.right, st.alert_rect.bottom, s(6), bg, edge);
        c.text(fonts_.small_strong, procs_alert_text(alerts.front()),
               RECT{ st.alert_rect.left + s(12), st.alert_rect.top, st.alert_view.left - s(8), st.alert_rect.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, procs_warn_fg(th));
        paint_btn(c, st.alert_view, L"View", ButtonKind::Link, rect_contains(st.alert_view, mouse_), false);
    }

    // ProBalance notice strip with an Exclude affordance.
    if (st.notice_rect.right > st.notice_rect.left && !automation_notice().empty()) {
        const COLORREF bg = blend_color(th.card, th.accent, th.dark ? 0.20 : 0.12);
        const COLORREF edge = blend_color(bg, th.accent, th.dark ? 0.34 : 0.30);
        c.boxed(st.notice_rect.left, st.notice_rect.top, st.notice_rect.right, st.notice_rect.bottom, s(6), bg, edge);
        c.text(fonts_.small_strong, automation_notice(),
               RECT{ st.notice_rect.left + s(12), st.notice_rect.top, st.notice_exclude.left - s(8),
                     st.notice_rect.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        paint_btn(c, st.notice_exclude, L"Exclude", ButtonKind::Link, rect_contains(st.notice_exclude, mouse_), false);
    }

    // Toolbar.
    const ProcsSel sel = procs_resolve_selection(*this, st);
    const std::vector<ProcsSel> sel_list = procs_resolve_selection_list(*this, st);
    bool any_actionable = false;
    for (const ProcsSel& s : sel_list) {
        if (!s.is_protected)
            any_actionable = true;
    }
    const std::vector<RECT> view_pills = { st.toggle_list, st.toggle_tree };
    const std::vector<std::wstring> view_labels = { L"List", L"Tree" };
    paint_segmented(c, view_pills, view_labels, st.tree_mode ? 1 : 0, mouse_);
    paint_btn(c, st.toggle_expand_all, st.all_expanded ? L"Collapse all" : L"Expand all",
              ButtonKind::Neutral, rect_contains(st.toggle_expand_all, mouse_), false);
    paint_btn(c, st.btn_run, L"Run new task", ButtonKind::Accent, rect_contains(st.btn_run, mouse_), false);
    paint_btn(c, st.btn_end, sel_list.size() > 1 ? L"End tasks" : L"End task", ButtonKind::Neutral,
              rect_contains(st.btn_end, mouse_), !any_actionable);
    paint_btn(c, st.btn_eff, L"Efficiency mode", ButtonKind::Neutral, rect_contains(st.btn_eff, mouse_),
              !(any_actionable));
    paint_btn(c, st.btn_more, L"More \u25BE", ButtonKind::Neutral, rect_contains(st.btn_more, mouse_), false);

    // Card + header.
    paint_card(c, st.card);
    if (st.header_row.bottom > st.header_row.top) {
        const COLORREF hbg = style_header_bg(th);
        c.round_fill(st.card.left + 1, st.card.top + 1, st.card.right - 1, st.header_row.bottom + s(8), s(7), hbg);
        c.fill_rect(st.card.left + 1, st.card.top + s(8), st.card.right - 1, st.header_row.bottom, hbg);
        c.fill_rect(st.card.left + 1, st.header_row.bottom, st.card.right - 1, st.header_row.bottom + 1, th.border);
    }
    {
        const int table_clip_r = st.track.left - s(2);
        c.set_clip(st.card.left + 1, st.header_row.top, table_clip_r, st.header_row.bottom + 1);
        for (int k = 0; k < st.visible_count; ++k) {
            const int col = st.visible_order[k];
            RECT cell = st.col_rects[col];
            if (cell.right <= st.card.left || cell.left >= table_clip_r)
                continue;
            const bool active = st.sort_key == kProcsSortKeys[col];
            const bool right = col >= 2;
            const bool dragging = st.reorder_drag_col == col;
            if (dragging) {
                c.round_fill(cell.left + s(1), cell.top + s(2), cell.right - s(1), cell.bottom - s(2), s(4),
                             style_selected_side(th));
            }
            RECT tr = cell;
            tr.left += s(8);
            tr.right -= s(8);
            RECT chev{ 0, cell.top, 0, cell.bottom };
            if (active) {
                if (right) {
                    chev = RECT{ tr.right - s(14), cell.top, tr.right, cell.bottom };
                    tr.right -= s(16);
                } else {
                    const int tw = static_cast<int>(c.text_size(fonts_.column, kProcsHeaders[col]).cx);
                    const int cl = tr.left + tw + s(4);
                    chev = RECT{ cl, cell.top, cl + s(14), cell.bottom };
                }
            }
            c.text(fonts_.column, kProcsHeaders[col], tr,
                   (right ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   dragging ? th.accent : (active ? th.text : th.text2));
            if (active) {
                c.text(fonts_.icons_small, st.sort_desc ? glyph::kChevronDown : glyph::kChevronUp, chev,
                       DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
            }
        }
        // Subtle 1px column dividers at the exact resize/hit-test geometry.
        if (st.header_row.bottom > st.header_row.top) {
            const COLORREF hbg = style_header_bg(th);
            const int dy0 = st.header_row.top + s(6);
            const int dy1 = st.header_row.bottom - s(6);
            for (int k = 0; k < st.divider_count; ++k) {
                const int x = st.divider_x[k];
                if (x <= st.card.left || x >= table_clip_r)
                    continue;
                const bool hot = st.hover_divider == k || (st.drag_resize && st.drag_divider == k);
                if (hot)
                    c.fill_rect(x - s(1), dy0, x + s(1), dy1, blend_color(hbg, th.accent, 0.70));
                else
                    c.fill_rect(x, dy0, x + 1, dy1, blend_color(hbg, th.border, 0.85));
            }
        }
        c.clear_clip();
    }

    // Rows.
    if (st.rows.empty()) {
        if (snapshot_.processes.empty()) {
            paint_empty(c, st.list_area, L"No processes", L"Process data will appear after the first sample.");
        } else {
            paint_empty(c, st.list_area, L"No matching processes", L"Try a different search or clear the filter.");
        }
    } else {
        c.set_clip(st.list_area.left, st.list_area.top, st.track.left - s(2), st.list_area.bottom);
        const int name_left = st.col_rects[0].left + s(8);
        const int row_bg_left = st.card.left + s(6);
        const int row_bg_right = st.track.left - s(4);
        for (size_t ri = 0; ri < st.rows.size(); ++ri) {
            const ProcessesViewState::Row& row = st.rows[ri];
            const int y = st.list_area.top + row.top - st.scroll;
            const int h = row.bottom - row.top;
            if (y + h <= st.list_area.top || y >= st.list_area.bottom)
                continue;
            if (row.kind == 0) {
                const int ci = row.category < 0 ? 0 : (row.category > 2 ? 2 : row.category);
                const std::wstring label = std::wstring(kProcsCatNames[ci]) + L" (" + std::to_wstring(st.category_counts[ci]) + L")";
                c.text(fonts_.small_strong, label, RECT{ name_left, y, st.track.left - s(18), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
                continue;
            }
            const bool selected = procs_row_selected(st, row);
            const int cy = static_cast<int>(mouse_.y) - st.list_area.top + st.scroll;
            const bool hover = rect_contains(st.list_area, mouse_) && cy >= row.top && cy < row.bottom;
            const COLORREF row_base = selected ? style_current_row(th) : (hover ? style_hover_card(th) : th.card);
            if (selected || hover) {
                c.round_fill(row_bg_left, y + s(1), row_bg_right, y + h - s(1), s(5), row_base);
            }
            if (row.kind == 1) {
                const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
                const bool has_chev = procs_group_has_children(g);
                const bool exp = has_chev && st.expanded.count(g.main_pid) != 0;
                const ProcsNameLayout nl =
                    procs_name_layout(*this, st.col_rects[0].left, y, h, false, 0, has_chev, false);
                if (has_chev) {
                    c.text(fonts_.icons_small, exp ? glyph::kChevronDown : glyph::kChevronRight,
                           nl.chevron_glyph, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
                }
                const ProcsIconInfo ii = procs_icon_for_group(snapshot_, g);
                const platform::ProcessIconPtr icon =
                    ii.key.empty() ? nullptr : platform::icon_get(ii.key, ii.path, ii.window);
                paint_process_icon(c, th, fonts_, nl.icon, icon, ii.fallback);
                const std::wstring label = g.display_name.empty() ? g.name : g.display_name;
                c.text(fonts_.body, label, RECT{ nl.text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                const bool net_known = procs_net_known(snapshot_, g);
                for (int col = 2; col < kProcsColCount; ++col) {
                    if ((st.col_mask & (1u << col)) == 0)
                        continue;
                    const ProcsCell v = procs_group_cell(*this, g, net_known, col);
                    procs_draw_cell(c, th, fonts_.body, st.col_rects[col], y, h, col, v, row_base);
                }
            } else if (row.kind == 3) {
                if (row.tree_node < 0 || row.tree_node >= static_cast<int>(st.tree.nodes.size()))
                    continue;
                const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(row.tree_node)];
                const core::ProcessInfo& p = snapshot_.processes[static_cast<size_t>(node.process_index)];
                const bool has_chev = procs_node_expandable(st, node);
                const ProcsNameLayout nl =
                    procs_name_layout(*this, st.col_rects[0].left, y, h, true, row.depth, has_chev, false);
                if (has_chev) {
                    const bool exp = procs_tree_effective_expanded(*this, st, node.pid);
                    c.text(fonts_.icons_small, exp ? glyph::kChevronDown : glyph::kChevronRight,
                           nl.chevron_glyph, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
                }
                const ProcsIconInfo ii = procs_icon_for_process(snapshot_, p);
                const platform::ProcessIconPtr icon =
                    ii.key.empty() ? nullptr : platform::icon_get(ii.key, ii.path, ii.window);
                paint_process_icon(c, th, fonts_, nl.icon, icon, ii.fallback);
                const std::wstring label = p.name.empty() ? p.display_name : p.name;
                c.text(fonts_.small, label, RECT{ nl.text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                for (int col = 2; col < kProcsColCount; ++col) {
                    if ((st.col_mask & (1u << col)) == 0)
                        continue;
                    const ProcsCell v = procs_tree_cell(*this, node, col);
                    procs_draw_cell(c, th, fonts_.small, st.col_rects[col], y, h, col, v, row_base);
                }
            } else {
                const core::ProcessInfo* p = core::find_process(snapshot_, row.pid);
                if (!p)
                    continue;
                const ProcsNameLayout nl =
                    procs_name_layout(*this, st.col_rects[0].left, y, h, false, 0, false, true);
                const ProcsIconInfo ii = procs_icon_for_process(snapshot_, *p);
                const platform::ProcessIconPtr icon =
                    ii.key.empty() ? nullptr : platform::icon_get(ii.key, ii.path, ii.window);
                paint_process_icon(c, th, fonts_, nl.icon, icon, ii.fallback);
                const std::wstring label = p->name.empty() ? p->display_name : p->name;
                c.text(fonts_.small, label, RECT{ nl.text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                for (int col = 2; col < kProcsColCount; ++col) {
                    if ((st.col_mask & (1u << col)) == 0)
                        continue;
                    const ProcsCell v = procs_proc_cell(*this, *p, col);
                    procs_draw_cell(c, th, fonts_.small, st.col_rects[col], y, h, col, v, row_base);
                }
            }
        }
        c.clear_clip();
    }

    // Scrollbar.
    const bool bar_hover = mouse_.x >= st.track.left - s(4) && mouse_.x <= st.card.right && mouse_.y >= st.track.top &&
                           mouse_.y <= st.track.bottom;
    draw_scrollbar(c, st.track, st.content_h, st.visible_h, st.scroll, bar_hover, st.drag_scroll, th);
}

bool MainWindow::mouse_processes_down(POINT pt, bool right_button)
{
    auto& st = processes_view_;
    procs_build(*this, st);
    if (right_button) {
        if (rect_contains(st.header_row, pt)) {
            const int di = collayout::divider_at(st.divider_x, st.divider_count, pt.x, s(collayout::kDividerGrabLogical));
            if (di >= 0)
                return true; // divider: no header menu
            if (hwnd_) {
                POINT sp = pt;
                ClientToScreen(hwnd_, &sp);
                procs_show_columns_menu(*this, st, sp);
            }
            return true;
        }
        const int ri = procs_row_at(st, pt);
        if (ri < 0)
            return false;
        const ProcessesViewState::Row row = st.rows[static_cast<size_t>(ri)];
        if (row.kind == 0)
            return false;
        const uint32_t rpid = procs_row_pid(st, row);
        if (st.selected_pids.empty() || st.selected_pids.count(rpid) == 0) {
            procs_select_row(*this, st, row);
            st.sel_anchor_row = ri;
        }
        if (hwnd_) {
            POINT sp = pt;
            ClientToScreen(hwnd_, &sp);
            procs_show_popup(*this, st, sp);
        }
        return true;
    }
    if (st.alert_rect.right > st.alert_rect.left && rect_contains(st.alert_view, pt)) {
        procs_jump_alert(*this, st);
        return true;
    }
    if (st.notice_rect.right > st.notice_rect.left && rect_contains(st.notice_exclude, pt)) {
        do_probalance_exclude(automation_notice_pid());
        return true;
    }
    if (rect_contains(st.toggle_list, pt) || rect_contains(st.toggle_tree, pt)) {
        const bool want_tree = rect_contains(st.toggle_tree, pt);
        if (st.tree_mode != want_tree) {
            st.tree_mode = want_tree;
            ++st.expand_version;
            procs_sync_tree_settings(*this, st);
            persist_settings();
            procs_build(*this, st);
            // Keep the primary selection in sync with the rebuilt rows.
            procs_sync_primary(*this, st, -1);
        }
        return true;
    }
    if (rect_contains(st.toggle_expand_all, pt)) {
        if (st.all_expanded) {
            st.expanded.clear();
            st.tree_expanded.clear();
            st.tree_filter_expanded.clear();
            st.tree_filter_collapsed.clear();
        } else {
            for (const core::AppGroup& g : st.display_groups) {
                if (procs_group_has_children(g))
                    st.expanded.insert(g.main_pid);
            }
            if (st.tree_mode) {
                st.tree_filter_collapsed.clear();
                for (const core::TreeNode& node : st.tree.nodes) {
                    if (procs_node_expandable(st, node))
                        st.tree_expanded.insert(node.pid);
                }
            } else {
                core::ProcessTree tmp;
                core::build_process_tree(snapshot(), {}, tmp);
                for (const core::TreeNode& node : tmp.nodes) {
                    if (node.has_children)
                        st.tree_expanded.insert(node.pid);
                }
            }
        }
        st.tree_expand_initialized = true;
        settings().process_tree_expand_set = true;
        procs_sync_tree_settings(*this, st);
        persist_settings();
        ++st.expand_version;
        procs_build(*this, st);
        return true;
    }
    if (rect_contains(st.btn_run, pt)) {
        do_run_task();
        return true;
    }
    const std::vector<ProcsSel> sel_list = procs_resolve_selection_list(*this, st);
    std::vector<core::ProcessIdentity> ids;
    bool any_actionable = false;
    bool any_not_efficient = false;
    for (const ProcsSel& s : sel_list) {
        ids.push_back(s.identity());
        if (!s.is_protected)
            any_actionable = true;
        if (!s.efficient)
            any_not_efficient = true;
    }
    const core::AppGroup* sel_group = procs_selected_group(st);
    const std::wstring group_label =
        sel_group ? (sel_group->display_name.empty() ? sel_group->name : sel_group->display_name) : std::wstring();
    if (rect_contains(st.btn_end, pt)) {
        if (any_actionable)
            do_end_many_ids(ids, false, group_label);
        return true;
    }
    if (rect_contains(st.btn_eff, pt)) {
        if (any_actionable)
            do_efficiency_many_ids(ids, any_not_efficient);
        return true;
    }
    if (rect_contains(st.btn_more, pt)) {
        if (hwnd_) {
            POINT sp{ st.btn_more.left, st.btn_more.bottom };
            ClientToScreen(hwnd_, &sp);
            procs_show_popup(*this, st, sp);
        }
        return true;
    }
    if (rect_contains(st.header_row, pt)) {
        const int di = collayout::divider_at(st.divider_x, st.divider_count, pt.x, s(collayout::kDividerGrabLogical));
        if (di >= 0) {
            const uint64_t now = GetTickCount64();
            const int col = st.divider_col[di];
            const bool dbl = st.last_divider_click_col == col && st.last_divider_click_ms != 0 &&
                             now - st.last_divider_click_ms <= static_cast<uint64_t>(GetDoubleClickTime());
            if (dbl) {
                st.last_divider_click_ms = 0;
                st.last_divider_click_col = -1;
                procs_autofit_column(*this, st, col);
            } else {
                st.last_divider_click_ms = now;
                st.last_divider_click_col = col;
                st.drag_resize = true;
                st.drag_moved = false;
                st.drag_divider = di;
                st.drag_start_x = pt.x;
                for (int i = 0; i < kProcsColCount; ++i)
                    st.drag_base_col_px[i] = std::max(0, static_cast<int>(st.col_rects[i].right - st.col_rects[i].left));
                st.hover_divider = di;
                st.cursor_sizewe = true;
                st.reorder_press_col = -1;
                st.reorder_drag_col = -1;
                st.pending_sort_col = -1;
            }
            return true;
        }
        st.last_divider_click_ms = 0;
        st.last_divider_click_col = -1;
        for (int k = 0; k < st.visible_count; ++k) {
            const int col = st.visible_order[k];
            if (rect_contains(st.col_rects[col], pt)) {
                // Press on a header: a plain click (release without moving) sorts,
                // dragging horizontally reorders the column.
                st.reorder_press_col = col;
                st.reorder_press_pt = pt;
                st.reorder_drag_col = -1;
                st.pending_sort_col = col;
                return true;
            }
        }
        return true;
    }
    if (!rect_contains(st.card, pt))
        return false;
    const RECT bar_zone{ st.track.left - s(4), st.track.top, st.card.right, st.track.bottom };
    if (st.content_h > st.visible_h && rect_contains(bar_zone, pt)) {
        const RECT thumb = scrollbar_thumb_rect(st.track, st.content_h, st.visible_h, st.scroll);
        if (rect_contains(thumb, pt)) {
            st.drag_offset = pt.y - thumb.top;
        } else {
            st.scroll = scrollbar_offset_from_point(st.track, pt, st.content_h, st.visible_h, st.scroll);
            const RECT nt = scrollbar_thumb_rect(st.track, st.content_h, st.visible_h, st.scroll);
            st.drag_offset = pt.y - nt.top;
        }
        st.drag_scroll = true;
        return true;
    }
    const int ri = procs_row_at(st, pt);
    if (ri < 0) {
        // Click on empty list space clears the selection.
        if (rect_contains(st.list_area, pt))
            procs_clear_selection(st);
        const int max_off = scroll_max(st.content_h, st.visible_h);
        if (st.scroll > max_off)
            st.scroll = max_off;
        return true;
    }
    const ProcessesViewState::Row row = st.rows[static_cast<size_t>(ri)];
    if (row.kind == 0)
        return true;
    const bool ctrl = modifier_ctrl_;
    const bool shift = modifier_shift_;
    const uint32_t rpid = procs_row_pid(st, row);
    if (shift && st.sel_anchor_row >= 0 && st.sel_anchor_row < static_cast<int>(st.rows.size()) &&
        procs_selectable_row(st, st.sel_anchor_row)) {
        const int anchor = st.sel_anchor_row;
        const int lo = std::min(anchor, ri), hi = std::max(anchor, ri);
        if (!ctrl) {
            st.selected_pids.clear();
            st.selected_starts.clear();
        }
        for (int i = lo; i <= hi; ++i) {
            if (!procs_selectable_row(st, i))
                continue;
            const uint32_t pid = procs_row_pid(st, st.rows[static_cast<size_t>(i)]);
            if (pid != 0) {
                st.selected_pids.insert(pid);
                procs_record_selected_identity(*this, st, pid);
            }
        }
        procs_sync_primary(*this, st, ri);
    } else if (ctrl) {
        if (st.selected_pids.empty() && st.selected_pid != 0) {
            st.selected_pids.insert(st.selected_pid);
            procs_record_selected_identity(*this, st, st.selected_pid);
        }
        if (st.selected_pids.count(rpid) != 0) {
            st.selected_pids.erase(rpid);
            st.selected_starts.erase(rpid);
            if (st.selected_pids.empty()) {
                st.selected_pid = 0;
                st.selected_group.clear();
                st.sel_anchor_row = -1;
            } else {
                procs_sync_primary(*this, st, -1);
            }
        } else {
            st.selected_pids.insert(rpid);
            procs_record_selected_identity(*this, st, rpid);
            st.sel_anchor_row = ri;
            procs_sync_primary(*this, st, ri);
        }
    } else {
        procs_select_row(*this, st, row);
        st.sel_anchor_row = ri;
    }
    if (row.kind == 1) {
        const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
        const bool has_chev = procs_group_has_children(g);
        const ProcsNameLayout nl =
            procs_name_layout(*this, st.col_rects[0].left, 0, 0, false, 0, has_chev, false);
        const bool chev_click = has_chev && pt.x >= nl.chevron_hit.left && pt.x < nl.chevron_hit.right;
        const uint64_t now = GetTickCount64();
        const bool dbl = has_chev && st.last_click_group == g.main_pid && st.last_click_ms != 0 &&
                         now - st.last_click_ms <= static_cast<uint64_t>(GetDoubleClickTime());
        if (!ctrl && !shift && (chev_click || dbl)) {
            procs_toggle_expand(st, g.main_pid);
            st.last_click_ms = 0;
            st.last_click_group = 0;
        } else {
            st.last_click_ms = now;
            st.last_click_group = has_chev ? g.main_pid : 0;
        }
    } else if (row.kind == 3) {
        const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(row.tree_node)];
        const bool has_chev = procs_node_expandable(st, node);
        const ProcsNameLayout nl =
            procs_name_layout(*this, st.col_rects[0].left, 0, 0, true, row.depth, has_chev, false);
        const bool chev_click = has_chev && pt.x >= nl.chevron_hit.left && pt.x < nl.chevron_hit.right;
        const uint64_t now = GetTickCount64();
        const bool dbl = has_chev && st.last_click_group == node.pid && st.last_click_ms != 0 &&
                         now - st.last_click_ms <= static_cast<uint64_t>(GetDoubleClickTime());
        if (!ctrl && !shift && (chev_click || dbl)) {
            procs_toggle_tree_expand(*this, st, node.pid);
            st.last_click_ms = 0;
            st.last_click_group = 0;
        } else {
            st.last_click_ms = now;
            st.last_click_group = has_chev ? node.pid : 0;
        }
    } else {
        st.last_click_ms = 0;
        st.last_click_group = 0;
    }
    return true;
}

bool MainWindow::mouse_processes_up(POINT pt)
{
    (void)pt;
    auto& st = processes_view_;
    if (st.drag_resize) {
        const bool changed = st.drag_moved;
        st.drag_resize = false;
        st.drag_moved = false;
        st.drag_divider = -1;
        if (changed) {
            procs_sync_settings(*this, st);
            persist_settings();
        }
        return true;
    }
    if (st.reorder_drag_col >= 0) {
        st.reorder_drag_col = -1;
        st.reorder_press_col = -1;
        st.pending_sort_col = -1;
        procs_sync_settings(*this, st);
        persist_settings();
        return true;
    }
    if (st.reorder_press_col >= 0) {
        const int col = st.pending_sort_col >= 0 ? st.pending_sort_col : st.reorder_press_col;
        st.reorder_press_col = -1;
        st.pending_sort_col = -1;
        if (col >= 0)
            procs_sort_by(*this, st, col);
        return true;
    }
    if (st.drag_scroll) {
        st.drag_scroll = false;
        return true;
    }
    return false;
}

bool MainWindow::mouse_processes_move(POINT pt)
{
    auto& st = processes_view_;
    if (st.drag_resize) {
        procs_build(*this, st);
        const int di = st.drag_divider;
        if (di < 0 || di >= st.divider_count) {
            st.drag_resize = false;
            st.drag_moved = false;
            st.drag_divider = -1;
            return false;
        }
        if (!st.drag_moved) {
            const int moved_x = static_cast<int>(pt.x) - st.drag_start_x;
            if (moved_x > -s(4) && moved_x < s(4))
                return false;
            st.drag_moved = true;
            procs_materialize_widths(*this, st);
            procs_build(*this, st);
        }
        const int col = st.divider_col[di];
        const int dx = static_cast<int>(pt.x) - st.drag_start_x;
        const int base = st.drag_base_col_px[col];
        const int min_px = procs_col_min_px(*this, col);
        const int max_px = s(collayout::kMaxWidthLogical);
        const int new_px = std::max(min_px, std::min(max_px, base + dx));
        const int logical = std::max(kProcsMinWidths[col],
                                     std::min(collayout::kMaxWidthLogical, collayout::px_to_logical(new_px, dpi_)));
        st.col_widths[col] = logical;
        procs_build(*this, st);
        return true;
    }
    if (st.reorder_press_col >= 0) {
        procs_build(*this, st);
        const int pressed = st.reorder_press_col;
        if (st.reorder_drag_col < 0) {
            const int ddx = static_cast<int>(pt.x) - static_cast<int>(st.reorder_press_pt.x);
            if (ddx > -s(5) && ddx < s(5))
                return false;
            st.reorder_drag_col = pressed;
            st.pending_sort_col = -1;
        }
        // Live reorder: the dragged column follows the pointer between the
        // centres of the other visible columns.
        int seq[kProcsColCount];
        int n = 0;
        for (int k = 0; k < st.visible_count; ++k) {
            if (st.visible_order[k] != pressed)
                seq[n++] = st.visible_order[k];
        }
        int target = 0;
        for (int k = 0; k < n; ++k) {
            const RECT r = st.col_rects[seq[k]];
            if (pt.x > (r.left + r.right) / 2)
                ++target;
        }
        int newseq[kProcsColCount];
        int m = 0;
        bool placed = false;
        for (int k = 0; k < n; ++k) {
            if (k == target) {
                newseq[m++] = pressed;
                placed = true;
            }
            newseq[m++] = seq[k];
        }
        if (!placed)
            newseq[m++] = pressed;
        bool changed = false;
        for (int k = 0; k < st.visible_count; ++k) {
            if (st.visible_order[k] != newseq[k])
                changed = true;
        }
        if (changed) {
            int vi = 0;
            for (int k = 0; k < kProcsColCount; ++k) {
                if ((st.col_mask & (1u << st.col_order[k])) != 0 && vi < m)
                    st.col_order[k] = newseq[vi++];
            }
            procs_sync_settings(*this, st);
            procs_build(*this, st);
        }
        return changed;
    }
    if (!st.drag_scroll) {
        procs_build(*this, st);
        const int di = rect_contains(st.header_row, pt)
                           ? collayout::divider_at(st.divider_x, st.divider_count, pt.x, s(collayout::kDividerGrabLogical))
                           : -1;
        const bool changed = di != st.hover_divider;
        st.hover_divider = di;
        st.cursor_sizewe = di >= 0;
        return changed;
    }
    procs_build(*this, st);
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (max_off <= 0)
        return false;
    const int track_h = static_cast<int>(st.track.bottom - st.track.top);
    const RECT thumb0 = scrollbar_thumb_rect(st.track, st.content_h, st.visible_h, 0);
    const int thumb_h = static_cast<int>(thumb0.bottom - thumb0.top);
    const int usable = track_h - thumb_h;
    if (usable <= 0) {
        st.scroll = 0;
        return true;
    }
    const int y = pt.y - st.drag_offset - static_cast<int>(st.track.top);
    int off = static_cast<int>((static_cast<long long>(y) * max_off + usable / 2) / usable);
    if (off < 0)
        off = 0;
    if (off > max_off)
        off = max_off;
    if (off == st.scroll)
        return false;
    st.scroll = off;
    return true;
}

bool MainWindow::wheel_processes(int delta, POINT pt)
{
    auto& st = processes_view_;
    procs_build(*this, st);
    if (!rect_contains(lt_.page_area, pt))
        return false;
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (max_off <= 0)
        return false;
    const int steps = delta / WHEEL_DELTA;
    int off = st.scroll - steps * s(34) * 3;
    if (off < 0)
        off = 0;
    if (off > max_off)
        off = max_off;
    if (off == st.scroll)
        return false;
    st.scroll = off;
    return true;
}

bool MainWindow::key_processes_down(UINT vk, bool ctrl, bool shift)
{
    (void)ctrl;
    (void)shift;
    auto& st = processes_view_;
    procs_build(*this, st);
    if (st.rows.empty())
        return false;
    const int cur = procs_selected_row_index(st);
    int target = -1;
    switch (vk) {
    case VK_DOWN:
    case VK_UP: {
        const int dir = vk == VK_DOWN ? 1 : -1;
        int i = cur;
        do {
            i += dir;
        } while (i >= 0 && i < static_cast<int>(st.rows.size()) && !procs_selectable_row(st, i));
        if (i >= 0 && i < static_cast<int>(st.rows.size()))
            target = i;
        break;
    }
    case VK_HOME:
        for (int i = 0; i < static_cast<int>(st.rows.size()); ++i) {
            if (procs_selectable_row(st, i)) {
                target = i;
                break;
            }
        }
        break;
    case VK_END:
        for (int i = static_cast<int>(st.rows.size()) - 1; i >= 0; --i) {
            if (procs_selectable_row(st, i)) {
                target = i;
                break;
            }
        }
        break;
    case VK_PRIOR:
    case VK_NEXT: {
        const int dir = vk == VK_NEXT ? 1 : -1;
        if (cur >= 0) {
            const int want = std::max(1, st.visible_h / std::max(1, s(34)) - 1);
            int i = cur;
            int moved = 0;
            while (moved < want) {
                int j = i + dir;
                while (j >= 0 && j < static_cast<int>(st.rows.size()) && !procs_selectable_row(st, j))
                    j += dir;
                if (j < 0 || j >= static_cast<int>(st.rows.size()))
                    break;
                i = j;
                ++moved;
            }
            if (i != cur)
                target = i;
        } else if (dir > 0) {
            for (int i = 0; i < static_cast<int>(st.rows.size()); ++i) {
                if (procs_selectable_row(st, i)) {
                    target = i;
                    break;
                }
            }
        }
        break;
    }
    case VK_LEFT:
        if (cur >= 0 && st.rows[static_cast<size_t>(cur)].kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(st.rows[static_cast<size_t>(cur)].group_index)];
            if (procs_group_has_children(g) && st.expanded.count(g.main_pid) != 0) {
                procs_toggle_expand(st, g.main_pid);
                procs_build(*this, st);
                return true;
            }
        }
        if (cur >= 0 && st.rows[static_cast<size_t>(cur)].kind == 3) {
            const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(st.rows[static_cast<size_t>(cur)].tree_node)];
            if (procs_node_expandable(st, node) && procs_tree_effective_expanded(*this, st, node.pid)) {
                procs_toggle_tree_expand(*this, st, node.pid);
                procs_build(*this, st);
                return true;
            }
        }
        return false;
    case VK_RIGHT:
        if (cur >= 0 && st.rows[static_cast<size_t>(cur)].kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(st.rows[static_cast<size_t>(cur)].group_index)];
            if (procs_group_has_children(g) && st.expanded.count(g.main_pid) == 0) {
                procs_toggle_expand(st, g.main_pid);
                procs_build(*this, st);
                return true;
            }
        }
        if (cur >= 0 && st.rows[static_cast<size_t>(cur)].kind == 3) {
            const core::TreeNode& node = st.tree.nodes[static_cast<size_t>(st.rows[static_cast<size_t>(cur)].tree_node)];
            if (procs_node_expandable(st, node) && !procs_tree_effective_expanded(*this, st, node.pid)) {
                procs_toggle_tree_expand(*this, st, node.pid);
                procs_build(*this, st);
                return true;
            }
        }
        return false;
    default:
        return false;
    }
    if (target < 0)
        return false;
    procs_select_row(*this, st, st.rows[static_cast<size_t>(target)]);
    st.sel_anchor_row = target;
    procs_ensure_visible(st, target);
    return true;
}
