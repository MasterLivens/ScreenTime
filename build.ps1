# ScreenTime build script -- AWTK UI build (MinGW-w64 / w64devkit)
# AWTK is the git submodule third_party\awtk; both backends are built into out\ by build_awtk.ps1.
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -Out <path\to\ScreenTime.exe>
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -Backend soft -Out out\soft\ScreenTime.exe
#       (soft = AWTK software renderer, runs on machines WITHOUT OpenGL; needs build_awtk.ps1 -Backend soft)
#   -Preview -> UI preview shell (src\*.c minus main.c + tools\uipreview.c)
#   -Legacy  -> skip CMake, drive gcc directly the old way (escape hatch; also used
#               automatically when cmake is not on PATH, or when -Extra is passed)
param(
    [string[]]$Extra = @(),
    [string]$Out = '',
    # 'gl' (default, GPU/OpenGL) or 'soft' (software renderer, no OpenGL needed)
    [ValidateSet('gl','soft')]
    [string]$Backend = 'gl',
    # UI preview shell: src/*.c minus main.c + tools\uipreview.c (no timers/hooks,
    # no single-instance mutex) so the UI can be screenshotted while ScreenTime.exe runs.
    [switch]$Preview,
    [switch]$Legacy
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$env:AWTK_BACKEND = $Backend

. (Join-Path $root 'awtk_env.ps1')
if (-not (Test-Path $AwtkLib)) { throw "AWTK import library not found: $AwtkLib (build AWTK first, see README)" }
Write-Host ("AWTK backend : {0} ({1})" -f $AwtkBackend, $AwtkBuild)

$gcc = 'D:\w64devkit\bin\gcc.exe'
if (-not (Test-Path $gcc)) {
    if (Get-Command gcc -ErrorAction SilentlyContinue) {
        $gcc = (Get-Command gcc).Source
    } else {
        throw "gcc not found. Install MinGW-w64 (e.g. w64devkit)."
    }
}

$sources = @(Get-ChildItem -Path (Join-Path $root 'src') -Filter '*.c' | ForEach-Object { $_.FullName })
# src\core\*.c is the platform-free layer (unit-tested, no windows.h / awtk.h)
$sources += @(Get-ChildItem -Path (Join-Path $root 'src\core') -Filter '*.c' | ForEach-Object { $_.FullName })

# Output path (absolute, so the CMake copy step and gcc agree on it regardless of CWD).
if ($Preview -and -not $Out) { $Out = Join-Path $root 'tools\uipreview.exe' }
if (-not $Out) { $Out = Join-Path $root 'ScreenTime.exe' }
$Out = [IO.Path]::GetFullPath($Out)

# ---------------------------------------------------------------------------
# Preferred path: CMake (porting P1). The AWTK flags come from
# build\awtk-env\awtk_env.cmake, regenerated here by parsing the AWTK build's own
# build.ninja -- so the CMake build can never drift from the awtk.dll it links to.
# ---------------------------------------------------------------------------
Write-AwtkCMakeExports -OutFile (Join-Path $root 'build\awtk-env\awtk_env.cmake') | Out-Null

$cmake = $null
if (-not $Legacy -and -not $Extra) {
    $cm = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cm) { $cmake = $cm.Source }
}

function Invoke-CMakeScreenTimeBuild {
    param([string]$Cmake, [string]$Target)

    $gen = @()
    if (Get-Command ninja -ErrorAction SilentlyContinue) { $gen = @('-G', 'Ninja') }
    $buildDir = Join-Path $root ('build\cmake_' + $AwtkBackend)

    # -O2 to match the legacy path (CMake Release defaults to -O3).
    $cfgArgs = @(
        '-S', $root, '-B', $buildDir,
        "-DST_AWTK_BACKEND=$AwtkBackend",
        '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG'
    ) + $gen

    if ($env:ST_DRYRUN) {
        Write-Host ('cmake ' + ($cfgArgs -join ' '))
        Write-Host ("cmake --build $buildDir --target $Target")
        Write-Host "(then copy the produced $Target exe to $Out)"
        exit 0
    }

    & $Cmake @cfgArgs
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed (exit $LASTEXITCODE)" }
    Write-Host "CMake build ($AwtkBackend backend, target $Target)..."
    & $Cmake --build $buildDir --target $Target
    if ($LASTEXITCODE -ne 0) { throw "cmake build failed (exit $LASTEXITCODE)" }

    # Also build the core unit tests so `ctest --test-dir build/cmake_<backend>` works.
    # Building only the app target left st_core_tests missing and ctest reported "Not Run".
    & $Cmake --build $buildDir --target st_core_tests
    if ($LASTEXITCODE -ne 0) {
        Write-Host "note: st_core_tests not built (ST_BUILD_TESTS=OFF?) - ctest will skip"
    }

    # Generators put the exe in different places (Ninja: build root, VS: <cfg>\),
    # so locate it instead of hardcoding a path.
    $produced = Get-ChildItem -Path $buildDir -Recurse -Filter "$Target.exe" |
                Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $produced) { throw "built exe ($Target.exe) not found under $buildDir" }
    if ($Out -ne $produced.FullName) {
        $outDir = Split-Path -Parent $Out
        if ($outDir -and -not (Test-Path -LiteralPath $outDir)) {
            New-Item -ItemType Directory -Force -Path $outDir | Out-Null
        }
        Copy-Item -LiteralPath $produced.FullName -Destination $Out -Force
    }
    Write-Host "Done: $Out  (from $($produced.FullName))"
    Write-Host "Runtime needs awtk.dll and SDL2.dll next to the exe (see install.ps1)."
}

