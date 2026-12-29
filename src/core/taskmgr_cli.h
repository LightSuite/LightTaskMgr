#pragma once

#include <cwctype>
#include <string>
#include <vector>

// Task Manager integration quick-toggle CLI + setup shortcut specs (pure).
namespace core {

enum class TaskMgrCliAction { None, Enable, Disable };

inline constexpr wchar_t kTaskMgrOnFlag[] = L"--taskmgr-on";
inline constexpr wchar_t kTaskMgrOffFlag[] = L"--taskmgr-off";
inline constexpr wchar_t kTaskMgrOnShortcutName[] = L"LightTaskMgr (ON)";
inline constexpr wchar_t kTaskMgrOffShortcutName[] = L"LightTaskMgr (OFF)";
inline constexpr wchar_t kTaskMgrOnShortcutDesc[] = L"Open LightTaskMgr instead of Windows Task Manager";
inline constexpr wchar_t kTaskMgrOffShortcutDesc[] = L"Restore Windows Task Manager";

struct TaskMgrCliResult {
    bool ok = false;
    bool dev_blocked = false;
    int exit_code = 0; // 0 = success, 1 = failed/conflict, 2 = blocked in DEV
    std::wstring message;
};

// Parses argv (without argv[0]); --taskmgr-on enables, --taskmgr-off disables
// (case-insensitive, last matching flag wins, unknown args ignored).
inline TaskMgrCliAction parse_taskmgr_cli_action(const std::vector<std::wstring>& args)
{
    TaskMgrCliAction action = TaskMgrCliAction::None;
    for (const std::wstring& raw : args) {
        size_t a = 0, b = raw.size();
        while (a < b && std::iswspace(raw[a]))
            ++a;
        while (b > a && std::iswspace(raw[b - 1]))
            --b;
        std::wstring arg;
        arg.reserve(b - a);
        for (size_t i = a; i < b; ++i)
            arg.push_back(static_cast<wchar_t>(std::towlower(raw[i])));
        if (arg == kTaskMgrOnFlag)
            action = TaskMgrCliAction::Enable;
        else if (arg == kTaskMgrOffFlag)
            action = TaskMgrCliAction::Disable;
    }
    return action;
}

inline const wchar_t* taskmgr_cli_flag(TaskMgrCliAction action)
{
    switch (action) {
    case TaskMgrCliAction::Enable: return kTaskMgrOnFlag;
    case TaskMgrCliAction::Disable: return kTaskMgrOffFlag;
    default: return L"";
    }
}

inline TaskMgrCliResult taskmgr_cli_result(TaskMgrCliAction action, bool ok, bool dev_blocked,
                                           const std::wstring& detail)
{
    TaskMgrCliResult r;
    if (action == TaskMgrCliAction::None)
        return r;
    if (dev_blocked) {
        r.dev_blocked = true;
        r.exit_code = 2;
        r.message = L"Task Manager integration is blocked in the DEV sandbox.";
        return r;
    }
    r.ok = ok;
    r.exit_code = ok ? 0 : 1;
    if (!detail.empty())
        r.message = detail;
    else if (ok)
        r.message = action == TaskMgrCliAction::Enable ? L"Task Manager opens LightTaskMgr."
                                                       : L"Task Manager still opens Windows Task Manager.";
    else
        r.message = L"Could not update the Task Manager integration.";
    return r;
}

// Start Menu quick-toggle shortcuts installed alongside the app shortcuts.
struct IntegrationShortcut {
    std::wstring name;        // shortcut file stem: "LightTaskMgr (ON)" / "LightTaskMgr (OFF)"
    std::wstring arguments;   // --taskmgr-on / --taskmgr-off
    std::wstring description; // shell link description
};

inline std::vector<IntegrationShortcut> integration_shortcuts()
{
    return {
        IntegrationShortcut{ kTaskMgrOnShortcutName, kTaskMgrOnFlag, kTaskMgrOnShortcutDesc },
        IntegrationShortcut{ kTaskMgrOffShortcutName, kTaskMgrOffFlag, kTaskMgrOffShortcutDesc },
    };
}

} // namespace core
