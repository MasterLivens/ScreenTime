/* =====================================================================
 * 极小测试框架（无第三方依赖：CI 上 gcc/cc 直接编）
 *
 * 用法：
 *   TT_CASE("名字");
 *   TT_EQI(got, want, "说明");
 *   TT_OK(cond, "说明");
 *   最后 TtSummary() 返回进程退出码（非 0 = 有失败）。
 * ===================================================================== */
#ifndef ST_TINYTEST_H
#define ST_TINYTEST_H

#include <stdio.h>
#include <string.h>

extern int tt_checks;
extern int tt_fails;
extern const char *tt_case;

void TtCase(const char *name);
int  TtSummary(void);

#define TT_CASE(name) TtCase(name)

#define TT_OK(cond, msg)                                                     \
  do {                                                                       \
    tt_checks++;                                                             \
    if (!(cond)) {                                                           \
      tt_fails++;                                                            \
      printf("  [FAIL] %s  (%s:%d)  %s\n", tt_case, __FILE__, __LINE__, msg);\
    }                                                                        \
  } while (0)

#define TT_EQI(got, want, msg)                                               \
  do {                                                                       \
    long long _g = (long long)(got), _w = (long long)(want);                 \
    tt_checks++;                                                             \
    if (_g != _w) {                                                          \
      tt_fails++;                                                            \
      printf("  [FAIL] %s  (%s:%d)  %s : 期望 %lld, 实得 %lld\n",            \
             tt_case, __FILE__, __LINE__, msg, _w, _g);                      \
    }                                                                        \
  } while (0)

#define TT_EQS(got, want, msg)                                               \
  do {                                                                       \
    const char *_g = (got), *_w = (want);                                    \
    tt_checks++;                                                             \
    if (strcmp(_g, _w) != 0) {                                               \
      tt_fails++;                                                            \
      printf("  [FAIL] %s  (%s:%d)  %s : 期望 \"%s\", 实得 \"%s\"\n",        \
             tt_case, __FILE__, __LINE__, msg, _w, _g);                      \
    }                                                                        \
  } while (0)

#define TT_NEAR(got, want, eps, msg)                                         \
  do {                                                                       \
    double _g = (double)(got), _w = (double)(want);                          \
    double _d = _g > _w ? _g - _w : _w - _g;                                 \
    tt_checks++;                                                             \
    if (_d > (eps)) {                                                        \
      tt_fails++;                                                            \
      printf("  [FAIL] %s  (%s:%d)  %s : 期望 %.3f±%.3f, 实得 %.3f\n",       \
             tt_case, __FILE__, __LINE__, msg, _w, (double)(eps), _g);       \
    }                                                                        \
  } while (0)

/* 断言"过 WCAG AA"，失败时把实际比值打出来，方便直接改令牌 */
#define TT_AA(fg, bg, ratioExpr, largeText, msg)                             \
  do {                                                                       \
    double _r = (ratioExpr);                                                 \
    tt_checks++;                                                             \
    if (!StMeetsAA(_r, (largeText))) {                                       \
      tt_fails++;                                                            \
      printf("  [FAIL] %s  (%s:%d)  %s : 对比度 %.2f 不过 AA(阈 %.1f)\n",    \
             tt_case, __FILE__, __LINE__, msg, _r,                          \
             (largeText) ? 3.0 : 4.5);                                      \
    } else {                                                                 \
      printf("  [ ok ] %s : 对比度 %.2f\n", msg, _r);                        \
    }                                                                        \
  } while (0)

#endif /* ST_TINYTEST_H */
