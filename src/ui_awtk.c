/* =====================================================================
 * ScreenTime —— AWTK 界面层
 * 一个 AWTK 窗口，三页切换：状态页 / 家长验证页 / 全屏锁屏页。
 * Win32 侧负责：托盘图标、单实例桥、隐藏到右下角、全屏覆盖、置顶、ClipCursor。
 * AWTK 自己处理 DPI（控件坐标是逻辑像素）。
 * ===================================================================== */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "ui.h"

#include <shellapi.h>
#include <strsafe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "awtk.h"
#include "font_loader/font_loader_stb.h"
#include "window_manager/window_manager_default.h"

#include "appstate.h"
#include "config.h"
#include "core/policy.h"
#include "hooks.h"
#include "logger.h"
#include "passwd.h"
#include "models.h"
#include "theme.h"
#include "util.h"
#include "platform/platform.h"
#include "platform/window.h"

#ifndef AWTK_RES_ROOT
#define AWTK_RES_ROOT "D:/Work/ScreenTime/third_party/awtk/res"
#endif

/* 托盘右键菜单的项 id：只是界面层自己的编号，跟接缝里的 StMenu 对接。
   窗口消息 id、NIM_*、TPM_* 这些全部只能待在 src/platform/win32/shell_win32.c。 */
#define MENU_SHOW      210
#define MENU_REST      201
#define MENU_RELOAD    202
#define MENU_PARENT    205

/* 程序版本（和根目录 VERSION 保持一致） */
/* 程序版本（和根目录 VERSION 保持一致）；定义在 appstate.h，main 与界面共用 */

#define STATUS_W       470
#define STATUS_H       240

#define PAGE_STATUS    0
#define PAGE_PARENT    1
#define PAGE_LOCK      2
#define PAGE_SETTINGS  3
#define PAGE_ADVANCED  4
#define PAGE_WARN      5   /* 休息前倒计时提醒（右下角小窗里的一页） */
#define PAGE_PRESETS   6   /* 常用接口预置列表 */
#define PAGE_MODELS    7   /* 从接口拉回来的模型列表 */
#define PAGE_NR        8

/* 下面这些尺寸全部取自 DESIGN.md 的 {spacing.*} / {rounded.*} 档位，
   颜色一律走 theme.h 的 PAL，不要再写死 RGB。 */
#define MARGIN         SP_MD          /* 17 */
#define BTN_W          110
#define BTN_H          40
#define GAP            SP_SM         /* 12 */
#define PILL_H         44            /* {component.search-input} 高度 */

/* 设置页逻辑尺寸（进入设置时把窗口临时放大到这个尺寸）
   680 宽时两列卡片里「送图最大宽度（像素）」这类长标签会顶到 [−] 按钮，
   所以整窗取 760：每张卡 348，标签 + 控件还有余量。 */
#define ST_W           760
#define ST_H           520          /* 从 460 放大：可点区域要过 32px 下限，行距就得给到 40 */
#define ST_ROW_H       40
#define ST_ROW_N       16          /* 2 列 x 8 行 */
#define ST_COL_W       348
#define ST_COL0        SP_LG        /* 24 */
#define ST_COL1        (ST_COL0 + ST_COL_W + SP_XS)
#define ST_LABEL_W     176
#define ST_NUM_W       46
#define ST_STEP_W      34           /* 桌面可点区域下限 32，取 34 留余量 */
#define ST_CARD_Y      86
#define ST_CARD_H      344
#define ST_BAR_Y       460          /* 底部操作条的分隔线 */
#define ST_BTN_Y       470

/* ---------------- AWTK 侧状态 ---------------- */
static widget_t* g_win = NULL;
static widget_t* g_pages[PAGE_NR];
static int g_page = PAGE_STATUS;
static int g_lastW = 0, g_lastH = 0;
static double g_scale = 1.0;       /* AWTK 的 DPI 缩放（逻辑像素 -> 物理像素） */
static Config g_edit;              /* 设置界面的工作副本，点「保存」才写回 g_cfg */

/* 状态页 */
static widget_t *g_lblHead, *g_lblBig, *g_lblL1, *g_lblL2;
static widget_t *g_barBg, *g_barFg;
static StWinIcon g_appIcon = NULL;  /* 窗口/托盘图标（接缝里的不透明句柄） */
static widget_t *g_btnRest, *g_btnReload, *g_btnParent;
static int        g_statusDark = -1;   /* 当前状态页是浅色面还是深色面 */

/* 家长验证页 */
static widget_t *g_pvTitle, *g_pText, *g_pLabel, *g_pErr, *g_pEdit, *g_pOk, *g_pCancel;

/* 锁屏页 */
static widget_t *g_lTitle, *g_lUsed, *g_lReason, *g_lCount, *g_lHint, *g_lFoot;
static widget_t *g_lEdit, *g_lBtn;

/* 设置页（基本） */
typedef enum { ROW_NUM = 0, ROW_BOOL = 1 } RowKind;
typedef struct {
  RowKind      kind;
  const WCHAR *label;
  int         *field;
  int          min, max, step;
} RowDef;

static const RowDef kRows[ST_ROW_N] = {
  /* 左列 */
  { ROW_NUM,  L"限时使用（分钟）",   &g_edit.session_minutes,        1, 1440, 5 },
  { ROW_NUM,  L"强制休息（分钟）",   &g_edit.break_minutes,          1, 1440, 5 },
  { ROW_NUM,  L"锁屏前提醒（分钟）", &g_edit.warn_minutes,           0,  120, 1 },
  { ROW_BOOL, L"空闲时暂停计时",     &g_edit.idle_pause,             0,    1, 1 },
  { ROW_NUM,  L"空闲判定（秒）",     &g_edit.idle_seconds,          10, 7200, 30 },
  { ROW_BOOL, L"提前解锁扣时长",     &g_edit.penalty,                0,    1, 1 },
  { ROW_NUM,  L"密码错误加时（秒）", &g_edit.wrong_penalty_seconds,  0, 3600, 10 },
  { ROW_BOOL, L"锁屏屏蔽快捷键",     &g_edit.block_hotkeys,          0,    1, 1 },
  /* 右列 */
  { ROW_BOOL, L"定时截图",           &g_edit.screenshot_enabled,     0,    1, 1 },
  { ROW_NUM,  L"截图间隔（秒）",     &g_edit.screenshot_interval,    5, 3600, 10 },
  { ROW_BOOL, L"保存截图文件",       &g_edit.save_screenshots,       0,    1, 1 },
  { ROW_BOOL, L"送模型识别",         &g_edit.vision_enabled,         0,    1, 1 },
  { ROW_NUM,  L"截图保留（天）",     &g_edit.keep_days,              0, 3650, 1 },
  { ROW_BOOL, L"启动时隐藏界面",     &g_edit.start_hidden,           0,    1, 1 },
  { ROW_BOOL, L"显示托盘图标",       &g_edit.show_tray_icon,         0,    1, 1 },
  { ROW_NUM,  L"送图最大宽度（像素）", &g_edit.max_image_width,      320, 3840, 160 },
};

static widget_t *g_sTitle, *g_sHint, *g_sMsg;
static widget_t *g_sCardL, *g_sCardR, *g_sRule;
static WCHAR      g_sHintText[256] = L"";
static widget_t *g_rowLabel[ST_ROW_N], *g_rowMinus[ST_ROW_N],
                *g_rowVal[ST_ROW_N],   *g_rowPlus[ST_ROW_N], *g_rowBtn[ST_ROW_N];
static widget_t *g_sBtnAdv, *g_sBtnDefault, *g_sBtnCancel, *g_sBtnSave;

/* 设置页（识别与密码） */
static widget_t *g_aTitle, *g_aHint, *g_aMsg;
static widget_t *g_aCard1, *g_aCard2, *g_aRule;
static widget_t *g_aUrlLabel,  *g_aUrlEdit;
static widget_t *g_aModelLabel, *g_aModelEdit;
static widget_t *g_aKeyLabel,  *g_aKeyEdit;
static widget_t *g_aPw1Label, *g_aPw1Edit, *g_aPw2Label, *g_aPw2Edit;
static widget_t *g_aDataLabel, *g_aPwNote;
static widget_t *g_aBtnBack, *g_aBtnData, *g_aBtnSave;
static widget_t *g_aBtnPresets, *g_aBtnModels;   /* 常用接口 / 获取模型 */


/* ---------------- Win32 侧状态 ----------------
   g_aux / g_tray 是接缝里的不透明句柄（Windows 上是隐藏消息窗口 + 托盘图标）。
   g_sdlWnd / g_sdlOld / g_cbtHook 仍是 HWND 级：子类化 SDL 窗口过程与启动防钩子
   是 Windows 专有的（见 src/platform/window.h 顶部）。 */
static StAux      g_aux = NULL;      /* 隐藏消息窗口：托盘宿主 / 单实例接收端 */
static HWND     g_sdlWnd = NULL;     /* AWTK(SDL) 的真实顶层窗口 */
static WNDPROC  g_sdlOld = NULL;
static HHOOK    g_cbtHook = NULL;    /* 只在创建 AWTK 窗口期间挂着：把 WS_VISIBLE 摘掉 */
static StTray   g_tray = NULL;       /* 托盘图标（NULL = 没有/本平台不支持） */
static int      g_hidden = 0;
static int      g_wasHidden = 0;
static int      g_fullscreen = 0;
static StWinRect g_savedRect;      /* 进锁屏全屏前的位置，退出时放回去（接缝里的类型） */
static int      g_topCnt = 0;
static int      g_reloadFlashTicks = 0;   /* 「重载配置」的回执还能显示几个 tick */

static WCHAR    g_reason[256] = L"";
static WCHAR    g_hint[256]   = L"";
static int      g_warnDismissed = 0;  /* 用户点过「知道了」后，本次会话不再弹休息提醒 */
static int      g_bad = 0;

static void SwitchPage(int page);
static void LayoutPage(int page);
static void RefreshStatus(void);
static void RefreshLock(void);
static void PlaceStatusWindow(void);
static void FixWindowFrame(void);
static void HideToTray(int balloon);
static void ShowFromTray(void);
static void ShowTrayMenu(void);
static void DoRest(void);
static void DoReload(void);
static void DoParent(void);
static void ParentTry(void);
static void SubmitPassword(void);
static void TrayAdd(void);
static void TrayRemove(void);
static void TrayUpdateTip(void);
static void ClearMsgAll(void);
static void EnterSettings(void);
static void LeaveSettings(void);
static int  SettingsDirty(void);
static void SaveDraftIfDirty(void);
static void SetCancelArmed(int on);
static void TryCancelSettings(void);
static int  SettingsCommit(int fromAdvanced);
static ret_t OnRestClick(void* ctx, event_t* e);
static ret_t OnReloadClick(void* ctx, event_t* e);
static ret_t OnParentClick(void* ctx, event_t* e);
static ret_t OnParentOk(void* ctx, event_t* e);
static ret_t OnParentCancel(void* ctx, event_t* e);
static ret_t OnUnlockClick(void* ctx, event_t* e);
static ret_t OnEditKey(void* ctx, event_t* e);
static ret_t OnWinKey(void* ctx, event_t* e);
static ret_t OnPagePointerDown(void* ctx, event_t* e);
/* 这次点击落点是不是落在可聚焦控件（按钮、输入框）上？是的话就别去动焦点：
   AWTK 的 button 收到 EVT_BLUR 会清掉 pressed，点击就发不出 CLICK 了。
   （家长设置页/锁屏页的按钮"点了没反应"就是这么来的。） */
static int PointerHitIsFocusable(event_t* e) {
  widget_t* pg = WIDGET(e->target);
  pointer_event_t* pe = pointer_event_cast(e);
  widget_t* hit;
  if (pg == NULL || pe == NULL || pg->children == NULL) return 0;
  hit = widget_find_target(pg, pe->x, pe->y);
  return (hit != NULL && widget_is_focusable(hit)) ? 1 : 0;
}

#ifdef ST_CLICKDEBUG
static ret_t DbgPointer(void* ctx, event_t* e);
#endif
static ret_t OnTimer(const timer_info_t* info);

/* ---------------- 小工具 ---------------- */
/* 颜色不再在这里写死：全部通过 theme.h 的 PAL（DESIGN.md 令牌）。 */

static native_window_t* TheNativeWindow(void) {
  window_manager_t* wm = (window_manager_t*)window_manager();
  if (wm == NULL) return NULL;
  return ((window_manager_default_t*)wm)->native_window;
}

static void SetTextW(widget_t* w, const WCHAR* text) {
  char buf[1024];
  if (!w || !text) return;
  buf[0] = 0;
  WToUtf8(text, buf, (int)sizeof(buf));
  widget_set_text_utf8(w, buf);
}

static void LogUtf8(const char* u8) {
  WCHAR wbuf[512];
  wbuf[0] = 0;
  Utf8ToW(u8 ? u8 : "", wbuf, (int)(sizeof(wbuf) / sizeof(WCHAR)));
  LogEventW(L"%s", wbuf);
}

/* ---------------- 资源与字体 ---------------- */
static ret_t assets_init(void) {
  assets_manager_t* am = assets_manager();
  assets_manager_preload(am, ASSET_TYPE_STYLE, "default");
  return tk_init_assets();
}

static const wchar_t* g_fontCandidates[] = {
  L"C:\\Windows\\Fonts\\simhei.ttf",
  L"C:\\Windows\\Fonts\\simfang.ttf",
  L"C:\\Windows\\Fonts\\simkai.ttf",
  L"C:\\Windows\\Fonts\\STZHONGS.TTF",
  L"C:\\Windows\\Fonts\\STSONG.TTF",
  NULL
};

static int load_cjk_font(void) {
  int i;
  for (i = 0; g_fontCandidates[i] != NULL; i++) {
    FILE* f = _wfopen(g_fontCandidates[i], L"rb");
    unsigned char* buf;
    long sz;
    font_t* font;
    if (!f) continue;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 4096) { fclose(f); continue; }
    buf = (unsigned char*)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
      if (buf) free(buf);
      fclose(f);
      continue;
    }
    fclose(f);
    font = font_stb_create("default", buf, (uint32_t)sz);
    if (font == NULL) { free(buf); continue; }
    font_manager_add_font(font_manager(), font);
    LogEventW(L"中文字体：%s（%lld 字节）", g_fontCandidates[i], (LONGLONG)sz);
    return RET_OK;
  }
  LogEventW(L"警告：未找到中文字体，界面中文可能无法显示");
  return RET_FAIL;
}

static void pick_res_root(char* out, size_t cap) {
  WCHAR exeDir[MAX_PATH];
  WCHAR probe[MAX_PATH];
  GetModuleFileNameW(NULL, exeDir, MAX_PATH);
  {
    WCHAR* slash = wcsrchr(exeDir, L'\\');
    if (slash) *slash = 0;
  }
  StringCchCopyW(probe, MAX_PATH, exeDir);
  StringCchCatW(probe, MAX_PATH, L"\\res\\assets\\default\\raw\\styles\\default.bin");
  if (GetFileAttributesW(probe) != INVALID_FILE_ATTRIBUTES) {
    WToUtf8(exeDir, out, (int)cap);
    LogEventW(L"界面资源：使用程序目录（%s）", probe);
  } else {
    StringCchCopyA(out, cap, AWTK_RES_ROOT);
    LogEventW(L"界面资源：程序目录里没有 %s，回退到内置路径 %S", probe, AWTK_RES_ROOT);
  }
}

/* ---------------- Win32 桥接窗口（托盘 / 单实例） ---------------- */
static void OnAux(void *ctx, int what, int value);

static BOOL CALLBACK EnumSdlCb(HWND h, LPARAM lp) {
  DWORD p = 0;
  WCHAR cls[64];
  GetWindowThreadProcessId(h, &p);
  if (p != GetCurrentProcessId()) return TRUE;
  GetClassNameW(h, cls, 64);
  if (wcsstr(cls, L"SDL") == NULL) return TRUE;
  *(HWND*)lp = h;
  return FALSE;
}

static HWND FindTopSdlWindow(void) {
  HWND found = NULL;
  EnumWindows(EnumSdlCb, (LPARAM)&found);
  return found;
}

/* 应端点（Windows 上是隐藏消息窗口，也是托盘图标的宿主）。
   窗口类别名就是单实例的寻址依据，main.c 里第二个实例用 StAuxSendToClass 同名发事件。 */
static void AuxCreate(void) {
  g_aux = StAuxCreate(ST_AUX_CLASS, "屏幕使用时间管理", OnAux, NULL);
  if (g_aux == NULL) {
    LogEventW(L"警告：本平台不支持消息端点/托盘（能力位 ST_WIN_FEAT_AUX=0）；"
              L"托盘图标不可用，再开一次程序也不会把窗口带出来");
  }
}

