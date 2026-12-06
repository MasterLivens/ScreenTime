/* =====================================================================
 * ScreenTime —— 设计令牌层（DESIGN.md 驱动）
 *
 * 颜色/圆角/间距/字号全部取自仓库根目录 DESIGN.md（Apple 设计语言分析，
 * 来自 https://github.com/VoltAgent/awesome-design-md），不要在这里之外
 * 再写死颜色值：要换一套设计语言，只需要换 DESIGN.md 并改本文件。
 *
 * 标记为 EXT 的令牌是 DESIGN.md 的 "Known Gaps" 补位（深色界面上的分隔线、
 * 深色界面上的次级按钮、错误态），每一条都注明了推导依据。
 * ===================================================================== */
#ifndef ST_THEME_H
#define ST_THEME_H

#include <stdint.h>
#include "awtk.h"
#include "core/tokens.h"

/* ---------------- 颜色 ----------------
 * 字段名 + 语义在这里，**颜色值只在 src/core/tokens.h（ST_C_*）**：
 * theme.c 的 PAL 就是用那批宏初始化的，test/unit/tokens_test.c 也用同一批。
 * 存成 0xRRGGBB，用的时候经 StCol()/StColA() 转成 AWTK 的 color_t。 */
typedef struct {
  /* 表面：Apple 靠"换表面"而不是加边框/阴影来做层级 */
  uint32_t canvas;        /* {colors.canvas}              #ffffff */
  uint32_t parchment;     /* {colors.canvas-parchment}    #f5f5f7 */
  uint32_t pearl;         /* {colors.surface-pearl}       #fafafc */
  uint32_t tile1;         /* {colors.surface-tile-1}      #272729 */
  uint32_t tile2;         /* {colors.surface-tile-2}      #2a2a2c */
  uint32_t tile3;         /* {colors.surface-tile-3}      #252527 */
  uint32_t black;         /* {colors.surface-black}       #000000 */
  /* 文字 */
  uint32_t ink;           /* {colors.ink}                 #1d1d1f */
  uint32_t onDark;        /* {colors.body-on-dark}        #ffffff */
  uint32_t bodyMuted;     /* {colors.body-muted}          #cccccc */
  uint32_t ink80;         /* {colors.ink-muted-80}        #333333 */
  uint32_t ink48;         /* {colors.ink-muted-48}        #6e6e73（从 #7a7a7a 调深：
                             12px 小字在白底只到 4.29:1，不达 AA；#6e6e73 = 5.07:1，
                             也正是 Apple 自己用的次要文字灰） */
  /* 唯一的强调色：所有"可点"的东西都是它，没有第二种 */
  uint32_t primary;       /* {colors.primary}             #0066cc Action Blue */
  uint32_t primaryFocus;  /* {colors.primary-focus}       #0071e3 */
  uint32_t primaryOnDark; /* {colors.primary-on-dark}     #2997ff */
  uint32_t onPrimary;     /* {colors.on-primary}          #ffffff */
  /* 分隔线 */
  uint32_t hairline;      /* {colors.hairline}            #e0e0e0 */
  uint32_t dividerSoft;   /* {colors.divider-soft}        #f0f0f0 */
  /* EXT：DESIGN.md 只记录了日间系统（Known Gaps: "Dark-mode counterparts ...
     were not surfaced"）。深色界面上的 1px 分隔线按白色 18% 叠在 tile1 上取实色。 */
  uint32_t hairlineDark;  /* EXT  #4a4a4c */
  /* EXT：深色界面上的次级按钮底（Apple 深色界面用 ~12% 白色填充，这里取实色） */
  uint32_t tileBtn;       /* EXT  #3a3a3c */
  /* EXT：Known Gaps 里明确说"表单校验/错误态没有被记录"。锁屏/家长密码必须有
     错误反馈，借用 Apple 平台系统红，只用于文字，绝不做填充色。 */
  uint32_t error;         /* EXT  #ff514a（只用在深色面上：黑底 6.53 / tile1 4.64） */
  /* EXT：浅色面上错误文字必须单独一个令牌（深色面那个红在白底只 3.2:1）。 */
  uint32_t errorOnLight;  /* EXT  #d70015（白底 5.38:1 / parchment 4.94:1） */
  /* EXT：hover / 按压反馈。AWTK 没有 scale、也没有过渡动画，只能换一档实心色：
     强调色往下压一档、浅色面往上压一档，变化都控制在 10% 左右。 */
  uint32_t primaryHover;   /* EXT  #0058b0 */
  uint32_t primaryPressed; /* EXT  #004a94 */
  uint32_t pearlHover;     /* EXT  #f0f0f0 */
  uint32_t pearlPressed;   /* EXT  #e8e8ea */
  uint32_t hoverOnDark;    /* EXT  #48484a（深色面上的 hover） */
} StPal;

