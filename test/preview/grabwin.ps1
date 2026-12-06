# PrintWindow 抓某个进程的主窗口（AWTK 在 Windows 上跑在 SDL 窗口里），
# 被其它窗口（包括正在运行的锁屏）盖住也能抓到。只留客户区，裁掉标题栏。
# 用法: powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\grabwin.ps1 -ProcId 1234 -Out test\preview\status.png
param([int]$ProcId = 0, [string]$Out = 'test\preview\win.png')
Add-Type -AssemblyName System.Drawing
if (-not ("Gfx" -as [type])) {
Add-Type -Language CSharp -ReferencedAssemblies "System.Drawing.dll" @"

using System;
using System.Text;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public class Gfx {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumThreadWindows(uint tid, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }

  static IntPtr best; static long bestArea; static int cw, ch;
  static bool Cb(IntPtr HWND, IntPtr LPARAM) {
    if (!IsWindowVisible(HWND)) return true;
    StringBuilder cn = new StringBuilder(64);
    GetClassNameW(HWND, cn, 64);
    if (cn.ToString().IndexOf("SDL") < 0) return true;
    RECT rc; GetClientRect(HWND, out rc);
    long area = (long)(rc.right - rc.left) * (rc.bottom - rc.top);
    if (area > bestArea) { bestArea = area; best = HWND; cw = rc.right - rc.left; ch = rc.bottom - rc.top; }
    return true;
  }

  public static IntPtr FindBiggestWindow(int pid) {
    best = IntPtr.Zero; bestArea = 0; cw = 0; ch = 0;
    foreach (System.Diagnostics.ProcessThread t in System.Diagnostics.Process.GetProcessById(pid).Threads) {
      EnumThreadWindows((uint)t.Id, Cb, IntPtr.Zero);
    }
    return best;
  }

  public static bool Capture(int pid, string outPath) {
    IntPtr hwnd = FindBiggestWindow(pid);
    if (hwnd == IntPtr.Zero || cw <= 0 || ch <= 0) { Console.WriteLine("no SDL window for pid " + pid); return false; }
    RECT wr; GetWindowRect(hwnd, out wr);
    POINT org = new POINT(); org.x = 0; org.y = 0; ClientToScreen(hwnd, ref org);
    int ox = org.x - wr.left, oy = org.y - wr.top;      // 客户区在整窗截图里的偏移
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    using (Bitmap full = new Bitmap(ww, wh, PixelFormat.Format32bppArgb)) {
      using (Graphics g = Graphics.FromImage(full)) {
        IntPtr hdc = g.GetHdc();
        bool ok = PrintWindow(hwnd, hdc, 2);            // PW_RENDERFULLCONTENT
        g.ReleaseHdc(hdc);
        if (!ok) { Console.WriteLine("PrintWindow returned false"); return false; }
        Rectangle crop = new Rectangle(ox, oy, cw, ch);
        crop.Intersect(new Rectangle(0, 0, ww, wh));
        using (Bitmap client = full.Clone(crop, PixelFormat.Format32bppArgb)) {
          client.Save(outPath, ImageFormat.Png);
          Console.WriteLine("saved " + outPath + " (" + crop.Width + "x" + crop.Height + ")");
        }
        return true;
      }
    }
  }
}
"@
}
if ($ProcId -ne 0) { [void][Gfx]::Capture($ProcId, $Out) }   # ProcId=0 只加载类型，不抓图