/* 托盘点击、第二个实例的"显示窗口"请求，都从这里回来（语义见 src/platform/window.h）。 */
static void OnAux(void *ctx, int what, int value) {
  (void)ctx; (void)value;
  switch (what) {
    case ST_AUX_SHOWREQ:                        ShowFromTray(); break;
    case ST_AUX_TRAY_CLICK:                     ShowFromTray(); break;
    case ST_AUX_TRAY_MENU:                      ShowTrayMenu(); break;
    default: break;
  }
}

/* ---------------- 子类化 AWTK 的 SDL 窗口：吞掉关闭 / 最大化 ---------------- */
static LRESULT CALLBACK SdlProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_CLOSE) {
    if (LockIsActive()) return 0;
    HideToTray(1);
    return 0;
  }
  if (msg == WM_SYSCOMMAND) {
    WPARAM sc = wp & 0xFFF0;
    if (sc == SC_CLOSE) {
      if (LockIsActive()) return 0;
      HideToTray(1);
      return 0;
    }
    if (LockIsActive() && (sc == SC_MAXIMIZE || sc == SC_MOVE ||
                           sc == SC_SIZE || sc == SC_MINIMIZE)) {
      return 0;
    }
  }
  return CallWindowProcW(g_sdlOld, hwnd, msg, wp, lp);
}

static void HookSdlWindow(void) {
  g_sdlWnd = FindTopSdlWindow();
  if (!g_sdlWnd) {
    LogEventW(L"未找到 AWTK 窗口句柄，隐藏/全屏功能可能异常");
    return;
  }
  g_sdlOld = (WNDPROC)SetWindowLongPtrW(g_sdlWnd, GWLP_WNDPROC, (LONG_PTR)SdlProc);
}

/* AWTK(SDL) 创建窗口的流程是：CreateWindow(带 WS_VISIBLE) → SDL_ShowWindow()，
   所以"启动隐藏"如果等窗口建好再 SW_HIDE，屏幕上一定会闪一下。
   这里挂一个线程级 CBT 钩子，在窗口创建的瞬间改三件事：
     1) 摘掉 WS_VISIBLE；
     2) 临时加上 WS_EX_TOOLWINDOW —— 否则 SDL 那次 ShowWindow 会让任务栏按钮闪一下；
     3) 把位置挪到屏幕外 (-32000)。
   这样即便 SDL 紧接着把它 ShowWindow 出来，用户也看不到任何东西（也抢不到焦点），
   等我们布局好右下角、真正决定显示时再恢复样式并 ShowWindow。 */
static LRESULT CALLBACK CbtProc(int code, WPARAM wp, LPARAM lp) {
  if (code == HCBT_CREATEWND) {
    CBT_CREATEWNDW* cc = (CBT_CREATEWNDW*)lp;
    if (cc != NULL && cc->lpcs != NULL) {
      cc->lpcs->style &= ~WS_VISIBLE;
      cc->lpcs->dwExStyle |= WS_EX_TOOLWINDOW;
      cc->lpcs->x = -32000;
      cc->lpcs->y = -32000;
    }
  }
  return CallNextHookEx(g_cbtHook, code, wp, lp);
}

static void HideOnCreateBegin(void) {
  if (g_cbtHook == NULL) {
    g_cbtHook = SetWindowsHookExW(WH_CBT, CbtProc, NULL, GetCurrentThreadId());
    if (g_cbtHook == NULL) LogEventW(L"CBT 钩子安装失败（启动瞬间可能闪一下）");
  }
}

static void HideOnCreateEnd(void) {
  if (g_cbtHook != NULL) {
    UnhookWindowsHookEx(g_cbtHook);
    g_cbtHook = NULL;
  }
  /* 去掉临时"不在任务栏出按钮"的状态，这样以后正常显示时任务栏还是会出按钮 */
  if (g_sdlWnd != NULL) StWinSetInTaskbar(g_sdlWnd, 1);
}

static void FixWindowFrame(void) {
  if (!g_sdlWnd) return;
  /* 这是个状态窗：不该能最大化、也不能拖边框改大小（最小化按钮留着） */
  StWinSetFramePlain(g_sdlWnd);
  /* 标题栏/任务栏图标（exe 里没有图标资源，用系统图标）。
     设图标在接缝里：Windows 实现发的是 WM_SETICON，POSIX 实现能力位 0 直接空返。 */
  if (g_appIcon != NULL) StWinSetIcon(g_sdlWnd, g_appIcon);
}

static void PlaceStatusWindow(void) {
  StWinRect rc, wa;
  if (!g_sdlWnd) return;
  if (!StWinGetRect(g_sdlWnd, &rc)) return;
  if (!StWinWorkArea(g_sdlWnd, &wa)) return;
  StWinSetPos(g_sdlWnd, wa.x + wa.w - rc.w - 24, wa.y + wa.h - rc.h - 12, 0);
}

/* 把窗口强行拉到前台并拿到键盘焦点。"前台锁定"那套（AttachThreadInput 到当前前台
   线程再抢）在接缝里：见 src/platform/win32/window_win32.c 的 StWinRaise。 */
static void ForceForeground(void) {
  if (!g_sdlWnd) return;
  StWinRaise(g_sdlWnd);
  StWinFocus(g_sdlWnd);
}

static void EnterFullscreen(void) {
  native_window_t* nw = TheNativeWindow();
  StWinRect vs;
  if (!g_sdlWnd) return;
  /* 窗口可能被「显示桌面」/显示模式切换弄成最小化，最小化状态下改位置不会把它显示
     出来（锁屏就白锁了），必须先还原。 */
  if (StWinIsMinimized(g_sdlWnd)) StWinRestore(g_sdlWnd);
  StWinGetRect(g_sdlWnd, &g_savedRect);
  if (nw) native_window_show_border(nw, FALSE);
  if (!StWinVirtualScreen(&vs)) return;
  StWinCoverScreen(g_sdlWnd, &vs);
  ForceForeground();
  /* 光标限制：不让用户把鼠标挪到锁屏外面去点别的东西。
     这是有平台差异的能力（Wayland 客户端做不到），所以走接缝并允许失败。 */
  if (!StWinClipRect(&vs))
    LogEventW(L"光标限制不可用（锁屏期间可能能把鼠标挪出去）");
  g_fullscreen = 1;
}

static void ExitFullscreen(void) {
  native_window_t* nw = TheNativeWindow();
  if (!g_sdlWnd) return;
  if (StWinIsMinimized(g_sdlWnd)) StWinRestore(g_sdlWnd);
  if (nw) native_window_show_border(nw, TRUE);
  StWinReleaseScreen(g_sdlWnd, &g_savedRect);
  FixWindowFrame();
  PlaceStatusWindow();
  g_fullscreen = 0;
}

/* ---------------- 托盘 ----------------
   接口语义见 src/platform/window.h；Shell_NotifyIcon 那一套在 shell_win32.c。
   本平台不支持时 StTrayCreate 返回 NULL，下面几个函数全都安静空转，
   原因在启动与创建失败时各写过一次日志（不让每 5 秒刷一行）。 */
static void TrayAdd(void) {
  WCHAR tip[128];
  char  tipu[256];
  if (g_tray || !g_aux) return;
  if (!g_cfg.show_tray_icon) return;
  StringCchCopyW(tip, ARRAYSIZE(tip), L"屏幕使用时间管理");
  WToUtf8(tip, tipu, (int)sizeof(tipu));
  g_tray = StTrayCreate(g_aux, tipu, g_appIcon);
  if (g_tray == NULL) LogEventW(L"托盘图标创建失败（系统拒给 / 托盘已满 / 探索者未运行）");
}

static void TrayRemove(void) {
  if (!g_tray) return;
  StTrayDestroy(g_tray);
  g_tray = NULL;
}

static void TrayUpdateTip(void) {
  LONGLONG remain;
  WCHAR tip[128];
  char  tipu[256];
  if (!g_tray) return;
  remain = g_sessionLenMs - g_usageMs;
  if (remain < 0) remain = 0;
  if (g_locked) {
    StringCchCopyW(tip, ARRAYSIZE(tip), L"屏幕使用时间管理（锁屏休息中）");
  } else {
    LONGLONG rs = remain / 1000;
    StringCchPrintfW(tip, ARRAYSIZE(tip),
                     L"屏幕使用时间管理　剩余 %02lld:%02lld", (rs / 60) % 100, rs % 60);
  }
  WToUtf8(tip, tipu, (int)sizeof(tipu));
  StTraySetTip(g_tray, tipu);
}

static void TrayBalloon(const WCHAR* text) {
  char tu[256], uu[1024];
  if (!g_tray) return;
  WToUtf8(L"屏幕使用时间管理", tu, (int)sizeof(tu));
  WToUtf8(text, uu, (int)sizeof(uu));
  StTrayNotify(g_tray, tu, uu);
}

static void ShowTrayMenu(void) {
  StMenu m;
  POINT pt;
  int id;
  if (!g_aux) return;
  if (!StWinHasFeature(ST_WIN_FEAT_MENU)) return;   /* Linux 下菜单长在托盘里，见 P6 */
  m = StMenuCreate();
  if (!m) return;
  StMenuAddItem(m, MENU_SHOW,   "显示窗口");
  StMenuAddSeparator(m);
  StMenuAddItem(m, MENU_REST,   "立即休息");
  StMenuAddItem(m, MENU_RELOAD, "重载配置");
  StMenuAddItem(m, MENU_PARENT, "家长设置（需密码）");
  GetCursorPos(&pt);          /* 光标位置要等 P6（输入那一层）一起收进接缝 */
  /* 菜单是阻塞的，直接返回选中的项 —— 所以上面那个 WM_COMMAND 派发器可以消失了 */
  id = StMenuTrack(m, pt.x, pt.y, g_aux);
  StMenuDestroy(m);
  switch (id) {
    case MENU_SHOW:   ShowFromTray(); break;
    case MENU_REST:   DoRest(); break;
    case MENU_RELOAD: DoReload(); break;
    case MENU_PARENT: DoParent(); break;
    default: break;                        /* -1/0 = 没选或关掉 */
  }
}

/* 点标题栏的“×” = 隐藏到托盘，不是退出。
   这一条是**跳平台的**：SDL 把窗口管理器的"请关这个窗口"翻成 SDL_QUIT，
   AWTK 主循环遇到 SDL_QUIT 会先派发 EVT_REQUEST_QUIT_APP（main_loop_sdl.c：
   只有 widget_dispatch 返回 RET_OK 才 main_loop_quit），监听者返回 RET_STOP 就拦下。
   Windows 上还有子类化那一道（SdlProc 抓 WM_CLOSE / SC_CLOSE），两条都指向
   HideToTray，不冲突；Linux/macOS 下则只靠这一条。 */
static ret_t OnQuitRequest(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  if (!g_locked) HideToTray(1);
  return RET_STOP;
}

static void HideToTray(int balloon) {
  if (g_locked || !g_sdlWnd) return;
  TrayAdd();
  StWinShow(g_sdlWnd, 0);
  g_hidden = 1;
  TrayUpdateTip();
  LogEventW(L"窗口已隐藏到托盘（计时与锁屏继续运行）");
  if (balloon)
    TrayBalloon(L"窗口已隐藏，计时与锁屏继续运行。\n双击右下角图标可重新显示窗口。");
}

static void ShowFromTray(void) {
  if (g_locked || !g_sdlWnd) return;
  StWinRestore(g_sdlWnd);
  StWinShow(g_sdlWnd, 1);
  StWinRaise(g_sdlWnd);
  g_hidden = 0;
  TrayRemove();
  /* 在设置界面里被隐藏的话，恢复时要连窗口尺寸一起还原成状态窗口大小 */
  if (g_page == PAGE_SETTINGS || g_page == PAGE_ADVANCED) {
    SaveDraftIfDirty();
    SetCancelArmed(0);
    LeaveSettings();
  } else {
    if (g_page != PAGE_STATUS) SwitchPage(PAGE_STATUS);
    PlaceStatusWindow();
    RefreshStatus();
  }
  /* 窗口是"从未显示过"的状态，显示后强制整窗重绘一次，避免第一帧是空白 */
  if (g_win) widget_invalidate_force(g_win, NULL);
  LogEventW(L"窗口已显示");
}

/* ---------------- AWTK 控件构建 ----------------
   每个控件都按 DESIGN.md 里的组件语法上样式（theme.h/theme.c）：
   唯一的强调色是 Action Blue，胶囊给主动作，次级动作 pearl 胶囊，
   弱动作用文字链接；不加阴影、不加渐变（Do's and Don'ts）。 */
static widget_t* MakeLabel(widget_t* parent, int x, int y, int w, int h, int size, uint32_t fg) {
  widget_t* lab = label_create(parent, x, y, w, h);
  StLabel(lab, size, fg);
  widget_set_style_int(lab, "text_align_h", ALIGN_H_LEFT);
  widget_set_style_int(lab, "text_align_v", ALIGN_V_MIDDLE);
  return lab;
}

static widget_t* MakeCenterLabel(widget_t* parent, int x, int y, int w, int h, int size, uint32_t fg) {
  widget_t* lab = MakeLabel(parent, x, y, w, h, size, fg);
  widget_set_style_int(lab, "text_align_h", ALIGN_H_CENTER);
  return lab;
}

/* 统一的按钮工厂：kind 决定用哪一条 DESIGN.md 组件语法，onDark 决定表面 */
static widget_t* MakeBtn(widget_t* parent, int x, int y, int w, int h, const WCHAR* text,
                         StBtnKind kind, int onDark, int font) {
  widget_t* btn = button_create(parent, x, y, w, h);
  SetTextW(btn, text);
  widget_set_style_int(btn, "font_size", font);
  /* AWTK 里 focusable 默认是 FALSE（只有 XML 里写了 focusable="true" 才真），
     不设的话 Tab 走不到、focused 样式态也不会生效（焦点环根本画不出来）。 */
  widget_set_focusable(btn, TRUE);
  StButton(btn, kind, onDark);
  return btn;
}

/* 普通文本输入框（不用密码掩码） */
static widget_t* MakeTextEdit(widget_t* parent, int x, int y, int w, int h, int size,
                              int maxLen, int onDark) {
  widget_t* ed = edit_create(parent, x, y, w, h);
  edit_set_text_limit(ed, 0, (uint32_t)maxLen);
  edit_set_open_im_when_focused(ed, TRUE);
  edit_set_select_none_when_focused(ed, TRUE);
  widget_set_style_int(ed, "font_size", size);
  widget_set_focusable(ed, TRUE);
  StEdit(ed, onDark);
  return ed;
}

static widget_t* MakeEdit(widget_t* parent, int x, int y, int w, int h, int size, int onDark) {
  widget_t* ed = edit_create(parent, x, y, w, h);
  /* 注意顺序：edit_set_text_limit 会把 input_type 重置成 INPUT_TEXT；
     edit_on_paint_self 每帧又会把密码掩码清掉，除非 input_type 是 INPUT_PASSWORD。
     所以密码相关设置必须放在最后。 */
  edit_set_text_limit(ed, 0, 64);
  /* 必须为 TRUE：AWTK 只在获得焦点时（open_im_when_focused）或用户点过编辑框时
     才把编辑框登记为输入法目标（input_method_request）；没登记的话
     SDL 的文字输入（WM_CHAR -> SDL_TEXTINPUT）会被 input_method_dispatch_to_widget
     直接丢掉，只有回车之类的按键事件能到达。
     桌面版 SDL 输入法不会弹软键盘，只是调 SDL_StartTextInput。 */
  edit_set_open_im_when_focused(ed, TRUE);
  edit_set_select_none_when_focused(ed, TRUE);
  widget_set_style_int(ed, "font_size", size);
  widget_set_focusable(ed, TRUE);
  StEdit(ed, onDark);
  edit_set_input_type(ed, INPUT_PASSWORD);
  edit_set_password_visible(ed, FALSE);
  return ed;
}

/* 让编辑框拿到键盘焦点，并确保它是 SDL 文字输入的目标 */
static void FocusEdit(widget_t* ed) {
  if (ed == NULL) return;
  widget_set_focused(ed, TRUE);
  input_method_request(input_method(), ed);
}

static widget_t* MakePage(int w, int h, uint32_t surface, int baseFontSize) {
  widget_t* p = view_create(WIDGET(g_win), 0, 0, w, h);
  StPage(p, surface);
  widget_set_style_int(p, "font_size", baseFontSize);
  widget_set_visible(p, FALSE);
  widget_set_sensitive(p, FALSE);
  return p;
}

static void StatusApplySurface(int dark);

