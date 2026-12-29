#pragma once

#include <string>

// Filesystem storage under %APPDATA%\LightTaskMgr (DEV: \LightTaskMgr-DEV).
std::wstring storage_root();   // %APPDATA%\LightTaskMgr[-DEV] (created)
std::wstring config_path();    // root\config.ini (settings)
std::wstring history_path();   // root\history.ini (app usage history)
std::wstring logs_dir();       // root\logs (created)
std::wstring captures_dir();   // root\captures (created; dumps and CSV exports)

// Reads a text file. UTF-8 (with/without BOM), UTF-16 LE/BE BOM, or ANSI
// fallback -> UTF-16 std::wstring. Returns false when the file is missing.
bool read_text_file(const std::wstring& path, std::wstring& out);
bool write_text_file_atomic(const std::wstring& path, const std::wstring& text);
bool write_bytes_atomic(const std::wstring& path, const void* data, size_t size);
bool delete_path_any(const std::wstring& path); // file or empty dir, best effort

// Loads an RCDATA resource as UTF-8 -> UTF-16 text. Returns empty on failure.
std::wstring load_resource_text(int resource_id);
