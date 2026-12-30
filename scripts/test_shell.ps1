# Shell-extension harness driver: builds fixtures in TEMP, compiles
# scripts\shell_harness.cpp against build\ltmshellext.dll and runs it.
# The harness drives the COM cascade directly (no Explorer) and points the
# DLL at a copy of itself named LightTaskMgr.exe which only records the raw
# command line (no real app launch). Exit 0 = pass.
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $root
if (-not (Test-Path "build\ltmshellext.dll")) { throw "build\ltmshellext.dll missing (run scripts\build.bat skip-tests)" }

$work = "$env:TEMP\ltm-shellharness"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$work\dllhost" | Out-Null
[IO.File]::WriteAllText("$work\My File.txt", "file a")
[IO.File]::WriteAllText("$work\Other.txt", "file b")
New-Item -ItemType Directory -Force "$work\My Folder" | Out-Null

$harness = "$root\build\ltm-shell-harness.exe"
g++ -O2 -std=c++17 -o $harness "$root\scripts\shell_harness.cpp" -lole32 -luuid -lshell32
if ($LASTEXITCODE -ne 0) { throw "harness compile failed" }

Copy-Item "$root\build\ltmshellext.dll" "$work\dllhost\ltmshellext.dll" -Force
Copy-Item $harness "$work\dllhost\LightTaskMgr.exe" -Force
$capture = "$work\capture.txt"
Set-Content -Path $capture -Value $null -NoNewline
$env:LTM_SHELL_CAPTURE = $capture

& $harness "$work\dllhost\ltmshellext.dll" $work
$code = $LASTEXITCODE
Remove-Item Env:\LTM_SHELL_CAPTURE -ErrorAction SilentlyContinue
Write-Host "captured launches:"
Get-Content $capture -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "  $_" }
exit $code
