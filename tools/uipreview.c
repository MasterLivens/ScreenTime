/* =====================================================================
 * uipreview —— 界面预览壳（开发/验证用，不参与发布）
 *
 * 把 ui_awtk.c 原样跑起来看界面：不装键盘钩子、不截图、不识别、不计时，
 * 也没有单实例互斥，所以可以和正在运行的 ScreenTime.exe 同时开。
 *
 * 构建（和 build.ps1 同一套参数，只是把 main.c 换成这个文件）：
 *   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -Preview
 * 运行：
 *   tools\uipreview.exe                 状态页（剩余 25:00）
 *   tools\uipreview.exe warn            休息提醒页 / 锁屏页（剩余 2 分钟）
 *   tools\uipreview.exe lock            直接进锁屏（1 分钟休息）
 * 界面点哪都能点：家长密码是 12345678（只在内存里，不落盘）。
 * ===================================================================== */
#include <windows.h>
#include <strsafe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "appstate.h"
#include "config.h"
#include "logger.h"
#include "ui.h"

/* ---------------- main.c 里的全局状态（预览壳自己实现） ---------------- */
Config  g_cfg;

WCHAR   g_baseDir[MAX_PATH];
WCHAR   g_configPath[MAX_PATH];
WCHAR   g_shotDir[MAX_PATH];
WCHAR   g_logDir[MAX_PATH];

volatile LONGLONG g_usageMs = 0;
volatile LONGLONG g_sessionLenMs = 45 * 60000;
volatile LONGLONG g_lastInputTick = 0;
volatile LONGLONG g_sessionStartTick = 0;
volatile LONGLONG g_lockStartTick = 0;
volatile LONGLONG g_lockEndTick = 0;

volatile LONG g_locked = 0;
volatile LONG g_wrongCount = 0;
volatile LONG g_warned = 0;
volatile LONG g_cinemaMode = 0;
volatile LONGLONG g_pendingPenaltyMs = 0;

volatile LONGLONG g_lastShotTick = 0;
WCHAR g_lastShotFile[512] = L"";
WCHAR g_lastAnswer[1024]  = L"";

HINSTANCE g_hInst = NULL;

const WCHAR *g_initStage = L"预览壳启动";

void SetInitStage(const WCHAR *stage) {
  g_initStage = stage;
  LogEventW(L"阶段：%s", stage);
}

/* 预览壳不计时：SessionTick 什么都不做，SessionReset 只把数字改一下，
   这样界面上的「剩余 mm:ss」和进度条想要什么就显示什么。 */
void SessionTick(void) {
}

void SessionReset(LONGLONG lenMs, const WCHAR *reason) {
  g_sessionLenMs = lenMs;
  g_usageMs = 0;
  g_sessionStartTick = (LONGLONG)GetTickCount64();
  LogEventW(L"预览：重置会话（%lld ms）：%s", lenMs, reason ? reason : L"");
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrev, LPSTR lpCmdLine, int nShow) {
  StPageId page = ST_PAGE_STATUS;
  const WCHAR* cmd = GetCommandLineW();

  (void)lpCmdLine;
  (void)hPrev;
  (void)nShow;
  g_hInst = hInstance;

  /* 所有运行数据写到 test\preview\，不碰正式目录 */
  GetModuleFileNameW(NULL, g_baseDir, MAX_PATH);
  {
    WCHAR* slash = wcsrchr(g_baseDir, L'\\');
    if (slash) *slash = 0;                       /* ...\tools */
    if (slash && slash != g_baseDir) {
      WCHAR* up = wcsrchr(g_baseDir, L'\\');
      if (up) *up = 0;                            /* 仓库根 */
    }
  }
  StringCchCatW(g_baseDir, MAX_PATH, L"\\test\\preview");
  CreateDirectoryW(g_baseDir, NULL);
  StringCchCopyW(g_logDir, MAX_PATH, g_baseDir);
  StringCchCatW(g_logDir, MAX_PATH, L"\\logs");
  StringCchCopyW(g_shotDir, MAX_PATH, g_baseDir);
  StringCchCatW(g_shotDir, MAX_PATH, L"\\screenshots");
  StringCchCopyW(g_configPath, MAX_PATH, g_baseDir);
  StringCchCatW(g_configPath, MAX_PATH, L"\\config.dat");
  CreateDirectoryW(g_logDir, NULL);
  CreateDirectoryW(g_shotDir, NULL);

  LogInit(g_logDir);
  LogEventW(L"uipreview 启动（参数：%s）", cmd);

  /* 配置：全部默认值，关掉截图/识别/托盘隐藏；密码用明文回路上限，不落盘 */
  ConfigDefaults(&g_cfg);
  g_cfg.start_hidden = 0;
  g_cfg.screenshot_enabled = 0;
  g_cfg.vision_enabled = 0;
  g_cfg.save_screenshots = 0;
  g_cfg.block_hotkeys = 0;
  g_cfg.warn_minutes = 5;
  g_cfg.session_minutes = 37;
  g_cfg.break_minutes = 1;
  StringCchCopyW(g_cfg.password, 64, L"12345678");

  g_sessionLenMs = (LONGLONG)g_cfg.session_minutes * 60000;
  g_usageMs = 12 * 60000;                 /* 状态页显示「剩余 25:00」 */

  if (wcsstr(cmd, L"parent")   != NULL) page = ST_PAGE_PARENT;
  if (wcsstr(cmd, L"settings") != NULL) page = ST_PAGE_SETTINGS;
  if (wcsstr(cmd, L"advanced") != NULL) page = ST_PAGE_ADVANCED;
  if (wcsstr(cmd, L"presets")  != NULL) page = ST_PAGE_PRESETS;
  if (wcsstr(cmd, L"models")   != NULL) page = ST_PAGE_MODELS;
  if (wcsstr(cmd, L"warn")     != NULL) page = ST_PAGE_WARN;
  if (wcsstr(cmd, L"lock")     != NULL) page = ST_PAGE_LOCK;

  if (!UiInit()) {
    LogEventW(L"UiInit 失败，看上面的日志");
    LogClose();
    return 1;
  }

  if (page != ST_PAGE_STATUS) UiGoto(page);

  /* ST_FOCUS=settings_save 把键盘焦点放到某个控件上；ST_STATE=over/pressed/focused
     再强行置态。锁屏把窗口盖住时鼠标进不去，只能这样验 hover 和焦点环。 */
  {
    const char* f = getenv("ST_FOCUS");
    const char* s = getenv("ST_STATE");
    if (f != NULL && f[0] != 0) UiPreviewFocus(f, s);
  }

  UiRun();
  LogClose();
  return 0;
}
