/* =====================================================================
 * 平台抽象层接口（移植计划 P2：docs/porting/plan.md §1）
 *
 * 这里是整个产品**唯一**允许出现"这个操作系统才有"的概念的地方（的另一半是
 * src/platform/win32/ 和 src/platform/posix/ 里的实现文件）。
 *
 * 规矩：
 *   - 本头文件不准 include <windows.h> / <unistd.h>，不准出现 HANDLE / HWND /
 *     LARGE_INTEGER 之类；只用 <stdint.h> <stddef.h>。
 *   - 路径一律 **UTF-8 的 char***。以前满屏是 WCHAR 路径，那是 Win32 的形状，
 *     Linux/macOS 上反过来要 UTF-8；把边界定在"外面统一 UTF-8，进 Win32 前才转
 *     宽字符"，转换点就只有一处（win32 实现文件里）。
 *   - 上层代码（main.c / config.c / ui_awtk.c ...）要用平台能力，只能调这里。
 *
 * P2 覆盖：时间、睡眠、随机数、环境变量、文件系统、应用路径、单实例、线程。
 * 后面几期再往里加：窗口/托盘/置顶（P4）、截图（P5）、输入/空闲/锁屏（P6）、
 * 媒体检测（P7）、自启/安装（P8）。
 * ===================================================================== */
#ifndef ST_PLATFORM_H
#define ST_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

/* ---------------- 时间 ---------------- */

/* 单调时钟，毫秒。只能用来量"过了多久"，不能当时间戳存盘。
 * Windows: GetTickCount64（不含休眠时间）；POSIX: clock_gettime(CLOCK_MONOTONIC)。
 * 语义两边一致：从某个未定起点开始递增，进程内可比、跨进程也可比（同一台机器开机后）。*/
int64_t StNowMs(void);

/* 墙上时间，Unix epoch 毫秒。用于日志时间戳、截图文件名等。*/
int64_t StWallMs(void);

void StSleepMs(int ms);

/* 本地时区的日历时间 */
typedef struct {
    int y, mo, d;      /* 2026, 12, 7 */
    int h, mi, s;
    int wday;          /* 0=周日 */
    int yday;          /* 年内第几天，0 基 */
} StDateTime;

void StLocalNow(StDateTime *out);

/* 按 strftime 风格的格式输出本地时间（fmt 是 ASCII）。
 * StFormatLocal("%Y-%m-%d %H:%M:%S", buf, sizeof buf) -> "2026-12-07 09:14:03" */
void StFormatLocal(const char *fmt, char *outUtf8, int cap);

/* ---------------- 随机数 ----------------
 * 加密级。config.dat 的盐/IV、家长口令的盐都从这里来（P3 之后 CNG 只剩这一块，
 * 现在彻底挪进平台层，三平台各用系统的 CSPRNG）。 */
int StRandomBytes(void *buf, int len);      /* 1=成功 */

/* ---------------- 环境变量 ---------------- */
int StEnvStr(const char *name, char *outUtf8, int cap);   /* 1=存在 */
int StEnvInt(const char *name, int def);

/* ---------------- 文件系统（路径都是 UTF-8） ----------------
 * 全部返回 1=成功 / 0=失败（除了明确标注返回其它语义的）。*/

int     StFileExists(const char *pathUtf8);
int64_t StFileSize(const char *pathUtf8);            /* <0 = 不存在/出错 */
int     StFileRead(const char *pathUtf8, void **outBuf, int *outLen);  /* malloc，调用者 free */
int     StFileWrite(const char *pathUtf8, const void *data, int len);  /* 覆盖写 */
/* 先写 <path>.sttmp 再改名，避免"写一半掉电/崩溃 -> 配置坏掉"。
 * Windows 上刚写完可能被杀软占着，内部会重试几次。 */
int     StFileWriteAtomic(const char *pathUtf8, const void *data, int len);
int     StFileDelete(const char *pathUtf8);
int     StFileRename(const char *fromUtf8, const char *toUtf8);        /* 目标存在则覆盖 */
int     StFileCopy(const char *fromUtf8, const char *toUtf8);
/* "隐藏"这个概念：Windows 有属性位；POSIX 没有（那边是 . 前缀的命名约定）。
 * config.dat 的名字是冻结的，不能改成 .config.dat，所以 POSIX 实现就是"承认存在、什么都不做"。
 * 返回值：1=已按请求处理（文件存在），0=文件不存在/出错。 */
int     StFileHiddenSet(const char *pathUtf8, int hidden);
int     StFileIsHidden(const char *pathUtf8);        /* 0/1；POSIX 恒 0 */
/* 追加写（日志用）：文件不存在就创建 */
int     StFileAppend(const char *pathUtf8, const void *bytes, int len);

