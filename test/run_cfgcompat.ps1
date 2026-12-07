# =============================================================================
# Run tools/cfgcompat.c: proves src/core/crypto.c + src/core/blob.c produce
# byte-identical results to CNG (the API that wrote existing config.dat files).
# Windows only (it links bcrypt). CI runs it in the app-windows job.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File test/run_cfgcompat.ps1
#   powershell ... -File test/run_cfgcompat.ps1 -ConfigFile <path-to-config.dat>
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

New-Item -ItemType Directory -Force -Path 'out/cfgcompat' | Out-Null

$flags = @(
    '-O1', '-std=gnu11', '-Wall', '-Wextra',
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    '-DUNICODE', '-D_UNICODE',
    '-I', 'src',
    'tools/cfgcompat.c',
    'src/core/crypto.c',
    'src/core/blob.c',
    '-o', 'out/cfgcompat/cfgcompat.exe',
    '-lbcrypt'
)

$rsp = Join-Path $root 'out/cfgcompat/cfgcompat.rsp'
($flags -join "`r`n") | Set-Content -Path $rsp -Encoding ASCII -NoNewline

& $gcc ('@' + ($rsp -replace '\\', '/'))
if ($LASTEXITCODE -ne 0) { throw "cfgcompat compile failed ($LASTEXITCODE)" }

$exeArgs = @()
if ($ConfigFile -ne '') { $exeArgs = @('--file', $ConfigFile) }

& (Join-Path $root 'out/cfgcompat/cfgcompat.exe') @exeArgs
if ($LASTEXITCODE -ne 0) { throw "cfgcompat reported mismatches ($LASTEXITCODE)" }
Write-Host 'cfgcompat OK: portable crypto == CNG'
