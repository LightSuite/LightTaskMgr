# LightTaskMgr — QA Coverage Map

Reference map of controls and flows; update in one final edit when cases/controls change.
Never report NOT_COVERED items as PASS. Automated flows run with fake in-memory platform
fakes only (no real processes/services/startup/registry/users).

| Area | Case / control | Automated check | Visual / flow | Status |
|---|---|---|---|---|
| Foundation | DEV identity, mutex, AUMID, data roots, path canonicalization | `LightTaskMgr-tests.exe` identity checks | — | COVERED (tests) |
| Engine core | process model/sort (Windows processes as individual groups), filter, format, history, alerts, settings (INI roundtrip incl. column masks/width lists, Name-bit forcing, malformed-list rejection) | `LightTaskMgr-tests.exe` (engine unit checks) | — | COVERED (tests) |
| Task Manager IFEO | `taskmgr_replace_value_is_ours` (quoted absolute path, case-insensitive, trailing `--task-manager`, rejects other exe/relative/extra args); DEV blocks enable/disable | `LightTaskMgr-tests.exe` (`test_taskmgr_replace`) | — | COVERED (pure + DEV wall) |
| Processes | grouped list (Apps/Background/Windows), expandable group + child row, heatmaps (blended over the actual row surface so hover/selection never shows a light box behind values), Task Manager value parity (Memory = private working set; CPU list format 0%/0.3% like TM; Disk list always MB/s), sortable headers (CPU toggle + Name), search (`edge`) and numeric filter (`cpu>5`), selection, Efficiency mode confirm + fake action, End task confirm + fake terminate, command bar, context menu, CSV export (Save-as dialog), alerts | `--flows processes` (14 steps incl. `row-hover-heat`) + engine/view tests (`test_main`: formatters) | `flow-processes-*.png` (incl. `flow-processes-13-row-hover-heat.png`), `processes_light-96.png` | COVERED (flow, fake platform); live parity vs Windows Task Manager verified on installed v1.1.3 (hero capture: LightMusic 30.6 MB, LightAPO 3.9 MB); context menu/CSV Save-as dialog NC (below) |
| Columns (Processes) | flow layout, divider hover (`IDC_SIZEWE` state), live drag resize (CPU right edge +30 px grows only CPU; Memory keeps its width and shifts +30; Name unchanged; widths materialize on first drag), double-click auto-fit (Status 96→54, clamped to min 40..600), column reorder by hold-drag header (CPU dragged before Name; persisted `process_col_order`), hide/show, Auto-fit all, Reset to default, persisted mask/widths/order | `--flows processes` (`column-drag-resize`, `column-autofit-dblclick`, `column-visibility-reset`, `column-reorder-drag`) | `flow-processes-16..19-*.png` | COVERED (flow); native right-click header popup + real WM_SETCURSOR cursor NC (manual) |
| Columns (Details) | defaults preserved (13 dividers: one per visible column, fixed widths 66/78, Path fills to content right), drag PID right edge +20 px (only PID grows, Status keeps width and shifts +20), double-click auto-fit Status, reorder/reset, hide User, hide Path (default mode: Name fills), reset defaults | `--flows details` (4 steps: `details-defaults`, `details-drag-resize`, `details-autofit-dblclick`, `details-hide-path-reset`) | `flow-details-25..28-*.png`, `details_light-96.png` | COVERED (flow); native right-click header popup NC (manual) |
| Tray quick panel | single-click tray flyout: layout/hit-test for Boost, Open LightCleaner, Refresh, Open LightTaskMgr rows, no-LightCleaner layout, 144 DPI scaling; rounded panel paint (light + dark) with live CPU/Memory sparklines, top process, processes/uptime, LightCleaner status/actions, Refresh/Open rows | `--flows quick` (3 steps: `quick-layout-hit-test`, `quick-no-cleaner-layout`, `quick-dpi-scale`); `--render quick` (light); `--render-one ... quick 1 96` (dark) | `quick_light-96.png`, `quick_dark-96.png`, `docs/screenshots/quick.png` | COVERED (render light+dark, hit-test flow); real flyout window (WM_ACTIVATE/capture/live refresh/tray single-click) NC (manual) |
| Performance | resource sidebar (CPU, Memory, disks with type + %, single real Ethernet adapter, GPU; NPU only when present), smooth anti-aliased 60 s graphs + mini sparklines, theme-derived 25% level bands + 75/50/25% index labels, axis labels in header/footer strips, per-resource content parity: CPU 2-col stats; Memory usage + composition bar + pools/SMBIOS speed/slots/form factor/hardware reserved; Disk Active time + transfer-rate graphs + capacity/formatted/system/page file/type/response; Network throughput + send/receive + adapter/connection type/IPv4/IPv6; GPU engine grid + dedicated/shared graphs + driver info | render harness (`performance`, `perf-memory`, `perf-disk`, `perf-net`, `perf-gpu`; `--render build\qa\renders` = 14 screens); engine perf tests | `performance_light-96.png`, `perf-memory_light-96.png`, `perf-disk_light-96.png`, `perf-net_light-96.png`, `perf-gpu_light-96.png` (+ `performance_dark-96.png` from v1.0.1) | COVERED (render light; perf-* inspected v1.0.2); sidebar scroll/selection & dark perf-* NC (light-96 render only) |
| App history | table (Name, CPU time heatmap, Disk, Network `—`, Last active), caption row, sortable headers (CPU time toggle), search, selection, wheel/thumb drag | `--flows pages` (history sort toggle) | `history_light-96.png`, `flow-pages-21..22-*.png` | COVERED (render + sort flow) |
| App history | Delete usage history (confirm dialog → clears `history_` → writes `history.ini` via fake storage) | `--flows pages` (`history-delete`: dialog + fake write counter + status) | `flow-pages-23-history-delete.png` | COVERED (flow, fake platform) |
| Startup apps | table (Name, Publisher, Status, Startup impact `Not measured`, Location), sortable headers, search, selection, wheel/thumb drag | `--render startup`; `--flows pages` startup-page | `startup_light-96.png` | COVERED (render); sort/search NC (no flow) |
| Startup apps | Enable/Disable (`do_startup_toggle`: confirm → fake `startup_set_enabled` → refresh), Open location | `--flows pages` (`startup-toggle`: select Discord, confirm Disable, fake call + status) | `flow-pages-25-startup-toggle.png` | COVERED (flow, fake platform); real StartupApproved writes NC / manual DEV |
| Users | WTS session list, aggregates, expand to processes | render harness; engine users tests | `users_light-96.png` | COVERED (render); interactive state NC (no flow) |
| Details | flat process table (13 columns balanced with cell gaps; Priority/Path readable), column resize/visibility/auto-fit/reset/hide-Path reset, sorting, search, actions | `--flows details` (4 steps) + render harness | `details_light-96.png`, `flow-details-*.png` | COVERED (flow + render); row selection/actions NC in details flow (shared handlers with Processes) |
| Services | table (Name, PID, Description, Status, Group, Startup type), sortable headers, search, selection, wheel/thumb drag, Refresh (neutral button) | `--flows pages` services-page | `services_light-96.png` | COVERED (render + flow context) |
| Services | Start / Stop / Restart (Stop/Restart confirm via `do_service_action`) | `--flows pages` (`services-stop`: select AudioSrv, confirm Stop, fake `service_stop` + status; Start/Restart paths NC) | `flow-pages-27-services-stop.png` | PARTIAL (Stop covered; Start/Restart fake paths NC; real SCM writes blocked in DEV) |
| Services | Open Services (`do_service_action(L"", ServiceAction::OpenConsole)` → fake `open_services_console` counter) | `--flows pages` (`services-open-console`) | `flow-pages-28-services-open-console.png` | COVERED (flow, fake platform) |
| Cleaner | status card (Active/Ready/Not installed badge, path, last clean, LightLink state), How it works card, button enable states | `--render cleaner`; `--flows pages` cleaner-page | `cleaner_light-96.png` | COVERED (render + flow context) |
| Cleaner | Open LightCleaner / Boost / Analyze / Show window via LightLink; header pill click | `--flows pages` (`cleaner-boost`, `cleaner-analyze-open`: fake counters + status); pill click `--flows nav` | `flow-pages-30..31-*.png`, `flow-nav-*.png` | COVERED (flow, fake bridge); Show window button NC; real LightLink commands NC / manual DEV |
| Settings | scrollable cards: Updates (pinned first), theme segmented, refresh speed segmented, 4 toggles, Windows Task Manager checkbox, data folder button, About | `--render settings`; `--flows pages` settings-page | `settings_light-96.png` | COVERED (render + flow context) |
| Updates | core version compare / release JSON parse / setup + `.sha256` asset selection / trusted GitHub URL / SHA-256 extraction; DEV blocks launch task | `LightTaskMgr-tests.exe` (`test_update_core`) | — | COVERED (tests) |
| Updates | Settings card check → UpToDate / Available → Download & install (fake synchronous update check/download/install, state + status + action log) | `--flows pages` (`settings-update-uptodate`, `settings-update-available`, `settings-update-install`) | `flow-pages-41..43-*.png` | COVERED (flow, fakes); real WinHTTP/BCrypt/installer NC |
| Elevation | installed `LightTaskMgr Launch` task registration (`--elevated-launch`, highest), task_launch_run validation, IFEO `--task-manager` launching the elevated app without UAC | — | — | NC automated (verified manually after install: task query + run); real UAC prompt flow NC |
| Settings | Theme apply + persist (Dark/System/Light), refresh interval persist (`refresh_ms=2000`), Confirm before ending tasks toggle + persist, wheel scroll | `--flows pages` (`settings-theme-refresh`, `settings-toggle-confirm`, `settings-taskmgr-card`) | `flow-pages-33..34-*.png` | COVERED (flow, fake storage); OS theme apply NC |
| Settings | Windows Task Manager checkbox: enable/disable via fake `taskmgr_replace_enable/disable`, cached state, status line | `--flows pages` (`settings-taskmgr-enable`, `settings-taskmgr-disable`) | `flow-pages-35..37-settings-taskmgr-*.png` | COVERED (flow, fake platform) |
| Settings | Real HKLM IFEO `Debugger` registry write/flush/read-back, Conflict refusal (third-party value/UseFilter/subkeys), disable rollback/tidy, uninstall cleanup only ours | unit tests cover pure matcher + DEV block only | — | NC (real HKLM mutation; manual admin smoke) |
| Navigation | sidebar nav across 9 pages, search visibility per page, LightCleaner pill click (fake) | `--flows nav` (11 steps) | `flow-nav-*.png` | COVERED (flow) |
| DEV/elevation | `--dev` abort if elevated, sandbox, data leaf fail-closed, mutation walls (incl. Task Manager IFEO enable/disable) | `LightTaskMgr-tests.exe` (`test_dev_walls`, `test_taskmgr_replace`) | — | PARTIAL (automated unit walls); live DEV boot NC |

