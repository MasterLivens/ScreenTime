# ScreenTime — 屏幕使用时间管理（C / Win32 + AWTK）

限时使用电脑，到点**全屏锁屏强制休息**；休息没结束想提前解锁，必须输入密码。
每分钟截一次屏，交给本地视觉模型识别“当前在干什么”，结果写入日志。
默认**启动后不出现任何窗口**（只在后台计时/锁屏），适合给小朋友用。

界面用 **AWTK** 画（git 子模块 `third_party\awtk`，版本锁在仓库里，`git submodule update --init --recursive` 拉取）；
锁屏用的全屏/置顶/剪裁鼠标、托盘图标、低级键鼠钩子仍然是纯 Win32。

---

## 1. 规则

| 行为 | 说明 |
|---|---|
| 限时使用 | 默认 **45 分钟**（`session_minutes`），可在程序里的「家长设置」界面改 |
| 触发后 | 全屏锁屏 + 倒计时，强制休息默认 **15 分钟**（`break_minutes`） |
| 提前解锁 | 必须输入密码，默认 **12345678**；配置文件里**没有明文**，只有 PBKDF2 哈希 |
| 密码错误 | 每次追加休息时间（默认 +30 秒），并记录日志；**空密码按回车不算错误**（只提示"请输入密码"） |
| 提前解锁惩罚 | 没休息完的分钟数会从**这一次解锁后的**可用时长里扣掉（`penalty=1`，最少保留 5 分钟） |
| 休息结束 | 自动解锁，开始新的计时会话 |
| **休息前提醒** | 距离强制休息还剩 `warn_minutes` 分钟（默认 **5**）时，右下角那个窗口会切成**提醒页**显示倒计时 + 「知道了」按钮；点「知道了」后本次会话不再弹。`warn_minutes=0` 就完全不提醒 |
| **截图开关** | `screenshot_enabled`：**总开关**，关掉就完全不截屏、不识别、不落盘（见下） |
| 截图识别 | 开启后每 60 秒（`screenshot_interval`）截全屏 → 缩放 → base64 → `POST /v1/chat/completions` |
| 结束程序 | **只能从任务管理器结束**（Ctrl+Alt+Del → 任务管理器 → ScreenTime.exe） |
| 启动界面 | 默认 `start_hidden=1`：**启动时不显示任何窗口**，只在后台计时/锁屏 |
| 隐藏窗口 | 点状态窗口的 X 只是**隐藏到系统图标区域**（右下角托盘），计时和锁屏继续运行；单击/双击托盘图标恢复 |
| **配置存储** | 配置以 **AES-256-CBC 加密**保存为 `config.dat`，只能用程序里的「家长设置」界面改，记事本打开是乱码 |

### 1.1 截图有三个层次的开关

| 配置项 | 关掉后的行为 |
|---|---|
| `screenshot_enabled` | **总开关**：完全不截屏，`screenshots\` 不再增长，也不请求模型（省电、省磁盘、完全静默） |
| `save_screenshots` | 照常截屏并送模型识别，但识别完就把图片删掉（只留文字记录） |
| `vision_enabled` | 照常截屏并保存，但不请求模型（只留本地图片，不联网） |

三个都是「家长设置」界面里的开关，改完点保存立即生效（不用重启）。

锁屏期间屏蔽：`Alt+Tab`、`Alt+F4`、`Alt+Esc`、`Alt+Space`、`Win` 键（含 Win+D / Win+L）、`Ctrl+Esc`。
`Ctrl+Alt+Del` 与 `Ctrl+Shift+Esc`（任务管理器）**始终可用**——这是唯一的退出通道。
鼠标被 `ClipCursor` 限制在锁屏范围内，锁屏窗口每 1.5 秒重新置顶，防止其它窗口盖上来。

### 1.2 计时规则（空闲 / 观影）

**不看视频时**

| 情况 | 行为 |
|---|---|
| 有键盘/鼠标操作 | 正常倒计时 |
| 闲置不到 `idle_seconds`（默认 **10 分钟**） | **照常倒计时**（短时间离开也算使用） |
| 闲置满 `idle_seconds` | **暂停计时**（剩余时间冻结，日志写一行"空闲超过 N 分钟，暂停计时"） |
| 暂停后重新操作 | `idle_reset=1`（默认）→ **重新开始计时**（新会话，回到满时长）；`idle_reset=0` → 接着之前的剩余时间继续 |

**看视频时**（`video_detect=1`，默认开启；不截图，靠系统状态判断）

| 情况 | 行为 |
|---|---|
| 窗口化播放视频 | 按上面的规则**正常倒计时**；同时因为"有视频在播"算作有活动，**不会**因为没碰键鼠而被判闲置 |
| **全屏**播放视频 | 进入**观影模式**：**暂停计时 + 不锁屏 + 不弹休息提醒**（电影不能被打断）。状态窗口标题会显示「（观影模式·暂停计时）」 |
| 退出全屏/停止播放 | 自动退出观影模式，恢复计时（剩余时间还是进去时的值） |

判定规则（**只对视频生效，游戏会被自动排除**）：

```
观影模式 = 全屏  +  （有视频信号 或 模式2只看全屏）  +  最近 video_quiet_seconds 秒（默认 30）没有任何键鼠输入
```

关键就是最后那个"安静"条件：**游戏一直在按键/移动鼠标，永远不满足**；真正看片时人是静止的。
所以全屏游戏不会被当成观影（照常计时、到点锁屏），而全屏放电影会暂停计时、不锁屏。
动一下鼠标/按一下键，观影模式立刻退出（继续计时的同时会重新开始算"安静"时间，稳定后再次进入）。

判断结果会连细节写进日志，例如：

```
[15:31:23] 视频检测已启用（模式 2：只看全屏）：全屏且已 10 秒无操作 -> 暂停计时且不锁屏…
[15:31:34] 进入观影模式（全屏 + 已 10 秒无操作）：暂停计时、不锁屏；剩余 44 分钟｜音频:0 活动会话, 峰值0.000, 硬解:0.0%, 全屏:1, 信号:1, 模式:2
[15:31:47] 退出观影模式，恢复计时；剩余 44 分钟
```

`video_detect` 三档：

| 值 | 判定依据 | 适用场景 |
|---|---|---|
| `0` | 不做视频判定 | 只要"闲置 10 分钟暂停"的规则 |
| `1`（默认） | 音频/硬解 + 全屏 + 安静 N 秒 | 普通电脑（有 GPU、有声卡），判得最准 |
| `2` | **只看全屏** + 安静 N 秒（完全不依赖音频与 GPU） | **没有显卡 / 没有声卡的虚拟机** |

> **虚拟机（没有 OpenGL / 没有 GPU）怎么选**：全屏判定是纯 Win32，永远可用；声卡一般有，
> 带声音的视频模式 1 就能判到；GPU 硬解计数器在没有 GPU 的虚拟机里通常**不存在或恒为 0**
> （日志会写 `硬解:计数器不可用` / `硬解:0.0%`），静音视频就判不到 → 这种情况把 `video_detect` 设成 **2**。
> 想确认那台机器到底读到了什么，运行安装目录里的 `mediaprobe.exe`，播个视频看每秒打印的
> `音频:N 活动会话, 峰值X, 硬解:Y%, 全屏:0/1, 信号:0/1, 模式:1|2` 就清楚了。

> 注意：**最大化窗口不算全屏**（没铺满整个显示器，还有标题栏/任务栏）；浏览器 F11、播放器双击画面、
> 独占全屏才算。全屏的 PPT/终端也一样：只要长时间没人操作就会被当成"在播视频"而暂停计时，这是
> "安静"条件的必然代价，介意的话把 `video_quiet_seconds` 调大（比如 120 秒）。

---

## 2. 构建

### 2.1 依赖

| 依赖 | 位置 | 说明 |
|---|---|---|
| MinGW-w64 GCC | `D:\w64devkit\bin\gcc.exe`（GCC 16.2） | 编译 ScreenTime 与应用模块，也用于编译 AWTK |
| AWTK 源码 | **`third_party\awtk`（git 子模块）** | `git clone` 后一行 `git submodule update --init --recursive` 就有，版本随仓库锁定 |
| CMake + Ninja | `D:\w64devkit\bin\cmake.exe` / `ninja.exe` | 编译 AWTK 用（AWTK 自带 CMake 工程） |
| Inno Setup 7 | `C:\Program Files\Inno Setup 7\ISCC.exe` | 只打安装包时用 |

GCC / Win32 部分没有第三方依赖：GDI/GDI+ 截图存 PNG、WinHTTP 调模型、低级键鼠钩子、CNG（bcrypt）做密码哈希。

### 2.2 编译 AWTK（两条命令，产物都在本仓库 `out\` 里）

```powershell
cd D:\Work\ScreenTime
git submodule update --init --recursive          # 首次：拉取 third_party\awtk
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_awtk.ps1 -Backend gl
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_awtk.ps1 -Backend soft
```

产物：`out\awtk_gl\awtk.dll`（OpenGL 版）、`out\awtk_soft\awtk.dll`（软件渲染版），
各带 `libawtk.dll.a` 与 `third_party\SDL2\SDL2.dll`。**构建输出不写进子模块**，所以
`third_party\awtk` 只会因为下面那一行 CMake 补丁而显示"modified"。

**为什么要打补丁**：AWTK 的 CMake 移植漏掉了 `src/lcd/lcd_sdl2.c`（它自己的 SCons 构建会编译这个文件），
而软件渲染（`AWTK_NANOVG_BACKEND=AGGE`）链接时正需要 `lcd_sdl2_init` / `lcd_sdl2_texture_reset`。
`patches\awtk-cmake-lcd-sdl2.patch` 把它加进 `_base_src`，`build_awtk.ps1` 会自动应用（幂等，已应用则跳过）。
这一行对 GL 版无害（SDL2 本来就是依赖）。想还原子模块：

```powershell
git -C third_party\awtk checkout -- cmake/src_libs.cmake
```

`-Reconfigure` 可清空构建目录重来。两个后端只在 `AWTK_NANOVG_BACKEND` 上不同（`GL3` / `AGGE`）；
软件渲染版不申请高分屏标志，AWTK 报的缩放是 1.00，所以在 125% 缩放的屏幕上界面会比 GL 版小一圈
（但清晰、不模糊）——主力机用 GL 版。安装包默认把两套都带上，由启动器运行时自动选（见 §3）。

### 2.3 编译 ScreenTime

```powershell
cd D:\Work\ScreenTime
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1                     # GL 后端（默认）
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Backend soft -Out out\soft\ScreenTime.exe
```

`build.ps1` 现在**默认走 CMake**（根 `CMakeLists.txt`）：先 dot-source `awtk_env.ps1`，按 `$env:AWTK_BACKEND`
（`gl` 默认 / `soft`）选 `out\awtk_gl` 或 `out\awtk_soft`，**从该 AWTK 构建自己的 `build.ninja` 解析**头文件
目录与 `-D` 宏，写成 `build\awtk-env\awtk_env.cmake`，再让 CMake 去配/建。宏列表不手工维护，所以编译宏
永远和对应 `awtk.dll` 的 ABI 一致。

```powershell
cmake -S . -B build\app_gl -G Ninja -DST_AWTK_BACKEND=gl     # 或 -DST_AWTK_BACKEND=soft
cmake --build build\app_gl
ctest --test-dir build\app_gl --output-on-failure             # 只跑 src\core 单测
```

目标（target）分工：

| target | 内容 | 平台 |
| --- | --- | --- |
| `st_core` | `src\core\*.c` → 静态库（计时/惩罚/模型 JSON/颜色令牌/**加解密 + config.dat 容器**） | **Win / Linux / macOS 都要能编**（不碰 `windows.h`、不碰 AWTK、不碰 CNG） |
| `st_core_tests` | `test\unit`，`ctest` 跑 | 三平台 |
| `screentime` | 主程序（AWTK UI） | 目前仅 Windows（`src\*.c` 里还有 243 处 Win32 引用，见 §10 棘轮；`src\platform\` 已经接了一大半） |
| `screentime_launcher` | GL/soft 探测启动器 | Windows |
| `uipreview` | 界面预览壳（`build.ps1 -Preview`） | Windows |

在 Linux/macOS 上 `cmake -S . -B build/x` 只会建 `st_core` + 单测（app 目标自动关掉并打印原因），
这正是移植计划里 P1 的 CI 门禁。

编译宏里包含 `-DAWTK_RES_ROOT="<仓库>/third_party/awtk/res"`（正斜杠）；程序启动时优先用
**exe 同级目录** 的 `res\assets\default\raw\styles\default.bin`，找不到才回退到这条开发路径。

**旧的直接调 gcc 的路子还在**，加 `-Legacy` 就走它；没装 CMake 的机器上 `build.ps1` 会自动回退。
`-Extra`（往 gcc 塞任意开关，例如 `-DST_PWDEBUG`）只在这条路上有效，所以带 `-Extra` 时也会自动走旧路：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Extra '-DST_PWDEBUG'
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Legacy -Backend soft -Out out\soft\ScreenTime.exe
```

