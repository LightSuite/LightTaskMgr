#include "unlocker_window.h"

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <utility>

#include <windowsx.h>

#include "../core/file_lock.h"
#include "../platform/file_lock.h"
#include "../platform/file_ops.h"
#include "../platform/process_actions.h"
#include "../platform/util.h"
#include "app_icon.h"
#include "dialogs.h"
#include "themed_menu.h"
#include "widgets.h"

#ifdef LIGHTTASKMGR_HARNESS
FileLockScanResult harness_file_lock_scan(const std::wstring& path);
ActionResult harness_file_lock_close(uint32_t pid, uint64_t handle_value, const std::wstring& handle_type);
ActionResult harness_file_op_delete(const std::wstring& path);
ActionResult harness_file_op_rename(const std::wstring& path, const std::wstring& new_name);
ActionResult harness_file_op_move(const std::wstring& path, const std::wstring& dest_dir);
std::wstring harness_pick_folder();
#endif

namespace {

int us(int logical, int dpi)
{
    return MulDiv(logical, dpi > 0 ? dpi : 96, 96);
}

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

std::wstring lower_ascii(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s)
        out.push_back(static_cast<wchar_t>(std::towlower(ch)));
    return out;
}

std::wstring base_name_of(const std::wstring& path)
{
    std::wstring p = path;
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    const size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        return p.substr(slash + 1);
    return p;
}

bool valid_new_name(const std::wstring& name)
{
    if (name.empty() || name == L"." || name == L"..")
        return false;
    for (wchar_t ch : name) {
        if (ch < 0x20 || ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' ||
            ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|')
            return false;
    }
    return true;
}

bool name_same(const std::wstring& a, const std::wstring& b)
{
    return lower_ascii(trim_copy(a)) == lower_ascii(trim_copy(b));
}

ActionResult close_handle_call(uint32_t pid, uint64_t handle_value, const std::wstring& handle_type)
{
#ifdef LIGHTTASKMGR_HARNESS
    return harness_file_lock_close(pid, handle_value, handle_type);
#else
    return file_lock_close_handle(pid, handle_value, handle_type);
#endif
}

ActionResult file_delete_call(const std::wstring& path)
{
#ifdef LIGHTTASKMGR_HARNESS
    return harness_file_op_delete(path);
#else
    return delete_to_recycle_bin(path);
#endif
}

ActionResult file_rename_call(const std::wstring& path, const std::wstring& new_name)
{
#ifdef LIGHTTASKMGR_HARNESS
    return harness_file_op_rename(path, new_name);
#else
    return rename_item(path, new_name);
#endif
}

ActionResult file_move_call(const std::wstring& path, const std::wstring& dest_dir)
{
#ifdef LIGHTTASKMGR_HARNESS
    return harness_file_op_move(path, dest_dir);
#else
    return move_item(path, dest_dir);
#endif
}

std::wstring pick_folder_call(HWND owner)
{
#ifdef LIGHTTASKMGR_HARNESS
    (void)owner;
    return harness_pick_folder();
#else
    return pick_folder_dialog(owner);
#endif
}

std::wstring entry_label(const core::FileLockEntry& e)
{
    if (!e.name.empty())
        return e.name;
    if (!e.display_name.empty())
        return e.display_name;
    return L"PID " + std::to_wstring(e.pid);
}

bool entry_protected(const core::FileLockEntry& e)
{
    return action_is_protected(e.pid, e.name);
}

void close_entry_handles(UnlockerSession& session, int& closed, int& failed, std::wstring& first_error)
{
    closed = 0;
    failed = 0;
    first_error.clear();
    for (core::FileLockEntry& e : session.view.entries) {
        if (!e.can_close)
            continue;
        if (entry_protected(e))
            continue;
        const ActionResult res = close_handle_call(e.pid, e.handle_value, e.handle_type);
        if (res.ok) {
            ++closed;
            e.can_close = false;
            e.handle_value = 0;
            e.close_hint = L"Handle was closed in this window; scan again to refresh.";
        } else {
            ++failed;
            if (first_error.empty())
                first_error = res.message.empty() ? L"Could not close the handle." : res.message;
        }
    }
}

std::vector<std::wstring> normalize_display_paths(const std::vector<std::wstring>& raw)
{
    std::vector<std::wstring> out;
    for (const std::wstring& path : raw) {
        const std::wstring shown = core::file_lock_display_path(path);
        if (shown.empty())
            continue;
        bool duplicate = false;
        for (const std::wstring& existing : out) {
            if (core::file_lock_paths_equal(existing, shown)) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate)
            out.push_back(shown);
    }
    return out;
}

std::vector<core::FileLockEntry> merge_path_results(const std::vector<FileLockScanResult>& results)
{
    std::vector<core::FileLockEntry> merged;
    std::unordered_set<std::wstring> seen;
    constexpr size_t kMaxMergedEntries = 600;
    for (const FileLockScanResult& result : results) {
        if (result.cancelled)
            continue;
        const std::wstring shown = core::file_lock_display_path(result.display_path);
        for (const core::FileLockEntry& src : result.entries) {
            if (src.pid == 0)
                continue;
            core::FileLockEntry e = src;
            if (!shown.empty())
                e.matched_path = shown;
            const std::wstring key = std::to_wstring(e.pid) + L"|" + std::to_wstring(e.handle_value) + L"|" +
                                     core::file_lock_normalize_path(e.matched_path);
            if (!seen.insert(key).second)
                continue;
            merged.push_back(std::move(e));
            if (merged.size() >= kMaxMergedEntries)
                break;
        }
        if (merged.size() >= kMaxMergedEntries)
            break;
    }
    std::sort(merged.begin(), merged.end(), [](const core::FileLockEntry& a, const core::FileLockEntry& b) {
        const std::wstring la = lower_ascii(a.display_name.empty() ? a.name : a.display_name);
        const std::wstring lb = lower_ascii(b.display_name.empty() ? b.name : b.display_name);
        if (la != lb)
            return la < lb;
        if (a.pid != b.pid)
            return a.pid < b.pid;
        return core::file_lock_normalize_path(a.matched_path) < core::file_lock_normalize_path(b.matched_path);
    });
    return merged;
}

} // namespace

std::wstring unlocker_action_label(UnlockerAction action)
{
    switch (action) {
    case UnlockerAction::Delete: return L"Delete";
    case UnlockerAction::Rename: return L"Rename\u2026";
    case UnlockerAction::Move: return L"Move\u2026";
    case UnlockerAction::None:
    default: return L"No action";
    }
}

std::wstring unlocker_apply_label(UnlockerAction action)
{
    switch (action) {
    case UnlockerAction::Delete: return L"Delete";
    case UnlockerAction::Rename: return L"Rename";
    case UnlockerAction::Move: return L"Move";
    case UnlockerAction::None:
    default: return L"Apply action";
    }
}

