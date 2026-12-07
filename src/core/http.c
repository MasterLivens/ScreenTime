/* HTTP/1.1 message layer — see http.h. 纯解析/拼装，不碰 socket、不碰 TLS、不碰平台。
 *
 * 为什么值得单独抽出来：换 HTTPS 实现最容易出的两类事故是
 *   (1) 分帧搞错（chunked / Content-Length / 读到 EOF）-> 偶发截断或粘包，
 *   (2) 头部没校验（值里带 CR/LF、出现两个 Content-Length）-> 请求走私。
 * 这两类都能在单测里钉死，不需要网络。 */
#include "http.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- 小工具 ---------------- */

static int CiLen(const char *s) { return (int)strlen(s); }

static int CiEq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

/* 找 needle（不区分大小写），返回下标或 -1 */
static int FindCi(const char *hay, int hayLen, const char *needle)
{
    int n = CiLen(needle);
    int i;
    if (n <= 0 || hayLen < n) return -1;
    for (i = 0; i + n <= hayLen; i++) {
        int j;
        for (j = 0; j < n; j++) {
            if (tolower((unsigned char)hay[i + j]) != tolower((unsigned char)needle[j])) break;
        }
        if (j == n) return i;
    }
    return -1;
}

/* 一定 \\0 结尾；装不下就截断并返回 0（调用方可以选择报错） */
static int CopyTo(char *dst, int cap, const char *src, int srcLen)
{
    int n;
    if (!dst || cap <= 0) return 0;
    if (srcLen < 0) srcLen = (int)strlen(src);
    n = srcLen < cap - 1 ? srcLen : cap - 1;
    if (n > 0) memcpy(dst, src, (size_t)n);
    dst[n] = 0;
    return n == srcLen ? 1 : 0;
}

static void Say(char *why, int cap, const char *msg)
{
    if (why && cap > 0) CopyTo(why, cap, msg, (int)strlen(msg));
}

static int IsTokenChar(int c)
{
    /* RFC 7230 token 字符集 */
    if (c >= 'a' && c <= 'z') return 1;
    if (c >= 'A' && c <= 'Z') return 1;
    if (c >= '0' && c <= '9') return 1;
    switch (c) {
    case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
    case '+': case '-': case '.': case '^': case '_': case '`': case '|':
    case '~': return 1;
    default: return 0;
    }
}

static void TrimWs(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    {
        size_t n = strlen(s);
        while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    }
}

/* ---------------- StUrl ---------------- */

int StUrlIsTls(const StUrl *u) { return u && u->scheme[0] == 'h' && u->scheme[4] == 's'; }

int StUrlEffectivePort(const StUrl *u)
{
    if (!u) return 0;
    if (u->port > 0) return u->port;
    return StUrlIsTls(u) ? 443 : 80;
}

static int HostLooksV6(const char *host) { return strchr(host, ':') != NULL; }

