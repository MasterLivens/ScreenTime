/* =====================================================================
 * tools/cfgcompat.c —— 只在 Windows 上跑的"字节级一致"检查
 *
 * 现网用户的 config.dat 和家长密码哈希都是 CNG（BCrypt）写出来的。P3 把
 * CNG 换成 src/core/crypto.c 的可移植实现，一旦参数对不上，用户配置和家长
 * 密码就全废 —— 这类错误不能靠肉眼看出，所以这里把两套实现放在一起对：
 *
 *   1) CNG 密封 -> 可移植实现打开
 *   2) 可移植实现密封 -> CNG 打开
 *   3) 密封结果逐字节相同（头、盐、IV、密文）
 *   4) PBKDF2：CNG BCryptDeriveKeyPBKDF2 vs StPbkdf2Sha256（含中文口令）
 *   5) 可选：--file <config.dat> 用可移植实现解真实配置文件，只打印长度和键名，
 *      不打印任何值（免得把口令/接口 key 泄进日志）
 *
 *   编译：gcc tools/cfgcompat.c src/core/crypto.c src/core/blob.c -lbcrypt -o cfgcompat.exe
 *   跑  ：test/run_cfgcompat.ps1（CI 的 app job 也跑这个）
 * ===================================================================== */
#include <windows.h>
#include <bcrypt.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/blob.h"
#include "core/crypto.h"

static const char kSecret[] = "ScreenTime/cfg/v1/9f2c7a41b8e35d60";

static int g_fails = 0;

static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok) g_fails++;
}

/* ---------------- CNG：PBKDF2-HMAC-SHA256 ---------------- */
static int CngPbkdf2(const char *pass, const unsigned char *salt, int saltLen,
                     int iterations, unsigned char out[32])
{
    BCRYPT_ALG_HANDLE alg = NULL;
    int ok = 0;

    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL,
                                    BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0 || !alg)
        return 0;
    if (BCryptDeriveKeyPBKDF2(alg, (PUCHAR)pass, (ULONG)strlen(pass),
                              (PUCHAR)salt, (ULONG)saltLen,
                              (ULONGLONG)iterations, out, 32, 0) == 0)
        ok = 1;
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

/* ---------------- CNG：AES-256-CBC + PKCS#7（和 src/crypt.c 里原来那段一样） ------------ */
static int CngAesCbc(int encrypt, const unsigned char key[32], const unsigned char iv[16],
                     const unsigned char *in, int inLen,
                     unsigned char *out, int outCap, int *outLen)
{
    BCRYPT_ALG_HANDLE alg = NULL, kh = NULL;
    unsigned char *obj = NULL;
    unsigned char ivbuf[16];
    DWORD objLen = 0, got = 0, need = 0;
    int ok = 0;

    /* BCrypt 会就地改 IV 缓冲区（链式模式的中间状态），传只读内存会当场炸。
     * 我们自己的 StAes256Cbc* 不改调用方给的 IV —— 这个差别本身就是要测的东西。 */
    memcpy(ivbuf, iv, 16);

    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) goto done;
    if (BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC,
                          sizeof(BCRYPT_CHAIN_MODE_CBC), 0) != 0) goto done;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen),
                          &got, 0) != 0) goto done;
    obj = (unsigned char *)malloc(objLen ? objLen : 1);
    if (!obj) goto done;
    if (BCryptGenerateSymmetricKey(alg, &kh, obj, objLen, (PUCHAR)key, 32, 0) != 0) goto done;

    if (encrypt) {
        if (BCryptEncrypt(kh, (PUCHAR)in, (ULONG)inLen, NULL, ivbuf, 16,
                          out, (ULONG)outCap, &need, BCRYPT_BLOCK_PADDING) != 0) goto done;
    } else {
        if (BCryptDecrypt(kh, (PUCHAR)in, (ULONG)inLen, NULL, ivbuf, 16,
                          out, (ULONG)outCap, &need, BCRYPT_BLOCK_PADDING) != 0) goto done;
    }
    *outLen = (int)need;
    ok = 1;

done:
    if (kh) BCryptDestroyKey(kh);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    free(obj);
    return ok;
}

