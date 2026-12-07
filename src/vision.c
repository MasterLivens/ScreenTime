#include "vision.h"
#include "netutil.h"
#include "core/http.h"
#include "util.h"
#include <strsafe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "platform/platform.h"

/* ---------------- URL 解析 ---------------- */
static const char *FindKey(const char *j, const char *key)
{
    if (!j) return NULL;
    char pat[64];
    sprintf(pat, "\"%s\"", key);
    const char *p = j;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + strlen(pat);
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q == ':') return q + 1;
        p = q;
    }
    return NULL;
}

static void Utf8Put(char *out, size_t cap, size_t *o, unsigned int cp)
{
    if (cp < 0x80) {
        if (*o + 1 < cap) out[(*o)++] = (char)cp;
    } else if (cp < 0x800) {
        if (*o + 2 < cap) {
            out[(*o)++] = (char)(0xC0 | (cp >> 6));
            out[(*o)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (cp < 0x10000) {
        if (*o + 3 < cap) {
            out[(*o)++] = (char)(0xE0 | (cp >> 12));
            out[(*o)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[(*o)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (*o + 4 < cap) {
        out[(*o)++] = (char)(0xF0 | (cp >> 18));
        out[(*o)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[(*o)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*o)++] = (char)(0x80 | (cp & 0x3F));
    }
}

static int Hex4(const char *s, unsigned int *v)
{
    unsigned int r = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        r <<= 4;
        if (c >= '0' && c <= '9') r |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') r |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') r |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *v = r;
    return 1;
}

static int ExtractJsonString(const char *start, char *out, size_t cap)
{
    if (!start || cap < 2) return 0;
    while (*start && isspace((unsigned char)*start)) start++;

    if (*start == '[') {                       /* content 为数组时取其中的 text */
        const char *t = FindKey(start, "text");
        if (!t) return 0;
        start = t;
        while (*start && isspace((unsigned char)*start)) start++;
    }
    if (*start != '"') return 0;
    start++;

    size_t o = 0;
    while (*start && *start != '"') {
        if (*start == '\\') {
            start++;
            switch (*start) {
            case 'n': if (o + 1 < cap) out[o++] = '\n'; break;
            case 'r': if (o + 1 < cap) out[o++] = '\r'; break;
            case 't': if (o + 1 < cap) out[o++] = '\t'; break;
            case 'u': {
                unsigned int cp = 0;
                if (Hex4(start + 1, &cp)) {
                    start += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && start[1] == '\\' && start[2] == 'u') {
                        unsigned int lo = 0;
                        if (Hex4(start + 3, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            start += 6;
                        }
                    }
                    Utf8Put(out, cap, &o, cp);
                }
                break;
            }
            case 0: goto done;
            default: if (o + 1 < cap) out[o++] = *start; break;
            }
            start++;
        } else {
            unsigned char c = (unsigned char)*start++;
            if (o + 4 < cap) out[o++] = (char)c;
            else break;
        }
    }
done:
    out[o] = 0;
    return (int)o;
}

static int ExtractAnswer(const char *json, char *out, size_t cap)
{
    const char *ch = FindKey(json, "choices");
    const char *content = ch ? FindKey(ch, "content") : NULL;
    if (!content) content = FindKey(json, "content");
    if (!content) return 0;
    return ExtractJsonString(content, out, cap);
}

static int ExtractError(const char *json, char *out, size_t cap)
{
    const char *e = FindKey(json, "error");
    if (!e) return 0;
    const char *m = FindKey(e, "message");
    if (!m) return 0;
    return ExtractJsonString(m, out, cap);
}

/* ---------------- HTTP POST（P3b：走平台层传输，不再是 WinHTTP） ---------------- */
static int HttpPostJson(const Config *cfg, const char *body, char *resp, size_t respCap,
                        int *httpStatus, WCHAR *why, size_t whyCap)
{
    StHttpCfg hc;
    StHttpResponse rp;
    StHttpHeader h[3];
    int hn = 0, ok, rl = 0;
    char url[1024], bearer[512], why8[256] = "";
    const char *rb = NULL;

    if (why && whyCap > 0) why[0] = 0;
    if (resp && respCap > 0) resp[0] = 0;

    if (!ApiUrlUtf8(cfg, L"/chat/completions", url, (int)sizeof url, why, whyCap)) return 0;
    /* 视觉模型可能几十秒才回，给足总超时（连接之后开始算） */
    if (!HttpOptFromConfig(cfg, &hc, 180000, 4 * 1024 * 1024, why, whyCap)) return 0;

    h[hn].name = "Content-Type";
    h[hn].value = "application/json";
    hn++;
    h[hn].name = "Accept";
    h[hn].value = "application/json";
    hn++;
    if (cfg->api_key[0] && ApiBearerUtf8(cfg, bearer, (int)sizeof bearer)) {
        h[hn].name = "Authorization";
        h[hn].value = bearer;
        hn++;
    }

    if (!StHttpFetch(url, "POST", h, hn, body, (int)strlen(body), &hc.opt, &rp, why8, (int)sizeof why8)) {
        WhyUtf8ToW(why8[0] ? why8 : "请求失败", why, whyCap);
        StHttpResponseFree(&rp);
        return 0;
    }

    if (httpStatus) *httpStatus = rp.statusCode;
    StHttpResponseBody(&rp, &rb, &rl);
    if (resp && respCap > 0) (void)StHttpResponseBodyText(&rp, resp, (int)respCap);
    ok = (rp.statusCode >= 200 && rp.statusCode < 300);
    if (!ok && why && whyCap > 0) {
        char msg[160];
        if (why8[0]) snprintf(msg, sizeof msg, "%s", why8);
        else snprintf(msg, sizeof msg, "HTTP %d", rp.statusCode);
        WhyUtf8ToW(msg, why, whyCap);
    }
    StHttpResponseFree(&rp);
    return ok;
}

int VisionAnalyze(const Config *cfg, const WCHAR *pngPath, VisionResult *res)
{
    memset(res, 0, sizeof(*res));
    LONGLONG t0 = StNowMs();

    /* 读文件走平台层（读出来是原始字节，base64 不变）。
     * 路径在这里从 WCHAR 转回 UTF-8：界面/截图那边目前还是 WCHAR（P2c 会统一掉）。 */
    char pathU8[1024];
    void *pngRaw = NULL;
    int pngLen = 0;

    if (!WToUtf8(pngPath, pathU8, (int)sizeof pathU8) ||
        !StFileRead(pathU8, &pngRaw, &pngLen)) {
        StringCchCopyW(res->answer, 2048, L"读取截图失败");
        res->ms = StNowMs() - t0;
        return 0;
    }
    if (pngLen <= 0 || pngLen > 40 * 1024 * 1024) {
        free(pngRaw);
        StringCchCopyW(res->answer, 2048, L"截图文件过大或为空");
        res->ms = StNowMs() - t0;
        return 0;
    }

    char *b64 = Base64Encode((const unsigned char *)pngRaw, (size_t)pngLen);
    free(pngRaw);
    if (!b64) {
        StringCchCopyW(res->answer, 2048, L"base64 编码失败");
        res->ms = StNowMs() - t0;
        return 0;
    }

    WCHAR promptW[] = L"这是用户电脑屏幕的截图。请用简体中文回答，共三行：\n"
                      L"1) 正在做什么（一句话）\n"
                      L"2) 类别：工作/学习/娱乐/社交/浏览/休息/其他\n"
                      L"3) 专注程度：高/中/低\n"
                      L"只输出这三行，不要多余内容。";
    char promptA[1024];
    WToUtf8(promptW, promptA, (int)sizeof(promptA));
    char promptEsc[1400];
    JsonEscapeA(promptA, promptEsc, sizeof(promptEsc));

    WCHAR sysW[] = L"你是屏幕使用行为分析助手，回答简洁。";
    char sysA[512];
    WToUtf8(sysW, sysA, (int)sizeof(sysA));
    char sysEsc[700];
    JsonEscapeA(sysA, sysEsc, sizeof(sysEsc));

    char modelA[256];
    WToUtf8(cfg->model, modelA, (int)sizeof(modelA));

    size_t need = strlen(b64) + strlen(promptEsc) + strlen(sysEsc) + strlen(modelA) + 512;
    char *body = (char *)malloc(need);
    if (!body) { free(b64); return 0; }
    sprintf(body,
            "{\"model\":\"%s\",\"messages\":[{\"role\":\"system\",\"content\":\"%s\"},"
            "{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"%s\"},"
            "{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64,%s\"}}]}],"
            "\"temperature\":0.2,\"max_tokens\":400,\"stream\":false}",
            modelA, sysEsc, promptEsc, b64);
    free(b64);

    char *resp = (char *)malloc(256 * 1024);
    if (!resp) { free(body); return 0; }
    resp[0] = 0;

    int status = 0;
    WCHAR why[256];
    why[0] = 0;
    int ok = HttpPostJson(cfg, body, resp, 256 * 1024, &status, why, 256);
    free(body);

    res->status = status;
    res->ok = ok;

    char ansA[4000];
    ansA[0] = 0;
    if (ok) {
        if (ExtractAnswer(resp, ansA, sizeof(ansA)) <= 0)
            StringCchCopyA(ansA, sizeof(ansA), "(模型未返回文本)");
    } else {
        if (ExtractError(resp, ansA, sizeof(ansA)) <= 0) {
            if (status) sprintf(ansA, "HTTP %d", status);
        }
    }
    free(resp);

    Utf8ToW(ansA, res->answer, 2048);
    /* 没有 HTTP 状态、也没有服务器错误信息时，用前面的诊断（证书/端口/超时…） */
    if (!ok && ansA[0] == 0 && why[0] != 0) {
        StringCchCopyW(res->answer, 2048, why);
    }
    res->ms = StNowMs() - t0;
    return ok;
}
