#include "tinytest.h"

void SessionTestsRun(void);
void PolicyTestsRun(void);
void ModelListTestsRun(void);
void TokensTestsRun(void);

int main(void) {
  printf("=================================\n");
  printf("ScreenTime core 单测（src/core，跨平台）\n");
  printf("=================================\n");
  SessionTestsRun();
  PolicyTestsRun();
  ModelListTestsRun();
  TokensTestsRun();
  return TtSummary();
}
