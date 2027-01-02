#include "main_window.h"

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

#include "../platform/storage.h"

namespace {

constexpr int rules_kPad = 14;
constexpr int rules_kCardPad = 12;
constexpr int rules_kGap = 10;
constexpr int rules_kWheelStep = 60;
constexpr int rules_kRuleCardH = 68;
constexpr int rules_kEmptyH = 96;
constexpr int rules_kLabelW = 84;

const uint32_t kPriorityValues[6] = { 0, 0x40, 0x4000, 0x20, 0x8000, 0x80 };

void rules_clamp_scroll(RulesViewState& st)
{
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
    const int max_scroll = std::max(0, st.content_h - view_h);
    st.scroll = std::max(0, std::min(st.scroll, max_scroll));
}

void rules_drag_to(RulesViewState& st, POINT pt)
{
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
    if (st.content_h <= view_h)
        return;
    const int track_h = static_cast<int>(st.scroll_track.bottom - st.scroll_track.top);
    const int thumb_h = static_cast<int>(st.scroll_thumb.bottom - st.scroll_thumb.top);
    const int usable = track_h - thumb_h;
    if (usable <= 0)
        return;
    const int max_scroll = st.content_h - view_h;
    const int off = std::max(0, std::min(usable, static_cast<int>(pt.y - st.drag_grab - st.scroll_track.top)));
    st.scroll = static_cast<int>(static_cast<long long>(off) * max_scroll / usable);
    rules_clamp_scroll(st);
}

// Compact segmented control: each pill sized to its label (measured button font
// + horizontal padding, clamped to min_w), right-aligned to right_edge.
std::vector<RECT> rules_segmented(MainWindow& w, Canvas& c, int top, int height, int right_edge,
                                  const std::vector<std::wstring>& labels, int min_w)
{
    const int pill_h = w.s(28);
    const int pill_gap = w.s(4);
    std::vector<int> widths;
    widths.reserve(labels.size());
    int total = 0;
    for (size_t i = 0; i < labels.size(); ++i) {
        const int tw = static_cast<int>(c.text_size(w.fonts().small_strong, labels[i]).cx) + w.s(20);
        const int pw = std::max(w.s(min_w), tw);
        widths.push_back(pw);
        total += pw + (i > 0 ? pill_gap : 0);
    }
    int x = right_edge - total;
    const int y = top + (height - pill_h) / 2;
    std::vector<RECT> pills;
    pills.reserve(labels.size());
    for (size_t i = 0; i < labels.size(); ++i) {
        pills.push_back(RECT{ x, y, x + widths[i], y + pill_h });
        x += widths[i] + pill_gap;
    }
    return pills;
}

int rules_priority_index(uint32_t cls)
{
    for (int i = 0; i < 6; ++i) {
        if (kPriorityValues[i] == cls)
            return i;
    }
    return 0;
}

uint64_t rules_parse_mask(const std::wstring& raw, bool& ok)
{
    ok = true;
    std::wstring t;
    for (wchar_t ch : raw) {
        if (!std::iswspace(ch))
            t.push_back(ch);
    }
    if (t.empty())
        return 0;
    if (t.rfind(L"0x", 0) == 0 || t.rfind(L"0X", 0) == 0)
        t = t.substr(2);
    if (t.empty()) {
        ok = false;
        return 0;
    }
    for (wchar_t ch : t) {
        if (!std::iswxdigit(ch)) {
            ok = false;
            return 0;
        }
    }
    wchar_t* end = nullptr;
    const unsigned long long v = std::wcstoull(t.c_str(), &end, 16);
    if (!end || *end != L'\0') {
        ok = false;
        return 0;
    }
    return static_cast<uint64_t>(v);
}

std::wstring rules_mask_text(uint64_t mask)
{
    if (mask == 0)
        return std::wstring();
    wchar_t buf[32] = {};
    std::swprintf(buf, 32, L"0x%llX", static_cast<unsigned long long>(mask));
    return buf;
}

COLORREF rules_good_fg(const Theme& t)
{
    return t.dark ? t.good : blend_color(t.good, t.text, 0.32);
}

// Logical height of the compact inline rule form.
int rules_form_height()
{
    int h = rules_kPad;
    h += 28 + 8; // header row (title + Save/Cancel)
    h += 30 + 6; // app/path field
    h += 24 + 4; // match full path
    h += 30 + 6; // priority
    h += 30 + 6; // efficiency
    h += 30 + 6; // affinity
    h += 28 + 6; // watchdog checkbox + threshold/duration steppers
    h += 30;     // action segmented
    h += 12;     // bottom padding
    return h;
}

} // namespace

