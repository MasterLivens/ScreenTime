/* 传输层端到端测试（P3b）：StHttpFetch 打在同一个进程里起的小服务器上。
 *
 * 覆盖：明文 + Content-Length、明文 + chunked、超时必须报错、明文走代理（请求行
 * 要绝对形式）、https 带 CA、https 不给 CA 必须拒、https 显式跳过校验、
 * https 走 CONNECT 隧道。全部在 127.0.0.1，CI 不需要外网。 */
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

#include "tinytest.h"
#include "tls_fixture_pem.h"

#include "platform/platform.h"
#include "platform/http_transport.h"
#include "core/http.h"

#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"

#define kBody "{\"data\":[{\"id\":\"gpt-x\"},{\"id\":\"gpt-y\"}]}"
#define kChunkBody "{\"ok\":true,\"n\":42}"

enum { M_NORMAL, M_CHUNKED, M_SILENT, M_PROXY_ABS, M_CONNECT };

typedef struct {
    int tls;                  /* 直接 https 时用 TLS */
    int mode;
    int port;                 /* 绑定后回填，主线程自旋等这个 */
    int done;
    char req[4096];           /* 服务器看到的请求（前 4 KB） */
} Srv;

static int Poll2(mbedtls_net_context *fd, int wantRead)
{
    int r = mbedtls_net_poll(fd, (uint32_t)(wantRead ? MBEDTLS_NET_POLL_READ : MBEDTLS_NET_POLL_WRITE), 5000);
    return (r >= 0 && (r & (wantRead ? MBEDTLS_NET_POLL_READ : MBEDTLS_NET_POLL_WRITE))) ? 1 : 0;
}

static int SSend(mbedtls_net_context *fd, const char *s)
{
    int n = (int)strlen(s), off = 0;
    while (off < n) {
        int w;
        if (!Poll2(fd, 0)) return 0;
#ifdef _WIN32
        w = (int)send((SOCKET)fd->fd, s + off, n - off, 0);
#else
        w = (int)send(fd->fd, s + off, (size_t)(n - off), 0);
#endif
        if (w <= 0) return 0;
        off += w;
    }
    return 1;
}

static int SRecv(mbedtls_net_context *fd, char *buf, int cap)
{
    if (!Poll2(fd, 1)) return -1;
#ifdef _WIN32
    return (int)recv((SOCKET)fd->fd, buf, cap, 0);
#else
    return (int)recv(fd->fd, buf, (size_t)cap, 0);
#endif
}

