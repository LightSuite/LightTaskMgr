<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightTaskMgr icon">
</p>
<h1 align="center">LightTaskMgr</h1>
<p align="center"><strong>Fast native Windows task manager with performance graphs, startup/services control and LightCleaner integration.</strong></p>
<p align="center">
  <a href="https://github.com/LightSuite/LightTaskMgr/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightTaskMgr?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightTaskMgr?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <img src="docs/screenshots/hero-processes.png" alt="LightTaskMgr Processes filtered by 'light' showing the whole Light family" width="920">
</p>

## What it is

A native Win32 (C++17) task manager for the Light family: processes and app groups,
performance graphs, app history recorded by LightTaskMgr itself, startup apps, users,
process details, Windows services, LightCleaner integration, and settings. Owner-drawn
DirectWrite UI, no telemetry in the app; the only network access is the explicit in-app
update check.

## Why

Windows Task Manager is fine until you want heatmapped resource columns, resizable/reorderable
columns, LightLink integration and the same look as the rest of the Light apps. LightTaskMgr
keeps the Windows 11 layout and adds those without a WebView shell.

## Inspiration

Windows 11 Task Manager, rebuilt native for the Light family.

## Demo

<p align="center">
  <img src="docs/screenshots/demo.gif" alt="Navigating LightTaskMgr: Processes, Performance, App history, Startup apps, Users, Details, Services, Cleaner and Settings" width="900">
</p>

## Screenshots

<p align="center">
  <img src="docs/screenshots/processes.png" alt="Processes page with groups and heatmapped resource columns" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/performance.png" alt="Performance page with CPU graphs and stats" width="900">
  <img src="docs/screenshots/settings.png" alt="Settings page with the Updates card pinned first" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/details.png" alt="Details page" width="900">
  <img src="docs/screenshots/history.png" alt="App history page" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/startup.png" alt="Startup apps page" width="900">
  <img src="docs/screenshots/services.png" alt="Services page" width="900">
  <img src="docs/screenshots/users.png" alt="Users page" width="900">
  <img src="docs/screenshots/cleaner.png" alt="LightCleaner integration page" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/perf-memory.png" alt="Memory detail" width="440">
  <img src="docs/screenshots/perf-disk.png" alt="Disk detail" width="440">
  <img src="docs/screenshots/perf-net.png" alt="Network detail" width="440">
  <img src="docs/screenshots/perf-gpu.png" alt="GPU detail" width="440">
</p>
<p align="center">
  <img src="docs/screenshots/quick.png" alt="Tray quick panel with live CPU and Memory sparklines, top process and LightCleaner actions" width="340">
</p>

## Features

- **Processes:** apps, background processes and Windows processes grouped into expandable
  groups; Name, Status, CPU, Memory, Disk, Network and GPU columns with heatmaps;
  search/filter; Run new task, End task, Efficiency mode, Suspend/Resume, Priority, Create
  dump, Open location, Properties; right-click menu; CSV export; resource alerts.
- **Columns (Processes / Details):** ListView-style flow layout; every column resizes from
  its right edge, drag-reorders from the header, double-click auto-fits, and the header
  right-click menu toggles visibility, auto-fits all or resets to defaults. Visibility,
  widths and order persist per page in `config.ini` (`*_col_mask`, `*_col_widths`,
  `*_col_order`).
- **Performance:** CPU, memory, physical disks, physical Ethernet/Wi-Fi adapters, GPU and NPU
  (when present) with smooth anti-aliased 60 s history graphs, theme-derived 25% level bands
  and Windows 11 Task Manager parity: CPU utilization/speed/cores/caches, memory composition
  and pools/SMBIOS speed/slots/form factor/hardware reserved, disk active time/transfer
  rate/capacity/page file/type, network send/receive/connection type/IPv4+IPv6, GPU engine
  grid/dedicated+shared memory/driver version+date.
- **App history:** usage recorded by LightTaskMgr itself while running (persisted under the
  data folder; never presented as Windows SRUM data): CPU time, disk, network (`—`, not
  recorded in v1), last active; sortable, searchable, Delete usage history.
- **Startup apps:** HKCU/HKLM Run (32/64-bit) and Startup folders: Name, Publisher, Status,
  Startup impact (`Not measured`), Location; Enable/Disable with confirmation, Open location.
- **Users:** WTS sessions with aggregate CPU/memory/disk/network and expandable processes.
- **Details:** flat process table with Name, PID, status, user, CPU, memory, disk, network,
  GPU, threads, handles, priority and path plus the same search and actions.
- **Services:** SCM enumeration (Name, PID, Description, Status, Group, Startup type); Start,
  Stop, Restart (confirm), Open Services, Refresh, sortable headers and search.
- **Search filters** (Processes, Details, Services, Startup): plain text plus `cpu>20`,
  `mem>500`, `pid:1234`, `user:name`, `disk>1`, `gpu>5`, `net>1`.
