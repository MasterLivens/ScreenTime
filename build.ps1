# ScreenTime build script -- AWTK UI build (MinGW-w64 / w64devkit)
# AWTK is the git submodule third_party\awtk; both backends are built into out\ by build_awtk.ps1.
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -Out <path\to\ScreenTime.exe>
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -Backend soft -Out out\soft\ScreenTime.exe
#       (soft = AWTK software renderer, runs on machines WITHOUT OpenGL; needs build_awtk.ps1 -Backend soft)
param(
    [string[]]$Extra = @(),
    [string]$Out = '',
    # 'gl' (default, GPU/OpenGL) or 'soft' (software renderer, no OpenGL needed)
    [ValidateSet('gl','soft')]
    [string]$Backend = 'gl',
    # UI preview shell: src/*.c minus main.c + tools\uipreview.c (no timers/hooks,
    # no single-instance mutex) so the UI can be screenshotted while ScreenTime.exe runs.
    [switch]$Preview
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
if ($Preview) {
    $sources = @($sources | Where-Object { (Split-Path -Leaf $_) -ne 'main.c' })
    $sources += (Join-Path $root 'tools\uipreview.c')
    if (-not $Out) { $Out = Join-Path $root 'tools\uipreview.exe' }
}
if (-not $Out) { $Out = Join-Path $root 'ScreenTime.exe' }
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
