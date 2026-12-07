/* ============================================================================
 *  出网的小工具：把 Config（WCHAR）翻译成传输层要的东西（UTF-8 + StHttpOpt）
 *
 *  models.c 和 vision.c 都要干一样的四件事（拼 URL、带 key、决定要不要校验证书、
 *  找 CA bundle），写两份迟早会不一致 —— 尤其"证书校验"这种开关。
 * ========================================================================== */
#ifndef ST_NETUTIL_H
#define ST_NETUTIL_H

#include <windows.h>
#include "config.h"
#include "platform/http_transport.h"

/* cfg->api_url（WCHAR，通常带 /v1）+ 后缀（如 L"/models"）-> UTF-8 绝对 URL。
 * 返回 0 = 地址空/太长（why 里给人话） */
int ApiUrlUtf8(const Config *cfg, const WCHAR *suffix, char *out, int cap,
               WCHAR *why, size_t whyCap);

/* "Bearer <key>"（key 从 WCHAR 转 UTF-8）。返回 0 = key 太长或字符不合法 */
int ApiBearerUtf8(const Config *cfg, char *out, int cap);

/* 一次请求要用的"配置翻译结果"。opt 里的 caFileUtf8/proxyUtf8 指向下面两个缓冲，
 * 所以这个结构必须活得比请求长（放调用方栈上就行）。 */
typedef struct {
    StHttpOpt opt;
    char ca[1024];
    char proxy[256];
} StHttpCfg;

/* 从 Config 填 StHttpCfg：tls_insecure -> verifyPeer，proxy -> 代理地址。
 * https 且要校验时必须找到 CA bundle（见 CaBundleUtf8），找不到就返回 0 并说明原因
 * —— 不能"没找到就不校验"，那等于把证书校验悄悄关掉。 */
int HttpOptFromConfig(const Config *cfg, StHttpCfg *c, int timeoutMs, int maxRespBytes,
                      WCHAR *why, size_t whyCap);

/* 找 CA bundle（按顺序）：环境变量 ST_CA_FILE -> exe 目录 -> exe 上级 ->
 * 各自的 resources\ca。返回 1 = 找到（outUtf8 是路径） */
int CaBundleUtf8(char *outUtf8, int cap);

/* UTF-8 的原因说明写进 WCHAR 输出（一定 \0 结尾，装不下就截断） */
void WhyUtf8ToW(const char *u8, WCHAR *out, size_t cap);

#endif /* ST_NETUTIL_H */
