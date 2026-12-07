/* 窗口接缝的测试（P4）。
 *
 * 分两层：
 *  1) 所有平台都跑的：空句柄不能崩、能力查询返回值合法、按类别名找不到时返回 NULL。
 *  2) 只在 Windows 跑的：真建一个不可见的窗口，验证几何/置顶/按类别名查找真的生效。
 *     （光"能编译"证明不了接缝是对的，而 Linux 那半边现在是诚实的空实现。）
 */
#ifdef _WIN32
#  include <windows.h>
#endif

#include <string.h>

#include "tinytest.h"
#include "platform/window.h"

#ifdef _WIN32
#  define kTestClassA "StWindowProbeClass"
#  define kTestClassW L"StWindowProbeClass"

static LRESULT CALLBACK ProbeProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcW(h, m, w, l);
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
    TT_OK(StWinFindByClass(NULL) == NULL, "类别名为空：找不到");
    TT_OK(StWinFindByClass("NoSuchWindowClassAnywhere.invalid") == NULL, "没有的类别名：找不到");
    (void)StWinClipRect(NULL);                  /* 解除限制，任何状态都该安全 */
    TT_OK(StWinHasFeature(ST_WIN_FEAT_TRAY) == 0 || StWinHasFeature(ST_WIN_FEAT_TRAY) == 1,
          "能力查询只返回 0/1");
    TT_OK(StWinHasFeature(1 << 20) == 0, "没定义的能力返回 0");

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
            TT_EQI(StWinPostUserMessage(NULL, 0x1000), 0, "空句柄投递消息：失败");
            TT_OK(StWinSetTopmost((StWin)h, 1), "置顶");
            TT_OK(StWinSetTopmost((StWin)h, 0), "取消置顶");
            TT_OK(StWinSetFramePlain((StWin)h), "去掉最大化/拖边框");
            TT_OK(StWinSetInTaskbar((StWin)h, 0), "临时不进任务栏");
            TT_OK(StWinSetInTaskbar((StWin)h, 1), "再进任务栏");

            /* 单实例桥就是靠这个找已存在窗口的（main.c） */
            TT_OK(StWinFindByClass(kTestClassA) == (StWin)h, "按类别名能找到自己（单实例桥就靠这个）");

            TT_OK(StWinWorkArea((StWin)h, &r) && r.w > 0 && r.h > 0, "工作区尺寸是正的");
            {
                StWinRect vs;
                TT_OK(StWinVirtualScreen(&vs) && vs.w > 0, "虚拟屏尺寸是正的");
            }
            DestroyWindow(h);
        }
    }
#endif
}
