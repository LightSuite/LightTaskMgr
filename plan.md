# LightTaskMgr — v1 plan (2026-12-28)

Native Win32 C++17 task manager for the Light family. Standalone app (own installer,
identity, DEV sandbox, harness) that mirrors Windows 11 Task Manager + extras and links to
LightCleaner through LightLink / launch, the same way LightMusic links to LightAPO.

## Scope

### v1 — parity with Windows Task Manager (Win11)

Pages (sidebar order):
1. **Processes** — apps / background processes / Windows processes; expandable app groups;
   columns Name (icon-ish), Status, CPU, Memory, Disk, Network, GPU; sortable by any column;
   heatmapped resource cells; selection; search box filters; command bar actions:
   *Run new task*, *End task* (confirm), *Efficiency mode* (toggle), *Suspend/Resume*,
   *Priority* (Normal/Below normal/High), *Create dump*, *Open file location*, *Properties*;
   right-click context menu with the same actions; CSV export.
2. **Performance** — sidebar list (CPU, Memory, each physical disk/volume, Ethernet/Wi-Fi,
   GPU, NPU when present) + 60 s history graph + stats panel:
   CPU model/base speed/cores/logical/virtualization/caches/uptime/processes/threads/handles;
   memory total/used/available/committed/cached/hardware reserved;
   disk model/bus (NVMe/SATA)/read/write/active time;
   network adapter/link/send/receive; GPU name/usage/dedicated/shared.
3. **App history** — usage recorded by LightTaskMgr itself while running (persisted to the
   data dir, 60 s flush): name, CPU time, disk, network(n/a), last active; *Delete usage
   history*; copy says clearly it is recorded by LightTaskMgr (no fake SRUM data).
4. **Startup apps** — HKCU/HKLM Run (32/64 views) + user/common Startup folders; name,
   publisher, status, startup impact (`Not measured`, honest — no boot tracing in v1);
   Enable/Disable via StartupApproved, Open location.
5. **Users** — WTS sessions: user, status, aggregate CPU/Memory/Disk/Network; expand to
   processes; read-only.
6. **Details** — flat process list: Name, PID, Status, User name, CPU, Memory, Disk, Network,
   GPU, Threads, Handles, Priority, Path; sortable; same search + actions.
7. **Services** — real SCM enumeration: Name, PID, Description, Status, Group, Startup type;
   Start / Stop / Restart; Open Services (services.msc); search filter.
8. **Cleaner** — LightCleaner integration page (see below).
9. **Settings** — theme (System/Light/Dark), refresh interval (500/1000/2000 ms), confirm
   before ending tasks, minimize to tray on close, tray icon, open data folder, About.

### Extras (v1)
- **Search filters** shared by Processes/Details/Services/Startup: plain text (name, publisher,
  PID, path) plus `cpu>20`, `mem>500`, `pid:1234`, `user:name`, `disk>1`, `gpu>5`, `net>1`.
- **Alerts**: status-strip warning when a process sustains >80% CPU or >2 GB RAM growth over
  10 s; action jumps to Processes sorted by the offending column.
- **Startup impact**: honest `Not measured` label (real boot tracing is v1.1).
- **CSV export** of the current Processes/Details view to the data dir (or user-chosen path).
- **LightCleaner pill** in the header (`LightCleaner · Boost`-style, cf. LightMusic → LightAPO)
  that launches/focuses LightCleaner; hidden/disabled with "Not installed" if absent.
- **LightLink**: publish our summary state under key `taskmgr` (cpu/mem/top process/uptime).
- **NPU column/card** best effort via PDH; hidden when unavailable. Per-process **network**
  is best effort (shown `—` when not available; v1 does not implement ETW network per process).

### v1.1 / pending (document in docs/pending.md, do not fake)
- UWP/AUMID grouping fidelity, wake locks/battery per process, real startup-impact boot trace,
  ETW per-process network, profiles (Game/Work), history graphs for GPU/NPU details,
  LightSuite hub card + quick panel.

## Non-negotiable rules (repo invariants)