UnlockerLayout unlocker_layout(int dpi, int width, int height)
{
    if (dpi <= 0)
        dpi = 96;
    UnlockerLayout l;
    l.dpi = dpi;
    l.width = width > 0 ? width : us(kUnlockerWidthLogical, dpi);
    l.height = height > 0 ? height : us(kUnlockerHeightLogical, dpi);
    const int margin = us(16, dpi);
    const int text_l = margin + us(28 + 12, dpi);
    const int text_r = std::max(text_l + us(40, dpi), l.width - margin);

    l.title = RECT{ text_l, margin, text_r, margin + us(24, dpi) };
    int y = l.title.bottom;
    l.subtitle = RECT{ text_l, y, text_r, y + us(20, dpi) };
    y = l.subtitle.bottom;
    l.status = RECT{ text_l, y, text_r, y + us(20, dpi) };
    y = l.status.bottom;

    const int footer_h = us(32, dpi);
    const int gap = us(12, dpi);
    const int card_top = y + gap;
    const int card_bottom = std::max(card_top + us(96, dpi), l.height - margin - footer_h - gap);
    l.card = RECT{ margin, card_top, std::max(margin + us(200, dpi), l.width - margin), card_bottom };
    l.header_h = us(32, dpi);
    l.header_row = RECT{ l.card.left + 1, l.card.top + 1, l.card.right - 1, l.card.top + 1 + l.header_h };
    l.list_area = RECT{ l.card.left + 1, l.header_row.bottom + 1, l.card.right - 1, l.card.bottom - 1 };
    l.row_h = us(32, dpi);

    const int trk_r = l.card.right - us(kScrollTrackInset, dpi);
    const int trk_l = trk_r - us(kScrollTrackWidth, dpi);
    l.track = RECT{ trk_l, l.list_area.top + us(4, dpi), trk_r,
                    std::max(l.list_area.top + us(4, dpi), l.list_area.bottom - us(4, dpi)) };

    // Columns: Process | Locked path | PID | Handle | Process path.
    const int left = l.card.left + us(8, dpi);
    const int avail = std::max(0, (trk_l - us(6, dpi)) - left);
    int w_proc = us(150, dpi);
    int w_pid = us(60, dpi);
    int w_handle = us(80, dpi);
    int w_path = us(190, dpi);
    int w_locked = avail - (w_proc + w_pid + w_handle + w_path);
    const int min_locked = us(110, dpi);
    if (w_locked < min_locked) {
        int need = min_locked - w_locked;
        int can = std::max(0, w_path - us(100, dpi));
        int cut = std::min(need, can);
        w_path -= cut;
        need -= cut;
        can = std::max(0, w_proc - us(90, dpi));
        cut = std::min(need, can);
        w_proc -= cut;
        w_locked = std::max(us(80, dpi), avail - (w_proc + w_pid + w_handle + w_path));
    }
    const int widths[5] = { w_proc, w_locked, w_pid, w_handle, w_path };
    int x = left;
    for (int i = 0; i < 5; ++i) {
        l.col_rects[i] = RECT{ x, l.header_row.top, x + widths[i], l.header_row.bottom };
        x += widths[i];
    }

    l.footer = RECT{ margin, l.height - margin - footer_h, l.card.right, l.height - margin };
    const int cgap = us(8, dpi);
    l.btn_apply = RECT{ l.footer.right - us(112, dpi), l.footer.top, l.footer.right, l.footer.bottom };
    l.btn_unlock_all = RECT{ l.btn_apply.left - cgap - us(104, dpi), l.footer.top, l.btn_apply.left - cgap,
                             l.footer.bottom };
    l.btn_unlock = RECT{ l.btn_unlock_all.left - cgap - us(96, dpi), l.footer.top,
                         l.btn_unlock_all.left - cgap, l.footer.bottom };
    l.btn_end = RECT{ l.btn_unlock.left - cgap - us(112, dpi), l.footer.top, l.btn_unlock.left - cgap,
                      l.footer.bottom };
    l.dropdown = RECT{ l.footer.left, l.footer.top, std::min(l.footer.left + us(160, dpi), l.btn_end.left - cgap),
                       l.footer.bottom };
    return l;
}

int unlocker_hit(const UnlockerLayout& layout, POINT pt, int scroll, int row_count)
{
    if (rect_contains(layout.dropdown, pt))
        return UHit_Dropdown;
    if (rect_contains(layout.btn_end, pt))
        return UHit_EndProcess;
    if (rect_contains(layout.btn_unlock, pt))
        return UHit_Unlock;
    if (rect_contains(layout.btn_unlock_all, pt))
        return UHit_UnlockAll;
    if (rect_contains(layout.btn_apply, pt))
        return UHit_Apply;
    const int s4 = us(4, layout.dpi);
    const int s2 = us(2, layout.dpi);
    if (layout.list_area.bottom > layout.list_area.top) {
        const RECT track_zone{ layout.track.left - s4, layout.list_area.top, layout.card.right,
                               layout.list_area.bottom };
        if (rect_contains(track_zone, pt))
            return UHit_Track;
        if (rect_contains(layout.list_area, pt) && pt.x < layout.track.left - s2 && layout.row_h > 0) {
            const int y = static_cast<int>(pt.y - layout.list_area.top) + scroll;
            if (y >= 0) {
                const int row = y / layout.row_h;
                if (row >= 0 && row < row_count)
                    return UHit_RowBase + row;
            }
        }
    }
    return UHit_None;
}

const core::FileLockEntry* unlocker_selected_entry(const UnlockerViewState& st)
{
    if (st.selected < 0 || st.selected >= static_cast<int>(st.entries.size()))
        return nullptr;
    return &st.entries[static_cast<size_t>(st.selected)];
}

void unlocker_compute_flags(UnlockerViewState& st, UnlockerProtectedFn is_protected)
{
    UnlockerProtectedFn prot = is_protected ? is_protected : &action_is_protected;
    const bool active = !st.busy && !st.locked;
    const core::FileLockEntry* sel = unlocker_selected_entry(st);
    st.can_end = active && sel && !prot(sel->pid, sel->name);
    st.can_unlock = active && sel && sel->can_close && !prot(sel->pid, sel->name);
    bool any_closable = false;
    for (const core::FileLockEntry& e : st.entries) {
        if (e.can_close && !prot(e.pid, e.name)) {
            any_closable = true;
            break;
        }
    }
    st.can_unlock_all = active && any_closable;
    st.can_apply = active && st.action != UnlockerAction::None && !st.path.empty();
    st.can_dropdown = active;
}

