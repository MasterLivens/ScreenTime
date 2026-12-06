#ifndef ST_APPSTATE_H
#define ST_APPSTATE_H

#include <windows.h>
#include "config.h"
#include "core/session.h"

extern Config  g_cfg;

extern WCHAR   g_baseDir[];
extern WCHAR   g_configPath[];
extern WCHAR   g_shotDir[];
extern WCHAR   g_logDir[];

/* 计时（毫秒 / GetTickCount64）
   状态本体在 core 层（src/core/session.h）：那里没 windows.h、有单测。
   下面几个宏只是把原来的全局名接回去，避免为了重构把界面/钩子代码全改一遍；
   跨平台移植到 P2 时会改成显式传 StSess*（见 docs/porting/plan.md）。 */
extern StSess g_sess;
#define g_usageMs           g_sess.usageMs
#define g_sessionLenMs      g_sess.sessionLenMs
#define g_lastInputTick     g_sess.lastInputMs
#define g_sessionStartTick  g_sess.sessionStartMs
#define g_warned            g_sess.warned
#define g_cinemaMode        g_sess.cinemaMode

extern volatile LONGLONG g_lockStartTick;
extern volatile LONGLONG g_lockEndTick;

extern volatile LONG g_locked;
extern volatile LONG g_wrongCount;
extern volatile LONGLONG g_pendingPenaltyMs;  /* 下次会话要扣减的毫秒 */

extern volatile LONGLONG g_lastShotTick;
extern WCHAR g_lastShotFile[];
extern WCHAR g_lastAnswer[];

extern HINSTANCE g_hInst;

/* 版本号（与根目录 VERSION 保持一致） */
#ifndef ST_VERSION
#define ST_VERSION L"1.1.11"
#endif

/* 初始化进度：每进入一个可能失败的步骤调用一次。
   既更新全局，也写一行 activity.log —— 万一进程在启动阶段崩掉，
   日志最后一行就是死在哪一步，远程排查黑屏/闪退时非常关键。 */
extern const WCHAR *g_initStage;
void SetInitStage(const WCHAR *stage);

void SessionReset(LONGLONG lenMs, const WCHAR *reason);
void SessionTick(void);

#endif
