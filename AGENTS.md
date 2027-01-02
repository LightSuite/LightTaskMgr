# LightTaskMgr — Repo Agent Rules

Extends global (`~/.config/opencode/AGENTS.md`) and workspace (`windows_tools/AGENTS.md`).
Read `docs/agents/memory.md` first and update it at task close.

## UI look (mandatory)

**UI look**: read `windows_tools/UI-STANDARD.md` before any UI edit; it overrides older style wording.
Known visual gaps (seen in screenshots; some captures were mid-edit: confirm in code, delete the line if already fixed, fix only when that view is in scope):
- Settings on/off options are checkboxes: use toggles.
- Nav selection: apply the standard fill + accent pill.
- Process and detail tables follow the Shell profile.

## Purpose and architecture

- Native Win32 C++17 task manager for the Light family: processes/groups, performance graphs,
  app history (recorded by LightTaskMgr itself), startup apps, WTS users, process details,
  SCM services, LightCleaner bridge page, settings. Owner-drawn UI (DirectWrite), no
  telemetry/network at runtime.
- `src/core/`: pure tested logic (`process_model`, `filter`, `format`, `history`, `alerts`,
  `settings`, `update`). Keep Win32-free.
- `src/platform/`: `util` (identity/DEV), `storage`, `lightlink` (vendored protocol),
  `sampler`, `performance`, `process_actions`, `services`, `startup`, `users`,
  `cleaner_bridge`, `taskmgr_replace`, `task_scheduler` (on-demand elevated launch task),
  `file_lock`, `file_ops` (locked-file lookup/close and file delete/rename/move),
  `update` (WinHTTP GitHub release, BCrypt SHA-256, unattended setup install).
- `src/ui/`: `theme`, `text`, `gfx`, `ui_style.h`, `app_icon`, `tray`, `themed_menu`,
  `quick_panel` (tray flyout: layout + paint + windowless render + hit-test),
  `unlocker_window` (compact App-surface Unlocker window), `widgets`, `dialogs`,
  `main_window`, and page views (`processes_view`, `performance_view`, `history_view`,
  `startup_view`, `users_view`, `details_view`, `services_view`, `cleaner_view`,
  `settings_view`).
- `src/shell/`: `ltmshellext.cpp` (`IExplorerCommand` cascade launcher only, CLSID
  `{B7E4F2A1-6C3D-4F8E-9A2B-5D1C7E8F3A64}`, package `LightTaskMgr.ShellExtension`).
- `src/setup/`: self-elevating installer/uninstaller (`--auto`, `--unattended`, UAC, HKLM
  uninstall entry, `LightTaskMgr Launch` scheduled task, IFEO cleanup only for our exe,
  shell DLL + sparse MSIX package registration/unregistration; payloads 501-509).
- `src/tests/`: `test_main.cpp` (pure + platform tests) and windowless render/flow harness
  `src/tests/render/render_taskmgr.cpp`.

## Build, tests, and harness

- Build/tests: `scripts\build.bat` (runs `build-incremental.ps1`, then
  `build\LightTaskMgr-tests.exe`; expects `TEST_OK <n> checks` / `BUILD_OK`).
  `scripts\build.bat skip-tests` compiles only. Requires MinGW-w64 UCRT64 `g++`/`windres`
  in PATH (WinLibs UCRT64 works).
- Outputs: `build\LightTaskMgr.exe`, `build\LightTaskMgr-DEV.exe`,
  `build\LightTaskMgr-tests.exe`, `build\LightTaskMgr-render.exe`,
  `build\LightTaskMgrSetup.exe`.
- Harness (windowless, injected fake data; never enumerates or mutates real
  processes/services/startup/users, never shows dialogs):
  - `build\LightTaskMgr-render.exe --render <out_dir> [screen|all]` (default lean light-96;
    `all` = light/dark x 96/144). Screens: `processes`, `performance`, `performance-all`,
    `history`, `startup`, `users`, `details`, `services`, `cleaner`, `settings`.
  - `build\LightTaskMgr-render.exe --flows <out_dir> [flow|all]` (alias `--ux`). Flows: `nav`
    (sidebar nav across 9 pages, search visibility, fake LightCleaner pill click),
    `processes` (expand group, sort headers, column divider drag/auto-fit/visibility/reset,
    search/filter, Efficiency mode, End task), `details` (default columns, divider drag,
    auto-fit, hide Path, reset), `pages` (history sort/delete, startup toggle, services
    Stop/Open Services, cleaner Boost/Analyze/Open, settings update check/available/install,
    theme/refresh/toggles/Task Manager IFEO checkbox), `performance` (All graphs toggle
    on/off, persistence, keyboard, edge device layouts/scroll).
  - Outputs `RENDER_DONE written=<n> failures=<n>`, `FLOWS_DONE failures=<n> steps=<n>`;
    exit code non-zero on failures; no `--qa` flag.