看 `build.ps1` 到底下了什么命令（不真编）：

```powershell
ST_DRYRUN=1 powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1          # CMake 路
ST_DRYRUN=1 powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Legacy  # gcc 路（打印完整开关）
```

只看界面（不装钩子、不截图、不计时、不锁热键，可以和正在运行的 `ScreenTime.exe` 同时开）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Preview   # 产出 tools\uipreview.exe
```

> 运行前需要让系统能找到 `awtk.dll` / `SDL2.dll`。开发时用 `run.ps1`（自动把对应 AWTK 构建目录加进 PATH）：
> ```powershell
> powershell -NoProfile -ExecutionPolicy Bypass -File .\run.ps1
> powershell -NoProfile -ExecutionPolicy Bypass -File .\run.ps1 -Extra '--config','D:\path\my.ini'
> ```
> 等价的手工做法（GL 后端为例）：
> ```powershell
> $env:PATH = 'D:\Work\ScreenTime\out\awtk_gl;D:\Work\ScreenTime\out\awtk_gl\third_party\SDL2;' + $env:PATH
> .\ScreenTime.exe
> ```
> 安装后的版本把这两个 DLL 复制到 exe 旁边，就不需要改 PATH。

### 2.4 把 AWTK 开关喂给 CMake 时踩过的两个坑（别再踩）

1. **`build.ninja` 里的 `-D` 值是 ninja 转义过的**。写 `build.ninja` 时宏值带引号会被存成
   `... TEXT_API=1"` 这种带反斜杠引号的形式。直接搬到 CMake 变量里，就会变成
   `-D"SB_CONFIG_EXPERIMENTAL_TEXT_API=1\"`，gcc 直接报错。`awtk_env.ps1` 里的
   `Get-CleanFlagValue` 负责把 ninja 引号转义剔掉。
2. **CMake 列表不能写成 `set(X "a";"b")`**。CMake 会报 `Argument not separated from preceding token
   by whitespace`，然后把引号**字面保留**到元素里，递给编译器的是 `-I"C:/x"`（同样是
   `no input files` / `No such file or directory`）。所以 `QuoteList` 吐出的是一行一个带引号元素：
   ```cmake
   set(AWTK_INCLUDE_DIRS
     "D:/.../awtk/src"
     "D:/.../awtk/3rd/SDL/include"
   )
   ```

两个坑的同一个现象：**configure 能过，编译（或链接）阶段才爆**，而且看上去像是“没输入文件”。

## 3. 安装 / 卸载

**给别人的安装包**（推荐，普通用户不需要 PowerShell）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\installer\make_installer.ps1
# 产物（默认 -Backend auto：一个包自适应所有机器）：
#   dist\ScreenTimeSetup-1.1.3.exe        4.5 MB，Inno Setup 7 安装包（含卸载程序）
#   dist\ScreenTime-1.1.3-portable.zip    6.0 MB，免安装绿色包
#
# 也可以只打单后端的包（一般不需要）：
#   -Backend gl   -> dist\ScreenTimeSetup-<版本>.exe        （只有 OpenGL 后端）
#   -Backend soft -> dist\ScreenTimeSetup-<版本>-soft.exe   （只有软件渲染后端）
```

**默认包是自适应环境的**：安装后目录长这样——

```
%LOCALAPPDATA%\ScreenTime\
  ScreenTime.exe      ← 启动器（几十毫秒，探测 OpenGL 后拉起下面某个后端，然后自己退出）
  gl\ScreenTime.exe   ← AWTK OpenGL 构建（有可用 OpenGL 3 时用，界面按 DPI 缩放）
  soft\ScreenTime.exe ← AWTK 软件渲染构建（没有 OpenGL 时用，完全不碰显卡驱动）
  config.dat, screenshots\, logs\   ← 两个后端共用同一份配置与数据
```

启动器会建一个隐藏窗口 + 临时 OpenGL 上下文读 `GL_VERSION`：主版本 ≥ 3 就走 `gl\`，
否则（或创建上下文失败）自动落到 `soft\`。探测和启动过程**都不会弹窗/崩溃**，
选了哪个后端写进 `logs\launcher.log`：

```
[2026-10-28 14:15:13] 启动器: OpenGL 探测: GL_VERSION="4.6.0 - Build 32.0.101.7085" -> 可用 GL 后端
[2026-10-28 14:15:13] 启动器: 已启动 gl 后端
```

想手动强制看另一个后端：`ScreenTime.exe --backend soft`（或 `--backend gl`）。
只有"两个后端目录都缺失"时才会弹一次错误提示。

安装包行为：按用户安装（**不需要管理员权限**）、默认装到 `%LOCALAPPDATA%\ScreenTime`、
升级时沿用原目录且**不会动** `screenshots\logs\config.dat`、可选「开机自动启动」与「桌面快捷方式」、
写开始菜单快捷方式、注册到「应用和功能」里可以正常卸载（交互式卸载会问是否连截图/日志/配置一起删，
静默卸载一律保留个人数据）。安装包是 **64 位**的（程序本体与两个 DLL 都是 64 位），32 位 Windows 装不了。

静默安装/卸载与打包脚本细节见 [installer\README.md](D:\Work\ScreenTime\installer\README.md)。

**给本机开发用的脚本**：

```powershell
.\install.ps1                     # 复制到 %LOCALAPPDATA%\ScreenTime + 开机自启 + 启动
.\install.ps1 -NoAutoStart        # 不开自启
.\install.ps1 -SkipBuild          # 只复制（不重新编译）
.\uninstall.ps1                   # 结束进程 + 删除自启项（保留截图和日志）
.\uninstall.ps1 -RemoveFiles      # 连安装目录一起删
```

安装目录长这样（AWTK 的资源根目录就是 exe 所在目录）：

```
%LOCALAPPDATA%\ScreenTime\
  ScreenTime.exe
  awtk.dll                                   # 6.1 MB
  SDL2.dll                                   # 1.9 MB
  res\assets\default\raw\styles\default.bin   # 主题，67 KB
  res\assets\default\raw\images\xN\cursor*.png# 鼠标指针（可选，缺了就退回系统指针）
  config.dat                                 # Hidden，加密配置（首次运行自动生成）
  screenshots\ , logs\
```

安装包和脚本都只复制上面这几个文件（合计约 8 MB），**不会**把 AWTK 的 83 MB `assets\default` 整个搬过来，
也**不再分发任何配置文件**（`config.dat` 由程序首次运行时自己生成）。
中文字体在运行时从 `C:\Windows\Fonts\`（simhei → simfang → simkai → STZHONGS → STSONG）里挑第一个能用的，
用 AWTK 的 stb 字体接口注册成 `default`，所以字体也不用打包。

自启写在 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\ScreenTime`，
值是 `"<安装目录>\ScreenTime.exe" --config "<安装目录>\config.dat"`。

## 4. 配置（加密存储 + 界面里改）

程序目录下的 **`config.dat`**：AES-256-CBC 加密的二进制文件（文件头 `STCF`），首次运行自动生成
（默认密码 `12345678`），文件属性是 Hidden。**用记事本打开只会看到乱码**，改配置只有两条路：

1. 程序里的 **「家长设置」→ 保存**（推荐，所有选项都有界面，见 §4.2）；或
2. 托盘菜单 →「家长设置（需密码）」→ 同一个界面。

改完点「保存」**立即生效**（截图相关开关当轮就生效；改限时/休息会开始一个新的计时会话）。
`config.dat` 里 `key = value` 的键名与含义如下（界面里对应哪些项见括号）：

| 键 | 默认 | 含义 |
|---|---|---|
| `session_minutes` | 45 | 每次限时使用分钟数（限时使用） |
| `break_minutes` | 15 | 触发后强制休息分钟数（强制休息） |
| `warn_minutes` | 5 | 剩余不足多少分钟开始变红提醒（锁屏前提醒） |
| `idle_pause` / `idle_seconds` | 1 / **600** | 闲置多久算"人不在"并暂停计时（默认 10 分钟；0 或 `idle_pause=0` 则一直计时） |
| `idle_reset` | 1 | 1 = 长闲置后回来**重新开始计时**（满时长）；0 = 接着之前的剩余时间继续 |
| `video_detect` | 1 | 视频检测：`0` 关 / `1` 音频·硬解+全屏（默认）/ `2` 只看全屏（无 GPU/无 声卡的虚拟机用这个） |
| `video_quiet_seconds` | 30 | 全屏后至少多少秒没有键鼠操作才算"在看视频"——用来把**游戏**排除掉（游戏一直在输入） |
| `penalty` | 1 | 提前解锁扣减下次时长 |
| **`screenshot_enabled`** | **1** | **截图总开关：0 = 完全不截图、不识别、不落盘** |
| `screenshot_interval` | 60 | 截图/识别间隔（秒） |
| `save_screenshots` | 1 | 0 = 识别完删掉截图（只留文字记录） |
| `vision_enabled` | 1 | 0 = 不请求模型（只存图） |
| `keep_days` | 7 | 截图保留天数，0 = 永久 |
| `screenshots_max_mb` | 1500 | 截图目录**总大小上限**（MB），超出从最旧的日期目录开始整删；0 = 不限 |
| `max_image_width` | 1280 | 送模型的截图宽度（多屏整屏等比缩放） |
| `api_url` | `http://192.168.6.220:8177/v1` | OpenAI 兼容地址，自动拼 `/chat/completions` |
| `model` | `qwen3.8-flash-next-iq3_xxs` | 模型名 |
| `api_key` | 空 | 需要时填，会作为 `Authorization: Bearer` |
| `wrong_penalty_seconds` | 30 | 密码错误追加的休息秒数 |
| `block_hotkeys` | 1 | 锁屏期间屏蔽快捷键 |
| `start_hidden` | 1 | 1 = 启动时不显示任何窗口；0 = 启动时显示状态窗口 |
| `show_tray_icon` | 1 | 1 = 隐藏时在右下角显示托盘图标；0 = 完全不可见 |
| `password_hash` / `password_salt` / `pw_iterations` | 自动生成 | 密码的 PBKDF2-HMAC-SHA256 哈希、盐、迭代次数（由「修改密码」界面生成） |

