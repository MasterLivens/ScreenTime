/* =====================================================================
 * 模型列表 JSON 解析单测（src/core/model_list.c）
 *
 * 接口返回千奇百怪，解析必须"抠不到就 0 个"，绝不越界。
 * ===================================================================== */
#include "core/model_list.h"
#include "tinytest.h"

#define N 8

void ModelListTestsRun(void) {
  char ids[N][ST_MODEL_ID_MAX];
  int n, i;

  TT_CASE("标准 OpenAI 列表");
  n = StModelIdsFromJson(
        "{\"object\":\"list\",\"data\":["
        "{\"id\":\"gpt-4o\",\"object\":\"model\"},"
        "{\"id\":\"gpt-4o-mini\",\"object\":\"model\"},"
        "{\"id\":\"omni-r1\",\"object\":\"model\"}]}",
        ids, N);
  TT_EQI(n, 3, "3 个 id");
  if (n == 3) {
    TT_EQS(ids[0], "gpt-4o", "第 1 个");
    TT_EQS(ids[1], "gpt-4o-mini", "第 2 个");
    TT_EQS(ids[2], "omni-r1", "第 3 个");
  }

  TT_CASE("冒号前后有空格 / 制表符也能解析");
  n = StModelIdsFromJson("{ \"data\" : [ { \"id\" :  \"a-b\" , \"id\"\t:\t\"c\" } ] }", ids, N);
  TT_EQI(n, 2, "2 个 id");
  if (n == 2) {
    TT_EQS(ids[0], "a-b", "第 1 个");
    TT_EQS(ids[1], "c", "第 2 个");
  }

  TT_CASE("只在 \"data\" 之后找：data 之前的 id 字段不算模型");
  n = StModelIdsFromJson("{\"id\":\"model\",\"data\":[{\"id\":\"real\"}]}", ids, N);
  TT_EQI(n, 1, "只收 1 个");
  if (n == 1) TT_EQS(ids[0], "real", "跳过 data 之前的 id");

  TT_CASE("没有 data：退化成全文找");
  n = StModelIdsFromJson("{\"models\":[{\"id\":\"x\"},{\"id\":\"y\"}]}", ids, N);
  TT_EQI(n, 2, "退化路径仍能抠出 2 个");

  TT_CASE("数字 id / 缺失值：跳过，不算 id");
  n = StModelIdsFromJson("{\"data\":[{\"id\":123},{\"id\":null},{\"id\":\"ok\"}]}", ids, N);
  TT_EQI(n, 1, "只有字符串 id 被收下");
  if (n == 1) TT_EQS(ids[0], "ok", "第 1 个");

  TT_CASE("受 maxIds 限制");
  n = StModelIdsFromJson("{\"data\":[{\"id\":\"a\"},{\"id\":\"b\"},{\"id\":\"c\"}]}", ids, 2);
  TT_EQI(n, 2, "最多 2 个");

  TT_CASE("空输入 / 空数组 / NULL：返回 0 不崩");
  TT_EQI(StModelIdsFromJson("", ids, N), 0, "空串");
  TT_EQI(StModelIdsFromJson("{\"data\":[]}", ids, N), 0, "空数组");
  TT_EQI(StModelIdsFromJson("{\"data\":[{\"id\":\"\"}]}", ids, N), 0, "空 id 被丢弃");
  TT_EQI(StModelIdsFromJson(NULL, ids, N), 0, "NULL json");
  TT_EQI(StModelIdsFromJson("{\"data\":[{\"id\":\"a\"}]}", ids, 0), 0, "maxIds=0");

  TT_CASE("字符串没闭合：收到已读到的部分，不越界");
  n = StModelIdsFromJson("{\"data\":[{\"id\":\"abcdef", ids, N);
  TT_EQI(n, 1, "收到 1 个");
  if (n == 1) TT_EQS(ids[0], "abcdef", "读到结尾为止");

  TT_CASE("结尾是孤立反斜杠：不能读越字符串结尾");
  n = StModelIdsFromJson("{\"data\":[{\"id\":\"ab\\", ids, N);
  TT_EQI(n, 1, "收到 1 个");
  if (n == 1) TT_EQS(ids[0], "ab", "孤立反斜杠前的内容");

  TT_CASE("转义：\\\" 还原成引号（旧实现会丢掉转义字符）");
  n = StModelIdsFromJson("{\"data\":[{\"id\":\"a\\\"b\"}]}", ids, N);
  TT_EQI(n, 1, "1 个 id");
  if (n == 1) TT_EQS(ids[0], "a\"b", "转义引号被还原");

  TT_CASE("超长 id：截到 127 字符，缓冲区不溢出");
  {
    char big[400];
    int k;
    big[0] = 0;
    strcat(big, "{\"data\":[{\"id\":\"");
    for (k = 0; k < 300; k++) strcat(big, "z");
    strcat(big, "\"}]}");
    n = StModelIdsFromJson(big, ids, N);
    TT_EQI(n, 1, "仍然收下");
    if (n == 1) {
      TT_EQI((int)strlen(ids[0]), ST_MODEL_ID_MAX - 1, "截到 127 字符");
      for (i = 0; i < ST_MODEL_ID_MAX - 1; i++) {
        if (ids[0][i] != 'z') { TT_OK(0, "截断内容全是 z"); break; }
      }
      TT_OK(ids[0][ST_MODEL_ID_MAX - 1] == 0, "结尾有 NUL");
    }
  }

  TT_CASE("重复 id 不去重（行为与旧实现一致）");
  n = StModelIdsFromJson("{\"data\":[{\"id\":\"dup\"},{\"id\":\"dup\"}]}", ids, N);
  TT_EQI(n, 2, "两个都收");
}
