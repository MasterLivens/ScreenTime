/* 窗口控制的 Win32 实现（见 window.h）。代码是从 ui_awtk.c 原样搬进来的 ——
 * 那些前台锁定、最小化后才能改位置的动作都是踩出来的，重写容易把行为改掉。 */
#include <windows.h>

#include "platform/window.h"

/* 托盘的能力是有的，但实现还在 ui_awtk.c 里（它需要一个消息窗口 + 图标，
 * 跟 AWTK 的窗口生命周期绑在一起）。这一格留 1，是为了让界面层问的是"这台机器
 * 能不能干"，不是"接缝写完了没"。 */
int StWinHasFeature(int feature)
{
    switch (feature) {
    case ST_WIN_FEAT_TOPMOST:
    case ST_WIN_FEAT_CLIP:
    case ST_WIN_FEAT_FOREGROUND:
    case ST_WIN_FEAT_TRAY:
        return 1;
    default:
        return 0;
    }
}

int StWinGetRect(StWin w, StWinRect *out)
{
    RECT rc;
    if (!w || !out || !GetWindowRect((HWND)w, &rc)) return 0;
    out->x = rc.left;
    out->y = rc.top;
    out->w = rc.right - rc.left;
    out->h = rc.bottom - rc.top;
    return 1;
}

int StWinGetClientRect(StWin w, StWinRect *out)
{
    RECT rc;
    if (!w || !out || !GetClientRect((HWND)w, &rc)) return 0;
    out->x = 0;
    out->y = 0;
    out->w = rc.right - rc.left;
    out->h = rc.bottom - rc.top;
    return 1;
}

int StWinSetPos(StWin w, int x, int y, int activate)
{
    UINT flags = SWP_NOSIZE | SWP_NOZORDER;
    if (!w) return 0;
    if (!activate) flags |= SWP_NOACTIVATE;
    return SetWindowPos((HWND)w, NULL, x, y, 0, 0, flags) ? 1 : 0;
}

int StWinSetRect(StWin w, int x, int y, int w2, int h2, int activate)
{
    UINT flags = SWP_NOZORDER | SWP_FRAMECHANGED;
    if (!w) return 0;
    if (!activate) flags |= SWP_NOACTIVATE;
    return SetWindowPos((HWND)w, NULL, x, y, w2, h2, flags) ? 1 : 0;
}

/* 去掉"最大化按钮 + 可拖边框"，保留最小化：这是个状态窗，不该被拉大 */
int StWinSetFramePlain(StWin w)
{
    LONG_PTR st;
    if (!w) return 0;
    st = GetWindowLongPtrW((HWND)w, GWL_STYLE);
    st &= ~(WS_MAXIMIZEBOX | WS_THICKFRAME);
    st |= WS_MINIMIZEBOX;
    SetWindowLongPtrW((HWND)w, GWL_STYLE, st);
    return SetWindowPos((HWND)w, NULL, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED) ? 1 : 0;
}

int StWinWorkArea(StWin w, StWinRect *out)
{
    RECT wa;
    (void)w;
    if (!out) return 0;
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) return 0;
    out->x = wa.left;
    out->y = wa.top;
    out->w = wa.right - wa.left;
    out->h = wa.bottom - wa.top;
    return 1;
}

int StWinVirtualScreen(StWinRect *out)
{
    int vx, vy, vw, vh;
    if (!out) return 0;
    vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) {
        vx = 0;
        vy = 0;
        vw = GetSystemMetrics(SM_CXSCREEN);
        vh = GetSystemMetrics(SM_CYSCREEN);
    }
    if (vw <= 0 || vh <= 0) return 0;
    out->x = vx;
    out->y = vy;
    out->w = vw;
    out->h = vh;
    return 1;
}

int StWinIsMinimized(StWin w)
{
    return (w && IsIconic((HWND)w)) ? 1 : 0;
}

/* 最小化状态下 SetWindowPos 不会把窗口显示出来（锁屏就白锁了），必须先还原 */
int StWinRestore(StWin w)
{
    if (!w) return 0;
    return ShowWindow((HWND)w, SW_RESTORE) ? 1 : 0;
}

int StWinShow(StWin w, int show)
{
    if (!w) return 0;
    return ShowWindow((HWND)w, show ? SW_RESTORE : SW_HIDE) ? 1 : 0;
}

int StWinSetTopmost(StWin w, int on)
{
    if (!w) return 0;
    return SetWindowPos((HWND)w, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) ? 1 : 0;
}

int StWinCoverScreen(StWin w, const StWinRect *r)
{
    if (!w || !r) return 0;
    return SetWindowPos((HWND)w, HWND_TOPMOST, r->x, r->y, r->w, r->h,
                        SWP_SHOWWINDOW | SWP_FRAMECHANGED) ? 1 : 0;
}

int StWinReleaseScreen(StWin w, const StWinRect *saved)
{
    if (!w || !saved) return 0;
    return SetWindowPos((HWND)w, HWND_NOTOPMOST, saved->x, saved->y, saved->w, saved->h,
                        SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW) ? 1 : 0;
}

StWin StWinForeground(void)
{
    return (StWin)GetForegroundWindow();
}

void StWinMakeProcessDpiAware(void)
{
    SetProcessDPIAware();
}

int StWinSetInTaskbar(StWin w, int on)
{
    LONG_PTR ex;
    if (!w) return 0;
    ex = GetWindowLongPtrW((HWND)w, GWL_EXSTYLE);
    if (on) {
        if (!(ex & WS_EX_TOOLWINDOW)) return 1;
        ex &= ~WS_EX_TOOLWINDOW;
    } else {
        if (ex & WS_EX_TOOLWINDOW) return 1;
        ex |= WS_EX_TOOLWINDOW;
    }
    return SetWindowLongPtrW((HWND)w, GWL_EXSTYLE, ex) ? 1 : 0;
}

/* Windows 有"前台锁定"：后台进程直接 SetForegroundWindow 常常失败，
   所以先 AttachThreadInput 到当前前台线程再抢。 */
int StWinRaise(StWin w)
{
    HWND fg;
    DWORD myTid, fgTid = 0;
    if (!w) return 0;
    fg = GetForegroundWindow();
    myTid = GetCurrentThreadId();
    if (fg != (HWND)w) {
        if (fg) fgTid = GetWindowThreadProcessId(fg, NULL);
        if (fgTid && fgTid != myTid) AttachThreadInput(myTid, fgTid, TRUE);
        BringWindowToTop((HWND)w);
        SetForegroundWindow((HWND)w);
        SetActiveWindow((HWND)w);
        if (fgTid && fgTid != myTid) AttachThreadInput(myTid, fgTid, FALSE);
    }
    return 1;
}

int StWinFocus(StWin w)
{
    if (!w) return 0;
    if (GetFocus() == (HWND)w) return 1;
    return SetFocus((HWND)w) != NULL;
}

int StWinClipRect(const StWinRect *r)
{
    if (!r) return ClipCursor(NULL) ? 1 : 0;
    {
        RECT clip = { r->x, r->y, r->x + r->w, r->y + r->h };
        return ClipCursor(&clip) ? 1 : 0;
    }
}

int StWinPostUserMessage(StWin w, int messageId)
{
    if (!w || messageId <= 0) return 0;
    return PostMessageW((HWND)w, (UINT)messageId, 0, 0) ? 1 : 0;
}

StWin StWinFindByClass(const char *classUtf8)
{
    if (!classUtf8 || !*classUtf8) return NULL;
    return (StWin)FindWindowA(classUtf8, NULL);
}
