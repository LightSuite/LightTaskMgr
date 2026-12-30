// LightTaskMgr shell extension - ltmshellext.dll
//
// Tiny in-process COM server loaded by Explorer. It implements only
// IExplorerCommand (+ IInitializeCommand) and does exactly one thing in
// Invoke: launch LightTaskMgr.exe with the documented CLI contract.
// No task-manager or core code ever loads into Explorer.
//
// Fixed CLSID (used by the sparse package manifest and by setup):
//   {B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}
//
// CLI contract emitted here:
//   LightTaskMgr.exe --locked <path> [<path>...]
//   LightTaskMgr.exe --unlocker <path> [<path>...]
//   LightTaskMgr.exe --unlocker --action delete <path> [<path>...]
//   LightTaskMgr.exe --unlocker --action kill <path> [<path>...]
// Very long selections (folders with thousands of items) switch to
// --list "%LOCALAPPDATA%\LightTaskMgr\shellsel.txt" instead of paths.
//
// One or more filesystem items are accepted; if any item is non-filesystem or
// the selection is empty, the whole cascade (and every subcommand) is hidden
// and Invoke refuses.

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <shellapi.h>
#include <shlobj.h>
#include <initguid.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {

// The MinGW-w64 header declares IInitializeCommand with a (name, property
// bag) signature; the ExplorerCommand interface actually used by Explorer
// is Initialize(IShellItemArray*) under the same IID
// {85075ACF-231F-40EA-9610-D26B7B58F638}. Define the real shape locally so
// the vtable slot Explorer calls matches.
MIDL_INTERFACE("85075acf-231f-40ea-9610-d26b7b58f638")
ILightTaskMgrInitializeCommand : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Initialize(IShellItemArray* psiItemArray) = 0;
};

class ExplorerCommandEnum;
// {B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}
const GUID kClsidLightTaskMgrShell = {
    0xb7e4f2a1, 0x6c3d, 0x4f8e, {0x9a, 0x2b, 0x5d, 0x1c, 0x7e, 0x8f, 0x3a, 0x64}};
constexpr wchar_t kClsidString[] = L"{B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}";
constexpr wchar_t kAppExeName[] = L"LightTaskMgr.exe";
constexpr size_t kMaxCommandLineChars = 8000;

long g_module_refs = 0;
HMODULE g_module = nullptr;

enum class Action {
    Root = 0,
    OpenInTaskMgr = 1,
    Unlocker = 2,
    Delete = 3,
    EndLocking = 4,
};

bool action_valid(Action a)
{
    return a == Action::Root || a == Action::OpenInTaskMgr || a == Action::Unlocker ||
           a == Action::Delete || a == Action::EndLocking;
}

// Local diagnostic log (no telemetry): %LOCALAPPDATA%\LightTaskMgr\shell-ext.log.
// Menu callbacks run in Explorer's COM surrogate; this records what Explorer
// actually calls and whether the app launch succeeded.
void log_line(const std::wstring& line)
{
    wchar_t base[MAX_PATH] = L"";
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return;
    std::wstring dir = std::wstring(base) + L"\\LightTaskMgr";
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring file = dir + L"\\shell-ext.log";
    HANDLE h = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32] = L"";
    swprintf(stamp, 32, L"%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring text = std::wstring(stamp) + line + L"\r\n";
    DWORD wrote = 0;
    WriteFile(h, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)), &wrote, nullptr);
    CloseHandle(h);
}

std::wstring module_dir()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    const DWORD n = GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
    const std::wstring full(buf, n);
    const size_t slash = full.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : full.substr(0, slash);
}

std::wstring parent_dir_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring app_exe_path()
{
    const std::wstring dir = module_dir();
    if (!dir.empty()) {
        const std::wstring candidate = dir + L"\\" + kAppExeName;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;
    }
    wchar_t pf[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) != 0) {
        const std::wstring candidate = std::wstring(pf) + L"\\LightTaskMgr\\" + kAppExeName;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;
    }
    return dir.empty() ? std::wstring(kAppExeName) : dir + L"\\" + kAppExeName;
}