- **Elevation**: production GUI elevates by default via single `runas` self-relaunch
  (`--relaunch-elevated`; manifest stays `asInvoker`); UAC decline shows a clear message and
  exits. DEV (`LightTaskMgr-DEV.exe` or `--dev`) must run **unelevated** and abort if elevated,
  with isolated data `%APPDATA%\LightTaskMgr-DEV`, sandbox `%TEMP%\LightTaskMgr-dev-sandbox`,
  separate mutex/AUMID/class/title. DEV blocks process termination/suspend/priority, service
  start/stop/restart, startup mutations, dump, and LightCleaner launch commands (reads allowed).
- **Safety**: never kill/suspend PID 0/4, System, Registry, Memory Compression, csrss,
  wininit, winlogon, services, lsass, smss, dwm, fontdrvhost; confirm end task and confirm
  "end process tree"; power throttling/priority actions only on user-owned or opted-in
  processes and always confirm; no silent killing. Never write LightCleaner config/state files;
  only send LightLink commands (`boost`, `analyze`, `show_window`) and launch its exe.
- **Honesty**: no fabricated metrics; unavailable values render `—` / `Not measured` and are
  documented. No telemetry/network calls.
- **DEV/harness**: windowless render harness never kills real processes, never touches real
  services/startup/registry; it injects fake snapshot/performance/services/startup/history.
- **UI**: Light family visual language from LightCleaner (theme.h tokens, DirectWrite text,
  Canvas, widgets); page-local state in per-view headers; geometry shared between paint and
  hit-test; no MessageBoxW inside views (use themed `dialog_message`/`dialog_prompt`).

## Architecture / files

```
LightTaskMgr/
  AGENTS.md  README.md  SECURITY.md  plan.md
  docs/agents/memory.md  docs/playbook.md  docs/qa-coverage.md  docs/pending.md
  scripts/build.bat  build-incremental.ps1  release-local.ps1  no-default-manifest.specs
  resources/LightTaskMgr.rc  LightTaskMgrSetup.rc  lighttaskmgr.ico
  src/app_version.h (1.0.0)  app.manifest  main.cpp  app.h/.cpp
  src/core/        pure, Win32-free
    process_model.h/.cpp   structs + grouping (Apps/Background/Windows) + sort + aggregates
    filter.h/.cpp          query parser + matcher for processes/services/startup
    format.h/.cpp          bytes, rates, %, duration, uptime, thousands separators
    history.h/.cpp         history entries + INI/CSV serialization + merge/trim
    alerts.h/.cpp          sustained-usage alert tracker (pure, tick(now, snapshot))
    settings.h/.cpp        settings struct + INI serialize/parse
  src/platform/
    util.h/.cpp            identity/DEV/elevation/paths/error format (adapted from LightCleaner)
    storage.h/.cpp         data dirs, atomic write, settings/history paths
    lightlink.h/.cpp       vendored protocol (copy from LightCleaner, unchanged API)
    sampler.h/.cpp         ProcessSampler::sample() -> core::Snapshot (NtQuerySystemInformation,
                           CPU%, IO deltas, windows app grouping, path/publisher/user caches,
                           EcoQoS/suspended state, PDH GPU%, best-effort network)
    performance.h/.cpp     PerformanceSampler: CPU/mem/disk/net/gpu/npu current + labels + 60-sample rings
    process_actions.h/.cpp terminate/tree/suspend/resume/priority/efficiency/dump/open/properties/
                           WCT/run-task; safety guard + DEV block
    services.h/.cpp        SCM enumerate + start/stop/restart + open services.msc
    startup.h/.cpp         Run keys + Startup folders enumerate/enable/disable/open
    users.h/.cpp           WTS sessions
    cleaner_bridge.h/.cpp  detect LightCleaner install/running/state, launch, LightLink commands
  src/ui/
    theme, text, gfx, widgets, dialogs, app_icon, tray, themed_menu, ui_style.h (from LightCleaner)
    main_window.h/.cpp     window, nav rail, header (title, search, action bar, cleaner pill),
                           timer tick, page dispatch, shared paint helpers, status strip, tray
    <page>_view.h/.cpp     processes, performance, history, startup, users, details, services,
                           cleaner, settings — each owns its state struct + member functions
  src/setup/setup.cpp  setup.manifest
  src/tests/test_main.cpp                 pure tests (models, filter, format, history, alerts, settings, dev identity)
  src/tests/render/render_taskmgr.cpp     windowless render/flows harness, fake data
```

