/* =====================================================================
 * 集成测试：配置真的能存下去、读回来（走 config.c 的真实代码路径）
 *
 * 和 blob_test.c 的区别：那个测"我们自己的可移植容器实现"，
 * 这个测"产品真正用的那条路"——ConfigSave / ConfigLoad / CryptSeal /
 * CryptOpen / PwVerify 串起来，检查换掉 CNG 之后字段一个不少、
 * 家长口令照样对得上。
 *
 * 跑法：test/run_cfg_roundtrip.ps1
 * ===================================================================== */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <strsafe.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "crypt.h"
#include "passwd.h"

static int g_fails = 0;

static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok) g_fails++;
}

static int FindBytes(const unsigned char *hay, int hayLen, const char *needle, int needleLen)
{
    if (needleLen <= 0 || hayLen < needleLen) return 0;
    for (int i = 0; i + needleLen <= hayLen; i++)
        if (memcmp(hay + i, needle, (size_t)needleLen) == 0) return 1;
    return 0;
}

static unsigned char *ReadAll(const WCHAR *path, int *len)
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    *len = (int)got;
    return buf;
}

/* 写文件，失败重试：Windows Defender 之类的实时扫描会短暂占住刚写的文件，
 * 这时候 _wfopen("wb") 会返回 ERROR_ACCESS_DENIED（踩过这个坑）。 */
static int WriteBytes(const WCHAR *path, const unsigned char *b, int len)
{
    /* 产品写 config.dat 时带 FILE_ATTRIBUTE_HIDDEN（WriteAllHidden）。
     * CRT 的 fopen("wb") 打不开隐藏文件，会返回 EACCES —— 看着就像"文件被占用"。 */
    SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
    for (int attempt = 0; attempt < 10; attempt++) {
        FILE *f = _wfopen(path, L"wb");
        if (f) {
            size_t w = fwrite(b, 1, (size_t)len, f);
            fclose(f);
            if ((int)w == len) return 1;
        }
        Sleep(100);
    }
    return 0;
}

static int AllFieldsEqual(const Config *a, const Config *b)
{
    return a->session_minutes == b->session_minutes
        && a->break_minutes == b->break_minutes
        && a->pw_iterations == b->pw_iterations
        && a->screenshot_enabled == b->screenshot_enabled
        && a->screenshot_interval == b->screenshot_interval
        && a->tls_insecure == b->tls_insecure
        && a->vision_enabled == b->vision_enabled
        && a->idle_pause == b->idle_pause
        && a->idle_seconds == b->idle_seconds
        && a->idle_reset == b->idle_reset
        && a->video_detect == b->video_detect
        && a->video_quiet_seconds == b->video_quiet_seconds
        && a->penalty == b->penalty
        && a->warn_minutes == b->warn_minutes
        && a->save_screenshots == b->save_screenshots
        && a->max_image_width == b->max_image_width
        && a->wrong_penalty_seconds == b->wrong_penalty_seconds
        && a->block_hotkeys == b->block_hotkeys
        && a->keep_days == b->keep_days
        && a->screenshots_max_mb == b->screenshots_max_mb
        && a->start_hidden == b->start_hidden
        && a->show_tray_icon == b->show_tray_icon
        && wcscmp(a->api_url, b->api_url) == 0
        && wcscmp(a->model, b->model) == 0
        && wcscmp(a->api_key, b->api_key) == 0
        && wcscmp(a->proxy, b->proxy) == 0
        && wcscmp(a->pw_hash, b->pw_hash) == 0
        && wcscmp(a->pw_salt, b->pw_salt) == 0;
}

