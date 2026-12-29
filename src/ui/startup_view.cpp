#include "main_window.h"

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

#include "../core/filter.h"

namespace {

constexpr int stp_kToolbarH = 36;
constexpr int stp_kToolbarGap = 10;
constexpr int stp_kRowH = 34;
constexpr int stp_kHeaderH = 30;
constexpr int stp_kPadX = 16;
constexpr int stp_kWheelStep = 68;

int stp_ci_compare(const std::wstring& a, const std::wstring& b)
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

std::wstring stp_key(const StartupEntry& e)
{
    return e.name + L"|" + (e.source == StartupSource::RunRegistry ? L"reg" : L"folder") + L"|" + e.location;
}

std::wstring stp_location_label(const StartupEntry& e)
{
    if (e.source == StartupSource::StartupFolder)
        return L"Startup folder";
    return e.scope == StartupScope::User ? L"Run (user)" : L"Run (machine)";
}

std::wstring stp_status_label(const StartupEntry& e)
{
    return e.enabled ? L"Enabled" : L"Disabled";
}

std::vector<StartupEntry> stp_build_rows(MainWindow& w, const StartupViewState& st)
{
    std::vector<StartupEntry> rows;
    const std::vector<StartupEntry>& all = w.startup_entries();
    const ProcessFilter f = parse_filter(w.search_text());
    rows.reserve(all.size());
    for (const StartupEntry& e : all) {
        if (!f.empty()) {
            const std::wstring hay = e.name + L" " + e.publisher + L" " + e.command + L" " + e.location;
            if (!matches_plain(f, hay))
                continue;
        }
        rows.push_back(e);
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const StartupEntry& a, const StartupEntry& b) {
        int cmp = 0;
        if (st.sort_col == 0)
            cmp = stp_ci_compare(a.name, b.name);
        else if (st.sort_col == 1)
            cmp = stp_ci_compare(a.publisher, b.publisher);
        else
            cmp = stp_ci_compare(stp_status_label(a), stp_status_label(b));
        if (cmp == 0)
            cmp = stp_ci_compare(stp_key(a), stp_key(b));
        return st.sort_desc ? cmp > 0 : cmp < 0;
    });
    return rows;
}

int stp_resolve_selected(MainWindow& w, StartupViewState& st, std::vector<StartupEntry>& rows)
{
    rows = stp_build_rows(w, st);
    st.selected = -1;
    if (st.selected_key.empty())
        return -1;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (stp_key(rows[i]) == st.selected_key) {
            st.selected = static_cast<int>(i);
            return st.selected;
        }
    }
    return -1;
}

void stp_clamp_scroll(StartupViewState& st)
{
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    const int max_scroll = std::max(0, st.content_h - view_h);
    st.scroll = std::max(0, std::min(st.scroll, max_scroll));
}

void stp_drag_to(StartupViewState& st, POINT pt)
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
    stp_clamp_scroll(st);
}

} // namespace

