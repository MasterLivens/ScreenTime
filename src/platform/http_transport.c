/* 一次性 HTTP/HTTPS 取回 —— 见 http_transport.h。
 *
 * 平台差异只有两处：socket 头文件、以及 send/recv 的参数类型；TLS 一律 mbedTLS
 * （三平台同一份）。消息本身的解析在 core/http.c，这里只管"连过去、发字节、
 * 收字节、按超时和上限收着"。 */
#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <sys/socket.h>
#  include <netinet/in.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/http_transport.h"
#include "platform/platform.h"

#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"

typedef struct {
    mbedtls_net_context *fd;
    int64_t deadlineMs;
} IoCtx;

static void Say(char *why, int cap, const char *msg)
{
    if (why && cap > 0) { strncpy(why, msg, (size_t)(cap - 1)); why[cap - 1] = 0; }
}

static void TlsWhy(char *why, int cap, int code)
{
    char e[128];
    e[0] = 0;
    mbedtls_strerror(code, e, sizeof e);
    if (why && cap > 0) snprintf(why, (size_t)cap, "TLS: %d (%s)", code, e);
}

static void CopyStr(char *dst, int cap, const char *src)
{
    size_t n;
    if (!dst || cap <= 0) return;
    dst[0] = 0;
    if (!src) return;
    n = strlen(src);
    if (n > (size_t)(cap - 1)) n = (size_t)(cap - 1);
    memcpy(dst, src, n);
    dst[n] = 0;                       /* 用 memcpy + 显式长度，别让 strncpy 的截断语义招警告 */
}

void StHttpOptDefault(StHttpOpt *o)
{
    if (!o) return;
    memset(o, 0, sizeof *o);
    o->verifyPeer = 1;
    o->timeoutMs = 20000;
    o->maxRespBytes = 4 * 1024 * 1024;
}

/* "host:port" -> 两段。返回 0 = 不像样 */
static int SplitHostPort(const char *s, char *host, int hostCap, char *port, int portCap)
{
    const char *colon;
    int hlen;

    CopyStr(host, hostCap, NULL);
    CopyStr(port, portCap, NULL);
    if (!s || !*s) return 0;
    colon = strrchr(s, ':');
    if (!colon) { CopyStr(host, hostCap, s); CopyStr(port, portCap, "80"); return 1; }
    hlen = (int)(colon - s);
    if (hlen <= 0 || hlen >= hostCap) return 0;
    memcpy(host, s, (size_t)hlen);
    host[hlen] = 0;
    CopyStr(port, portCap, colon + 1);
    return port[0] != 0;
}

static int64_t NowMs(void) { return StNowMs(); }

/* 有界等待：分片轮询，好让外层看总超时 */
static int WaitReady(IoCtx *io, int wantRead)
{
    int64_t left = io->deadlineMs - NowMs();
    uint32_t want = (uint32_t)(wantRead ? MBEDTLS_NET_POLL_READ : MBEDTLS_NET_POLL_WRITE);
    int r;

    if (left <= 0) return 0;
    if (left > 3000) left = 3000;
    r = mbedtls_net_poll(io->fd, want, (uint32_t)left);
    if (r < 0) return 0;
    return (r & (int)want) != 0;
}

static int RawSend(IoCtx *io, const char *p, int n)
{
    while (n > 0) {
        int sent;
        if (!WaitReady(io, 0)) return 0;
#ifdef _WIN32
        sent = (int)send((SOCKET)io->fd->fd, p, n, 0);
#else
        sent = (int)send(io->fd->fd, p, (size_t)n, 0);
#endif
        if (sent <= 0) return 0;
        p += sent;
        n -= sent;
    }
    return 1;
}

/* >0 字节数，0 = 对端关闭，-1 = 出错或超时 */
static int RawRecv(IoCtx *io, char *p, int cap)
{
    int n;
    if (!WaitReady(io, 1)) return -1;
#ifdef _WIN32
    n = (int)recv((SOCKET)io->fd->fd, p, cap, 0);
#else
    n = (int)recv(io->fd->fd, p, (size_t)cap, 0);
#endif
    if (n == 0) return 0;
    if (n < 0) return -1;
    return n;
}

/* mbedTLS 的 BIO：包一层超时，不然对端不回就把线程钉死 */
static int BioSend(void *p, const unsigned char *buf, size_t len)
{
    IoCtx *io = (IoCtx *)p;
    if (!WaitReady(io, 0)) return MBEDTLS_ERR_NET_SEND_FAILED;
#ifdef _WIN32
    return (int)send((SOCKET)io->fd->fd, (const char *)buf, (int)len, 0);
#else
    return (int)send(io->fd->fd, buf, len, 0);
#endif
}

