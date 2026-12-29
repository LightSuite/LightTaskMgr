#include "process_icons.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include <objbase.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commoncontrols.h>

#include "../core/icon_cache.h"

namespace platform {

namespace {

constexpr int kMaxIconEdge = 48;
constexpr size_t kMaxCachedIcons = 256;
// IImageList IID (commoncontrols.h declares it; MinGW does not ship the import library symbol).
const GUID kIID_IImageList = { 0x46eb5926, 0x582e, 0x4017, { 0x9f, 0xdf, 0xe8, 0x99, 0x8d, 0xaa, 0x09, 0x50 } };

struct Job {
    std::wstring key;
    std::wstring path;
    uintptr_t window = 0;
};

std::vector<uint32_t> downsample_premul(const std::vector<uint32_t>& src, int sw, int sh, int dw, int dh)
{
    std::vector<uint32_t> out(static_cast<size_t>(dw) * static_cast<size_t>(dh), 0);
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return out;
    const double x_scale = static_cast<double>(sw) / static_cast<double>(dw);
    const double y_scale = static_cast<double>(sh) / static_cast<double>(dh);
    for (int y = 0; y < dh; ++y) {
        const double sy0 = y * y_scale;
        const double sy1 = (y + 1) * y_scale;
        const int iy0 = std::max(0, static_cast<int>(std::floor(sy0)));
        const int iy1 = std::min(sh, static_cast<int>(std::ceil(sy1)));
        for (int x = 0; x < dw; ++x) {
            const double sx0 = x * x_scale;
            const double sx1 = (x + 1) * x_scale;
            const int ix0 = std::max(0, static_cast<int>(std::floor(sx0)));
            const int ix1 = std::min(sw, static_cast<int>(std::ceil(sx1)));
            double sb = 0, sg = 0, sr = 0, sa = 0, total = 0;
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
                    const double wgt = wx * wy;
                    const uint32_t p = src[static_cast<size_t>(iy) * sw + ix];
                    sb += (p & 0xFF) * wgt;
                    sg += ((p >> 8) & 0xFF) * wgt;
                    sr += ((p >> 16) & 0xFF) * wgt;
                    sa += ((p >> 24) & 0xFF) * wgt;
                    total += wgt;
                }
            }
            if (total <= 0)
                continue;
            const auto byte = [&](double v) -> uint32_t {
                const double scaled = v / total;
                return static_cast<uint32_t>(std::clamp(std::lround(scaled), 0L, 255L));
            };
            out[static_cast<size_t>(y) * dw + x] =
                (byte(sa) << 24) | (byte(sr) << 16) | (byte(sg) << 8) | byte(sb);
        }
    }
    return out;
}

