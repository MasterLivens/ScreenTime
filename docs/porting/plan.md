# ScreenTime 跨平台移植计划（Windows / Linux / macOS）

状态：计划。代码还没开始拆。
写这份文档的原因：`README.md §10` 那张表说明"Linux 编不过"不是缺 CI，是**没有平台抽象层**
（`src/` 里 255 处 Win32 调用点、链接 10 个 Windows 库、零 `#ifdef` 边界）。
这份文档把它拆成可以一步一步做、每一步 CI 都能守住的状态。

---

## 0. 先说清"全部跨平台"能做到什么程度

三个平台的**产品能力不等价**，这是操作系统限制，不是实现难度：

| 能力 | Windows | Linux / X11 | Linux / Wayland | macOS |
| --- | --- | --- | --- | --- |
| 计时、空闲判定 | ✅ | ✅（`XScreenSaver` 空闲毫秒数） | ⚠ 只能靠输入事件采样 | ✅（`CGSession`/`NSEvent` 全局监听） |
| 截图 + 送视觉接口 | ✅ GDI | ✅ `XGetImage` | ⚠ 需 PipeWire/portal | ✅ 需"屏幕录制"授权 |
| 键盘/鼠标低级监听 | ✅ `WH_KEYBOARD_LL` | ✅ X11 record/XInput | ❌ 合成器不允许 | ⚠ 需"辅助功能"授权，用户必须手点 |
| 锁屏（全屏覆盖 + 抓键盘 + 剪掉鼠标） | ✅ 已实现 | ✅ `XGrabKeyboard` + override-redirect 全屏窗 | ❌ | ❌（事件注入与窗口层级受限） |
| 屏蔽 Win/Alt+Tab 之类快捷键 | ✅ | ✅（X11 下与锁屏同源） | ❌ | ❌ |
| 托盘图标 | ✅ `Shell_NotifyIcon` | ✅ SNI（KDE/XFCE/Cinnamon 通用；GNOME 要装扩展） | ⚠ 同左 | ✅ `NSStatusItem` |
| 检测"正在放视频" | ✅ WASAPI/PDH | ✅ PulseAudio sink input | ⚠ | ✅ CoreAudio |

**结论**：`Linux/X11` 可以做到与 Windows 等价的完整功能；`Wayland` 和 `macOS` 只能做
"计时 + 提醒 + 截图识别"，**做不到真正的锁屏**。好消息是本项目的威胁模型本来就不是安全边界
（`README.md §1`：被约束者进任务管理器就能结束进程），所以"尽力遮挡 + 可被杀掉"在 Linux/
macOS 上与 Windows 现有强度是同一档次——只是必须把降级写清楚，不能假装等价。

---

## 1. 目标结构（唯一一件必须做对的事：边界只有一道）

```
src/
  core/                 无平台依赖，纯逻辑，三平台同一份编译
    session.c           会话/剩余时间/warn 时刻表/空闲判定的时间数学
    policy.c            密码错误加时、允许提前解锁、强制休息策略
    config_schema.c     配置项的默认值/范围/迁移（不含加解密）
    model_list.c        /models 返回的 JSON 解析与挑选
    presets.c           14 个预置接口表
    tokens.c            设计令牌 + 对比度计算（UI 与测试共用）
  platform/
    platform.h          唯一的平台接口，永不 include windows.h
    common/             可移植的部分：路径、时间、文件、ini 解析
    win32/              现有代码搬进来，不改行为
      capture_gdi.c  hooks_ll.c  tray_win32.c  window_win32.c
      crypto_cng.c   http_winhttp.c  media_wasapi.c  ipc_singleinstance.c
    posix/              clock_gettime / pthread / flock 单实例 / ~/.config 路径
    linux/              capture_x11.c  hooks_x11.c  lock_x11.c  tray_sni.c
                        crypto_mbedtls.c  http_curl.c  idle_xss.c  media_pulse.c
    macos/              capture_cg.m  hooks_cgeventtap.m  media_coreaudio.m
                        crypto_mbedtls.c  http_curl.c  idle_macos.m
  ui_awtk.c             只调 platform.h + AWTK（AWTK 自己已经是跨平台的）
```

