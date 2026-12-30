#include "task_scheduler.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <taskschd.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "util.h"

namespace {

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr()
    {
        if (p)
            p->Release();
    }
    T* operator->() const { return p; }
    T* get() const { return p; }
    void reset()
    {
        if (p) {
            p->Release();
            p = nullptr;
        }
    }
};

struct Bstr {
    BSTR p = nullptr;
    Bstr() = default;
    explicit Bstr(const std::wstring& s)
        : p(SysAllocStringLen(s.data(), static_cast<UINT>(s.size())))
    {
    }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr()
    {
        if (p)
            SysFreeString(p);
    }
    operator BSTR() const { return p; }
    bool valid() const { return p != nullptr; }
};

std::wstring hresult_text(HRESULT hr)
{
    wchar_t hex[16] = {};
    swprintf(hex, 16, L"0x%08lX", static_cast<unsigned long>(hr));
    std::wstring message;
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        DWORD code = HRESULT_CODE(hr);
        if (code != 0)
            message = format_win_error(code);
    } else {
        wchar_t buf[512] = {};
        DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                 static_cast<DWORD>(hr), 0, buf, 512, nullptr);
        if (n > 0) {
            while (n > 0 && (buf[n - 1] == L'\r' || buf[n - 1] == L'\n' || buf[n - 1] == L' '))
                --n;
            message.assign(buf, n);
        }
    }
    if (message.empty())
        return hex;
    return std::wstring(hex) + L": " + message;
}

bool is_not_found(HRESULT hr)
{
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        DWORD code = HRESULT_CODE(hr);
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            return true;
    }
    return false;
}

// Connects to the local Task Scheduler service. Caller must have COM initialized.
bool connect_service(ComPtr<ITaskService>& service, std::wstring& error)
{
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                  reinterpret_cast<void**>(&service.p));
    if (FAILED(hr) || !service.p) {
        error = L"Could not connect to Task Scheduler: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    VARIANT empty;
    VariantInit(&empty);
    hr = service.p->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        error = L"Could not connect to Task Scheduler: " + hresult_text(hr);
        service.reset();
        return false;
    }
    return true;
}

bool get_root_folder(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& folder, std::wstring& error)
{
    if (!connect_service(service, error))
        return false;
    Bstr root(L"\\");
    if (!root.valid()) {
        error = L"Out of memory.";
        return false;
    }
    HRESULT hr = service.p->GetFolder(root, &folder.p);
    if (FAILED(hr) || !folder.p) {
        error = L"Could not open the Task Scheduler root folder: " +
                hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    return true;
}

} // namespace