static void BuildStatusPage(void) {
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.canvas, T_CAPTION);
  g_pages[PAGE_STATUS] = p;

  /* 字号全部落在 {typography.*} 档上：小标签 12 / 显示级 40 / 正文 14 */
  g_lblHead = MakeLabel(p, MARGIN, 12, STATUS_W - 2 * MARGIN, 20, T_FINE, PAL.ink48);
  g_lblBig  = MakeLabel(p, MARGIN, 34, STATUS_W - 2 * MARGIN, 48, T_DISP_LG, PAL.ink);

  /* 会话进度条：两个 view 叠出来（不依赖样式表里的 progress_bar）。
     轨道 {colors.divider-soft}，填充用 {colors.ink} —— Action Blue 只用在
     可点的控件上（"Don't introduce a second accent color"）。 */
  g_barBg = view_create(p, MARGIN, 92, STATUS_W - 2 * MARGIN, 6);
  StPage(g_barBg, PAL.dividerSoft);
  StRadius(g_barBg, 3);
  g_barFg = view_create(WIDGET(g_barBg), 0, 0, STATUS_W - 2 * MARGIN, 6);
  StPage(g_barFg, PAL.ink);
  StRadius(g_barFg, 3);

  g_lblL1   = MakeLabel(p, MARGIN, 106, STATUS_W - 2 * MARGIN, 20, T_CAPTION, PAL.ink80);
  g_lblL2   = MakeLabel(p, MARGIN, 126, STATUS_W - 2 * MARGIN, 20, T_CAPTION, PAL.ink80);

  g_btnRest   = MakeBtn(p, 14,  STATUS_H - MARGIN - BTN_H, BTN_W, BTN_H, L"立即休息",
                        BTN_PEARL_CAPSULE, 0, T_BODY);
  g_btnReload = MakeBtn(p, 128, STATUS_H - MARGIN - BTN_H, BTN_W, BTN_H, L"重载配置",
                        BTN_TEXT_LINK, 0, T_BODY);
  g_btnParent = MakeBtn(p, 242, STATUS_H - MARGIN - BTN_H, BTN_W, BTN_H, L"家长设置",
                        BTN_PRIMARY_PILL, 0, T_BODY);

  widget_on(g_btnRest,   EVT_CLICK, OnRestClick,   NULL);
  widget_on(g_btnReload, EVT_CLICK, OnReloadClick, NULL);
  widget_on(g_btnParent, EVT_CLICK, OnParentClick, NULL);
}

/* 状态页有两套表面：平时是白卡 {colors.canvas}，快到点时整页换成深色块
   {colors.surface-tile-1}。DESIGN.md 强调用"换表面"做强调，而不是加红加框。 */
static void StatusApplySurface(int dark) {
  if (g_pages[PAGE_STATUS] == NULL) return;
  g_statusDark = dark;
  StPage(g_pages[PAGE_STATUS], dark ? PAL.tile1 : PAL.canvas);
  StLabel(g_lblHead, T_FINE,      dark ? PAL.bodyMuted : PAL.ink48);
  StLabel(g_lblBig,  T_DISP_LG,   dark ? PAL.onDark    : PAL.ink);
  StLabel(g_lblL1,   T_CAPTION,   dark ? PAL.bodyMuted : PAL.ink80);
  StLabel(g_lblL2,   T_CAPTION,   dark ? PAL.bodyMuted : PAL.ink80);
  StPage(g_barBg, dark ? PAL.hairlineDark : PAL.dividerSoft);
  StButton(g_btnRest,   BTN_PEARL_CAPSULE, dark);
  StButton(g_btnReload, BTN_TEXT_LINK,     dark);
  StButton(g_btnParent, BTN_PRIMARY_PILL,  dark);
}

static void BuildParentPage(void) {
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.canvas, T_CAPTION);
  g_pages[PAGE_PARENT] = p;

  g_pvTitle = MakeLabel(p, MARGIN, 24, STATUS_W - 2 * MARGIN, 28, T_TAGLINE, PAL.ink);
  SetTextW(g_pvTitle, L"家长设置");

  g_pText = MakeLabel(p, MARGIN, 58, STATUS_W - 2 * MARGIN, 22, T_CAPTION, PAL.ink80);
  SetTextW(g_pText, L"打开配置文件与日志需要家长密码。");

  g_pLabel = MakeLabel(p, MARGIN, 88, STATUS_W - 2 * MARGIN, 18, T_CAPTION, PAL.ink80);
  SetTextW(g_pLabel, L"家长密码");

  /* {component.search-input}：整宽胶囊输入框 */
  g_pEdit = MakeEdit(p, MARGIN, 108, STATUS_W - 2 * MARGIN, 40, T_BODY, 0);
  widget_on(g_pEdit, EVT_KEY_DOWN, OnEditKey, NULL);
  /* 点页面空白处也要把焦点拉回密码框（AWTK 会因点到非焦点控件而清掉焦点）。
     注意必须挂在 POINTER_UP 上，不能挂 POINTER_DOWN：AWTK 的 button 在 EVT_BLUR 里会把
     pressed 清掉，DOWN 阶段抢焦点等于把这一次点击作废（UP 时 pressed=0 -> 不发 CLICK），
     现象就是"确定/解锁按钮点了没反应"。挂在 UP 上时按钮的 CLICK 已经派发完了。 */
  widget_on(p, EVT_POINTER_UP, OnPagePointerDown, g_pEdit);

  /* 错误只用文字色，不做底色（EXT 令牌，DESIGN.md 里错误态是 Known Gap） */
  g_pErr = MakeLabel(p, MARGIN, 154, STATUS_W - 2 * MARGIN, 20, T_CAPTION, PAL.errorOnLight);

  {
    int by  = STATUS_H - MARGIN - BTN_H;
    int ccx = STATUS_W - MARGIN - BTN_W;
    int okx = ccx - GAP - BTN_W;
    g_pOk     = MakeBtn(p, okx, by, BTN_W, BTN_H, L"确定", BTN_PRIMARY_PILL, 0, T_BODY);
    g_pCancel = MakeBtn(p, ccx, by, BTN_W, BTN_H, L"取消", BTN_PEARL_CAPSULE, 0, T_BODY);
  }
  widget_on(g_pOk,     EVT_CLICK, OnParentOk,     NULL);
  widget_on(g_pCancel, EVT_CLICK, OnParentCancel, NULL);
#ifdef ST_CLICKDEBUG
  widget_on(g_pOk,     EVT_POINTER_DOWN,       DbgPointer, (void*)(INT_PTR)0);
  widget_on(g_pOk,     EVT_POINTER_UP,         DbgPointer, (void*)(INT_PTR)1);
  widget_on(g_pOk,     EVT_POINTER_DOWN_ABORT, DbgPointer, (void*)(INT_PTR)3);
  widget_on(g_pCancel, EVT_POINTER_DOWN,       DbgPointer, (void*)(INT_PTR)2);
#endif
}

static void BuildLockPage(void) {
  /* 锁屏是"真正的黑"：{colors.surface-black}，全屏唯一主动作是蓝胶囊
     （DESIGN.md：button-primary 在深色表面上照用 Action Blue） */
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.black, T_BODY);
  g_pages[PAGE_LOCK] = p;

  g_lTitle  = MakeCenterLabel(p, 0, 0, 10, 10, T_DISP_LG,    PAL.onDark);
  SetTextW(g_lTitle, L"强制休息中");
  g_lUsed   = MakeCenterLabel(p, 0, 0, 10, 10, T_BODY,       PAL.bodyMuted);
  g_lReason = MakeCenterLabel(p, 0, 0, 10, 10, T_LEAD,       PAL.onDark);
  g_lCount  = MakeCenterLabel(p, 0, 0, 10, 10, T_LOCK_COUNT, PAL.onDark);
  g_lHint   = MakeCenterLabel(p, 0, 0, 10, 10, T_BODY,       PAL.bodyMuted);
  g_lFoot   = MakeCenterLabel(p, 0, 0, 10, 10, T_FINE,       PAL.bodyMuted);
  SetTextW(g_lFoot, L"");

  g_lEdit = MakeEdit(p, 0, 0, 10, 10, T_BODY, 1);

  g_lBtn = MakeBtn(p, 0, 0, 10, 10, L"解锁", BTN_PRIMARY_PILL, 1, T_BODY);

  widget_on(g_lEdit, EVT_KEY_DOWN, OnEditKey, NULL);
  widget_on(g_lBtn,  EVT_CLICK,    OnUnlockClick, NULL);
  /* 锁屏时点任何地方都保持密码框焦点，否则用户点一下屏幕就再也输不进密码。
     同样必须挂 POINTER_UP（原因见家长设置页那段注释）。 */
  widget_on(p, EVT_POINTER_UP, OnPagePointerDown, g_lEdit);
}

/* ---------------- 设置页（AWTK 表单） ---------------- */
static void RefreshSettings(void);
static void RefreshAdvanced(void);
static void ApplyLayoutSettings(int W, int H);
static void ApplyLayoutAdvanced(int W, int H);
static ret_t OnNumMinus(void* ctx, event_t* e);
static ret_t OnNumPlus(void* ctx, event_t* e);
static ret_t OnBoolToggle(void* ctx, event_t* e);
static ret_t OnSettingsSave(void* ctx, event_t* e);
static ret_t OnSettingsCancel(void* ctx, event_t* e);
static ret_t OnSettingsDefault(void* ctx, event_t* e);
static ret_t OnSettingsAdvanced(void* ctx, event_t* e);
static ret_t OnAdvancedBack(void* ctx, event_t* e);
static ret_t OnAdvancedSave(void* ctx, event_t* e);
static ret_t OnPresetsOpenClick(void* ctx, event_t* e);
static ret_t OnModelsListClick(void* ctx, event_t* e);
static ret_t OnOpenDataDir(void* ctx, event_t* e);

static int RowIndex(void* ctx) { return (int)(size_t)ctx; }

/* 这三个消息行都是 T_FINE，字号写死而不是从样式里读（AWTK 没有现成的 getter） */
static void SetMsgColor(widget_t* lab, const WCHAR* text, uint32_t color) {
  if (lab == NULL) return;
  SetTextW(lab, text ? text : L"");
  StLabel(lab, T_FINE, color);
}

static void SetMsg(widget_t* lab, const WCHAR* text) {
  SetMsgColor(lab, text, PAL.ink80);
}

/* 错误单独一个颜色：走查里「失败要有明确回执」这条。浅色面用 errorOnLight（#d70015），
   白底 #ff3b30 只有 3.55:1，不达 WCAG AA。 */
static void SetMsgErr(widget_t* lab, const WCHAR* text) {
  SetMsgColor(lab, text, PAL.errorOnLight);
}

/* 建一个「标签 + [−] 数值 [+]」或「标签 + 开关」行 */
/* 改完尺寸后要把圆角重新按高度算一遍（胶囊、圆形 −/+） */
static void RPill(widget_t* w) {
  if (w != NULL) StPill(w);
}

static void RChip(widget_t* w) {
  if (w == NULL) return;
  StRadius(w, (R_SM < w->h / 2) ? R_SM : w->h / 2);
}

static void BuildSettingsPage(void) {
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.parchment, T_CAPTION);
  int i;
  g_pages[PAGE_SETTINGS] = p;

  g_sTitle = MakeLabel(p, ST_COL0, 24, ST_W - 2 * ST_COL0, 28, T_TAGLINE, PAL.ink);
  SetTextW(g_sTitle, L"家长设置");
  g_sHint = MakeLabel(p, ST_COL0, 56, ST_W - 2 * ST_COL0, 18, T_FINE, PAL.ink48);
  StringCchPrintfW(g_sHintText, 256,
                   L"配置以加密形式保存在 config.dat（界面版本 %s）；"
                   L"点「保存」立即生效，限时/休息改动会开始新的计时会话", ST_VERSION);
  SetTextW(g_sHint, g_sHintText);

  /* 两列白卡 = {component.store-utility-card}：{colors.canvas} 底 +
     1px {colors.hairline} 描边 + {rounded.lg}，不加阴影 */
  g_sCardL = view_create(p, ST_COL0, ST_CARD_Y, ST_COL_W, ST_CARD_H);
  StCard(g_sCardL, 0);
  g_sCardR = view_create(p, ST_COL1, ST_CARD_Y, ST_COL_W, ST_CARD_H);
  StCard(g_sCardR, 0);

  /* 底部操作条用 1px 分隔线划开（{colors.hairline}） */
  g_sRule = view_create(p, ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  StHairline(g_sRule, 0);

  g_sMsg = MakeLabel(p, ST_COL0, 370, ST_W - 2 * ST_COL0, 18, T_FINE, PAL.ink80);

  for (i = 0; i < ST_ROW_N; i++) {
    g_rowLabel[i] = MakeLabel(p, 0, 0, 10, 10, T_CAPTION, PAL.ink);
    SetTextW(g_rowLabel[i], kRows[i].label);
    if (kRows[i].kind == ROW_NUM) {
      g_rowMinus[i] = MakeBtn(p, 0, 0, ST_STEP_W, ST_STEP_W, L"-", BTN_STEP_CHIP, 0, T_BODY);
      g_rowVal[i]   = MakeCenterLabel(p, 0, 0, 10, 10, T_BODY, PAL.ink);
      g_rowPlus[i]  = MakeBtn(p, 0, 0, ST_STEP_W, ST_STEP_W, L"+", BTN_STEP_CHIP, 0, T_BODY);
      widget_on(g_rowMinus[i], EVT_CLICK, OnNumMinus, (void*)(size_t)i);
      widget_on(g_rowPlus[i],  EVT_CLICK, OnNumPlus,  (void*)(size_t)i);
    } else {
      /* 开关就是选项胶囊：选中时描边升级成 2px Focus Blue
         （{component.configurator-option-chip-selected}） */
      g_rowBtn[i] = MakeBtn(p, 0, 0, 72, 30, L"开", BTN_CHIP, 0, T_CAPTION);
      widget_on(g_rowBtn[i], EVT_CLICK, OnBoolToggle, (void*)(size_t)i);
    }
  }

  /* 底部：弱动作做文字链接靠左，主动作（蓝胶囊）靠右 */
  g_sBtnAdv     = MakeBtn(p, 0, 0, 100, BTN_H, L"识别与密码", BTN_TEXT_LINK, 0, T_CAPTION);
  g_sBtnDefault = MakeBtn(p, 0, 0, 90, BTN_H, L"恢复默认", BTN_TEXT_LINK, 0, T_CAPTION);
  g_sBtnCancel  = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"取消", BTN_PEARL_CAPSULE, 0, T_CAPTION);
  g_sBtnSave    = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"保存", BTN_PRIMARY_PILL, 0, T_BODY);
  widget_on(g_sBtnAdv,     EVT_CLICK, OnSettingsAdvanced, NULL);
  widget_on(g_sBtnDefault, EVT_CLICK, OnSettingsDefault,  NULL);
  widget_on(g_sBtnCancel,  EVT_CLICK, OnSettingsCancel,   NULL);
  widget_on(g_sBtnSave,    EVT_CLICK, OnSettingsSave,     NULL);
}

static void BuildAdvancedPage(void) {
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.parchment, T_CAPTION);
  g_pages[PAGE_ADVANCED] = p;

  g_aTitle = MakeLabel(p, ST_COL0, 24, ST_W - 2 * ST_COL0, 28, T_TAGLINE, PAL.ink);
  SetTextW(g_aTitle, L"识别与密码");
  g_aHint = MakeLabel(p, ST_COL0, 56, ST_W - 2 * ST_COL0, 18, T_FINE, PAL.ink48);
  SetTextW(g_aHint, L"截图会送给下面这个模型识别；解锁密码只保存 PBKDF2 哈希，不保存明文");

  /* 卡一：接口地址 / 模型名称 / API 密钥（{component.search-input} 胶囊输入框） */
  g_aCard1 = view_create(p, ST_COL0, ST_CARD_Y, ST_W - 2 * ST_COL0, 186);
  StCard(g_aCard1, 0);

  g_aUrlLabel = MakeLabel(p, 0, 0, 10, 10, T_CAPTION, PAL.ink80);
  SetTextW(g_aUrlLabel, L"接口地址");
  g_aUrlEdit = MakeTextEdit(p, 0, 0, 10, 10, T_BODY, 250, 0);

  g_aModelLabel = MakeLabel(p, 0, 0, 10, 10, T_CAPTION, PAL.ink80);
  SetTextW(g_aModelLabel, L"模型名称");
  g_aModelEdit = MakeTextEdit(p, 0, 0, 10, 10, T_BODY, 120, 0);

  g_aKeyLabel = MakeLabel(p, 0, 0, 10, 10, T_CAPTION, PAL.ink80);
  SetTextW(g_aKeyLabel, L"API 密钥");
  g_aKeyEdit = MakeTextEdit(p, 0, 0, 10, 10, T_BODY, 120, 0);

  /* 卡二：改解锁密码 */
  g_aCard2 = view_create(p, ST_COL0, 280, ST_W - 2 * ST_COL0, 86);
  StCard(g_aCard2, 0);

  g_aPwNote = MakeLabel(p, 0, 0, 10, 10, T_FINE, PAL.ink48);
  SetTextW(g_aPwNote, L"修改解锁密码（留空表示不修改）");

  g_aPw1Label = MakeLabel(p, 0, 0, 10, 10, T_CAPTION, PAL.ink80);
  SetTextW(g_aPw1Label, L"新密码");
  g_aPw1Edit = MakeEdit(p, 0, 0, 10, 10, T_BODY, 0);

  g_aPw2Label = MakeLabel(p, 0, 0, 10, 10, T_CAPTION, PAL.ink80);
  SetTextW(g_aPw2Label, L"确认新密码");
  g_aPw2Edit = MakeEdit(p, 0, 0, 10, 10, T_BODY, 0);

  g_aDataLabel = MakeLabel(p, 0, 0, 10, 10, T_FINE, PAL.ink48);
  SetTextW(g_aDataLabel, g_logDir);

  g_aMsg = MakeLabel(p, ST_COL0, 372, ST_W - 2 * ST_COL0, 20, T_FINE, PAL.errorOnLight);

  g_aRule = view_create(p, ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  StHairline(g_aRule, 0);

  g_aBtnBack = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"返回", BTN_PEARL_CAPSULE, 0, T_CAPTION);
  g_aBtnData = MakeBtn(p, 0, 0, 110, BTN_H, L"打开日志目录", BTN_TEXT_LINK, 0, T_CAPTION);
  g_aBtnSave = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"保存", BTN_PRIMARY_PILL, 0, T_BODY);
  g_aBtnPresets = MakeBtn(p, 0, 0, 96, 40, L"常用接口", BTN_CHIP, 0, T_CAPTION);
  g_aBtnModels  = MakeBtn(p, 0, 0, 96, 40, L"获取模型", BTN_CHIP, 0, T_CAPTION);
  widget_on(g_aBtnPresets, EVT_CLICK, OnPresetsOpenClick, NULL);
  widget_on(g_aBtnModels,  EVT_CLICK, OnModelsListClick,  NULL);
  widget_on(g_aBtnBack, EVT_CLICK, OnAdvancedBack, NULL);
  widget_on(g_aBtnData, EVT_CLICK, OnOpenDataDir,  NULL);
  widget_on(g_aBtnSave, EVT_CLICK, OnAdvancedSave, NULL);
}