## Harness commands

- Renders (lean light-96 single screen): `build\LightTaskMgr-render.exe --render build\qa\renders <screen>`
  for `processes`, `performance`, `perf-memory`, `perf-disk`, `perf-net`, `perf-gpu`,
  `history`, `startup`, `users`, `details`, `services`, `cleaner`, `settings`, `quick`; expects
  `RENDER_DONE written=1 failures=0`.
  Full lean pass: `--render build\qa\renders` → `RENDER_DONE written=14 failures=0`.
- Flows: `build\LightTaskMgr-render.exe --flows build\qa\flows [flow|all]` with flows
  `nav` (11 steps), `processes` (14 steps), `details` (4 steps), `quick` (3 steps), `pages`
  (20 steps); full pass expects `FLOWS_DONE failures=0 steps=52`.
- PNGs inspected in v1.1.2: `flow-processes-13-row-hover-heat.png` (heat cells blended over
  the hovered row surface, no light box behind values); v1.1.1: `quick_light-96.png` and
  `quick_dark-96.png` (tray quick panel); v1.1.0: `settings` (Updates card pinned first);
  v1.0.2: `performance`, `perf-memory`, `perf-disk`, `perf-net`, `perf-gpu`, `processes`,
  `details` (light-96) plus the v1.0.1 dark render of `performance`.