/* ---------------- CNG：整个 STCF 容器（自己写一份，不依赖 src/crypt.c） ------------- */
static void Put32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static unsigned int Get32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int CngSeal(const char *plain, int plainLen, const unsigned char salt[16],
                   const unsigned char iv[16], unsigned char **out, int *outLen)
{
    unsigned char key[32];
    unsigned char *buf;
    int cap = plainLen + 32, n = 0;

    if (!CngPbkdf2(kSecret, salt, 16, ST_BLOB_ITER, key)) return 0;
    buf = (unsigned char *)calloc(1, (size_t)ST_BLOB_HDR + (size_t)cap);
    if (!buf) return 0;
    memcpy(buf, ST_BLOB_MAGIC, 4);
    Put32(buf + 4, ST_BLOB_VER);
    Put32(buf + 8, ST_BLOB_ITER);
    memcpy(buf + 12, salt, 16);
    memcpy(buf + 28, iv, 16);
    if (!CngAesCbc(1, key, iv, (const unsigned char *)plain, plainLen,
                   buf + ST_BLOB_HDR, cap, &n)) {
        free(buf);
        return 0;
    }
    *out = buf;
    *outLen = ST_BLOB_HDR + n;
    return 1;
}

static int CngOpen(const unsigned char *blob, int blobLen, unsigned char **out, int *outLen)
{
    unsigned char salt[16], iv[16], key[32];
    int iter, clen, n = 0;
    unsigned char *buf;

    if (blobLen <= ST_BLOB_HDR || memcmp(blob, ST_BLOB_MAGIC, 4) != 0) return 0;
    if ((int)Get32(blob + 4) != ST_BLOB_VER) return 0;
    iter = (int)Get32(blob + 8);
    memcpy(salt, blob + 12, 16);
    memcpy(iv, blob + 28, 16);
    clen = blobLen - ST_BLOB_HDR;
    if (clen <= 0 || (clen & 15) != 0) return 0;
    if (!CngPbkdf2(kSecret, salt, 16, iter, key)) return 0;
    buf = (unsigned char *)malloc((size_t)clen + 1);
    if (!buf) return 0;
    if (!CngAesCbc(0, key, iv, blob + ST_BLOB_HDR, clen, buf, clen, &n)) {
        free(buf);
        return 0;
    }
    buf[n] = 0;
    *out = buf;
    *outLen = n;
    return 1;
}

/* ---------------- 用例 ---------------- */

static void TestPbkdf2(void)
{
    /* 盐是二进制，不能靠 strlen（第一字节就可能是 0x00）—— 长度必须显式给 */
    static const unsigned char binSalt[16] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
    };
    struct Case { const char *pass; const unsigned char *salt; int saltLen; int iter; };
    static const struct Case cases[] = {
        { "password", (const unsigned char *)"salt", 4, 1 },
        { "password", (const unsigned char *)"salt", 4, 2 },
        { kSecret, binSalt, 16, 12000 },
        { "\xe5\xae\xb6\xe9\x95\xbf\xe5\x8f\xa3\xe4\xbb\xa4\xe7\xa4\xba\xe4\xbe\x8b",
          (const unsigned char *)"salt", 4, 1000 },
        { "a", (const unsigned char *)"b", 1, 100000 },
    };

    printf("-- PBKDF2-HMAC-SHA256: CNG vs src/core/crypto.c\n");
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        unsigned char a[32], b[32];
        const struct Case *c = &cases[i];
        int saltLen = c->saltLen;
        int ok1 = CngPbkdf2(c->pass, (const unsigned char *)c->salt, saltLen, c->iter, a);
        int ok2 = StPbkdf2Sha256((const unsigned char *)c->pass, (int)strlen(c->pass),
                                 (const unsigned char *)c->salt, saltLen, c->iter, b, 32);
        char msg[128];
        sprintf(msg, "iter=%d 两边都成功且字节一致", c->iter);
        Check(ok1 && ok2 && memcmp(a, b, 32) == 0, msg);
    }
}