static int TSend(mbedtls_ssl_context *ssl, const char *s)
{
    int n = (int)strlen(s), off = 0;
    while (off < n) {
        int w = mbedtls_ssl_write(ssl, (const unsigned char *)s + off, (size_t)(n - off));
        if (w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (w <= 0) return 0;
        off += w;
    }
    return 1;
}

static int TRecv(mbedtls_ssl_context *ssl, char *buf, int cap)
{
    int r = mbedtls_ssl_read(ssl, (unsigned char *)buf, (size_t)cap);
    if (r == MBEDTLS_ERR_SSL_WANT_READ) return 0;
    return r;
}

/* 读请求到空行；明文走 fd，TLS 走 ssl */
static int ReadReq(mbedtls_net_context *fd, mbedtls_ssl_context *ssl, char *out, int cap)
{
    int used = 0;
    for (;;) {
        int n = ssl ? TRecv(ssl, out + used, cap - used - 1) : SRecv(fd, out + used, cap - used - 1);
        if (n < 0) return used;
        if (n == 0) { if (used) return used; continue; }
        used += n;
        out[used] = 0;
        if (strstr(out, "\r\n\r\n") || strstr(out, "\n\n")) return used;
        if (used + 1 >= cap) return used;
    }
}

static void Respond(int tls, mbedtls_net_context *fd, mbedtls_ssl_context *ssl, int mode)
{
    char resp[1024];
    if (mode == M_CHUNKED) {
        snprintf(resp, sizeof resp,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n"
                 "8\r\n{\"ok\":tr\r\n" "6\r\nue,\"n\"\r\n" "4\r\n:42}\r\n" "0\r\n\r\n");
    } else {
        snprintf(resp, sizeof resp,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n%s",
                 (int)strlen(kBody), kBody);
    }
    (void)mode;
    if (tls) (void)TSend(ssl, resp);
    else (void)SSend(fd, resp);
}

static int SrvThread(void *arg)
{
    Srv *s = (Srv *)arg;
    mbedtls_net_context listener, cli;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt crt;
    mbedtls_pk_context key;
    mbedtls_entropy_context ent;
    mbedtls_ctr_drbg_context drbg;
    int ret;
    int useTls = s->tls;
    int plainAfterConnect = 0;                 /* CONNECT 之后再升 TLS */

    mbedtls_net_init(&listener);
    mbedtls_net_init(&cli);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&crt);
    mbedtls_pk_init(&key);
    mbedtls_entropy_init(&ent);
    mbedtls_ctr_drbg_init(&drbg);

    if (mbedtls_net_bind(&listener, "127.0.0.1", "0", MBEDTLS_NET_PROTO_TCP) != 0) { s->done = 1; return 1; }
    {
        struct sockaddr_in addr;
        socklen_t len = sizeof addr;
        if (getsockname(listener.fd, (struct sockaddr *)&addr, &len) != 0) { s->done = 1; return 1; }
        s->port = ntohs(addr.sin_port);
    }

    if (mbedtls_net_accept(&listener, &cli, NULL, 0, NULL) != 0) { s->done = 1; return 1; }

    if (s->mode == M_SILENT) { StSleepMs(2500); goto out; }   /* 故意不回字节，测客户端超时 */

    if (!useTls) {
        ReadReq(&cli, NULL, s->req, sizeof s->req);
        Respond(0, &cli, NULL, s->mode);
        goto out;
    }

    /* 直接 https：先握手，再读请求 */
    if (mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, NULL, 0) != 0) goto out;
    if (mbedtls_x509_crt_parse(&crt, (const unsigned char *)kServerCertPem,
                               sizeof kServerCertPem) != 0) goto out;
    if (mbedtls_pk_parse_key(&key, (const unsigned char *)kServerKeyPem,
                             sizeof kServerKeyPem, NULL, 0, NULL, NULL) != 0) goto out;
    if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) goto out;
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
    if (mbedtls_ssl_setup(&ssl, &conf) != 0) goto out;
    mbedtls_ssl_set_bio(&ssl, &cli, mbedtls_net_send, mbedtls_net_recv, NULL);
    if (mbedtls_ssl_conf_own_cert(&conf, &crt, &key) != 0) goto out;

    if (s->mode == M_CONNECT) {
        /* 代理语义：先收 CONNECT，答 200，再在同一 socket 上握手 */
        plainAfterConnect = 1;
        ReadReq(&cli, NULL, s->req, sizeof s->req);
        if (!SSend(&cli, "HTTP/1.1 200 Connection established\r\n\r\n")) goto out;
        s->req[sizeof s->req - 1] = 0;
        memset(s->req, 0, sizeof s->req);      /* 清空，留 TLS 里的真请求 */
        (void)plainAfterConnect;
    }

    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) goto out;
    }
    ReadReq(&cli, &ssl, s->req, sizeof s->req);
    Respond(1, &cli, &ssl, s->mode);

out:
    if (mbedtls_ssl_is_handshake_over(&ssl)) mbedtls_ssl_close_notify(&ssl);
    mbedtls_net_free(&cli);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&crt);
    mbedtls_pk_free(&key);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&ent);
    s->done = 1;
    return 0;
}

static int StartSrv(Srv *s, StThread *th)
{
    int waited = 0;
    *th = StThreadStart(SrvThread, s);
    if (!*th) return 0;
    while (s->port == 0 && waited < 4000) { StSleepMs(10); waited += 10; }
    return s->port != 0;
}

static void WriteCaFile(const char *path)
{
    StFileWriteAtomic(path, kServerCertPem, (int)strlen(kServerCertPem));
}

