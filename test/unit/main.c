#include "tinytest.h"

void SessionTestsRun(void);
void PolicyTestsRun(void);
void ModelListTestsRun(void);
void TokensTestsRun(void);
void CryptoTestsRun(void);
void BlobTestsRun(void);
void PlatformTestsRun(void);

int main(void) {
  printf("=================================\n");
  printf("ScreenTime core + platform 单测（src/core + src/platform，跨平台）\n");
  printf("=================================\n");
  SessionTestsRun();
  PolicyTestsRun();
  ModelListTestsRun();
  TokensTestsRun();
  CryptoTestsRun();
  BlobTestsRun();
  PlatformTestsRun();
  return TtSummary();
}
