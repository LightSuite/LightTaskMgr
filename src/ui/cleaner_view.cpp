#include "main_window.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {

constexpr int clnp_kPad = 16;
constexpr int clnp_kCardGap = 12;

struct ClnpLayout {
    RECT card1{};
    RECT card2{};
    RECT header{};
    RECT path{};
    RECT last_clean{};
    RECT status{};
    RECT btn_open{};
    RECT btn_boost{};
    RECT btn_analyze{};
    RECT btn_show{};
    RECT para1{};
    RECT para2{};
    RECT para3{};
    RECT para4{};
    bool has_status = false;
    bool has_para4 = false;
};

ClnpLayout clnp_measure(MainWindow& w, Canvas& c)
{
    ClnpLayout L;
    const RECT area = w.layout().page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return L;
    const CleanerInfo& info = w.cleaner();
    const int pad = w.s(clnp_kPad);
    const int inner_l = area.left + pad;
    const int inner_r = area.right - pad;

    // ---- card 1
    int y = area.top + pad;
    L.header = RECT{ inner_l, y, inner_r, y + w.s(24) };
    y += w.s(24) + w.s(8);
    L.path = RECT{ inner_l, y, inner_r, y + w.s(20) };
    y += w.s(22);
    L.last_clean = RECT{ inner_l, y, inner_r, y + w.s(20) };
    y += w.s(22);
    L.has_status = !info.status_text.empty();
    if (L.has_status) {
        L.status = RECT{ inner_l, y, inner_r, y + w.s(20) };
        y += w.s(22);
    }
    y += w.s(8);

    auto tw = [&](const std::wstring& label) {
        return static_cast<int>(c.text_size(w.fonts().button, label).cx);
    };
    const int btn_h = w.s(32);
    const int gap = w.s(8);
    const int min_w = w.s(110);
    auto place = [&](RECT& r, const std::wstring& label, int& x) {
        const int bw = std::max(min_w, tw(label) + w.s(28));
        r = RECT{ x, y, x + bw, y + btn_h };
        x += bw + gap;
    };
    int x = inner_l;
    place(L.btn_open, L"Open LightCleaner", x);
    place(L.btn_boost, L"Boost", x);
    place(L.btn_analyze, L"Analyze", x);
    place(L.btn_show, L"Show window", x);
    L.card1 = RECT{ area.left, area.top, area.right, y + btn_h + pad };

    // ---- card 2
    const int inner_w = std::max(w.s(80), inner_r - inner_l);
    const int line_h = w.s(20);
    const int para_gap = w.s(6);
    const wchar_t* p1 =
        L"LightTaskMgr only reads LightCleaner's LightLink status and sends boost, analyze and show_window commands.";
    const wchar_t* p2 =
        L"LightCleaner (an elevated peer app) applies its own safe rules and keeps its own backups.";
    const wchar_t* p3 = L"LightTaskMgr never edits LightCleaner's config or state files.";
    const wchar_t* p4 =
        L"LightCleaner is not installed. Install LightCleaner to enable Boost, Analyze and Show window.";
    L.has_para4 = !info.installed;

    int cy = L.card1.bottom + w.s(clnp_kCardGap);
    int ty = cy + pad;
    ty += w.s(22) + w.s(6); // "How it works" title row
    auto place_para = [&](RECT& r, const wchar_t* text) {
        const int h = measure_wrapped(c, w.fonts().small, text, inner_w, line_h);
        r = RECT{ inner_l, ty, inner_r, ty + h };
        ty += h + para_gap;
    };
    place_para(L.para1, p1);
    place_para(L.para2, p2);
    place_para(L.para3, p3);
    if (L.has_para4)
        place_para(L.para4, p4);
    ty -= para_gap;
    L.card2 = RECT{ area.left, cy, area.right, ty + pad };
    return L;
}

} // namespace

