/* 窗口控制的 POSIX 实现 —— P4 还没做完，这里是有意的空实现，不是"忘了写"。
 *
 * 为什么现在全返回 0（不支持）：Linux/macOS 上这几件事没有现成的、无依赖的做法。
 *   · 置顶/全屏遮挡：X11 要 _NET_WM_STATE_ABOVE（需要 libX11/WM 配合，而且合成器
 *     可能不认），Wayland 要 layer-shell（zwlr_layer_shell_v1），macOS 要 NSWindow
 *     level —— 都得引入平台依赖，不能在接缝里糊一层 API 就当支持了。
 *   · 光标限制（锁屏用）：X11 有 XGrabPointer，Wayland 客户端**不能**限制指针。
 *   · 强行前台 + 键盘焦点：Wayland 刻意禁止抢焦点（焦点 stealing 是安全边界）。
 * 所以界面层必须先问 StWinHasFeature()，然后按能力降级 + 在日志里写清楚，
 * 而不是假设这些调用会成功。真正的实现见 docs/porting/plan.md 的 P4（含 Wayland
 * Tier A layer-shell / Tier B GNOME 锁屏回退的方案）。
 *
 * 这段代码在所有非 Windows 平台上都会被编译并链接（core-tests 的 Linux/macOS job
 * 就跑在这上面），所以它必须是可编译的、诚实的 0，而不是缺失的符号。
 */
#include "platform/window.h"

int StWinHasFeature(int feature)
{
    (void)feature;
    return 0;                       /* 见上面那段：一个都还没实现 */
}

int StWinGetRect(StWin w, StWinRect *out) { (void)w; (void)out; return 0; }
int StWinGetClientRect(StWin w, StWinRect *out) { (void)w; (void)out; return 0; }
int StWinSetPos(StWin w, int x, int y, int activate)
{ (void)w; (void)x; (void)y; (void)activate; return 0; }
int StWinSetRect(StWin w, int x, int y, int w2, int h2, int activate)
{ (void)w; (void)x; (void)y; (void)w2; (void)h2; (void)activate; return 0; }
int StWinSetFramePlain(StWin w) { (void)w; return 0; }
int StWinWorkArea(StWin w, StWinRect *out) { (void)w; (void)out; return 0; }
int StWinVirtualScreen(StWinRect *out) { (void)out; return 0; }
int StWinIsMinimized(StWin w) { (void)w; return 0; }
int StWinRestore(StWin w) { (void)w; return 0; }
int StWinShow(StWin w, int show) { (void)w; (void)show; return 0; }
int StWinSetTopmost(StWin w, int on) { (void)w; (void)on; return 0; }
int StWinCoverScreen(StWin w, const StWinRect *r) { (void)w; (void)r; return 0; }
int StWinReleaseScreen(StWin w, const StWinRect *saved) { (void)w; (void)saved; return 0; }
StWin StWinForeground(void) { return 0; }
void StWinMakeProcessDpiAware(void) { }
int StWinSetInTaskbar(StWin w, int on) { (void)w; (void)on; return 0; }
int StWinRaise(StWin w) { (void)w; return 0; }
int StWinFocus(StWin w) { (void)w; return 0; }
int StWinClipRect(const StWinRect *r) { (void)r; return 0; }
int StWinPostUserMessage(StWin w, int messageId) { (void)w; (void)messageId; return 0; }
StWin StWinFindByClass(const char *classUtf8) { (void)classUtf8; return 0; }
