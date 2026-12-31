<div align="center">

<img src="docs/screenshots/icon.png" alt="LightTaskMgr icon" width="96">

<h1>LightTaskMgr</h1>

<p><strong>Take back control of every running process</strong></p>

<p>LightTaskMgr replaces the built-in Task Manager with the same familiar pages — processes, performance, startup, users, services and details — plus a process tree, per-app rules, a locked-files finder and one-click LightCleaner Boost.</p>

<p>It starts fast, stays lean in the tray, and never invents a number. Native C++17, no Electron, no telemetry; the only network access is the update check you ask for.</p>

<p>
  <a href="https://github.com/LightSuite/LightTaskMgr/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightTaskMgr?style=flat&label=release&color=08C" alt="Latest release"></a>
  <a href="#notes"><img src="https://img.shields.io/badge/Windows%2010%2022H2%20%7C%2011%20x64-4493F8?style=flat-square&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightTaskMgr?style=flat&color=08C" alt="MIT License"></a>
</p>

<p>
  <a href="https://github.com/LightSuite/LightTaskMgr/releases/latest">Download</a> ·
  <a href="#features">Features</a> ·
  <a href="#screenshots">Screenshots</a> ·
  <a href="#installation">Installation</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#building-from-source">Build from source</a> ·
  <a href="#notes">Notes</a>
</p>

</div>

<p align="center"><img src="docs/screenshots/hero-processes.png" alt="LightTaskMgr Processes page filtered by 'light' showing the Light family" width="100%"></p>

## Why LightTaskMgr

Windows Task Manager can end a stuck app, but it will not hold per-app rules, find what is locking a file, or show a clean process tree with honest gaps. LightTaskMgr keeps the pages you already know and adds the tools you reach for when something is misbehaving.

| | LightTaskMgr | Windows Task Manager |
|---|---|---|
| Per-app rules (priority, CPU affinity, efficiency mode, CPU watchdog) | Yes, by exe name or path wildcard | No |
| ProBalance | Temporarily calms noisy background apps, then restores them | No |
| Locked-file finder | `Ctrl+F`: Restart Manager plus a bounded handle scan, with Close handle and End task | No |
| App history source | Recorded by LightTaskMgr itself | Windows SRUM |
| LightCleaner Boost | One-click from the header pill and Cleaner page | No |
| Drop-in replacement | Opt-in and reversible, with ON/OFF shortcuts | Built in |

<sub>LightTaskMgr can route Taskbar, Ctrl+Shift+Esc and `taskmgr` to itself. It never overwrites third-party hooks, and you can switch back at any time.</sub>

## Table of contents

