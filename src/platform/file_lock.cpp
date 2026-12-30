#include "file_lock.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <restartmanager.h>
#include <winternl.h>

#include "process_actions.h"
#include "util.h"

extern "C" {
NTSTATUS NTAPI NtQuerySystemInformation(SYSTEM_INFORMATION_CLASS info_class, PVOID buffer, ULONG length,
                                         PULONG return_length);
NTSTATUS NTAPI NtQueryObject(HANDLE handle, OBJECT_INFORMATION_CLASS info_class, PVOID buffer, ULONG length,
                             PULONG return_length);
}

namespace {

constexpr size_t kMaxResults = 200;
constexpr size_t kMaxHandlesScanned = 180000;
constexpr ULONGLONG kHandleScanBudgetMs = 2500;
constexpr int kMaxFolderFiles = 128;

struct SystemHandleEntryEx {
    PVOID object;
    ULONG_PTR unique_process_id;
    ULONG_PTR handle_value;
    ULONG granted_access;
    USHORT creator_back_trace_index;
    USHORT object_type_index;
    ULONG handle_attributes;
    ULONG reserved;
};

struct SystemHandleInformationEx {
    ULONG_PTR number_of_handles;
    ULONG_PTR reserved;
    SystemHandleEntryEx handles[1];
};

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    return out;
}

bool string_from_unicode(const UNICODE_STRING* us, std::wstring& out)
{
    out.clear();
    if (!us || !us->Buffer || us->Length == 0)
        return false;
    out.assign(us->Buffer, us->Length / sizeof(wchar_t));
    return true;
}

std::wstring query_process_image_path(uint32_t pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return std::wstring();
    wchar_t buf[1024] = {};
    DWORD size = 1024;
    std::wstring out;
    if (QueryFullProcessImageNameW(h, 0, buf, &size))
        out = buf;
    CloseHandle(h);
    return out;
}

std::wstring base_name(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring query_process_user(uint32_t pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return std::wstring();
    HANDLE token = nullptr;
    std::wstring out;
    if (OpenProcessToken(h, TOKEN_QUERY, &token)) {
        DWORD need = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &need);
        if (need > 0) {
            std::vector<unsigned char> buf(need);
            if (GetTokenInformation(token, TokenUser, buf.data(), need, &need)) {
                const TOKEN_USER* tu = reinterpret_cast<const TOKEN_USER*>(buf.data());
                wchar_t name[256] = {}, domain[256] = {};
                DWORD name_len = 256, domain_len = 256;
                SID_NAME_USE use = SidTypeUnknown;
                if (LookupAccountSidW(nullptr, tu->User.Sid, name, &name_len, domain, &domain_len, &use)) {
                    out = domain_len > 0 ? std::wstring(domain) + L"\\" + name : std::wstring(name);
                }
            }
        }
        CloseHandle(token);
    }
    CloseHandle(h);
    return out;
}

void fill_process_identity(core::FileLockEntry& e, const std::wstring& fallback_name)
{
    const std::wstring img = query_process_image_path(e.pid);
    if (!img.empty()) {
        e.path = img;
        e.name = base_name(img);
    } else if (!fallback_name.empty()) {
        e.path = fallback_name;
        e.name = base_name(fallback_name);
    }
    e.user = query_process_user(e.pid);
}

bool same_nt_prefix(const std::wstring& path, const std::wstring& prefix, size_t& consumed)
{
    if (path.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(path[i]) != std::towlower(prefix[i]))
            return false;
    }
    if (path.size() == prefix.size()) {
        consumed = prefix.size();
        return true;
    }
    if (path[prefix.size()] != L'\\')
        return false;
    consumed = prefix.size();
    return true;
}

// Converts an NT object name (\Device\HarddiskVolume3\..., \??\C:\...) to a
// DOS drive path when possible.
std::wstring nt_path_to_dos(const std::wstring& nt)
{
    if (nt.empty())
        return nt;
    if (nt.rfind(L"\\??\\", 0) == 0)
        return nt.substr(4);
    static std::vector<std::pair<std::wstring, std::wstring>> mapping;
    static bool built = false;
    if (!built) {
        built = true;
        wchar_t target[1024];
        for (wchar_t letter = L'A'; letter <= L'Z'; ++letter) {
            const std::wstring drv = std::wstring(1, letter) + L":";
            const DWORD n = QueryDosDeviceW(drv.c_str(), target, 1024);
            if (n > 0)
                mapping.emplace_back(std::wstring(target), drv);
        }
    }
    for (const auto& m : mapping) {
        size_t consumed = 0;
        if (same_nt_prefix(nt, m.first, consumed))
            return m.second + nt.substr(consumed);
    }
    return nt;
}

