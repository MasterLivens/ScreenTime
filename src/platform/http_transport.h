#ifndef ST_PLATFORM_HTTP_TRANSPORT_H
#define ST_PLATFORM_HTTP_TRANSPORT_H

/*
 * 一次性 HTTP/HTTPS 取回（P3b）。三平台同一份实现：socket + mbedTLS，没有
 * libcurl，也没有 WinHTTP/SChannel 分叉。消息的解析在 src/core/http.c，这里只
 * 负责"连过去、发字节、收字节、按超时和上限收着"。
 *
 * 为什么自己写：产品只有两个出网口（拉模型列表、发截图识别），但跨平台最怕的
 * 就是"Windows 用系统 TLS、Linux 用 OpenSSL"这种两套实现 —— 证书链、超时、
 * 代理语义都会在边界上不一样，出问题最难查。一份实现才敢声称跨平台。
 */

#include "core/http.h"

typedef struct {
    const char *caFileUtf8;   /* 自带的 CA bundle（PEM）。NULL = 用内置/不加载 */
    int   verifyPeer;         /* 0 = 跳过证书校验（只给内网自签用，调用方必须写日志） */
    int   timeoutMs;          /* 连接 + 发送 + 读取的总超时（从 connect 前开始算） */
    int   maxRespBytes;       /* body 上限，超了就是协议错误 */
    const char *proxyUtf8;    /* "host:port"，NULL = 直连。https 走 CONNECT 隧道 */
} StHttpOpt;

/*
 * 1 = 拿到一个完整响应（resp 里已解析好，状态码/body 都在），0 = 失败（why 里是人话）。
 * resp 由调用方 Init，本函数只往里喂字节；调用方负责 Free。
 */
int StHttpFetch(const char *urlUtf8, const char *method,
                const StHttpHeader *hdrs, int hdrCount,
                const void *body, int bodyLen,
                const StHttpOpt *opt,
                StHttpResponse *resp, char *why, int whyCap);

/* 默认可读性更好的默认值（超时 20s、body 上限 4 MB、校验证书） */
void StHttpOptDefault(StHttpOpt *o);

#endif /* ST_PLATFORM_HTTP_TRANSPORT_H */
