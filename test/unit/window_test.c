/* 窗口接缝的测试（P4）。
 *
 * 分两层：
 *  1) 所有平台都跑的：空句柄/空参数不能崩；**能力位和实际行为必须自洽** ——
 *     能力说没有的东西，实现就不能悄悄给你一个句柄（Linux 那半边是诚实的空实现，
 *     这条断言就是在钉"没有就是没有"，不是"我懒得实现"）。
 *  2) 只在 Windows 跑的：真建一个不可见的窗口/端点，验证几何、置顶、
 *     跨进程发事件（单实例那条路）真的生效。
 *     （光"能编译"证明不了接缝是对的。）
 */
#ifdef _WIN32
#  include <windows.h>
#endif

#include <string.h>

#include "tinytest.h"
#include "platform/window.h"

/* 跳平台都有的空处理：用在"能力说没有端点"那个分支上 */
static void AuxHandlerNoop(void *ctx, int what, int value)
{
    (void)ctx; (void)what; (void)value;
}

#ifdef _WIN32
#  define kTestClassA "StWindowProbeClass"
#  define kTestClassW L"StWindowProbeClass"
#  define kAuxClassA  "StAuxProbeClass"

static LRESULT CALLBACK ProbeProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcW(h, m, w, l);
}

/* 端点回调：记下收到的事件，主循环泵一下就会填上 */
static int g_auxGot = -1;
static int g_auxVal = -12345;
static void TestAuxHandler(void *ctx, int what, int value)
{
    (void)ctx;
    g_auxGot = what;
    g_auxVal = value;
}
#endif