- **LightCleaner integration:** header pill (`LightCleaner · …`) launches or focuses
  LightCleaner; the Cleaner page sends LightLink commands (`boost`, `analyze`, `show_window`)
  to the `cleaner` key and never writes LightCleaner's config/state files. LightTaskMgr
  publishes its summary state under key `taskmgr` (disabled in DEV).
- **Settings:** Updates card pinned first (check GitHub, download, SHA-256 verify, run the
  unattended installer), theme (System/Light/Dark), refresh interval (500 ms/1 s/2 s),
  confirm before ending tasks, minimize to tray, tray icon, resource alerts, Windows Task
  Manager entry, data folder, About.
- **Updates:** check → download → verify → install. The latest GitHub release for
  `LightSuite/LightTaskMgr` is parsed, the `LightTaskMgr-v<ver>-win64-setup.exe` asset and its
  `.sha256` sidecar are downloaded from github.com only, the hash is verified with BCrypt
  SHA-256, and the setup runs unattended into the current install folder.
- **Tray quick panel (Windows 11 flyout):** single-click the tray icon for a compact rounded
  Light-family flyout anchored to the taskbar area: app header, live CPU and Memory
  sparklines, top process, process count + uptime, LightCleaner Boost / Open LightCleaner
  quick actions (when installed), plus Refresh and Open LightTaskMgr rows. Double-click the
  tray icon opens the main window; right-click shows the menu (Quick panel / Open / Exit).
  Theme (light/dark) and accent follow the app settings.
- **Windows Task Manager entry (opt-in):** Settings → "Open LightTaskMgr from the Task
  Manager entry". Writes the standard Image File Execution Options `Debugger` hook at
  `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\taskmgr.exe`
  with `"<install path>\LightTaskMgr.exe" --task-manager`; taskbar right-click → Task Manager,
  Ctrl+Shift+Esc and `taskmgr` then open LightTaskMgr. Turn off restores Windows Task Manager;
  uninstall removes the value only if it still points at the LightTaskMgr.exe being
  uninstalled. Third-party `Debugger` values, `UseFilter` or subkeys are never overwritten or
  removed (conflict is reported).

## Download

Run `LightTaskMgr-v<version>-win64-setup.exe` from
[Releases](https://github.com/LightSuite/LightTaskMgr/releases/latest) for an all-users
install with Start Menu/Desktop shortcuts and an Apps entry, or take the portable
`LightTaskMgr-v<version>-win64.zip` and run the exe anywhere. Each asset has a `.sha256`
sidecar. Uninstall from Settings > Apps; app settings/history in `%APPDATA%\LightTaskMgr`
are removed only if you tick the option.

## Usage

The installed app starts elevated without a UAC prompt through the on-demand elevated launch
task registered by Setup (`LightTaskMgr Launch`, highest run level); if that task is missing
or stale it falls back to a single `runas` relaunch. It reuses an existing window instead of
starting a second instance. Close hides to the tray (with minimize-to-tray and show-tray
enabled); lightweight flags `--version`, `--quit`, `--minimized`, `--dev`, `--dev-root`. The
IFEO Task Manager entry launches the same app with `--task-manager`.

## Compatibility

Windows 10 22H2 / Windows 11 x64. Production runs elevated by default so all processes and
services are manageable; `*-DEV.exe` / `--dev` builds stay unelevated (abort if elevated) with
isolated data (`%APPDATA%\LightTaskMgr-DEV`), sandbox (`%TEMP%\LightTaskMgr-dev-sandbox`),
separate mutex/AUMID/class/title, and all mutations blocked (process
termination/suspend/priority/efficiency/dump, service start/stop/restart, startup changes,
LightCleaner launch/commands, Task Manager IFEO enable/disable). Protected processes are never
ended, suspended or dumped. Unavailable metrics render `—` or `Not measured` honestly. See
`SECURITY.md`.

## Building

Requires MinGW-w64 `g++`/`windres` (UCRT64) in `PATH`.

```bat
scripts\build.bat            :: full: app + setup + tests (TEST_OK, BUILD_OK)
scripts\build.bat skip-tests :: iteration: compile only, fast
scripts\release-local.ps1    :: build + tests + package dist\ zip/setup/sha256
```

Outputs in `build\`: `LightTaskMgr.exe`, `LightTaskMgr-DEV.exe`, `LightTaskMgr-tests.exe`,
`LightTaskMgr-render.exe`, `LightTaskMgrSetup.exe`.

Windowless harness (fake in-memory data; never enumerates or modifies real processes,
services, startup entries, registry or user sessions):

```powershell
build\LightTaskMgr-render.exe --render build\qa\renders             # 13 screens, light-96
build\LightTaskMgr-render.exe --flows build\qa\flows                # nav + processes + details + pages (48 steps)
```

Screens: `processes`, `performance`, `perf-memory`, `perf-disk`, `perf-net`, `perf-gpu`,
`history`, `startup`, `users`, `details`, `services`, `cleaner`, `settings`.

## Author

Daniel Khadour — MIT, see [LICENSE](LICENSE).
