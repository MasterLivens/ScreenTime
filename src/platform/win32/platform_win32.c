/* =====================================================================
 * 平台层 —— Windows 实现（移植计划 P2）
 *
 * 这个文件是**允许**碰 Win32 的两个地方之一（另一个是 src/platform/posix/）。
 * 上层一律 UTF-8 路径，宽字符转换只发生在这里。
 * ===================================================================== */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>          /* SHGetFolderPathW（用户数据目录） */
#include <bcrypt.h>

#include <process.h>         /* _beginthreadex */
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../platform.h"

/* ---------------- UTF-8 <-> UTF-16 ---------------- */

static int U2W(const char *u8, WCHAR *out, int cap)
{
    if (!u8 || !out || cap <= 0) return 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, u8, -1, out, cap);
    if (n <= 0) { out[0] = 0; return 0; }
    return 1;
}

static int W2U(const WCHAR *w, char *out, int cap)
{
    if (!w || !out || cap <= 0) return 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
    if (n <= 0) { out[0] = 0; return 0; }
    return 1;
}

/* ---------------- 时间 ---------------- */

int64_t StNowMs(void)
{
    return (int64_t)GetTickCount64();
}

int64_t StWallMs(void)
{
    FILETIME ft;
    ULARGE_INTEGER u;
    GetSystemTimeAsFileTime(&ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    /* 1601->1970 的偏移（100ns 单位），再换成毫秒 */
    return (int64_t)(u.QuadPart / 10000LL - 11644473600000LL);
}

void StSleepMs(int ms)
{
    Sleep((DWORD)(ms > 0 ? ms : 0));
}

/* SYSTEMTIME 没有"年内第几天"这个字段，自己算（闰年要算对，测试会查范围）。 */
static int DayOfYear(int y, int mo, int d)
{
    static const int md[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int n = d - 1;
    for (int i = 0; i < mo - 1; i++) n += md[i];
    if (mo > 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) n += 1;
    return n;
}

void StLocalNow(StDateTime *o)
{
    SYSTEMTIME st;
    if (!o) return;
    GetLocalTime(&st);
    o->y = st.wYear; o->mo = st.wMonth; o->d = st.wDay;
    o->h = st.wHour; o->mi = st.wMinute; o->s = st.wSecond;
    o->wday = st.wDayOfWeek;
    o->yday = DayOfYear(st.wYear, st.wMonth, st.wDay);
}

void StFormatLocal(const char *fmt, char *outUtf8, int cap)
{
    WCHAR wfmt[128], wout[256];
    time_t t;
    struct tm tmv;

    if (!fmt || !outUtf8 || cap <= 0) return;
    outUtf8[0] = 0;
    if (!U2W(fmt, wfmt, (int)(sizeof wfmt / sizeof wfmt[0]))) return;
    /* wcsftime 是 CRT 函数，收的是 struct tm（不是 SYSTEMTIME）。*/
    t = time(NULL);
    if (localtime_s(&tmv, &t) != 0) return;
    if (!wcsftime(wout, sizeof wout / sizeof wout[0], wfmt, &tmv)) return;
    W2U(wout, outUtf8, cap);
}

/* ---------------- 随机数 ---------------- */

int StRandomBytes(void *buf, int len)
{
    if (!buf || len <= 0) return 0;
    return BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)len,
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 ? 1 : 0;
}

/* ---------------- 环境变量 ---------------- */

int StEnvStr(const char *name, char *outUtf8, int cap)
{
    WCHAR wname[128], wval[1024];
    if (!name || !outUtf8 || cap <= 0) return 0;
    outUtf8[0] = 0;
    if (!U2W(name, wname, (int)(sizeof wname / sizeof wname[0]))) return 0;
    DWORD n = GetEnvironmentVariableW(wname, wval, (DWORD)(sizeof wval / sizeof wval[0]));
    if (n == 0 || n > (sizeof wval / sizeof wval[0])) return 0;
    return W2U(wval, outUtf8, cap);
}

int StEnvInt(const char *name, int def)
{
    char v[64];
    if (!StEnvStr(name, v, (int)sizeof v)) return def;
    if (!v[0]) return def;
    return atoi(v);
}

/* ---------------- 文件系统 ---------------- */

int StFileExists(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES ? 1 : 0;
}

int StDirExists(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    DWORD a = GetFileAttributesW(w);
    return (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

int64_t StFileSize(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    WIN32_FILE_ATTRIBUTE_DATA fd;
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return -1;
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &fd)) return -1;
    ULARGE_INTEGER u;
    u.HighPart = fd.nFileSizeHigh;
    u.LowPart = fd.nFileSizeLow;
    return (int64_t)u.QuadPart;
}

int StFileRead(const char *pathUtf8, void **outBuf, int *outLen)
{
    WCHAR w[MAX_PATH * 2];
    HANDLE h;
    unsigned char *buf;
    DWORD got = 0, hi = 0;
    int64_t sz;


    if (outBuf) *outBuf = NULL;
    if (outLen) *outLen = 0;
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;

    h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    sz = (int64_t)GetFileSize(h, &hi);
    sz += (int64_t)hi << 32;
    if (sz <= 0 || sz > (int64_t)64 * 1024 * 1024) { CloseHandle(h); return 0; }

    buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { CloseHandle(h); return 0; }
    if (!ReadFile(h, buf, (DWORD)sz, &got, NULL) || (int64_t)got != sz) {
        free(buf); CloseHandle(h); return 0;
    }
    CloseHandle(h);
    if (outBuf) *outBuf = buf; else free(buf);
    if (outLen) *outLen = (int)got;
    return 1;
}

/* 写之前先把隐藏属性摘掉：CRT 和一些 API 打不开隐藏文件（报 EACCES，看着像"被占用"）。
 * 写完再把隐藏恢复回去，保持"config.dat 是隐藏文件"这个既有行为。 */
static DWORD g_lastAttrs;
static int   g_hadHidden;

static void StripHidden(const WCHAR *w)
{
    g_hadHidden = 0;
    g_lastAttrs = GetFileAttributesW(w);
    if (g_lastAttrs != INVALID_FILE_ATTRIBUTES && (g_lastAttrs & FILE_ATTRIBUTE_HIDDEN)) {
        SetFileAttributesW(w, g_lastAttrs & ~FILE_ATTRIBUTE_HIDDEN);
        g_hadHidden = 1;
    }
}

static void RestoreHidden(const WCHAR *w)
{
    if (g_hadHidden) SetFileAttributesW(w, g_lastAttrs);
    g_hadHidden = 0;
}

int StFileWrite(const char *pathUtf8, const void *data, int len)
{
    WCHAR w[MAX_PATH * 2];
    HANDLE h;
    DWORD wrote = 0;

    if (!data || len < 0) return 0;
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    StripHidden(w);
    h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { RestoreHidden(w); return 0; }
    if (len > 0 && (!WriteFile(h, data, (DWORD)len, &wrote, NULL) || (int)wrote != len)) {
        CloseHandle(h);
        RestoreHidden(w);
        return 0;
    }
    CloseHandle(h);
    RestoreHidden(w);
    return 1;
}

int StFileWriteAtomic(const char *pathUtf8, const void *data, int len)
{
    char tmp[1200];
    int  n = (int)strlen(pathUtf8);

    if (!data || len < 0 || n + 8 >= (int)sizeof tmp) return 0;
    memcpy(tmp, pathUtf8, (size_t)n);
    memcpy(tmp + n, ".sttmp", 7);

    /* 写临时文件 -> 改名盖过去。杀软/索引器可能短暂占住目标，重试几次。 */
    for (int attempt = 0; attempt < 10; attempt++) {
        if (!StFileWrite(tmp, data, len)) { StSleepMs(50); continue; }
        WCHAR wFrom[MAX_PATH * 2], wTo[MAX_PATH * 2];
        if (!U2W(tmp, wFrom, (int)(sizeof wFrom / sizeof wFrom[0])) ||
            !U2W(pathUtf8, wTo, (int)(sizeof wTo / sizeof wTo[0]))) return 0;
        if (MoveFileExW(wFrom, wTo, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
        StSleepMs(50);
    }
    StFileDelete(tmp);
    return 0;
}

int StFileAppend(const char *pathUtf8, const void *bytes, int len)
{
    WCHAR w[MAX_PATH * 2];
    HANDLE h;
    BOOL ok;
    DWORD written = 0;
    if (!bytes || len <= 0) return 0;
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    /* OPEN_ALWAYS + FILE_APPEND_DATA：日志不存在就建，存在就接在后面。
     * 日志保持可读属性（不藏）：用户要能直接打开它。 */
    h = CreateFileW(w, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(h, bytes, (DWORD)len, &written, NULL);
    CloseHandle(h);
    return ok && (int)written == len ? 1 : 0;
}

StMutex StMutexCreate(void)
{
    CRITICAL_SECTION *cs = (CRITICAL_SECTION *)malloc(sizeof *cs);
    if (!cs) return NULL;
    InitializeCriticalSection(cs);   /* never fails (it terminates the process on OOM) */
    return (StMutex)cs;
}

void StMutexDestroy(StMutex m)
{
    if (!m) return;
    DeleteCriticalSection((CRITICAL_SECTION *)m);
    free(m);
}

void StMutexLock(StMutex m)   { if (m) EnterCriticalSection((CRITICAL_SECTION *)m); }
void StMutexUnlock(StMutex m) { if (m) LeaveCriticalSection((CRITICAL_SECTION *)m); }

int StFileDelete(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    DWORD a = GetFileAttributesW(w);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(w, a & ~FILE_ATTRIBUTE_READONLY);
    return DeleteFileW(w) ? 1 : 0;
}

static DWORD AttrsOf(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return INVALID_FILE_ATTRIBUTES;
    return GetFileAttributesW(w);
}

int StFileHiddenSet(const char *pathUtf8, int hidden)
{
    WCHAR w[MAX_PATH * 2];
    DWORD a;
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) return 0;
    /* 只改 HIDDEN 位：别把 READONLY/DIRECTORY 顺手抹掉。
       注意 CreateFileW(CREATE_ALWAYS) 盖一个隐藏文件会被拒，所以"写之前先清隐藏位、
       写完再设回去"这套动作在 StFileWriteAtomic 之后补一刀就够了。 */
    a = hidden ? (a | FILE_ATTRIBUTE_HIDDEN) : (a & ~FILE_ATTRIBUTE_HIDDEN);
    return SetFileAttributesW(w, a) ? 1 : 0;
}

int StFileIsHidden(const char *pathUtf8)
{
    DWORD a = AttrsOf(pathUtf8);
    return (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_HIDDEN)) ? 1 : 0;
}

int StFileRename(const char *fromUtf8, const char *toUtf8)
{
    WCHAR wa[MAX_PATH * 2], wb[MAX_PATH * 2];
    if (!U2W(fromUtf8, wa, (int)(sizeof wa / sizeof wa[0])) ||
        !U2W(toUtf8, wb, (int)(sizeof wb / sizeof wb[0]))) return 0;
    return MoveFileExW(wa, wb, MOVEFILE_REPLACE_EXISTING) ? 1 : 0;
}

int StFileCopy(const char *fromUtf8, const char *toUtf8)
{
    WCHAR wa[MAX_PATH * 2], wb[MAX_PATH * 2];
    if (!U2W(fromUtf8, wa, (int)(sizeof wa / sizeof wa[0])) ||
        !U2W(toUtf8, wb, (int)(sizeof wb / sizeof wb[0]))) return 0;
    return CopyFileW(wa, wb, FALSE) ? 1 : 0;
}

int StDirEnsure(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    if (StDirExists(pathUtf8)) return 1;

    /* 一级一级建。分隔符 '\\' 和 '/' 都认：上层自己拼出来的路径很可能混着正斜杠
     * （比如测试里用 snprintf("%s/deeper")），只认反斜杠就会把整条当一个名字去建而失败。 */
    WCHAR tmp[MAX_PATH * 2];
    wcsncpy(tmp, w, (sizeof tmp / sizeof tmp[0]) - 1);
    tmp[(sizeof tmp / sizeof tmp[0]) - 1] = 0;
    for (WCHAR *p = tmp + 1; *p; p++) {
        if (*p != L'\\' && *p != L'/') continue;
        WCHAR save = *p;
        *p = 0;
        if (GetFileAttributesW(tmp) == INVALID_FILE_ATTRIBUTES) {
            if (!CreateDirectoryW(tmp, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
        }
        *p = save;
    }
    if (CreateDirectoryW(tmp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    return 0;
}

int StDirRemoveEmpty(const char *pathUtf8)
{
    WCHAR w[MAX_PATH * 2];
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    return RemoveDirectoryW(w) ? 1 : 0;
}

int StSetPrivate(const char *pathUtf8, int isDir, int privateOn)
{
    WCHAR w[MAX_PATH * 2];
    (void)isDir;
    if (!U2W(pathUtf8, w, (int)(sizeof w / sizeof w[0]))) return 0;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) return 0;
    if (privateOn) a |= FILE_ATTRIBUTE_HIDDEN;
    else           a &= ~FILE_ATTRIBUTE_HIDDEN;
    return SetFileAttributesW(w, a) ? 1 : 0;
}

/* ---------------- 目录扫描 ---------------- */

static int EntryCmp(const void *a, const void *b)
{
    const StDirEntry *x = (const StDirEntry *)a, *y = (const StDirEntry *)b;
    return strcmp(x->name, y->name);
}

static int64_t FiletimeToMs(const FILETIME *ft)
{
    ULARGE_INTEGER u;
    u.LowPart = ft->dwLowDateTime;
    u.HighPart = ft->dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000LL - 11644473600000LL);
}

int StDirScan(const char *dirUtf8, StDirEntry **outEntries, int *outCount)
{
    WCHAR wdir[MAX_PATH * 2], wpat[MAX_PATH * 2 + 4];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    StDirEntry *arr = NULL;
    int cap = 0, n = 0;

    if (outEntries) *outEntries = NULL;
    if (outCount) *outCount = 0;
    if (!U2W(dirUtf8, wdir, (int)(sizeof wdir / sizeof wdir[0]))) return 0;

    wcsncpy(wpat, wdir, (sizeof wpat / sizeof wpat[0]) - 3);
    wpat[(sizeof wpat / sizeof wpat[0]) - 3] = 0;
    wcscat(wpat, L"\\*");

    h = FindFirstFileW(wpat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            StDirEntry *grown = (StDirEntry *)realloc(arr, (size_t)cap * sizeof *arr);
            if (!grown) { free(arr); FindClose(h); return 0; }
            arr = grown;
        }
        memset(&arr[n], 0, sizeof arr[n]);
        W2U(fd.cFileName, arr[n].name, (int)sizeof arr[n].name);
        arr[n].isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        ULARGE_INTEGER szu;
        szu.HighPart = fd.nFileSizeHigh;
        szu.LowPart = fd.nFileSizeLow;
        arr[n].size = (int64_t)szu.QuadPart;
        arr[n].mtimeMs = FiletimeToMs(&fd.ftLastWriteTime);
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    if (n > 1) qsort(arr, (size_t)n, sizeof *arr, EntryCmp);
    if (outEntries) *outEntries = arr; else free(arr);
    if (outCount) *outCount = n;
    return 1;
}

/* ---------------- 路径工具 ---------------- */

const char *StPathSep(void)
{
    return "\\";
}

void StNormalizeSep(char *pathUtf8)
{
    for (char *p = pathUtf8; p && *p; p++) if (*p == '/') *p = '\\';
}

char *StDirnameInPlace(char *pathUtf8)
{
    if (!pathUtf8) return pathUtf8;
    char *p = strrchr(pathUtf8, '\\');
    char *q = strrchr(pathUtf8, '/');
    if (q && (!p || q > p)) p = q;
    if (p) *p = 0;
    return pathUtf8;
}

int StPathJoin(const char *aUtf8, const char *bUtf8, char *outUtf8, int cap)
{
    if (!aUtf8 || !bUtf8 || !outUtf8 || cap <= 0) return 0;
    /* b 已经是绝对路径（C:\... 或 /...）就用 b 本身 */
    if (bUtf8[0] == '\\' || bUtf8[0] == '/' ||
        (bUtf8[0] && bUtf8[1] == ':')) {
        if ((int)strlen(bUtf8) + 1 > cap) return 0;
        strcpy(outUtf8, bUtf8);
        return (int)strlen(outUtf8);
    }
    int n = (int)strlen(aUtf8);
    while (n > 0 && (aUtf8[n - 1] == '\\' || aUtf8[n - 1] == '/')) n--;
    if (n + 1 + (int)strlen(bUtf8) + 1 > cap) return 0;
    memcpy(outUtf8, aUtf8, (size_t)n);
    outUtf8[n] = '\\';
    strcpy(outUtf8 + n + 1, bUtf8);
    return (int)strlen(outUtf8);
}

int StSwapExt(const char *pathUtf8, const char *extUtf8, char *outUtf8, int cap)
{
    if (!pathUtf8 || !extUtf8 || !outUtf8 || cap <= 0) return 0;
    strcpy(outUtf8, pathUtf8);
    char *dot = strrchr(outUtf8, '.');
    char *sep = strrchr(outUtf8, '\\');
    char *sep2 = strrchr(outUtf8, '/');
    if (sep2 && (!sep || sep2 > sep)) sep = sep2;
    if (!dot || (sep && dot < sep)) dot = outUtf8 + strlen(outUtf8);
    *dot = 0;
    if ((int)strlen(outUtf8) + 1 + (int)strlen(extUtf8) + 1 > cap) return 0;
    strcat(outUtf8, ".");
    strcat(outUtf8, extUtf8);
    return 1;
}

/* ---------------- 应用路径 ---------------- */

int StExePath(char *outUtf8, int cap)
{
    WCHAR w[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(NULL, w, (DWORD)(sizeof w / sizeof w[0]));
    if (n == 0 || n >= (sizeof w / sizeof w[0])) return 0;
    return W2U(w, outUtf8, cap);
}

int StExeDir(char *outUtf8, int cap)
{
    if (!StExePath(outUtf8, cap)) return 0;
    StDirnameInPlace(outUtf8);
    return 1;
}

int StAppDir(char *outUtf8, int cap)
{
    WCHAR w[MAX_PATH * 2];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, w))) {
        char appdata[MAX_PATH * 2];
        if (W2U(w, appdata, (int)sizeof appdata)) {
            if (outUtf8 && cap > 0) return StPathJoin(appdata, "ScreenTime", outUtf8, cap) ? 1 : 0;
        }
    }
    return StExeDir(outUtf8, cap);
}

/* ---------------- 单实例 ---------------- */

int StSingleAcquire(StSingle *s, const char *nameUtf8)
{
    WCHAR wname[256];
    char  full[256];

    if (!s) return 0;
    s->osHandle = NULL;
    s->owned = 0;
    s->lockPath[0] = 0;
    if (!nameUtf8 || !nameUtf8[0]) return 0;

    /* 和以前 main.c 里的名字保持一致：Local\ScreenTimeSingleInstance */
    StPathJoin("Local\\", nameUtf8, full, (int)sizeof full);
    if (!U2W(full, wname, (int)(sizeof wname / sizeof wname[0]))) return 0;

    HANDLE h = CreateMutexW(NULL, TRUE, wname);
    if (!h) return 0;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(h); return 0; }
    s->osHandle = h;
    s->owned = 1;
    return 1;
}

void StSingleRelease(StSingle *s)
{
    if (!s) return;
    if (s->osHandle) {
        if (s->owned) ReleaseMutex((HANDLE)s->osHandle);
        CloseHandle((HANDLE)s->osHandle);
        s->osHandle = NULL;
    }
    s->owned = 0;
}

/* ---------------- 线程 ---------------- */

struct StThrCtx { int (*fn)(void *); void *arg; };

static unsigned __stdcall StThrTrampoline(void *p)
{
    struct StThrCtx ctx = *(struct StThrCtx *)p;
    free(p);
    int rc = ctx.fn(ctx.arg);
    /* 别把线程返回值直接当退出码：259(STILL_ACTIVE) 会让 StThreadJoin
     * 误以为线程还在跑。 */
    return rc ? 1u : 0u;
}

StThread StThreadStart(int (*fn)(void *), void *arg)
{
    struct StThrCtx *ctx;
    uintptr_t h;

    if (!fn) return NULL;
    ctx = (struct StThrCtx *)malloc(sizeof *ctx);
    if (!ctx) return NULL;
    ctx->fn = fn;
    ctx->arg = arg;
    h = _beginthreadex(NULL, 0, StThrTrampoline, ctx, 0, NULL);
    if (h == 0) { free(ctx); return NULL; }
    return (StThread)(void *)(uintptr_t)h;
}

int StThreadJoin(StThread t, int timeoutMs)
{
    if (!t) return 0;
    HANDLE h = (HANDLE)(uintptr_t)t;
    WaitForSingleObject(h, timeoutMs < 0 ? INFINITE : (DWORD)timeoutMs);
    DWORD still = 0;
    int done = (GetExitCodeThread(h, &still) && still != STILL_ACTIVE) ? 1 : 0;
    CloseHandle(h);
    return done ? 0 : -1;
}

/* ---------------- 杂项 ---------------- */

int StOsDescribe(char *outUtf8, int cap)
{
    typedef long(WINAPI *RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW vi;
    HMODULE ntdll;
    RtlGetVersionFn fn;

    if (!outUtf8 || cap <= 0) return 0;
    memset(&vi, 0, sizeof vi);
    vi.dwOSVersionInfoSize = sizeof vi;
    /* GetVersionEx 会被兼容性垫片骗成 6.2，所以取 ntdll!RtlGetVersion */
    ntdll = GetModuleHandleW(L"ntdll.dll");
    fn = ntdll ? (RtlGetVersionFn)(void *)GetProcAddress(ntdll, "RtlGetVersion") : NULL;
    if (fn && fn(&vi) == 0) {
        snprintf(outUtf8, cap, "Windows %lu.%lu.%lu (%d-bit)",
                 (unsigned long)vi.dwMajorVersion, (unsigned long)vi.dwMinorVersion,
                 (unsigned long)vi.dwBuildNumber, (int)(sizeof(void *) * 8));
        return 1;
    }
    snprintf(outUtf8, cap, "Windows (version unknown)");
    return 1;
}
