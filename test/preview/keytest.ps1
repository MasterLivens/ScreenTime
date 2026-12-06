# 验证键盘操作（走查 4.1 / 4.2 / 4.3）：预览壳不装键盘钩子（钩子在 hooks.c，
# 只有正式 main.c 才 HooksInstall），所以直接 PostMessage 送键就能驱动 AWTK。
# 判据：截图看焦点环（Tab），日志看 Ctrl+S / Enter 有没有真的执行动作。
# 用法: powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\keytest.ps1 -Page status -Keys enter -Shot test\preview\kb.png
param(
  [string]$Page = 'status',
  [string]$Keys = 'tab,tab',
  [string]$Shot = '',
  [string]$Focus = '',
  [string]$State = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$exe = Join-Path $root 'tools\uipreview.exe'
$awtkOut = Join-Path $root 'out\awtk_gl'
if (-not (Test-Path $exe)) { throw "missing $exe (run build.ps1 -Preview first)" }
$env:PATH = "$awtkOut;$awtkOut\third_party\SDL2;$env:PATH"
if ($Focus -ne '') { $env:ST_FOCUS = $Focus }
if ($State -ne '') { $env:ST_STATE = $State }

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Keys {
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint MapVirtualKeyW(uint vk, uint map);
  public static IntPtr Down(uint vk) { uint sc = MapVirtualKeyW(vk, 0); return (IntPtr)(int)(1 | (int)(sc << 16)); }
  public static IntPtr Up(uint vk)   { uint sc = MapVirtualKeyW(vk, 0); return (IntPtr)(long)(1 | (long)(sc << 16) | (1L << 30) | (1L << 31)); }
  public static void Press(IntPtr h, uint vk) {
    PostMessageW(h, 0x0100, (IntPtr)vk, Down(vk));   // WM_KEYDOWN
    PostMessageW(h, 0x0101, (IntPtr)vk, Up(vk));     // WM_KEYUP
  }
  public static void Hold(IntPtr h, uint vk) { PostMessageW(h, 0x0100, (IntPtr)vk, Down(vk)); }
  public static void Release(IntPtr h, uint vk) { PostMessageW(h, 0x0101, (IntPtr)vk, Up(vk)); }
  public static void Move(IntPtr h, int x, int y) {
    // WM_MOUSEMOVE：lParam = x | (y<<16)，客户区坐标
    PostMessageW(h, 0x0200, IntPtr.Zero, (IntPtr)(int)(x | (y << 16)));
  }
}
"@

$p = Start-Process -FilePath $exe -ArgumentList $Page -WorkingDirectory $root -PassThru
Start-Sleep -Seconds 4
& (Join-Path $PSScriptRoot 'grabwin.ps1') -ProcId 0        # 只为拿到 [Gfx]::FindBiggestWindow
$hwnd = [Gfx]::FindBiggestWindow($p.Id)
if ($hwnd -eq [IntPtr]::Zero) { Write-Output 'no SDL window'; Stop-Process -Id $p.Id -Force; exit 1 }

foreach ($k in $Keys.Split(',')) {
  if ($k.StartsWith('move:')) {
    $c = $k.Substring(5).Split(',')
    [Keys]::Move($hwnd, [int]$c[0], [int]$c[1])
    Start-Sleep -Milliseconds 400
    [Keys]::Move($hwnd, [int]$c[0], [int]$c[1])      # 再发一次，AWTK 要看到持续悬停
    Start-Sleep -Milliseconds 400
    continue
  }
  switch ($k.Trim().ToLower()) {
    'tab'   { [Keys]::Press($hwnd, 9);  Start-Sleep -Milliseconds 250 }
    'stab'  { [Keys]::Hold($hwnd, 16); [Keys]::Press($hwnd, 9); [Keys]::Release($hwnd, 16); Start-Sleep -Milliseconds 250 }
    'esc'   { [Keys]::Press($hwnd, 27); Start-Sleep -Milliseconds 250 }
    'enter' { [Keys]::Press($hwnd, 13); Start-Sleep -Milliseconds 800 }
    'ctrls' { [Keys]::Hold($hwnd, 17); Start-Sleep -Milliseconds 150
              [Keys]::Press($hwnd, 83); Start-Sleep -Milliseconds 150
              [Keys]::Release($hwnd, 17); Start-Sleep -Milliseconds 800 }
  }
}

if ($Shot -ne '') { & (Join-Path $PSScriptRoot 'grabwin.ps1') -ProcId $p.Id -Out $Shot }
Start-Sleep -Milliseconds 500
Stop-Process -Id $p.Id -Force

$log = Get-ChildItem (Join-Path $root 'test\preview\logs') -Filter *.log -ErrorAction SilentlyContinue |
       Sort-Object LastWriteTime | Select-Object -Last 1
if ($log) {
  Write-Output "=== 日志尾部（$($log.Name)）==="
  Get-Content $log.FullName -Encoding UTF8 | Select-Object -Last 6
}
