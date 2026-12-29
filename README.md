<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightTaskMgr icon">
</p>
<h1 align="center">LightTaskMgr</h1>
<p align="center"><strong>Fast native Windows task manager with Task Manager parity, performance graphs and LightCleaner integration.</strong></p>
<p align="center">
  <a href="https://github.com/LightSuite/LightTaskMgr/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightTaskMgr?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightTaskMgr?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <img src="docs/screenshots/hero-processes.png" alt="LightTaskMgr Processes filtered by 'light' showing the Light family" width="920">
</p>

## What it is

A native Win32 (C++17) task manager for the Light family. Same look and data sources as
Windows 11 Task Manager, plus extra controls, tray quick panel, self-updates and
LightCleaner/LightSuite integration. No telemetry; the only network access is the explicit
update check.

## Screenshots

<p align="center">
  <img src="docs/screenshots/performance.png" alt="Performance page with live CPU graph and CPU, memory, disk, Ethernet and GPU cards" width="920">
</p>

The hero shot above shows the Processes page filtered by `light` with the whole Light family
running (LightMusic, LightTaskMgr, LightAPM, LightExplorer, LightCleaner, LightCompressor,
LightSuite, LightAPO and LightMonitor), each with its real app icon and live metrics.

## Features

- **Processes & Details** — apps / background / Windows groups (or a persisted **Tree** view with
  parent→child links, expandable chevrons and aggregated parent CPU/Memory/Disk/Network/GPU),
  multi-select (Ctrl/Shift) with batch End task, Efficiency mode, Suspend/Resume and Priority,
  context actions (End process tree with count, Restart process, Bring to front, Open file location,
  Always for this app…), heatmapped columns, search and filters (`cpu>20`, `mem>500`, `pid:1234`,
  `user:name`, `disk>1`, `gpu>5`, `net>1`), dump, properties, CSV export, resource alerts. Columns
  resize, reorder by dragging, auto-fit and persist per page. Memory shows the private working
  set and CPU/Disk formats match Task Manager. Each row shows the app's real icon (window icon
  first, then the shell icon for the exe), extracted asynchronously and cached by image path;
  service hosts and processes without an icon get crisp generic gear/window-tile fallbacks.
- **Performance** — CPU, memory, disks, Ethernet/Wi-Fi and GPU (NPU when present) with smooth 60 s
  graphs and theme level bands: per-core stats/caches, composition bar + SMBIOS RAM info, disk
  transfer/capacity/page file/type, adapter IPv4/IPv6, GPU engines/memory/driver. Right-click the
  CPU graph to switch between **Overall utilization**, a **Logical processors** per-core grid and a
  single logical processor (the choice persists; the default window height fits the GPU card).
- **Rules & ProBalance** — persistent per-app rules (exe name or full-path wildcards): priority,
  CPU affinity mask, efficiency mode and CPU watchdog (lower priority / efficiency / SmartTrim),
  managed on the Rules page or from a process's context menu; optional ProBalance toggle and
  contention threshold in Settings temporarily lower noisy background apps and restore them when
  load drops (never foreground, protected, Light-family or non-Normal-priority processes).
- **Locked files** — sidebar nav item or `Ctrl+F` opens the finder: Restart Manager first plus a
  bounded handle-scan fallback, background search with Cancel, results with Close handle (where
  safely supported), Open file location, End task, Copy path and Show in Processes. **Add file or
  folder…** opens a native multi-select picker (Add file… / Add folder…); picked paths are
  normalized, de-duplicated and scanned one after another with results grouped per path (folders
  use the bounded scan and report honestly when no process is locking the path).
- **Window placement** — normal size/position and maximized state persist in settings and are
  validated against the monitor work area so the window never opens off-screen; LightCleaner
  opens start minimized in the tray while an already-running instance is still refocused.
- **App history** — usage recorded by LightTaskMgr itself (CPU time, disk, last active; persisted,
  sortable, searchable, deletable). Not Windows SRUM.