static void ApplyLayoutSettings(int W, int H) {
  int i;
  int saveX = ST_W - ST_COL0 - BTN_W;
  int ctlW  = ST_STEP_W * 2 + ST_NUM_W + 16;   /* 两个步进 chip + 数值 + 两段 8px 间距 */
  (void)W;
  (void)H;

  widget_move_resize(g_sTitle, ST_COL0, 24, ST_W - 2 * ST_COL0, 28);
  widget_move_resize(g_sHint,  ST_COL0, 56, ST_W - 2 * ST_COL0, 18);
  widget_move_resize(g_sMsg,   ST_COL0, 438, ST_W - 2 * ST_COL0, 18);
  widget_move_resize(g_sRule,  ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  widget_move_resize(g_sCardL, ST_COL0, ST_CARD_Y, ST_COL_W, ST_CARD_H);
  widget_move_resize(g_sCardR, ST_COL1, ST_CARD_Y, ST_COL_W, ST_CARD_H);

  for (i = 0; i < ST_ROW_N; i++) {
    int col = (i < 8) ? 0 : 1;
    int r   = (i < 8) ? i : (i - 8);
    int cx  = (col == 0) ? ST_COL0 : ST_COL1;
    int y   = ST_CARD_Y + SP_SM + r * ST_ROW_H;
    widget_move_resize(g_rowLabel[i], cx + SP_MD, y, ST_LABEL_W, 30);
    if (kRows[i].kind == ROW_NUM) {
      int mx = cx + ST_COL_W - SP_MD - ctlW;
      /* − [数值] + 之间留 8px：只有 4px 的话鼠标很容易点错隔壁 */
      widget_move_resize(g_rowMinus[i], mx, y + 3, ST_STEP_W, ST_STEP_W);
      widget_move_resize(g_rowVal[i],   mx + ST_STEP_W + SP_XS, y + 3, ST_NUM_W, 34);
      widget_move_resize(g_rowPlus[i],  mx + ST_STEP_W + SP_XS + ST_NUM_W + SP_XS, y + 3,
                         ST_STEP_W, ST_STEP_W);
      RChip(g_rowMinus[i]);
      RChip(g_rowPlus[i]);
    } else {
      widget_move_resize(g_rowBtn[i], cx + ST_COL_W - SP_MD - 76, y + 3, 76, 34);
      RPill(g_rowBtn[i]);
    }
  }

  widget_move_resize(g_sBtnAdv,     ST_COL0,       ST_BTN_Y, 100, BTN_H);
  widget_move_resize(g_sBtnDefault, ST_COL0 + 108, ST_BTN_Y, 90,  BTN_H);
  widget_move_resize(g_sBtnCancel,  saveX - GAP - BTN_W, ST_BTN_Y, BTN_W, BTN_H);
  widget_move_resize(g_sBtnSave,    saveX,         ST_BTN_Y, BTN_W, BTN_H);
  RPill(g_sBtnSave);
}

static void ApplyLayoutAdvanced(int W, int H) {
  int ix    = ST_COL0 + SP_MD;              /* 卡内左边距 */
  int iw    = ST_W - 2 * ST_COL0 - 2 * SP_MD; /* 卡内可用宽 */
  int chipW = 96;
  int fw    = iw - chipW - SP_XS;
  int colW  = (iw - SP_XS) / 2;
  int saveX = ST_W - ST_COL0 - BTN_W;
  (void)W;
  (void)H;

  widget_move_resize(g_aTitle, ST_COL0, 24, ST_W - 2 * ST_COL0, 28);
  widget_move_resize(g_aHint,  ST_COL0, 56, ST_W - 2 * ST_COL0, 18);
  widget_move_resize(g_aMsg,   ST_COL0, 424, ST_W - 2 * ST_COL0, 18);
  widget_move_resize(g_aRule,  ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  widget_move_resize(g_aCard1, ST_COL0, ST_CARD_Y, ST_W - 2 * ST_COL0, 214);
  widget_move_resize(g_aCard2, ST_COL0, 312, ST_W - 2 * ST_COL0, 100);

  /* 卡一：标签在上（16）+ 胶囊输入框在下（40），底部留 14 */
  widget_move_resize(g_aUrlLabel, ix, 96, iw, 16);
  widget_move_resize(g_aUrlEdit,  ix, 114, fw, 40);
  widget_move_resize(g_aBtnPresets, ix + iw - chipW, 114, chipW, 40);
  widget_move_resize(g_aModelLabel, ix, 162, iw, 16);
  widget_move_resize(g_aModelEdit,  ix, 180, fw, 40);
  widget_move_resize(g_aBtnModels,  ix + iw - chipW, 180, chipW, 40);
  widget_move_resize(g_aKeyLabel, ix, 228, iw, 16);
  widget_move_resize(g_aKeyEdit,  ix, 246, iw, 40);

  /* 卡二：两个密码框并排（标签 16 + 输入框 40，不叠在一起） */
  widget_move_resize(g_aPwNote,  ix, 324, iw, 14);
  widget_move_resize(g_aPw1Label, ix, 344, colW, 16);
  widget_move_resize(g_aPw1Edit,  ix, 360, colW, 40);
  widget_move_resize(g_aPw2Label, ix + colW + SP_XS, 344, colW, 16);
  widget_move_resize(g_aPw2Edit,  ix + colW + SP_XS, 360, colW, 40);

  widget_move_resize(g_aBtnData, ST_COL0, ST_BTN_Y, 110, BTN_H);
  widget_move_resize(g_aDataLabel, ST_COL0 + 122, ST_BTN_Y + 11, 280, 18);
  widget_move_resize(g_aBtnBack, saveX - GAP - BTN_W, ST_BTN_Y, BTN_W, BTN_H);
  widget_move_resize(g_aBtnSave, saveX, ST_BTN_Y, BTN_W, BTN_H);

  RPill(g_aUrlEdit);
  RPill(g_aModelEdit);
  RPill(g_aKeyEdit);
  RPill(g_aPw1Edit);
  RPill(g_aPw2Edit);
  RPill(g_aBtnPresets);
  RPill(g_aBtnModels);
  RPill(g_aBtnSave);
  RPill(g_aBtnBack);
}

/* ============ 常用接口（PAGE_PRESETS）/ 模型列表（PAGE_MODELS） ============ */

#define LIST_BTN_MAX 16

static widget_t *g_pTitle, *g_pMsg, *g_pBack, *g_pRule;
static widget_t *g_pBtn[LIST_BTN_MAX];
static widget_t *g_mTitle, *g_mMsg, *g_mBack, *g_mFetch, *g_mRule, *g_mEmpty;
static widget_t *g_mBtn[LIST_BTN_MAX];
static WCHAR     g_modelIds[LIST_BTN_MAX][128];
static int       g_modelCount = 0;
static volatile LONG g_modelsState = 0;    /* 0 空闲 / 1 拉取中 / 2 完成 */
static WCHAR     g_modelsWhy[256];

static void ModelsApplyList(void) {
  int i;
  for (i = 0; i < LIST_BTN_MAX; i++) {
    if (g_mBtn[i] == NULL) continue;
    if (i < g_modelCount) {
      SetTextW(g_mBtn[i], g_modelIds[i]);
      widget_set_visible(g_mBtn[i], TRUE);
    } else {
      widget_set_visible(g_mBtn[i], FALSE);
    }
  }
  /* 空列表时给一句说明，不要让整页空着（DESIGN.md：留白也要有意图） */
  if (g_mEmpty != NULL) {
    widget_set_visible(g_mEmpty, g_modelCount == 0 ? TRUE : FALSE);
    widget_set_sensitive(g_mEmpty, g_modelCount == 0 ? TRUE : FALSE);
  }
}

static int ModelsThread(void *arg) {
  Config tmp = g_edit;
  int n = 0;
  (void)arg;
  ModelsFetch(&tmp, g_modelIds, LIST_BTN_MAX, &n, g_modelsWhy, 256);
  g_modelCount = n;
  InterlockedExchange(&g_modelsState, 2);
  return 0;
}

/* 拉列表的线程句柆：不等它（界面靠 g_modelsState 回来），
 * 但它结束后要把句柆收回，否则每点一次"获取列表"就漏一个。 */
static StThread g_modelsThread = NULL;

static void ModelsStartFetch(void) {
  if (InterlockedCompareExchange(&g_modelsState, 1, 1) == 1) return;   /* 已经在拉 */
  g_modelCount = 0;
  g_modelsWhy[0] = 0;
  InterlockedExchange(&g_modelsState, 1);
  SetMsg(g_mMsg, L"正在从接口获取模型列表…");
  /* 拉列表要等网络，可能好几秒：期间按钮置灰并写出在干什么，免得用户反复点 */
  if (g_mFetch) {
    /* 置灰要同时改 enable：AWTK 的 disable 样式态只看 enable（不看 sensitive），
       只设 sensitive 的话按钮还是蓝的，用户看不出它现在点不了。 */
    widget_set_sensitive(g_mFetch, FALSE);
    widget_set_enable(g_mFetch, FALSE);
    SetTextW(g_mFetch, L"正在获取…");
  }
  ModelsApplyList();
  g_modelsThread = StThreadStart(ModelsThread, NULL);
}

/* 每 250ms 由 OnTimer 调：拉取完成后刷新列表 */
static void ModelsTick(void) {
  if (InterlockedCompareExchange(&g_modelsState, 2, 2) != 2) return;
  if (g_modelsThread) { StThreadJoin(g_modelsThread, 0); g_modelsThread = NULL; }
  if (g_mMsg == NULL) return;
  InterlockedExchange(&g_modelsState, 0);      /* 只应用一次 */
  ModelsApplyList();
  if (g_modelCount > 0) {
    WCHAR b[128];
    StringCchPrintfW(b, 128, L"共 %d 个模型，点一个填回上一页", g_modelCount);
    SetMsg(g_mMsg, b);
  } else {
    WCHAR b[320];
    StringCchPrintfW(b, 320, L"获取失败：%s", g_modelsWhy[0] ? g_modelsWhy : L"未知原因");
    SetMsgErr(g_mMsg, b);
  }
  /* 不论现在还在不在这个页，按钮都要恢复可点 */
  if (g_mFetch) {
    widget_set_sensitive(g_mFetch, TRUE);
    widget_set_enable(g_mFetch, TRUE);
    SetTextW(g_mFetch, L"获取列表");
  }
}

static ret_t OnPresetsBack(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  SwitchPage(PAGE_ADVANCED);
  return RET_OK;
}

static ret_t OnModelsBack(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  SwitchPage(PAGE_ADVANCED);
  return RET_OK;
}

static ret_t OnPresetClick(void* ctx, event_t* e) {
  int i = (int)(INT_PTR)ctx;
  const ApiPreset* p = ApiPresetAt(i);
  (void)e;
  if (p == NULL) return RET_OK;
  SetTextW(g_aUrlEdit, p->url);
  if (p->model[0]) SetTextW(g_aModelEdit, p->model);
  SetTextW(g_aMsg, L"已填入常用接口，改完点「保存」才生效");
  SwitchPage(PAGE_ADVANCED);
  return RET_OK;
}

static ret_t OnModelClick(void* ctx, event_t* e) {
  int i = (int)(INT_PTR)ctx;
  (void)e;
  if (i < 0 || i >= g_modelCount) return RET_OK;
  SetTextW(g_aModelEdit, g_modelIds[i]);
  SetTextW(g_aMsg, L"已选择模型，点「保存」生效");
  SwitchPage(PAGE_ADVANCED);
  return RET_OK;
}

static ret_t OnModelsFetchClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  ModelsStartFetch();
  return RET_OK;
}

static ret_t OnPresetsOpenClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  SwitchPage(PAGE_PRESETS);
  return RET_OK;
}

static ret_t OnModelsListClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  SwitchPage(PAGE_MODELS);
  ModelsStartFetch();
  return RET_OK;
}

static void BuildPresetsPage(void) {
  int i;
  int n = ApiPresetCount();
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.parchment, T_CAPTION);
  g_pages[PAGE_PRESETS] = p;

  g_pTitle = MakeLabel(p, ST_COL0, 24, ST_W - 2 * ST_COL0, 28, T_TAGLINE, PAL.ink);
  SetTextW(g_pTitle, L"常用接口（点一下填入）");
  g_pMsg = MakeLabel(p, ST_COL0, 56, ST_W - 2 * ST_COL0, 18, T_FINE, PAL.ink48);
  SetTextW(g_pMsg, L"选完回到上一页点「保存」才生效；要别的地址就在接口地址里直接手写");

  g_pRule = view_create(p, ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  StHairline(g_pRule, 0);

  /* 每个预置就是一个选项胶囊（{component.configurator-option-chip}） */
  for (i = 0; i < n && i < LIST_BTN_MAX; i++) {
    g_pBtn[i] = MakeBtn(p, 0, 0, 10, 34, ApiPresetAt(i)->name, BTN_CHIP, 0, T_CAPTION);
    widget_on(g_pBtn[i], EVT_CLICK, OnPresetClick, (void*)(INT_PTR)i);
  }
  g_pBack = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"返回", BTN_PEARL_CAPSULE, 0, T_CAPTION);
  widget_on(g_pBack, EVT_CLICK, OnPresetsBack, NULL);
}

static void ApplyLayoutPresets(int W, int H) {
  int i, n = ApiPresetCount();
  int cols = (n > 8) ? 2 : 1;
  int gap = SP_XS;
  int rows = (n + cols - 1) / cols;
  int bw = (ST_W - 2 * ST_COL0 - (cols - 1) * gap) / cols;
  int area = ST_BAR_Y - 20 - 88;         /* 88 .. 440 */
  int by = 88;
  int bh = 36;
  (void)W;
  (void)H;

  if (rows > 0) {
    bh = (area - (rows - 1) * gap) / rows;
    if (bh > 40) bh = 40;
    if (bh < 34) bh = 34;
  }

  if (g_pTitle) widget_move_resize(g_pTitle, ST_COL0, 24, ST_W - 2 * ST_COL0, 28);
  if (g_pMsg)   widget_move_resize(g_pMsg,   ST_COL0, 56, ST_W - 2 * ST_COL0, 18);
  if (g_pRule)  widget_move_resize(g_pRule,  ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  for (i = 0; i < n && i < LIST_BTN_MAX; i++) {
    int r = i / cols, c = i % cols;
    if (g_pBtn[i]) {
      widget_move_resize(g_pBtn[i], ST_COL0 + c * (bw + gap), by + r * (bh + gap), bw, bh);
      RPill(g_pBtn[i]);
    }
  }
  if (g_pBack) {
    widget_move_resize(g_pBack, ST_W - ST_COL0 - BTN_W, ST_BTN_Y, BTN_W, BTN_H);
    RPill(g_pBack);
  }
}

static void BuildModelsPage(void) {
  int i;
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.parchment, T_CAPTION);
  g_pages[PAGE_MODELS] = p;

  g_mTitle = MakeLabel(p, ST_COL0, 24, ST_W - 2 * ST_COL0, 28, T_TAGLINE, PAL.ink);
  SetTextW(g_mTitle, L"选择模型");
  g_mMsg = MakeLabel(p, ST_COL0, 56, ST_W - 2 * ST_COL0, 30, T_FINE, PAL.ink48);
  SetTextW(g_mMsg, L"点「获取列表」从当前接口读取（用上面填的接口地址和密钥）");

  g_mRule = view_create(p, ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  StHairline(g_mRule, 0);

  g_mEmpty = MakeLabel(p, ST_COL0, 180, ST_W - 2 * ST_COL0, 22, T_CAPTION, PAL.ink48);
  widget_set_style_int(g_mEmpty, "text_align_h", ALIGN_H_CENTER);
  SetTextW(g_mEmpty, L"还没有模型列表：点右下角「获取列表」，从上面填的接口读");
  for (i = 0; i < LIST_BTN_MAX; i++) {
    g_mBtn[i] = MakeBtn(p, 0, 0, 10, 30, L"", BTN_CHIP, 0, T_CAPTION);
    widget_set_visible(g_mBtn[i], FALSE);
    widget_on(g_mBtn[i], EVT_CLICK, OnModelClick, (void*)(INT_PTR)i);
  }
  g_mFetch = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"获取列表", BTN_PRIMARY_PILL, 0, T_BODY);
  g_mBack  = MakeBtn(p, 0, 0, BTN_W, BTN_H, L"返回",   BTN_PEARL_CAPSULE, 0, T_CAPTION);
  widget_on(g_mFetch, EVT_CLICK, OnModelsFetchClick, NULL);
  widget_on(g_mBack,  EVT_CLICK, OnModelsBack, NULL);
}

