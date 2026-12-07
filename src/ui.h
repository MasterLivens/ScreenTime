#ifndef ST_UI_H
#define ST_UI_H

#include <windows.h>

/* 单实例：再次运行程序时，让已在运行的实例把窗口显示出来。
   这里只给端点名（Windows 上是窗口类别名，见 src/platform/win32/shell_win32.c）；
   "发什么事件"是接缝里的 StAuxWhat，不再是窗口消息。 */
#define ST_AUX_CLASS "ScreenTimeStatus"

/* AWTK 界面层 */
int  UiInit(void);        /* 返回 0 表示失败 */
void UiRun(void);         /* 进入 AWTK 主循环（阻塞） */
void UiShutdown(void);    /* 清理托盘图标等 */

/* 锁屏（由界面层实现） */
void LockBegin(LONGLONG breakMs, const WCHAR *reason);
void LockEnd(int autoUnlock);
int  LockIsActive(void);

/* 界面预览/验证用：只有 -DST_UI_PREVIEW 构建（build.ps1 -Preview）里才存在，
   正式 exe 里没这个函数。用来直接跳到某一页截图，不用鼠标点来点去。 */
#ifdef ST_UI_PREVIEW
typedef enum {
  ST_PAGE_STATUS = 0, ST_PAGE_PARENT, ST_PAGE_LOCK, ST_PAGE_SETTINGS,
  ST_PAGE_ADVANCED, ST_PAGE_WARN, ST_PAGE_PRESETS, ST_PAGE_MODELS
} StPageId;
void UiGoto(StPageId page);
void UiPreviewFocus(const char* which, const char* state);  /* 把焦点放到指定控件；state 不为空时再强行把控件置成那一态（over/pressed/focused），好截 hover / 焦点环 */
#endif

#endif