void WindowTestsRun(void)
{
    StWinRect r;

    /* ---- 1) 任何平台：坏输入不能崩 ---- */
    TT_EQI(StWinGetRect(NULL, &r), 0, "空句柄取几何：失败而不是崩");
    TT_EQI(StWinSetRect(NULL, 0, 0, 10, 10, 0), 0, "空句柄改几何：失败");
    TT_EQI(StWinSetTopmost(NULL, 1), 0, "空句柄置顶：失败");
    TT_EQI(StWinCoverScreen(NULL, NULL), 0, "空参数占屏：失败");
    TT_EQI(StWinReleaseScreen(NULL, NULL), 0, "空参数撤屏：失败");
    TT_EQI(StWinIsMinimized(NULL), 0, "空句柄不算最小化");
    TT_EQI(StWinRaise(NULL), 0, "空句柄抢前台：失败");
    /* 工作区查询在 Windows 上是进程级的（不需要句柄），POSIX 那半边现在还不支持。
       所以这里只要求"不崩、语义自洽"：要么不支持，要么给正的尺寸。 */
    {
        int okw = StWinWorkArea(NULL, &r);
        TT_OK(okw == 0 || (okw == 1 && r.w > 0 && r.h > 0), "工作区：要么不支持，要么尺寸是正的");
    }
    (void)StWinClipRect(NULL);                  /* 解除限制，任何状态都该安全 */
    TT_OK(StWinHasFeature(ST_WIN_FEAT_TRAY) == 0 || StWinHasFeature(ST_WIN_FEAT_TRAY) == 1,
          "能力查询只返回 0/1");
    TT_OK(StWinHasFeature(1 << 20) == 0, "没定义的能力返回 0");

    /* 空参数：托盘/菜单/图标/端点都不能崩 */
    TT_EQI(StTraySetVisible(NULL, 1), 0, "空托盘改可见：失败");
    TT_EQI(StTraySetTip(NULL, "x"), 0, "空托盘改提示：失败");
    TT_EQI(StTrayNotify(NULL, "a", "b"), 0, "空托盘发气泡：失败");
    StTrayDestroy(NULL);
    TT_EQI(StMenuAddItem(NULL, 1, "x"), 0, "空菜单加项：失败");
    TT_EQI(StMenuAddSeparator(NULL), 0, "空菜单加分隔线：失败");
    StMenuDestroy(NULL);
    TT_EQI(StAuxSendToClass(NULL, ST_AUX_SHOWREQ, 0), 0, "端点名为空：发不出去");
    TT_EQI(StAuxSendToClass("NoSuchAuxClassAnywhere.invalid", ST_AUX_SHOWREQ, 0), 0,
           "没有的端点名：发不出去");
    StAuxDestroy(NULL);
    StWinIconDestroy(NULL);
    TT_EQI(StWinSetIcon(NULL, NULL), 0, "空句柄设图标：失败");

    /* 能力位和实现必须一致：这是"Linux 上降级是不是真的"的唯一机器可查的证据 */
    if (!StWinHasFeature(ST_WIN_FEAT_AUX)) {
        TT_OK(StAuxCreate("StShouldNotExistClass", "x", AuxHandlerNoop, NULL) == NULL,
              "能力说没有端点，就真建不出来");
    }
    if (!StWinHasFeature(ST_WIN_FEAT_MENU)) {
        TT_OK(StMenuCreate() == NULL, "能力说没有菜单，就真建不出来");
        TT_EQI(StMenuTrack(NULL, 0, 0, NULL), -1, "能力说没有菜单，Track 返回 -1");
    }
    if (!StWinHasFeature(ST_WIN_FEAT_TRAY)) {
        TT_OK(StTrayCreate(NULL, "x", NULL) == NULL, "能力说没有托盘，就真建不出来");
    }
    if (!StWinHasFeature(ST_WIN_FEAT_ICON)) {
        TT_OK(StWinIconLoad(NULL) == NULL, "能力说没有图标，就真加载不出来");
    }
    /* 没有端点就没托盘：任何平台都该这样（托盘图标总得有个收消息的主人） */
    TT_OK(StTrayCreate(NULL, "没有主人的托盘图标", NULL) == NULL, "没有端点：建不出托盘");

#ifdef _WIN32
    /* ---- 2) Windows：真窗口上验证语义 ---- */
    {
        WNDCLASSW wc;
        HWND h;
        HINSTANCE hi = GetModuleHandleW(NULL);
        static int registered = 0;

        if (!registered) {
            memset(&wc, 0, sizeof wc);
            wc.lpfnWndProc = ProbeProc;
            wc.hInstance = hi;
            wc.lpszClassName = kTestClassW;
            registered = RegisterClassW(&wc) != 0;
        }
        TT_OK(registered, "探针窗口类别注册成功");
        h = CreateWindowExW(0, kTestClassW, L"st window probe", WS_OVERLAPPED,
                            100, 120, 320, 240, NULL, NULL, hi, NULL);
        TT_OK(h != NULL, "建出不可见的探针窗口");
        if (h) {
            TT_OK(StWinGetRect((StWin)h, &r), "取几何成功");
            TT_EQI(r.w, 320, "宽度对得上");
            TT_EQI(r.h, 240, "高度对得上");

            TT_OK(StWinSetRect((StWin)h, 400, 300, 500, 400, 0), "改几何");
            TT_OK(StWinGetRect((StWin)h, &r), "改完再取");
            TT_EQI(r.x, 400, "x 生效");
            TT_EQI(r.y, 300, "y 生效");
            TT_EQI(r.w, 500, "新宽度生效");
            TT_OK(StWinIsMinimized((StWin)h) == 0, "没最小化");

            {
                StWinRect cr;
                TT_OK(StWinGetClientRect((StWin)h, &cr), "取客户区");
                TT_OK(cr.w > 0 && cr.w <= r.w, "客户区不大于窗口外框");
            }
            TT_OK(StWinSetPos((StWin)h, 150, 160, 0), "只挪位置");
            TT_OK(StWinGetRect((StWin)h, &r), "挪完再取");
            TT_EQI(r.x, 150, "只挪位置：x 变了");
            TT_EQI(r.w, 500, "只挪位置：宽度没动");
            TT_OK(StWinSetTopmost((StWin)h, 1), "置顶");
            TT_OK(StWinSetTopmost((StWin)h, 0), "取消置顶");
            TT_OK(StWinSetFramePlain((StWin)h), "去掉最大化/拖边框");
            TT_OK(StWinSetInTaskbar((StWin)h, 0), "临时不进任务栏");
            TT_OK(StWinSetInTaskbar((StWin)h, 1), "再进任务栏");

            /* 窗口图标：产品里靠这一步，SDL 建的窗口否则是张白纸 */
            {
                StWinIcon ic = StWinIconLoad(NULL);   /* NULL = 回退到系统图标 */
                TT_OK(ic != NULL, "Windows 上图标句柄拿得到（回退到系统图标）");
                TT_OK(StWinSetIcon((StWin)h, ic), "给窗口设图标");
                StWinIconDestroy(ic);
            }

            TT_OK(StWinWorkArea((StWin)h, &r) && r.w > 0 && r.h > 0, "工作区尺寸是正的");
            {
                StWinRect vs;
                TT_OK(StWinVirtualScreen(&vs) && vs.w > 0, "虚拟屏尺寸是正的");
            }
            DestroyWindow(h);
        }
    }

    /* ---- 3) Windows：端点 / 托盘 / 菜单 ---- */
    {
        StAux aux;
        int i;

        TT_EQI(StWinHasFeature(ST_WIN_FEAT_AUX), 1, "Windows 上能力说有端点");
        g_auxGot = -1;
        g_auxVal = -12345;
        aux = StAuxCreate(kAuxClassA, "st aux probe", TestAuxHandler, NULL);
        TT_OK(aux != NULL, "端点建得出来");
        if (aux) {
            /* 单实例那条路：第二个实例只拿一个名字，就能把事件送给已跑的实例。
               同进程里验一次全链路（找窗口 + 投递 + 回调），比只验 FindWindow 强。 */
            TT_EQI(StAuxSendToClass(kAuxClassA, ST_AUX_SHOWREQ, 7), 1, "同名端点能找到并投递");
            for (i = 0; i < 100 && g_auxGot < 0; i++) {
                MSG m;
                while (PeekMessageW(&m, NULL, 0, 0, TRUE)) DispatchMessageW(&m);
                if (g_auxGot < 0) Sleep(10);
            }
            TT_EQI(g_auxGot, ST_AUX_SHOWREQ, "端点把事件回调回来了");
            TT_EQI(g_auxVal, 7, "value 也带到了");

            /* 托盘：无人值守的构建机上不一定给得了托盘图标（没有交互桌面也算正常），
               所以"拿不到"不判失败，拿到了就把语义走一遍。 */
            {
                StTray t = StTrayCreate(aux, "单元测试用的托盘图标", NULL);
                if (t) {
                    TT_OK(StTraySetTip(t, "换过的提示"), "改托盘提示");
                    TT_OK(StTrayNotify(t, "单元测试", "这是一条气泡"), "托盘气泡");
                    TT_OK(StTraySetVisible(t, 0), "隐藏托盘图标");
                    TT_OK(StTraySetVisible(t, 1), "再显示托盘图标");
                    StTrayDestroy(t);
                    TT_OK(1, "托盘图标建好又销了（本机有交互桌面）");
                } else {
                    TT_OK(1, "本机没给托盘图标（无人值守的 CI 上这算正常）");
                }
            }

            /* 菜单：Track 要人点，测不了，那就测建/加/销；
               真正的"菜单能用"是产品里手测（test/smoke 之外）。 */
            {
                StMenu m = StMenuCreate();
                TT_OK(m != NULL, "菜单建得出来");
                if (m) {
                    TT_OK(StMenuAddItem(m, 210, "显示窗口"), "加一项");
                    TT_OK(StMenuAddSeparator(m), "加分隔线");
                    TT_OK(StMenuAddItem(m, 205, "家长设置（需密码）"), "再加一项");
                    StMenuDestroy(m);
                }
            }
            StAuxDestroy(aux);
            /* 销掉之后同名端点就不该再找到（类别注销了、窗口没了） */
            TT_EQI(StAuxSendToClass(kAuxClassA, ST_AUX_SHOWREQ, 0), 0, "端点销掉后就找不到了");
        }
    }
#endif
}