static void ApplyLayoutModels(int W, int H) {
  int i, cols = 2, gap = SP_XS, by = 96;
  int bw = (ST_W - 2 * ST_COL0 - gap) / cols;
  int rows = LIST_BTN_MAX / cols;
  int area = ST_BAR_Y - 20 - by;           /* 96 .. 440 */
  int bh = 36;
  int saveX = ST_W - ST_COL0 - BTN_W;
  (void)W;
  (void)H;

  if (rows > 0) {
    bh = (area - (rows - 1) * gap) / rows;
    if (bh > 40) bh = 40;
    if (bh < 34) bh = 34;
  }

  if (g_mTitle) widget_move_resize(g_mTitle, ST_COL0, 24, ST_W - 2 * ST_COL0, 28);
  if (g_mMsg)   widget_move_resize(g_mMsg,   ST_COL0, 56, ST_W - 2 * ST_COL0, 30);
  if (g_mRule)  widget_move_resize(g_mRule,  ST_COL0, ST_BAR_Y, ST_W - 2 * ST_COL0, 1);
  if (g_mEmpty) widget_move_resize(g_mEmpty, ST_COL0, by + area / 2 - 11, ST_W - 2 * ST_COL0, 22);
  for (i = 0; i < LIST_BTN_MAX; i++) {
    int r = i / cols, c = i % cols;
    if (g_mBtn[i]) {
      widget_move_resize(g_mBtn[i], ST_COL0 + c * (bw + gap), by + r * (bh + gap), bw, bh);
      RPill(g_mBtn[i]);
    }
  }
  if (g_mFetch) {
    widget_move_resize(g_mFetch, saveX, ST_BTN_Y, BTN_W, BTN_H);
    RPill(g_mFetch);
  }
  if (g_mBack) {
    widget_move_resize(g_mBack, saveX - GAP - BTN_W, ST_BTN_Y, BTN_W, BTN_H);
    RPill(g_mBack);
  }
}

static void RefreshSettings(void) {
  int i;
  WCHAR b[40];
  for (i = 0; i < ST_ROW_N; i++) {
    if (kRows[i].kind == ROW_NUM) {
      int v = *kRows[i].field;
      StringCchPrintfW(b, 40, L"%d", v);
      if (g_rowVal[i]) SetTextW(g_rowVal[i], b);
      if (g_rowMinus[i]) widget_set_sensitive(g_rowMinus[i], v > kRows[i].min);
      if (g_rowPlus[i])  widget_set_sensitive(g_rowPlus[i],  v < kRows[i].max);
    } else if (g_rowBtn[i]) {
      int on = *kRows[i].field ? 1 : 0;
      SetTextW(g_rowBtn[i], on ? L"开" : L"关");
      /* 选中态：描边升级成 2px Focus Blue（不换底色，不加第二种强调色） */
      StButton(g_rowBtn[i], on ? BTN_CHIP_ON : BTN_CHIP, 0);
    }
  }
}

static void RefreshAdvanced(void) {
  widget_set_text_utf8(g_aUrlEdit, "");
  {
    char u8[512];
    WToUtf8(g_cfg.api_url, u8, (int)sizeof(u8));
    widget_set_text_utf8(g_aUrlEdit, u8);
    WToUtf8(g_cfg.model, u8, (int)sizeof(u8));
    widget_set_text_utf8(g_aModelEdit, u8);
    WToUtf8(g_cfg.api_key, u8, (int)sizeof(u8));
    widget_set_text_utf8(g_aKeyEdit, u8);
  }
  widget_set_text_utf8(g_aPw1Edit, "");
  widget_set_text_utf8(g_aPw2Edit, "");
}

/* 取编辑框里的文本（UTF-8 -> 宽字符） */
static void EditTextW(widget_t* ed, WCHAR* out, int cap) {
  char u8[1024];
  u8[0] = 0;
  out[0] = 0;
  if (ed == NULL) return;
  widget_get_text_utf8(ed, u8, (int)sizeof(u8));
  Utf8ToW(u8, out, cap);
  out[cap - 1] = 0;
}

/* ---------------- 未保存改动的保护（交互走查 P0） ----------------
   表单里改了十几个数值，一个「取消」或者一次锁屏就静默没了 —— 这是
   唯一会让用户真正丢数据的地方。两条堆定：
   1. 主动取消：有改动时第一次点只是问一句（AWTK 里没有对话框，就地确认更省事）；
   2. 被动打断（锁屏 / 隐藏到托盘）：先把工作副本存成草稿，下次进设置页提示已恢复。
      草稿不包括新密码：不把明文长时间留在内存里，恢复时让用户重输一次。 */
static Config g_draft;
static int    g_hasDraft    = 0;
static int    g_cancelArmed = 0;

static int SettingsDirty(void) {
  WCHAR pw[128];
  pw[0] = 0;
  if (g_aPw1Edit != NULL) EditTextW(g_aPw1Edit, pw, 128);
  if (pw[0] != 0) return 1;                    /* 写了新密码就算有改动 */
  return memcmp(&g_edit, &g_cfg, sizeof(Config)) != 0 ? 1 : 0;
}

static void SaveDraftIfDirty(void) {
  if (g_page != PAGE_SETTINGS && g_page != PAGE_ADVANCED) return;
  if (!SettingsDirty()) return;
  g_draft = g_edit;
  g_draft.password[0] = 0;                     /* 明文不进草稿 */
  g_hasDraft = 1;
  LogEventW(L"设置界面被中断：未保存的改动已存为草稿，下次进设置页恢复");
}

static void SetCancelArmed(int on) {
  g_cancelArmed = on;
  if (g_sBtnCancel != NULL) SetTextW(g_sBtnCancel, on ? L"确认放弃" : L"取消");
}

static void TryCancelSettings(void) {
  if (!SettingsDirty()) {
    SetCancelArmed(0);
    LeaveSettings();
    return;
  }
  if (!g_cancelArmed) {
    SetCancelArmed(1);
    SetMsgErr(g_sMsg, L"改动还没保存：再点一次「确认放弃」才丢弃，或点「保存」");
    return;
  }
  SetCancelArmed(0);
  LogEventW(L"家长放弃了未保存的设置改动");
  LeaveSettings();
}

static ret_t OnNumMinus(void* ctx, event_t* e) {
  int i = RowIndex(ctx);
  int v;
  (void)e;
  v = *kRows[i].field - kRows[i].step;
  if (v < kRows[i].min) v = kRows[i].min;
  *kRows[i].field = v;
  SetCancelArmed(0);
  SetMsg(g_sMsg, L"");
  RefreshSettings();
  return RET_OK;
}

static ret_t OnNumPlus(void* ctx, event_t* e) {
  int i = RowIndex(ctx);
  int v;
  (void)e;
  v = *kRows[i].field + kRows[i].step;
  if (v > kRows[i].max) v = kRows[i].max;
  *kRows[i].field = v;
  SetCancelArmed(0);
  SetMsg(g_sMsg, L"");
  RefreshSettings();
  return RET_OK;
}

static ret_t OnBoolToggle(void* ctx, event_t* e) {
  int i = RowIndex(ctx);
  (void)e;
  *kRows[i].field = *kRows[i].field ? 0 : 1;
  SetCancelArmed(0);
  SetMsg(g_sMsg, L"");
  RefreshSettings();
  return RET_OK;
}

/* 保存：把工作副本写回 g_cfg 并加密落盘 */
static int SettingsCommit(int fromAdvanced) {
  WCHAR wa[512], wb[512], pw1[128], pw2[128];
  int oldSession = g_cfg.session_minutes;
  int oldBreak   = g_cfg.break_minutes;
  int sessionChanged;

  /* 文本框 */
  EditTextW(g_aUrlEdit, wa, 256);
  if (wa[0]) StringCchCopyW(g_edit.api_url, 256, wa);
  EditTextW(g_aModelEdit, wb, 128);
  if (wb[0]) StringCchCopyW(g_edit.model, 128, wb);
  EditTextW(g_aKeyEdit, wa, 128);
  StringCchCopyW(g_edit.api_key, 128, wa);

  /* 新密码 */
  EditTextW(g_aPw1Edit, pw1, 128);
  EditTextW(g_aPw2Edit, pw2, 128);
  if (pw1[0]) {
    if (wcscmp(pw1, pw2) != 0) {
      SetMsgErr(g_aMsg, L"两次输入的新密码不一致，没有保存");
      if (fromAdvanced) SwitchPage(PAGE_ADVANCED);
      return 0;
    }
    if (wcslen(pw1) < 4) {
      SetMsgErr(g_aMsg, L"新密码太短（至少 4 位），没有保存");
      if (fromAdvanced) SwitchPage(PAGE_ADVANCED);
      return 0;
    }
    StringCchCopyW(g_edit.password, 64, pw1);
  }

  g_cfg = g_edit;
  g_cfg.password[0] = pw1[0] ? g_edit.password[0] : 0;

  HooksSetBlockHotkeys(g_cfg.block_hotkeys ? 1 : 0);

  /* 顺序很重要：ConfigSave() 写盘成功后会把 c->password 清零（明文不留在内存里），
     所以必须先把新的明文密码派生成哈希，再做整体保存。
     反过来的话明文在到达哈希函数前就被清掉，表现是"保存成功但密码没变"（曾经的真 bug）。 */
  if (g_cfg.password[0]) {
    if (!ConfigFinalizePassword(&g_cfg, g_configPath)) {
      SetMsg(fromAdvanced ? g_aMsg : g_sMsg, L"写入 config.dat 失败");
      LogEventW(L"家长设置保存失败：无法写入 %s", g_configPath);
      return 0;
    }
    LogEventW(L"解锁密码已通过家长设置更新");
  }

  if (!ConfigSave(&g_cfg, g_configPath)) {
    SetMsg(fromAdvanced ? g_aMsg : g_sMsg, L"写入 config.dat 失败");
    LogEventW(L"家长设置保存失败：无法写入 %s", g_configPath);
    return 0;
  }

  sessionChanged = (oldSession != g_cfg.session_minutes) || (oldBreak != g_cfg.break_minutes);
  LogEventW(L"家长设置已保存：限时 %d 分钟，休息 %d 分钟，截图 %s，间隔 %d 秒，"
            L"存图 %s，识别 %s",
            g_cfg.session_minutes, g_cfg.break_minutes,
            g_cfg.screenshot_enabled ? L"开" : L"关", g_cfg.screenshot_interval,
            g_cfg.save_screenshots ? L"开" : L"关", g_cfg.vision_enabled ? L"开" : L"关");
  if (sessionChanged) {
    SessionReset((LONGLONG)g_cfg.session_minutes * 60000, L"家长修改了限时配置");
  }
  return 1;
}

static ret_t OnSettingsSave(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  if (SettingsCommit(0)) LeaveSettings();
  return RET_OK;
}

static ret_t OnAdvancedSave(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  if (SettingsCommit(1)) LeaveSettings();
  return RET_OK;
}

static ret_t OnSettingsCancel(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  TryCancelSettings();
  return RET_OK;
}

static ret_t OnSettingsDefault(void* ctx, event_t* e) {
  Config pw;
  (void)ctx; (void)e;
  ConfigDefaults(&pw);
  g_edit = pw;
  /* 保留当前密码与识别配置：恢复默认只重置时间/截图/界面类开关 */
  StringCchCopyW(g_edit.pw_hash, ST_PW_HASH_HEX, g_cfg.pw_hash);
  StringCchCopyW(g_edit.pw_salt, ST_PW_SALT_HEX, g_cfg.pw_salt);
  g_edit.pw_iterations = g_cfg.pw_iterations;
  StringCchCopyW(g_edit.api_url, 256, g_cfg.api_url);
  StringCchCopyW(g_edit.model, 128, g_cfg.model);
  StringCchCopyW(g_edit.api_key, 128, g_cfg.api_key);
  SetMsg(g_sMsg, L"已恢复默认值（密码与识别配置保留），点「保存」生效");
  RefreshSettings();
  return RET_OK;
}

static ret_t OnSettingsAdvanced(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  ClearMsgAll();
  RefreshAdvanced();
  SwitchPage(PAGE_ADVANCED);
  FocusEdit(g_aUrlEdit);
  return RET_OK;
}

static ret_t OnAdvancedBack(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  RefreshSettings();
  SwitchPage(PAGE_SETTINGS);
  return RET_OK;
}

static ret_t OnOpenDataDir(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  ShellExecuteW(NULL, L"open", g_shotDir, NULL, g_baseDir, SW_SHOWNORMAL);
  ShellExecuteW(NULL, L"open", g_logDir, NULL, g_baseDir, SW_SHOWNORMAL);
  SetMsg(g_aMsg, L"已打开截图与日志目录");
  return RET_OK;
}

/* 进入/退出设置：窗口临时放大 / 还原 */
static void ResizeWindowTo(int lw, int lh) {
  StWinRect wr, cr, wa;
  int fw, fh, pw, ph, x, y;
  if (!g_sdlWnd) return;
  if (!StWinGetRect(g_sdlWnd, &wr)) return;
  if (!StWinGetClientRect(g_sdlWnd, &cr)) return;
  /* 外框比客户区大出来的那部分（边框 + 标题栏） */
  fw = wr.w - cr.w;
  fh = wr.h - cr.h;
  pw = (int)(lw * g_scale + 0.5) + fw;
  ph = (int)(lh * g_scale + 0.5) + fh;
  if (!StWinWorkArea(g_sdlWnd, &wa)) { wa.x = 0; wa.y = 0; wa.w = pw; wa.h = ph; }
  x = wa.x + wa.w - pw - 24;
  y = wa.y + wa.h - ph - 12;
  if (x < wa.x) x = wa.x;
  if (y < wa.y) y = wa.y;
  StWinSetRect(g_sdlWnd, x, y, pw, ph, 0);
}

static void ClearMsgAll(void) {
  SetMsg(g_sMsg, L"");
  SetMsg(g_aMsg, L"");
}

static void EnterSettings(void) {
  int hadDraft = g_hasDraft;
  g_edit = g_cfg;                 /* 工作副本：取消就丢弃 */
  g_edit.password[0] = 0;
  SetCancelArmed(0);
  ResizeWindowTo(ST_W, ST_H);
  ClearMsgAll();
  RefreshSettings();
  RefreshAdvanced();
  SwitchPage(PAGE_SETTINGS);
  if (hadDraft) {
    /* 上次被锁屏/隐藏打断时堆的草稿捡回来（新密码不在里面，要重输） */
    g_edit = g_draft;
    g_edit.password[0] = 0;
    g_hasDraft = 0;
    RefreshSettings();
    RefreshAdvanced();
    SetMsg(g_sMsg, L"已恢复上次被中断的改动（新密码需重新输入），点「保存」生效");
  }
}

static void LeaveSettings(void) {
  ResizeWindowTo(STATUS_W, STATUS_H);
  SwitchPage(PAGE_STATUS);
  PlaceStatusWindow();
  RefreshStatus();
  SetMsg(g_sMsg, L"");
}

/* ---------------- 页面切换与布局 ---------------- */
/* ---------------- 休息前倒计时提醒页（AWTK 页面，跨平台） ----------------
   距离强制休息还剩 warn_minutes 分钟（默认 5）时切到这个页面：
   右下角那个窗口里显示倒计时，点「知道了」关掉（关掉后本次会话不再弹）。
   全部用 AWTK 控件实现，没有平台相关代码，将来移植到 Linux 时照旧可用。 */
