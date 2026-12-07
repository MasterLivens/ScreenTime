/* =====================================================================
 * 平台层 —— POSIX 实现（Linux / macOS，移植计划 P2）
 *
 * 与 src/platform/win32/platform_win32.c 是同一套接口的两个实现；
 * 行为语义必须一致（连"隐藏属性"这种 Windows 才有的东西，也翻译成了
 * POSIX 上等价的"权限收紧到只有自己可读写"）。
 *
 * CI 里的 core-tests job（ubuntu / macos 矩阵）会编这个文件并跑
 * test/unit/platform_test.c —— 所以它不是"写了没跑过"的死代码。
 * ===================================================================== */
#if defined(__linux__)
#  ifndef _GNU_SOURCE
#    define _GNU_SOURCE 1
#  endif
#endif
#ifndef _POSIX_C_SOURCE
#  define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DARWIN_C_SOURCE
#  define _DARWIN_C_SOURCE 1
#endif

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>          /* flock */
#include <stdint.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__)
#  include <mach-o/dyld.h>
#  include <sys/param.h>
#  include <sys/uio.h>
#  include <unistd.h>          /* arc4random_buf */
#else
#  include <sys/random.h>      /* getrandom */
#endif

#include "../platform.h"

#ifndef PATH_MAX
#  define PATH_MAX 4096
#endif

/* ---------------- 时间 ---------------- */