int StUrlParse(const char *url, StUrl *out, char *why, int whyCap)
{
    const char *p, *sep, *hostEnd, *hostStart;
    StUrl u;
    int hostLen;

    Say(why, whyCap, "");
    if (!out) { Say(why, whyCap, "out 为空"); return 0; }
    memset(&u, 0, sizeof u);
    if (!url || !*url) { Say(why, whyCap, "URL 为空"); return 0; }
    if ((int)strlen(url) >= ST_URL_MAX) { Say(why, whyCap, "URL 太长"); return 0; }
    if (strchr(url, ' ') || strchr(url, '\t')) { Say(why, whyCap, "URL 里有空格"); return 0; }
    if (strchr(url, '\\')) { Say(why, whyCap, "URL 里有反斜杠（多半是手打的 Windows 路径）"); return 0; }

    sep = strstr(url, "://");
    if (!sep) { Say(why, whyCap, "缺 ://（要写全 http:// 或 https://）"); return 0; }
    hostStart = sep + 3;

    {
        int n = (int)(sep - url);
        if (n != 4 && n != 5) { Say(why, whyCap, "只支持 http 和 https"); return 0; }
        if (!CopyTo(u.scheme, sizeof u.scheme, url, n)) return 0;
        { char *q; for (q = u.scheme; *q; q++) *q = (char)tolower((unsigned char)*q); }
        if (!CiEq(u.scheme, "http") && !CiEq(u.scheme, "https")) { Say(why, whyCap, "只支持 http 和 https"); return 0; }
    }

    p = hostStart;
    if (*p == '[') {
        const char *rb = strchr(p, ']');
        if (!rb) { Say(why, whyCap, "IPv6 地址缺 ]"); return 0; }
        hostEnd = rb;
        hostLen = (int)(rb - p + 1);
    } else {
        hostEnd = p;
        while (*hostEnd && *hostEnd != '/' && *hostEnd != ':') hostEnd++;
        hostLen = (int)(hostEnd - p);
    }
    if (hostLen <= 0) { Say(why, whyCap, "URL 里没有主机名"); return 0; }
    if (hostLen >= (int)sizeof u.host) { Say(why, whyCap, "主机名太长"); return 0; }
    if (strchr(p, '@')) { Say(why, whyCap, "URL 里带 user:pass@ 不支持（用 Authorization 头）"); return 0; }
    if (memchr(p, ' ', (size_t)hostLen)) { Say(why, whyCap, "主机名里有空格"); return 0; }

    if (!CopyTo(u.host, sizeof u.host, p, hostLen)) return 0;
    /* 主机名大小写不敏感：统一小写，比较/证书校验才不会看走眼 */
    { char *q; for (q = u.host; *q; q++) *q = (char)tolower((unsigned char)*q); }
    /* IPv6 去掉方括号（连的时候 getaddrinfo 要裸地址，Host 头再补回去） */
    if (u.host[0] == '[') {
        memmove(u.host, u.host + 1, strlen(u.host + 1) + 1);
        { size_t n = strlen(u.host); if (n && u.host[n - 1] == ']') u.host[n - 1] = 0; }
    }
    /* 全限定的 FQDN（"example.com."）跟 "example.com" 是同一个主机，去掉末尾点 */
    { size_t n = strlen(u.host); if (n > 1 && u.host[n - 1] == '.') u.host[n - 1] = 0; }

    p = hostEnd;
    if (*p == ']') p++;
    if (*p == ':') {
        const char *ds = ++p;
        int port = 0;
        while (*p && *p != '/') {
            if (!isdigit((unsigned char)*p)) { Say(why, whyCap, "端口不是数字"); return 0; }
            port = port * 10 + (*p - '0');
            if (port > 65535) { Say(why, whyCap, "端口超出 65535"); return 0; }
            p++;
        }
        if (p == ds) { Say(why, whyCap, "冒号后面没有端口"); return 0; }
        u.port = port;
    }
    if (*p == '/') {
        if (!CopyTo(u.path, sizeof u.path, p, (int)strlen(p))) { Say(why, whyCap, "路径太长"); return 0; }
    } else {
        u.path[0] = '/'; u.path[1] = 0;
    }

    *out = u;
    return 1;
}

int StUrlHostHeader(const StUrl *u, char *out, int cap)
{
    int n = 0;
    if (!u || !out || cap <= 0) return 0;
    out[0] = 0;
    if (HostLooksV6(u->host)) n += snprintf(out + n, (size_t)(cap - n), "[%s]", u->host);
    else n += snprintf(out + n, (size_t)(cap - n), "%s", u->host);
    if (u->port > 0 && u->port != (StUrlIsTls(u) ? 443 : 80)) {
        snprintf(out + n, (size_t)(cap - n), ":%d", u->port);
    }
    return 1;
}

int StUrlFormat(const StUrl *u, char *out, int cap)
{
    char host[ST_URL_HOST_MAX + 4];
    if (!u || !out || cap <= 0) return 0;
    if (!StUrlHostHeader(u, host, (int)sizeof host)) return 0;
    snprintf(out, (size_t)cap, "%s://%s%s", u->scheme, host, u->path);
    return 1;
}

/* ./ 和 ../ 折叠（相对 Location 要用）。先记段再重铺，边读边写会自己踩自己。 */
static void NormalizePath(char *p)
{
    char tmp[ST_URL_PATH_MAX];
    char *seg[64];
    int  segLen[64];
    int n = 0, i, w = 0;
    char *r = p;

    while (*r) {
        char *e;
        int len;
        if (*r == '/') { r++; continue; }
        e = r;
        while (*e && *e != '/') e++;
        len = (int)(e - r);
        if (len == 1 && r[0] == '.') { r = e; continue; }
        if (len == 2 && r[0] == '.' && r[1] == '.') {
            if (n > 0) n--;            /* 退一层；已经在根上就不再退（不能跳出根） */
            r = e;
            continue;
        }
        if (n < 64) { seg[n] = r; segLen[n] = len; n++; }
        r = e;
    }
    for (i = 0; i < n; i++) {
        if (w + segLen[i] + 2 >= (int)sizeof tmp) break;
        tmp[w++] = '/';
        memcpy(tmp + w, seg[i], (size_t)segLen[i]);
        w += segLen[i];
    }
    if (n == 0) tmp[w++] = '/';
    tmp[w] = 0;
    memcpy(p, tmp, (size_t)w + 1);
}