void MainWindow::paint_cleaner(Canvas& c)
{
    CleanerViewState& st = cleaner_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    Theme& th = theme();
    const CleanerInfo& info = cleaner();
    const int pad = s(clnp_kPad);
    const bool installed = info.installed;
    const bool fresh = info.link_fresh;

    const ClnpLayout L = clnp_measure(*this, c);
    st.btn_open = L.btn_open;
    st.btn_boost = L.btn_boost;
    st.btn_analyze = L.btn_analyze;
    st.btn_show = L.btn_show;

    // ---- card 1: LightCleaner status
    paint_card(c, L.card1);
    const int inner_l = L.card1.left + pad;
    const int inner_r = L.card1.right - pad;
    const int header_mid = (L.header.top + L.header.bottom) / 2;

    std::wstring badge_text;
    COLORREF badge_fg = th.text2;
    if (!installed) {
        badge_text = L"Not installed";
        badge_fg = th.warn;
    } else if (fresh) {
        badge_text = L"Active";
        badge_fg = th.good;
    } else {
        badge_text = L"Ready";
        badge_fg = th.text2;
    }
    const int badge_w = badge_width(c, badge_text);
    c.text(fonts().body_strong, L"LightCleaner",
           RECT{ inner_l, L.header.top, inner_r - badge_w - s(8), L.header.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    paint_badge(c, inner_r, header_mid, badge_text, badge_fg,
                blend_color(th.card, badge_fg, th.dark ? 0.20 : 0.13));

    if (installed) {
        const std::wstring path = ellipsize_middle(c, fonts().small, info.exe_path.empty() ? L"\u2014" : info.exe_path,
                                                   inner_r - inner_l);
        c.text(fonts().small, path, L.path, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               th.text2);
    } else {
        c.text(fonts().small, L"LightCleaner is not installed.", L.path,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    }
    const std::wstring last =
        L"Last clean: " + (info.last_clean.empty() ? std::wstring(L"\u2014") : info.last_clean);
    c.text(fonts().small, last, L.last_clean, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           th.text2);
    if (L.has_status) {
        c.text(fonts().small, L"LightLink: " + info.status_text, L.status,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    }

    const bool open_en = installed;
    const bool boost_en = installed && fresh;
    const bool analyze_en = installed && fresh;
    const bool show_en = fresh;
    paint_btn(c, L.btn_open, L"Open LightCleaner", ButtonKind::Accent, rect_contains(L.btn_open, mouse_pos()),
              !open_en);
    paint_btn(c, L.btn_boost, L"Boost", ButtonKind::Neutral, rect_contains(L.btn_boost, mouse_pos()), !boost_en);
    paint_btn(c, L.btn_analyze, L"Analyze", ButtonKind::Neutral, rect_contains(L.btn_analyze, mouse_pos()),
              !analyze_en);
    paint_btn(c, L.btn_show, L"Show window", ButtonKind::Neutral, rect_contains(L.btn_show, mouse_pos()), !show_en);

    // ---- card 2: How it works
    paint_card(c, L.card2);
    c.text(fonts().body_strong, L"How it works",
           RECT{ inner_l, L.card2.top + pad, inner_r, L.card2.top + pad + s(22) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    const int line_h = s(20);
    const wchar_t* p1 =
        L"LightTaskMgr only reads LightCleaner's LightLink status and sends boost, analyze and show_window commands.";
    const wchar_t* p2 =
        L"LightCleaner (an elevated peer app) applies its own safe rules and keeps its own backups.";
    const wchar_t* p3 = L"LightTaskMgr never edits LightCleaner's config or state files.";
    const wchar_t* p4 =
        L"LightCleaner is not installed. Install LightCleaner to enable Boost, Analyze and Show window.";
    draw_wrapped(c, fonts().small, p1, L.para1, th.text2, line_h);
    draw_wrapped(c, fonts().small, p2, L.para2, th.text2, line_h);
    draw_wrapped(c, fonts().small, p3, L.para3, th.text2, line_h);
    if (L.has_para4)
        draw_wrapped(c, fonts().small, p4, L.para4, th.text2, line_h);
}

bool MainWindow::mouse_cleaner_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    CleanerViewState& st = cleaner_view_;
    const CleanerInfo& info = cleaner();
    const bool installed = info.installed;
    const bool fresh = info.link_fresh;
    if (st.btn_open.right > st.btn_open.left && rect_contains(st.btn_open, pt)) {
        if (installed)
            do_cleaner_open();
        return true;
    }
    if (st.btn_boost.right > st.btn_boost.left && rect_contains(st.btn_boost, pt)) {
        if (installed && fresh)
            do_cleaner_boost();
        return true;
    }
    if (st.btn_analyze.right > st.btn_analyze.left && rect_contains(st.btn_analyze, pt)) {
        if (installed && fresh)
            do_cleaner_analyze();
        return true;
    }
    if (st.btn_show.right > st.btn_show.left && rect_contains(st.btn_show, pt)) {
        if (fresh)
            do_cleaner_show();
        return true;
    }
    return false;
}

bool MainWindow::mouse_cleaner_up(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::mouse_cleaner_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_cleaner(int delta, POINT pt)
{
    (void)delta;
    (void)pt;
    return false;
}

bool MainWindow::key_cleaner_down(UINT vk, bool ctrl, bool shift)
{
    (void)vk;
    (void)ctrl;
    (void)shift;
    return false;
}
