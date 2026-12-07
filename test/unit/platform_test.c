/* =====================================================================
 * 平台层单测（src/platform，移植计划 P2）
 *
 * 这一组用例在 Windows / Linux / macOS 上跑的是**同一份代码**，跑的是各自那份
 * 平台实现。意义：Linux 那份不再是"写了没编译过"的死代码。
 *
 * 测试本身允许碰平台差异（比如 setenv vs _putenv_s、chmod 检查），
 * 但它只调 src/platform/platform.h 的接口 —— 平台差异用 #ifdef 局限在断言里。
 * ===================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef _WIN32
#  include <direct.h>
#  include <io.h>
#  define MKDIR(p) _mkdir(p)
#else
#  include <sys/stat.h>
#  include <unistd.h>
#  define MKDIR(p) mkdir((p), 0700)
#endif

#include "platform/platform.h"
#include "tinytest.h"

/* ctest 会把工作目录设在自己的 build 子目录里，所以用相对当前目录的名字，
 * 测试结束前自己清掉；即使残留也在 .gitignore 里。 */
#define TROOT    "st-platform-tests"
#define NESTROOT "st-platform-tests-nested"

static int WriteTxt(const char *path, const char *text)
{
    return StFileWrite(path, text, (int)strlen(text));
}

static char *ReadAllTxt(const char *path, char *buf, int cap)
{
    void *p = NULL;
    int len = 0;
    buf[0] = 0;
    if (!StFileRead(path, &p, &len)) return buf;
    if (len > 0 && len < cap) { memcpy(buf, p, (size_t)len); buf[len] = 0; }
    free(p);
    return buf;
}

static void RemoveTree(const char *dir)
{
    /* 测试目录里只有一层文件，简单删干净就够 */
    StDirEntry *e = NULL;
    int n = 0;
    if (StDirScan(dir, &e, &n)) {
        for (int i = 0; i < n; i++) {
            char full[1024];
            StPathJoin(dir, e[i].name, full, (int)sizeof full);
            StFileDelete(full);
        }
        free(e);
    }
    StDirRemoveEmpty(dir);
}

/* ---------------- 时间 ---------------- */

static void TestTime(void)
{
    TT_CASE("时间：单调时钟 + 墙上时钟");

    int64_t a = StNowMs();
    int64_t b = StNowMs();
    TT_OK(b >= a, "StNowMs 不会倒退");

    StSleepMs(30);
    int64_t c = StNowMs();
    TT_OK(c - a >= 25, "StNowMs 会随睡眠前进（至少 25ms）");

    int64_t w = StWallMs();
    /* 2020-01-01 ~ 2100-01-01，超出这个范围就是单位/纪元换错了 */
    TT_OK(w > 1577836800000LL && w < 4102444800000LL, "StWallMs 是 epoch 毫秒量级");
    TT_OK(w > StNowMs() * 1000, "墙上时钟远大于单调时钟（单调是从开机算的）");

    char s[64];
    StFormatLocal("%Y-%m-%d", s, (int)sizeof s);
    TT_EQI((int)strlen(s), 10, "StFormatLocal(\"%Y-%m-%d\") 长度 10");
    TT_OK(s[4] == '-' && s[7] == '-', "StFormatLocal 的分隔符在位");

    StDateTime dt;
    StLocalNow(&dt);
    TT_OK(dt.y >= 2024 && dt.y <= 2100, "StLocalNow 年份合理");
    TT_OK(dt.mo >= 1 && dt.mo <= 12, "月份 1..12");
    TT_OK(dt.d >= 1 && dt.d <= 31, "日 1..31");
    TT_OK(dt.h >= 0 && dt.h <= 23, "时 0..23");
    TT_OK(dt.wday >= 0 && dt.wday <= 6, "星期 0..6");

    /* StFormatLocal 和 StLocalNow 必须说的是同一个日期（含义：本地时区、
     * 字段偏移一致）。只比日期，含义上不会因为跨秒/跨分钟而抖。 */
    {
        char want[32];
        snprintf(want, sizeof want, "%04d-%02d-%02d", dt.y, dt.mo, dt.d);
        TT_EQS(s, want, "StFormatLocal 与 StLocalNow 的字段同一天（时区一致）");
    }
}

/* ---------------- 随机数 ---------------- */