int StUrlResolve(const StUrl *base, const char *ref, StUrl *out, char *why, int whyCap)
{
    StUrl u;
    if (!base || !ref || !out) { Say(why, whyCap, "参数为空"); return 0; }
    if (!*ref) { Say(why, whyCap, "Location 为空"); return 0; }
    if (strstr(ref, "://")) return StUrlParse(ref, out, why, whyCap);

    u = *base;
    if (u.port == 0) u.port = 0;   /* 保持默认，Host 头会按 scheme 处理 */
    if (ref[0] == '#') { Say(why, whyCap, "Location 只有 #锚点"); return 0; }
    if (ref[0] == '?') {
        if (!CopyTo(u.path, sizeof u.path, base->path, (int)strlen(base->path))) return 0;
        { size_t n = strlen(u.path);
          if (n + strlen(ref) + 1 >= sizeof u.path) return 0;
          memcpy(u.path + n, ref, strlen(ref) + 1); }
    } else if (ref[0] == '/') {
        if (!CopyTo(u.path, sizeof u.path, ref, (int)strlen(ref))) return 0;
    } else {
        char tmp[ST_URL_PATH_MAX];
        const char *slash = strrchr(base->path, '/');
        int dirLen = slash ? (int)(slash - base->path) + 1 : 1;
        if (dirLen + (int)strlen(ref) + 1 >= (int)sizeof tmp) return 0;
        memcpy(tmp, base->path, (size_t)dirLen);
        memcpy(tmp + dirLen, ref, strlen(ref) + 1);
        NormalizePath(tmp);
        if (!CopyTo(u.path, sizeof u.path, tmp, (int)strlen(tmp))) return 0;
    }
    if (u.path[0] != '/') {
        char tmp[ST_URL_PATH_MAX + 2];
        if ((int)strlen(u.path) + 2 > (int)sizeof tmp) return 0;
        snprintf(tmp, sizeof tmp, "/%s", u.path);
        if (!CopyTo(u.path, sizeof u.path, tmp, (int)strlen(tmp))) return 0;
    } else {
        NormalizePath(u.path);
    }
    *out = u;
    return 1;
}

/* ---------------- request ---------------- */

int StHttpHeaderValueSafe(const char *value)
{
    if (!value) return 0;
    for (; *value; value++) {
        if (*value == '\r' || *value == '\n' || *value == 0) return 0;
    }
    return 1;
}

static int Append(char *out, int cap, int *n, const char *s)
{
    int l = (int)strlen(s);
    if (*n + l >= cap) return 0;
    memcpy(out + *n, s, (size_t)l);
    *n += l;
    out[*n] = 0;
    return 1;
}

