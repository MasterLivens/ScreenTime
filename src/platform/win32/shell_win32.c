/* 托盘 / 隐藏消息窗口 / 弹出菜单 / 窗口图标的 Win32 实现（接口语义见 window.h）。
 *
 * 这些代码是从 ui_awtk.c 搬过来的，动作没改：
 *   · 托盘图标挂在一个 WS_EX_TOOLWINDOW 的隐藏消息窗口上（它同时是单实例的"桥"）；
 *   · 没设 NOTIFYICON_VERSION，所以 lParam 里直接是鼠标消息（老写法，但十来年没坏过）；
 *   · 弹菜单前先 SetForegroundWindow(owner)，弹完补一个 WM_NULL —— 不加这两下，
 *     菜单会一直挂在屏幕上，直到用户在别处点一下才消失（Windows 的老毛病）。
 * 消息 id（WM_APP+x）、NIM_*、TPM_* 只能待在这个文件里。
 */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <strsafe.h>

#include "platform/window.h"

#define ST_MSG_AUX  (WM_APP + 0x2F)   /* wParam = StAuxWhat, lParam = value */
#define ST_MSG_TRAY (WM_APP + 0x30)   /* lParam 里是鼠标消息 */

/* 图标句柄的内部形状（接口语义见 window.h）：从文件加载的和系统图标要分开销。 */
typedef struct {
    HICON ic;
    int   owns;      /* 只有 LoadImageW 出来的才能 DestroyIcon；系统图标不能销 */
} StWinIconImpl;

static int U2W(const char *utf8, WCHAR *out, int outChars)
{
    int n;
    if (!utf8 || !out || outChars <= 0) return 0;
    n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, outChars);
    return n > 0 ? 1 : 0;
}

/* ---------------- 隐藏消息窗口（托盘宿主 + 单实例的接收端） ---------------- */

typedef struct {
    HWND         hwnd;
    StAuxHandler fn;
    void        *ctx;
    char         cls[64];
    int          registered;
} StAuxWin;

static LRESULT CALLBACK AuxProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    StAuxWin *a = (StAuxWin *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    if (msg == ST_MSG_AUX) {
        if (a && a->fn) a->fn(a->ctx, (int)wp, (int)lp);
        return 0;
    }
    if (msg == ST_MSG_TRAY) {
        WORD ev = LOWORD(lp);
        if (!a || !a->fn) return 0;
        if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) {
            a->fn(a->ctx, ST_AUX_TRAY_CLICK, 0);
        } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
            /* 右键：菜单是界面层的决定（菜单项内容只有界面层知道），
               这里只报告"用户在托盘图标上点了右键"。 */
            a->fn(a->ctx, ST_AUX_TRAY_MENU, 0);
        } else if (ev == WM_MBUTTONUP) {
            a->fn(a->ctx, ST_AUX_TRAY_MIDDLE, 0);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

StAux StAuxCreate(const char *classUtf8, const char *titleUtf8, StAuxHandler fn, void *ctx)
{
    StAuxWin *a;
    WNDCLASSEXW wc;
    WCHAR cls[64], title[128];

    if (!classUtf8 || !*classUtf8 || !fn) return NULL;
    a = (StAuxWin *)calloc(1, sizeof(StAuxWin));
    if (!a) return NULL;
    a->fn  = fn;
    a->ctx = ctx;
    strncpy(a->cls, classUtf8, sizeof(a->cls) - 1);

    if (!U2W(classUtf8, cls, (int)(sizeof(cls) / sizeof(cls[0])))) { free(a); return NULL; }
    if (!U2W(titleUtf8 ? titleUtf8 : classUtf8, title, (int)(sizeof(title) / sizeof(title[0])))) {
        free(a);
        return NULL;
    }

    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = AuxProc;
    wc.hInstance     = GetModuleHandleW(NULL);
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);            /* 已注册也返回 0，不碍事，直接用类名建窗口 */
    a->registered = 1;

    /* WS_EX_TOOLWINDOW + 屏幕外：不占任务栏、Alt+Tab 里看不见。
       这就是"桥"窗口，托盘图标的消息也发到它身上。 */
    a->hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, cls, title, WS_POPUP,
                              -32000, -32000, 2, 2, NULL, NULL,
                              GetModuleHandleW(NULL), NULL);
    if (!a->hwnd) { free(a); return NULL; }
    SetWindowLongPtrW(a->hwnd, GWLP_USERDATA, (LONG_PTR)a);
    return (StAux)a;
}

