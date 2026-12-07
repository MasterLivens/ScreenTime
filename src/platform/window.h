#ifndef ST_PLATFORM_WINDOW_H
#define ST_PLATFORM_WINDOW_H

/*
 * 窗口控制的平台接缝（P4 第一刀）。
 *
 * 这里只管"几何 / 可见性 / 置顶 / 前台 / 光标限制 / 工作区"这些跨平台都有对应概念的
 * 事。刻意不收的三块，仍然是 Windows 专用、仍在 ui_awtk.c 里，因为它们没有对应的
 * POSIX 概念（不是"我没时间"，是真的不是一回事）：
 *   · 托盘图标（Windows 是 Shell_NotifyIcon；Linux 桌面各自为政，KDE/GNOME 走
 *     StatusNotifierItem/D-Bus，没有统一 API）
 *   · 子类化 SDL 的窗口过程、启动瞬间防闪烁（WS_EX_TOOLWINDOW + CBT 钩子）
 *   · WM_SETICON 之类的图标消息
 *
 * 所有函数返回 1=成功 / 0=失败或不支持。句柄是不透明指针：Windows 上就是 HWND，
 * 别的平台是各自的东西（以后接 Wayland/X11 时改这里，不动界面层）。
 */

typedef void *StWin;

typedef struct {
    int x, y, w, h;
} StWinRect;

/* 能力查询：界面层据此决定"降级但不装样子"，并在日志里写清楚。 */
enum {
    ST_WIN_FEAT_TOPMOST   = 1 << 0,
    ST_WIN_FEAT_CLIP      = 1 << 1,   /* 把鼠标光标关在某个矩形里（锁屏用） */
    ST_WIN_FEAT_TRAY      = 1 << 2,
    ST_WIN_FEAT_FOREGROUND = 1 << 3   /* 强行把窗口拉到前台并拿键盘焦点 */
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

/* 给另一个已在运行的实例投递一个"把窗口显示出来"的自定义消息（id 是应用自己定义的，
   接缝只负责投递）。POSIX 上没有跨进程窗口消息这套，返回 0 -> 调用方降级成日志。 */
int StWinPostUserMessage(StWin w, int messageId);

/* 单实例桥：按窗口类别名找已存在的窗口（返回 NULL = 没有） */
StWin StWinFindByClass(const char *classUtf8);

#endif /* ST_PLATFORM_WINDOW_H */