HRESULT copy_to_task_string(const std::wstring& s, LPWSTR* out)
{
    if (!out)
        return E_POINTER;
    *out = nullptr;
    const size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    wchar_t* copy = static_cast<wchar_t*>(CoTaskMemAlloc(bytes));
    if (!copy)
        return E_OUTOFMEMORY;
    std::memcpy(copy, s.c_str(), bytes);
    *out = copy;
    return S_OK;
}

constexpr size_t kMaxSelectionPaths = 1024;

struct SelectionPaths {
    std::vector<std::wstring> paths;
    bool all_filesystem = false;
    bool loaded = false;
};

SelectionPaths paths_from_array(IShellItemArray* psi)
{
    SelectionPaths out;
    if (!psi)
        return out;
    DWORD count = 0;
    if (FAILED(psi->GetCount(&count)) || count == 0)
        return out;
    out.loaded = true;
    if (count > kMaxSelectionPaths)
        return out; // too many items: fail closed (hidden)
    bool all_fs = true;
    for (DWORD i = 0; i < count; ++i) {
        IShellItem* item = nullptr;
        if (FAILED(psi->GetItemAt(i, &item)) || !item) {
            all_fs = false;
            continue;
        }
        PWSTR name = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name && name[0]) {
            out.paths.emplace_back(name);
        } else {
            all_fs = false;
        }
        if (name)
            CoTaskMemFree(name);
        item->Release();
    }
    out.all_filesystem = all_fs && !out.paths.empty() && out.paths.size() == count;
    if (!out.all_filesystem)
        out.paths.clear(); // mixed/non-filesystem selection is hidden as a whole
    return out;
}

std::wstring quote_arg(const std::wstring& arg)
{
    if (arg.empty())
        return L"\"\"";
    if (arg.find_first_of(L" \t\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            out += c;
        } else if (c == L'"') {
            out.append(backslashes, L'\\');
            out += L"\\\"";
            backslashes = 0;
        } else {
            backslashes = 0;
            out += c;
        }
    }
    out.append(backslashes, L'\\');
    out += L'"';
    return out;
}

std::wstring join_args(const std::vector<std::wstring>& args)
{
    std::wstring out;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i)
            out += L' ';
        out += quote_arg(args[i]);
    }
    return out;
}

std::wstring shell_selection_list_path()
{
    wchar_t base[MAX_PATH] = L"";
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    std::wstring dir;
    if (n > 0 && n < MAX_PATH)
        dir = std::wstring(base) + L"\\LightTaskMgr";
    else {
        wchar_t tmp[MAX_PATH] = L"";
        const DWORD m = GetTempPathW(MAX_PATH, tmp);
        if (m == 0 || m >= MAX_PATH)
            return std::wstring();
        dir = std::wstring(tmp) + L"LightTaskMgr";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\shellsel.txt";
}

bool write_selection_list(const std::vector<std::wstring>& paths, std::wstring& file_out)
{
    const std::wstring file = shell_selection_list_path();
    if (file.empty())
        return false;
    std::string utf8;
    for (const std::wstring& p : paths) {
        const int need = WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (need <= 1)
            continue;
        const size_t old = utf8.size();
        utf8.resize(old + static_cast<size_t>(need - 1));
        WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, &utf8[old], need, nullptr, nullptr);
        utf8 += "\r\n";
    }
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD wrote = 0;
    const BOOL ok = WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr) &&
                    wrote == utf8.size();
    CloseHandle(h);
    if (!ok)
        return false;
    file_out = file;
    return true;
}