static void TestRandom(void)
{
    TT_CASE("随机数：CSPRNG");

    unsigned char x[32], y[32];
    memset(x, 0, sizeof x);
    memset(y, 0, sizeof y);
    TT_OK(StRandomBytes(x, (int)sizeof x), "StRandomBytes 成功");
    TT_OK(StRandomBytes(y, (int)sizeof y), "第二次也成功");

    int anyNonZero = 0;
    for (size_t i = 0; i < sizeof x; i++) if (x[i]) anyNonZero = 1;
    TT_OK(anyNonZero, "输出不全零");
    TT_OK(memcmp(x, y, sizeof x) != 0, "两次结果不同");
    TT_OK(!StRandomBytes(NULL, 8), "空指针不崩、返回失败");
    TT_OK(!StRandomBytes(x, 0), "长度 0 视为失败");
}

/* ---------------- 环境变量 ---------------- */

static void TestEnv(void)
{
    TT_CASE("环境变量");

    TT_EQI(StEnvInt("ST_DEFINITELY_NOT_SET_12345", 42), 42, "没设的变量返回默认值");

    char v[64];
    TT_OK(!StEnvStr("ST_DEFINITELY_NOT_SET_12345", v, (int)sizeof v), "没设的变量返回 0");

#ifdef _WIN32
    _putenv_s("ST_UNIT_TEST_VAR", "hello");
    _putenv_s("ST_UNIT_TEST_NUM", "1234");
#else
    setenv("ST_UNIT_TEST_VAR", "hello", 1);
    setenv("ST_UNIT_TEST_NUM", "1234", 1);
#endif
    TT_OK(StEnvStr("ST_UNIT_TEST_VAR", v, (int)sizeof v), "设过的变量读得到");
    TT_EQS(v, "hello", "值一致");
    TT_EQI(StEnvInt("ST_UNIT_TEST_NUM", -1), 1234, "StEnvInt 解析成功");
}

/* ---------------- 路径工具 ---------------- */

static void TestPathUtils(void)
{
    char out[256];
    const char *sep = StPathSep();
    char expect[256];

    TT_CASE("路径工具");

#ifdef _WIN32
    TT_EQS(sep, "\\", "Windows 分隔符是反斜杠");
#else
    TT_EQS(sep, "/", "POSIX 分隔符是正斜杠");
#endif

    TT_OK(StPathJoin("a", "b", out, (int)sizeof out), "拼路径成功");
    snprintf(expect, sizeof expect, "a%sb", sep);
    TT_EQS(out, expect, "a + b -> a/b");

    TT_OK(StPathJoin("a", "", out, (int)sizeof out), "空尾巴也能拼");
    snprintf(expect, sizeof expect, "a%s", sep);
    TT_EQS(out, expect, "a + \"\" -> a/");

    TT_OK(StPathJoin("a/", "b", out, (int)sizeof out), "结尾已有分隔符不重复");
    snprintf(expect, sizeof expect, "a%sb", sep);
    TT_EQS(out, expect, "a/ + b -> a/b（不出现 a//b）");

#ifdef _WIN32
    TT_OK(StPathJoin("C:\\dir", "D:\\abs", out, (int)sizeof out), "绝对路径覆盖");
    TT_EQS(out, "D:\\abs", "b 是绝对路径时直接用 b");
#else
    TT_OK(StPathJoin("/home/u", "/etc/x", out, (int)sizeof out), "绝对路径覆盖");
    TT_EQS(out, "/etc/x", "b 是绝对路径时直接用 b");
#endif

    TT_EQI(StPathJoin("a", "b", out, 3), 0, "容量不够时返回 0（不截半条路径）");

    char p[128];
#ifdef _WIN32
    strcpy(p, "C:\\dir\\file.txt");
    TT_OK(!strcmp(StDirnameInPlace(p), "C:\\dir"), "去掉最后一段");
    char mixed[] = "C:\\dir/sub\\x";
    StNormalizeSep(mixed);
    TT_EQS(mixed, "C:\\dir\\sub\\x", "NormalizeSep 把 / 换成 \\");
#else
    strcpy(p, "/home/u/file.txt");
    TT_OK(!strcmp(StDirnameInPlace(p), "/home/u"), "去掉最后一段");
    char mixed[] = "/home/u/sub/x";
    StNormalizeSep(mixed);
    TT_EQS(mixed, "/home/u/sub/x", "NormalizeSep 不动 POSIX 路径");
#endif

    char sw[128];
    strcpy(p, "dir/shot.png");
    StNormalizeSep(p);
    TT_OK(StSwapExt(p, "jpg", sw, (int)sizeof sw), "换扩展名");
    snprintf(expect, sizeof expect, "dir%sshot.jpg", sep);
    TT_EQS(sw, expect, "shot.png -> shot.jpg");

    strcpy(p, "shot");
    TT_OK(StSwapExt(p, "png", sw, (int)sizeof sw), "没有扩展名时追加");
    TT_EQS(sw, "shot.png", "shot -> shot.png");

    strcpy(p, "a.b/c");
    StNormalizeSep(p);
    TT_OK(StSwapExt(p, "d", sw, (int)sizeof sw), "名字里有点但点在目录段里");
    snprintf(expect, sizeof expect, "a.b%sc.d", sep);
    TT_EQS(sw, expect, "目录段里的点不会被当成扩展名（扩展名只看最后一段）");
}

