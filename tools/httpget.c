/* ============================================================================
 *  httpget.exe —— 用和程序完全相同的 WinHTTP 路径拉一次接口，验证 HTTPS/代理是否正常
 *
 *  用法：
 *    httpget.exe https://www.example.com/
 *    httpget.exe https://api.deepseek.com/v1/models
 *    httpget.exe http://192.168.6.220:8177/v1/models
 *    httpget.exe https://h/v1 --post "{\"a\":1}"        （POST，和识别请求一样的写法）
 *
 *  输出：HTTP 状态、耗时、收到多少字节、前 300 字节内容；失败时给中文原因
 *        （错误码解释与 src/vision.c 里的 DescribeWinHttpError 一致）
 *
 *  编译：
 *    gcc -O2 -std=gnu11 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 ^
 *        tools\httpget.c -o out\httpget.exe -lwinhttp -lole32 -luser32
 * ========================================================================== */

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifndef SECURITY_FLAG_IGNORE_WRONG_USAGE
#define SECURITY_FLAG_IGNORE_WRONG_USAGE 0x00000200
#endif

static void DescribeError(DWORD err, DWORD secFlags, char *out, size_t cap)
{
    const char *m = NULL;
    out[0] = 0;
    switch (err) {
    case ERROR_WINHTTP_SECURE_FAILURE:
        if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID) m = "证书与主机名不匹配";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID) m = "证书已过期（或系统时间不对）";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REV_FAILED) m = "无法检查证书吊销状态";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA) m = "证书不受信任（自签请装根证书）";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT) m = "证书无效";
        else if (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR) m = "TLS 握手失败";
        else m = "HTTPS 安全校验失败";
        break;
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR: m = "TLS 握手失败（端口可能不是 HTTPS）"; break;
    case ERROR_WINHTTP_SECURE_INVALID_CERT: m = "证书无效"; break;
    case ERROR_WINHTTP_SECURE_CERT_REVOKED: m = "证书已被吊销"; break;
    case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE: m = "证书用途不对（不是服务器证书）"; break;
    case ERROR_WINHTTP_CLIENT_CERT_NO_PRIVATE_KEY: m = "TLS 需要客户端证书但取不到私钥（凭据/证书存储异常）"; break;
    case ERROR_WINHTTP_CLIENT_CERT_NO_ACCESS_PRIVATE_KEY: m = "无权访问客户端证书私钥"; break;
    case ERROR_WINHTTP_SECURE_FAILURE_PROXY: m = "经代理时证书校验失败"; break;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: m = "域名解析失败"; break;
    case ERROR_WINHTTP_CANNOT_CONNECT: m = "连接被拒绝（端口没开或地址不对）"; break;
    case ERROR_WINHTTP_TIMEOUT: m = "连接超时"; break;
    case ERROR_WINHTTP_CONNECTION_ERROR: m = "连接被中断（端口可能不是 HTTPS，或网络/代理拦了 TLS）"; break;
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: m = "不是合法 HTTP 响应（端口可能不是 HTTP/HTTPS）"; break;
    case ERROR_WINHTTP_INVALID_URL: m = "URL 格式不对"; break;
    default: break;
    }
    if (m) snprintf(out, cap, "%s", m);
    else if (err >= (DWORD)(WINHTTP_ERROR_BASE + 150) && err <= (DWORD)(WINHTTP_ERROR_BASE + 199))
        snprintf(out, cap, "HTTPS/TLS 相关失败（WinHTTP %lu）", (unsigned long)err);
    else
        snprintf(out, cap, "请求失败（WinHTTP %lu）", (unsigned long)err);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("用法: httpget.exe <url> [--post <body>]\n");
        return 2;
    }

    char u8[1024];
    snprintf(u8, sizeof(u8), "%s", argv[1]);
    WCHAR url[1024];
    MultiByteToWideChar(CP_UTF8, 0, u8, -1, url, 1024);

    const char *body = NULL;
    if (argc >= 4 && strcmp(argv[2], "--post") == 0) body = argv[3];

    /* 拆 URL（和 vision.c 的 UrlSplit 同规则） */
    WCHAR host[256], path[512];
    INTERNET_PORT port;
    BOOL secure;
    const WCHAR *p = url;
    secure = FALSE;
    port = INTERNET_DEFAULT_HTTP_PORT;
    if (!_wcsnicmp(p, L"https://", 8)) { secure = TRUE; port = INTERNET_DEFAULT_HTTPS_PORT; p += 8; }
    else if (!_wcsnicmp(p, L"http://", 7)) { p += 7; }
    const WCHAR *slash = wcschr(p, L'/');
    const WCHAR *hostEnd = slash ? slash : p + wcslen(p);
    const WCHAR *colon = NULL;
    for (const WCHAR *q = p; q < hostEnd; q++) if (*q == L':') { colon = q; break; }
    const WCHAR *hEnd = colon ? colon : hostEnd;
    size_t hlen = (size_t)(hEnd - p);
    if (hlen == 0 || hlen + 1 > 256) { printf("URL 里的主机名为空或过长\n"); return 2; }
    memcpy(host, p, hlen * sizeof(WCHAR));
    host[hlen] = 0;
    if (colon) { int pv = _wtoi(colon + 1); if (pv > 0 && pv < 65536) port = (INTERNET_PORT)pv; }
    wcscpy_s(path, 512, slash ? slash : L"/");

    printf("URL      : %s\n", u8);
    printf("主机/端口: %ls:%u  %s\n", host, (unsigned)port, secure ? "HTTPS" : "HTTP");

    DWORD t0 = GetTickCount();
    HINTERNET s = WinHttpOpen(L"ScreenTime-httpget/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { char why[256]; DescribeError(GetLastError(), 0, why, sizeof(why)); printf("打开会话失败: %s\n", why); return 1; }
    WinHttpSetTimeouts(s, 10000, 10000, 20000, 60000);

    HINTERNET c = WinHttpConnect(s, host, port, 0);
    if (!c) { char why[256]; DescribeError(GetLastError(), 0, why, sizeof(why)); printf("连接失败: %s\n", why); return 1; }

    HINTERNET r = WinHttpOpenRequest(c, body ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!r) { char why[256]; DescribeError(GetLastError(), 0, why, sizeof(why)); printf("建请求失败: %s\n", why); return 1; }

    if (body) WinHttpAddRequestHeaders(r, L"Content-Type: application/json", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);

    int ok = 0;
    if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           (LPVOID)body, body ? (DWORD)strlen(body) : 0,
                           body ? (DWORD)strlen(body) : 0, 0)) {
        if (WinHttpReceiveResponse(r, NULL)) ok = 1;
    }

    if (!ok) {
        DWORD err = GetLastError();
        DWORD sec = 0, sl = sizeof(sec);
        char why[256];
        WinHttpQueryOption(r, WINHTTP_OPTION_SECURITY_FLAGS, &sec, &sl);
        DescribeError(err, sec, why, sizeof(why));
        printf("失败: %s（WinHTTP %lu，%lu ms）\n", why, (unsigned long)err, (unsigned long)(GetTickCount() - t0));
        return 1;
    }

    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);

    char buf[301];
    size_t o = 0;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0) break;
        DWORD want = (DWORD)(sizeof(buf) - 1 - o);
        if (avail < want) want = avail;
        if (want == 0) break;
        DWORD read = 0;
        if (!WinHttpReadData(r, buf + o, want, &read) || read == 0) break;
        o += read;
        if (o >= sizeof(buf) - 1) break;
    }
    buf[o] = 0;

    for (size_t i = 0; i < o; i++) if (buf[i] == '\r' || buf[i] == '\n') buf[i] = ' ';

    printf("HTTP 状态: %lu（%lu ms）\n", (unsigned long)status, (unsigned long)(GetTickCount() - t0));
    printf("收到内容 : %u 字节\n", (unsigned)o);
    if (o) printf("内容开头 : %s%s\n", buf, o >= sizeof(buf) - 1 ? " …（已截断）" : "");

    WinHttpCloseHandle(r);
    WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);

    if (secure) printf("结论     : HTTPS 通道可用（TLS 握手成功并取回了内容）\n");
    return (status >= 200 && status < 400) ? 0 : 3;
}