### 接口长什么样（`platform.h` 的关键几组）

```c
typedef struct StPlatform {
  /* 生命周期与进程 */
  int  (*singleInstanceLock)(const char* id);         /* Win: CreateMutexW / POSIX: flock */
  void (*requestShowExisting)(const char* id);        /* Win: WM_SHOWREQ / POSIX: unix socket */
  /* 输入与空闲 */
  void (*inputHooksInstall)(void);
  void (*inputHooksSetLocked)(int locked);
  LONGLONG (*idleMs)(void);
  /* 锁屏 */
  int  (*grabInput)(void);  void (*ungrabInput)(void);
  void (*fullscreenTopmost)(void);  void (*clipPointer)(void);
  /* 截图 / 网络 / 加解密 */
  int  (*grabScreen)(StImage* out);
  int  (*httpPostJson)(const char* url, const char* body, StHttp* out);
  int  (*deriveKey)(const uint8_t* pass, const uint8_t* salt, uint8_t* out32);  /* PBKDF2 */
  int  (*aesCbc)(int enc, const uint8_t* key, const uint8_t* iv, ...);
  /* 音频 / 媒体 */
  int  (*mediaPlaying)(void);
} StPlatform;
extern const StPlatform* P;    /* 启动时按平台绑定 */
```

### Win32 → 目标的映射（255 处调用点的去向）

| 现在 | 用在哪 | Linux 换成 | macOS 换成 |
| --- | --- | --- | --- |
| `SetWindowPos`/`FindWindowW`/`SetForegroundWindow` | 贴右下角、置顶、抢前台 | SDL2 窗口属性 + `_NET_WM_STATE_ABOVE`（AWTK 已经用 SDL） | `NSWindow` level |
| `Shell_NotifyIcon` | 托盘 | StatusNotifierItem（D-Bus） | `NSStatusItem` |
| `ClipCursor` | 锁屏时钉住鼠标 | `XGrabPointer` | 尽力（`CGWarpMouseCursorPosition`） |
| `WH_KEYBOARD_LL` / `WH_MOUSE_LL` | 空闲计时、屏蔽快捷键 | X11 record extension / XInput2 | `CGEventTap`（需授权） |
| `BitBlt` + GDI+ PNG | 截图识别 | `XGetImage` + `stb_image_write`（AWTK 已带） | `CGWindowListCreateImage` |
| CNG `BCrypt*`（AES-CBC / PBKDF2） | config.dat、家长密码 | **mbedtls（AWTK 自带 `3rd/mbedtls`）** | 同左 |
| WinHTTP | 视觉接口、`/models` | libcurl 或 mbedtls HTTPS | 同左 |
| WASAPI / PDH | 检测视频播放 | PulseAudio sink input 计数 | CoreAudio `kAudioHardwarePropertyDeviceIsAlive` + 电流 |
| 注册表 Run 键、隐藏属性 | 自启、配置隐藏 | `~/.config/autostart/*.desktop` + `chmod 600` | `~/Library/LaunchAgents` |
| `CreateMutexW` | 单实例 | `flock` | `flock` |
| `GetTickCount64` / `QueryPerformanceCounter` | 计时 | `clock_gettime(CLOCK_MONOTONIC)` | 同左 |

**注意两个坑**（写在这里免得将来踩）：
1. `config.dat` 的格式**不能变**：AES-256-CBC + PKCS7、PBKDF2 的迭代次数与 salt 编码必须和
   CNG 版本逐字节一致，否则老用户的家长密码全丢。换 mbedtls 时第一件事是写一个
   "Windows 加密 → Linux 解密"的往返测试。
2. 空闲判定语义要对齐：Windows 用 `LASTINPUTINFO`（毫秒），X11 用 XScreenSaver 的
   `idletime`（秒）→ 精度差 1000 倍，阈值判断要统一在 `core/session.c` 里做。

---

## 2. 分阶段（每阶段都有 CI 门，不给"编不过"留活口）

