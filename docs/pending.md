# LightTaskMgr — Pending / v1.1

Items intentionally not faked in v1; documented honestly until implemented:

- GPU temperature, DirectX version, Physical location and Hardware reserved GPU memory are
  `—` when no reliable source is wired (PDH/registry cover utilization, memory and driver
  version/date only).
- Per-process network (ETW), startup impact boot trace, virtualization detection, UWP/AUMID
  grouping fidelity and LightSuite hub integration remain pending.
- Horizontal scrolling for column layouts wider than the card (columns past the scrollbar
  gutter are clipped; shrink/reset/auto-fit all brings them back).

- UWP/AUMID grouping fidelity (package identity + AppX manifest grouping).
- UWP package icon lookup via WinRT (process icons prefer the visible window icon, then the
  shell exe icon, then the generic window-tile/service fallback).
- Process icon cache is keyed by normalized exe path (PID reuse/image path change gets a new
  key immediately; an in-place binary update at the same path refreshes on next app start).
- Wake locks / battery usage per process.
- Real startup-impact boot tracing (v1 always shows `Not measured`).
- ETW per-process network accounting (v1 best effort in process rows; App history shows `—`).
- Profiles (Game / Work) and per-profile behavior.
- History graphs for GPU/NPU detail panels beyond the 60 s rings.
- LightSuite hub card + quick panel integration.
- Memory hardware-reserved / RAM speed stats when firmware/SMBIOS does not expose them
  (render `—` rather than guessing).
- Virtualization detection when the CPU/OS does not report it (render `—` instead of a
  default value).
- Optional "Open Windows Task Manager" native bypass (launching Windows `taskmgr.exe` while
  the IFEO hook is enabled) and per-user vs per-machine IFEO scope detection in Settings.
- Interactive verification of the column header right-click popup and the live
  `IDC_SIZEWE` cursor/drag with real mouse capture (custom popup themed menu/`WM_SETCURSOR`
  need a real HWND; headless flows cover divider drag, double-click auto-fit, hide/show and
  reset through the same handlers).
- Column auto-fit width for Details `Path` is clamped to the remaining table width (Path is
  the fill remainder), so very long paths ellipsize instead of overflowing the card.
- Any additional engine/UI gaps found during v1 implementation.
