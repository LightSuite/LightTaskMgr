// SPDX-License-Identifier: MIT
// Shell-extension test harness: loads ltmshellext.dll directly, drives the
// Root IExplorerCommand + cascade exactly like Explorer would (Initialize,
// GetTitle/GetFlags/GetIcon/GetState, EnumSubCommands, Invoke) against temp
// fixtures. No Explorer involvement and no real LightTaskMgr launch: the DLL
// is pointed at a copy of this harness named LightTaskMgr.exe which, when
// started in stub mode (LTM_SHELL_CAPTURE set), appends its raw command line
// to the capture file and exits.
// Usage: shell_harness.exe <dll> <workdir>
// Exit 0 = all checks pass; prints PASS/FAIL lines and SHELLTEST_OK <n> checks.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <initguid.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

MIDL_INTERFACE("85075acf-231f-40ea-9610-d26b7b58f638")
ILtmInitializeCommand : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Initialize(IShellItemArray* psiItemArray) = 0;
};

// {B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}
static const GUID kClsid = {
    0xb7e4f2a1, 0x6c3d, 0x4f8e, {0x9a, 0x2b, 0x5d, 0x1c, 0x7e, 0x8f, 0x3a, 0x64}};
static const IID kIidInit = {
    0x85075acf, 0x231f, 0x40ea, {0x96, 0x10, 0xd2, 0x6b, 0x7b, 0x58, 0xf6, 0x38}};

static int g_checks = 0;
static int g_fail = 0;
static void check(bool ok, const char* what)
{
    ++g_checks;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_fail;
}

