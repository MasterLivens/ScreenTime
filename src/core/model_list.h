/* =====================================================================
 * ScreenTime —— 模型列表 JSON 解析（无平台依赖，可单测）
 *
 * OpenAI 兼容接口的返回形如：
 *   {"object":"list","data":[{"id":"gpt-4o","object":"model"}, ...]}
 * 这里只做一件事：把 data 之后的所有 "id" 抠出来。
 * 原来这段逻辑写在 src/models.c 里，和 WinHTTP 混在一起没法测。
 * ===================================================================== */
#ifndef ST_CORE_MODEL_LIST_H
#define ST_CORE_MODEL_LIST_H

#define ST_MODEL_ID_MAX 128

/* 从 JSON 文本里抠出模型 id（UTF-8），最多 maxIds 个，返回实际个数。
 * 输入不必是合法 JSON：抠不到就返回 0，绝不越界读写。 */
int StModelIdsFromJson(const char *json, char out[][ST_MODEL_ID_MAX], int maxIds);

#endif /* ST_CORE_MODEL_LIST_H */
