/* =====================================================================
 * src/core/blob.c 的单测：config.dat 的容器格式
 *
 * 金样（kBlobGoldenHex）不是 C 自己算的，是 tools/goldencfg.py（纯 Python、另一套
 * 独立实现）密封的。C 解不开 = 格式或算法被改坏 =
 * "现网用户的 config.dat 打不开"那种事故。
 *
 * 这个文件由 tools/gen_blob_test.py 生成——改金样请改脚本，别手改十六进制。
 * ===================================================================== */
#include "tinytest.h"
#include "core/blob.h"

#include <stdlib.h>
#include <string.h>

/* 和 src/crypt.c 的 kSecret 一致（换了内置口令，这里当场红） */
static const char kSecret[] = "ScreenTime/cfg/v1/9f2c7a41b8e35d60";

/* 金样用固定盐/IV，所以密封结果也是确定性的，能逐字节比对 */
static const unsigned char kSalt[16] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
};
static const unsigned char kIv[16] = {
    0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
    0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff
};

static const char kPlain[] =
    "; ScreenTime 配置（金样，不是真用户数据）\r\ninter"
    "face_version = 1.1.11\r\nlimit_minutes = 45\r\nbreak_minutes = 1"
    "0\r\nwarn_minutes = 5\r\nnote = 家长密码用 PBKDF2-HMAC-SHA2"
    "56 存\r\n";

static const char kBlobGoldenHex[] =
    "5354434601000000e02e0000000102030405060708090a0b0c0d0e0ff0f1f2f3"
    "f4f5f6f7f8f9fafbfcfdfeff1b293690e36b08db115b9ad5ea5c4e7bdc0f6078"
    "7a52a987fe6c0b4b8c93c8160420384f783e13d62cfa4532350cec79fe36629e"
    "1c72da5c91a778a7a578c66b81b6e10bb469c25a6bff4ce1862ad38a977dd02c"
    "6261a5841433cc4d98c3562d736107bd651d072f85ac4eadb5f0fc120e1d04f0"
    "c01462ac82ca78fb115cefbb2a10fd22a697ba076f39caa57604730037dd61d8"
    "5115ec1abeb659fb4db2cf56626d1924536f943163ea7035ef05cb2ffcb114f7"
    "e9096000279869dd503f5e60"
    "";

static int HexToBin(const char *hex, unsigned char *out, int cap)
{
    int n = 0;
    while (hex[2 * n] && hex[2 * n + 1]) {
        char ch = hex[2 * n], cl = hex[2 * n + 1];
        int hi = (ch <= '9') ? ch - '0' : ((ch | 0x20) - 'a' + 10);
        int lo = (cl <= '9') ? cl - '0' : ((cl | 0x20) - 'a' + 10);
        if (hi < 0 || hi > 15 || lo < 0 || lo > 15 || n >= cap) break;
        out[n++] = (unsigned char)((hi << 4) | lo);
    }
    return n;
}

