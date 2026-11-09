/* ============================================================================
 *  模型列表拉取 + 常用接口预置
 *
 *  GET <api_url>/models（OpenAI 兼容），带 Authorization: Bearer <key>，
 *  从返回的 {"object":"list","data":[{"id":"..."},...]} 里抠出所有 "id"，
 *  抠法不依赖完整 JSON 解析（模型 id 都是普通短字符串，够用且省代码）。
 * ========================================================================== */

#include <windows.h>
#include <winhttp.h>
#include <strsafe.h>
#include <stdio.h>
#include "models.h"

#ifndef SECURITY_FLAG_IGNORE_WRONG_USAGE
#define SECURITY_FLAG_IGNORE_WRONG_USAGE 0x00000200
#endif

/* ---------------- 常用接口预置 ---------------- */

static const ApiPreset g_preset[] = {
    { L"OpenAI（需 key）",        L"https://api.openai.com/v1",                          L"gpt-4o-mini" },
    { L"DeepSeek（需 key）",      L"https://api.deepseek.com/v1",                        L"deepseek-chat" },
    { L"阿里百炼 兼容模式",        L"https://dashscope.aliyuncs.com/compatible-mode/v1",  L"qwen-vl-plus" },
    { L"硅基流动 SiliconFlow",    L"https://api.siliconflow.cn/v1",                      L"Qwen/Qwen2.5-VL-7B-Instruct" },
    { L"月之暗面 Kimi",           L"https://api.moonshot.cn/v1",                         L"moonshot-v1-8k" },
    { L"智谱 GLM",                L"https://open.bigmodel.cn/api/paas/v4",               L"glm-4v-flash" },
    { L"火山方舟（豆包）",         L"https://ark.cn-beijing.volces.com/api/v3",           L"" },
    { L"百度千帆",                L"https://qianfan.baidubce.com/v2",                    L"" },
    { L"OpenRouter",              L"https://openrouter.ai/api/v1",                       L"" },
    { L"Groq",                    L"https://api.groq.com/openai/v1",                     L"" },
    { L"Ollama（本机）",           L"http://127.0.0.1:11434/v1",                          L"qwen2.5vl" },
    { L"LM Studio（本机）",        L"http://127.0.0.1:1234/v1",                           L"" },
    { L"vLLM（本机 8000）",        L"http://127.0.0.1:8000/v1",                           L"" },
    { L"局域网/自建（示例）",       L"http://192.168.6.220:8177/v1",                       L"qwen3.8-flash-next-iq3_xxs" },
};

int ApiPresetCount(void) { return (int)(sizeof(g_preset) / sizeof(g_preset[0])); }

const ApiPreset *ApiPresetAt(int index) {
    if (index < 0 || index >= ApiPresetCount()) return NULL;
    return &g_preset[index];
}

/* ---------------- 错误解释（与 vision.c 对齐的精简版） ---------------- */

static void Describe(DWORD err, DWORD sec, WCHAR *out, int cap)
{
    const WCHAR *m = NULL;
    out[0] = 0;
    switch (err) {
    case ERROR_WINHTTP_SECURE_FAILURE:
        if (sec & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA) m = L"证书不受信任（自签请装根证书或设 tls_insecure=1）";
        else if (sec & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID) m = L"证书与主机名不匹配";
        else if (sec & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID) m = L"证书已过期或系统时间不对";
        else if (sec & WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR) m = L"TLS 握手失败";
        else m = L"HTTPS 安全校验失败";
        break;
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR: m = L"TLS 握手失败（端口可能不是 HTTPS）"; break;
    case ERROR_WINHTTP_SECURE_INVALID_CERT: m = L"证书无效"; break;
    case ERROR_WINHTTP_CLIENT_CERT_NO_PRIVATE_KEY: m = L"TLS 取不到客户端证书私钥（凭据异常）"; break;
    case ERROR_WINHTTP_CLIENT_CERT_NO_ACCESS_PRIVATE_KEY: m = L"无权访问客户端证书私钥"; break;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: m = L"域名解析失败"; break;
    case ERROR_WINHTTP_CANNOT_CONNECT: m = L"连接被拒绝（端口没开或地址不对）"; break;
    case ERROR_WINHTTP_TIMEOUT: m = L"连接超时"; break;
    case ERROR_WINHTTP_CONNECTION_ERROR: m = L"连接被中断（端口可能不是 HTTPS）"; break;
    case ERROR_WINHTTP_INVALID_URL: m = L"接口地址格式不对"; break;
    default: break;
    }
    if (m) StringCchCopyW(out, (size_t)cap, m);
    else if (err >= (DWORD)(WINHTTP_ERROR_BASE + 150) && err <= (DWORD)(WINHTTP_ERROR_BASE + 199))
        StringCchPrintfW(out, (size_t)cap, L"HTTPS/TLS 相关失败（WinHTTP %lu）", (unsigned long)err);
    else
        StringCchPrintfW(out, (size_t)cap, L"请求失败（WinHTTP %lu）", (unsigned long)err);
}

/* ---------------- URL 拆分（与 vision.c 同规则） ---------------- */

