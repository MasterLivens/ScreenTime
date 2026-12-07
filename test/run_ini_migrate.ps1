# =============================================================================
# Integration test: migrating a legacy plaintext config.ini must NOT change the
# parent password (the old order - ConfigSave before ConfigFinalizePassword -
# silently replaced the user's password with the built-in default).
# Windows only (config.c path is exercised through the product sources).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File test/run_ini_migrate.ps1
#
# NOTE: keep this file ASCII-only (PowerShell 5.1 decodes UTF-8-no-BOM as GBK).
# =============================================================================
param()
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
Remove-Item -Force -ErrorAction SilentlyContinue 'out/integration/ini_migrate.exe'

$sources = @(
    'test/integration/ini_migrate.c',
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
$flags += @('-o', 'out/integration/ini_migrate.exe',
            '-lbcrypt', '-lshlwapi', '-lole32', '-ladvapi32', '-lgdi32', '-lshell32')

$rsp = Join-Path $root 'out/integration/ini_migrate.rsp'
($flags -join "`r`n") | Set-Content -Path $rsp -Encoding ASCII -NoNewline

& $gcc ('@' + ($rsp -replace '\\', '/'))
if ($LASTEXITCODE -ne 0) { throw "ini_migrate compile failed ($LASTEXITCODE)" }

& (Join-Path $root 'out/integration/ini_migrate.exe')
if ($LASTEXITCODE -ne 0) { throw "ini_migrate failed ($LASTEXITCODE)" }
Write-Host 'ini_migrate OK: legacy plaintext config migration keeps the parent password'