### Contracts (owned by foundation, additive changes only afterwards)

- `core::Snapshot` (timestamp, `Agg totals`, `std::vector<ProcessInfo> processes`,
  `std::vector<AppGroup> groups`) — `ProcessInfo` carries pid/ppid/name/display/path/description/
  company/user/cmdline, working_set, private_bytes, cpu_percent, cpu_time_100ns, disk_read_bps,
  disk_write_bps, net_sent_bps/net_recv_bps + `net_known`, gpu_percent, threads, handles,
  session, priority_class, start_time, flags (elevated, efficient, suspended, wow64),
  category (App/Background/Windows). `Agg` carries cpu_percent, mem bytes/percent, disk_percent,
  disk_read/write_bps, net_percent, net_sent/recv_bps, gpu_percent, npu_percent, counts.
- `platform::ProcessSampler` with `const core::Snapshot& sample()`; `platform::PerformanceSampler`
  with `const PerformanceData& sample()`; `PerformanceData` has history ring arrays (60 points)
  and label strings for the stats panels.
- `MainWindow` accessors for pages: `snapshot()`, `perf()`, services/startup/users/history
  vectors (refreshed on page enter + timer), `cleaner()`, `settings()`, `search_text()`,
  `scale(int)`, `theme()`, `fonts()`, `layout()`; action helpers `do_end_task(pid, tree)`,
  `do_efficiency(pid)`, `do_suspend(pid)`, `do_priority(pid, cls)`, `do_dump(pid)`,
  `do_open_location(path)`, `do_properties(path)`, `do_run_task()`, `do_service_action(...)`,
  `do_startup_toggle(...)`, `do_cleaner_open()/boost()/analyze()`, `set_status(...)`,
  `switch_page(int)`.
- Page pattern: `<page>_view.h` declares `struct <Page>ViewState` + free paint/mouse/key
  functions taking `MainWindow&`; `<page>_view.cpp` implements them. Only the page owner edits
  those two files. `main_window.h` includes all view headers and holds the state structs.

## Checklist (single source of progress; tick as items land)

### Phase 1 — Foundation (scaffold + contracts)
- [x] Repo `LightTaskMgr/` scaffold copied/adapted from LightCleaner (identity, DEV, build, resources, setup, version 1.0.0)
- [x] `scripts/build.bat` (`skip-tests` + full) and `scripts/release-local.ps1` adapted; outputs `LightTaskMgr.exe`, `-DEV.exe`, `-tests.exe`, `-render.exe`, `Setup.exe`
- [x] `src/main.cpp` elevation-by-default (single `runas`) + DEV fail-closed; flags `--version/--quit/--minimized/--dev/--dev-root`
- [x] Shared headers frozen: `core/{process_model,filter,format,history,alerts,settings}.h`, `platform/{sampler,performance,process_actions,services,startup,users,cleaner_bridge}.h`
- [x] Stub platform `.cpp` link; `MainWindow` shell with sidebar nav (9 pages), header search, command bar area, LightCleaner pill, sampler/perf timers, LightLink publish (`taskmgr`)
- [x] Per-page stub `*_view.h/.cpp` with fixed member signatures + state structs
- [x] `test_main.cpp` skeleton (`TEST_OK`), `render_taskmgr.cpp` with fake fixtures (`RENDER_DONE`, `FLOWS_DONE`)
- [x] Docs skeleton (`AGENTS.md`, `README.md`, `SECURITY.md`, `docs/agents/memory.md`, `docs/playbook.md`, `docs/qa-coverage.md`, `docs/pending.md`)
- [x] Gate: `cmd /c scripts\build.bat` → `TEST_OK` + `BUILD_OK`; render PNG non-blank

