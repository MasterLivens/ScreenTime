#include "tinytest.h"

void SessionTestsRun(void);
void PolicyTestsRun(void);
void ModelListTestsRun(void);
void TokensTestsRun(void);
void CryptoTestsRun(void);
void BlobTestsRun(void);
void HttpTestsRun(void);
void PlatformTestsRun(void);
#ifdef ST_HAVE_TLS_TESTS
void TlsTests_Run(void);
void NetFetchTestsRun(void);
#endif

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
  HttpTestsRun();
  PlatformTestsRun();
#ifdef ST_HAVE_TLS_TESTS
  TlsTests_Run();
  NetFetchTestsRun();
#endif
  return TtSummary();
}