/* 递归建目录（相当于 mkdir -p）。已存在算成功。
 * 两种分隔符都认（调用者自己拼出来的路径可能混着 /）。 */
int     StDirEnsure(const char *pathUtf8);
int     StDirExists(const char *pathUtf8);
/* 删空目录（里面有东西就失败）——用来删测试留下的临时目录，
 * 也是以后打包/卸载要用到的。 */
int     StDirRemoveEmpty(const char *pathUtf8);

/* "别让用户一眼看见"：Windows 上设/撤隐藏属性；POSIX 上没有隐藏属性这个概念，
 * 改成把权限收紧到只有自己能读写（0700 目录 / 0600 文件），语义上是同一句
 * "这是用户自己的私密数据"。 */
int     StSetPrivate(const char *pathUtf8, int isDir, int privateOn);

typedef struct {
    char    name[512];      /* 条目名（不含目录前缀），UTF-8 */
    int     isDir;
    int64_t size;
    int64_t mtimeMs;        /* 修改时间，epoch 毫秒 */
} StDirEntry;

/* 扫一个目录（不递归）。*outEntries 是 malloc 的数组，调用者 free。
 * "." / ".." 已剔除；按名字的字典序返回，测试才可比。 */
int     StDirScan(const char *dirUtf8, StDirEntry **outEntries, int *outCount);

/* 拼路径：会自动补分隔符；如果 b 已经是绝对路径就直接用 b。
 * 返回写入长度，0=失败（容量不够 / 参数为空）。 */
int     StPathJoin(const char *aUtf8, const char *bUtf8, char *outUtf8, int cap);
/* 去掉最后一段（得到所在目录）。就地修改，返回原字符串。 */
char   *StDirnameInPlace(char *pathUtf8);
/* 换扩展名：ext 不带点。返回 1=写了 out。 */
int     StSwapExt(const char *pathUtf8, const char *extUtf8, char *outUtf8, int cap);
/* 路径里出现的分隔符统一成当前平台的（给"自己拼出来的路径"洗一下用） */
void    StNormalizeSep(char *pathUtf8);
const char *StPathSep(void);      /* "\" 或 "/" */

/* ---------------- 应用自己的路径 ---------------- */
int     StExePath(char *outUtf8, int cap);
int     StExeDir(char *outUtf8, int cap);
/* 用户数据目录（不存在时不创建，由调用者 StDirEnsure）：
 *   Windows: %LOCALAPPDATA%\ScreenTime
 *   Linux/macOS: $XDG_DATA_HOME/screentime，没有则 ~/.local/share/screentime
 * 注意：Windows 上沿用 ScreenTime（老包就叫这个），POSIX 上用小写带下划线的
 * 目录名不符合习惯，所以用 screentime。 */
int     StAppDir(char *outUtf8, int cap);

/* ---------------- 单实例 ----------------
 * Windows: 命名互斥体 Local\<name>；POSIX: <AppDir>/<name>.lock + flock。
 * 拿到句柄的进程退出（包括崩溃）会自动释放。 */
typedef struct {
    void *osHandle;         /* Win32: HANDLE；POSIX: 锁文件 fd（存成 void*） */
    char  lockPath[512];    /* POSIX 上记录锁文件位置，便于清理/排查 */
    int   owned;
} StSingle;

int  StSingleAcquire(StSingle *s, const char *nameUtf8);   /* 1=本次拿到，0=已经有实例在跑 */
void StSingleRelease(StSingle *s);

/* ---------------- 互斥锁 ----------------
 * 目前只有日志文件需要它（多个线程往同一个文件写）。
 * 不是可重入锁：一个调用点锁一次，别套着用。 */
typedef void *StMutex;
StMutex StMutexCreate(void);
void    StMutexDestroy(StMutex m);
void    StMutexLock(StMutex m);
void    StMutexUnlock(StMutex m);

/* ---------------- 线程 ----------------
 * 产品的后台线程都是"跑一个函数、退出时要能等它一下"。
 * timeoutMs < 0 表示无限等。返回 0=线程已结束，-1=超时（线程还在跑）。 */
typedef void *StThread;
StThread StThreadStart(int (*fn)(void *), void *arg);
int      StThreadJoin(StThread t, int timeoutMs);

/* ---------------- 杂项 ---------------- */
/* 人话：这台机器的名字/系统名，塞进启动日志用（"Windows 11 10.0.26100" / "Linux ..."） */
int StOsDescribe(char *outUtf8, int cap);

#endif /* ST_PLATFORM_H */