int main(void)
{
    const WCHAR *path = L"out/integration/roundtrip_config.dat";
    printf("cfg_roundtrip —— 配置存/取（走 config.c 的真路径，不是自己复制一遍格式）\n");
    DeleteFileW(path);

    /* ---- 1) 存：把每个字段都设成和默认值不同的数，防着"漏存某一项" ---- */
    Config a;
    ConfigDefaults(&a);
    a.session_minutes = 37;      a.break_minutes = 7;
    a.screenshot_enabled = 0;    a.screenshot_interval = 15;
    StringCchCopyW(a.api_url, 256, L"https://api.example.com/v1");
    StringCchCopyW(a.model, 128, L"some-vision-model");
    StringCchCopyW(a.api_key, 128, L"sk-ABCDEFGHIJKLMNOP0123456789");
    StringCchCopyW(a.proxy, 128, L"127.0.0.1:7890");
    a.tls_insecure = 1;
    a.vision_enabled = 1;
    a.idle_pause = 0;            a.idle_seconds = 123;    a.idle_reset = 0;
    a.video_detect = 2;          a.video_quiet_seconds = 11;
    a.penalty = 0;               a.warn_minutes = 2;
    a.save_screenshots = 0;      a.max_image_width = 640;
    a.wrong_penalty_seconds = 45; a.block_hotkeys = 0;
    a.keep_days = 3;             a.screenshots_max_mb = 250;
    a.start_hidden = 0;          a.show_tray_icon = 0;
    StringCchCopyW(a.password, 64, L"8765");   /* 自定义家长口令 */

    /* ConfigSave 不会自己生成口令哈希 —— 那是 ConfigFinalizePassword 干的活
     * （它内部会再 ConfigSave 一次）。这里照产品流程走。 */
    Check(ConfigFinalizePassword(&a, path) == 1, "生成口令哈希并加密保存");

    /* 产品一直在 config.dat 上打隐藏属性；文件 IO 迁到平台层之后这个语义必须还在
       （Linux 上没有隐藏位，那边 StFileHiddenSet 是空操作，所以只在 Windows 断言）。 */
    {
        DWORD at = GetFileAttributesW(path);
        Check(at != INVALID_FILE_ATTRIBUTES, "文件在盘上");
        Check((at & FILE_ATTRIBUTE_HIDDEN) != 0, "config.dat 仍然是隐藏属性");
    }

    int fileLen = 0;
    unsigned char *file = ReadAll(path, &fileLen);
    Check(file != NULL && fileLen > 0, "文件写出来了");
    if (file) {
        Check(CryptIsSealed(file, fileLen), "盘上内容是密封的（STCF 头）");
        Check(CryptIsSealed(file, fileLen) && memcmp(file, "STCF", 4) == 0, "magic 是 STCF");
        Check(!FindBytes(file, fileLen, "8765", 4), "文件里找不到明文口令");
        Check(!FindBytes(file, fileLen, "session_minutes", 15), "字段名也是密文（没泄漏结构）");
    }

    /* ---- 2) 读回来：每个字段都得一模一样 ---- */
    Config b;
    ConfigDefaults(&b);
    Check(ConfigLoad(&b, path) == 1, "ConfigLoad 认得这个文件（返回 1）");
    Check(AllFieldsEqual(&a, &b), "所有字段往返一致（漏存某一项这里就会红）");
    Check(b.pw_hash[0] && b.pw_salt[0] && b.pw_iterations > 0, "哈希、盐、迭代次数都在");

    /* ---- 3) 口令：换实现后 PBKDF2 参数必须完全一致，否则用户口令就废了 ---- */
    Check(PwVerify(L"8765", b.pw_hash, b.pw_salt, b.pw_iterations, NULL),
          "自定义口令仍能通过（PBKDF2 参数一致才行）");
    Check(!PwVerify(L"1234", b.pw_hash, b.pw_salt, b.pw_iterations, NULL), "错口令被拒");
    Check(PwVerify(L"8765", b.pw_hash, b.pw_salt, b.pw_iterations, NULL) &&
          !PwVerify(L"8766", b.pw_hash, b.pw_salt, b.pw_iterations, NULL), "口令差一个字符就过不了");

    int blobLen = 0;
    unsigned char *blob = ReadAll(path, &blobLen);
    Check(blob != NULL && blobLen >= 60, "把文件当容器读进内存");

    /* ---- 4) 坏文件不能吐垃圾配置 ---- */
    if (blob && blobLen >= 60 && blobLen <= 4096) {
        unsigned char tampered[4096], tampered2[4096];

        /* 4a) 改盐的一个 bit -> 派生出的密钥变了 -> 内存里就必须判为解不开。
         *     注：可移植实现按 PKCS#7 严格校验；旧的 CNG 路径对坏填充宽松
         *     （实测会把这种 blob "解"成乱码丢给上层）。只影响已经坏掉的文件，
         *     合法文件两边行为一致（见 test/run_cfgcompat.ps1）。 */
        memcpy(tampered, blob, (size_t)blobLen);
        tampered[12] ^= 0x01;                       /* 盐的第一个字节 */
        unsigned char *pp = NULL; int pl = 0;
        Check(CryptOpen(tampered, blobLen, &pp, &pl) == 0,
              "盐被改过一个 bit -> 解不开（不吐垃圾配置）");
        if (pp) free(pp);

        /* 4b) CBC 没有 MAC：只改最后一下密文字节，可能明文尾巴 16 字节变乱码而填充仍合法。
         *     这一项只报告、不做硬断言（要真正的完整性得给容器加 MAC，见移植计划待办）。 */
        memcpy(tampered2, blob, (size_t)blobLen);
        tampered2[blobLen - 1] ^= 0x40;
        pp = NULL; pl = 0;
        int r = CryptOpen(tampered2, blobLen, &pp, &pl);
        printf("  [info] 只改最后一下密文字节 -> CryptOpen=%d（CBC 无 MAC，两种结果都算对）\n", r);
        if (pp) free(pp);

        /* 4c) 走一遍真实读取路径（用改盐那份，必定解不开）：
         *     ConfigLoad 返回 0，并且 c 是干净的默认值，不是半套配置。 */
        if (WriteBytes(path, tampered, blobLen)) {
            Config c;
            ConfigDefaults(&c);
            int src = ConfigLoad(&c, path);
            Check(src == 0, "坏文件走真实读取路径 -> ConfigLoad 返回 0");
            Check(c.session_minutes == 45 && c.break_minutes == 15 && !c.pw_hash[0],
                  "解不开时用的是默认值，没混进半套配置");
        } else {
            printf("  [skip] 坏文件写不进去（多半被杀软占用），本轮没测这一项\n");
        }
    }

    /* ---- 5) 老版明文配置：识别为"需要迁移"，字段还得读出来 ---- */
    {
        const WCHAR *plainPath = L"out/integration/roundtrip_config.plain";
        static const char txt[] =
            "session_minutes = 25\nbreak_minutes = 6\nscreenshot_enabled = 0\n"
            "screenshot_interval = 20\napi_url = http://127.0.0.1:8000/v1\n"
            "model = abc\nidle_seconds = 300\nkeep_days = 9\n";
        FILE *pf = _wfopen(plainPath, L"wb");
        if (pf) { fwrite(txt, 1, sizeof(txt) - 1, pf); fclose(pf); }

        Config d;
        ConfigDefaults(&d);
        int src = ConfigLoad(&d, plainPath);
        Check(src == 2, "明文配置识别为\"需要迁移\"（返回 2）");
        Check(src == 2 && d.session_minutes == 25 && d.break_minutes == 6 &&
              d.screenshot_enabled == 0 && d.screenshot_interval == 20 &&
              d.idle_seconds == 300 && d.keep_days == 9 &&
              wcscmp(d.api_url, L"http://127.0.0.1:8000/v1") == 0 &&
              wcscmp(d.model, L"abc") == 0,
              "明文里的字段能读出来");
        DeleteFileW(plainPath);
    }

    DeleteFileW(path);
    free(file);
    if (blob) free(blob);

    printf("=================================\n");
    printf("cfg_roundtrip: %s\n", g_fails ? "有失败" : "全部通过");
    printf("=================================\n");
    return g_fails ? 1 : 0;
}
