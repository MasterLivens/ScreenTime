/* =====================================================================
 * ScreenTime —— 惩罚/解锁策略（无平台依赖）
 *
 * 这两条规则一旦写错，要么家长能白嫖时间，要么孩子被误罚。
 * 所以从 src/ui_awtk.c 里抽出来单独测。
 * ===================================================================== */
#ifndef ST_CORE_POLICY_H
#define ST_CORE_POLICY_H

#include <stdint.h>

/* 提前解锁的代价：把"没休息完"的毫秒数从下一次可用时长里扣掉，但不低于 floorMs。
 *   sessionMinutes    : 配置的完整会话时长（分钟）
 *   penaltyEnabled    : 0 = 不惩罚（直接给完整时长）
 *   unfinishedBreakMs : 解锁时还剩多少休息没休完（调用方保证 >= 0）
 *   floorMs           : 下限（现在是 5 分钟）
 * 返回下一次会话允许的毫秒数。 */
int64_t StPolicyNextSessionMs(int sessionMinutes, int penaltyEnabled,
                              int64_t unfinishedBreakMs, int64_t floorMs);

/* 解锁密码错误：把休息结束时刻往后推 wrongPenaltySeconds 秒（<=0 = 不加罚） */
int64_t StPolicyWrongPenaltyEndMs(int64_t lockEndMs, int wrongPenaltySeconds);

/* 密码框空提交：不该按"密码错误"处理（不记错误次数、不加罚时）。
 * 传入密码首字符（0 = 空串），返回 1 表示"有内容，按正常提交流程走"。 */
int StPolicyHasInput(int firstChar);

#endif /* ST_CORE_POLICY_H */