指定别的配置档：`ScreenTime.exe --config D:\path\my.dat`（截图/日志会放在该文件同级的 `screenshots` / `logs`）。

### 4.0 接口地址、HTTPS、代理

设置界面（家长设置 → 高级 → 识别与密码）里，接口地址和模型名称右边各有一个按钮：

* **常用接口**：列出 14 个预置的 OpenAI 兼容接口（OpenAI / DeepSeek / 阿里百炼 / 硅基流动 / Kimi /
  智谱 / 火山方舟 / 千帆 / OpenRouter / Groq / 本机 Ollama / LM Studio / vLLM / 局域网自建示例），
  点一下就把地址（以及建议的模型名）填进输入框，再点「保存」生效。要别的地址直接在输入框里手写。
* **获取模型**：用当前填的接口地址 + 密钥去 `GET <接口>/models`，把服务器返回的模型列成按钮，
  点一个就填进"模型名称"（再点「保存」）。拉取是后台线程做的，不会卡界面；失败会把原因显示在页面上
  （和下面那张表一样的说法）。

程序调用的是 OpenAI 兼容接口（`<api_url>/chat/completions`），HTTP 和 **HTTPS 都支持**：

* `api_url` 写 `http://host:port/v1` 或 `https://host/v1` 都行；`https://` 不带端口默认走 **443**，
  证书按 Windows 的信任链校验（WinHTTP / schannel，TLS 1.2/1.3）。
* `proxy = 127.0.0.1:7890`：走 **HTTP 代理**（云端 https 接口通常需要；留空=直连）。
  注意 WinHTTP **不支持 SOCKS**，要给 HTTP/HTTPS 代理端口；写 `http://host:port` 也认。
* `tls_insecure = 1`：跳过证书校验，**只给自签证书的内网用**（默认 `0`，正常校验）。
  更正规的做法是把自签根证书装进「受信任的根证书颁发机构」。
* 启动日志会打印当前接口策略，排查时先看这一行：

  ```
  模型接口：https://ai.example.lan/v1（HTTPS；代理：直连；证书校验：正常）
  ```

失败时不再只写"请求失败"，而是给具体原因（见下表），一句话就能定位：

| 日志里的提示 | 常见原因 |
|---|---|
| `HTTPS 证书不受信任…` | 自签证书没装根、或 `tls_insecure` 没开 |
| `HTTPS 证书与主机名不匹配` | `api_url` 里的域名和证书里的 SAN 不一致 |
| `HTTPS 证书已过期` / `无法检查吊销状态` | 证书过期、或本机时间不对/无法联网查 CRL |
| `TLS 握手失败（对方端口可能不是 HTTPS…）` | **端口只说明文 HTTP**（例如现在的 `192.168.6.220:8177`） |
| `TLS 需要客户端证书但取不到私钥` | 证书存储/凭据异常，或被安全软件拦截 |
| `域名解析失败` / `连接被拒绝` / `连接超时` | 地址、端口、网络或代理问题 |

> 现状提醒：局域网那台 `http://192.168.6.220:8177` **只支持明文 HTTP**（同端口发 TLS 会被直接断开、443 没监听），
> 所以 `api_url` 只能写 `http://`。想在局域网内上 HTTPS，最省事是在它前面加一层 TLS 反向代理
> （Caddy 的 `reverse_proxy 192.168.6.220:8177`），再把 `api_url` 换成 `https://那台反代的域名/v1`，
> 程序这边不用改代码。

**想确认某台机器/某个地址能不能走 HTTPS**：安装目录里带了一个 `httpget.exe`，它和程序识别请求走的是
同一条 WinHTTP 路径，直接给它一个地址就能验（能打印出内容和 `结论：HTTPS 通道可用` 就是正常）：

```powershell
# 拿到 200 和网页内容 -> 说明本机 TLS 正常
.\httpget.exe https://www.example.com/
# 拿到 401 + "Authentication Fails" -> 说明 TLS 通了、真接口也打到了（只是没给 key）
.\httpget.exe https://api.deepseek.com/v1/models
# 对照局域网那台
.\httpget.exe http://192.168.6.220:8177/v1/models
```

实测（2026-11-09，本机）：`https://www.example.com/` → **HTTP 200 + 300 字节 HTML**；
`https://api.deepseek.com/v1/models` → **HTTP 401 + `Authentication Fails (governor)`**；
`http://192.168.6.220:8177/v1/models` → 200 + 模型列表。**即 HTTPS 路径本身是通的。**

**从旧版升级**：如果目录里还有老版本的明文 `config.ini`，程序第一次启动会自动读它、加密成 `config.dat`，
并把原文件改名为 `config.ini.bak`（不再生效，可自行删除）。原来的设置和密码都会保留。

### 4.1 密码怎么存、怎么换

* 比较密码用 **PBKDF2-HMAC-SHA256 + 16 字节随机盐 + 20000 次迭代**，常量时间比较；明文只在内存里存在几毫秒
  （用完清零），**永不落盘**。算法实现在 `src\core\crypto.c`（可移植，三平台同一份代码），
  以前用的是 CNG `BCryptDeriveKeyPBKDF2`，换过来时逐字节对过（见 §4.3）。
  现在只有「取随机数」还走 CNG（`BCryptGenRandom`），那是平台层的事。
* **换密码**：程序里 →「家长设置」→ 输密码进入 → 点 **「识别与密码」** → 在「新密码 / 确认新密码」里各输一遍
  （至少 4 位，两次必须一致）→ 点「保存」。界面会立刻生成新的哈希写进 `config.dat`，
  **改完立即生效、不用重启**：存完就能用新密码过家长验证，也能用来解锁。
* 首次运行且没有哈希时，默认密码就是 `12345678`（想换就在上面那一步改，随时能改）。

### 4.2 家长设置（配置界面）

窗口右下角点 **「家长设置」**（或托盘右键 →「家长设置（需密码）」）→ 输入家长密码 → 进入设置界面。
窗口会自动放大到 680×460 逻辑像素的两列表单：

* **左列**：限时使用 / 强制休息 / 锁屏前提醒 / 空闲暂停计时 / 空闲判定秒数 / 提前解锁扣时长 /
  密码错误加时 / 锁屏屏蔽快捷键
  （其中「锁屏前提醒（分钟）」同时控制休息前那个倒计时提醒页，填 0 = 不提醒）
* **右列**：**定时截图** / 截图间隔 / 保存截图文件 / 送模型识别 / 截图保留天数 / 启动时隐藏界面 /
  显示托盘图标 / 送图最大宽度
* 数值项用 `-` / `+` 按钮调（到上下限会自动禁用对应按钮），开关项显示「开 / 关」，点一下切换
* 底部四个按钮：**识别与密码**（子页：接口地址 / 模型 / API 密钥 / 修改密码 / 打开日志目录）、
  **恢复默认**（只重置时间、截图、界面类开关，密码与识别配置保留）、**取消**（丢弃改动、窗口缩回）、
  **保存**（加密写盘并立即生效）

进入设置界面时窗口会临时放大；取消/保存后自动缩回右下角的状态窗口，尺寸不会“带回去”。
锁屏触发时如果正停在设置界面，会自动退出设置界面再锁屏。

### 4.2.5 加载配置只能走 `ConfigLoadMigrate`（顺序错过一次，家长密码会被顶掉）

`ConfigSave` 成功后会把内存里的明文口令 `SecureZeroMemory`（明文不许进文件）。所以老版明文
`config.ini` 迁移成加密 `config.dat` 时，**必须先生成哈希再保存**；以前是 `ConfigLoad → ConfigSave
→ ConfigFinalizePassword`，保存把明文口令清了，哈希永远生成不出来，`ConfigFinalizePassword`
接着以为"第一次运行"，把口令换成内置默认 `12345678` —— 用户的家长密码就这么被顶掉。
现在这条顺序只有一份：`ConfigLoadMigrate`（`src/config.c`），`main.c` 和测试都调它。
钉住它的测试：`test/run_ini_migrate.ps1`（造一份带 `password = hunter2` 的老 ini → 迁移 →
断言 `hunter2` 验通、`12345678` 验不通、老 ini 改名成 `.ini.bak`、`config.dat` 仍是隐藏文件），
已进 CI 的 app(windows) job。

### 4.3 config.dat 的加解密（P3：自己实现，不用 CNG / 不用 OpenSSL）

`config.dat` 是一个**固定字节格式**的密封容器，格式已经冻结，改一个字节老用户的配置和家长密码就全废：

| 偏移 | 长度 | 内容 |
|---|---|---|
| 0 | 4 | magic `STCF` |
| 4 | 4 | 版本 = 1（小端） |
| 8 | 4 | PBKDF2 迭代次数 = 12000（小端） |
| 12 | 16 | 盐 |
| 28 | 16 | AES IV |
| 44 | … | AES-256-CBC + PKCS#7 密文（明文是 UTF-8 的 `key = value` 文本） |

实现只在一处：`src\core\blob.c`（容器）+ `src\core\crypto.c`（SHA-256 / HMAC / PBKDF2 / AES-256-CBC）。
**为什么不链 OpenSSL / mbedtls / CNG**：跨平台要的是「三平台解出来的字节完全一样」，多一套实现就多一处对不上的可能；
自己这一份有标准向量、金样文件和 CNG 互操作测试钉着，也不用给 deb / AppImage 增加运行时依赖。
随机盐/IV 仍向平台要（`PwRandomSalt`）。