### Phase 2 — Engine (core + platform)
- [x] `core/process_model.cpp`: grouping Apps/Background/Windows, sorting, aggregates, protected-process list
- [x] `core/filter.cpp` (`cpu>N`, `mem>N`, `pid:N`, `user:X`, `disk>N`, `gpu>N`, `net>N`, free text), `core/format.cpp`
- [x] `core/history.cpp` (merge/trim/serialize INI/CSV), `core/alerts.cpp` (sustained CPU/RAM), `core/settings.cpp` (INI roundtrip)
- [x] `platform/sampler.cpp`: real snapshot via NtQuerySystemInformation (CPU%, mem, IO deltas, threads/handles/session/priority/start, path/publisher/user/cmdline caches, EcoQoS/suspended flags, window→app grouping, GPU% via PDH, network best effort)
- [x] `platform/performance.cpp`: CPU per core/speed/caches, memory, disks (model/bus/activity/rw), network (adapters/link/rw), GPU (name/util/dedicated/shared), NPU best effort, 60-sample history rings, uptime/process/thread/handle counts
- [x] `platform/process_actions.cpp`: terminate/tree (protected guard), suspend/resume, priority, efficiency mode, dump, open location, properties, WCT, run new task; DEV blocks all mutations
- [x] `platform/services.cpp` (SCM enum + start/stop/restart), `platform/startup.cpp` (Run 32/64 + Startup folders, StartupApproved toggle, open location), `platform/users.cpp` (WTS sessions)
- [x] `platform/cleaner_bridge.cpp`: detect LightCleaner (install/state), launch, LightLink `boost`/`analyze`/`show_window`
- [x] `test_main.cpp`: core unit tests (model/filter/format/history/alerts/settings/DEV identity); `TEST_OK`

### Phase 2 — UI primary pages
- [x] **Processes**: grouped list (Apps/Background/Windows), expand/collapse, heatmapped CPU/Mem/Disk/Net/GPU, status badges (Eco, suspended), sortable columns, selection, search/filter, command bar (Run new task, End task, Efficiency mode, Suspend/Resume, Priority, Dump, Open location, Properties), context menu, CSV export, alerts banner
- [x] **Details**: flat list with columns (Name, PID, Status, User, CPU, Memory, Disk, Network, GPU, Threads, Handles, Priority, Path), sorting, search, same actions
- [x] **Performance**: sidebar resource cards (CPU, memory, disks, network, GPU, NPU if present) + 60 s graph + per-resource stats panel
- [x] **Users**: WTS sessions list + aggregates + expand to processes

### Phase 2 — UI secondary pages + integration + docs
- [x] **App history**: recorded usage table (CPU time, disk, network `—`, last active), "recorded by LightTaskMgr" caption, Delete usage history
- [x] **Startup apps**: Name/Publisher/Status/Impact (`Not measured`), Enable/Disable, Open location, search
- [x] **Services**: Name/PID/Description/Status/Group, Start/Stop/Restart, Open Services, search
- [x] **Cleaner**: LightCleaner status card + Open / Boost / Analyze / Show actions; header pill (`LightCleaner · …`, hidden/disabled when not installed)
- [x] **Settings**: theme (System/Light/Dark), refresh interval, confirm end task, tray/minimize, data folder, About (+ persisted)
- [x] Docs completed: `README`, `AGENTS`, `SECURITY`, `docs/qa-coverage.md` (pages/controls/flows), `docs/pending.md` (v1.1), `docs/agents/memory.md`, `docs/playbook.md`