void collect_folder_files(const std::wstring& dir, std::vector<std::wstring>& out, int depth)
{
    if (depth > 2 || out.size() >= static_cast<size_t>(kMaxFolderFiles))
        return;
    WIN32_FIND_DATAW fd{};
    const std::wstring pattern = dir + L"\\*";
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            continue;
        const std::wstring child = dir + L"\\" + fd.cFileName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            collect_folder_files(child, out, depth + 1);
        } else {
            out.push_back(child);
            if (out.size() >= static_cast<size_t>(kMaxFolderFiles))
                break;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

bool is_cancelled(const std::atomic<bool>* cancel)
{
    return cancel && cancel->load();
}

// ---- Restart Manager (dynamically loaded; present on Windows Vista+) ----
struct RmApi {
    HMODULE dll = nullptr;
    DWORD(WINAPI* start)(DWORD*, DWORD, WCHAR[256]) = nullptr;
    DWORD(WINAPI* register_resources)(DWORD, UINT, LPCWSTR*, UINT, RM_UNIQUE_PROCESS*, UINT, LPCWSTR*) = nullptr;
    DWORD(WINAPI* get_list)(DWORD, UINT*, UINT*, RM_PROCESS_INFO*, UINT*) = nullptr; // mingw header uses UINT*
    DWORD(WINAPI* end)(DWORD) = nullptr;
    bool ok() const { return dll && start && register_resources && get_list && end; }
};

RmApi load_rm()
{
    RmApi api;
    api.dll = LoadLibraryW(L"rstrtmgr.dll");
    if (!api.dll)
        return api;
    api.start = reinterpret_cast<decltype(api.start)>(reinterpret_cast<void*>(GetProcAddress(api.dll, "RmStartSession")));
    api.register_resources = reinterpret_cast<decltype(api.register_resources)>(
        reinterpret_cast<void*>(GetProcAddress(api.dll, "RmRegisterResources")));
    api.get_list = reinterpret_cast<decltype(api.get_list)>(reinterpret_cast<void*>(GetProcAddress(api.dll, "RmGetList")));
    api.end = reinterpret_cast<decltype(api.end)>(reinterpret_cast<void*>(GetProcAddress(api.dll, "RmEndSession")));
    return api;
}

void scan_restart_manager(const RmApi& api, const std::vector<std::wstring>& files, FileLockScanResult& result)
{
    if (!api.ok())
        return;
    DWORD session = 0;
    WCHAR key[CCH_RM_SESSION_KEY + 1] = {};
    if (api.start(&session, 0, key) != ERROR_SUCCESS)
        return;
    result.rm_available = true;
    std::vector<LPCWSTR> ptrs;
    ptrs.reserve(files.size());
    for (const std::wstring& f : files)
        ptrs.push_back(f.c_str());
    if (!ptrs.empty()) {
        const DWORD reg = api.register_resources(session, static_cast<UINT>(ptrs.size()), ptrs.data(), 0, nullptr, 0,
                                                 nullptr);
        if (reg == ERROR_ACCESS_DENIED)
            result.needs_admin_hint = true;
        if (reg == ERROR_SUCCESS) {
            for (int attempt = 0; attempt < 4; ++attempt) {
                UINT needed = 0, count = 0;
                UINT reasons = 0;
                DWORD rc = api.get_list(session, &needed, &count, nullptr, &reasons);
                if (rc == ERROR_SUCCESS && needed == 0)
                    break;
                if (rc != ERROR_MORE_DATA && rc != ERROR_SUCCESS) {
                    if (rc == ERROR_ACCESS_DENIED)
                        result.needs_admin_hint = true;
                    break;
                }
                std::vector<RM_PROCESS_INFO> infos(needed > 0 ? needed : 1);
                count = static_cast<UINT>(infos.size());
                rc = api.get_list(session, &needed, &count, infos.data(), &reasons);
                if (rc == ERROR_MORE_DATA)
                    continue;
                if (rc != ERROR_SUCCESS) {
                    if (rc == ERROR_ACCESS_DENIED)
                        result.needs_admin_hint = true;
                    break;
                }
                for (UINT i = 0; i < count && i < infos.size(); ++i) {
                    const RM_PROCESS_INFO& pi = infos[i];
                    if (pi.Process.dwProcessId == 0)
                        continue;
                    core::FileLockEntry e;
                    e.pid = static_cast<uint32_t>(pi.Process.dwProcessId);
                    e.handle_type = L"File";
                    e.can_close = false;
                    e.close_hint = L"Close handle is only available for handles found by the deep handle scan; end the task instead.";
                    fill_process_identity(e, pi.strAppName);
                    result.entries.push_back(std::move(e));
                }
                break;
            }
        }
    }
    api.end(session);
}

void scan_handles(const std::wstring& target_display, bool target_is_dir, const std::atomic<bool>* cancel,
                  FileLockScanResult& result)
{
    result.handle_scan_ran = true;
    ULONG len = 1 << 20;
    std::vector<unsigned char> buffer;
    NTSTATUS status = -1;
    for (int attempt = 0; attempt < 6; ++attempt) {
        buffer.resize(len);
        ULONG ret = 0;
        status = NtQuerySystemInformation(static_cast<SYSTEM_INFORMATION_CLASS>(64), buffer.data(), len, &ret);
        if (status == 0)
            break;
        if (static_cast<uint32_t>(status) != 0xC0000004u)
            break;
        len = std::max(len * 2, ret + 65536);
        if (len > (64u << 20))
            break;
    }
    if (status != 0)
        return;
    const SystemHandleInformationEx* info = reinterpret_cast<const SystemHandleInformationEx*>(buffer.data());
    const size_t count = static_cast<size_t>(info->number_of_handles);
    const uint32_t self_pid = GetCurrentProcessId();
    std::unordered_map<uint32_t, HANDLE> procs;
    std::unordered_set<uint32_t> denied_pids;
    const ULONGLONG start = GetTickCount64();
    std::vector<unsigned char> type_buf(2048);
    std::vector<unsigned char> name_buf(4096);
    size_t scanned = 0;
    for (size_t i = 0; i < count; ++i) {
        // Check budget/cancel frequently: NtQueryObject can be slow, so a
        // coarse 256-handle cadence could overshoot the budget on busy systems.
        if ((i & 0xF) == 0) {
            if (is_cancelled(cancel)) {
                result.cancelled = true;
                break;
            }
            if (GetTickCount64() - start > kHandleScanBudgetMs) {
                result.truncated = true;
                break;
            }
        }
        if (++scanned > kMaxHandlesScanned) {
            result.truncated = true;
            break;
        }
        const SystemHandleEntryEx& h = info->handles[i];
        const uint32_t pid = static_cast<uint32_t>(h.unique_process_id);
        if (pid == 0 || pid == 4 || pid == self_pid || h.handle_value == 0)
            continue;
        if (denied_pids.count(pid) != 0)
            continue;
        HANDLE hp = nullptr;
        const auto pit = procs.find(pid);
        if (pit != procs.end()) {
            hp = pit->second;
        } else {
            hp = OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid);
            if (!hp) {
                denied_pids.insert(pid);
                if (GetLastError() == ERROR_ACCESS_DENIED)
                    result.needs_admin_hint = true;
                continue;
            }
            procs.emplace(pid, hp);
        }
        HANDLE dup = nullptr;
        if (!DuplicateHandle(hp, reinterpret_cast<HANDLE>(h.handle_value), GetCurrentProcess(), &dup, 0, FALSE,
                              DUPLICATE_SAME_ACCESS))
            continue;
        // Pipes report as "File" objects but NtQueryObject(ObjectNameInformation)
        // blocks forever on them. Only disk handles are safe to query by name;
        // GetFileType is non-blocking, so filter with it first.
        if (GetFileType(dup) != FILE_TYPE_DISK) {
            CloseHandle(dup);
            continue;
        }
        ULONG ret_len = 0;
        bool is_file = false;
        if (NtQueryObject(dup, ObjectTypeInformation, type_buf.data(), static_cast<ULONG>(type_buf.size()), &ret_len) == 0) {
            const PUBLIC_OBJECT_TYPE_INFORMATION* ti =
                reinterpret_cast<const PUBLIC_OBJECT_TYPE_INFORMATION*>(type_buf.data());
            std::wstring type;
            if (string_from_unicode(&ti->TypeName, type)) {
                const std::wstring low = lower_copy(type);
                is_file = (low == L"file");
                if (is_file && result.entries.size() < kMaxResults * 2) {
                    if (NtQueryObject(dup, ObjectNameInformation, name_buf.data(),
                                      static_cast<ULONG>(name_buf.size()), &ret_len) == 0) {
                        const UNICODE_STRING* us = reinterpret_cast<const UNICODE_STRING*>(name_buf.data());
                        std::wstring nt_name;
                        if (string_from_unicode(us, nt_name) && !nt_name.empty()) {
                            const std::wstring dos = nt_path_to_dos(nt_name);
                            if (core::file_lock_object_matches(dos, target_display, target_is_dir)) {
                                core::FileLockEntry e;
                                e.pid = pid;
                                e.handle_type = L"File";
                                e.handle_value = static_cast<uint64_t>(h.handle_value);
                                e.can_close = true;
                                fill_process_identity(e, std::wstring());
                                result.entries.push_back(std::move(e));
                            }
                        }
                    }
                }
            }
        }
        CloseHandle(dup);
    }
    for (auto& kv : procs)
        CloseHandle(kv.second);
}

