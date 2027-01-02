#include "gfx.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace {

inline uint32_t pixel_value(COLORREF color)
{
    return (static_cast<uint32_t>(GetRValue(color)) << 16) |
           (static_cast<uint32_t>(GetGValue(color)) << 8) |
           static_cast<uint32_t>(GetBValue(color));
}

void release_gdi(HDC& dc, HBITMAP& bitmap, HGDIOBJ& old_bitmap, uint32_t*& pixels,
                 IDWriteBitmapRenderTarget*& target)
{
    if (target) {
        text_release_render_target(target);
        target = nullptr;
    }
    if (dc) {
        if (old_bitmap)
            SelectObject(dc, old_bitmap);
        if (bitmap)
            DeleteObject(bitmap);
        DeleteDC(dc);
    }
    dc = nullptr;
    bitmap = nullptr;
    old_bitmap = nullptr;
    pixels = nullptr;
}

// Owns one GDI DIB surface and its DirectWrite render target. The thread-local
// cache keeps the common case alive across begin/end calls of the same size.
struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old_bitmap = nullptr;
    uint32_t* pixels = nullptr;
    IDWriteBitmapRenderTarget* target = nullptr;
    int width = 0;
    int height = 0;

    void release()
    {
        release_gdi(dc, bitmap, old_bitmap, pixels, target);
        width = 0;
        height = 0;
    }

    bool create(HDC reference, int w, int h)
    {
        release();

        HDC new_dc = CreateCompatibleDC(reference);
        if (!new_dc)
            return false;

        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP new_bitmap = CreateDIBSection(reference, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!new_bitmap) {
            DeleteDC(new_dc);
            return false;
        }

        dc = new_dc;
        bitmap = new_bitmap;
        pixels = static_cast<uint32_t*>(bits);
        old_bitmap = SelectObject(dc, bitmap);
        target = text_create_render_target(dc, w, h);
        width = w;
        height = h;
        return true;
    }

    bool prepare(HDC reference, int w, int h)
    {
        // Grow-only surface: small dirty-rect repaints reuse the existing DIB
        // and DirectWrite render target instead of recreating them each paint.
        if (dc && width >= w && height >= h) {
            if (!target && pixels)
                target = text_create_render_target(dc, width, height);
            return true;
        }
        return create(reference, std::max(w, width), std::max(h, height));
    }
};

struct ThreadSurfaceCache {
    Surface surface;
    bool in_use = false;

    ~ThreadSurfaceCache() { surface.release(); }
};

ThreadSurfaceCache& thread_cache()
{
    thread_local ThreadSurfaceCache cache;
    return cache;
}

} // namespace

Canvas::~Canvas()
{
    cleanup();
}

void Canvas::release_thread_cache()
{
    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use)
        cache.surface.release();
}

void Canvas::cleanup()
{
    if (using_cache_) {
        thread_cache().in_use = false;
        using_cache_ = false;
    }
    if (owns_surface_) {
        release_gdi(dc_, bitmap_, old_bitmap_, pixels_, text_target_);
        owns_surface_ = false;
    }
    target_ = nullptr;
    dc_ = nullptr;
    bitmap_ = nullptr;
    old_bitmap_ = nullptr;
    pixels_ = nullptr;
    text_target_ = nullptr;
    w_ = 0;
    h_ = 0;
    stride_ = 0;
    ox_ = 0;
    oy_ = 0;
}

bool Canvas::begin(HDC target, int width, int height, COLORREF background, int dpi,
                   int origin_x, int origin_y)
{
    if (width <= 0 || height <= 0)
        return false;

    cleanup();
    target_ = target;
    w_ = width;
    h_ = height;
    ox_ = origin_x;
    oy_ = origin_y;
    dpi_ = dpi > 0 ? dpi : 96;
    has_clip_ = false;
    clip_depth_ = 0;

    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use) {
        cache.in_use = true;
        using_cache_ = true;
        if (!cache.surface.prepare(target, width, height)) {
            cleanup();
            return false;
        }
        dc_ = cache.surface.dc;
        bitmap_ = cache.surface.bitmap;
        old_bitmap_ = cache.surface.old_bitmap;
        pixels_ = cache.surface.pixels;
        text_target_ = cache.surface.target;
        stride_ = cache.surface.width;
    } else {
        // Nested begin on the same thread: keep a private surface so the
        // outer Canvas's cached surface is not overwritten.
        Surface surface;
        if (!surface.prepare(target, width, height)) {
            cleanup();
            return false;
        }
        dc_ = surface.dc;
        bitmap_ = surface.bitmap;
        old_bitmap_ = surface.old_bitmap;
        pixels_ = surface.pixels;
        text_target_ = surface.target;
        stride_ = surface.width;
        surface.dc = nullptr;
        surface.bitmap = nullptr;
        surface.old_bitmap = nullptr;
        surface.pixels = nullptr;
        surface.target = nullptr;
        owns_surface_ = true;
    }

    const uint32_t value = pixel_value(background);
    for (int y = 0; y < height; ++y)
        std::fill_n(pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_),
                    static_cast<size_t>(width), value);
    return true;
}