int64_t StNowMs(void)
{
    struct timespec ts;
    /* CLOCK_MONOTONIC：Linux 上不含 suspend 时间，和 Windows 的 GetTickCount64
     * 语义对齐（休眠时不计时 —— 产品上"睡觉了不算被偷用"）。 */
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int64_t StWallMs(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void StSleepMs(int ms)
{
    struct timespec ts;
    if (ms <= 0) return;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { /* 被信号打断就接着睡 */ }
}

void StLocalNow(StDateTime *o)
{
    struct tm tmv;
    time_t t = time(NULL);
    if (!o) return;
    memset(o, 0, sizeof *o);
    if (!localtime_r(&t, &tmv)) return;
    o->y = tmv.tm_year + 1900;
    o->mo = tmv.tm_mon + 1;
    o->d = tmv.tm_mday;
    o->h = tmv.tm_hour;
    o->mi = tmv.tm_min;
    o->s = tmv.tm_sec;
    o->wday = tmv.tm_wday;
    o->yday = tmv.tm_yday;
}

void StFormatLocal(const char *fmt, char *outUtf8, int cap)
{
    time_t t = time(NULL);
    struct tm tmv;
    if (!fmt || !outUtf8 || cap <= 0) return;
    outUtf8[0] = 0;
    if (!localtime_r(&t, &tmv)) return;
    if (strftime(outUtf8, (size_t)cap, fmt, &tmv) == 0) outUtf8[0] = 0;
}

/* ---------------- 随机数 ---------------- */

int StRandomBytes(void *buf, int len)
{
    if (!buf || len <= 0) return 0;
#if defined(__APPLE__)
    arc4random_buf(buf, (size_t)len);
    return 1;
#else
    unsigned char *p = (unsigned char *)buf;
    int done = 0;
    while (done < len) {
        ssize_t n = getrandom(p + done, (size_t)(len - done), 0);
        if (n <= 0) {
            if (errno == EINTR) continue;
            break;
        }
        done += (int)n;
    }
    if (done == len) return 1;
    /* 老 glibc（<2.25）没有 getrandom：退回 /dev/urandom */
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return 0;
    int ok = 1;
    for (int i = 0; i < len; ) {
        ssize_t n = read(fd, p + i, (size_t)(len - i));
        if (n <= 0) { ok = 0; break; }
        i += (int)n;
    }
    close(fd);
    return ok;
#endif
}

/* ---------------- 环境变量 ---------------- */

int StEnvStr(const char *name, char *outUtf8, int cap)
{
    const char *v;
    if (!name || !outUtf8 || cap <= 0) return 0;
    outUtf8[0] = 0;
    v = getenv(name);
    if (!v || !*v) return 0;
    if ((int)strlen(v) + 1 > cap) return 0;
    strcpy(outUtf8, v);
    return 1;
}

int StEnvInt(const char *name, int def)
{
    char v[64];
    if (!StEnvStr(name, v, (int)sizeof v)) return def;
    return atoi(v);
}

/* ---------------- 文件系统 ---------------- */

int StFileExists(const char *pathUtf8)
{
    struct stat st;
    if (!pathUtf8) return 0;
    return stat(pathUtf8, &st) == 0 ? 1 : 0;
}

int StDirExists(const char *pathUtf8)
{
    struct stat st;
    if (!pathUtf8) return 0;
    return (stat(pathUtf8, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;
}

int64_t StFileSize(const char *pathUtf8)
{
    struct stat st;
    if (!pathUtf8 || stat(pathUtf8, &st) != 0) return -1;
    return (int64_t)st.st_size;
}

int StFileRead(const char *pathUtf8, void **outBuf, int *outLen)
{
    FILE *f;
    long sz;
    unsigned char *buf;
    size_t got;

    if (outBuf) *outBuf = NULL;
    if (outLen) *outLen = 0;
    if (!pathUtf8) return 0;
    f = fopen(pathUtf8, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    sz = ftell(f);
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    if (sz <= 0 || sz > 64L * 1024L * 1024L) { fclose(f); return 0; }
    buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return 0; }
    if (outBuf) *outBuf = buf; else free(buf);
    if (outLen) *outLen = (int)got;
    return 1;
}

/* 写文件 + 保持已有权限（先建 .sttmp 再改名，避免写一半坏掉）。
 * Windows 那边"隐藏属性"在这里不存在，权限就是等价物：写之前记下旧权限。 */
int StFileWrite(const char *pathUtf8, const void *data, int len)
{
    mode_t old = 0600;
    struct stat st;
    int keep = 0;

    if (!pathUtf8 || !data || len < 0) return 0;
    if (stat(pathUtf8, &st) == 0 && S_ISREG(st.st_mode)) { old = st.st_mode & 07777; keep = 1; }

    char tmp[PATH_MAX];
    if ((int)strlen(pathUtf8) + 8 >= (int)sizeof tmp) return 0;
    snprintf(tmp, sizeof tmp, "%s.sttmp", pathUtf8);

    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); return 0; }
    if (fflush(f) != 0) { fclose(f); remove(tmp); return 0; }
    if (fchmod(fileno(f), keep ? old : (mode_t)0600) != 0) { fclose(f); remove(tmp); return 0; }
    if (fclose(f) != 0) { remove(tmp); return 0; }
    if (rename(tmp, pathUtf8) != 0) { remove(tmp); return 0; }
    return 1;
}

int StFileWriteAtomic(const char *pathUtf8, const void *data, int len)
{
    /* POSIX 上 StFileWrite 本来就是"临时文件 + rename"，rename 是原子的，
     * 所以这里直接复用；保留这个接口是为了上层在两个平台上写法一致。 */
    return StFileWrite(pathUtf8, data, len);
}

int StDirRemoveEmpty(const char *pathUtf8)
{
    if (!pathUtf8) return 0;
    return rmdir(pathUtf8) == 0 ? 1 : 0;
}

int StFileAppend(const char *pathUtf8, const void *bytes, int len)
{
    FILE *f;
    size_t got;
    if (!pathUtf8 || !bytes || len <= 0) return 0;
    f = fopen(pathUtf8, "ab");
    if (!f) return 0;
    got = fwrite(bytes, 1, (size_t)len, f);
    /* 先 fflush 再 fclose：崩溃日志最后几行才是最有用的。
     * （不调 fsync —— 日志丢一两行比每条等硬盘划算） */
    if (fflush(f) != 0) { fclose(f); return 0; }
    fclose(f);
    return (int)got == len ? 1 : 0;
}

StMutex StMutexCreate(void)
{
    pthread_mutex_t *m = (pthread_mutex_t *)calloc(1, sizeof *m);
    if (!m) return NULL;
    if (pthread_mutex_init(m, NULL) != 0) { free(m); return NULL; }
    return (StMutex)m;
}

void StMutexDestroy(StMutex m)
{
    if (!m) return;
    pthread_mutex_destroy((pthread_mutex_t *)m);
    free(m);
}

void StMutexLock(StMutex m)   { if (m) pthread_mutex_lock((pthread_mutex_t *)m); }
void StMutexUnlock(StMutex m) { if (m) pthread_mutex_unlock((pthread_mutex_t *)m); }

int StFileDelete(const char *pathUtf8)
{
    if (!pathUtf8) return 0;
    return remove(pathUtf8) == 0 ? 1 : 0;
}

/* POSIX 没有"隐藏属性"这一说（约定是文件名以 . 开头）。config.dat 的名字是冻结格式，
   不能改名成 .config.dat，所以这里承认文件存在、什么都不做 —— 语义上是"没有这个概念"，
   不是"失败了"：调用方（ConfigSave）在 Linux 上照样应该报告保存成功。 */
int StFileHiddenSet(const char *pathUtf8, int hidden)
{
    (void)hidden;
    return StFileExists(pathUtf8) ? 1 : 0;
}

int StFileIsHidden(const char *pathUtf8)
{
    (void)pathUtf8;
    return 0;
}

int StFileRename(const char *fromUtf8, const char *toUtf8)
{
    if (!fromUtf8 || !toUtf8) return 0;
    if (rename(fromUtf8, toUtf8) != 0) return 0;
    return 1;
}

int StFileCopy(const char *fromUtf8, const char *toUtf8)
{
    void *buf = NULL;
    int len = 0;
    if (!StFileRead(fromUtf8, &buf, &len)) return 0;
    int ok = StFileWrite(toUtf8, buf, len);
    free(buf);
    return ok;
}

int StDirEnsure(const char *pathUtf8)
{
    char acc[PATH_MAX];
    int n = 0;

    if (!pathUtf8 || !pathUtf8[0]) return 0;
    if (StDirExists(pathUtf8)) return 1;
    if ((int)strlen(pathUtf8) >= (int)sizeof acc) return 0;

    for (const char *p = pathUtf8; *p; p++) {
        if (n >= (int)sizeof acc - 1) return 0;
        acc[n++] = *p;
        acc[n] = 0;
        if (*p != '/' && p[1]) continue;
        if (acc[0] && strcmp(acc, "/") != 0) {
            if (mkdir(acc, 0700) != 0 && errno != EEXIST) return 0;
        }
    }
    return StDirExists(pathUtf8);
}

/* Windows 上是隐藏属性；POSIX 上没有"隐藏"，把权限收紧成只有自己能碰，
 * 这就是同一句"这是用户自己的私密数据"。 */
int StSetPrivate(const char *pathUtf8, int isDir, int privateOn)
{
    struct stat st;
    if (!pathUtf8) return 0;
    if (stat(pathUtf8, &st) != 0) return 0;
    if (isDir) return chmod(pathUtf8, privateOn ? (mode_t)0700 : (mode_t)0755) == 0 ? 1 : 0;
    return chmod(pathUtf8, privateOn ? (mode_t)0600 : (mode_t)0644) == 0 ? 1 : 0;
}

/* ---------------- 目录扫描 ---------------- */

static int64_t MtimeMs(const struct stat *st)
{
#if defined(__APPLE__)
    return (int64_t)st->st_mtimespec.tv_sec * 1000 + st->st_mtimespec.tv_nsec / 1000000;
#else
    return (int64_t)st->st_mtim.tv_sec * 1000 + st->st_mtim.tv_nsec / 1000000;
#endif
}

static int EntryCmp(const void *a, const void *b)
{
    const StDirEntry *x = (const StDirEntry *)a, *y = (const StDirEntry *)b;
    return strcmp(x->name, y->name);
}

int StDirScan(const char *dirUtf8, StDirEntry **outEntries, int *outCount)
{
    DIR *d;
    struct dirent *de;
    StDirEntry *arr = NULL;
    int cap = 0, n = 0;

    if (outEntries) *outEntries = NULL;
    if (outCount) *outCount = 0;
    if (!dirUtf8) return 0;

    d = opendir(dirUtf8);
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char full[PATH_MAX];
        size_t dl = strlen(dirUtf8), nl2 = strlen(de->d_name);
        /* 拼路径不用 snprintf：gcc 对 "%s/%s" 会报可能截断，而这里本来就有长度检查 */
        if (dl + 1 + nl2 + 1 > sizeof full) continue;
        memcpy(full, dirUtf8, dl); full[dl] = 0x2f;
        memcpy(full + dl + 1, de->d_name, nl2 + 1);
        struct stat st;
        if (stat(full, &st) != 0) continue;

        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            StDirEntry *grown = (StDirEntry *)realloc(arr, (size_t)cap * sizeof *arr);
            if (!grown) { free(arr); closedir(d); return 0; }
            arr = grown;
        }
        memset(&arr[n], 0, sizeof arr[n]);
        strncpy(arr[n].name, de->d_name, sizeof arr[n].name - 1);
        arr[n].isDir = S_ISDIR(st.st_mode) ? 1 : 0;
        arr[n].size = (int64_t)st.st_size;
        arr[n].mtimeMs = MtimeMs(&st);
        n++;
    }
    closedir(d);

    if (n > 1) qsort(arr, (size_t)n, sizeof *arr, EntryCmp);
    if (outEntries) *outEntries = arr; else free(arr);
    if (outCount) *outCount = n;
    return 1;
}

