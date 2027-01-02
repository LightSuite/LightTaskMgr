#include "main_window.h"

#include <algorithm>
#include <cwctype>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../core/file_lock.h"
#include "../platform/file_lock.h"
#include "../platform/process_actions.h"
#include "../platform/util.h"
#include "file_dialog.h"
#include "themed_menu.h"

#ifdef LIGHTTASKMGR_HARNESS
FileLockScanResult harness_file_lock_scan(const std::wstring& path);
ActionResult harness_file_lock_close(uint32_t pid, uint64_t handle_value, const std::wstring& handle_type);
int harness_finder_menu_choice();
std::vector<std::wstring> harness_finder_pick(int folders);
#endif

namespace {

constexpr int finder_kPad = 14;
constexpr int finder_kGap = 12;
constexpr int finder_kRowH = 34;
constexpr int finder_kHeaderH = 28;
constexpr int finder_kGroupH = 30;
constexpr int finder_kBtnH = 30;

// "Add file or folder…" button opens this themed flyout (files vs folders need
// separate native pickers: FOS_PICKFOLDERS only lists folders).
std::vector<ThemedMenuSpec> finder_add_menu_specs()
{
    return { ThemedMenuSpec(L"Add file\u2026", 1), ThemedMenuSpec(L"Add folder\u2026", 2) };
}

struct FinderDisplayRow {
    int y = 0; // content-relative top
    int h = 0;
    int entry = -1; // index into FinderViewState::entries (-1 for group header)
    int group = -1; // index into FinderViewState::paths (-1 for flat file result)
    bool header = false;
};

// Shared row model for paint, scroll extent and hit-testing. Single-path
// results stay flat (unchanged); picker batches add one header per path with
// "No processes are locking this path." / error / count on the right.
void finder_build_rows(const FinderViewState& st, int row_h, int group_h, std::vector<FinderDisplayRow>& rows,
                       int& content_h)
{
    rows.clear();
    int y = 0;
    if (!st.multi) {
        rows.reserve(st.entries.size());
        for (size_t i = 0; i < st.entries.size(); ++i) {
            rows.push_back(FinderDisplayRow{ y, row_h, static_cast<int>(i), -1, false });
            y += row_h;
        }
        content_h = y;
        return;
    }
    for (size_t g = 0; g < st.paths.size(); ++g) {
        const FinderPathState& ps = st.paths[g];
        rows.push_back(FinderDisplayRow{ y, group_h, -1, static_cast<int>(g), true });
        y += group_h;
        for (size_t i = 0; i < st.entries.size(); ++i) {
            const core::FileLockEntry& e = st.entries[i];
            const bool match = !e.matched_path.empty() ? core::file_lock_paths_equal(e.matched_path, ps.path)
                                                       : (st.paths.size() == 1);
            if (!match)
                continue;
            rows.push_back(FinderDisplayRow{ y, row_h, static_cast<int>(i), static_cast<int>(g), false });
            y += row_h;
        }
    }
    content_h = y;
}

std::wstring finder_group_summary(const FinderPathState& g)
{
    if (!g.done)
        return g.scanning ? L"Searching\u2026" : L"Queued";
    if (g.cancelled)
        return L"Search cancelled.";
    if (!g.error.empty())
        return g.error;
    if (g.count == 0)
        return L"No processes are locking this path.";
    std::wstring out = g.count == 1 ? L"1 process" : std::to_wstring(g.count) + L" processes";
    if (g.truncated)
        out += L" (limited)";
    return out;
}

std::wstring finder_trim(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

std::wstring finder_upper_first(const std::wstring& name)
{
    if (name.empty())
        return L"?";
    wchar_t ch = name[0];
    if (ch >= L'a' && ch <= L'z')
        ch = static_cast<wchar_t>(ch - L'a' + L'A');
    return std::wstring(1, ch);
}

void finder_clamp_scroll(FinderViewState& st)
{
    const int max_off = scroll_max(st.content_h, st.visible_h);
    st.scroll = std::max(0, std::min(st.scroll, max_off));
}

void finder_drag_to(FinderViewState& st, POINT pt)
{
    const int max_off = scroll_max(st.content_h, st.visible_h);
    if (max_off <= 0)
        return;
    const int track_h = static_cast<int>(st.track.bottom - st.track.top);
    const RECT thumb0 = scrollbar_thumb_rect(st.track, st.content_h, st.visible_h, 0);
    const int thumb_h = static_cast<int>(thumb0.bottom - thumb0.top);
    const int usable = track_h - thumb_h;
    if (usable <= 0) {
        st.scroll = 0;
        return;
    }
    const int y = pt.y - st.drag_offset - static_cast<int>(st.track.top);
    int off = static_cast<int>((static_cast<long long>(y) * max_off + usable / 2) / usable);
    off = std::max(0, std::min(max_off, off));
    st.scroll = off;
}

const core::FileLockEntry* finder_selected(const FinderViewState& st)
{
    if (st.selected < 0 || st.selected >= static_cast<int>(st.entries.size()))
        return nullptr;
    return &st.entries[static_cast<size_t>(st.selected)];
}

} // namespace

void MainWindow::finder_set_path(const std::wstring& path)
{
    FinderViewState& st = finder_view_;
    st.path_edit.set(path);
    st.path_focused = true;
    st.path_edit.active = true;
}

void MainWindow::finder_start_scan()
{
    FinderViewState& st = finder_view_;
    if (st.busy)
        return;
    const std::wstring path = finder_trim(st.path_edit.text);
    if (path.empty()) {
        st.multi = false;
        st.paths.clear();
        st.queue.clear();
        st.scanning_path.clear();
        st.error = L"Enter a file or folder path to search.";
        st.searched = true;
        st.cancelled = false;
        st.entries.clear();
        st.selected = -1;
        st.needs_admin_hint = false;
        st.truncated = false;
        st.status_line = st.error;
        set_status(st.error);
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    finder_start_batch({ path }, false);
}

void MainWindow::finder_start_batch(const std::vector<std::wstring>& paths, bool grouped)
{
    FinderViewState& st = finder_view_;
    if (finder_cancel_)
        finder_cancel_->store(true);
    finder_cancel_.reset();
    ++finder_scan_seq_;
    st.multi = grouped;
    st.paths.clear();
    st.queue.clear();
    st.scanning_path.clear();
    st.entries.clear();
    st.selected = -1;
    st.scroll = 0;
    st.cancelled = false;
    st.error.clear();
    st.needs_admin_hint = false;
    st.truncated = false;
    st.searched = false;
    st.busy = true;
    st.result_path.clear();
    for (const std::wstring& p : paths) {
        FinderPathState ps;
        ps.path = core::file_lock_display_path(p);
        if (ps.path.empty())
            continue;
        st.paths.push_back(ps);
        st.queue.push_back(ps.path);
    }
    if (st.paths.empty()) {
        st.busy = false;
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    st.result_path = st.paths.front().path;
    if (st.paths.size() == 1)
        st.status_line = L"Searching for processes using this path\u2026";
    else
        st.status_line = L"Searching " + std::to_wstring(st.paths.size()) + L" paths\u2026";
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
    finder_scan_next();
}

void MainWindow::finder_scan_next()
{
    FinderViewState& st = finder_view_;
    if (!st.busy)
        return;
#ifdef LIGHTTASKMGR_HARNESS
    while (!st.queue.empty()) {
        const std::wstring path = st.queue.front();
        st.queue.erase(st.queue.begin());
        st.scanning_path = path;
        for (FinderPathState& g : st.paths)
            g.scanning = core::file_lock_paths_equal(g.path, path);
        if (st.paths.size() > 1) {
            const size_t idx = st.paths.size() - st.queue.size();
            st.status_line = L"Searching " + std::to_wstring(idx) + L" of " +
                             std::to_wstring(st.paths.size()) + L" paths\u2026";
        }
        const FileLockScanResult res = harness_file_lock_scan(path);
        finder_apply_path_result(path, res);
        if (res.cancelled)
            break;
    }
    if (!st.queue.empty()) {
        for (const std::wstring& path : st.queue) {
            for (FinderPathState& g : st.paths) {
                if (core::file_lock_paths_equal(g.path, path)) {
                    g.done = true;
                    g.cancelled = true;
                    g.scanning = false;
                }
            }
        }
        st.queue.clear();
    }
    finder_finish_batch();
#else
    while (!st.queue.empty()) {
        const std::wstring path = st.queue.front();
        st.queue.erase(st.queue.begin());
        st.scanning_path = path;
        for (FinderPathState& g : st.paths)
            g.scanning = core::file_lock_paths_equal(g.path, path);
        if (st.paths.size() > 1) {
            const size_t idx = st.paths.size() - st.queue.size();
            st.status_line = L"Searching " + std::to_wstring(idx) + L" of " +
                             std::to_wstring(st.paths.size()) + L" paths\u2026";
            if (hwnd_)
                InvalidateRect(hwnd_, nullptr, FALSE);
        }
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        finder_cancel_ = cancel;
        HWND hwnd = hwnd_;
        const uint64_t seq = finder_scan_seq_;
        std::thread([hwnd, path, cancel, seq]() {
            auto* msg = new FinderMessage();
            msg->seq = seq;
            msg->path = path;
            msg->result = file_lock_scan(path, cancel.get());
            if (!hwnd || !PostMessageW(hwnd, MainWindow::WM_APP_FINDER, 0, reinterpret_cast<LPARAM>(msg)))
                delete msg;
        }).detach();
        return;
    }
    finder_finish_batch();
#endif
}

void MainWindow::finder_cancel_scan()
{
    FinderViewState& st = finder_view_;
    if (!st.busy)
        return;
    if (finder_cancel_)
        finder_cancel_->store(true);
    for (const std::wstring& path : st.queue) {
        for (FinderPathState& g : st.paths) {
            if (!g.done && core::file_lock_paths_equal(g.path, path)) {
                g.done = true;
                g.cancelled = true;
                g.scanning = false;
            }
        }
    }
    st.queue.clear();
    st.status_line = L"Cancelling search\u2026";
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::finder_apply_path_result(const std::wstring& path, const FileLockScanResult& result)
{
    FinderViewState& st = finder_view_;
    const std::wstring shown =
        core::file_lock_display_path(result.display_path.empty() ? path : result.display_path);
    FinderPathState* group = nullptr;
    for (FinderPathState& g : st.paths) {
        if (core::file_lock_paths_equal(g.path, path) || core::file_lock_paths_equal(g.path, shown)) {
            group = &g;
            break;
        }
    }
    if (group) {
        group->done = true;
        group->scanning = false;
        group->cancelled = result.cancelled;
        group->error = result.error;
        group->needs_admin_hint = result.needs_admin_hint;
        group->truncated = result.truncated;
        group->count = result.cancelled ? 0 : static_cast<int>(result.entries.size());
    }
    if (!result.cancelled) {
        const std::wstring matched = group ? group->path : shown;
        for (const core::FileLockEntry& e : result.entries) {
            core::FileLockEntry row = e;
            row.matched_path = matched;
            st.entries.push_back(std::move(row));
        }
    }
    st.searched = true;
    st.needs_admin_hint = st.needs_admin_hint || result.needs_admin_hint;
    st.truncated = st.truncated || result.truncated;
    if (result.cancelled)
        st.cancelled = true;
    if (st.selected < 0 && !st.entries.empty())
        st.selected = 0;
}

void MainWindow::finder_finish_batch()
{
    FinderViewState& st = finder_view_;
    finder_cancel_.reset();
    st.busy = false;
    // Release large transient scan vectors once the batch completes.
    if (st.queue.capacity() > 64)
        st.queue.shrink_to_fit();
    st.queue.clear();
    st.scanning_path.clear();
    if (st.entries.capacity() > st.entries.size() * 2 + 256)
        st.entries.shrink_to_fit();
    st.searched = true;
    for (FinderPathState& g : st.paths)
        g.scanning = false;
    const size_t total = st.paths.size();
    size_t error_count = 0, cancel_count = 0;
    bool any_admin = false, any_trunc = false;
    for (const FinderPathState& g : st.paths) {
        if (g.cancelled)
            ++cancel_count;
        if (!g.error.empty())
            ++error_count;
        any_admin = any_admin || g.needs_admin_hint;
        any_trunc = any_trunc || g.truncated;
    }
    st.cancelled = cancel_count > 0;
    st.needs_admin_hint = any_admin;
    st.truncated = any_trunc;
    st.error.clear();
    if (total > 0)
        st.result_path = st.paths.front().path;
    if (total == 1) {
        const FinderPathState& g = st.paths.front();
        if (g.cancelled) {
            st.status_line = L"Search cancelled.";
            set_status(L"Locked files search cancelled.");
        } else if (!g.error.empty()) {
            st.error = g.error;
            st.status_line = g.error;
            set_status(g.error);
        } else {
            st.status_line = L"Found " + std::to_wstring(st.entries.size()) +
                             (st.entries.size() == 1 ? L" process using this path." : L" processes using this path.");
            if (g.truncated)
                st.status_line += L" Results limited.";
            set_status(st.status_line);
        }
    } else if (total > 1) {
        if (!st.entries.empty() || cancel_count < total) {
            if (error_count > 0 && st.entries.empty()) {
                for (const FinderPathState& g : st.paths) {
                    if (!g.error.empty()) {
                        st.error = g.error;
                        break;
                    }
                }
            }
        }
        if (cancel_count == total) {
            st.error.clear();
            st.status_line = L"Search cancelled.";
            set_status(L"Locked files search cancelled.");
        } else {
            std::wstring line = L"Found " + std::to_wstring(st.entries.size()) +
                                (st.entries.size() == 1 ? L" process" : L" processes") + L" across " +
                                std::to_wstring(total) + L" paths.";
            if (error_count > 0)
                line += L" " + std::to_wstring(error_count) +
                        (error_count == 1 ? L" path could not be searched." : L" paths could not be searched.");
            if (cancel_count > 0)
                line += L" Search cancelled.";
            if (any_trunc)
                line += L" Results limited.";
            st.status_line = line;
            set_status(line);
        }
    }
    if (st.selected < 0 && !st.entries.empty())
        st.selected = 0;
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::finder_apply_result(const FileLockScanResult& result)
{
    FinderViewState& st = finder_view_;
    const std::wstring path =
        core::file_lock_display_path(result.display_path.empty() ? st.path_edit.text : result.display_path);
    if (finder_cancel_)
        finder_cancel_->store(true);
    finder_cancel_.reset();
    ++finder_scan_seq_;
    st.multi = false;
    st.paths.clear();
    st.queue.clear();
    st.scanning_path.clear();
    st.entries.clear();
    st.selected = -1;
    st.scroll = 0;
    st.cancelled = false;
    st.error.clear();
    st.needs_admin_hint = false;
    st.truncated = false;
    st.searched = false;
    st.busy = true;
    FinderPathState ps;
    ps.path = path;
    st.paths.push_back(ps);
    st.result_path = path;
    finder_apply_path_result(path, result);
    finder_finish_batch();
}

void MainWindow::finder_on_message(std::unique_ptr<FinderMessage> msg)
{
    if (!msg)
        return;
    FinderViewState& st = finder_view_;
    if (!st.busy || msg->seq != finder_scan_seq_)
        return; // stale result from a cancelled/replaced batch
    finder_apply_path_result(msg->path, msg->result);
    if (msg->result.cancelled) {
        for (const std::wstring& path : st.queue) {
            for (FinderPathState& g : st.paths) {
                if (core::file_lock_paths_equal(g.path, path)) {
                    g.done = true;
                    g.cancelled = true;
                    g.scanning = false;
                }
            }
        }
        st.queue.clear();
        finder_finish_batch();
        return;
    }
    finder_scan_next();
}

void MainWindow::finder_add_clicked()
{
    FinderViewState& st = finder_view_;
#ifdef LIGHTTASKMGR_HARNESS
    const int cmd = harness_finder_menu_choice();
    if (cmd == 1)
        finder_pick_and_add(false);
    else if (cmd == 2)
        finder_pick_and_add(true);
    else
        (void)st;
#else
    if (!hwnd_)
        return;
    POINT sp{ st.btn_add.left, st.btn_add.bottom + s(2) };
    ClientToScreen(hwnd_, &sp);
    const int cmd = show_themed_menu(hwnd_, theme_, fonts_, dpi_, sp, finder_add_menu_specs());
    if (cmd == 1)
        finder_pick_and_add(false);
    else if (cmd == 2)
        finder_pick_and_add(true);
#endif
}

void MainWindow::finder_pick_and_add(bool folders)
{
    std::vector<std::wstring> picked;
#ifdef LIGHTTASKMGR_HARNESS
    picked = harness_finder_pick(folders ? 1 : 0);
#else
    picked = uidialog::pick_locked_paths(hwnd_, folders, folders ? L"Add a folder to scan" : L"Add files to scan");
#endif
    finder_add_paths(picked);
}

void MainWindow::finder_add_paths(const std::vector<std::wstring>& raw_paths)
{
    FinderViewState& st = finder_view_;
    std::vector<std::wstring> unique;
    for (const std::wstring& raw : raw_paths) {
        const std::wstring display = core::file_lock_display_path(raw);
        if (display.empty())
            continue;
        bool dup = false;
        for (const std::wstring& existing : unique) {
            if (core::file_lock_paths_equal(existing, display)) {
                dup = true;
                break;
            }
        }
        if (!dup)
            unique.push_back(display);
    }
    if (unique.empty())
        return; // dismissed/empty picker: leave current results untouched
    if (st.busy) {
        if (finder_cancel_)
            finder_cancel_->store(true);
        finder_cancel_.reset();
        ++finder_scan_seq_;
        st.busy = false;
    }
    if (unique.size() == 1) {
        st.path_edit.set(unique.front());
    } else {
        st.path_edit.clear();
    }
    st.path_focused = false;
    st.path_edit.active = false;
    finder_start_batch(unique, true);
}

void MainWindow::paint_finder(Canvas& c)
{
    FinderViewState& st = finder_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    st.area = area;
    Theme& th = theme();
    const int pad = s(finder_kPad);
    const int card_l = area.left;
    const int card_r = area.right - s(kScrollContentInset);
    const int inner_l = card_l + pad;
    const int inner_r = card_r - pad;

    st.btn_add = RECT{};
    st.btn_search = RECT{};
    st.btn_cancel = RECT{};
    st.btn_close = st.btn_open = st.btn_end = st.btn_copy = st.btn_show = RECT{};

    // ---- path card
    const bool show_hint = st.needs_admin_hint || st.truncated;
    const int hint_h = show_hint ? s(20) : 0;
    const int path_card_h = pad + s(18) + s(4) + s(finder_kBtnH) + s(8) + s(20) + hint_h + s(12);
    st.path_card = RECT{ card_l, area.top, card_r, area.top + path_card_h };
    paint_card(c, st.path_card);
    c.text(fonts().small, L"File or folder path", RECT{ inner_l, st.path_card.top + pad, inner_r, st.path_card.top + pad + s(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    const int row_top = st.path_card.top + pad + s(18) + s(4);
    const int bh = s(finder_kBtnH);
    const int btn_top = row_top + s(2);
    const std::wstring search_label = L"Search";
    const std::wstring cancel_label = L"Cancel";
    const std::wstring add_label = L"Add file or folder\u2026";
    const int sw = std::max(s(88), static_cast<int>(c.text_size(fonts().button, search_label).cx) + s(28));
    const int cw = std::max(s(84), static_cast<int>(c.text_size(fonts().button, cancel_label).cx) + s(28));
    const int aw = static_cast<int>(c.text_size(fonts().button, add_label).cx) + s(28);
    st.btn_cancel = RECT{ inner_r - cw, btn_top, inner_r, btn_top + bh };
    st.btn_search = RECT{ st.btn_cancel.left - s(8) - sw, btn_top, st.btn_cancel.left - s(8), btn_top + bh };
    st.btn_add = RECT{ st.btn_search.left - s(8) - aw, btn_top, st.btn_search.left - s(8), btn_top + bh };
    st.path_field = RECT{ inner_l, row_top, st.btn_add.left - s(8), row_top + bh };
    draw_text_edit(c, fonts().body, st.path_edit, st.path_field, th.text, th.text2,
                   L"Paste or type a file or folder path (Ctrl+V), or drop a file here",
                   st.path_focused, th.control, st.path_focused ? th.accent : th.border, th.accent,
                   caret_blink_.visible);
    paint_btn(c, st.btn_add, add_label, ButtonKind::Neutral, rect_contains(st.btn_add, mouse_pos()), false);
    paint_btn(c, st.btn_search, search_label, ButtonKind::Accent,
              rect_contains(st.btn_search, mouse_pos()) && !st.busy, st.busy);
    paint_btn(c, st.btn_cancel, cancel_label, ButtonKind::Neutral, rect_contains(st.btn_cancel, mouse_pos()),
              !st.busy);
    const int status_top = row_top + bh + s(8);
    st.status_rect = RECT{ inner_l, status_top, inner_r, status_top + s(20) };
    std::wstring status = st.status_line;
    COLORREF status_fg = th.text2;
    if (st.busy) {
        status_fg = th.text;
    } else if (!st.error.empty()) {
        status_fg = th.bad;
    } else if (st.searched && !st.cancelled && st.error.empty()) {
        status_fg = th.text;
    }
    if (status.empty())
        status = L"Find which processes are holding a file or folder open.";
    c.text(fonts().small, status, st.status_rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           status_fg);
    st.hint_rect = RECT{};
    if (show_hint) {
        st.hint_rect = RECT{ inner_l, status_top + s(20), inner_r, status_top + s(40) };
        std::wstring hint;
        if (st.needs_admin_hint)
            hint = L"Run as administrator to see and close more handles.";
        if (st.truncated) {
            if (!hint.empty())
                hint += L" ";
            hint += L"Results are capped for speed.";
        }
        c.text(fonts().small, hint, st.hint_rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               th.dark ? th.warn : blend_color(th.warn, th.text, 0.42));
    }

    // ---- actions row
    st.actions_row = RECT{ card_l, st.path_card.bottom + s(finder_kGap), card_r,
                           st.path_card.bottom + s(finder_kGap) + bh };
    const int act_top = st.actions_row.top + s(1);
    auto place_btn = [&](RECT& out, const std::wstring& label, int& right_x) {
        const int w = std::max(s(72), static_cast<int>(c.text_size(fonts().button, label).cx) + s(28));
        out = RECT{ right_x - w, act_top, right_x, act_top + bh };
        right_x = out.left - s(8);
    };
    int rx = inner_r;
    place_btn(st.btn_show, L"Show in Processes", rx);
    place_btn(st.btn_copy, L"Copy path", rx);
    place_btn(st.btn_end, L"End task", rx);
    place_btn(st.btn_open, L"Open file location", rx);
    place_btn(st.btn_close, L"Close handle", rx);

    const core::FileLockEntry* sel = finder_selected(st);
    const bool has_sel = sel != nullptr && !st.busy;
    const bool sel_protected = has_sel && action_is_protected(sel->pid, sel->name);
    const bool can_close = has_sel && sel->can_close && !sel_protected;
    paint_btn(c, st.btn_close, L"Close handle", ButtonKind::Neutral, rect_contains(st.btn_close, mouse_pos()),
              !can_close);
    paint_btn(c, st.btn_open, L"Open file location", ButtonKind::Neutral, rect_contains(st.btn_open, mouse_pos()),
              !has_sel);
    paint_btn(c, st.btn_end, L"End task", ButtonKind::Neutral, rect_contains(st.btn_end, mouse_pos()),
              !has_sel || sel_protected);
    paint_btn(c, st.btn_copy, L"Copy path", ButtonKind::Neutral, rect_contains(st.btn_copy, mouse_pos()));
    paint_btn(c, st.btn_show, L"Show in Processes", ButtonKind::Accent, rect_contains(st.btn_show, mouse_pos()),
              !has_sel && st.entries.empty());
    // Selection / disabled-reason hint left of the action buttons.
    std::wstring hint;
    if (st.busy)
        hint = L"Search is running in the background.";
    else if (has_sel) {
        if (!sel->can_close)
            hint = sel->close_hint.empty() ? L"Close handle is not available for this result." : sel->close_hint;
        else if (sel_protected)
            hint = L"Protected system process: the handle cannot be closed here.";
        else
            hint = L"Closing a handle can crash the app; requires elevated access.";
    } else if (st.searched && !st.error.empty()) {
        hint = st.error;
    }
    if (!hint.empty() && st.btn_close.left > st.actions_row.left + s(40)) {
        c.text(fonts().small, hint,
               RECT{ inner_l, st.actions_row.top, st.btn_close.left - s(16), st.actions_row.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
    }

    // ---- results card
    const int results_top = st.actions_row.bottom + s(8);
    st.results_card = RECT{ card_l, results_top, card_r, std::max(static_cast<int>(results_top) + s(80), static_cast<int>(area.bottom)) };
    paint_card(c, st.results_card);
    st.header_row = RECT{ st.results_card.left + 1, st.results_card.top + 1, st.results_card.right - 1,
                          st.results_card.top + 1 + s(finder_kHeaderH) };
    st.list_area = RECT{ st.results_card.left + 1, st.header_row.bottom + 1, st.results_card.right - 1,
                         std::max(static_cast<int>(st.header_row.bottom) + 1, static_cast<int>(st.results_card.bottom) - 1) };
    const int trk_r = st.results_card.right - s(kScrollTrackInset);
    const int trk_l = trk_r - s(kScrollTrackWidth);
    st.track = RECT{ trk_l, st.list_area.top + s(4), trk_r,
                     std::max(static_cast<int>(st.list_area.top) + s(4), static_cast<int>(st.list_area.bottom) - s(4)) };
    // Columns: Name (tile+name), PID, User, Handle type, Executable path (fills).
    {
        const int left = st.results_card.left + s(8);
        const int avail = std::max(0, static_cast<int>((st.track.left - s(6)) - left));
        const int w_name = s(190), w_pid = s(64), w_user = s(150), w_handle = s(90);
        const int w_path = std::max(s(120), avail - (w_name + w_pid + w_user + w_handle));
        int x = left;
        const int widths[5] = { w_name, w_pid, w_user, w_handle, w_path };
        for (int i = 0; i < 5; ++i) {
            st.col_rects[i] = RECT{ x, st.header_row.top, x + widths[i], st.header_row.bottom };
            x += widths[i];
        }
    }
    // Header background.
    {
        const COLORREF hbg = style_header_bg(th);
        c.round_fill(st.results_card.left + 1, st.results_card.top + 1, st.results_card.right - 1,
                     st.header_row.bottom + s(8), s(7), hbg);
        c.fill_rect(st.results_card.left + 1, st.results_card.top + s(8), st.results_card.right - 1,
                    st.header_row.bottom, hbg);
        c.fill_rect(st.results_card.left + 1, st.header_row.bottom, st.results_card.right - 1,
                    st.header_row.bottom + 1, th.border);
        const wchar_t* headers[5] = { L"NAME", L"PID", L"USER", L"TYPE", L"EXECUTABLE PATH" };
        const int table_clip_r = st.track.left - s(2);
        c.set_clip(st.results_card.left + 1, st.header_row.top, table_clip_r, st.header_row.bottom + 1);
        for (int i = 0; i < 5; ++i) {
            if (st.col_rects[i].left >= table_clip_r)
                continue;
            RECT tr = st.col_rects[i];
            tr.left += s(8);
            tr.right -= s(8);
            c.text(fonts().column, headers[i], tr,
                   (i == 1 ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   th.text2);
        }
        c.clear_clip();
    }

    const int row_h = s(finder_kRowH);
    const int group_h = s(finder_kGroupH);
    st.visible_h = std::max(0, static_cast<int>(st.list_area.bottom - st.list_area.top));
    std::vector<FinderDisplayRow> rows;
    int content_h = 0;
    finder_build_rows(st, row_h, group_h, rows, content_h);
    st.content_h = content_h;
    finder_clamp_scroll(st);

    const bool show_grouped = st.multi && !st.paths.empty() && (st.busy || st.searched);
    if (show_grouped) {
        c.set_clip(st.list_area.left, st.list_area.top, st.track.left - s(2), st.list_area.bottom);
        const int row_bg_left = st.results_card.left + s(6);
        const int row_bg_right = st.track.left - s(4);
        for (const FinderDisplayRow& row : rows) {
            const int y = st.list_area.top + row.y - st.scroll;
            if (y + row.h <= st.list_area.top || y >= st.list_area.bottom)
                continue;
            if (row.header) {
                const FinderPathState& g = st.paths[static_cast<size_t>(row.group)];
                c.round_fill(row_bg_left, y + s(2), row_bg_right, y + row.h - s(2), s(5), style_header_bg(th));
                const std::wstring summary = finder_group_summary(g);
                const int summary_w = static_cast<int>(c.text_size(fonts().small, summary).cx);
                const int text_l = row_bg_left + s(10);
                const int text_r = row_bg_right - s(10);
                const int avail_w = std::max(0, text_r - text_l);
                const int sum_w = std::min(summary_w, std::max(s(120), avail_w / 2));
                const int sum_l = text_r - sum_w;
                if (sum_l - s(12) > text_l) {
                    c.text(fonts().small_strong, g.path, RECT{ text_l, y, sum_l - s(12), y + row.h },
                           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
                }
                c.text(fonts().small, summary, RECT{ sum_l, y, text_r, y + row.h },
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                       !g.error.empty() ? th.bad : th.text2);
                continue;
            }
            const size_t i = static_cast<size_t>(row.entry);
            const core::FileLockEntry& e = st.entries[i];
            const bool selected = static_cast<int>(i) == st.selected;
            const bool hover = rect_contains(st.list_area, mouse_pos()) && mouse_pos().y >= y && mouse_pos().y < y + row_h;
            const COLORREF row_base = selected ? style_current_row(th) : (hover ? style_hover_card(th) : th.card);
            if (selected || hover)
                c.round_fill(row_bg_left, y + s(1), row_bg_right, y + row_h - s(1), s(5), row_base);
            // Name cell with a small process tile.
            RECT name_r = st.col_rects[0];
            const int tile = s(20);
            const int tile_x = name_r.left + s(8);
            const int tile_y = y + (row_h - tile) / 2;
            const std::wstring shown_name = e.display_name.empty() ? e.name : e.display_name;
            c.round_fill(tile_x, tile_y, tile_x + tile, tile_y + tile, s(4),
                         blend_color(row_base, th.accent, th.dark ? 0.26 : 0.18));
            c.text(fonts().icons_small, finder_upper_first(e.name.empty() ? shown_name : e.name),
                   RECT{ tile_x, tile_y, tile_x + tile, tile_y + tile },
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            c.text(fonts().body, shown_name,
                   RECT{ tile_x + tile + s(8), y, name_r.right - s(6), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, std::to_wstring(e.pid),
                   RECT{ st.col_rects[1].left + s(4), y, st.col_rects[1].right - s(8), y + row_h },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            c.text(fonts().small, e.user.empty() ? L"\u2014" : e.user,
                   RECT{ st.col_rects[2].left + s(8), y, st.col_rects[2].right - s(6), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, e.handle_type.empty() ? L"File" : e.handle_type,
                   RECT{ st.col_rects[3].left + s(8), y, st.col_rects[3].right - s(6), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts().small, e.path.empty() ? L"\u2014" : e.path,
                   RECT{ st.col_rects[4].left + s(8), y, st.col_rects[4].right - s(8), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        }
        c.clear_clip();
        if (st.content_h > st.visible_h) {
            const RECT hit_zone{ st.track.left - s(4), st.track.top, st.results_card.right, st.track.bottom };
            draw_scrollbar(c, st.track, st.content_h, st.visible_h, st.scroll, rect_contains(hit_zone, mouse_pos()),
                           st.drag_scroll, th);
        }
    } else if (st.busy) {
        paint_empty(c, st.list_area, L"Searching\u2026", L"Looking for processes using this path. Choose Cancel to stop.");
    } else if (!st.searched) {
        paint_empty(c, st.list_area, L"No results yet",
                    L"Enter a path and choose Search, or choose Add file or folder\u2026.");
    } else if (st.cancelled) {
        paint_empty(c, st.list_area, L"Search cancelled", L"Choose Search to try again.");
    } else if (!st.error.empty()) {
        paint_empty(c, st.list_area, L"Could not search", st.error);
    } else if (st.entries.empty()) {
        paint_empty(c, st.list_area, L"No processes found",
                    L"Nothing appears to be using this path (more handles may need administrator rights).");
    } else {
        c.set_clip(st.list_area.left, st.list_area.top, st.track.left - s(2), st.list_area.bottom);
        const int row_bg_left = st.results_card.left + s(6);
        const int row_bg_right = st.track.left - s(4);
        for (const FinderDisplayRow& row : rows) {
            const int y = st.list_area.top + row.y - st.scroll;
            if (y + row_h <= st.list_area.top || y >= st.list_area.bottom)
                continue;
            const size_t i = static_cast<size_t>(row.entry);
            const core::FileLockEntry& e = st.entries[i];
            const bool selected = static_cast<int>(i) == st.selected;
            const bool hover = rect_contains(st.list_area, mouse_pos()) && mouse_pos().y >= y && mouse_pos().y < y + row_h;
            const COLORREF row_base = selected ? style_current_row(th) : (hover ? style_hover_card(th) : th.card);
            if (selected || hover)
                c.round_fill(row_bg_left, y + s(1), row_bg_right, y + row_h - s(1), s(5), row_base);
            // Name cell with a small process tile.
            RECT name_r = st.col_rects[0];
            const int tile = s(20);
            const int tile_x = name_r.left + s(8);
            const int tile_y = y + (row_h - tile) / 2;
            const std::wstring shown_name = e.display_name.empty() ? e.name : e.display_name;
            c.round_fill(tile_x, tile_y, tile_x + tile, tile_y + tile, s(4),
                         blend_color(row_base, th.accent, th.dark ? 0.26 : 0.18));
            c.text(fonts().icons_small, finder_upper_first(e.name.empty() ? shown_name : e.name),
                   RECT{ tile_x, tile_y, tile_x + tile, tile_y + tile },
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            c.text(fonts().body, shown_name,
                   RECT{ tile_x + tile + s(8), y, name_r.right - s(6), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, std::to_wstring(e.pid),
                   RECT{ st.col_rects[1].left + s(4), y, st.col_rects[1].right - s(8), y + row_h },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, th.text);
            c.text(fonts().small, e.user.empty() ? L"\u2014" : e.user,
                   RECT{ st.col_rects[2].left + s(8), y, st.col_rects[2].right - s(6), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, e.handle_type.empty() ? L"File" : e.handle_type,
                   RECT{ st.col_rects[3].left + s(8), y, st.col_rects[3].right - s(6), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            c.text(fonts().small, e.path.empty() ? L"\u2014" : e.path,
                   RECT{ st.col_rects[4].left + s(8), y, st.col_rects[4].right - s(8), y + row_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
        }
        c.clear_clip();
        if (st.content_h > st.visible_h) {
            const RECT hit_zone{ st.track.left - s(4), st.track.top, st.results_card.right, st.track.bottom };
            draw_scrollbar(c, st.track, st.content_h, st.visible_h, st.scroll, rect_contains(hit_zone, mouse_pos()),
                           st.drag_scroll, th);
        }
    }
}

bool MainWindow::mouse_finder_down(POINT pt, bool right_button)
{
    FinderViewState& st = finder_view_;
    if (right_button)
        return false;
    if (st.area.right <= st.area.left)
        return false;
    auto hit = [&](RECT r) { return r.right > r.left && rect_contains(r, pt); };
    if (hit(st.path_field)) {
        st.path_focused = true;
        st.path_edit.active = true;
        // Single click places the caret under the pointer; double click
        // selects the whole path (MainWindow::on_lbutton_dblclk).
        const size_t c = text_edit_caret_from_x(fonts().body, st.path_edit, st.path_field, pt.x, dpi_);
        st.path_edit.caret = st.path_edit.anchor = c;
        sync_caret_blink(true);
        return true;
    }
    if (st.path_focused && !hit(st.path_field)) {
        st.path_focused = false;
        st.path_edit.active = false;
    }
    if (hit(st.btn_add)) {
        finder_add_clicked();
        return true;
    }
    if (hit(st.btn_search)) {
        if (!st.busy)
            finder_start_scan();
        return true;
    }
    if (hit(st.btn_cancel)) {
        if (st.busy)
            finder_cancel_scan();
        return true;
    }
    if (!rect_contains(st.area, pt))
        return false;
    const core::FileLockEntry* sel = finder_selected(st);
    const bool has_sel = sel != nullptr && !st.busy;
    if (hit(st.btn_close)) {
        const core::FileLockEntry* e = finder_selected(st);
        if (!e || st.busy)
            return true;
        if (!e->can_close) {
            set_status(e->close_hint.empty() ? L"Close handle is not available for this result; end the task instead."
                                             : e->close_hint);
            return true;
        }
        if (action_is_protected(e->pid, e->name)) {
            set_status(L"Protected system process: the handle cannot be closed here.");
            return true;
        }
        const std::wstring title = L"Close handle";
        const std::wstring message =
            L"Close the file handle in \u201C" + (e->name.empty() ? (L"PID " + std::to_wstring(e->pid)) : e->name) +
            L"\u201D (PID " + std::to_wstring(e->pid) +
            L")?\n\nClosing a handle held by another process can make that app crash or lose unsaved data. "
            L"Save your work first. This requires matching or elevated access.";
        const int r = dialog_message(hwnd_, theme_, dpi_, title, message, { L"Close handle", L"Cancel" }, 0, -1);
        if (r != 0)
            return true;
        const uint32_t pid = e->pid;
        const uint64_t handle_value = e->handle_value;
        const std::wstring handle_type = e->handle_type;
        const std::wstring name = e->name;
#ifdef LIGHTTASKMGR_HARNESS
        const ActionResult res = harness_file_lock_close(pid, handle_value, handle_type);
#else
        const ActionResult res = file_lock_close_handle(pid, handle_value, handle_type);
#endif
        if (res.ok) {
            for (core::FileLockEntry& entry : st.entries) {
                if (entry.pid == pid) {
                    entry.can_close = false;
                    entry.handle_value = 0;
                    entry.close_hint = L"Handle was closed in this search; run Search again to refresh.";
                }
            }
            set_status(L"Closed handle in " + (name.empty() ? (L"PID " + std::to_wstring(pid)) : name) + L".");
        } else {
            set_status(res.message.empty() ? L"Could not close the handle." : res.message);
        }
        return true;
    }
    if (hit(st.btn_open)) {
        if (has_sel)
            do_open_location(sel->path);
        return true;
    }
    if (hit(st.btn_end)) {
        if (has_sel)
            do_end_task(sel->pid, sel->name, false);
        return true;
    }
    if (hit(st.btn_copy)) {
        if (has_sel) {
            clipboard_set_text(sel->path);
            set_status(L"Copied path: " + sel->path);
        }
        return true;
    }
    if (hit(st.btn_show)) {
        const core::FileLockEntry* e = finder_selected(st);
        if (e) {
            const uint32_t pid = e->pid;
            const std::wstring name = e->name;
            do_show_in_processes(pid);
            set_status(L"Showing PID " + std::to_wstring(pid) + (name.empty() ? L"" : L" (" + name + L")") +
                       L" in Processes.");
        } else if (!st.entries.empty()) {
            // No row selected: fall back to the first result.
            st.selected = 0;
            return true;
        }
        return true;
    }
    // Results list scrollbar / row selection.
    if (rect_contains(st.results_card, pt) && !st.busy && !st.entries.empty()) {
        const RECT bar_zone{ st.track.left - s(4), st.track.top, st.results_card.right, st.track.bottom };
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
        if (rect_contains(st.list_area, pt)) {
            const int row_h = s(finder_kRowH);
            const int group_h = s(finder_kGroupH);
            std::vector<FinderDisplayRow> rows;
            int content_h = 0;
            finder_build_rows(st, row_h, group_h, rows, content_h);
            const int content_y = static_cast<int>(pt.y - st.list_area.top) + st.scroll;
            bool found = false;
            for (const FinderDisplayRow& row : rows) {
                if (content_y < row.y || content_y >= row.y + row.h)
                    continue;
                if (!row.header)
                    st.selected = row.entry;
                found = true;
                break;
            }
            if (!found)
                st.selected = -1;
            return true;
        }
    }
    return false;
}

bool MainWindow::mouse_finder_up(POINT pt)
{
    (void)pt;
    finder_view_.drag_scroll = false;
    return false;
}

bool MainWindow::mouse_finder_move(POINT pt)
{
    FinderViewState& st = finder_view_;
    if (!st.drag_scroll)
        return false;
    finder_drag_to(st, pt);
    return true;
}

bool MainWindow::wheel_finder(int delta, POINT pt)
{
    FinderViewState& st = finder_view_;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(st.area, pt))
        return false;
    if (st.content_h <= st.visible_h)
        return false;
    st.scroll -= lines * s(finder_kRowH) * 3;
    finder_clamp_scroll(st);
    return true;
}

bool MainWindow::key_finder_down(UINT vk, bool ctrl, bool shift)
{
    FinderViewState& st = finder_view_;
    if (!st.path_focused) {
        if (vk == VK_DOWN && !st.entries.empty()) {
            st.selected = std::min(static_cast<int>(st.entries.size()) - 1, st.selected + 1);
            return true;
        }
        if (vk == VK_UP && !st.entries.empty()) {
            st.selected = std::max(0, st.selected - 1);
            return true;
        }
        return false;
    }
    if (ctrl && (vk == 'V' || vk == 'v')) {
        if (st.busy)
            return true;
        std::wstring clip = clipboard_get_text();
        std::wstring single;
        for (wchar_t ch : clip) {
            if (ch == L'\r' || ch == L'\n')
                continue;
            single.push_back(ch);
        }
        st.path_edit.insert(single);
        return true;
    }
    if (ctrl && (vk == 'A' || vk == 'a')) {
        st.path_edit.select_all_text();
        return true;
    }
    if (ctrl && (vk == 'C' || vk == 'c')) {
        if (st.path_edit.has_selection()) {
            const size_t lo = std::min(st.path_edit.caret, st.path_edit.anchor);
            const size_t hi = std::max(st.path_edit.caret, st.path_edit.anchor);
            clipboard_set_text(st.path_edit.text.substr(lo, hi - lo));
        }
        return true;
    }
    if (vk == VK_RETURN) {
        if (!st.busy)
            finder_start_scan();
        return true;
    }
    if (vk == VK_ESCAPE) {
        st.path_focused = false;
        st.path_edit.active = false;
        return true;
    }
    if (st.busy)
        return true;
    return st.path_edit.handle_key(vk, ctrl, shift);
}

void MainWindow::char_finder(wchar_t ch)
{
    FinderViewState& st = finder_view_;
    if (st.path_focused && !st.busy && st.path_edit.active)
        st.path_edit.handle_char(ch, 1024);
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}