static widget_t* g_warnTitle = NULL;
static widget_t* g_warnBig = NULL;
static widget_t* g_warnHint = NULL;
static widget_t* g_warnBtn = NULL;
static int g_warnWasHidden = 0;   /* 提醒时把窗口从托盘弹出来了，关掉后要再收回去 */
static int g_warnOnTop = 0;       /* 提醒期间临时置顶，保证不被别的窗口盖住 */

/* 提醒期间置顶（不抢焦点），结束后恢复普通层级 */
static void WarnSetTop(int on) {
  if (g_sdlWnd == NULL || g_warnOnTop == on) return;
  g_warnOnTop = on;
  StWinSetTopmost(g_sdlWnd, on);
}

static void WarnUpdateCountdown(LONGLONG secs) {
  WCHAR buf[32];
  if (g_warnBig == NULL) return;
  StringCchPrintfW(buf, 32, L"%02lld:%02lld", (secs / 60) % 100, secs % 60);
  SetTextW(g_warnBig, buf);
}

static ret_t OnWarnClose(void* ctx, event_t* e) {
  (void)ctx;
  (void)e;
  g_warnDismissed = 1;
  WarnSetTop(0);
  SwitchPage(PAGE_STATUS);
  if (g_warnWasHidden) {
    g_warnWasHidden = 0;
    HideToTray(0);
  }
  LogEventW(L"用户关闭了休息提醒（本次会话不再弹出）");
  return RET_OK;
}

static void BuildWarnPage(void) {
  /* 提醒不靠第二种强调色：整页换成深色块 {colors.surface-tile-1}，
     “换表面”本身就是强调（DESIGN.md：the color change IS the divider） */
  widget_t* p = MakePage(STATUS_W, STATUS_H, PAL.tile1, T_CAPTION);
  g_pages[PAGE_WARN] = p;

  g_warnTitle = MakeLabel(p, MARGIN, 24, STATUS_W - 2 * MARGIN, 28, T_TAGLINE, PAL.onDark);
  SetTextW(g_warnTitle, L"马上要休息了");

  g_warnBig = MakeLabel(p, MARGIN, 58, STATUS_W - 2 * MARGIN, 48, T_DISP_LG, PAL.onDark);
  SetTextW(g_warnBig, L"05:00");

  g_warnHint = MakeLabel(p, MARGIN, 112, STATUS_W - 2 * MARGIN, 20, T_CAPTION, PAL.bodyMuted);
  SetTextW(g_warnHint, L"到点会自动锁屏，先把手头的事收个尾");

  g_warnBtn = MakeBtn(p, STATUS_W - MARGIN - 132, STATUS_H - MARGIN - BTN_H, 132, BTN_H,
                      L"知道了", BTN_PRIMARY_PILL, 1, T_BODY);
  widget_on(g_warnBtn, EVT_CLICK, OnWarnClose, NULL);
}

static void ApplyLayoutWarn(int W, int H) {
  if (g_pages[PAGE_WARN] == NULL) return;
  widget_move_resize(g_warnTitle, MARGIN, 24, W - 2 * MARGIN, 28);
  widget_move_resize(g_warnBig,   MARGIN, 58, W - 2 * MARGIN, 48);
  widget_move_resize(g_warnHint,  MARGIN, 112, W - 2 * MARGIN, 20);
  widget_move_resize(g_warnBtn,   W - MARGIN - 132, H - MARGIN - BTN_H, 132, BTN_H);
  RPill(g_warnBtn);
}

static void WarnTick(void) {
  static LONGLONG lastSec = -1;
  LONGLONG remain = g_sessionLenMs - g_usageMs;
  LONGLONG secs = remain > 0 ? remain / 1000 : 0;
  int want;

  if (g_warned == 0) {              /* 新会话：允许再次弹出 */
    g_warnDismissed = 0;
    lastSec = -1;
  }

  /* 只从状态页进入；家长验证/设置页面开着的时候不打断用户；
     观影模式（全屏视频）下也不弹提醒，免得盖住画面 */
  want = (!g_locked && !g_cinemaMode && !g_warnDismissed && g_cfg.warn_minutes > 0 && remain > 0 &&
          remain <= (LONGLONG)g_cfg.warn_minutes * 60000 &&
          (g_page == PAGE_STATUS || g_page == PAGE_WARN));

  if (!want) {
    if (g_page == PAGE_WARN) {
      WarnSetTop(0);
      SwitchPage(PAGE_STATUS);
      if (g_warnWasHidden) {
        g_warnWasHidden = 0;
        HideToTray(0);
      }
    }
    return;
  }

  if (g_page != PAGE_WARN) {
    if (g_hidden) {                 /* 平时藏在托盘里也要弹出来给用户看见 */
      ShowFromTray();
      g_warnWasHidden = 1;
    }
    WarnSetTop(1);                  /* 临时置顶，免得被浏览器之类的窗口盖住 */
    SwitchPage(PAGE_WARN);
    lastSec = -1;
    LogEventW(L"弹出休息提醒：距离强制休息还剩 %lld 分 %lld 秒", (secs / 60) % 100, secs % 60);
  }
  if (secs != lastSec) {            /* 每秒刷新一次倒计时 */
    lastSec = secs;
    WarnUpdateCountdown(secs);
  }
}
static void SwitchPage(int page) {
  int i;
  if (page < 0 || page >= PAGE_NR) return;
  for (i = 0; i < PAGE_NR; i++) {
    if (g_pages[i]) {
      bool_t on = (i == page);
      /* 三个页面整窗重叠，AWTK 命中测试不检查 visible，
         必须把非当前页设为 insensitive，否则会吞掉鼠标事件。 */
      widget_set_visible(g_pages[i], on);
      widget_set_sensitive(g_pages[i], on);
    }
  }
  g_page = page;
  LayoutPage(page);
  if (g_win) widget_invalidate_force(g_win, NULL);
}

static void LayoutPage(int page) {
  int W = g_win ? g_win->w : STATUS_W;
  int H = g_win ? g_win->h : STATUS_H;
  int i;
  (void)page;
  if (W <= 0 || H <= 0) return;

  for (i = 0; i < PAGE_NR; i++) {
    if (g_pages[i]) widget_move_resize(g_pages[i], 0, 0, W, H);
  }

  /* 设置页按固定的逻辑尺寸排版（进入设置时窗口会被放大到同样尺寸），
     免得等 AWTK 回传新尺寸时先闪一帧被裁切的界面。 */
  widget_move_resize(g_pages[PAGE_SETTINGS], 0, 0, ST_W, ST_H);
  widget_move_resize(g_pages[PAGE_ADVANCED], 0, 0, ST_W, ST_H);
  ApplyLayoutSettings(ST_W, ST_H);
  ApplyLayoutAdvanced(ST_W, ST_H);
  ApplyLayoutWarn(W, H);
  widget_move_resize(g_pages[PAGE_PRESETS], 0, 0, ST_W, ST_H);
  widget_move_resize(g_pages[PAGE_MODELS], 0, 0, ST_W, ST_H);
  ApplyLayoutPresets(ST_W, ST_H);
  ApplyLayoutModels(ST_W, ST_H);

  /* 状态页：按 {typography.*} 的阶排（小标签 12 / 显示级 40），
     底部三个按钮按 Apple 的语法分等级：主动作蓝胶囊靠右，
     次级 pearl 胶囊，弱动作用文字链接，不再是一排同样大的方块。 */
  {
    int by = H - MARGIN - BTN_H;
    int wParent = 120, wRest = 104, wReload = 92;
    int xParent = W - MARGIN - wParent;
    int xRest   = xParent - GAP - wRest;
    int xReload = xRest - GAP - wReload;
    if (xReload < MARGIN) xReload = MARGIN;
    widget_move_resize(g_lblHead, MARGIN, 12, W - 2 * MARGIN, 20);
    widget_move_resize(g_lblBig,  MARGIN, 34, W - 2 * MARGIN, 48);
    widget_move_resize(g_barBg,   MARGIN, 92, W - 2 * MARGIN, 6);
    widget_move_resize(g_lblL1,   MARGIN, 106, W - 2 * MARGIN, 20);
    widget_move_resize(g_lblL2,   MARGIN, 126, W - 2 * MARGIN, 20);
    StRadius(g_barBg, 3);
    widget_move_resize(g_btnReload, xReload, by, wReload, BTN_H);
    widget_move_resize(g_btnRest,   xRest,   by, wRest,   BTN_H);
    widget_move_resize(g_btnParent, xParent, by, wParent, BTN_H);
    RPill(g_btnParent);
    StRadius(g_btnRest, R_MD);
  }

  {
    int by  = H - MARGIN - BTN_H;
    int ccx = W - MARGIN - BTN_W;
    int okx = ccx - GAP - BTN_W;
    widget_move_resize(g_pvTitle, MARGIN, 24, W - 2 * MARGIN, 28);
    widget_move_resize(g_pText,   MARGIN, 58, W - 2 * MARGIN, 22);
    widget_move_resize(g_pLabel,  MARGIN, 88, W - 2 * MARGIN, 18);
    widget_move_resize(g_pEdit,   MARGIN, 108, W - 2 * MARGIN, 40);
    widget_move_resize(g_pErr,    MARGIN, 154, W - 2 * MARGIN, 20);
    widget_move_resize(g_pOk,     okx, by, BTN_W, BTN_H);
    widget_move_resize(g_pCancel, ccx, by, BTN_W, BTN_H);
    RPill(g_pEdit);
    RPill(g_pOk);
    RPill(g_pCancel);
  }

  /* 锁屏页：字号取 {typography.*} 阶（全屏倒计时用 EXT 的 T_LOCK_COUNT），
     矮屏（< 660 逻辑像素高，约 1024x768 及以下）退到 T_HERO 一档。 */
  {
    int compact = (H < 660);
    int fsTitle  = T_DISP_LG;
    int fsUsed   = T_BODY;
    int fsReason = T_LEAD;
    int fsCount  = compact ? T_HERO : T_LOCK_COUNT;
    int fsHint   = T_BODY;
    int fsFoot   = T_FINE;
    int hTitle   = 52;
    int hUsed    = 24;
    int hReason  = 32;
    int hCount   = compact ? 70 : 116;
    int hHint    = 26;
    int hFoot    = 22;
    int ew = compact ? 300 : 340, eh = PILL_H;
    int bw = ew, bh = PILL_H;            /* 主动作和输入框同宽，成一列 */
    int yTitle  = (int)(H * (compact ? 0.08 : 0.12));
    int yUsed   = (int)(H * (compact ? 0.20 : 0.26));
    int yReason = (int)(H * (compact ? 0.25 : 0.32));
    int yCount  = (int)(H * (compact ? 0.30 : 0.40));
    int yHint   = (int)(H * (compact ? 0.47 : 0.56));
    int ey      = (int)(H * (compact ? 0.56 : 0.63));
    int yFoot   = (int)(H * (compact ? 0.86 : 0.82));

    if (ew > W - 40) ew = W - 40;
    if (bw > W - 40) bw = W - 40;
    if (ey + eh + bh + SP_XL > yFoot) ey = yFoot - eh - bh - SP_XL;
    if (ey < yHint + hHint) ey = yHint + hHint;
    if (ey + eh + bh > H) ey = H - eh - bh;

    widget_set_style_int(g_lTitle,  "font_size", fsTitle);
    widget_set_style_int(g_lUsed,   "font_size", fsUsed);
    widget_set_style_int(g_lReason, "font_size", fsReason);
    widget_set_style_int(g_lCount,  "font_size", fsCount);
    widget_set_style_int(g_lHint,   "font_size", fsHint);
    widget_set_style_int(g_lFoot,   "font_size", fsFoot);

    widget_move_resize(g_lTitle,  0, yTitle,  W, hTitle);
    widget_move_resize(g_lUsed,   0, yUsed,   W, hUsed);
    widget_move_resize(g_lReason, 0, yReason, W, hReason);
    widget_move_resize(g_lCount,  0, yCount,  W, hCount);
    widget_move_resize(g_lHint,   0, yHint,   W, hHint);
    widget_move_resize(g_lEdit,   (W - ew) / 2, ey, ew, eh);
    widget_move_resize(g_lBtn,    (W - bw) / 2, ey + eh + SP_XS, bw, bh);
    widget_move_resize(g_lFoot,   0, yFoot,   W, hFoot);
    RPill(g_lEdit);
    RPill(g_lBtn);
  }

  g_lastW = W;
  g_lastH = H;
}

/* ---------------- 内容刷新 ---------------- */
static void RefreshStatus(void) {
  LONGLONG len    = g_sessionLenMs;
  LONGLONG used   = g_usageMs;
  LONGLONG remain = len - used;
  int warning;
  WCHAR head[160], big[64], l1[200], l2[200];
  SYSTEMTIME lockAt;

  if (remain < 0) remain = 0;
  warning = (g_cfg.warn_minutes > 0 && remain <= (LONGLONG)g_cfg.warn_minutes * 60000);

  /* 快到点时整页从白卡换成深色块（包括标题、进度条、按钮），
     而不是把文字改成红色——见 DESIGN.md 的 "alternate surface before adding chrome" */
  if (g_statusDark != (warning ? 1 : 0)) StatusApplySurface(warning ? 1 : 0);

  StringCchPrintfW(head, 160, L"屏幕使用时间管理　%s",
                   g_locked ? L"（锁屏中）"
                            : (g_cinemaMode ? L"（观影模式·暂停计时）"
                                            : (warning ? L"（即将锁屏）" : L"（正常）")));
  SetTextW(g_lblHead, head);

  {
    LONGLONG rs = remain / 1000;
    StringCchPrintfW(big, 64, L"剩余 %02lld:%02lld", (rs / 60) % 100, rs % 60);
    SetTextW(g_lblBig, big);
  }

  {
    LONGLONG us = used / 1000;
    StringCchPrintfW(l1, 200, L"本次会话 %lld 分钟　已用 %02lld:%02lld",
                     len / 60000, (us / 60) % 100, us % 60);
    SetTextW(g_lblL1, l1);
  }

  {
    FILETIME ft;
    ULONGLONG now100, target;
    GetSystemTimeAsFileTime(&ft);
    now100 = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    /* FILETIME 的单位是 100ns，1 毫秒 = 10000 个单位，所以毫秒直接乘 10000。
       以前写成 (remain / 1000) * 10000，等于把毫秒当成秒，显示出来的"将在几点锁屏"
       永远是"再过几秒钟"（差 1000 倍）。锁屏本身的触发在 core/session.c，是对的。 */
    target = now100 + (ULONGLONG)remain * 10000ULL;
    ft.dwLowDateTime  = (DWORD)(target & 0xFFFFFFFF);
    ft.dwHighDateTime = (DWORD)(target >> 32);
    FileTimeToSystemTime(&ft, &lockAt);
    SystemTimeToTzSpecificLocalTime(NULL, &lockAt, &lockAt);
  }
  StringCchPrintfW(l2, 200, L"将在 %02d:%02d:%02d 锁屏休息 %d 分钟",
                   lockAt.wHour, lockAt.wMinute, lockAt.wSecond, g_cfg.break_minutes);
  SetTextW(g_lblL2, l2);

  /* 进度条：剩余比例（和「剩余 mm:ss」一致，越用越短）。
     填充色用 {colors.ink} / 深色面上用白，轨道用分隔线色——
     Action Blue 只给可点的控件。 */
  if (g_barFg != NULL) {
    int W = g_win ? g_win->w : STATUS_W;
    int barW = W - 2 * MARGIN;
    int fill = 0;
    if (barW < 0) barW = 0;
    if (len > 0) fill = (int)((double)remain * barW / (double)len);
    if (fill < 0) fill = 0;
    if (fill > barW) fill = barW;
    widget_move_resize(g_barFg, 0, 0, fill, 6);
    StPage(g_barFg, warning ? PAL.onDark : PAL.ink);
    StRadius(g_barFg, (fill < 6) ? fill / 2 : 3);
  }

  {
    int enabled = g_locked ? 0 : 1;
    widget_set_sensitive(g_btnRest, enabled);
    widget_set_sensitive(g_btnParent, enabled);
  }
}

static void RefreshLock(void) {
  LONGLONG now    = (LONGLONG)StNowMs();
  LONGLONG remain = g_lockEndTick - now;
  LONGLONG total  = (g_lockEndTick - g_lockStartTick) / 1000;
  LONGLONG secs;
  WCHAR buf[256];

  if (remain < 0) remain = 0;
  secs = remain / 1000;

  StringCchPrintfW(buf, 256, L"本次已连续使用 %lld 分钟，强制休息 %lld 分钟",
                   g_usageMs / 60000, total / 60);
  SetTextW(g_lUsed, buf);

  SetTextW(g_lReason, g_reason);

  StringCchPrintfW(buf, 256, L"%02lld:%02lld", (secs / 60) % 100, secs % 60);
  SetTextW(g_lCount, buf);

  SetTextW(g_lHint, g_hint);
  /* 密码错时的反馈只用文字色（错误态是 DESIGN.md 的 Known Gap，EXT 令牌） */
  StLabel(g_lHint, T_BODY, g_bad ? PAL.error : PAL.bodyMuted);

  /* 底下一行不重复上面的话，只给一个有用的信息：什么时候自动解锁 */
  {
    time_t endSec = time(NULL) + (time_t)((remain + 999) / 1000);
    struct tm* lt = localtime(&endSec);
    if (lt != NULL) {
      StringCchPrintfW(buf, 256, L"不输密码的话，%02d:%02d 自动解锁",
                       lt->tm_hour, lt->tm_min);
      SetTextW(g_lFoot, buf);
    }
  }
}