三条测试（改这块代码任何一处都得全跑）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File test/run_unit.ps1        # SHA/HMAC/PBKDF2/AES 标准向量 + STCF 金样
powershell -NoProfile -ExecutionPolicy Bypass -File test/run_cfgcompat.ps1   # 和 CNG 字节级一致 + 双向互解
powershell -NoProfile -ExecutionPolicy Bypass -File test/run_cfg_roundtrip.ps1  # 走 ConfigSave/ConfigLoad/PwVerify 真路径
# 再拿这台机器上真实的 config.dat 验一次（只打印长度和键名，不打印值）：
powershell -NoProfile -ExecutionPolicy Bypass -File test/run_cfgcompat.ps1 -ConfigFile "$env:LOCALAPPDATA\ScreenTime\config.dat"
```

金样不是我们自己封的，是 `tools\goldencfg.py`（用 Python 独立实现的 PBKDF2 + AES）封出来的，
C 代码必须解得开、并且用同样的盐/IV 重新密封要能**逐字节复现**；`test\unit\blob_test.c` 由
`tools\gen_blob_test.py` 生成。改格式时记得重新生成。

踩过的三个坑，记在这：

1. **CNG 对坏填充很宽松**：改过盐的 blob，CNG 会「解」成一堆乱码交给上层，我们的实现按 PKCS#7
   严格校验、直接判解不开（`ConfigLoad` 返回 0，上层退回默认值）。合法文件两边完全一致，
   只有已经坏掉的文件行为不同 —— 这是变好了，但别当成回归。
2. **CBC 没有 MAC**：只改最后一下密文字节，填充可能仍然合法，明文尾巴变乱码而已。所以现在
   **不能**断言「随便篡改必定失败」。要做真正的完整性，得给容器加 HMAC（`ST_BLOB_VER` 升到 2，
   并且继续能读 v1），已列入移植计划待办。
3. **`config.dat` 是隐藏文件**（`WriteAllHidden`），CRT 的 `fopen("wb")` 打不开隐藏文件，报的是
   `EACCES`/`ERROR_ACCESS_DENIED`，看着像「被杀软占用」。测试里要先 `SetFileAttributesW(..., FILE_ATTRIBUTE_NORMAL)`。
   还有：跑集成测试的脚本会先删掉旧 exe 再编译，不然编译失败时会跑到上一次的二进制，骗人。

## 5. 产物

```
ScreenTime.exe                             # 233 KB（AWTK 在 DLL 里）
awtk.dll / SDL2.dll                        # 运行时依赖（安装时复制到 exe 旁边）
res\assets\default\raw\styles\default.bin  # AWTK 主题
config.dat                                 # Hidden 属性，AES 加密（首次运行自动生成）
screenshots\2026-10-08\15-03-24.png        # 每分钟一张（截图开关关掉就不产生）
logs\activity.log                          # 人读：启动/锁屏/解锁/识别结果
logs\activity.jsonl                        # 机读：JSON 行，便于统计
```

识别结果格式（模型被要求输出三行）：

```
正在使用DeepSeek开发“屏幕使用时间管理”工具，处理代码任务与进程调度问题。
类别：工作
专注程度：高
```

## 6. 界面（AWTK）

界面由 AWTK 绘制：平时是一个 470×240 逻辑像素的窗口，里面六个整窗重叠的页面
（状态 / 家长验证 / 设置表单 / 识别与密码 / 锁屏 / 休息提醒）按需切换；进入设置表单时窗口临时放大到 760×520。
非当前页会被同时设成 `visible=0` 和 `sensitive=0`——AWTK 的命中测试**不看 `visible`**，只把当前页设成
`sensitive=0` 才能避免隐藏页面把鼠标事件吞掉。
**休息提醒不会另开窗口**：它只是把右下角那个窗口的内容换成提醒页（倒计时 + 「知道了」），
这样单窗口模型不变、也不需要任何平台相关代码，将来移植到 Linux 时照旧可用。
提醒期间窗口会临时置顶（`HWND_TOPMOST` + `SWP_NOACTIVATE`，不抢键盘焦点），
关掉提醒或锁屏时恢复普通层级。

* **启动时**：默认没有任何窗口（`start_hidden=1`），右下角有一个托盘图标（蓝黄盾牌）。
  **启动过程完全不闪**：窗口在创建那一刻就被放到屏幕外并隐藏，布局好右下角之后才决定是否显示
  （详见 §8.1 里 SDL 那条坑）；`start_hidden=0` 时则在布局完成后一次性出现在右下角，也不会先闪在别处。
  想换成自己的图标，把一张 `.ico` 放到 exe 同级并命名 `ScreenTime.ico` 即可（标题栏/任务栏图标也会跟着变）。
  把 `show_tray_icon` 设成 0 就连图标都没有；这时想恢复窗口，**再运行一次 `ScreenTime.exe`** 即可
  （单实例分支会给已运行实例发 `WM_SHOWREQ`，把窗口显示出来）。
  注意：托盘图标只在窗口**隐藏**时存在；窗口显示着的时候图标会先撤掉。
* **状态窗口**：剩余时间（大字）、会话进度条（剩余比例，快到时变红）、本次会话时长、将在几点锁屏；
  底部三个按钮按动作等级分三档：「家长设置」是蓝色胶囊（主动作，靠右）、「立即休息」是珍珠胶囊、
  「重载配置」是文字链接，不再是一排同样大的方块。
  快到点时整页换成深色底（提醒不靠第二种强调色，换表面本身就是强调）。
  窗口里**不显示截图/识别相关信息**，也不写任何“怎么结束进程”的提示。
  窗口固定贴在屏幕**右下角**（距工作区右边 24px、距底边 12px），标题栏只有最小化和关闭按钮（没有最大化）；
  如果分辨率/DPI 变了或者窗口被拖出屏幕，程序会自动把它贴回右下角。
* **点状态窗口的 X**：程序隐藏到系统图标区域（屏幕右下角托盘），任务栏图标消失，计时与锁屏照常继续；
  托盘图标悬停显示剩余时间，**单击或双击托盘图标**恢复窗口，右键菜单有「显示窗口 / 立即休息 / 重载配置 / 家长设置（需密码）」。
  Win11 上托盘图标可能收在 `^` 展开区里。
  X 永远不会退出程序，托盘菜单里也**没有退出项**——结束程序仍然只能通过任务管理器。
* **家长设置页**：在同一个窗口里切换页面（不是新开对话框），有「家长密码」输入框 + 「确定 / 取消」。
  密码框是掩码的（`INPUT_PASSWORD`），回车等于点「确定」，ESC 等于「取消」；验证通过后进入**设置表单**
  （窗口临时放大到 760×520 逻辑像素，两列 16 项 + 「识别与密码」子页，详见 §4.2）。
* **键盘操作**（交互走查 P0 补的）：`Tab` / `Shift+Tab` 在当前页内走焦点（焦点环是 2px Focus Blue，
  与选中态的 2px Action Blue 分得很开）；`Enter` 在焦点控件上就是激活它，没有焦点控件时执行当前页主动作
  （设置页 / 识别与密码 = 保存，模型页 = 获取列表，提醒页 = 知道了）；`Esc` = 取消 / 返回；
  `Ctrl+S` = 保存设置。锁屏仍然没有任何键盘退出路径：`ESC` 和 `Tab` 在锁屏下被吞掉。
* **改设置不点「保存」不会静默丢**：第一次点「取消」只会把按钮变成「放弃改动？」再确认一次；
  中途被锁屏打断或收进托盘时会先存草稿，再进设置页时恢复（明文新密码不存草稿）。
* **锁屏页**：整屏铺满、置顶（Win32 `SetWindowPos(HWND_TOPMOST)` + 去掉标题栏）、鼠标被 `ClipCursor` 限制在屏幕内，
  纯黑底 + 白色「强制休息中」+ 超大倒计时 + 掩码密码框 + 同宽的蓝色「解锁」胶囊；
  最下面一行小字告诉用户不输密码的话几点自动解锁（不重复上面那句话）。
  弹出锁屏时会**主动抢前台和键盘焦点**，直接敲密码就行，不需要先点密码框；
  点到屏幕空白处也不会丢焦点（程序每 0.25 秒把焦点按回密码框）。
  回车或点「解锁」提交密码；**ESC 被吞掉**，锁屏时最小化/移动/关闭窗口的系统命令也被吞掉；
  就算锁屏前窗口被「显示桌面」最小化了，锁屏时也会自动还原成整屏。
  解锁后如果之前是隐藏模式，状态窗口**不会**突然弹出来。
  空密码按回车只提示「请输入密码」，**不算密码错误**（不记次数、不加罚时）。
* **分辨率 / 缩放**：100%～150% 缩放、1920×1080 / 1600×900 / 1366×768 / 1280×720 / 1024×768 / 800×600 / **640×480** 都实测过：
  状态窗口自动贴右下角（`SPI_GETWORKAREA`，含任务栏），锁屏铺满整屏；矮屏（逻辑高度 < 660，约 1024×768 及以下）
  会自动切到紧凑排版（字号与间距整体缩小），避免倒计时和提示行挤在一起。

### 6.1 设计令牌（`src\core\tokens.h` + `src\theme.c` / `src\theme.h`）

界面不再在 UI 代码里写死 `rgb(...)` 和零散的圆角：所有颜色 / 字号 / 间距 / 圆角集中在
`theme.h` 的 `PAL` 与 `T_*` / `SP_*` / `R_*` 宏里，按仓库根目录的 `DESIGN.md`（Apple 风
设计语言描述）对齐：一个强调色（Action Blue `#0066cc`）、浅色页面用 canvas/parchment，
提醒与锁屏换深色表面（`surface-tile-1` / `surface-black`），1px 发丝线代替阴影。

常用入口：`StButton(w, kind, onDark)`（蓝胶囊 / 珍珠胶囊 / 文字链接 / chip / 步进 chip）、
`StEdit`、`StCard`、`StPage`、`StHairline`、`StPill`。**注意状态要写全**：AWTK 在输入框为空时
用 `empty` / `empty_focus` 状态取样式，漏了这些状态就会在没文字时退回主题的方角默认值。

hover / 按压 / 焦点也都在样式层写好了：`over` / `pressed` / `focused` 各换一档实心色加 1px 位移
（AWTK 没有 `scale()` 也没有过渡动画）。**但样式写了不等于会生效**：AWTK 里
`widget->focusable` 默认是 `FALSE`，不 `widget_set_focusable(w, TRUE)` 的控件既拿不到键盘焦点，
`focused` 状态也永远不参与画刷——焦点环根本画不出来。`MakeBtn` / `MakeEdit` /
`MakeTextEdit` 里已经统一设了，新加控件时别忘了。

浅色面上的错误文字用 `PAL.errorOnLight`（`#d70015`）而不是深色面的 `PAL.error`：`#ff3b30` 在白底
只有 3.55:1，在 `tile1` 上也只有 4.20:1，都不过 WCAG AA；所以深色面那个红调成了 `#ff514a`
（黑底 6.53 / tile1 4.63），浅色面仍单独一个令牌。`PAL.ink48`（`#6e6e73`）在小字号下是 5.07:1。

**颜色值只写在 `src\core\tokens.h`（`ST_C_*`）**，`theme.c` 的 `PAL` 就是用这批宏初始化的。
这样 `test\unit\tokens_test.c` 能直接对界面真在用的 fg/bg 组合做对比度断言（测的就是画的）：
`bash test/run_unit.sh` 会把每一项的实际比值打出来。改坏一个灰度、或把深色面的红拿去白底上用，
CI 直接红。要改值就改 `ST_C_*`，并保证对比度测试仍过。

### 6.2 界面预览壳 `tools\uipreview.exe`

改 UI 时不必每次跑真程序（真程序会装键盘钩子、锁屏、抢焦点）。`build.ps1 -Preview` 把
`src\main.c` 换成 `tools\uipreview.c`：同样的 `ui_awtk.c`，但没有计时/钩子/截图/单实例互斥，
家长密码在内存里是 `12345678`。带参数直接跳到某一页：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Preview
tools\uipreview.exe            # 状态页
tools\uipreview.exe settings   # 基本设置（其它：parent / advanced / presets / models / warn / lock）
```

逐页截图核对（预览壳会被正在运行的锁屏盖住，所以用 `PrintWindow` 抓客户区）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\shootall.ps1            # 八页全跑
powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\shootall.ps1 lock warn  # 只跑指定页
# 图写到 test\preview\<页面>.png（已在 .gitignore 里）
```

跳页用的是只有预览构建才编译的 `UiGoto()`（`ui.h` 里 `#ifdef ST_UI_PREVIEW`），正式 exe 里不存在。

