# ScreenTime 跨平台移植计划（Windows / Linux / macOS）

状态：**P0、P1、P3（加解密）、P3b（HTTP/HTTPS 一套）、P2c 大部分已做完；P4 开了第一刀**
（`src/core/` 拆出来了，三平台单测 + Win32 棘轮进了 CI；根 `CMakeLists.txt` 已是主构建；
`config.dat` 的加解密换成了 `src/core/crypto.c` + `src/core/blob.c`，和 CNG 字节级对过；
`src/platform/` 平台层已立起来，时钟/随机数/路径/文件（含隐藏属性）/线程/单实例/日志都走它；
出网只剩一套 socket+mbedTLS 实现，`src/` 里 WinHTTP 归零；窗口几何/置顶/前台/光标限制进了
`src/platform/window.h`）。剩下的：P2 尾巴（`util.c` 少量 Win32、注册表自启）、P4 尾巴（托盘 /
窗口过程子类化 / CBT 钩子）、然后 P5（截图）/P6（输入·锁屏·Wayland）/P7（媒体）/P8（打包）。
写这份文档的原因：`README.md §10` 那张表说明"Linux 编不过"不是缺 CI，是**没有平台抽象层**
（`src/` 里原本 444 处 Win32 引用，棘轮口径现在降到 **267**；`src/platform/` 是接缝本身，不计入总数但单独报数）。
这份文档把它拆成可以一步一步做、每一步 CI 都能守住的状态。

已定的三件事（产品侧决策，2026-12-07）：

1. **Wayland 必须支持锁屏** → 不拿"降级"当方案，而是按 §4 的三层做法实现（layer-shell 独占键盘 +
   shortcuts-inhibitor；GNOME 走系统锁兜底）。
2. **Linux 打包要出 `.deb` 和 AppImage** → 见 §5；先保证 Ubuntu 22.04/24.04。
3. **先做单元测试** → P0 已交付（见 §2）。

---

## 0. 先说清"全部跨平台"能做到什么程度

三个平台的**产品能力不等价**，这是操作系统限制，不是实现难度：

| 能力 | Windows | Linux / X11 | Linux / Wayland | macOS |
| --- | --- | --- | --- | --- |
| 计时、空闲判定 | ✅ | ✅（`XScreenSaver` 空闲毫秒数） | ✅ 按桌面：GNOME `Mutter.IdleMonitor`、KDE/wlroots `org_kde_kwin_idle`（见 §4.3） | ⚠ 需"辅助功能"授权，用户必须手点 |
| 截图 + 送视觉接口 | ✅ GDI | ✅ `XGetImage` | ⚠ xdg-desktop-portal `Screenshot` / `ScreenCast`+PipeWire（首次要用户同意） | ✅ 需"屏幕录制"授权 |
| 键盘/鼠标低级监听 | ✅ `WH_KEYBOARD_LL` | ✅ X11 record/XInput | ❌ 无全局监听（只能靠 idle 协议 + 自己的窗口事件） | ⚠ 需"辅助功能"授权，用户必须手点 |
| 锁屏（全屏覆盖 + 抓键盘 + 剪掉鼠标） | ✅ 已实现 | ✅ `XGrabKeyboard` + override-redirect 全屏窗 | ⚠ **可做，但分桌面**：KDE/wlroots 能用 layer-shell 独占键盘（§4.1）；GNOME 走系统锁兜底（§4.2） | ❌（事件注入与窗口层级受限） |
| 屏蔽 Win/Alt+Tab 之类快捷键 | ✅ | ✅（X11 下与锁屏同源） | ⚠ layer-shell `keyboard=exclusive` + `zwlr_shortcuts_inhibitor`（KDE/wlroots） | ❌ |
| 托盘图标 | ✅ `Shell_NotifyIcon` | ✅ SNI（KDE/XFCE/Cinnamon 通用；GNOME 要装扩展） | ⚠ 同左 | ✅ `NSStatusItem` |
| 检测"正在放视频" | ✅ WASAPI/PDH | ✅ PulseAudio sink input | ✅ 同一套（PipeWire 也走 Pulse API） | ✅ CoreAudio |

**结论**：`Linux/X11` 与 Windows 等价；`Wayland` 上锁屏**在 KDE / wlroots 系（Sway、Hyprland、COSMIC）
能做到接近等价**（自己的 layer-shell 锁屏层），在 GNOME 上做不到"自定义锁屏 UI"，只能用系统锁兜底；
`macOS` 做不到真正的锁屏。本项目的威胁模型本来就不是安全边界（`README.md §1`：被约束者进任务管理器
就能结束进程），所以"尽力遮挡 + 可被杀掉"在 Wayland 上与 Windows 现有强度是同一档次——但必须把
每个桌面的实际强度写清楚（§4.4），不能假装等价。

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

### Win32 → 目标的映射（现在这 421 处引用的去向）

| 现在 | 用在哪 | Linux 换成 | macOS 换成 |
| --- | --- | --- | --- |
| `SetWindowPos`/`FindWindowW`/`SetForegroundWindow` | 贴右下角、置顶、抢前台 | SDL2 窗口属性 + `_NET_WM_STATE_ABOVE`（AWTK 已经用 SDL） | `NSWindow` level |
| `Shell_NotifyIcon` | 托盘 | StatusNotifierItem（D-Bus） | `NSStatusItem` |
| `ClipCursor` | 锁屏时钉住鼠标 | `XGrabPointer` | 尽力（`CGWarpMouseCursorPosition`） |
| `WH_KEYBOARD_LL` / `WH_MOUSE_LL` | 空闲计时、屏蔽快捷键 | X11 record extension / XInput2 | `CGEventTap`（需授权） |
| `BitBlt` + GDI+ PNG | 截图识别 | `XGetImage` + `stb_image_write`（AWTK 已带） | `CGWindowListCreateImage` |
| CNG `BCrypt*`（AES-CBC / PBKDF2） | config.dat、家长密码 | **已换掉**：`src/core/crypto.c` 自带一份可移植实现，三平台同一份代码 | 同左 |
| WinHTTP | 视觉接口、`/models` | libcurl 或 mbedtls HTTPS | 同左 |
| WASAPI / PDH | 检测视频播放 | PulseAudio sink input 计数 | CoreAudio `kAudioHardwarePropertyDeviceIsAlive` + 电流 |
| 注册表 Run 键、隐藏属性 | 自启、配置隐藏 | `~/.config/autostart/*.desktop` + `chmod 600` | `~/Library/LaunchAgents` |
| `CreateMutexW` | 单实例 | `flock` | `flock` |
| `GetTickCount64` / `QueryPerformanceCounter` | 计时 | `clock_gettime(CLOCK_MONOTONIC)` | 同左 |

