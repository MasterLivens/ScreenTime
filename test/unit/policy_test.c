/* =====================================================================
 * 惩罚策略单测（src/core/policy.c）—— 提前解锁扣时 / 密码错误加罚时
 * ===================================================================== */
#include "core/policy.h"
#include "tinytest.h"

#define MIN  60000LL

void PolicyTestsRun(void) {
  int64_t v;

  TT_CASE("提前解锁：没休完的休息从下一次时长里扣");
  v = StPolicyNextSessionMs(60, 1, 10 * MIN, 5 * MIN);
  TT_EQI(v, 50 * MIN, "60 分钟会话扣掉 10 分钟未休完");

  TT_CASE("提前解锁：扣完不能低于下限（5 分钟）");
  v = StPolicyNextSessionMs(60, 1, 58 * MIN, 5 * MIN);
  TT_EQI(v, 5 * MIN, "兜住下限，不给负数");
  v = StPolicyNextSessionMs(10, 1, 60 * MIN, 5 * MIN);
  TT_EQI(v, 5 * MIN, "会话本身比未休完时间还短也兜住");

  TT_CASE("关掉惩罚：直接给完整时长");
  v = StPolicyNextSessionMs(60, 0, 30 * MIN, 5 * MIN);
  TT_EQI(v, 60 * MIN, "penalty=0 不扣");

  TT_CASE("休息已休完 / 负数输入：不扣");
  TT_EQI(StPolicyNextSessionMs(60, 1, 0, 5 * MIN), 60 * MIN, "0 不扣");
  TT_EQI(StPolicyNextSessionMs(60, 1, -5 * MIN, 5 * MIN), 60 * MIN, "负数不扣（不倒扣）");

  TT_CASE("会话为 0：返回 0（调用方不该这么配，但不能给出负时长）");
  TT_EQI(StPolicyNextSessionMs(0, 1, 0, 5 * MIN), 0, "0 分钟");

  TT_CASE("密码错误：把休息结束时刻往后推");
  TT_EQI(StPolicyWrongPenaltyEndMs(1000000, 30), 1030000, "加 30 秒");
  TT_EQI(StPolicyWrongPenaltyEndMs(1000000, 0), 1000000, "0 = 不加罚");
  TT_EQI(StPolicyWrongPenaltyEndMs(1000000, -10), 1000000, "负数 = 不加罚（不提前解锁）");
  TT_EQI(StPolicyWrongPenaltyEndMs(0, 120), 120000, "从 0 时刻起算");

  TT_CASE("空密码提交：不按密码错误处理");
  TT_EQI(StPolicyHasInput(0), 0, "空串");
  TT_EQI(StPolicyHasInput('a'), 1, "有内容");
  TT_EQI(StPolicyHasInput(0x4e2d), 1, "非 ASCII 也算有内容");
}