// Builds the app command line (without exe) for an action. Returns false when
// there is nothing sensible to launch (wrong selection, write failure, root).
bool build_invocation(Action action, const std::vector<std::wstring>& paths,
                      std::wstring& params_out)
{
    if (paths.empty() || paths.size() > kMaxSelectionPaths)
        return false;
    for (const std::wstring& p : paths) {
        if (p.empty())
            return false;
    }
    std::vector<std::wstring> flags;
    switch (action) {
    case Action::OpenInTaskMgr:
        flags = {L"--locked"};
        break;
    case Action::Unlocker:
        flags = {L"--unlocker"};
        break;
    case Action::Delete:
        flags = {L"--unlocker", L"--action", L"delete"};
        break;
    case Action::EndLocking:
        flags = {L"--unlocker", L"--action", L"kill"};
        break;
    default:
        return false;
    }
    std::vector<std::wstring> args = flags;
    for (const std::wstring& p : paths)
        args.push_back(p);
    std::wstring joined = join_args(args);
    if (joined.size() > kMaxCommandLineChars) {
        std::wstring list_file;
        if (!write_selection_list(paths, list_file))
            return false;
        args = flags;
        args.push_back(L"--list");
        args.push_back(list_file);
        joined = join_args(args);
        if (joined.size() > kMaxCommandLineChars)
            return false;
    }
    params_out = joined;
    return true;
}

HRESULT launch_app(Action action, const std::vector<std::wstring>& paths)
{
    std::wstring params;
    if (!build_invocation(action, paths, params)) {
        log_line(L"launch FAILED build_invocation action=" + std::to_wstring(static_cast<int>(action)) +
                 L" paths=" + std::to_wstring(paths.size()) +
                 (paths.empty() ? std::wstring() : L" path0=[" + paths[0] + L"]"));
        return E_INVALIDARG;
    }
    const std::wstring exe = app_exe_path();
    if (exe.find(L'\\') == std::wstring::npos ||
        GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        log_line(L"launch FAILED missing exe [" + exe + L"]");
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    }
    HINSTANCE rc = ShellExecuteW(nullptr, L"open", exe.c_str(), params.c_str(),
                                 parent_dir_of(exe).c_str(), SW_SHOWNORMAL);
    const bool ok = reinterpret_cast<INT_PTR>(rc) > 32;
    log_line(std::wstring(ok ? L"launch OK " : L"launch FAILED hr=") +
             (ok ? exe + L" " + params
                 : std::to_wstring(reinterpret_cast<INT_PTR>(rc)) + L" exe=" + exe + L" params=" + params));
    return ok ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

class ExplorerCommand final : public IExplorerCommand, public ILightTaskMgrInitializeCommand {
public:
    explicit ExplorerCommand(Action action) : action_(action) {}

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IExplorerCommand) {
            *ppv = static_cast<IExplorerCommand*>(this);
        } else if (riid == IID_IInitializeCommand) {
            *ppv = static_cast<ILightTaskMgrInitializeCommand*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refs_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (r == 0)
            delete this;
        return r;
    }

    // IInitializeCommand (Explorer shape)
    HRESULT STDMETHODCALLTYPE Initialize(IShellItemArray* psiItemArray) override
    {
        invalid_ = !action_valid(action_);
        apply_selection(paths_from_array(psiItemArray));
        return invalid_ ? E_INVALIDARG : S_OK;
    }

    // IExplorerCommand
    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray* psiItemArray, LPWSTR* name) override
    {
        if (!name)
            return E_POINTER;
        // Cache the selection from whichever callback carries it; Explorer
        // may pass an empty array (or none) to the cascade subcommands.
        refresh_selection(psiItemArray);
        std::wstring title;
        switch (action_) {
        case Action::Root:
            title = L"LightTaskMgr";
            break;
        case Action::OpenInTaskMgr:
            title = L"Open in LightTaskMgr";
            break;
        case Action::Unlocker:
            title = L"Unlocker\u2026";
            break;
        case Action::Delete:
            title = L"Delete";
            break;
        case Action::EndLocking:
            title = L"End locking processes";
            break;
        default:
            return E_INVALIDARG;
        }
        return copy_to_task_string(title, name);
    }

    HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray*, LPWSTR* icon) override
    {
        if (!icon)
            return E_POINTER;
        *icon = nullptr;
        // Icon 0 of the application itself (fall back to this DLL).
        std::wstring path = app_exe_path();
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            wchar_t buf[MAX_PATH * 4] = L"";
            const DWORD n = GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
            path.assign(buf, n);
        }
        return copy_to_task_string(path + L",0", icon);
    }

    HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray*, LPWSTR* tip) override
    {
        if (!tip)
            return E_POINTER;
        *tip = nullptr;
        return S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID* guid) override
    {
        if (!guid)
            return E_POINTER;
        // Stable per-action GUIDs derived from the CLSID: last byte = action.
        *guid = kClsidLightTaskMgrShell;
        guid->Data4[7] = static_cast<BYTE>(action_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* psiItemArray, WINBOOL, EXPCMDSTATE* state) override
    {
        if (!state)
            return E_POINTER;
        refresh_selection(psiItemArray);
        const bool ok = !invalid_ && action_valid(action_) && selection_ok();
        *state = ok ? ECS_ENABLED : ECS_HIDDEN;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* psiItemArray, IBindCtx*) override
    {
        refresh_selection(psiItemArray);
        log_line(L"Invoke action=" + std::to_wstring(static_cast<int>(action_)) +
                 L" invalid=" + (invalid_ ? L"1" : L"0") + L" paths=" + std::to_wstring(paths_.size()) +
                 L" selection_ok=" + (selection_ok() ? L"1" : L"0"));
        if (invalid_ || !action_valid(action_) || action_ == Action::Root || !selection_ok())
            return E_INVALIDARG;
        return launch_app(action_, paths_);
    }

    HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS* flags) override
    {
        if (!flags)
            return E_POINTER;
        EXPCMDFLAGS f = ECF_DEFAULT;
        if (action_ == Action::Root)
            f = static_cast<EXPCMDFLAGS>(f | ECF_HASSUBCOMMANDS);
        *flags = f;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand** ppEnum) override;

    void mark_module_counted() { counted_ = true; }
    void set_selection(const SelectionPaths& sel) { apply_selection(sel); }