**注意两个坑**（写在这里免得将来踩）：
1. `config.dat` 的格式**不能变**：AES-256-CBC + PKCS7、PBKDF2 的迭代次数与 salt 编码必须和
   CNG 版本逐字节一致，否则老用户的家长密码全丢。✅ P3 已做完：没有换 mbedtls，而是
   在 `src/core/crypto.c` 里自带一份可移植实现（理由见 §3 的 P3 交付清单），
   往返测试已经有了（`cfgcompat` + `cfg_roundtrip` + Python 金样）。
2. 空闲判定语义要对齐：Windows 用 `LASTINPUTINFO`（毫秒），X11 用 XScreenSaver 的
   `idletime`（秒）→ 精度差 1000 倍，阈值判断要统一在 `core/session.c` 里做。

---

## 2. 分阶段（每阶段都有 CI 门，不给"编不过"留活口）

| 阶段 | 做什么 | CI 门（新增/改动） | 预期 |
| --- | --- | --- | --- |
| **P0** ✅已做完 | 把 `session/policy/model_list/tokens` 从 `main.c`/`ui_awtk.c`/`models.c` 里抽到 `src/core/`（只搬纯逻辑，不改行为） | 已新增 `core-tests` job：`test/unit/CMakeLists.txt` + `ctest` 在 ubuntu/macos/windows 都跑；已新增 `tools/win32_ratchet.ps1`（基线 444，只准降）；core 纯净度也被检查（core 里出 windows.h/AWTK/WinMain 就失败） | 已达成：130 项断言三平台绿，UI 行为不变（预览壳重拍图对比过） |
| **P1** ✅已做完 | 构建改成 CMake 为主（根 `CMakeLists.txt`），`build.ps1` 退化成包装脚本；core 先出 `libst_core.a` | 已做：`st_core` 静态库三平台都能编；`ctest` 在 `build/cmake_*` 里直接跑；app job 现在走的就是 CMake（CI 里 cmake+ninja 从 MSYS2 装）；Linux/macOS 上 app 目标自动关掉并打印原因 | 已达成：Windows 上 `libst_core.a` + `screentime.exe` + `uipreview.exe` + `screentime_launcher.exe` 全出，旧 `-Legacy` 路保留 |
| **P2** | `platform/common` + `platform/posix`：路径、单调时钟、线程、flock 单实例 | `test/unit` 加路径/时间/文件往返 | 同上 |
| **P3** ✅已做完（加解密部分） | config.dat / 家长密码的加解密换成可移植实现（`src/core/crypto.c` + `src/core/blob.c`），CNG 只留 `BCryptGenRandom` | 已做：单测（标准向量 + Python 金样，三平台跑）；`test/run_cfgcompat.ps1` 和 CNG 字节级一致 + 双向互解 + 解真实 `config.dat`；`test/run_cfg_roundtrip.ps1` 走产品真路径；这三条都进了 app(windows) job | 已达成：189 项断言绿，Win32 引用 444→421 |
| **P3b**（剩下） | HTTP：WinHTTP 换成可移植 HTTPS（AWTK 的 `3rd/mbedtls` 或 libcurl），放 `platform/` | 假服务器（本地 http + 自签 https）跑通 `/models` 与识别请求 | 网络层可移植 |
| **P4** 🟡两刀已做完 | UI 层去 Win32：窗口几何/置顶/最小化/前台/光标限制/工作区 + 托盘/消息端点/弹出菜单/窗口图标走 `src/platform/window.h` | 已做：`test/unit/window_test.c`（Windows 上真建探针窗口验语义，POSIX 半边同一份测试证明能编能返回 0），已编进 `ctest`；第二刀又把托盘/菜单/图标/端点收进接缝（P4 组 18→4，总数 267→243，见 §8.1）；**还欠**：ubuntu 上编 `st_ui`、UI 快照回归（见下）、SDL 窗口过程子类化（Windows 专有，见 §8） | Linux 出现窗口（能力不足的地方降级并写日志，不装支持） |
| **P5** | 截图 + 视觉接口 | `test/integration`：抓一张屏、断言尺寸非零、PNG 能被解码 | 截图链路可用 |
| **P6** | 输入监听 + 空闲 + 锁屏：X11（`XGrabKeyboard` + override-redirect 全屏窗）→ Wayland（layer-shell 独占键盘）→ 见 §4 | `test/integration --locked`：在 headless Weston/Cage 里跑锁屏客户端，断言锁屏层存在、按键被吞、超时自动解锁 | 完整功能（含 Wayland） |
| **P7** | 媒体检测（PulseAudio/CoreAudio） | 单测只测判定逻辑（注入假数据） | 完整功能 |
| **P8** | 安装/自启/卸载/打包：Windows 保留 Inno；Linux 出 **deb + AppImage**（见 §5）；macOS 出 .app + LaunchAgent | CI 产 artifact 三平台；deb 用 `dpkg -i` 装入容器跑一次；AppImage 用 `--appimage-extract-and-run` 跑一次 | 可交付 |