void NetFetchTestsRun(void)
{
    Srv srv;
    StThread th;
    char url[512], svc[16], why[256], caPath[512];
    StHttpResponse resp;
    StHttpOpt opt;
    const char *body;
    int blen;

    /* ---- 1) 明文 + Content-Length ---- */
    memset(&srv, 0, sizeof srv);
    srv.mode = M_NORMAL;
    TT_OK(StartSrv(&srv, &th), "起明文服务器");
    if (srv.port == 0) return;
    snprintf(url, sizeof url, "http://127.0.0.1:%d/v1/models", srv.port);
    {
        StHttpHeader h[2];
        h[0].name = "Authorization"; h[0].value = "Bearer sk-test";
        h[1].name = "Accept";        h[1].value = "application/json";
        StHttpOptDefault(&opt);
        opt.timeoutMs = 6000;
        TT_EQI(StHttpFetch(url, "GET", h, 2, NULL, 0, &opt, &resp, why, sizeof why), 1, "明文取回应成功");
        TT_EQI(resp.statusCode, 200, "状态码 200");
        StHttpResponseBody(&resp, &body, &blen);
        TT_EQI(blen, (int)strlen(kBody), "body 长度对");
        TT_OK(body && memcmp(body, kBody, (size_t)blen) == 0, "body 内容对");
        {
            char ct[128];
            TT_EQI(StHttpResponseHeader(&resp, "Content-Type", ct, sizeof ct), 1, "头部按名字取（大小写不敏感）");
            TT_OK(strstr(ct, "json") != NULL, "Content-Type 是 json");
        }
        TT_OK(strstr(srv.req, "GET /v1/models HTTP/1.1") != NULL, "服务器看到 origin-form 请求行");
        TT_OK(strstr(srv.req, "Authorization: Bearer sk-test") != NULL, "服务器看到 Authorization");
        TT_OK(strstr(srv.req, "Accept-Encoding: identity") != NULL, "服务器看到 identity（我们不解压）");
        snprintf(svc, sizeof svc, "127.0.0.1:%d", srv.port);
        {
            char hh[64];
            snprintf(hh, sizeof hh, "Host: %s", svc);
            TT_OK(strstr(srv.req, hh) != NULL, "Host 头带非默认端口");
        }
        StHttpResponseFree(&resp);
    }
    StThreadJoin(th, 5000);

    /* ---- 2) 明文 + chunked ---- */
    memset(&srv, 0, sizeof srv);
    srv.mode = M_CHUNKED;
    TT_OK(StartSrv(&srv, &th), "起 chunked 服务器");
    if (srv.port == 0) return;
    snprintf(url, sizeof url, "http://127.0.0.1:%d/v1/chat", srv.port);
    StHttpOptDefault(&opt);
    opt.timeoutMs = 6000;
    TT_EQI(StHttpFetch(url, "POST", NULL, 0, "{\"m\":\"hi\"}", 10, &opt, &resp, why, sizeof why), 1,
           "chunked 取回应成功");
    StHttpResponseBody(&resp, &body, &blen);
    TT_OK(body && blen == (int)strlen(kChunkBody) && memcmp(body, kChunkBody, (size_t)blen) == 0,
          "chunked 拼回来的 body 一字不差");
    StHttpResponseFree(&resp);
    StThreadJoin(th, 5000);

    /* ---- 3) 对端不回字节 -> 必须超时，不能挂死 ---- */
    memset(&srv, 0, sizeof srv);
    srv.mode = M_SILENT;
    TT_OK(StartSrv(&srv, &th), "起静默服务器");
    if (srv.port == 0) return;
    /* join 超时的话线程还在跑，而 srv 是栈上的 —— 下面每个 join 都给足时间 */
    snprintf(url, sizeof url, "http://127.0.0.1:%d/v1/slow", srv.port);
    StHttpOptDefault(&opt);
    opt.timeoutMs = 900;
    {
        int64_t t0 = StNowMs();
        int ok = StHttpFetch(url, "GET", NULL, 0, NULL, 0, &opt, &resp, why, sizeof why);
        int64_t dt = StNowMs() - t0;
        TT_EQI(ok, 0, "静默服务器必须失败");
        TT_OK(why[0] != 0, "失败要给人话说明");
        TT_OK(dt < 3000, "超时要在超时时间内回来，不是挂死");
        StHttpResponseFree(&resp);
    }
    StThreadJoin(th, 9000);

    /* ---- 4) 明文走代理：请求行必须是绝对形式 ---- */
    memset(&srv, 0, sizeof srv);
    srv.mode = M_PROXY_ABS;
    TT_OK(StartSrv(&srv, &th), "起假代理");
    if (srv.port == 0) return;
    snprintf(url, sizeof url, "http://example.invalid/v1/models?x=1");
    StHttpOptDefault(&opt);
    opt.timeoutMs = 6000;
    snprintf(svc, sizeof svc, "127.0.0.1:%d", srv.port);
    opt.proxyUtf8 = svc;
    TT_EQI(StHttpFetch(url, "GET", NULL, 0, NULL, 0, &opt, &resp, why, sizeof why), 1,
           "明文走代理应成功");
    TT_EQI(resp.statusCode, 200, "代理路径状态码 200");
    TT_OK(strstr(srv.req, "GET http://example.invalid/v1/models?x=1 HTTP/1.1") != NULL,
          "明文走代理的请求行是绝对形式（RFC 9112 5.3.2）");
    StHttpResponseFree(&resp);
    StThreadJoin(th, 5000);

    /* ---- 5) https 带 CA ---- */
    memset(&srv, 0, sizeof srv);
    srv.tls = 1;
    srv.mode = M_NORMAL;
    TT_OK(StartSrv(&srv, &th), "起 TLS 服务器");
    if (srv.port == 0) return;
    snprintf(caPath, sizeof caPath, "%s", "st_net_ca.pem");
    WriteCaFile(caPath);
    snprintf(url, sizeof url, "https://localhost:%d/v1/models", srv.port);
    StHttpOptDefault(&opt);
    opt.timeoutMs = 8000;
    opt.caFileUtf8 = caPath;
    TT_EQI(StHttpFetch(url, "GET", NULL, 0, NULL, 0, &opt, &resp, why, sizeof why), 1,
           "https 带 CA 应握手成功");
    TT_EQI(resp.statusCode, 200, "https 状态码 200");
    StHttpResponseFree(&resp);
    StThreadJoin(th, 9000);

    /* ---- 6) https 要校验但不给 CA：必须拒，不能"默认放行" ---- */
    memset(&srv, 0, sizeof srv);
    srv.tls = 1;
    srv.mode = M_NORMAL;
    TT_OK(StartSrv(&srv, &th), "起 TLS 服务器（反例）");
    if (srv.port == 0) return;
    snprintf(url, sizeof url, "https://localhost:%d/v1/models", srv.port);
    StHttpOptDefault(&opt);
    opt.timeoutMs = 8000;
    opt.caFileUtf8 = NULL;
    TT_EQI(StHttpFetch(url, "GET", NULL, 0, NULL, 0, &opt, &resp, why, sizeof why), 0,
           "要校验却没 CA 必须失败");
    TT_OK(why[0] != 0, "反例也要给人话说明");
    StHttpResponseFree(&resp);
    StThreadJoin(th, 9000);

    /* ---- 7) https 显式跳过校验（内网自签的口子，产品配置里有） ---- */
    memset(&srv, 0, sizeof srv);
    srv.tls = 1;
    srv.mode = M_NORMAL;
    TT_OK(StartSrv(&srv, &th), "起 TLS 服务器（跳过校验）");
    if (srv.port == 0) return;
    snprintf(url, sizeof url, "https://localhost:%d/v1/models", srv.port);
    StHttpOptDefault(&opt);
    opt.timeoutMs = 8000;
    opt.verifyPeer = 0;
    TT_EQI(StHttpFetch(url, "GET", NULL, 0, NULL, 0, &opt, &resp, why, sizeof why), 1,
           "显式跳过校验时应能连上");
    StHttpResponseFree(&resp);
    StThreadJoin(th, 9000);

    /* ---- 8) https 走代理：CONNECT 隧道 ---- */
    memset(&srv, 0, sizeof srv);
    srv.tls = 1;
    srv.mode = M_CONNECT;
    TT_OK(StartSrv(&srv, &th), "起 CONNECT 代理");
    if (srv.port == 0) return;
    snprintf(url, sizeof url, "https://localhost:%d/v1/tunneled", srv.port);
    snprintf(svc, sizeof svc, "127.0.0.1:%d", srv.port);
    StHttpOptDefault(&opt);
    opt.timeoutMs = 8000;
    opt.caFileUtf8 = caPath;
    opt.proxyUtf8 = svc;
    TT_EQI(StHttpFetch(url, "GET", NULL, 0, NULL, 0, &opt, &resp, why, sizeof why), 1,
           "https 走 CONNECT 隧道应成功");
    TT_EQI(resp.statusCode, 200, "隧道里的状态码 200");
    TT_OK(strstr(srv.req, "GET /v1/tunneled HTTP/1.1") != NULL, "隧道里是 origin-form（TLS 里面）");
    StHttpResponseFree(&resp);
    StThreadJoin(th, 9000);

    StFileDelete(caPath);

#ifdef ST_CA_BUNDLE_PATH
    /* 随包发布的 CA bundle：必须能被 mbedTLS 解析，而且别是半个文件 */
    {
        mbedtls_x509_crt bundle;
        mbedtls_x509_crt_init(&bundle);
        TT_EQI(mbedtls_x509_crt_parse_file(&bundle, ST_CA_BUNDLE_PATH), 0,
               "随包的 ca/cacert.pem 必须能解析");
        TT_OK(bundle.next != NULL, "CA bundle 里至少要有证书（不是空/截断文件）");
        mbedtls_x509_crt_free(&bundle);
    }
#endif
}
