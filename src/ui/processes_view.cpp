#include "main_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

#include "../core/filter.h"
#include "../core/format.h"
#include "../platform/process_actions.h"
#include "../platform/storage.h"
#include "column_layout.h"
#include "file_dialog.h"

namespace {

const wchar_t* const kProcsCatNames[3] = { L"Apps", L"Background processes", L"Windows processes" };

// Processes table column model (7 columns, index = column id).
// Name (0) is always visible and fills the leftover width; columns 1..6 are
// right-anchored with fixed logical widths (overridable per column).
constexpr int kProcsColCount = 7;
const wchar_t* const kProcsHeaders[kProcsColCount] = { L"NAME", L"STATUS", L"CPU", L"MEMORY", L"DISK", L"NETWORK", L"GPU" };
const wchar_t* const kProcsMenuLabels[kProcsColCount] = { L"Name", L"Status", L"CPU", L"Memory", L"Disk", L"Network", L"GPU" };
const int kProcsDefaultWidths[kProcsColCount] = { 0, 96, 64, 104, 84, 76, 58 };
// Generous minimums: every column can be shrunk well below its default.
const int kProcsMinWidths[kProcsColCount] = { 76, 40, 30, 44, 36, 44, 30 };
const uint32_t kProcsDefaultMask = 0x7Fu;
const core::ProcessSortKey kProcsSortKeys[kProcsColCount] = {
    core::ProcessSortKey::Name,  core::ProcessSortKey::Status, core::ProcessSortKey::Cpu,
    core::ProcessSortKey::Memory, core::ProcessSortKey::Disk,  core::ProcessSortKey::Net,
    core::ProcessSortKey::Gpu
};

int procs_col_min_px(const MainWindow& w, int col)
{
    return w.s(kProcsMinWidths[col]);
}

void procs_sync_settings(MainWindow& w, const ProcessesViewState& st)
{
    w.settings().process_col_mask = st.col_mask | 1u;
    for (int i = 0; i < kProcsColCount; ++i) {
        w.settings().process_col_widths[i] = st.col_widths[i];
        w.settings().process_col_order[i] = st.col_order[i];
    }
}

void procs_build(MainWindow& w, ProcessesViewState& st);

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
    std::wstring name;
    std::wstring path;
    bool is_protected = false;
    bool suspended = false;
    bool efficient = false;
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
    default: return t.accent;
    }
}

COLORREF procs_eco_fg(const Theme& t) { return t.dark ? t.good : blend_color(t.good, t.text, 0.30); }
COLORREF procs_eco_bg(const Theme& t) { return blend_color(t.card, t.good, t.dark ? 0.22 : 0.16); }
COLORREF procs_warn_fg(const Theme& t) { return t.dark ? t.warn : blend_color(t.warn, t.text, 0.42); }
COLORREF procs_warn_bg(const Theme& t) { return blend_color(t.card, t.warn, t.dark ? 0.24 : 0.18); }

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
    default:
        break;
    }
    return out;
}

