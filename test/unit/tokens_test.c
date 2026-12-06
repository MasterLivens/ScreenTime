/* =====================================================================
 * 设计令牌单测（src/core/tokens.c）—— 对比度"棘轮"
 *
 * 界面会一直改，次要文字灰、错误红、hover 色只要改一个值就可能悄悄不达 AA。
 * 这里把界面上真实使用的 fg/bg 组合锁住：改坏了 CI 立刻红。
 * 对照 docs/ixd/walkthrough-screentime.md 里的可访问性检查项。
 * ===================================================================== */
#include "core/tokens.h"
#include "tinytest.h"

void TokensTestsRun(void) {
  double r;

  TT_CASE("黑/白基准：对比度必须接近 21");
  TT_NEAR(StContrast(0x000000, 0xffffff), 21.0, 0.01, "黑白");
  TT_NEAR(StContrast(0xffffff, 0xffffff), 1.0, 0.01, "同色 = 1");
  TT_NEAR(StContrast(0xffffff, 0x000000), 21.0, 0.01, "对称性");

  TT_CASE("浅色页面：正文/次要文字过 AA");
  TT_AA(ST_C_ink, ST_C_canvas, StContrast(ST_C_ink, ST_C_canvas), 0, "ink on canvas");
  TT_AA(ST_C_ink80, ST_C_canvas, StContrast(ST_C_ink80, ST_C_canvas), 0, "ink80 on canvas");
  TT_AA(ST_C_ink48, ST_C_canvas, StContrast(ST_C_ink48, ST_C_canvas), 0, "ink48 on canvas");
  TT_AA(ST_C_ink48, ST_C_parchment, StContrast(ST_C_ink48, ST_C_parchment), 0, "ink48 on parchment");
  TT_AA(ST_C_ink, ST_C_pearl, StContrast(ST_C_ink, ST_C_pearl), 0, "ink on pearl");

  TT_CASE("强调色在白底 / pearl 底上可读（正文尺寸）");
  TT_AA(ST_C_primary, ST_C_canvas, StContrast(ST_C_primary, ST_C_canvas), 0, "Action Blue on canvas");
  TT_AA(ST_C_primary, ST_C_pearl, StContrast(ST_C_primary, ST_C_pearl), 0, "Action Blue on pearl");
  TT_AA(ST_C_onPrimary, ST_C_primary, StContrast(ST_C_onPrimary, ST_C_primary), 0, "白字在蓝胶囊上");

  TT_CASE("深色页面（锁屏 / 提醒）文字可读");
  TT_AA(ST_C_onDark, ST_C_tile1, StContrast(ST_C_onDark, ST_C_tile1), 0, "白字 on tile1");
  TT_AA(ST_C_onDark, ST_C_tile3, StContrast(ST_C_onDark, ST_C_tile3), 0, "白字 on tile3");
  TT_AA(ST_C_onDark, ST_C_black, StContrast(ST_C_onDark, ST_C_black), 0, "白字 on black");
  TT_AA(ST_C_bodyMuted, ST_C_tile1, StContrast(ST_C_bodyMuted, ST_C_tile1), 0, "次要白 on tile1");
  TT_AA(ST_C_primaryOnDark, ST_C_tile1, StContrast(ST_C_primaryOnDark, ST_C_tile1), 1, "亮蓝 on tile1（大字）");

  TT_CASE("错误色：深色面用 error，浅色面用 errorOnLight（两者不能混用）");
  TT_AA(ST_C_error, ST_C_black, StContrast(ST_C_error, ST_C_black), 0, "error on black");
  TT_AA(ST_C_error, ST_C_tile1, StContrast(ST_C_error, ST_C_tile1), 0, "error on tile1");
  TT_AA(ST_C_error, ST_C_tile3, StContrast(ST_C_error, ST_C_tile3), 0, "error on tile3");
  TT_AA(ST_C_errorOnLight, ST_C_canvas, StContrast(ST_C_errorOnLight, ST_C_canvas), 0, "errorOnLight on canvas");
  TT_AA(ST_C_errorOnLight, ST_C_parchment, StContrast(ST_C_errorOnLight, ST_C_parchment), 0, "errorOnLight on parchment");
  /* 护栏：深色面那个红（#ff514a）在白底只有 3.2:1 —— 浅色面必须用 errorOnLight。 */
  r = StContrast(ST_C_error, ST_C_canvas);
  TT_OK(!StMeetsAA(r, 0), "深色面的 error 在白底不该被当成合格（所以才有 errorOnLight）");

  TT_CASE("hover / 按压：颜色变化要看得见（AWTK 没有动画，只能靠换色）");
  r = StContrast(ST_C_primaryHover, ST_C_primary);
  TT_OK(r >= 1.15, "primary hover 与默认色要能分辨");
  r = StContrast(ST_C_primaryPressed, ST_C_primary);
  TT_OK(r >= 1.15, "primary 按压与默认色要能分辨");
  r = StContrast(ST_C_pearlHover, ST_C_pearl);
  TT_OK(r >= 1.03, "pearl hover 要能分辨（浅色面本来就变化小）");
  r = StContrast(ST_C_pearlPressed, ST_C_pearlHover);
  TT_OK(r >= 1.03, "pearl 按压与 hover 要能分辨");
  r = StContrast(ST_C_hoverOnDark, ST_C_tile1);
  TT_OK(r >= 1.15, "深色面上的 hover 要能分辨");

  TT_CASE("选中态和键盘焦点态必须是两件事（否则看不出焦点）");
  r = StContrast(ST_C_primaryFocus, ST_C_primary);
  TT_OK(r >= 1.05, "Focus Blue 与 Action Blue 要能分辨");
  TT_OK(ST_C_primary != ST_C_primaryFocus, "两个令牌不能取同一个值");

  TT_CASE("hairline 在浅色面上可见但不抢戏");
  r = StContrast(ST_C_hairline, ST_C_canvas);
  TT_OK(r > 1.0 && r < 1.6, "hairline 在白底：看得见但不重");
  r = StContrast(ST_C_hairlineDark, ST_C_tile1);
  TT_OK(r > 1.2, "深色面分隔线要可见");

  TT_CASE("令牌之间不能撞色（撞色 = 层级丢失）");
  TT_OK(ST_C_canvas != ST_C_parchment && ST_C_parchment != ST_C_pearl, "三种浅色面互不相同");
  TT_OK(ST_C_tile1 != ST_C_tile2 && ST_C_tile2 != ST_C_tile3, "三种深色面互不相同");
  TT_OK(ST_C_dividerSoft != ST_C_hairline, "两种分隔线不同");
}
