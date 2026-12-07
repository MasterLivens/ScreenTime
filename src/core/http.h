#ifndef ST_CORE_HTTP_H
#define ST_CORE_HTTP_H

/*
 * HTTP/1.1 message layer (P3b). Platform-free on purpose: no socket, no TLS,
 * no windows.h - the platform layer feeds bytes in and asks for request bytes
 * out. That keeps the part that actually causes bugs (parsing, framing,
 * redirects) testable on all three OSes without a network.
 *
 * Deliberately small: this is a client for one API server, not a web server.
 * No chunked *request* bodies, no HTTP/2, no Basic auth (callers pass an
 * Authorization header themselves - Bearer is what these APIs use).
 */

#include <stdint.h>
#include <stddef.h>

#define ST_URL_SCHEME_MAX  8
#define ST_URL_HOST_MAX    256
#define ST_URL_PATH_MAX    1024
#define ST_URL_MAX         (ST_URL_SCHEME_MAX + ST_URL_HOST_MAX + ST_URL_PATH_MAX + 16)
#define ST_HTTP_HDR_NAME_MAX  64
#define ST_HTTP_HDR_VAL_MAX   512
#define ST_HTTP_MAX_HEADERS   64
#define ST_HTTP_MAX_HDR_BYTES (64 * 1024)   /* 头部总共最多 64 KB */
#define ST_HTTP_MAX_BODY      (32 * 1024 * 1024)  /* 防对端吐超大 body 撑爆内存 */

typedef struct {
    char scheme[ST_URL_SCHEME_MAX];   /* "http" | "https" */
    char host[ST_URL_HOST_MAX];       /* 已去掉 [ ] 和末尾点，IDN 不处理（要 ASCII host） */
    int  port;                        /* 0 = 用该 scheme 默认端口 */
    char path[ST_URL_PATH_MAX];       /* path + query，一定以 '/' 开头 */
} StUrl;

/* 1=解析成功。失败时 why 里给人话说明（进日志，别只返回码）。 */
int StUrlParse(const char *url, StUrl *out, char *why, int whyCap);
int StUrlIsTls(const StUrl *u);
int StUrlEffectivePort(const StUrl *u);
/* Host 头：默认端口不写出来（http://host:80 -> "host"），非默认写全。 */
int StUrlHostHeader(const StUrl *u, char *out, int cap);
/* Location 可能是相对的（"Location: /v2/x"、"?page=2"、"../y"）：解析成绝对 URL。 */
int StUrlResolve(const StUrl *base, const char *ref, StUrl *out, char *why, int whyCap);
/* 拼回绝对 URL（进日志用） */
int StUrlFormat(const StUrl *u, char *out, int cap);

/* ---------------- request ---------------- */

typedef struct {
    const char *name;
    const char *value;
} StHttpHeader;

/* 拼出完整请求（含 \r\n\r\n 与 body）。返回字节数，<=0 表示失败（多半是超限或
 * header 里带 CR/LF —— 那是请求走私的入口，必须直接拒）。 */
int StHttpBuildRequest(char *out, int cap, const StUrl *u, const char *method,
                       const StHttpHeader *hdrs, int hdrCount,
                       const void *body, int bodyLen);

/* 同上，但 absoluteUri=1 时请求行用绝对形式（"GET http://host/v1/x HTTP/1.1"）——
 * 明文 HTTP 走代理必须这样（RFC 9112 5.3.2）。https 走代理是 CONNECT 隧道，不用这个。 */
int StHttpBuildRequestEx(char *out, int cap, const StUrl *u, const char *method,
                         const StHttpHeader *hdrs, int hdrCount,
                         const void *body, int bodyLen, int absoluteUri);

/* header 值里出现 CR/LF/NUL 就是注入，返回 0 */
int StHttpHeaderValueSafe(const char *value);

/* ---------------- response（增量解析） ---------------- */

typedef enum {
    ST_HTTP_RESP_HEAD = 0,   /* 还没读完整状态行+头部 */
    ST_HTTP_RESP_BODY,       /* 头部齐了，body 还在来 */
    ST_HTTP_RESP_DONE,       /* 一个完整响应（含 chunked 终止块） */
    ST_HTTP_RESP_BAD         /* 协议错误，别再喂了 */
} StHttpRespState;

typedef struct {
    int   statusCode;
    char  reason[64];
    char  contentType[ST_HTTP_HDR_VAL_MAX];
    char  location[ST_URL_MAX];
    int   keepAlive;         /* Connection: close -> 0 */
    int   chunked;
    int64_t contentLength;   /* -1 = 没给（body 到连接关闭为止） */

    StHttpRespState state;
    int   errorCode;         /* 诊断用 */
    char  errorText[128];

    /* 内部状态（不是给你读的） */
    char  *acc;              /* 头部字节缓冲 */
    int    accLen, accCap;
    char  *body;
    int    bodyLen, bodyCap;
    int    chunkStage;       /* 0=size 行, 1=数据, 2=数据后的 CRLF, 3=trailer */
    int64_t chunkLeft;
    int    headerCount;
} StHttpResponse;

void StHttpResponseInit(StHttpResponse *r);
void StHttpResponseFree(StHttpResponse *r);
/* 喂任意长度字节。返回 1=正常，0=协议错误（r->state == ST_HTTP_RESP_BAD）。 */
int  StHttpResponseFeed(StHttpResponse *r, const void *bytes, int len);
/* 对端关闭连接：如果 body 是"读到 EOF 为止"，这时候才算 DONE。 */
void StHttpResponseFinish(StHttpResponse *r);
int  StHttpResponseFinished(const StHttpResponse *r);
/* body 字节（不保证 \0 结尾；用 StHttpResponseBodyText 拿安全副本） */
int  StHttpResponseBody(const StHttpResponse *r, const char **outPtr, int *outLen);
/* 把 body 拷到调用者的缓冲（一定 \0 结尾，装不下就截断并返回 0） */
int  StHttpResponseBodyText(const StHttpResponse *r, char *out, int cap);
/* 按名字取头部值（大小写不敏感），返回 1=找到 */
int  StHttpResponseHeader(const StHttpResponse *r, const char *name, char *out, int cap);

/* 3xx 跳转策略：返回 1（可跟随，outUrl 是新 URL）、0（不是跳转）、-1（跳转但没法跟） */
/* 301/302/303：跟进时要把方法换成 GET（否则可能把 POST body 重发到新端点） */
int StHttpRedirectForcesGet(int statusCode);

int StHttpRedirectTarget(const StHttpResponse *r, const StUrl *from,
                         char *outUrl, int cap, char *why, int whyCap);

#endif /* ST_CORE_HTTP_H */