/* ---------------- 路径工具 ---------------- */

const char *StPathSep(void)
{
    return "/";
}

void StNormalizeSep(char *pathUtf8)
{
    for (char *p = pathUtf8; p && *p; p++) if (*p == '\\') *p = '/';
}

char *StDirnameInPlace(char *pathUtf8)
{
    if (!pathUtf8) return pathUtf8;
    char *p = strrchr(pathUtf8, '/');
    if (p) *p = 0;
    return pathUtf8;
}

int StPathJoin(const char *aUtf8, const char *bUtf8, char *outUtf8, int cap)
{
    if (!aUtf8 || !bUtf8 || !outUtf8 || cap <= 0) return 0;
    if (bUtf8[0] == '/') {
        if ((int)strlen(bUtf8) + 1 > cap) return 0;
        strcpy(outUtf8, bUtf8);
        return (int)strlen(outUtf8);
    }
    int n = (int)strlen(aUtf8);
    while (n > 0 && aUtf8[n - 1] == '/') n--;
    if (n + 1 + (int)strlen(bUtf8) + 1 > cap) return 0;
    memcpy(outUtf8, aUtf8, (size_t)n);
    outUtf8[n] = '/';
    strcpy(outUtf8 + n + 1, bUtf8);
    return (int)strlen(outUtf8);
}