void cleanup_rm_api(RmApi& api)
{
    if (api.dll)
        FreeLibrary(api.dll);
    api.dll = nullptr;
}

} // namespace

FileLockScanResult file_lock_scan(const std::wstring& path, const std::atomic<bool>* cancel)
{
    FileLockScanResult result;
    const std::wstring display = core::file_lock_display_path(path);
    result.display_path = display;
    result.elevated = is_user_elevated();
    if (display.empty()) {
        result.error = L"Enter a file or folder path to search.";
        return result;
    }
    if (!file_or_dir_exists(display)) {
        result.error = L"Path not found: " + display;
        return result;
    }
    if (is_cancelled(cancel)) {
        result.cancelled = true;
        return result;
    }
    const bool is_dir = path_is_directory(display);
    std::vector<std::wstring> files;
    if (is_dir) {
        collect_folder_files(display, files, 0);
        if (files.empty())
            files.push_back(display); // still let RM answer for the folder itself
    } else {
        files.push_back(display);
    }

    RmApi rm = load_rm();
    scan_restart_manager(rm, files, result);
    cleanup_rm_api(rm);

    if (is_cancelled(cancel)) {
        result.cancelled = true;
        result.entries.clear();
        return result;
    }

    // Deep handle scan: folders (to catch directory handles and nested files)
    // and files where Restart Manager found nothing.
    const bool use_handle_scan = is_dir || result.entries.empty() || !result.rm_available;
    if (use_handle_scan) {
        scan_handles(display, is_dir, cancel, result);
        if (result.cancelled) {
            result.entries.clear();
            return result;
        }
    }
    const size_t before = result.entries.size();
    core::file_lock_dedupe_sort(result.entries, kMaxResults);
    if (before > kMaxResults)
        result.truncated = true;
    if (!result.elevated && (result.entries.empty() || result.needs_admin_hint))
        result.needs_admin_hint = true;
    result.ok = true;
    return result;
}