static void TestBlobInterop(void)
{
    static const unsigned char salt[16] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
    };
    static const unsigned char iv[16] = {
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
        0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff
    };
    static const char plain[] =
        "; ScreenTime 配置\r\nlimit_minutes = 45\r\npw_iterations = 12000\r\n"
        "note = 中文和 emoji 🙂 也要原样回来\r\n";
    int plainLen = (int)strlen(plain);

    printf("-- config.dat 容器：CNG <-> 可移植实现\n");

    unsigned char *cng = NULL, *port = NULL;
    int cngLen = 0, portLen = 0;
    Check(CngSeal(plain, plainLen, salt, iv, &cng, &cngLen), "CNG 密封");
    Check(StBlobSealEx(kSecret, (int)strlen(kSecret), salt, iv, plain, plainLen,
                       &port, &portLen), "可移植实现密封");
    Check(cngLen == portLen && memcmp(cng, port, (size_t)portLen) == 0,
          "两边密封出来的字节完全一样（含头部/盐/IV/密文）");

    unsigned char *out = NULL;
    int outLen = 0;
    Check(StBlobOpen(kSecret, (int)strlen(kSecret), cng, cngLen, &out, &outLen),
          "可移植实现能解 CNG 写的文件");
    Check(out && outLen == plainLen && memcmp(out, plain, (size_t)plainLen) == 0,
          "解出来的内容逐字节一致");
    free(out);
    out = NULL; outLen = 0;

    Check(CngOpen(port, portLen, &out, &outLen), "CNG 能解可移植实现写的文件");
    Check(out && outLen == plainLen && memcmp(out, plain, (size_t)plainLen) == 0,
          "解出来的内容逐字节一致");
    free(out);

    free(cng);
    free(port);
}

static void TestRealFile(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { printf("-- 真实文件：%s 打不开，跳过\n", path); return; }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > (1 << 20)) { fclose(f); printf("-- 真实文件：大小异常\n"); return; }

    unsigned char *raw = (unsigned char *)malloc((size_t)sz);
    fread(raw, 1, (size_t)sz, f);
    fclose(f);

    printf("-- 真实文件（只打印长度和键名，不打印任何值）\n");
    Check(StBlobIsSealed(raw, (int)sz), "是密封过的 config.dat");

    int ver = 0, iter = 0;
    Check(StBlobHeader(raw, (int)sz, &ver, &iter, NULL, NULL), "头部合法");
    printf("     version=%d iter=%d blob=%ld bytes\n", ver, iter, sz);

    unsigned char *plain = NULL;
    int plainLen = 0;
    int ok = StBlobOpen(kSecret, (int)strlen(kSecret), raw, (int)sz, &plain, &plainLen);
    Check(ok, "可移植实现解开了这台机器上的 config.dat");
    if (ok && plain) {
        int keys = 0;
        char line[256];
        const char *p = (const char *)plain, *end = (const char *)plain + plainLen;
        printf("     明文 %d 字节，键：", plainLen);
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            const char *eol = nl ? nl : end;
            const char *eq = memchr(p, '=', (size_t)(eol - p));
            if (eq && eq > p) {
                int n = (int)(eq - p);
                while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\r')) n--;
                if (n > 0) {
                    int copy = n < (int)sizeof line ? n : (int)sizeof line - 1;
                    memcpy(line, p, (size_t)copy);
                    line[copy] = 0;
                    printf("%s%s", keys ? " " : "", line);
                    keys++;
                }
            }
            p = nl ? nl + 1 : end;
        }
        printf("\n     共 %d 个键\n", keys);
    }
    free(plain);
    free(raw);
}

int main(int argc, char **argv)
{
    printf("cfgcompat —— 证明" "可移植实现和 CNG 字节级一致\n");
    TestPbkdf2();
    TestBlobInterop();

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--file") == 0 && i + 1 < argc) TestRealFile(argv[++i]);
    }

    printf("=================================\n");
    printf("cfgcompat: %s\n", g_fails == 0 ? "全部一致（换掉 CNG 不会丢用户配置）"
                                          : "有不一致 —— 别动 config 格式！");
    printf("=================================\n");
    return g_fails == 0 ? 0 : 1;
}
