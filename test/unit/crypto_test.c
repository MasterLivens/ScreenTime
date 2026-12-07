/* =====================================================================
 * src/core/crypto.c 的单测
 *
 * 这些定值不是我们自己算出来的，是外部实现（Python hashlib / NIST 公开向量）算的。
 * 意义：谁改了 PBKDF2 参数、SHA 实现或 AES 实现，这里先红，而不是等现网用户的
 * config.dat / 家长密码解不开才发现。
 * ===================================================================== */
#include "tinytest.h"
#include "core/crypto.h"

#include <string.h>

/* ---- 小工具：hex 双向 ---- */

static int HexNib(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int HexToBin(const char *hex, unsigned char *out, int cap)
{
    int n = 0;
    while (hex[2 * n] && hex[2 * n + 1]) {
        int hi = HexNib(hex[2 * n]), lo = HexNib(hex[2 * n + 1]);
        if (hi < 0 || lo < 0 || n >= cap) break;
        out[n++] = (unsigned char)((hi << 4) | lo);
    }
    return n;
}

static void BinToHex(const unsigned char *in, int n, char *out)
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < n; i++) {
        out[i * 2]     = hex[(in[i] >> 4) & 0xF];
        out[i * 2 + 1] = hex[in[i] & 0xF];
    }
    out[n * 2] = 0;
}

static void ExpectHex(const unsigned char *got, int n, const char *wantHex, const char *msg)
{
    char buf[256];
    if (n * 2 + 1 > (int)sizeof buf) { TT_OK(0, "ExpectHex 缓冲太小"); return; }
    BinToHex(got, n, buf);
    TT_EQS(buf, wantHex, msg);
}

/* 1e6 个 'a'（测流式缓冲 + 64 位长度字段），定义在下面 */
static void Sha256OneMillion(unsigned char out[32]);

/* ===================================================================== */

