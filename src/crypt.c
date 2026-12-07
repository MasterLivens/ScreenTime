/* =====================================================================
 * config.dat 的加密封装
 *
 * 2026-12 P3：算法从 CNG(BCrypt) 换成 src/core/crypto.c + src/core/blob.c。
 * 为什么要换：CNG 只有 Windows 有；而 config.dat 的字节格式必须跨平台一致，
 * 两套实现（Win 用 CNG、Linux 用别的）迟早对不上，一错就是丢用户配置/家长密码。
 * 现在只有一套实现，三平台通用，而且有单测和 CNG 互操作测试钉着：
 *   test/unit/blob_test.c            金样（Python 独立实现密封的）
 *   test/run_cfgcompat.ps1           和 CNG 字节级一致 + 能解这台机器上真实的 config.dat
 *   test/run_cfg_roundtrip.ps1       走 config.c 的真实存/取路径
 *
 * 随机盐/IV 仍然向平台要（PwRandomSalt）—— 那是平台层的事，见 docs/porting/plan.md。
 * ===================================================================== */
#include "crypt.h"
#include "passwd.h"
#include "core/blob.h"

/* 内置口令：和 exe 一起发出去，只用于"不让人直接翻配置文件"，不是真正的密钥。
 * 纯 ASCII，UTF-8 字节和字面量一致；老实现存的是 WCHAR、由 PwDerive 转 UTF-8，
 * 出来的字节完全相同，所以老文件照样解得开。 */
static const char kSecret[] = "ScreenTime/cfg/v1/9f2c7a41b8e35d60";

int CryptIsSealed(const void *blob, int blobLen)
{
    return StBlobIsSealed(blob, blobLen);
}

int CryptSeal(const void *plain, int plainLen, unsigned char **out, int *outLen)
{
    unsigned char salt[ST_AES_BLOCK], iv[ST_AES_BLOCK];

    if (!PwRandomSalt(salt, (int)sizeof salt)) return 0;
    if (!PwRandomSalt(iv, (int)sizeof iv)) return 0;

    return StBlobSealEx(kSecret, (int)sizeof(kSecret) - 1, salt, iv,
                        plain, plainLen, out, outLen);
}

int CryptOpen(const void *blob, int blobLen, unsigned char **out, int *outLen)
{
    return StBlobOpen(kSecret, (int)sizeof(kSecret) - 1, blob, blobLen, out, outLen);
}