/* ---------------- 动作 ---------------- */
static void DoRest(void) {
  if (g_locked) return;
  LogEventW(L"用户手动触发休息");
  LockBegin((LONGLONG)g_cfg.break_minutes * 60000, L"手动休息");
}

static void DoReload(void) {
  ConfigLoad(&g_cfg, g_configPath);
  ConfigFinalizePassword(&g_cfg, g_configPath);
  HooksSetBlockHotkeys(g_cfg.block_hotkeys ? 1 : 0);
  LogEventW(L"已重新加载配置文件");
  /* 重载后界面数字会变，但用户不知道自己改的文件到底生效了没有：
     让按钮自己报一声（日志里也有，但正常用的人不看日志）。 */
  g_reloadFlashTicks = 16;                /* 250ms 一跳，共 4 秒 */
  if (g_btnReload != NULL) {
    WCHAR b[48];
    SYSTEMTIME st;
    GetLocalTime(&st);
    StringCchPrintfW(b, 48, L"已重载 %02d:%02d", st.wHour, st.wMinute);
    SetTextW(g_btnReload, b);
  }
  if (g_page == PAGE_STATUS) RefreshStatus();
}

static void DoParent(void) {
  if (g_locked) return;
  /* 从托盘菜单进来时窗口可能还是隐藏的，先把窗口显示出来 */
  if (g_hidden) ShowFromTray();
  SwitchPage(PAGE_PARENT);
  SetTextW(g_pErr, L"");
  widget_set_text_utf8(g_pEdit, "");
  FocusEdit(g_pEdit);
}

static void ParentTry(void) {
  WCHAR pass[128];
  char u8[256];
  pass[0] = 0;
  u8[0] = 0;
  widget_get_text_utf8(g_pEdit, u8, (int)sizeof(u8));
  Utf8ToW(u8, pass, (int)(sizeof(pass) / sizeof(WCHAR)));
  pass[127] = 0;

  if (!StPolicyHasInput((int)pass[0])) {
    SetTextW(g_pErr, L"请输入密码。");
    FocusEdit(g_pEdit);
    return;
  }

  if (PwVerify(pass, g_cfg.pw_hash, g_cfg.pw_salt,
               g_cfg.pw_iterations, g_cfg.password)) {
    LogEventW(L"家长设置验证通过，进入设置界面");
    widget_set_text_utf8(g_pEdit, "");
    EnterSettings();
  } else {
    SetTextW(g_pErr, L"密码不正确，请重试。");
    widget_set_text_utf8(g_pEdit, "");
    FocusEdit(g_pEdit);
    LogEventW(L"家长设置验证未通过");
  }
}

static void SubmitPassword(void) {
  WCHAR pass[128];
  char u8[256];
  pass[0] = 0;
  u8[0] = 0;
  widget_get_text_utf8(g_lEdit, u8, (int)sizeof(u8));
  Utf8ToW(u8, pass, (int)(sizeof(pass) / sizeof(WCHAR)));
  pass[127] = 0;

  if (!StPolicyHasInput((int)pass[0])) {
    /* 空密码不算「密码错误」：不记错误次数、不加罚时，只提示 */
    StringCchCopyW(g_hint, 256, L"请输入密码");
    g_bad = 1;
    FocusEdit(g_lEdit);
    RefreshLock();
    return;
  }

  if (PwVerify(pass, g_cfg.pw_hash, g_cfg.pw_salt,
               g_cfg.pw_iterations, g_cfg.password)) {
    LONGLONG now = (LONGLONG)StNowMs();
    LONGLONG remain = g_lockEndTick - now;
    if (remain < 0) remain = 0;
    LogEventW(L"密码正确，提前解锁（剩余休息 %lld 分 %lld 秒）",
              remain / 60000, (remain / 1000) % 60);
    if (g_cfg.penalty)
      InterlockedExchange64(&g_pendingPenaltyMs, remain);
    LockEnd(0);
    return;
  }

  {
    LONG n = InterlockedIncrement(&g_wrongCount);
    /* 加罚时的规则在 core/policy.c（有单测） */
    InterlockedExchange64(&g_lockEndTick,
                          StPolicyWrongPenaltyEndMs(g_lockEndTick, g_cfg.wrong_penalty_seconds));
    StringCchPrintfW(g_hint, 256, L"密码错误（第 %ld 次），休息时间增加 %d 秒",
                     n, g_cfg.wrong_penalty_seconds);
    FocusEdit(g_lEdit);                 /* 点按钮解锁失败的场合，焦点要能接着输密码 */
    LogEventW(L"解锁密码错误，累计错误 %ld 次", n);
    g_bad = 1;
    MessageBeep(MB_ICONWARNING);
  }
  widget_set_text_utf8(g_lEdit, "");
  FocusEdit(g_lEdit);
  RefreshLock();
}

static ret_t OnRestClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  DoRest();
  return RET_OK;
}

static ret_t OnReloadClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  DoReload();
  return RET_OK;
}

static ret_t OnParentClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  DoParent();
  return RET_OK;
}

static ret_t OnParentOk(void* ctx, event_t* e) {
  (void)ctx; (void)e;
#ifdef ST_CLICKDEBUG
  LogEventW(L"[clickdbg] OnParentOk 收到点击（按钮真的被点到了）");
#endif
  ParentTry();
  return RET_OK;
}

static ret_t OnParentCancel(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  widget_set_text_utf8(g_pEdit, "");
  SwitchPage(PAGE_STATUS);
  return RET_OK;
}

static ret_t OnUnlockClick(void* ctx, event_t* e) {
  (void)ctx; (void)e;
  SubmitPassword();
  return RET_OK;
}

#ifdef ST_CLICKDEBUG
static ret_t DbgPointer(void* ctx, event_t* e) {
  /* 只对 pointer 事件取 pointer_event_t 的字段：给非 pointer 事件做转换会读到结构外面
     （诊断工具自己崩过一次，别再踩）。 */
  widget_t* w = WIDGET(e->target);
  button_t* b = BUTTON(w);
  int x = -1, y = -1, pressedIn = -1, isPtr = 0;
  if (e->type == EVT_POINTER_DOWN || e->type == EVT_POINTER_UP ||
      e->type == EVT_POINTER_DOWN_ABORT || e->type == EVT_POINTER_MOVE) {
    pointer_event_t* pe = (pointer_event_t*)e;
    x = (int)pe->x;
    y = (int)pe->y;
    pressedIn = (int)pe->pressed;
    isPtr = 1;
  }
  LogEventW(L"[clickdbg] btn#%ld evt=%d self=%p pt=%d,%d pressed_in=%d btn.pressed=%d focused=%d point_in=%d",
            (long)(INT_PTR)ctx, (int)e->type, (void*)w, x, y, pressedIn,
            b ? (int)b->pressed : -1, (int)w->focused,
            (isPtr && b != NULL) ? (int)widget_is_point_in(w, x, y, FALSE) : -1);
  return RET_OK;
}
#endif

/* 页面空白处被点击：把输入焦点还回该页面的密码框 */
static ret_t OnPagePointerDown(void* ctx, event_t* e) {
  widget_t* edit = (widget_t*)ctx;
#ifndef ST_CLICKDEBUG
  (void)e;
#endif
#ifdef ST_CLICKDEBUG
  /* 只在 -DST_CLICKDEBUG=ON 的诊断构建里编进来：把"点到哪、这个位置上层是谁"打出来。
     AWTK 的命中测试是按 z 序取最上面的子控件，谁在最上面谁收事件，出问题时靠猜没用。 */
  {
    pointer_event_t* pe = pointer_event_cast(e);
    widget_t* pg = (widget_t*)e->target;
    int i, n;
    if (pe != NULL && pg != NULL && pg->children != NULL) {
      n = pg->children->size;
      {
        widget_t* hit = widget_find_target(pg, pe->x, pe->y);
        LogEventW(L"[clickdbg] page=%hs point=%d,%d children=%d grab=%d hit=%hs hitrect=%d,%d %dx%d",
                  pg->name ? pg->name : "?", (int)pe->x, (int)pe->y, n,
                  pg->grab_widget != NULL,
                  (hit != NULL && hit->name) ? hit->name : "NULL/unnamed",
                  hit != NULL ? hit->x : 0, hit != NULL ? hit->y : 0,
                  hit != NULL ? hit->w : 0, hit != NULL ? hit->h : 0);
      }
      for (i = 0; i < n; i++) {
        widget_t* c = (widget_t*)pg->children->elms[i];
        if (c == NULL) continue;
        LogEventW(L"[clickdbg]   child[%02d] rect=%d,%d %dx%d visible=%d enable=%d sensitive=%d",
                  i, c->x, c->y, c->w, c->h,
                  (int)c->visible, (int)c->enable, (int)c->sensitive);
      }
    }
  }
#endif
  if (edit != NULL && !edit->focused && !PointerHitIsFocusable(e)) FocusEdit(edit);
  return RET_OK;
}

static ret_t OnEditKey(void* ctx, event_t* e) {
  key_event_t* k = key_event_cast(e);
  (void)ctx;
  if (k == NULL) return RET_OK;

  if (k->key == TK_KEY_RETURN || k->key == TK_KEY_KP_ENTER) {
    if (g_page == PAGE_PARENT)    ParentTry();
    else if (g_page == PAGE_LOCK) SubmitPassword();
    return RET_STOP;
  }
  if (k->key == TK_KEY_ESCAPE) {
    if (g_page == PAGE_LOCK) return RET_STOP;      /* 锁屏时屏蔽 ESC */
    if (g_page == PAGE_PARENT) {
      widget_set_text_utf8(g_pEdit, "");
      SwitchPage(PAGE_STATUS);
      return RET_STOP;
    }
  }
  return RET_OK;
}

/* 键盘操作（交互走查 P0：桌面端必须能用键盘走完整条路）：
   Tab / Shift+Tab 在页内移焦点；Enter = 当前页主动作；Esc = 取消/返回；
   Ctrl+S = 保存。AWTK 不会自己做 Tab 导航（widget_focus_next/prev 在库里有，
   但必须应用自己接），所以这里手写。锁屏依旧没有任何键盘退出路径。 */
#ifdef ST_UI_PREVIEW
/* 键盘操作不好自动验证，就在日志里说清焦点现在在哪个控件上 */
static void PreviewLogFocus(const char* how) {
  widget_t* page = (g_page >= 0 && g_page < PAGE_NR) ? g_pages[g_page] : NULL;
  widget_t* f = widget_get_focused_widget(page != NULL ? page : g_win);
  WCHAR b[160];
  if (f == NULL) {
    StringCchPrintfW(b, 160, L"预览焦点[%hs]：没焦点", how);
  } else {
    StringCchPrintfW(b, 160, L"预览焦点[%hs]：%hs %d,%d %dx%d focused=%d",
                     how, (f->vt != NULL ? f->vt->type : "?"), f->x, f->y, f->w, f->h,
                     (int)f->focused);
  }
  LogEventW(b);
}
#endif

/* AWTK 自带的 widget_focus_next 拿的是“窗口里一切可聚焦控件”，跨页一起算，
   并且从 window_manager 上拿不到当前焦点（key_target 在 g_win 上），实际用就是
   Tab 永远停在第一个控件。所以自己把当前页的可聚焦控件按创立顺序收下来转。 */
typedef struct {
  widget_t* w[128];
  int n;
} FocusList;

static ret_t VisitFocusable(void* ctx, const void* data) {
  widget_t* w = WIDGET(data);
  FocusList* fl = (FocusList*)ctx;
  if (w == NULL || fl->n >= 128) return RET_OK;
  if (!w->sensitive || !w->visible || !w->enable) return RET_OK;
  if (widget_is_focusable(w)) fl->w[fl->n++] = w;
  return RET_OK;
}

static void MoveFocus(int backward) {
  widget_t* page = (g_page >= 0 && g_page < PAGE_NR) ? g_pages[g_page] : NULL;
  FocusList fl;
  widget_t* cur;
  int i, n;
  if (page == NULL) return;

  memset(&fl, 0, sizeof(fl));
  widget_foreach(page, VisitFocusable, &fl);
  n = fl.n;
  if (n == 0) return;

  cur = widget_get_focused_widget(page);
  i = n;
  for (i = 0; i < n; i++) {
    if (fl.w[i] == cur) break;
  }
  if (i >= n) i = -1;                       /* 没焦点：下一次 Tab 从第一个开始 */
  i = backward ? ((i <= 0) ? (n - 1) : (i - 1)) : ((i + 1 >= n) ? 0 : (i + 1));

  if (cur != NULL) widget_set_focused(cur, FALSE);
  widget_set_focused(fl.w[i], TRUE);
#ifdef ST_UI_PREVIEW
  PreviewLogFocus(backward ? "shift-tab" : "tab");
#endif
}

static ret_t OnWinKey(void* ctx, event_t* e) {
  key_event_t* k = key_event_cast(e);
  (void)ctx;
  if (k == NULL) return RET_OK;

  if (g_locked) {
    /* 锁屏时吞掉 ESC 与 Tab，唯一可操作的就是密码框 */
    if (k->key == TK_KEY_ESCAPE || k->key == TK_KEY_TAB) return RET_STOP;
    return RET_OK;
  }

  if (k->key == TK_KEY_TAB) {
    MoveFocus(k->shift ? 1 : 0);
    return RET_STOP;
  }

  if (k->ctrl && (k->key == TK_KEY_S || k->key == 's')) {
    if (g_page == PAGE_SETTINGS) { if (SettingsCommit(0)) LeaveSettings(); return RET_STOP; }
    if (g_page == PAGE_ADVANCED) { if (SettingsCommit(1)) LeaveSettings(); return RET_STOP; }
    return RET_OK;
  }

  if (k->key == TK_KEY_RETURN || k->key == TK_KEY_KP_ENTER) {
    switch (g_page) {
      case PAGE_SETTINGS: if (SettingsCommit(0)) LeaveSettings(); return RET_STOP;
      case PAGE_ADVANCED: if (SettingsCommit(1)) LeaveSettings(); return RET_STOP;
      case PAGE_MODELS:   ModelsStartFetch();     return RET_STOP;
      case PAGE_PRESETS:  SwitchPage(PAGE_ADVANCED); return RET_STOP;
      case PAGE_WARN:     OnWarnClose(NULL, NULL); return RET_STOP;
      default: break;                    /* 状态页 / 家长页 / 锁屏页：Enter 由密码框处理 */
    }
    return RET_OK;
  }

  if (k->key == TK_KEY_ESCAPE) {
    switch (g_page) {
      case PAGE_SETTINGS: TryCancelSettings();  return RET_STOP;
      case PAGE_ADVANCED: OnAdvancedBack(NULL, NULL); return RET_STOP;
      case PAGE_PRESETS:  OnPresetsBack(NULL, NULL);  return RET_STOP;
      case PAGE_MODELS:   OnModelsBack(NULL, NULL);   return RET_STOP;
      case PAGE_WARN:     OnWarnClose(NULL, NULL);    return RET_STOP;
      default: break;
    }
  }
  return RET_OK;
}

/* ---------------- 定时器：驱动会话计时与锁屏 ---------------- */
static ret_t OnTimer(const timer_info_t* info) {
  static int tick = 0;
  int W, H;
  (void)info;
  tick++;

  if (g_locked) {
    if ((LONGLONG)StNowMs() >= g_lockEndTick) {
      LogEventW(L"休息结束，自动解锁");
      LockEnd(1);
    } else {
      g_topCnt++;
      if ((g_topCnt & 5) == 1 && g_sdlWnd) {
        StWinRect vs;
        /* 锁屏期间被最小化（显示桌面等）就立刻还原，否则锁屏形同虚设 */
        if (StWinIsMinimized(g_sdlWnd)) StWinRestore(g_sdlWnd);
        if (StWinVirtualScreen(&vs)) {
          StWinCoverScreen(g_sdlWnd, &vs);
          StWinClipRect(&vs);
        }
      }
      if ((g_topCnt & 3) == 1 && g_sdlWnd) ForceForeground();
      /* 点到非焦点控件后 AWTK 会把焦点清掉，锁屏期间必须一直把焦点按在密码框上，
         否则用户点一下屏幕就再也输不进密码。 */
      /* 但焦点在「解锁」按钮上时（用户正点着它）不能抢：抢了就把那次点击废了 */
      if (g_lEdit != NULL && !g_lEdit->focused &&
          (g_lBtn == NULL || !WIDGET(g_lBtn)->focused)) FocusEdit(g_lEdit);
      RefreshLock();
    }
  } else {
    if ((tick & 3) == 1) SessionTick();
    if (((tick + 2) & 3) == 1) RefreshStatus();
    if (g_reloadFlashTicks > 0 && --g_reloadFlashTicks == 0 && g_btnReload != NULL) {
      SetTextW(g_btnReload, L"重载配置");
    }
    WarnTick();
    ModelsTick();                       /* 距离休息不足 warn_minutes 时弹倒计时小窗 */
    /* 分辨率/DPI 变了（或用户把窗口拖出屏幕）时把状态窗口重新贴回右下角 */
    if ((tick & 7) == 3 && g_sdlWnd && !g_hidden) {
      StWinRect rc, wa;
      if (StWinGetRect(g_sdlWnd, &rc) && StWinWorkArea(g_sdlWnd, &wa)) {
        if (rc.x < wa.x || rc.y < wa.y ||
            rc.x + rc.w > wa.x + wa.w || rc.y + rc.h > wa.y + wa.h) {
          PlaceStatusWindow();          /* 分辨率/DPI 变了或被拖出屏幕：贴回右下角 */
        }
      }
    }
  }

  W = g_win ? g_win->w : 0;
  H = g_win ? g_win->h : 0;
  if (W > 0 && H > 0 && (W != g_lastW || H != g_lastH)) LayoutPage(g_page);

  if (g_hidden && (tick % 5) == 1) TrayUpdateTip();

  return RET_REPEAT;
}

