/* =====================================================================
 * ScreenTime —— 设计令牌层实现（见 theme.h / 仓库根 DESIGN.md）
 * ===================================================================== */
#include "theme.h"

#include <stdio.h>
#include <string.h>

/* 颜色值只写在 src/core/tokens.h（ST_C_*），这里只做字段对应 ——
   这样单测能直接对界面在用的值做对比度断言，不会出现"测的是一套、画的是另一套"。 */
const StPal PAL = {
  ST_C_canvas,        /* {colors.canvas} */
  ST_C_parchment,     /* {colors.canvas-parchment} */
  ST_C_pearl,         /* {colors.surface-pearl} */
  ST_C_tile1,         /* {colors.surface-tile-1} */
  ST_C_tile2,         /* {colors.surface-tile-2} */
  ST_C_tile3,         /* {colors.surface-tile-3} */
  ST_C_black,         /* {colors.surface-black} */
  ST_C_ink,           /* {colors.ink} */
  ST_C_onDark,        /* {colors.body-on-dark} */
  ST_C_bodyMuted,     /* {colors.body-muted} */
  ST_C_ink80,         /* {colors.ink-muted-80} */
  ST_C_ink48,         /* {colors.ink-muted-48} */
  ST_C_primary,       /* {colors.primary} Action Blue */
  ST_C_primaryFocus,  /* {colors.primary-focus} */
  ST_C_primaryOnDark, /* {colors.primary-on-dark} */
  ST_C_onPrimary,     /* {colors.on-primary} */
  ST_C_hairline,      /* {colors.hairline} */
  ST_C_dividerSoft,   /* {colors.divider-soft} */
  ST_C_hairlineDark,  /* EXT */
  ST_C_tileBtn,       /* EXT */
  ST_C_error,         /* EXT 深色面错误文字 */
  ST_C_errorOnLight,  /* EXT 浅色面错误文字 */
  ST_C_primaryHover,  /* EXT */
  ST_C_primaryPressed,/* EXT */
  ST_C_pearlHover,    /* EXT */
  ST_C_pearlPressed,  /* EXT */
  ST_C_hoverOnDark,   /* EXT */
};

/* 主题里带状态：normal/over/pressed/focused/disable，外加编辑框的
   empty/changed/error。设一个状态时其余状态仍会落到主题默认值（浅灰），
   所以每个控件都要把自己所有状态覆盖掉。 */
static const char* const kBtnStates[] = {"normal",     "over",    "pressed", "focused",
                                         "disable",    "checked", "unchecked",
                                         "normal_of_checked", "focused_of_checked",
                                         "over_of_checked", "pressed_of_checked",
                                         "disable_of_checked", "disable_of_unchecked"};
static const char* const kEditStates[] = {"normal",  "over",    "focused", "disable",
                                          "changed", "empty",   "empty_focus", "error"};
/* 圆角/底色要覆盖每一个状态：AWTK 在输入框为空时用 empty / empty_focus，
   漏了它们就会在没文字时退回主题的方角（密码框一开始是空的，所以看着像方形）。*/
static const char* const kAllStates[] = {"normal", "over",    "pressed", "focused",
                                         "disable", "checked", "changed",
                                         "empty",   "empty_focus", "error"};

uint32_t StCol(uint32_t rgb) {
  return color_init((uint8_t)((rgb >> 16) & 0xff), (uint8_t)((rgb >> 8) & 0xff),
                    (uint8_t)(rgb & 0xff), 0xff)
      .color;
}

uint32_t StColA(uint32_t rgb, int a) {
  return color_init((uint8_t)((rgb >> 16) & 0xff), (uint8_t)((rgb >> 8) & 0xff),
                    (uint8_t)(rgb & 0xff), (uint8_t)a)
      .color;
}

static void setC(widget_t* w, const char* state, const char* key, uint32_t packed) {
  char name[64];
  if (w == NULL) return;
  snprintf(name, sizeof(name), "%s:%s", state, key);
  widget_set_style_color(w, name, packed);
}

