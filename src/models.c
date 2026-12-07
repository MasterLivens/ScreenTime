/* ============================================================================
 *  模型列表拉取 + 常用接口预置
 *
 *  GET <api_url>/models（OpenAI 兼容），带 Authorization: Bearer <key>，
 *  从返回的 {"object":"list","data":[{"id":"..."},...]} 里抠出所有 "id"，
 *  抠法不依赖完整 JSON 解析（模型 id 都是普通短字符串，够用且省代码）。
 * ========================================================================== */

#include <windows.h>
#include <strsafe.h>
#include <stdio.h>
#include <stdlib.h>
#include "models.h"
#include "netutil.h"
#include "core/http.h"
#include "core/model_list.h"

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

/* 模型 id 从 JSON 里抠出来交给 core（StModelIdsFromJson），这里只负责 WCHAR 转换 */
static int CollectIds(const char *json, WCHAR ids[][128], int maxIds)
{
    char (*tmp)[ST_MODEL_ID_MAX];
    int n, i;

    if (maxIds <= 0) return 0;
    tmp = (char (*)[ST_MODEL_ID_MAX])malloc((size_t)maxIds * ST_MODEL_ID_MAX);
    if (!tmp) return 0;

    n = StModelIdsFromJson(json, tmp, maxIds);
    for (i = 0; i < n; i++) {
        if (MultiByteToWideChar(CP_UTF8, 0, tmp[i], -1, ids[i], 127) <= 0) ids[i][0] = 0;
        ids[i][127] = 0;
    }
    free(tmp);
    return n;
}

/* ---------------- 主函数 ---------------- */

int ModelsFetch(const Config *cfg, WCHAR ids[][128], int maxIds, int *count,
                WCHAR *why, int whyCap)
{
    StHttpCfg hc;
    StHttpResponse resp;
    StHttpHeader h[2];
    int hn = 0, ok = 0;
    char url[1024], bearer[512], why8[256] = "";
    char *text = NULL;
    const char *body = NULL;
    int blen = 0;

    if (count) *count = 0;
    if (why && whyCap > 0) why[0] = 0;

    /* P3b：走 src/platform/http_transport.c（socket + vendor 的 mbedTLS），
       不再是 WinHTTP —— 三平台同一份实现，代理/超时/证书语义才不会各平台一套。 */
    if (!ApiUrlUtf8(cfg, L"/models", url, (int)sizeof url, why, whyCap)) return 0;
    if (!HttpOptFromConfig(cfg, &hc, 20000, 2 * 1024 * 1024, why, whyCap)) return 0;

    if (cfg->api_key[0] && ApiBearerUtf8(cfg, bearer, (int)sizeof bearer)) {
        h[hn].name = "Authorization";
        h[hn].value = bearer;
        hn++;
    }
    h[hn].name = "Accept";
    h[hn].value = "application/json";
    hn++;

    if (!StHttpFetch(url, "GET", h, hn, NULL, 0, &hc.opt, &resp, why8, (int)sizeof why8)) {
        WhyUtf8ToW(why8[0] ? why8 : "请求失败", why, whyCap);
        StHttpResponseFree(&resp);
        return 0;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        StringCchPrintfW(why, (size_t)whyCap, L"服务器返回 HTTP %d（检查接口地址/密钥）",
                         resp.statusCode);
        goto done;
    }

    StHttpResponseBody(&resp, &body, &blen);
    text = (char *)malloc((size_t)blen + 1);
    if (!text) { StringCchCopyW(why, (size_t)whyCap, L"内存不足"); goto done; }
    (void)StHttpResponseBodyText(&resp, text, blen + 1);   /* 截断也照样解析：宁可少几个模型 */
    if (count) *count = CollectIds(text, ids, maxIds);
    if (count && *count == 0) {
        StringCchCopyW(why, (size_t)whyCap, L"接口返回里没有模型列表（可能不支持 /models）");
        goto done;
    }
    ok = 1;

done:
    if (text) free(text);
    StHttpResponseFree(&resp);
    return ok;
}