ProcessIconPtr icon_from_hicon(HICON hicon)
{
    if (!hicon)
        return nullptr;
    ICONINFO info{};
    if (!GetIconInfo(hicon, &info))
        return nullptr;
    const auto cleanup = [&]() {
        if (info.hbmColor)
            DeleteObject(info.hbmColor);
        if (info.hbmMask)
            DeleteObject(info.hbmMask);
    };
    if (!info.hbmColor) {
        cleanup(); // monochrome icons: let the caller keep the generic fallback
        return nullptr;
    }
    BITMAP bm{};
    if (!GetObjectW(info.hbmColor, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0 ||
        bm.bmWidth > 512 || bm.bmHeight > 512) {
        cleanup();
        return nullptr;
    }
    const int w = bm.bmWidth;
    const int h = bm.bmHeight;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    std::vector<uint8_t> bits(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
    HDC dc = GetDC(nullptr);
    const int got = dc ? GetDIBits(dc, info.hbmColor, 0, static_cast<UINT>(h), bits.data(), &bmi, DIB_RGB_COLORS) : 0;
    if (dc)
        ReleaseDC(nullptr, dc);
    if (got != h) {
        cleanup();
        return nullptr;
    }

    bool has_alpha = false;
    for (size_t i = 3; i < bits.size(); i += 4) {
        if (bits[i] != 0) {
            has_alpha = true;
            break;
        }
    }
    if (!has_alpha && info.hbmMask) {
        // Icons without an alpha channel carry their transparency in the AND mask.
        std::vector<uint8_t> mask_bits(static_cast<size_t>(h) * (((w + 31) / 32) * 4), 0);
        struct MaskBitmapInfo {
            BITMAPINFOHEADER header;
            RGBQUAD colors[2];
        };
        MaskBitmapInfo obi{};
        obi.header.biSize = sizeof(BITMAPINFOHEADER);
        obi.header.biWidth = w;
        obi.header.biHeight = -h;
        obi.header.biPlanes = 1;
        obi.header.biBitCount = 1;
        obi.header.biCompression = BI_RGB;
        obi.colors[1].rgbBlue = obi.colors[1].rgbGreen = obi.colors[1].rgbRed = 255;
        HDC odc = GetDC(nullptr);
        const int ogot = odc ? GetDIBits(odc, info.hbmMask, 0, static_cast<UINT>(h), mask_bits.data(),
                                         reinterpret_cast<BITMAPINFO*>(&obi), DIB_RGB_COLORS)
                             : 0;
        if (odc)
            ReleaseDC(nullptr, odc);
        if (ogot == h) {
            const int stride = ((w + 31) / 32) * 4;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const uint8_t byte = mask_bits[static_cast<size_t>(y) * stride + (x / 8)];
                    const bool transparent = ((byte >> (7 - (x % 8))) & 1) != 0;
                    bits[(static_cast<size_t>(y) * w + x) * 4 + 3] = transparent ? 0 : 255;
                }
            }
        }
    } else if (!has_alpha) {
        for (size_t i = 3; i < bits.size(); i += 4)
            bits[i] = 255;
    }
    cleanup();

    const int edge = std::max(w, h);
    const int target = edge > kMaxIconEdge ? kMaxIconEdge : edge;
    const int dw = w > kMaxIconEdge ? target : w;
    const int dh = h > kMaxIconEdge ? target : h;
    std::vector<uint32_t> premul(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t o = (static_cast<size_t>(y) * w + x) * 4;
            const uint32_t a = bits[o + 3];
            if (a == 0)
                continue;
            const uint32_t pb = (static_cast<uint32_t>(bits[o + 0]) * a + 127) / 255;
            const uint32_t pg = (static_cast<uint32_t>(bits[o + 1]) * a + 127) / 255;
            const uint32_t pr = (static_cast<uint32_t>(bits[o + 2]) * a + 127) / 255;
            premul[static_cast<size_t>(y) * w + x] = (a << 24) | (pr << 16) | (pg << 8) | pb;
        }
    }
    ProcessIcon icon;
    if (dw != w || dh != h)
        icon.bgra = downsample_premul(premul, w, h, dw, dh);
    else
        icon.bgra = std::move(premul);
    icon.size = dw;
    return std::make_shared<ProcessIcon>(std::move(icon));
}

ProcessIconPtr icon_from_window(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd))
        return nullptr;
    DWORD_PTR result = 0;
    HICON win_big = nullptr;
    HICON win_small = nullptr;
    if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 60, &result) && result)
        win_big = reinterpret_cast<HICON>(result);
    result = 0;
    if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 60, &result) && result)
        win_small = reinterpret_cast<HICON>(result);
    const HICON class_big = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
    const HICON class_small = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
    const core::WindowIconSource first =
        core::pick_window_icon_source(win_big != nullptr, win_small != nullptr, class_big != nullptr, class_small != nullptr);
    if (first == core::WindowIconSource::None)
        return nullptr;
    // Try the chosen source first, then the remaining sources in priority order.
    HICON all[4] = { win_big, win_small, class_big, class_small };
    int order[4] = { 0, 1, 2, 3 };
    switch (first) {
    case core::WindowIconSource::WindowSmall: order[0] = 1; order[1] = 0; break;
    case core::WindowIconSource::ClassBig: order[0] = 2; order[1] = 0; order[2] = 1; order[3] = 3; break;
    case core::WindowIconSource::ClassSmall: order[0] = 3; order[1] = 0; order[2] = 1; order[3] = 2; break;
    default: break;
    }
    for (int i = 0; i < 4; ++i) {
        HICON h = all[order[i]];
        if (!h)
            continue;
        // Window/class icons are shared handles owned by the target window: never destroy them.
        if (ProcessIconPtr icon = icon_from_hicon(h))
            return icon;
    }
    return nullptr;
}