void Canvas::end(int x, int y)
{
    if (!dc_) {
        cleanup();
        return;
    }
    GdiFlush();
    BitBlt(target_, x, y, w_, h_, dc_, 0, 0, SRCCOPY);
    // Flush before the cached surface is reused by a later begin(): a queued
    // blit executing after the next frame's CPU writes composites stale and
    // fresh frames (doubled glyphs on hover repaint).
    GdiFlush();
    cleanup();
}

void Canvas::discard()
{
    cleanup();
}

void Canvas::set_clip(int l, int t, int r, int b)
{
    clip_ = RECT{ l - ox_, t - oy_, r - ox_, b - oy_ };
    has_clip_ = true;
}

void Canvas::clear_clip()
{
    has_clip_ = false;
}

void Canvas::push_clip(int l, int t, int r, int b)
{
    if (clip_depth_ >= kClipStackMax) {
        set_clip(l, t, r, b);
        return;
    }
    clip_stack_[clip_depth_++] = ClipSave{ clip_, has_clip_ };
    RECT next{ l - ox_, t - oy_, r - ox_, b - oy_ };
    if (has_clip_) {
        next.left = std::max(next.left, clip_.left);
        next.top = std::max(next.top, clip_.top);
        next.right = std::min(next.right, clip_.right);
        next.bottom = std::min(next.bottom, clip_.bottom);
    }
    clip_ = next;
    has_clip_ = true;
}

void Canvas::pop_clip()
{
    if (clip_depth_ <= 0) {
        has_clip_ = false;
        return;
    }
    const ClipSave saved = clip_stack_[--clip_depth_];
    clip_ = saved.clip;
    has_clip_ = saved.has;
}

void Canvas::fill_rect(int l, int t, int r, int b, COLORREF color)
{
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    if (has_clip_) {
        l = std::max(l, static_cast<int>(clip_.left));
        t = std::max(t, static_cast<int>(clip_.top));
        r = std::min(r, static_cast<int>(clip_.right));
        b = std::min(b, static_cast<int>(clip_.bottom));
    }
    l = std::max(l, 0);
    t = std::max(t, 0);
    r = std::min(r, w_);
    b = std::min(b, h_);
    if (r <= l || b <= t || !pixels_)
        return;

    GdiFlush(); // pending GDI ops must complete before direct bit writes
    const uint32_t value = pixel_value(color);
    for (int y = t; y < b; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        for (int x = l; x < r; ++x)
            row[x] = value;
    }
}

