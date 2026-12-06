# 逐页启动预览壳并抓图（PrintWindow，被锁屏盖住也能抓到）。
# 用法: powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\shootall.ps1 [页面名...]
param([Parameter(ValueFromRemainingArguments = $true)][string[]]
      $Pages = @('status','parent','settings','advanced','presets','models','warn','lock'))
Add-Type -AssemblyName System.Drawing
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$awtkOut = Join-Path $root 'out\awtk_gl'
$exe = Join-Path $root 'tools\uipreview.exe'
if (-not (Test-Path $exe)) { throw "missing $exe (run build.ps1 -Preview first)" }
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Clip { [DllImport("user32.dll")] public static extern bool ClipCursor(IntPtr r); }
"@
$env:PATH = "$awtkOut;$awtkOut\third_party\SDL2;$env:PATH"
foreach ($page in $Pages) {
    Write-Output ("--- " + $page)
    $p = Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $page -PassThru
    Start-Sleep -Seconds 3
    [Clip]::ClipCursor([IntPtr]::Zero) | Out-Null   # 预览锁屏会锁鼠标，抓完就放开
    & (Join-Path $PSScriptRoot 'grabwin.ps1') -ProcId $p.Id -Out (Join-Path $PSScriptRoot "$page.png")
    Stop-Process -Id $p.Id -Force
    Start-Sleep -Milliseconds 800
}
