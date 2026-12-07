#ifndef ST_PLATFORM_WINDOW_H
#define ST_PLATFORM_WINDOW_H

/*
 * 窗口相关/platform 接缝（P4）。
 *
 * 这里管的是"几何 / 可见性 / 置顶 / 前台 / 光标限制 / 工作区 / 托盘 / 弹出菜单 /
 * 窗口图标"这些每个平台都有（或明确没有）对应概念的事。接口只说语义，不偷渡任何
 * 系统的常量：窗口消息、样式位、SWP_*、NIM_*、TPM_* 只能待在各自 .c 里。
 *
 * 仍然刻意没收的一块：子类化 SDL 的窗口过程（启动防闪烁 + 抓 WM_SYSCOMMAND）。
 * 那是 Windows 特有的“这个窗口能怎么被操作”，X11/Wayland 下窗口由 WM/compositor 管，
 * 无法对应。"点关闭 = 隐藏到托盘"则改走 AWTK 的 EVT_REQUEST_QUIT_APP（见 ui_awtk.c），
 * 那个在三个平台上都能用。
 *
 * 所有函数返回 1=成功 / 0=失败或不支持。句柄是不透明指针：Windows 上就是 HWND，
 * 别的平台是各自的东西（以后接 Wayland/X11 时改这里，不动界面层）。
 */

typedef void *StWin;
typedef void *StAux;      /* 隐藏消息窗口 / 托盘图标宿主 */
typedef void *StTray;
typedef void *StMenu;
typedef void *StWinIcon;

typedef struct {
    int x, y, w, h;
} StWinRect;

/* 能力查询：界面层据此决定"降级但不装样子"，并在日志里写清楚。 */
enum {
    ST_WIN_FEAT_TOPMOST   = 1 << 0,
    ST_WIN_FEAT_CLIP      = 1 << 1,   /* 把鼠标光标关在某个矩形里（锁屏用） */
    ST_WIN_FEAT_TRAY      = 1 << 2,
    ST_WIN_FEAT_FOREGROUND = 1 << 3,  /* 强行把窗口拉到前台并拿键盘焦点 */
    ST_WIN_FEAT_AUX       = 1 << 4,   /* 隐藏消息窗口 + 跨进程发事件（单实例"再开一次就显示"） */
    ST_WIN_FEAT_MENU      = 1 << 5,   /* 原生弹出菜单（Linux 下要走 D-Bus SNI，P6 再说） */
    ST_WIN_FEAT_ICON      = 1 << 6    /* 能给窗口设图标 */
};
int StWinHasFeature(int feature);

/* 几何 */
int StWinGetRect(StWin w, StWinRect *out);
int StWinGetClientRect(StWin w, StWinRect *out);   /* 客户区（out->x/y 恒为 0） */
/* 只挪位置、不改尺寸（状态窗口贴右下角用）。activate=0 不抢焦点。 */
int StWinSetPos(StWin w, int x, int y, int activate);
/* 移动 + 改尺寸。activate=0 表示不抢焦点（Windows 上就是 SWP_NOACTIVATE）。 */
int StWinSetRect(StWin w, int x, int y, int w2, int h2, int activate);
int StWinSetFramePlain(StWin w);            /* 去掉"最大化/拖边框"，保留最小化按钮 */
int StWinWorkArea(StWin w, StWinRect *out); /* 扣掉任务栏/dock 的可用区域 */
int StWinVirtualScreen(StWinRect *out);     /* 所有显示器的并集（锁屏全屏用） */

/* 可见性 / 层级 */
int StWinIsMinimized(StWin w);
int StWinRestore(StWin w);                  /* 从最小化恢复（不恢复就 SetRect 不显示） */
int StWinShow(StWin w, int show);
int StWinSetTopmost(StWin w, int on);
/* 锁屏用的"占满所有显示器并置顶 + 立刻显示"。saved 是之前 StWinGetRect 拿到的位置，
   StWinReleaseScreen 用它把窗口放回去。为什么单独两个函数：这条路径上"最小化状态下
   改位置不会显示出来"之类的坑最深，语义必须写清楚，不能让调用方自己拼 SWP_* 标志。 */
int StWinCoverScreen(StWin w, const StWinRect *r);
int StWinReleaseScreen(StWin w, const StWinRect *saved);
StWin StWinForeground(void);                      /* 当前前台窗口（没有 = NULL） */
void StWinMakeProcessDpiAware(void);              /* 进程级；POSIX 上合成器管 DPI，空操作 */
int StWinSetInTaskbar(StWin w, int on);     /* 临时 false：显示时任务栏不出按钮 */