static void setI(widget_t* w, const char* state, const char* key, int v) {
  char name[64];
  if (w == NULL) return;
  snprintf(name, sizeof(name), "%s:%s", state, key);
  widget_set_style_int(w, name, v);
}

static void fillC(widget_t* w, const char* const* states, int nr, const char* key, uint32_t packed) {
  int i;
  for (i = 0; i < nr; i++) setC(w, states[i], key, packed);
}

static void fillI(widget_t* w, const char* const* states, int nr, const char* key, int v) {
  int i;
  for (i = 0; i < nr; i++) setI(w, states[i], key, v);
}

void StRadius(widget_t* w, int r) {
  if (w == NULL) return;
  if (r < 0) r = 0;
  fillI(w, kAllStates, (int)(sizeof(kAllStates) / sizeof(kAllStates[0])), "round_radius", r);
}

void StPill(widget_t* w) {
  if (w == NULL) return;
  StRadius(w, w->h / 2);
}

void StLabel(widget_t* l, int fontSize, uint32_t rgbText) {
  if (l == NULL) return;
  widget_set_style_int(l, "font_size", fontSize);
  widget_set_style_color(l, "text_color", StCol(rgbText));
}

void StPage(widget_t* page, uint32_t surface) {
  if (page == NULL) return;
  fillC(page, kAllStates, (int)(sizeof(kAllStates) / sizeof(kAllStates[0])), "bg_color",
        StCol(surface));
}

/* 1px 分隔线：用一个高度为 1 的 view 当线用（AWTK 没有 border-only 控件） */
void StHairline(widget_t* w, int onDark) {
  if (w == NULL) return;
  StPage(w, onDark ? PAL.hairlineDark : PAL.hairline);
  StRadius(w, 0);
}

/* {component.store-utility-card}：白卡 + 1px hairline + {rounded.lg}，无阴影 */
void StCard(widget_t* c, int onDark) {
  if (c == NULL) return;
  StPage(c, onDark ? PAL.tile2 : PAL.canvas);
  StRadius(c, R_LG);
  fillC(c, kAllStates, (int)(sizeof(kAllStates) / sizeof(kAllStates[0])), "border_color",
        StCol(onDark ? PAL.hairlineDark : PAL.hairline));
  fillI(c, kAllStates, (int)(sizeof(kAllStates) / sizeof(kAllStates[0])), "border_width", 1);
}

static int nrBtnStates(void) {
  return (int)(sizeof(kBtnStates) / sizeof(kBtnStates[0]));
}

