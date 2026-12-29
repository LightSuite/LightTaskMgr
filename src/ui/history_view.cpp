#include "main_window.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

#include "../core/filter.h"
#include "../core/format.h"

namespace {

constexpr int hist_kToolbarH = 36;
constexpr int hist_kToolbarGap = 10;
constexpr int hist_kRowH = 34;
constexpr int hist_kHeaderH = 30;
constexpr int hist_kPadX = 16;
constexpr int hist_kWheelStep = 68;

const core::HistorySortKey hist_kSortKeys[5] = {
    core::HistorySortKey::Name, core::HistorySortKey::CpuTime, core::HistorySortKey::Disk,
    core::HistorySortKey::Net, core::HistorySortKey::LastActive
};

std::wstring hist_relative_time(uint64_t last_ms, uint64_t now_ms)
{
    if (last_ms == 0)
        return L"\u2014";
    if (now_ms <= last_ms)
        return L"just now";
    const uint64_t diff_s = (now_ms - last_ms) / 1000;
    if (diff_s < 60)
        return L"just now";
    const uint64_t mins = diff_s / 60;
    if (mins < 60)
        return std::to_wstring(mins) + L" min ago";
    const uint64_t hours = mins / 60;
    if (hours < 24)
        return std::to_wstring(hours) + L" h ago";
    return std::to_wstring(hours / 24) + L" d ago";
}

std::wstring hist_format_since(uint64_t epoch_ms)
{
    if (epoch_ms == 0)
        return L"today";
    ULARGE_INTEGER uli{};
    uli.QuadPart = (epoch_ms + 11644473600000ULL) * 10000ULL;
    FILETIME ft{ uli.LowPart, uli.HighPart };
    FILETIME local_ft{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ft, &local_ft) || !FileTimeToSystemTime(&local_ft, &st))
        return L"today";
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return buf;
}

std::vector<core::HistoryEntry> hist_build_rows(MainWindow& w, const HistoryViewState& st)
{
    std::vector<core::HistoryEntry> rows = w.history_entries();
    const ProcessFilter f = parse_filter(w.search_text());
    if (!f.empty()) {
        std::vector<core::HistoryEntry> kept;
        kept.reserve(rows.size());
        for (core::HistoryEntry& e : rows) {
            if (matches_plain(f, e.name))
                kept.push_back(e);
        }
        rows.swap(kept);
    }
    core::history_sort(rows, st.sort_key, st.sort_desc);
    return rows;
}

void hist_clamp_scroll(HistoryViewState& st)
{
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    const int max_scroll = std::max(0, st.content_h - view_h);
    st.scroll = std::max(0, std::min(st.scroll, max_scroll));
}

void hist_drag_to(HistoryViewState& st, POINT pt)
{
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    if (st.content_h <= view_h)
        return;
    const int track_h = st.scroll_track.bottom - st.scroll_track.top;
    const int thumb_h = st.scroll_thumb.bottom - st.scroll_thumb.top;
    const int usable = track_h - thumb_h;
    if (usable <= 0)
        return;
    const int max_scroll = st.content_h - view_h;
    int off = std::max(0, std::min(usable, static_cast<int>(pt.y - st.drag_grab - st.scroll_track.top)));
    st.scroll = static_cast<int>(static_cast<long long>(off) * max_scroll / usable);
    hist_clamp_scroll(st);
}

void hist_apply_sort(HistoryViewState& st, int col)
{
    if (col < 0 || col >= 5)
        return;
    const core::HistorySortKey key = hist_kSortKeys[col];
    if (st.sort_key == key) {
        st.sort_desc = !st.sort_desc;
    } else {
        st.sort_key = key;
        st.sort_desc = key != core::HistorySortKey::Name;
    }
    st.scroll = 0;
}

} // namespace