/* 前台：Windows 有"前台锁定"，抢焦点要 AttachThreadInput，那套动作放接缝里 */
int StWinRaise(StWin w);
int StWinFocus(StWin w);

/* 光标限制：锁屏时不让用户把鼠标挪到窗口外面点其它东西。传 NULL = 解除。 */
int StWinClipRect(const StWinRect *r);

/* ---------------- 托盘 / 隐藏消息窗口 / 弹出菜单 / 窗口图标 ----------------
   这四样在 Windows 上是一组（隐藏消息窗口收托盘和菜单的消息），在 Linux 上是另一套
   （StatusNotifierItem over D-Bus、Wayland 根本没有托盘规范）。所以这里只定义
   **语义**，实现各平台自己扛；不支持的平台明确返回 0/NULL，界面据能力位降级并写日志，
   绝不假装"托盘在"。X11 下的托盘在 P6 一起做（D-Bus SNI），macOS 的 NSStatusItem 在 P8。 */

/* 托盘图标上发生的动作，以及"第二个实例要求显示窗口"，都从这个端点回调出来。 */
typedef enum {
  ST_AUX_SHOWREQ = 1,     /* 又启动了一个实例：它要求把窗口显示出来 */
  ST_AUX_TRAY_CLICK,      /* 托盘图标被左键单击/双击 */
  ST_AUX_TRAY_MENU,       /* 托盘图标被右键：界面该弹菜单了 */
  ST_AUX_TRAY_MIDDLE      /* 中键（现在没人用，留着避免以后再改接口） */
} StAuxWhat;

typedef void (*StAuxHandler)(void *ctx, int what, int value);

/* 建一个"应用端点"：Windows 上是个隐藏消息窗口（同时是托盘图标的宿主）；
   POSIX 上返回 NULL（能力 ST_WIN_FEAT_AUX=0），托盘/跨进程显示请求自动降级。 */
StAux StAuxCreate(const char *classUtf8, const char *titleUtf8,
                  StAuxHandler fn, void *ctx);
void StAuxDestroy(StAux aux);

/* 给**另一个进程**里同名端点发事件（单实例用：第二个实例喊第一实例显示窗口）。
   返回 0 = 没找到 / 本平台不支持。找不到窗口不算错误，返回值区分不了，调用方按需记日志。 */
int StAuxSendToClass(const char *classUtf8, int what, int value);

/* 托盘图标。icon 由界面层先 StWinIconLoad 好；传 NULL 时接缝里退回系统默认图标
   （"右下角有个图标"比"图标不好看但不见了"重要）。 */
StTray StTrayCreate(StAux aux, const char *tipUtf8, StWinIcon icon);
int    StTraySetVisible(StTray t, int visible);
int    StTraySetTip(StTray t, const char *tipUtf8);
/* 托盘气泡（"窗口已隐藏，计时继续运行"那种）。Linux 上通知是另一个体系
   （libnotify / notification-daemon），不属于这一格，所以也不是"顺手就能做"。 */
int    StTrayNotify(StTray t, const char *titleUtf8, const char *textUtf8);
void   StTrayDestroy(StTray t);

/* 托盘右键菜单。Track 是阻塞的（跟 Windows 原生菜单一样），返回选中的 id，
   没选/被关掉/本平台不支持返回 -1 —— 所以调用方不需要自己接"菜单命令"消息。 */
StMenu StMenuCreate(void);
int    StMenuAddItem(StMenu m, int id, const char *labelUtf8);
int    StMenuAddSeparator(StMenu m);
int    StMenuTrack(StMenu m, int x, int y, StAux owner);   /* x/y = 虚拟屏幕坐标；owner = 菜单挂在哪个端点下 */
void   StMenuDestroy(StMenu m);

/* 窗口图标：Windows 上 SDL 建的窗口默认没有图标（任务栏/标题栏都是那张白纸），
   得手动补上。pathUtf8 为空或加载失败时，Windows 实现退回系统图标（盾牌），
   跟改版前的行为一致；POSIX 下窗口图标由桌面环境决定（X11 是 _NET_WM_ICON，
   Wayland 的 xdg-toplevel 没图标概念），能力位 ST_WIN_FEAT_ICON=0，返回 NULL，
   界面记一次日志就了事。图标在本进程里常驻，Destroy 只销从文件加载的那个。 */
StWinIcon StWinIconLoad(const char *pathUtf8);
void      StWinIconDestroy(StWinIcon ic);
int       StWinSetIcon(StWin w, StWinIcon ic);

#endif /* ST_PLATFORM_WINDOW_H */
