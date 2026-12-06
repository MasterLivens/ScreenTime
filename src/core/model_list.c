/* =====================================================================
 * src/core/model_list.c —— 从 JSON 里抠模型 id（原 src/models.c 的 CollectIds）
 *
 * 只在 "data" 之后找，避免把别的 id 字段算进来；找不到 data 就退化为全文找。
 * 不追求 JSON 合规性：接口返回什么就抠什么，抠不到返回 0。
 * ===================================================================== */
#include "core/model_list.h"

#include <string.h>

int StModelIdsFromJson(const char *json, char out[][ST_MODEL_ID_MAX], int maxIds) {
  const char *p = json;
  const char *d;
  int n = 0;

  if (!json || !out || maxIds <= 0) return 0;

  d = strstr(json, "\"data\"");
  if (d) p = d;

  while (n < maxIds && (p = strstr(p, "\"id\"")) != NULL) {
    const char *v = p + 4;
    const char *e;
    int len = 0;

    while (*v == ' ' || *v == '\t') v++;
    if (*v != ':') { p += 4; continue; }
    v++;
    while (*v == ' ' || *v == '\t') v++;
    if (*v != '"') { p += 4; continue; }   /* "id": 123 这种数字 id 直接跳过 */
    v++;

    e = v;
    while (*e && *e != '"' && len < ST_MODEL_ID_MAX - 1) {
      if (*e == '\\') {
        if (!e[1]) break;                 /* 收尾处孤立反斜杠：不越过字符串结尾 */
        out[n][len] = e[1];               /* \" -> "  \\ -> \ （旧实现把转义字符丢了，这里修掉） */
        e += 2;
        len++;
        continue;
      }
      out[n][len] = *e;
      len++;
      e++;
    }

    if (len > 0) {
      out[n][len] = 0;                    /* 超长（len == 127）时就是截断，仍然收下 */
      n++;
    }
    p = (*e) ? e + 1 : e;
  }
  return n;
}