/* ---------------- 锁屏（由界面层实现） ---------------- */
int LockIsActive(void) {
  return g_locked != 0;
}

void LockBegin(LONGLONG breakMs, const WCHAR* reason) {
  if (g_locked) return;

  {
    LONGLONG now = (LONGLONG)StNowMs();
    InterlockedExchange64(&g_lockStartTick, now);
    InterlockedExchange64(&g_lockEndTick, now + breakMs);
  }
  InterlockedExchange(&g_wrongCount, 0);
  InterlockedExchange(&g_locked, 1);
  g_bad = 0;
  g_topCnt = 0;
  StringCchCopyW(g_reason, 256, reason ? reason : L"");
  StringCchCopyW(g_hint, 256, L"时间未到，如需提前解锁请输入密码");

  HooksSetLocked(1);
  LogEventW(L"触发锁屏：已使用 %lld 分钟，强制休息 %lld 分钟",
            g_usageMs / 60000, breakMs / 60000);

  g_wasHidden = g_hidden;
  if (g_hidden) TrayRemove();
  g_warnOnTop = 0;   /* 锁屏自己会置顶，退出全屏时恢复普通层级 */

  /* 如果用户正在设置界面（窗口被放大过），先按状态窗口尺寸收回来再锁屏，
     这样 ExitFullscreen 恢复的才是状态窗口大小，而不是那张大表单的尺寸 */
  if (g_page == PAGE_SETTINGS || g_page == PAGE_ADVANCED) {
    SaveDraftIfDirty();
    SetCancelArmed(0);
    ResizeWindowTo(STATUS_W, STATUS_H);
    LogEventW(L"锁屏时自动退出家长设置界面（未保存的改动存为草稿）");
  }

  SwitchPage(PAGE_LOCK);
  EnterFullscreen();
  widget_set_text_utf8(g_lEdit, "");
  FocusEdit(g_lEdit);
  RefreshLock();
}

void LockEnd(int autoUnlock) {
  LONGLONG len;
  if (!g_locked) return;

  InterlockedExchange(&g_locked, 0);
  HooksSetLocked(0);
  StWinClipRect(NULL);

  SwitchPage(PAGE_STATUS);
  ExitFullscreen();

  /* 提前解锁扣时的规则在 core/policy.c（有单测）：没休完的休息从下一次时长里扣，
     但不低于 5 分钟下限 */
  len = StPolicyNextSessionMs(g_cfg.session_minutes, g_cfg.penalty,
                              g_pendingPenaltyMs, 5 * 60000);

  if (g_wasHidden) {
    if (g_sdlWnd) StWinShow(g_sdlWnd, 0);
    g_hidden = 1;
    TrayAdd();
  } else {
    g_hidden = 0;
    if (g_sdlWnd) {
      StWinShow(g_sdlWnd, 1);
      StWinRaise(g_sdlWnd);
    }
  }

  SessionReset(len, autoUnlock ? L"休息结束自动解锁" : L"密码提前解锁");
  RefreshStatus();
}

/* ---------------- 对外接口 ---------------- */
/* ---------------- AWTK 自己的日志 -> activity.log ----------------
   AWTK/SDL 在初始化失败时只会用它自己的 log 输出原因（例如
   "Window could not be created! SDL_Error: ..."）。把它接到我们的日志里，
   远程机器上"启动就没了"才有据可查。只收警告和错误，避免刷屏。 */
static ret_t AwtkLogHook(void* ctx, tk_log_level_t level, const char* format, va_list ap) {
  char buf[1024];
  WCHAR wbuf[1024];
  (void)ctx;
  if (format == NULL) return RET_OK;
  if (level < LOG_LEVEL_WARN) return RET_OK;
  _vsnprintf(buf, sizeof(buf) - 1, format, ap);
  buf[sizeof(buf) - 1] = 0;
  wbuf[0] = 0;
  Utf8ToW(buf, wbuf, (int)(sizeof(wbuf) / sizeof(WCHAR)));
  LogEventW(L"[AWTK %s] %s", (level == LOG_LEVEL_ERROR) ? L"错误" : L"警告", wbuf);
  return RET_OK;
}

int UiInit(void) {
  char root[MAX_PATH];

#ifdef WITH_NANOVG_SOFT
  /* 软件渲染构建（没有 OpenGL 也能跑）：强制 SDL 只用纯软件渲染器，
     不去尝试 D3D/OpenGL 加速路径，避免在没有显卡驱动支持的机器上
     触发驱动初始化甚至崩溃。必须在 tk_init 之前设置。 */
  SetEnvironmentVariableW(L"SDL_RENDER_DRIVER", L"software");
  SetEnvironmentVariableW(L"SDL_FRAMEBUFFER_ACCELERATION", L"0");
#endif

  /* 把 AWTK/SDL 自己的日志接到 activity.log 里（只收警告和错误）。
     远程机器上"启动就没了"时，SDL/OpenGL 的失败原因只有 AWTK 自己知道。 */
  log_set_hook(AwtkLogHook, NULL);

  pick_res_root(root, sizeof(root));
  log_set_log_level(LOG_LEVEL_WARN);
  SetInitStage(L"界面：定位资源目录");
  LogUtf8(root);

  /* 关键界面资源自检：程序目录里缺 res 时把缺哪个文件写清楚
     （绿色包没解压全、或安装时被杀毒软件拦了，都会表现成"界面起不来"） */
  {
    WCHAR stylePath[MAX_PATH];
    WCHAR resDir[MAX_PATH];
    StringCchCopyW(resDir, MAX_PATH, g_baseDir);
    StringCchCatW(resDir, MAX_PATH, L"\\res");
    StringCchCopyW(stylePath, MAX_PATH, resDir);
    StringCchCatW(stylePath, MAX_PATH, L"\\assets\\default\\raw\\styles\\default.bin");
    if (GetFileAttributesW(stylePath) == INVALID_FILE_ATTRIBUTES) {
      LogEventW(L"界面资源自检：%s\\assets\\default\\raw\\styles\\default.bin 不存在！"
                L"（绿色包没解压全，或被杀毒软件拦掉了）", resDir);
    } else {
      LogEventW(L"界面资源自检：主题文件存在");
    }
  }

  /* tk_init 里 SDL 会把窗口直接建成可见的；挂上 CBT 钩子抢在创建那一刻摘掉 WS_VISIBLE，
     等我们布局好（右下角）并决定显示时再显示，避免启动瞬间闪一下。 */
  HideOnCreateBegin();

  SetInitStage(L"界面：tk_pre_init");
  tk_pre_init();

  SetInitStage(L"界面：tk_init（创建窗口，需要可用 OpenGL 3）");
  if (tk_init(STATUS_W, STATUS_H, APP_DESKTOP, "ScreenTime", root) != RET_OK) {
    HideOnCreateEnd();
    LogEventW(L"AWTK 初始化失败（tk_init 返回失败，多半是窗口/OpenGL 创建不出来）");
    return 0;
  }
  HideOnCreateEnd();
  SetInitStage(L"界面：tk_init 成功，加载主题资源");

  if (assets_init() != RET_OK) {
    LogEventW(L"AWTK 资源初始化失败（res 目录不完整？）");
    return 0;
  }
  SetInitStage(L"界面：加载中文字体");
  load_cjk_font();
  log_set_log_level(LOG_LEVEL_ERROR);
  window_manager_set_cursor(window_manager(), "cursor");

  /* 图标：优先 exe 同级的 ScreenTime.ico，拿不到就退到系统盾牌（退到哪是接缝里的事；
     POSIX 实现返回 NULL 并且能力位 0）。Windows 实现里 LoadIconW 取系统图标时
     hInstance 必须传 NULL，传自己的模块句柄会拿到 NULL，托盘上就只剩一个白方块。 */
  {
    WCHAR ico[MAX_PATH];
    char  icoU[512];
    StringCchCopyW(ico, MAX_PATH, g_baseDir);
    StringCchCatW(ico, MAX_PATH, L"\\ScreenTime.ico");
    if (WToUtf8(ico, icoU, (int)sizeof(icoU))) g_appIcon = StWinIconLoad(icoU);
  }
  /* 启动时把窗口相关的能力位打一一行日志：Linux 上排查"为什么没托盘"
     第一眼就得看见，不要去猜。 */
  LogEventW(L"窗口能力：图标=%d 托盘=%d 置顶=%d 光标限制=%d 前台=%d 端点=%d 菜单=%d",
            StWinHasFeature(ST_WIN_FEAT_ICON), StWinHasFeature(ST_WIN_FEAT_TRAY),
            StWinHasFeature(ST_WIN_FEAT_TOPMOST), StWinHasFeature(ST_WIN_FEAT_CLIP),
            StWinHasFeature(ST_WIN_FEAT_FOREGROUND), StWinHasFeature(ST_WIN_FEAT_AUX),
            StWinHasFeature(ST_WIN_FEAT_MENU));
  /* 同样内容再来一条 ASCII 的：CI 的 smoke 脚本只能 ASCII 比对应试（日志本体是
     UTF-8 中文，跨终端比对老出问题），这一行就是"窗口接缝真的跑起来了"的钉。 */
  LogEventW(L"window caps: icon=%d tray=%d topmost=%d clip=%d fg=%d aux=%d menu=%d",
            StWinHasFeature(ST_WIN_FEAT_ICON), StWinHasFeature(ST_WIN_FEAT_TRAY),
            StWinHasFeature(ST_WIN_FEAT_TOPMOST), StWinHasFeature(ST_WIN_FEAT_CLIP),
            StWinHasFeature(ST_WIN_FEAT_FOREGROUND), StWinHasFeature(ST_WIN_FEAT_AUX),
            StWinHasFeature(ST_WIN_FEAT_MENU));
  LogEventW(L"托盘/窗口图标：%s", g_appIcon ? L"已加载" : L"没有");

  AuxCreate();

  g_win = window_create(NULL, 0, 0, 0, 0);
  if (g_win == NULL) {
    LogEventW(L"AWTK 窗口创建失败");
    return 0;
  }
  window_manager_open_window(window_manager(), g_win);
  widget_on(window_manager(), EVT_REQUEST_QUIT_APP, OnQuitRequest, NULL);

  HookSdlWindow();
  /* 先藏起来再做后面的布局：CBT 钩子只保证"创建时在屏幕外"，
     而 PlaceStatusWindow 会把窗口挪到右下角，那一下仍然会被看到。 */
  if (g_sdlWnd) StWinShow(g_sdlWnd, 0);
  FixWindowFrame();

  BuildStatusPage();
  BuildParentPage();
  BuildLockPage();
  BuildSettingsPage();
  BuildAdvancedPage();
  BuildWarnPage();
  BuildPresetsPage();
  BuildModelsPage();
  SwitchPage(PAGE_STATUS);
  PlaceStatusWindow();
  RefreshStatus();

  widget_on(WIDGET(g_win), EVT_KEY_DOWN, OnWinKey, NULL);

  /* 窗口已经建好并摆到右下角了，这里才决定要不要显示出来 */
  if (g_cfg.start_hidden) {
    g_hidden = 1;              /* 窗口从建好起就是隐藏的，这里只是记账 + 上托盘 */
    TrayAdd();
    LogEventW(L"启动隐藏：窗口全程未出现在屏幕上（无闪烁）");
  } else if (g_sdlWnd) {
    if (g_win) widget_invalidate_force(g_win, NULL);
    StWinShow(g_sdlWnd, 1);
    StWinRaise(g_sdlWnd);
    LogEventW(L"启动显示：窗口已贴到右下角");
  }

  {
    native_window_info_t ni;
    if (native_window_get_info(TheNativeWindow(), &ni) == RET_OK) {
      LogEventW(L"AWTK 窗口 %d x %d（缩放 %.2f）", ni.w, ni.h, ni.ratio);
      if (ni.ratio > 0.1 && ni.ratio < 8.0) g_scale = ni.ratio;
    }
  }
  LogEventW(L"界面版本 %s（设置页 %d x %d 逻辑像素，缩放 %.2f）",
            ST_VERSION, ST_W, ST_H, g_scale);

  timer_add(OnTimer, NULL, 250);
  return 1;
}

void UiRun(void) {
  tk_run();
}

#ifdef ST_UI_PREVIEW
/* 预览壳专用的跳页入口（见 ui.h）。只用来验证界面，正式构建里没有这段。 */
void UiGoto(StPageId page) {
  switch (page) {
    case ST_PAGE_LOCK:
      LockBegin((LONGLONG)g_cfg.break_minutes * 60000, L"预览：强制休息");
      break;
    case ST_PAGE_SETTINGS:
      EnterSettings();
      break;
    case ST_PAGE_ADVANCED:
      EnterSettings();
      SwitchPage(PAGE_ADVANCED);
      break;
    case ST_PAGE_PRESETS:
      EnterSettings();
      SwitchPage(PAGE_PRESETS);
      break;
    case ST_PAGE_MODELS:
      EnterSettings();
      SwitchPage(PAGE_MODELS);
      break;
    case ST_PAGE_WARN:
      g_usageMs = g_sessionLenMs - 150000;  /* 剩 2:30，正落在提醒窗口里 */
      WarnTick();
      break;
    case ST_PAGE_PARENT:
      DoParent();
      break;
    default:
      SwitchPage(PAGE_STATUS);
      break;
  }
  if (g_win) widget_invalidate_force(g_win, NULL);
}

/* 预览壳专用：把键盘焦点强行放在某个控件上，截图才能看到焦点环。
   锁屏遮住窗口时鼠标点不进去，只能这样验 4.4（焦点指示是否清楚）。 */void UiPreviewFocus(const char* which, const char* state) {
  widget_t* w = NULL;
  if (which == NULL || which[0] == 0) return;
  if (!strcmp(which, "settings_val"))         w = g_rowVal[0];
  else if (!strcmp(which, "settings_minus"))  w = g_rowMinus[0];
  else if (!strcmp(which, "settings_switch")) w = g_rowBtn[0];
  else if (!strcmp(which, "settings_save"))   w = g_sBtnSave;
  else if (!strcmp(which, "settings_default")) w = g_sBtnDefault;
  else if (!strcmp(which, "adv_url"))         w = g_aUrlEdit;
  else if (!strcmp(which, "adv_key"))         w = g_aKeyEdit;
  else if (!strcmp(which, "adv_pw1"))         w = g_aPw1Edit;
  else if (!strcmp(which, "adv_presets"))     w = g_aBtnPresets;
  else if (!strcmp(which, "adv_models"))      w = g_aBtnModels;
  else if (!strcmp(which, "models_fetch"))    w = g_mFetch;
  else if (!strcmp(which, "presets_first"))   w = g_pBtn[0];
  else if (!strcmp(which, "parent_edit"))     w = g_pEdit;
  else if (!strcmp(which, "status_rest"))     w = g_btnRest;
  else if (!strcmp(which, "status_reload"))   w = g_btnReload;
  else if (!strcmp(which, "status_parent"))   w = g_btnParent;
  if (w == NULL) { LogEventW(L"预览焦点：没找到这个名字的控件"); return; }
  /* 不走 FocusEdit：那个会叫输入法，按钮不需要 */
  widget_set_focused(w, TRUE);
  /* ST_STATE=over/pressed/focused：鼠标进不来的时候（锁屏盖着窗口）只能强行
     把控件置成某一态，用截图确认 hover / 按压 / 焦点环真的画出来了 */
  if (state != NULL && state[0] != 0) widget_set_state(w, state);
  PreviewLogFocus(which);
}
#endif

void UiShutdown(void) {
  TrayRemove();
  StWinClipRect(NULL);
  tk_exit();
}