**移植棘轮（已实现：`tools/win32_ratchet.ps1`，基线 `docs/porting/win32-baseline.txt = 421`）**：
CI 数 `src\`（剔 `src\core\`、剔注释）里的 Win32 引用，按工作包分组（窗口/托盘 53、路径/线程 224、
加密 2、HTTP 79、截屏 5、输入/锁屏 12、媒体 11、其他 35），比基线大就 fail；同时检查
`src\core\` 有没有被 `windows.h`/AWTK/`WinMain`/`__declspec`/`HWND` 污染。
P3 把加密那 25 处降到 2 处（只剩 `passwd.c` 里取随机数的 `BCryptGenRandom`）。

```powershell
powershell -NoProfile -File tools\win32_ratchet.ps1           # 只检查
powershell -NoProfile -File tools\win32_ratchet.ps1 -Update   # 真少了才收紧
```

这样"跨平台"就不是一个一次性大改，而是一条只会往下走的曲线。

**UI 快照回归**（P4 之后才有意义）：预览壳加 `--snapshot <png>`，用 AWTK 自己的 vgcanvas
把界面画进 bitmap（不依赖 Win32 `PrintWindow`），Linux 上 `SDL_VIDEODRIVER=dummy` 也能出图；
和基线 PNG 做像素差异（阈值内通过）。这样 `docs/ixd/walkthrough` 里的 hover/焦点环这类
"必须看得见才算改完"的东西就有自动化证据。

---

## 3. P0 交付清单（已做完的）

| 文件 | 内容 | 谁在用 |
| --- | --- | --- |
| `src/core/session.c/.h` | 会话计时状态机：空闲暂停/恢复、观影模式、warn、锁屏判定；返回 `ST_ACT_*` 位，副作用（日志/`MessageBeep`/`LockBegin`）还在平台层 | `main.c`（`SessionTick` 只剩编排） |
| `src/core/policy.c/.h` | 提前解锁扣时长（含 5 分钟下限）、密码错误加罚时、空密码不算错 | `ui_awtk.c`（`LockEnd` / 锁屏提交） |
| `src/core/model_list.c/.h` | `/models` JSON 抠 id（不依赖完整 JSON 解析，畸形输入不越界） | `models.c`（只留 UTF-8→WCHAR 转换） |
| `src/core/tokens.c/.h` | 颜色令牌 `ST_C_*`（唯一出处）+ WCAG 对比度 | `theme.c` 的 `PAL`、`tokens_test.c` |
| `test/unit/*` | tinytest 手写断言，130 项；`CMakeLists.txt` 给 CI 用 | `ctest` |
| `test/run_unit.ps1` / `.sh` | 本地一条命令跑（不依赖 AWTK） | 开发 |
| `tools/win32_ratchet.ps1` | Win32 引用计数 + core 纯净度 | CI |
| `docs/porting/win32-baseline.txt` | 基线 444 | ratchet |

`appstate.h` 里 `g_usageMs` / `g_sessionLenMs` / `g_lastInputTick` / `g_warned` / `g_cinemaMode`
现在都是 `g_sess.*` 的宏——老代码一行没改就能接上新结构；P2/P4 拆平台层时再换成显式传 `StSess*`。

两个已知不等价（故意留的，都在注释里写了）：
1. `StSessInit` 顺手清 `idleLogged`（旧实现里 `loggedIdle` 是 `main.c` 的 static，`SessionReset`
   不清）。两者行为等价（“空闲暂停中”不可能同时发生 `SessionReset`），但结构体清干净更安全。
2. `model_list.c` 把转义修对了（`\"` 还原成 `"`）；旧 `CollectIds` 会把转义字符丢掉。真实模型 id
   不含转义，所以现网行为不变。

---

## 3.5 P1 交付清单（已做完的）

| 文件 | 内容 | 备注 |
| --- | --- | --- |
| `CMakeLists.txt` | 主构建：`st_core`（静态库）/ `st_core_tests` / `screentime` / `uipreview` / `screentime_launcher` | `-DST_AWTK_BACKEND=gl\|soft` 选 AWTK；非 Windows 上 app 目标自动 OFF 并打印原因 |
| `awtk_env.ps1` 里的 `Write-AwtkCMakeExports` | 从 AWTK 自己 `build.ninja` 解析开关，写成 `build/awtk-env/awtk_env.cmake` | **开关的唯一出处仍是 build.ninja**，CMake 不携带另一套手拄宏 |
| `awtk_env.ps1` 里的 `Get-CleanFlagValue` | 剔掉 ninja 的引号转义 | 不剔就会出 `-D"X=1\"` 这种毒开关 |
| `build.ps1` | 默认调 CMake；`-Legacy`（或没装 cmake / 传了 `-Extra`）走旧的直接 gcc 路 | `-Out` / `-Backend` / `-Preview` / `ST_DRYRUN` 语义不变 |
| `test/unit/CMakeLists.txt` | 既能 `cmake -S test/unit` 单跑（CI core-tests job），也能被根工程 `add_subdirectory` | 根工程里直接用 `st_core` 目标，不重编源文件 |

验证过的：

- `cmake --build build/app_gl` → `libst_core.a`（4 个 obj 齐）、`screentime.exe`、`uipreview.exe`、
  `screentime_launcher.exe`；`ctest --test-dir build/app_gl` 130 项断言全绿。
- CMake 出的 `uipreview.exe` 重拍 `status/settings/lock` 三页，与旧 gcc 构建像素级一致（布局/焦点环都在原位）。
- `build.ps1 -Legacy -Preview` 仍可用（回退路没堆坏）。
- `build.ps1 -Backend soft` 走 CMake 也通。

两个坑写进 README §2.4（ninja 引号转义 / CMake 列表单行写法），因为两者都是“configure 能过、
编译才爆”的类型，下次再造轮子时先看那里。

**没做（推到 P2/P3）**：`st_core` 当前只有 4 个文件；`src/*.c` 里的 Win32代码仍直接链 `winhttp`/
`bcrypt`，所以 Linux/macOS 上没有 app 产物——这就是接下来 P2→P3 要拆的东西。

---

## 3.6 P3 交付清单（加解密，已做完的）

先说决定：**不引入 OpenSSL / mbedtls / 每平台一套 CNG，而是在 `src/core/` 里自带一份可移植实现**。
理由：`config.dat` 要的是“三平台解出来的字节完全一样”，多一套实现就多一处对不上的可能（一个参数
差就丢用户配置）；自带这份有标准向量 + 金样 + CNG 互操作钉着，也不给 deb/AppImage 增加运行时依赖。

| 文件 | 内容 | 备注 |
| --- | --- | --- |
| `src/core/crypto.c/.h` | SHA-256 / HMAC / PBKDF2-HMAC-SHA256 / AES-256-CBC(±PKCS#7) / 常量时间比较 / 安全清零 | 纯 C，无平台头；自己写的表（S盒/逆 S盒从域逆元生成，K 表从立方根生成，不靠胇记忆） |
| `src/core/blob.c/.h` | `STCF` 容器：`StBlobIsSealed/Header/SealEx/Open` | 盐/IV 由调用者传，密封过程确定性、可测；格式常量 `ST_BLOB_VER=1` `ST_BLOB_ITER=12000` `ST_BLOB_HDR=44` |
| `src/crypt.c` | 改成只调 `StBlob*`；随机盐/IV 走 `PwRandomSalt` | 不再链 BCrypt 加解密 |
| `src/passwd.c` | `PwDerive` 调 `StPbkdf2Sha256`，比较调 `StConstTimeEq` | 只剩 `BCryptGenRandom` 一处 CNG（P2 再换成平台层） |
| `tools/goldencfg.py` | 独立 Python 实现（hashlib PBKDF2 + 自己的 AES），能 `fixture/gen/open` | 金样不是 C 代码自己封的，这样“两边一致”才算数 |
| `tools/gen_blob_test.py` | 用金样生成 `test/unit/blob_test.c` | 改格式时重新生成，金样长 236 字节（明文 190） |
| `tools/cfgcompat.c` + `test/run_cfgcompat.ps1` | 仅 Windows：和真 CNG 逐字节对，双向互解，可选 `--file` 解真实 config.dat | 只打印长度和键名，不打印值 |
| `test/integration/cfg_roundtrip.c` + `test/run_cfg_roundtrip.ps1` | 走产品真路径：`ConfigFinalizePassword/ConfigSave/ConfigLoad/PwVerify` | 全字段往返、口令验证、坏文件退回默认值、老明文迁移返回 2 |
| `.github/workflows/build.yml` | app(windows) 新增 “Config/crypto gates (P3)” 步骤：`ctest` + `cfgcompat` + `cfg_roundtrip` | 兼容性证明不能只靠手动跑 |
| `build.ps1` | 除 `screentime` 外还编 `st_core_tests` | 之前 `ctest --test-dir build/cmake_*` 会报 Not Run |

验证过的：

- 单测：`检查 189 项，失败 0 项`（crypto/blob 已接进 `test/unit`、`run_unit.ps1/sh`、CMake）。
- `cfgcompat`：PBKDF2 五组参数一 一致；两边密封输出 **字节完全相同**；CNG 封的可移植能解、可移植封的 CNG 能解；
  这台机器真实的 `config.dat`（1132 字节）可移植解开 → 明文 1075 字节、30 个键。
- `cfg_roundtrip`：19 项全绿（含“改盐一个 bit 必须解不开”、“解不开时用默认值而不是半套配置”）。
- 两个后端 `out/cmake_gl` / `out/cmake_soft` 重新编译通过；`win32_ratchet` 444→421（已 `-Update`）。

踩到的三个坑（已写进 README §4.3）：

1. CNG 对 PKCS#7 填充很宽松（改过的 blob 也能“解”成乱码），我们严格拒；合法文件两边一致。
2. CBC 无 MAC → 不能断言“随便篡改必定失败”（只改最后一下填充可能仍合法）。要真完整性得加 HMAC：
   `ST_BLOB_VER` 升到 2，并且继续能读 v1（**待办**，没开）。
3. `config.dat` 是隐藏文件，`fopen("wb")` 打不开隐藏文件报 `EACCES`，看着像被占用；另外集成测试
   脚本必须先删旧 exe 再编译（不然编译失败时跑的是上一个二进制，假成功/假失败都过得了）。

**P3 没做**：WinHTTP 还在（79 处）—— 那是 P3b。

---

## 3.7 P2 交付清单（平台层，做到哪了）

P2a（接口 + 两套实现 + 单测）和 P2b（调用点迁移的一部分）已做完，P2c 没动。

| 东西 | 干什么 | 说明 |
|---|---|---|
| `src/platform/platform.h` | 平台接口的头：时钟 / 随机数 / 环境变量 / 文件 / 目录 / 路径 / 应用目录 / 单实例 / 线程 / OS 版本 | 只用 `stdint.h`+`stddef.h`；路径一律 UTF-8 `char*`；没有 `time_t`、`WCHAR`、句柄类型 |
| `src/platform/win32/platform_win32.c` | Win32 实现（UTF-8↔UTF-16 只在这一层里） | `GetTickCount64`、`SHGetFolderPathW`、`Local\ScreenTimeSingleInstance` 互斥体、`_beginthreadex`、`RtlGetVersion` |
| `src/platform/posix/platform_posix.c` | Linux + macOS 实现 | `CLOCK_MONOTONIC`、`getrandom`/`arc4random`/`/dev/urandom`、`XDG_DATA_HOME`（默认 `~/.local/share/screentime`）、`flock` 单实例、`pthread`；“私有文件”用 0700 / 0600 表达 Windows 的隐藏属性 |
| `CMakeLists.txt` | `st_platform` 静态库，按 OS 选源文件 | app 和单测都链它；Windows 多链 `bcrypt/shell32/ole32`，POSIX 用 `Threads::Threads` |
| `test/unit/platform_test.c` | 平台层自己的单测（~42 项） | 时间 / 随机数 / 环境变量 / 路径 / 文件往返与追加写 / 互斥锁 / 单实例两把锁 / 线程 join 与超时 / OS 字符串。scratch 目录用 CWD 相对路径 —— `build/` 是 gitignore 的，CI 的新 workspace 里不存在，写进去会假失败 |
| 已改的调用点 | `main.c`（单实例、视觉线程、OS 版本日志、exe 路径）、`util.c`（exe 目录、建目录、日期戳）、`logger.c`（追加写 + 互斥锁）、`passwd.c`（随机数）、`media.c`（线程、`ST_FAKE_MEDIA*`、开关文件）、`vision.c`（读截图字节）、`ui_awtk.c`（模型列表线程） | 棘轮 421 → 396：crypto 组 2→0，paths/time/threads 组 224→201 |
| `test/smoke.ps1` | 本地和 CI 共用的冒烟：沙箱目录里跑真 exe，查 `code=0x`、查启动标记、进程还活着才算过 | CI 里那段内联冒烟已换成调这个脚本，少一份会漂移的副本 |
| `tools/win32_ratchet.ps1` | 棘轮口径改成下面两条硬规定 | 不改会被自己骗 |

**棘轮为什么必须改口径**：把 Win32 从 `src/*.c` 挪进 `src/platform/win32/` 会让计数“下降”，那是自己骗自己。
现在 `src/platform/` 不计入棘轮总数（它本来就是唯一允许写 OS 代码的地方），但**接口头**受硬检查：
`src/platform/platform.h` 里不许出现 `windows.h` / `unistd.h` / `pthread.h` / `sys/stat.h` / `fcntl.h` / `wchar.h` / `time.h`，
也不许 `HWND` / `CRITICAL_SECTION` / `LARGE_INTEGER` / `HANDLE` / `DWORD` 这类类型。这条挂了意味着“OS 类型漏进接口了”，
那种错误平时看不出来，只在 Linux 编译时才炸。

**踩到的坑**：

1. 线程 join 超时之后必须把句柄收回来：Windows 上 `WaitForSingleObject` 超时后不 `CloseHandle` 就是每超时一次漏一个；
   POSIX 上超时后把线程 detach。现在 `StThreadJoin(t, ms)` 两种情况都收干净。
2. `_beginthreadex` 失败返回 0；线程退出码也不能等于 `STILL_ACTIVE`(259)，否则 join 会以为它还在跑。
3. 手写编译脚本要跟着加平台源文件：`test/run_cfg_roundtrip.ps1` 编 `passwd.c`/`util.c`，没加
   `src/platform/win32/platform_win32.c` 就报 `undefined reference to StRandomBytes`。
4. `passwd.c` 的 `BCryptGenRandom` 换成 `StRandomBytes()` 之后，crypto 组真的归零了（只剩 `src/platform/win32/` 里用）。
5. **棘轮脚本里的路径分隔符**：排除 `src/core`、`src/platform` 用的是 `\src\core\` 这种写法，Linux 上
   PowerShell 的 `FullName` 是 `/` 分隔，排除直接失效，ubuntu runner 数出 428、Windows 数出 406。
   凡是写跨平台脚本，先 `Replace(\, /)` 再匹配。

**验证过的**：单测 `检查 299 项，失败 0 项`（Linux / macOS 上 CI 也跑过同一套，含平台层）；`cfgcompat` 一致；`cfg_roundtrip` 全绿；`test/smoke.ps1` 用
`out/cmake_soft/ScreenTime.exe` 跑通（默认配置生成、视频检测线程、AWTK 界面、进入主循环，都正常，无 `code=0x`）。

**P2 没做（P2c）**：`config.c`、`util.c` 里的 `CreateFileW`/`ReadFile`/`GetFileAttributesW`/`FindFirstFileW`
（剩下 201 处里的大头）。做法：`Config*` 的 path 参数从 `WCHAR*` 改成 UTF-8 `char*`，读写走
`StFileRead`/`StFileWriteAtomic`（`logger.c` 已经这么做了，可以照抄）。有 `cfg_roundtrip` 兜底，
改起来有底 —— 这块**没做**，别以为 P2 已经完了。

---

## 4. Wayland 锁屏：到底能做到什么（P6 展开）

Wayland 没有"抓键盘"这个全局接口，所以不能直接搬 `XGrabKeyboard`。但有两个协议组合起来能
得到真正的"输入拦截"，不是假的置顶遮罩：

### 4.1 Tier A：layer-shell 锁屏层（KDE Plasma、wlroots 系：Sway / Hyprland / COSMIC）

- `zwlr_layer_shell_v1` 建一个 **layer = overlay** 的全屏 surface → 在所有普通窗口之上，
  普通客户端永远盖不掉它（这是 swaylock / wofi 用的同一套机制）。
- `keyboard = exclusive`：锁屏层存在时，**所有键盘事件先给它**，不会送到别的客户端，也不会
  进合成器的快捷键处理——这就是"屏蔽 Super / Alt+Tab"的正解。
- 再加 `zwlr_shortcuts_inhibitor_v1`（KWin 与 wlroots 都实现了）作为补位。
- 鼠标：`zwp_pointer_constraints_v1` lock 到锁屏面 + 自己把光标 warp 回中心（对应 `ClipCursor`）。
- 实现位置：`src/platform/linux/lock_wayland.c`，自己连 `wayland-client`，带两个协议 XML
  （`wlr-layer-shell-unstable-v1.xml`、`xdg-shell.xml`）用 `wayland-scanner` 生成绑定。
  不依赖 AWTK 的 SDL 窗口（SDL 的 Wayland 后端不支持 layer-shell），锁屏层单独一个 Wayland
  surface，用 AWTK 自带的 vgcanvas/canvas 把 UI 画进去（P4 的 UI 快照回归正好复用同一条绘制路径）。
- 强度：能挡住"孩子按 Alt+Tab / Super 跑掉"，挡不住"从 TTY 里 `pkill`"——与 Windows 当前强度同级。

### 4.2 Tier B：GNOME Wayland（不支持 layer-shell 给普通客户端）

GNOME Shell 不把 layer-shell 开放给普通应用，也没有自定义锁屏的公开 API。两种可用做法：

- **B1（默认）系统锁兜底**：调 `org.gnome.ScreenSaver.Lock`（或 logind `LockSession`），让系统
  自己锁屏；ScreenTime 这边记账，解锁后把家长想说的话显示在状态页。强度比自家 UI 更高（要密码
  才能进桌面），代价是看不到 ScreenTime 的锁屏 UI。
- **B2 XWayland 路径**：强制 X11 后端跑（`GDK_BACKEND=x11` / SDL X11），能 `XGrabKeyboard`，但作
  用域只到 XWayland 里的客户端，GNOME 的 Wayland 窗口不受影响 → 假锁屏，**不作为默认**，
  只在日志里写明强度不足。

### 4.3 空闲判定（Wayland 没全局输入查询）

- GNOME：`org.gnome.Mutter.IdleMonitor.GetIdletime`（D-Bus，广泛在用）
- KDE / wlroots：`org_kde_kwin_idle` 协议（wlroots 也实现了）
- 都没有时：不判空闲（永不暂停计时）+ 日志说明。注意 X11 的 `XScreenSaver` 空闲精度是**秒**，
  Windows 是**毫秒**，归一化要在 `core/session.c` 里做（§1 里的坑 2）。

### 4.4 每桌面的实际强度（写界面里，让用户看到真话）

| 桌面 | 锁屏 | 快捷键拦截 | 空闲 | 截图 |
| --- | --- | --- | --- | --- |
| Windows | 自家 UI + ClipCursor | ✅ | ✅ 毫秒 | ✅ GDI |
| X11（XFCE/KDE/X11 会话） | 自家 UI + XGrabKeyboard | ✅ | ✅ 秒 | ✅ XGetImage |
| KDE Wayland | 自家 UI（layer-shell） | ✅（exclusive + inhibitor） | ✅ kwin_idle | ✅ portal |
| Sway/Hyprland | 自家 UI（layer-shell） | ✅ | ✅ kwin_idle | ⚠ portal/grim |
| GNOME Wayland | ⚠ 系统锁兜底（B1） | 系统自己处理 | ✅ Mutter | ✅ portal |
| macOS | ⚠ 只能遮罩，不拦截 | ❌ | ⚠ 需授权 | ⚠ 需授权 |

界面里按平台/会话类型显示一句真话（例："本机 Wayland：锁屏会盖住并吃掉快捷键" / "GNOME：改用系统
锁屏"），不要让用户自己推。

---

## 5. 打包：deb + AppImage（P8 展开）

目标：Linux 上两个产物——**.deb**（系统安装，能自启、能进包管理器升级）与 **AppImage**（免安装，
一个文件能跑）。

### 5.1 deb

```
packaging/deb/
  debian/control            包名 screentime， Depends: libwayland-client0, libx11-xcb1, libpulse0,
                            libdbus-1-3, libgtk-3-0（SDL 的 X11 DPI 路径），libmbedtlsXX
  debian/rules              debhelper（dh $@）；override_dh_auto_build 调 cmake
  debian/screentime.desktop / screentime.svg
  debian/screentime.install  usr/bin/screentime, usr/share/applications, usr/share/icons/hicolor/…
  debian/postinst            可选：提醒开自启（不默认写 autostart，让用户在界面里开）
```

- 版本从根目录 `VERSION` 读（与 Windows 安装包同源）。
- 自启：`~/.config/autostart/screentime.desktop`（界面里开关），不用 systemd。
- CI：ubuntu 容器里 `dpkg-buildpackage -us -uc` → artifact；另一个 step `dpkg -i` 后
  `screentime --selftest-core` 跑一次（不靠桌面会话，只验依赖完整）。
- Debian 12 / Fedora（`.rpm`）放在 P8b：同一套 CMake 直接能出，只多一个 spec 文件。

### 5.2 AppImage

- 工具：`linuxdeploy` + `appimagetool`（CI 上直接用 GitHub release 的二进制）。
- 内容：`AppRun` + `screentime.desktop` + icon + 自带 `libawtk.so`、`libSDL2.so`、`libmbedtls.so`
  （AWTK 自带的 SDL 也一起打包，避开发行版 ABI 差异）。
- `ARCH=x86_64`，产物名 `ScreenTime-<版本>-x86_64.AppImage`；先只出 x86_64，arm64（树莓派/掌机）
  后面再说。
- CI：`./ScreenTime-*.AppImage --appimage-extract-and-run --selftest-core` 验一次依赖能加载。
- AppImage 下自启不能写系统路径 → 界面里提示"AppImage 版需要自己加到启动项"，或者给一个
  `--install-autostart` 子命令（写 `~/.config/autostart/`）。

### 5.3 Flatpak（不做，写清理由）

Flatpak 的沙箱正好挡掉我们要的东西：layer-shell 锁屏层、SNI 托盘、开机自启、全局空闲查询。
portal 能部分绕，但代价是把锁屏强度降成"用户每次同意"。所以不作为交付形态；需要的人可以自己包。

---

## 6. 下一步（建议顺序）

1. ~~**P1**：CMake 为主，先出 `libst_core.a`（三平台）~~ ✅ 已做完（见 §3.5）。
2. ~~**P3 提前**（它最危险）：换掉 CNG，先写往返测试~~ ✅ 加解密已做完（见 §3.6）。
   没拿真实 `config.dat` 做金样（里面是用户数据，不能进仓库），而是用 `tools/goldencfg.py`
   独立实现生成金样 + `cfgcompat` 直接对 CNG 和真文件跑一次，两个方向都钉住了。
3. ~~**下一步：P2c** → **P3b** → **P4**（窗口/置顶）~~ ✅ P2c 的 logger 和 `config.c` 都过了平台层，
   P3b 做完整套出网（棘轮里 http 79→0），P4 第一刀把窗口几何/置顶/前台/光标限制/工作区收进
   `src/platform/window.h`（P4 组 53→18）。**剩下的顺序：P4 尾巴（托盘 + 窗口过程子类化，见 §8）
   → P5（截图）→ P6（输入/锁屏，见 §4）**（见 §8）。
4. **P6** 锁屏（X11 先，Wayland 紧跟着），**P7** 媒体，**P8** 打包（deb/AppImage）：P4 完成就能出“只有计时+提醒”的 deb，先给自己用。
5. 容器加 MAC（HMAC-SHA256，`ST_BLOB_VER=2`，仍读 v1）—— 顺手在 P4 前后做都行，但一定要先定
   “v1 继续可读”这个约束再动。

还没定的小事（不影响开工，想到再说）：
- Linux 目标发行版里是否包含 Debian 12 / Fedora（影响 deb/rpm 与 Pulse/PipeWire 取舍）；
- GNOME 上的 B1（系统锁兜底）能不能接受；不想接受的话，GNOME 只能走 X11 会话；
- macOS 要不要继续（不做锁屏就只能当"计时+提醒"工具，卖相一般）。

---

## 7. P3b：WinHTTP 换成可移植 HTTP/HTTPS（没开工，先定方案）

现在是 79 处 WinHTTP（`vision.c` 31 + `models.c` 29 + 别的），Linux/macOS 上就是编不过的第二道墙
（第一道 `config.c`/`util.c` 的文件 API 已经不多，见 §3.7）。

三个走法：

| 方案 | 好处 | 代价 |
|---|---|---|
| A. 用 AWTK 自带的 `third_party/awtk/3rd/mbedtls`（2.25.0） | 仓库里已经有了，零新增依赖，静态链，三平台同一份实现 | 2.25.0 是 2020 年的版本：没有 TLS 1.3，已知 CVE 若干。连 api.openai.com 这类公网端点有风险（握手被拒 / 安全审计过不了） |
| B. 自己 vendor 一份 mbedTLS 2.28 LTS（或 3.6）到 `third_party/mbedtls`，静态链 | 还是零外部 DLL、三平台同一份实现；TLS 版本与现代端点都够用 | 仓库多 ~10 MB 源码，编译时间 +30~60s（CI 里一次性） |
| C. libcurl（Linux/macOS 用系统的，Windows 带 `libcurl.dll`） | 最省事，TLS 后端交给系统（macOS 走 Secure Transport） | 多一个运行时依赖：deb 要 Depends、AppImage 要 bundle、Windows 安装器多两个 DLL；三平台行为差异（证书、代理、超时语义）会变成"Windows 能连 Linux 连不上"这种最难查的 bug |

**建议 B**，理由跟 P3 换掉 CNG 一样：只有一份实现，才敢声称跨平台；并且 `config.dat` 那种"字节级兼容"的教训是——两套实现一定会在边界上不一样。A 可以当过渡（先跑通再说），但不适合对外 API。

拆法（照 P0/P3 的老路子）：

1. `src/core/http.{c,h}`：纯 URL 解析（scheme/host/port/path/query）、请求构造、chunked/Content-Length
   响应解析、JSON 边界切割、超时/重定向策略。**全标准单测**（含畸形输入不崩）。
2. `src/platform/` 加 socket + TLS 会话（`StHttpOpen/Send/Recv/Close`），Win32 用 Winsock，POSIX 用 bsd socket，
   TLS 都走同一份 mbedTLS。
3. 本地假服务器测试（`tools/fakeapi.py`：`/v1/models` 与 `/v1/chat/completions`），CI 里跑，不依赖外网；
   这样"获取模型列表""识别"两条路在 Linux runner 上也能测。
4. 换掉 `vision.c`/`models.c` 的 WinHTTP 调用点，棘轮 http 组 79 → 0，再重跑 `cfg_roundtrip` 那类产品路径测试。

**已定：B**（vendor mbedTLS，静态，三平台一份；不保留 WinHTTP 双实现）。2026-12-07 定。
注意一点：2.28 已经 EOL，vendor 的是 **3.6.8（3.6 LTS）**。

### 7.1 P3b 做到哪了

| 东西 | 状态 |
|---|---|
| `third_party/mbedtls`（3.6.8，SHA-256 见 `VENDORED.md`） | 已 vendor。删的都不参与编译；`framework/CMakeLists.txt` **必须留**（3.6 会 `add_subdirectory(framework)`） |
| `cmake/mbedtls.cmake` | 开关只写一份，根 CMake 和 `test/unit/CMakeLists.txt` 都 include（CI 单独 configure `test/unit`，两边不一致就会一边编一边不编） |
| `test/unit/tls_test.c` | 回环真握手 + ping/pong；两个反例：没 CA 必须拒、域名不对必须拒。自签名证书到 2126 年过期 |
| `src/core/http.{c,h}` | 已写完：URL 解析、Host 头、相对 Location、请求拼装、响应增量解析（Content-Length / chunked / 读到 EOF）、跳转策略 |
| `test/unit/http_test.c` | 130 项左右断言，覆盖"一次喂 1 字节""两个不一样的 Content-Length 必须断""头值带 CR/LF 必须拒""chunked 的扩展/trailer/缺终止块" |
| `src/platform/http_transport.{c,h}`：`StHttpFetch` 一次性取回（socket + mbedTLS，http/https 同一套） | 已做。代理：明文走绝对请求行，https 走 CONNECT 隧道；总超时 + body 上限；`verifyPeer=1` 但没给 CA 文件 -> **直接失败**（mbedTLS 不读系统信任库，"没配就放行"等于没有证书校验） |
| `test/unit/net_test.c`：把 `StHttpFetch` 打在同进程起的小服务器上 | 已做（明文 / chunked / 静默超时 / 明文代理 / https+CA / https 不给 CA 必须拒 / 显式跳过校验 / CONNECT 隧道），CI 不依赖外网 |
| 换掉 `vision.c`/`models.c` 的 WinHTTP | **已做完**：`src/` 里 `WinHttp`/`winhttp` 归零，CMake 不再链 `winhttp`。棘轮 http 组 **79 -> 0**，总数 **396 -> 308** |
| `ca/cacert.pem`（113 张根证书，curl 维护，MPL-2.0） | 已带。mbedTLS 不读系统信任库，必须自己带；CMake 链接后拷到 exe 旁边；`netutil.c: CaBundleUtf8` 按 `ST_CA_FILE` -> exe 目录 -> 上级 -> `resources/ca/` 找 |
| `tools/fakeapi.py` + `test/integration/models_fetch.c`（**产品路径**端到端） | 已做：真 `ModelsFetch()`/`VisionAnalyze()` 打在假接口上，断言 id 列表（含中文 id）、401 的说明、"连不上不能说成没有列表"、真 PNG 的 POST + content 抠取；runner 还断言**服务端看到的请求**（Host / Bearer / identity / close）。`test/run_models_fetch.ps1`，CI app job 已加 |
| 剩下没做的 P3b 收尾 | 视觉/模型的**跳转跟随**（现在不跟 3xx，只把状态码交出去）、请求重试、`tools/httpget.c` 故意保留 WinHTTP（诊断工具，拿系统栈对照才有意义） |

已知没界住的地方：`mbedTLS` 的 `mbedtls_net_connect` 是阻塞的，**DNS 和 TCP 握手本身没有超时**
（界住要自己写非阻塞 connect）。产品侧靠"出网都在工作线程"保证界面不冻结。

单测又抓到一次：测试里服务器侧 chunked 块长写错（`ue,"n"` 是 6 字节不是 5），客户端报
"chunk 数据后面不是 CRLF" —— 说明分帧确实在校，不是走过场。

`src/core/http.c` 写的时候被单测抓到四个真错，值得记着：

1. 状态行找空格从下标 9 开始，而 `"HTTP/1.1 "` 的空格在下标 8 → 所有响应状态码都是 0。
2. 一次喂进来的字节里常常已经带着 body：把 `accLen` 砍到头部结束处就把 body 丢了。
3. chunked 会被切在任意字节上（半个 CRLF、半个块），没吃完的尾巴必须存下来下次接上；
   反过来，头部解析完不清 `acc` 就会把头部当 chunk 数据再解析一遍。
4. `NormalizePath` 边读边写会把 `/` 吃掉（`http://h` + `/v2/x` → `http://hv2/x`）；先记段再重铺。

顺带一提：产品默认配置是局域网明文 HTTP（`http://192.168.x.x:8177/v1`），所以 A 的过渡方案在**只用局域网**的场景下其实够；但只要用户填公网端点，就必须 B/C。

---

## 8. P4 做到哪了（2026-12-07）

| 项 | 状态 |
| --- | --- |
| `src/platform/window.h`：`StWin` 不透明句柄 + 几何/客户区/只挪位置/工作区/整屏/最小化/显示/置顶/任务栏/前台/焦点/光标限制/锁屏全屏进出/按类别名找实例/投自定义消息/进程 DPI | ✅ |
| Win32 实现 `src/platform/win32/window_win32.c`：把 `ui_awtk.c` 里踩出来的动作原样搬进来（最小化状态下改位置不会显示，必须先 Restore；前台锁定要 `AttachThreadInput` 再抢） | ✅ |
| POSIX 实现 `src/platform/posix/window_posix.c`：**诚实空实现** + `StWinHasFeature()` 全 0，编进 Linux/macOS 构建 | ✅ |
| 界面层调用点迁移（`ui_awtk.c` / `main.c` / `media.c`）：`SetWindowPos`/`GetWindowRect`/`IsIconic`/`ShowWindow`/`SetForegroundWindow`/`ClipCursor`/`SPI_GETWORKAREA`/`SM_*VIRTUALSCREEN`/`FindWindowW`/`PostMessageW` 都走接缝 | ✅ P4 组 53→18 |
| **第二刀（同一天）**：托盘 / 隐藏消息端点 / 弹出菜单 / 窗口图标进接缝 | ✅ 见下面 §8.1，P4 组 18→4，总数 267→243 |
| `test/unit/window_test.c`：空句柄 9 个入口不崩、非法类别名、几何往返、只挪位置不改尺寸、客户区≤外框、置顶/取消、按类别名找到（单实例桥靠它） | ✅ 新增 31 项，`ctest` 517 项 0 失败 |
| ~~刻意不抽象：托盘、`WM_SETICON`、`TrackPopupMenu`~~ | ✅ 第二刀收了（语义在 `window.h`，实现 `src/platform/win32/shell_win32.c`） |
| 仍然刻意不抽象：SDL 窗口过程子类化 + 启动防闪烁（`WS_EX_TOOLWINDOW` + CBT 钩子 + `WM_SYSCOMMAND` 拦截）、`GetCursorPos` | 🟡 前者 Windows 专有（X11/Wayland 下窗口归 WM/compositor 管），后者归 P6 输入层 |
| ubuntu 上把界面层编起来（`st_ui`）+ UI 快照回归 | ❌ 下一步 |
| 能力降级在 Linux 上的真实行为（锁屏全屏/光标限制）| ❌ 等 P6 的 layer-shell / X11 实现 |

### 8.1 P4 第二刀：托盘 / 消息端点 / 菜单 / 图标

接缝里新增四组语义（声明在 `src/platform/window.h`，Windows 实现在 `src/platform/win32/shell_win32.c`，
POSIX 实现在 `window_posix.c` 里）：

| 接口 | Windows 实现 | POSIX 实现 | 能力位 |
| --- | --- | --- | --- |
| `StAuxCreate` / `StAuxDestroy` / `StAuxSendToClass` | 隐藏消息窗口（`WS_EX_TOOLWINDOW`，放在屏幕外），同时是托盘图标的宿主；跨进程发事件靠窗口类别名 | 返回 NULL / 0：没有对应物，真要做得换成本地 socket 或 D-Bus 方法 | `ST_WIN_FEAT_AUX` |
| `StTrayCreate` / `SetVisible` / `SetTip` / `Notify` / `Destroy` | `Shell_NotifyIconW`。没设 `NOTIFYICON_VERSION`，所以 `lParam` 里直接是鼠标消息（老写法，但十来年没坏过，改版时不趁机换） | 返回 NULL/0：Linux 托盘是 StatusNotifierItem over D-Bus，Wayland 本身没有托盘规范；桌面通知又是另一套 libnotify | `ST_WIN_FEAT_TRAY` |
| `StMenuCreate` / `AddItem` / `AddSeparator` / `Track` / `Destroy` | `CreatePopupMenu` + `TrackPopupMenuEx(TPM_RETURNCMD)`：**阻塞并直接返回选中项 id**，所以界面层那个 `WM_COMMAND` 派发器整个消失了。弹之前 `SetForegroundWindow(owner)`、弹完补一个 `WM_NULL`，否则菜单点了不关 | 返回 NULL / `Track` 返回 -1 | `ST_WIN_FEAT_MENU` |
| `StWinIconLoad` / `StWinIconDestroy` + `StWinSetIcon` | `LoadImageW`，拿不到就退回系统盾牌（跟改版前一致）；设图标发 `WM_SETICON` | 返回 NULL / 0：X11 是 `_NET_WM_ICON`，Wayland 的 xdg-toplevel 根本没有图标概念 | `ST_WIN_FEAT_ICON` |

配套的四件事：

* 能力位不只是「能不能」，而是**实现必须对得上**：`test/unit/window_test.c` 钉住「能力说没有，
  `StAuxCreate`/`StMenuCreate`/`StTrayCreate`/`StWinIconLoad` 就必须返回 NULL，`StMenuTrack` 必须返回 -1」。
  Linux 那半边的「诚实降级」从此不只是注释。
* 启动时除了中文那行，再打一行 ASCII 的 `window caps: icon=… tray=… topmost=… clip=… fg=… aux=… menu=…`，
  `test/smoke.ps1` 把 `window caps:` 加进必须存在的标记，CI 就钉住了「窗口接缝真的跑起来了」。
* 「点关闭 = 隐藏到托盘」不再只靠子类化：SDL 把窗口管理器的「请关这个窗口」翻成 `SDL_QUIT`，
  AWTK 主循环先派发 `EVT_REQUEST_QUIT_APP`（`main_loop_sdl.c`：只有 `widget_dispatch` 返回 `RET_OK` 才
  `main_loop_quit`），监听者返回 `RET_STOP` 就拦下退出。这一条**三个平台都管用**；Windows 上子类化那道仍在，不冲突。
* 第一刀里的 `StWinFindByClass` + `StWinPostUserMessage` 被 `StAuxSendToClass` 取代：界面层不该拿别人的
  窗口句柄再投递窗口消息，只该说「给同名端点发一个 `ST_AUX_SHOWREQ`」。

端到端验证（不是只验单测）：沙盒里 `start_hidden=1` 起 gl 构建，用 `_winprobe` 找到桥窗口，直接投递
托盘回调消息（`WM_APP+0x30`，`lParam` 低位分别是 `WM_LBUTTONUP` / `WM_RBUTTONUP`）：
左键 → 日志出现「窗口已显示」；右键 → 真的弹出 `#32768` 菜单窗口；再用真实鼠标点菜单第一项 →
日志再出现「窗口已显示」。第二个实例启动后同样靠 `StAuxSendToClass` 把已运行实例的窗口带出来。

顺手发现的产品缺口（**没动**，等用户决定）：托盘菜单里没有「退出」项，界面层也没有任何退出入口
（`BridgeProc` 里那句 `PostQuitMessage` 从来不会被触发）。现在只能杀进程或注销退出；要加「退出」就得
顺便决定要不要家长密码门（不然小孩第一下就点它）。

顺手修掉一个 1.1.0 就有的显示 bug（不是移植引入的，`git log -S now100` 查到源头）：状态页
"将在 HH:MM:SS 锁屏休息"实际显示的是"再过几秒"—— FILETIME 是 100ns 单位，代码写成
`(remain/1000)*10000`，等于把毫秒当秒（差 1000 倍）。锁屏触发时间在 `core/session.c`，一直是对的。