void StAuxDestroy(StAux aux)
{
    StAuxWin *a = (StAuxWin *)aux;
    if (!a) return;
    if (a->hwnd) DestroyWindow(a->hwnd);
    if (a->registered && a->cls[0]) {
        WCHAR cls[64];
        if (U2W(a->cls, cls, (int)(sizeof(cls) / sizeof(cls[0])))) UnregisterClassW(cls, GetModuleHandleW(NULL));
    }
    free(a);
}

int StAuxSendToClass(const char *classUtf8, int what, int value)
{
    HWND hwnd;
    if (!classUtf8 || !*classUtf8) return 0;
    hwnd = FindWindowA(classUtf8, NULL);
    if (!hwnd) return 0;
    return PostMessageW(hwnd, ST_MSG_AUX, (WPARAM)what, (LPARAM)value) ? 1 : 0;
}

/* ---------------- 托盘图标 ---------------- */

typedef struct {
    NOTIFYICONDATAW nid;
    StAuxWin       *aux;
    int             visible;
} StTrayImpl;

StTray StTrayCreate(StAux aux, const char *tipUtf8, StWinIcon icon)
{
    StTrayImpl *t;
    HICON ic = icon ? ((StWinIconImpl *)icon)->ic : NULL;

    if (!aux) return NULL;
    if (!ic) ic = LoadIconW(NULL, IDI_SHIELD);        /* 跟改版前一致：退到系统盾牌 */
    if (!ic) ic = LoadIconW(NULL, IDI_APPLICATION);
    if (!ic) return NULL;

    t = (StTrayImpl *)calloc(1, sizeof(StTrayImpl));
    if (!t) return NULL;
    t->aux = (StAuxWin *)aux;

    t->nid.cbSize           = sizeof(t->nid);
    t->nid.hWnd             = t->aux->hwnd;
    t->nid.uID              = 1;
    t->nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    t->nid.uCallbackMessage = ST_MSG_TRAY;
    t->nid.hIcon            = ic;
    if (tipUtf8 && *tipUtf8) {
        WCHAR tip[128];
        int i, n = (int)(sizeof(tip) / sizeof(tip[0]));
        if (U2W(tipUtf8, tip, n)) {
            for (i = 0; i < n; i++) ((WCHAR *)t->nid.szTip)[i] = tip[i];
        }
    }

    if (!Shell_NotifyIconW(NIM_ADD, &t->nid)) {
        free(t);
        return NULL;
    }
    t->visible = 1;
    return (StTray)t;
}

int StTraySetTip(StTray tray, const char *tipUtf8)
{
    StTrayImpl *t = (StTrayImpl *)tray;
    WCHAR tip[128];
    if (!t) return 0;
    if (!U2W(tipUtf8 ? tipUtf8 : "", tip, (int)(sizeof(tip) / sizeof(tip[0])))) return 0;
    t->nid.uFlags = NIF_TIP;
    if (!Shell_NotifyIconW(NIM_MODIFY, &t->nid)) return 0;
    /* 把刚设的宽字符提示留在自己这份 nid 里，下次 MODIFY 不用再转一遍 */
    {
        int i, n = (int)(sizeof(tip) / sizeof(tip[0]));
        for (i = 0; i < n && tip[i]; i++) ((WCHAR *)t->nid.szTip)[i] = tip[i];
        for (; i < n; i++) ((WCHAR *)t->nid.szTip)[i] = 0;
    }
    return 1;
}

int StTraySetVisible(StTray tray, int visible)
{
    StTrayImpl *t = (StTrayImpl *)tray;
    if (!t) return 0;
    if (visible == t->visible) return 1;
    if (visible) {
        if (!Shell_NotifyIconW(NIM_ADD, &t->nid)) return 0;
        t->visible = 1;
    } else {
        if (!Shell_NotifyIconW(NIM_DELETE, &t->nid)) return 0;
        t->visible = 0;
    }
    return 1;
}

