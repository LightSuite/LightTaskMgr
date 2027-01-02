#include "main_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../core/format.h"
#include "themed_menu.h"

namespace {

struct PerfsSeries {
    const float* data = nullptr;
    double max_val = 100.0;
    COLORREF color = 0;
    bool fill = false;
    double thickness = 2.0;
};

struct PerfsItem {
    int kind = 0;
    int index = 0;
};

// Background layers under a plot: four 25% level bands, grid lines and the
// pixel row of each band boundary (rows[0] = top/max, rows[4] = bottom/0).
struct PerfsPlotBg {
    RECT inner{};
    COLORREF bands[4]{}; // 0 = 0..25%, 1 = 25..50%, 2 = 50..75%, 3 = 75..100%
    int rows[5]{};
    COLORREF grid = 0;
    int hgrid[3] = { -1, -1, -1 };
    int vgrid[5] = { -1, -1, -1, -1, -1 };
    bool dark = false;
};

struct PerfsGraphStyle {
    std::wstring unit;
    std::wstring max_label;
    bool labels = true;
    bool time_labels = true;
    bool level_labels = true;
    bool bands = true;
};

int perfs_band_at(const PerfsPlotBg& bg, int y)
{
    if (y < bg.rows[1])
        return 3;
    if (y < bg.rows[2])
        return 2;
    if (y < bg.rows[3])
        return 1;
    return 0;
}

bool perfs_is_hgrid(const PerfsPlotBg& bg, int y)
{
    return y == bg.hgrid[0] || y == bg.hgrid[1] || y == bg.hgrid[2];
}

bool perfs_is_vgrid(const PerfsPlotBg& bg, int x)
{
    for (int i = 0; i < 5; ++i) {
        if (bg.vgrid[i] >= 0 && bg.vgrid[i] == x)
            return true;
    }
    return false;
}

// Samples the 60-point history (index 59 oldest on the left, index 0 newest on
// the right) into pixel-space y positions using a monotone cubic (PCHIP)
// interpolation clamped to [0, max_val] so there is no overshoot.
void perfs_sample_curve(const float* data, double max_val, const PerfsPlotBg& bg, int gw, float* ys)
{
    const int gt = bg.inner.top, gb = bg.inner.bottom;
    const int gh = gb - gt;
    double v[60];
    for (int k = 0; k < 60; ++k)
        v[k] = static_cast<double>(data[59 - k]);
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
    for (int x = 0; x < gw; ++x) {
        const double t = gw > 1 ? static_cast<double>(x) / span : 0.0;
        const double u = t * 59.0;
        int k = static_cast<int>(u);
        double f = u - static_cast<double>(k);
        if (k >= 59) {
            k = 58;
            f = 1.0;
        }
        const double f2 = f * f, f3 = f2 * f;
        const double h00 = 2.0 * f3 - 3.0 * f2 + 1.0;
        const double h10 = f3 - 2.0 * f2 + f;
        const double h01 = -2.0 * f3 + 3.0 * f2;
        const double h11 = f3 - f2;
        double val = h00 * v[k] + h10 * m[k] + h01 * v[k + 1] + h11 * m[k + 1];
        if (val < 0.0)
            val = 0.0;
        if (val > maxv)
            val = maxv;
        double y = static_cast<double>(gb) - (val / maxv) * static_cast<double>(gh);
        if (y < static_cast<double>(gt))
            y = static_cast<double>(gt);
        if (y > static_cast<double>(gb))
            y = static_cast<double>(gb);
        ys[x] = static_cast<float>(y);
    }
    ys[gw] = ys[gw > 0 ? gw - 1 : 0];
}

// Smooth anti-aliased plot: per-column vertical spans with fractional edge
// coverage blended against the local band/fill/grid colour (Canvas::fill_rect
// only, never GDI). Fill pass paints the translucent area under the curve,
// line pass paints the polyline (steep columns cover the full span between
// adjacent y values so the line never breaks).
void perfs_plot(Canvas& c, const PerfsPlotBg& bg, const RECT& gr, const PerfsSeries& s, bool fill_pass)
{
    const int gl = gr.left, gt = gr.top, grr = gr.right, gb = gr.bottom;
    const int gw = grr - gl, gh = gb - gt;
    if (gw <= 0 || gh <= 0 || !s.data)
        return;
    float ys_stack[1024];
    std::vector<float> ys_heap;
    float* ys = ys_stack;
    if (gw + 1 > static_cast<int>(sizeof(ys_stack) / sizeof(ys_stack[0]))) {
        ys_heap.resize(static_cast<size_t>(gw + 1));
        ys = ys_heap.data();
    }
    perfs_sample_curve(s.data, s.max_val, bg, gw, ys);
    const double fill_alpha = 0.16;
    if (fill_pass) {
        COLORREF fill_col[4];
        for (int b = 0; b < 4; ++b)
            fill_col[b] = blend_color(bg.bands[b], s.color, fill_alpha);
        const COLORREF fill_grid = blend_color(bg.grid, s.color, fill_alpha);
        for (int x = 0; x < gw; ++x) {
            const float yf = ys[x];
            if (yf >= static_cast<float>(gb))
                continue;
            const int px = gl + x;
            const bool vg = perfs_is_vgrid(bg, px);
            const int yi = static_cast<int>(std::floor(yf));
            const float frac = yf - static_cast<float>(yi);
            int full_start = yi;
            if (frac > 0.001f) {
                if (yi >= gt && yi < gb) {
                    const COLORREF base = (vg || perfs_is_hgrid(bg, yi)) ? fill_grid
                                                                         : fill_col[perfs_band_at(bg, yi)];
                    c.fill_rect(px, yi, px + 1, yi + 1,
                                blend_color(base, s.color, static_cast<double>(1.0f - frac) * fill_alpha));
                }
                full_start = yi + 1;
            }
            if (full_start < gt)
                full_start = gt;
            if (full_start >= gb)
                continue;
            for (int b = 3; b >= 0; --b) {
                const int lo = std::max(full_start, bg.rows[3 - b]);
                const int hi = std::min(gb, bg.rows[4 - b]);
                if (hi <= lo)
                    continue;
                c.fill_rect(px, lo, px + 1, hi, vg ? fill_grid : fill_col[b]);
            }
            if (!vg) {
                for (int k = 0; k < 3; ++k) {
                    const int gy = bg.hgrid[k];
                    if (gy >= full_start && gy < gb)
                        c.fill_rect(px, gy, px + 1, gy + 1, fill_grid);
                }
            }
        }
        return;
    }
    const double half = std::max(0.5, s.thickness * 0.5);
    COLORREF fill_col[4];
    COLORREF fill_grid = bg.grid;
    if (s.fill) {
        for (int b = 0; b < 4; ++b)
            fill_col[b] = blend_color(bg.bands[b], s.color, fill_alpha);
        fill_grid = blend_color(bg.grid, s.color, fill_alpha);
    }
    for (int x = 0; x < gw; ++x) {
        const int px = gl + x;
        const float yA = ys[x];
        const float yB = ys[x + 1];
        float lo = std::min(yA, yB) - static_cast<float>(half);
        float hi = std::max(yA, yB) + static_cast<float>(half);
        if (lo < static_cast<float>(gt))
            lo = static_cast<float>(gt);
        if (hi > static_cast<float>(gb))
            hi = static_cast<float>(gb);
        int r0 = static_cast<int>(std::floor(lo));
        int r1 = static_cast<int>(std::ceil(hi));
        if (r0 < gt)
            r0 = gt;
        if (r1 > gb)
            r1 = gb;
        const bool vg = perfs_is_vgrid(bg, px);
        for (int r = r0; r < r1; ++r) {
            const float cov = std::min(hi, static_cast<float>(r + 1)) - std::max(lo, static_cast<float>(r));
            if (cov <= 0.001f)
                continue;
            COLORREF base = 0;
            if (s.fill && static_cast<float>(r) + 0.5f >= yA) {
                base = (vg || perfs_is_hgrid(bg, r)) ? fill_grid : fill_col[perfs_band_at(bg, r)];
            } else {
                base = (vg || perfs_is_hgrid(bg, r)) ? bg.grid : bg.bands[perfs_band_at(bg, r)];
            }
            c.fill_rect(px, r, px + 1, r + 1, blend_color(base, s.color, std::min(1.0, static_cast<double>(cov))));
        }
    }
}

void perfs_draw_graph(Canvas& c, const Theme& th, const UiFonts& fonts, RECT gr,
                      const std::vector<PerfsSeries>& series, const PerfsGraphStyle& style)
{
    if (gr.right - gr.left < c.s(24) || gr.bottom - gr.top < c.s(24))
        return;
    const int radius = c.s(6);
    const COLORREF gbg = blend_color(th.card, th.bg, 0.65);
    const COLORREF gedge = blend_color(th.card, th.border, 0.9);
    c.boxed(gr.left, gr.top, gr.right, gr.bottom, radius, gbg, gedge);
    const RECT box{ gr.left + 1, gr.top + 1, gr.right - 1, gr.bottom - 1 };
    const int lh = c.s(18);
    const int top_h = style.labels ? (lh + c.s(2)) : 0;
    const int bot_h = style.time_labels ? (lh + c.s(2)) : 0;
    const RECT inner{ box.left, box.top + top_h, box.right, box.bottom - bot_h };
    const int gw = static_cast<int>(inner.right - inner.left);
    const int gh = static_cast<int>(inner.bottom - inner.top);
    if (gw < 8 || gh < 8)
        return;
    PerfsPlotBg bg;
    bg.inner = inner;
    bg.dark = th.dark;
    // Four level bands (25% each) derived only from theme tokens: neutral base,
    // increasing accent tint for the mid bands, subtle warn tint on top.
    bg.bands[0] = gbg;
    bg.bands[1] = style.bands ? blend_color(gbg, th.accent, th.dark ? 0.045 : 0.025) : gbg;
    bg.bands[2] = style.bands ? blend_color(gbg, th.accent, th.dark ? 0.085 : 0.05) : gbg;
    bg.bands[3] = style.bands ? blend_color(gbg, th.warn, th.dark ? 0.10 : 0.09) : gbg;
    bg.rows[0] = inner.top;
    bg.rows[1] = inner.top + gh / 4;
    bg.rows[2] = inner.top + gh / 2;
    bg.rows[3] = inner.top + (gh * 3) / 4;
    bg.rows[4] = inner.bottom;
    bg.grid = blend_color(th.card, th.border, 0.7);
    for (int i = 0; i < 3; ++i)
        bg.hgrid[i] = bg.rows[i + 1];
    for (int j = 0; j < 5; ++j)
        bg.vgrid[j] = inner.left + gw * (j + 1) / 6;
    const bool draw_bands = style.bands && gh >= c.s(48);
    if (draw_bands) {
        c.fill_rect(inner.left, bg.rows[0], inner.right, bg.rows[1], bg.bands[3]);
        c.fill_rect(inner.left, bg.rows[1], inner.right, bg.rows[2], bg.bands[2]);
        c.fill_rect(inner.left, bg.rows[2], inner.right, bg.rows[3], bg.bands[1]);
        c.fill_rect(inner.left, bg.rows[3], inner.right, bg.rows[4], bg.bands[0]);
    }
    // Grid (crisp 1px lines on top of the bands).
    for (int i = 0; i < 3; ++i)
        c.fill_rect(inner.left, bg.hgrid[i], inner.right, bg.hgrid[i] + 1, bg.grid);
    for (int j = 0; j < 5; ++j)
        c.fill_rect(bg.vgrid[j], inner.top, bg.vgrid[j] + 1, inner.bottom, bg.grid);
    c.push_clip(inner.left, inner.top, inner.right, inner.bottom);
    for (const PerfsSeries& s : series) {
        if (s.fill)
            perfs_plot(c, bg, inner, s, true);
    }
    for (const PerfsSeries& s : series)
        perfs_plot(c, bg, inner, s, false);
    c.pop_clip();
    if (style.level_labels && style.labels && gw >= c.s(160) && gh >= c.s(140) && draw_bands) {
        const COLORREF lab = blend_color(th.text2, gbg, 0.22);
        for (int i = 1; i <= 3; ++i) {
            wchar_t buf[8];
            std::swprintf(buf, 8, L"%d%%", 100 - 25 * i);
            const RECT lr{ inner.left + gw / 2, bg.rows[i] - lh, inner.right - c.s(8), bg.rows[i] };
            c.text(fonts.small, buf, lr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, lab);
        }
    }
    if (style.labels) {
        c.text(fonts.small, style.unit, RECT{ box.left + c.s(8), box.top + c.s(2), box.left + gw / 2, box.top + c.s(2) + lh },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        c.text(fonts.small, style.max_label, RECT{ box.left + gw / 2, box.top + c.s(2), box.right - c.s(8), box.top + c.s(2) + lh },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
    }
    if (style.time_labels) {
        c.text(fonts.small, L"60 seconds",
               RECT{ box.left + c.s(8), inner.bottom + c.s(1), box.left + gw / 2, box.bottom - c.s(1) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
        c.text(fonts.small, L"0", RECT{ box.left + gw / 2, inner.bottom + c.s(1), box.right - c.s(8), box.bottom - c.s(1) },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
    }
}

void perfs_draw_mini(Canvas& c, const Theme& th, RECT r, const float* hist, double max_val, COLORREF line,
                     COLORREF card_fill)
{
    if (r.right - r.left < c.s(8) || r.bottom - r.top < c.s(8))
        return;
    const int radius = c.s(4);
    const COLORREF gbg = blend_color(card_fill, th.bg, 0.55);
    const COLORREF gedge = blend_color(card_fill, th.border, 0.9);
    c.boxed(r.left, r.top, r.right, r.bottom, radius, gbg, gedge);
    const RECT inner{ r.left + 1, r.top + 1, r.right - 1, r.bottom - 1 };
    const int gw = static_cast<int>(inner.right - inner.left);
    const int gh = static_cast<int>(inner.bottom - inner.top);
    if (gw < 4 || gh < 4)
        return;
    PerfsPlotBg bg;
    bg.inner = inner;
    bg.dark = th.dark;
    bg.bands[0] = gbg;
    bg.bands[1] = gbg;
    bg.bands[2] = gbg;
    bg.bands[3] = blend_color(gbg, th.warn, th.dark ? 0.08 : 0.05); // subtle top-band tint only
    bg.rows[0] = inner.top;
    bg.rows[1] = inner.top + gh / 4;
    bg.rows[2] = inner.top + gh / 2;
    bg.rows[3] = inner.top + (gh * 3) / 4;
    bg.rows[4] = inner.bottom;
    bg.grid = blend_color(card_fill, th.border, 0.55);
    bg.hgrid[0] = bg.rows[2];
    for (int b = 3; b >= 1; --b)
        c.fill_rect(inner.left, bg.rows[3 - b], inner.right, bg.rows[4 - b], bg.bands[b]);
    c.fill_rect(inner.left, bg.rows[2], inner.right, bg.rows[2] + 1, bg.grid);
    PerfsSeries s;
    s.data = hist;
    s.max_val = max_val;
    s.color = line;
    s.fill = true;
    s.thickness = 1.0;
    c.push_clip(inner.left, inner.top, inner.right, inner.bottom);
    perfs_plot(c, bg, inner, s, true);
    s.fill = false;
    perfs_plot(c, bg, inner, s, false);
    c.pop_clip();
}

// ---- CPU graph display modes (shared by paint, right-click menu and harness)
constexpr int kPerfCpuMenuOverall = 1;
constexpr int kPerfCpuMenuGrid = 2;
constexpr int kPerfCpuMenuCoreBase = 100;

int perfs_cpu_core_count(const platform::PerformanceData& p)
{
    return std::max(0, std::min(platform::PerformanceData::kMaxCoreHistory,
                                 static_cast<int>(p.per_core_percent.size())));
}

void perfs_cpu_grid_dims(int n, int& cols, int& rows)
{
    if (n <= 4)
        cols = 2;
    else if (n <= 9)
        cols = 3;
    else if (n <= 16)
        cols = 4;
    else if (n <= 36)
        cols = 6;
    else
        cols = 8;
    if (n < 1)
        n = 1;
    rows = (n + cols - 1) / cols;
}

std::vector<ThemedMenuSpec> perfs_cpu_menu_specs(const platform::PerformanceData& p, int mode, int core_index)
{
    const int count = perfs_cpu_core_count(p);
    std::vector<ThemedMenuSpec> specs;
    specs.emplace_back(L"Overall utilization", kPerfCpuMenuOverall, false, mode == 0, true);
    specs.emplace_back(L"Logical processors (grid)", kPerfCpuMenuGrid, false, mode == 1 && count > 0, count > 0);
    specs.emplace_back(L"", 0, true);
    std::vector<ThemedMenuSpec> sub;
    if (count <= 0) {
        sub.emplace_back(L"Per-processor data unavailable (\u2014)", 0, false, false, false);
    } else {
        for (int i = 0; i < count; ++i)
            sub.emplace_back(L"CPU " + std::to_wstring(i), kPerfCpuMenuCoreBase + i, false,
                             mode == 2 && core_index == i, true);
    }
    ThemedMenuSpec single;
    single.text = L"Single logical processor";
    single.enabled = count > 0;
    single.submenu = std::move(sub);
    specs.push_back(std::move(single));
    return specs;
}

void perfs_cpu_menu_apply(MainWindow& w, int id)
{
    core::Settings& cfg = w.settings();
    const int count = perfs_cpu_core_count(w.perf());
    if (id == kPerfCpuMenuOverall) {
        cfg.perf_cpu_mode = 0;
        w.persist_settings();
    } else if (id == kPerfCpuMenuGrid) {
        if (count > 0) {
            cfg.perf_cpu_mode = 1;
            w.persist_settings();
        }
    } else if (id >= kPerfCpuMenuCoreBase && id < kPerfCpuMenuCoreBase + platform::PerformanceData::kMaxCoreHistory) {
        const int idx = id - kPerfCpuMenuCoreBase;
        if (idx < count) {
            cfg.perf_cpu_mode = 2;
            cfg.perf_cpu_core = idx;
            w.persist_settings();
        }
    }
    if (w.hwnd())
        InvalidateRect(w.hwnd(), nullptr, FALSE);
}

void perfs_draw_cpu_unavailable(Canvas& c, const Theme& th, const UiFonts& fonts, RECT area)
{
    const COLORREF gbg = blend_color(th.card, th.bg, 0.55);
    const COLORREF gedge = blend_color(th.card, th.border, 0.9);
    c.boxed(area.left, area.top, area.right, area.bottom, c.s(6), gbg, gedge);
    const int cy = (area.top + area.bottom) / 2;
    c.text(fonts.body_strong, L"Per-processor data unavailable",
           RECT{ area.left + c.s(16), cy - c.s(22), area.right - c.s(16), cy - c.s(2) },
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    c.text(fonts.small, L"\u2014", RECT{ area.left + c.s(16), cy, area.right - c.s(16), cy + c.s(20) },
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
}

void perfs_draw_cpu_grid(Canvas& c, const Theme& th, const UiFonts& fonts, RECT area,
                         const platform::PerformanceData& p, POINT mouse)
{
    const int n = perfs_cpu_core_count(p);
    if (n <= 0) {
        perfs_draw_cpu_unavailable(c, th, fonts, area);
        return;
    }
    int cols = 4, rows = 1;
    perfs_cpu_grid_dims(n, cols, rows);
    const int gap = c.s(6);
    const int avail_w = std::max(1, static_cast<int>(area.right - area.left));
    const int avail_h = std::max(1, static_cast<int>(area.bottom - area.top));
    const int tile_w = std::max(1, (avail_w - gap * (cols - 1)) / cols);
    const int tile_h = std::max(1, (avail_h - gap * (rows - 1)) / rows);
    c.push_clip(area.left, area.top, area.right, area.bottom);
    for (int i = 0; i < n && i < platform::PerformanceData::kMaxCoreHistory; ++i) {
        const int col = i % cols;
        const int row = i / cols;
        const RECT tile{ area.left + col * (tile_w + gap), area.top + row * (tile_h + gap),
                         area.left + col * (tile_w + gap) + tile_w, area.top + row * (tile_h + gap) + tile_h };
        if (tile.bottom <= area.top || tile.top >= area.bottom)
            continue;
        const bool hover = rect_contains(tile, mouse);
        const COLORREF fill = hover ? style_hover_card(th) : blend_color(th.card, th.bg, 0.30);
        const COLORREF edge = hover ? blend_color(th.border, th.accent, 0.65) : th.border;
        c.boxed(tile.left, tile.top, tile.right, tile.bottom, c.s(6), fill, edge);
        const int pad = c.s(5);
        const int hdr_top = tile.top + c.s(3);
        const int hdr_bottom = hdr_top + c.s(16);
        const std::wstring label = L"CPU " + std::to_wstring(i);
        const bool show_pct = tile_w >= c.s(96) && tile_h >= c.s(48);
        c.text(fonts.small_strong, label,
               RECT{ tile.left + pad, hdr_top, tile.right - pad, hdr_bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        if (show_pct) {
            const double pct = i < static_cast<int>(p.per_core_percent.size())
                                   ? p.per_core_percent[static_cast<size_t>(i)]
                                   : 0.0;
            c.text(fonts.small, core::format_percent(pct, 0),
                   RECT{ tile.left + pad + c.s(44), hdr_top, tile.right - pad, hdr_bottom },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
        }
        const RECT mini{ tile.left + pad, hdr_bottom + c.s(2), tile.right - pad, tile.bottom - c.s(4) };
        if (mini.right - mini.left >= c.s(8) && mini.bottom - mini.top >= c.s(8))
            perfs_draw_mini(c, th, mini, p.per_core_hist[i], 100.0, th.accent, fill);
    }
    c.pop_clip();
}

std::wstring perfs_pair_bytes(uint64_t a, uint64_t b)
{
    const std::wstring sa = core::format_bytes(a);
    const std::wstring sb = core::format_bytes(b);
    const size_t pa = sa.rfind(L' ');
    const size_t pb = sb.rfind(L' ');
    if (pa != std::wstring::npos && pb != std::wstring::npos && sa.substr(pa) == sb.substr(pb))
        return sa.substr(0, pa) + L"/" + sb;
    return sa + L"/" + sb;
}

std::wstring perfs_gb_pair(uint64_t a, uint64_t b)
{
    const double gb = 1024.0 * 1024.0 * 1024.0;
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%.1f/%.1f GB", static_cast<double>(a) / gb, static_cast<double>(b) / gb);
    return buf;
}

std::wstring perfs_mem_subtitle(const platform::PerformanceData& p)
{
    return perfs_pair_bytes(p.mem_used, p.mem_total) + L" (" +
           core::format_percent(p.mem_used_percent, 0) + L")";
}

std::wstring perfs_mem_header(const platform::PerformanceData& p)
{
    std::wstring out = core::format_bytes(p.mem_total);
    if (!p.mem_type.empty())
        out += L" " + p.mem_type;
    return out;
}

const wchar_t* kDash = L"\u2014";

std::wstring perfs_dash(const std::wstring& s)
{
    return s.empty() ? std::wstring(kDash) : s;
}

struct PerfsStat {
    std::wstring label;
    std::wstring value;
    int label_w = 118;
};

struct PerfsStatCol {
    int weight = 1;
    std::vector<PerfsStat> rows;
};

int perfs_stats_height(const std::vector<PerfsStatCol>& cols, int row_h, int extra_gap)
{
    size_t rows = 0;
    for (const PerfsStatCol& c : cols)
        rows = std::max(rows, c.rows.size());
    if (rows == 0)
        return 0;
    return static_cast<int>(rows) * row_h + extra_gap;
}

void perfs_draw_stats(Canvas& c, const Theme& th, const UiFonts& fonts, RECT area,
                      const std::vector<PerfsStatCol>& cols, int row_h, int col_gap)
{
    int total_weight = 0;
    for (const PerfsStatCol& col : cols)
        total_weight += std::max(1, col.weight);
    const int width = static_cast<int>(area.right - area.left);
    const int usable = width - col_gap * (static_cast<int>(cols.size()) - 1);
    if (usable <= 0 || total_weight <= 0)
        return;
    int x = area.left;
    for (size_t ci = 0; ci < cols.size(); ++ci) {
        const PerfsStatCol& col = cols[ci];
        const int cw = usable * std::max(1, col.weight) / total_weight;
        int y = area.top;
        for (const PerfsStat& st : col.rows) {
            c.text(fonts.small, st.label,
                   RECT{ x, y, x + st.label_w - c.s(4), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts.body_strong, st.value,
                   RECT{ x + st.label_w, y, x + cw, y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            y += row_h;
        }
        x += cw + col_gap;
    }
}

// ---- combined "All graphs" mode --------------------------------------------

const wchar_t kAllGraphsLabel[] = L"All graphs";

void perfs_all_tile_info(const platform::PerformanceData& p, int kind, int index, int thick,
                         std::wstring& title, std::wstring& value, PerfsGraphStyle& style,
                         std::vector<PerfsSeries>& series)
{
    style = PerfsGraphStyle{};
    series.clear();
    switch (kind) {
    case 0: // CPU
        title = L"CPU";
        value = core::format_percent(p.cpu_percent, 0);
        if (p.cpu_speed_mhz > 0)
            value += L" \u00B7 " + core::format_freq_mhz(p.cpu_speed_mhz);
        style.unit = L"% Utilization";
        style.max_label = L"100%";
        series.push_back(PerfsSeries{ p.cpu_hist, 100.0, 0, true, static_cast<double>(thick) });
        break;
    case 1: // Memory
        title = L"Memory";
        value = perfs_mem_subtitle(p);
        style.unit = L"Memory usage";
        style.max_label = core::format_bytes(p.mem_total);
        series.push_back(PerfsSeries{ p.mem_hist, 100.0, 0, true, static_cast<double>(thick) });
        break;
    case 2: // Disk
        if (index >= 0 && index < static_cast<int>(p.disks.size())) {
            const platform::DiskPerf& d = p.disks[static_cast<size_t>(index)];
            title = d.label.empty() ? (L"Disk " + std::to_wstring(index)) : d.label;
            value = core::format_percent(d.active_percent, 0);
            style.unit = L"Active time";
            style.max_label = L"100%";
            series.push_back(PerfsSeries{ d.active_hist, 100.0, 0, true, static_cast<double>(thick) });
        }
        break;
    case 4: // GPU
        if (index >= 0 && index < static_cast<int>(p.gpus.size())) {
            const platform::GpuPerf& g = p.gpus[static_cast<size_t>(index)];
            title = L"GPU " + std::to_wstring(index);
            value = core::format_percent(g.util_percent, 0);
            if (g.temperature_c > 0.0) {
                wchar_t t[24];
                std::swprintf(t, 24, L" \u00B7 %.0f \u00B0C", g.temperature_c);
                value += t;
            }
            style.unit = L"% Utilization";
            style.max_label = L"100%";
            series.push_back(PerfsSeries{ g.util_hist, 100.0, 0, true, static_cast<double>(thick) });
        }
        break;
    case 5: // NPU
        title = L"NPU";
        value = core::format_percent(p.npu_percent, 0);
        style.unit = L"Utilization";
        style.max_label = L"100%";
        series.push_back(PerfsSeries{ p.npu_hist, 100.0, 0, true, static_cast<double>(thick) });
        break;
    default:
        break;
    }
}

// Lays out the combined grid of resource tiles and the stats cards below it.
// Returns total content height in physical px. Widths depend on content_right
// (reserved scrollbar gutter when the content overflows).
int perfs_all_layout(MainWindow& w, PerformanceViewState& st, int content_right)
{
    const platform::PerformanceData& p = w.perf();
    const RECT area = w.layout().page_area;
    const int gap = w.s(12);
    const int width = std::max(1, content_right - static_cast<int>(area.left));

    struct AllItem {
        int kind = 0;
        int index = 0;
    };
    std::vector<AllItem> items;
    items.push_back(AllItem{ 0, 0 });
    items.push_back(AllItem{ 1, 0 });
    for (int i = 0; i < static_cast<int>(p.disks.size()); ++i)
        items.push_back(AllItem{ 2, i });
    for (int i = 0; i < static_cast<int>(p.gpus.size()); ++i)
        items.push_back(AllItem{ 4, i });
    if (p.npu_present)
        items.push_back(AllItem{ 5, 0 });

    const int cols = width >= w.s(2200) ? 4 : (width >= w.s(1400) ? 3 : 2);
    const int tile_h = w.s(122);
    const int tile_w = std::max(1, (width - gap * (cols - 1)) / cols);
    st.all_tiles.clear();
    st.all_tiles.reserve(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const int col = static_cast<int>(i) % cols;
        const int row = static_cast<int>(i) / cols;
        PerformanceViewState::AllTile t;
        t.kind = items[i].kind;
        t.index = items[i].index;
        const int x = area.left + col * (tile_w + gap);
        const int y = area.top + row * (tile_h + gap);
        t.rect = RECT{ x, y, x + tile_w, y + tile_h };
        st.all_tiles.push_back(t);
    }
    const int rows = (static_cast<int>(items.size()) + cols - 1) / cols;
    const int tiles_bottom = area.top + (rows > 0 ? rows * tile_h + (rows - 1) * gap : 0);
    const int stats_top = tiles_bottom + w.s(16);

    const int card_w = std::max(1, (width - gap) / 2);
    const int rowB_w = std::max(1, (width - gap) * 42 / 100);
    const int pad = w.s(12);
    const int title_h = w.s(22);
    const int inner_gap = w.s(4);
    const int stats_row_h = w.s(22);
    const int table_row_h = w.s(26);
    const int rowA_h = pad + title_h + inner_gap + 3 * stats_row_h + w.s(10);
    const int disk_rows = std::max(1, static_cast<int>(p.disks.size()));
    // GPU card mirrors the CPU schema: one sub-block per adapter with the same
    // two-column label/value stat grid.
    const int gpu_block_title_h = w.s(20);
    const int gpu_block_gap = w.s(10);
    int gpu_content_h = 0;
    for (const platform::GpuPerf& g : p.gpus) {
        const int r0 = 4 + (g.temperature_c > 0.0 ? 1 : 0);
        const int r1 = 4 + (g.hardware_reserved_bytes > 0 ? 1 : 0);
        gpu_content_h += gpu_block_title_h + std::max(r0, r1) * stats_row_h + gpu_block_gap;
    }
    if (p.npu_present)
        gpu_content_h += gpu_block_title_h + 2 * stats_row_h + gpu_block_gap;
    const int disk_h = pad + title_h + inner_gap + disk_rows * table_row_h + w.s(10);
    const int gpu_h = pad + title_h + inner_gap +
                      (gpu_content_h > 0 ? gpu_content_h : table_row_h) + w.s(10);
    const int rowB_h = std::max(disk_h, gpu_h);

    st.all_cpu_stats = RECT{ area.left, stats_top, area.left + card_w, stats_top + rowA_h };
    st.all_mem_stats = RECT{ area.left + card_w + gap, stats_top, content_right, stats_top + rowA_h };
    const int rowB_top = stats_top + rowA_h + gap;
    st.all_disk_stats = RECT{ area.left, rowB_top, area.left + rowB_w, rowB_top + rowB_h };
    st.all_gpu_stats = RECT{ area.left + rowB_w + gap, rowB_top, content_right, rowB_top + rowB_h };
    return rowB_top + rowB_h - area.top;
}

void perfs_build_all(MainWindow& w, PerformanceViewState& st)
{
    const RECT area = w.layout().page_area;
    st.list_rect = RECT{};
    st.main_rect = RECT{};
    st.graph_rect = RECT{};
    st.cpu_graph_rect = RECT{};
    st.view_h = std::max(0, static_cast<int>(area.bottom - area.top));
    st.all_view_h = st.view_h;
    int content_h = perfs_all_layout(w, st, area.right);
    const bool overflow = content_h > st.all_view_h;
    if (overflow)
        content_h = perfs_all_layout(w, st, area.right - w.s(kScrollContentInset));
    st.all_content_h = content_h;
    const int trk_r = static_cast<int>(area.right) - w.s(kScrollTrackInset);
    const int trk_l = trk_r - w.s(kScrollTrackWidth);
    if (overflow)
        st.all_track = RECT{ trk_l, area.top, trk_r, area.bottom };
    else
        st.all_track = RECT{ area.right, area.top, area.right, area.top };
    const int max_off = scroll_max(st.all_content_h, st.all_view_h);
    st.all_scroll = std::max(0, std::min(st.all_scroll, max_off));
}

void perfs_all_draw_stats_card(Canvas& c, const Theme& th, const UiFonts& fonts, RECT card,
                               const std::wstring& title, int pad, int title_h, int& body_top)
{
    c.boxed(card.left, card.top, card.right, card.bottom, c.s(8), th.card, th.border);
    c.text(fonts.body_strong, title,
           RECT{ card.left + pad, card.top + pad - c.s(1), card.right - pad, card.top + pad + title_h },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    body_top = static_cast<int>(card.top) + pad + title_h + c.s(4);
}

void perfs_all_draw_rows(Canvas& c, const Theme& th, const UiFonts& fonts, const RECT& card, int body_top,
                         const std::vector<std::pair<std::wstring, std::wstring>>& rows, int row_h,
                         const std::wstring& empty_text)
{
    const int pad = c.s(12);
    const int inner_l = static_cast<int>(card.left) + pad;
    const int inner_r = static_cast<int>(card.right) - pad;
    const int inner_w = std::max(1, inner_r - inner_l);
    const int label_w = inner_w * 27 / 100;
    int y = body_top;
    if (rows.empty()) {
        c.text(fonts.small, empty_text, RECT{ inner_l, y, inner_r, y + row_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        return;
    }
    for (const auto& row : rows) {
        c.text(fonts.small_strong, row.first,
               RECT{ inner_l, y, inner_l + label_w - c.s(8), y + row_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        c.text(fonts.small, row.second, RECT{ inner_l + label_w, y, inner_r, y + row_h },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        y += row_h;
    }
}

void perfs_paint_all(MainWindow& w, Canvas& c, PerformanceViewState& st, const Theme& th,
                     const UiFonts& fonts, const platform::PerformanceData& p)
{
    const RECT area = w.layout().page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    const int scroll = st.all_scroll;
    const POINT mp = w.mouse_pos();
    c.push_clip(area.left, area.top, area.right, area.bottom);

    // ---- graph tiles
    for (const PerformanceViewState::AllTile& tile : st.all_tiles) {
        RECT r = tile.rect;
        r.top -= scroll;
        r.bottom -= scroll;
        if (r.bottom <= area.top || r.top >= area.bottom)
            continue;
        std::wstring title, value;
        PerfsGraphStyle style;
        std::vector<PerfsSeries> series;
        perfs_all_tile_info(p, tile.kind, tile.index, c.s(2), title, value, style, series);
        if (title.empty())
            continue;
        COLORREF line = th.accent;
        if (tile.kind == 2)
            line = th.good;
        else if (tile.kind == 4)
            line = blend_color(th.accent, th.bad, 0.5);
        else if (tile.kind == 5)
            line = th.text2;
        for (PerfsSeries& s : series)
            s.color = line;
        const bool hover = rect_contains(r, mp);
        const COLORREF fill = hover ? style_hover_card(th) : th.card;
        const COLORREF edge = hover ? blend_color(th.border, th.accent, 0.55) : th.border;
        c.boxed(r.left, r.top, r.right, r.bottom, c.s(8), fill, edge);
        const int pad = c.s(10);
        const int header_h = c.s(22);
        const int header_top = static_cast<int>(r.top) + pad;
        const int split = static_cast<int>(r.left) + static_cast<int>(r.right - r.left) * 45 / 100;
        c.text(fonts.body_strong, title,
               RECT{ r.left + pad, header_top, split - c.s(8), header_top + header_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        c.text(fonts.body_strong, value, RECT{ split, header_top, r.right - pad, header_top + header_h },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        const RECT graph_rect{ r.left + pad, header_top + header_h + c.s(4), r.right - pad, r.bottom - pad };
        perfs_draw_graph(c, th, fonts, graph_rect, series, style);
    }

    // ---- stats cards below the graphs
    const int card_pad = c.s(12);
    const int title_h = c.s(22);
    const int row_h = c.s(22);
    const int table_row_h = c.s(26);
    const int col_gap = c.s(16);

    RECT cpu_card = st.all_cpu_stats;
    cpu_card.top -= scroll;
    cpu_card.bottom -= scroll;
    if (cpu_card.bottom > area.top && cpu_card.top < area.bottom) {
        int body_top = 0;
        perfs_all_draw_stats_card(c, th, fonts, cpu_card, L"CPU", card_pad, title_h, body_top);
        std::vector<PerfsStatCol> cols(2);
        cols[0].weight = 1;
        cols[0].rows = {
            { L"Utilization", core::format_percent(p.cpu_percent, 0), c.s(82) },
            { L"Speed", p.cpu_speed_mhz > 0 ? core::format_freq_mhz(p.cpu_speed_mhz) : kDash, c.s(82) },
            { L"Base speed", p.cpu_base_mhz > 0 ? core::format_freq_mhz(p.cpu_base_mhz) : kDash, c.s(82) },
        };
        cols[1].weight = 1;
        cols[1].rows = {
            { L"Cores", p.cores > 0 ? core::format_uint(static_cast<uint64_t>(p.cores)) : kDash, c.s(118) },
            { L"Logical processors",
              p.logical > 0 ? core::format_uint(static_cast<uint64_t>(p.logical)) : kDash, c.s(118) },
            { L"Processes", core::format_uint(p.process_count), c.s(118) },
        };
        const RECT body{ cpu_card.left + card_pad, body_top, cpu_card.right - card_pad, cpu_card.bottom - card_pad };
        perfs_draw_stats(c, th, fonts, body, cols, row_h, col_gap);
    }

    RECT mem_card = st.all_mem_stats;
    mem_card.top -= scroll;
    mem_card.bottom -= scroll;
    if (mem_card.bottom > area.top && mem_card.top < area.bottom) {
        int body_top = 0;
        perfs_all_draw_stats_card(c, th, fonts, mem_card, L"Memory", card_pad, title_h, body_top);
        std::vector<PerfsStatCol> cols(2);
        cols[0].weight = 54;
        std::wstring in_use = kDash;
        if (p.mem_used > 0 || p.mem_total > 0)
            in_use = perfs_pair_bytes(p.mem_used, p.mem_total) + L" (" +
                     core::format_percent(p.mem_used_percent, 0) + L")";
        cols[0].rows = {
            { L"In use", in_use, c.s(66) },
            { L"Committed",
              p.mem_committed > 0 ? perfs_pair_bytes(p.mem_committed, p.mem_commit_limit) : kDash, c.s(66) },
            { L"Available", p.mem_available > 0 ? core::format_bytes(p.mem_available) : kDash, c.s(66) },
        };
        cols[1].weight = 46;
        cols[1].rows = {
            { L"Cached", p.mem_cached > 0 ? core::format_bytes(p.mem_cached) : kDash, c.s(106) },
            { L"Paged pool", p.mem_paged_pool > 0 ? core::format_bytes(p.mem_paged_pool) : kDash, c.s(106) },
            { L"Non-paged pool", p.mem_nonpaged_pool > 0 ? core::format_bytes(p.mem_nonpaged_pool) : kDash,
              c.s(106) },
        };
        const RECT body{ mem_card.left + card_pad, body_top, mem_card.right - card_pad, mem_card.bottom - card_pad };
        perfs_draw_stats(c, th, fonts, body, cols, row_h, col_gap);
    }

    RECT disk_card = st.all_disk_stats;
    disk_card.top -= scroll;
    disk_card.bottom -= scroll;
    if (disk_card.bottom > area.top && disk_card.top < area.bottom) {
        int body_top = 0;
        perfs_all_draw_stats_card(c, th, fonts, disk_card, L"Disks", card_pad, title_h, body_top);
        std::vector<std::pair<std::wstring, std::wstring>> rows;
        for (size_t i = 0; i < p.disks.size(); ++i) {
            const platform::DiskPerf& d = p.disks[i];
            const std::wstring label = d.label.empty() ? (L"Disk " + std::to_wstring(i)) : d.label;
            std::wstring val = L"Active " + core::format_percent(d.active_percent, 0) + L" \u00B7 Read " +
                               core::format_rate(d.read_bps) + L" \u00B7 Write " + core::format_rate(d.write_bps);
            rows.emplace_back(label, val);
        }
        perfs_all_draw_rows(c, th, fonts, disk_card, body_top, rows, table_row_h, L"No disks detected");
    }

    RECT gpu_card = st.all_gpu_stats;
    gpu_card.top -= scroll;
    gpu_card.bottom -= scroll;
    if (gpu_card.bottom > area.top && gpu_card.top < area.bottom) {
        int body_top = 0;
        perfs_all_draw_stats_card(c, th, fonts, gpu_card, L"GPUs", card_pad, title_h, body_top);
        const int gx0 = static_cast<int>(gpu_card.left) + card_pad;
        const int gx1 = static_cast<int>(gpu_card.right) - card_pad;
        const int block_title_h = c.s(20);
        const int block_gap = c.s(10);
        const int label_w = c.s(112);
        if (p.gpus.empty() && !p.npu_present) {
            perfs_all_draw_rows(c, th, fonts, gpu_card, body_top, {}, table_row_h, L"No GPUs detected");
        }
        for (size_t i = 0; i < p.gpus.size(); ++i) {
            const platform::GpuPerf& g = p.gpus[i];
            std::wstring heading = L"GPU " + std::to_wstring(i);
            if (!g.name.empty())
                heading += L" \u00B7 " + g.name;
            c.text(fonts.body_strong, heading,
                   RECT{ gx0, body_top, gx1, body_top + block_title_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            body_top += block_title_h;
            const uint64_t used = g.dedicated_bytes + g.shared_bytes;
            const uint64_t total = g.dedicated_total_bytes + g.shared_total_bytes;
            std::wstring mem_pair = perfs_pair_bytes(used, total);
            if (total > 0) {
                const double pct = static_cast<double>(used) * 100.0 / static_cast<double>(total);
                mem_pair += L" (" + core::format_percent(pct, 0) + L")";
            }
            std::vector<PerfsStatCol> cols(2);
            cols[0].weight = 1;
            cols[0].rows = {
                { L"Utilization", core::format_percent(g.util_percent, 0), label_w },
                { L"GPU memory", mem_pair, label_w },
                { L"Dedicated memory",
                  perfs_pair_bytes(g.dedicated_bytes, g.dedicated_total_bytes), label_w },
                { L"Shared memory",
                  perfs_pair_bytes(g.shared_bytes, g.shared_total_bytes), label_w },
            };
            if (g.temperature_c > 0.0) {
                wchar_t t[32];
                std::swprintf(t, 32, L"%.0f \u00B0C", g.temperature_c);
                cols[0].rows.push_back({ L"Temperature", t, label_w });
            }
            cols[1].weight = 1;
            cols[1].rows = {
                { L"Driver version", perfs_dash(g.driver_version), label_w },
                { L"Driver date", perfs_dash(g.driver_date), label_w },
                { L"DirectX version", perfs_dash(g.directx_version), label_w },
                { L"Physical location", perfs_dash(g.pci_location), label_w },
            };
            if (g.hardware_reserved_bytes > 0)
                cols[1].rows.push_back({ L"Hardware reserved",
                                         core::format_bytes(g.hardware_reserved_bytes), label_w });
            const int rows_h = perfs_stats_height(cols, row_h, 0);
            perfs_draw_stats(c, th, fonts, RECT{ gx0, body_top, gx1, body_top + rows_h }, cols, row_h,
                             col_gap);
            body_top += rows_h + block_gap;
            if (i + 1 < p.gpus.size() || p.npu_present) {
                const int sep = body_top - block_gap / 2;
                c.fill_rect(gx0, sep, gx1, sep + std::max(1, c.s(1)), th.border);
            }
        }
        if (p.npu_present) {
            c.text(fonts.body_strong, L"NPU",
                   RECT{ gx0, body_top, gx1, body_top + block_title_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            body_top += block_title_h;
            std::vector<PerfsStatCol> cols(2);
            cols[0].weight = 1;
            cols[0].rows = { { L"Utilization", core::format_percent(p.npu_percent, 0), label_w } };
            cols[1].weight = 1;
            cols[1].rows = { { L"Device", L"NPU", label_w } };
            const int rows_h = perfs_stats_height(cols, row_h, 0);
            perfs_draw_stats(c, th, fonts, RECT{ gx0, body_top, gx1, body_top + rows_h }, cols, row_h,
                             col_gap);
        }
    }

    c.pop_clip();
}

// ---- left resource card list ------------------------------------------------

int perfs_card_h(const MainWindow& w) { return w.s(74); }
int perfs_card_gap(const MainWindow& w) { return w.s(8); }

int perfs_snap_offset(int off, int pitch, int max_off)
{
    if (max_off <= 0 || off <= 0)
        return 0;
    if (off >= max_off)
        return max_off;
    // Nearest k*pitch or max_off (the last "page" that still shows the tail).
    const int lower = (off / pitch) * pitch;
    const int upper = lower + pitch;
    int best = std::abs(off - lower) <= std::abs(upper - off) ? lower : upper;
    if (best > max_off)
        best = max_off;
    return std::max(0, best);
}

void perfs_build(MainWindow& w, PerformanceViewState& st)
{
    const platform::PerformanceData& p = w.perf();
    const RECT area = w.layout().page_area;
    const int gap = w.s(12);

    // Header toggle button (32 px tall, max(96, text+24) wide, right aligned
    // next to the cleaner pill); shared by paint and hit-test in both modes.
    const int btn_h = w.s(32);
    const int btn_text_w = static_cast<int>(text_measure(w.fonts().button, kAllGraphsLabel).cx);
    const int btn_w = std::max(w.s(96), btn_text_w + w.s(24));
    const RECT pill = w.layout().cleaner_pill;
    const int btn_right = static_cast<int>(pill.left > 0 ? pill.left : area.right) - w.s(8);
    const int btn_top = (static_cast<int>(pill.bottom) + static_cast<int>(pill.top)) / 2 - btn_h / 2;
    st.all_btn = RECT{ btn_right - btn_w, btn_top, btn_right, btn_top + btn_h };

    if (w.settings().perf_all_graphs) {
        st.cards.clear();
        st.hover_kind = -1;
        st.hover_index = -1;
        perfs_build_all(w, st);
        return;
    }
    st.all_tiles.clear();
    st.all_content_h = 0;
    st.all_view_h = 0;
    st.all_track = RECT{};
    st.all_scroll = 0;

    const int list_w = w.s(260);
    st.list_rect = RECT{ area.left, area.top, area.left + list_w, area.bottom };
    st.main_rect = RECT{ area.left + list_w + gap, area.top, area.right, area.bottom };

    std::vector<PerfsItem> items;
    items.push_back(PerfsItem{ 0, 0 });
    items.push_back(PerfsItem{ 1, 0 });
    for (int i = 0; i < static_cast<int>(p.disks.size()); ++i)
        items.push_back(PerfsItem{ 2, i });
    for (int i = 0; i < static_cast<int>(p.nets.size()); ++i)
        items.push_back(PerfsItem{ 3, i });
    for (int i = 0; i < static_cast<int>(p.gpus.size()); ++i)
        items.push_back(PerfsItem{ 4, i });
    if (p.npu_present)
        items.push_back(PerfsItem{ 5, 0 });

    bool found = false;
    for (const PerfsItem& it : items) {
        if (it.kind == st.selected_kind && it.index == st.selected_index) {
            found = true;
            break;
        }
    }
    if (!found) {
        const int want_kind = st.selected_kind;
        found = false;
        for (const PerfsItem& it : items) {
            if (it.kind == want_kind) {
                st.selected_kind = it.kind;
                st.selected_index = it.index;
                found = true;
                break;
            }
        }
        if (!found) {
            st.selected_kind = 0;
            st.selected_index = 0;
        }
    }

    const int n = static_cast<int>(items.size());
    const int card_h = perfs_card_h(w);
    const int card_gap = perfs_card_gap(w);
    st.content_h = n > 0 ? n * card_h + (n - 1) * card_gap : 0;
    st.view_h = std::max(0, static_cast<int>(area.bottom - area.top));
    const bool overflow = st.content_h > st.view_h;
    const int trk_r = st.list_rect.right - w.s(kScrollTrackInset);
    const int trk_l = trk_r - w.s(kScrollTrackWidth);
    if (overflow)
        st.track = RECT{ trk_l, st.list_rect.top, trk_r, st.list_rect.bottom };
    else
        st.track = RECT{ st.list_rect.right, st.list_rect.top, st.list_rect.right, st.list_rect.top };
    const int card_right = overflow ? trk_l - w.s(10) : st.list_rect.right;
    const int max_off = scroll_max(st.content_h, st.view_h);
    if (st.scroll < 0)
        st.scroll = 0;
    if (st.scroll > max_off)
        st.scroll = max_off;

    st.cards.clear();
    st.hover_kind = -1;
    st.hover_index = -1;
    const POINT mp = w.mouse_pos();
    for (int i = 0; i < n; ++i) {
        PerformanceViewState::CardHit card;
        card.kind = items[static_cast<size_t>(i)].kind;
        card.index = items[static_cast<size_t>(i)].index;
        const int y = st.list_rect.top + i * (card_h + card_gap) - st.scroll;
        card.rect = RECT{ st.list_rect.left, y, card_right, y + card_h };
        const bool fully_visible = card.rect.top >= st.list_rect.top && card.rect.bottom <= st.list_rect.bottom;
        if (fully_visible && rect_contains(card.rect, mp)) {
            st.hover_kind = card.kind;
            st.hover_index = card.index;
        }
        st.cards.push_back(card);
    }
}

void perfs_apply_all_graphs(MainWindow& w, PerformanceViewState& st, bool on)
{
    if (w.settings().perf_all_graphs == on)
        return;
    w.settings().perf_all_graphs = on;
    st.all_scroll = 0;
    st.all_drag_scroll = false;
    w.persist_settings();
}

void perfs_all_drag_to(MainWindow& w, PerformanceViewState& st, POINT pt)
{
    const RECT area = w.layout().page_area;
    const int view_h = std::max(1, static_cast<int>(area.bottom - area.top));
    if (st.all_content_h <= view_h)
        return;
    const int track_h = static_cast<int>(st.all_track.bottom - st.all_track.top);
    const RECT thumb0 = scrollbar_thumb_rect(st.all_track, st.all_content_h, view_h, 0);
    const int thumb_h = static_cast<int>(thumb0.bottom - thumb0.top);
    const int usable = track_h - thumb_h;
    if (usable <= 0)
        return;
    const int max_off = st.all_content_h - view_h;
    int off = std::max(0, std::min(usable, static_cast<int>(pt.y - st.all_drag_offset - st.all_track.top)));
    st.all_scroll = static_cast<int>(static_cast<long long>(off) * max_off / usable);
    if (st.all_scroll < 0)
        st.all_scroll = 0;
    if (st.all_scroll > max_off)
        st.all_scroll = max_off;
}

} // namespace

void MainWindow::paint_performance(Canvas& c)
{
    auto& st = performance_view_;
    perfs_build(*this, st);
    const Theme& th = theme_;
    const platform::PerformanceData& p = perf_data_;

    // ---- All graphs toggle (header, right aligned before the cleaner pill)
    {
        const bool hover = rect_contains(st.all_btn, mouse_pos());
        const bool active = settings_.perf_all_graphs;
        paint_btn(c, st.all_btn, kAllGraphsLabel, active ? ButtonKind::Accent : ButtonKind::Neutral, hover,
                  false, hover && st.all_btn_pressed, st.all_btn_focus);
    }
    if (settings_.perf_all_graphs) {
        perfs_paint_all(*this, c, st, th, fonts_, p);
        if (st.all_content_h > st.all_view_h) {
            const bool bar_hover = mouse_.x >= st.all_track.left - s(4) && mouse_.x <= lt_.page_area.right &&
                                   mouse_.y >= st.all_track.top && mouse_.y <= st.all_track.bottom;
            draw_scrollbar(c, st.all_track, st.all_content_h, st.all_view_h, st.all_scroll, bar_hover,
                           st.all_drag_scroll, th);
        }
        return;
    }

    // ---- left resource cards (only fully visible cards; the rest is clipped)
    c.push_clip(st.list_rect.left, st.list_rect.top, st.list_rect.right, st.list_rect.bottom);
    const int card_h = perfs_card_h(*this);
    for (const PerformanceViewState::CardHit& card : st.cards) {
        if (card.rect.top < st.list_rect.top || card.rect.bottom > st.list_rect.bottom)
            continue;
        const bool selected = card.kind == st.selected_kind && card.index == st.selected_index;
        const bool hover = card.kind == st.hover_kind && card.index == st.hover_index;
        const COLORREF fill = selected ? style_selected_card(th) : (hover ? style_hover_card(th) : th.card);
        const COLORREF edge = selected ? blend_color(th.border, th.accent, 0.55) : th.border;
        c.boxed(card.rect.left, card.rect.top, card.rect.right, card.rect.bottom, s(8), fill, edge);

        std::wstring title;
        std::wstring sub1;
        std::wstring sub2;
        const float* hist = nullptr;
        double mini_max = 100.0;
        COLORREF line = th.accent;
        float net_buf[60] = {};
        switch (card.kind) {
        case 0:
            title = L"CPU";
            sub1 = core::format_percent(p.cpu_percent, 0) + L" " + core::format_freq_mhz(p.cpu_speed_mhz);
            hist = p.cpu_hist;
            mini_max = 100.0;
            line = th.accent;
            break;
        case 1:
            title = L"Memory";
            sub1 = perfs_mem_subtitle(p);
            hist = p.mem_hist;
            mini_max = 100.0;
            line = th.accent;
            break;
        case 2:
            if (card.index >= 0 && card.index < static_cast<int>(p.disks.size())) {
                const platform::DiskPerf& d = p.disks[static_cast<size_t>(card.index)];
                title = d.label.empty() ? (L"Disk " + std::to_wstring(card.index)) : d.label;
                sub1 = d.type_text.empty() ? (d.bus.empty() ? L"Disk" : d.bus) : d.type_text;
                sub2 = core::format_percent(d.active_percent, 0);
                hist = d.active_hist;
            }
            mini_max = 100.0;
            line = th.good;
            break;
        case 3: {
            if (card.index >= 0 && card.index < static_cast<int>(p.nets.size())) {
                const platform::NetPerf& n = p.nets[static_cast<size_t>(card.index)];
                title = n.name.empty() ? (L"Network " + std::to_wstring(card.index)) : n.name;
                sub1 = n.connection_type.empty() ? n.description : n.connection_type;
                sub2 = L"S: " + core::format_net_rate(n.sent_bps) + L" R: " + core::format_net_rate(n.recv_bps);
                double mx = 0.0;
                for (int i = 0; i < 60; ++i) {
                    net_buf[i] = n.sent_hist[i] + n.recv_hist[i];
                    mx = std::max(mx, static_cast<double>(net_buf[i]));
                }
                hist = net_buf;
                mini_max = mx > 0.0 ? mx : 1.0;
            }
            line = th.warn;
            break;
        }
        case 4:
            if (card.index >= 0 && card.index < static_cast<int>(p.gpus.size())) {
                const platform::GpuPerf& g = p.gpus[static_cast<size_t>(card.index)];
                title = L"GPU " + std::to_wstring(card.index);
                sub1 = g.name;
                sub2 = core::format_percent(g.util_percent, 0);
                if (g.temperature_c > 0.0) {
                    wchar_t t[24];
                    std::swprintf(t, 24, L" (%.0f \u00B0C)", g.temperature_c);
                    sub2 += t;
                }
                hist = g.util_hist;
            }
            mini_max = 100.0;
            line = blend_color(th.accent, th.bad, 0.5);
            break;
        case 5:
            title = L"NPU";
            sub1 = core::format_percent(p.npu_percent, 0);
            hist = p.npu_hist;
            mini_max = 100.0;
            line = th.text2;
            break;
        default:
            break;
        }
        const int mini_h = s(42);
        const int mini_w = s(72);
        const RECT mini{ card.rect.left + s(10), card.rect.top + (card_h - mini_h) / 2,
                         card.rect.left + s(10) + mini_w, card.rect.top + (card_h - mini_h) / 2 + mini_h };
        if (hist)
            perfs_draw_mini(c, th, mini, hist, mini_max, line, fill);
        const int tx = mini.right + s(10);
        const int text_r = card.rect.right - s(8);
        c.text(fonts_.body_strong, title, RECT{ tx, card.rect.top + s(8), text_r, card.rect.top + s(26) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        if (!sub2.empty()) {
            c.text(fonts_.small, sub1, RECT{ tx, card.rect.top + s(27), text_r, card.rect.top + s(44) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts_.small, sub2, RECT{ tx, card.rect.top + s(44), text_r, card.rect.top + s(62) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        } else {
            c.text(fonts_.small, sub1, RECT{ tx, card.rect.top + s(28), text_r, card.rect.top + s(62) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        }
    }
    c.pop_clip();
    if (st.content_h > st.view_h) {
        const bool bar_hover = mouse_.x >= st.track.left - s(4) && mouse_.x <= st.list_rect.right &&
                               mouse_.y >= st.track.top && mouse_.y <= st.track.bottom;
        draw_scrollbar(c, st.track, st.content_h, st.view_h, st.scroll, bar_hover, st.drag_scroll, th);
    }

    // ---- right panel
    const RECT main = st.main_rect;
    paint_card(c, main);
    int kind = st.selected_kind;
    int index = st.selected_index;
    const platform::DiskPerf* disk = (kind == 2 && index >= 0 && index < static_cast<int>(p.disks.size()))
                                         ? &p.disks[static_cast<size_t>(index)]
                                         : nullptr;
    const platform::NetPerf* net = (kind == 3 && index >= 0 && index < static_cast<int>(p.nets.size()))
                                       ? &p.nets[static_cast<size_t>(index)]
                                       : nullptr;
    const platform::GpuPerf* gpu = (kind == 4 && index >= 0 && index < static_cast<int>(p.gpus.size()))
                                       ? &p.gpus[static_cast<size_t>(index)]
                                       : nullptr;
    if ((kind == 2 && !disk) || (kind == 3 && !net) || (kind == 4 && !gpu) || (kind == 5 && !p.npu_present)) {
        kind = 0;
        index = 0;
    }

    std::wstring title;
    std::wstring hw;
    switch (kind) {
    case 0:
        title = L"CPU";
        hw = p.cpu_model;
        break;
    case 1:
        title = L"Memory";
        hw = perfs_mem_header(p);
        break;
    case 2:
        title = disk->label.empty() ? L"Disk" : disk->label;
        hw = disk->model;
        break;
    case 3:
        title = net->name.empty() ? L"Network" : net->name;
        hw = net->description;
        break;
    case 4:
        title = L"GPU " + std::to_wstring(index);
        hw = gpu->name;
        break;
    case 5:
        title = L"NPU";
        break;
    default:
        break;
    }

    const int pad = s(16);
    const int inner_l = main.left + pad;
    const int inner_r = main.right - pad;
    const int inner_w = std::max(1, inner_r - inner_l);
    const int title_top = main.top + s(14);
    const int title_h = s(24);
    const int title_split = inner_l + inner_w * 42 / 100;
    c.text(fonts_.title, title, RECT{ inner_l, title_top, title_split, title_top + title_h },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
    if (!hw.empty()) {
        c.text(fonts_.body, hw, RECT{ title_split + s(8), title_top + s(2), inner_r, title_top + title_h },
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    }
    const int content_top = main.top + s(52);
    const int content_bottom = main.bottom - pad;
    const int row_h = s(24);

    switch (kind) {
    case 0: { // ---- CPU
        std::vector<PerfsStatCol> cols(2);
        cols[0].weight = 46;
        cols[0].rows = {
            { L"Utilization", core::format_percent(p.cpu_percent, 0), s(118) },
            { L"Speed", p.cpu_speed_mhz > 0 ? core::format_freq_mhz(p.cpu_speed_mhz) : kDash, s(118) },
            { L"Processes", core::format_uint(p.process_count), s(118) },
            { L"Threads", core::format_uint(p.thread_count), s(118) },
            { L"Handles", core::format_uint(p.handle_count), s(118) },
            { L"Up time", p.uptime_ms > 0 ? core::format_duration(p.uptime_ms) : kDash, s(118) },
        };
        cols[1].weight = 54;
        cols[1].rows = {
            { L"Base speed", p.cpu_base_mhz > 0 ? core::format_freq_mhz(p.cpu_base_mhz) : kDash, s(126) },
            { L"Sockets", core::format_uint(static_cast<uint64_t>(std::max(0, p.sockets))), s(126) },
            { L"Cores", core::format_uint(static_cast<uint64_t>(std::max(0, p.cores))), s(126) },
            { L"Logical processors", core::format_uint(static_cast<uint64_t>(std::max(0, p.logical))), s(126) },
            { L"Virtualization", p.virtualization_text.empty() ? (p.virtualization ? L"Enabled" : L"Disabled")
                                                               : p.virtualization_text, s(126) },
        };
        if (p.l1_kb > 0)
            cols[1].rows.push_back({ L"L1 cache", core::format_uint(static_cast<uint64_t>(p.l1_kb)) + L" KB", s(126) });
        if (p.l2_kb > 0)
            cols[1].rows.push_back({ L"L2 cache", core::format_uint(static_cast<uint64_t>(p.l2_kb)) + L" KB", s(126) });
        if (p.l3_kb > 0)
            cols[1].rows.push_back({ L"L3 cache", core::format_uint(static_cast<uint64_t>(p.l3_kb)) + L" KB", s(126) });
        const int stats_h = perfs_stats_height(cols, row_h, s(10));
        const int stats_top = content_bottom - stats_h;
        c.fill_rect(inner_l, stats_top, inner_r, stats_top + 1, th.border);
        const RECT graph_rect{ inner_l, content_top, inner_r, stats_top - s(12) };
        st.cpu_graph_rect = graph_rect;
        const int cpu_mode = settings_.perf_cpu_mode;
        if (cpu_mode == 1) {
            perfs_draw_cpu_grid(c, th, fonts_, graph_rect, p, mouse_pos());
        } else if (cpu_mode == 2) {
            const int count = perfs_cpu_core_count(p);
            if (count <= 0) {
                perfs_draw_cpu_unavailable(c, th, fonts_, graph_rect);
            } else {
                const int ci = std::max(0, std::min(count - 1, settings_.perf_cpu_core));
                PerfsGraphStyle style;
                style.unit = L"CPU " + std::to_wstring(ci) + L" % Utilization";
                style.max_label = L"100%";
                perfs_draw_graph(c, th, fonts_, graph_rect,
                                 { PerfsSeries{ p.per_core_hist[ci], 100.0, th.accent, true,
                                                static_cast<double>(s(2)) } },
                                 style);
            }
        } else {
            PerfsGraphStyle style;
            style.unit = L"% Utilization";
            style.max_label = L"100%";
            perfs_draw_graph(c, th, fonts_, graph_rect,
                             { PerfsSeries{ p.cpu_hist, 100.0, th.accent, true, static_cast<double>(s(2)) } },
                             style);
        }
        perfs_draw_stats(c, th, fonts_, RECT{ inner_l, stats_top + s(10), inner_r, stats_top + stats_h }, cols,
                         row_h, s(20));
        break;
    }
    case 1: { // ---- Memory
        std::vector<PerfsStatCol> cols(3);
        cols[0].weight = 36;
        cols[0].rows = {
            { L"In use", p.mem_used > 0 ? core::format_bytes(p.mem_used) : kDash, s(98) },
            { L"Committed", p.mem_committed > 0 ? perfs_pair_bytes(p.mem_committed, p.mem_commit_limit) : kDash, s(98) },
            { L"Paged pool", p.mem_paged_pool > 0 ? core::format_bytes(p.mem_paged_pool) : kDash, s(98) },
            { L"Non-paged pool", p.mem_nonpaged_pool > 0 ? core::format_bytes(p.mem_nonpaged_pool) : kDash, s(98) },
        };
        cols[1].weight = 20;
        cols[1].rows = {
            { L"Available", p.mem_available > 0 ? core::format_bytes(p.mem_available) : kDash, s(76) },
            { L"Cached", p.mem_cached > 0 ? core::format_bytes(p.mem_cached) : kDash, s(76) },
        };
        cols[2].weight = 44;
        std::wstring slots = kDash;
        if (p.mem_slots > 0)
            slots = core::format_uint(static_cast<uint64_t>(std::max(0, p.mem_slots_used))) + L" of " +
                    core::format_uint(static_cast<uint64_t>(p.mem_slots));
        cols[2].rows = {
            { L"Speed", p.mem_speed_mhz > 0 ? core::format_uint(p.mem_speed_mhz) + L" MT/s" : kDash, s(118) },
            { L"Slots used", slots, s(118) },
            { L"Form factor", perfs_dash(p.mem_form_factor), s(118) },
            { L"Hardware reserved", p.mem_hardware_reserved > 0 ? core::format_bytes(p.mem_hardware_reserved) : kDash, s(118) },
        };
        const int stats_h = perfs_stats_height(cols, row_h, s(10));
        const int stats_top = content_bottom - stats_h;
        const int comp_h = s(22);
        const int comp_label_h = s(18);
        const int comp_bar_top = stats_top - s(12) - comp_h;
        const int comp_label_top = comp_bar_top - comp_label_h - s(2);
        const RECT graph_rect{ inner_l, content_top, inner_r, comp_label_top - s(6) };
        PerfsGraphStyle style;
        style.unit = L"Memory usage";
        style.max_label = core::format_bytes(p.mem_total);
        perfs_draw_graph(c, th, fonts_, graph_rect,
                         { PerfsSeries{ p.mem_hist, 100.0, th.accent, true, static_cast<double>(s(2)) } }, style);

        // Memory composition bar.
        c.text(fonts_.small, L"Memory composition",
               RECT{ inner_l, comp_label_top, inner_r, comp_label_top + comp_label_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
        const RECT bar{ inner_l, comp_bar_top, inner_r, comp_bar_top + comp_h };
        c.boxed(bar.left, bar.top, bar.right, bar.bottom, s(4), th.card, blend_color(th.card, th.border, 0.9));
        if (p.mem_total > 0) {
            const uint64_t used = std::min(p.mem_used, p.mem_total);
            const uint64_t cached = std::min(p.mem_cached, p.mem_total - used);
            const int bw = std::max(1, static_cast<int>(bar.right - bar.left) - 2);
            const int x0 = bar.left + 1;
            const int used_w = static_cast<int>((static_cast<double>(used) / static_cast<double>(p.mem_total)) * bw);
            const int cached_w = static_cast<int>((static_cast<double>(cached) / static_cast<double>(p.mem_total)) * bw);
            const COLORREF c_used = th.dark ? blend_color(th.card, th.accent, 0.62) : blend_color(th.card, th.accent, 0.42);
            const COLORREF c_cached = th.dark ? blend_color(th.card, th.accent, 0.30) : blend_color(th.card, th.accent, 0.18);
            c.push_clip(bar.left + 1, bar.top + 1, bar.right - 1, bar.bottom - 1);
            if (used_w > 0)
                c.fill_rect(x0, bar.top + 1, x0 + used_w, bar.bottom - 1, c_used);
            if (cached_w > 0)
                c.fill_rect(x0 + used_w, bar.top + 1, x0 + used_w + cached_w, bar.bottom - 1, c_cached);
            c.pop_clip();
        }
        perfs_draw_stats(c, th, fonts_, RECT{ inner_l, stats_top + s(10), inner_r, stats_top + stats_h }, cols,
                         row_h, s(20));
        break;
    }
    case 2: { // ---- Disk
        std::vector<PerfsStatCol> cols(2);
        cols[0].weight = 50;
        cols[0].rows = {
            { L"Active time", core::format_percent(disk->active_percent, 0), s(142) },
            { L"Average response time", std::to_wstring(static_cast<long long>(std::llround(disk->avg_response_ms))) + L" ms", s(142) },
            { L"Read speed", core::format_rate(disk->read_bps), s(142) },
            { L"Write speed", core::format_rate(disk->write_bps), s(142) },
        };
        cols[1].weight = 50;
        cols[1].rows = {
            { L"Capacity", disk->capacity_bytes > 0 ? core::format_bytes(disk->capacity_bytes) : kDash, s(108) },
            { L"Formatted", disk->formatted_bytes > 0 ? core::format_bytes(disk->formatted_bytes) : kDash, s(108) },
            { L"System disk", disk->system_disk ? L"Yes" : L"No", s(108) },
            { L"Page file", disk->page_file ? L"Yes" : L"No", s(108) },
            { L"Type", perfs_dash(disk->type_text), s(108) },
        };
        // Fast path: even if the pointer changed above, keep collision-free access.
        const int stats_h = perfs_stats_height(cols, row_h, s(10));
        const int stats_top = content_bottom - stats_h;
        c.fill_rect(inner_l, stats_top, inner_r, stats_top + 1, th.border);
        const int avail_h = stats_top - s(12) - content_top;
        const int second_label_h = s(18);
        const int second_h = std::max(s(54), avail_h * 30 / 100);
        const int main_h = std::max(s(60), avail_h - second_h - second_label_h - s(4));
        const RECT main_graph{ inner_l, content_top, inner_r, content_top + main_h };
        PerfsGraphStyle main_style;
        main_style.unit = L"Active time";
        main_style.max_label = L"100%";
        const platform::DiskPerf* dk = disk;
        perfs_draw_graph(c, th, fonts_, main_graph,
                         { PerfsSeries{ dk->active_hist, 100.0, th.good, true, static_cast<double>(s(2)) } },
                         main_style);
        const int second_label_top = main_graph.bottom + s(4);
        c.text(fonts_.small, L"Disk transfer rate",
               RECT{ inner_l, second_label_top, inner_r, second_label_top + second_label_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
        const RECT second_graph{ inner_l, second_label_top + second_label_h, inner_r,
                                 stats_top - s(10) };
        double peak = 0.0;
        for (int i = 0; i < 60; ++i)
            peak = std::max(peak, static_cast<double>(std::max(dk->read_hist[i], dk->write_hist[i])));
        const double scale = peak > 0.0 ? peak : 1.0;
        PerfsGraphStyle second_style;
        second_style.labels = false;
        second_style.time_labels = true;
        second_style.level_labels = false;
        second_style.bands = false;
        perfs_draw_graph(c, th, fonts_, second_graph,
                         { PerfsSeries{ dk->read_hist, scale, th.good, false, static_cast<double>(s(2)) },
                           PerfsSeries{ dk->write_hist, scale, th.accent, false,
                                        std::max(1.5, static_cast<double>(s(2)) * 0.75) } },
                         second_style);
        perfs_draw_stats(c, th, fonts_, RECT{ inner_l, stats_top + s(10), inner_r, stats_top + stats_h }, cols,
                         row_h, s(20));
        break;
    }
    case 3: { // ---- Network
        std::vector<PerfsStatCol> cols(2);
        cols[0].weight = 30;
        cols[0].rows = {
            { L"Send", core::format_net_rate(net->sent_bps), s(64) },
            { L"Receive", core::format_net_rate(net->recv_bps), s(64) },
        };
        cols[1].weight = 70;
        cols[1].rows = {
            { L"Adapter name", perfs_dash(net->name), s(118) },
            { L"Connection type", perfs_dash(net->connection_type), s(118) },
            { L"IPv4 address", net->ipv4.empty() ? kDash : net->ipv4, s(118) },
            { L"IPv6 address", net->ipv6.empty() ? kDash : net->ipv6, s(118) },
        };
        const int stats_h = perfs_stats_height(cols, row_h, s(10));
        const int stats_top = content_bottom - stats_h;
        c.fill_rect(inner_l, stats_top, inner_r, stats_top + 1, th.border);
        const RECT graph_rect{ inner_l, content_top, inner_r, stats_top - s(12) };
        double peak = 0.0;
        for (int i = 0; i < 60; ++i)
            peak = std::max(peak, static_cast<double>(net->sent_hist[i] + net->recv_hist[i]));
        const double scale = peak > 0.0 ? peak * 1.1 : 1.0;
        PerfsGraphStyle style;
        style.unit = L"Throughput";
        style.max_label = peak > 0.0 ? core::format_net_rate(static_cast<uint64_t>(peak * 1.1 * 125000.0 + 0.5))
                                     : L"0 Mbps";
        perfs_draw_graph(c, th, fonts_, graph_rect,
                         { PerfsSeries{ net->recv_hist, scale, th.warn, true, static_cast<double>(s(2)) },
                           PerfsSeries{ net->sent_hist, scale, th.accent, false,
                                        std::max(1.5, static_cast<double>(s(2)) * 0.75) } },
                         style);
        // Legend bars for Send / Receive, then the plain stats.
        const int leg_l = inner_l;
        const int leg_top = stats_top + s(10);
        const int leg_h = s(12);
        const int send_y = leg_top;
        const int recv_y = leg_top + row_h;
        const COLORREF send_c = th.accent;
        const COLORREF recv_c = th.warn;
        c.fill_rect(leg_l, send_y + s(3), leg_l + s(2), send_y + row_h - s(3), send_c);
        c.fill_rect(leg_l, recv_y + s(3), leg_l + s(2), recv_y + row_h - s(3), recv_c);
        // Draw the two legend rows using the stats helper with a small offset.
        std::vector<PerfsStatCol> legend = cols;
        legend[0].rows[0].label_w = s(68);
        legend[0].rows[1].label_w = s(68);
        perfs_draw_stats(c, th, fonts_, RECT{ inner_l + s(10), leg_top, inner_r, stats_top + stats_h }, legend,
                         row_h, s(20));
        (void)leg_h;
        break;
    }
    case 4: { // ---- GPU
        std::vector<PerfsStatCol> cols(3);
        cols[0].weight = 30;
        cols[0].rows = {
            { L"Utilization", core::format_percent(gpu->util_percent, 0), s(104) },
            { L"GPU Memory", perfs_gb_pair(gpu->dedicated_bytes + gpu->shared_bytes,
                                           gpu->dedicated_total_bytes + gpu->shared_total_bytes), s(104) },
        };
        cols[1].weight = 34;
        cols[1].rows = {
            { L"Dedicated GPU memory", perfs_gb_pair(gpu->dedicated_bytes, gpu->dedicated_total_bytes), s(132) },
            { L"Shared GPU memory", perfs_gb_pair(gpu->shared_bytes, gpu->shared_total_bytes), s(132) },
        };
        cols[2].weight = 36;
        cols[2].rows = {
            { L"Driver version", perfs_dash(gpu->driver_version), s(96) },
            { L"Driver date", perfs_dash(gpu->driver_date), s(96) },
            { L"DirectX version", perfs_dash(gpu->directx_version), s(96) },
            { L"Physical location", perfs_dash(gpu->pci_location), s(96) },
        };
        if (gpu->hardware_reserved_bytes > 0)
            cols[2].rows.push_back({ L"Hardware reserved memory", core::format_bytes(gpu->hardware_reserved_bytes), s(96) });
        if (gpu->temperature_c > 0.0)
            cols[0].rows.push_back({ L"Temperature", std::to_wstring(static_cast<long long>(std::llround(gpu->temperature_c))) + L" \u00B0C", s(104) });
        const int stats_h = perfs_stats_height(cols, row_h, s(10));
        const int stats_top = content_bottom - stats_h;
        c.fill_rect(inner_l, stats_top, inner_r, stats_top + 1, th.border);

        // Engine grid (2 columns, up to 4 engines), then the two GPU memory graphs.
        struct EngineView {
            std::wstring name;
            double pct = 0.0;
            const float* hist = nullptr;
        };
        std::vector<EngineView> engs;
        for (const platform::GpuEnginePerf& e : gpu->engines)
            engs.push_back(EngineView{ e.name, e.util_percent, e.hist });
        if (engs.empty())
            engs.push_back(EngineView{ L"3D", gpu->util_percent, gpu->util_hist });
        if (engs.size() > 4)
            engs.resize(4);
        const int eng_count = static_cast<int>(engs.size());
        const int eng_rows = (eng_count + 1) / 2;
        const int col_gap = s(12);
        const int col_w = (inner_w - col_gap) / 2;
        const int label_h = s(18);
        const int avail_h = stats_top - s(12) - content_top;
        int per_row = eng_rows > 0 ? (avail_h - eng_rows * label_h - 2 * s(18) - s(24) - s(10) * eng_rows) / eng_rows : 0;
        const int graph_h = std::max(s(36), std::min(per_row, s(92)));
        int y = content_top;
        for (int r = 0; r < eng_rows; ++r) {
            for (int col = 0; col < 2; ++col) {
                const int i = r * 2 + col;
                if (i >= eng_count)
                    break;
                const int x = inner_l + col * (col_w + col_gap);
                c.text(fonts_.small, engs[static_cast<size_t>(i)].name,
                       RECT{ x, y, x + col_w / 2, y + label_h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
                c.text(fonts_.small, core::format_percent(engs[static_cast<size_t>(i)].pct, 0),
                       RECT{ x + col_w / 2, y, x + col_w, y + label_h },
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
                PerfsGraphStyle es;
                es.labels = false;
                es.time_labels = false;
                es.level_labels = false;
                es.bands = false;
                perfs_draw_graph(c, th, fonts_,
                                 RECT{ x, y + label_h, x + col_w, y + label_h + graph_h },
                                 { PerfsSeries{ engs[static_cast<size_t>(i)].hist, 100.0,
                                                blend_color(th.accent, th.bad, 0.5), true,
                                                static_cast<double>(s(2)) } },
                                 es);
            }
            y += label_h + graph_h + s(10);
        }
        y += s(2);
        // Two memory graphs fill the space left above the stats panel.
        const int mem_label_h = s(18);
        const int remaining = stats_top - s(10) - y;
        int mem_h_each = (remaining - 2 * mem_label_h - s(14)) / 2;
        mem_h_each = std::max(s(20), std::min(mem_h_each, s(46)));
        struct MemGraph {
            std::wstring label;
            std::wstring value;
            const float* hist;
        };
        const MemGraph mg[2] = {
            { L"Dedicated GPU memory", perfs_gb_pair(gpu->dedicated_bytes, gpu->dedicated_total_bytes),
              gpu->dedicated_used_hist },
            { L"Shared GPU memory", perfs_gb_pair(gpu->shared_bytes, gpu->shared_total_bytes),
              gpu->shared_used_hist },
        };
        for (int m = 0; m < 2; ++m) {
            c.text(fonts_.small, mg[m].label, RECT{ inner_l, y, inner_l + inner_w / 2, y + mem_label_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
            c.text(fonts_.small, mg[m].value,
                   RECT{ inner_l + inner_w / 2, y, inner_r, y + mem_label_h },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text2);
            PerfsGraphStyle ms;
            ms.labels = false;
            ms.time_labels = false;
            ms.level_labels = false;
            ms.bands = false;
            perfs_draw_graph(c, th, fonts_, RECT{ inner_l, y + mem_label_h, inner_r, y + mem_label_h + mem_h_each },
                             { PerfsSeries{ mg[m].hist, 100.0, blend_color(th.accent, th.bad, 0.5), true,
                                            static_cast<double>(s(2)) } },
                             ms);
            y += mem_label_h + mem_h_each + s(8);
        }
        perfs_draw_stats(c, th, fonts_, RECT{ inner_l, stats_top + s(10), inner_r, stats_top + stats_h }, cols,
                         row_h, s(20));
        break;
    }
    default: { // ---- NPU
        std::vector<PerfsStatCol> cols(1);
        cols[0].rows = {
            { L"Utilization", core::format_percent(p.npu_percent, 0), s(118) },
            { L"Device", L"NPU", s(118) },
        };
        const int stats_h = perfs_stats_height(cols, row_h, s(10));
        const int stats_top = content_bottom - stats_h;
        c.fill_rect(inner_l, stats_top, inner_r, stats_top + 1, th.border);
        PerfsGraphStyle style;
        style.unit = L"Utilization";
        style.max_label = L"100%";
        perfs_draw_graph(c, th, fonts_, RECT{ inner_l, content_top, inner_r, stats_top - s(12) },
                         { PerfsSeries{ p.npu_hist, 100.0, th.text2, true, static_cast<double>(s(2)) } },
                         style);
        perfs_draw_stats(c, th, fonts_, RECT{ inner_l, stats_top + s(10), inner_r, stats_top + stats_h }, cols,
                         row_h, s(20));
        break;
    }
    }
}

bool MainWindow::mouse_performance_down(POINT pt, bool right_button)
{
    auto& st = performance_view_;
    perfs_build(*this, st);
    if (right_button) {
        // Right-click CPU menu belongs to the normal detail layout only.
        if (settings_.perf_all_graphs)
            return false;
        if (st.selected_kind != 0)
            return false;
        const RECT target = st.cpu_graph_rect;
        if (target.right <= target.left || !rect_contains(target, pt))
            return false;
        if (hwnd_) {
            POINT sp = pt;
            ClientToScreen(hwnd_, &sp);
            const std::vector<ThemedMenuSpec> specs =
                perfs_cpu_menu_specs(perf_data_, settings_.perf_cpu_mode, settings_.perf_cpu_core);
            const int cmd = show_themed_menu(hwnd_, theme_, fonts_, dpi_, sp, specs);
            if (cmd != 0)
                perfs_cpu_menu_apply(*this, cmd);
        }
        return true;
    }
    st.all_btn_focus = false;
    if (st.all_btn.right > st.all_btn.left && rect_contains(st.all_btn, pt)) {
        st.all_btn_pressed = true;
        return true;
    }
    st.all_btn_pressed = false;
    if (settings_.perf_all_graphs) {
        const RECT area = lt_.page_area;
        const int view_h = std::max(1, static_cast<int>(area.bottom - area.top));
        if (st.all_content_h > view_h && pt.x >= st.all_track.left - s(4) && pt.x <= area.right &&
            pt.y >= st.all_track.top && pt.y <= st.all_track.bottom) {
            const RECT thumb = scrollbar_thumb_rect(st.all_track, st.all_content_h, view_h, st.all_scroll);
            if (rect_contains(thumb, pt)) {
                st.all_drag_offset = pt.y - static_cast<int>(thumb.top);
            } else {
                st.all_scroll = scrollbar_offset_from_point(st.all_track, pt, st.all_content_h, view_h, st.all_scroll);
                const RECT nt = scrollbar_thumb_rect(st.all_track, st.all_content_h, view_h, st.all_scroll);
                st.all_drag_offset = pt.y - static_cast<int>(nt.top);
            }
            st.all_drag_scroll = true;
            return true;
        }
        return false;
    }
    if (!rect_contains(st.list_rect, pt))
        return false;
    if (st.content_h > st.view_h && pt.x >= st.track.left - s(4) && pt.x <= st.list_rect.right && pt.y >= st.track.top &&
        pt.y <= st.track.bottom) {
        const RECT thumb = scrollbar_thumb_rect(st.track, st.content_h, st.view_h, st.scroll);
        if (rect_contains(thumb, pt)) {
            st.drag_offset = pt.y - thumb.top;
        } else {
            st.scroll = scrollbar_offset_from_point(st.track, pt, st.content_h, st.view_h, st.scroll);
            const RECT nt = scrollbar_thumb_rect(st.track, st.content_h, st.view_h, st.scroll);
            st.drag_offset = pt.y - nt.top;
        }
        st.drag_scroll = true;
        return true;
    }
    for (const PerformanceViewState::CardHit& card : st.cards) {
        if (card.rect.top < st.list_rect.top || card.rect.bottom > st.list_rect.bottom)
            continue;
        if (rect_contains(card.rect, pt)) {
            st.selected_kind = card.kind;
            st.selected_index = card.index;
            return true;
        }
    }
    return false;
}

bool MainWindow::mouse_performance_up(POINT pt)
{
    auto& st = performance_view_;
    if (st.all_btn_pressed) {
        st.all_btn_pressed = false;
        if (st.all_btn.right > st.all_btn.left && rect_contains(st.all_btn, pt)) {
            perfs_apply_all_graphs(*this, st, !settings_.perf_all_graphs);
            return true;
        }
        return false;
    }
    if (settings_.perf_all_graphs) {
        if (st.all_drag_scroll) {
            st.all_drag_scroll = false;
            return true;
        }
        return false;
    }
    if (st.drag_scroll) {
        st.drag_scroll = false;
        const int pitch = perfs_card_h(*this) + perfs_card_gap(*this);
        const int max_off = scroll_max(st.content_h, st.view_h);
        const int snapped = perfs_snap_offset(st.scroll, pitch, max_off);
        const bool changed = snapped != st.scroll;
        st.scroll = snapped;
        return changed;
    }
    return false;
}

bool MainWindow::mouse_performance_move(POINT pt)
{
    auto& st = performance_view_;
    if (settings_.perf_all_graphs) {
        if (!st.all_drag_scroll)
            return false;
        perfs_build(*this, st);
        const int before = st.all_scroll;
        perfs_all_drag_to(*this, st, pt);
        return st.all_scroll != before;
    }
    if (!st.drag_scroll)
        return false;
    perfs_build(*this, st);
    const int max_off = scroll_max(st.content_h, st.view_h);
    if (max_off <= 0)
        return false;
    const int track_h = static_cast<int>(st.track.bottom - st.track.top);
    const RECT thumb0 = scrollbar_thumb_rect(st.track, st.content_h, st.view_h, 0);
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

bool MainWindow::wheel_performance(int delta, POINT pt)
{
    auto& st = performance_view_;
    perfs_build(*this, st);
    if (!rect_contains(lt_.page_area, pt))
        return false;
    if (settings_.perf_all_graphs) {
        const int max_off = scroll_max(st.all_content_h, st.all_view_h);
        if (max_off <= 0)
            return false;
        const int steps = delta / WHEEL_DELTA;
        int off = st.all_scroll - steps * s(96);
        if (off < 0)
            off = 0;
        if (off > max_off)
            off = max_off;
        if (off == st.all_scroll)
            return false;
        st.all_scroll = off;
        return true;
    }
    const int max_off = scroll_max(st.content_h, st.view_h);
    if (max_off <= 0)
        return false;
    const int steps = delta / WHEEL_DELTA;
    const int pitch = perfs_card_h(*this) + perfs_card_gap(*this);
    int off = st.scroll - steps * pitch;
    if (off < 0)
        off = 0;
    if (off > max_off)
        off = max_off;
    if (off == st.scroll)
        return false;
    st.scroll = off;
    return true;
}

bool MainWindow::key_performance_down(UINT vk, bool ctrl, bool shift)
{
    (void)ctrl;
    (void)shift;
    auto& st = performance_view_;
    perfs_build(*this, st);
    if (vk == VK_TAB && !st.all_btn_focus) {
        st.all_btn_focus = true;
        return true;
    }
    if (vk == VK_ESCAPE) {
        if (st.all_btn_focus) {
            st.all_btn_focus = false;
            return true;
        }
        return false;
    }
    if ((vk == VK_RETURN || vk == VK_SPACE) && (st.all_btn_focus || !settings_.perf_all_graphs)) {
        // Keyboard activation of the focused header toggle (Tab focuses it);
        // Enter/Space on the normal layout also toggles the combined view.
        perfs_apply_all_graphs(*this, st, !settings_.perf_all_graphs);
        return true;
    }
    if (settings_.perf_all_graphs) {
        const int max_off = scroll_max(st.all_content_h, st.all_view_h);
        if (max_off <= 0)
            return false;
        const int page = std::max(s(120), st.all_view_h - s(48));
        int off = st.all_scroll;
        switch (vk) {
        case VK_DOWN:
            off += s(96);
            break;
        case VK_UP:
            off -= s(96);
            break;
        case VK_NEXT:
            off += page;
            break;
        case VK_PRIOR:
            off -= page;
            break;
        case VK_HOME:
            off = 0;
            break;
        case VK_END:
            off = max_off;
            break;
        default:
            return false;
        }
        off = std::max(0, std::min(off, max_off));
        if (off == st.all_scroll)
            return false;
        st.all_scroll = off;
        return true;
    }
    if (st.cards.empty())
        return false;
    int cur = -1;
    for (size_t i = 0; i < st.cards.size(); ++i) {
        if (st.cards[i].kind == st.selected_kind && st.cards[i].index == st.selected_index) {
            cur = static_cast<int>(i);
            break;
        }
    }
    int target = -1;
    switch (vk) {
    case VK_DOWN:
        if (cur >= 0 && cur + 1 < static_cast<int>(st.cards.size()))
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
        target = static_cast<int>(st.cards.size()) - 1;
        break;
    default:
        return false;
    }
    if (target < 0)
        return false;
    st.selected_kind = st.cards[static_cast<size_t>(target)].kind;
    st.selected_index = st.cards[static_cast<size_t>(target)].index;
    // Bring the target card fully into view.
    const int pitch = perfs_card_h(*this) + perfs_card_gap(*this);
    const int card_h = perfs_card_h(*this);
    const int want_top = target * pitch;
    const int view_h = st.view_h;
    const int max_off = scroll_max(st.content_h, st.view_h);
    if (want_top < st.scroll)
        st.scroll = want_top;
    else if (want_top + card_h > st.scroll + view_h)
        st.scroll = want_top + card_h - view_h;
    st.scroll = std::max(0, std::min(st.scroll, max_off));
    return true;
}