static int BioRecv(void *p, unsigned char *buf, size_t len)
{
    IoCtx *io = (IoCtx *)p;
    if (!WaitReady(io, 1)) return MBEDTLS_ERR_NET_RECV_FAILED;
#ifdef _WIN32
    return (int)recv((SOCKET)io->fd->fd, (char *)buf, (int)len, 0);
#else
    return (int)recv(io->fd->fd, buf, len, 0);
#endif
}

/* 代理对 CONNECT 的回应：读到空行为止，状态码必须 2xx */
static int TunnelOk(IoCtx *io, char *buf, int cap, char *why, int whyCap)
{
    int used = 0, n;
    const char *sp;
    int code;

    while (used + 1 < cap) {
        n = RawRecv(io, buf + used, cap - used - 1);
        if (n <= 0) break;
        used += n;
        buf[used] = 0;
        if (strstr(buf, "\r\n\r\n") || strstr(buf, "\n\n")) break;
    }
    if (used < 12) { Say(why, whyCap, "代理没答 CONNECT"); return 0; }
    if (strncmp(buf, "HTTP/1.", 7) != 0) { Say(why, whyCap, "代理的 CONNECT 回应不是 HTTP"); return 0; }
    sp = strchr(buf, ' ');
    code = sp ? atoi(sp + 1) : 0;
    if (code < 200 || code >= 300) {
        if (why && whyCap > 0) snprintf(why, (size_t)whyCap, "代理拒绝 CONNECT（HTTP %d）", code);
        return 0;
    }
    return 1;
}

