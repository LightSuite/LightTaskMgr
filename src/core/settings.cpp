#include "settings.h"

#include <algorithm>
#include <cwctype>

namespace core {
namespace {

bool clamp_int(int& v, int lo, int hi)
{
    if (v < lo) {
        v = lo;
        return true;
    }
    if (v > hi) {
        v = hi;
        return true;
    }
    return false;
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

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

bool parse_int(const std::wstring& text, int& out)
{
    const std::wstring t = trim_copy(text);
    if (t.empty())
        return false;
    wchar_t* end = nullptr;
    const long v = std::wcstol(t.c_str(), &end, 10);
    if (end == t.c_str() || *end != L'\0')
        return false;
    out = static_cast<int>(v);
    return true;
}

bool parse_bool(const std::wstring& text, bool& out)
{
    const std::wstring t = lower_copy(trim_copy(text));
    if (t == L"1" || t == L"true" || t == L"yes" || t == L"on") {
        out = true;
        return true;
    }
    if (t == L"0" || t == L"false" || t == L"no" || t == L"off") {
        out = false;
        return true;
    }
    return false;
}

std::wstring serialize_int_list(const int* values, int count)
{
    std::wstring out;
    for (int i = 0; i < count; ++i) {
        if (i > 0)
            out.push_back(L',');
        out += std::to_wstring(values[i]);
    }
    return out;
}

bool parse_int_list(const std::wstring& text, int* out, int count, int lo, int hi)
{
    int parsed[16] = {};
    if (count <= 0 || count > 16)
        return false;
    int n = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t comma = text.find(L',', pos);
        if (comma == std::wstring::npos)
            comma = text.size();
        const std::wstring token = trim_copy(text.substr(pos, comma - pos));
        int v = 0;
        if (n >= count || !parse_int(token, v) || v < lo || v > hi)
            return false;
        parsed[n++] = v;
        if (comma == text.size())
            break;
        pos = comma + 1;
    }
    if (n != count)
        return false;
    for (int i = 0; i < count; ++i)
        out[i] = parsed[i];
    return true;
}

} // namespace

std::wstring settings_serialize(const Settings& settings)
{
    std::wstring out;
    out += L"[settings]\r\n";
    out += L"theme_mode=" + std::to_wstring(settings.theme_mode) + L"\r\n";
    out += L"refresh_ms=" + std::to_wstring(settings.refresh_ms) + L"\r\n";
    out += std::wstring(L"confirm_end_task=") + (settings.confirm_end_task ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"minimize_to_tray=") + (settings.minimize_to_tray ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"show_tray=") + (settings.show_tray ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"alerts_enabled=") + (settings.alerts_enabled ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"always_on_top=") + (settings.always_on_top ? L"1" : L"0") + L"\r\n";
    out += L"window_w=" + std::to_wstring(settings.window_w) + L"\r\n";
    out += L"window_h=" + std::to_wstring(settings.window_h) + L"\r\n";
    out += L"window_x=" + std::to_wstring(settings.window_x) + L"\r\n";
    out += L"window_y=" + std::to_wstring(settings.window_y) + L"\r\n";
    out += std::wstring(L"window_position_set=") + (settings.window_position_set ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"window_maximized=") + (settings.window_maximized ? L"1" : L"0") + L"\r\n";
    out += L"nav_page=" + std::to_wstring(settings.nav_page) + L"\r\n";
    out += L"process_sort_key=" + std::to_wstring(settings.process_sort_key) + L"\r\n";
    out += std::wstring(L"process_sort_desc=") + (settings.process_sort_desc ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"process_sort_explicit=") + (settings.process_sort_explicit ? L"1" : L"0") + L"\r\n";
    out += L"detail_sort_key=" + std::to_wstring(settings.detail_sort_key) + L"\r\n";
    out += std::wstring(L"detail_sort_desc=") + (settings.detail_sort_desc ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"perf_show_kernel=") + (settings.perf_show_kernel ? L"1" : L"0") + L"\r\n";
    out += L"perf_cpu_mode=" + std::to_wstring(settings.perf_cpu_mode) + L"\r\n";
    out += L"perf_cpu_core=" + std::to_wstring(settings.perf_cpu_core) + L"\r\n";
    out += std::wstring(L"perf_all_graphs=") + (settings.perf_all_graphs ? L"1" : L"0") + L"\r\n";
    out += L"process_col_mask=" + std::to_wstring(settings.process_col_mask) + L"\r\n";
    out += L"process_col_widths=" + serialize_int_list(settings.process_col_widths, 9) + L"\r\n";
    out += L"process_col_order=" + serialize_int_list(settings.process_col_order, 9) + L"\r\n";
    out += L"detail_col_mask=" + std::to_wstring(settings.detail_col_mask) + L"\r\n";
    out += L"detail_col_widths=" + serialize_int_list(settings.detail_col_widths, 13) + L"\r\n";
    out += L"detail_col_order=" + serialize_int_list(settings.detail_col_order, 13) + L"\r\n";
    out += std::wstring(L"process_tree_mode=") + (settings.process_tree_mode ? L"1" : L"0") + L"\r\n";
    out += std::wstring(L"process_tree_expand_set=") + (settings.process_tree_expand_set ? L"1" : L"0") + L"\r\n";
    out += L"process_tree_expanded=" + settings.process_tree_expanded + L"\r\n";
    out += std::wstring(L"probalance_enabled=") + (settings.probalance_enabled ? L"1" : L"0") + L"\r\n";
    out += L"probalance_threshold=" + std::to_wstring(settings.probalance_threshold) + L"\r\n";
    out += L"rules=" + rules_serialize(settings.rules) + L"\r\n";
    return out;
}

bool settings_parse(const std::wstring& text, Settings& out)
{
    bool applied_any = false;
    bool process_mask_parsed = false;
    bool process_cols_legacy = false;
    bool process_cols_current = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find(L'\n', pos);
        if (nl == std::wstring::npos)
            nl = text.size();
        std::wstring line = text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        pos = nl + 1;

        const std::wstring trimmed = trim_copy(line);
        if (trimmed.empty() || trimmed[0] == L';' || trimmed[0] == L'#')
            continue;
        if (trimmed.front() == L'[') {
            // Section headers are accepted and ignored; keys are flat.
            continue;
        }
        const size_t eq = trimmed.find(L'=');
        if (eq == std::wstring::npos)
            continue;
        const std::wstring key = lower_copy(trim_copy(trimmed.substr(0, eq)));
        const std::wstring value = trim_copy(trimmed.substr(eq + 1));

        int iv = 0;
        bool bv = false;
        if (key == L"theme_mode" && parse_int(value, iv) && iv >= 0 && iv <= 2) {
            out.theme_mode = iv;
            applied_any = true;
        } else if (key == L"refresh_ms" && parse_int(value, iv) &&
                   (iv == 500 || iv == 1000 || iv == 2000)) {
            out.refresh_ms = iv;
            applied_any = true;
        } else if (key == L"confirm_end_task" && parse_bool(value, bv)) {
            out.confirm_end_task = bv;
            applied_any = true;
        } else if (key == L"minimize_to_tray" && parse_bool(value, bv)) {
            out.minimize_to_tray = bv;
            applied_any = true;
        } else if (key == L"show_tray" && parse_bool(value, bv)) {
            out.show_tray = bv;
            applied_any = true;
        } else if (key == L"alerts_enabled" && parse_bool(value, bv)) {
            out.alerts_enabled = bv;
            applied_any = true;
        } else if (key == L"always_on_top" && parse_bool(value, bv)) {
            out.always_on_top = bv;
            applied_any = true;
        } else if (key == L"window_w" && parse_int(value, iv) && iv >= 400 && iv <= 10000) {
            out.window_w = iv;
            applied_any = true;
        } else if (key == L"window_h" && parse_int(value, iv) && iv >= 300 && iv <= 10000) {
            out.window_h = iv;
            applied_any = true;
        } else if (key == L"window_x" && parse_int(value, iv) && iv >= -100000 && iv <= 100000) {
            out.window_x = iv;
            applied_any = true;
        } else if (key == L"window_y" && parse_int(value, iv) && iv >= -100000 && iv <= 100000) {
            out.window_y = iv;
            applied_any = true;
        } else if (key == L"window_position_set" && parse_bool(value, bv)) {
            out.window_position_set = bv;
            applied_any = true;
        } else if (key == L"window_maximized" && parse_bool(value, bv)) {
            out.window_maximized = bv;
            applied_any = true;
        } else if (key == L"nav_page" && parse_int(value, iv) && iv >= 0 && iv <= 64) {
            out.nav_page = iv;
            applied_any = true;
        } else if (key == L"process_sort_key" && parse_int(value, iv) && iv >= 0 && iv <= 14) {
            out.process_sort_key = iv;
            applied_any = true;
        } else if (key == L"process_sort_desc" && parse_bool(value, bv)) {
            out.process_sort_desc = bv;
            applied_any = true;
        } else if (key == L"process_sort_explicit" && parse_bool(value, bv)) {
            out.process_sort_explicit = bv;
            applied_any = true;
        } else if (key == L"detail_sort_key" && parse_int(value, iv) && iv >= 0 && iv <= 12) {
            out.detail_sort_key = iv;
            applied_any = true;
        } else if (key == L"detail_sort_desc" && parse_bool(value, bv)) {
            out.detail_sort_desc = bv;
            applied_any = true;
        } else if (key == L"perf_show_kernel" && parse_bool(value, bv)) {
            out.perf_show_kernel = bv;
            applied_any = true;
        } else if (key == L"perf_cpu_mode" && parse_int(value, iv) && iv >= 0 && iv <= 2) {
            out.perf_cpu_mode = iv;
            applied_any = true;
        } else if (key == L"perf_cpu_core" && parse_int(value, iv) && iv >= 0 && iv < 64) {
            out.perf_cpu_core = iv;
            applied_any = true;
        } else if (key == L"perf_all_graphs" && parse_bool(value, bv)) {
            out.perf_all_graphs = bv;
            applied_any = true;
        } else if (key == L"process_col_mask" && parse_int(value, iv) && iv >= 1 && iv <= 0x1FF) {
            out.process_col_mask = static_cast<uint32_t>(iv) | 1u; // Name is always visible
            process_mask_parsed = true;
            applied_any = true;
        } else if (key == L"process_col_widths") {
            int widths9[9] = {};
            int widths7[7] = {};
            if (parse_int_list(value, widths9, 9, 0, 4000)) {
                for (int i = 0; i < 9; ++i)
                    out.process_col_widths[i] = widths9[i];
                process_cols_current = true;
                applied_any = true;
            } else if (parse_int_list(value, widths7, 7, 0, 4000)) {
                // Legacy 7-column layout: [Name, Status, CPU, Mem, Disk,
                // Net, GPU] -> drop Status width, keep the rest, new columns
                // use their defaults.
                for (int i = 0; i < 9; ++i)
                    out.process_col_widths[i] = 0;
                out.process_col_widths[0] = widths7[0];
                for (int i = 2; i < 7; ++i)
                    out.process_col_widths[i] = widths7[i];
                process_cols_legacy = true;
                applied_any = true;
            }
        } else if (key == L"process_col_order") {
            int order9[9] = {};
            int order7[7] = {};
            if (parse_int_list(value, order9, 9, 0, 8)) {
                bool seen[9] = {};
                bool ok = true;
                for (int i = 0; i < 9; ++i) {
                    if (order9[i] < 0 || order9[i] >= 9 || seen[order9[i]]) {
                        ok = false;
                        break;
                    }
                    seen[order9[i]] = true;
                }
                if (ok) {
                    for (int i = 0; i < 9; ++i)
                        out.process_col_order[i] = order9[i];
                    process_cols_current = true;
                    applied_any = true;
                }
            } else if (parse_int_list(value, order7, 7, 0, 6)) {
                bool seen[7] = {};
                bool ok = true;
                for (int i = 0; i < 7; ++i) {
                    if (order7[i] < 0 || order7[i] >= 7 || seen[order7[i]]) {
                        ok = false;
                        break;
                    }
                    seen[order7[i]] = true;
                }
                if (ok) {
                    for (int i = 0; i < 7; ++i)
                        out.process_col_order[i] = order7[i];
                    out.process_col_order[7] = 7;
                    out.process_col_order[8] = 8;
                    process_cols_legacy = true;
                    applied_any = true;
                }
            }
        } else if (key == L"detail_col_mask" && parse_int(value, iv) && iv >= 1 && iv <= 0x1FFF) {
            out.detail_col_mask = static_cast<uint32_t>(iv) | 1u; // Name is always visible
            applied_any = true;
        } else if (key == L"detail_col_widths") {
            int widths[13] = {};
            if (parse_int_list(value, widths, 13, 0, 4000)) {
                for (int i = 0; i < 13; ++i)
                    out.detail_col_widths[i] = widths[i];
                applied_any = true;
            }
        } else if (key == L"detail_col_order") {
            int order[13] = {};
            if (parse_int_list(value, order, 13, 0, 12)) {
                bool seen[13] = {};
                bool ok = true;
                for (int i = 0; i < 13; ++i) {
                    if (order[i] < 0 || order[i] >= 13 || seen[order[i]]) {
                        ok = false;
                        break;
                    }
                    seen[order[i]] = true;
                }
                if (ok) {
                    for (int i = 0; i < 13; ++i)
                        out.detail_col_order[i] = order[i];
                    applied_any = true;
                }
            }
        } else if (key == L"process_tree_mode" && parse_bool(value, bv)) {
            out.process_tree_mode = bv;
            applied_any = true;
        } else if (key == L"process_tree_expand_set" && parse_bool(value, bv)) {
            out.process_tree_expand_set = bv;
            applied_any = true;
        } else if (key == L"process_tree_expanded") {
            out.process_tree_expanded = value;
            applied_any = true;
        } else if (key == L"probalance_enabled" && parse_bool(value, bv)) {
            out.probalance_enabled = bv;
            applied_any = true;
        } else if (key == L"probalance_threshold" && parse_int(value, iv) &&
                   iv >= kProbalanceThresholdMin && iv <= kProbalanceThresholdMax) {
            out.probalance_threshold = iv;
            applied_any = true;
        } else if (key == L"rules") {
            std::vector<Rule> rules;
            if (rules_parse(value, rules)) {
                out.rules = std::move(rules);
                applied_any = true;
            }
        }
    }
    // Processes columns: the retired Status slot (bit 1) must never be
    // persisted visible. Older layouts (or a mask without a current 9-column
    // layout) get the two new columns enabled so they show up after upgrade.
    out.process_col_mask &= 0x1FFu;
    out.process_col_mask &= ~(1u << 1);
    out.process_col_mask |= 1u;
    if (process_cols_legacy || (process_mask_parsed && !process_cols_current))
        out.process_col_mask |= (1u << 7) | (1u << 8);
    // Rules are parsed into a transient vector; drop capacity slack left on
    // the persistent settings copy after shrinking/replacing the rule list.
    if (out.rules.capacity() > out.rules.size() + 8)
        out.rules.shrink_to_fit();
    return applied_any;
}

WindowPlacement clamp_window_placement(WindowPlacement p, int work_left, int work_top, int work_right,
                                       int work_bottom)
{
    const int work_w = std::max(1, work_right - work_left);
    const int work_h = std::max(1, work_bottom - work_top);
    clamp_int(p.w, 900, 6000);
    clamp_int(p.h, 600, 4000);
    if (p.w > work_w)
        p.w = work_w;
    if (p.h > work_h)
        p.h = work_h;
    if (!p.position_set) {
        p.x = work_left + (work_w - p.w) / 2;
        p.y = work_top + (work_h - p.h) / 2;
        p.position_set = true;
    } else {
        clamp_int(p.x, work_left, std::max(work_left, work_right - p.w));
        clamp_int(p.y, work_top, std::max(work_top, work_bottom - p.h));
    }
    return p;
}

} // namespace core