键盘操作也用预览壳验（预览壳不装键盘钩子——钩子在 `hooks.c`，只有正式 `main.c` 会 `HooksInstall`，
所以 `PostMessage` 送键就能驱动 AWTK）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\keytest.ps1 -Page settings -Keys tab,tab -Shot test\preview\kb.png
powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\keytest.ps1 -Page settings -Keys enter   # 日志里会出现「家长设置已保存：…」
powershell -NoProfile -ExecutionPolicy Bypass -File test\preview\keytest.ps1 -Page models  -Keys ctrls    # 拉模型列表
```

`-Keys` 认 `tab` / `stab` / `enter` / `esc` / `ctrls` / `move:x,y`（`move:` 是 `WM_MOUSEMOVE`，
用来做 hover）。`-Focus settings_save` 之类的会把焦点先放到某个控件上（配合截图看焦点环），
`-State over|pressed|focused` 则强行把控件置成那一态。脚本会把日志尾部打出来，
判据看日志（动作有没有真执行）加图（反馈看得见）。

## 7. 已知边界

* 这是**自律工具，不是安全边界**：能进任务管理器就能结束它；能改文件就能重置它
  （比如直接把 `config.dat` 删掉，程序会按默认值重建，密码退回 `12345678`）。
* `config.dat` 的加密是**防翻看、防随手篡改**级别的：密钥口令编译在 exe 里（每次保存用新的随机盐 + PBKDF2
  派生 AES-256 密钥），所以拿记事本看不到内容、孩子也不能直接改「限时 45 分钟」；但会逆向的人仍能解开。
  它不能替代账户权限——给孩子用标准账户，别用管理员账户。
* 升级时会留下 `config.ini.bak`（老版的明文配置），里面是明文设置与密码哈希。确认迁移成功后**建议删掉它**。
* 单实例：重复启动不会开第二份，而是让已运行实例显示窗口。
* 界面依赖 `awtk.dll`（6.1 MB）与 `SDL2.dll`（1.9 MB）：**必须和 exe 放在一起**，
  另外 exe 同级要有 `res\assets\default\raw\styles\default.bin`；开发时若不复制资源，
  程序会回退到编译期写死的 `<仓库>/third_party/awtk/res`（由 `build.ps1` 按当前检出路径传入）。中文字体从系统字体目录读，不打包。
* **`awtk.dll` 有两种，不能混用**：GL 版（`out\awtk_gl`）需要可用的 OpenGL 3；
  软件渲染版（`out\awtk_soft`）不依赖任何图形驱动，但没有高分屏缩放（AWTK 报 1.00）。
  装错包的表现是：要么启动即崩（日志停在 `阶段：界面：tk_init`），要么界面在 125% 屏上偏小。
* 模型不可达时只记日志（`请求失败（无法连接或超时）`），不影响锁屏计时。
* 多屏：截图与锁屏都覆盖整个虚拟桌面（`SM_XVIRTUALSCREEN` 等）。
* 锁屏期间不截图（截了也只是锁屏画面），日志里也不会出现该时间段的识别记录。
* 截图总开关关闭时，`screenshots\` 不增长、也不发任何请求（只剩锁屏与日志）。
* 每次重启程序都会重新开始计时会话；只想改配置不必重启，用「家长设置 → 保存」即可。

## 8. 源码结构

```
VERSION           版本号（安装包与程序内显示都用它）
build.ps1         gcc 编译 src\*.c -> ScreenTime.exe（-Out 指定输出路径，-Backend gl|soft 选渲染后端，
                  -Preview 把 main.c 换成 tools\uipreview.c 编界面预览壳；参数走 gcc 响应文件，避开 PowerShell 引号坑）
run.ps1           开发时运行工作区的 exe（把 AWTK 构建目录加进 PATH）
awtk_env.ps1      AWTK 头文件目录 / 编译宏 / 导入库路径（从所选构建的 build.ninja 自动解析，保证 ABI 一致）
build_awtk.ps1         编译 AWTK（-Backend gl|soft 各一棵，产物在 out\awtk_gl、out\awtk_soft），
                       并自动应用 patches\ 下的 CMake 补丁
patches\awtk-cmake-lcd-sdl2.patch  给 AWTK 的 CMake 补上 src\lcd\lcd_sdl2.c（软件渲染构建需要）
launcher\launcher.c   启动器源码：探测 OpenGL 后拉起 gl\ 或 soft\ 后端（自适应安装包用）
build_launcher.ps1    编译启动器 -> out\launcher\ScreenTime.exe
installer\        Inno Setup 7 安装包：ScreenTime.iss（UTF-8 带 BOM）+ make_installer.ps1（纯 ASCII 打包脚本）+ README.md
dist\             安装包产物：ScreenTimeSetup-<版本>.exe / -soft.exe，ScreenTime-<版本>-portable.zip / -portable-soft.zip
src/main.c        入口、会话计时（已接 core）、截图线程（含截图总开关）、单实例、清理过期截图、配置迁移
src/core/         **无平台依赖的核心层**（不含 windows.h / awtk.h，三平台都能编，有单测）：
                    session.c/.h  会话计时状态机（空闲/观影/warn/锁屏判定，返回 action 位让平台层执行副作用）
                    policy.c/.h   提前解锁扣时长、密码错误加罚时、空密码不算错
                    model_list.c/.h  从接口返回的 JSON 里抠模型 id
                    tokens.c/.h   颜色令牌 ST_C_*（颜色的唯一出处）+ WCAG 对比度计算
src/ui.h          UI 层接口：UiInit / UiRun / UiShutdown / LockBegin / LockEnd / LockIsActive（+ 预览壳用的 UiGoto）
src/ui_awtk.c     AWTK 界面层：状态页/家长验证/设置表单/识别与密码/锁屏页、托盘、全屏锁屏、Win32<->AWTK 桥接
src/theme.c/.h    设计令牌：调色板 PAL（值来自 src/core/tokens.h）/ 字号 T_* / 间距 SP_* / 圆角 R_* + 组件样式 StButton/StEdit/StCard/…
DESIGN.md         界面设计语言（颜色/字号/圆角/组件的单一真相来源，theme.h 的令牌按它对齐）
src/config.c/.h   配置：加密读写（AES-256-CBC）、老明文 ini 迁移、默认值、密码哈希落地
src/crypt.c/.h    CNG/bcrypt 的 AES-256-CBC 加解密 + 文件头格式（magic STCF / 版本 / 迭代次数 / 盐 / IV）
src/passwd.c/.h   PBKDF2-HMAC-SHA256（CNG bcrypt）、随机盐、十六进制编解码、常量时间比较
src/capture.c/.h  GDI 抓屏 + StretchBlt 缩放 + GDI+ 存 PNG
src/vision.c/.h   base64 + WinHTTP POST + 响应 JSON 解析（含 \u 解码）
src/hooks.c/.h    WH_KEYBOARD_LL / WH_MOUSE_LL：输入活动统计 + 锁屏期屏蔽快捷键
src/logger.c/.h   activity.log / activity.jsonl
src/util.c/.h     路径、时间戳、UTF-8/宽字符、Base64、JSON 转义
legacy\           AWTK 之前的纯 Win32 UI 快照（statuswin.c / lock.c / 旧 build.ps1），可独立编译，只作参考
tools/selftest.c      独立自测：截图 -> 模型识别（控制台）
tools/capdebug.c      独立自测：只截图存 PNG，检查抓屏/缩放
tools/pwtest.c        独立自测：PBKDF2 派生/校验，可离线核对 config.ini 里的哈希
tools/hiddenwrite.c   独立自测：隐藏文件用 CREATE_ALWAYS 覆写会被拒绝（err 5）的复现
tools/input.c         测试辅助：向窗口注入鼠标点击/键盘（SendInput；注意 VK 事件必须带扫描码，否则 SDL 收不到）
tools/setmode.c       测试辅助：列出/切换/恢复显示分辨率（配合 test/rescheck.ps1 验证不同分辨率下的布局）
tools/awtkinfo.c      测试辅助：打印某进程顶层窗口的完整几何（含 left/top、是否在工作区内、是否置顶）
test/shot.ps1         测试辅助：整屏截图存 PNG（先 SetProcessDPIAware，拿到物理像素）
test/crop.ps1         测试辅助：从截图里裁一块并放大，便于用肉眼/模型检查界面有没有被裁切
test/rescheck.ps1     测试辅助：逐个分辨率验证"状态窗口贴右下角 + 锁屏铺满 + 密码能解锁"，跑完恢复原分辨率
tools/uipreview.c     测试辅助：界面预览壳（无钩子/无计时/无单实例），配合 build.ps1 -Preview
test/preview/shootall.ps1  测试辅助：逐页启动预览壳并抓图（PrintWindow，被锁屏盖住也能抓）
test/preview/grabwin.ps1   测试辅助：按 PID 抓某个窗口的客户区（裁掉标题栏）
test/preview/pxprobe.ps1   测试辅助：统计截图某块里出现最多的颜色，核对设计令牌有没有真的落到屏幕上
test/unit/          **core 层单元测试**（tinytest.h/.c 手写断言，无第三方依赖）：
                      session_test.c 计时/空闲/观影/warn/锁屏，policy_test.c 惩罚规则，
                      model_list_test.c JSON 抠 id（含畸形输入不崩），tokens_test.c 对比度棘轮
                      CMakeLists.txt 是给 CI 用的（ctest，三平台）
test/run_unit.ps1   本地跑单测（Windows，gcc）
test/run_unit.sh    本地跑单测（Linux/macOS，cc）
tools/win32_ratchet.ps1  数 src\ 里的 Win32 调用点并和 docs\porting\win32-baseline.txt 比：变多就失败；
                      顺便检查 src\core\ 有没有被 windows.h/AWTK 污染
test/layout.ini       测试用配置：2 小时使用 + 1 分钟休息，关掉截图识别
tools/uidump.c        测试辅助：打印窗口/客户区尺寸、DPI 与子控件尺寸（legacy 版用）
tools/enumwin.c       测试辅助：列出某进程创建的所有顶层窗口（含隐藏窗口）
tools/pwchange.ps1    测试辅助：写入明文密码、重载配置、检查哈希变化与去重
tools/reloadcheck.ps1 测试辅助：连续两次重载配置，观察哈希/盐
legacy\build.ps1      AWTK 之前那版（纯 Win32 窗口 + 无 AWTK 依赖）的编译脚本
```

### 8.1 改 UI 时的几个坑（都踩过了）

* **AWTK 的 `event_func_t` 是 `ret_t (*)(void* ctx, event_t* e)`**：`ctx` 在前，`e` 在后。
* `label_create/button_create/edit_create/view_create` 都是 **5 个参数**（parent, x, y, w, h），
  `color_init(r,g,b,a)` 返回 `color_t`（4 参），`widget_set_style_color(w, "state:name", uint32)`。
* `window_manager()` 返回 `widget_t*`，**不要**强转成 `window_manager_t*`；
  拿 `native_window` 要 `#include "window_manager/window_manager_default.h"` 后取
  `((window_manager_default_t*)window_manager())->native_window`（没有 `native_window()` 函数）。
* **隐藏页面会吞鼠标事件**：`widget_find_target_default()` 只检查 `sensitive/enable`，不看 `visible`
  （而且子控件是**倒序**遍历，最后创建的页面最先命中）。多页面重叠时，非当前页必须 `widget_set_sensitive(p, FALSE)`。

