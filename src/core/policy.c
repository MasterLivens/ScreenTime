/* =====================================================================
 * src/core/policy.c —— 提前解锁扣时 / 密码错误加罚时（从 src/ui_awtk.c 抽出）
 * ===================================================================== */
#include "core/policy.h"

int64_t StPolicyNextSessionMs(int sessionMinutes, int penaltyEnabled,
                              int64_t unfinishedBreakMs, int64_t floorMs) {
  int64_t len = (int64_t)sessionMinutes * 60000;

  if (penaltyEnabled && unfinishedBreakMs > 0) {
    len -= unfinishedBreakMs;      /* 提前解锁：没休完的休息从下一次时长里扣 */
    if (len < floorMs) len = floorMs;
  }
  return len;
}

int64_t StPolicyWrongPenaltyEndMs(int64_t lockEndMs, int wrongPenaltySeconds) {
  if (wrongPenaltySeconds <= 0) return lockEndMs;
  return lockEndMs + (int64_t)wrongPenaltySeconds * 1000;
}

int StPolicyHasInput(int firstChar) {
  return firstChar != 0;
}