void MainWindow::rules_open_new(const std::wstring& match, bool match_path)
{
    RulesViewState& st = rules_view_;
    st.form_active = true;
    st.form_editing = false;
    st.form_id = 0;
    st.draft = core::Rule{};
    st.draft.enabled = true;
    st.draft.match = match;
    st.draft.match_path = match_path;
    st.match_edit.set(match);
    st.match_edit.active = true;
    st.match_edit.select_all_text();
    st.affinity_edit.clear();
    st.affinity_edit.active = false;
    st.form_focus = 0;
    st.scroll = 0;
}

void MainWindow::rules_open_edit(uint64_t rule_id)
{
    RulesViewState& st = rules_view_;
    for (const core::Rule& r : settings_.rules) {
        if (r.id != rule_id)
            continue;
        st.form_active = true;
        st.form_editing = true;
        st.form_id = r.id;
        st.draft = r;
        st.match_edit.set(r.match);
        st.match_edit.active = true;
        st.match_edit.select_all_text();
        st.affinity_edit.set(rules_mask_text(r.affinity_mask));
        st.affinity_edit.active = false;
        st.form_focus = 0;
        st.scroll = 0;
        return;
    }
}

void MainWindow::rules_persist_and_reset()
{
    persist_settings();
    rule_engine_.reset();
}

void MainWindow::rules_commit_form()
{
    RulesViewState& st = rules_view_;
    if (!st.form_active)
        return;
    std::wstring match = st.match_edit.text;
    const size_t b = match.find_first_not_of(L" \t\r\n");
    const size_t e = match.find_last_not_of(L" \t\r\n");
    if (b == std::wstring::npos) {
        set_status(L"Enter an app name or path pattern for the rule.");
        return;
    }
    match = match.substr(b, e - b + 1);
    bool mask_ok = true;
    const uint64_t mask = rules_parse_mask(st.affinity_edit.text, mask_ok);
    if (!mask_ok) {
        set_status(L"Enter a CPU affinity mask in hex (for example 0xFF) or leave it empty.");
        st.form_focus = 1;
        st.affinity_edit.active = true;
        return;
    }
    st.draft.match = match;
    st.draft.affinity_mask = mask;
    st.draft.cpu_threshold = std::max(1, std::min(100, st.draft.cpu_threshold));
    st.draft.duration_s = std::max(1, std::min(3600, st.draft.duration_s));
    if (st.form_editing) {
        bool found = false;
        for (core::Rule& r : settings_.rules) {
            if (r.id == st.form_id) {
                r = st.draft;
                found = true;
                break;
            }
        }
        if (!found) {
            st.draft.id = core::rules_next_id(settings_.rules);
            settings_.rules.push_back(st.draft);
        }
    } else {
        st.draft.id = core::rules_next_id(settings_.rules);
        settings_.rules.push_back(st.draft);
    }
    st.form_active = false;
    st.form_editing = false;
    st.form_id = 0;
    st.match_edit.active = false;
    st.affinity_edit.active = false;
    rules_persist_and_reset();
    set_status(L"Rule saved.");
}