* **点按钮"没反应"的头号原因：DOWN 阶段有人抢焦点**。AWTK 的 `button` 在 `EVT_BLUR`（还有
  `EVT_POINTER_DOWN_ABORT`）里会调 `button_pointer_up_cleanup()` 把 `pressed` 清掉；而 CLICK 是
  `EVT_POINTER_UP` 时按 `if (button->pressed && 点还在按钮里)` 才发的。所以只要在 DOWN 和 UP
  之间把焦点从按钮移走（页面级 `EVT_POINTER_DOWN` 处理里 `widget_set_focused(edit, TRUE)`、
  或者定时器里"必须一直把焦点按在密码框上"这种逻辑），`pressed` 就变 0，**这次点击彻底作废**，
  表现就是"确定/解锁按钮点了没反应"（家长设置页、锁屏页中过这个招，键盘回车反而一直好用）。
  规矩：把"点空白处把焦点还给输入框"挂在 **`EVT_POINTER_UP`** 上（按钮的 CLICK 已经派发完），
  并且只点在**不可聚焦**控件上时才抢焦点（`widget_find_target` + `widget_is_focusable`）；
  定时器里也要避开"焦点正在按钮上"的时刻。
  查这类问题别猜，用诊断构建：`cmake -DST_CLICKDEBUG=ON` 会把命中测试（命中谁、各子控件矩形、
  `btn.pressed`、事件序列）写进 activity.log，一眼能看出 DOWN 时 `pressed=1`、UP 时 `pressed=0`。
  驱动真实鼠标/键盘复现用 `tools/_clickprobe.ps1`（按客户区坐标点），窗口/样式用 `tools/_winprobe.ps1`。

* **密码框要设 `edit_set_input_type(ed, INPUT_PASSWORD)`，而且必须在 `edit_set_text_limit()` 之后**：
  `edit_set_text_limit()` 会把 `input_type` 重置成 `INPUT_TEXT`，而 `edit_on_paint_self()` 每帧都会把掩码清掉，
  除非 `input_type` 是 `INPUT_PASSWORD`。
* **程序设置的焦点不会让编辑框收到文字输入**：SDL 的文字输入走
  `input_method_dispatch_to_widget()`，它要求 `input_method()->widget != NULL`；而 edit 只在
  ① `edit->open_im_when_focused == TRUE` 时获得焦点、或 ② 用户点过编辑框（`text_edit_click()`）这两种情况下
  才 `input_method_request()` 登记自己。所以 `edit_set_open_im_when_focused(ed, TRUE)`（这是默认值，别关掉！），
  程序里 `widget_set_focused()` 之后最好再补一次 `input_method_request(input_method(), ed)`。
  否则表现是：**回车等按键能到，但敲进去的字符一个都不进输入框**——很难查。
  桌面版 SDL 输入法不会弹软键盘，只是 `SDL_StartTextInput()`。
* **点到非焦点控件会清掉 AWTK 的焦点**（`widget_on_pointer_down_children()` 会
  `widget_set_focused_internal(key_target, FALSE)`）：锁屏/家长页里用户随便点一下屏幕，
  之后键盘就再也输不进密码框了。对策：给页面挂 `EVT_POINTER_DOWN` 把焦点抢回编辑框，
  锁屏期间再在定时器里兜底。
* **最小化的窗口锁不住屏**：`SetWindowPos(..., SWP_SHOWWINDOW)` 不会把最小化的窗口还原，
  锁屏就变成"看不见的锁"。锁屏前和锁屏期间都要 `if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);`。
* **托盘图标变成白方块**：`LoadIconW(GetModuleHandleW(NULL), IDI_APPLICATION)` 这种写法拿到的是 **NULL**
  （系统图标必须 `LoadIconW(NULL, IDI_xxx)`），`Shell_NotifyIcon` 仍然返回成功、提示文字也正常，
  只是图标位置画成一个白方块——很容易漏掉。程序现在优先读 exe 同级的 `ScreenTime.ico`
  （`LoadImageW(..., LR_LOADFROMFILE)`），没有就用系统盾牌 `IDI_SHIELD`；标题栏/任务栏图标也一起设了。
* **`SendInput` 注入 VK 事件必须带扫描码**：`ki.wVk = vk` 但 `ki.wScan = 0` 时，SDL 收不到 WM_KEYDOWN
  （表现：自动化测试里"回车没反应"，而手敲是好的）。补上 `MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)` 即可。
* **PowerShell 5.1 读无 BOM 的 UTF-8 会按 ANSI 解码**：脚本里写中文注释时，乱码里可能出现续行反引号，
  把下一行代码吞进注释——症状是"某个变量莫名是 `$null`"、`Test-Path` 报参数为空。
  所有 `.ps1` 一律**只写 ASCII**（本轮 `install.ps1` 就是这么被自己搞坏又修好的）。
* **SDL 会把窗口自己显示出来，所以"启动隐藏"必须抢在创建那一刻**：
  SDL 2.0.9 的 `SDL_CreateWindow` 末尾是 `if (!(flags & SDL_WINDOW_HIDDEN)) SDL_ShowWindow(window);`，
  而 AWTK 传进去的 flags 里没有 `SDL_WINDOW_HIDDEN`——所以"先创建、再 `ShowWindow(SW_HIDE)`"必然闪一下，
  而且只把创建风格里的 `WS_VISIBLE` 摘掉也没用（SDL 随后会显式 Show）。
  做法：`tk_init()` 之前挂一个**线程级 `WH_CBT` 钩子**，在 `HCBT_CREATEWND` 里把 `lpcs->style` 去掉
  `WS_VISIBLE`、`dwExStyle` 临时加上 `WS_EX_TOOLWINDOW`（否则任务栏按钮会闪）、`lpcs->x/y` 挪到 -32000；
  窗口建好后立刻 `ShowWindow(SW_HIDE)` **再**做布局（否则 `PlaceStatusWindow()` 挪到右下角那一下照样会被看到），
  最后才按 `start_hidden` 决定是否 `ShowWindow`。实测：3ms 粒度采样 1100+ 次，窗口一次都没出现在屏幕内。
* **`ConfigSave()` 会清零明文密码字段，所以"改密码"必须先哈希再保存**：
  `ConfigSave()` 写盘成功后会 `SecureZeroMemory(c->password)`（明文不留在内存里），
  如果像最初那样先 `ConfigSave(&g_cfg)` 再 `if (g_cfg.password[0]) ConfigFinalizePassword(...)`，
  明文在到达哈希函数之前就被清掉了——表现是**日志显示"家长设置已保存"但密码根本没变**（静默失效，很难发现）。
  正确顺序：`if (g_cfg.password[0]) ConfigFinalizePassword(...)`（内部派哈希 + 落盘）→ 再 `ConfigSave()` 保存其余设置。
* **CNG 的 AES 用法**：`BCryptOpenAlgorithmProvider(BCRYPT_AES_ALGORITHM)` →
  `BCryptSetProperty(BCRYPT_CHAINING_MODE, BCRYPT_CHAIN_MODE_CBC, sizeof(BCRYPT_CHAIN_MODE_CBC))` →
  `BCryptGetProperty(BCRYPT_OBJECT_LENGTH)` → `BCryptGenerateSymmetricKey` →
  `BCryptEncrypt/BCryptDecrypt(..., BCRYPT_BLOCK_PADDING)`（自动 PKCS#7 填充，
  **解密时输出缓冲区要开到密文长度**，否则 padding 校验会失败）。
* **锁屏要主动抢前台**：Windows 前台锁定会让后台进程的 `SetForegroundWindow` 失败，
  用 `AttachThreadInput(当前线程, 前台线程)` + `SetForegroundWindow` + `SetActiveWindow` + `SetFocus` 才稳。
* AWTK 的 `assets_init()` 库里没有实现，**必须由应用提供**：
  `assets_manager_preload(assets_manager(), ASSET_TYPE_STYLE, "default"); tk_init_assets();`
  初始化顺序：`tk_pre_init()` → `tk_init(w,h,APP_DESKTOP,...)` → `assets_init()` → 注册中文字体 →
  `load_cjk_font()` → `window_manager_set_cursor()` → 建 UI → `timer_add()` → `tk_run()` → `tk_exit()`。
* AWTK 自带的字体没有中文，运行时用 `font_stb_create("default", buf, size)` +
  `font_manager_add_font(font_manager(), font)` 把 `C:\Windows\Fonts\simhei.ttf` 注册成 `default`
  （stb_truetype 读不了 `.ttc`）。
* `main_loop_sdl` 收到 `SDL_QUIT` 就会退出 `tk_run()`，所以必须子类化 SDL 窗口
  （`SetWindowLongPtrW(GWLP_WNDPROC, ...)`）把 `WM_CLOSE` / `SC_CLOSE` 吞掉改成“隐藏到托盘”。
* **样式要把每一个状态都写满**：AWTK 按当前状态名取样式——空输入框是 `empty` / `empty_focus`，
  开关按钮是 `checked` / `over_of_checked`……只设 `normal` 的话，密码框在还没输字时会退回
  主题的方角灰底（圆角看着就像没生效）。`src/theme.c` 里的 `kAllStates` / `kEditStates` / `kBtnStates`
  就是为这个存在的，加新控件时照着写全。
* **`widget->focusable` 默认是 `FALSE`**：AWTK 只有 XML 里写了 `focusable="true"` 才会真设上，
  代码里 `button_create` / `edit_create` 出来的控件全都不是可聚焦的。后果不只是 Tab 走不动：
  画刷选状态时走的是 `widget_is_focusable(w) && w->focused`，所以 `focused` 那套样式（焦点环）
  也不会生效，看起来就像样式白写了。`MakeBtn` / `MakeEdit` / `MakeTextEdit` 里已补
  `widget_set_focusable(..., TRUE)`。
* **焦点存在窗口上，不在 `window_manager` 上**：`widget_get_focused_widget(window_manager())` 永远返回
  `NULL`（`key_target` 挂在窗口 `g_win` 上），拿它判焦点会误以为“没焦点”，Tab 就永远停在第一个控件。
  另外窗口自己的 `EVT_KEY_DOWN` 是在子控件之后才收到的：焦点控件（比如按钮）会把 Tab / Enter 吃掉
  （AWTK 的 `widget_on_keydown_general` 自带 Tab 导航和 Enter 激活），应用层的按键处理只剩“没焦点时”那一路。
* **置灰要用 `enable`，不是 `sensitive`**：AWTK 选样式态时只看 `enable`（沿父链往上找），
  `sensitive=0` 只影响鼠标命中。所以“加载中就禁用按钮”得 `widget_set_enable(w, FALSE)`，
  只设 `sensitive` 的话按钮还是蓝色但点不动（看着像没反应）。「获取列表」两个都设。
* **PowerShell 传给 gcc 的参数引号会吞掉下一个参数**：`-DAWTK_RES_ROOT="..."` 这种带引号的宏
  会把紧跟其后的 `-I` 拼成一个带多余引号的怪 token，include 路径静默失效（只报“找不到头文件”）。
  `build.ps1` 改成把所有参数写进 gcc 响应文件（一行一个，路径用正斜杠，宏里的引号写 `\"`），
  用 `gcc @xxx.rsp` 调用；想看真正传了什么参数：`ST_DRYRUN=1 powershell -File build.ps1 ...`。