int StSwapExt(const char *pathUtf8, const char *extUtf8, char *outUtf8, int cap)
{
    if (!pathUtf8 || !extUtf8 || !outUtf8 || cap <= 0) return 0;
    if ((int)strlen(pathUtf8) + 1 + (int)strlen(extUtf8) + 1 > cap) return 0;
    strcpy(outUtf8, pathUtf8);
    char *dot = strrchr(outUtf8, '.');
    char *sep = strrchr(outUtf8, '/');
    if (!dot || (sep && dot < sep)) dot = outUtf8 + strlen(outUtf8);
    *dot = 0;
    strcat(outUtf8, ".");
    strcat(outUtf8, extUtf8);
    return 1;
}

/* ---------------- 应用路径 ---------------- */

int StExePath(char *outUtf8, int cap)
{
    if (!outUtf8 || cap <= 0) return 0;
    outUtf8[0] = 0;
#if defined(__APPLE__)
    char buf[PATH_MAX];
    uint32_t n = (uint32_t)sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return 0;
#else
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return 0;
    buf[n] = 0;
#endif
    char real[PATH_MAX];
    if (realpath(buf, real)) {
        if ((int)strlen(real) + 1 > cap) return 0;
        strcpy(outUtf8, real);
        return 1;
    }
    if ((int)strlen(buf) + 1 > cap) return 0;
    strcpy(outUtf8, buf);
    return 1;
}

int StExeDir(char *outUtf8, int cap)
{
    if (!StExePath(outUtf8, cap)) return 0;
    StDirnameInPlace(outUtf8);
    return 1;
}

int StAppDir(char *outUtf8, int cap)
{
    char base[PATH_MAX];

    if (!outUtf8 || cap <= 0) return 0;
    if (StEnvStr("XDG_DATA_HOME", base, (int)sizeof base) && base[0] == '/') {
        return StPathJoin(base, "screentime", outUtf8, cap) ? 1 : 0;
    }
    {
        const char *home = getenv("HOME");
        if (home && *home) {
            char share[PATH_MAX];
            if (StPathJoin(home, ".local/share", share, (int)sizeof share)) {
                return StPathJoin(share, "screentime", outUtf8, cap) ? 1 : 0;
            }
        }
    }
    /* 连 HOME 都没有（不太正常）：落在当前目录，至少行为可预期 */
    return StPathJoin(".", "screentime-data", outUtf8, cap) ? 1 : 0;
}

/* ---------------- 单实例 ----------------
 * <AppDir>/<name>.lock + flock(LOCK_EX|LOCK_NB)。进程退出/崩溃内核都会自动放锁。 */

int StSingleAcquire(StSingle *s, const char *nameUtf8)
{
    char dir[PATH_MAX];

    if (!s) return 0;
    s->osHandle = NULL;
    s->owned = 0;
    s->lockPath[0] = 0;
    if (!nameUtf8 || !nameUtf8[0]) return 0;

    if (!StAppDir(dir, (int)sizeof dir)) return 0;
    StDirEnsure(dir);
    if (!StPathJoin(dir, nameUtf8, s->lockPath, (int)sizeof s->lockPath)) return 0;
    strncat(s->lockPath, ".lock", sizeof s->lockPath - strlen(s->lockPath) - 1);

    int fd = open(s->lockPath, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) { close(fd); return 0; }

    char pid[32];
    int n = snprintf(pid, sizeof pid, "%ld\n", (long)getpid());
    if (ftruncate(fd, 0) == 0 && n > 0) {
        ssize_t ignored = write(fd, pid, (size_t)n);
        (void)ignored;
    }
    s->osHandle = (void *)(intptr_t)(fd + 1);   /* 避免 0 被当成"没有句柄" */
    s->owned = 1;
    return 1;
}