private:
    ~ExplorerCommand()
    {
        if (counted_)
            InterlockedDecrement(&g_module_refs);
    }
    bool selection_ok() const { return selection_all_fs_ && !paths_.empty() && paths_.size() <= kMaxSelectionPaths; }
    void apply_selection(const SelectionPaths& sel)
    {
        paths_ = sel.paths;
        selection_all_fs_ = sel.all_filesystem;
        selection_loaded_ = sel.loaded;
    }
    void refresh_selection(IShellItemArray* psiItemArray)
    {
        if (!selection_loaded_ && psiItemArray) {
            const SelectionPaths sel = paths_from_array(psiItemArray);
            if (sel.loaded)
                apply_selection(sel);
        }
    }
    long refs_ = 1;
    bool counted_ = false;
    bool invalid_ = false;
    bool selection_all_fs_ = false;
    bool selection_loaded_ = false;
    Action action_;
    std::vector<std::wstring> paths_;
};

class ExplorerCommandEnum final : public IEnumExplorerCommand {
public:
    static HRESULT Create(const SelectionPaths& sel, IEnumExplorerCommand** out)
    {
        auto* e = new ExplorerCommandEnum();
        if (!e)
            return E_OUTOFMEMORY;
        // Copy the selection into every subcommand: Explorer may pass a
        // null IShellItemArray to subcommand GetState/GetTitle, and
        // Invoke must work even if IInitializeCommand is not called.
        auto add = [&](Action a) {
            auto* cmd = new ExplorerCommand(a);
            cmd->set_selection(sel);
            e->items_.push_back(cmd);
        };
        add(Action::OpenInTaskMgr);
        add(Action::Unlocker);
        add(Action::Delete);
        add(Action::EndLocking);
        *out = e;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IEnumExplorerCommand) {
            *ppv = static_cast<IEnumExplorerCommand*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refs_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (r == 0) {
            for (ExplorerCommand* c : items_)
                c->Release();
            delete this;
        }
        return r;
    }