static std::string utf8(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    const int need = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (need <= 0)
        return std::string();
    std::string out(static_cast<size_t>(need - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &out[0], need, nullptr, nullptr);
    return out;
}

static std::string lower_ascii(std::string s)
{
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// ---- Stub launcher mode ----------------------------------------------------
// When this executable is copied as LightTaskMgr.exe next to the DLL, Invoke
// launches it; it records the raw command line and exits without starting app.
static bool run_stub_mode()
{
    wchar_t mod[MAX_PATH * 4] = L"";
    const DWORD n = GetModuleFileNameW(nullptr, mod, static_cast<DWORD>(std::size(mod)));
    std::wstring path(mod, n);
    const size_t slash = path.find_last_of(L"\\/");
    const std::string base = lower_ascii(utf8(slash == std::wstring::npos ? path : path.substr(slash + 1)));
    if (base != "lighttaskmgr.exe")
        return false;
    wchar_t cap[MAX_PATH * 4] = L"";
    if (GetEnvironmentVariableW(L"LTM_SHELL_CAPTURE", cap, static_cast<DWORD>(std::size(cap))) == 0)
        return true;
    std::string line = utf8(GetCommandLineW());
    line += "\n";
    HANDLE f = CreateFileW(cap, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(f, line.data(), static_cast<DWORD>(line.size()), &wrote, nullptr);
        CloseHandle(f);
    }
    return true;
}

// ---- Minimal IShellItemArray over real or fake IShellItems -----------------
class FakeNonFsItem final : public IShellItem {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IShellItem) {
            *ppv = static_cast<IShellItem*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = --refs_;
        if (r == 0)
            delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE BindToHandler(IBindCtx*, REFGUID, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetParent(IShellItem**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDisplayName(SIGDN, LPWSTR* name) override
    {
        if (name)
            *name = nullptr;
        return E_FAIL; // not a filesystem path
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(SFGAOF, SFGAOF* attrs) override
    {
        if (attrs)
            *attrs = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Compare(IShellItem*, DWORD, int*) override { return E_NOTIMPL; }

private:
    long refs_ = 1;
};

class ShellItemArray final : public IShellItemArray {
public:
    explicit ShellItemArray(std::vector<IShellItem*>&& items) : items_(std::move(items)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IShellItemArray) {
            *ppv = static_cast<IShellItemArray*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        if (--refs_ == 0) {
            for (auto* i : items_)
                i->Release();
            delete this;
            return 0;
        }
        return refs_;
    }
    HRESULT STDMETHODCALLTYPE GetCount(DWORD* count) override
    {
        if (!count)
            return E_POINTER;
        *count = static_cast<DWORD>(items_.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetItemAt(DWORD index, IShellItem** item) override
    {
        if (!item)
            return E_POINTER;
        if (index >= items_.size())
            return E_INVALIDARG;
        *item = items_[index];
        (*item)->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE BindToHandler(IBindCtx*, REFGUID, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyStore(GETPROPERTYSTOREFLAGS, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyDescriptionList(REFPROPERTYKEY, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(SIATTRIBFLAGS, SFGAOF, SFGAOF* attribs) override
    {
        if (!attribs)
            return E_POINTER;
        *attribs = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumItems(IEnumShellItems**) override { return E_NOTIMPL; }

private:
    long refs_ = 1;
    std::vector<IShellItem*> items_;
};

static IShellItemArray* make_fs_array(const std::vector<std::wstring>& paths)
{
    std::vector<IShellItem*> items;
    for (const std::wstring& p : paths) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&item))) && item)
            items.push_back(item);
    }
    return new ShellItemArray(std::move(items));
}

static IShellItemArray* make_nonfs_array()
{
    std::vector<IShellItem*> items;
    items.push_back(new FakeNonFsItem());
    return new ShellItemArray(std::move(items));
}

static IShellItemArray* make_mixed_array(const std::wstring& path)
{
    std::vector<IShellItem*> items;
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) && item)
        items.push_back(item);
    items.push_back(new FakeNonFsItem());
    return new ShellItemArray(std::move(items));
}

static std::wstring title_of(IExplorerCommand* cmd, IShellItemArray* arr)
{
    LPWSTR name = nullptr;
    if (FAILED(cmd->GetTitle(arr, &name)))
        return L"<error>";
    std::wstring t = name ? name : L"";
    CoTaskMemFree(name);
    return t;
}

static EXPCMDSTATE state_of(IExplorerCommand* cmd, IShellItemArray* arr)
{
    EXPCMDSTATE st = ECS_ENABLED;
    if (FAILED(cmd->GetState(arr, TRUE, &st)))
        return ECS_HIDDEN;
    return st;
}

static std::wstring icon_of(IExplorerCommand* cmd)
{
    LPWSTR icon = nullptr;
    if (FAILED(cmd->GetIcon(nullptr, &icon)) || !icon)
        return L"";
    std::wstring s = icon;
    CoTaskMemFree(icon);
    return s;
}

static std::vector<std::string> read_lines(const std::wstring& file)
{
    std::vector<std::string> lines;
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return lines;
    std::string data;
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
        data.append(buf, got);
    CloseHandle(h);
    size_t start = 0;
    while (start < data.size()) {
        const size_t nl = data.find('\n', start);
        if (nl == std::string::npos)
            break;
        std::string line = data.substr(start, nl - start);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
        start = nl + 1;
    }
    return lines;
}

typedef HRESULT(STDMETHODCALLTYPE* DllGetClassObjectFn)(REFCLSID, REFIID, void**);
typedef HRESULT(STDMETHODCALLTYPE* DllCanUnloadNowFn)();

static IExplorerCommand* make_root(IClassFactory* factory)
{
    IExplorerCommand* cmd = nullptr;
    if (FAILED(factory->CreateInstance(nullptr, IID_IExplorerCommand, reinterpret_cast<void**>(&cmd))) || !cmd)
        return nullptr;
    return cmd;
}

struct Cascade {
    IExplorerCommand* root = nullptr;
    std::vector<IExplorerCommand*> items;
    std::vector<std::wstring> titles;
};

static bool open_cascade(IClassFactory* factory, IShellItemArray* arr, Cascade& out)
{
    out.root = make_root(factory);
    if (!out.root)
        return false;
    ILtmInitializeCommand* init = nullptr;
    if (SUCCEEDED(out.root->QueryInterface(kIidInit, reinterpret_cast<void**>(&init))) && init) {
        init->Initialize(arr);
        init->Release();
    }
    // Explorer calls GetTitle/GetState (with the array) before EnumSubCommands.
    title_of(out.root, arr);
    state_of(out.root, arr);
    IEnumExplorerCommand* en = nullptr;
    if (FAILED(out.root->EnumSubCommands(&en)) || !en)
        return false;
    IExplorerCommand* item = nullptr;
    while (en->Next(1, &item, nullptr) == S_OK && item) {
        ILtmInitializeCommand* sub_init = nullptr;
        if (SUCCEEDED(item->QueryInterface(kIidInit, reinterpret_cast<void**>(&sub_init))) && sub_init) {
            sub_init->Initialize(arr);
            sub_init->Release();
        }
        out.titles.push_back(title_of(item, arr));
        out.items.push_back(item);
        item = nullptr;
    }
    en->Release();
    return true;
}

static void close_cascade(Cascade& c)
{
    for (auto* i : c.items)
        i->Release();
    c.items.clear();
    if (c.root)
        c.root->Release();
    c.root = nullptr;
}

static IExplorerCommand* find_by_title(Cascade& c, const std::wstring& want)
{
    for (size_t i = 0; i < c.items.size(); ++i)
        if (c.titles[i] == want)
            return c.items[i];
    return nullptr;
}

static HRESULT invoke_cmd(IExplorerCommand* cmd, IShellItemArray* arr, bool call_init)
{
    if (call_init && arr) {
        ILtmInitializeCommand* init = nullptr;
        if (SUCCEEDED(cmd->QueryInterface(kIidInit, reinterpret_cast<void**>(&init))) && init) {
            init->Initialize(arr);
            init->Release();
        }
    }
    return cmd->Invoke(arr, nullptr);
}

int main(int argc, char** argv)
{
    if (run_stub_mode())
        return 0;
    if (argc < 3) {
        std::printf("usage: shell_harness.exe <ltmshellext.dll> <workdir>\n");
        return 2;
    }
    wchar_t dllpath[MAX_PATH * 2] = L"";
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, dllpath, MAX_PATH * 2);
    wchar_t workdir[MAX_PATH * 2] = L"";
    MultiByteToWideChar(CP_ACP, 0, argv[2], -1, workdir, MAX_PATH * 2);
    const std::wstring dir(workdir);
    const std::wstring file_a = dir + L"\\My File.txt";
    const std::wstring file_b = dir + L"\\Other.txt";
    const std::wstring folder = dir + L"\\My Folder";

    wchar_t capbuf[MAX_PATH * 2] = L"";
    if (GetEnvironmentVariableW(L"LTM_SHELL_CAPTURE", capbuf, static_cast<DWORD>(std::size(capbuf))) == 0) {
        std::printf("FAIL LTM_SHELL_CAPTURE not set\n");
        return 2;
    }
    const std::wstring capture(capbuf);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        std::printf("FAIL CoInitialize 0x%08lX\n", hr);
        return 1;
    }
    HMODULE dll = LoadLibraryW(dllpath);
    check(dll != nullptr, "LoadLibrary ltmshellext.dll");
    if (!dll)
        return 1;
    auto get_class_object = reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(dll, "DllGetClassObject"));
    auto can_unload_now = reinterpret_cast<DllCanUnloadNowFn>(GetProcAddress(dll, "DllCanUnloadNow"));
    check(get_class_object != nullptr && can_unload_now != nullptr,
          "DllGetClassObject and DllCanUnloadNow present");
    IClassFactory* factory = nullptr;
    check(get_class_object &&
              SUCCEEDED(get_class_object(kClsid, IID_IClassFactory, reinterpret_cast<void**>(&factory))) &&
              factory,
          "ClassFactory created for {B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}");
    if (!factory)
        return 1;

    // ---- Root: title, flags, icon, flags ----
    IShellItemArray* arr_a = make_fs_array({file_a});
    {
        Cascade c;
        check(open_cascade(factory, arr_a, c), "cascade opens for single file");
        check(c.root != nullptr, "root command created");
        if (c.root) {
            check(title_of(c.root, arr_a) == L"LightTaskMgr", "root title is LightTaskMgr");
            EXPCMDFLAGS flags = ECF_DEFAULT;
            check(SUCCEEDED(c.root->GetFlags(&flags)) && (flags & ECF_HASSUBCOMMANDS) != 0,
                  "root is cascade (ECF_HASSUBCOMMANDS)");
            const std::wstring icon = icon_of(c.root);
            const std::wstring host_exe = dir + L"\\dllhost\\LightTaskMgr.exe";
            check(icon == host_exe + L",0", "root icon is <app_exe>,0");
            check(state_of(c.root, arr_a) == ECS_ENABLED, "root visible for single filesystem item");
            check(c.titles.size() == 4, "cascade yields 4 subcommands");
            check(c.titles.size() == 4 && c.titles[0] == L"Open in LightTaskMgr" &&
                      c.titles[1] == L"Unlocker\u2026" && c.titles[2] == L"Delete" &&
                      c.titles[3] == L"End locking processes",
                  "subcommand titles and order match");
            bool all_sub_enabled = true;
            for (auto* item : c.items)
                all_sub_enabled &= state_of(item, arr_a) == ECS_ENABLED;
            check(all_sub_enabled, "all subcommands visible for single filesystem item");
            bool all_sub_null_cached = true;
            for (auto* item : c.items)
                all_sub_null_cached &= state_of(item, nullptr) == ECS_ENABLED;
            check(all_sub_null_cached, "subcommands use copied selection when array is null");
        }
        close_cascade(c);
    }

    // ---- Folder selection also accepted ----
    {
        IShellItemArray* arr_dir = make_fs_array({folder});
        Cascade c;
        check(open_cascade(factory, arr_dir, c) && c.root &&
                  state_of(c.root, arr_dir) == ECS_ENABLED && c.items.size() == 4,
              "cascade visible for single folder");
        close_cascade(c);
        arr_dir->Release();
    }

    // ---- Hidden for 0 / multi / non-filesystem selection ----
    {
        IShellItemArray* empty = make_fs_array({});
        Cascade c;
        bool opened = open_cascade(factory, empty, c);
        bool hidden = c.root && state_of(c.root, empty) == ECS_HIDDEN;
        for (auto* item : c.items)
            hidden &= state_of(item, empty) == ECS_HIDDEN;
        check(opened && hidden, "root and subcommands hidden for 0 items");
        close_cascade(c);
        empty->Release();
    }
    {
        IShellItemArray* multi = make_fs_array({file_a, file_b});
        Cascade c;
        bool opened = open_cascade(factory, multi, c);
        bool visible = c.root && state_of(c.root, multi) == ECS_ENABLED;
        for (auto* item : c.items)
            visible &= state_of(item, multi) == ECS_ENABLED;
        check(opened && visible, "root and subcommands visible for multi-selection");
        close_cascade(c);
        multi->Release();
    }
    {
        IShellItemArray* nonfs = make_nonfs_array();
        Cascade c;
        bool opened = open_cascade(factory, nonfs, c);
        bool hidden = c.root && state_of(c.root, nonfs) == ECS_HIDDEN;
        for (auto* item : c.items)
            hidden &= state_of(item, nonfs) == ECS_HIDDEN;
        check(opened && hidden, "root and subcommands hidden for non-filesystem item");
        IExplorerCommand* del = find_by_title(c, L"Delete");
        check(del && FAILED(invoke_cmd(del, nonfs, false)), "Invoke refuses non-filesystem item");
        close_cascade(c);
        nonfs->Release();
    }
    {
        IShellItemArray* mixed = make_mixed_array(file_a);
        Cascade c;
        bool opened = open_cascade(factory, mixed, c);
        bool hidden = c.root && state_of(c.root, mixed) == ECS_HIDDEN;
        for (auto* item : c.items)
            hidden &= state_of(item, mixed) == ECS_HIDDEN;
        check(opened && hidden, "root and subcommands hidden for mixed selection");
        IExplorerCommand* del = find_by_title(c, L"Delete");
        check(del && FAILED(invoke_cmd(del, mixed, false)), "Invoke refuses mixed selection");
        close_cascade(c);
        mixed->Release();
    }

    // ---- Invoke each verb on path with spaces; verify stub command line ----
    struct VerbCase {
        const wchar_t* title;
        const wchar_t* expected_args; // before quoted path
        const char* label;
    };
    const VerbCase cases[] = {
        {L"Open in LightTaskMgr", L"--locked", "Open in LightTaskMgr -> --locked"},
        {L"Unlocker\u2026", L"--unlocker", "Unlocker -> --unlocker"},
        {L"Delete", L"--unlocker --action delete", "Delete -> --unlocker --action delete"},
        {L"End locking processes", L"--unlocker --action kill",
         "End locking processes -> --unlocker --action kill"},
    };
    const std::string quoted_path = "\"" + utf8(file_a) + "\"";
    for (const VerbCase& vc : cases) {
        Cascade c;
        if (!open_cascade(factory, arr_a, c)) {
            check(false, vc.label);
            continue;
        }
        IExplorerCommand* cmd = find_by_title(c, vc.title);
        const size_t before = read_lines(capture).size();
        const HRESULT inv = cmd ? invoke_cmd(cmd, arr_a, false) : E_FAIL;
        std::string matched;
        for (int i = 0; i < 100; ++i) {
            const std::vector<std::string> lines = read_lines(capture);
            if (lines.size() > before) {
                matched = lines.back();
                break;
            }
            Sleep(100);
        }
        const std::string want = std::string(utf8(vc.expected_args)) + " " + quoted_path;
        const bool ok = cmd && SUCCEEDED(inv) && matched.find(want) != std::string::npos;
        if (!ok)
            std::printf("  detail: hr=0x%08lX cmdline=[%s] want=[%s]\n",
                        static_cast<unsigned long>(inv), matched.c_str(), want.c_str());
        check(ok, vc.label);
        // No duplicate launches from one Invoke.
        Sleep(150);
        check(read_lines(capture).size() == before + 1, "single launch per Invoke");
        close_cascade(c);
    }

    // ---- Multi-selection Invoke passes every path in order (with quoting) ----
    {
        IShellItemArray* arr_multi = make_fs_array({file_a, file_b});
        // Only args containing spaces/tabs/quotes are quoted by the shell launcher.
        const std::string want_paths = quoted_path + " " + utf8(file_b);
        bool all_multi_ok = true;
        bool single_launch_ok = true;
        for (const VerbCase& vc : cases) {
            Cascade c;
            if (!open_cascade(factory, arr_multi, c)) {
                check(false, vc.label);
                all_multi_ok = false;
                continue;
            }
            IExplorerCommand* cmd = find_by_title(c, vc.title);
            const size_t before = read_lines(capture).size();
            const HRESULT inv = cmd ? invoke_cmd(cmd, arr_multi, false) : E_FAIL;
            std::string matched;
            for (int i = 0; i < 100; ++i) {
                const std::vector<std::string> lines = read_lines(capture);
                if (lines.size() > before) {
                    matched = lines.back();
                    break;
                }
                Sleep(100);
            }
            const std::string want = std::string(utf8(vc.expected_args)) + " " + want_paths;
            const bool ok = cmd && SUCCEEDED(inv) && matched.find(want) != std::string::npos;
            if (!ok)
                std::printf("  detail: hr=0x%08lX cmdline=[%s] want=[%s]\n",
                            static_cast<unsigned long>(inv), matched.c_str(), want.c_str());
            check(ok, (std::string("multi ") + vc.label).c_str());
            all_multi_ok &= ok;
            Sleep(150);
            single_launch_ok &= read_lines(capture).size() == before + 1;
            close_cascade(c);
        }
        check(all_multi_ok && single_launch_ok, "multi-selection launches once per verb with all paths");
        arr_multi->Release();
    }

    // ---- Re-initialize must not keep stale selection (uses new path) ----
    {
        Cascade c;
        if (open_cascade(factory, arr_a, c)) {
            IExplorerCommand* cmd = find_by_title(c, L"Open in LightTaskMgr");
            IShellItemArray* arr_b = make_fs_array({file_b});
            const size_t before = read_lines(capture).size();
            const HRESULT inv = cmd ? invoke_cmd(cmd, arr_b, true) : E_FAIL;
            std::string matched;
            for (int i = 0; i < 100; ++i) {
                const std::vector<std::string> lines = read_lines(capture);
                if (lines.size() > before) {
                    matched = lines.back();
                    break;
                }
                Sleep(100);
            }
            const std::string want = std::string("--locked ") + utf8(file_b);
            const bool ok = cmd && SUCCEEDED(inv) && matched.find(want) != std::string::npos;
            if (!ok)
                std::printf("  detail: hr=0x%08lX cmdline=[%s] want=[%s]\n",
                            static_cast<unsigned long>(inv), matched.c_str(), want.c_str());
            check(ok, "re-Initialize uses fresh selection, no stale path");
            arr_b->Release();
            close_cascade(c);
        } else {
            check(false, "re-Initialize cascade");
        }
    }

    // ---- Explorer may pass an empty item array to a subcommand Invoke; the
    // selection cached during Initialize/GetState must still be used ----
    {
        Cascade c;
        if (open_cascade(factory, arr_a, c)) {
            IExplorerCommand* cmd = find_by_title(c, L"Unlocker\u2026");
            IShellItemArray* empty = make_fs_array({});
            const size_t before = read_lines(capture).size();
            const HRESULT inv = cmd ? invoke_cmd(cmd, empty, false) : E_FAIL;
            std::string matched;
            for (int i = 0; i < 100; ++i) {
                const std::vector<std::string> lines = read_lines(capture);
                if (lines.size() > before) {
                    matched = lines.back();
                    break;
                }
                Sleep(100);
            }
            const std::string want = std::string("--unlocker ") + quoted_path;
            const bool ok = cmd && SUCCEEDED(inv) && matched.find(want) != std::string::npos;
            if (!ok)
                std::printf("  detail: hr=0x%08lX cmdline=[%s] want=[%s]\n",
                            static_cast<unsigned long>(inv), matched.c_str(), want.c_str());
            check(ok, "empty Invoke array keeps cached selection");
            empty->Release();
            close_cascade(c);
        } else {
            check(false, "empty Invoke cascade");
        }
    }

    // ---- Root Invoke is not a launchable fallback ----
    {
        Cascade c;
        if (open_cascade(factory, arr_a, c)) {
            const size_t before = read_lines(capture).size();
            check(FAILED(c.root->Invoke(arr_a, nullptr)), "root Invoke returns failure (no fallback)");
            Sleep(300);
            check(read_lines(capture).size() == before, "root Invoke did not launch app");
        }
        close_cascade(c);
    }

    arr_a->Release();
    factory->Release();
    check(can_unload_now && can_unload_now() == S_OK, "DllCanUnloadNow S_OK after release");
    FreeLibrary(dll);
    CoUninitialize();
    if (g_fail == 0)
        std::printf("SHELLTEST_OK %d checks\n", g_checks);
    else
        std::printf("SHELLTEST_FAIL %d of %d checks failed\n", g_fail, g_checks);
    return g_fail == 0 ? 0 : 1;
}