if ($cmake) {
    $target = if ($Preview) { 'uipreview' } else { 'screentime' }
    Invoke-CMakeScreenTimeBuild -Cmake $cmake -Target $target
    exit 0
}

# ---------------------------------------------------------------------------
# Legacy path: drive gcc directly. Kept as the fallback for machines without
# CMake, and because -Extra passes raw gcc flags.
# ---------------------------------------------------------------------------
if ($Preview) {
    $sources = @($sources | Where-Object { (Split-Path -Leaf $_) -ne 'main.c' })
    $sources += (Join-Path $root 'tools\uipreview.c')
}
$outDir = Split-Path -Parent $Out
if ($outDir -and -not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }

# Dev-only fallback for the AWTK resource root: this checkout's own submodule,
# so the built exe falls back to third_party\awtk\res when res\ is not next to it.
# NOTE: the value must stay a C string literal. All flags go into a gcc response
# file below, so no PowerShell quoting games; inside a response file the quotes
# have to be written as \" (plain " gets stripped by gcc itself).
$resRoot = (Join-Path $root 'third_party\awtk\res') -replace '\\', '/'
$resDefine = '-DAWTK_RES_ROOT=\"' + $resRoot + '\"'

$flags = @(
    '-O2', '-std=gnu11', '-Wall', '-Wextra',
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    '-DUNICODE', '-D_UNICODE',
    '-D_WIN32_WINNT=0x0601', '-D_WIN32_IE=0x0600',
    '-mwindows', '-static'
)
# src\ on the include path: core/*.c include their own headers as "core/xxx.h"
$flags += @('-I' + ((Join-Path $root 'src') -replace '\\', '/'))
if ($Preview) {
    # tools\uipreview.c includes the headers that live in src\
    $flags += '-DST_UI_PREVIEW'
}
$flags += (Get-AwtkCFlags) + @($resDefine) + $Extra +
    ($sources | ForEach-Object { $_ -replace '\\', '/' }) +
    @('-o', ($out -replace '\\', '/')) + (Get-AwtkLinkFlags) + @(
    '-lgdiplus', '-lwinhttp', '-lgdi32', '-luser32',
    '-ladvapi32', '-lshell32', '-luuid', '-lbcrypt',
    '-lpdh', '-lole32'
)

if ($env:ST_DRYRUN) { Write-Host ($flags -join ' '); exit 0 }

# gcc reads the whole command line from a response file: one argument per line.
# Passing args inline mangles the quoted -D above (PowerShell + CRT quoting),
# which silently dropped an -I from the include path.
$rsp = Join-Path $env:TEMP ("st_build_" + [Guid]::NewGuid().ToString('N') + ".rsp")
# In a response file a backslash is an escape char, so every path goes in with
# forward slashes (only the quoted -DAWTK_RES_ROOT keeps its backslash-quotes).
$rspLines = $flags | ForEach-Object {
    if ($_.StartsWith('-DAWTK_RES_ROOT')) { $_ } else { $_ -replace '\\', '/' }
}
Set-Content -Path $rsp -Value ($rspLines -join "`n") -Encoding ASCII -NoNewline
Write-Host "Compiling -> $out"
& $gcc ('@' + ($rsp -replace '\\', '/'))
$rc = $LASTEXITCODE
Remove-Item $rsp -Force
if ($rc -ne 0) { throw "Build failed (exit $rc)" }
Write-Host "Done: $out"
Write-Host "Runtime needs awtk.dll and SDL2.dll next to the exe (see install.ps1)."