* **.ps1 脚本里不要写中文（注释也不行）**：Windows PowerShell 5.1 把“UTF-8 无 BOM”的脚本按 GBK
  解码，一个汉字的两个字节里，后一个字节会当成 GBK 双字节字符的尾字节，**吞掉紧跟其后的 ASCII 字符**。
  典型现场：`throw "编译失败（$LASTEXITCODE）"` 里的 `（` 把 `$` 吞了，报错变“字符串缺少终止符”，
  看着完全不像编码问题。写中文注释必须存成 UTF-8 带 BOM（`installer\ScreenTime.iss` 就是这样），
  但最稳的是脚本全文 ASCII（`build.ps1` / `test\run_unit.ps1` / `tools\win32_ratchet.ps1` 都是），
  要中文说明就写到 `.md` 里。

## 9. 版本管理（git）

仓库已经初始化好（默认分支 `main`），身份写在**仓库级配置**里（`git config --local`，不动你的全局设置）：

```powershell
cd D:\Work\ScreenTime
git status                     # 看改动
git log --oneline              # 看历史
git add -A; git commit -m "..."  # 提交
```

**提交什么**：`src\`、`legacy\`、`tools\`（源码）、`test\`（脚本与测试用 ini）、`installer\`、
`build.ps1` / `run.ps1` / `awtk_env.ps1` / `install.ps1` / `uninstall.ps1`、`README.md`、`VERSION`、
`.gitignore` / `.gitattributes` —— 一共 83 个文件，整仓约 140 KiB。

**不提交什么**（见 [.gitignore](D:\Work\ScreenTime\.gitignore)）：

| 忽略项 | 原因 |
|---|---|
| `config.dat` / `config.ini` / `config.ini.bak` / `legacy\config.ini` | 里面有密码哈希/盐或加密后的配置，**绝不应该进版本库** |
| `ScreenTime.exe`、`dist\`、`out\`、`build\`、`*.o`、`tools\*.exe` | 构建产物，能重新生成 |
| `logs\`、`screenshots\`、`test\logs\`、`test\screenshots\`、`test\verify\`、`test\*.png` | 运行时数据与验证截图（几十 MB） |

其它约定：

* `legacy\config.ini` 已从仓库移除（旧版程序首次运行会自己生成），磁盘上那份如果还在也可以直接删。
* **AWTK 以 git 子模块引入**：`third_party\awtk`（`git submodule update --init --recursive` 拉取，
  gitlink 锁定了具体提交）；两棵构建树在 `out\awtk_gl` / `out\awtk_soft`（已被 `.gitignore` 忽略），
  子模块本身只会因为我们那一个 CMake 补丁（`patches\`）显示 modified；
  换机器时改这一个文件、或把 AWTK 源码放在同样的路径即可（详见 §2）。
* `.gitattributes` 统一用 LF 存文本、并把 `*.exe/*.dll/*.png/*.dat/*.zip` 标成二进制，
  避免 Windows/Linux 之间把行尾改来改去、也让 diff 不去碰二进制。
* 从零开始恢复构建环境：装 MinGW-w64（`D:\w64devkit`）→ 按 §2.2 编译 AWTK → `git clone` 本仓库 →
  `.\build.ps1` 编译 → `.\install.ps1` 安装（或直接用 `dist\ScreenTimeSetup-<版本>.exe` 安装）。

## 10. CI 与跨平台现状

`.github/workflows/build.yml` 有三条流水线：

| job | 跑在哪 | 做什么 |
|---|---|---|
| `core-tests` | **ubuntu / macos / windows 三平台矩阵** | 不拉子模块：用 `test/unit/CMakeLists.txt` 编 `src\core\` 的单元测试并 `ctest` 跑 → 再跑 `tools\win32_ratchet.ps1`（Win32 引用数只准降不准升，`src\core\` 被 windows.h/AWTK 污染也直接失败） |
| `awtk` | **ubuntu / macos / windows 三平台矩阵** | 拉子模块 → `build_awtk.ps1 -Backend soft` 编出 AWTK（AGGE 软件渲染，不依赖显卡）→ 上传 `awtk.dll` / `libawtk.so` / `libawtk.dylib` |
| `app-windows` | windows-latest（MSYS2 mingw64） | 编 GL + 软渲染两套 AWTK → `build.ps1`（**走 CMake**）编两套程序 + 启动器 → 断言 `build/cmake_gl|soft/libst_core.a` 存在（证明真用了 CMake，没静默回退到旧 gcc 路，P1 门）→ **P3 加解密门：`ctest` + `test\run_cfgcompat.ps1`（与 CNG 字节级一致）+ `test\run_cfg_roundtrip.ps1`（产品真路径）** → 冒烟测试（软渲染版）→ 上传产物 |

### 10.0 先说单元测试（P0 / P3 / 平台层已做完一部分）

`src\core\` 是从界面里拆出来的**无平台依赖层**（不含 `windows.h`、不含 AWTK），里面是四块最容易
改错又最难手工验证的逻辑：会话计时状态机（空闲/观影/warn/锁屏）、惩罚规则（提前解锁扣时 /
密码错误加罚时）、模型列表 JSON 解析、颜色令牌 + WCAG 对比度，以及 P3 加进来的 SHA-256 / HMAC / PBKDF2 / AES-256-CBC
和 `config.dat` 容器（金样由 `tools\goldencfg.py` 独立生成，见 §4.3），加 `core\http.c`（HTTP/1.1
分帧 + 头部校验 + 跳转，P3b）。P2 又加进 `src\platform\` 平台层
（见 §10.0.5）。`http_test.c` 是 HTTP 分帧/头校验/跳转，`net_test.c` 把传输层 `StHttpFetch` 打在
**同进程里起的小服务器**上跑真字节（明文、chunked、对端不回字节的超时、明文走代理的绝对请求行、
https 带 CA、不给 CA 必须拒、CONNECT 隧道）—— CI 不依赖外网（P3b）。
现在 474 项断言；走 CMake/ctest 会再加 43 项（TLS 握手 7 + 传输层端到端 34 + CA bundle 2）= 517 项，三平台都能编：

```powershell
# Windows（gcc，不依赖 AWTK）
powershell -NoProfile -ExecutionPolicy Bypass -File test\run_unit.ps1
```

```bash
# Linux / macOS
bash test/run_unit.sh
# 戒 CI 同一条路径（ctest）
cmake -S test/unit -B build/unit-tests && cmake --build build/unit-tests
ctest --test-dir build/unit-tests --output-on-failure
```

改行为就要改用例，否则 CI 红 —— 这是抽 core 的意义。计时类用例都是纯时间数学（每秒推进一次，
`nowMs` / `lastInputMs` 全由测试指定），不依赖系统时钟。

跑棘轮（看移植进展）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\win32_ratchet.ps1
# 把基线收紧（只能在真的少了 Win32 调用之后用）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\win32_ratchet.ps1 -Update
```

当前基线 `docs\porting\win32-baseline.txt = 396`（注释剔掉后数，按工作包分组统计：窗口/托盘 53、
路径/线程 201、**加密 0**（P3 从 25 降到 2，P2 把 `passwd.c` 取随机数换成 `StRandomBytes()` 后归零）、
HTTP 79、截屏 5、输入/锁屏 12、媒体 11、其他 35）。之前粗算的“255 处
Win32 调用点”是另一个口径（只数调用），两个数字不必对齐，**棘轮只看趋势：只准降不准升**。

### 10.0.5 平台层 `src\platform\`（P2，做了一半）

| 文件 | 干什么 |
|---|---|
| `src\platform\platform.h` | 唯一允许写 OS 代码的接口的头：时钟（单调 + 墙钟）/ 随机数 / 环境变量 / 文件（读、写、原子写、私有文件）/ 目录 / 路径 / 应用目录 / 单实例 / 线程 / OS 版本。只用 `stdint.h`+`stddef.h`，路径一律 UTF-8 `char*` |
| `src\platform\win32\platform_win32.c` | Win32 实现，UTF-8↔UTF-16 只在这一层里；单实例是 `Local\ScreenTimeSingleInstance` 互斥体 |
| `src\platform\posix\platform_posix.c` | Linux + macOS：`CLOCK_MONOTONIC`、`getrandom`/`arc4random`/`/dev/urandom`、`XDG_DATA_HOME`（默认 `~/.local/share/screentime`）、`flock` 单实例、`pthread`；“私有文件”用 0700/0600 表达 Windows 的隐藏属性 |
| `test\unit\platform_test.c` | 平台层自己的单测（~35 项）：时间、随机数、文件往返、单实例两把锁、线程 join 与超时 |
| `test\smoke.ps1` | 本地和 CI 共用的冒烟：沙箱目录里跑真 exe，查崩溃标记 `code=0x` + 启动标记 + 进程还活着 |

已改接的调用点：`main.c`（单实例、线程、OS 版本日志、exe 路径）、`util.c`（exe 目录 / 建目录 / 日期戳）、
`logger.c`（`StFileAppend` 追加写 + `StMutex`，日志目录是 UTF-8 路径）、`passwd.c`（随机数）、
`media.c`（线程、环境变量、开关文件）、`vision.c`（读截图字节）、`ui_awtk.c`（模型列表线程）。

**没做（P2c）**：`config.c` / `util.c` 里的 `CreateFileW`/`ReadFile`/`GetFileAttributesW`/`FindFirstFileW`
（剩下 201 处里的大头）。

两个要记着的点：（1）`src\platform\` 不计入棘轮总数（它就是允许写 OS 代码的地方），但接口头受硬检查 ——
`platform.h` 里出现 `windows.h`/`unistd.h`/`HANDLE`/`DWORD` 这类东西直接失败，否则把 OS 类型漏进接口只有到
Linux 编译时才炸；（2）线程 join 超时后必须收回句柄（Windows 不 `CloseHandle` 就是超时一次漏一个，
POSIX 要 detach），`StThreadJoin` 里已经处理了。

### 10.0.6 出网这一整块换成一套（P3b，做完了）

以前 `vision.c`/`models.c` 各写一遍 WinHTTP。**跨平台项目最坏的一种写法**：Windows 用系统 TLS、
Linux 换成 libcurl/OpenSSL，证书链、超时、代理语义在边界上全不一样，出问题只在某一台机器上复现。
现在的形状：

| 层 | 文件 | 是什么 |
|---|---|---|
| 消息 | `src\core\http.c` | URL 解析、请求拼装、响应**增量**解析（Content-Length / chunked / EOF 结尾）、跳转策略。纯解析，喂字节就行 |
| 传输 | `src\platform\http_transport.c` | `StHttpFetch()`：socket + vendor 的 mbedTLS，http/https 同一条路径；总超时、body 上限、明文走代理用绝对请求行、https 走 CONNECT 隧道 |
| TLS | `third_party\mbedtls` | **mbed TLS 3.6.8**（LTS，支持 TLS 1.3），静态链进 exe。AWTK 自带那份是 2.25.0（2020 年，无 TLS 1.3，有 CVE），没用它 |
| CA | `ca\cacert.pem` | mbedTLS 不读系统信任库，必须自己带（curl 维护的 Mozilla 根证书集，MPL-2.0）；找的顺序见 `CaBundleUtf8` |

几条刻意的"不宽容"：

- **要校验证书但没带 `cacert.pem` -> 直接报错**，绝不退化成"那就不校验"。
- 头值里有 CR/LF 直接拒；调用方自己塞 `Host`/`Content-Length`/`Connection`/`Accept-Encoding` 也拒
  （重复 `Content-Length` 是请求走私的形状）。
- 两个不一样的 `Content-Length` = 协议错误。
- 明确 `Accept-Encoding: identity`：我们不解 gzip，服务端偷偷 gzip 就会变垃圾。
- `301/302/303` 跟随时换 GET（不会把 POST body 重发到新端点），`307` 保持原方法；只跟 http/https。
- 请求缓冲在堆上：`static char[]` 会被识别线程和拉列表线程同时用（数据竞争）。

测试分三层，CI 都不依赖外网：

```powershell
ctest --test-dir build/cmake_soft --output-on-failure   # 含回环 TLS 握手 + 传输层 8 个场景 + 窗口接缝（517 项）
powershell -NoProfile -ExecutionPolicy Bypass -File test/run_models_fetch.ps1   # 真 ModelsFetch/VisionAnalyze 打假接口
```

`test/run_models_fetch.ps1` 起 `tools/fakeapi.py`（127.0.0.1 明文），跑**产品代码**（`Config` -> `ModelsFetch`
-> `core/http.c` -> 传输层），断言拿到的 id 列表（含中文 id）、401 的人话说明、"连不上不能报成没有列表"、
真 PNG 的 POST + `choices[0].message.content` 抠取；还断言**服务端看到的请求**（`Host` / `Bearer` /
`identity` / `close`）。反例也算：https 不给 CA 必须连不上。

已知没界住的：`mbedtls_net_connect` 是阻塞的，DNS 和 TCP 握手本身没有超时；产品侧靠"出网都在工作线程"
保证界面不冻结。

### 10.0.7 文件 IO 和窗口这两层（P2c 收尾 + P4 第一刀）

**config.c 的文件读写已经走平台层**（`StFileRead` / `StFileWriteAtomic` / `StFileExists` /
`StFileRename` / `StFileDelete` / `StFileHiddenSet`）。写 `config.dat` 从 `CREATE_ALWAYS` 覆盖写
改成**先写 `<path>.sttmp` 再改名覆盖**：崩溃或掉电不会留下半截配置（半截配置等于把家长密码丢了）。
隐藏属性是新加的平台能力：Windows 上 `SetFileAttributesW`，POSIX 上**故意什么都不做**——
`config.dat` 这个文件名是冻结的（旧版本写死的），不能为了"隐藏"改成 `.config.dat`，
所以在 Linux 上它就是个普通文件，接口只保证"不因此报错"。

**窗口这一层进了接缝** `src/platform/window.h`（`StWin` 是不透明句柄，Windows 上就是 `HWND`）：
几何、客户区、只挪位置、工作区、整屏矩形、最小化/还原、显示/隐藏、置顶、任务栏按钮、
前台/焦点、光标限制、锁屏全屏进出、按类别名找已运行实例、给它投一条"显示窗口"的自定义消息、
进程 DPI 敏感度。`ui_awtk.c` 里原来 52 处直接调用现在只剩 18 处。

**三块刻意没抽象**，理由写在 `window.h` 顶上，因为在 POSIX 侧它们不是同一个东西：

- 托盘：Windows 是 `Shell_NotifyIcon`；Linux 桌面是 StatusNotifierItem/D-Bus，没有统一 API。
- 子类化 SDL 窗口过程 + 启动瞬间防闪烁（临时 `WS_EX_TOOLWINDOW` + CBT 钩子）。
- `WM_SETICON`、托盘菜单的 `TrackPopupMenu`（要 owner 窗口在前台，否则点外面不关菜单）。

POSIX 半边是**诚实的空实现**并编进 Linux/macOS 构建：`StWinHasFeature()` 全返回 0，
界面层先问能力再降级，降级会写日志（锁屏时限制光标失败会记"光标限制不可用（锁屏期间可能能把
鼠标挪出去）"）。不能糊一层 API 就当自己支持：Wayland 客户端既不能限制指针也不能抢焦点，
置顶要 layer-shell，X11 的 `_NET_WM_STATE_ABOVE` 又能被合成器拒绝。

顺手修掉一个 1.1.0 就有的显示 bug：状态页"将在 HH:MM:SS 锁屏休息"显示的其实是"再过几秒"——
FILETIME 单位是 100ns，代码写成 `(remain/1000)*10000`，把毫秒当成了秒（差 1000 倍）。
锁屏**触发**时间在 `core/session.c` 里，一直是对的，只是这一行显示错。改完实测
`已用 00:15 / 剩余 44:45 / 将在 17:31:03`（截图时刻 + 44:45）✅。

### 10.0.8 托盘、菜单、图标、跨进程端点（P4 第二刀）

接缝里多了四组语义（声明在 `src/platform/window.h`，Windows 实现在 `src/platform/win32/shell_win32.c`）：

| 语义 | Windows | POSIX | 能力位 |
|---|---|---|---|
| `StAux*` 隐藏消息端点（托盘宿主 + 单实例接收端） | 隐藏消息窗口，跨进程按窗口类别名发事件 | NULL / 0 | `ST_WIN_FEAT_AUX` |
| `StTray*` 托盘图标 + 气泡 | `Shell_NotifyIconW` | NULL / 0 | `ST_WIN_FEAT_TRAY` |
| `StMenu*` 弹出菜单 | `TrackPopupMenuEx(TPM_RETURNCMD)`：阻塞直接返选中项 | NULL / -1 | `ST_WIN_FEAT_MENU` |
| `StWinIcon*` 窗口图标 | `LoadImageW` + `WM_SETICON` | NULL / 0 | `ST_WIN_FEAT_ICON` |

关键不是"又拆了几十个 Win32 调用"（棘轮 267→243，P4 组 18→4），而是**能力位和实现必须对得上**：
`test/unit/window_test.c` 钉住"能力说没有，四个 Create/Load 就必须返 NULL，`StMenuTrack` 必须返 -1"——
Linux 那半边的"诚实降级"从此有机器可查的证据，不再靠注释。

另外两件事：

* 启动时除了中文日志，再打一行 ASCII 的 `window caps: icon=… tray=… topmost=… clip=… fg=… aux=… menu=…`，
  `test/smoke.ps1` 把 `window caps:` 列入必须出现的标记 —— Linux 上一眼能看见"为什么没托盘"。
* "点关闭 = 隐藏到托盘"不再只靠子类化 SDL 窗口：SDL 会把窗口管理器的"请关这个窗口"翻成 `SDL_QUIT`，
  AWTK 主循环先派发 `EVT_REQUEST_QUIT_APP`，监听者返 `RET_STOP` 就拦下退出。这一条**三个平台都管用**。

验证不是只跑单测：沙盒里 `start_hidden=1` 起 gl 构建，给桥窗口投递托盘回调消息（左键→日志
"窗口已显示"；右键→真弹出 `#32768` 菜单），再用真实鼠标点菜单第一项→窗口再次被带出来；
第二个实例启动也能靠 `StAuxSendToClass` 把已运行实例的窗口叫出来。

顺手发现的产品缺口（**没改**）：托盘菜单里没有"退出"，界面层也没有任何退出入口（旧代码里那句
`PostQuitMessage` 从来不会被触发），现在只能杀进程/注销退出。要加就得顺便定：退出要不要家长密码门。

### 10.1 剩下的平台层

**为什么程序只在 Windows 上编**：AWTK 本身是跨平台的（CI 里的 `awtk` job 就是证据），但本项目的
**平台层是 Win32 专用的**，目前没有任何 `#ifdef` 抽象：

| 模块 | Windows 依赖 | 移植到 Linux/macOS 需要 |
|---|---|---|
| `ui_awtk.c`（70 KB） | 窗口几何/置顶/前台/光标限制（§10.0.7）**和托盘/菜单/图标/消息端点（§10.0.8）都已进接缝**；剩窗口过程子类化 + CBT 钩子 | X11/Wayland 的窗口与托盘（托盘要走 StatusNotifierItem/D-Bus，macOS 走 NSStatusItem） |
| `capture.c` | GDI `BitBlt` + GDI+ 存 PNG | X11 `XGetImage`/PipeWire、macOS `CGWindowListCreateImage` |
| `hooks.c` | `WH_KEYBOARD_LL`/`WH_MOUSE_LL` | X11/evdev 输入监听、macOS `CGEventTap` |
| ~~`config.c`/`crypt.c`~~ | **crypto 已可移植**（§4.3），文件 IO/隐藏属性已走平台层（§10.0.7）；注册表自启仍待移植 | 启动项：`.desktop` autostart / systemd user unit |
| `passwd.c` | `BCryptDeriveKeyPBKDF2` | 同上（mbedtls 有 PBKDF2） |
| ~~`vision.c`/`models.c` 的 WinHTTP~~ | **已去掉**（P3b） | vendor 的 mbedTLS + 自己一份 socket/HTTP 栈，三平台同一份实现，见 §10.0.6 |
| `media.c` | WASAPI/PDH（检测视频播放） | PulseAudio/CoreAudio + 窗口全屏检测 |
| `main.c`/`logger.c`/`util.c` | `CreateMutexW`/`_beginthreadex`/`GetTickCount64` | pthreads + `clock_gettime`，文件 API 基本可移植 |

粗算：**还剩 243 处 Win32 引用（见上面的分组）**；`src/platform/` 平台层已经立起来并接了一部分（§10.0.5），
出网那一整块（79 处 WinHTTP）已经归零（§10.0.6），窗口/托盘/菜单/图标那一块从 53 降到 4（§10.0.7、§10.0.8），
剩下的主要是 `util.c`/`main.c` 里的路径与线程、截图、输入/锁屏、媒体检测那几个组。所以"Linux/macOS
编译通过"不是加个 CI 就能得到的：得把上面这张表逐行换掉，CI 用矩阵守住每步。
已经把 CI 建好、AWTK 的三平台构建固化、core 层加单测了，剩下的按下面的表逐模块推进，
每完成一个就把对应平台加进 `app-*` job 的矩阵。

完整的移植计划（平台层目录、Win32 调用点的去向、P0→P8 分阶段与每阶段的 CI 门、Win32 引用数棘轮、
**Wayland 锁屏能做到什么程度**、**.deb / AppImage 打包**）见 [docs/porting/plan.md](docs/porting/plan.md)。

两个已知依赖坑（Linux）：我们的 AWTK fork 为了 X11 DPI 在 `3rd/SDL/src/video/x11/SDL_x11window.c`
里调了 `gtk_init()`，`cmake/third_party_libs.cmake` 也因此 `pkg_check_modules(REQUIRED gtk+-3.0)`——
CI 的 Linux job 必须装 `libgtk-3-dev`，否则 configure 8 秒就报
`The following required packages were not found: - gtk+-3.0`。

两个已踩过的 CI 坑（Windows）：
* **CMake 在 windows-latest 默认选 Visual Studio 生成器**（多配置），`ctest --test-dir` 不指定
  `-C Debug` 就跑不了（报 `Test not available without configuration`）。`core-tests` job 现在钉死
  `-G Ninja`，跟 `build_awtk.ps1` 用同一套 MSYS2 gcc + ninja。
* **脚本里写死 `D:\w64devkit\bin\gcc.exe` 会在 CI 上必挂**：`build.ps1` / `build_launcher.ps1`  /
  `test\run_unit.ps1` 都按“先试本地路径，找不到就 `Get-Command gcc` 回落 PATH”写。新加编译脚本时
  跟着这个写法，别只写本地路径。
