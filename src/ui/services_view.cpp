#include "main_window.h"

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

#include "../core/filter.h"

namespace {

constexpr int svcp_kToolbarH = 36;
constexpr int svcp_kToolbarGap = 10;
constexpr int svcp_kRowH = 34;
constexpr int svcp_kHeaderH = 30;
constexpr int svcp_kPadX = 16;
constexpr int svcp_kWheelStep = 68;

int svcp_ci_compare(const std::wstring& a, const std::wstring& b)
{
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const wchar_t ca = static_cast<wchar_t>(std::towlower(a[i]));
        const wchar_t cb = static_cast<wchar_t>(std::towlower(b[i]));
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (a.size() == b.size())
        return 0;
    return a.size() < b.size() ? -1 : 1;
}

std::wstring svcp_display(const platform::ServiceEntry& e)
{
    return e.display_name.empty() ? e.name : e.display_name;
}

std::wstring svcp_state_label(const platform::ServiceEntry& e)
{
    const wchar_t* label = platform::service_state_label(e.state);
    return label ? std::wstring(label) : std::wstring(L"Unknown");
}

std::vector<platform::ServiceEntry> svcp_build_rows(MainWindow& w, const ServicesViewState& st)
{
    std::vector<platform::ServiceEntry> rows;
    const std::vector<platform::ServiceEntry>& all = w.services();
    const ProcessFilter f = parse_filter(w.search_text());
    rows.reserve(all.size());
    for (const platform::ServiceEntry& e : all) {
        if (!f.empty()) {
            const std::wstring hay = e.name + L" " + e.display_name + L" " + e.description + L" " + e.group;
            if (!matches_plain(f, hay))
                continue;
        }
        rows.push_back(e);
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const platform::ServiceEntry& a,
                                                   const platform::ServiceEntry& b) {
        int cmp = 0;
        if (st.sort_col == 0) {
            cmp = svcp_ci_compare(svcp_display(a), svcp_display(b));
        } else if (st.sort_col == 1) {
            if (a.pid != b.pid)
                cmp = a.pid < b.pid ? -1 : 1;
        } else {
            cmp = svcp_ci_compare(svcp_state_label(a), svcp_state_label(b));
        }
        if (cmp == 0)
            cmp = svcp_ci_compare(a.name, b.name);
        return st.sort_desc ? cmp > 0 : cmp < 0;
    });
    return rows;
}

int svcp_resolve_selected(MainWindow& w, ServicesViewState& st, std::vector<platform::ServiceEntry>& rows)
{
    rows = svcp_build_rows(w, st);
    st.selected = -1;
    if (st.selected_name.empty())
        return -1;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].name == st.selected_name) {
            st.selected = static_cast<int>(i);
            return st.selected;
        }
    }
    return -1;
}

void svcp_actions_enabled(const platform::ServiceEntry* e, bool& start, bool& stop, bool& restart)
{
    start = stop = restart = false;
    if (!e)
        return;
    if (e->state == platform::ServiceState::Running) {
        stop = true;
        restart = true;
    } else if (e->state == platform::ServiceState::Stopped || e->state == platform::ServiceState::Paused) {
        start = true;
    }
}

void svcp_clamp_scroll(ServicesViewState& st)
{
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    const int max_scroll = std::max(0, st.content_h - view_h);
    st.scroll = std::max(0, std::min(st.scroll, max_scroll));
}

void svcp_drag_to(ServicesViewState& st, POINT pt)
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
    const int off = std::max(0, std::min(usable, static_cast<int>(pt.y - st.drag_grab - st.scroll_track.top)));
    st.scroll = static_cast<int>(static_cast<long long>(off) * max_scroll / usable);
    svcp_clamp_scroll(st);
}

} // namespace

