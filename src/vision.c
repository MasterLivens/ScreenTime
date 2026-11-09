#include "vision.h"
#include "util.h"
#include <winhttp.h>
#include <strsafe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ---------------- URL 解析 ---------------- */
static int UrlSplit(const WCHAR *url, WCHAR *host, size_t hostN, INTERNET_PORT *port,
                    WCHAR *path, size_t pathN, BOOL *secure)
{
    const WCHAR *p = url;
    *secure = FALSE;
    *port = INTERNET_DEFAULT_HTTP_PORT;

    if (!_wcsnicmp(p, L"https://", 8)) { *secure = TRUE; *port = INTERNET_DEFAULT_HTTPS_PORT; p += 8; }
    else if (!_wcsnicmp(p, L"http://", 7)) { p += 7; }

    const WCHAR *slash = wcschr(p, L'/');
    const WCHAR *hostEnd = slash ? slash : p + wcslen(p);

    const WCHAR *colon = NULL;
    for (const WCHAR *q = p; q < hostEnd; q++) if (*q == L':') { colon = q; break; }

    const WCHAR *hEnd = colon ? colon : hostEnd;
    size_t hlen = (size_t)(hEnd - p);
    if (hlen == 0 || hlen + 1 > hostN) return 0;
    for (size_t i = 0; i < hlen; i++) host[i] = p[i];
    host[hlen] = 0;

    if (colon) {
        int pv = _wtoi(colon + 1);
        if (pv > 0 && pv < 65536) *port = (INTERNET_PORT)pv;
    }

    if (slash) {
        StringCchCopyW(path, pathN, slash);
        size_t l = wcslen(path);
        while (l > 0 && (path[l-1] == L'/')) path[--l] = 0;
    } else {
        path[0] = 0;
    }
    return 1;
}

/* ---------------- JSON 取值 ---------------- */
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

/* MinGW 的 winhttp.h 可能缺这个标志位（值来自 Windows SDK） */
#ifndef SECURITY_FLAG_IGNORE_WRONG_USAGE
#define SECURITY_FLAG_IGNORE_WRONG_USAGE 0x00000200
#endif

/* 把 WinHTTP 的错误码 + 安全标志翻译成人能看懂的原因。
   以前这里只写"请求失败（无法连接或超时）"，https 出问题时根本看不出是证书、端口还是网络。 */
static void DescribeWinHttpError(DWORD err, DWORD secFlags, WCHAR *out, size_t cap)
{
    const WCHAR *msg = NULL;

    if (out == NULL || cap == 0) return;
    out[0] = 0;

    switch (err) {
    case ERROR_WINHTTP_SECURE_FAILURE:              /* 12175 */
        if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID)
            msg = L"HTTPS 证书与主机名不匹配（证书里的域名和 api_url 不一致）";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID)
            msg = L"HTTPS 证书已过期（或本机系统时间不对）";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REV_FAILED)
            msg = L"无法检查 HTTPS 证书的吊销状态";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA)
            msg = L"HTTPS 证书不受信任（自签证书请装到「受信任的根证书颁发机构」，或临时设 tls_insecure=1）";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT)
            msg = L"HTTPS 证书无效";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR)
            msg = L"TLS 握手失败（协议版本或加密套件不被接受）";
        else
            msg = L"HTTPS 安全校验失败";
        break;
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
        msg = L"TLS 握手失败（对方端口可能不是 HTTPS，或协议/加密套件不被接受）";
        break;
    case ERROR_WINHTTP_SECURE_INVALID_CERT:
        msg = L"HTTPS 证书无效（自签证书请装到「受信任的根证书颁发机构」，或临时设 tls_insecure=1）";
        break;
    case ERROR_WINHTTP_SECURE_CERT_REVOKED:
        msg = L"HTTPS 证书已被吊销";
        break;
    case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE:
        msg = L"HTTPS 证书用途不对（不是服务器证书）";
        break;
    case ERROR_WINHTTP_CLIENT_CERT_NO_PRIVATE_KEY:      /* 12185 */
        msg = L"TLS 需要客户端证书但取不到私钥（证书存储/凭据异常，或受安全软件限制）";
        break;
    case ERROR_WINHTTP_CLIENT_CERT_NO_ACCESS_PRIVATE_KEY: /* 12186 */
        msg = L"无权访问客户端证书的私钥（证书存储/凭据异常）";
        break;
    case ERROR_WINHTTP_SECURE_FAILURE_PROXY:
        msg = L"经代理时 HTTPS 证书校验失败";
        break;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        msg = L"域名解析失败（api_url 里的主机名不对或 DNS 不通）";
        break;
    case ERROR_WINHTTP_CANNOT_CONNECT:
        msg = L"连接被拒绝（端口没开或地址不对）";
        break;
    case ERROR_WINHTTP_TIMEOUT:
        msg = L"连接超时（网络不通或服务器没响应）";
        break;
    case ERROR_WINHTTP_CONNECTION_ERROR:
        msg = L"连接被中断（对方端口可能不是 HTTPS，或网络/代理拦截了 TLS 握手）";
        break;
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
        msg = L"服务器返回的不是合法 HTTP 响应（端口可能不是 HTTP/HTTPS）";
        break;
    case ERROR_WINHTTP_INVALID_URL:
        msg = L"api_url 格式不正确";
        break;
    default:
        /* 剩下没列出来的 121xx 基本都是 TLS/证书相关，至少提示"是 HTTPS 层的问题" */
        if (err >= (DWORD)(WINHTTP_ERROR_BASE + 150) && err <= (DWORD)(WINHTTP_ERROR_BASE + 199)) {
            StringCchPrintfW(out, cap, L"HTTPS/TLS 相关失败（WinHTTP 错误码 %lu）", (unsigned long)err);
            return;
        }
        break;
    }

    if (msg != NULL) StringCchCopyW(out, cap, msg);
    else StringCchPrintfW(out, cap, L"请求失败（WinHTTP 错误码 %lu）", (unsigned long)err);
}

