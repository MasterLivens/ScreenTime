/* 窗口控制的 POSIX 实现 —— P4 还没做完，这里是有意的空实现，不是"忘了写"。
 *
 * 为什么现在全返回 0（不支持）：Linux/macOS 上这几件事没有现成的、无依赖的做法。
 *   · 置顶/全屏遮挡：X11 要 _NET_WM_STATE_ABOVE（需要 libX11/WM 配合，而且合成器
 *     可能不认），Wayland 要 layer-shell（zwlr_layer_shell_v1），macOS 要 NSWindow
 *     level —— 都得引入平台依赖，不能在接缝里糊一层 API 就当支持了。
 *   · 光标限制（锁屏用）：X11 有 XGrabPointer，Wayland 客户端**不能**限制指针。
 *   · 强行前台 + 键盘焦点：Wayland 刻意禁止抢焦点（焦点 stealing 是安全边界）。
 *   · 托盘：Linux 桌面靠 StatusNotifierItem（D-Bus，KDE/GNOME 扩展），Wayland 本身
 *     没托盘规范，macOS 是 NSStatusItem。接 D-Bus 是个单独的依赖，P6 统一讨论。
 *   · 跨进程"再开一次就显示窗口"：Windows 靠窗口类别名 FindWindow + PostMessage，
 *     POSIX 上没有对应物；真要做得换一个端点（本地 socket / D-Bus 方法）。
 *   · 窗口图标：X11 靠 _NET_WM_ICON，Wayland xdg-toplevel 没图标概念（图标由
 *     .desktop 文件匹配），所以没有统一语义。
 * 所以界面层必须先问 StWinHasFeature()，然后按能力降级 + 在日志里写清楚，
 * 而不是假设这些调用会成功。真正的实现见 docs/porting/plan.md 的 P4（含 Wayland
 * Tier A layer-shell / Tier B GNOME 锁屏回退的方案）。
 *
 * 这段代码在所有非 Windows 平台上都会被编译并链接（core-tests 的 Linux/macOS job
 * 就跑在这上面），所以它必须是可编译的、诚实的 0，而不是缺失的符号。
 */
#include <stddef.h>       /* NULL：这个文件以前只用 return 0，第二刀开始返回 NULL 就得带上 */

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

/* 托盘 / 消息端点 / 菜单 / 图标：同样是诚实的不支持（见开头）。
   返回 NULL/-1/0 会让界面层走降级分支，不会“看着有托盘其实点不动”。 */
StAux StAuxCreate(const char *classUtf8, const char *titleUtf8, StAuxHandler fn, void *ctx)
{ (void)classUtf8; (void)titleUtf8; (void)fn; (void)ctx; return NULL; }
void StAuxDestroy(StAux aux) { (void)aux; }
int StAuxSendToClass(const char *classUtf8, int what, int value)
{ (void)classUtf8; (void)what; (void)value; return 0; }
StTray StTrayCreate(StAux aux, const char *tipUtf8, StWinIcon icon)
{ (void)aux; (void)tipUtf8; (void)icon; return NULL; }
int StTraySetVisible(StTray t, int visible) { (void)t; (void)visible; return 0; }
int StTraySetTip(StTray t, const char *tipUtf8) { (void)t; (void)tipUtf8; return 0; }
int StTrayNotify(StTray t, const char *titleUtf8, const char *textUtf8)
{ (void)t; (void)titleUtf8; (void)textUtf8; return 0; }
void StTrayDestroy(StTray t) { (void)t; }
StMenu StMenuCreate(void) { return NULL; }
int StMenuAddItem(StMenu m, int id, const char *labelUtf8)
{ (void)m; (void)id; (void)labelUtf8; return 0; }
int StMenuAddSeparator(StMenu m) { (void)m; return 0; }
int StMenuTrack(StMenu m, int x, int y, StAux owner) { (void)m; (void)x; (void)y; (void)owner; return -1; }
void StMenuDestroy(StMenu m) { (void)m; }
StWinIcon StWinIconLoad(const char *pathUtf8) { (void)pathUtf8; return NULL; }
void StWinIconDestroy(StWinIcon ic) { (void)ic; }
int StWinSetIcon(StWin w, StWinIcon ic) { (void)w; (void)ic; return 0; }