void StButton(widget_t* b, StBtnKind kind, int onDark) {
  uint32_t bgN, bgP, fg, bd;
  uint32_t bgH, bgPr, fgH, fgPr;
  int bw = 1;
  int round = -1; /* -1：按高度取胶囊半径 */

  if (b == NULL) return;

  switch (kind) {
    case BTN_PRIMARY_PILL: /* {component.button-primary} */
      bgN = PAL.primary;
      bgP = PAL.primary; /* DESIGN.md：按压反馈是 scale(0.95) 而不是换色，
                            AWTK 没有缩放，只能保持同一个 hex（下面用 1px 位移给反馈） */
      fg = PAL.onPrimary;
      bd = PAL.primary;
      break;
    case BTN_GHOST_PILL: /* {component.button-secondary-pill} */
      bgN = bgP = onDark ? PAL.black : PAL.canvas;
      fg = onDark ? PAL.primaryOnDark : PAL.primary;
      bd = onDark ? PAL.primaryOnDark : PAL.primary;
      break;
    case BTN_PEARL_CAPSULE: /* {component.button-pearl-capsule}（深色面上用 EXT 底） */
      bgN = onDark ? PAL.tileBtn : PAL.pearl;
      bgP = onDark ? PAL.tile2 : PAL.parchment;
      fg = onDark ? PAL.onDark : PAL.ink80;
      bd = onDark ? PAL.hairlineDark : PAL.dividerSoft;
      round = R_MD;
      break;
    case BTN_TEXT_LINK: /* {component.text-link} / {component.text-link-on-dark} */
      bgN = bgP = 0x000000; /* 配合 alpha 0 使用，见下 */
      fg = onDark ? PAL.primaryOnDark : PAL.primary;
      bd = 0x000000;
      bw = 0;
      break;
    case BTN_CHIP: /* {component.configurator-option-chip} */
    case BTN_CHIP_ON: /* ...-selected：描边升级成 2px。
                         用 primary 而不是 primaryFocus：蓝色细边是「键盘焦点」专用，
                         两种意思共用一个颜色就分不清是选中了还是光标在上面。 */
      bgN = bgP = onDark ? PAL.tile2 : PAL.canvas;
      fg = onDark ? PAL.onDark : PAL.ink;
      bd = (kind == BTN_CHIP_ON) ? PAL.primary : (onDark ? PAL.hairlineDark : PAL.hairline);
      bw = (kind == BTN_CHIP_ON) ? 2 : 1;
      break;
    case BTN_STEP_CHIP: /* {component.button-icon-circular} 的方形界面版 */
      bgN = bgP = onDark ? PAL.tile2 : PAL.canvas;
      fg = onDark ? PAL.onDark : PAL.ink;
      bd = onDark ? PAL.hairlineDark : PAL.hairline;
      round = R_SM;
      break;
    default:
      return;
  }

  /* 全部状态一次覆盖，避免主题的浅灰默认值漏出来 */
  fillC(b, kBtnStates, nrBtnStates(), "bg_color",
        (kind == BTN_TEXT_LINK) ? StColA(bgN, 0) : StCol(bgN));
  fillC(b, kBtnStates, nrBtnStates(), "text_color", StCol(fg));
  fillC(b, kBtnStates, nrBtnStates(), "border_color",
        (bw == 0) ? StColA(bd, 0) : StCol(bd));
  fillI(b, kBtnStates, nrBtnStates(), "border_width", bw);
  fillI(b, kBtnStates, nrBtnStates(), "x_offset", 0);
  fillI(b, kBtnStates, nrBtnStates(), "y_offset", 0);

  /* hover / 按压反馈：AWTK 没有 scale、也没有过渡动画，只能换一档实心色 +
     1px 位移。不写这两态的话鼠标悬停/点下去什么变化都没有（走查里这条直接不及格）。 */
  bgH = bgN; bgPr = bgP; fgH = fg; fgPr = fg;
  switch (kind) {
    case BTN_PRIMARY_PILL:
      bgH = PAL.primaryHover;   bgPr = PAL.primaryPressed;
      break;
    case BTN_GHOST_PILL: /* 白底 + 蓝描边：hover 只换底，不能变实心蓝 */
      bgH = onDark ? PAL.tile3 : PAL.parchment;
      bgPr = onDark ? PAL.tile2 : PAL.dividerSoft;
      break;
    case BTN_PEARL_CAPSULE:
      bgH = onDark ? PAL.hoverOnDark : PAL.pearlHover;
      bgPr = onDark ? PAL.tile2 : PAL.pearlPressed;
      break;
    case BTN_CHIP:
    case BTN_CHIP_ON:
    case BTN_STEP_CHIP:
      bgH = onDark ? PAL.tileBtn : PAL.pearlHover;
      bgPr = onDark ? PAL.tile3 : PAL.pearlPressed;
      break;
    default: /* BTN_TEXT_LINK：只换文字色，底始终透明 */
      fgH = onDark ? PAL.onDark : PAL.primaryFocus;
      fgPr = onDark ? PAL.primaryOnDark : PAL.primaryPressed;
      break;
  }

  setC(b, "over", "bg_color", (kind == BTN_TEXT_LINK) ? StColA(bgH, 0) : StCol(bgH));
  setC(b, "pressed", "bg_color", (kind == BTN_TEXT_LINK) ? StColA(bgPr, 0) : StCol(bgPr));
  if (kind != BTN_TEXT_LINK) {
    setC(b, "over", "border_color", StCol(bgH));
    setC(b, "pressed", "border_color", StCol(bgPr));
  }
  setC(b, "over", "text_color", StCol(fgH));
  setC(b, "pressed", "text_color", StCol(fgPr));
  /* 开关（checked）的 hover/按压走另一个状态名，不写就会退回 normal 色 */
  setC(b, "over_of_checked", "bg_color", StCol(bgH));
  setC(b, "over_of_checked", "text_color", StCol(fgH));
  setC(b, "pressed_of_checked", "bg_color", StCol(bgPr));
  setC(b, "pressed_of_checked", "text_color", StCol(fgPr));

  /* 焦点环：键盘 Tab 过来的时候要看得见（与输入框同一个 Focus Blue） */
  setC(b, "focused", "border_color", StCol(PAL.primaryFocus));
  setI(b, "focused", "border_width", (bw == 0) ? 0 : 2);
  setC(b, "focused_of_checked", "border_color", StCol(PAL.primaryFocus));

  setI(b, "pressed", "x_offset", 1);
  setI(b, "pressed", "y_offset", 1);

  /* 禁用态：{colors.ink-muted-48} 的文字 + 软分隔线底 */
  setC(b, "disable", "bg_color", StCol(onDark ? PAL.tile3 : PAL.dividerSoft));
  setC(b, "disable", "text_color", StCol(onDark ? PAL.tileBtn : PAL.ink48));
  setC(b, "disable", "border_color", StCol(onDark ? PAL.tile3 : PAL.dividerSoft));

  if (round > 0) {
    int r = round;
    if (b->h > 0 && r > b->h / 2) r = b->h / 2;
    StRadius(b, r);
  } else {
    StPill(b);
  }
}

