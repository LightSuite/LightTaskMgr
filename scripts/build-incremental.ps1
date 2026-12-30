# Incremental compile+link for LightTaskMgr (invoked by scripts\build.bat).
# Recompiles only sources whose .cpp or tracked headers changed (via .d
# dependency files from -MMD) and relinks only when an object changed.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

# Only block when the running process IS this build output. The installed copy in
# Program Files may keep running while iterating (build\LightTaskMgr.exe stays writable).
$buildExeFull = [IO.Path]::GetFullPath((Join-Path $root 'build\LightTaskMgr.exe'))
$running = Get-Process -Name LightTaskMgr -ErrorAction SilentlyContinue | Where-Object {
    try { $_.Path -and ([IO.Path]::GetFullPath($_.Path) -ieq $buildExeFull) } catch { $false }
}
if ($running) {
    Write-Host "error: build\LightTaskMgr.exe is running (pid $($running[0].Id)). Close the app before building."
    exit 1
}

$cxxflags = @('-std=c++17','-O2','-Wall','-Wextra','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-Isrc','-Isrc\core','-Isrc\platform','-Isrc\ui')
$ldlibs = @('-lgdiplus','-ldwrite','-lgdi32','-luser32','-lshell32','-lshlwapi','-lcomdlg32','-lcomctl32','-lole32','-loleaut32','-luuid','-ladvapi32','-ldwmapi','-ltaskschd','-lpsapi','-lwtsapi32','-lpdh','-liphlpapi','-ldxgi','-ldbghelp','-lversion','-lntdll','-lsetupapi','-luxtheme','-lws2_32','-lwinhttp','-lbcrypt')
# Static GCC/C++ runtime *and* winpthread: a setup/portable exe must not depend on
# MSYS2 runtime DLLs (libwinpthread-1.dll) being present on a clean Windows host.
$ldstatic = @('-static','-static-libgcc','-static-libstdc++')

$objDir = 'build\obj'
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

function Get-ObjPath([string]$src) {
    $name = ($src -replace '[\\/:\.]', '_')
    return Join-Path $objDir ($name + '.o')
}

function Test-NeedsRebuild([string]$src, [string]$obj) {
    if (-not (Test-Path $obj)) { return $true }
    $objTime = (Get-Item $obj).LastWriteTime
    if ((Get-Item $src).LastWriteTime -gt $objTime) { return $true }
    $dep = $obj -replace '\.o$', '.d'
    if (-not (Test-Path $dep)) { return $true }
    $text = (Get-Content $dep -Raw) -replace '\\\r?\n', ' '
    $colon = $text.IndexOf(':')
    if ($colon -lt 0) { return $true }
    $rest = $text.Substring($colon + 1)
    foreach ($token in ($rest -split '\s+' | Where-Object { $_ })) {
        $depPath = $token.Trim('"')
        if ((Test-Path $depPath) -and ((Get-Item $depPath).LastWriteTime -gt $objTime)) {
            return $true
        }
    }
    return $false
}

function Quote-Arg([string]$value) {
    if ($value -match '[\s"]') {
        return '"' + ($value -replace '"', '\"') + '"'
    }
    return $value
}

