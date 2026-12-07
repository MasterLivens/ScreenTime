/* ============================================================================
 *  出网的小工具 —— 见 netutil.h
 * ========================================================================== */
#include <windows.h>
#include <strsafe.h>
#include <stdio.h>
#include <stdlib.h>

#include "netutil.h"
#include "util.h"
#include "platform/platform.h"

/* 接口地址一般是 ASCII，但中文文件名/中文模型名走 UTF-8 才不带问号 */
int ApiUrlUtf8(const Config *cfg, const WCHAR *suffix, char *out, int cap,
               WCHAR *why, size_t whyCap)
{
    WCHAR w[900];
    size_t n;

    if (out && cap > 0) out[0] = 0;
    if (why && whyCap > 0) why[0] = 0;
    if (!cfg || !cfg->api_url[0]) {
        if (why) StringCchCopyW(why, whyCap, L"没填接口地址");
        return 0;
    }
    n = wcslen(cfg->api_url);
    if (n + 64 >= sizeof w) {
        if (why) StringCchCopyW(why, whyCap, L"接口地址太长");
        return 0;
    }
    StringCchCopyW(w, sizeof w, cfg->api_url);
    /* 尾部斜杠去掉：填 .../v1 和 .../v1/ 应该等价，别拼出 //models */
    while (n > 0 && w[n - 1] == L'/') w[--n] = 0;
    if (suffix && *suffix) StringCchCatW(w, sizeof w, suffix);
    if (!WToUtf8(w, out, cap)) {
        if (why) StringCchCopyW(why, whyCap, L"接口地址里有转不成 UTF-8 的字符");
        return 0;
    }
    return 1;
}

int ApiBearerUtf8(const Config *cfg, char *out, int cap)
{
    WCHAR w[400];
    if (out && cap > 0) out[0] = 0;
    if (!cfg || !cfg->api_key[0]) return 0;
    if (wcslen(cfg->api_key) + 16 >= sizeof w) return 0;
    StringCchCopyW(w, sizeof w, L"Bearer ");
    StringCchCatW(w, sizeof w, cfg->api_key);
    return WToUtf8(w, out, cap);
}

int CaBundleUtf8(char *outUtf8, int cap)
{
    WCHAR dirW[512];
    char dir[1024];
    static const char *cands[4] = { "", "../", "resources/ca/", "../resources/ca/" };
    int i;
    char env[1024];

    if (outUtf8 && cap > 0) outUtf8[0] = 0;

    /* 1) 显式指定（换证书、内网私有 CA、测试都靠它） */
    if (StEnvStr("ST_CA_FILE", env, (int)sizeof env) && StFileExists(env)) {
        strncpy(outUtf8, env, (size_t)(cap - 1));
        outUtf8[cap - 1] = 0;
        return 1;
    }

    /* 2) exe 旁边 / 上一级（gl\ 和 soft\ 两个后端目录都在安装目录下面一层）
       3) 再试 resources\ca\，安装包想把资源放子目录时能用上 */
    ExeDirW(dirW, sizeof dirW / sizeof(WCHAR));
    if (!WToUtf8(dirW, dir, (int)sizeof dir)) return 0;
    for (i = 0; i < 4; i++) {
        char p[1200];
        snprintf(p, sizeof p, "%s/%scacert.pem", dir, cands[i]);
        if (StFileExists(p)) {
            strncpy(outUtf8, p, (size_t)(cap - 1));
            outUtf8[cap - 1] = 0;
            return 1;
        }
    }
    return 0;
}

int HttpOptFromConfig(const Config *cfg, StHttpCfg *c, int timeoutMs, int maxRespBytes,
                      WCHAR *why, size_t whyCap)
{
    char url[1024];

    if (why && whyCap > 0) why[0] = 0;
    if (!cfg || !c) return 0;
    memset(c, 0, sizeof *c);
    StHttpOptDefault(&c->opt);
    c->opt.timeoutMs = timeoutMs;
    c->opt.maxRespBytes = maxRespBytes;
    c->opt.verifyPeer = cfg->tls_insecure ? 0 : 1;

    if (cfg->proxy[0]) {
        if (!WToUtf8(cfg->proxy, c->proxy, (int)sizeof c->proxy)) {
            if (why) StringCchCopyW(why, whyCap, L"代理地址转 UTF-8 失败");
            return 0;
        }
        c->opt.proxyUtf8 = c->proxy;
    }

    if (!cfg->api_url[0]) return 1;                     /* 没填地址：让调用方去报 */
    if (ApiUrlUtf8(cfg, NULL, url, (int)sizeof url, why, whyCap)) {
        int isHttps = (strncmp(url, "https://", 8) == 0);
        if (isHttps && c->opt.verifyPeer) {
            if (!CaBundleUtf8(c->ca, (int)sizeof c->ca)) {
                /* 这里绝不能退化成"不校验"：那等于把证书校验悄悄关掉，
                   而它只在"装了但不带 cacert.pem"的这种机器上出问题，最难查。 */
                if (why) StringCchCopyW(why, whyCap,
                    L"缺证书列表 cacert.pem（放在 ScreenTime.exe 同目录）；"
                    L"或在配置里打开\u201c跳过证书校验\u201d（只建议内网自签）");
                return 0;
            }
            c->opt.caFileUtf8 = c->ca;
        }
    } else if (why && whyCap > 0) {
        /* ApiUrlUtf8 已经写了原因 */
    }
    return 1;
}

void WhyUtf8ToW(const char *u8, WCHAR *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!u8 || !*u8) return;
    Utf8ToW(u8, out, (int)cap);
}
