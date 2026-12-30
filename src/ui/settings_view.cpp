#include "main_window.h"

#include <algorithm>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../app_version.h"
#include "../platform/storage.h"
#include "../platform/taskmgr_replace.h"
#include "../platform/update.h"
#include "../platform/util.h"

#ifdef LIGHTTASKMGR_HARNESS
// Harness-provided synchronous update fakes (defined in render_taskmgr.cpp).
bool harness_update_check_latest(const std::wstring& current_version, UpdateCheckResult& out);
bool harness_update_download_verified(const UpdateCheckResult& info, std::wstring& out_setup_path,
                                      std::wstring& error);
bool harness_update_launch_installer(const std::wstring& setup_path, std::wstring& error);
#endif

namespace {

constexpr int setp_kPad = 16;
constexpr int setp_kCardGap = 12;
constexpr int setp_kRowH = 48;
constexpr int setp_kWheelStep = 60;

std::wstring setp_data_dir()
{
    const std::wstring cfg = config_path();
    const size_t pos = cfg.find_last_of(L"\\/");
    return pos == std::wstring::npos ? cfg : cfg.substr(0, pos);
}

void setp_clamp_scroll(SettingsViewState& st)
{
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
    const int max_scroll = std::max(0, st.content_h - view_h);
    st.scroll = std::max(0, std::min(st.scroll, max_scroll));
}

void setp_drag_to(SettingsViewState& st, POINT pt)
{
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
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
    setp_clamp_scroll(st);
}

std::vector<RECT> setp_segmented(MainWindow& w, Canvas& c, RECT row, int right_edge,
                                 const std::vector<std::wstring>& labels)
{
    const int pill_h = w.s(30);
    const int pill_gap = w.s(4);
    int pill_w = w.s(72);
    for (const std::wstring& label : labels) {
        const int tw = static_cast<int>(c.text_size(w.fonts().small_strong, label).cx) + w.s(24);
        pill_w = std::max(pill_w, tw);
    }
    const int total = static_cast<int>(labels.size()) * pill_w +
                      std::max(0, static_cast<int>(labels.size()) - 1) * pill_gap;
    int x = right_edge - total;
    const int top = row.top + (c.s(setp_kRowH) - pill_h) / 2;
    std::vector<RECT> pills;
    pills.reserve(labels.size());
    for (size_t i = 0; i < labels.size(); ++i) {
        pills.push_back(RECT{ x, top, x + pill_w, top + pill_h });
        x += pill_w + pill_gap;
    }
    return pills;
}

} // namespace