ActionResult file_lock_close_handle(uint32_t pid, uint64_t handle_value, const std::wstring& handle_type)
{
    if (ltm_dev_mode())
        return { false, L"Blocked in DEV sandbox" };
    if (pid == 0 || pid == 4)
        return { false, L"Protected system process" };
    if (handle_value == 0) {
        return { false, handle_type == L"File"
                            ? L"Close handle is not available for this result; end the task instead."
                            : L"Close handle is not supported for this handle type." };
    }
    const std::wstring img = query_process_image_path(pid);
    if (action_is_protected(pid, base_name(img)))
        return { false, L"Protected system process" };
    HANDLE hp = OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid);
    if (!hp)
        return { false, L"Could not open process to close the handle: " + format_win_error(GetLastError()) };
    HANDLE dup = nullptr;
    const BOOL ok = DuplicateHandle(hp, reinterpret_cast<HANDLE>(handle_value), GetCurrentProcess(), &dup, 0,
                                    FALSE, DUPLICATE_CLOSE_SOURCE);
    const DWORD err = ok ? 0 : GetLastError();
    if (ok && dup)
        CloseHandle(dup);
    CloseHandle(hp);
    if (!ok)
        return { false, L"Could not close the handle: " + format_win_error(err) };
    return { true, L"Closed handle in PID " + std::to_wstring(pid) };
}
