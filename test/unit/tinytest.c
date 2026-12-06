#include "tinytest.h"

int  tt_checks = 0;
int  tt_fails  = 0;
const char *tt_case = "(no case)";

void TtCase(const char *name) {
  tt_case = name;
  printf("\n-- %s\n", name);
}

int TtSummary(void) {
  printf("\n=================================\n");
  printf("检查 %d 项，失败 %d 项\n", tt_checks, tt_fails);
  printf("=================================\n");
  return tt_fails ? 1 : 0;
}
