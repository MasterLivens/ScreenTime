/* 产品路径的端到端测试（P3b）：真的调用 ModelsFetch()/VisionAnalyze()，
 * 对面是 tools/fakeapi.py。测的是"配置里的地址 + key -> 请求 -> 界面拿到的列表"
 * 这一整条，不只是为了传输层。
 *
 *   st_models_fetch_test <port> [chunked]
 *
 * 只在 Windows 上编（Config 是 WCHAR，产品代码也是），CI 的 app job 跑。 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdlib.h>

#include "config.h"
#include "models.h"
#include "vision.h"

static int g_fail = 0;

/* 控制台可能是 GBK，WCHAR 直接 wprintf 会变问号；转 UTF-8 打出去，CI 日志才读得懂 */
static void PutW(const WCHAR *w)
{
    char u8[1024];
    u8[0] = 0;
    if (w && w[0]) {
        WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, (int)sizeof u8 - 1, NULL, NULL);
        u8[sizeof u8 - 1] = 0;
    }
    printf("%s", u8);
}

#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) { printf("  [FAIL] %s\n", (msg)); g_fail++; }         \
        else { printf("  [ ok ] %s\n", (msg)); }                           \
    } while (0)

int main(int argc, char **argv)
{
    Config cfg;
    WCHAR ids[16][128];
    WCHAR why[256];
    int port, n = 0, rc = 0;

    SetConsoleOutputCP(65001);        /* 否则 UTF-8 输出在 GBK 控制台上是问号 */
    if (argc < 2) { fprintf(stderr, "用法：st_models_fetch_test <port> [chunked]\n"); return 2; }
    port = atoi(argv[1]);
    memset(&cfg, 0, sizeof cfg);
    _snwprintf(cfg.api_url, sizeof cfg.api_url / sizeof(WCHAR), L"http://127.0.0.1:%d/v1", port);
    wcsncpy(cfg.api_key, L"sk-test", sizeof cfg.api_key / sizeof(WCHAR) - 1);

    printf("== ModelsFetch -> http://127.0.0.1:%d/v1 ==\n", port);
    if (!ModelsFetch(&cfg, ids, 16, &n, why, 256)) {
        printf("  [FAIL] ModelsFetch 失败："); PutW(why); printf("\n");
        return 1;
    }
    CHECK(n == 3, "拿到 3 个模型 id");
    if (n >= 1) CHECK(wcscmp(ids[0], L"alpha-vl") == 0, "第一个是 alpha-vl");
    if (n >= 2) CHECK(wcscmp(ids[1], L"beta-mini") == 0, "第二个是 beta-mini");
    if (n >= 3) CHECK(wcscmp(ids[2], L"\u4e2d\u6587\u6a21\u578b\u540d") == 0, "第三个是中文模型名（UTF-8 没坏）");

    /* 401：要给人话（界面直接显示这个字符串） */
    printf("== ModelsFetch -> /v1/boom（401）==\n");
    _snwprintf(cfg.api_url, sizeof cfg.api_url / sizeof(WCHAR), L"http://127.0.0.1:%d/v1/boom", port);
    n = -1;
    why[0] = 0;
    {
        int ok = ModelsFetch(&cfg, ids, 16, &n, why, 256);
        CHECK(ok == 0, "401 必须失败");
        CHECK(n == 0, "失败时不返回半个列表");
        CHECK(why[0] != 0, "失败要有人话说明");
        printf("         （说："); PutW(why); printf("）\n");
        CHECK(wcsstr(why, L"HTTP 401") != NULL, "说明里带状态码");
    }
    /* 地址不对：不能崩，也不能把连接错误说成"没有列表" */
    printf("== ModelsFetch -> 端口没人听 ==\n");
    _snwprintf(cfg.api_url, sizeof cfg.api_url / sizeof(WCHAR), L"http://127.0.0.1:1/v1");
    why[0] = 0;
    {
        int ok = ModelsFetch(&cfg, ids, 16, &n, why, 256);
        CHECK(ok == 0, "连不上必须失败");
        CHECK(why[0] != 0, "连不上也要有人话");
        CHECK(wcsstr(why, L"列表") == NULL, "连不上不能说成\"没有模型列表\"（会误导用户）");
        wprintf(L"         （说：%s）\n", why);
    }
    /* VisionAnalyze：真截图 -> POST /v1/chat/completions -> 抠 choices[0].message.content。
       vision.c 整个换掉了传输，所以这条必须覆盖到（P3b）。图不能依赖 test/preview 下的截图：
       那些是本地截的截图、没进 git，CI 上没有，于是自带一张 1x1 PNG（测的是 POST + 抠文本，
       不是像素）。要换真图就设 ST_TEST_PNG。 */
    {
        VisionResult vr;
        WCHAR wp[512];
        const char *pngPath = getenv("ST_TEST_PNG");
        if (!pngPath || !*pngPath) {
            static const unsigned char kPng[] = { 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0xfc, 0xcf, 0xc0, 0xf0, 0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0xab, 0xce, 0x36, 0x89, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };
            FILE *f = fopen("st_probe.png", "wb");
            if (f) { fwrite(kPng, 1, sizeof kPng, f); fclose(f); pngPath = "st_probe.png"; }
        }
        _snwprintf(cfg.api_url, sizeof cfg.api_url / sizeof(WCHAR), L"http://127.0.0.1:%d/v1", port);
        wcsncpy(cfg.model, L"glm-4v-flash", sizeof cfg.model / sizeof(WCHAR) - 1);
        MultiByteToWideChar(CP_UTF8, 0, pngPath, -1, wp, 512);
        memset(&vr, 0, sizeof vr);
        printf("== VisionAnalyze -> %s ==\n", pngPath);
        CHECK(VisionAnalyze(&cfg, wp, &vr) == 1, "VisionAnalyze 成功");
        CHECK(vr.status == 200, "HTTP 200");
        if (vr.answer[0]) { printf("         （答："); PutW(vr.answer); printf("）\n"); }
        CHECK(wcsstr(vr.answer, L"画面里有人在看屏幕") != NULL, "抠出 content 里的文本");
    }
    if (g_fail) { printf("失败 %d 项\n", g_fail); return 1; }
    printf("全过\n");
    (void)rc;
    return 0;
}