/* {component.search-input}：胶囊输入框（Focus Blue 2px 描边做焦点环） */
void StEdit(widget_t* e, int onDark) {
  int n = (int)(sizeof(kEditStates) / sizeof(kEditStates[0]));
  if (e == NULL) return;

  /* 深色面上输入框用 {colors.surface-tile-1} 而不是次级按钮底：
     纯黑背景上 #272729 + #4a4a4c 描边才像 Apple 的深色表单 */
  fillC(e, kEditStates, n, "bg_color", StCol(onDark ? PAL.tile1 : PAL.canvas));
  fillC(e, kEditStates, n, "text_color", StCol(onDark ? PAL.onDark : PAL.ink));
  fillC(e, kEditStates, n, "border_color", StCol(onDark ? PAL.hairlineDark : PAL.hairline));
  fillI(e, kEditStates, n, "border_width", 1);
  fillI(e, kEditStates, n, "text_align_h", ALIGN_H_LEFT);

  /* 占位/空态用 ink-muted-48（DESIGN.md：{colors.ink-muted-48} 是次要文字） */
  setC(e, "empty", "text_color", StCol(onDark ? PAL.bodyMuted : PAL.ink48));
  setC(e, "empty_focus", "text_color", StCol(onDark ? PAL.bodyMuted : PAL.ink48));
  /* 错误态（EXT）：文字变红，底不变。浅色面用 #d70015（#ff3b30 在白底不过 AA） */
  setC(e, "error", "text_color", StCol(onDark ? PAL.error : PAL.errorOnLight));
  /* 焦点环：{component.button-primary-focus} 的 2px Focus Blue */
  setC(e, "focused", "border_color", StCol(PAL.primaryFocus));
  setC(e, "focused", "empty", StCol(onDark ? PAL.bodyMuted : PAL.ink48));
  setC(e, "focused", "empty_focus", StCol(onDark ? PAL.bodyMuted : PAL.ink48));
  setI(e, "focused", "border_width", 2);

  StRadius(e, e->h > 0 ? e->h / 2 : R_LG);

  /* 胶囊里文字要留左右内边距 */
  widget_set_prop_int(e, "left_margin", 18);
  widget_set_prop_int(e, "right_margin", 18);
}