| 阶段 | 做什么 | CI 门（新增/改动） | 预期 |
| --- | --- | --- | --- |
| **P0** | 把 `session/policy/model_list/presets/tokens` 从 `ui_awtk.c`、`config.c` 里抽到 `src/core/`（只搬纯逻辑，不改行为） | 新增 `test/unit/`（断言式）：时间数学、warn 时刻表、密码加时、`/models` 解析；**在 ubuntu/windows/macos 三平台都跑** | 三平台跑同一套测试变绿；UI 行为不变 |
| **P1** | 构建改成 CMake 为主（`CMakeLists.txt` 已有雏形），`build.ps1` 退化成包装脚本 | 三平台 `cmake --build` 出 `libst_core.a` / `st_core.lib` | Linux/macOS 至少能编 core |
| **P2** | `platform/common` + `platform/posix`：路径、单调时钟、线程、flock 单实例 | `test/unit` 加路径/时间/文件往返 | 同上 |
| **P3** | 加解密与 HTTP 换 mbedtls/curl，CNG/WinHTTP 移到 `platform/win32/` | **跨平台加解密往返测试**（Windows 加密的 config.dat 能在 Linux 解开） | config 兼容性有保证 |
| **P4** | UI 层去 Win32：窗口位置/置顶/托盘/最小化全走 `platform.h` | ubuntu 上编 `st_ui`（AWTK 已能编）；UI 快照回归（见下） | Linux 出现窗口 |
| **P5** | 截图 + 视觉接口 | `test/integration`：抓一张屏、断言尺寸非零、PNG 能被解码 | 截图链路可用 |
| **P6** | 输入监听 + 空闲 + 锁屏（`XGrabKeyboard` + override-redirect）；Wayland 显式降级 | `test/integration --locked`：锁屏窗存在、按键被吞、超时自动解锁 | 完整功能 |
| **P7** | 媒体检测（PulseAudio/CoreAudio） | 单测只测判定逻辑（注入假数据） | 完整功能 |
| **P8** | 安装/自启/卸载/打包：Windows 保留 Inno；Linux 出 deb + AppImage；macOS 出 .app + LaunchAgent | CI 产 artifact 三平台 | 可交付 |

**移植棘轮（P0 就能加，很便宜）**：CI 统计源码里的 Win32 引用数，只准降不准升：

```
grep -rEo '#include <windows\.h>|CreateFile[AW]?\(|SetWindowPos|BitBlt|BCrypt[A-Za-z]+\(' src \
  | wc -l        # 记进 docs/porting/ratchet.txt，比上一次大就 fail
```
这样"跨平台"就不是一个一次性大改，而是一条只会往下走的曲线。

**UI 快照回归**（P4 之后才有意义）：预览壳加 `--snapshot <png>`，用 AWTK 自己的 vgcanvas
把界面画进 bitmap（不依赖 Win32 `PrintWindow`），Linux 上 `SDL_VIDEODRIVER=dummy` 也能出图；
和基线 PNG 做像素差异（阈值内通过）。这样 `docs/ixd/walkthrough` 里的 hover/焦点环这类
"必须看得见才算改完"的东西就有自动化证据。

---

## 3. 需要产品侧先定的三件事（定了我才好动手，因为会影响接口形状）

1. **Wayland / macOS 的降级接受到什么程度？**
   A. 接受"只计时 + 提醒 + 识别，不锁屏"（我按这个写文档和代码）
   B. 必须锁屏 → 那 Linux 上就**只支持 X11**，Wayland 会话直接拒绝启动并提示切换；macOS 放弃
2. **Linux 目标发行版与打包形态**：只保证 Ubuntu 22.04/24.04（X11），产物 deb 还是 AppImage？
   要不要顺带支持 Debian 12 / Fedora？（影响 GTK/SNI/Pulse vs PipeWire 的取舍）
3. **P0 的验收口径**：我建议 P0 只做"抽 core + 单元测试 + 棘轮"，一次提交，UI 与行为完全不变。
   要按这个来吗？还是你想先看 P3（加解密跨平台）这个最危险的点先被证明？
