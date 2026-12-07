# Dev helper: list every top-level window of a process (class, visibility, rect).
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/_winprobe.ps1 -ProcId 1234
param([int]$ProcId = 0)
if ($ProcId -eq 0) { throw 'pass -ProcId' }
$script:target = $ProcId
Add-Type -Language CSharp @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class W {
  public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int idx);
  public struct RECT { public int left, top, right, bottom; }
}
'@
$found = 0
$cb = {
  param($h, $l)
  $p = 0
  [void][W]::GetWindowThreadProcessId($h, [ref]$p)
  if ($p -eq $script:target) {
    $script:found++
    $cn = New-Object Text.StringBuilder 256
    [void][W]::GetClassName($h, $cn, 256)
    $tt = New-Object Text.StringBuilder 256
    [void][W]::GetWindowText($h, $tt, 256)
    $r = New-Object W+RECT
    [void][W]::GetWindowRect($h, [ref]$r)
    $ex = [W]::GetWindowLong($h, -20)
    $style = [W]::GetWindowLong($h, -16)
    Write-Host ("hwnd={0} vis={1} class={2} title='{3}' rect={4},{5} {6}x{7} exstyle=0x{8:x} style=0x{9:x}" -f `
      $h, [W]::IsWindowVisible($h), $cn.ToString(), $tt.ToString(), $r.left, $r.top, `
      ($r.right - $r.left), ($r.bottom - $r.top), ($ex -band 0xffffffff), ($style -band 0xffffffff))
  }
  return $true
}
[void][W]::EnumWindows($cb, [IntPtr]::Zero)
Write-Host "windows: $found"
