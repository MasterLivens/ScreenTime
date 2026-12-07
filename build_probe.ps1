# Build the AWTK smoke/probe program (direct gcc, references the AWTK build in out\).
# Dev tool: if the probe itself stops building, the AWTK ABI changed.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\awtk_env.ps1"

if (-not (Test-Path $AwtkLib)) { throw "AWTK 库不存在: $AwtkLib" }

# Same gcc fallback as build.ps1 / build_launcher.ps1: local w64devkit first,
# otherwise whatever MinGW-w64 is on PATH (CI, other machines).
$Gcc = 'D:\w64devkit\bin\gcc.exe'
if (-not (Test-Path $Gcc)) {
    $cmd = Get-Command gcc -ErrorAction SilentlyContinue
    if ($cmd) { $Gcc = $cmd.Source }
}
if (-not $Gcc -or -not (Test-Path $Gcc)) { throw "gcc not found ($Gcc): install MinGW-w64 or put gcc on PATH" }

New-Item -ItemType Directory -Force -Path "$PSScriptRoot\build" | Out-Null

$cf = Get-AwtkCFlags
$lf = Get-AwtkLinkFlags

& $Gcc -O2 -std=gnu11 -Wall -Wextra `
  -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -D_WIN32_IE=0x0600 `
  $cf `
  -o "$PSScriptRoot\build\awtk_probe.exe" `
  "$PSScriptRoot\tools\awtk_probe.c" `
  $lf -static

Write-Host "gcc exit=$LASTEXITCODE"