int StHttpFetch(const char *urlUtf8, const char *method,
                const StHttpHeader *hdrs, int hdrCount,
                const void *body, int bodyLen,
                const StHttpOpt *optIn,
                StHttpResponse *resp, char *why, int whyCap)
{
    StHttpOpt opt;
    StUrl url;
    mbedtls_net_context fd;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    IoCtx io;
    int64_t deadline;
    int isTls, useProxy, ret, ok = 0, handshaken = 0, fedAny = 0;
    char *req = NULL;
    int reqLen, reqCap;
    char rbuf[8192];
    char connectHost[ST_URL_HOST_MAX], connectPort[16];

    if (why && whyCap > 0) why[0] = 0;
    if (!urlUtf8 || !resp || !method) { Say(why, whyCap, "参数为空"); return 0; }

    StHttpOptDefault(&opt);
    if (optIn) {
        opt = *optIn;
        if (opt.timeoutMs <= 0) opt.timeoutMs = 20000;
        if (opt.maxRespBytes <= 0) opt.maxRespBytes = 4 * 1024 * 1024;
    }
    if (bodyLen < 0) bodyLen = 0;

    /* 先 Init：调用方无论成败都会 StHttpResponseFree(resp)，这里要是提前返回而没
       Init，它就变成 free 未初始化的指针 —— macOS 上 CI 就是这么 SEGFAULT 的。 */
    StHttpResponseInit(resp);

    if (!StUrlParse(urlUtf8, &url, why, whyCap)) return 0;
    isTls = StUrlIsTls(&url);
    useProxy = (opt.proxyUtf8 && *opt.proxyUtf8);
    deadline = NowMs() + (int64_t)opt.timeoutMs;

    if (useProxy) {
        if (!SplitHostPort(opt.proxyUtf8, connectHost, sizeof connectHost,
                           connectPort, sizeof connectPort)) {
            Say(why, whyCap, "代理地址不对（要 host:port）");
            return 0;
        }
    } else {
        CopyStr(connectHost, sizeof connectHost, url.host);
        snprintf(connectPort, sizeof connectPort, "%d", StUrlEffectivePort(&url));
    }

    mbedtls_net_init(&fd);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&ca);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_entropy_init(&entropy);

    /* 注意：mbedTLS 的 connect 是阻塞的 —— DNS 和 TCP 握手本身没有界，界住的是之后的读写。
       要界住 connect 得自己写非阻塞 connect；产品侧靠"出网都在工作线程"保证界面不冻结。 */
    ret = mbedtls_net_connect(&fd, connectHost, connectPort, MBEDTLS_NET_PROTO_TCP);
    if (ret != 0) {
        if (why && whyCap > 0)
            snprintf(why, (size_t)whyCap, "连不上 %s:%s（%d）", connectHost, connectPort, ret);
        goto done;
    }
    io.fd = &fd;
    io.deadlineMs = deadline;

    if (isTls && useProxy) {
        char cline[ST_URL_HOST_MAX + 96];
        int len = snprintf(cline, sizeof cline,
                           "CONNECT %s:%d HTTP/1.1\r\nHost: %s:%d\r\n\r\n",
                           url.host, StUrlEffectivePort(&url), url.host, StUrlEffectivePort(&url));
        if (len <= 0 || len >= (int)sizeof cline) { Say(why, whyCap, "CONNECT 请求拼不出来"); goto done; }
        if (!RawSend(&io, cline, len)) { Say(why, whyCap, "发 CONNECT 到代理失败"); goto done; }
        if (!TunnelOk(&io, rbuf, sizeof rbuf, why, whyCap)) goto done;
    }

    if (isTls) {
        ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, NULL, 0);
        if (ret != 0) { TlsWhy(why, whyCap, ret); goto done; }
        ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                          MBEDTLS_SSL_TRANSPORT_STREAM,
                                          MBEDTLS_SSL_PRESET_DEFAULT);
        if (ret != 0) { TlsWhy(why, whyCap, ret); goto done; }

        if (opt.verifyPeer) {
            if (!opt.caFileUtf8 || !*opt.caFileUtf8) {
                /* mbedTLS 不读系统信任库。要校验就必须给 CA 文件 —— 这里不能"没配就放行"，
                   放行等于没有证书校验，那种 bug 只在个别机器上出现，最难查。 */
                Say(why, whyCap, "要校验证书但没给 CA 文件（mbedTLS 不读系统信任库）");
                goto done;
            }
            ret = mbedtls_x509_crt_parse_file(&ca, opt.caFileUtf8);
            if (ret != 0) {
                if (why && whyCap > 0) snprintf(why, (size_t)whyCap, "CA 文件读不了（%d）", ret);
                goto done;
            }
            mbedtls_ssl_conf_ca_chain(&conf, &ca, NULL);
            mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
        } else {
            mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        }
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
        ret = mbedtls_ssl_setup(&ssl, &conf);
        if (ret != 0) { TlsWhy(why, whyCap, ret); goto done; }
        ret = mbedtls_ssl_set_hostname(&ssl, url.host);   /* SNI + 域名校验 */
        if (ret != 0) { TlsWhy(why, whyCap, ret); goto done; }
        mbedtls_ssl_set_bio(&ssl, &io, BioSend, BioRecv, NULL);

        for (;;) {
            ret = mbedtls_ssl_handshake(&ssl);
            if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) break;
            if (NowMs() > deadline) break;
        }
        if (ret != 0) { TlsWhy(why, whyCap, ret); goto done; }
        handshaken = 1;
    }

    /* 明文走代理：请求行要绝对形式；其余（含 https 走代理的 CONNECT 隧道）用 origin-form */
    reqCap = 8192 + bodyLen;
    req = (char *)malloc((size_t)reqCap);
    if (!req) { Say(why, whyCap, "内存不够拼请求"); goto done; }
    reqLen = StHttpBuildRequestEx(req, reqCap, &url, method, hdrs, hdrCount, body, bodyLen,
                                  (!isTls && useProxy) ? 1 : 0);
    if (reqLen <= 0) { Say(why, whyCap, "请求拼不出来（头太大或有非法字符）"); goto done; }

    if (isTls) {
        int off = 0;
        while (off < reqLen) {
            ret = mbedtls_ssl_write(&ssl, (const unsigned char *)req + off, (size_t)(reqLen - off));
            if (ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (ret <= 0) { TlsWhy(why, whyCap, ret); goto done; }
            off += ret;
        }
    } else if (!RawSend(&io, req, reqLen)) {
        Say(why, whyCap, "发请求失败");
        goto done;
    }

    /* 收 */
    for (;;) {
        if (NowMs() > deadline) { Say(why, whyCap, "等响应超时"); goto done; }
        if (isTls) {
            ret = mbedtls_ssl_read(&ssl, (unsigned char *)rbuf, sizeof rbuf);
            if (ret == MBEDTLS_ERR_SSL_WANT_READ) continue;
            if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ||
                ret == 0 || ret == MBEDTLS_ERR_SSL_CONN_EOF) {
                StHttpResponseFinish(resp);
                break;
            }
            if (ret < 0) { TlsWhy(why, whyCap, ret); goto done; }
        } else {
            ret = RawRecv(&io, rbuf, (int)sizeof rbuf);
            if (ret == 0) { StHttpResponseFinish(resp); break; }
            if (ret < 0) { Say(why, whyCap, "读响应失败或超时"); goto done; }
        }
        fedAny = 1;
        if (!StHttpResponseFeed(resp, rbuf, ret)) {
            if (why && whyCap > 0 && resp->errorText[0]) CopyStr(why, whyCap, resp->errorText);
            else if (resp->state == ST_HTTP_RESP_BAD) Say(why, whyCap, "响应不是合法的 HTTP");
            else Say(why, whyCap, "响应超出大小上限");
            goto done;
        }
        if (resp->bodyLen > opt.maxRespBytes) { Say(why, whyCap, "响应太大"); goto done; }
        if (StHttpResponseFinished(resp)) break;
    }

    if (!fedAny) { Say(why, whyCap, "对端一个字节都没回"); goto done; }
    ok = 1;

done:
    if (handshaken) mbedtls_ssl_close_notify(&ssl);
    if (req) free(req);
    mbedtls_net_free(&fd);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&ca);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    return ok;
}