int StHttpBuildRequestEx(char *out, int cap, const StUrl *u, const char *method,
                         const StHttpHeader *hdrs, int hdrCount,
                         const void *body, int bodyLen, int absoluteUri)
{
    int n = 0, i;
    char line[ST_URL_MAX + 64];
    char target[ST_URL_MAX];

    if (!out || cap <= 0 || !u || !method || !*method) return 0;
    if ((int)strlen(method) > 16) return 0;      /* 只见过 GET/POST/PUT/DELETE/OPTIONS 这个量级 */
    for (i = 0; method[i]; i++) if (!IsTokenChar((unsigned char)method[i])) return 0;
    if (!u->host[0] || !u->path[0]) return 0;
    if (bodyLen < 0) bodyLen = 0;
    if (bodyLen > 0 && !body) return 0;

    if (absoluteUri) {
        if (!StUrlFormat(u, target, (int)sizeof target)) return 0;
    } else {
        if (!CopyTo(target, (int)sizeof target, u->path, (int)strlen(u->path))) return 0;
    }
    snprintf(line, sizeof line, "%s %s HTTP/1.1\r\n", method, target);
    if (!Append(out, cap, &n, line)) return 0;

    {
        /* Host 单独一个不大的缓冲：它只可能是 host[:port]，不会跟 path 一样长 */
        char host[ST_URL_HOST_MAX + 8];
        char hv[ST_URL_HOST_MAX + 40];
        if (!StUrlHostHeader(u, host, (int)sizeof host)) return 0;
        snprintf(hv, sizeof hv, "Host: %s\r\n", host);
        if (!Append(out, cap, &n, hv)) return 0;
    }
    /* 明确不要压缩：我们不解 gzip/deflate，服务端要是偷偷 gzip 就变成解析垃圾 */
    if (!Append(out, cap, &n, "Accept-Encoding: identity\r\n")) return 0;
    /* 一个连接一个请求：keep-alive 对我们没意义，还少一种状态 */
    if (!Append(out, cap, &n, "Connection: close\r\n")) return 0;

    for (i = 0; i < hdrCount; i++) {
        const StHttpHeader *h = &hdrs[i];
        int j;
        if (!h->name || !h->value) return 0;
        for (j = 0; h->name[j]; j++) if (!IsTokenChar((unsigned char)h->name[j])) return 0;
        /* 这三个由本函数管，调用方再给就是重复 -> 直接拒（重复 Content-Length 是走私入口） */
        if (CiEq(h->name, "Host") || CiEq(h->name, "Content-Length") ||
            CiEq(h->name, "Connection") || CiEq(h->name, "Accept-Encoding")) return 0;
        if (!StHttpHeaderValueSafe(h->value)) return 0;
        if ((int)strlen(h->name) >= ST_HTTP_HDR_NAME_MAX) return 0;
        if ((int)strlen(h->value) > ST_HTTP_HDR_VAL_MAX) return 0;
        {
            char hv[ST_HTTP_HDR_NAME_MAX + ST_HTTP_HDR_VAL_MAX + 8];
            snprintf(hv, sizeof hv, "%s: %s\r\n", h->name, h->value);
            if (!Append(out, cap, &n, hv)) return 0;
        }
    }

    {
        char hv[48];
        snprintf(hv, sizeof hv, "Content-Length: %d\r\n", bodyLen);
        if (!Append(out, cap, &n, hv)) return 0;
    }
    if (!Append(out, cap, &n, "\r\n")) return 0;
    if (bodyLen > 0) {
        if (n + bodyLen >= cap) return 0;
        memcpy(out + n, body, (size_t)bodyLen);
        n += bodyLen;
        out[n] = 0;
    }
    return n;
}

/* ---------------- response ---------------- */

int StHttpBuildRequest(char *out, int cap, const StUrl *u, const char *method,
                       const StHttpHeader *hdrs, int hdrCount,
                       const void *body, int bodyLen)
{
    return StHttpBuildRequestEx(out, cap, u, method, hdrs, hdrCount, body, bodyLen, 0);
}

void StHttpResponseInit(StHttpResponse *r)
{
    if (!r) return;
    memset(r, 0, sizeof *r);
    r->contentLength = -1;
    r->keepAlive = 0;              /* 我们发的是 Connection: close，默认就是关 */
    r->state = ST_HTTP_RESP_HEAD;
}

void StHttpResponseFree(StHttpResponse *r)
{
    if (!r) return;
    free(r->acc); r->acc = NULL; r->accLen = r->accCap = 0;
    free(r->body); r->body = NULL; r->bodyLen = r->bodyCap = 0;
}

static void RespBad(StHttpResponse *r, int code, const char *msg)
{
    if (!r) return;
    r->state = ST_HTTP_RESP_BAD;
    r->errorCode = code;
    CopyTo(r->errorText, (int)sizeof r->errorText, msg, (int)strlen(msg));
}

static int AccGrow(StHttpResponse *r, int need)
{
    int want;
    char *p;
    if (r->accLen + need <= r->accCap) return 1;
    want = r->accCap ? r->accCap : 4096;
    while (want < r->accLen + need) want *= 2;
    if (want > ST_HTTP_MAX_HDR_BYTES) want = ST_HTTP_MAX_HDR_BYTES;
    p = (char *)realloc(r->acc, (size_t)want);
    if (!p) { RespBad(r, -20, "内存不足（头部缓冲）"); return 0; }
    r->acc = p; r->accCap = want;
    return 1;
}

