# =============================================================================
# Local smoke test: start the built ScreenTime in a clean sandbox and check the
# activity log for a clean startup (no crash marker, expected stages reached).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File test/smoke.ps1
#   powershell ... -File test/smoke.ps1 -Exe out/cmake_soft/ScreenTime.exe
#   powershell ... -File test/smoke.ps1 -KeepRunning
#
# Notes:
#   * ScreenTime is single-instance (now via src/platform: Local\... mutex), so
#     an already-running installed copy makes this exit immediately. Stop it
#     first, or the run tells you about the conflict rather than about your build.
#   * Keep this file ASCII-only (PowerShell 5.1 decodes UTF-8-no-BOM as GBK).
# =============================================================================
param(
    [string]$Exe = 'out/cmake_soft/ScreenTime.exe',
    [string]$AwtkDir = 'out/awtk_soft',
    [int]$Seconds = 14,
    [switch]$KeepRunning
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not (Test-Path $Exe)) { throw "no such exe: $Exe (build it first: build.ps1 -Backend soft -Out $Exe)" }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$tmp = Join-Path $env:TEMP ("st-smoke-" + $stamp)
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
Copy-Item $Exe (Join-Path $tmp 'ScreenTime.exe') -Force
if (-not (Test-Path (Join-Path $AwtkDir 'awtk.dll'))) {
    throw "missing $AwtkDir/awtk.dll - run build_awtk.ps1 first"
}
Copy-Item (Join-Path $AwtkDir 'awtk.dll') $tmp -Force
$sdl = Join-Path $AwtkDir 'third_party/SDL2/SDL2.dll'
if (Test-Path $sdl) { Copy-Item $sdl $tmp -Force }
$res = Join-Path $tmp 'res/assets/default/raw/styles'
New-Item -ItemType Directory -Force -Path $res | Out-Null
Copy-Item 'third_party/awtk/res/assets/default/raw/styles/default.bin' $res -Force

Write-Host "sandbox: $tmp"
Start-Process -FilePath (Join-Path $tmp 'ScreenTime.exe') -WorkingDirectory $tmp
Start-Sleep -Seconds $Seconds

$log = Join-Path $tmp 'logs/activity.log'
$fail = $false
if (Test-Path $log) {
    Write-Host '--- activity.log (tail 40) ---'
    Get-Content $log -Tail 40
    Write-Host '-----------------------------'
    $txt = Get-Content $log -Raw
    # the crash handler prints "code=0x........"; match the ASCII marker so the
    # check cannot be broken by script encoding
    if ($txt -match 'code=0x') { Write-Host '##[error]crash marker found in activity.log'; $fail = $true }
    # ASCII-only markers that must appear once startup gets past config + AWTK init
    foreach ($need in @('ScreenTime ', 'config.dat', 'AWTK', 'window caps:')) {
        if ($txt -notmatch [regex]::Escape($need)) {
            Write-Host "##[error]log never mentioned: $need"
            $fail = $true
        }
    }
    if ($txt -match 'ALREADY|already running') { Write-Host 'note: log mentions an existing instance' }
} else {
    Write-Host '##[error]no activity.log produced - the process died before logging'
    $fail = $true
}

$proc = Get-Process ScreenTime -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -eq (Join-Path $tmp 'ScreenTime.exe') }
if (-not $proc) {
    Write-Host '##[error]the sandboxed ScreenTime is not running after the wait'
    $fail = $true
} else {
    Write-Host ("running as PID {0}" -f $proc.Id)
    if ($KeepRunning) {
        Write-Host "left running on purpose; stop it with: Stop-Process -Id $($proc.Id)"
    } else {
        Stop-Process -Id $proc.Id -Force
        Start-Sleep -Seconds 1
        Write-Host 'stopped the sandboxed instance'
    }
}

if ($fail) { throw 'smoke test failed' }
Write-Host "smoke OK ($Exe)"
exit 0