void MainWindow::paint_history(Canvas& c)
{
    HistoryViewState& st = history_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    Theme& th = theme();

    const std::vector<core::HistoryEntry> all = history_entries();
    std::vector<core::HistoryEntry> rows = hist_build_rows(*this, st);
    const int n = static_cast<int>(rows.size());
    const uint64_t now_ms = snapshot().timestamp_ms;

    // Resolve selection by name.
    st.selected = -1;
    if (!st.selected_name.empty()) {
        for (int i = 0; i < n; ++i) {
            if (rows[static_cast<size_t>(i)].name == st.selected_name) {
                st.selected = i;
                break;
            }
        }
    }

    // ---- caption row + Delete usage history button
    const int btn_h = s(30);
    const std::wstring del_label = L"Delete usage history";
    const int del_w = std::max(s(120), static_cast<int>(c.text_size(fonts().button, del_label).cx) + s(28));
    const int tb_top = area.top + s(3);
    st.btn_delete = RECT{ area.right - del_w, tb_top, area.right, tb_top + btn_h };

    uint64_t first_ms = 0;
    for (const core::HistoryEntry& e : all) {
        if (e.first_seen_ms != 0 && (first_ms == 0 || e.first_seen_ms < first_ms))
            first_ms = e.first_seen_ms;
    }
    const std::wstring caption =
        L"Since " + hist_format_since(first_ms) + L" \u2014 recorded only while LightTaskMgr is running.";
    const bool has_all = !all.empty();
    c.text(fonts().small, caption,
           RECT{ area.left, tb_top, st.btn_delete.left - s(12), tb_top + btn_h },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    paint_btn(c, st.btn_delete, del_label, ButtonKind::Neutral,
              rect_contains(st.btn_delete, mouse_pos()), !has_all);

    // ---- table card geometry
    const RECT card{ area.left, area.top + s(hist_kToolbarH + hist_kToolbarGap), area.right, area.bottom };
    st.card = card;
    paint_card(c, card);
    st.header = RECT{ card.left + 1, card.top + 1, card.right - 1, card.top + s(hist_kHeaderH) };
    st.body = RECT{ card.left, st.header.bottom, card.right, card.bottom - 1 };
    st.scroll_track = RECT{ card.right - s(kScrollTrackInset + kScrollTrackWidth), st.body.top + s(4),
                            card.right - s(kScrollTrackInset), card.bottom - s(8) };
    const int row_h = s(hist_kRowH);
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    st.content_h = n * row_h + s(4);
    hist_clamp_scroll(st);

    const int tx0 = card.left + s(hist_kPadX);
    const int tx1 = card.right - s(kScrollContentInset);
    const int col_last = tx1 - s(112);
    const int col_net = col_last - s(88);
    const int col_disk = col_net - s(90);
    const int col_cpu = col_disk - s(100);
    const int col_left[5] = { tx0, col_cpu, col_disk, col_net, col_last };
    const int col_right[5] = { col_cpu - s(8), col_disk - s(8), col_net - s(8), col_last - s(8), tx1 };

    // ---- header + sort hit cells
    const wchar_t* labels[5] = { L"Name", L"CPU time", L"Disk", L"Network", L"Last active" };
    for (int i = 0; i < 5; ++i) {
        st.sort_cells[i] = RECT{ col_left[i], st.header.top, i < 4 ? col_right[i] + s(8) : tx1,
                                 st.header.bottom };
        const bool active = hist_kSortKeys[i] == st.sort_key;
        std::wstring label = labels[i];
        if (active)
            label += st.sort_desc ? L" \u25BE" : L" \u25B4";
        const bool hover = rect_contains(st.sort_cells[i], mouse_pos());
        c.text(fonts().column, label, RECT{ col_left[i], st.header.top, col_right[i], st.header.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               hover ? th.text : th.text2);
    }
    c.fill_rect(card.left + 1, st.header.bottom, card.right - 1, st.header.bottom + 1, th.border);

    // ---- rows
    if (n == 0) {
        if (has_all)
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom }, L"No matching apps",
                        L"No recorded app matches the current search.");
        else
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom },
                        L"No usage history yet",
                        L"Usage is recorded while LightTaskMgr runs and saved to its data folder.");
    } else {
        uint64_t max_cpu = 0;
        for (const core::HistoryEntry& e : rows)
            max_cpu = std::max(max_cpu, e.cpu_time_100ns);
        c.set_clip(card.left + 1, st.body.top, card.right - 1, st.body.bottom);
        for (int i = 0; i < n; ++i) {
            const int top = st.body.top + s(2) + i * row_h - st.scroll;
            const int bottom = top + row_h;
            if (bottom <= st.body.top || top >= st.body.bottom)
                continue;
            const core::HistoryEntry& e = rows[static_cast<size_t>(i)];
            const RECT r{ card.left + s(4), top, tx1, bottom };
            if (i == st.selected) {
                c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_current_row(th));
            } else if (rect_contains(r, mouse_pos())) {
                c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_hover_card(th));
            }
            c.text(fonts().body, e.name.empty() ? L"\u2014" : e.name,
                   RECT{ col_left[0], top, col_right[0], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);

            // CPU time heatmap relative to the busiest recorded app.
            if (max_cpu > 0 && e.cpu_time_100ns > 0) {
                const double t = static_cast<double>(e.cpu_time_100ns) / static_cast<double>(max_cpu);
                const COLORREF heat = blend_color(th.card, th.accent, t * 0.25);
                if (heat != th.card) {
                    c.round_fill(col_left[1] - s(4), top + s(5), col_right[1] + s(4), bottom - s(5), s(4), heat);
                }
            }
            c.text(fonts().small, core::format_cpu_time(e.cpu_time_100ns),
                   RECT{ col_left[1], top, col_right[1], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, core::format_bytes(e.disk_bytes),
                   RECT{ col_left[2], top, col_right[2], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, L"\u2014", RECT{ col_left[3], top, col_right[3], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts().small, hist_relative_time(e.last_seen_ms, now_ms),
                   RECT{ col_left[4], top, col_right[4], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        }
        c.clear_clip();
    }

    // ---- scrollbar
    if (st.content_h > view_h) {
        st.scroll_thumb = scrollbar_thumb_rect(st.scroll_track, st.content_h, view_h, st.scroll);
        const RECT hit_zone{ card.right - s(20), st.body.top, card.right, st.body.bottom };
        const bool hover = rect_contains(hit_zone, mouse_pos());
        draw_scrollbar(c, st.scroll_track, st.content_h, view_h, st.scroll, hover, st.drag_scroll, th);
    } else {
        st.scroll_thumb = RECT{};
    }
}

bool MainWindow::mouse_history_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    HistoryViewState& st = history_view_;
    if (st.btn_delete.right > st.btn_delete.left && rect_contains(st.btn_delete, pt)) {
        if (!history_entries().empty()) {
            delete_history();
            if (history_entries().empty()) {
                st.selected_name.clear();
                st.selected = -1;
                st.scroll = 0;
            }
        }
        return true;
    }
    if (st.card.right <= st.card.left)
        return false;
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    if (st.content_h > view_h) {
        const RECT hit_zone{ st.card.right - s(20), st.body.top, st.card.right, st.body.bottom };
        if (rect_contains(hit_zone, pt)) {
            st.scroll_thumb = scrollbar_thumb_rect(st.scroll_track, st.content_h, view_h, st.scroll);
            if (rect_contains(st.scroll_thumb, pt)) {
                st.drag_scroll = true;
                st.drag_grab = static_cast<int>(pt.y - st.scroll_thumb.top);
            } else {
                st.scroll = scrollbar_offset_from_point(st.scroll_track, pt, st.content_h, view_h, st.scroll);
                hist_clamp_scroll(st);
            }
            return true;
        }
    }
    for (int i = 0; i < 5; ++i) {
        if (st.sort_cells[i].right > st.sort_cells[i].left && rect_contains(st.sort_cells[i], pt)) {
            hist_apply_sort(st, i);
            return true;
        }
    }
    if (st.body.right > st.body.left && rect_contains(st.body, pt)) {
        const int row_h = s(hist_kRowH);
        const int idx = static_cast<int>((pt.y - st.body.top + st.scroll) / std::max(1, row_h));
        const std::vector<core::HistoryEntry> rows = hist_build_rows(*this, st);
        if (idx >= 0 && idx < static_cast<int>(rows.size())) {
            st.selected_name = rows[static_cast<size_t>(idx)].name;
            st.selected = idx;
        }
        return true;
    }
    return false;
}

bool MainWindow::mouse_history_up(POINT pt)
{
    (void)pt;
    history_view_.drag_scroll = false;
    return false;
}

bool MainWindow::mouse_history_move(POINT pt)
{
    HistoryViewState& st = history_view_;
    if (!st.drag_scroll)
        return false;
    hist_drag_to(st, pt);
    return true;
}

bool MainWindow::wheel_history(int delta, POINT pt)
{
    HistoryViewState& st = history_view_;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(st.card, pt))
        return false;
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    if (st.content_h <= view_h)
        return false;
    st.scroll -= lines * s(hist_kWheelStep);
    hist_clamp_scroll(st);
    return true;
}

bool MainWindow::key_history_down(UINT vk, bool ctrl, bool shift)
{
    (void)shift;
    if (ctrl)
        return false;
    HistoryViewState& st = history_view_;
    const std::vector<core::HistoryEntry> rows = hist_build_rows(*this, st);
    const int n = static_cast<int>(rows.size());
    if (n == 0)
        return false;
    const int row_h = s(hist_kRowH);
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    const int page = std::max(1, view_h / std::max(1, row_h) - 1);
    int sel = st.selected;
    if (sel < 0 || sel >= n) {
        const std::wstring& name = st.selected_name;
        sel = -1;
        for (int i = 0; i < n; ++i) {
            if (rows[static_cast<size_t>(i)].name == name) {
                sel = i;
                break;
            }
        }
    }
    switch (vk) {
    case VK_DOWN:
        sel = sel < 0 ? 0 : std::min(n - 1, sel + 1);
        break;
    case VK_UP:
        sel = sel < 0 ? n - 1 : std::max(0, sel - 1);
        break;
    case VK_NEXT:
        sel = sel < 0 ? 0 : std::min(n - 1, sel + page);
        break;
    case VK_PRIOR:
        sel = sel < 0 ? 0 : std::max(0, sel - page);
        break;
    case VK_HOME:
        sel = 0;
        break;
    case VK_END:
        sel = n - 1;
        break;
    default:
        return false;
    }
    st.selected = sel;
    st.selected_name = rows[static_cast<size_t>(sel)].name;
    const int top = sel * row_h;
    if (top < st.scroll)
        st.scroll = top;
    else if (top + row_h > st.scroll + view_h)
        st.scroll = top + row_h - view_h;
    hist_clamp_scroll(st);
    return true;
}