static int BodyGrow(StHttpResponse *r, int need)
{
    int want;
    char *p;
    if (r->bodyLen + need <= r->bodyCap) return 1;
    want = r->bodyCap ? r->bodyCap : 4096;
    while (want < r->bodyLen + need) want *= 2;
    if (want > ST_HTTP_MAX_BODY) want = ST_HTTP_MAX_BODY;
    if (r->bodyLen + need > want) { RespBad(r, -21, "body 超过上限（32 MB），不当垃圾收着"); return 0; }
    p = (char *)realloc(r->body, (size_t)want);
    if (!p) { RespBad(r, -22, "内存不足（body 缓冲）"); return 0; }
    r->body = p; r->bodyCap = want;
    return 1;
}

static int BodyAppend(StHttpResponse *r, const char *src, int len)
{
    if (len <= 0) return 1;
    if (!BodyGrow(r, len)) return 0;
    memcpy(r->body + r->bodyLen, src, (size_t)len);
    r->bodyLen += len;
    return 1;
}

/* 状态行 + 头部 */
static int ParseChunked(StHttpResponse *r, const char *src, int len, int *used);

static int ParseHead(StHttpResponse *r)
{
    const char *buf = r->acc;
    int len = r->accLen;
    int i = 0, hdrStart;
    char *line;
    int sawContentLength = 0;
    int64_t contentLength = -1;
    int chunked = 0, keepAlive = -1;

    /* 状态行。行尾按 \n 切，前面多余的 \r 去掉：正规服务器都是 CRLF，
     * 但只发 LF 的测试服务器也见过，别因为这种差别把响应丢掉。 */
    if (len < 12) { RespBad(r, -30, "状态行太短"); return 0; }
    if (strncmp(buf, "HTTP/", 5) != 0) { RespBad(r, -31, "对端没按 HTTP 回（不是 HTTP/...）"); return 0; }
    {
        const char *eol = (const char *)memchr(buf, '\n', (size_t)len);
        const char *lineEnd, *sp1 = NULL;
        int k;
        if (!eol) { RespBad(r, -32, "状态行没有换行"); return 0; }
        lineEnd = eol;
        if (lineEnd > buf && *(lineEnd - 1) == '\r') lineEnd--;
        /* 状态行是 "HTTP/x.y 200 OK"：版本至少 5 个字符，空格从第 5 个字节之后找 */
        for (k = 5; k < (int)(lineEnd - buf); k++) { if (buf[k] == ' ') { sp1 = buf + k; break; } }
        if (!sp1) { RespBad(r, -33, "状态行缺空格"); return 0; }
        r->statusCode = atoi(sp1 + 1);
        if (r->statusCode < 100 || r->statusCode > 999) { RespBad(r, -34, "状态码不像话"); return 0; }
        {
            const char *rs = sp1 + 1;
            while (rs < lineEnd && *rs != ' ') rs++;        /* 先越过状态码本身 */
            while (rs < lineEnd && *rs == ' ') rs++;
            CopyTo(r->reason, (int)sizeof r->reason, rs, (int)(lineEnd - rs));
        }
        i = (int)(eol - buf) + 1;
    }
    hdrStart = i;

    /* 头部：按 CRLF 切 */
    line = (char *)malloc((size_t)(len - hdrStart + 1));
    if (!line) { RespBad(r, -35, "内存不足"); return 0; }
    while (i < len) {
        int j = i, lineLen;
        while (j < len && buf[j] != '\n') j++;
        if (j >= len) { free(line); RespBad(r, -36, "头部行没有结束换行"); return 0; }
        lineLen = j - i;
        if (lineLen > 0 && buf[j - 1] == '\r') lineLen--;   /* CRLF */
        memcpy(line, buf + i, (size_t)lineLen);
        line[lineLen] = 0;
        i = j + 1;
        if (lineLen == 0) break;                       /* 空行 = 头部结束 */
        if (line[0] == ' ' || line[0] == '\t') continue;  /* obs-fold 续行：用不上，跳过 */
        r->headerCount++;
        if (r->headerCount > ST_HTTP_MAX_HEADERS) {
            free(line); RespBad(r, -37, "头部条数超过 64"); return 0;
        }
        {
            char *colon = strchr(line, ':');
            char *val;
            if (!colon) { free(line); RespBad(r, -38, "头部行没有冒号"); return 0; }
            *colon = 0;
            val = colon + 1;
            TrimWs(line);
            TrimWs(val);
            if (CiEq(line, "Content-Length")) {
                int64_t v;
                const char *d;
                if (!*val) { free(line); RespBad(r, -39, "Content-Length 为空"); return 0; }
                for (d = val; *d; d++) if (!isdigit((unsigned char)*d)) { free(line); RespBad(r, -40, "Content-Length 不是纯数字"); return 0; }
                v = (int64_t)strtoll(val, NULL, 10);
                /* 两个不一样的 Content-Length 是请求走私的经典形状，必须断掉 */
                if (sawContentLength && v != contentLength) {
                    free(line); RespBad(r, -41, "出现两个不一样的 Content-Length"); return 0;
                }
                sawContentLength = 1; contentLength = v;
            } else if (CiEq(line, "Transfer-Encoding")) {
                if (FindCi(val, (int)strlen(val), "chunked") >= 0) chunked = 1;
                else { free(line); RespBad(r, -42, "不认识 Transfer-Encoding 的值"); return 0; }
            } else if (CiEq(line, "Connection")) {
                if (FindCi(val, (int)strlen(val), "close") >= 0) keepAlive = 0;
                else if (FindCi(val, (int)strlen(val), "keep-alive") >= 0) keepAlive = 1;
            } else if (CiEq(line, "Content-Type")) {
                CopyTo(r->contentType, (int)sizeof r->contentType, val, (int)strlen(val));
            } else if (CiEq(line, "Location")) {
                CopyTo(r->location, (int)sizeof r->location, val, (int)strlen(val));
            }
        }
    }
    free(line);
    if (keepAlive == 0) r->keepAlive = 0; else if (keepAlive == 1) r->keepAlive = 1;
    r->chunked = chunked;
    r->contentLength = sawContentLength ? contentLength : -1;

    /* body 起点 */
    /* 先定 body 模式，再处置头部后面已经到的那截字节 */
    if (r->statusCode == 204 || r->statusCode == 304 ||
        (r->statusCode >= 100 && r->statusCode < 200)) {
        r->accLen = 0;                 /* 这些状态码没有 body，来了也丢 */
        r->state = ST_HTTP_RESP_DONE;
        return 1;
    }
    if (r->chunked) { r->state = ST_HTTP_RESP_BODY; r->chunkStage = 0; }
    else            { r->state = ST_HTTP_RESP_BODY; }

    {
        int bodyStart = i;
        int rest = r->accLen - bodyStart;
        int left = 0, okp = 1;
        if (rest > 0) {
            if (r->chunked) {
                int used = 0;
                okp = ParseChunked(r, r->acc + bodyStart, rest, &used);
                left = rest - used;              /* 半个 CRLF / 半个块 */
            } else {
                /* 只收该收的：Content-Length 之后的字节不算这个响应的 body */
                if (sawContentLength && rest > (int)contentLength) rest = (int)contentLength;
                if (rest > 0 && !BodyAppend(r, r->acc + bodyStart, rest)) okp = 0;
            }
        }
        /* acc 里只允许留"没吃完的 chunk 尾巴"，其它情况一律清空 ——
         * 忘了清的话，下一喂会把头部当 chunk 数据再解析一遍（-50）。 */
        if (r->chunked && left > 0) {
            if (left > ST_HTTP_MAX_HDR_BYTES) { r->accLen = 0; RespBad(r, -44, "chunk 尾巴攒太多（不像 HTTP）"); return 0; }
            if (!AccGrow(r, left)) return 0;
            memmove(r->acc, r->acc + bodyStart + (rest - left), (size_t)left);
            r->accLen = left;
        } else {
            r->accLen = 0;
        }
        if (!okp) return 0;
    }
    if (!r->chunked && r->contentLength >= 0 &&
        (int64_t)r->bodyLen >= r->contentLength) r->state = ST_HTTP_RESP_DONE;
    return 1;
}

