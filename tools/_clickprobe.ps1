# Dev helper: drive a ScreenTime window with synthetic mouse/keyboard input.
# Purpose: reproduce "buttons do not react to mouse clicks" offline (sandbox exe).
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/_clickprobe.ps1 -ProcId 123 -Click 400,228
#   powershell ... -File tools/_clickprobe.ps1 -ProcId 123 -Type test123
#   powershell ... -File tools/_clickprobe.ps1 -ProcId 123 -Key RETURN
# -Click coordinates are CLIENT-area offsets of the SDL window.
# Keep this file ASCII-only (PowerShell 5.1 decodes UTF-8-no-BOM as GBK).
param(
    [int]$ProcId = 0,
    [string]$Click = '',
    [string]$Type = '',
    [string]$Key = ''
)
if ($ProcId -eq 0) { throw 'pass -ProcId' }
Add-Type -Language CSharp @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class Drive {
  public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
  [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT {
    public int dx, dy; public uint mouseData, dwFlags, time; public IntPtr dwExtraInfo;
  }
  [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT {
    public ushort wScan; public ushort wVk; public uint dwFlags, time; public IntPtr dwExtraInfo;
  }
  [StructLayout(LayoutKind.Explicit)] public struct INPUTUNION {
    [FieldOffset(0)] public MOUSEINPUT mi;
    [FieldOffset(0)] public KEYBDINPUT ki;
  }
  [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public INPUTUNION u; }

  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [DllImport("user32.dll", SetLastError = true)] public static extern uint SendInput(uint n, INPUT[] i, int cb);

  public static IntPtr FindSdl(int pidArg) {
    IntPtr hit = IntPtr.Zero;
    EnumWindowsProc cb = delegate(IntPtr h, IntPtr l) {
      uint p;
      GetWindowThreadProcessId(h, out p);
      if (p == (uint)pidArg) {
        StringBuilder cn = new StringBuilder(256);
        GetClassName(h, cn, 256);
        if (cn.ToString() == "SDL_app") hit = h;
      }
      return true;
    };
    EnumWindows(cb, IntPtr.Zero);
    return hit;
  }

  public static void ClickAt(int sx, int sy) {
    SetCursorPos(sx, sy);
    System.Threading.Thread.Sleep(150);
    INPUT[] a = new INPUT[2];
    a[0].type = 0; a[0].u.mi.dx = sx; a[0].u.mi.dy = sy; a[0].u.mi.dwFlags = 0x0002;
    a[1].type = 0; a[1].u.mi.dx = sx; a[1].u.mi.dy = sy; a[1].u.mi.dwFlags = 0x0004;
    SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
  }
  public static void TypeUni(string s) {
    foreach (char c in s) {
      INPUT[] a = new INPUT[2];
      a[0].type = 1; a[0].u.ki.wScan = (ushort)c; a[0].u.ki.dwFlags = 0x0004;
      a[1].type = 1; a[1].u.ki.wScan = (ushort)c; a[1].u.ki.dwFlags = 0x0004 | 0x0002;
      SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
      System.Threading.Thread.Sleep(50);
    }
  }
  public static void KeyVk(ushort vk) {
    INPUT[] a = new INPUT[2];
    a[0].type = 1; a[0].u.ki.wVk = vk;
    a[1].type = 1; a[1].u.ki.wVk = vk; a[1].u.ki.dwFlags = 0x0002;
    SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
  }
}
'@

$hw = [Drive]::FindSdl($ProcId)
if ($hw -eq [IntPtr]::Zero) { throw "no SDL_app window for pid $ProcId" }
$cr = New-Object Drive+RECT
[void][Drive]::GetClientRect($hw, [ref]$cr)
$org = New-Object Drive+POINT
[void][Drive]::ClientToScreen($hw, [ref]$org)
Write-Host ("hwnd={0} client={1}x{2} client-origin={3},{4} visible={5}" -f $hw, $cr.right, $cr.bottom, $org.x, $org.y, [Drive]::IsWindowVisible($hw))

if ($Click -ne '') {
  $parts = $Click.Split(',')
  $cx = [int]$parts[0]
  $cy = [int]$parts[1]
  $sp = New-Object Drive+POINT
  $sp.x = $cx
  $sp.y = $cy
  [void][Drive]::ClientToScreen($hw, [ref]$sp)
  Write-Host ("click client {0},{1} -> screen {2},{3}" -f $cx, $cy, $sp.x, $sp.y)
  [Drive]::ClickAt($sp.x, $sp.y)
}
if ($Type -ne '') {
  Write-Host ("typing {0} chars" -f $Type.Length)
  [Drive]::TypeUni($Type)
}
if ($Key -ne '') {
  $vk = 0
  switch ($Key.ToUpper()) {
    'RETURN' { $vk = 13 }
    'ENTER'  { $vk = 13 }
    'TAB'    { $vk = 9 }
    'ESCAPE' { $vk = 27 }
    default  { throw "unknown -Key $Key" }
  }
  Write-Host ("key $Key")
  [Drive]::KeyVk([ushort]$vk)
}
Start-Sleep -Milliseconds 400
$cp = New-Object Drive+POINT
[void][Drive]::GetCursorPos([ref]$cp)
Write-Host ("cursor now at {0},{1}" -f $cp.x, $cp.y)
