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
