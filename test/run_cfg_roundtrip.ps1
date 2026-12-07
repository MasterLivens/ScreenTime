# =============================================================================
# Integration test: config save/load through the real product code path
# (config.c -> crypt.c -> crypto). Windows only (config.c uses Win32 file APIs).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File test/run_cfg_roundtrip.ps1
#   powershell ... -File test/run_cfg_roundtrip.ps1 -ConfigFile <path>
#
# NOTE: keep this file ASCII-only (PowerShell 5.1 decodes UTF-8-no-BOM as GBK).
# =============================================================================
param(
    [string]$ConfigFile = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$gcc = 'D:\w64devkit\bin\gcc.exe'
if (-not (Test-Path $gcc)) {
    if (Get-Command gcc -ErrorAction SilentlyContinue) {
        $gcc = (Get-Command gcc).Source
    } else {
        throw "gcc not found. Install MinGW-w64 (e.g. w64devkit)."
    }
}

New-Item -ItemType Directory -Force -Path 'out/integration' | Out-Null

$sources = @(
    'test/integration/cfg_roundtrip.c',
    'src/config.c',
    'src/crypt.c',
    'src/passwd.c',
    'src/util.c',
    'src/logger.c',
    'src/core/crypto.c',
    'src/core/blob.c',
    'src/core/session.c',
    'src/core/policy.c',
    'src/core/model_list.c',
    'src/core/tokens.c',
    'src/platform/win32/platform_win32.c'
)

$flags = @(
    '-O1', '-g0', '-std=gnu11', '-Wall', '-Wextra',
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    '-D_WIN32_WINNT=0x0601',
    '-I', 'src'
)
$flags += $sources
$flags += @('-o', 'out/integration/cfg_roundtrip.exe',
            '-lbcrypt', '-lshlwapi', '-lole32', '-ladvapi32', '-lgdi32', '-lshell32')

$rsp = Join-Path $root 'out/integration/cfg_roundtrip.rsp'
($flags -join "`r`n") | Set-Content -Path $rsp -Encoding ASCII -NoNewline

& $gcc ('@' + ($rsp -replace '\\', '/'))
if ($LASTEXITCODE -ne 0) { throw "cfg_roundtrip compile failed ($LASTEXITCODE)" }

$exeArgs = @()
if ($ConfigFile -ne '') { $exeArgs = @($ConfigFile) }
& (Join-Path $root 'out/integration/cfg_roundtrip.exe') @exeArgs
if ($LASTEXITCODE -ne 0) { throw "cfg_roundtrip failed ($LASTEXITCODE)" }