- `scripts\release-local.ps1` stops the app, builds full, stages, packages `dist\`
  (`LightTaskMgr-v<ver>-win64.zip`, `-setup.exe`, sha256). Full GitHub release/tag/push
  requires explicit approval; local release/install and relaunch of the installed app are
  part of the global delivery rule.

## DEV sandbox and safety

- DEV if exe is `*-DEV.*` or `--dev`; fail-closed if elevated, invalid sandbox root, data leaf
  is not `LightTaskMgr-DEV`, or DEV mutex cannot be created.
- Production GUI runs elevated by default. Setup registers the on-demand elevated launch task
  `LightTaskMgr Launch` (`"<exe>" --elevated-launch`, highest run level) so everyday launches
  need no UAC prompt; `main.cpp` activates an existing window first, then runs
  `task_launch_run()` and only falls back to a single `runas` self-relaunch
  (`--relaunch-elevated`) when the task is missing/stale (manifest stays `asInvoker` so DEV
  stays unelevated). `--elevated-launch` marks an elevation attempt (no loop); UAC decline
  shows a clear message and exits 1. DEV never registers/uses OS tasks (platform blocks).
- DEV roots: sandbox `%TEMP%\LightTaskMgr-dev-sandbox` (validated non-reparse child under
  `%TEMP%`), data `%APPDATA%\LightTaskMgr-DEV`; DEV identity/mutex/AUMID/classes/titles
  distinct from prod.
- Walls: DEV blocks process termination, suspend/resume, priority, efficiency mode, dump,
  service start/stop/restart, startup mutations, LightCleaner launch/boost/analyze commands
  and Task Manager IFEO enable/disable (reads always allowed). Harness never kills real
  processes and never touches real services/startup/registry.
- Windows Task Manager redirect (opt-in, `platform/taskmgr_replace`): IFEO `Debugger` under
  `HKLM\...\Image File Execution Options\taskmgr.exe` may hold only our own value
  (`"<our_exe>" --task-manager`); never overwrite/delete third-party values, `UseFilter` or
  subkeys (report Conflict); uninstall cleanup removes only our value for the uninstalled
  exe; DEV blocks enable/disable; `--task-manager` is accepted and does not skip elevation.
- Protected processes are never killed/suspended/dumped: PID 0/4, System, Registry, Memory
  Compression, csrss, wininit, winlogon, services, lsass, smss, dwm, fontdrvhost. Confirm
  end task, "end process tree", efficiency mode, suspend, priority, dump, service
  stop/restart and startup toggle through themed dialogs; no silent killing.
- LightCleaner is a peer app: never write its config/state files or kill its process. Only
  send LightLink commands (`boost`, `analyze`, `show_window`) to key `cleaner` and launch its
  exe. Our LightLink app key is `taskmgr` (state published every ~2 s, dev disabled).

## Invariants

- Honesty: no fabricated metrics; unavailable values render `—` / `Not measured` (per-process
  network best effort, startup impact always `Not measured` in v1). App history is recorded
  by LightTaskMgr itself, never claimed as SRUM. No telemetry; the only network access is
  the explicit in-app update check/download from GitHub (`api.github.com` /
  `github.com/LightSuite/LightTaskMgr`), blocked in DEV, SHA-256 verified before install.
- UI: Light family visual language (theme.h tokens, DirectWrite text, Canvas, widgets);
  page-local state lives in `<page>_view.h` included by `main_window.h`, page functions
  implemented in `<page>_view.cpp` (only the page owner edits those two files); geometry
  shared between paint and hit-test; no `MessageBoxW` in views (dialogs per `UI-STANDARD.md` §5); call `relayout()` after layout changes.
- Shared contracts: foundation headers (`core/*.h`, `platform/*.h`, `main_window.h`) are
  owned by foundation; later agents make additive changes only and never rename/remove
  symbols. Engine agent owns `core/*.cpp` and platform implementation `.cpp`s (replace
  stubs); UI agents own their `*_view.h/.cpp`.
- Version: single source `src\app_version.h`; bump also `src\app.manifest` and
  `src\setup\setup.manifest` to `X.Y.Z.0`; release tags `v<version>`.

## Docs and QA

- Update `docs\qa-coverage.md` when adding controls/flows; never report uncovered steps as
  PASS. `docs\agents\memory.md` is authoritative floating memory. Don't commit machine paths,
  profiles, dumps, logs, or non-clean screenshots.