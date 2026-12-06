/* =====================================================================
 * src/core/tokens.c —— WCAG 2.1 对比度（见 tokens.h）
 * ===================================================================== */
#include "core/tokens.h"

#include <math.h>

static double Linearize(double c) {
  /* c 是 0..1 的 sRGB 分量 */
  return (c <= 0.03928) ? (c / 12.92) : pow((c + 0.055) / 1.055, 2.4);
}

static double Luminance(uint32_t rgb) {
  double r = Linearize(((rgb >> 16) & 0xffu) / 255.0);
  double g = Linearize(((rgb >> 8) & 0xffu) / 255.0);
  double b = Linearize((rgb & 0xffu) / 255.0);
  return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

double StContrast(uint32_t fg, uint32_t bg) {
  double lf = Luminance(fg);
  double lb = Luminance(bg);
  double hi = (lf > lb) ? lf : lb;
  double lo = (lf > lb) ? lb : lf;
  return (hi + 0.05) / (lo + 0.05);
}

int StMeetsAA(double ratio, int largeText) {
  /* 1e-6 容差：4.5 这种整数阈值刚好落在边界上时不该因为浮点误差判负 */
  return ratio + 1e-6 >= (largeText ? 3.0 : 4.5);
}