void BlobTestsRun(void)
{
    unsigned char golden[512];
    int goldenLen = HexToBin(kBlobGoldenHex, golden, (int)sizeof golden);
    int plainLen = (int)strlen(kPlain);

    TT_CASE("blob: 头部/识别");
    TT_EQI(goldenLen, 236, "金样 236 字节（44 头 + 192 密文）");
    TT_OK(StBlobIsSealed(golden, goldenLen), "STCF 认得出来");
    TT_OK(!StBlobIsSealed(kPlain, plainLen), "明文配置不算封密（老版本走这条路）");
    TT_OK(!StBlobIsSealed(golden, ST_BLOB_HDR), "只有头部长度不算封密");
    TT_OK(!StBlobIsSealed(NULL, goldenLen), "NULL 不崩");

    {
        int ver = 0, iter = 0;
        unsigned char salt[16], iv[16];
        TT_OK(StBlobHeader(golden, goldenLen, &ver, &iter, salt, iv), "头部解析");
        TT_EQI(ver, 1, "版本号");
        TT_EQI(iter, 12000, "迭代次数（改了就和老文件不兼容）");
        TT_OK(memcmp(salt, kSalt, 16) == 0, "盐");
        TT_OK(memcmp(iv, kIv, 16) == 0, "IV");
    }

    TT_CASE("blob: 解金样 = Python 那套实现密封的内容");
    {
        unsigned char *out = NULL;
        int outLen = 0;
        TT_OK(StBlobOpen(kSecret, (int)strlen(kSecret), golden, goldenLen, &out, &outLen),
              "解开金样");
        TT_EQI(outLen, plainLen, "长度一致");
        TT_OK(out && outLen == plainLen && memcmp(out, kPlain, (size_t)plainLen) == 0,
              "内容逐字节一致（UTF-8，含中文）");
        free(out);
    }

    TT_CASE("blob: 密封结果逐字节可复现（钉死整个格式）");
    {
        unsigned char *out = NULL;
        int outLen = 0;
        TT_OK(StBlobSealEx(kSecret, (int)strlen(kSecret), kSalt, kIv,
                           kPlain, plainLen, &out, &outLen), "密封");
        TT_EQI(outLen, goldenLen, "长度和金样一样");
        TT_OK(out && outLen == goldenLen && memcmp(out, golden, (size_t)goldenLen) == 0,
              "magic/版本/迭代/盐/IV/密文全一致");
        free(out);
    }

    TT_CASE("blob: 坏输入必须解不开（不能吐垃圾配置）");
    {
        unsigned char tmp[512];
        unsigned char *out = NULL;
        int outLen = 0;

        TT_OK(!StBlobOpen("wrong secret", 12, golden, goldenLen, &out, &outLen),
              "口令不对解不开");
        TT_OK(out == NULL, "失败时不返回缓冲");

        memcpy(tmp, golden, goldenLen);
        tmp[goldenLen - 1] ^= 0x01;
        TT_OK(!StBlobOpen(kSecret, (int)strlen(kSecret), tmp, goldenLen, &out, &outLen),
              "密文被动过 -> 解不开");

        memcpy(tmp, golden, goldenLen);
        tmp[4] = 2;
        TT_OK(!StBlobOpen(kSecret, (int)strlen(kSecret), tmp, goldenLen, &out, &outLen),
              "版本不认识 -> 不解");

        memcpy(tmp, golden, goldenLen);
        tmp[8] = 1; tmp[9] = 0; tmp[10] = 0; tmp[11] = 0;
        TT_OK(!StBlobOpen(kSecret, (int)strlen(kSecret), tmp, goldenLen, &out, &outLen),
              "迭代次数不在 [1000,1000000] -> 不解");

        TT_OK(!StBlobOpen(kSecret, (int)strlen(kSecret), golden, goldenLen - 5, &out, &outLen),
              "截断过的密文 -> 不解");
        TT_OK(!StBlobOpen(kSecret, (int)strlen(kSecret), golden, ST_BLOB_HDR, &out, &outLen),
              "空密文 -> 不解");
    }

    TT_CASE("blob: 小串往返 + 末尾 NUL");
    {
        static const char small[] = "a = 1\r\nb = 2\r\n";
        unsigned char *sealed = NULL, *out = NULL;
        int sealedLen = 0, outLen = 0;
        TT_OK(StBlobSealEx(kSecret, (int)strlen(kSecret), kSalt, kIv,
                           small, (int)strlen(small), &sealed, &sealedLen), "密封小串");
        TT_EQI(sealedLen, ST_BLOB_HDR + 16, "12 字节明文 -> 一块密文");
        TT_OK(StBlobOpen(kSecret, (int)strlen(kSecret), sealed, sealedLen, &out, &outLen),
              "解回来");
        TT_EQI(outLen, (int)strlen(small), "长度一致");
        TT_OK(out && out[outLen] == 0, "末尾补了 NUL（老代码用 strlen）");
        free(out);
        free(sealed);
    }
}
