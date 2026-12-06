/* =====================================================================
 * ScreenTime —— 颜色令牌 + 对比度计算（无平台依赖，可单测）
 *
 * 颜色的唯一出处就是这个文件：src/theme.h 的 StPal 用这里的宏初始化，
 * test/unit/tokens_test.c 用同一批宏断言 WCAG 对比度。
 * 值取自仓库根 DESIGN.md（Apple 设计语言，来自 awesome-design-md）；
 * 标 EXT 的是 DESIGN.md "Known Gaps" 的补位令牌。
 *
 * 为什么要机器断言：界面文案和颜色会一直改，"次要文字灰在白底上过不过 AA"
 * 这种事靠眼睛看不出来，改一个值就可能悄悄退化。测试里锁住，改坏立刻红。
 * ===================================================================== */
#ifndef ST_CORE_TOKENS_H
#define ST_CORE_TOKENS_H

#include <stdint.h>

/* ---------------- 表面 ---------------- */
#define ST_C_canvas        0xffffffu  /* {colors.canvas} */
#define ST_C_parchment     0xf5f5f7u  /* {colors.canvas-parchment} */
#define ST_C_pearl         0xfafafcu  /* {colors.surface-pearl} */
#define ST_C_tile1         0x272729u  /* {colors.surface-tile-1} */
#define ST_C_tile2         0x2a2a2cu  /* {colors.surface-tile-2} */
#define ST_C_tile3         0x252527u  /* {colors.surface-tile-3} */
#define ST_C_black         0x000000u  /* {colors.surface-black} */

/* ---------------- 文字 ---------------- */
#define ST_C_ink           0x1d1d1fu  /* {colors.ink} */
#define ST_C_onDark        0xffffffu  /* {colors.body-on-dark} */
#define ST_C_bodyMuted     0xccccccu  /* {colors.body-muted}（只用在深色面上：tile1 上 9.3:1） */
#define ST_C_ink80         0x333333u  /* {colors.ink-muted-80} */
#define ST_C_ink48         0x6e6e73u  /* {colors.ink-muted-48}：从 #7a7a7a 调深，白底 5.07:1 */

/* ---------------- 唯一强调色 ---------------- */
#define ST_C_primary       0x0066ccu  /* {colors.primary} Action Blue */
#define ST_C_primaryFocus  0x0071e3u  /* {colors.primary-focus} */
#define ST_C_primaryOnDark 0x2997ffu  /* {colors.primary-on-dark} */
#define ST_C_onPrimary     0xffffffu  /* {colors.on-primary} */

/* ---------------- 分隔线 ---------------- */
#define ST_C_hairline      0xe0e0e0u  /* {colors.hairline} */
#define ST_C_dividerSoft   0xf0f0f0u  /* {colors.divider-soft} */

/* ---------------- EXT：DESIGN.md 没记录的，逐条注明依据 ---------------- */
#define ST_C_hairlineDark  0x4a4a4cu  /* EXT：白色 18% 叠在 tile1 上的实色 */
#define ST_C_tileBtn       0x3a3a3cu  /* EXT：深色面上的次级按钮底（~12% 白填充的实色） */
#define ST_C_error         0xff514au  /* EXT：深色面上的错误文字。原先取 #ff3b30（Apple 日间系统红）
                                        在黑底过 AA（5.92）但在 tile1 只有 4.20；#ff514a 同色系，
                                        黑底 6.53 / tile1 4.64 / tile3 4.70，两边都过。*/
#define ST_C_errorOnLight  0xd70015u  /* EXT：浅色面上的错误文字（#ff3b30 白底只有 3.55:1；
                                        连 #ff514a 在白底也只有 3.20:1，所以浅色面必须单独一个令牌）*/
#define ST_C_primaryHover  0x0058b0u  /* EXT：蓝胶囊 hover */
#define ST_C_primaryPressed 0x004a94u /* EXT：蓝胶囊按压 */
#define ST_C_pearlHover    0xf0f0f0u  /* EXT：浅色胶囊 / chip hover */
#define ST_C_pearlPressed  0xe8e8eau  /* EXT：浅色胶囊 / chip 按压 */
#define ST_C_hoverOnDark   0x48484au  /* EXT：深色面上按钮 hover */

/* WCAG 2.1 对比度：1.0（看不见）~ 21.0（黑白）。fg/bg 都是 0xRRGGBB。 */
double StContrast(uint32_t fg, uint32_t bg);

/* 是否过 WCAG AA：正文（<18pt）要 4.5，大字（>=18pt 或 14pt bold）要 3.0 */
int StMeetsAA(double ratio, int largeText);

#endif /* ST_CORE_TOKENS_H */