extern const StPal PAL;

/* ---------------- 圆角 {rounded.*} ----------------
 * pill（胶囊）用 StPill() 按控件实际高度算半径。 */
#define R_XS 5
#define R_SM 8
#define R_MD 11
#define R_LG 18

/* ---------------- 间距 {spacing.*} ---------------- */
#define SP_XXS 4
#define SP_XS 8
#define SP_SM 12
#define SP_MD 17 /* Apple 的 md 是 17px，不是 16 */
#define SP_LG 24
#define SP_XL 32
#define SP_XXL 48

/* ---------------- 字号 {typography.*} ----------------
 * AWTK 只有 font_size，没有字重/字距；中文字体只加载了一个 TTF（simhei），
 * 所以 300/400/600 的字重阶梯在这里表达不出来，层级靠字号 + 换表面来做
 * （也正是 DESIGN.md 的 Iteration Guide 第 7 条）。 */
#define T_MICRO 10  /* {typography.micro-legal} */
#define T_FINE 12   /* {typography.fine-print} / nav-link */
#define T_CAPTION 14 /* {typography.caption} / button-utility */
#define T_BODY 17    /* {typography.body} —— Apple 正文用 17 不用 16 */
#define T_TAGLINE 21 /* {typography.tagline} */
#define T_LEAD 24    /* {typography.lead-airy} */
#define T_DISP_MD 34 /* {typography.display-md} */
#define T_DISP_LG 40 /* {typography.display-lg} */
#define T_HERO 56    /* {typography.hero-display} */
/* EXT：{typography} 是按网页标的，锁屏是给隔着几米远的孩子看的全屏界面，
   显示级按 56 的档位往上一档放大。 */
#define T_LOCK_COUNT 96

/* ---------------- 小工具 ---------------- */
uint32_t StCol(uint32_t rgb);          /* 不透明 */
uint32_t StColA(uint32_t rgb, int a);  /* 带 alpha */

/* 按钮语法（DESIGN.md "Components / Buttons"） */
typedef enum {
  BTN_PRIMARY_PILL = 0, /* {component.button-primary}      唯一的主动作 */
  BTN_GHOST_PILL,       /* {component.button-secondary-pill} 蓝色描边胶囊 */
  BTN_PEARL_CAPSULE,    /* {component.button-pearl-capsule}  次级动作 */
  BTN_TEXT_LINK,        /* {component.text-link}             弱动作 */
  BTN_CHIP,             /* {component.configurator-option-chip} 选项胶囊 */
  BTN_CHIP_ON,          /* ...-selected：2px Focus Blue 描边 */
  BTN_STEP_CHIP,        /* {component.button-icon-circular}  圆形 −/+ */
  BTN_NR
} StBtnKind;

void StButton(widget_t* b, StBtnKind kind, int onDark);
void StEdit(widget_t* e, int onDark);      /* {component.search-input}：胶囊输入框 */
void StCard(widget_t* c, int onDark);      /* {component.store-utility-card} */
void StLabel(widget_t* l, int fontSize, uint32_t rgbText);
void StPage(widget_t* page, uint32_t surface);
void StRadius(widget_t* w, int r);         /* 各状态统一设 round_radius */
void StPill(widget_t* w);                  /* round_radius = 高度/2 */
void StHairline(widget_t* w, int onDark);  /* 1px 分隔线（view 当线用） */

#endif /* ST_THEME_H */