void MainWindow::paint_services(Canvas& c)
{
    ServicesViewState& st = services_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    Theme& th = theme();

    std::vector<platform::ServiceEntry> rows;
    const int sel = svcp_resolve_selected(*this, st, rows);
    const int n = static_cast<int>(rows.size());
    const bool has_all = !services().empty();
    const bool has_sel = sel >= 0 && sel < n;
    const platform::ServiceEntry* sel_entry = has_sel ? &rows[static_cast<size_t>(sel)] : nullptr;
    bool en_start = false, en_stop = false, en_restart = false;
    svcp_actions_enabled(sel_entry, en_start, en_stop, en_restart);

    // ---- toolbar (right aligned): Start, Stop, Restart, Open Services, Refresh
    const int btn_h = s(30);
    const int tb_top = area.top + s(3);
    auto tw = [&](const std::wstring& label) { return static_cast<int>(c.text_size(fonts().button, label).cx); };
    const int refresh_w = std::max(s(84), tw(L"Refresh") + s(28));
    st.btn_refresh = RECT{ area.right - refresh_w, tb_top, area.right, tb_top + btn_h };
    const int console_w = std::max(s(124), tw(L"Open Services") + s(28));
    st.btn_console = RECT{ st.btn_refresh.left - s(8) - console_w, tb_top, st.btn_refresh.left - s(8),
                           tb_top + btn_h };
    const int restart_w = std::max(s(84), tw(L"Restart") + s(28));
    st.btn_restart = RECT{ st.btn_console.left - s(14) - restart_w, tb_top, st.btn_console.left - s(14),
                           tb_top + btn_h };
    const int stop_w = std::max(s(76), tw(L"Stop") + s(28));
    st.btn_stop = RECT{ st.btn_restart.left - s(8) - stop_w, tb_top, st.btn_restart.left - s(8), tb_top + btn_h };
    const int start_w = std::max(s(76), tw(L"Start") + s(28));
    st.btn_start = RECT{ st.btn_stop.left - s(8) - start_w, tb_top, st.btn_stop.left - s(8), tb_top + btn_h };

    paint_btn(c, st.btn_start, L"Start", ButtonKind::Neutral, rect_contains(st.btn_start, mouse_pos()), !en_start);
    paint_btn(c, st.btn_stop, L"Stop", ButtonKind::Neutral, rect_contains(st.btn_stop, mouse_pos()), !en_stop);
    paint_btn(c, st.btn_restart, L"Restart", ButtonKind::Neutral, rect_contains(st.btn_restart, mouse_pos()),
              !en_restart);
    paint_btn(c, st.btn_console, L"Open Services", ButtonKind::Neutral,
              rect_contains(st.btn_console, mouse_pos()));
    paint_btn(c, st.btn_refresh, L"Refresh", ButtonKind::Neutral, rect_contains(st.btn_refresh, mouse_pos()));

    // ---- table card
    const RECT card{ area.left, area.top + s(svcp_kToolbarH + svcp_kToolbarGap), area.right, area.bottom };
    st.card = card;
    paint_card(c, card);
    st.header = RECT{ card.left + 1, card.top + 1, card.right - 1, card.top + s(svcp_kHeaderH) };
    st.body = RECT{ card.left, st.header.bottom, card.right, card.bottom - 1 };
    st.scroll_track = RECT{ card.right - s(kScrollTrackInset + kScrollTrackWidth), st.body.top + s(4),
                            card.right - s(kScrollTrackInset), card.bottom - s(8) };
    const int row_h = s(svcp_kRowH);
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    st.content_h = n * row_h + s(4);
    svcp_clamp_scroll(st);

    const int tx0 = card.left + s(svcp_kPadX);
    const int tx1 = card.right - s(kScrollContentInset);
    const int pid_w = s(58);
    const int status_w = s(88);
    const int group_w = s(112);
    const int type_w = s(112);
    const int flex_total = std::max(s(320), tx1 - tx0 - pid_w - status_w - group_w - type_w);
    const int name_w = flex_total * 42 / 100;
    const int desc_w = flex_total - name_w;
    const int col_left[6] = { tx0, tx0 + name_w, tx0 + name_w + pid_w, tx0 + name_w + pid_w + desc_w,
                              tx0 + name_w + pid_w + desc_w + status_w,
                              tx0 + name_w + pid_w + desc_w + status_w + group_w };
    const int col_right[6] = { col_left[1] - s(8), col_left[2] - s(8), col_left[3] - s(8), col_left[4] - s(8),
                               col_left[5] - s(8), tx1 };

    const wchar_t* labels[6] = { L"Name", L"PID", L"Description", L"Status", L"Group", L"Startup type" };
    for (int i = 0; i < 6; ++i) {
        const bool sortable = i == 0 || i == 1 || i == 3;
        if (sortable)
            st.sort_cells[i] = RECT{ col_left[i], st.header.top, col_right[i] + s(8), st.header.bottom };
        else
            st.sort_cells[i] = RECT{};
        const int sort_id = i == 0 ? 0 : (i == 1 ? 1 : (i == 3 ? 2 : -1));
        std::wstring label = labels[i];
        if (sortable && sort_id == st.sort_col)
            label += st.sort_desc ? L" \u25BE" : L"\u25B4";
        const bool hover = sortable && rect_contains(st.sort_cells[i], mouse_pos());
        c.text(fonts().column, label, RECT{ col_left[i], st.header.top, col_right[i], st.header.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               hover ? th.text : th.text2);
    }
    c.fill_rect(card.left + 1, st.header.bottom, card.right - 1, st.header.bottom + 1, th.border);

    if (n == 0) {
        if (services_.empty() && !services_loaded_)
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom }, L"Loading services\u2026",
                        L"Reading services from the Service Control Manager.");
        else if (has_all)
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom }, L"No matching services",
                        L"No service matches the current search.");
        else
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom }, L"No services",
                        L"No Windows services were returned by the Service Control Manager.");
    } else {
        c.set_clip(card.left + 1, st.body.top, card.right - 1, st.body.bottom);
        for (int i = 0; i < n; ++i) {
            const int top = st.body.top + s(2) + i * row_h - st.scroll;
            const int bottom = top + row_h;
            if (bottom <= st.body.top || top >= st.body.bottom)
                continue;
            const platform::ServiceEntry& e = rows[static_cast<size_t>(i)];
            const RECT r{ card.left + s(4), top, tx1, bottom };
            if (i == st.selected) {
                c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_current_row(th));
            } else if (rect_contains(r, mouse_pos())) {
                c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_hover_card(th));
            }
            c.text(fonts().body, svcp_display(e), RECT{ col_left[0], top, col_right[0], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            const bool has_pid = e.pid != 0;
            c.text(fonts().small, has_pid ? std::to_wstring(e.pid) : std::wstring(L"\u2014"),
                   RECT{ col_left[1], top, col_right[1], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   has_pid ? th.text : th.text2);
            c.text(fonts().small, e.description.empty() ? L"\u2014" : e.description,
                   RECT{ col_left[2], top, col_right[2], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts().small, svcp_state_label(e), RECT{ col_left[3], top, col_right[3], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   e.state == platform::ServiceState::Running ? th.text : th.text2);
            c.text(fonts().small, e.group.empty() ? L"\u2014" : e.group,
                   RECT{ col_left[4], top, col_right[4], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts().small, e.start_type.empty() ? L"Unknown" : e.start_type,
                   RECT{ col_left[5], top, col_right[5], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        }
        c.clear_clip();
    }

    if (st.content_h > view_h) {
        st.scroll_thumb = scrollbar_thumb_rect(st.scroll_track, st.content_h, view_h, st.scroll);
        const RECT hit_zone{ card.right - s(20), st.body.top, card.right, st.body.bottom };
        const bool hover = rect_contains(hit_zone, mouse_pos());
        draw_scrollbar(c, st.scroll_track, st.content_h, view_h, st.scroll, hover, st.drag_scroll, th);
    } else {
        st.scroll_thumb = RECT{};
    }
}

bool MainWindow::mouse_services_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    ServicesViewState& st = services_view_;

    std::vector<platform::ServiceEntry> rows;
    const int sel = svcp_resolve_selected(*this, st, rows);
    const platform::ServiceEntry* entry =
        (sel >= 0 && sel < static_cast<int>(rows.size())) ? &rows[static_cast<size_t>(sel)] : nullptr;
    bool en_start = false, en_stop = false, en_restart = false;
    svcp_actions_enabled(entry, en_start, en_stop, en_restart);

    auto clicked_enabled = [&](RECT r, bool enabled) {
        return enabled && r.right > r.left && rect_contains(r, pt);
    };
    if (clicked_enabled(st.btn_start, en_start) && entry) {
        do_service_action(entry->name, ServiceAction::Start);
        return true;
    }
    if (clicked_enabled(st.btn_stop, en_stop) && entry) {
        do_service_action(entry->name, ServiceAction::Stop);
        return true;
    }
    if (clicked_enabled(st.btn_restart, en_restart) && entry) {
        do_service_action(entry->name, ServiceAction::Restart);
        return true;
    }
    if (st.btn_console.right > st.btn_console.left && rect_contains(st.btn_console, pt)) {
        // Open Services console (services.msc).
        do_service_action(L"", ServiceAction::OpenConsole);
        return true;
    }
    if (st.btn_refresh.right > st.btn_refresh.left && rect_contains(st.btn_refresh, pt)) {
        refresh_services();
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
                svcp_clamp_scroll(st);
            }
            return true;
        }
    }
    for (int i = 0; i < 6; ++i) {
        if (st.sort_cells[i].right > st.sort_cells[i].left && rect_contains(st.sort_cells[i], pt)) {
            const int sort_id = i == 0 ? 0 : (i == 1 ? 1 : 2);
            if (st.sort_col == sort_id) {
                st.sort_desc = !st.sort_desc;
            } else {
                st.sort_col = sort_id;
                st.sort_desc = false;
            }
            st.scroll = 0;
            return true;
        }
    }
    if (st.body.right > st.body.left && rect_contains(st.body, pt)) {
        const int row_h = s(svcp_kRowH);
        const int idx = static_cast<int>((pt.y - st.body.top + st.scroll) / std::max(1, row_h));
        if (idx >= 0 && idx < static_cast<int>(rows.size())) {
            st.selected = idx;
            st.selected_name = rows[static_cast<size_t>(idx)].name;
        }
        return true;
    }
    return false;
}

bool MainWindow::mouse_services_up(POINT pt)
{
    (void)pt;
    services_view_.drag_scroll = false;
    return false;
}

bool MainWindow::mouse_services_move(POINT pt)
{
    ServicesViewState& st = services_view_;
    if (!st.drag_scroll)
        return false;
    svcp_drag_to(st, pt);
    return true;
}

bool MainWindow::wheel_services(int delta, POINT pt)
{
    ServicesViewState& st = services_view_;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(st.card, pt))
        return false;
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    if (st.content_h <= view_h)
        return false;
    st.scroll -= lines * s(svcp_kWheelStep);
    svcp_clamp_scroll(st);
    return true;
}

bool MainWindow::key_services_down(UINT vk, bool ctrl, bool shift)
{
    (void)shift;
    if (ctrl)
        return false;
    ServicesViewState& st = services_view_;
    std::vector<platform::ServiceEntry> rows;
    int sel = svcp_resolve_selected(*this, st, rows);
    const int n = static_cast<int>(rows.size());
    if (n == 0)
        return false;
    const int row_h = s(svcp_kRowH);
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    const int page = std::max(1, view_h / std::max(1, row_h) - 1);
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
    svcp_clamp_scroll(st);
    return true;
}