void CryptoTestsRun(void)
{
    unsigned char d[64];

    TT_CASE("crypto: SHA-256 定值");
    StSha256((const unsigned char *)"abc", 3, d);
    ExpectHex(d, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "SHA-256(\"abc\")");
    StSha256((const unsigned char *)"", 0, d);
    ExpectHex(d, 32, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
              "SHA-256(\"\")");

    TT_CASE("crypto: SHA-256 跨块（1e6 个 'a'，测流式缓冲/长度字段）");
    {
        Sha256OneMillion(d);
        ExpectHex(d, 32, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
                  "SHA-256('a'*1000000)");
    }

    TT_CASE("crypto: HMAC-SHA256（RFC 4231 用例 2 + 超长密钥）");
    StHmacSha256((const unsigned char *)"Jefe", 4,
                 (const unsigned char *)"what do ya want for nothing?", 28, d);
    ExpectHex(d, 32, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
              "HMAC(key=Jefe)");
    {
        unsigned char longkey[200];
        memset(longkey, 'a', sizeof longkey);
        StHmacSha256(longkey, (int)sizeof longkey, (const unsigned char *)"test", 4, d);
        ExpectHex(d, 32, "fc740f6e9204bad8a5d44e081c493b0718bd71421e512c989073b4c54c258a88",
                  "HMAC(key>64 先哈希)");
    }

    TT_CASE("crypto: PBKDF2-HMAC-SHA256（家长密码/config.dat 密钥的来路）");
    StPbkdf2Sha256((const unsigned char *)"password", 8,
                   (const unsigned char *)"salt", 4, 1, d, 32);
    ExpectHex(d, 32, "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b",
              "PBKDF2 c=1");
    StPbkdf2Sha256((const unsigned char *)"password", 8,
                   (const unsigned char *)"salt", 4, 2, d, 32);
    ExpectHex(d, 32, "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43",
              "PBKDF2 c=2");
    StPbkdf2Sha256((const unsigned char *)"password", 8,
                   (const unsigned char *)"whats the password with 20000 iterations",
                   (int)strlen("whats the password with 20000 iterations"),
                   20000, d, 32);
    ExpectHex(d, 32, "b544565b60419dc7dd00cea46839add3c41070069ad58397a0a2e9609635484b",
              "PBKDF2 c=20000");

    TT_CASE("crypto: PBKDF2 出 40 字节 = 跨两个块（T1||T2 前 8 字节）");
    StPbkdf2Sha256((const unsigned char *)"password", 8,
                   (const unsigned char *)"salt", 4, 1, d, 40);
    ExpectHex(d, 40,
              "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b4dbf3a2f3dad3377",
              "PBKDF2 dkLen=40");

    TT_CASE("crypto: config.dat 的密钥派生（内置口令 + iter=12000）");
    {
        static const char kCfgSecret[] = "ScreenTime/cfg/v1/9f2c7a41b8e35d60";
        unsigned char salt[16];
        for (int i = 0; i < 16; i++) salt[i] = (unsigned char)i;
        StPbkdf2Sha256((const unsigned char *)kCfgSecret, (int)strlen(kCfgSecret),
                       salt, 16, 12000, d, 32);
        ExpectHex(d, 32, "269a5633b6258e721122eb0bf2f0e79593bb7b22a7dd0a32a40f7bf02ce6c522",
                  "config.dat 密钥（换了口令/迭代次数就会红）");
    }

    TT_CASE("crypto: AES-256-CBC（NIST SP 800-38A F.5.1 AES-256-CBC 向量）");
    {
        unsigned char key[32], iv[16], pt[64], ct[128];
        int ctLen = 0;
        HexToBin("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4", key, 32);
        HexToBin("000102030405060708090a0b0c0d0e0f", iv, 16);
        HexToBin("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                 "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710", pt, 64);
        TT_OK(StAes256CbcEncrypt(key, iv, pt, 64, ct, (int)sizeof ct, &ctLen),
              "AES-CBC 加密返回成功");
        TT_EQI(ctLen, 80, "64 字节明文 + PKCS#7 = 80 字节密文");
        ExpectHex(ct, 64,
                  "f58c4c04d6e5f1ba779eabfb5f7bfbd69cfc4e967edb808d679f777bc6702c7d"
                  "39f23369a9d9bacfa530e26304231461b2eb05e2c39be9fcda6c19078c6a9d1b",
                  "前 4 块必须和 NIST 向量一致（多出来的一块是填充块）");

        unsigned char back[128];
        int backLen = 0;
        TT_OK(StAes256CbcDecrypt(key, iv, ct, ctLen, back, (int)sizeof back, &backLen),
              "AES-CBC 解密返回成功");
        TT_EQI(backLen, 64, "解回来的长度");
        TT_OK(memcmp(back, pt, 64) == 0, "往返一致");
    }

    TT_CASE("crypto: AES-CBC 边界/坏输入");
    {
        unsigned char key[32], iv[16], pt[3], ct[64], out[64];
        int n = 0;
        memset(key, 0x11, sizeof key);
        memset(iv, 0x22, sizeof iv);
        memcpy(pt, "abc", 3);

        TT_EQI(StAes256CbcEncrypt(key, iv, pt, 3, ct, 15, &n), 0, "outCap 不够要失败（3 字节要 16 字节空间）");
        TT_OK(StAes256CbcEncrypt(key, iv, pt, 3, ct, (int)sizeof ct, &n), "3 字节也能加密");
        TT_EQI(n, 16, "3 字节 -> 一块");

        TT_EQI(StAes256CbcDecrypt(key, iv, ct, 15, out, (int)sizeof out, &n), 0,
               "密文长度不是 16 的倍数要失败");
        TT_EQI(StAes256CbcDecrypt(key, iv, ct, 0, out, (int)sizeof out, &n), 0,
               "空密文要失败");
        TT_EQI(StAes256CbcDecrypt(key, iv, ct, 16, out, 8, &n), 0, "outCap 不够要失败");

        /* 错钥匙：填充几乎必然不合法（CNG 也是失败退出） */
        unsigned char wrong[32];
        memset(wrong, 0x33, sizeof wrong);
        TT_EQI(StAes256CbcDecrypt(wrong, iv, ct, 16, out, (int)sizeof out, &n), 0,
               "错密钥解不开（靠填充校验）");

        /* 0 长度明文：整块填充，能解回 0 长度 */
        TT_OK(StAes256CbcEncrypt(key, iv, pt, 0, ct, (int)sizeof ct, &n), "空明文也能加密");
        TT_EQI(n, 16, "空明文 -> 一个填充块");
        TT_OK(StAes256CbcDecrypt(key, iv, ct, 16, out, (int)sizeof out, &n), "空明文往返解密");
        TT_EQI(n, 0, "空明文往返长度 0");
    }

    TT_CASE("crypto: 常量时间比较 + SecureZero");
    {
        unsigned char a[4] = { 1, 2, 3, 4 }, b[4] = { 1, 2, 3, 4 }, c[4] = { 1, 2, 3, 5 };
        TT_OK(StConstTimeEq(a, b, 4), "相等");
        TT_OK(!StConstTimeEq(a, c, 4), "不等");
        TT_OK(!StConstTimeEq(a, b, 0), "长度 0 不算相等（调用方要用固定长度）");
        StSecureZero(a, 4);
        TT_OK(a[0] == 0 && a[1] == 0 && a[2] == 0 && a[3] == 0, "SecureZero 清零");
    }
}

/* 1MB 静态缓冲：让 SHA 的内部缓冲跨很多个 64 字节块，并覆盖 64 位长度字段 */
static void Sha256OneMillion(unsigned char out[32])
{
    /* StSha256 是一次性的，这里用 64KB 的块反复调不行（会各自哈希）。
     * 所以直接构造超长缓冲：1MB 栈上放不下，用静态数组。 */
    static unsigned char buf[1000000];
    static int inited = 0;
    if (!inited) {
        memset(buf, 'a', sizeof buf);
        inited = 1;
    }
    StSha256(buf, (int)sizeof buf, out);
}