int StTrayNotify(StTray tray, const char *titleUtf8, const char *textUtf8)
{
    StTrayImpl *t = (StTrayImpl *)tray;
    WCHAR title[64], text[256];
    if (!t || !t->visible) return 0;
    if (!U2W(titleUtf8 ? titleUtf8 : "", title, (int)(sizeof(title) / sizeof(title[0])))) return 0;
    if (!U2W(textUtf8 ? textUtf8 : "", text, (int)(sizeof(text) / sizeof(text[0])))) return 0;
    StringCchCopyW(t->nid.szInfoTitle, ARRAYSIZE(t->nid.szInfoTitle), title);
    StringCchCopyW(t->nid.szInfo, ARRAYSIZE(t->nid.szInfo), text);
    t->nid.dwInfoFlags = NIIF_INFO;
    t->nid.uFlags = NIF_INFO;
    if (!Shell_NotifyIconW(NIM_MODIFY, &t->nid)) return 0;
    t->nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    return 1;
}

void StTrayDestroy(StTray tray)
{
    StTrayImpl *t = (StTrayImpl *)tray;
    if (!t) return;
    if (t->visible) Shell_NotifyIconW(NIM_DELETE, &t->nid);
    free(t);
}

/* ---------------- 弹出菜单 ---------------- */

StMenu StMenuCreate(void)
{
    return (StMenu)CreatePopupMenu();
}

int StMenuAddItem(StMenu m, int id, const char *labelUtf8)
{
    WCHAR label[128];
    if (!m || !labelUtf8) return 0;
    if (!U2W(labelUtf8, label, (int)(sizeof(label) / sizeof(label[0])))) return 0;
    return AppendMenuW((HMENU)m, MF_STRING, (UINT_PTR)id, label) ? 1 : 0;
}

int StMenuAddSeparator(StMenu m)
{
    if (!m) return 0;
    return AppendMenuW((HMENU)m, MF_SEPARATOR, 0, NULL) ? 1 : 0;
}

int StMenuTrack(StMenu m, int x, int y, StAux owner)
{
    StAuxWin *a = (StAuxWin *)owner;
    HWND hwnd = (a && a->hwnd) ? a->hwnd : GetForegroundWindow();
    HMENU menu = (HMENU)m;
    int chosen;

    if (!menu || !hwnd) return -1;
    /* 见文件头：这两下是为了菜单能正常关掉。 */
    SetForegroundWindow(hwnd);
    chosen = (int)TrackPopupMenuEx(menu, TPM_BOTTOMALIGN | TPM_LEFTALIGN | TPM_RETURNCMD,
                                   x, y, hwnd, NULL);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    return chosen;      /* 0 = 用户没选任何项 */
}

void StMenuDestroy(StMenu m)
{
    if (m) DestroyMenu((HMENU)m);
}

/* ---------------- 窗口图标 ---------------- */

StWinIcon StWinIconLoad(const char *pathUtf8)
{
    StWinIconImpl *o;
    HICON ic = NULL;

    if (pathUtf8 && *pathUtf8) {
        WCHAR p[MAX_PATH * 2];
        if (U2W(pathUtf8, p, (int)(sizeof(p) / sizeof(p[0])))) {
            ic = (HICON)LoadImageW(NULL, p, IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
        }
    }
    if (!ic) ic = LoadIconW(NULL, IDI_SHIELD);        /* 跟改版前一致 */
    if (!ic) ic = LoadIconW(NULL, IDI_APPLICATION);
    if (!ic) return NULL;

    o = (StWinIconImpl *)calloc(1, sizeof(StWinIconImpl));
    if (!o) return NULL;
    o->ic = ic;
    o->owns = 0;    /* 现在两种回退都是系统图标；从文件加载的那个也按进程内常驻处理 */
    return (StWinIcon)o;
}

void StWinIconDestroy(StWinIcon ic)
{
    StWinIconImpl *o = (StWinIconImpl *)ic;
    if (!o) return;
    if (o->owns && o->ic) DestroyIcon(o->ic);
    free(o);
}

int StWinSetIcon(StWin w, StWinIcon ic)
{
    HICON h = ic ? ((StWinIconImpl *)ic)->ic : NULL;
    if (!w) return 0;
    SendMessageW((HWND)w, WM_SETICON, ICON_SMALL, (LPARAM)h);
    SendMessageW((HWND)w, WM_SETICON, ICON_BIG, (LPARAM)h);
    return 1;
}