### Phase 3 — QA, integration, delivery
- [x] Build green (`scripts\build.bat` → `TEST_OK 306 checks` + `BUILD_OK`)
- [x] Visual QA: lean light-96 renders of all 9 screens inspected from PNGs (no clipped/overlapping text, consistent Light style); details columns rebalanced, history caption shortened, services Refresh neutral, new Settings Task Manager card inspected
- [x] Flows green: `nav` (11), `processes` (9), `pages` (17) = 37 steps, search filter, sort, selection, expand group, cleaner pill/actions, settings toggles, Task Manager IFEO toggle (fake platform only)
- [x] Taskbar right-click Task Manager entry via IFEO Debugger (opt-in Settings toggle, safe conflict handling, uninstall cleanup, unit tests)
- [x] Docs final edit (qa-coverage/memory/playbook/pending); plan checkboxes ticked
- [x] Delivery: `scripts\release-local.ps1` once → install in `%ProgramFiles%\LightTaskMgr`, enable IFEO entry for installed exe, relaunch elevated, hash == build output, PID running, leave open
- [x] Report: files, geometry/constants, commands + results, unverified items

## Execution phases (subagents)

| Phase | Agent | Owns | Deliverable / exit |
|---|---|---|---|
| 1 | Foundation | repo scaffold, scripts, resources, `main.cpp`, `app.*`, contracts (`core/process_model.h`, view headers, platform headers with stub .cpp), base UI infra, `main_window.*`, `render_taskmgr.cpp`, docs skeleton | `cmd /c scripts\build.bat` prints `TEST_OK` + `BUILD_OK`; render harness outputs PNG for Processes stub; `release-local.ps1` present (adapted) |

**Phase 1 checklist (foundation):**

- [x] Repo scaffold, `AGENTS.md`, `README.md`, `SECURITY.md`, docs skeleton (memory, playbook, qa-coverage, pending)
- [x] `scripts/build.bat`, `build-incremental.ps1`, `release-local.ps1`, `no-default-manifest.specs`, resources rc + icon, manifests, `app_version.h` (1.0.0)
- [x] Base UI infra copied/adapted (`theme`, `text`, `gfx`, `widgets`, `ui_style`, `dialogs`, `app_icon`, `tray`, `themed_menu`)
- [x] `platform/util`, `platform/storage`, `platform/lightlink` (LTM identity, DEV sandbox, atomic storage)
- [x] Core/platform contracts as final headers + compiling stub `.cpp`s
- [x] `main.cpp` (prod single-window + UAC `runas` relaunch; DEV fail-closed), `app.h/.cpp`
- [x] `main_window.h/.cpp` (nav rail, header search, LightCleaner pill, status strip, shared painters, actions) + 9 page stub views
- [x] `src/setup/setup.cpp` adapted (install dir `%ProgramFiles%\LightTaskMgr`, shortcuts, uninstall entry, RCDATA 501)
- [x] Tests (`TEST_OK 22 checks`) + windowless render/flow harness (`--render` 9 screens light-96, `--flows nav`, `--render-one` self re-exec)
- [x] Verification: `scripts\build.bat` → `TEST_OK` + `BUILD_OK`; `processes` render inspected; `--render` all 9 screens and `--flows nav` pass
| 2 | Engine | `src/core/*.cpp` (except headers), `src/platform/{sampler,performance,process_actions,services,startup,users,cleaner_bridge}.*`, `src/tests/test_main.cpp` | real sampler/perf/actions/services/startup/users/cleaner implemented; tests pass |
| 2 | UI primary | `processes_view.h/.cpp`, `details_view.h/.cpp`, `performance_view.h/.cpp`, `users_view.h/.cpp` | full parity interaction for those pages + CSV export + alerts strip |
| 2 | UI secondary | `history_view`, `startup_view`, `services_view`, `cleaner_view`, `settings_view` (.h/.cpp), `docs/*`, README/AGENTS/SECURITY | pages implemented, LightCleaner pill + page, docs complete |
| 3 | QA / integration | build fixes, visual QA renders (read PNGs), flows, docs update, release-local, install/relaunch/hash/PID | all tests green, renders inspected, installed copy running |

Subagent rules: tick `- [x]` the matching checklist items in `plan.md` when your phase lands
(and report anything you could not tick); additive changes to shared headers only (never
rename/remove foundation symbols); edit only owned files; build with
`cmd /c scripts\build.bat skip-tests` while iterating; read only summary/FAIL lines; no `all`
matrices; report files, commands, results.

