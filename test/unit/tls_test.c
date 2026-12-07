/* TLS 冒烟测试（P3b 第一步）：用仓库里 vendor 的 mbedTLS 在 127.0.0.1 上做
 * 一次真的握手（同一进程里服务端 + 客户端），再确认"证书链不认 / 域名不对"必须失败。
 *
 * 为什么要这条：HTTPS 换实现最容易出的事故不是编不过，而是"校验其实被关掉了"——
 * 那照样能连上，只是任何人都能中间人。所以正例反例都要测。
 *
 * 证书是 test/fixtures/tls/gen.cnf 生成的自签名（2126 年才过期），只用于本地回环，
 * 绝不能出现在产品代码里。
 */
#include "tinytest.h"
#include "platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* socket 类型：mbedtls 的 net_sockets 不带这些，getsockname/ntohs 要自己包含 */
#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <sys/socket.h>
#  include <netinet/in.h>
#endif

#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "mbedtls/version.h"

static const char kServerCertPem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDAzCCAeugAwIBAgIUNXqyvsClnG/Ntby8WgXygRpBBXcwDQYJKoZIhvcNAQEL\n"
    "BQAwFDESMBAGA1UEAwwJbG9jYWxob3N0MCAXDTI2MTIwNzA0MTM1NVoYDzIxMjYx\n"
    "MTEzMDQxMzU1WjAUMRIwEAYDVQQDDAlsb2NhbGhvc3QwggEiMA0GCSqGSIb3DQEB\n"
    "AQUAA4IBDwAwggEKAoIBAQCyc7lb7FGnbT9tGUPqq9O4nQBnXnh+NTVRhnMfICLi\n"
    "ze5/9fN5L96YBlbIA3q7ixGOG+/ryycyHoK3UbuObyl4U7WH9ZQ/0WaNM01pRQfD\n"
    "n4pPc/ukgQfvfAzK4Iq84/0QZkahNbnXCaaIN6nHHLTDg2sIxy+44ZzkiwquHg63\n"
    "mPAbXQUzIhwrYvedWk7RM2wU0JbOcZLUbiYGQElucQv+SZCQ0d3yrDOAiNROu7CI\n"
    "qpI43kpVOsAy+DwghPrcbmDSh5IDmaNcYJvP0IxzMchj9wfRI1gzioc5OPnuCBEP\n"
    "E0L8DpIIfCvYbWNRmJwZIVFVaoT74eKG0s2an/1c5o+nAgMBAAGjSzBJMBoGA1Ud\n"
    "EQQTMBGCCWxvY2FsaG9zdIcEfwAAATAMBgNVHRMEBTADAQH/MB0GA1UdDgQWBBTW\n"
    "PShz+UFRAeLAE+/U8jl2SFXwATANBgkqhkiG9w0BAQsFAAOCAQEAIbxabs7+ViBR\n"
    "PvKCvYXQtNJOcRIMhg920downMDgmTPktDg8LYfEaUaDhvhxFPCfjPYmz2gi8W6Z\n"
    "Ij9udUAtOArdyTFfnv79uc9lPmw6/rhDZ/l0+ve1kH4JdTam62oT5C6DJ94aGhsH\n"
    "cGwNb3uSvP4Oyf/QewQ0ZZ0pBsuk1kFPVho3tDBoqoNbjHeSnbu40/RQ/Up8gHP0\n"
    "RY3f4geUVEulzMSfiTr9EH6FP+hG9BRAMH107TsmzB6qxoPxjsM+gpM6SV3RiYXH\n"
    "pDlNQDMffVre4HWPnVL/DvyJtGRUNtGdA9Nwd+YkaOn6bqzCs4ZbvZVcfr1EzWV6\n"
    "oZ8TCYd94A==\n"
    "-----END CERTIFICATE-----\n"
    "";

