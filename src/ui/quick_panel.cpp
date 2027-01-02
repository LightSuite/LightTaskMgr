#include "quick_panel.h"

#include <algorithm>

#include "../core/icon_cache.h"
#include "../platform/process_icons.h"
#include "process_icon_paint.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include <windowsx.h>

#include "../app_version.h"
#include "../core/format.h"
#include "../platform/util.h"

namespace {

int qs(int logical, int dpi)
{
    return MulDiv(logical, dpi > 0 ? dpi : 96, 96);
}

std::wstring qp_pair_bytes(uint64_t a, uint64_t b)
{
    const std::wstring sa = core::format_bytes(a);
    const std::wstring sb = core::format_bytes(b);
    const size_t pa = sa.rfind(L' ');
    const size_t pb = sb.rfind(L' ');
    if (pa != std::wstring::npos && pb != std::wstring::npos && sa.substr(pa) == sb.substr(pb))
        return sa.substr(0, pa) + L"/" + sb;
    return sa + L"/" + sb;
}

// Compact anti-aliased sparkline (same visual language as the main graphs:
// neutral plot background, subtle top warn band, mid gridline, translucent
// fill under a smooth monotone curve and an anti-aliased stroke).
void qp_draw_spark(Canvas& c, const Theme& th, RECT r, const float* data, double max_val, COLORREF line,
                   COLORREF surround, int dpi)
{
    if (r.right - r.left < qs(16, dpi) || r.bottom - r.top < qs(12, dpi))
        return;
    const int radius = qs(6, dpi);
    const COLORREF gbg = blend_color(surround, th.bg, 0.60);
    const COLORREF gedge = blend_color(surround, th.border, 0.9);
    c.boxed(r.left, r.top, r.right, r.bottom, radius, gbg, gedge);
    const RECT inner{ r.left + 1, r.top + 1, r.right - 1, r.bottom - 1 };
    const int gw = static_cast<int>(inner.right - inner.left);
    const int gh = static_cast<int>(inner.bottom - inner.top);
    if (gw < 6 || gh < 6)
        return;
    const COLORREF grid = blend_color(th.card, th.border, 0.7);
    const COLORREF top_band = blend_color(gbg, th.warn, th.dark ? 0.08 : 0.05);
    const int quarter = inner.top + gh / 4;
    const int mid = inner.top + gh / 2;
    c.fill_rect(inner.left, inner.top, inner.right, quarter, top_band);
    c.fill_rect(inner.left, mid, inner.right, mid + 1, grid);
    for (int j = 1; j <= 5; ++j) {
        const int x = inner.left + gw * j / 6;
        c.fill_rect(x, inner.top, x + 1, inner.bottom, grid);
    }
    // PCHIP y positions (oldest index 59 on the left, newest 0 on the right).
    double v[60];
    for (int k = 0; k < 60; ++k)
        v[k] = std::max(0.0, static_cast<double>(data[59 - k]));
    double d[59];
    for (int k = 0; k < 59; ++k)
        d[k] = v[k + 1] - v[k];
    double m[60];
    m[0] = d[0];
    m[59] = d[58];
    for (int k = 1; k < 59; ++k) {
        const double a = d[k - 1], b = d[k];
        m[k] = (a * b > 0.0) ? (2.0 * a * b / (a + b)) : 0.0;
    }
    const double maxv = max_val > 0.0 ? max_val : 1.0;
    const double span = gw > 1 ? static_cast<double>(gw - 1) : 1.0;
    std::vector<float> ys(static_cast<size_t>(gw) + 1);
    for (int x = 0; x < gw; ++x) {
        const double u = (gw > 1 ? static_cast<double>(x) / span : 0.0) * 59.0;
        int k = static_cast<int>(u);
        double f = u - static_cast<double>(k);
        if (k >= 59) {
            k = 58;
            f = 1.0;
        }
        const double f2 = f * f, f3 = f2 * f;
        double val = (2.0 * f3 - 3.0 * f2 + 1.0) * v[k] + (f3 - 2.0 * f2 + f) * m[k] +
                     (-2.0 * f3 + 3.0 * f2) * v[k + 1] + (f3 - f2) * m[k + 1];
        val = std::max(0.0, std::min(maxv, val));
        double y = static_cast<double>(inner.bottom) - (val / maxv) * static_cast<double>(gh);
        y = std::max(static_cast<double>(inner.top), std::min(static_cast<double>(inner.bottom), y));
        ys[static_cast<size_t>(x)] = static_cast<float>(y);
    }
    ys[static_cast<size_t>(gw)] = ys[static_cast<size_t>(gw > 0 ? gw - 1 : 0)];
    const COLORREF fill_col = blend_color(gbg, line, 0.16);
    const COLORREF fill_top = blend_color(top_band, line, 0.16);
    const COLORREF fill_grid = blend_color(grid, line, 0.16);
    c.set_clip(inner.left, inner.top, inner.right, inner.bottom);
    // Fill pass.
    for (int x = 0; x < gw; ++x) {
        const float yf = ys[static_cast<size_t>(x)];
        if (yf >= static_cast<float>(inner.bottom))
            continue;
        const int yi = static_cast<int>(std::floor(yf));
        const float frac = yf - static_cast<float>(yi);
        const int px = inner.left + x;
        if (frac > 0.001f && yi >= inner.top && yi < inner.bottom) {
            COLORREF base = (yi == mid) ? fill_grid : (yi < quarter ? fill_top : fill_col);
            c.fill_rect(px, yi, px + 1, yi + 1, blend_color(base, line, 0.16 * (1.0 - frac)));
        }
        int start = yi + 1;
        if (frac <= 0.001f)
            start = yi;
        if (start < inner.top)
            start = inner.top;
        if (start >= inner.bottom)
            continue;
        const int q_end = std::min<int>(static_cast<int>(inner.bottom), std::max(start, quarter));
        if (q_end > start)
            c.fill_rect(px, start, px + 1, q_end, (x % (gw / 6 + 1) == (gw / 6)) ? fill_grid : fill_top);
        const int m_start = std::max(q_end, mid);
        const int m_end = std::min<int>(static_cast<int>(inner.bottom), m_start + 1);
        if (m_end > m_start)
            c.fill_rect(px, m_start, px + 1, m_end, fill_grid);
        const int rest_start = std::max(q_end, m_end);
        if (inner.bottom > rest_start)
            c.fill_rect(px, rest_start, px + 1, inner.bottom, fill_col);
    }
    // Line pass (anti-aliased vertical spans following the curve).
    const float half = std::max(0.75f, static_cast<float>(qs(2, dpi)) * 0.5f);
    for (int x = 0; x < gw; ++x) {
        const float yA = ys[static_cast<size_t>(x)];
        const float yB = ys[static_cast<size_t>(x + 1)];
        float lo = std::min(yA, yB) - half;
        float hi = std::max(yA, yB) + half;
        lo = std::max(lo, static_cast<float>(inner.top));
        hi = std::min(hi, static_cast<float>(inner.bottom));
        int r0 = static_cast<int>(std::floor(lo));
        int r1 = static_cast<int>(std::ceil(hi));
        r0 = std::max(r0, static_cast<int>(inner.top));
        r1 = std::min(r1, static_cast<int>(inner.bottom));
        const int px = inner.left + x;
        for (int rr = r0; rr < r1; ++rr) {
            const float cov = std::min(hi, static_cast<float>(rr + 1)) - std::max(lo, static_cast<float>(rr));
            if (cov <= 0.001f)
                continue;
            const COLORREF base = (rr == mid) ? fill_grid : (rr < quarter ? fill_top : fill_col);
            c.fill_rect(px, rr, px + 1, rr + 1, blend_color(base, line, std::min(1.0, static_cast<double>(cov))));
        }
    }
    c.clear_clip();
}

void qp_button(Canvas& c, const Theme& th, const UiFonts& fonts, RECT r, const std::wstring& label,
               bool accent, bool hover, bool enabled, int dpi)
{
    const int radius = qs(6, dpi);
    COLORREF fill = th.card;
    COLORREF edge = th.border;
    COLORREF fg = th.text;
    if (accent) {
        fill = enabled ? (hover ? style_accent_hover(th) : th.accent) : style_disabled(th);
        edge = fill;
        fg = enabled ? th.on_accent : th.text2;
    } else if (!enabled) {
        fill = th.card;
        fg = style_disabled(th);
    } else if (hover) {
        fill = style_hover_card(th);
    }
    c.boxed(r.left, r.top, r.right, r.bottom, radius, fill, edge);
    c.text(fonts.button, label, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
}

// ------------------------------------------------------------------ flyout

struct QuickPanelWin {
    QuickPanelCallbacks cb;
    QuickPanelData data;
    QuickPanelLayout layout;
    Theme theme;
    UiFonts fonts;
    HICON icon = nullptr;
    int dpi = 96;
    int hover = 0;
    bool boosted = false;
    ULONGLONG boosted_until = 0;
    int post_action = 0; // 1 open main, 2 open cleaner
    bool done = false;
    bool armed = false;
};

LRESULT CALLBACK qp_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    QuickPanelWin* st = reinterpret_cast<QuickPanelWin*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = static_cast<QuickPanelWin*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR: {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        const int hit = quick_panel_hit(st->layout, pt);
        SetCursor(LoadCursorW(nullptr, hit != QPHit_None ? IDC_HAND : IDC_ARROW));
        return TRUE;
    }
    case WM_ACTIVATE:
        if (st->armed && LOWORD(wp) == WA_INACTIVE && !st->done) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (st->armed && !st->done && reinterpret_cast<HWND>(lp) != hwnd) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_TIMER: {
        if (wp == 1) {
            if (st->cb.snapshot)
                st->data = st->cb.snapshot();
            if (st->boosted && GetTickCount64() >= st->boosted_until)
                st->boosted = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        const int hit = quick_panel_hit(st->layout, pt);
        // Mouse capture suppresses WM_SETCURSOR; keep the hit-test cursor live.
        SetCursor(LoadCursorW(nullptr, hit != QPHit_None ? IDC_HAND : IDC_ARROW));
        if (hit != st->hover) {
            st->hover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (st->hover != 0) {
            st->hover = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        return 0;
    case WM_LBUTTONUP: {
        RECT cr{};
        GetClientRect(hwnd, &cr);
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (!rect_contains(cr, pt)) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        const int hit = quick_panel_hit(st->layout, pt);
        if (hit == QPHit_Refresh) {
            if (st->cb.refresh)
                st->cb.refresh();
            if (st->cb.snapshot)
                st->data = st->cb.snapshot();
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (hit == QPHit_Boost) {
            if (st->data.cleaner_installed && st->data.cleaner_ready && st->cb.boost_cleaner &&
                st->cb.boost_cleaner()) {
                st->boosted = true;
                st->boosted_until = GetTickCount64() + 1800;
                if (st->cb.snapshot)
                    st->data = st->cb.snapshot();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } else if (hit == QPHit_OpenCleaner) {
            if (st->data.cleaner_installed) {
                st->post_action = 2;
                st->done = true;
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
        } else if (hit == QPHit_Open) {
            st->post_action = 1;
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int w = rc.right - rc.left;
        const int h = rc.bottom - rc.top;
        if (w > 0 && h > 0) {
            Canvas c;
            if (c.begin(dc, w, h, st->theme.bg, st->dpi, 0, 0)) {
                quick_panel_paint(c, st->theme, st->fonts, st->icon, st->dpi, st->data, st->layout,
                                  st->hover, st->boosted);
                c.end(0, 0);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        st->done = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        st->done = true;
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace

QuickPanelLayout quick_panel_layout(int dpi, bool cleaner_installed)
{
    QuickPanelLayout lop;
    const int pad = qs(14, dpi);
    const int w = qs(kQuickPanelWidthLogical, dpi);
    lop.width = w;
    lop.header = RECT{ pad, pad, w - pad, pad + qs(34, dpi) };
    const int card_x0 = pad;
    const int card_x1 = w - pad;
    const int card_top = pad + qs(36, dpi) + qs(10, dpi);
    const int inner_pad = qs(12, dpi);
    const int cx0 = card_x0 + inner_pad;
    const int cx1 = card_x1 - inner_pad;
    int cy = card_top + inner_pad;

    lop.cpu_label = RECT{ cx0, cy, cx1, cy + qs(18, dpi) };
    cy += qs(18, dpi);
    lop.cpu_graph = RECT{ cx0, cy, cx1, cy + qs(44, dpi) };
    cy += qs(44, dpi) + qs(10, dpi);

    lop.mem_label = RECT{ cx0, cy, cx1, cy + qs(18, dpi) };
    cy += qs(18, dpi);
    lop.mem_graph = RECT{ cx0, cy, cx1, cy + qs(44, dpi) };
    cy += qs(44, dpi) + qs(10, dpi);

    lop.sep1_y = cy;
    cy += qs(1, dpi) + qs(8, dpi);
    lop.top_row = RECT{ cx0, cy, cx1, cy + qs(22, dpi) };
    cy += qs(22, dpi);
    lop.proc_row = RECT{ cx0, cy, cx1, cy + qs(22, dpi) };
    cy += qs(22, dpi) + qs(8, dpi);

    if (cleaner_installed) {
        lop.sep2_y = cy;
        cy += qs(1, dpi) + qs(8, dpi);
        lop.cleaner_row = RECT{ cx0, cy, cx1, cy + qs(20, dpi) };
        cy += qs(20, dpi) + qs(6, dpi);
        const int gap = qs(8, dpi);
        const int bw = (cx1 - cx0 - gap) / 2;
        lop.btn_boost = RECT{ cx0, cy, cx0 + bw, cy + qs(30, dpi) };
        lop.btn_cleaner = RECT{ cx0 + bw + gap, cy, cx1, cy + qs(30, dpi) };
        lop.has_cleaner_buttons = true;
        cy += qs(30, dpi) + qs(8, dpi);
    } else {
        lop.sep2_y = cy;
        cy += qs(1, dpi) + qs(8, dpi);
        lop.cleaner_note = RECT{ cx0, cy, cx1, cy + qs(18, dpi) };
        cy += qs(18, dpi) + qs(8, dpi);
    }

    const int card_bottom = cy + inner_pad - qs(2, dpi);
    lop.card = RECT{ card_x0, card_top, card_x1, card_bottom };
    int y = card_bottom + qs(10, dpi);
    lop.row_refresh = RECT{ pad, y, w - pad, y + qs(34, dpi) };
    y += qs(34, dpi);
    lop.row_open = RECT{ pad, y, w - pad, y + qs(34, dpi) };
    y += qs(34, dpi) + qs(12, dpi);
    lop.height = y;
    return lop;
}

int quick_panel_hit(const QuickPanelLayout& layout, POINT pt)
{
    if (rect_contains(layout.btn_boost, pt))
        return QPHit_Boost;
    if (rect_contains(layout.btn_cleaner, pt))
        return QPHit_OpenCleaner;
    if (rect_contains(layout.row_refresh, pt))
        return QPHit_Refresh;
    if (rect_contains(layout.row_open, pt))
        return QPHit_Open;
    return QPHit_None;
}

void quick_panel_paint(Canvas& c, const Theme& theme, const UiFonts& fonts, HICON icon, int dpi,
                       const QuickPanelData& data, const QuickPanelLayout& lop, int hover_hit, bool boosted)
{
    const Theme& th = theme;
    const int w = lop.width;
    const int h = lop.height;
    const int pad = qs(14, dpi);
    // Rounded panel surface + 1px border.
    c.round_fill(0, 0, w, h, qs(12, dpi), th.card);
    c.ring(0, 0, w, h, qs(12, dpi), 1, th.border, th.card);

    // Header: app icon + name + version (LightAPO/LightMonitor header layout).
    const int icon_sz = qs(28, dpi);
    if (icon)
        DrawIconEx(c.dc(), pad, lop.header.top + qs(2, dpi), icon, icon_sz, icon_sz, 0, nullptr, DI_NORMAL);
    const int tx = pad + icon_sz + qs(10, dpi);
    c.text(fonts.wordmark, L"LightTaskMgr", RECT{ tx, lop.header.top, w - pad, lop.header.top + qs(20, dpi) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    const std::wstring ver = data.version.empty() ? L"" : (L"v" + data.version);
    c.text(fonts.small, ver, RECT{ tx, lop.header.top + qs(19, dpi), w - pad, lop.header.top + qs(34, dpi) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);

    // Inner card (slightly recessed surface, like the Light quick panels).
    const COLORREF inner_bg = blend_color(th.card, th.bg, 0.65);
    const COLORREF inner_edge = blend_color(th.card, th.border, 0.9);
    c.boxed(lop.card.left, lop.card.top, lop.card.right, lop.card.bottom, qs(10, dpi), inner_bg, inner_edge);

    // CPU row + sparkline.
    c.text(fonts.small, L"CPU", RECT{ lop.cpu_label.left, lop.cpu_label.top, lop.cpu_label.left + qs(90, dpi), lop.cpu_label.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
    std::wstring cpu_val = core::format_cpu_percent(data.cpu_percent);
    if (data.cpu_speed_mhz > 0)
        cpu_val += L" \u00B7 " + core::format_freq_mhz(data.cpu_speed_mhz);
    c.text(fonts.body_strong, cpu_val, RECT{ lop.cpu_label.left + qs(90, dpi), lop.cpu_label.top, lop.cpu_label.right, lop.cpu_label.bottom },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    qp_draw_spark(c, th, lop.cpu_graph, data.cpu_hist, 100.0, th.accent, inner_bg, dpi);

    // Memory row + sparkline.
    c.text(fonts.small, L"Memory", RECT{ lop.mem_label.left, lop.mem_label.top, lop.mem_label.left + qs(90, dpi), lop.mem_label.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
    const std::wstring mem_val = qp_pair_bytes(data.mem_used, data.mem_total) + L" (" +
                                 core::format_percent(data.mem_percent, 0) + L")";
    c.text(fonts.body_strong, mem_val, RECT{ lop.mem_label.left + qs(90, dpi), lop.mem_label.top, lop.mem_label.right, lop.mem_label.bottom },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    qp_draw_spark(c, th, lop.mem_graph, data.mem_hist, 100.0, th.accent, inner_bg, dpi);

    const int cx0 = lop.card.left + qs(12, dpi);
    const int cx1 = lop.card.right - qs(12, dpi);
    c.fill_rect(cx0, lop.sep1_y, cx1, lop.sep1_y + 1, blend_color(inner_bg, th.border, 0.75));

    // Top process + processes/uptime rows.
    c.text(fonts.small, L"Top process", RECT{ lop.top_row.left, lop.top_row.top, lop.top_row.left + qs(96, dpi), lop.top_row.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    const std::wstring top_val = data.top_name.empty()
                                     ? std::wstring(L"\u2014")
                                     : (data.top_name + L" \u00B7 " + core::format_cpu_percent(data.top_cpu) + L" CPU");
    RECT top_text{ lop.top_row.left + qs(96, dpi), lop.top_row.top, lop.top_row.right, lop.top_row.bottom };
    if (!data.top_name.empty()) {
        const int top_icon_sz = qs(16, dpi);
        const int gap = qs(6, dpi);
        const int text_w = static_cast<int>(c.text_size(fonts.body_strong, top_val).cx);
        int icon_x = static_cast<int>(top_text.right) - text_w - gap - top_icon_sz;
        if (icon_x < top_text.left) {
            icon_x = static_cast<int>(top_text.left);
            top_text.left += top_icon_sz + gap;
        }
        const int row_h = static_cast<int>(lop.top_row.bottom - lop.top_row.top);
        const RECT ibox{ icon_x, lop.top_row.top + (row_h - top_icon_sz) / 2, icon_x + top_icon_sz,
                         lop.top_row.top + (row_h - top_icon_sz) / 2 + top_icon_sz };
        const std::wstring key = core::icon_cache_key(data.top_path, data.top_exe);
        const platform::ProcessIconPtr icon =
            key.empty() ? nullptr : platform::icon_get(key, data.top_path, 0);
        paint_process_icon(c, th, fonts, ibox, icon, core::icon_fallback_for(data.top_exe, data.top_name));
    }
    c.text(fonts.body_strong, top_val, top_text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           th.text);
    c.text(fonts.small, L"Processes", RECT{ lop.proc_row.left, lop.proc_row.top, lop.proc_row.left + qs(96, dpi), lop.proc_row.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
    const std::wstring proc_val = core::format_uint(data.process_count) + L" \u00B7 Up " + core::format_duration(data.uptime_ms);
    c.text(fonts.body_strong, proc_val, RECT{ lop.proc_row.left + qs(96, dpi), lop.proc_row.top, lop.proc_row.right, lop.proc_row.bottom },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);

    c.fill_rect(cx0, lop.sep2_y, cx1, lop.sep2_y + 1, blend_color(inner_bg, th.border, 0.75));

    if (lop.has_cleaner_buttons) {
        c.text(fonts.small, L"LightCleaner", RECT{ lop.cleaner_row.left, lop.cleaner_row.top, lop.cleaner_row.left + qs(110, dpi), lop.cleaner_row.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
        const std::wstring cstat = boosted ? L"Boost requested"
                                           : (data.cleaner_status.empty() ? (data.cleaner_ready ? L"Ready" : L"Not running")
                                                                          : data.cleaner_status);
        c.text(fonts.small, cstat, RECT{ lop.cleaner_row.left + qs(100, dpi), lop.cleaner_row.top, lop.cleaner_row.right, lop.cleaner_row.bottom },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, boosted ? th.accent : th.text2);
        qp_button(c, th, fonts, lop.btn_boost, boosted ? L"Boost sent" : L"Boost",
                  true, hover_hit == QPHit_Boost, data.cleaner_ready && !boosted, dpi);
        qp_button(c, th, fonts, lop.btn_cleaner, L"Open LightCleaner",
                  false, hover_hit == QPHit_OpenCleaner, true, dpi);
    } else {
        c.text(fonts.small, L"LightCleaner is not installed.", lop.cleaner_note,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    }

    // Bottom action rows (LightMonitor/LightAPO family pattern): Refresh + Open.
    const struct {
        RECT r;
        const wchar_t* glyph;
        const wchar_t* label;
        int hit;
    } rows[2] = {
        { lop.row_refresh, L"\uE72C", L"Refresh", QPHit_Refresh },
        { lop.row_open, L"\uE8A7", L"Open LightTaskMgr", QPHit_Open },
    };
    for (const auto& row : rows) {
        if (hover_hit == row.hit)
            c.round_fill(row.r.left, row.r.top, row.r.right, row.r.bottom, qs(6, dpi), style_hover_card(th));
        c.text(fonts.icons, row.glyph,
               RECT{ row.r.left + qs(2, dpi), row.r.top, row.r.left + qs(30, dpi), row.r.bottom },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, hover_hit == row.hit ? th.text : th.text2);
        c.text(fonts.body, row.label,
               RECT{ row.r.left + qs(36, dpi), row.r.top, row.r.right - qs(8, dpi), row.r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    }
}

void show_quick_panel(HWND owner, HICON icon, const Theme& theme, const UiFonts& fonts, int dpi,
                      const QuickPanelCallbacks& callbacks)
{
    if (!owner)
        return; // headless render/flow harness: never creates a window
    QuickPanelWin st;
    st.cb = callbacks;
    st.theme = theme;
    st.fonts = fonts;
    st.icon = icon;
    st.dpi = dpi > 0 ? dpi : 96;
    st.data = st.cb.snapshot ? st.cb.snapshot() : QuickPanelData{};
    st.layout = quick_panel_layout(st.dpi, st.data.cleaner_installed);

    static bool registered = false;
    const wchar_t* cls = ltm_runtime_window_class(L"LightTaskMgrQuickPanel");
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = qp_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (RegisterClassExW(&wc))
            registered = true;
    }
    if (!registered)
        return;

    POINT anchor{};
    GetCursorPos(&anchor);
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{};
    if (!GetMonitorInfoW(mon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        if (work.right <= work.left || work.bottom <= work.top) {
            work.left = 0;
            work.top = 0;
            work.right = GetSystemMetrics(SM_CXSCREEN);
            work.bottom = GetSystemMetrics(SM_CYSCREEN);
        }
    } else {
        work = mi.rcWork;
    }
    int w = st.layout.width;
    int h = st.layout.height;
    const int m = qs(8, st.dpi);
    int max_h = (work.bottom - work.top) - 2 * m;
    if (h > max_h && max_h > qs(200, st.dpi)) {
        h = max_h;
        st.layout.height = h;
    }
    int x = work.right - w - m;
    int y = work.bottom - h - m;
    if (x < work.left)
        x = work.left;
    if (x + w > work.right)
        x = work.right - w;
    if (y < work.top)
        y = work.top;
    if (y + h > work.bottom)
        y = work.bottom - h;

    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls, L"LightTaskMgr", WS_POPUP | WS_CLIPCHILDREN, x, y,
                                w, h, nullptr, nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd)
        return;
    const int r = qs(24, st.dpi);
    if (HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, r, r))
        SetWindowRgn(hwnd, rgn, TRUE);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    SetCapture(hwnd);
    {
        // WM_SETCURSOR is not sent while mouse input is captured; apply the same
        // hit-test cursor now so we never inherit the thread's stale cursor.
        POINT cur{};
        GetCursorPos(&cur);
        ScreenToClient(hwnd, &cur);
        const int hit = quick_panel_hit(st.layout, cur);
        SetCursor(LoadCursorW(nullptr, hit != QPHit_None ? IDC_HAND : IDC_ARROW));
    }
    st.armed = true;
    SetTimer(hwnd, 1, 250, nullptr);
    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);

    MSG msg{};
    while (!st.done) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0)
                PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ReleaseCapture();
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    if (st.post_action == 1 && st.cb.open_main)
        st.cb.open_main();
    else if (st.post_action == 2 && st.cb.open_cleaner)
        st.cb.open_cleaner();
}
