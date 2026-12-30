# LightTaskMgr — Playbook

One dated line per real lesson: `- YYYY-MM-DD — finding/lesson`.

- 2026-12-28 — The windowless render harness unity-includes all `*_view.cpp` in one TU: prefix view-local anonymous-namespace helpers uniquely (`hist_`/`stp_`/`svcp_`/`clnp_`/`setp_`) to avoid redefinition collisions.
- 2026-12-28 — Check empty-name guards against special-case actions first: `do_service_action(L"", OpenConsole)` must handle `OpenConsole` before the empty-name early return so UI views route every service action through one function.
- 2026-12-28 — Column header geometry (col rects + divider_x/divider_col) is computed once per page in the layout function and reused by paint, sort hit-test, divider hover/drag and auto-fit; double-click is detected with GetTickCount64 on divider clicks because the window class has no CS_DBLCLKS.
- 2026-12-28 — Harness flow assertions read view state directly; after a handler toggles expand/search, call the view's pure build (`procs_build`) or capture before asserting rows/children, or state lags one paint behind.
- 2026-12-28 — Elevated-by-default GUI: precheck an existing window first, then run the on-demand `... Launch` scheduled task (registered by setup with `--elevated-launch`, highest), only then fall back to a single `runas` self-relaunch; accepted elevation flags must stop relaunch loops, and DEV must block Task Scheduler entirely.
- 2026-12-30 — Sparse MSIX Explorer commands require the `<msix publisher/packageName/applicationId>` identity binding to match `AppxManifest.xml` in the app + shell DLL manifests; the shell harness points `ltmshellext.dll` at a copy of itself named `LightTaskMgr.exe` that appends `GetCommandLineW()` to `LTM_SHELL_CAPTURE` so Invoke/quoting is verified without launching the app.
- 2026-12-29 — Never read cross-process window titles with synchronous `GetWindowText`/`GetWindowTextLength` on the sampler/UI thread; use `SendMessageTimeoutW` with `SMTO_ABORTIFHUNG` and a short timeout so a hung app cannot hang LightTaskMgr.