static int SplitUrl(const WCHAR *url, WCHAR *host, size_t hostN, INTERNET_PORT *port,
                    WCHAR *path, size_t pathN, BOOL *secure)
{
    const WCHAR *p = url, *slash, *colon, *q, *hEnd;
    size_t hlen;
    *secure = FALSE;
    *port = INTERNET_DEFAULT_HTTP_PORT;
    if (!_wcsnicmp(p, L"https://", 8)) { *secure = TRUE; *port = INTERNET_DEFAULT_HTTPS_PORT; p += 8; }
    else if (!_wcsnicmp(p, L"http://", 7)) { p += 7; }
    slash = wcschr(p, L'/');
    hEnd = slash ? slash : p + wcslen(p);
    colon = NULL;
    for (q = p; q < hEnd; q++) if (*q == L':') { colon = q; break; }
    if (colon) hEnd = colon;
    hlen = (size_t)(hEnd - p);
    if (hlen == 0 || hlen + 1 > hostN) return 0;
    memcpy(host, p, hlen * sizeof(WCHAR));
    host[hlen] = 0;
    if (colon) { int pv = _wtoi(colon + 1); if (pv > 0 && pv < 65536) *port = (INTERNET_PORT)pv; }
    StringCchCopyW(path, pathN, slash ? slash : L"/");
    return 1;
}

/* ---------------- 从 JSON 里抠模型 id ---------------- */

static int CollectIds(const char *json, WCHAR ids[][128], int maxIds)
{
    const char *p = json;
    int n = 0;

    /* 只在 "data" 之后找，避免把别的 id 字段算进来；找不到 data 就退化为全文找 */
    {
        const char *d = strstr(json, "\"data\"");
        if (d) p = d;
    }

    while (n < maxIds && (p = strstr(p, "\"id\"")) != NULL) {
        const char *v = p + 4;
        const char *e;
        int len = 0;

        while (*v == ' ' || *v == '\t') v++;
        if (*v != ':') { p += 4; continue; }
        v++;
        while (*v == ' ' || *v == '\t') v++;
        if (*v != '"') { p += 4; continue; }
        v++;
        e = v;
        while (*e && *e != '"' && len < 127) {
            if (*e == '\\') { e += 2; len++; continue; }
            if (len < 127) { ids[n][len] = (WCHAR)(unsigned char)*e; }
            len++;
            e++;
        }
        if (len > 0 && len < 128) {
            ids[n][len] = 0;
            n++;
        }
        p = (*e) ? e + 1 : e;
    }
    return n;
}

/* ---------------- 主函数 ---------------- */

int ModelsFetch(const Config *cfg, WCHAR ids[][128], int maxIds, int *count,
                WCHAR *why, int whyCap)
{
    WCHAR host[256], path[512], full[600];
    INTERNET_PORT port;
    BOOL secure = FALSE;
    HINTERNET s = NULL, c = NULL, r = NULL;
    DWORD status = 0, sz;
    char *body = NULL;
    size_t cap = 256 * 1024, got = 0;
    int ok = 0;

    if (count) *count = 0;
    if (why && whyCap > 0) why[0] = 0;

    if (!SplitUrl(cfg->api_url, host, 256, &port, path, 512, &secure)) {
        if (why) StringCchCopyW(why, (size_t)whyCap, L"接口地址格式不对");
        return 0;
    }
    StringCchCopyW(full, 600, path);
    if (full[wcslen(full) - 1] == L'/') full[wcslen(full) - 1] = 0;
    StringCchCatW(full, 600, L"/models");

    s = WinHttpOpen(L"ScreenTime-models/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { if (why) Describe(GetLastError(), 0, why, whyCap); return 0; }
    WinHttpSetTimeouts(s, 5000, 5000, 10000, 20000);

    c = WinHttpConnect(s, host, port, 0);
    if (!c) { if (why) Describe(GetLastError(), 0, why, whyCap); goto done; }

    r = WinHttpOpenRequest(c, L"GET", full, NULL, WINHTTP_NO_REFERER,
                           WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!r) { if (why) Describe(GetLastError(), 0, why, whyCap); goto done; }

    if (secure && cfg->tls_insecure) {
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                      SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_WRONG_USAGE;
        WinHttpSetOption(r, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
    }
    if (cfg->api_key[0]) {
        WCHAR auth[320];
        StringCchCopyW(auth, 320, L"Authorization: Bearer ");
        StringCchCatW(auth, 320, cfg->api_key);
        WinHttpAddRequestHeaders(r, auth, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    }
    WinHttpAddRequestHeaders(r, L"Accept: application/json", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);

    if (!WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, NULL, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL)) {
        DWORD err = GetLastError(), sec = 0, sl = sizeof(sec);
        WinHttpQueryOption(r, WINHTTP_OPTION_SECURITY_FLAGS, &sec, &sl);
        if (why) Describe(err, sec, why, whyCap);
        goto done;
    }

    sz = sizeof(status);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) {
        if (why) StringCchPrintfW(why, (size_t)whyCap, L"服务器返回 HTTP %lu（检查接口地址/密钥）",
                                  (unsigned long)status);
        goto done;
    }

    body = (char *)malloc(cap);
    if (!body) { if (why) StringCchCopyW(why, (size_t)whyCap, L"内存不足"); goto done; }
    for (;;) {
        DWORD avail = 0, read = 0;
        if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0 || got + 1 >= cap) break;
        if (avail > cap - got - 1) avail = (DWORD)(cap - got - 1);
        if (!WinHttpReadData(r, body + got, avail, &read) || read == 0) break;
        got += read;
    }
    body[got] = 0;

    if (count) *count = CollectIds(body, ids, maxIds);
    if (count && *count == 0) {
        if (why) StringCchCopyW(why, (size_t)whyCap, L"接口返回里没有模型列表（可能不支持 /models）");
        goto done;
    }
    ok = 1;

done:
    if (body) free(body);
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}