static const char kServerKeyPem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIIEvAIBADANBgkqhkiG9w0BAQEFAASCBKYwggSiAgEAAoIBAQCyc7lb7FGnbT9t\n"
    "GUPqq9O4nQBnXnh+NTVRhnMfICLize5/9fN5L96YBlbIA3q7ixGOG+/ryycyHoK3\n"
    "UbuObyl4U7WH9ZQ/0WaNM01pRQfDn4pPc/ukgQfvfAzK4Iq84/0QZkahNbnXCaaI\n"
    "N6nHHLTDg2sIxy+44ZzkiwquHg63mPAbXQUzIhwrYvedWk7RM2wU0JbOcZLUbiYG\n"
    "QElucQv+SZCQ0d3yrDOAiNROu7CIqpI43kpVOsAy+DwghPrcbmDSh5IDmaNcYJvP\n"
    "0IxzMchj9wfRI1gzioc5OPnuCBEPE0L8DpIIfCvYbWNRmJwZIVFVaoT74eKG0s2a\n"
    "n/1c5o+nAgMBAAECggEABDZ62JfedkiRd+wMmunTNeda9EBvhsc5ytgU4qtkYhyr\n"
    "deY4CRM0uuZiE8G6mtqAdRg6v0MiBJW3efLE2JV451LOlSGajjEi2HrZZ9P4iB6S\n"
    "6ieaTWVlwGUaJjX2gIQUsYJAm5tZl6EuMca39tqPd+gj1ZFiPTKc/MDoOnkSLt+0\n"
    "D6dII9zjV3ZUQf8JeMfm7Ud7IqRiaN3H45mWYlsfnTBaOs5hL5ksNuXAe2CiOyGc\n"
    "y6hwX85n3TRRoX1WcyOHdVeahHCgQ6Tlgx2P5Iy6/akqQJsGAtR1D/5PnB2aszJe\n"
    "Jl8FCi1Osap8B4dDFQ0rbwCZ54O2SCQSq5C6VQka8QKBgQD259ELWFH6bc19ewo7\n"
    "A7ry9/oPEzJjOygNNdZDaFlLZaRM1tGW0K/DN6vLYn/xNWHE3LqSbsQ6M9xgt9oU\n"
    "qfUQy47TZPZGHcKJGggShFWwWZlWGKeqNtaxFhvbEteusPIXzFFFC+eywUjKSQC4\n"
    "kDhJUhfwlYmqZ963xIrqULpx0QKBgQC5Bm3CA62LKm5H6sdMnUlPIzk+U/BjmHhb\n"
    "DAM3z2fejHZCPRzulfHFBJ19OO8sw2l3PxbjvDIhkcMc78YgxnUFpR3/R/6AQCmr\n"
    "yiaDdM9Ro87NlYZOIAjDx2KSFhYUFMNEDJsCYpYJ5zYv9kLnpajHV+V4xpkBIOhs\n"
    "fSKFgT+P9wKBgHOxmlW7k+ZJz1Et91RB4jb5lZW8xA6VaKYQBQ9e9QCMZxmOS3Vk\n"
    "4gcSrhBGXnczMVXirBXzi0VOicRUQf8OyIOPLqTFmVSvmzlNFl0+3zwcL+qU8POk\n"
    "cKNYHcNgp+n2heo61hYJhw9O3IHVBV52TbmlmwwjtfdAZq8rjIBRRZwRAoGAFTgj\n"
    "hkidsoQfOag3SxYOvkCv4/IEc6ecxfROuivTIbbCKT6Q/tu7anjpBt9srpmKkt5t\n"
    "ZZjDtw3cbokhE8kuyoLxOcGr8lFpdgYs/I586EP9B57KVFNgLfPD3jUiOxNWgYtg\n"
    "i5l604/sqvt3GNHq1VHDQ2KjUXnQrgB74Qu9mmkCgYAJAuz8oNkPmBhZR4djFVgY\n"
    "gseIWYgYmstZg355/PeZCzubGSngCsn10pLNdBwaRi+xeVDSDwM3uTzOO7v36j5Y\n"
    "HTW3tyZV8DeE/4WSnd7LI/eDjAJMvqLGr+4SktFcOxhxg7M8Wa6eeNOD5hYKfGNz\n"
    "zAP7Jzs3865IzwMqW2l8mQ==\n"
    "-----END PRIVATE KEY-----\n"
    "";


static volatile int g_port = 0;

static void TlsErr(int code, char *out, int cap)
{
    if (cap > 0) out[0] = 0;
    mbedtls_strerror(code, out, cap);
}

/* ---- 服务端：一个线程，接一个连接，ping/pong 一轮就收 ---- */
static int TlsServer(void *arg)
{
    mbedtls_net_context listener, client;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt crt;
    mbedtls_pk_context key;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    struct sockaddr_in addr;
    int ret, code = 0;
    char buf[8];

    (void)arg;
    mbedtls_net_init(&listener);
    mbedtls_net_init(&client);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&crt);
    mbedtls_pk_init(&key);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);

    if ((ret = mbedtls_net_bind(&listener, "127.0.0.1", "0", MBEDTLS_NET_PROTO_TCP)) != 0) { code = 1; goto out; }
    {
        socklen_t len = sizeof addr;
        if (getsockname(listener.fd, (struct sockaddr *)&addr, &len) != 0) { code = 2; goto out; }
        g_port = ntohs(addr.sin_port);          /* 客户端在等这个端口 */
    }
    if ((ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, NULL, 0)) != 0) { code = 3; goto out; }
    if ((ret = mbedtls_x509_crt_parse(&crt, (const unsigned char *)kServerCertPem,
                                      strlen(kServerCertPem) + 1)) != 0) { code = 4; goto out; }
    if ((ret = mbedtls_pk_parse_key(&key, (const unsigned char *)kServerKeyPem,
                                    strlen(kServerKeyPem) + 1, NULL, 0,
                                    mbedtls_ctr_drbg_random, &drbg)) != 0) { code = 5; goto out; }
    if ((ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER,
                                           MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT)) != 0) { code = 6; goto out; }
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    if ((ret = mbedtls_ssl_conf_own_cert(&conf, &crt, &key)) != 0) { code = 7; goto out; }
    if ((ret = mbedtls_ssl_setup(&ssl, &conf)) != 0) { code = 8; goto out; }
    if ((ret = mbedtls_net_accept(&listener, &client, NULL, 0, NULL)) != 0) { code = 9; goto out; }
    mbedtls_ssl_set_bio(&ssl, &client, mbedtls_net_send, mbedtls_net_recv, NULL);
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) { code = 10; goto out; }
    }
    memset(buf, 0, sizeof buf);
    if (mbedtls_ssl_read(&ssl, (unsigned char *)buf, 4) != 4) { code = 11; goto out; }
    if (memcmp(buf, "ping", 4) != 0) { code = 12; goto out; }
    if (mbedtls_ssl_write(&ssl, (const unsigned char *)"pong", 4) != 4) { code = 13; goto out; }