bool task_launch_run(const std::wstring& exe_path, std::wstring& error)
{
    error.clear();
    if (ltm_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (exe_path.empty()) {
        error = L"Executable path is empty.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;
    Bstr task_name(L"LightTaskMgr Launch");
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }
    ComPtr<IRegisteredTask> task;
    HRESULT hr = folder->GetTask(task_name, &task.p);
    if (FAILED(hr) || !task.p) {
        error = is_not_found(hr) ? L"The elevated launch task is not installed."
                                  : L"Could not open the elevated launch task: " +
                                        hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    ComPtr<ITaskDefinition> def;
    hr = task.p->get_Definition(&def.p);
    if (FAILED(hr) || !def.p) {
        error = L"Could not read the elevated launch task: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    ComPtr<IPrincipal> principal;
    if (FAILED(def.p->get_Principal(&principal.p)) || !principal.p) {
        error = L"Could not validate the elevated launch task principal.";
        return false;
    }
    TASK_RUNLEVEL_TYPE level = TASK_RUNLEVEL_LUA;
    if (FAILED(principal.p->get_RunLevel(&level)) || level != TASK_RUNLEVEL_HIGHEST) {
        error = L"The elevated launch task is not set to highest privileges.";
        return false;
    }
    ComPtr<IActionCollection> actions;
    if (FAILED(def.p->get_Actions(&actions.p)) || !actions.p) {
        error = L"Could not validate the elevated launch task action.";
        return false;
    }
    LONG count = 0;
    actions.p->get_Count(&count);
    bool matched = false;
    for (LONG i = 1; i <= count && !matched; ++i) {
        ComPtr<IAction> action;
        if (FAILED(actions.p->get_Item(i, &action.p)) || !action.p)
            continue;
        ComPtr<IExecAction> exec;
        if (FAILED(action.p->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec.p))) || !exec.p)
            continue;
        BSTR path = nullptr;
        BSTR args = nullptr;
        if (SUCCEEDED(exec.p->get_Path(&path)) && path && SUCCEEDED(exec.p->get_Arguments(&args))) {
            const std::wstring task_path = path;
            const std::wstring task_args = args ? args : L"";
            if (task_args.find(L"--elevated-launch") != std::wstring::npos &&
                _wcsicmp(task_path.c_str(), exe_path.c_str()) == 0)
                matched = true;
        }
        if (path)
            SysFreeString(path);
        if (args)
            SysFreeString(args);
    }
    if (!matched) {
        error = L"The elevated launch task points at a different executable.";
        return false;
    }

    VARIANT params;
    VariantInit(&params);
    ComPtr<IRunningTask> running;
    hr = task.p->Run(params, &running.p);
    if (FAILED(hr)) {
        error = L"Could not start the elevated launch task: " + hresult_text(hr);
        return false;
    }
    return true;
}

bool task_autostart_is_enabled()
{
    if (ltm_dev_mode())
        return false;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    std::wstring error;
    if (!get_root_folder(service, folder, error))
        return false;
    Bstr task_name(L"LightTaskMgr Autostart");
    if (!task_name.valid())
        return false;
    ComPtr<IRegisteredTask> task;
    const HRESULT hr = folder->GetTask(task_name, &task.p);
    if (FAILED(hr) || !task.p)
        return false;
    VARIANT_BOOL enabled = VARIANT_TRUE;
    if (SUCCEEDED(task.p->get_Enabled(&enabled)))
        return enabled != VARIANT_FALSE;
    return true;
}

bool task_autostart_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error)
{
    error.clear();
    if (ltm_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (enable && exe_path.empty()) {
        error = L"Executable path is empty.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;
    Bstr task_name(L"LightTaskMgr Autostart");
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }
    if (!enable) {
        const HRESULT hr = folder->DeleteTask(task_name, 0);
        if (FAILED(hr) && !is_not_found(hr)) {
            error = L"Could not delete the startup task: " + hresult_text(hr);
            return false;
        }
        return true;
    }
    if (!is_user_elevated()) {
        error = L"Run LightTaskMgr as administrator to update autostart.";
        return false;
    }

    ComPtr<ITaskDefinition> def;
    HRESULT hr = service.p->NewTask(0, &def.p);
    if (FAILED(hr) || !def.p) {
        error = L"Could not create the startup task definition: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    ComPtr<IRegistrationInfo> info;
    if (SUCCEEDED(def.p->get_RegistrationInfo(&info.p)) && info.p) {
        Bstr author(L"LightTaskMgr");
        if (author.valid())
            info.p->put_Author(author);
        Bstr desc(L"Start LightTaskMgr minimized in the tray at sign-in.");
        if (desc.valid())
            info.p->put_Description(desc);
    }
    ComPtr<IPrincipal> principal;
    hr = def.p->get_Principal(&principal.p);
    if (FAILED(hr) || !principal.p) {
        error = L"Could not build the startup task principal.";
        return false;
    }
    auto build_failed = [&]() {
        if (error.empty())
            error = L"Could not build the startup task definition: " +
                    hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    };
    hr = principal.p->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    if (FAILED(hr))
        return build_failed();
    hr = principal.p->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
    if (FAILED(hr))
        return build_failed();
    ComPtr<ITaskSettings> settings;
    hr = def.p->get_Settings(&settings.p);
    if (FAILED(hr) || !settings.p)
        return build_failed();
    settings.p->put_Enabled(VARIANT_TRUE);
    settings.p->put_AllowDemandStart(VARIANT_TRUE);
    settings.p->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
    settings.p->put_StopIfGoingOnBatteries(VARIANT_FALSE);
    settings.p->put_StartWhenAvailable(VARIANT_TRUE);
    settings.p->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
    Bstr no_limit(L"PT0S");
    if (no_limit.valid())
        settings.p->put_ExecutionTimeLimit(no_limit);

    ComPtr<ITriggerCollection> triggers;
    hr = def.p->get_Triggers(&triggers.p);
    if (FAILED(hr) || !triggers.p)
        return build_failed();
    ComPtr<ITrigger> trigger;
    hr = triggers.p->Create(TASK_TRIGGER_LOGON, &trigger.p);
    if (FAILED(hr) || !trigger.p)
        return build_failed();
    ComPtr<ILogonTrigger> logon;
    hr = trigger.p->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(&logon.p));
    if (FAILED(hr) || !logon.p)
        return build_failed();
    wchar_t user_buf[256] = {};
    DWORD user_len = 256;
    if (GetUserNameW(user_buf, &user_len)) {
        Bstr user(user_buf);
        if (user.valid()) {
            hr = logon.p->put_UserId(user);
            if (FAILED(hr))
                return build_failed();
        }
    }
    Bstr delay(L"PT5S");
    if (delay.valid()) {
        hr = logon.p->put_Delay(delay);
        if (FAILED(hr))
            return build_failed();
    }

    ComPtr<IActionCollection> actions;
    hr = def.p->get_Actions(&actions.p);
    if (FAILED(hr) || !actions.p)
        return build_failed();
    ComPtr<IAction> action;
    hr = actions.p->Create(TASK_ACTION_EXEC, &action.p);
    if (FAILED(hr) || !action.p)
        return build_failed();
    ComPtr<IExecAction> exec;
    hr = action.p->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec.p));
    if (FAILED(hr) || !exec.p)
        return build_failed();
    Bstr path(exe_path);
    if (!path.valid())
        return build_failed();
    hr = exec.p->put_Path(path);
    if (FAILED(hr))
        return build_failed();
    Bstr arguments(L"--minimized");
    if (!arguments.valid())
        return build_failed();
    hr = exec.p->put_Arguments(arguments);
    if (FAILED(hr))
        return build_failed();
    const size_t slash = exe_path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        Bstr working(exe_path.substr(0, slash));
        if (working.valid())
            exec.p->put_WorkingDirectory(working);
    }

    folder->DeleteTask(task_name, 0);
    VARIANT user;
    VARIANT password;
    VARIANT sddl;
    VariantInit(&user);
    VariantInit(&password);
    VariantInit(&sddl);
    ComPtr<IRegisteredTask> registered;
    hr = folder->RegisterTaskDefinition(task_name, def.p, TASK_CREATE_OR_UPDATE, user, password,
                                        TASK_LOGON_INTERACTIVE_TOKEN, sddl, &registered.p);
    if (FAILED(hr)) {
        // Retry naming the current user explicitly (matches the installer's
        // elevated launch task registration).
        wchar_t user_buf[256] = L"";
        DWORD user_len = 256;
        if (GetUserNameW(user_buf, &user_len)) {
            VARIANT named_user;
            VariantInit(&named_user);
            named_user.vt = VT_BSTR;
            named_user.bstrVal = SysAllocString(user_buf);
            if (named_user.bstrVal) {
                VariantInit(&password);
                VariantInit(&sddl);
                hr = folder->RegisterTaskDefinition(task_name, def.p, TASK_CREATE_OR_UPDATE, named_user,
                                                    password, TASK_LOGON_INTERACTIVE_TOKEN, sddl,
                                                    &registered.p);
                VariantClear(&named_user);
            }
        }
    }
    if (FAILED(hr)) {
        error = L"Could not register the startup task: " + hresult_text(hr);
        return false;
    }
    return true;
}