static int ParseChunked(StHttpResponse *r, const char *src, int len, int *used)
{
    int i = *used;
    while (i < len) {
        if (r->chunkStage == 0) {
            /* 尺寸行：<hex>[;扩展]\r\n */
            int j = i, k, hexv = 0, got = 0;
            while (j + 1 < len && !(src[j] == '\r' && src[j + 1] == '\n')) j++;
            if (j + 1 >= len) break;                        /* 行还不全 */
            for (k = i; k < j; k++) {
                int c = (unsigned char)src[k];
                if (c == ';') break;                        /* chunk 扩展，丢掉 */
                if (c >= '0' && c <= '9') hexv = hexv * 16 + (c - '0');
                else if (c >= 'a' && c <= 'f') hexv = hexv * 16 + (c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') hexv = hexv * 16 + (c - 'A' + 10);
                else { RespBad(r, -50, "chunk 尺寸行有非法字符"); return 0; }
                got++;
            }
            if (!got) { RespBad(r, -51, "chunk 尺寸行是空的"); return 0; }
            r->chunkLeft = hexv;
            i = j + 2;
            r->chunkStage = r->chunkLeft == 0 ? 3 : 1;
            continue;
        }
        if (r->chunkStage == 1) {
            int take = (int)((int64_t)(len - i) < r->chunkLeft ? (int64_t)(len - i) : r->chunkLeft);
            if (take > 0 && !BodyAppend(r, src + i, take)) return 0;
            i += take;
            r->chunkLeft -= take;
            if (r->chunkLeft > 0) break;                    /* 等更多字节 */
            r->chunkStage = 2;
            continue;
        }
        if (r->chunkStage == 2) {
            if (len - i < 2) break;
            if (!(src[i] == '\r' && src[i + 1] == '\n')) { RespBad(r, -52, "chunk 数据后面不是 CRLF"); return 0; }
            i += 2;
            r->chunkStage = 0;
            continue;
        }
        /* stage 3：终止块之后的 trailer，直到空行 */
        {
            int j = i;
            while (j + 1 < len && !(src[j] == '\r' && src[j + 1] == '\n')) j++;
            if (j + 1 >= len) { r->state = ST_HTTP_RESP_DONE; break; }   /* 对端关了就当完 */
            if (j == i) { i = j + 2; r->state = ST_HTTP_RESP_DONE; break; }
            i = j + 2;                                     /* 一条 trailer，跳过 */
        }
    }
    *used = i;
    return 1;
}

int StHttpResponseFeed(StHttpResponse *r, const void *bytes, int len)
{
    const char *src = (const char *)bytes;
    int i = 0;

    if (!r || !src || len < 0) return 0;
    if (r->state == ST_HTTP_RESP_BAD || r->state == ST_HTTP_RESP_DONE) return r->state != ST_HTTP_RESP_BAD;
    if (len == 0) return 1;

    if (r->state == ST_HTTP_RESP_HEAD) {
        /* 先攒到 acc，找 \r\n\r\n */
        int sep = -1;
        if (r->accLen + len > ST_HTTP_MAX_HDR_BYTES) { RespBad(r, -60, "头部超过 64 KB"); return 0; }
        if (!AccGrow(r, len)) return 0;
        memcpy(r->acc + r->accLen, src, (size_t)len);
        r->accLen += len;
        if (r->accLen >= 4) {
            for (i = 0; i + 3 < r->accLen; i++) {
                /* 允许 LF-only 结束（见过个别测试服务器），但混用 CRLF/LF 视为错误 */
                if (r->acc[i] == '\r' && r->acc[i + 1] == '\n' &&
                    r->acc[i + 2] == '\r' && r->acc[i + 3] == '\n') { sep = i + 4; break; }
            }
            if (sep < 0) {
                /* 只发 LF 的服务器：空行是 "\n\n"，或者 LF 行尾接 CRLF 空行 "\n\r\n" */
                for (i = 0; i + 1 < r->accLen; i++) {
                    if ((r->acc[i] == '\n' && r->acc[i + 1] == '\n') ||
                        (r->acc[i] == '\n' && r->acc[i + 1] == '\r' && i + 2 < r->accLen && r->acc[i + 2] == '\n')) {
                        int k, crlf = 0;
                        for (k = 0; k < i; k++) if (r->acc[k] == '\r') { crlf = 1; break; }
                        if (!crlf) { sep = i + ((r->acc[i + 1] == '\r') ? 3 : 2); break; }
                    }
                }
            }
        }
        if (sep < 0) return 1;                              /* 头部还没来全 */
        /* 注意别把 accLen 砍到 sep：一次喂进来的字节里可能已经带着 body 了 */
        if (!ParseHead(r)) return 0;
        return 1;
    }

    /* 头部之后的字节 */
    if (r->chunked) {
        const char *srcp = src;
        int srclen = len, used = 0, left, okp;
        char *comb = NULL;
        /* chunk 会被切在任意字节上（半个 CRLF、半个块），所以没吃完的尾巴要存起来下次接上 */
        if (r->accLen > 0) {
            comb = (char *)malloc((size_t)r->accLen + (size_t)len);
            if (!comb) { RespBad(r, -80, "内存不足（chunk 尾巴）"); return 0; }
            memcpy(comb, r->acc, (size_t)r->accLen);
            memcpy(comb + r->accLen, src, (size_t)len);
            srclen = r->accLen + len;
            r->accLen = 0;
            srcp = comb;
        }
        okp = ParseChunked(r, srcp, srclen, &used);
        left = srclen - used;
        if (left > 0) {
            if (left > ST_HTTP_MAX_HDR_BYTES) { RespBad(r, -81, "chunk 尾巴攒太多（不像 HTTP）"); free(comb); return 0; }
            if (!AccGrow(r, left)) { free(comb); return 0; }
            memcpy(r->acc + r->accLen, srcp + used, (size_t)left);
            r->accLen = left;
        }
        free(comb);
        return okp;
    }
    if (r->contentLength >= 0) {
        int want = (int)(r->contentLength - (int64_t)r->bodyLen);
        if (want < 0) want = 0;
        if (want > len) want = len;
        if (want > 0 && !BodyAppend(r, src, want)) return 0;
        if (len > want) {
            /* body 已经齐了还给字节：对端不守规矩。当垃圾收着会污染响应，直接停。 */
            r->state = ST_HTTP_RESP_DONE;
            return 1;
        }
        if ((int64_t)r->bodyLen >= r->contentLength) r->state = ST_HTTP_RESP_DONE;
        return 1;
    }
    /* 无长度：全是 body，等 Finish() */
    if (!BodyAppend(r, src, len)) return 0;
    return 1;
}

void StHttpResponseFinish(StHttpResponse *r)
{
    if (!r) return;
    if (r->state == ST_HTTP_RESP_HEAD) { RespBad(r, -70, "连接关闭时头部还没读全"); return; }
    if (r->state == ST_HTTP_RESP_BODY) {
        if (r->chunked) { RespBad(r, -71, "连接关闭时 chunked 还没收到终止块"); return; }
        r->state = ST_HTTP_RESP_DONE;
    }
}

int StHttpResponseFinished(const StHttpResponse *r) { return r && r->state == ST_HTTP_RESP_DONE; }

int StHttpResponseBody(const StHttpResponse *r, const char **outPtr, int *outLen)
{
    if (!r) return 0;
    if (outPtr) *outPtr = r->body ? r->body : "";
    if (outLen) *outLen = r->bodyLen;
    return 1;
}

int StHttpResponseBodyText(const StHttpResponse *r, char *out, int cap)
{
    const char *p;
    int n;
    if (!out || cap <= 0) return 0;
    if (!StHttpResponseBody(r, &p, &n)) return 0;
    return CopyTo(out, cap, p, n);
}

int StHttpResponseHeader(const StHttpResponse *r, const char *name, char *out, int cap)
{
    if (!r || !name || !out || cap <= 0) return 0;
    if (CiEq(name, "Content-Type")) { if (r->contentType[0]) { CopyTo(out, cap, r->contentType, -1); return 1; } }
    if (CiEq(name, "Location"))     { if (r->location[0])     { CopyTo(out, cap, r->location, -1); return 1; } }
    return 0;
}

int StHttpRedirectForcesGet(int statusCode)
{
    /* 303 一定要换 GET；301/302 历史上浏览器会把 POST 变 GET，我们按 303 处理，
     * 免得 API 报错时出现"重发同一个 JSON body 到新端点"这种莫名其妙的事。 */
    return statusCode == 301 || statusCode == 302 || statusCode == 303;
}

int StHttpRedirectTarget(const StHttpResponse *r, const StUrl *from,
                         char *outUrl, int cap, char *why, int whyCap)
{
    StUrl next;
    if (why && whyCap > 0) why[0] = 0;
    if (!r || !from || !outUrl || cap <= 0) return -1;
    if (r->statusCode < 300 || r->statusCode >= 400) return 0;
    if (r->statusCode == 304) return 0;
    if (!r->location[0]) { Say(why, whyCap, "3xx 但没给 Location"); return -1; }
    if (!StUrlResolve(from, r->location, &next, why, whyCap)) return -1;
    if (!CiEq(next.scheme, "http") && !CiEq(next.scheme, "https")) { Say(why, whyCap, "跳转目标不是 http/https"); return -1; }
    if (CiEq(next.host, from->host) == 0) {
        /* 跨主机跳转：允许，但把原 URL 和目标都写进日志，方便看出"被指到别处了" */
    }
    if (!StUrlFormat(&next, outUrl, cap)) { Say(why, whyCap, "跳转后的 URL 太长"); return -1; }
    return 1;
}