void Canvas::round_fill(int l, int t, int r, int b, int radius, COLORREF color)
{
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    if (r <= l || b <= t || !pixels_)
        return;
    if (radius < 0)
        radius = 0;
    radius = std::min(radius, std::min((r - l) / 2, (b - t) / 2));
    if (radius == 0) {
        fill_rect(l, t, r, b, color);
        return;
    }

    GdiFlush(); // pending GDI ops must complete before direct bit writes
    const int cr = GetRValue(color);
    const int cg = GetGValue(color);
    const int cb = GetBValue(color);

    int y0 = std::max(t, 0);
    int y1 = std::min(b, h_);
    int x0 = std::max(l, 0);
    int x1 = std::min(r, w_);
    if (has_clip_) {
        y0 = std::max(y0, static_cast<int>(clip_.top));
        y1 = std::min(y1, static_cast<int>(clip_.bottom));
        x0 = std::max(x0, static_cast<int>(clip_.left));
        x1 = std::min(x1, static_cast<int>(clip_.right));
    }
    if (x1 <= x0 || y1 <= y0)
        return; // rect fully outside the surface (e.g. left of the origin)

    const uint32_t solid = (static_cast<uint32_t>(cr) << 16) | (static_cast<uint32_t>(cg) << 8) |
                           static_cast<uint32_t>(cb);
    for (int y = y0; y < y1; ++y) {
        const int cy = y < t + radius ? t + radius : (y >= b - radius ? b - radius : -1);
        if (cy < 0) {
            // Middle band: fully covered row — bulk fill, no per-pixel cover math.
            uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
            std::fill_n(row + x0, static_cast<size_t>(x1 - x0), solid);
            continue;
        }
        for (int x = x0; x < x1; ++x) {
            const int cx = x < l + radius ? l + radius : (x >= r - radius ? r - radius : -1);
            int cover = 16;
            if (cx >= 0 && cy >= 0) {
                cover = 0;
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        const double dx = x + (i + 0.5) / 4.0 - cx;
                        const double dy = y + (j + 0.5) / 4.0 - cy;
                        if (dx * dx + dy * dy <= static_cast<double>(radius) * radius)
                            ++cover;
                    }
                }
            }
            const size_t index = static_cast<size_t>(y) * static_cast<size_t>(stride_) +
                                 static_cast<size_t>(x);
            if (cover == 16) {
                pixels_[index] = (static_cast<uint32_t>(cr) << 16) |
                                 (static_cast<uint32_t>(cg) << 8) | static_cast<uint32_t>(cb);
                continue;
            }
            if (cover == 0)
                continue;
            const uint32_t old = pixels_[index];
            const int nr = (cr * cover + static_cast<int>((old >> 16) & 255) * (16 - cover)) / 16;
            const int ng = (cg * cover + static_cast<int>((old >> 8) & 255) * (16 - cover)) / 16;
            const int nb = (cb * cover + static_cast<int>(old & 255) * (16 - cover)) / 16;
            pixels_[index] = (static_cast<uint32_t>(nr) << 16) |
                             (static_cast<uint32_t>(ng) << 8) | static_cast<uint32_t>(nb);
        }
    }
}

void Canvas::boxed(int l, int t, int r, int b, int radius, COLORREF fill, COLORREF edge)
{
    ring(l, t, r, b, radius, 1, edge, fill);
}

void Canvas::fill_circle(int cx, int cy, int radius, COLORREF color)
{
    if (radius <= 0)
        return;
    round_fill(cx - radius, cy - radius, cx + radius, cy + radius, radius, color);
}

void Canvas::ring(int l, int t, int r, int b, int radius, int thickness, COLORREF edge,
                  COLORREF fill)
{
    if (r <= l || b <= t)
        return;
    if (thickness < 1)
        thickness = 1;
    round_fill(l, t, r, b, radius, edge);
    const int inner_radius = radius > thickness ? radius - thickness : 0;
    round_fill(l + thickness, t + thickness, r - thickness, b - thickness, inner_radius, fill);
}

