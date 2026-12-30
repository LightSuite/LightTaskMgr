#include "file_ops.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "util.h"

namespace {

constexpr wchar_t kDevBlocked[] = L"Blocked in DEV sandbox";

struct ComInit {
    HRESULT hr = E_FAIL;
    ComInit()
    {
        hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    }
    ~ComInit()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
    ComInit(const ComInit&) = delete;
    ComInit& operator=(const ComInit&) = delete;
};

std::wstring hr_message(HRESULT hr)
{
    return format_win_error(static_cast<DWORD>(hr));
}

enum class FileOpKind { Delete, Rename, Move };

std::wstring parent_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return std::wstring();
    if (slash == 2 && path.size() > 2 && path[1] == L':')
        return path.substr(0, 3); // "C:\"
    return path.substr(0, slash);
}

std::wstring join_parent(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty())
        return name;
    if (dir.back() == L'\\' || dir.back() == L'/')
        return dir + name;
    return dir + L"\\" + name;
}

// IFileOperation in an elevated process does not always reach a medium-IL
// Explorer/LightExplorer; emit explicit shell change notifications (with
// FLUSH so the UI updates before the worker exits) for the item and its parent
// folder.
void notify_item_changed(FileOpKind kind, const std::wstring& old_path, const std::wstring& new_path)
{
    const std::wstring old_parent = parent_of(old_path);
    if (kind == FileOpKind::Delete) {
        SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW | SHCNF_FLUSH, old_path.c_str(), nullptr);
        if (!old_parent.empty())
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW | SHCNF_FLUSH, old_parent.c_str(), nullptr);
    } else if (kind == FileOpKind::Rename) {
        const std::wstring next = join_parent(old_parent, new_path);
        SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATHW | SHCNF_FLUSH, old_path.c_str(), next.c_str());
        if (!old_parent.empty())
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW | SHCNF_FLUSH, old_parent.c_str(), nullptr);
    } else {
        const std::wstring next = join_parent(new_path, old_path.substr(old_path.find_last_of(L"\\/") + 1));
        SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATHW | SHCNF_FLUSH, old_path.c_str(), next.c_str());
        if (!old_parent.empty())
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW | SHCNF_FLUSH, old_parent.c_str(), nullptr);
        SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW | SHCNF_FLUSH, new_path.c_str(), nullptr);
    }
}

ActionResult run_file_op(const std::wstring& path, FileOpKind kind, const std::wstring& arg,
                         const wchar_t* success_message)
{
    if (path.empty())
        return { false, L"No item path specified." };
    if (ltm_dev_mode())
        return { false, kDevBlocked };
    ComInit com;
    IFileOperation* op = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
    if (FAILED(hr) || !op)
        return { false, L"Could not start the file operation: " + hr_message(hr) };
    op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI);

    IShellItem* item = nullptr;
    hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (FAILED(hr) || !item) {
        op->Release();
        return { false, L"Could not open the item: " + hr_message(hr) };
    }

    IShellItem* dest_folder = nullptr;
    if (kind == FileOpKind::Delete) {
        hr = op->DeleteItem(item, nullptr);
    } else if (kind == FileOpKind::Rename) {
        hr = op->RenameItem(item, arg.c_str(), nullptr);
    } else {
        hr = SHCreateItemFromParsingName(arg.c_str(), nullptr, IID_PPV_ARGS(&dest_folder));
        if (SUCCEEDED(hr) && dest_folder)
            hr = op->MoveItem(item, dest_folder, nullptr, nullptr);
    }
    if (dest_folder)
        dest_folder->Release();
    item->Release();
    if (FAILED(hr)) {
        op->Release();
        return { false, L"Could not prepare the file operation: " + hr_message(hr) };
    }
    hr = op->PerformOperations();
    BOOL aborted = FALSE;
    op->GetAnyOperationsAborted(&aborted);
    op->Release();
    if (FAILED(hr))
        return { false, L"The file operation failed: " + hr_message(hr) };
    if (aborted)
        return { false, L"The file operation was cancelled." };
    notify_item_changed(kind, path, kind == FileOpKind::Delete ? std::wstring() : arg);
    return { true, success_message };
}

} // namespace

ActionResult delete_to_recycle_bin(const std::wstring& path)
{
    return run_file_op(path, FileOpKind::Delete, std::wstring(), L"Moved to the Recycle Bin.");
}

ActionResult rename_item(const std::wstring& path, const std::wstring& new_name)
{
    if (new_name.empty())
        return { false, L"Enter a new name." };
    return run_file_op(path, FileOpKind::Rename, new_name, L"Renamed the item.");
}

ActionResult move_item(const std::wstring& path, const std::wstring& dest_dir)
{
    if (dest_dir.empty())
        return { false, L"Choose a destination folder." };
    return run_file_op(path, FileOpKind::Move, dest_dir, L"Moved the item.");
}

std::wstring pick_folder_dialog(HWND owner)
{
    if (ltm_dev_mode())
        return std::wstring();
    ComInit com;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg)
        return std::wstring();
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        opts |= FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
        dlg->SetOptions(opts);
    }
    dlg->SetTitle(L"Choose destination folder");
    std::wstring result;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                result = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}