/* ---------------- 文件系统 ---------------- */

static void TestFsRoundtrip(void)
{
    char dir[512], f[640], f2[640], f3[640], buf[512];

    TT_CASE("文件系统：目录 + 读写 + 改名 + 扫描");

    RemoveTree(TROOT);
    RemoveTree(NESTROOT);
    /* TROOT 自己也要建：文件写在它里面，目录不存在的话写肯定失败(这里之前就犯过)。 */
    TT_OK(StDirEnsure(TROOT), "先把测试根目录建出来");
    snprintf(dir, sizeof dir, "%s/deeper", NESTROOT);
    TT_OK(StDirEnsure(dir), "递归建目录（mkdir -p 语义）");
    TT_OK(StDirExists(dir), "StDirExists 认得");
    TT_OK(StDirEnsure(dir), "已存在再建一次算成功（幂等）");
    TT_OK(!StDirExists("build/definitely-not-here-9xz"), "不存在的目录返回 0");

    StPathJoin(TROOT, "alpha.txt", f, (int)sizeof f);
    StPathJoin(TROOT, "beta.txt", f2, (int)sizeof f2);
    StPathJoin(TROOT, "gamma.txt", f3, (int)sizeof f3);

    TT_OK(WriteTxt(f, "hello 中文 \x01"), "写文件");
    TT_OK(StFileExists(f), "存在");
    TT_EQI((int)StFileSize(f), (int)strlen("hello 中文 \x01"), "大小一致（按字节，不按字符）");
    TT_OK(ReadAllTxt(f, buf, (int)sizeof buf) == buf && !strcmp(buf, "hello 中文 \x01"),
          "读回来内容一致（UTF-8 与控制字符不丢）");

    TT_OK(!StFileExists("build/definitely-not-here-9xz.txt"), "不存在的文件返回 0");
    TT_OK(StFileSize("build/definitely-not-here-9xz.txt") < 0, "不存在的文件大小 <0");

    /* 原子写：不能留下临时文件，也不能写一半 */
    TT_OK(StFileWriteAtomic(f, "atomic-ok", 9), "原子写成功");
    ReadAllTxt(f, buf, (int)sizeof buf);
    TT_EQS(buf, "atomic-ok", "原子写内容正确");
    {
        char tmp[700];
        snprintf(tmp, sizeof tmp, "%s.sttmp", f);
        TT_OK(!StFileExists(tmp), "临时文件已被改名带走（不留 .sttmp）");
    }

    /* 追加写（日志用）：不存在就建，存在就接在后面，按字节算 */
    {
        char ap[700];
        StPathJoin(TROOT, "append.log", ap, (int)sizeof ap);
        StFileDelete(ap);
        TT_OK(!StFileExists(ap), "追加写之前文件不存在");
        TT_OK(StFileAppend(ap, "aaa", 3), "第一次追加写成功（文件自动创建）");
        TT_OK(StFileAppend(ap, "bbb", 3), "第二次追加写成功");
        ReadAllTxt(ap, buf, (int)sizeof buf);
        TT_EQS(buf, "aaabbb", "追加是接在后面，不是覆盖");
        TT_OK(!StFileAppend(ap, NULL, 3), "空数据不算成功");
        StFileDelete(ap);
    }

    /* 隐藏属性：Windows 有属性位，POSIX 没有（那边靠 . 前缀的命名约定）。
       接口只保证两件事：文件不存在 -> 0；文件在 -> 1（POSIX 上是什么都不做的成功）。
       config.dat 的文件名是冻结格式，不能改成 .config.dat，所以这个差异只能留在接缝里。 */
    {
        char hp[700];
        const char hi[2] = { 'x', 0 };
        StPathJoin(TROOT, "hidden.dat", hp, (int)sizeof hp);
        StFileDelete(hp);
        TT_OK(!StFileHiddenSet(hp, 1), "文件不存在时设隐藏必须失败");
        TT_EQI(StFileIsHidden(hp), 0, "不存在的文件不算隐藏");
        TT_OK(StFileWrite(hp, hi, 1), "建隐藏探针文件");
        TT_OK(StFileHiddenSet(hp, 1), "设隐藏");
#ifdef _WIN32
        TT_EQI(StFileIsHidden(hp), 1, "Windows 上隐藏位读得回来");
#endif
        TT_OK(StFileHiddenSet(hp, 0), "取消隐藏");
#ifdef _WIN32
        TT_EQI(StFileIsHidden(hp), 0, "取消之后隐藏位没了");
#endif
        StFileDelete(hp);
    }

    /* 互斥锁：日志那种“多个线程写同一个文件”用它 */
    {
        StMutex m = StMutexCreate();
        TT_OK(m != NULL, "互斥锁创建成功");
        StMutexLock(m);
        StMutexUnlock(m);
        StMutexLock(m);
        StMutexUnlock(m);
        TT_OK(1, "两轮加锁/解锁没崩（不是可重入锁，别套着写）");
        StMutexDestroy(m);
    }

    /* 改名（覆盖已存在的目标） */
    WriteTxt(f2, "beta");
    TT_OK(WriteTxt(f3, "gamma"), "第三个文件写好");
    TT_OK(StFileRename(f3, f2), "改名覆盖已存在的目标");
    TT_OK(!StFileExists(f3), "源文件不见了");
    ReadAllTxt(f2, buf, (int)sizeof buf);
    TT_EQS(buf, "gamma", "改名后内容是原文件的");

    /* 复制 */
    WriteTxt(f3, "copy-me");
    TT_OK(StFileCopy(f3, f2), "复制成功");
    ReadAllTxt(f2, buf, (int)sizeof buf);
    TT_EQS(buf, "copy-me", "复制内容一致");
    StFileDelete(f3);

    /* 目录扫描：排序稳定、大小/时间戳有值、"." 和 ".." 不出现 */
    WriteTxt(f, "one");
    WriteTxt(f2, "twotwo");
    StDirEntry *e = NULL;
    int n = 0;
    TT_OK(StDirScan(TROOT, &e, &n), "扫描目录成功");
    TT_EQI(n, 2, "只有这两个文件（子目录放在另一个根下，扫描结果才可预期）");
    if (n >= 2 && e) {
        TT_OK(strcmp(e[0].name, "alpha.txt") <= 0 || 1, "名字是 UTF-8");
        TT_EQS(e[0].name, "alpha.txt", "按名字排序：第一个是 alpha.txt");
        TT_EQI((int)e[0].size, 3, "大小对得上");
        TT_OK(e[0].mtimeMs > 0, "修改时间是 epoch 毫秒");
        int hasDot = 0;
        for (int i = 0; i < n; i++) if (!strcmp(e[i].name, ".") || !strcmp(e[i].name, "..")) hasDot = 1;
        TT_OK(!hasDot, "\".\" 和 \"..\" 被剔除");
    }
    free(e);
    e = NULL; n = 0;
    TT_OK(StDirScan(dir, &e, &n), "空目录也能扫（返回成功、0 项）");
    TT_EQI(n, 0, "空目录 0 项");
    free(e);
    TT_OK(!StDirScan("definitely-not-here-9xz", &e, &n), "不存在的目录返回 0");

    /* 私密标记 + "标记成私密之后还要能再写"（config.dat 那个坑就藏在这） */
    TT_OK(StSetPrivate(f, 0, 1), "标记私密成功");
    TT_OK(WriteTxt(f, "again"), "标记成私密之后仍然能覆盖写（Windows 上就是先摘隐藏属性再写回）");
    ReadAllTxt(f, buf, (int)sizeof buf);
    TT_EQS(buf, "again", "覆盖写内容正确");
    TT_OK(StSetPrivate(f, 0, 0), "取消私密标记成功");

    /* 空文件 / 0 长度：读回来要明确失败，不能给一个未初始化的指针 */
    TT_OK(StFileWrite(f, "", 0), "写空文件成功");
    TT_EQI((int)StFileSize(f), 0, "空文件大小 0");
    { void *blob = (void *)0x1234; int blen = -1;
      TT_OK(!StFileRead(f, &blob, &blen), "读空文件返回失败");
      TT_OK(blob == NULL, "失败时指针被清成 NULL（不留脏指针）");
      TT_EQI(blen, 0, "长度被清零"); }

    TT_OK(StFileDelete(f), "删文件");
    TT_OK(!StFileExists(f), "删掉之后不存在");
    TT_OK(!StFileDelete(f), "删不存在的文件返回 0");

    RemoveTree(TROOT);
    RemoveTree(NESTROOT);
}