## Out of automated scope (not covered / manual DEV)

- Real process/service/startup/user enumeration and real mutations (kill/suspend/priority/
  efficiency/dump, real SCM start/stop/restart, real StartupApproved writes).
- Real LightCleaner launch/LightLink commands and real LightLink state publishing.
- Real HKLM IFEO Task Manager registry mutation, conflict handling against a third-party
  value, and uninstall IFEO cleanup (DEV blocks mutations; verify manually as admin).
- Real Performance sampling against live hardware (SMBIOS/GPU-engine/PDH values, real disk
  capacity/page-file detection, real physical adapter filtering) — render fixtures cover the
  UI; engine smoke tests only check structural consistency of live samples unelevated.
- GPU temperature, DirectX version and Physical location are `—` when unavailable (no source
  wired yet); virtualization text remains `—` until a reliable source is added.
- UAC flow, modal dialog HWND loops, real tray flyout window activation/capture/live
  refresh (quick panel render, hit-test and DPI flow cover the shared geometry/paint),
  CSV file save dialog, live HWND inputs.
- Real in-app update network/installer path (WinHTTP GitHub, BCrypt SHA-256, unattended setup
  relaunch) and real scheduled launch task / IFEO elevated launch without UAC (manual after
  install; DEV blocks tasks; harness uses synchronous fakes).
- Native header right-click column popup (`TrackPopupMenu` on HWND), live `WM_SETCURSOR`
  horizontal-resize cursor, and real mouse capture while dragging column dividers or
  reordering columns (the headless flows exercise the same drag/double-click/toggle/
  auto-fit/reorder/reset handlers).
- Production install/uninstall of the setup executable.