void MainWindow::paint_startup(Canvas& c)
{
    StartupViewState& st = startup_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    Theme& th = theme();

    std::vector<StartupEntry> rows;
    const int sel = stp_resolve_selected(*this, st, rows);
    const int n = static_cast<int>(rows.size());
    const bool has_all = !startup_entries().empty();
    const bool has_sel = sel >= 0 && sel < n;
    const StartupEntry* sel_entry = has_sel ? &rows[static_cast<size_t>(sel)] : nullptr;

    // ---- toolbar: adaptive Enable/Disable + Open location (right aligned)
    const int btn_h = s(30);
    const int tb_top = area.top + s(3);
    const std::wstring loc_label = L"Open location";
    const int loc_w = std::max(s(112), static_cast<int>(c.text_size(fonts().button, loc_label).cx) + s(28));
    st.btn_location = RECT{ area.right - loc_w, tb_top, area.right, tb_top + btn_h };
    const std::wstring toggle_label = (sel_entry && sel_entry->enabled) ? L"Disable" : L"Enable";
    const int toggle_w = std::max(s(84), static_cast<int>(c.text_size(fonts().button, L"Disable").cx) + s(28));
    st.btn_toggle = RECT{ st.btn_location.left - s(8) - toggle_w, tb_top, st.btn_location.left - s(8),
                          tb_top + btn_h };
    paint_btn(c, st.btn_toggle, toggle_label, ButtonKind::Accent, rect_contains(st.btn_toggle, mouse_pos()),
              !has_sel);
    paint_btn(c, st.btn_location, loc_label, ButtonKind::Neutral,
              rect_contains(st.btn_location, mouse_pos()), !has_sel);

    // ---- table card
    const RECT card{ area.left, area.top + s(stp_kToolbarH + stp_kToolbarGap), area.right, area.bottom };
    st.card = card;
    paint_card(c, card);
    st.header = RECT{ card.left + 1, card.top + 1, card.right - 1, card.top + s(stp_kHeaderH) };
    st.body = RECT{ card.left, st.header.bottom, card.right, card.bottom - 1 };
    st.scroll_track = RECT{ card.right - s(kScrollTrackInset + kScrollTrackWidth), st.body.top + s(4),
                            card.right - s(kScrollTrackInset), card.bottom - s(8) };
    const int row_h = s(stp_kRowH);
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    st.content_h = n * row_h + s(4);
    stp_clamp_scroll(st);

    const int tx0 = card.left + s(stp_kPadX);
    const int tx1 = card.right - s(kScrollContentInset);
    const int col_loc = tx1 - s(108);
    const int col_impact = col_loc - s(118);
    const int col_status = col_impact - s(86);
    const int flex_w = std::max(s(160), col_status - tx0);
    const int col_pub = tx0 + flex_w * 56 / 100;
    const int col_left[5] = { tx0, col_pub, col_status, col_impact, col_loc };
    const int col_right[5] = { col_pub - s(8), col_status - s(8), col_impact - s(8), col_loc - s(8), tx1 };

    const wchar_t* labels[5] = { L"Name", L"Publisher", L"Status", L"Startup impact", L"Location" };
    for (int i = 0; i < 5; ++i) {
        if (i < 3) {
            st.sort_cells[i] = RECT{ col_left[i], st.header.top, col_right[i] + s(8), st.header.bottom };
        } else {
            st.sort_cells[i] = RECT{};
        }
        std::wstring label = labels[i];
        if (i < 3 && i == st.sort_col)
            label += st.sort_desc ? L" \u25BE" : L"\u25B4";
        const bool hover = i < 3 && rect_contains(st.sort_cells[i], mouse_pos());
        c.text(fonts().column, label, RECT{ col_left[i], st.header.top, col_right[i], st.header.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               hover ? th.text : th.text2);
    }
    c.fill_rect(card.left + 1, st.header.bottom, card.right - 1, st.header.bottom + 1, th.border);

    if (n == 0) {
        if (startup_.empty() && !startup_loaded_)
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom },
                        L"Loading startup apps\u2026", L"Reading sign-in entries.");
        else if (has_all)
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom },
                        L"No matching startup apps", L"No startup app matches the current search.");
        else
            paint_empty(c, RECT{ st.body.left, st.body.top, tx1 + s(12), st.body.bottom },
                        L"No startup apps found", L"Nothing is registered to run at sign-in.");
    } else {
        c.set_clip(card.left + 1, st.body.top, card.right - 1, st.body.bottom);
        for (int i = 0; i < n; ++i) {
            const int top = st.body.top + s(2) + i * row_h - st.scroll;
            const int bottom = top + row_h;
            if (bottom <= st.body.top || top >= st.body.bottom)
                continue;
            const StartupEntry& e = rows[static_cast<size_t>(i)];
            const RECT r{ card.left + s(4), top, tx1, bottom };
            if (i == st.selected) {
                c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_current_row(th));
            } else if (rect_contains(r, mouse_pos())) {
                c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_hover_card(th));
            }
            c.text(fonts().body, e.name.empty() ? L"\u2014" : e.name,
                   RECT{ col_left[0], top, col_right[0], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, e.publisher.empty() ? L"\u2014" : e.publisher,
                   RECT{ col_left[1], top, col_right[1], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   e.publisher.empty() ? th.text2 : th.text);
            c.text(fonts().small, stp_status_label(e), RECT{ col_left[2], top, col_right[2], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   e.enabled ? th.good : th.text2);
            const std::wstring impact = e.impact.empty() ? std::wstring(L"Not measured") : e.impact;
            c.text(fonts().small, impact, RECT{ col_left[3], top, col_right[3], bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts().small, stp_location_label(e), RECT{ col_left[4], top, col_right[4], bottom },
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

bool MainWindow::mouse_startup_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    StartupViewState& st = startup_view_;
    if (st.btn_toggle.right > st.btn_toggle.left && rect_contains(st.btn_toggle, pt)) {
        std::vector<StartupEntry> rows;
        const int sel = stp_resolve_selected(*this, st, rows);
        if (sel >= 0 && sel < static_cast<int>(rows.size())) {
            const StartupEntry entry = rows[static_cast<size_t>(sel)];
            do_startup_toggle(entry, !entry.enabled);
        }
        return true;
    }
    if (st.btn_location.right > st.btn_location.left && rect_contains(st.btn_location, pt)) {
        std::vector<StartupEntry> rows;
        const int sel = stp_resolve_selected(*this, st, rows);
        if (sel >= 0 && sel < static_cast<int>(rows.size())) {
            const StartupEntry entry = rows[static_cast<size_t>(sel)];
            do_open_location(entry.exe_path.empty() ? entry.location : entry.exe_path);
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
                stp_clamp_scroll(st);
            }
            return true;
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (st.sort_cells[i].right > st.sort_cells[i].left && rect_contains(st.sort_cells[i], pt)) {
            if (st.sort_col == i) {
                st.sort_desc = !st.sort_desc;
            } else {
                st.sort_col = i;
                st.sort_desc = false;
            }
            st.scroll = 0;
            return true;
        }
    }
    if (st.body.right > st.body.left && rect_contains(st.body, pt)) {
        const int row_h = s(stp_kRowH);
        const int idx = static_cast<int>((pt.y - st.body.top + st.scroll) / std::max(1, row_h));
        std::vector<StartupEntry> rows = stp_build_rows(*this, st);
        if (idx >= 0 && idx < static_cast<int>(rows.size())) {
            st.selected = idx;
            st.selected_key = stp_key(rows[static_cast<size_t>(idx)]);
        }
        return true;
    }
    return false;
}

bool MainWindow::mouse_startup_up(POINT pt)
{
    (void)pt;
    startup_view_.drag_scroll = false;
    return false;
}

bool MainWindow::mouse_startup_move(POINT pt)
{
    StartupViewState& st = startup_view_;
    if (!st.drag_scroll)
        return false;
    stp_drag_to(st, pt);
    return true;
}

bool MainWindow::wheel_startup(int delta, POINT pt)
{
    StartupViewState& st = startup_view_;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(st.card, pt))
        return false;
    const int view_h = std::max(1, static_cast<int>(st.body.bottom - st.body.top));
    if (st.content_h <= view_h)
        return false;
    st.scroll -= lines * s(stp_kWheelStep);
    stp_clamp_scroll(st);
    return true;
}

bool MainWindow::key_startup_down(UINT vk, bool ctrl, bool shift)
{
    (void)shift;
    if (ctrl)
        return false;
    StartupViewState& st = startup_view_;
    std::vector<StartupEntry> rows;
    int sel = stp_resolve_selected(*this, st, rows);
    const int n = static_cast<int>(rows.size());
    if (n == 0)
        return false;
    const int row_h = s(stp_kRowH);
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
    st.selected_key = stp_key(rows[static_cast<size_t>(sel)]);
    const int top = sel * row_h;
    if (top < st.scroll)
        st.scroll = top;
    else if (top + row_h > st.scroll + view_h)
        st.scroll = top + row_h - view_h;
    stp_clamp_scroll(st);
    return true;
}