- [Why LightTaskMgr](#why-lighttaskmgr)
- [Features](#features)
- [Screenshots](#screenshots)
- [Installation](#installation)
- [Usage](#usage)
- [Building from source](#building-from-source)
- [Notes](#notes)
- [Contributing](#contributing)
- [License](#license)
- [Acknowledgements](#acknowledgements)

## Features

**Processes**

- **Every process, in the view you want:** Apps, background and Windows groups, or a persisted tree with parent-to-child links and aggregated resources.
- **Real icons and honest metrics:** each row shows the app's real icon. Unavailable values render `—` or `Not measured` instead of a guess.
- **Multi-select actions:** select several processes and End, set Efficiency mode, Suspend/Resume or change Priority in one pass.
- **Context actions:** End process tree, Restart, Bring to front, Open file location, create a dump and open Properties.
- **Find things fast:** heatmapped columns, live filters such as `cpu>20`, `mem>500`, `pid:1234`, `user:name` and more, CSV export and resource alerts.
- **App history recorded honestly:** CPU time, disk and last active are recorded by LightTaskMgr itself — persisted, sortable, searchable and deletable. It is not Windows SRUM.
- **Columns that stay put:** resize, reorder by dragging, auto-fit and persist columns per page.

**Performance**

- **Performance that tells the truth:** CPU, memory, disks, Ethernet/Wi-Fi and GPU (NPU when present) with smooth 60-second graphs and theme level bands.
- **Details one click from the graph:** per-core stats, RAM composition, SMBIOS info, page file, IPv4/IPv6 and GPU engines.
- **CPU graph modes:** right-click the CPU graph to switch between overall, per-core grid and a single core.
- **Rules and ProBalance:** persistent per-app rules set priority, CPU affinity, efficiency mode and a CPU watchdog from the Rules page or a process's context menu. Enable ProBalance to temporarily calm noisy background apps and restore them when load drops; it never touches foreground, protected, Light-family or non-Normal-priority processes.

**Tools**

- **Find what's locking your files:** press `Ctrl+F` or open **Locked files**. Restart Manager runs first with a bounded handle-scan fallback, in the background with Cancel. Results offer Close handle, Open file location, End task, Copy path and Show in Processes. Add files or folders with a native multi-select picker — they are scanned in order and grouped per path, even when nothing locks them.
- **Services, startup, users and details:** start, stop and restart SCM services or open Services; toggle Run keys (32/64-bit) and Startup folder entries; view WTS sessions with aggregates; inspect process Details and copy paths.
- **LightCleaner Boost:** a header pill and the Cleaner page drive LightLink — Boost, Analyze and Show window — and publish `taskmgr` state for LightSuite. LightTaskMgr never writes LightCleaner files; Boost, Analyze and Open just work, with busy feedback while a boost is pending.
- **Opt-in Task Manager replacement:** route Taskbar, Ctrl+Shift+Esc and `taskmgr` to LightTaskMgr. It is reversible, never overwrites third-party hooks, and works from Settings, `--taskmgr-on` / `--taskmgr-off`, or the setup's **LightTaskMgr (ON)** and **LightTaskMgr (OFF)** Start Menu shortcuts.
- **In-app updates:** explicit GitHub release check with `.sha256` verification before an unattended install. Off by default.

**Tray & Desktop**

- **Tray quick panel:** CPU/memory sparklines, top process, uptime and LightCleaner Boost/Open. Click the tray icon to open, right-click for the menu.
- **Fast, lean start:** the shell paints immediately, data fills in asynchronously, sampling runs only while visible, and working set is trimmed while parked in the tray.
- **Window memory:** size, position and maximized state are remembered and validated against the work area.
- **Close hides to tray:** configurable in Settings.
- **Honest and private:** no telemetry, protected processes are never ended, suspended or dumped, and the only network access is the explicit update check.

## Screenshots

<p align="center"><img src="docs/screenshots/processes-tree.png" alt="Processes page in tree view" width="100%"></p>

<p align="center"><img src="docs/screenshots/rules.png" alt="Rules page with per-app rules and watchdogs" width="100%"></p>

<p align="center"><img src="docs/screenshots/locked-files.png" alt="Locked files results showing processes using a file" width="100%"></p>

## Installation

Download the latest release from [GitHub Releases](https://github.com/LightSuite/LightTaskMgr/releases/latest). Each asset has a `.sha256` sidecar.

| Asset | What it is |
|---|---|
| `LightTaskMgr-v<version>-win64-setup.exe` | Setup for all users, with shortcuts and an Apps entry. |
| `LightTaskMgr-v<version>-win64.zip` | Portable build. |

Uninstall from **Settings > Apps**. `%APPDATA%\LightTaskMgr` is removed only if you tick the option.

<details>
<summary>Elevation</summary>

Setup registers the on-demand elevated task `LightTaskMgr Launch`, so the installed app starts elevated without a UAC prompt. If the task is missing, the app falls back to one `runas` prompt. A second launch reuses the existing window.

</details>

## Usage

| To… | Do this |
|---|---|
| Open LightTaskMgr | Run `LightTaskMgr.exe`; a second launch reuses the existing window |
| Replace Windows Task Manager | Use the Start Menu shortcuts **LightTaskMgr (ON)** / **LightTaskMgr (OFF)**, the Settings option, or `LightTaskMgr.exe --taskmgr-on` / `--taskmgr-off` |
| Find what locks a file | Press `Ctrl+F` or open **Locked files**, then add files or folders |
| Filter processes | Type a filter in the Processes search, such as `cpu>20`, `mem>500`, `pid:1234` or `user:name` |
| Set a per-app rule | Open **Rules**, or right-click a process and choose the rule action |
| End or suspend processes | Select one or more processes, then choose the action; confirm in the dialog |
| Switch CPU graph mode | Right-click the CPU graph and pick overall, per-core grid or a single core |
| Run a LightCleaner boost | Click the LightCleaner Boost pill in the header, or use the **Cleaner** page |
| Start in the tray | Run `LightTaskMgr.exe --minimized` |
| Close the running instance | Run `LightTaskMgr.exe --quit` |
| Print the version | Run `LightTaskMgr.exe --version` |

## Building from source

Requires MinGW-w64 UCRT64 with `g++`, `windres` and `objdump` on `PATH`.

```bat
scripts\build.bat            :: full: app + setup + tests (TEST_OK, BUILD_OK)
scripts\build.bat skip-tests :: compile only
scripts\release-local.ps1    :: build + tests + package dist\ zip/setup/sha256
```

To build, install, verify and launch the current production version locally:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\release-local-run.ps1
```

This closes the running app, runs the local release build and tests, packages the artifacts, installs the production build (showing UAC when needed), verifies the installed executable's SHA-256, and leaves the installed app running.


Outputs in `build\`: `LightTaskMgr.exe`, `LightTaskMgr-DEV.exe`, `LightTaskMgr-tests.exe`, `LightTaskMgr-render.exe` and `LightTaskMgrSetup.exe`.

Windowless harness (fake in-memory data; never touches real processes, services, startup, users or registry):

```powershell
build\LightTaskMgr-render.exe --render build\qa\renders   # 22 screens, light-96
build\LightTaskMgr-render.exe --flows  build\qa\flows     # nav, processes, details, quick, pages, features
```

<details>
<summary>Under the hood</summary>

- Native Win32 C++17, owner-drawn DirectWrite UI; pure tested `src/core/` (process model, filter, format, history, alerts, settings, update).
- No telemetry or runtime network; the only network access is the explicit in-app GitHub release check and update, verified with SHA-256 before install and blocked in DEV.
- LightLink sends `boost`, `analyze` and `show_window` to `cleaner` and publishes `taskmgr` state every ~2 s; it never writes LightCleaner files.
- DEV isolates `%APPDATA%\LightTaskMgr-DEV`, fails closed if elevated, and blocks every process, service, startup and IFEO mutation.

</details>

## Notes

- **Compatibility:** Windows 10 22H2 and Windows 11, x64.
- **Elevation:** production runs elevated so all processes and services are manageable. Setup registers the `LightTaskMgr Launch` task; without it you get one `runas` prompt.
- **Protected processes:** never ended, suspended or dumped regardless of what you select.
- **Honest gaps:** some values Windows does not expose directly — such as startup impact — show `Not measured` instead of a number.
- **App history is local:** it is recorded by LightTaskMgr itself, not read from Windows SRUM.
- **DEV sandbox:** `LightTaskMgr-DEV.exe` / `--dev` stays unelevated with isolated data (`%APPDATA%\LightTaskMgr-DEV`), a sandbox under `%TEMP%\LightTaskMgr-dev-sandbox`, separate mutex, AUMID, class and title, and every mutation blocked. See `SECURITY.md`.

## Contributing

Found a bug or have an idea? Open an issue on [LightTaskMgr issues](https://github.com/LightSuite/LightTaskMgr/issues).

## License

MIT License. Created by Daniel Khadour. See [LICENSE](LICENSE).

## Acknowledgements

Created and maintained by Daniel Khadour. LightCleaner Boost and LightSuite state sharing use the shared LightLink protocol.
