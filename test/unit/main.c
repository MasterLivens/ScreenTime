#include "tinytest.h"

void SessionTestsRun(void);
void PolicyTestsRun(void);
void ModelListTestsRun(void);
void TokensTestsRun(void);
void CryptoTestsRun(void);
void BlobTestsRun(void);
void HttpTestsRun(void);
void PlatformTestsRun(void);
void WindowTestsRun(void);
#ifdef ST_HAVE_TLS_TESTS
void TlsTests_Run(void);
void NetFetchTestsRun(void);
#endif

int main(void) {
  /* 行缓冲：进程一旦段错误，块缓冲里的输出会全丢，日志里连"崩在哪个测试"都看不出来
     （CI 上就是这么难查的）。逐行 flush 换来的诊断值这个钱。 */
  setvbuf(stdout, NULL, _IOLBF, 0);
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
  WindowTestsRun();
#ifdef ST_HAVE_TLS_TESTS
  TlsTests_Run();
  NetFetchTestsRun();
#endif
  return TtSummary();
}