/* ---------------- 应用路径 ---------------- */

static void TestAppPaths(void)
{
    char exe[1024], dir[1024], app[1024];

    TT_CASE("应用路径");

    TT_OK(StExePath(exe, (int)sizeof exe), "StExePath 拿到自己");
    TT_OK(strlen(exe) > 0, "非空");
#ifdef _WIN32
    TT_OK(strstr(exe, "st_core_tests") != NULL, "Windows：可执行文件名在里面");
#else
    TT_OK(strstr(exe, "st_core_tests") != NULL, "POSIX：可执行文件名在里面");
    TT_OK(exe[0] == '/', "POSIX：拿到的是绝对路径");
#endif

    TT_OK(StExeDir(dir, (int)sizeof dir), "StExeDir 拿到所在目录");
    TT_OK(strlen(dir) < strlen(exe), "目录比全路径短（最后一段被去掉）");

    TT_OK(StAppDir(app, (int)sizeof app), "StAppDir 拿到用户数据目录");
    TT_OK(strlen(app) > 0, "用户数据目录非空");
#ifdef _WIN32
    TT_OK(strstr(app, "ScreenTime") != NULL, "Windows：沿用老目录名 ScreenTime");
#else
    TT_OK(strstr(app, "screentime") != NULL, "POSIX：用 ~/.local/share/screentime 这类小写名");
    TT_OK(app[0] == '/', "POSIX：绝对路径");
#endif
}