void Canvas::draw_bitmap(const uint32_t* pixels, int src_w, int src_h, int dx, int dy, int dw, int dh)
{
    if (!pixels || !pixels_ || src_w <= 0 || src_h <= 0 || dw <= 0 || dh <= 0)
        return;
    dx -= ox_;
    dy -= oy_;
    int x0 = std::max(dx, 0);
    int y0 = std::max(dy, 0);
    int x1 = std::min(dx + dw, w_);
    int y1 = std::min(dy + dh, h_);
    if (has_clip_) {
        x0 = std::max(x0, static_cast<int>(clip_.left));
        y0 = std::max(y0, static_cast<int>(clip_.top));
        x1 = std::min(x1, static_cast<int>(clip_.right));
        y1 = std::min(y1, static_cast<int>(clip_.bottom));
    }
    if (x1 <= x0 || y1 <= y0)
        return;
    GdiFlush(); // pending GDI ops must complete before direct bit writes

    const bool upscale = dw > src_w || dh > src_h;
    const double sx_scale = static_cast<double>(src_w) / static_cast<double>(dw);
    const double sy_scale = static_cast<double>(src_h) / static_cast<double>(dh);
    const auto unpack = [&](int sx, int sy, double& b, double& g, double& r, double& a) {
        sx = std::clamp(sx, 0, src_w - 1);
        sy = std::clamp(sy, 0, src_h - 1);
        const uint32_t p = pixels[static_cast<size_t>(sy) * static_cast<size_t>(src_w) + static_cast<size_t>(sx)];
        b = static_cast<double>(p & 0xFF);
        g = static_cast<double>((p >> 8) & 0xFF);
        r = static_cast<double>((p >> 16) & 0xFF);
        a = static_cast<double>((p >> 24) & 0xFF);
    };

    for (int y = y0; y < y1; ++y) {
        const int py = y - dy;
        uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        for (int x = x0; x < x1; ++x) {
            const int px = x - dx;
            double sb = 0, sg = 0, sr = 0, sa = 0;
            if (upscale) {
                // Bilinear sample at the destination pixel centre.
                const double fx = (px + 0.5) * sx_scale - 0.5;
                const double fy = (py + 0.5) * sy_scale - 0.5;
                const int ix = static_cast<int>(std::floor(fx));
                const int iy = static_cast<int>(std::floor(fy));
                const double tx = fx - ix;
                const double ty = fy - iy;
                double b00, g00, r00, a00;
                double b10, g10, r10, a10;
                double b01, g01, r01, a01;
                double b11, g11, r11, a11;
                unpack(ix, iy, b00, g00, r00, a00);
                unpack(ix + 1, iy, b10, g10, r10, a10);
                unpack(ix, iy + 1, b01, g01, r01, a01);
                unpack(ix + 1, iy + 1, b11, g11, r11, a11);
                const double w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty);
                const double w01 = (1 - tx) * ty, w11 = tx * ty;
                sb = b00 * w00 + b10 * w10 + b01 * w01 + b11 * w11;
                sg = g00 * w00 + g10 * w10 + g01 * w01 + g11 * w11;
                sr = r00 * w00 + r10 * w10 + r01 * w01 + r11 * w11;
                sa = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;
            } else {
                // Premultiplied area filter (box average of overlapping source pixels).
                const double sx0 = px * sx_scale;
                const double sx1 = (px + 1) * sx_scale;
                const double sy0 = py * sy_scale;
                const double sy1 = (py + 1) * sy_scale;
                const int ix0 = std::max(0, static_cast<int>(std::floor(sx0)));
                const int ix1 = std::min(src_w, static_cast<int>(std::ceil(sx1)));
                const int iy0 = std::max(0, static_cast<int>(std::floor(sy0)));
                const int iy1 = std::min(src_h, static_cast<int>(std::ceil(sy1)));
                double total = 0;
                for (int iy = iy0; iy < iy1; ++iy) {
                    const double wy = std::min(static_cast<double>(iy + 1), sy1) -
                                      std::max(static_cast<double>(iy), sy0);
                    if (wy <= 0)
                        continue;
                    for (int ix = ix0; ix < ix1; ++ix) {
                        const double wx = std::min(static_cast<double>(ix + 1), sx1) -
                                          std::max(static_cast<double>(ix), sx0);
                        if (wx <= 0)
                            continue;
                        double b, g, r, a;
                        unpack(ix, iy, b, g, r, a);
                        const double wgt = wx * wy;
                        sb += b * wgt;
                        sg += g * wgt;
                        sr += r * wgt;
                        sa += a * wgt;
                        total += wgt;
                    }
                }
                if (total <= 0)
                    continue;
                sb /= total;
                sg /= total;
                sr /= total;
                sa /= total;
            }
            const int a = static_cast<int>(std::clamp(std::lround(sa), 0L, 255L));
            if (a == 0)
                continue;
            const uint32_t old = row[x];
            const int db = static_cast<int>(old & 0xFF);
            const int dg = static_cast<int>((old >> 8) & 0xFF);
            const int dr = static_cast<int>((old >> 16) & 0xFF);
            const int inv = 255 - a;
            const int nb = std::clamp(static_cast<int>(std::lround(sb)) + (db * inv + 127) / 255, 0, 255);
            const int ng = std::clamp(static_cast<int>(std::lround(sg)) + (dg * inv + 127) / 255, 0, 255);
            const int nr = std::clamp(static_cast<int>(std::lround(sr)) + (dr * inv + 127) / 255, 0, 255);
            row[x] = (static_cast<uint32_t>(nr) << 16) | (static_cast<uint32_t>(ng) << 8) |
                     static_cast<uint32_t>(nb);
        }
    }
}

void Canvas::text(const UiFont& font, const std::wstring& value, RECT rect, UINT format,
                  COLORREF color)
{
    if (!dc_ || !pixels_ || !text_target_)
        return;
    if (rect.right <= ox_ || rect.left >= ox_ + w_ || rect.bottom <= oy_ ||
        rect.top >= oy_ + h_)
        return;
    rect.left -= ox_;
    rect.top -= oy_;
    rect.right -= ox_;
    rect.bottom -= oy_;
    if (has_clip_ &&
        (rect.right <= clip_.left || rect.left >= clip_.right || rect.bottom <= clip_.top ||
         rect.top >= clip_.bottom))
        return;
    text_draw(text_target_, dc_, w_, h_, font, value, rect,
              format | DT_VCENTER | DT_SINGLELINE, color, has_clip_ ? &clip_ : nullptr);
}

SIZE Canvas::text_size(const UiFont& font, const std::wstring& value)
{
    return text_measure(font, value);
}
