# LightTaskMgr — top-3 features (2026-12-28)

Living checklist; tick items as they land. No git commit/push/tag/release for this work.

## Scope
1. Process tree + multi-selection + batch/tree/restart/bring-to-front actions.
2. Locked files finder (Restart Manager + handle-scan fallback, background scan, results feed Processes).
3. Persistent rules page + lightweight ProBalance engine + Settings toggle.

## Core (pure, tests)
- [x] `core/process_tree.h/.cpp`: parent→child forest, cycle-safe, ancestors kept by filter, pre-order rows, bottom-up aggregates, sort, subtree count
- [x] `core/file_lock.h/.cpp`: path normalize/display, result dedupe by PID, handle-type merge, sort, cap, path match helper
- [x] `core/rules.h/.cpp`: wildcard match (case-insensitive), exe/path rules, serialization round-trip, summary/status, priority labels
- [x] `core/rule_engine.h/.cpp`: persistent actions once per process instance, watchdog duration+cooldown, smart trim/priority/efficiency actions, denied notices once, never terminate
- [x] `core/probalance.h/.cpp`: contention threshold, skip foreground/protected/light/non-Normal, restrain to Below normal, restore on clear/disable/exit, exclude
- [x] `core/settings.h/.cpp`: persist `probalance_enabled` (default OFF), `probalance_threshold`, `rules`, `process_tree_mode`, `process_tree_expanded`
- [x] `test_main.cpp`: focused unit checks for all above

## Platform
- [x] `process_actions`: `action_restart_process`, `action_bring_to_front`, `action_set_affinity`, `action_smart_trim` (+ DEV walls)
- [x] `platform/file_lock.h/.cpp`: Restart Manager scan, `NtQuerySystemInformation` handle-scan fallback with caps/cancel, close-handle via `DuplicateHandle(DUPLICATE_CLOSE_SOURCE)` guarded + DEV blocked

## UI
- [x] Shared: new pages `Rules`, `Locked files` in sidebar (enum stable, display before Settings), titles/glyphs, Ctrl+F finder + header finder button
- [x] Processes: tree mode toggle (List/Tree), rows/chevrons/indent/aggregates, cached model per snapshot, persisted tree state, filter keeps ancestors
- [x] Processes: multi-select (Ctrl/Shift/click-empty), batch End/Efficiency/Suspend/Priority, context menu End tree (count), Restart, Bring to front, Open location, Always for this app
- [x] Processes: ProBalance restrained indicator + notice strip with Exclude
- [x] Rules page: list cards (enabled, description, match status), add/edit form, toggle, delete
- [x] Locked files page: path input + paste, Search/Cancel background scan, results table, actions (Close handle/Open location/End task/Copy path/Show in Processes), admin hint
- [x] Settings: ProBalance card with toggle + threshold stepper
- [x] MainWindow automation: run rules + ProBalance on refresh ticks, restore on exit, notices

## Harness / QA
- [x] Harness fakes for new platform actions/files scan; fake windows; new screens `rules`, `finder`; nav flow updated
- [x] New flows: tree/multi-select, rules CRUD, ProBalance notice/exclude/restrained + critical no-action, finder fake results/actions
- [x] Full build `scripts\build.bat` → `TEST_OK` + `BUILD_OK`
- [x] Lean light-96 renders inspected (processes tree/notice, rules, finder, settings)
- [x] Docs: `docs/qa-coverage.md`, `docs/agents/memory.md`, README feature bullets; version bump 1.2.0
- [x] Delivery: `release-local.ps1 -BackupDir <TEMP>`, elevated install, relaunch, hash == build, PID; no commit/push/tag/release

## Addendum requirements (same working tree, still uncommitted)
- [x] Window placement persistence: normal size/position + maximized in settings; work-area validation via pure `clamp_window_placement`; save on move/size/close/tray-hide; maximized restore keeps saved normal rect; DPI-aware logical conversion
- [x] Default window height 820 (was 760), migrated from old default when no placement saved; Performance render shows Ethernet + GPU 0 with bottom margin; monitor work-area clamp
- [x] CPU graph right-click menu (themed): Overall utilization / Logical processors (grid) / Single logical processor submenu; radio checks, disabled `—` when per-core data unavailable; persisted `perf_cpu_mode`/`perf_cpu_core` default overall; per-core history rings up to 64; harness tests menu options, grid, single core, back to overall
- [x] LightCleaner pill single source of truth: `Boost` label sends LightLink boost (not Open); `Open` launches/opens; harness asserts Boost click increments boost fake and not open
- [x] Fresh LightCleaner launch uses `--minimized` + `SW_SHOWMINNOACTIVE` (tray); pure launch spec + harness assertion; existing running instance keeps refocus contract
- [x] Final verification: `TEST_OK 525 checks`, renders 21/21, flows 92 steps/0 failures, docs/README updated, delivery done
