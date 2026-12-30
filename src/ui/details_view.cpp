#include "main_window.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/filter.h"
#include "../core/format.h"
#include "../core/icon_cache.h"
#include "../platform/process_icons.h"
#include "process_icon_paint.h"
#include "../platform/process_actions.h"
#include "../platform/storage.h"
#include "column_layout.h"
#include "file_dialog.h"

namespace {

constexpr int kDetsColCount = 13;
const wchar_t* const kDetsHeaders[kDetsColCount] = { L"NAME", L"PID", L"STATUS", L"USER", L"CPU", L"MEMORY", L"DISK",
                                                     L"NETWORK", L"GPU", L"THREADS", L"HANDLES", L"PRIORITY", L"PATH" };
const wchar_t* const kDetsMenuLabels[kDetsColCount] = { L"Name", L"PID", L"Status", L"User name", L"CPU", L"Memory",
                                                        L"Disk", L"Network", L"GPU", L"Threads", L"Handles",
                                                        L"Priority", L"Path" };
const core::ProcessSortKey kDetsKeys[kDetsColCount] = {
    core::ProcessSortKey::Name,    core::ProcessSortKey::Pid,    core::ProcessSortKey::Status,
    core::ProcessSortKey::User,    core::ProcessSortKey::Cpu,    core::ProcessSortKey::Memory,
    core::ProcessSortKey::Disk,    core::ProcessSortKey::Net,    core::ProcessSortKey::Gpu,
    core::ProcessSortKey::Threads, core::ProcessSortKey::Handles, core::ProcessSortKey::Priority,
    core::ProcessSortKey::Path
};
// PID, CPU, MEMORY, DISK, NETWORK, GPU, THREADS, HANDLES, PRIORITY are right-aligned.
bool dets_right_aligned(int col)
{
    return col == 1 || (col >= 4 && col <= 11);
}

// Shared column metrics (logical px): default widths for PID..PRIORITY, the
// gap between adjacent cells, and the NAME share of the remaining flexible
// width (PATH takes the rest). One source of truth for paint and hit-test.
constexpr int kDetsColGap = 6;
const int kDetsDefaultWidths[kDetsColCount] = { 0, 34, 66, 50, 32, 56, 60, 62, 32, 53, 55, 78, 0 };
// Minimum logical widths: generous so every column can be shrunk well below
// its default.
const int kDetsMinWidths[kDetsColCount] = { 76, 30, 40, 40, 28, 40, 40, 40, 26, 40, 40, 56, 60 };
constexpr int kDetsNamePct = 48;
const uint32_t kDetsDefaultMask = 0x1FFFu;

struct DetsSel {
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

struct DetsCell {
    std::wstring text;
    double pct = 0.0;
    bool known = true;
};

COLORREF dets_heat_color(const Theme& t, int col)
{
    switch (col) {
    case 4: return t.accent;
    case 5: return t.accent;
    case 6: return t.good;
    case 7: return t.warn;
    case 8: return blend_color(t.accent, t.bad, 0.5);
    default: return t.accent;
    }
}

COLORREF dets_warn_fg(const Theme& t) { return t.dark ? t.warn : blend_color(t.warn, t.text, 0.42); }

std::wstring dets_alert_text(const core::Alert& a)
{
    const std::wstring name = a.name.empty() ? (L"PID " + std::to_wstring(a.pid)) : a.name;
    if (a.kind == core::AlertKind::Cpu) {
        return name + L" \u2014 high CPU " + core::format_percent(a.value, 0) + L" (> " +
               core::format_percent(a.threshold, 0) + L" for 10 s)";
    }
    return name + L" \u2014 high memory " + core::format_bytes(static_cast<uint64_t>(a.value < 0 ? 0 : a.value)) +
           L" (> " + core::format_bytes(static_cast<uint64_t>(a.threshold < 0 ? 0 : a.threshold)) + L" for 10 s)";
}

DetsCell dets_cell(const MainWindow& w, const core::ProcessInfo& p, int col)
{
    DetsCell out;
    switch (col) {
    case 4:
        out.text = core::format_cpu_percent(p.cpu_percent);
        out.pct = p.cpu_percent;
        break;
    case 5: {
        out.text = core::format_bytes(p.working_set);
        const uint64_t total = w.perf().mem_total;
        out.pct = (total > 0 && p.working_set > 0)
                      ? static_cast<double>(p.working_set) * 100.0 / static_cast<double>(total)
                      : 0.0;
        break;
    }
    case 6: {
        const uint64_t rate = p.disk_read_bps + p.disk_write_bps;
        out.text = core::format_disk_rate(rate);
        out.pct = std::min(100.0, static_cast<double>(rate) * 100.0 / (100.0 * 1024.0 * 1024.0));
        break;
    }
    case 7:
        if (!p.net_known) {
            out.text = L"\u2014";
            out.known = false;
        } else {
            const uint64_t rate = p.net_sent_bps + p.net_recv_bps;
            out.text = core::format_net_rate(rate);
            out.pct = std::min(100.0, static_cast<double>(rate) * 8.0 / 1e6);
        }
        break;
    case 8:
        out.text = core::format_percent(p.gpu_percent, 0);
        out.pct = p.gpu_percent;
        break;
    default:
        break;
    }
    return out;
}

void dets_build(MainWindow& w, DetailsViewState& st);

int dets_col_min_px(const MainWindow& w, int col)
{
    return w.s(kDetsMinWidths[col]);
}

void dets_sync_settings(MainWindow& w, const DetailsViewState& st)
{
    w.settings().detail_col_mask = st.col_mask | 1u;
    for (int i = 0; i < kDetsColCount; ++i) {
        w.settings().detail_col_widths[i] = st.col_widths[i];
        w.settings().detail_col_order[i] = st.col_order[i];
    }
}

// Materialize the responsive default layout into explicit logical widths so a
// drag can move one boundary freely (flow layout: resizing a column changes
// only that column; columns after it shift; free space stays at the right).
void dets_materialize_widths(MainWindow& w, DetailsViewState& st)
{
    if (st.widths_custom)
        return;
    dets_build(w, st);
    for (int i = 0; i < kDetsColCount; ++i) {
        if ((st.col_mask & (1u << i)) == 0)
            continue;
        const int px = static_cast<int>(st.col_rects[i].right - st.col_rects[i].left);
        st.col_widths[i] = std::max(kDetsMinWidths[i], collayout::px_to_logical(px, w.dpi()));
    }
    st.widths_custom = true;
}

// Pixel layout for the Details header/columns (flow left-to-right in
// st.col_order). Single source of truth for paint, sort hit-test, divider
// hover/drag, reordering and auto-fit. Default mode keeps the v1.0.0 look
// (fixed middle columns, NAME/PATH share the remaining width); once the user
// resizes anything, every visible column uses its own explicit width.
void dets_layout(MainWindow& w, DetailsViewState& st)
{
    for (int i = 0; i < kDetsColCount; ++i)
        st.col_rects[i] = RECT{ 0, 0, 0, 0 };
    st.divider_count = 0;
    st.visible_count = 0;
    const int content_left = st.card.left + w.s(12);
    const int content_right = st.track.left - w.s(10);
    const int gap = w.s(kDetsColGap);
    const int htop = st.header_row.top;
    const int hbot = st.header_row.bottom;
    const int total_w = content_right - content_left;
    for (int k = 0; k < kDetsColCount; ++k) {
        const int id = st.col_order[k];
        if (id >= 0 && id < kDetsColCount && (st.col_mask & (1u << id)) != 0)
            st.visible_order[st.visible_count++] = id;
    }
    if (st.visible_count == 0) {
        st.visible_order[st.visible_count++] = 0;
        st.col_mask |= 1u;
    }
    int widths[kDetsColCount] = {};
    if (!st.widths_custom) {
        const bool path_vis = (st.col_mask & (1u << 12)) != 0;
        int fixed_sum = 0;
        for (int i = 1; i <= 11; ++i) {
            if ((st.col_mask & (1u << i)) == 0)
                continue;
            const int logical = std::max(kDetsMinWidths[i], std::min(collayout::kMaxWidthLogical, kDetsDefaultWidths[i]));
            widths[i] = w.s(logical);
            fixed_sum += widths[i];
        }
        const int gaps = std::max(0, st.visible_count - 1) * gap;
        int flex = total_w - gaps - fixed_sum;
        if (path_vis) {
            const int min_name = w.s(collayout::kMinNameLogical);
            const int min_path = w.s(collayout::kMinPathLogical);
            if (flex < min_name + min_path)
                flex = min_name + min_path;
            widths[0] = flex * kDetsNamePct / 100;
            widths[0] = std::max(min_name, std::min(widths[0], flex - min_path));
            widths[12] = flex - widths[0];
        } else {
            widths[0] = std::max(flex, w.s(collayout::kMinNameLogical));
        }
    } else {
        for (int k = 0; k < st.visible_count; ++k) {
            const int col = st.visible_order[k];
            int logical = st.col_widths[col] > 0
                              ? st.col_widths[col]
                              : ((col == 0) ? kDetsMinWidths[0] : (col == 12 ? kDetsMinWidths[12] : kDetsDefaultWidths[col]));
            logical = std::max(kDetsMinWidths[col], std::min(collayout::kMaxWidthLogical, logical));
            widths[col] = w.s(logical);
        }
    }
    int cx = content_left;
    for (int k = 0; k < st.visible_count; ++k) {
        const int col = st.visible_order[k];
        if (k > 0)
            cx += gap;
        st.col_rects[col] = RECT{ cx, htop, cx + widths[col], hbot };
        cx += widths[col];
    }
    // Divider after every visible column (its right edge, in the gap when the
    // next column follows); each divider resizes the column to its left.
    for (int k = 0; k < st.visible_count; ++k) {
        const int col = st.visible_order[k];
        const int has_next = k + 1 < st.visible_count ? 1 : 0;
        st.divider_x[st.divider_count] = static_cast<int>(st.col_rects[col].right) + (has_next ? gap / 2 : 0);
        st.divider_col[st.divider_count] = col;
        ++st.divider_count;
    }
    if (st.hover_divider >= st.divider_count)
        st.hover_divider = -1;
}

void dets_reset_columns(MainWindow& w, DetailsViewState& st)
{
    st.col_mask = kDetsDefaultMask;
    for (int i = 0; i < kDetsColCount; ++i) {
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
    dets_sync_settings(w, st);
    w.persist_settings();
    dets_build(w, st);
}

void dets_build(MainWindow& w, DetailsViewState& st)
{
    if (!st.initialized) {
        st.initialized = true;
        const int k = w.settings().detail_sort_key;
        if (k >= 0 && k <= static_cast<int>(core::ProcessSortKey::Path)) {
            st.sort_key = static_cast<core::ProcessSortKey>(k);
            st.sort_desc = w.settings().detail_sort_desc;
        } else {
            st.sort_key = core::ProcessSortKey::Name;
            st.sort_desc = false;
        }
        st.col_mask = collayout::sanitize_mask(w.settings().detail_col_mask, kDetsDefaultMask, kDetsColCount);
        st.widths_custom = false;
        for (int i = 0; i < kDetsColCount; ++i) {
            const int v = w.settings().detail_col_widths[i];
            st.col_widths[i] = v > 0 ? std::min(v, collayout::kMaxWidthLogical) : 0;
            if (st.col_widths[i] > 0)
                st.widths_custom = true;
            st.col_order[i] = i;
        }
        bool order_ok = true;
        bool seen[kDetsColCount] = {};
        for (int i = 0; i < kDetsColCount; ++i) {
            const int id = w.settings().detail_col_order[i];
            if (id < 0 || id >= kDetsColCount || seen[id]) {
                order_ok = false;
                break;
            }
            seen[id] = true;
        }
        if (order_ok)
            for (int i = 0; i < kDetsColCount; ++i)
                st.col_order[i] = w.settings().detail_col_order[i];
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

    auto measured = [&](const std::wstring& label) {
        return std::max(w.s(64), static_cast<int>(text_measure(w.fonts().button, label).cx) + w.s(28));
    };
    const int btn_h = w.s(30);
    const int btn_top = y + w.s(4);
    const int w_run = measured(L"Run new task");
    const int w_end = measured(L"End task");
    const int w_more = measured(L"More \u25BE");
    int bx = area.right;
    st.btn_more = RECT{ bx - w_more, btn_top, bx, btn_top + btn_h };
    bx -= w_more + w.s(8);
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

    dets_layout(w, st);

    // ---- filtered + sorted processes
    const ProcessFilter filter = parse_filter(w.search_text());
    st.items.clear();
    for (const core::ProcessInfo& p : w.snapshot().processes) {
        if (filter.empty() || matches_process(filter, p))
            st.items.push_back(p);
    }
    core::sort_processes(st.items, st.sort_key, st.sort_desc);
    st.rows.clear();
    const int row_h = w.s(30);
    int ry = 0;
    for (const core::ProcessInfo& p : st.items) {
        DetailsViewState::Row r;
        r.pid = p.pid;
        r.top = ry;
        r.bottom = ry + row_h;
        st.rows.push_back(r);
        ry += row_h;
    }
    // Reconcile selection against this snapshot + filtered items: drop exited
    // PIDs, reused PIDs (different start time) and hidden/filtered targets.
    if (st.selected_pid != 0) {
        const core::ProcessInfo* p = core::find_process(w.snapshot(), st.selected_pid);
        bool keep = p != nullptr;
        if (keep) {
            if (st.selected_start_ms == 0)
                st.selected_start_ms = p->start_time_ms;
            else if (st.selected_start_ms != p->start_time_ms)
                keep = false;
        }
        if (keep) {
            keep = false;
            for (const DetailsViewState::Row& r : st.rows) {
                if (r.pid == st.selected_pid) {
                    keep = true;
                    break;
                }
            }
        }
        if (!keep) {
            st.selected_pid = 0;
            st.selected_start_ms = 0;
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

std::wstring dets_cell_text(MainWindow& w, const core::ProcessInfo& p, int col)
{
    switch (col) {
    case 0: return p.name.empty() ? p.display_name : p.name;
    case 1: return core::format_uint(p.pid);
    case 2: return (p.flags & core::ProcessFlags::Suspended) != 0 ? L"Suspended" : L"Running";
    case 3: return p.user.empty() ? std::wstring(L"\u2014") : p.user;
    case 4:
    case 5:
    case 6:
    case 7:
    case 8: return dets_cell(w, p, col).text;
    case 9: return core::format_uint(p.threads);
    case 10: return core::format_uint(p.handles);
    case 11: return p.priority_class == 0 ? std::wstring(L"\u2014") : core::priority_class_label(p.priority_class);
    case 12: return p.path.empty() ? std::wstring(L"\u2014") : p.path;
    default: return std::wstring();
    }
}

int dets_measure_col_px(MainWindow& w, const DetailsViewState& st, int col)
{
    const UiFonts& f = w.fonts();
    const int extra = (st.sort_key == kDetsKeys[col]) ? (dets_right_aligned(col) ? w.s(11) : w.s(14)) : 0;
    int need = static_cast<int>(text_measure(f.column, kDetsHeaders[col]).cx) + w.s(8) + extra;
    for (const core::ProcessInfo& p : st.items) {
        const int tw = static_cast<int>(text_measure(f.small, dets_cell_text(w, p, col)).cx);
        need = std::max(need, tw + w.s(8) + (col == 0 ? w.s(24) : 0));
    }
    return std::max(need, dets_col_min_px(w, col));
}

// Double-click on a divider auto-fits the column that divider resizes (its
// right edge belongs to that column in the flow layout).
void dets_autofit_column(MainWindow& w, DetailsViewState& st, int col)
{
    dets_build(w, st);
    if (col < 0 || col >= kDetsColCount)
        return;
    dets_materialize_widths(w, st);
    int logical = collayout::px_to_logical(dets_measure_col_px(w, st, col), w.dpi());
    logical = std::max(kDetsMinWidths[col], std::min(collayout::kMaxWidthLogical, logical));
    st.col_widths[col] = logical;
    dets_sync_settings(w, st);
    w.persist_settings();
    dets_build(w, st);
}

void dets_autofit_all(MainWindow& w, DetailsViewState& st)
{
    dets_build(w, st);
    dets_materialize_widths(w, st);
    for (int i = 0; i < kDetsColCount; ++i) {
        if ((st.col_mask & (1u << i)) == 0)
            continue;
        int logical = collayout::px_to_logical(dets_measure_col_px(w, st, i), w.dpi());
        logical = std::max(kDetsMinWidths[i], std::min(collayout::kMaxWidthLogical, logical));
        st.col_widths[i] = logical;
    }
    st.col_widths[12] = std::max(st.col_widths[12], (int)collayout::kMinPathLogical);
    dets_sync_settings(w, st);
    w.persist_settings();
    dets_build(w, st);
}

void dets_toggle_column(MainWindow& w, DetailsViewState& st, int col)
{
    if (col <= 0 || col >= kDetsColCount)
        return; // Name is always visible
    st.col_mask ^= (1u << col);
    st.col_mask |= 1u;
    dets_sync_settings(w, st);
    w.persist_settings();
    dets_build(w, st);
}

void dets_show_columns_menu(MainWindow& w, DetailsViewState& st, POINT screen_pt)
{
    HWND hwnd = w.hwnd();
    if (!hwnd)
        return;
    const int cmd = collayout::columns_popup_menu(hwnd, kDetsMenuLabels, kDetsColCount, st.col_mask, screen_pt);
    if (cmd == 0)
        return;
    if (cmd >= static_cast<int>(collayout::kMenuColBase) && cmd < static_cast<int>(collayout::kMenuColBase) + kDetsColCount) {
        dets_toggle_column(w, st, cmd - static_cast<int>(collayout::kMenuColBase));
    } else if (cmd == static_cast<int>(collayout::kMenuAutoFitAll)) {
        dets_autofit_all(w, st);
    } else if (cmd == static_cast<int>(collayout::kMenuResetDefaults)) {
        dets_reset_columns(w, st);
    }
}

int dets_row_at(const DetailsViewState& st, POINT pt)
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

int dets_row_for_pid(const DetailsViewState& st, uint32_t pid)
{
    for (size_t i = 0; i < st.rows.size(); ++i) {
        if (st.rows[i].pid == pid)
            return static_cast<int>(i);
    }
    return -1;
}

void dets_ensure_visible(DetailsViewState& st, int row_index)
{
    if (row_index < 0 || row_index >= static_cast<int>(st.rows.size()))
        return;
    const DetailsViewState::Row& r = st.rows[static_cast<size_t>(row_index)];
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

void dets_select_row(MainWindow& w, DetailsViewState& st, int row_index)
{
    if (row_index < 0 || row_index >= static_cast<int>(st.rows.size()))
        return;
    const uint32_t pid = st.rows[static_cast<size_t>(row_index)].pid;
    const core::ProcessInfo* p = core::find_process(w.snapshot(), pid);
    st.selected_pid = p ? pid : 0;
    st.selected_start_ms = p ? p->start_time_ms : 0;
}

DetsSel dets_resolve_selection(MainWindow& w, const DetailsViewState& st)
{
    DetsSel out;
    const core::ProcessInfo* p = st.selected_pid != 0 ? core::find_process(w.snapshot(), st.selected_pid) : nullptr;
    if (!p)
        return out;
    if (st.selected_start_ms != 0 && st.selected_start_ms != p->start_time_ms)
        return out;
    out.valid = true;
    out.pid = p->pid;
    out.start_time_ms = p->start_time_ms;
    out.name = p->display_name.empty() ? p->name : p->display_name;
    out.path = p->path;
    out.is_protected = core::is_protected_process(*p);
    out.suspended = (p->flags & core::ProcessFlags::Suspended) != 0;
    out.efficient = (p->flags & core::ProcessFlags::Efficient) != 0;
    return out;
}

std::wstring dets_csv_field(const std::wstring& text)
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

std::wstring dets_timestamp()
{
    SYSTEMTIME stt{};
    GetLocalTime(&stt);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%04d%02d%02d-%02d%02d%02d", static_cast<int>(stt.wYear), static_cast<int>(stt.wMonth),
                  static_cast<int>(stt.wDay), static_cast<int>(stt.wHour), static_cast<int>(stt.wMinute),
                  static_cast<int>(stt.wSecond));
    return buf;
}

void dets_export_csv(MainWindow& w, DetailsViewState& st)
{
    dets_build(w, st);
    std::wstring csv;
    csv += L"Name,PID,Status,User,CPU %,Memory bytes,Disk bytes/s,Network known,Network bytes/s,GPU %,Threads,Handles,Priority,Path\r\n";
    for (const core::ProcessInfo& p : st.items) {
        const bool suspended = (p.flags & core::ProcessFlags::Suspended) != 0;
        const std::wstring status = suspended ? L"Suspended" : L"Running";
        const std::wstring prio = p.priority_class == 0 ? std::wstring(L"\u2014") : core::priority_class_label(p.priority_class);
        csv += dets_csv_field(p.display_name.empty() ? p.name : p.display_name) + L"," + std::to_wstring(p.pid) + L"," +
               dets_csv_field(status) + L"," + dets_csv_field(p.user) + L"," + core::format_percent(p.cpu_percent, 1) + L"," +
               std::to_wstring(p.working_set) + L"," + std::to_wstring(p.disk_read_bps + p.disk_write_bps) + L"," +
               (p.net_known ? L"1" : L"0") + L"," +
               (p.net_known ? std::to_wstring(p.net_sent_bps + p.net_recv_bps) : std::wstring()) + L"," +
               core::format_percent(p.gpu_percent, 1) + L"," + std::to_wstring(p.threads) + L"," +
               std::to_wstring(p.handles) + L"," + dets_csv_field(prio) + L"," + dets_csv_field(p.path) + L"\r\n";
    }
    const std::wstring file_name = L"details_" + dets_timestamp() + L".csv";
    std::wstring path;
    if (w.hwnd()) {
        // Standard Save-as dialog (defaults to Documents); cancelling writes nothing.
        if (!uidialog::pick_csv_save_path(w.hwnd(), file_name, L"Export details to CSV", path))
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

void dets_handle_action(MainWindow& w, DetailsViewState& st, int cmd, const DetsSel& sel)
{
    switch (cmd) {
    case 1:
        if (sel.valid)
            w.do_suspend_id(sel.identity(), !sel.suspended);
        break;
    case 21:
        if (sel.valid)
            w.do_priority_id(sel.identity(), 0x20);
        break;
    case 22:
        if (sel.valid)
            w.do_priority_id(sel.identity(), 0x4000);
        break;
    case 23:
        if (sel.valid)
            w.do_priority_id(sel.identity(), 0x80);
        break;
    case 3:
        if (sel.valid)
            w.do_end_task_id(sel.identity(), sel.name, true);
        break;
    case 4:
        if (sel.valid)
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
        dets_export_csv(w, st);
        break;
    default:
        break;
    }
}

void dets_show_popup(MainWindow& w, DetailsViewState& st, POINT screen_pt)
{
    HWND hwnd = w.hwnd();
    if (!hwnd)
        return;
    const DetsSel sel = dets_resolve_selection(w, st);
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
        dets_handle_action(w, st, cmd, sel);
}

void dets_sort_by(MainWindow& w, DetailsViewState& st, int col)
{
    if (col < 0 || col >= 13)
        return;
    const core::ProcessSortKey key = kDetsKeys[col];
    if (st.sort_key == key) {
        st.sort_desc = !st.sort_desc;
    } else {
        st.sort_key = key;
        const bool desc_first = key == core::ProcessSortKey::Cpu || key == core::ProcessSortKey::Memory ||
                                key == core::ProcessSortKey::Disk || key == core::ProcessSortKey::Net ||
                                key == core::ProcessSortKey::Gpu || key == core::ProcessSortKey::Threads ||
                                key == core::ProcessSortKey::Handles;
        st.sort_desc = desc_first;
    }
    w.settings().detail_sort_key = static_cast<int>(st.sort_key);
    w.settings().detail_sort_desc = st.sort_desc;
    w.persist_settings();
}

void dets_jump_alert(MainWindow& w, DetailsViewState& st)
{
    const std::vector<core::Alert> alerts = w.active_alerts();
    if (alerts.empty())
        return;
    const core::Alert& a = alerts.front();
    st.sort_key = a.kind == core::AlertKind::Cpu ? core::ProcessSortKey::Cpu : core::ProcessSortKey::Memory;
    st.sort_desc = true;
    w.settings().detail_sort_key = static_cast<int>(st.sort_key);
    w.settings().detail_sort_desc = true;
    w.persist_settings();
    w.clear_search_filter(); // make sure an active filter cannot hide the target
    const core::ProcessInfo* p = a.pid != 0 ? core::find_process(w.snapshot(), a.pid) : nullptr;
    if (p) {
        st.selected_pid = a.pid;
        st.selected_start_ms = p->start_time_ms;
        dets_build(w, st);
        dets_ensure_visible(st, dets_row_for_pid(st, a.pid));
    } else {
        st.selected_pid = 0;
        st.selected_start_ms = 0;
        dets_build(w, st);
        w.set_status(L"The alerted process is no longer running.");
    }
}

} // namespace

void MainWindow::paint_details(Canvas& c)
{
    auto& st = details_view_;
    dets_build(*this, st);
    const Theme& th = theme_;

    const std::vector<core::Alert> alerts =
        settings_.alerts_enabled ? active_alerts() : std::vector<core::Alert>{};
    if (!alerts.empty() && st.alert_rect.right > st.alert_rect.left) {
        const COLORREF bg = blend_color(th.card, th.warn, 0.18);
        const COLORREF edge = blend_color(bg, th.warn, th.dark ? 0.30 : 0.38);
        c.boxed(st.alert_rect.left, st.alert_rect.top, st.alert_rect.right, st.alert_rect.bottom, s(6), bg, edge);
        c.text(fonts_.small_strong, dets_alert_text(alerts.front()),
               RECT{ st.alert_rect.left + s(12), st.alert_rect.top, st.alert_view.left - s(8), st.alert_rect.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, dets_warn_fg(th));
        paint_btn(c, st.alert_view, L"View", ButtonKind::Link, rect_contains(st.alert_view, mouse_), false);
    }

    const DetsSel sel = dets_resolve_selection(*this, st);
    paint_btn(c, st.btn_run, L"Run new task", ButtonKind::Accent, rect_contains(st.btn_run, mouse_), false);
    paint_btn(c, st.btn_end, L"End task", ButtonKind::Neutral, rect_contains(st.btn_end, mouse_),
              !(sel.valid && !sel.is_protected));
    paint_btn(c, st.btn_more, L"More \u25BE", ButtonKind::Neutral, rect_contains(st.btn_more, mouse_), false);

    paint_card(c, st.card);
    if (st.header_row.bottom > st.header_row.top) {
        const COLORREF hbg = style_header_bg(th);
        c.round_fill(st.card.left + 1, st.card.top + 1, st.card.right - 1, st.header_row.bottom + s(8), s(7), hbg);
        c.fill_rect(st.card.left + 1, st.card.top + s(8), st.card.right - 1, st.header_row.bottom, hbg);
        c.fill_rect(st.card.left + 1, st.header_row.bottom, st.card.right - 1, st.header_row.bottom + 1, th.border);
    }
    const int table_clip_r = st.track.left - s(2); // keep overflow out of the scrollbar gutter
    c.set_clip(st.card.left + 1, st.header_row.top, table_clip_r, st.header_row.bottom + 1);
    for (int k = 0; k < st.visible_count; ++k) {
        const int col = st.visible_order[k];
        RECT cell = st.col_rects[col];
        if (cell.right <= st.card.left || cell.left >= table_clip_r)
            continue;
        const bool active = st.sort_key == kDetsKeys[col];
        const bool right = dets_right_aligned(col);
        const bool dragging = st.reorder_drag_col == col;
        if (dragging) {
            c.round_fill(cell.left, cell.top + s(2), cell.right, cell.bottom - s(2), s(4),
                         style_selected_side(th));
        }
        RECT tr = cell;
        RECT chev{ 0, cell.top, 0, cell.bottom };
        if (active) {
            if (right) {
                chev = RECT{ tr.right - s(11), cell.top, tr.right, cell.bottom };
                tr.right -= s(11);
            } else {
                const int tw = static_cast<int>(c.text_size(fonts_.column, kDetsHeaders[col]).cx);
                const int cl = tr.left + tw + s(3);
                chev = RECT{ cl, cell.top, cl + s(11), cell.bottom };
            }
        }
        c.text(fonts_.column, kDetsHeaders[col], tr,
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

    if (st.rows.empty()) {
        if (snapshot_.processes.empty()) {
            paint_empty(c, st.list_area, L"No processes", L"Process data will appear after the first sample.");
        } else {
            paint_empty(c, st.list_area, L"No matching processes", L"Try a different search or clear the filter.");
        }
    } else {
        c.set_clip(st.list_area.left, st.list_area.top, table_clip_r, st.list_area.bottom);
        const int row_bg_left = st.card.left + s(4);
        const int row_bg_right = st.track.left - s(4);
        for (size_t ri = 0; ri < st.rows.size(); ++ri) {
            const DetailsViewState::Row& row = st.rows[ri];
            const int y = st.list_area.top + row.top - st.scroll;
            const int h = row.bottom - row.top;
            if (y + h <= st.list_area.top || y >= st.list_area.bottom)
                continue;
            const core::ProcessInfo* p = core::find_process(snapshot_, row.pid);
            if (!p)
                continue;
            const bool selected = st.selected_pid != 0 && row.pid == st.selected_pid;
            const int cy = static_cast<int>(mouse_.y) - st.list_area.top + st.scroll;
            const bool hover = rect_contains(st.list_area, mouse_) && cy >= row.top && cy < row.bottom;
            const COLORREF row_base = selected ? style_current_row(th) : (hover ? style_hover_card(th) : th.card);
            if (selected || hover) {
                c.round_fill(row_bg_left, y + s(1), row_bg_right, y + h - s(1), s(5), row_base);
            }
            for (int col = 0; col < kDetsColCount; ++col) {
                if ((st.col_mask & (1u << col)) == 0)
                    continue;
                const RECT cell = st.col_rects[col];
                const int tx0 = cell.left;
                const int tx1 = cell.right;
                const bool right = dets_right_aligned(col);
                const UINT fmt = (right ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
                const RECT tr{ tx0, y, tx1, y + h };
                switch (col) {
                case 0: {
                    const std::wstring name = p->name.empty() ? p->display_name : p->name;
                    const int icon_sz = s(16);
                    const RECT ibox{ tx0 + s(2), y + (h - icon_sz) / 2, tx0 + s(2) + icon_sz,
                                     y + (h - icon_sz) / 2 + icon_sz };
                    const std::wstring key = core::icon_cache_key(p->path, p->name);
                    uintptr_t win = 0;
                    for (const core::WindowInfo& wi : snapshot_.windows) {
                        if (wi.pid == p->pid && wi.hwnd != 0) {
                            win = wi.hwnd;
                            break;
                        }
                    }
                    const platform::ProcessIconPtr icon =
                        key.empty() ? nullptr : platform::icon_get(key, p->path, win);
                    paint_process_icon(c, th, fonts_, ibox, icon, core::icon_fallback_for(p->name, p->display_name));
                    const RECT trn{ tx0 + s(24), y, tx1, y + h };
                    c.text(fonts_.small, name, trn, fmt, th.text);
                    break;
                }
                case 1:
                    c.text(fonts_.small, core::format_uint(p->pid), tr, fmt, th.text);
                    break;
                case 2: {
                    const bool suspended = (p->flags & core::ProcessFlags::Suspended) != 0;
                    c.text(fonts_.small, suspended ? L"Suspended" : L"Running", tr, fmt,
                           suspended ? dets_warn_fg(th) : th.text);
                    break;
                }
                case 3: {
                    const bool has_user = !p->user.empty();
                    c.text(fonts_.small, has_user ? p->user : L"\u2014", tr, fmt, has_user ? th.text : th.text2);
                    break;
                }
                case 4:
                case 5:
                case 6:
                case 7:
                case 8: {
                    const DetsCell v = dets_cell(*this, *p, col);
                    if (v.known && v.pct > 0.3) {
                        const double max_a = th.dark ? 0.35 : 0.30;
                        const double pct = std::max(0.0, std::min(100.0, v.pct));
                        // Heat over the row surface (card/hover/selected) so hover never
                        // leaves a light box around the value.
                        c.round_fill(tx0, y + s(3), tx1, y + h - s(3), s(3),
                                     blend_color(row_base, dets_heat_color(th, col), pct / 100.0 * max_a));
                    }
                    c.text(fonts_.small, v.text, tr, fmt, v.known ? th.text : th.text2);
                    break;
                }
                case 9:
                    c.text(fonts_.small, core::format_uint(p->threads), tr, fmt, th.text);
                    break;
                case 10:
                    c.text(fonts_.small, core::format_uint(p->handles), tr, fmt, th.text);
                    break;
                case 11: {
                    const bool has_prio = p->priority_class != 0;
                    const std::wstring prio = has_prio ? core::priority_class_label(p->priority_class) : std::wstring(L"\u2014");
                    c.text(fonts_.small, prio, tr, fmt, has_prio ? th.text : th.text2);
                    break;
                }
                case 12: {
                    if (p->path.empty()) {
                        c.text(fonts_.small, L"\u2014", tr, fmt, th.text2);
                    } else {
                        const std::wstring shown = ellipsize_middle(c, fonts_.small, p->path, tx1 - tx0);
                        c.text(fonts_.small, shown, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
                    }
                    break;
                }
                default:
                    break;
                }
            }
        }
        c.clear_clip();
    }

    const bool bar_hover = mouse_.x >= st.track.left - s(4) && mouse_.x <= st.card.right && mouse_.y >= st.track.top &&
                           mouse_.y <= st.track.bottom;
    draw_scrollbar(c, st.track, st.content_h, st.visible_h, st.scroll, bar_hover, st.drag_scroll, th);
}

bool MainWindow::mouse_details_down(POINT pt, bool right_button)
{
    auto& st = details_view_;
    dets_build(*this, st);
    if (right_button) {
        if (rect_contains(st.header_row, pt)) {
            const int di = collayout::divider_at(st.divider_x, st.divider_count, pt.x, s(collayout::kDividerGrabLogical));
            if (di >= 0)
                return true; // divider: no header menu
            if (hwnd_) {
                POINT sp = pt;
                ClientToScreen(hwnd_, &sp);
                dets_show_columns_menu(*this, st, sp);
            }
            return true;
        }
        const int ri = dets_row_at(st, pt);
        if (ri < 0)
            return false;
        dets_select_row(*this, st, ri);
        if (hwnd_) {
            POINT sp = pt;
            ClientToScreen(hwnd_, &sp);
            dets_show_popup(*this, st, sp);
        }
        return true;
    }
    if (st.alert_rect.right > st.alert_rect.left && rect_contains(st.alert_view, pt)) {
        dets_jump_alert(*this, st);
        return true;
    }
    if (rect_contains(st.btn_run, pt)) {
        do_run_task();
        return true;
    }
    const DetsSel sel = dets_resolve_selection(*this, st);
    if (rect_contains(st.btn_end, pt)) {
        if (sel.valid && !sel.is_protected)
            do_end_task_id(sel.identity(), sel.name, false);
        return true;
    }
    if (rect_contains(st.btn_more, pt)) {
        if (hwnd_) {
            POINT sp{ st.btn_more.left, st.btn_more.bottom };
            ClientToScreen(hwnd_, &sp);
            dets_show_popup(*this, st, sp);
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
                dets_autofit_column(*this, st, col);
            } else {
                st.last_divider_click_ms = now;
                st.last_divider_click_col = col;
                st.drag_resize = true;
                st.drag_moved = false;
                st.drag_divider = di;
                st.drag_start_x = pt.x;
                for (int i = 0; i < kDetsColCount; ++i)
                    st.drag_base_px[i] = std::max(0, static_cast<int>(st.col_rects[i].right - st.col_rects[i].left));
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
    const int ri = dets_row_at(st, pt);
    if (ri >= 0)
        dets_select_row(*this, st, ri);
    return true;
}

bool MainWindow::mouse_details_up(POINT pt)
{
    (void)pt;
    auto& st = details_view_;
    if (st.drag_resize) {
        const bool changed = st.drag_moved;
        st.drag_resize = false;
        st.drag_moved = false;
        st.drag_divider = -1;
        if (changed) {
            dets_sync_settings(*this, st);
            persist_settings();
        }
        return true;
    }
    if (st.reorder_drag_col >= 0) {
        st.reorder_drag_col = -1;
        st.reorder_press_col = -1;
        st.pending_sort_col = -1;
        dets_sync_settings(*this, st);
        persist_settings();
        return true;
    }
    if (st.reorder_press_col >= 0) {
        const int col = st.pending_sort_col >= 0 ? st.pending_sort_col : st.reorder_press_col;
        st.reorder_press_col = -1;
        st.pending_sort_col = -1;
        if (col >= 0)
            dets_sort_by(*this, st, col);
        return true;
    }
    if (st.drag_scroll) {
        st.drag_scroll = false;
        return true;
    }
    return false;
}

bool MainWindow::mouse_details_move(POINT pt)
{
    auto& st = details_view_;
    if (st.drag_resize) {
        dets_build(*this, st);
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
            dets_materialize_widths(*this, st);
            dets_build(*this, st);
        }
        const int col = st.divider_col[di];
        const int dx = static_cast<int>(pt.x) - st.drag_start_x;
        const int base = st.drag_base_px[col];
        const int min_px = dets_col_min_px(*this, col);
        const int max_px = s(collayout::kMaxWidthLogical);
        const int new_px = std::max(min_px, std::min(max_px, base + dx));
        const int logical = std::max(kDetsMinWidths[col],
                                     std::min(collayout::kMaxWidthLogical, collayout::px_to_logical(new_px, dpi_)));
        st.col_widths[col] = logical;
        dets_build(*this, st);
        return true;
    }
    if (st.reorder_press_col >= 0) {
        dets_build(*this, st);
        const int pressed = st.reorder_press_col;
        if (st.reorder_drag_col < 0) {
            const int ddx = static_cast<int>(pt.x) - static_cast<int>(st.reorder_press_pt.x);
            if (ddx > -s(5) && ddx < s(5))
                return false;
            st.reorder_drag_col = pressed;
            st.pending_sort_col = -1;
        }
        int seq[kDetsColCount];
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
        int newseq[kDetsColCount];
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
            for (int k = 0; k < kDetsColCount; ++k) {
                if ((st.col_mask & (1u << st.col_order[k])) != 0 && vi < m)
                    st.col_order[k] = newseq[vi++];
            }
            dets_sync_settings(*this, st);
            dets_build(*this, st);
        }
        return changed;
    }
    if (!st.drag_scroll) {
        dets_build(*this, st);
        const int di = rect_contains(st.header_row, pt)
                           ? collayout::divider_at(st.divider_x, st.divider_count, pt.x, s(collayout::kDividerGrabLogical))
                           : -1;
        const bool changed = di != st.hover_divider;
        st.hover_divider = di;
        st.cursor_sizewe = di >= 0;
        return changed;
    }
    dets_build(*this, st);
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

bool MainWindow::wheel_details(int delta, POINT pt)
{
    auto& st = details_view_;
    dets_build(*this, st);
    if (!rect_contains(lt_.page_area, pt))
        return false;
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (max_off <= 0)
        return false;
    const int steps = delta / WHEEL_DELTA;
    int off = st.scroll - steps * s(30) * 3;
    if (off < 0)
        off = 0;
    if (off > max_off)
        off = max_off;
    if (off == st.scroll)
        return false;
    st.scroll = off;
    return true;
}

bool MainWindow::key_details_down(UINT vk, bool ctrl, bool shift)
{
    (void)ctrl;
    (void)shift;
    auto& st = details_view_;
    dets_build(*this, st);
    if (st.rows.empty())
        return false;
    int cur = -1;
    for (size_t i = 0; i < st.rows.size(); ++i) {
        if (st.selected_pid != 0 && st.rows[i].pid == st.selected_pid) {
            cur = static_cast<int>(i);
            break;
        }
    }
    int target = -1;
    switch (vk) {
    case VK_DOWN:
        if (cur < 0)
            target = 0;
        else if (cur + 1 < static_cast<int>(st.rows.size()))
            target = cur + 1;
        break;
    case VK_UP:
        if (cur > 0)
            target = cur - 1;
        break;
    case VK_HOME:
        target = 0;
        break;
    case VK_END:
        target = static_cast<int>(st.rows.size()) - 1;
        break;
    case VK_PRIOR: {
        const int page = std::max(1, st.visible_h / std::max(1, s(30)));
        if (cur >= 0)
            target = std::max(0, cur - page);
        else
            target = 0;
        break;
    }
    case VK_NEXT: {
        const int page = std::max(1, st.visible_h / std::max(1, s(30)));
        if (cur >= 0)
            target = std::min(static_cast<int>(st.rows.size()) - 1, cur + page);
        else
            target = 0;
        break;
    }
    default:
        return false;
    }
    if (target < 0)
        return false;
    dets_select_row(*this, st, target);
    dets_ensure_visible(st, target);
    return true;
}