    HRESULT STDMETHODCALLTYPE Next(ULONG celt, IExplorerCommand** rgelt, ULONG* fetched) override
    {
        if (!rgelt)
            return E_POINTER;
        ULONG done = 0;
        while (done < celt && index_ < items_.size()) {
            ExplorerCommand* cmd = items_[index_++];
            cmd->AddRef();
            rgelt[done++] = cmd;
        }
        if (fetched)
            *fetched = done;
        return done == celt ? S_OK : S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE Skip(ULONG celt) override
    {
        index_ = std::min(index_ + celt, items_.size());
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Reset() override
    {
        index_ = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Clone(IEnumExplorerCommand** ppEnum) override
    {
        if (!ppEnum)
            return E_POINTER;
        auto* e = new ExplorerCommandEnum();
        if (!e)
            return E_OUTOFMEMORY;
        e->items_ = items_;
        for (ExplorerCommand* c : e->items_)
            c->AddRef();
        *ppEnum = e;
        return S_OK;
    }

private:
    ~ExplorerCommandEnum() = default;
    long refs_ = 1;
    size_t index_ = 0;
    std::vector<ExplorerCommand*> items_;
};

HRESULT STDMETHODCALLTYPE ExplorerCommand::EnumSubCommands(IEnumExplorerCommand** ppEnum)
{
    if (!ppEnum)
        return E_POINTER;
    *ppEnum = nullptr;
    if (action_ != Action::Root)
        return S_FALSE;
    SelectionPaths sel;
    sel.paths = paths_;
    sel.all_filesystem = selection_all_fs_;
    sel.loaded = selection_loaded_;
    return ExplorerCommandEnum::Create(sel, ppEnum);
}

HRESULT set_reg_string(HKEY root, const wchar_t* subkey, const wchar_t* name, const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(GetLastError());
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG r = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS ? S_OK : HRESULT_FROM_WIN32(r);
}

std::wstring module_file_name()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    const DWORD n = GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

class ClassFactory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refs_));
    }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (r == 0)
            delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (outer)
            return CLASS_E_NOAGGREGATION;
        if (riid != IID_IExplorerCommand && riid != IID_IUnknown && riid != IID_IInitializeCommand)
            return E_NOINTERFACE;
        auto* cmd = new ExplorerCommand(Action::Root);
        if (!cmd)
            return E_OUTOFMEMORY;
        cmd->mark_module_counted();
        InterlockedIncrement(&g_module_refs);
        const HRESULT hr = cmd->QueryInterface(riid, ppv);
        cmd->Release(); // on failure this destroys the object (and un-counts it)
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override
    {
        if (lock)
            InterlockedIncrement(&g_module_refs);
        else
            InterlockedDecrement(&g_module_refs);
        return S_OK;
    }

private:
    long refs_ = 1;
};

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllGetClassObject(REFCLSID clsid, REFIID riid,
                                                                              void** ppv)
{
    log_line(L"DllGetClassObject match=" + std::to_wstring(clsid == kClsidLightTaskMgrShell ? 1 : 0));
    if (clsid != kClsidLightTaskMgrShell)
        return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new ClassFactory();
    if (!factory)
        return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllCanUnloadNow()
{
    return g_module_refs == 0 ? S_OK : S_FALSE;
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllRegisterServer()
{
    const std::wstring dll = module_file_name();
    const std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    HRESULT hr = set_reg_string(HKEY_LOCAL_MACHINE, clsid_key.c_str(), nullptr, L"LightTaskMgr");
    if (FAILED(hr))
        return hr;
    hr = set_reg_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(), nullptr, dll);
    if (FAILED(hr))
        return hr;
    hr = set_reg_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(), L"ThreadingModel",
                        L"Apartment");
    if (FAILED(hr))
        return hr;
    return set_reg_string(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved", kClsidString,
        L"LightTaskMgr");
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllUnregisterServer()
{
    const std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsid_key.c_str());
    HKEY approved = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved", 0,
                      KEY_SET_VALUE | KEY_WOW64_64KEY, &approved) == ERROR_SUCCESS) {
        RegDeleteValueW(approved, kClsidString);
        RegCloseKey(approved);
    }
    return S_OK;
}