void procs_draw_badges(Canvas& c, MainWindow& w, uint32_t flags, int right_x, int mid_y)
{
    const Theme& th = w.theme();
    if ((flags & core::ProcessFlags::Suspended) != 0) {
        int left = right_x;
        w.paint_badge(c, right_x, mid_y, L"Suspended", procs_warn_fg(th), procs_warn_bg(th), &left);
        right_x = left - c.s(4);
    }
    if ((flags & core::ProcessFlags::Efficient) != 0)
        w.paint_badge(c, right_x, mid_y, L"Eco", procs_eco_fg(th), procs_eco_bg(th), nullptr);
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

void procs_build(MainWindow& w, ProcessesViewState& st)
{
    if (!st.initialized) {
        st.initialized = true;
        int k = w.settings().process_sort_key;
        bool desc = w.settings().process_sort_desc;
        // Factory default (1/true) predates the finalized ProcessSortKey enum; the
        // page default is CPU descending.
        if (k == 1 && desc)
            k = static_cast<int>(core::ProcessSortKey::Cpu);
        if (k >= 0 && k <= static_cast<int>(core::ProcessSortKey::Path)) {
            st.sort_key = static_cast<core::ProcessSortKey>(k);
            st.sort_desc = desc;
        } else {
            st.sort_key = core::ProcessSortKey::Cpu;
            st.sort_desc = true;
        }
        st.col_mask = collayout::sanitize_mask(w.settings().process_col_mask, kProcsDefaultMask, kProcsColCount);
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

    // Toolbar (right aligned).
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

    st.card = RECT{ area.left, y + w.s(40), area.right, std::max(static_cast<int>(area.bottom), y + w.s(120)) };
    st.header_row = RECT{ st.card.left + 1, st.card.top + 1, st.card.right - 1, st.card.top + 1 + w.s(28) };
    st.list_area = RECT{ st.card.left + 1, st.header_row.bottom + 1, st.card.right - 1,
                         std::max(static_cast<int>(st.header_row.bottom) + 1, static_cast<int>(st.card.bottom) - 1) };
    const int trk_r = st.card.right - w.s(kScrollTrackInset);
    const int trk_l = trk_r - w.s(kScrollTrackWidth);
    st.track = RECT{ trk_l, st.list_area.top + w.s(4), trk_r,
                     std::max(static_cast<int>(st.list_area.top) + w.s(4), static_cast<int>(st.list_area.bottom) - w.s(4)) };

    procs_layout(w, st);

    // ---- model: filtered groups per category (+ synthesized orphans)
    const ProcessFilter filter = parse_filter(w.search_text());
    const bool filtering = !filter.empty();
    std::vector<core::AppGroup> cats[3];
    std::unordered_set<uint32_t> covered;
    for (const core::AppGroup& g : w.snapshot().groups) {
        if (g.pids.empty())
            continue;
        bool any = false;
        for (uint32_t pid : g.pids) {
            const core::ProcessInfo* p = core::find_process(w.snapshot(), pid);
            if (!p)
                continue;
            covered.insert(pid);
            if (!filtering || matches_process(filter, *p))
                any = true;
        }
        if (!any)
            continue;
        const int ci = g.category == core::ProcessCategory::App ? 0
                       : (g.category == core::ProcessCategory::Background ? 1 : 2);
        cats[ci].push_back(g);
    }
    for (const core::ProcessInfo& p : w.snapshot().processes) {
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
        const int ci = p.category == core::ProcessCategory::App ? 0
                       : (p.category == core::ProcessCategory::Background ? 1 : 2);
        cats[ci].push_back(g);
    }
    for (int ci = 0; ci < 3; ++ci)
        core::sort_groups(cats[ci], st.sort_key, st.sort_desc);

    st.display_groups.clear();
    st.category_counts[0] = st.category_counts[1] = st.category_counts[2] = 0;
    st.rows.clear();
    int ry = 0;
    const int cat_h = w.s(28);
    const int row_h = w.s(34);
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
            if (g.pids.size() > 1 && st.expanded.count(g.main_pid) != 0) {
                for (uint32_t pid : g.pids) {
                    if (pid == g.main_pid)
                        continue;
                    const core::ProcessInfo* p = core::find_process(w.snapshot(), pid);
                    if (!p)
                        continue;
                    if (filtering && !matches_process(filter, *p))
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
    st.content_h = ry;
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
            if (row.kind == 1) {
                const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
                if (g.pids.size() > 1)
                    extra += w.s(20);
                const std::wstring label = g.display_name.empty() ? g.name : g.display_name;
                need = std::max(need, static_cast<int>(text_measure(f.body, label).cx) + extra);
            } else {
                const core::ProcessInfo* p = core::find_process(snap, row.pid);
                if (!p)
                    continue;
                const std::wstring label = p->name.empty() ? p->display_name : p->name;
                need = std::max(need, static_cast<int>(text_measure(f.small, label).cx) + extra + w.s(20));
            }
        } else if (col == 1) {
            uint32_t flags = 0;
            if (row.kind == 1) {
                flags = st.display_groups[static_cast<size_t>(row.group_index)].status_flags;
            } else {
                const core::ProcessInfo* p = core::find_process(snap, row.pid);
                if (!p)
                    continue;
                flags = p->flags;
            }
            int bw = 0;
            if ((flags & core::ProcessFlags::Suspended) != 0)
                bw += static_cast<int>(text_measure(f.small_strong, L"Suspended").cx) + w.s(16);
            if ((flags & core::ProcessFlags::Efficient) != 0) {
                if (bw > 0)
                    bw += w.s(4);
                bw += static_cast<int>(text_measure(f.small_strong, L"Eco").cx) + w.s(16);
            }
            if (bw > 0)
                need = std::max(need, bw + w.s(12));
        } else if (row.kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
            const std::wstring text = procs_group_cell(w, g, procs_net_known(snap, g), col).text;
            need = std::max(need, static_cast<int>(text_measure(f.body, text).cx) + w.s(12));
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
    if (col < 0 || col >= kProcsColCount)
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
    if (col <= 0 || col >= kProcsColCount)
        return; // Name is always visible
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
    const int cmd = collayout::columns_popup_menu(hwnd, kProcsMenuLabels, kProcsColCount, st.col_mask, screen_pt);
    if (cmd == 0)
        return;
    if (cmd >= static_cast<int>(collayout::kMenuColBase) && cmd < static_cast<int>(collayout::kMenuColBase) + kProcsColCount) {
        procs_toggle_column(w, st, cmd - static_cast<int>(collayout::kMenuColBase));
    } else if (cmd == static_cast<int>(collayout::kMenuAutoFitAll)) {
        procs_autofit_all(w, st);
    } else if (cmd == static_cast<int>(collayout::kMenuResetDefaults)) {
        procs_reset_columns(w, st);
    }
}

bool procs_row_selected(const ProcessesViewState& st, const ProcessesViewState::Row& row)
{
    if (row.kind == 1) {
        const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
        if (!st.selected_group.empty())
            return g.name == st.selected_group;
        return st.selected_pid != 0 && g.main_pid == st.selected_pid;
    }
    if (row.kind == 2)
        return st.selected_group.empty() && st.selected_pid != 0 && row.pid == st.selected_pid;
    return false;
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

void procs_select_row(ProcessesViewState& st, const ProcessesViewState::Row& row)
{
    if (row.kind == 1) {
        const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
        st.selected_group = g.name;
        st.selected_pid = g.main_pid;
    } else if (row.kind == 2) {
        st.selected_group.clear();
        st.selected_pid = row.pid;
    }
}

void procs_toggle_expand(ProcessesViewState& st, uint32_t main_pid)
{
    if (st.expanded.count(main_pid) != 0)
        st.expanded.erase(main_pid);
    else
        st.expanded.insert(main_pid);
}

ProcsSel procs_resolve_selection(MainWindow& w, const ProcessesViewState& st)
{
    ProcsSel out;
    const core::AppGroup* grp = nullptr;
    if (!st.selected_group.empty()) {
        for (const core::AppGroup& g : st.display_groups) {
            if (g.name == st.selected_group) {
                grp = &g;
                break;
            }
        }
    } else if (st.selected_pid != 0) {
        for (const core::AppGroup& g : st.display_groups) {
            if (g.main_pid == st.selected_pid) {
                grp = &g;
                break;
            }
        }
    }
    const core::ProcessInfo* p = nullptr;
    if (grp) {
        p = core::find_process(w.snapshot(), grp->main_pid);
        out.pid = grp->main_pid;
        out.name = grp->display_name.empty() ? grp->name : grp->display_name;
    } else if (st.selected_pid != 0) {
        p = core::find_process(w.snapshot(), st.selected_pid);
        out.pid = st.selected_pid;
        if (p)
            out.name = p->display_name.empty() ? p->name : p->display_name;
    }
    if (!p)
        return out;
    out.valid = true;
    out.path = p->path;
    out.is_protected = core::is_protected_process(*p);
    out.suspended = (p->flags & core::ProcessFlags::Suspended) != 0;
    out.efficient = (p->flags & core::ProcessFlags::Efficient) != 0;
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
    csv += L"Category,Name,PID,Status,CPU %,Memory bytes,Disk bytes/s,Network known,Network bytes/s,GPU %\r\n";
    const core::Snapshot& snap = w.snapshot();
    for (const ProcessesViewState::Row& row : st.rows) {
        if (row.kind == 0)
            continue;
        std::wstring cat;
        std::wstring name;
        uint32_t pid = row.pid;
        std::wstring status;
        double cpu = 0.0, gpu = 0.0;
        uint64_t mem = 0, disk = 0, net = 0;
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
        }
        csv += procs_csv_field(cat) + L"," + procs_csv_field(name) + L"," + std::to_wstring(pid) + L"," +
               procs_csv_field(status) + L"," + core::format_percent(cpu, 1) + L"," + std::to_wstring(mem) + L"," +
               std::to_wstring(disk) + L"," + (net_known ? L"1" : L"0") + L"," +
               (net_known ? std::to_wstring(net) : std::wstring()) + L"," + core::format_percent(gpu, 1) + L"\r\n";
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

void procs_handle_action(MainWindow& w, ProcessesViewState& st, int cmd, const ProcsSel& sel)
{
    switch (cmd) {
    case 1:
        if (sel.valid)
            w.do_suspend(sel.pid, !sel.suspended);
        break;
    case 21:
        if (sel.valid)
            w.do_priority(sel.pid, 0x20);
        break;
    case 22:
        if (sel.valid)
            w.do_priority(sel.pid, 0x4000);
        break;
    case 23:
        if (sel.valid)
            w.do_priority(sel.pid, 0x80);
        break;
    case 3:
        if (sel.valid)
            w.do_end_task(sel.pid, sel.name, true);
        break;
    case 4:
        if (sel.valid)
            w.do_dump(sel.pid);
        break;
    case 5:
        if (sel.valid) {
            const ActionResult res = action_analyze_wait_chain(sel.pid);
            if (!res.message.empty())
                w.set_status(res.message);
            else if (res.ok)
                w.set_status(L"Wait chain analysis completed for " + sel.name + L".");
            else
                w.set_status(L"Could not analyze the wait chain.");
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
    default:
        break;
    }
}

void procs_show_popup(MainWindow& w, ProcessesViewState& st, POINT screen_pt)
{
    HWND hwnd = w.hwnd();
    if (!hwnd)
        return;
    const ProcsSel sel = procs_resolve_selection(w, st);
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    if (sel.valid) {
        AppendMenuW(menu, MF_STRING, 1, sel.suspended ? L"Resume" : L"Suspend");
        HMENU prio = CreatePopupMenu();
        if (prio) {
            AppendMenuW(prio, MF_STRING, 21, L"Normal");
            AppendMenuW(prio, MF_STRING, 22, L"Below normal");
            AppendMenuW(prio, MF_STRING, 23, L"High");
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(prio), L"Priority");
        }
        AppendMenuW(menu, MF_STRING, 3, L"End process tree");
        AppendMenuW(menu, MF_STRING, 4, L"Create dump");
        AppendMenuW(menu, MF_STRING, 5, L"Analyze wait chain");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 6, L"Open file location");
        AppendMenuW(menu, MF_STRING, 7, L"Properties");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, 8, L"Export CSV");
    if (sel.valid && sel.is_protected) {
        EnableMenuItem(menu, 1, MF_BYCOMMAND | MF_GRAYED);
        EnableMenuItem(menu, 3, MF_BYCOMMAND | MF_GRAYED);
        EnableMenuItem(menu, 4, MF_BYCOMMAND | MF_GRAYED);
    }
    const int cmd = static_cast<int>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                                    screen_pt.x, screen_pt.y, 0, hwnd, nullptr));
    DestroyMenu(menu);
    if (cmd != 0)
        procs_handle_action(w, st, cmd, sel);
}

void procs_sort_by(MainWindow& w, ProcessesViewState& st, int col)
{
    core::ProcessSortKey key = core::ProcessSortKey::Name;
    switch (col) {
    case 0: key = core::ProcessSortKey::Name; break;
    case 1: key = core::ProcessSortKey::Status; break;
    case 2: key = core::ProcessSortKey::Cpu; break;
    case 3: key = core::ProcessSortKey::Memory; break;
    case 4: key = core::ProcessSortKey::Disk; break;
    case 5: key = core::ProcessSortKey::Net; break;
    case 6: key = core::ProcessSortKey::Gpu; break;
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
    w.persist_settings();
}

void procs_reveal_pid(MainWindow& w, ProcessesViewState& st, uint32_t pid)
{
    st.selected_pid = pid;
    st.selected_group.clear();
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
            st.expanded.insert(g.main_pid);
            break;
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
    w.persist_settings();
    if (a.pid != 0 && core::find_process(w.snapshot(), a.pid))
        procs_reveal_pid(w, st, a.pid);
    else
        procs_build(w, st);
}

} // namespace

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

    // Toolbar.
    const ProcsSel sel = procs_resolve_selection(*this, st);
    paint_btn(c, st.btn_run, L"Run new task", ButtonKind::Accent, rect_contains(st.btn_run, mouse_), false);
    paint_btn(c, st.btn_end, L"End task", ButtonKind::Neutral, rect_contains(st.btn_end, mouse_),
              !(sel.valid && !sel.is_protected));
    paint_btn(c, st.btn_eff, L"Efficiency mode", ButtonKind::Neutral, rect_contains(st.btn_eff, mouse_),
              !(sel.valid && !sel.is_protected));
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
                const bool has_chev = g.pids.size() > 1;
                const bool exp = has_chev && st.expanded.count(g.main_pid) != 0;
                if (has_chev) {
                    c.text(fonts_.icons_small, exp ? glyph::kChevronDown : glyph::kChevronRight,
                           RECT{ name_left, y, name_left + s(16), y + h },
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
                }
                const int text_left = name_left + (has_chev ? s(20) : 0);
                const std::wstring label = g.display_name.empty() ? g.name : g.display_name;
                c.text(fonts_.body, label, RECT{ text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                if ((st.col_mask & (1u << 1)) != 0)
                    procs_draw_badges(c, *this, g.status_flags, st.col_rects[1].right - s(8), y + h / 2);
                const bool net_known = procs_net_known(snapshot_, g);
                for (int col = 2; col <= 6; ++col) {
                    if ((st.col_mask & (1u << col)) == 0)
                        continue;
                    const ProcsCell v = procs_group_cell(*this, g, net_known, col);
                    procs_draw_cell(c, th, fonts_.body, st.col_rects[col], y, h, col, v, row_base);
                }
            } else {
                const core::ProcessInfo* p = core::find_process(snapshot_, row.pid);
                if (!p)
                    continue;
                const int text_left = name_left + s(20);
                const std::wstring label = p->name.empty() ? p->display_name : p->name;
                c.text(fonts_.small, label, RECT{ text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                if ((st.col_mask & (1u << 1)) != 0)
                    procs_draw_badges(c, *this, p->flags, st.col_rects[1].right - s(8), y + h / 2);
                for (int col = 2; col <= 6; ++col) {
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
        procs_select_row(st, row);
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
    if (rect_contains(st.btn_run, pt)) {
        do_run_task();
        return true;
    }
    const ProcsSel sel = procs_resolve_selection(*this, st);
    if (rect_contains(st.btn_end, pt)) {
        if (sel.valid && !sel.is_protected)
            do_end_task(sel.pid, sel.name, false);
        return true;
    }
    if (rect_contains(st.btn_eff, pt)) {
        if (sel.valid && !sel.is_protected)
            do_efficiency(sel.pid, !sel.efficient);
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
                procs_materialize_widths(*this, st);
                st.drag_resize = true;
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
        const int max_off = scroll_max(st.content_h, st.visible_h);
        if (st.scroll > max_off)
            st.scroll = max_off;
        return true;
    }
    const ProcessesViewState::Row row = st.rows[static_cast<size_t>(ri)];
    if (row.kind == 0)
        return true;
    if (row.kind == 1) {
        const core::AppGroup& g = st.display_groups[static_cast<size_t>(row.group_index)];
        const bool has_chev = g.pids.size() > 1;
        const bool chev_click = has_chev && pt.x >= st.col_rects[0].left + s(4) && pt.x < st.col_rects[0].left + s(28);
        const uint64_t now = GetTickCount64();
        const bool dbl = has_chev && st.last_click_group == g.main_pid && st.last_click_ms != 0 &&
                         now - st.last_click_ms <= static_cast<uint64_t>(GetDoubleClickTime());
        procs_select_row(st, row);
        if (chev_click || dbl) {
            procs_toggle_expand(st, g.main_pid);
            st.last_click_ms = 0;
            st.last_click_group = 0;
        } else {
            st.last_click_ms = now;
            st.last_click_group = has_chev ? g.main_pid : 0;
        }
    } else {
        procs_select_row(st, row);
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
        st.drag_resize = false;
        st.drag_divider = -1;
        procs_sync_settings(*this, st);
        persist_settings();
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
            st.drag_divider = -1;
            return false;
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
            if (g.pids.size() > 1 && st.expanded.count(g.main_pid) != 0) {
                st.expanded.erase(g.main_pid);
                procs_build(*this, st);
                return true;
            }
        }
        return false;
    case VK_RIGHT:
        if (cur >= 0 && st.rows[static_cast<size_t>(cur)].kind == 1) {
            const core::AppGroup& g = st.display_groups[static_cast<size_t>(st.rows[static_cast<size_t>(cur)].group_index)];
            if (g.pids.size() > 1 && st.expanded.count(g.main_pid) == 0) {
                st.expanded.insert(g.main_pid);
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
    procs_select_row(st, st.rows[static_cast<size_t>(target)]);
    procs_ensure_visible(st, target);
    return true;
}