## Follow-up v1.0.1 (2026-12-28)
- [x] Resizable columns on Processes (7) and Details (13): drag resize, hover `IDC_SIZEWE` cursor, double-click auto-fit, subtle header dividers, header right-click native menu (column visibility, Name always visible/disabled, Auto-fit all, Reset to default), persisted `*_col_mask`/`*_col_widths`, defaults preserved exactly
- [x] Smooth anti-aliased graphs in `performance_view.cpp` (monotone cubic PCHIP interpolation clamped to [0, max], per-column AA fill/line spans, smooth mini sparklines); no GDI drawing path
- [x] Theme-derived 25% level background bands (neutral base, accent mid tints, subtle warn top band) + subtle 75/50/25% right-edge index labels in light and dark; inspected `performance_light-96.png` and `performance_dark-96.png`
- [x] Harness: `column-drag-resize`, `column-autofit-dblclick`, `column-visibility-reset` in `processes`; new `details` flow (4 steps); settings roundtrip unit test (338 checks)
- [x] Version 1.0.1 (`app_version.h`, `app.manifest`, `setup.manifest`), new pulse icon picked up by build, docs updated (README, qa-coverage, pending, memory, playbook)
- [x] Renders (`RENDER_DONE written=9 failures=0` + dark-96 performance), flows (`FLOWS_DONE failures=0 steps=44`), release-local, elevated install, IFEO + hash + PID verified

## Follow-up v1.2.0 (2026-12-29) — process icons, quick toggles, Settings hierarchy
- [x] Real process icons in Processes flat/tree rows, Details rows and quick-panel top process: path-keyed async cache (`core/icon_cache`, `platform/process_icons`), window icon priority (`WM_GETICON` big/small > class big/small) then shell 48 px/32 px exe icon, premultiplied BGRA conversion + Canvas area-filtered alpha blit; vector fallbacks (gear for svchost/Service Host, blue/white window tile otherwise); shared paint/hit-test/auto-fit name geometry (16 px icon + 8 px gap before text)
- [x] CLI `--taskmgr-on` / `--taskmgr-off` (elevates via existing runas preserving flag, idempotent, DEV blocked exit 2, no main UI) + setup Start Menu shortcuts `LightTaskMgr (ON)` / `LightTaskMgr (OFF)` (args set on shell links, removed on uninstall incl. legacy per-user links); pure specs/tests
- [x] Settings reordered: N1 Task Manager integration toggle first/top; Appearance + Refresh; Behavior + ProBalance; Data; Updates second-to-last; About last
- [x] Tests/flows/renders: `TEST_OK 582 checks`; `FLOWS_DONE failures=0 steps=100` (`process-icons`, `tree-icon-indent`, `settings-taskmgr-top`, `settings-scrolled-bottom`, `settings-updates-before-about`); light-96/dark-96 `processes`, `processes-tree`, `details`, `quick`, `settings`, `settings-probalance` inspected
- [x] Docs updated (`README`, `docs/qa-coverage.md`, `docs/pending.md`, `docs/agents/memory.md`); release-local + elevated install/relaunch/hash/PID (no commit/push/tag/release)

## Verification

- `scripts\build.bat` (full) → `TEST_OK <n> checks` + `BUILD_OK`.
- `build\LightTaskMgr-render.exe --render build\qa\renders` (9 screens, light-96 lean) —
  inspect PNGs for clipped text, overlap, spacing, consistent Light styling.
- `build\LightTaskMgr-render.exe --flows build\qa\flows` — page nav, search filter, sort,
  selection, expand group, cleaner pill/action, settings toggles (fake platform only).
- Local delivery: `scripts\release-local.ps1` once → install to `%ProgramFiles%\LightTaskMgr`
  (elevated), relaunch, verify installed hash == build hash and running PID, leave open.
- DEV smoke only through `LightTaskMgr-DEV.exe` (never kill real processes during QA).