ProcessIconPtr icon_from_shell(const std::wstring& path)
{
    if (path.empty())
        return nullptr;
    // Prefer the 48 px extra-large system image list (crisp at 96-192 DPI).
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) {
        IImageList* image_list = nullptr;
        if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, kIID_IImageList, reinterpret_cast<void**>(&image_list))) &&
            image_list) {
            HICON hicon = nullptr;
            const HRESULT hr = image_list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hicon);
            image_list->Release();
            if (SUCCEEDED(hr) && hicon) {
                ProcessIconPtr icon = icon_from_hicon(hicon);
                DestroyIcon(hicon);
                if (icon)
                    return icon;
            }
        }
    }
    // Fallback: standard 32 px large shell icon (SHGFI_ICON | SHGFI_LARGEICON).
    SHFILEINFOW large{};
    if (SHGetFileInfoW(path.c_str(), 0, &large, sizeof(large), SHGFI_ICON | SHGFI_LARGEICON) && large.hIcon) {
        ProcessIconPtr icon = icon_from_hicon(large.hIcon);
        DestroyIcon(large.hIcon);
        if (icon)
            return icon;
    }
    return nullptr;
}

ProcessIconPtr extract_process_icon(const std::wstring& path, uintptr_t window)
{
    if (window != 0) {
        if (ProcessIconPtr icon = icon_from_window(reinterpret_cast<HWND>(window)))
            return icon;
    }
    return icon_from_shell(path);
}

struct IconStore {
    std::mutex mu;
    std::condition_variable cv;
    std::thread worker;
    std::deque<Job> queue;
    std::unordered_map<std::wstring, ProcessIconPtr> ready;
    core::IconRequestCache cache;
    HWND notify = nullptr;
    bool stop = false;
    bool running = false;
};

IconStore& store()
{
    static IconStore s;
    return s;
}

void worker_main(IconStore* s)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(s->mu);
            s->cv.wait(lock, [&]() { return s->stop || !s->queue.empty(); });
            if (s->stop)
                break;
            job = std::move(s->queue.front());
            s->queue.pop_front();
        }
        ProcessIconPtr icon = extract_process_icon(job.path, job.window);
        HWND notify = nullptr;
        bool have_icon = false;
        {
            std::lock_guard<std::mutex> lock(s->mu);
            s->cache.complete(job.key, icon != nullptr);
            if (icon) {
                s->ready[job.key] = std::move(icon);
                have_icon = true;
            }
            notify = s->notify;
        }
        if (have_icon && notify)
            PostMessageW(notify, kProcessIconReadyMessage, 0, 0);
    }
    CoUninitialize();
}

} // namespace

void icon_store_start(HWND notify)
{
    IconStore& s = store();
    std::lock_guard<std::mutex> lock(s.mu);
    s.notify = notify;
    if (!s.running) {
        s.stop = false;
        s.worker = std::thread(worker_main, &s);
        s.running = true;
    }
}

void icon_store_stop()
{
    IconStore& s = store();
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        if (!s.running)
            return;
        s.stop = true;
        s.queue.clear();
        s.notify = nullptr;
        worker = std::move(s.worker);
        s.running = false;
    }
    s.cv.notify_all();
    if (worker.joinable())
        worker.join();
    std::lock_guard<std::mutex> lock(s.mu);
    s.ready.clear();
    s.cache.clear();
    s.stop = false;
}

ProcessIconPtr icon_lookup(const std::wstring& key)
{
    if (key.empty())
        return nullptr;
    IconStore& s = store();
    std::lock_guard<std::mutex> lock(s.mu);
    const auto it = s.ready.find(key);
    return it != s.ready.end() ? it->second : nullptr;
}

ProcessIconPtr icon_get(const std::wstring& key, const std::wstring& exe_path, uintptr_t window)
{
    if (key.empty())
        return nullptr;
    IconStore& s = store();
    std::lock_guard<std::mutex> lock(s.mu);
    const auto ready_it = s.ready.find(key);
    if (ready_it != s.ready.end())
        return ready_it->second;
    if (!s.cache.request(key))
        return nullptr; // already pending or failed
    if (exe_path.empty() && window == 0) {
        s.cache.complete(key, false);
        return nullptr;
    }
    if (s.ready.size() >= kMaxCachedIcons) {
        // Bounded cache: drop old bitmaps and let visible rows re-request.
        s.ready.clear();
        s.cache.clear();
        s.cache.request(key);
    }
    s.queue.push_back(Job{ key, exe_path, window });
    if (!s.running) {
        s.stop = false;
        s.worker = std::thread(worker_main, &s);
        s.running = true;
    }
    s.cv.notify_one();
    return nullptr;
}

} // namespace platform