void MainWindow::paint_rules(Canvas& c)
{
    RulesViewState& st = rules_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    st.area = area;
    st.btn_add = RECT{};
    st.btn_save = RECT{};
    st.btn_cancel = RECT{};
    st.rows.clear();
    Theme& th = theme();
    const int pad = s(rules_kPad);
    const int gap = s(rules_kGap);
    const int card_pad = s(rules_kCardPad);
    const int card_l = area.left;
    const int card_r = area.right - s(kScrollContentInset);
    const int inner_l = card_l + pad;
    const int inner_r = card_r - pad;
    const int label_w = s(rules_kLabelW);
    const int ctl_l = inner_l + label_w;
    const int ctl_r = inner_r;

    // ---- content height
    int content_h = s(36) + s(8);
    const int form_h = st.form_active ? s(rules_form_height()) : 0;
    if (st.form_active)
        content_h += form_h + gap;
    for (size_t i = 0; i < settings_.rules.size(); ++i)
        content_h += s(rules_kRuleCardH) + (i + 1 < settings_.rules.size() ? gap : 0);
    if (settings_.rules.empty())
        content_h += s(rules_kEmptyH);
    st.content_h = std::max(0, content_h);
    const int view_h = std::max(1, static_cast<int>(area.bottom - area.top));
    rules_clamp_scroll(st);
    st.scroll_track = RECT{ area.right - s(kScrollTrackInset + kScrollTrackWidth), area.top,
                            area.right - s(kScrollTrackInset), area.bottom };

    c.set_clip(area.left, area.top, area.right, area.bottom);
    int y = area.top - st.scroll;

    // ---- compact toolbar
    {
        const int bh = s(30);
        const std::wstring add_label = L"Add rule";
        const int bw = std::max(s(92), static_cast<int>(c.text_size(fonts().button, add_label).cx) + s(26));
        const int top = y + s(3);
        st.btn_add = RECT{ inner_r - bw, top, inner_r, top + bh };
        c.text(fonts().small, L"Applied automatically on every refresh.",
               RECT{ inner_l, y + s(2), st.btn_add.left - s(16), y + s(34) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        paint_btn(c, st.btn_add, add_label, ButtonKind::Accent, rect_contains(st.btn_add, mouse_pos()), false);
        y += s(36) + s(8);
    }

    // ---- compact inline add/edit form (label column + aligned controls)
    if (st.form_active) {
        const int form_top = y;
        st.form_card = RECT{ card_l, form_top, card_r, form_top + form_h };
        paint_card(c, st.form_card);
        auto row_label = [&](const wchar_t* text, int row_y, int row_h) {
            c.text(fonts().small, text, RECT{ inner_l, row_y, ctl_l - s(10), row_y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        };
        int fy = form_top + pad;
        // Header row: title left, Save/Cancel right.
        const int bh = s(28);
        const std::wstring save_label = st.form_editing ? L"Save" : L"Add rule";
        const std::wstring cancel_label = L"Cancel";
        const int sw = std::max(s(78), static_cast<int>(c.text_size(fonts().button, save_label).cx) + s(24));
        const int cw = std::max(s(70), static_cast<int>(c.text_size(fonts().button, cancel_label).cx) + s(24));
        st.btn_save = RECT{ ctl_r - sw, fy, ctl_r, fy + bh };
        st.btn_cancel = RECT{ st.btn_save.left - s(8) - cw, fy, st.btn_save.left - s(8), fy + bh };
        c.text(fonts().body_strong, st.form_editing ? L"Edit rule" : L"New rule",
               RECT{ inner_l, fy, st.btn_cancel.left - s(12), fy + bh },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        paint_btn(c, st.btn_cancel, cancel_label, ButtonKind::Neutral, rect_contains(st.btn_cancel, mouse_pos()),
                  false);
        paint_btn(c, st.btn_save, save_label, ButtonKind::Accent, rect_contains(st.btn_save, mouse_pos()), false);
        fy += s(28) + s(8);

        // App or path pattern.
        row_label(L"App or path", fy, s(30));
        st.field_match = RECT{ ctl_l, fy, ctl_r, fy + s(30) };
        draw_text_edit(c, fonts().body, st.match_edit, st.field_match, th.text, th.text2,
                       L"e.g. msedge.exe or C:\\Program Files\\App\\*.exe",
                       st.form_focus == 0 && st.form_active, th.control,
                       st.form_focus == 0 ? th.accent : th.border, th.accent,
                       caret_blink_.visible);
        fy += s(30) + s(6);

        // Match full path checkbox.
        {
            const int tw = static_cast<int>(c.text_size(fonts().body, L"Match full path").cx);
            st.chk_path_box = RECT{ ctl_l, fy + s(3), ctl_l + s(16), fy + s(19) };
            st.chk_path_row = RECT{ ctl_l, fy, ctl_l + s(16) + s(8) + tw + s(8), fy + s(24) };
            paint_check_row(c, st.chk_path_row, st.chk_path_box, L"Match full path", st.draft.match_path);
        }
        fy += s(24) + s(4);

        // Priority segmented.
        {
            const std::vector<std::wstring> labels = { L"None", L"Idle", L"Below normal", L"Normal",
                                                       L"Above normal", L"High" };
            const std::vector<RECT> pills = rules_segmented(*this, c, fy, s(30), ctl_r, labels, 52);
            for (size_t i = 0; i < 6 && i < pills.size(); ++i)
                st.pill_priority[i] = pills[i];
            row_label(L"Priority", fy, s(30));
            paint_segmented(c, pills, labels, rules_priority_index(st.draft.priority_class), mouse_pos());
        }
        fy += s(30) + s(6);

        // Efficiency segmented.
        {
            const std::vector<std::wstring> labels = { L"No change", L"Off", L"On" };
            const std::vector<RECT> pills = rules_segmented(*this, c, fy, s(30), ctl_r, labels, 60);
            for (size_t i = 0; i < 3 && i < pills.size(); ++i)
                st.pill_eff[i] = pills[i];
            row_label(L"Efficiency", fy, s(30));
            paint_segmented(c, pills, labels, st.draft.efficiency + 1, mouse_pos());
        }
        fy += s(30) + s(6);

        // CPU affinity mask.
        row_label(L"CPU affinity", fy, s(30));
        st.field_affinity = RECT{ ctl_l, fy, ctl_r, fy + s(30) };
        draw_text_edit(c, fonts().body, st.affinity_edit, st.field_affinity, th.text, th.text2,
                       L"Hex mask, optional (e.g. 0xFF)", st.form_focus == 1 && st.form_active, th.control,
                       st.form_focus == 1 ? th.accent : th.border, th.accent,
                       caret_blink_.visible);
        fy += s(30) + s(6);

        // Watchdog row: checkbox + threshold/duration steppers inline.
        {
            row_label(L"Watchdog", fy, s(28));
            const std::wstring enabled_label = L"Enabled";
            const int ew = static_cast<int>(c.text_size(fonts().small_strong, enabled_label).cx);
            st.chk_watchdog_box = RECT{ ctl_l, fy + s(5), ctl_l + s(16), fy + s(21) };
            st.chk_watchdog_row = RECT{ ctl_l, fy, ctl_l + s(16) + s(8) + ew + s(8), fy + s(28) };
            const bool whover = rect_contains(st.chk_watchdog_row, mouse_pos());
            paint_check(c, st.chk_watchdog_box, st.draft.watchdog_enabled, false, false, whover);
            c.text(fonts().small_strong, enabled_label,
                   RECT{ st.chk_watchdog_box.right + s(8), fy, st.chk_watchdog_row.right - s(4), fy + s(28) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            int x = st.chk_watchdog_row.right + s(10);
            const int sh = s(26);
            const int sy = fy + s(1);
            c.text(fonts().small, L"CPU \u2265", RECT{ x, fy, x + s(38), fy + s(28) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
            x += s(40);
            st.st_thr_minus = RECT{ x, sy, x + s(24), sy + sh };
            st.st_thr_val = RECT{ st.st_thr_minus.right, sy, st.st_thr_minus.right + s(50), sy + sh };
            st.st_thr_plus = RECT{ st.st_thr_val.right, sy, st.st_thr_val.right + s(24), sy + sh };
            paint_stepper(c, st.st_thr_minus, st.st_thr_val, st.st_thr_plus,
                          std::to_wstring(st.draft.cpu_threshold) + L"%", mouse_pos(), true);
            x = st.st_thr_plus.right + s(10);
            c.text(fonts().small, L"for", RECT{ x, fy, x + s(22), fy + s(28) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
            x += s(24);
            st.st_dur_minus = RECT{ x, sy, x + s(24), sy + sh };
            st.st_dur_val = RECT{ st.st_dur_minus.right, sy, st.st_dur_minus.right + s(46), sy + sh };
            st.st_dur_plus = RECT{ st.st_dur_val.right, sy, st.st_dur_val.right + s(24), sy + sh };
            paint_stepper(c, st.st_dur_minus, st.st_dur_val, st.st_dur_plus,
                          std::to_wstring(st.draft.duration_s), mouse_pos(), true);
            x = st.st_dur_plus.right + s(6);
            c.text(fonts().small, L"s", RECT{ x, fy, x + s(12), fy + s(28) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
        }
        fy += s(28) + s(6);

        // Watchdog action segmented.
        {
            const std::vector<std::wstring> labels = { L"Lower priority", L"Efficiency", L"SmartTrim" };
            const std::vector<RECT> pills = rules_segmented(*this, c, fy, s(30), ctl_r, labels, 72);
            for (size_t i = 0; i < 3 && i < pills.size(); ++i)
                st.pill_watch[i] = pills[i];
            row_label(L"Action", fy, s(30));
            paint_segmented(c, pills, labels, static_cast<int>(st.draft.watchdog_action), mouse_pos());
        }
        y = form_top + form_h + gap;
    } else {
        st.form_card = RECT{};
        st.field_match = RECT{};
        st.field_affinity = RECT{};
        st.chk_path_row = RECT{};
        st.chk_path_box = RECT{};
        st.chk_watchdog_row = RECT{};
        st.chk_watchdog_box = RECT{};
        st.btn_save = RECT{};
        st.btn_cancel = RECT{};
        for (int i = 0; i < 6; ++i)
            st.pill_priority[i] = RECT{};
        for (int i = 0; i < 3; ++i) {
            st.pill_eff[i] = RECT{};
            st.pill_watch[i] = RECT{};
        }
        st.st_thr_minus = st.st_thr_val = st.st_thr_plus = RECT{};
        st.st_dur_minus = st.st_dur_val = st.st_dur_plus = RECT{};
    }

    // ---- compact rule cards
    const int card_h = s(rules_kRuleCardH);
    for (size_t i = 0; i < settings_.rules.size(); ++i) {
        const core::Rule& r = settings_.rules[i];
        const RECT card{ card_l, y, card_r, y + card_h };
        RulesViewState::RuleRowRects rr;
        rr.row = card;
        const int title_top = card.top + card_pad;
        const int btn_h = s(24);
        const std::wstring del_label = L"Delete";
        const std::wstring edit_label = L"Edit";
        const int dw = std::max(s(58), static_cast<int>(c.text_size(fonts().button, del_label).cx) + s(22));
        const int ew = std::max(s(48), static_cast<int>(c.text_size(fonts().button, edit_label).cx) + s(22));
        rr.btn_delete = RECT{ inner_r - dw, title_top - s(1), inner_r, title_top - s(1) + btn_h };
        rr.btn_edit = RECT{ rr.btn_delete.left - s(6) - ew, rr.btn_delete.top, rr.btn_delete.left - s(6),
                            rr.btn_delete.top + btn_h };
        const std::wstring enabled_label = L"Enabled";
        const int enabled_w = static_cast<int>(c.text_size(fonts().small_strong, enabled_label).cx);
        const int toggle_label_r = rr.btn_edit.left - s(12);
        rr.toggle_box = RECT{ toggle_label_r - enabled_w - s(6) - s(16), title_top + s(3),
                              toggle_label_r - enabled_w - s(6), title_top + s(19) };
        rr.toggle_hit = RECT{ rr.toggle_box.left - s(4), title_top - s(2), toggle_label_r, title_top + s(24) };
        st.rows.push_back(rr);
        const int title_right = rr.toggle_hit.left - s(10);
        if (card.bottom <= area.top || card.top >= area.bottom) {
            y += card_h + (i + 1 < settings_.rules.size() ? gap : 0);
            continue;
        }
        paint_card(c, card);
        const std::wstring title = (r.match_path ? L"Path  " : L"App  ") + r.match;
        c.text(fonts().body_strong, title, RECT{ inner_l, title_top, title_right, title_top + s(22) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               r.enabled ? th.text : th.text2);
        const bool thover = rect_contains(rr.toggle_hit, mouse_pos());
        paint_check(c, rr.toggle_box, r.enabled, false, false, thover);
        c.text(fonts().small_strong, enabled_label,
               RECT{ rr.toggle_box.right + s(6), title_top, toggle_label_r, title_top + s(22) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, r.enabled ? th.text : th.text2);
        paint_btn(c, rr.btn_edit, edit_label, ButtonKind::Neutral, rect_contains(rr.btn_edit, mouse_pos()), false);
        paint_btn(c, rr.btn_delete, del_label, ButtonKind::Neutral, rect_contains(rr.btn_delete, mouse_pos()),
                  false);
        // One compact line: description left, matching status right.
        const std::wstring status = core::rule_match_status(r, snapshot());
        const int status_w = std::min(s(210), static_cast<int>(c.text_size(fonts().small, status).cx) + s(4));
        const int line_top = title_top + s(26);
        c.text(fonts().small, status, RECT{ inner_r - status_w, line_top, inner_r, line_top + s(18) },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               !r.enabled ? style_disabled(th) : (status.rfind(L"Matches", 0) == 0 ? rules_good_fg(th) : th.text2));
        c.text(fonts().small, core::rule_summary(r),
               RECT{ inner_l, line_top, inner_r - status_w - s(12), line_top + s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        y += card_h + (i + 1 < settings_.rules.size() ? gap : 0);
    }
    if (settings_.rules.empty()) {
        const RECT empty{ card_l, y, card_r, y + s(rules_kEmptyH) };
        paint_card(c, empty);
        paint_empty(c, empty, L"No rules yet",
                    L"Right-click a process \u2192 Always for this app\u2026 or choose Add rule.");
    }
    c.clear_clip();

    if (st.content_h > view_h) {
        st.scroll_thumb = scrollbar_thumb_rect(st.scroll_track, st.content_h, view_h, st.scroll);
        const RECT hit_zone{ area.right - s(20), area.top, area.right, area.bottom };
        draw_scrollbar(c, st.scroll_track, st.content_h, view_h, st.scroll, rect_contains(hit_zone, mouse_pos()),
                       st.drag_scroll, th);
    } else {
        st.scroll_thumb = RECT{};
    }
}

bool MainWindow::mouse_rules_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    RulesViewState& st = rules_view_;
    if (st.area.right <= st.area.left)
        return false;
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
    if (st.content_h > view_h) {
        const RECT hit_zone{ st.area.right - s(20), st.area.top, st.area.right, st.area.bottom };
        if (rect_contains(hit_zone, pt)) {
            st.scroll_thumb = scrollbar_thumb_rect(st.scroll_track, st.content_h, view_h, st.scroll);
            if (rect_contains(st.scroll_thumb, pt)) {
                st.drag_scroll = true;
                st.drag_grab = static_cast<int>(pt.y - st.scroll_thumb.top);
            } else {
                st.scroll = scrollbar_offset_from_point(st.scroll_track, pt, st.content_h, view_h, st.scroll);
                rules_clamp_scroll(st);
            }
            return true;
        }
    }
    if (!rect_contains(st.area, pt))
        return false;
    if (st.btn_add.right > st.btn_add.left && rect_contains(st.btn_add, pt)) {
        rules_open_new(L"", false);
        set_status(L"Editing a new rule.");
        return true;
    }

    auto hit = [&](RECT r) { return r.right > r.left && rect_contains(r, pt); };
    if (st.form_active) {
        if (hit(st.field_match)) {
            st.form_focus = 0;
            st.match_edit.active = true;
            st.affinity_edit.active = false;
            // Single click places the caret under the pointer; double click
            // selects the whole field (MainWindow::on_lbutton_dblclk).
            const size_t c = text_edit_caret_from_x(fonts().body, st.match_edit, st.field_match, pt.x, dpi_);
            st.match_edit.caret = st.match_edit.anchor = c;
            sync_caret_blink(true);
            return true;
        }
        if (hit(st.field_affinity)) {
            st.form_focus = 1;
            st.affinity_edit.active = true;
            st.match_edit.active = false;
            const size_t c = text_edit_caret_from_x(fonts().body, st.affinity_edit, st.field_affinity, pt.x, dpi_);
            st.affinity_edit.caret = st.affinity_edit.anchor = c;
            sync_caret_blink(true);
            return true;
        }
        if (hit(st.chk_path_row)) {
            st.draft.match_path = !st.draft.match_path;
            return true;
        }
        if (hit(st.chk_watchdog_row)) {
            st.draft.watchdog_enabled = !st.draft.watchdog_enabled;
            return true;
        }
        for (int i = 0; i < 6; ++i) {
            if (hit(st.pill_priority[i])) {
                st.draft.priority_class = kPriorityValues[i];
                return true;
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (hit(st.pill_eff[i])) {
                st.draft.efficiency = i - 1;
                return true;
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (hit(st.pill_watch[i])) {
                st.draft.watchdog_action = static_cast<core::RuleWatchAction>(i);
                return true;
            }
        }
        if (hit(st.st_thr_minus)) {
            st.draft.cpu_threshold = std::max(5, st.draft.cpu_threshold - 5);
            return true;
        }
        if (hit(st.st_thr_plus)) {
            st.draft.cpu_threshold = std::min(100, st.draft.cpu_threshold + 5);
            return true;
        }
        if (hit(st.st_dur_minus)) {
            st.draft.duration_s = std::max(1, st.draft.duration_s - 1);
            return true;
        }
        if (hit(st.st_dur_plus)) {
            st.draft.duration_s = std::min(3600, st.draft.duration_s + 1);
            return true;
        }
        if (hit(st.btn_save)) {
            rules_commit_form();
            return true;
        }
        if (hit(st.btn_cancel)) {
            st.form_active = false;
            st.form_editing = false;
            st.form_id = 0;
            st.match_edit.active = false;
            st.affinity_edit.active = false;
            set_status(L"Rule edit cancelled.");
            return true;
        }
    }
    if (!st.form_active || pt.y > st.form_card.bottom) {
        for (size_t i = 0; i < st.rows.size() && i < settings_.rules.size(); ++i) {
            const RulesViewState::RuleRowRects& rr = st.rows[i];
            if (hit(rr.toggle_hit)) {
                settings_.rules[i].enabled = !settings_.rules[i].enabled;
                rules_persist_and_reset();
                set_status(settings_.rules[i].enabled ? L"Rule enabled." : L"Rule disabled.");
                return true;
            }
            if (hit(rr.btn_edit)) {
                rules_open_edit(settings_.rules[i].id);
                return true;
            }
            if (hit(rr.btn_delete)) {
                const uint64_t id = settings_.rules[i].id;
                settings_.rules.erase(std::remove_if(settings_.rules.begin(), settings_.rules.end(),
                                                     [id](const core::Rule& r) { return r.id == id; }),
                                      settings_.rules.end());
                if (st.form_active && st.form_editing && st.form_id == id) {
                    st.form_active = false;
                    st.form_editing = false;
                    st.form_id = 0;
                }
                rules_persist_and_reset();
                set_status(L"Rule deleted.");
                return true;
            }
        }
    }
    return false;
}

bool MainWindow::mouse_rules_up(POINT pt)
{
    (void)pt;
    rules_view_.drag_scroll = false;
    return false;
}

bool MainWindow::mouse_rules_move(POINT pt)
{
    RulesViewState& st = rules_view_;
    if (!st.drag_scroll)
        return false;
    rules_drag_to(st, pt);
    return true;
}

bool MainWindow::wheel_rules(int delta, POINT pt)
{
    RulesViewState& st = rules_view_;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(st.area, pt))
        return false;
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
    if (st.content_h <= view_h)
        return false;
    st.scroll -= lines * s(rules_kWheelStep);
    rules_clamp_scroll(st);
    return true;
}

bool MainWindow::key_rules_down(UINT vk, bool ctrl, bool shift)
{
    RulesViewState& st = rules_view_;
    if (!st.form_active)
        return false;
    TextEdit& edit = st.form_focus == 0 ? st.match_edit : st.affinity_edit;
    if (vk == VK_RETURN) {
        rules_commit_form();
        return true;
    }
    if (vk == VK_ESCAPE) {
        st.form_active = false;
        st.form_editing = false;
        st.form_id = 0;
        st.match_edit.active = false;
        st.affinity_edit.active = false;
        set_status(L"Rule edit cancelled.");
        return true;
    }
    if (vk == VK_TAB) {
        st.form_focus = st.form_focus == 0 ? 1 : 0;
        st.match_edit.active = st.form_focus == 0;
        st.affinity_edit.active = st.form_focus == 1;
        return true;
    }
    if (ctrl && (vk == 'V' || vk == 'v')) {
        std::wstring clip = clipboard_get_text();
        std::wstring single;
        for (wchar_t ch : clip) {
            if (ch == L'\r' || ch == L'\n')
                continue;
            single.push_back(ch);
        }
        if (st.form_focus == 1) {
            std::wstring hex;
            for (wchar_t ch : single) {
                if (std::iswxdigit(ch) || ch == L'x' || ch == L'X')
                    hex.push_back(ch);
            }
            edit.insert(hex);
        } else {
            edit.insert(single);
        }
        return true;
    }
    if (ctrl && (vk == 'A' || vk == 'a')) {
        edit.select_all_text();
        return true;
    }
    if (ctrl && (vk == 'C' || vk == 'c')) {
        if (edit.has_selection()) {
            const size_t lo = std::min(edit.caret, edit.anchor);
            const size_t hi = std::max(edit.caret, edit.anchor);
            clipboard_set_text(edit.text.substr(lo, hi - lo));
        }
        return true;
    }
    return edit.handle_key(vk, ctrl, shift);
}

void MainWindow::char_rules(wchar_t ch)
{
    RulesViewState& st = rules_view_;
    if (!st.form_active)
        return;
    if (st.form_focus == 0) {
        st.match_edit.handle_char(ch, 260);
    } else if (std::iswxdigit(ch) || ch == L'x' || ch == L'X') {
        st.affinity_edit.handle_char(ch, 20);
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}
