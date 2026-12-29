# Security

- **No telemetry or network.** LightTaskMgr makes no network calls at runtime and never
  downloads or uploads anything.
- **Elevation by default.** The production GUI elevates via a single standard UAC `runas`
  self-relaunch (`--relaunch-elevated`); the manifest stays `asInvoker` so DEV runs
  unelevated. Declining UAC shows a clear message and exits.
- **DEV is fail-closed.** `LightTaskMgr-DEV.exe` / `--dev` aborts if elevated, validates the
  sandbox root (`%TEMP%\LightTaskMgr-dev-sandbox`, non-reparse child of `%TEMP%`) and data
  leaf (`%APPDATA%\LightTaskMgr-DEV`), uses a distinct mutex, AUMID, window class and title,
  and blocks all mutations: process termination/suspend/priority/efficiency mode/dump,
  service start/stop/restart, startup changes, LightCleaner launch/boost/analyze commands and
  Task Manager IFEO enable/disable. Reads remain allowed; the harness stays hermetic.
- **Opt-in Task Manager IFEO redirect.** The Settings switch writes only the
  `Debugger` value under
  `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\taskmgr.exe`
  and sets it to `"<this exe>" --task-manager`. Query is read-only. Enable/disable refuse
  when another tool owns the entry (other `Debugger` value, `UseFilter` or subkeys) and
  never overwrite, delete or repurpose third-party values; disable deletes only our own
  value (case-insensitive path match with trailing `--task-manager`) and removes the key
  only when empty. Enable flushes and reads back the value and rolls back on failure.
  Uninstall removes the value only when it matches the LightTaskMgr.exe being uninstalled
  (optional `--task-manager`). `taskmgr.exe` and system files are never modified.
- **Protected processes and confirmations.** PID 0/4, System, Registry, Memory Compression,
  csrss, wininit, winlogon, services, lsass, smss, dwm and fontdrvhost are rejected by the
  action guard before any Win32 call. Destructive actions (end task/tree, efficiency mode,
  suspend, priority, dump, service stop/restart, startup toggle, delete usage history)
  require a themed confirmation dialog; there is no silent killing.
- **LightCleaner peer isolation.** LightTaskMgr only reads LightCleaner's LightLink status
  and sends LightLink commands (`boost`, `analyze`, `show_window`) or launches its
  executable. It never edits LightCleaner's config/state files and never kills its process.
- **Dumps and exports.** Memory dumps are written only under the app's data folder
  (`captures` subfolder). CSV exports are written wherever the user picks in the standard
  Save-as dialog (default folder: Documents); the headless harness writes to `captures`.
  Usage history and settings live in `history.ini` and `config.ini` under the data folder
  (atomic writes).
- **No secrets.** No credentials, tokens or machine-specific paths are stored in code, logs
  or the repository.
- **Harness is hermetic.** The windowless render/flow harness injects fake data and never
  touches real processes, services, startup entries, registry or user sessions.
- Report security issues through the repository issue tracker (no secrets in reports).