void MainWindow::settings_update_action()
{
    if (update_state_ == UpdateUiState::Checking || update_state_ == UpdateUiState::Downloading ||
        update_state_ == UpdateUiState::Installing)
        return;
    if (ltm_dev_mode()) {
        update_state_ = UpdateUiState::Error;
        update_status_ = L"Updates are disabled in DEV mode.";
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (update_state_ == UpdateUiState::Available && update_info_.ok)
        settings_start_update_install();
    else
        settings_start_update_check();
}

void MainWindow::settings_start_update_check()
{
    update_state_ = UpdateUiState::Checking;
    update_status_ = L"Checking GitHub for the latest release...";
#ifdef LIGHTTASKMGR_HARNESS
    UpdateCheckResult info;
    const bool ok = harness_update_check_latest(LIGHTTASKMGR_VERSION_WIDE, info);
    settings_apply_update_check(ok, info, info.error);
    return;
#else
    HWND hwnd = hwnd_;
    std::thread([hwnd]() {
        auto* msg = new UpdateMessage();
        msg->kind = 1;
        UpdateCheckResult info;
        msg->ok = update_check_latest(LIGHTTASKMGR_VERSION_WIDE, info);
        msg->info = info;
        if (!msg->ok)
            msg->error = info.error;
        if (!hwnd || !PostMessageW(hwnd, MainWindow::WM_APP_UPDATE, 1, reinterpret_cast<LPARAM>(msg)))
            delete msg;
    }).detach();
#endif
}

void MainWindow::settings_start_update_install()
{
    if (!update_info_.ok || !update_info_.update_available)
        return;
    update_state_ = UpdateUiState::Downloading;
    update_status_ = L"Downloading and verifying the update...";
#ifdef LIGHTTASKMGR_HARNESS
    std::wstring setup_path;
    std::wstring error;
    if (!harness_update_download_verified(update_info_, setup_path, error))
        settings_apply_update_install(false, error);
    else if (!harness_update_launch_installer(setup_path, error))
        settings_apply_update_install(false, error);
    else
        settings_apply_update_install(true, std::wstring());
    return;
#else
    HWND hwnd = hwnd_;
    const UpdateCheckResult info = update_info_;
    std::thread([hwnd, info]() {
        auto* msg = new UpdateMessage();
        msg->kind = 2;
        std::wstring setup_path;
        std::wstring error;
        if (!update_download_verified(info, setup_path, error)) {
            msg->ok = false;
            msg->error = error;
        } else if (!update_launch_installer(setup_path, error)) {
            msg->ok = false;
            msg->error = error;
        } else {
            msg->ok = true;
            msg->installing = true;
        }
        if (!hwnd || !PostMessageW(hwnd, MainWindow::WM_APP_UPDATE, 2, reinterpret_cast<LPARAM>(msg)))
            delete msg;
    }).detach();
#endif
}

void MainWindow::settings_apply_update_check(bool ok, const UpdateCheckResult& info,
                                             const std::wstring& error)
{
    if (!ok) {
        update_state_ = UpdateUiState::Error;
        update_status_ = error.empty() ? L"Could not check for updates." : error;
    } else if (!info.update_available) {
        update_state_ = UpdateUiState::UpToDate;
        update_info_ = UpdateCheckResult{};
        update_status_ = L"LightTaskMgr v" LIGHTTASKMGR_VERSION_WIDE L" is up to date.";
    } else {
        update_state_ = UpdateUiState::Available;
        update_info_ = info;
        update_status_ = L"Version " + info.latest_version + L" is available.";
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::settings_apply_update_install(bool ok, const std::wstring& error)
{
    if (!ok) {
        update_state_ = UpdateUiState::Error;
        update_status_ = error.empty() ? L"Could not install the update." : error;
    } else {
        update_state_ = UpdateUiState::Installing;
        update_status_ = L"Update verified. Installing; LightTaskMgr will restart.";
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::settings_on_update_message(std::unique_ptr<UpdateMessage> msg)
{
    if (!msg)
        return;
    if (msg->kind == 1)
        settings_apply_update_check(msg->ok, msg->info, msg->error);
    else
        settings_apply_update_install(msg->ok, msg->error);
}

void MainWindow::paint_settings(Canvas& c)
{
    SettingsViewState& st = settings_view_;
    const RECT area = lt_.page_area;
    if (area.right <= area.left || area.bottom <= area.top)
        return;
    st.area = area;
    for (int i = 0; i < 3; ++i) {
        st.pills_theme[i] = RECT{};
        st.pills_refresh[i] = RECT{};
    }
    for (int i = 0; i < 5; ++i) {
        st.toggle_rows[i] = RECT{};
        st.toggle_boxes[i] = RECT{};
    }
    for (int i = 0; i < 3; ++i) {
        st.toggle_rows_integration[i] = RECT{};
        st.toggle_boxes_integration[i] = RECT{};
    }
    st.toggle_row_taskmgr = RECT{};
    st.toggle_box_taskmgr = RECT{};
    st.toggle_row_probalance = RECT{};
    st.toggle_box_probalance = RECT{};
    st.btn_about = RECT{};
    st.btn_about_pressed = false;
    st.pb_thr_minus = RECT{};
    st.pb_thr_val = RECT{};
    st.pb_thr_plus = RECT{};
    st.btn_open_data = RECT{};
    st.btn_update = RECT{};
    Theme& th = theme();
    core::Settings& cfg = settings();

    const int pad = s(setp_kPad);
    const int card_gap = s(setp_kCardGap);
    const int title_h = s(24);
    const int title_gap = s(8);
    const int row_h = s(setp_kRowH);
    const int bottom_pad = s(12);
    const int line_h = s(20);

    const int card_l = area.left;
    const int card_r = area.right - s(kScrollContentInset);
    const int inner_l = card_l + pad;
    const int inner_r = card_r - pad;
    // On/off rows: 40x20 toggle at the right edge, vertically centered on the
    // label line; the same rect paints and is stored for hit-testing.
    auto toggle_box_at = [&](int top_y, int line_h) {
        const int w = s(kToggleSwitchW);
        const int h = s(kToggleSwitchH);
        const int top = top_y + (line_h - h) / 2;
        return RECT{ inner_r - w, top, inner_r, top + h };
    };

    // "Replace Task Manager" card metrics (toggle row + wrapped description + status line).
    const wchar_t* tm_desc =
        L"Taskbar \u2192 Task Manager, Ctrl+Shift+Esc and taskmgr open LightTaskMgr. "
        L"Reversible; no system files are changed.";
    const int tm_desc_w = std::max(s(120), inner_r - inner_l);
    const int tm_desc_line_h = s(18);
    const int tm_desc_h =
        std::max(tm_desc_line_h, measure_wrapped(c, fonts().small, tm_desc, tm_desc_w, tm_desc_line_h));
    const int tm_row_h = s(24) + tm_desc_h;
    const int tm_status_h = s(20);
    const int tm_h = pad + tm_row_h + s(4) + tm_status_h + s(12);

    // "ProBalance" card metrics (toggle row + wrapped description + threshold row).
    const wchar_t* pb_desc =
        L"Temporarily lowers the priority of noisy background processes while system CPU stays above the "
        L"threshold. Never touches the foreground app, system or Light processes, or apps already running at a "
        L"non-Normal priority. Priorities are restored when load drops, on exclude, or when LightTaskMgr exits.";
    const int pb_desc_w = std::max(s(120), inner_r - inner_l);
    const int pb_desc_line_h = s(18);
    const int pb_desc_h =
        std::max(pb_desc_line_h, measure_wrapped(c, fonts().small, pb_desc, pb_desc_w, pb_desc_line_h));
    const int pb_row_h = s(24) + pb_desc_h;
    const int pb_thr_h = s(36);
    const int pb_h = pad + title_h + title_gap + pb_row_h + s(6) + pb_thr_h + bottom_pad;

    auto card_h = [&](int rows) { return pad + title_h + title_gap + rows * row_h + bottom_pad; };
    const int about_btn_h = s(32);
    const int about_h =
        pad + title_h + title_gap + 4 * line_h + s(8) + about_btn_h + bottom_pad;
    // Priority order: Task Manager integration (N1) first; About last with
    // Updates immediately before it (second-to-last). Integration groups the
    // shortcut and Explorer shell-integration toggles.
    st.content_h = tm_h + card_gap + card_h(1) /* Appearance */ + card_gap + card_h(1) /* Refresh */ + card_gap +
                   card_h(5) /* Behavior */ + card_gap + pb_h + card_gap +
                   card_h(3) /* Integration */ + card_gap + card_h(1) /* Data */ + card_gap +
                   card_h(1) /* Updates */ + card_gap + about_h;
    const int view_h = std::max(1, static_cast<int>(area.bottom - area.top));
    setp_clamp_scroll(st);
    st.scroll_track = RECT{ area.right - s(kScrollTrackInset + kScrollTrackWidth), area.top,
                            area.right - s(kScrollTrackInset), area.bottom };

    c.set_clip(area.left, area.top, area.right, area.bottom);

    int y = area.top - st.scroll;

    auto draw_card_bg = [&](RECT card, const wchar_t* title) {
        if (card.bottom <= area.top || card.top >= area.bottom)
            return false;
        paint_card(c, card);
        c.text(fonts().body_strong, title,
               RECT{ inner_l, card.top + pad, inner_r, card.top + pad + title_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
        return true;
    };
    auto body_top = [&](RECT card) { return card.top + pad + title_h + title_gap; };

    // ---- Windows Task Manager integration (N1, top priority) --------------
    {
        const RECT card{ card_l, y, card_r, y + tm_h };
        const TaskMgrReplaceInfo& tm = taskmgr_replace();
        const bool tm_enabled = tm.state == TaskMgrReplaceState::Enabled;
        const int row_top = y + pad;
        const RECT row{ inner_l, row_top, inner_r, row_top + tm_row_h };
        const RECT box = toggle_box_at(row_top, s(24));
        st.toggle_row_taskmgr = row;
        st.toggle_box_taskmgr = box;
        paint_card(c, card);
        if (rect_contains(row, mouse_pos()))
            c.round_fill(inner_l - s(6), row_top + s(1), inner_r + s(6), row_top + tm_row_h - s(1), s(6),
                         style_hover_card(th));
        paint_toggle_row(c, RECT{ inner_l, row_top, inner_r, row_top + s(24) }, box,
                         L"Replace Task Manager", tm_enabled);
        draw_wrapped(c, fonts().small, tm_desc,
                     RECT{ inner_l, row_top + s(24), inner_r, row_top + s(24) + tm_desc_h }, th.text2,
                     tm_desc_line_h);
        std::wstring status;
        COLORREF status_fg = th.text2;
        if (tm.state == TaskMgrReplaceState::Enabled) {
            status = L"Currently: LightTaskMgr";
        } else if (tm.state == TaskMgrReplaceState::Disabled) {
            status = L"Currently: Windows Task Manager";
        } else if (tm.state == TaskMgrReplaceState::Conflict) {
            status = tm.detail.empty() ? L"Another app currently owns the Task Manager entry." : tm.detail;
            status_fg = th.warn;
        } else {
            status = tm.detail.empty() ? L"Could not read the Task Manager entry." : tm.detail;
            status_fg = th.warn;
        }
        const int status_top = row_top + tm_row_h + s(4);
        c.text(fonts().small, status, RECT{ inner_l, status_top, inner_r, status_top + tm_status_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, status_fg);
        y += tm_h + card_gap;
    }

    // ---- Appearance -------------------------------------------------------
    {
        const RECT card{ card_l, y, card_r, y + card_h(1) };
        if (draw_card_bg(card, L"Appearance")) {
            const int ry = body_top(card);
            const RECT row{ inner_l, ry, inner_r, ry + row_h };
            const std::vector<std::wstring> labels = { L"System", L"Light", L"Dark" };
            const std::vector<RECT> pills = setp_segmented(*this, c, row, inner_r, labels);
            for (size_t i = 0; i < 3 && i < pills.size(); ++i)
                st.pills_theme[i] = pills[i];
            const int ctrl_left = pills.empty() ? inner_r : pills.front().left - s(16);
            c.text(fonts().body, L"Theme", RECT{ inner_l, ry + s(2), ctrl_left, ry + s(24) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, L"System follows the Windows app theme.",
                   RECT{ inner_l, ry + s(24), ctrl_left, ry + s(44) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            const int active = std::max(0, std::min(2, cfg.theme_mode));
            paint_segmented(c, pills, labels, active, mouse_pos());
        }
        y += card_h(1) + card_gap;
    }

    // ---- Refresh ----------------------------------------------------------
    {
        const RECT card{ card_l, y, card_r, y + card_h(1) };
        if (draw_card_bg(card, L"Refresh")) {
            const int ry = body_top(card);
            const RECT row{ inner_l, ry, inner_r, ry + row_h };
            const std::vector<std::wstring> labels = { L"500 ms", L"1 s", L"2 s" };
            const std::vector<RECT> pills = setp_segmented(*this, c, row, inner_r, labels);
            for (size_t i = 0; i < 3 && i < pills.size(); ++i)
                st.pills_refresh[i] = pills[i];
            const int ctrl_left = pills.empty() ? inner_r : pills.front().left - s(16);
            c.text(fonts().body, L"Update speed", RECT{ inner_l, ry + s(2), ctrl_left, ry + s(24) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, L"How often CPU, memory, disk and network samples refresh.",
                   RECT{ inner_l, ry + s(24), ctrl_left, ry + s(44) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            const int active = cfg.refresh_ms == 500 ? 0 : (cfg.refresh_ms == 2000 ? 2 : 1);
            paint_segmented(c, pills, labels, active, mouse_pos());
        }
        y += card_h(1) + card_gap;
    }

    // ---- Behavior ---------------------------------------------------------
    {
        const RECT card{ card_l, y, card_r, y + card_h(5) };
        if (draw_card_bg(card, L"Behavior")) {
            const wchar_t* titles[5] = { L"Confirm before ending tasks", L"Minimize to tray on close",
                                         L"Show tray icon", L"Resource alerts",
                                         L"Start with Windows (minimized to tray)" };
            const wchar_t* descs[5] = {
                L"Ask before ending a task or process tree.",
                L"Closing the window keeps LightTaskMgr running in the notification area.",
                L"Show the LightTaskMgr icon in the notification area while running.",
                L"Warn in the status strip when a process sustains high CPU or memory growth.",
                L"Launch LightTaskMgr minimized in the tray at sign-in (elevated scheduled task)."
            };
            const bool values[5] = { cfg.confirm_end_task, cfg.minimize_to_tray, cfg.show_tray,
                                     cfg.alerts_enabled, st.autostart_enabled };
            int ry = body_top(card);
            for (int i = 0; i < 5; ++i) {
                const RECT row{ inner_l, ry, inner_r, ry + row_h };
                const RECT box = toggle_box_at(ry, s(26));
                st.toggle_rows[i] = row;
                st.toggle_boxes[i] = box;
                if (rect_contains(row, mouse_pos()))
                    c.round_fill(inner_l - s(6), ry + s(1), inner_r + s(6), ry + row_h - s(1), s(6),
                                 style_hover_card(th));
                paint_toggle_row(c, RECT{ inner_l, ry, inner_r, ry + s(26) }, box, titles[i], values[i]);
                c.text(fonts().small, descs[i],
                       RECT{ inner_l, ry + s(24), inner_r, ry + s(44) },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
                ry += row_h;
            }
        }
        y += card_h(5) + card_gap;
    }

    // ---- ProBalance (N3 behavior/automation) ------------------------------
    {
        const RECT card{ card_l, y, card_r, y + pb_h };
        if (draw_card_bg(card, L"ProBalance")) {
            const int row_top = card.top + pad + title_h + title_gap;
            const RECT row{ inner_l, row_top, inner_r, row_top + pb_row_h };
            const RECT box = toggle_box_at(row_top, s(24));
            st.toggle_row_probalance = row;
            st.toggle_box_probalance = box;
            if (rect_contains(row, mouse_pos()))
                c.round_fill(inner_l - s(6), row_top + s(1), inner_r + s(6), row_top + pb_row_h - s(1), s(6),
                             style_hover_card(th));
            paint_toggle_row(c, RECT{ inner_l, row_top, inner_r, row_top + s(24) }, box,
                             L"Keep background apps in check under high CPU load", cfg.probalance_enabled);
            draw_wrapped(c, fonts().small, pb_desc,
                         RECT{ inner_l, row_top + s(24), inner_r, row_top + s(24) + pb_desc_h }, th.text2,
                         pb_desc_line_h);
            const int thr_top = row_top + pb_row_h + s(6);
            const int stepper_h = s(26);
            const int stepper_y = thr_top + (pb_thr_h - stepper_h) / 2;
            const int plus_w = s(26), val_w = s(64), minus_w = s(26);
            st.pb_thr_plus = RECT{ inner_r - plus_w, stepper_y, inner_r, stepper_y + stepper_h };
            st.pb_thr_val = RECT{ st.pb_thr_plus.left - val_w, stepper_y, st.pb_thr_plus.left, stepper_y + stepper_h };
            st.pb_thr_minus = RECT{ st.pb_thr_val.left - minus_w, stepper_y, st.pb_thr_val.left,
                                    stepper_y + stepper_h };
            const int label_right = st.pb_thr_minus.left - s(16);
            c.text(fonts().body, L"Contention threshold", RECT{ inner_l, thr_top, label_right, thr_top + s(22) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            c.text(fonts().small, L"System CPU percentage that counts as high load (30\u201399%).",
                   RECT{ inner_l, thr_top + s(18), label_right, thr_top + s(36) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            paint_stepper(c, st.pb_thr_minus, st.pb_thr_val, st.pb_thr_plus,
                          std::to_wstring(cfg.probalance_threshold) + L"%", mouse_pos(), cfg.probalance_enabled);
        }
        y += pb_h + card_gap;
    }

    // ---- Integration: Desktop/Start Menu shortcuts + Explorer shell -------
    {
        const RECT card{ card_l, y, card_r, y + card_h(3) };
        if (draw_card_bg(card, L"Integration")) {
            const wchar_t* titles[3] = { L"Desktop shortcut", L"Start Menu shortcut",
                                         L"Integrate with Explorer" };
            const wchar_t* descs[3] = {
                L"Create a Desktop shortcut for this user; removing also deletes our all-users shortcut.",
                L"Create a Start Menu shortcut for this user; removing also deletes our all-users shortcut.",
                L"Add LightTaskMgr to the Explorer right-click menu (installs the sparse shell extension)."
            };
            const bool values[3] = { st.desktop_shortcut_enabled, st.start_menu_shortcut_enabled,
                                     st.shell_integration_enabled };
            int ry = body_top(card);
            for (int i = 0; i < 3; ++i) {
                const RECT row{ inner_l, ry, inner_r, ry + row_h };
                const RECT box = toggle_box_at(ry, s(26));
                st.toggle_rows_integration[i] = row;
                st.toggle_boxes_integration[i] = box;
                if (rect_contains(row, mouse_pos()))
                    c.round_fill(inner_l - s(6), ry + s(1), inner_r + s(6), ry + row_h - s(1), s(6),
                                 style_hover_card(th));
                paint_toggle_row(c, RECT{ inner_l, ry, inner_r, ry + s(26) }, box, titles[i], values[i]);
                c.text(fonts().small, descs[i],
                       RECT{ inner_l, ry + s(24), inner_r, ry + s(44) },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
                ry += row_h;
            }
        }
        y += card_h(3) + card_gap;
    }

    // ---- Data (N4 storage/integration) ------------------------------------
    {
        const RECT card{ card_l, y, card_r, y + card_h(1) };
        if (draw_card_bg(card, L"Data")) {
            const int ry = body_top(card);
            const std::wstring btn_label = L"Open data folder";
            const int bw = std::max(s(132), static_cast<int>(c.text_size(fonts().button, btn_label).cx) + s(28));
            const int bh = s(30);
            const int btop = ry + (row_h - bh) / 2;
            st.btn_open_data = RECT{ inner_r - bw, btop, inner_r, btop + bh };
            const int text_right = st.btn_open_data.left - s(16);
            c.text(fonts().body, L"Data folder", RECT{ inner_l, ry + s(2), text_right, ry + s(24) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            const std::wstring dir = setp_data_dir();
            const std::wstring shown = ellipsize_middle(c, fonts().small, dir, std::max(s(40), text_right - inner_l));
            c.text(fonts().small, shown, RECT{ inner_l, ry + s(24), text_right, ry + s(44) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            paint_btn(c, st.btn_open_data, btn_label, ButtonKind::Neutral,
                      rect_contains(st.btn_open_data, mouse_pos()));
        }
        y += card_h(1) + card_gap;
    }

    // ---- Updates (second-to-last, immediately before About) --------------
    {
        const RECT card{ card_l, y, card_r, y + card_h(1) };
        if (draw_card_bg(card, L"Updates")) {
            const int ry = body_top(card);
            const int bh = s(30);
            const int btop = ry + (row_h - bh) / 2;
            static const wchar_t* const kUpdateLabels[] = { L"Check for updates", L"Download & install",
                                                            L"Checking...", L"Downloading...", L"Installing..." };
            int bw = s(132);
            for (const wchar_t* label : kUpdateLabels)
                bw = std::max(bw, static_cast<int>(c.text_size(fonts().button, label).cx) + s(28));
            st.btn_update = RECT{ inner_r - bw, btop, inner_r, btop + bh };
            const int text_right = st.btn_update.left - s(16);
            c.text(fonts().body, L"LightTaskMgr updates", RECT{ inner_l, ry + s(2), text_right, ry + s(24) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            const std::wstring default_status =
                L"Current version v" LIGHTTASKMGR_VERSION_WIDE L". Check GitHub for the latest release.";
            const std::wstring& desc = update_status_.empty() ? default_status : update_status_;
            c.text(fonts().small, desc, RECT{ inner_l, ry + s(24), text_right, ry + s(44) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   update_state_ == UpdateUiState::Error ? th.bad : th.text2);
            std::wstring btn_label = L"Check for updates";
            bool busy = false;
            switch (update_state_) {
            case UpdateUiState::Checking:
                btn_label = L"Checking...";
                busy = true;
                break;
            case UpdateUiState::Downloading:
                btn_label = L"Downloading...";
                busy = true;
                break;
            case UpdateUiState::Installing:
                btn_label = L"Installing...";
                busy = true;
                break;
            case UpdateUiState::Available:
                btn_label = L"Download & install";
                break;
            default:
                break;
            }
            paint_btn(c, st.btn_update, btn_label, ButtonKind::Accent,
                      rect_contains(st.btn_update, mouse_pos()), busy);
        }
        y += card_h(1) + card_gap;
    }

    // ---- About (last) -----------------------------------------------------
    {
        const RECT card{ card_l, y, card_r, y + about_h };
        if (draw_card_bg(card, L"About")) {
            int ty = body_top(card);
            c.text(fonts().body, L"LightTaskMgr v" LIGHTTASKMGR_VERSION_WIDE,
                   RECT{ inner_l, ty, inner_r, ty + line_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text);
            ty += line_h;
            c.text(fonts().small, L"Created by Daniel Khadour \u00B7 MIT License",
                   RECT{ inner_l, ty, inner_r, ty + line_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            ty += line_h;
            c.text(fonts().small, L"Lightweight native task manager for Windows. No telemetry, no network calls.",
                   RECT{ inner_l, ty, inner_r, ty + line_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            ty += line_h;
            c.text(fonts().small, L"Third-party: none (Windows APIs; LightLink is part of LightSuite).",
                   RECT{ inner_l, ty, inner_r, ty + line_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, th.text2);
            ty += line_h + s(8);
            static const wchar_t kAboutRepoLabel[] = L"LightTaskMgr on GitHub";
            const int bw = std::max(s(96), static_cast<int>(c.text_size(fonts().button, kAboutRepoLabel).cx) +
                                             s(24));
            st.btn_about = RECT{ inner_r - bw, ty, inner_r, ty + about_btn_h };
            const bool hovered = rect_contains(st.btn_about, mouse_pos());
            const bool pressed = hovered && st.btn_about_pressed;
            paint_btn(c, st.btn_about, kAboutRepoLabel, ButtonKind::Neutral, hovered, false, pressed,
                      false);
            ty += about_btn_h;
        }
        y += about_h;
    }

    c.clear_clip();

    // ---- scrollbar --------------------------------------------------------
    if (st.content_h > view_h) {
        st.scroll_thumb = scrollbar_thumb_rect(st.scroll_track, st.content_h, view_h, st.scroll);
        const RECT hit_zone{ area.right - s(20), area.top, area.right, area.bottom };
        const bool hover = rect_contains(hit_zone, mouse_pos());
        draw_scrollbar(c, st.scroll_track, st.content_h, view_h, st.scroll, hover, st.drag_scroll, th);
    } else {
        st.scroll_thumb = RECT{};
    }
}

bool MainWindow::mouse_settings_down(POINT pt, bool right_button)
{
    if (right_button)
        return false;
    SettingsViewState& st = settings_view_;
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
                setp_clamp_scroll(st);
            }
            return true;
        }
    }
    if (!rect_contains(st.area, pt))
        return false;

    if (st.btn_about.right > st.btn_about.left && rect_contains(st.btn_about, pt)) {
        st.btn_about_pressed = true;
        return true;
    }
    st.btn_about_pressed = false;
    if (st.btn_update.right > st.btn_update.left && rect_contains(st.btn_update, pt)) {
        settings_update_action();
        return true;
    }
    core::Settings& cfg = settings();
    for (int i = 0; i < 3; ++i) {
        if (st.pills_theme[i].right > st.pills_theme[i].left && rect_contains(st.pills_theme[i], pt)) {
            cfg.theme_mode = i;
            apply_theme_mode(i);
            persist_settings();
            return true;
        }
    }
    static const int kRefreshMs[3] = { 500, 1000, 2000 };
    for (int i = 0; i < 3; ++i) {
        if (st.pills_refresh[i].right > st.pills_refresh[i].left && rect_contains(st.pills_refresh[i], pt)) {
            cfg.refresh_ms = kRefreshMs[i];
            persist_settings();
            return true;
        }
    }
    for (int i = 0; i < 5; ++i) {
        if (st.toggle_rows[i].right > st.toggle_rows[i].left && rect_contains(st.toggle_rows[i], pt)) {
            if (i == 4) {
                do_autostart_toggle();
                return true;
            }
            switch (i) {
            case 0: cfg.confirm_end_task = !cfg.confirm_end_task; break;
            case 1: cfg.minimize_to_tray = !cfg.minimize_to_tray; break;
            case 2:
                cfg.show_tray = !cfg.show_tray;
                sync_tray_visibility();
                break;
            case 3: cfg.alerts_enabled = !cfg.alerts_enabled; break;
            default: break;
            }
            persist_settings();
            return true;
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (st.toggle_rows_integration[i].right > st.toggle_rows_integration[i].left &&
            rect_contains(st.toggle_rows_integration[i], pt)) {
            if (i == 0)
                do_shortcut_toggle(true);
            else if (i == 1)
                do_shortcut_toggle(false);
            else
                do_shell_integration_toggle();
            return true;
        }
    }
    if (st.toggle_row_probalance.right > st.toggle_row_probalance.left && rect_contains(st.toggle_row_probalance, pt)) {
        cfg.probalance_enabled = !cfg.probalance_enabled;
        persist_settings();
        if (!cfg.probalance_enabled) {
            // Turning ProBalance off restores any restrained priorities immediately.
            automation_tick(0, 0);
        }
        set_status(cfg.probalance_enabled ? L"ProBalance enabled. Background apps may be throttled under high CPU load."
                                          : L"ProBalance disabled. Restrained priorities restored.");
        return true;
    }
    if (st.pb_thr_minus.right > st.pb_thr_minus.left && rect_contains(st.pb_thr_minus, pt)) {
        if (!cfg.probalance_enabled)
            return true;
        if (cfg.probalance_threshold > core::kProbalanceThresholdMin) {
            cfg.probalance_threshold =
                std::max(core::kProbalanceThresholdMin, cfg.probalance_threshold - core::kProbalanceThresholdStep);
            persist_settings();
        }
        return true;
    }
    if (st.pb_thr_plus.right > st.pb_thr_plus.left && rect_contains(st.pb_thr_plus, pt)) {
        if (!cfg.probalance_enabled)
            return true;
        if (cfg.probalance_threshold < core::kProbalanceThresholdMax) {
            cfg.probalance_threshold =
                std::min(core::kProbalanceThresholdMax, cfg.probalance_threshold + core::kProbalanceThresholdStep);
            persist_settings();
        }
        return true;
    }
    if (st.toggle_row_taskmgr.right > st.toggle_row_taskmgr.left && rect_contains(st.toggle_row_taskmgr, pt)) {
        do_taskmgr_replace(taskmgr_replace().state != TaskMgrReplaceState::Enabled);
        return true;
    }
    if (st.btn_open_data.right > st.btn_open_data.left && rect_contains(st.btn_open_data, pt)) {
        do_open_location(setp_data_dir());
        return true;
    }
    return false;
}

bool MainWindow::mouse_settings_up(POINT pt)
{
    SettingsViewState& st = settings_view_;
    st.drag_scroll = false;
    if (st.btn_about_pressed) {
        st.btn_about_pressed = false;
        if (rect_contains(st.btn_about, pt)) {
            std::wstring error;
            if (!open_external_url(L"https://github.com/LightSuite/LightTaskMgr", error))
                set_status(error.empty() ? L"Could not open the link." : error);
            return true;
        }
    }
    return false;
}

bool MainWindow::mouse_settings_move(POINT pt)
{
    SettingsViewState& st = settings_view_;
    if (!st.drag_scroll)
        return false;
    setp_drag_to(st, pt);
    return true;
}

bool MainWindow::wheel_settings(int delta, POINT pt)
{
    SettingsViewState& st = settings_view_;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(st.area, pt))
        return false;
    const int view_h = std::max(1, static_cast<int>(st.area.bottom - st.area.top));
    if (st.content_h <= view_h)
        return false;
    st.scroll -= lines * s(setp_kWheelStep);
    setp_clamp_scroll(st);
    return true;
}

bool MainWindow::key_settings_down(UINT vk, bool ctrl, bool shift)
{
    (void)vk;
    (void)ctrl;
    (void)shift;
    return false;
}
