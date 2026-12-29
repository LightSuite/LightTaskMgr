#include "main_window.h"

#include <algorithm>
#include <string>
#include <vector>

#include "../core/filter.h"
#include "../core/format.h"

namespace {

const wchar_t* const kUsrsHeaders[6] = { L"USER", L"STATUS", L"CPU", L"MEMORY", L"DISK", L"NETWORK" };

COLORREF usrs_warn_fg(const Theme& t) { return t.dark ? t.warn : blend_color(t.warn, t.text, 0.42); }

COLORREF usrs_heat_color(const Theme& t, int col)
{
    switch (col) {
    case 2: return t.accent;
    case 3: return t.accent;
    case 4: return t.good;
    case 5: return t.warn;
    default: return t.accent;
    }
}

std::vector<const core::ProcessInfo*> usrs_session_procs(const core::Snapshot& snap, const UserSession& s)
{
    std::vector<const core::ProcessInfo*> out;
    if (!s.pids.empty()) {
        for (uint32_t pid : s.pids) {
            const core::ProcessInfo* p = core::find_process(snap, pid);
            if (p)
                out.push_back(p);
        }
    } else {
        for (const core::ProcessInfo& p : snap.processes) {
            if (p.session == s.session_id)
                out.push_back(&p);
        }
    }
    std::sort(out.begin(), out.end(), [](const core::ProcessInfo* a, const core::ProcessInfo* b) {
        if (a->cpu_percent != b->cpu_percent)
            return a->cpu_percent > b->cpu_percent;
        return a->pid < b->pid;
    });
    return out;
}

bool usrs_expanded(const UsersViewState& st, uint32_t session_id)
{
    return std::find(st.expanded_sessions.begin(), st.expanded_sessions.end(), session_id) != st.expanded_sessions.end();
}

void usrs_toggle_expand(UsersViewState& st, uint32_t session_id)
{
    const auto it = std::find(st.expanded_sessions.begin(), st.expanded_sessions.end(), session_id);
    if (it != st.expanded_sessions.end())
        st.expanded_sessions.erase(it);
    else
        st.expanded_sessions.push_back(session_id);
}

void usrs_build(MainWindow& w, UsersViewState& st)
{
    const RECT area = w.layout().page_area;
    st.card = area;
    st.caption_row = RECT{ st.card.left + 1, st.card.top + 1, st.card.right - 1, st.card.top + 1 + w.s(30) };
    st.header_row = RECT{ st.card.left + 1, st.caption_row.bottom, st.card.right - 1, st.caption_row.bottom + w.s(28) };
    st.list_area = RECT{ st.card.left + 1, st.header_row.bottom + 1, st.card.right - 1,
                         std::max(static_cast<int>(st.header_row.bottom) + 1, static_cast<int>(st.card.bottom) - 1) };
    const int trk_r = st.card.right - w.s(kScrollTrackInset);
    const int trk_l = trk_r - w.s(kScrollTrackWidth);
    st.track = RECT{ trk_l, st.list_area.top + w.s(4), trk_r,
                     std::max(static_cast<int>(st.list_area.top) + w.s(4), static_cast<int>(st.list_area.bottom) - w.s(4)) };

    const int content_left = st.card.left + w.s(16);
    const int content_right = trk_l - w.s(10);
    int cx = content_right;
    const int kWidths[5] = { 112, 72, 112, 96, 100 }; // status, cpu, memory, disk, network
    for (int i = 5; i >= 1; --i) {
        const int cw = w.s(kWidths[i - 1]);
        st.col_rects[i] = RECT{ cx - cw, st.header_row.top, cx, st.header_row.bottom };
        cx -= cw;
    }
    st.col_rects[0] = RECT{ content_left, st.header_row.top, std::max(content_left + w.s(120), cx), st.header_row.bottom };

    const ProcessFilter filter = parse_filter(w.search_text());
    const bool filtering = !filter.empty();
    const std::vector<UserSession>& sessions = w.user_sessions();

    st.rows.clear();
    int ry = 0;
    const int session_h = w.s(34);
    const int child_h = w.s(30);
    for (size_t si = 0; si < sessions.size(); ++si) {
        const UserSession& s = sessions[si];
        std::vector<const core::ProcessInfo*> procs = usrs_session_procs(w.snapshot(), s);
        bool keep = false;
        if (!filtering) {
            keep = true;
        } else {
            if (matches_plain(filter, s.user) || matches_plain(filter, s.state))
                keep = true;
            if (!keep) {
                for (const core::ProcessInfo* p : procs) {
                    if (matches_process(filter, *p)) {
                        keep = true;
                        break;
                    }
                }
            }
        }
        if (!keep)
            continue;
        UsersViewState::Row sr;
        sr.kind = 1;
        sr.session_index = static_cast<int>(si);
        sr.session_id = s.session_id;
        sr.top = ry;
        sr.bottom = ry + session_h;
        st.rows.push_back(sr);
        ry += session_h;
        if (usrs_expanded(st, s.session_id)) {
            for (const core::ProcessInfo* p : procs) {
                if (filtering && !matches_process(filter, *p))
                    continue;
                UsersViewState::Row cr;
                cr.kind = 2;
                cr.session_index = static_cast<int>(si);
                cr.session_id = s.session_id;
                cr.pid = p->pid;
                cr.top = ry;
                cr.bottom = ry + child_h;
                st.rows.push_back(cr);
                ry += child_h;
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

int usrs_row_at(const UsersViewState& st, POINT pt)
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

int usrs_selected_row_index(const UsersViewState& st)
{
    if (!st.has_selection)
        return -1;
    for (size_t i = 0; i < st.rows.size(); ++i) {
        const UsersViewState::Row& r = st.rows[i];
        if (r.session_id != st.selected_session_id)
            continue;
        if (st.selected_child) {
            if (r.kind == 2 && r.pid == st.selected_pid)
                return static_cast<int>(i);
        } else if (r.kind == 1) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void usrs_ensure_visible(UsersViewState& st, int row_index)
{
    if (row_index < 0 || row_index >= static_cast<int>(st.rows.size()))
        return;
    const UsersViewState::Row& r = st.rows[static_cast<size_t>(row_index)];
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

void usrs_select_row(UsersViewState& st, const UsersViewState::Row& row)
{
    st.has_selection = true;
    st.selected_session_id = row.session_id;
    st.selected = row.session_index;
    if (row.kind == 2) {
        st.selected_child = true;
        st.selected_pid = row.pid;
    } else {
        st.selected_child = false;
        st.selected_pid = 0;
    }
}

bool usrs_row_selected(const UsersViewState& st, const UsersViewState::Row& row)
{
    if (!st.has_selection || row.session_id != st.selected_session_id)
        return false;
    if (row.kind == 1)
        return !st.selected_child;
    return st.selected_child && row.pid == st.selected_pid;
}

void usrs_draw_cell(Canvas& c, const Theme& th, const UiFont& font, RECT cell, int y, int h, int col,
                    const std::wstring& text, double pct, bool known, COLORREF row_base)
{
    if (known && pct > 0.3) {
        const double max_a = th.dark ? 0.35 : 0.30;
        const double clamped = std::max(0.0, std::min(100.0, pct));
        // Blend the heat over the actual row surface (card, hover or selected)
        // so hovering never leaves a light pill behind the value.
        c.round_fill(cell.left + c.s(2), y + c.s(4), cell.right - c.s(2), y + h - c.s(4), c.s(3),
                     blend_color(row_base, usrs_heat_color(th, col), clamped / 100.0 * max_a));
    }
    c.text(font, text, RECT{ cell.left + c.s(4), y, cell.right - c.s(8), y + h },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, known ? th.text : th.text2);
}

} // namespace

void MainWindow::paint_users(Canvas& c)
{
    auto& st = users_view_;
    usrs_build(*this, st);
    const Theme& th = theme_;

    paint_card(c, st.card);
    // Caption row.
    c.text(fonts_.small, L"Sessions on this PC",
           RECT{ st.col_rects[0].left, st.caption_row.top, st.card.right - s(16), st.caption_row.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    // Header row.
    if (st.header_row.bottom > st.header_row.top) {
        c.fill_rect(st.card.left + 1, st.header_row.top, st.card.right - 1, st.header_row.bottom, style_header_bg(th));
        c.fill_rect(st.card.left + 1, st.header_row.bottom, st.card.right - 1, st.header_row.bottom + 1, th.border);
    }
    for (int i = 0; i < 6; ++i) {
        RECT cell = st.col_rects[i];
        cell.top = st.header_row.top;
        cell.bottom = st.header_row.bottom;
        const bool right = i >= 2;
        RECT tr = cell;
        tr.left += right ? s(4) : s(8);
        tr.right -= right ? s(8) : s(4);
        c.text(fonts_.column, kUsrsHeaders[i], tr,
               (right ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    }

    if (st.rows.empty()) {
        if (user_sessions_.empty()) {
            paint_empty(c, st.list_area, L"No user sessions", L"Signed-in Windows sessions will appear here.");
        } else {
            paint_empty(c, st.list_area, L"No matching sessions", L"Try a different search or clear the filter.");
        }
    } else {
        c.set_clip(st.list_area.left, st.list_area.top, st.list_area.right, st.list_area.bottom);
        const uint64_t mem_total = perf_data_.mem_total;
        const int name_left = st.col_rects[0].left + s(8);
        const int row_bg_left = st.card.left + s(6);
        const int row_bg_right = st.track.left - s(4);
        for (size_t ri = 0; ri < st.rows.size(); ++ri) {
            const UsersViewState::Row& row = st.rows[ri];
            const int y = st.list_area.top + row.top - st.scroll;
            const int h = row.bottom - row.top;
            if (y + h <= st.list_area.top || y >= st.list_area.bottom)
                continue;
            const bool selected = usrs_row_selected(st, row);
            const int cy = static_cast<int>(mouse_.y) - st.list_area.top + st.scroll;
            const bool hover = rect_contains(st.list_area, mouse_) && cy >= row.top && cy < row.bottom;
            const COLORREF row_base = selected ? style_current_row(th) : (hover ? style_hover_card(th) : th.card);
            if (selected || hover) {
                c.round_fill(row_bg_left, y + s(1), row_bg_right, y + h - s(1), s(5), row_base);
            }
            if (row.session_index < 0 || row.session_index >= static_cast<int>(user_sessions_.size()))
                continue;
            const UserSession& sess = user_sessions_[static_cast<size_t>(row.session_index)];
            if (row.kind == 1) {
                std::vector<const core::ProcessInfo*> procs = usrs_session_procs(snapshot_, sess);
                const bool has_children = !procs.empty();
                const bool exp = has_children && usrs_expanded(st, sess.session_id);
                if (has_children) {
                    c.text(fonts_.icons_small, exp ? glyph::kChevronDown : glyph::kChevronRight,
                           RECT{ name_left, y, name_left + s(16), y + h },
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
                }
                const int text_left = name_left + (has_children ? s(20) : 0);
                const std::wstring user = sess.user.empty() ? (L"Session " + std::to_wstring(sess.session_id)) : sess.user;
                c.text(fonts_.body, user, RECT{ text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                const bool has_state = !sess.state.empty();
                c.text(fonts_.body, has_state ? sess.state : L"\u2014",
                       RECT{ st.col_rects[1].left + s(8), y, st.col_rects[1].right - s(4), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                       has_state ? (sess.active ? th.text : th.text2) : th.text2);
                const std::wstring cpu_text = core::format_cpu_percent(sess.cpu_percent);
                usrs_draw_cell(c, th, fonts_.body, st.col_rects[2], y, h, 2, cpu_text, sess.cpu_percent, true,
                               row_base);
                const std::wstring mem_text = core::format_bytes(sess.mem_bytes);
                const double mem_pct = (mem_total > 0 && sess.mem_bytes > 0)
                                           ? static_cast<double>(sess.mem_bytes) * 100.0 / static_cast<double>(mem_total)
                                           : 0.0;
                usrs_draw_cell(c, th, fonts_.body, st.col_rects[3], y, h, 3, mem_text, mem_pct, true, row_base);
                const uint64_t disk = sess.disk_read_bps + sess.disk_write_bps;
                const std::wstring disk_text = core::format_disk_rate(disk);
                const double disk_pct = std::min(100.0, static_cast<double>(disk) * 100.0 / (100.0 * 1024.0 * 1024.0));
                usrs_draw_cell(c, th, fonts_.body, st.col_rects[4], y, h, 4, disk_text, disk_pct, true, row_base);
                const uint64_t net = sess.net_sent_bps + sess.net_recv_bps;
                if (net == 0) {
                    usrs_draw_cell(c, th, fonts_.body, st.col_rects[5], y, h, 5, L"\u2014", 0.0, false, row_base);
                } else {
                    const std::wstring net_text = core::format_net_rate(net);
                    const double net_pct = std::min(100.0, static_cast<double>(net) * 8.0 / 1e6);
                    usrs_draw_cell(c, th, fonts_.body, st.col_rects[5], y, h, 5, net_text, net_pct, true, row_base);
                }
            } else {
                const core::ProcessInfo* p = core::find_process(snapshot_, row.pid);
                if (!p)
                    continue;
                const int text_left = name_left + s(20);
                const std::wstring name = p->display_name.empty() ? p->name : p->display_name;
                c.text(fonts_.small, name, RECT{ text_left, y, st.col_rects[0].right - s(6), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                const bool suspended = (p->flags & core::ProcessFlags::Suspended) != 0;
                c.text(fonts_.small, suspended ? L"Suspended" : L"Running",
                       RECT{ st.col_rects[1].left + s(8), y, st.col_rects[1].right - s(4), y + h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                       suspended ? usrs_warn_fg(th) : th.text2);
                usrs_draw_cell(c, th, fonts_.small, st.col_rects[2], y, h, 2, core::format_cpu_percent(p->cpu_percent),
                               p->cpu_percent, true, row_base);
                const double mem_pct = (mem_total > 0 && p->working_set > 0)
                                           ? static_cast<double>(p->working_set) * 100.0 / static_cast<double>(mem_total)
                                           : 0.0;
                usrs_draw_cell(c, th, fonts_.small, st.col_rects[3], y, h, 3, core::format_bytes(p->working_set), mem_pct,
                               true, row_base);
                const uint64_t disk = p->disk_read_bps + p->disk_write_bps;
                usrs_draw_cell(c, th, fonts_.small, st.col_rects[4], y, h, 4, core::format_disk_rate(disk),
                               std::min(100.0, static_cast<double>(disk) * 100.0 / (100.0 * 1024.0 * 1024.0)), true,
                               row_base);
                if (!p->net_known) {
                    usrs_draw_cell(c, th, fonts_.small, st.col_rects[5], y, h, 5, L"\u2014", 0.0, false, row_base);
                } else {
                    const uint64_t net = p->net_sent_bps + p->net_recv_bps;
                    usrs_draw_cell(c, th, fonts_.small, st.col_rects[5], y, h, 5, core::format_net_rate(net),
                                   std::min(100.0, static_cast<double>(net) * 8.0 / 1e6), true, row_base);
                }
            }
        }
        c.clear_clip();
    }

    const bool bar_hover = mouse_.x >= st.track.left - s(4) && mouse_.x <= st.card.right && mouse_.y >= st.track.top &&
                           mouse_.y <= st.track.bottom;
    draw_scrollbar(c, st.track, st.content_h, st.visible_h, st.scroll, bar_hover, st.drag_scroll, th);
}

bool MainWindow::mouse_users_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    auto& st = users_view_;
    usrs_build(*this, st);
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
    const int ri = usrs_row_at(st, pt);
    if (ri < 0)
        return true;
    const UsersViewState::Row row = st.rows[static_cast<size_t>(ri)];
    if (row.kind == 1) {
        const uint64_t now = GetTickCount64();
        const bool dbl = st.last_click_session == row.session_id && st.last_click_ms != 0 &&
                         now - st.last_click_ms <= static_cast<uint64_t>(GetDoubleClickTime());
        const bool chev_click = pt.x >= st.col_rects[0].left + s(4) && pt.x < st.col_rects[0].left + s(28);
        usrs_select_row(st, row);
        if (row.session_index >= 0 && row.session_index < static_cast<int>(user_sessions_.size())) {
            const bool has_children = !usrs_session_procs(snapshot_, user_sessions_[static_cast<size_t>(row.session_index)]).empty();
            if (has_children && (chev_click || dbl)) {
                usrs_toggle_expand(st, row.session_id);
                st.last_click_ms = 0;
                st.last_click_session = 0;
            } else {
                st.last_click_ms = has_children ? now : 0;
                st.last_click_session = has_children ? row.session_id : 0;
            }
        }
    } else {
        usrs_select_row(st, row);
        st.last_click_ms = 0;
        st.last_click_session = 0;
    }
    return true;
}

bool MainWindow::mouse_users_up(POINT pt)
{
    (void)pt;
    if (users_view_.drag_scroll) {
        users_view_.drag_scroll = false;
        return true;
    }
    return false;
}

bool MainWindow::mouse_users_move(POINT pt)
{
    auto& st = users_view_;
    if (!st.drag_scroll)
        return false;
    usrs_build(*this, st);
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

bool MainWindow::wheel_users(int delta, POINT pt)
{
    auto& st = users_view_;
    usrs_build(*this, st);
    if (!rect_contains(lt_.page_area, pt))
        return false;
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (max_off <= 0)
        return false;
    const int steps = delta / WHEEL_DELTA;
    int off = st.scroll - steps * s(32) * 3;
    if (off < 0)
        off = 0;
    if (off > max_off)
        off = max_off;
    if (off == st.scroll)
        return false;
    st.scroll = off;
    return true;
}

bool MainWindow::key_users_down(UINT vk, bool ctrl, bool shift)
{
    (void)ctrl;
    (void)shift;
    auto& st = users_view_;
    usrs_build(*this, st);
    if (st.rows.empty())
        return false;
    const int cur = usrs_selected_row_index(st);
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
        const int page = std::max(1, st.visible_h / std::max(1, s(32)));
        target = cur >= 0 ? std::max(0, cur - page) : 0;
        break;
    }
    case VK_NEXT: {
        const int page = std::max(1, st.visible_h / std::max(1, s(32)));
        target = cur >= 0 ? std::min(static_cast<int>(st.rows.size()) - 1, cur + page) : 0;
        break;
    }
    case VK_LEFT:
    case VK_RIGHT: {
        if (cur < 0)
            return false;
        const uint32_t sid = st.rows[static_cast<size_t>(cur)].session_id;
        const bool exp = usrs_expanded(st, sid);
        if (vk == VK_LEFT && exp) {
            usrs_toggle_expand(st, sid);
            return true;
        }
        if (vk == VK_RIGHT && !exp) {
            const int si = st.rows[static_cast<size_t>(cur)].session_index;
            bool has_children = false;
            if (si >= 0 && si < static_cast<int>(user_sessions_.size()))
                has_children = !usrs_session_procs(snapshot_, user_sessions_[static_cast<size_t>(si)]).empty();
            if (has_children) {
                usrs_toggle_expand(st, sid);
                return true;
            }
        }
        return false;
    }
    default:
        return false;
    }
    if (target < 0)
        return false;
    usrs_select_row(st, st.rows[static_cast<size_t>(target)]);
    usrs_ensure_visible(st, target);
    return true;
}