- **Startup apps** — Run keys (32/64-bit) and Startup folders; enable/disable and open location.
- **Users & Services** — WTS sessions with aggregates; SCM services with Start/Stop/Restart and
  Open Services.
- **LightCleaner integration** — header pill and Cleaner page drive LightLink (`boost`, `analyze`,
  `show_window`); publishes `taskmgr` state for LightSuite; never writes LightCleaner files.
- **Tray quick panel** — single-click the tray icon for a rounded Windows 11 flyout: live CPU/Memory
  sparklines, top process, uptime, LightCleaner Boost/Open, Refresh/Open rows. Double-click opens the
  window; right-click shows the menu.
- **Updates & options** — Settings leads with the opt-in **Open LightTaskMgr from the Task Manager
  entry** toggle (IFEO hook for taskbar → Task Manager, Ctrl+Shift+Esc and `taskmgr`; reversible,
  never overwrites third-party hooks), followed by Appearance, Refresh, Behavior, ProBalance and
  Data; the Updates card (GitHub release → setup + `.sha256` → unattended install) sits just above
  About at the bottom. Setup also installs Start Menu shortcuts **LightTaskMgr (ON)** and
  **LightTaskMgr (OFF)**; the same toggles are available as `--taskmgr-on` / `--taskmgr-off`.
- **Fast startup & lean footprint** — the shell, header and sidebar paint immediately while the
  process list, LightCleaner pill and background workers fill in asynchronously; performance/GPU
  sampling runs only while visible pages or the tray quick panel consume it, and working set is
  trimmed while parked in the tray.
- **Honest metrics** — unavailable values render `—`/`Not measured`; no fabricated data.

## Download

Grab `LightTaskMgr-v<version>-win64-setup.exe` from
[Releases](https://github.com/LightSuite/LightTaskMgr/releases/latest) (all-users install, shortcuts,
Apps entry) or the portable `LightTaskMgr-v<version>-win64.zip`; each asset has a `.sha256` sidecar.
Uninstall from Settings → Apps; `%APPDATA%\LightTaskMgr` is removed only if you tick the option.

## Usage

Setup registers the on-demand elevated task `LightTaskMgr Launch`, so the installed app starts
elevated without a UAC prompt; if the task is missing it falls back to one `runas` prompt. A second
launch reuses the existing window. Close hides to tray (configurable). Flags: `--version`, `--quit`,
`--minimized`, `--dev`, `--dev-root`, `--taskmgr-on`, `--taskmgr-off`.

## Compatibility

Windows 10 22H2 / Windows 11 x64. Production runs elevated so all processes and services are
manageable. `*-DEV.exe` / `--dev` stays unelevated (aborts if elevated) with isolated data
(`%APPDATA%\LightTaskMgr-DEV`), sandbox `%TEMP%\LightTaskMgr-dev-sandbox`, separate
mutex/AUMID/class/title, and every mutation blocked. Protected processes are never ended, suspended
or dumped. See `SECURITY.md`.

## Building

Requires MinGW-w64 UCRT64 (`g++`, `windres`, `objdump`) on `PATH`.

```bat
scripts\build.bat            :: full: app + setup + tests (TEST_OK, BUILD_OK)
scripts\build.bat skip-tests :: compile only
scripts\release-local.ps1    :: build + tests + package dist\ zip/setup/sha256
```

Outputs in `build\`: `LightTaskMgr.exe`, `LightTaskMgr-DEV.exe`, `LightTaskMgr-tests.exe`,
`LightTaskMgr-render.exe`, `LightTaskMgrSetup.exe`.

Windowless harness (fake in-memory data; never touches real processes, services, startup, users or
registry):

```powershell
build\LightTaskMgr-render.exe --render build\qa\renders   # 22 screens, light-96
build\LightTaskMgr-render.exe --flows build\qa\flows      # nav, processes, details, quick, pages, features (96 steps)
```

## Author

Daniel Khadour — MIT, see [LICENSE](LICENSE).