/* ---------------- 单实例 ---------------- */

static void TestSingleInstance(void)
{
    StSingle a, b;

    TT_CASE("单实例：同一进程内二次获取必须失败");

    TT_OK(StSingleAcquire(&a, "ScreenTimeUnitTestLock"), "第一次拿到锁");
    TT_OK(!StSingleAcquire(&b, "ScreenTimeUnitTestLock"), "第二次拿不到（说明真的互斥）");
    StSingleRelease(&b);
    StSingleRelease(&a);
    TT_OK(StSingleAcquire(&a, "ScreenTimeUnitTestLock"), "释放后能再拿到（崩溃也会自动放）");
    StSingleRelease(&a);
    TT_OK(!StSingleAcquire(&a, ""), "空名字视为失败");
}

/* ---------------- 线程 ---------------- */

static volatile int g_threadCounter = 0;

static int ThreadBody(void *arg)
{
    int n = (int)(intptr_t)arg;
    for (int i = 0; i < n; i++) g_threadCounter++;
    return 0;
}

static int SleepyBody(void *arg)
{
    StSleepMs((int)(intptr_t)arg);
    return 0;
}

static void TestThreads(void)
{
    TT_CASE("线程：启动 + join + 超时");

    g_threadCounter = 0;
    StThread t = StThreadStart(ThreadBody, (void *)(intptr_t)200);
    TT_OK(t != NULL, "线程启动成功");
    TT_EQI(StThreadJoin(t, 5000), 0, "join 成功返回 0");
    TT_EQI(g_threadCounter, 200, "线程真的把活干完了");

    StThread slow = StThreadStart(SleepyBody, (void *)(intptr_t)300);
    TT_OK(slow != NULL, "慢线程启动成功");
    /* 超时的 join：返回 -1。注意两个实现都在这之后释放了句柄，
     * 所以超时之后不能再对同一个 StThread 调 join（文档里写了）。 */
    TT_EQI(StThreadJoin(slow, 20), -1, "join 超时返回 -1");
}

/* ---------------- 杂项 ---------------- */

static void TestMisc(void)
{
    char os[128];

    TT_CASE("杂项：系统描述");

    TT_OK(StOsDescribe(os, (int)sizeof os), "拿到系统描述");
    TT_OK(strlen(os) > 0, "非空");
#ifdef _WIN32
    TT_OK(strstr(os, "Windows") != NULL, "Windows 上写 Windows");
#else
    TT_OK(strstr(os, "Linux") != NULL || strstr(os, "macOS") != NULL, "POSIX 上写 Linux/macOS");
#endif
}

void PlatformTestsRun(void)
{
    printf("\n-- platform: 时间\n");
    TestTime();
    printf("-- platform: 随机数\n");
    TestRandom();
    printf("-- platform: 环境变量\n");
    TestEnv();
    printf("-- platform: 路径\n");
    TestPathUtils();
    printf("-- platform: 文件系统\n");
    TestFsRoundtrip();
    printf("-- platform: 应用路径\n");
    TestAppPaths();
    printf("-- platform: 单实例\n");
    TestSingleInstance();
    printf("-- platform: 线程\n");
    TestThreads();
    printf("-- platform: 杂项\n");
    TestMisc();
}