void unlocker_paint(Canvas& c, const Theme& th, const UiFonts& fonts, HICON icon, int dpi,
                    const UnlockerViewState& state, const UnlockerLayout& l, int hover_hit,
                    int selected_row)
{
    c.fill_rect(0, 0, l.width, l.height, th.bg);

    // Header: app icon + title, path subtitle, status/error line.
    const int margin = us(16, dpi);
    if (icon) {
        const int isz = us(28, dpi);
        DrawIconEx(c.dc(), margin, l.title.top + ((l.title.bottom - l.title.top) - isz) / 2, icon, isz, isz, 0,
                   nullptr, DI_NORMAL);
    }
    c.text(fonts.title, L"Unlocker", l.title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           th.text);
    std::wstring shown_path;
    if (state.paths.size() > 1) {
        const std::wstring base = base_name_of(state.paths.front());
        shown_path = (base.empty() ? state.paths.front() : base) + L" +" +
                     std::to_wstring(state.paths.size() - 1) + L" more";
    } else {
        shown_path = state.path.empty() ? std::wstring(L"No path selected") : state.path;
    }
    const std::wstring subtitle =
        ellipsize_middle(c, fonts.small, shown_path, std::max(20, static_cast<int>(l.subtitle.right - l.subtitle.left)));
    c.text(fonts.small, subtitle, l.subtitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           th.text2);
    const bool has_error = !state.error.empty();
    const std::wstring status_line = has_error ? state.error : state.status;
    if (!status_line.empty()) {
        const COLORREF fg = has_error ? (th.dark ? th.bad : blend_color(th.bad, th.text, 0.30))
                                      : (state.busy ? th.text : th.text2);
        c.text(fonts.small, status_line, l.status, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               fg);
    }

    // Table card (in-page radius 4).
    c.boxed(l.card.left, l.card.top, l.card.right, l.card.bottom, us(4, dpi), th.card, th.border);
    const int table_clip_r = l.track.left - us(2, dpi);
    {
        const COLORREF hbg = style_header_bg(th);
        c.round_fill(l.card.left + 1, l.card.top + 1, l.card.right - 1, l.header_row.bottom + us(8, dpi), us(4, dpi),
                     hbg);
        c.fill_rect(l.card.left + 1, l.header_row.bottom - us(4, dpi), l.card.right - 1, l.header_row.bottom, hbg);
        c.fill_rect(l.card.left + 1, l.header_row.bottom, l.card.right - 1, l.header_row.bottom + 1, th.border);
        static const wchar_t* const headers[5] = { L"PROCESS", L"LOCKED PATH", L"PID", L"HANDLE",
                                                   L"PROCESS PATH" };
        c.set_clip(l.card.left + 1, l.header_row.top, table_clip_r, l.header_row.bottom + 1);
        for (int i = 0; i < 5; ++i) {
            if (l.col_rects[i].left >= table_clip_r)
                continue;
            RECT tr = l.col_rects[i];
            tr.left += us(8, dpi);
            tr.right -= us(8, dpi);
            c.text(fonts.column, headers[i], tr,
                   (i == 2 ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   th.text2);
        }
        c.clear_clip();
    }

    const int visible_h = std::max(0, static_cast<int>(l.list_area.bottom - l.list_area.top));
    const int rows = static_cast<int>(state.entries.size());
    const int content_h = rows * l.row_h;
    const int max_off = std::max(0, content_h - visible_h);
    const int scroll = std::max(0, std::min(state.scroll, max_off));

    auto paint_empty = [&](const std::wstring& title, const std::wstring& hint) {
        const int cy = (l.list_area.top + l.list_area.bottom) / 2;
        c.text(fonts.body_strong, title,
               RECT{ l.list_area.left + us(24, dpi), cy - us(26, dpi), l.track.left - us(12, dpi),
                     cy - us(2, dpi) },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        c.text(fonts.small, hint,
               RECT{ l.list_area.left + us(24, dpi), cy, l.track.left - us(12, dpi), cy + us(22, dpi) },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, style_disabled(th));
    };

    const bool multi_paths = state.paths.size() > 1;
    if (state.busy) {
        paint_empty(L"Searching\u2026",
                    multi_paths ? L"Looking for processes locking these paths."
                                : L"Looking for processes locking this path.");
    } else if (rows == 0) {
        if (has_error)
            paint_empty(L"Could not search", state.error);
        else
            paint_empty(L"No locking processes found",
                        multi_paths ? L"Choose an action below to delete these items."
                                    : L"Choose an action below to delete, rename or move this item.");
    } else {
        const int row_bg_l = static_cast<int>(l.card.left) + us(4, dpi);
        const int row_bg_r = std::max(row_bg_l, static_cast<int>(l.track.left) - us(4, dpi));
        const int hover_row = hover_hit >= UHit_RowBase ? hover_hit - UHit_RowBase : -1;
        c.set_clip(l.list_area.left, l.list_area.top, table_clip_r, l.list_area.bottom);
        for (int i = 0; i < rows; ++i) {
            const int y = l.list_area.top + i * l.row_h - scroll;
            if (y + l.row_h <= l.list_area.top || y >= l.list_area.bottom)
                continue;
            const core::FileLockEntry& e = state.entries[static_cast<size_t>(i)];
            const bool selected = i == selected_row;
            const bool hover = i == hover_row;
            if (selected || hover) {
                const COLORREF bg = selected ? style_current_row(th) : style_hover_card(th);
                c.round_fill(row_bg_l, y, row_bg_r, y + l.row_h, us(2, dpi), bg);
            }
            RECT r0 = l.col_rects[0];
            RECT r1 = l.col_rects[1];
            RECT r2 = l.col_rects[2];
            RECT r3 = l.col_rects[3];
            RECT r4 = l.col_rects[4];
            const std::wstring proc = !e.display_name.empty() ? e.display_name
                                                              : (e.name.empty() ? L"\u2014" : e.name);
            c.text(fonts.body, proc,
                   RECT{ r0.left + us(8, dpi), y, std::max(static_cast<int>(r0.left + us(8, dpi)),
                                                           static_cast<int>(r0.right - us(6, dpi))),
                         y + l.row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            const std::wstring row_path =
                !e.matched_path.empty() ? e.matched_path : (state.path.empty() ? std::wstring(L"\u2014") : state.path);
            c.text(fonts.small, row_path,
                   RECT{ r1.left + us(8, dpi), y, std::max(static_cast<int>(r1.left + us(8, dpi)),
                                                           static_cast<int>(r1.right - us(6, dpi))),
                         y + l.row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts.small, std::to_wstring(e.pid),
                   RECT{ r2.left + us(4, dpi), y, std::max(static_cast<int>(r2.left + us(4, dpi)),
                                                           static_cast<int>(r2.right - us(8, dpi))),
                         y + l.row_h },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            const std::wstring handle = e.handle_type.empty() ? std::wstring(L"File") : e.handle_type;
            c.text(fonts.small, handle,
                   RECT{ r3.left + us(8, dpi), y, std::max(static_cast<int>(r3.left + us(8, dpi)),
                                                           static_cast<int>(r3.right - us(6, dpi))),
                         y + l.row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts.small, e.path.empty() ? std::wstring(L"\u2014") : e.path,
                   RECT{ r4.left + us(8, dpi), y, std::max(static_cast<int>(r4.left + us(8, dpi)),
                                                           static_cast<int>(r4.right - us(8, dpi))),
                         y + l.row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        }
        c.clear_clip();
    }
    if (content_h > visible_h)
        draw_scrollbar(c, l.track, content_h, visible_h, scroll, hover_hit == UHit_Track, false, th);

    // Footer: action dropdown + neutral buttons + one adaptive accent primary.
    {
        const bool dd_enabled = state.can_dropdown;
        const bool dd_hover = dd_enabled && hover_hit == UHit_Dropdown;
        const COLORREF fill = !dd_enabled ? th.control : (dd_hover ? th.hover : th.control);
        const COLORREF edge = th.border;
        const COLORREF fg = dd_enabled ? th.text : style_disabled(th);
        c.boxed(l.dropdown.left, l.dropdown.top, l.dropdown.right, l.dropdown.bottom, us(4, dpi), fill, edge);
        c.text(fonts.body, unlocker_action_label(state.action),
               RECT{ l.dropdown.left + us(12, dpi), l.dropdown.top,
                     std::max(static_cast<int>(l.dropdown.left + us(12, dpi)),
                              static_cast<int>(l.dropdown.right - us(32, dpi))),
                     l.dropdown.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
        c.text(fonts.icons_small, glyph::kChevronDown,
               RECT{ l.dropdown.right - us(28, dpi), l.dropdown.top, l.dropdown.right - us(8, dpi),
                     l.dropdown.bottom },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, dd_enabled ? th.text2 : style_disabled(th));

        auto paint_button = [&](RECT r, const std::wstring& label, bool accent, bool enabled, bool hover) {
            if (!enabled)
                hover = false;
            COLORREF bfill = th.control;
            COLORREF bedge = th.border;
            COLORREF bfg = th.text;
            if (!enabled) {
                bfill = th.control;
                bedge = th.border;
                bfg = style_disabled(th);
            } else if (accent) {
                bfill = hover ? style_accent_hover(th) : th.accent;
                bedge = bfill;
                bfg = th.on_accent;
            } else if (hover) {
                bfill = th.hover;
            }
            c.boxed(r.left, r.top, r.right, r.bottom, us(4, dpi), bfill, bedge);
            c.text(fonts.button, label, inset_rect(r, us(6, dpi), 0),
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, bfg);
        };
        paint_button(l.btn_end, L"End process", false, state.can_end, hover_hit == UHit_EndProcess);
        paint_button(l.btn_unlock, L"Unlock", false, state.can_unlock, hover_hit == UHit_Unlock);
        paint_button(l.btn_unlock_all, L"Unlock all", false, state.can_unlock_all, hover_hit == UHit_UnlockAll);
        paint_button(l.btn_apply, unlocker_apply_label(state.action), true, state.can_apply,
                     hover_hit == UHit_Apply);
    }
}

// ------------------------------------------------------------- session logic

void UnlockerSession::notify_changed()
{
    if (on_changed)
        on_changed();
}

int UnlockerSession::max_scroll() const
{
    return std::max(0, view.content_h - view.visible_h);
}

void UnlockerSession::clamp_scroll()
{
    view.scroll = std::max(0, std::min(view.scroll, max_scroll()));
}

void UnlockerSession::recompute()
{
    if (row_h > 0)
        view.content_h = static_cast<int>(view.entries.size()) * row_h;
    if (visible_h > 0)
        view.visible_h = visible_h;
    clamp_scroll();
    unlocker_compute_flags(view);
}

void UnlockerSession::sync_metrics(int row_h_px, int visible_h_px)
{
    if (row_h_px > 0)
        row_h = row_h_px;
    if (visible_h_px > 0)
        visible_h = visible_h_px;
    recompute();
}

const core::FileLockEntry* UnlockerSession::selected_entry() const
{
    return unlocker_selected_entry(view);
}

void UnlockerSession::reset_for_scan(const std::wstring& raw_path, bool preserve_error)
{
    reset_for_scan_paths(std::vector<std::wstring>{ raw_path }, preserve_error);
}

void UnlockerSession::reset_for_scan_paths(const std::vector<std::wstring>& raw_paths, bool preserve_error)
{
    const std::vector<std::wstring> paths = normalize_display_paths(raw_paths);
    view.paths = paths;
    if (!paths.empty())
        view.path = paths.front();
    else
        view.path = raw_paths.empty() ? std::wstring() : trim_copy(raw_paths.front());
    if (!preserve_error)
        view.error.clear();
    view.status = paths.size() > 1 ? (L"Searching " + std::to_wstring(paths.size()) + L" paths\u2026")
                                   : L"Searching for processes using this path\u2026";
    view.busy = true;
    view.locked = false;
    view.selected = -1;
    view.scroll = 0;
    view.entries.clear();
    view.truncated = false;
    view.needs_admin_hint = false;
    done = false;
    recompute();
    notify_changed();
}

void UnlockerSession::apply_scan_data(bool ok, bool cancelled, const std::wstring& error,
                                      const std::wstring& display_path,
                                      const std::vector<core::FileLockEntry>& entries, bool truncated,
                                      bool needs_admin_hint, bool preserve_error)
{
    view.busy = false;
    if (!preserve_error)
        view.error.clear();
    if (cancelled) {
        view.status = L"Search cancelled.";
        recompute();
        notify_changed();
        return;
    }
    if (!error.empty()) {
        view.error = error;
        view.entries.clear();
        view.selected = -1;
        view.scroll = 0;
        view.status.clear();
        recompute();
        notify_changed();
        return;
    }
    if (!ok && error.empty()) {
        view.error = L"Could not search this path.";
        view.entries.clear();
        view.selected = -1;
        view.scroll = 0;
        view.status.clear();
        recompute();
        notify_changed();
        return;
    }
    const std::wstring shown = core::file_lock_display_path(display_path);
    if (!shown.empty()) {
        view.path = shown;
        if (view.paths.size() <= 1)
            view.paths = std::vector<std::wstring>{ shown };
    }
    view.entries = entries;
    view.selected = entries.empty() ? -1 : 0;
    view.scroll = 0;
    view.truncated = truncated;
    view.needs_admin_hint = needs_admin_hint;
    view.status = core::file_lock_unlocker_status(entries.size(), view.paths.size(), truncated, needs_admin_hint);
    recompute();
    notify_changed();
}

void UnlockerSession::apply_scan(const FileLockScanResult& result, bool preserve_error)
{
    apply_scan_data(result.ok, result.cancelled, result.error, result.display_path, result.entries, result.truncated,
                    result.needs_admin_hint, preserve_error);
}

void UnlockerSession::apply_scan_results(const std::vector<FileLockScanResult>& results, bool preserve_error)
{
    if (results.size() == 1) {
        apply_scan(results.front(), preserve_error);
        return;
    }
    view.busy = false;
    if (!preserve_error)
        view.error.clear();
    size_t cancelled_count = 0;
    std::wstring first_error;
    bool truncated = false;
    bool needs_admin = false;
    for (const FileLockScanResult& r : results) {
        if (r.cancelled)
            ++cancelled_count;
        if (!r.cancelled && (!r.ok || !r.error.empty()) && first_error.empty())
            first_error = r.error.empty() ? std::wstring(L"Could not search a path.") : r.error;
        truncated = truncated || r.truncated;
        needs_admin = needs_admin || r.needs_admin_hint;
    }
    if (!results.empty() && cancelled_count == results.size()) {
        view.entries.clear();
        view.selected = -1;
        view.scroll = 0;
        view.status = L"Search cancelled.";
        recompute();
        notify_changed();
        return;
    }
    std::vector<core::FileLockEntry> merged = merge_path_results(results);
    if (merged.empty() && !first_error.empty()) {
        view.error = first_error;
        view.entries.clear();
        view.selected = -1;
        view.scroll = 0;
        view.status.clear();
        recompute();
        notify_changed();
        return;
    }
    view.entries = std::move(merged);
    view.selected = view.entries.empty() ? -1 : 0;
    view.scroll = 0;
    view.truncated = truncated;
    view.needs_admin_hint = needs_admin;
    if (!view.paths.empty())
        view.path = view.paths.front();
    view.status = core::file_lock_unlocker_status(view.entries.size(), view.paths.size(), truncated, needs_admin);
    recompute();
    notify_changed();
}

void UnlockerSession::select_row(int row, bool ensure_visible)
{
    if (row < 0 || row >= static_cast<int>(view.entries.size()))
        view.selected = -1;
    else
        view.selected = row;
    if (ensure_visible && view.selected >= 0 && row_h > 0 && visible_h > 0) {
        const int top = view.selected * row_h;
        const int bottom = top + row_h;
        if (top < view.scroll)
            view.scroll = top;
        else if (bottom > view.scroll + visible_h)
            view.scroll = bottom - visible_h;
    }
    clamp_scroll();
    recompute();
    notify_changed();
}

void UnlockerSession::move_selection(int delta)
{
    if (view.entries.empty())
        return;
    const int count = static_cast<int>(view.entries.size());
    int next = view.selected < 0 ? (delta >= 0 ? 0 : count - 1) : view.selected + delta;
    next = std::max(0, std::min(count - 1, next));
    select_row(next, true);
}

void UnlockerSession::set_action(UnlockerAction action)
{
    if (view.busy || view.locked)
        return;
    if (view.paths.size() > 1 && (action == UnlockerAction::Rename || action == UnlockerAction::Move))
        return;
    view.action = action;
    recompute();
    notify_changed();
}

void UnlockerSession::set_scroll(int value)
{
    const int next = std::max(0, std::min(value, max_scroll()));
    if (next == view.scroll)
        return;
    view.scroll = next;
    notify_changed();
}

void UnlockerSession::scroll_by_pixels(int delta_px)
{
    set_scroll(view.scroll + delta_px);
}

bool UnlockerSession::unlock_selected(HWND owner, const Theme& theme, int dpi)
{
    if (view.busy || view.locked)
        return false;
    const core::FileLockEntry* sel = selected_entry();
    if (!sel) {
        view.error.clear();
        view.status = L"Select a process to unlock.";
        notify_changed();
        return false;
    }
    if (!sel->can_close) {
        view.error.clear();
        view.status = sel->close_hint.empty() ? L"Unlock is not available for this result." : sel->close_hint;
        notify_changed();
        return false;
    }
    if (entry_protected(*sel)) {
        view.error.clear();
        view.status = L"Protected system process: the handle cannot be closed here.";
        notify_changed();
        return false;
    }
    const std::wstring name = entry_label(*sel);
    const uint32_t pid = sel->pid;
    const uint64_t handle_value = sel->handle_value;
    const std::wstring handle_type = sel->handle_type;
    const std::wstring message = L"Close the file handle in \u201C" + name + L"\u201D (PID " +
                                 std::to_wstring(pid) +
                                 L")?\n\nClosing a handle held by another process can make that app crash or lose "
                                 L"unsaved data. Save your work first.";
    const int r = dialog_message(owner, theme, dpi, L"Unlock", message, { L"Unlock", L"Cancel" }, 0, -1);
    if (r != 0)
        return false;
    view.error.clear();
    const ActionResult res = close_handle_call(pid, handle_value, handle_type);
    if (res.ok) {
        for (core::FileLockEntry& e : view.entries) {
            if (e.pid == pid) {
                e.can_close = false;
                e.handle_value = 0;
                e.close_hint = L"Handle was closed in this window; scan again to refresh.";
            }
        }
        view.status = L"Closed handle in " + name + L".";
        recompute();
        notify_changed();
        return true;
    }
    view.error = res.message.empty() ? L"Could not close the handle." : res.message;
    view.status.clear();
    recompute();
    notify_changed();
    return false;
}

bool UnlockerSession::unlock_all(HWND owner, const Theme& theme, int dpi)
{
    if (view.busy || view.locked)
        return false;
    int closable = 0;
    for (const core::FileLockEntry& e : view.entries) {
        if (e.can_close && !entry_protected(e))
            ++closable;
    }
    if (closable == 0) {
        view.error.clear();
        view.status = L"No closable handles to release.";
        notify_changed();
        return false;
    }
    const std::wstring message =
        L"Close " + std::to_wstring(closable) + (closable == 1 ? L" closable handle?" : L" closable handles?") +
        L"\n\nClosing a handle held by another process can make that app crash or lose unsaved data. Save your work "
        L"first.";
    const int r = dialog_message(owner, theme, dpi, L"Unlock all", message, { L"Unlock all", L"Cancel" }, 0, -1);
    if (r != 0)
        return false;
    view.error.clear();
    int closed = 0, failed = 0;
    std::wstring first_error;
    close_entry_handles(*this, closed, failed, first_error);
    if (closed > 0 && failed == 0) {
        view.status = L"Closed " + std::to_wstring(closed) + (closed == 1 ? L" handle." : L" handles.");
    } else {
        view.status = L"Closed " + std::to_wstring(closed) + (closed == 1 ? L" handle" : L" handles") + L"; " +
                      std::to_wstring(failed) + L" failed.";
        view.error = first_error.empty() ? L"Could not close the handles." : first_error;
    }
    recompute();
    notify_changed();
    return closed > 0;
}

bool UnlockerSession::end_selected(HWND owner, const Theme& theme, int dpi)
{
    if (view.busy || view.locked)
        return false;
    const core::FileLockEntry* sel = selected_entry();
    if (!sel) {
        view.error.clear();
        view.status = L"Select a process to end.";
        notify_changed();
        return false;
    }
    if (entry_protected(*sel)) {
        view.error.clear();
        view.status = L"Protected system process: it cannot be ended here.";
        notify_changed();
        return false;
    }
    const uint32_t pid = sel->pid;
    const std::wstring name = entry_label(*sel);
    const std::wstring message = L"End \u201C" + name + L"\u201D (PID " + std::to_wstring(pid) +
                                 L")?\n\nUnsaved work in that process will be lost.";
    const int r = dialog_message(owner, theme, dpi, L"End process", message, { L"End process", L"Cancel" }, 0, -1);
    if (r != 0)
        return false;
    view.error.clear();
    const ActionResult res = action_terminate(pid, false, 0);
    if (res.ok) {
        view.status = res.message.empty() ? (L"Ended " + name + L" (PID " + std::to_wstring(pid) + L").") : res.message;
        recompute();
        notify_changed();
        return true;
    }
    view.error = res.message.empty() ? L"Could not end the process." : res.message;
    view.status.clear();
    recompute();
    notify_changed();
    return false;
}

int UnlockerSession::end_all_locking(HWND owner, const Theme& theme, int dpi)
{
    if (view.busy || view.locked)
        return 0;
    std::vector<uint32_t> pids;
    for (const core::FileLockEntry& e : view.entries) {
        if (entry_protected(e))
            continue;
        if (std::find(pids.begin(), pids.end(), e.pid) == pids.end())
            pids.push_back(e.pid);
    }
    if (pids.empty()) {
        view.error.clear();
        view.status = L"No locking processes to end.";
        notify_changed();
        return 0;
    }
    const std::wstring message = L"End " + std::to_wstring(pids.size()) +
                                 (pids.size() == 1 ? L" locking process?" : L" locking processes?") +
                                 L"\n\nUnsaved work in those processes will be lost.";
    const int r = dialog_message(owner, theme, dpi, L"End locking processes", message, { L"End processes", L"Cancel" },
                                 0, -1);
    if (r != 0)
        return 0;
    view.error.clear();
    int ended = 0, failed = 0;
    std::wstring first_error;
    for (uint32_t pid : pids) {
        const ActionResult res = action_terminate(pid, false, 0);
        if (res.ok) {
            ++ended;
        } else {
            ++failed;
            if (first_error.empty())
                first_error = res.message.empty() ? L"Could not end a process." : res.message;
        }
    }
    if (ended > 0 && failed == 0) {
        view.status = L"Ended " + std::to_wstring(ended) + (ended == 1 ? L" locking process." : L" locking processes.");
        done = true;
        recompute();
        notify_changed();
        if (on_done)
            on_done();
        return ended;
    }
    if (ended > 0) {
        view.status = L"Ended " + std::to_wstring(ended) + L" of " + std::to_wstring(pids.size()) +
                      L" locking processes.";
        view.error = first_error.empty() ? L"Some locking processes could not be ended." : first_error;
    } else {
        view.status = L"Ended 0 locking processes.";
        view.error = first_error.empty() ? L"Could not end the locking processes." : first_error;
    }
    recompute();
    notify_changed();
    return ended;
}

bool UnlockerSession::apply_action(HWND owner, const Theme& theme, const UiFonts&, int dpi)
{
    if (view.busy || view.locked)
        return false;
    if (view.action == UnlockerAction::None) {
        view.error.clear();
        view.status = L"Choose an action first.";
        notify_changed();
        return false;
    }
    const bool multi = view.paths.size() > 1;
    if (multi && view.action != UnlockerAction::Delete) {
        view.error = L"Rename and Move are only available for a single item.";
        view.status.clear();
        notify_changed();
        return false;
    }
    if (view.path.empty()) {
        view.error = L"No path selected.";
        view.status.clear();
        notify_changed();
        return false;
    }
    if (action_is_dev_blocked()) {
        view.error = L"Blocked in DEV sandbox";
        view.status.clear();
        notify_changed();
        return false;
    }
    const std::vector<std::wstring> targets = view.paths.empty()
                                                  ? std::vector<std::wstring>{ view.path }
                                                  : view.paths;
    const std::wstring path = targets.front();
    const std::wstring base = base_name_of(path);
    std::wstring rename_to;
    std::wstring move_dest;

    if (view.action == UnlockerAction::Delete) {
        std::wstring message;
        std::wstring title = L"Delete file";
        if (multi) {
            message = L"Delete " + std::to_wstring(targets.size()) +
                      L" items? They will be moved to the Recycle Bin; locking handles will be released first.";
            title = L"Delete items";
        } else {
            message = L"Delete " + base +
                      L"? It will be moved to the Recycle Bin; locking handles will be released first.";
        }
        const int r = dialog_message(owner, theme, dpi, title, message, { L"Delete", L"Cancel" }, 0, -1);
        if (r != 0)
            return false;
    } else if (view.action == UnlockerAction::Rename) {
        std::wstring out;
        if (!dialog_prompt(owner, theme, dpi, L"Rename", L"New name", base, out))
            return false;
        out = trim_copy(out);
        if (!valid_new_name(out)) {
            view.error = L"Enter a valid file name without path separators.";
            view.status.clear();
            notify_changed();
            return false;
        }
        if (name_same(out, base))
            return false;
        rename_to = out;
    } else if (view.action == UnlockerAction::Move) {
        const std::wstring dest = trim_copy(pick_folder_call(owner));
        if (dest.empty())
            return false;
        move_dest = dest;
    }

    view.error.clear();
    view.locked = true;
    recompute();
    notify_changed();

    int closed = 0, failed = 0;
    std::wstring first_close_error;
    close_entry_handles(*this, closed, failed, first_close_error);

    ActionResult op;
    if (multi) {
        int deleted = 0;
        int failed_delete = 0;
        std::wstring first_error;
        for (const std::wstring& target : targets) {
            ActionResult res = file_delete_call(target);
            if (res.ok) {
                ++deleted;
            } else {
                ++failed_delete;
                if (first_error.empty() && !res.message.empty())
                    first_error = res.message;
            }
        }
        view.locked = false;
        if (failed_delete == 0 && deleted == static_cast<int>(targets.size())) {
            view.status = L"Deleted " + std::to_wstring(deleted) + L" items to the Recycle Bin.";
            recompute();
            notify_changed();
            done = true;
            if (on_done)
                on_done();
            return true;
        }
        view.status.clear();
        view.error = first_error.empty() ? L"The action could not be completed." : first_error;
        if (failed_delete > 1)
            view.error += L" (" + std::to_wstring(failed_delete) + L" items failed.)";
        if (failed > 0 && !first_close_error.empty()) {
            view.error += L" (" + std::to_wstring(failed) + L" handle(s) could not be released: " +
                          first_close_error + L")";
        }
        recompute();
        notify_changed();
        if (on_rescan)
            on_rescan();
        return false;
    }

    if (view.action == UnlockerAction::Delete)
        op = file_delete_call(path);
    else if (view.action == UnlockerAction::Rename)
        op = file_rename_call(path, rename_to);
    else
        op = file_move_call(path, move_dest);

    if (op.ok) {
        view.locked = false;
        if (view.action == UnlockerAction::Delete)
            view.status = L"Deleted " + base + L" to the Recycle Bin.";
        else if (view.action == UnlockerAction::Rename)
            view.status = L"Renamed " + base + L" to " + rename_to + L".";
        else
            view.status = L"Moved " + base + L" to " + move_dest + L".";
        recompute();
        notify_changed();
        done = true;
        if (on_done)
            on_done();
        return true;
    }

    view.locked = false;
    view.status.clear();
    view.error = op.message.empty() ? L"The action could not be completed." : op.message;
    if (failed > 0 && !first_close_error.empty()) {
        view.error += L" (" + std::to_wstring(failed) + L" handle(s) could not be released: " + first_close_error +
                      L")";
    }
    recompute();
    notify_changed();
    if (on_rescan)
        on_rescan();
    return false;
}

void UnlockerSession::run_auto_after_scan(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi)
{
    const std::wstring mode = lower_ascii(trim_copy(action_arg));
    if (mode == L"delete") {
        view.action = UnlockerAction::Delete;
        recompute();
        notify_changed();
        apply_action(owner, theme, fonts, dpi);
    } else if (mode == L"kill") {
        end_all_locking(owner, theme, dpi);
    }
}

// --------------------------------------------------------------- real window

namespace {

constexpr UINT kUnlockerMsgScan = WM_APP + 61;

void adjust_window_rect_dpi(RECT* r, DWORD style, DWORD ex_style, bool menu, int dpi)
{
    using AdjustForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static AdjustForDpiFn fn = []() -> AdjustForDpiFn {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (!user32)
            return nullptr;
        return reinterpret_cast<AdjustForDpiFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "AdjustWindowRectExForDpi")));
    }();
    if (fn && dpi > 0 && fn(r, style, menu ? TRUE : FALSE, ex_style, static_cast<UINT>(dpi)))
        return;
    AdjustWindowRectEx(r, style, menu ? TRUE : FALSE, ex_style);
}

std::wstring unlocker_window_title()
{
    return ltm_dev_mode() ? std::wstring(L"LightTaskMgr Unlocker (DEV)") : std::wstring(L"LightTaskMgr Unlocker");
}

struct UnlockerScanJob {
    std::mutex mutex;
    std::vector<FileLockScanResult> results;
    std::atomic<bool> cancel{ false };
    std::atomic<bool> finished{ false };
    uint64_t seq = 0;
};

struct UnlockerWin {
    UnlockerSession session;
    UnlockerLayout layout;
    Theme theme;
    UiFonts fonts;
    HICON icon = nullptr;
    int dpi = 96;
    HWND hwnd = nullptr;
    int hover = UHit_None;
    bool done = false;
    bool mouse_tracking = false;
    bool drag_scroll = false;
    int drag_offset = 0;
    std::vector<std::wstring> initial_paths;
    std::shared_ptr<UnlockerScanJob> job;
    std::thread scan_thread;
    uint64_t scan_seq = 0;
    bool scan_preserve_error = false;
};

void unlocker_sync_layout(UnlockerWin& w)
{
    if (!w.hwnd)
        return;
    RECT rc{};
    GetClientRect(w.hwnd, &rc);
    const int cw = rc.right - rc.left;
    const int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0)
        return;
    w.layout = unlocker_layout(w.dpi, cw, ch);
    w.session.sync_metrics(w.layout.row_h, w.layout.list_area.bottom - w.layout.list_area.top);
}

void unlocker_cancel_scan(UnlockerWin& w)
{
    if (w.job)
        w.job->cancel.store(true);
    // Never block the UI thread on a worker that may still be inside a
    // slow handle scan: detach it; the job is shared_ptr-owned so no state
    // of the window is touched after it leaves the stack.
    if (w.scan_thread.joinable())
        w.scan_thread.detach();
    w.job.reset();
}

void unlocker_start_scan(UnlockerWin& w, bool preserve_error)
{
    if (!w.hwnd)
        return;
    unlocker_cancel_scan(w);
    std::vector<std::wstring> raw = w.session.view.paths;
    if (raw.empty())
        raw = w.initial_paths;
    w.scan_preserve_error = preserve_error;
    w.session.reset_for_scan_paths(raw, preserve_error);
    unlocker_sync_layout(w);
    const uint64_t seq = ++w.scan_seq;
    const std::vector<std::wstring> paths = w.session.view.paths;
    auto job = std::make_shared<UnlockerScanJob>();
    job->seq = seq;
    w.job = job;
    const HWND hwnd = w.hwnd;
    w.scan_thread = std::thread([job, hwnd, paths]() {
        std::vector<FileLockScanResult> results;
        results.reserve(paths.size());
        for (const std::wstring& path : paths) {
            if (job->cancel.load())
                break;
            FileLockScanResult res;
#ifdef LIGHTTASKMGR_HARNESS
            res = harness_file_lock_scan(path);
#else
            res = file_lock_scan(path, &job->cancel);
#endif
            const bool stop = res.cancelled || job->cancel.load();
            results.push_back(std::move(res));
            if (stop)
                break;
        }
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->results = std::move(results);
            job->finished.store(true);
        }
        if (hwnd)
            PostMessageW(hwnd, kUnlockerMsgScan, 0, 0);
    });
}

void unlocker_open_action_menu(UnlockerWin& w)
{
    if (!w.hwnd)
        return;
    POINT sp{ w.layout.dropdown.left, w.layout.dropdown.bottom };
    ClientToScreen(w.hwnd, &sp);
    const bool multi = w.session.view.paths.size() > 1;
    const std::vector<ThemedMenuSpec> specs = {
        ThemedMenuSpec(L"No action", 1, false, w.session.view.action == UnlockerAction::None),
        ThemedMenuSpec(L"Delete", 2, false, w.session.view.action == UnlockerAction::Delete),
        ThemedMenuSpec(L"Rename\u2026", 3, false, w.session.view.action == UnlockerAction::Rename, !multi),
        ThemedMenuSpec(L"Move\u2026", 4, false, w.session.view.action == UnlockerAction::Move, !multi),
    };
    const int cmd = show_themed_menu(w.hwnd, w.theme, w.fonts, w.dpi, sp, specs);
    switch (cmd) {
    case 1: w.session.set_action(UnlockerAction::None); break;
    case 2: w.session.set_action(UnlockerAction::Delete); break;
    case 3: w.session.set_action(UnlockerAction::Rename); break;
    case 4: w.session.set_action(UnlockerAction::Move); break;
    default: break;
    }
}

int unlocker_current_hit(const UnlockerWin& w, POINT pt)
{
    return unlocker_hit(w.layout, pt, w.session.view.scroll, static_cast<int>(w.session.view.entries.size()));
}

void unlocker_drag_scroll_to(UnlockerWin& w, POINT pt)
{
    const int max_off = w.session.max_scroll();
    if (max_off <= 0)
        return;
    const int track_h = static_cast<int>(w.layout.track.bottom - w.layout.track.top);
    const RECT thumb0 = scrollbar_thumb_rect(w.layout.track, w.session.view.content_h, w.session.view.visible_h, 0);
    const int thumb_h = static_cast<int>(thumb0.bottom - thumb0.top);
    const int usable = track_h - thumb_h;
    if (usable <= 0) {
        w.session.set_scroll(0);
        return;
    }
    const int y = pt.y - w.drag_offset - static_cast<int>(w.layout.track.top);
    int off = static_cast<int>((static_cast<long long>(y) * max_off + usable / 2) / usable);
    off = std::max(0, std::min(max_off, off));
    w.session.set_scroll(off);
}

LRESULT CALLBACK unlocker_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    UnlockerWin* st = reinterpret_cast<UnlockerWin*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = static_cast<UnlockerWin*>(cs->lpCreateParams);
        if (st)
            st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        unlocker_sync_layout(*st);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        if (mmi) {
            RECT r{ 0, 0, us(kUnlockerMinWidthLogical, st->dpi), us(kUnlockerMinHeightLogical, st->dpi) };
            adjust_window_rect_dpi(&r, WS_OVERLAPPEDWINDOW, 0, false, st->dpi);
            mmi->ptMinTrackSize.x = r.right - r.left;
            mmi->ptMinTrackSize.y = r.bottom - r.top;
        }
        return 0;
    }
    case WM_DPICHANGED: {
        const int ndpi = HIWORD(wp);
        if (ndpi > 0) {
            st->dpi = ndpi;
            st->fonts = make_ui_fonts(ndpi, 100);
        }
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        if (suggested)
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        unlocker_sync_layout(*st);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MEASUREITEM:
    case WM_DRAWITEM:
        if (themed_menu_handle_message(hwnd, msg, wp, lp, st->theme, st->fonts, st->dpi))
            return TRUE;
        break;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            const int hit = unlocker_current_hit(*st, pt);
            const bool link = hit == UHit_Dropdown || hit == UHit_EndProcess || hit == UHit_Unlock ||
                              hit == UHit_UnlockAll || hit == UHit_Apply;
            SetCursor(LoadCursorW(nullptr, link ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (!st->mouse_tracking) {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            st->mouse_tracking = true;
        }
        if (st->drag_scroll) {
            unlocker_drag_scroll_to(*st, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const int hit = unlocker_current_hit(*st, pt);
        if (hit != st->hover) {
            st->hover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        st->mouse_tracking = false;
        if (st->hover != UHit_None) {
            st->hover = UHit_None;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        const int hit = unlocker_current_hit(*st, pt);
        if (hit == UHit_Dropdown) {
            if (st->session.view.can_dropdown)
                unlocker_open_action_menu(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit == UHit_EndProcess) {
            if (st->session.view.can_end)
                st->session.end_selected(hwnd, st->theme, st->dpi);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit == UHit_Unlock) {
            if (st->session.view.can_unlock)
                st->session.unlock_selected(hwnd, st->theme, st->dpi);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit == UHit_UnlockAll) {
            if (st->session.view.can_unlock_all)
                st->session.unlock_all(hwnd, st->theme, st->dpi);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit == UHit_Apply) {
            if (st->session.view.can_apply)
                st->session.apply_action(hwnd, st->theme, st->fonts, st->dpi);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit >= UHit_RowBase) {
            st->session.select_row(hit - UHit_RowBase);
            return 0;
        }
        if (hit == UHit_Track) {
            if (st->session.view.content_h > st->session.view.visible_h) {
                const RECT thumb = scrollbar_thumb_rect(st->layout.track, st->session.view.content_h,
                                                        st->session.view.visible_h, st->session.view.scroll);
                if (rect_contains(thumb, pt)) {
                    st->drag_offset = pt.y - thumb.top;
                } else {
                    st->session.set_scroll(scrollbar_offset_from_point(
                        st->layout.track, pt, st->session.view.content_h, st->session.view.visible_h,
                        st->session.view.scroll));
                    const RECT nt = scrollbar_thumb_rect(st->layout.track, st->session.view.content_h,
                                                         st->session.view.visible_h, st->session.view.scroll);
                    st->drag_offset = pt.y - nt.top;
                }
                st->drag_scroll = true;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (st->drag_scroll) {
            st->drag_scroll = false;
            if (GetCapture() == hwnd)
                ReleaseCapture();
        }
        return 0;
    case WM_LBUTTONDBLCLK: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        const int hit = unlocker_current_hit(*st, pt);
        if (hit >= UHit_RowBase) {
            const int row = hit - UHit_RowBase;
            st->session.select_row(row);
            const core::FileLockEntry* e = st->session.selected_entry();
            if (e && st->session.on_open_in_taskmgr) {
                const uint32_t pid = e->pid;
                const std::wstring path = e->path;
                st->session.on_open_in_taskmgr(pid, path);
                st->done = true;
                DestroyWindow(hwnd);
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        if (rect_contains(st->layout.card, pt)) {
            const int lines = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            if (lines != 0)
                st->session.scroll_by_pixels(-lines * st->layout.row_h * 3);
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (wp == VK_ESCAPE) {
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (wp == VK_DOWN || wp == VK_UP) {
            st->session.move_selection(wp == VK_DOWN ? 1 : -1);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_RETURN) {
            if (st->session.view.can_apply)
                st->session.apply_action(hwnd, st->theme, st->fonts, st->dpi);
            else if (st->session.view.can_unlock)
                st->session.unlock_selected(hwnd, st->theme, st->dpi);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        return 0;
    }
    case kUnlockerMsgScan: {
        auto job = st->job;
        if (!job || job->seq != st->scan_seq || !job->finished.load())
            return 0;
        std::vector<FileLockScanResult> results;
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            results = std::move(job->results);
        }
        if (st->scan_thread.joinable())
            st->scan_thread.join();
        st->job.reset();
        const bool preserve = st->scan_preserve_error;
        st->session.apply_scan_results(results, preserve);
        unlocker_sync_layout(*st);
        if (st->session.auto_pending) {
            st->session.auto_pending = false;
            st->session.run_auto_after_scan(hwnd, st->theme, st->fonts, st->dpi);
        }
        if (!st->done)
            InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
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
                unlocker_paint(c, st->theme, st->fonts, st->icon, st->dpi, st->session.view, st->layout, st->hover,
                               st->session.view.selected);
                c.end(0, 0);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        st->done = true;
        unlocker_cancel_scan(*st);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        st->done = true;
        unlocker_cancel_scan(*st);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

#ifdef LIGHTTASKMGR_HARNESS
int g_harness_unlocker_window_calls = 0;
#endif

int show_unlocker_window(HINSTANCE instance, HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                         HICON icon, const std::vector<std::wstring>& paths, const std::wstring& action_arg,
                         std::function<void(uint32_t pid, const std::wstring& path)> open_in_taskmgr)
{
#ifdef LIGHTTASKMGR_HARNESS
    (void)instance;
    (void)owner;
    (void)theme;
    (void)fonts;
    (void)dpi;
    (void)icon;
    (void)paths;
    (void)action_arg;
    (void)open_in_taskmgr;
    ++g_harness_unlocker_window_calls;
    return 0;
#else
    if (!instance)
        instance = GetModuleHandleW(nullptr);
    static bool registered = false;
    const wchar_t* cls = ltm_runtime_window_class(L"LightTaskMgrUnlocker");
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = unlocker_proc;
        wc.hInstance = instance;
        wc.hIcon = icon;
        wc.hIconSm = icon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (RegisterClassExW(&wc))
            registered = true;
    }
    if (!registered)
        return 1;

    UnlockerWin st;
    st.theme = theme;
    st.fonts = fonts;
    st.icon = icon;
    st.dpi = dpi > 0 ? dpi : 96;
    st.initial_paths = paths;
    st.session.action_arg = action_arg;
    st.session.auto_pending = !action_arg.empty();
    st.session.on_changed = [&st]() {
        if (st.hwnd)
            InvalidateRect(st.hwnd, nullptr, FALSE);
    };
    st.session.on_done = [&st]() { st.done = true; };
    st.session.on_rescan = [&st]() { unlocker_start_scan(st, true); };
    st.session.on_open_in_taskmgr = open_in_taskmgr;

    const int cw = us(kUnlockerWidthLogical, st.dpi);
    const int ch = us(kUnlockerHeightLogical, st.dpi);
    RECT outer{ 0, 0, cw, ch };
    adjust_window_rect_dpi(&outer, WS_OVERLAPPEDWINDOW, 0, false, st.dpi);
    int w = outer.right - outer.left;
    int h = outer.bottom - outer.top;

    POINT anchor{};
    if (owner && IsWindow(owner)) {
        RECT orc{};
        GetWindowRect(owner, &orc);
        anchor.x = (orc.left + orc.right) / 2;
        anchor.y = (orc.top + orc.bottom) / 2;
    } else {
        GetCursorPos(&anchor);
    }
    HMONITOR mon = owner && IsWindow(owner) ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
                                            : MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{};
    if (mon && GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        if (work.right <= work.left || work.bottom <= work.top)
            work = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    if (w > work.right - work.left)
        w = work.right - work.left;
    if (h > work.bottom - work.top)
        h = work.bottom - work.top;
    int x = anchor.x - w / 2;
    int y = anchor.y - h / 2;
    x = std::max(static_cast<int>(work.left), std::min(x, static_cast<int>(work.right) - w));
    y = std::max(static_cast<int>(work.top), std::min(y, static_cast<int>(work.bottom) - h));

    const std::wstring title = unlocker_window_title();
    HWND hwnd = CreateWindowExW(0, cls, title.c_str(), WS_OVERLAPPEDWINDOW, x, y, w, h, owner, nullptr, instance, &st);
    if (!hwnd)
        return 1;
    st.hwnd = hwnd;
    apply_window_theme(hwnd, st.theme);
    unlocker_sync_layout(st);
    ShowWindow(hwnd, SW_SHOW);
    // The shell launch handoff or a background process often lacks the
    // foreground lock: use the same robust bring-to-front fallback as the
    // main window so the compact window never appears behind other windows.
    HWND fg = GetForegroundWindow();
    const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD self_tid = GetCurrentThreadId();
    const bool fg_attached = fg_tid && fg_tid != self_tid &&
                             AttachThreadInput(self_tid, fg_tid, TRUE) != FALSE;
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);
    if (fg_attached)
        AttachThreadInput(self_tid, fg_tid, FALSE);
    if (GetForegroundWindow() != hwnd) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd);
    }
    if (GetForegroundWindow() != hwnd)
        SwitchToThisWindow(hwnd, TRUE);
    SetFocus(hwnd);
    UpdateWindow(hwnd);
    unlocker_start_scan(st, false);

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
    unlocker_cancel_scan(st);
    if (GetCapture() == hwnd)
        ReleaseCapture();
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    return 0;
#endif
}

int unlocker_run_standalone(HINSTANCE instance, const std::vector<std::wstring>& paths,
                            const std::wstring& action_arg)
{
#ifdef LIGHTTASKMGR_HARNESS
    (void)instance;
    (void)paths;
    (void)action_arg;
    return 0;
#else
    if (!instance)
        instance = GetModuleHandleW(nullptr);
    Theme theme = load_theme(0);
    int dpi = 96;
    HDC screen = GetDC(nullptr);
    if (screen) {
        dpi = GetDeviceCaps(screen, LOGPIXELSX);
        ReleaseDC(nullptr, screen);
    }
    if (dpi < 96)
        dpi = 96;
    UiFonts fonts = make_ui_fonts(dpi, 100);
    HICON icon = create_themed_app_icon(theme, us(28, dpi));
    const int rc = show_unlocker_window(instance, nullptr, theme, fonts, dpi, icon, paths, action_arg, nullptr);
    if (icon)
        DestroyIcon(icon);
    return rc;
#endif
}