out:
    mbedtls_net_free(&client);
    mbedtls_net_free(&listener);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&crt);
    mbedtls_pk_free(&key);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    return code;
}

/* ---- 客户端：authmode 与 CA 由调用方给，方便写反例 ---- */
static int TlsClient(int port, const char *host, int withCa, char *why, int whyCap)
{
    mbedtls_net_context c;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    char svc[16];
    int ret;

    mbedtls_net_init(&c);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&ca);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);

    snprintf(svc, sizeof svc, "%d", port);
    if ((ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, NULL, 0)) != 0) goto out;
    if ((ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                           MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT)) != 0) goto out;
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    if (withCa &&
        mbedtls_x509_crt_parse(&ca, (const unsigned char *)kServerCertPem,
                               strlen(kServerCertPem) + 1) != 0) { ret = -1; goto out; }
    mbedtls_ssl_conf_ca_chain(&conf, withCa ? &ca : NULL, NULL);
    if ((ret = mbedtls_ssl_set_hostname(&ssl, host)) != 0) goto out;
    if ((ret = mbedtls_ssl_setup(&ssl, &conf)) != 0) goto out;
    if ((ret = mbedtls_net_connect(&c, "127.0.0.1", svc, MBEDTLS_NET_PROTO_TCP)) != 0) goto out;
    mbedtls_ssl_set_bio(&ssl, &c, mbedtls_net_send, mbedtls_net_recv, NULL);
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) goto out;
    }
    if (mbedtls_ssl_write(&ssl, (const unsigned char *)"ping", 4) != 4) { ret = -100; goto out; }
    {
        char buf[8];
        memset(buf, 0, sizeof buf);
        if (mbedtls_ssl_read(&ssl, (unsigned char *)buf, 4) != 4) { ret = -101; goto out; }
        if (memcmp(buf, "pong", 4) != 0) { ret = -102; goto out; }
    }
    ret = 0;
out:
    if (ret != 0 && why && whyCap > 0) {
        char e[128];
        TlsErr(ret, e, sizeof e);
        snprintf(why, (size_t)whyCap, "%d (%s)", ret, e);
    }
    mbedtls_net_free(&c);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&ca);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    return ret;
}

void TlsTests_Run(void)
{
    StThread th;
    int port = 0;
    char why[256];

    TT_CASE("TLS vendored mbedTLS");
    {
        char ver[16];
        mbedtls_version_get_string(ver);   /* 3.6：这个形式写 8 字节；完整版是 _full */
        TT_EQS(ver, "3.6.8", "vendor 的是 mbed TLS 3.6.8（AWTK 自带那份是 2.25，不能用）");
    }

    g_port = 0;
    th = StThreadStart(TlsServer, NULL);
    TT_OK(th != NULL, "TLS 测试服务端线程起来了");
    for (int i = 0; i < 100 && g_port == 0; i++) StSleepMs(50);
    port = g_port;
    TT_OK(port > 0, "服务端拿到了回环端口（没拿到就是 bind 失败）");
    if (port <= 0) { StThreadJoin(th, 2000); return; }

    why[0] = 0;
    TT_EQI(TlsClient(port, "localhost", 1, why, sizeof why), 0,
           "回环 TLS 握手 + ping/pong 成功");
    /* 失败时把 mbedTLS 的错误码/文本当成"不匹配的字符串"打出来，方便看 */
    TT_EQS(why, "", "握手失败原因（空 = 没失败）");

    /* 反例 1：没有 CA -> 必须拒绝。能连上才是大事（等于不校验）。 */
    why[0] = 0;
    TT_OK(TlsClient(port, "localhost", 0, why, sizeof why) != 0,
          "没有 CA 时握手必须失败（证书校验真的开着）");

    /* 反例 2：CA 对但域名不对 -> 必须拒绝 */
    why[0] = 0;
    TT_OK(TlsClient(port, "evil.example", 1, why, sizeof why) != 0,
          "域名不匹配时握手必须失败（SAN 校验真的做）");

    StThreadJoin(th, 5000);
}