function Build-ObjectSet([string[]]$sources, [string]$label) {
    $objects = @()
    $cores = [Environment]::ProcessorCount
    $jobCount = [Math]::Min(8, [Math]::Max(1, $cores))
    $running = @()
    $failed = $null
    $rebuilt = 0
    foreach ($src in $sources) {
        $obj = Get-ObjPath $src
        $objects += $obj
        if (-not (Test-NeedsRebuild $src $obj)) {
            continue
        }
        while ($running.Count -ge $jobCount) {
            $running = @($running | Where-Object { -not $_.Process.HasExited })
            if ($running.Count -ge $jobCount) {
                Start-Sleep -Milliseconds 20
            }
        }
        Write-Host "  CXX $src"
        $dep = $obj -replace '\.o$', '.d'
        $argList = @($cxxflags) + @('-MMD', '-MP', '-MF', $dep, '-c', $src, '-o', $obj)
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = 'g++'
        $psi.Arguments = (($argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $false
        $proc = [System.Diagnostics.Process]::Start($psi)
        $running += [PSCustomObject]@{ Process = $proc; Source = $src }
        $rebuilt++
    }
    foreach ($job in $running) {
        $job.Process.WaitForExit()
        if ($job.Process.ExitCode -ne 0 -and -not $failed) {
            $failed = $job.Source
        }
    }
    if ($failed) {
        throw "compile failed: $failed"
    }
    Write-Host "$label`: $rebuilt recompiled, $($sources.Count) total"
    return $objects
}

function Test-NeedsLink([string]$exe, [string[]]$objects, [string[]]$extraInputs) {
    if (-not (Test-Path $exe)) { return $true }
    $exeTime = (Get-Item $exe).LastWriteTime
    foreach ($o in ($objects + $extraInputs)) {
        if ((Test-Path $o) -and ((Get-Item $o).LastWriteTime -gt $exeTime)) { return $true }
    }
    return $false
}

$sharedSources = @(
    Get-ChildItem 'src\core\*.cpp' -File
    Get-ChildItem 'src\platform\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$guiOnlySources = @(
    Get-ChildItem 'src\*.cpp' -File
    Get-ChildItem 'src\ui\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$testOnlySources = @(
    Get-ChildItem 'src\tests\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$resObj = 'build\LightTaskMgr.res'
$resInputs = @('resources\LightTaskMgr.rc', 'resources\lighttaskmgr.ico',
               'src\app_version.h', 'src\app.manifest')
$resStale = -not (Test-Path $resObj)
if (-not $resStale) {
    $resTime = (Get-Item $resObj).LastWriteTime
    foreach ($inputPath in $resInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $resTime)) {
            $resStale = $true
            break
        }
    }
}
if ($resStale) {
    Write-Host '  RC resources\LightTaskMgr.rc'
    & windres -I src -I resources resources\LightTaskMgr.rc -O coff -o $resObj
    if ($LASTEXITCODE -ne 0) {
        throw 'resource compile failed'
    }
}

$sharedObjects = @()
$guiOnlyObjects = @()
$testOnlyObjects = @()
try {
    Write-Host 'incremental build:'
    $sharedObjects = Build-ObjectSet $sharedSources 'shared'
    if ($guiOnlySources.Count -gt 0) {
        $guiOnlyObjects = Build-ObjectSet $guiOnlySources 'app'
    }
    if ($testOnlySources.Count -gt 0) {
        $testOnlyObjects = Build-ObjectSet $testOnlySources 'tests'
    }
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}

$guiObjects = $sharedObjects + $guiOnlyObjects
$testObjects = $sharedObjects + $testOnlyObjects

$exe = 'build\LightTaskMgr.exe'
if ($guiOnlySources.Count -gt 0 -and (Test-NeedsLink $exe $guiObjects @('build\LightTaskMgr.res'))) {
    Write-Host '  LINK build\LightTaskMgr.exe'
    & g++ @cxxflags -municode -mwindows "-specs=$root\scripts\no-default-manifest.specs" `
        @ldstatic -o $exe $guiObjects 'build\LightTaskMgr.res' @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} elseif ($guiOnlySources.Count -gt 0) {
    Write-Host 'app up to date'
}

# DEV sandbox copy: never kill a running DEV instance; warn and keep going.
$devExe = 'build\LightTaskMgr-DEV.exe'
if (Test-Path $exe) {
    $needDevCopy = -not (Test-Path $devExe)
    if (-not $needDevCopy) {
        $srcItem = Get-Item $exe
        $devItem = Get-Item $devExe
        $needDevCopy = ($srcItem.LastWriteTime -gt $devItem.LastWriteTime) -or ($srcItem.Length -ne $devItem.Length)
    }
    if ($needDevCopy) {
        try {
            Copy-Item -LiteralPath $exe -Destination $devExe -Force -ErrorAction Stop
            Write-Host '  COPY build\LightTaskMgr-DEV.exe'
        } catch {
            Write-Host "warning: could not update build\LightTaskMgr-DEV.exe ($($_.Exception.Message)); keeping existing copy"
        }
    }
}

$testExe = 'build\LightTaskMgr-tests.exe'
if ($testOnlySources.Count -gt 0 -and (Test-NeedsLink $testExe $testObjects @())) {
    Write-Host '  LINK build\LightTaskMgr-tests.exe'
    & g++ @cxxflags @ldstatic -o $testExe $testObjects @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} elseif ($testOnlySources.Count -gt 0) {
    Write-Host 'tests up to date'
}

# ---- Windowless render + flow harness (tests only; unity-includes dialogs,
# main_window and every page view so render_taskmgr.cpp can supply hermetic
# fakes for platform actions, dialogs and sampler data) ----
$renderSources = @('src\tests\render\render_taskmgr.cpp')
try {
    $renderOnlyObjects = Build-ObjectSet $renderSources 'render'
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}
# dialogs.cpp, main_window.cpp and *_view.cpp are unity-included by the harness.
$renderUiSources = @('src\ui\theme.cpp', 'src\ui\text.cpp', 'src\ui\gfx.cpp', 'src\ui\widgets.cpp',
                     'src\ui\app_icon.cpp', 'src\ui\tray.cpp', 'src\ui\themed_menu.cpp')
$renderObjects = $sharedObjects + $renderOnlyObjects +
    ($renderUiSources | ForEach-Object { Get-ObjPath $_ })
$renderExe = 'build\LightTaskMgr-render.exe'
if (Test-NeedsLink $renderExe $renderObjects @('build\LightTaskMgr.res')) {
    Write-Host '  LINK build\LightTaskMgr-render.exe'
    & g++ @cxxflags "-specs=$root\scripts\no-default-manifest.specs" @ldstatic -o $renderExe $renderObjects 'build\LightTaskMgr.res' @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'render up to date'
}

# ---- Explorer shell extension DLL (IExplorerCommand launcher only) ----
$shellDll = 'build\ltmshellext.dll'
$shellRes = 'build\ltmshellext.res'
$shellResInputs = @('src\shell\ltmshellext.rc', 'src\shell\ltmshellext.manifest', 'src\app_version.h')
$shellResStale = -not (Test-Path $shellRes)
if (-not $shellResStale) {
    $shellResTime = (Get-Item $shellRes).LastWriteTime
    foreach ($inputPath in $shellResInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $shellResTime)) {
            $shellResStale = $true
            break
        }
    }
}
if ($shellResStale) {
    Write-Host '  RC src\shell\ltmshellext.rc'
    & windres -I src -I src\shell src\shell\ltmshellext.rc -O coff -o $shellRes
    if ($LASTEXITCODE -ne 0) { throw 'shell resource compile failed' }
}
if ((Test-NeedsLink $shellDll @('src\shell\ltmshellext.cpp', $shellRes) @())) {
    Write-Host '  LINK build\ltmshellext.dll'
    & g++ @cxxflags -Isrc\shell -shared @ldstatic '-Wl,--no-insert-timestamp' -o $shellDll `
        src\shell\ltmshellext.cpp $shellRes `
        -lshell32 -lole32 -loleaut32 -luuid -lshlwapi -ladvapi32 -luser32 -lgdi32
    if ($LASTEXITCODE -ne 0) { throw 'shell dll link failed' }
}

# ---- Sparse identity package (manifest + assets only) ----
$identityMsix = 'build\LightTaskMgr.identity.msix'
$identityCer = 'build\ltm-sign.cer'
$identityInputs = @(Get-ChildItem 'resources\shellext' -Recurse -File | ForEach-Object { $_.FullName }) +
    @('scripts\make-identity.ps1')
$identityStale = -not (Test-Path $identityMsix) -or -not (Test-Path $identityCer)
if (-not $identityStale) {
    $identityTime = (Get-Item $identityMsix).LastWriteTime
    foreach ($inputPath in $identityInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $identityTime)) {
            $identityStale = $true
            break
        }
    }
}
if ($identityStale) {
    Write-Host '  IDENTITY build\LightTaskMgr.identity.msix'
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'scripts\make-identity.ps1')
    if ($LASTEXITCODE -ne 0) { throw 'make-identity failed' }
}

# ---- Setup / uninstaller (embeds build\LightTaskMgr.exe as RCDATA 501 + shell payloads) ----
$setupSrc = 'src\setup\setup.cpp'
$setupObj = Get-ObjPath $setupSrc
$setupCompiled = $false
if (Test-NeedsRebuild $setupSrc $setupObj) {
    Write-Host "  CXX $setupSrc"
    $dep = $setupObj -replace '\.o$', '.d'
    $argList = @($cxxflags) + @('-MMD', '-MP', '-MF', $dep, '-c', $setupSrc, '-o', $setupObj)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = 'g++'
    $psi.Arguments = (($argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.UseShellExecute = $false
    $proc = [System.Diagnostics.Process]::Start($psi)
    $proc.WaitForExit()
    if ($proc.ExitCode -ne 0) {
        Write-Host "error: compile failed: $setupSrc"
        exit 1
    }
    $setupCompiled = $true
}
$setupRes = 'build\LightTaskMgrSetup.res'
$setupResInputs = @('resources\LightTaskMgrSetup.rc', 'resources\lighttaskmgr.ico', 'src\setup\setup.manifest',
                    'src\app_version.h', 'build\LightTaskMgr.exe', 'build\ltmshellext.dll',
                    'resources\shellext\AppxManifest.xml', 'build\LightTaskMgr.identity.msix', 'build\ltm-sign.cer',
                    'resources\shellext\Assets\StoreLogo.png', 'resources\shellext\Assets\Square150x150Logo.png',
                    'resources\shellext\Assets\Square44x44Logo.png', 'resources\shellext\Assets\Wide310x150Logo.png')
$setupResStale = -not (Test-Path $setupRes)
if (-not $setupResStale) {
    $setupResTime = (Get-Item $setupRes).LastWriteTime
    foreach ($inputPath in $setupResInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $setupResTime)) {
            $setupResStale = $true
            break
        }
    }
}
if ($setupResStale) {
    Write-Host '  RC resources\LightTaskMgrSetup.rc'
    & windres -I src -I resources resources\LightTaskMgrSetup.rc -O coff -o $setupRes
    if ($LASTEXITCODE -ne 0) { throw 'setup resource compile failed' }
}
$setupUiObjs = @('src\ui\theme.cpp', 'src\ui\text.cpp', 'src\ui\gfx.cpp', 'src\ui\widgets.cpp',
                 'src\ui\app_icon.cpp') | ForEach-Object { Get-ObjPath $_ }
$setupExe = 'build\LightTaskMgrSetup.exe'
if ($setupCompiled -or (Test-NeedsLink $setupExe (@($setupObj) + $setupUiObjs) @($setupRes))) {
    Write-Host '  LINK build\LightTaskMgrSetup.exe'
    & g++ @cxxflags -municode -mwindows "-specs=$root\scripts\no-default-manifest.specs" `
        @ldstatic -o $setupExe $setupObj @setupUiObjs $setupRes @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'setup up to date'
}

# Guard against regressions: shipped binaries must not import MSYS2/MinGW
# runtime DLLs (libwinpthread-1.dll, libgcc, libstdc++).
$objdump = Get-Command objdump -ErrorAction SilentlyContinue
if ($objdump) {
    $forbidden = @('libwinpthread', 'libgcc', 'libstdc++')
    foreach ($bin in @($exe, $testExe, $renderExe, $setupExe, $shellDll)) {
        if (-not (Test-Path $bin)) { continue }
        $imports = & $objdump.Source -p $bin 2>$null | Select-String -Pattern 'DLL Name:' | ForEach-Object { $_.Line.Trim() }
        foreach ($line in $imports) {
            foreach ($bad in $forbidden) {
                if ($line -match [regex]::Escape($bad)) {
                    Write-Host "error: $bin imports dynamic runtime DLL ($line); link with -static"
                    exit 1
                }
            }
        }
    }
}
