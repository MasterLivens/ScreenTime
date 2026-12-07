#include "logger.h"
#include "util.h"
#include "platform/platform.h"
#include <strsafe.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 日志目录存成 UTF-8：文件读写全走 src/platform（Linux/macOS 上是同一条路）。
 * 消息本身还是 WCHAR，因为界面那边传进来的就是 WCHAR，格式化用 StringCchPrintfW 最省事；
 * 落盘前才转成 UTF-8 字节。 */
static char    g_logDir[1024];
static StMutex g_lock = NULL;
static int     g_inited = 0;

void LogInit(const WCHAR *logDir)
{
    char dirU8[1024];

    if (!logDir) return;
    if (!WToUtf8(logDir, dirU8, (int)sizeof(dirU8))) return;
    if (!StDirEnsure(dirU8)) return;

    StringCchCopyA(g_logDir, sizeof(g_logDir), dirU8);
    if (g_lock == NULL) g_lock = StMutexCreate();
    g_inited = 1;
}

void LogClose(void)
{
    if (!g_inited) return;
    g_inited = 0;
    if (g_lock) { StMutexDestroy(g_lock); g_lock = NULL; }
}

static void AppendTo(const char *name, const char *utf8, int len)
{
    char path[1200];

    if (len <= 0) return;
    if (!StPathJoin(g_logDir, name, path, (int)sizeof(path))) return;
    StFileAppend(path, utf8, len);
}

/* 一条日志同时写两份：activity.log 给人看，activity.jsonl 给工具解析。
 * 两份要成对出现，所以整条日志在同一把锁里写完。 */
void LogEventW(const WCHAR *fmt, ...)
{
    WCHAR msg[1024];
    WCHAR stamp[64];
    WCHAR line[1200];
    char u8[3600];
    char stampA[192];
    char esc[3600];
    char json[4200];
    va_list ap;

    if (!g_inited) return;

    va_start(ap, fmt);
    StringCchVPrintfW(msg, 1024, fmt, ap);
    va_end(ap);

    NowStampW(stamp, 64);
    StringCchPrintfW(line, 1200, L"[%s] %s\r\n", stamp, msg);
    WToUtf8(line, u8, (int)sizeof(u8));
    WToUtf8(stamp, stampA, (int)sizeof(stampA));

    StMutexLock(g_lock);
    AppendTo("activity.log", u8, (int)strlen(u8));

    JsonEscapeA(u8, esc, sizeof(esc));
    sprintf(json, "{\"time\":\"%s\",\"event\":\"log\",\"text\":\"%s\"}\n", stampA, esc);
    AppendTo("activity.jsonl", json, (int)strlen(json));
    StMutexUnlock(g_lock);
}

void LogVisionW(const WCHAR *file, const WCHAR *answer, LONGLONG ms, int ok)
{
    WCHAR stamp[64];
    WCHAR line[1400];
    char u8[4000];
    char stampA[192];
    char fileU8[2000], ansU8[4000];
    char escFile[2000], escAns[4000];
    char json[7000];

    if (!g_inited) return;

    NowStampW(stamp, 64);
    StringCchPrintfW(line, 1400, L"[%s] 识别 %s -> %s (%lld ms)\r\n",
                     stamp, file ? file : L"?", answer && *answer ? answer : L"(无结果)", ms);
    WToUtf8(line, u8, (int)sizeof(u8));
    WToUtf8(stamp, stampA, (int)sizeof(stampA));
    WToUtf8(file ? file : L"", fileU8, (int)sizeof(fileU8));
    WToUtf8(answer ? answer : L"", ansU8, (int)sizeof(ansU8));

    StMutexLock(g_lock);
    AppendTo("activity.log", u8, (int)strlen(u8));

    JsonEscapeA(fileU8, escFile, sizeof(escFile));
    JsonEscapeA(ansU8, escAns, sizeof(escAns));
    sprintf(json, "{\"time\":\"%s\",\"event\":\"vision\",\"ok\":%d,\"ms\":%lld,\"file\":\"%s\",\"answer\":\"%s\"}\n",
            stampA, ok ? 1 : 0, ms, escFile, escAns);
    AppendTo("activity.jsonl", json, (int)strlen(json));
    StMutexUnlock(g_lock);
}