/* ---------------- HTTP POST ---------------- */
static int HttpPostJson(const Config *cfg, const char *body, char *resp, size_t respCap,
                        int *httpStatus, WCHAR *why, size_t whyCap)
{
    WCHAR host[256], path[256];
    INTERNET_PORT port;
    BOOL secure;
    if (why != NULL && whyCap > 0) why[0] = 0;
    if (!UrlSplit(cfg->api_url, host, sizeof(host) / sizeof(WCHAR), &port, path,
                  sizeof(path) / sizeof(WCHAR), &secure)) {
        if (why != NULL && whyCap > 0) StringCchCopyW(why, whyCap, L"api_url 格式不正确");
        return 0;
    }

    WCHAR full[512];
    StringCchCopyW(full, 512, path);
    StringCchCatW(full, 512, L"/chat/completions");

    int ok = 0;

    /* 代理：配置了 proxy 就走它（云端 https 常用），否则按系统/WinHTTP 默认（直连） */
    {
        BOOL useProxy = (cfg->proxy[0] != 0);
        HINTERNET s = WinHttpOpen(L"ScreenTime/1.0",
                                  useProxy ? WINHTTP_ACCESS_TYPE_NAMED_PROXY
                                           : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  useProxy ? cfg->proxy : WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
        if (!s) {
            DescribeWinHttpError(GetLastError(), 0, why, whyCap);
            return 0;
        }
        WinHttpSetTimeouts(s, 10000, 10000, 20000, 180000);

        HINTERNET c = WinHttpConnect(s, host, port, 0);
        if (!c) {
            DescribeWinHttpError(GetLastError(), 0, why, whyCap);
        } else {
        HINTERNET r = WinHttpOpenRequest(c, L"POST", full, NULL, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
        if (r) {
            const WCHAR *hdrs[] = {
                L"Content-Type: application/json",
                L"Accept: application/json"
            };

            /* 自签证书的内网 https：配置里显式打开才跳过证书校验（默认仍走系统信任链） */
            if (secure && cfg->tls_insecure) {
                DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                              SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                              SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                              SECURITY_FLAG_IGNORE_WRONG_USAGE;
                WinHttpSetOption(r, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
            }
            WinHttpAddRequestHeaders(r, hdrs[0], (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
            WinHttpAddRequestHeaders(r, hdrs[1], (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
            if (cfg->api_key[0]) {
                WCHAR auth[320];
                StringCchCopyW(auth, 320, L"Authorization: Bearer ");
                StringCchCatW(auth, 320, cfg->api_key);
                WinHttpAddRequestHeaders(r, auth, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
            }

            if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   (LPVOID)body, (DWORD)strlen(body), (DWORD)strlen(body), 0)) {
                if (WinHttpReceiveResponse(r, NULL)) {
                    DWORD status = 0, sz = sizeof(status);
                    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
                    if (httpStatus) *httpStatus = (int)status;

                    size_t o = 0;
                    for (;;) {
                        DWORD avail = 0;
                        if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0) break;
                        if (o + avail >= respCap) avail = (DWORD)(respCap - o - 1);
                        DWORD read = 0;
                        if (!WinHttpReadData(r, resp + o, avail, &read) || read == 0) break;
                        o += read;
                        if (o + 1 >= respCap) break;
                    }
                    resp[o] = 0;
                    ok = (status >= 200 && status < 300);
                }
            }
            /* 失败时抓一下 WinHTTP 的错误码和 TLS 安全标志，翻译成"证书不受信任/端口不是 HTTPS"这类人话 */
            if (!ok) {
                DWORD err = GetLastError();
                DWORD sec = 0, sl = sizeof(sec);
                WinHttpQueryOption(r, WINHTTP_OPTION_SECURITY_FLAGS, &sec, &sl);
                DescribeWinHttpError(err, sec, why, whyCap);
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
        }
        WinHttpCloseHandle(s);
    }
    return ok;
}

/* ---------------- 主入口 ---------------- */
int VisionAnalyze(const Config *cfg, const WCHAR *pngPath, VisionResult *res)
{
    memset(res, 0, sizeof(*res));
    LONGLONG t0 = GetTickCount64();

    HANDLE h = CreateFileW(pngPath, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        StringCchCopyW(res->answer, 2048, L"读取截图失败");
        res->ms = GetTickCount64() - t0;
        return 0;
    }
    LARGE_INTEGER sz;
    GetFileSizeEx(h, &sz);
    if (sz.QuadPart <= 0 || sz.QuadPart > 40 * 1024 * 1024) {
        CloseHandle(h);
        StringCchCopyW(res->answer, 2048, L"截图文件过大或为空");
        res->ms = GetTickCount64() - t0;
        return 0;
    }
    unsigned char *png = (unsigned char *)malloc((size_t)sz.QuadPart);
    if (!png) { CloseHandle(h); return 0; }
    DWORD got = 0;
    ReadFile(h, png, (DWORD)sz.QuadPart, &got, NULL);
    CloseHandle(h);

    char *b64 = Base64Encode(png, got);
    free(png);
    if (!b64) {
        StringCchCopyW(res->answer, 2048, L"base64 编码失败");
        res->ms = GetTickCount64() - t0;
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
    res->ms = GetTickCount64() - t0;
    return ok;
}