void StSingleRelease(StSingle *s)
{
    if (!s || !s->osHandle) return;
    int fd = (int)(intptr_t)s->osHandle - 1;
    if (s->owned) {
        if (ftruncate(fd, 0) != 0) { /* 截空失败也无所谓，锁马上就放了 */ }
    }
    flock(fd, LOCK_UN);
    close(fd);
    s->osHandle = NULL;
    s->owned = 0;
}

/* ---------------- 线程 ----------------
 * pthread_join 没有超时版（pthread_timedjoin_np 是 glibc 私有），
 * 所以自己套一层：包装线程跑完后广播条件变量，Join 等条件变量。 */

struct StThr {
    pthread_t th;
    int (*fn)(void *);
    void *arg;
    pthread_mutex_t mtx;
    pthread_cond_t  cv;
    int done;
};

static void *StThrTrampoline(void *p)
{
    struct StThr *t = (struct StThr *)p;
    int rc = t->fn(t->arg);
    pthread_mutex_lock(&t->mtx);
    t->done = 1;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mtx);
    return (void *)(intptr_t)rc;
}

StThread StThreadStart(int (*fn)(void *), void *arg)
{
    struct StThr *t;

    if (!fn) return NULL;
    t = (struct StThr *)calloc(1, sizeof *t);
    if (!t) return NULL;
    t->fn = fn;
    t->arg = arg;
    pthread_mutex_init(&t->mtx, NULL);
    pthread_cond_init(&t->cv, NULL);

    if (pthread_create(&t->th, NULL, StThrTrampoline, t) != 0) {
        pthread_mutex_destroy(&t->mtx);
        pthread_cond_destroy(&t->cv);
        free(t);
        return NULL;
    }
    return (StThread)t;
}

int StThreadJoin(StThread h, int timeoutMs)
{
    struct StThr *t = (struct StThr *)h;
    if (!t) return 0;

    if (!t->done) {
        struct timespec ts;
        int rc = 0;
        clock_gettime(CLOCK_REALTIME, &ts);
        if (timeoutMs >= 0) {
            ts.tv_sec  += timeoutMs / 1000;
            ts.tv_nsec += (long)(timeoutMs % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        }
        pthread_mutex_lock(&t->mtx);
        while (!t->done) {
            rc = (timeoutMs >= 0) ? pthread_cond_timedwait(&t->cv, &t->mtx, &ts)
                                  : pthread_cond_wait(&t->cv, &t->mtx);
            if (rc == ETIMEDOUT) break;
        }
        rc = t->done ? 0 : -1;
        pthread_mutex_unlock(&t->mtx);
        if (rc != 0) {
            /* 还在跑：不能 join（会卡死），也不能 detach 后不管 ——
             * 这里选择 detach，让线程自己跑完回收，和 Win32 那边"超时也关掉句柄"一致。 */
            pthread_detach(t->th);
            pthread_mutex_destroy(&t->mtx);
            pthread_cond_destroy(&t->cv);
            free(t);
            return -1;
        }
    }
    pthread_join(t->th, NULL);
    pthread_mutex_destroy(&t->mtx);
    pthread_cond_destroy(&t->cv);
    free(t);
    return 0;
}

/* ---------------- 杂项 ---------------- */

int StOsDescribe(char *outUtf8, int cap)
{
    if (!outUtf8 || cap <= 0) return 0;
#if defined(__APPLE__)
    snprintf(outUtf8, cap, "macOS (posix)");
#else
    FILE *f = fopen("/proc/sys/kernel/osrelease", "rb");
    char rel[128] = "";
    if (f) {
        if (!fgets(rel, (int)sizeof rel, f)) rel[0] = 0;
        fclose(f);
        char *nl = strchr(rel, '\n');
        if (nl) *nl = 0;
    }
    if (rel[0]) snprintf(outUtf8, cap, "Linux %s (%d-bit)", rel, (int)(sizeof(void *) * 8));
    else        snprintf(outUtf8, cap, "Linux (%d-bit)", (int)(sizeof(void *) * 8));
#endif
    return 1;
}
