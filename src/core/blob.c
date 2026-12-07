/* =====================================================================
 * config.dat 密封格式（见 blob.h 的字节表）
 *
 * 由 src/crypt.c 里搬过来的，加密算法换成 src/core/crypto.c 的可移植实现。
 * 字节格式一字不改；和 CNG 的互操作由 tools/cfgcompat.c 证明（Windows 上跑）。
 * ===================================================================== */
#include "blob.h"

#include <stdlib.h>
#include <string.h>

static void Put32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static unsigned int Get32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

int StBlobIsSealed(const void *blob, int blobLen)
{
    return blob != NULL && blobLen > ST_BLOB_HDR &&
           memcmp(blob, ST_BLOB_MAGIC, 4) == 0;
}

int StBlobHeader(const unsigned char *blob, int blobLen,
                 int *version, int *iterations,
                 unsigned char salt[ST_AES_BLOCK], unsigned char iv[ST_AES_BLOCK])
{
    if (!StBlobIsSealed(blob, blobLen)) return 0;

    int ver = (int)Get32(blob + 4);
    int iter = (int)Get32(blob + 8);
    if (ver != ST_BLOB_VER) return 0;
    if (iter < 1000 || iter > 1000000) return 0;

    if (version) *version = ver;
    if (iterations) *iterations = iter;
    if (salt) memcpy(salt, blob + 12, ST_AES_BLOCK);
    if (iv) memcpy(iv, blob + 28, ST_AES_BLOCK);
    return 1;
}

int StBlobSealEx(const char *secret, int secretLen,
                 const unsigned char salt[ST_AES_BLOCK],
                 const unsigned char iv[ST_AES_BLOCK],
                 const void *plain, int plainLen,
                 unsigned char **out, int *outLen)
{
    unsigned char key[ST_SHA256_LEN];
    unsigned char *buf = NULL;
    int cap = 0, n = 0;

    if (!secret || secretLen <= 0 || !salt || !iv ||
        !plain || plainLen <= 0 || !out || !outLen) return 0;
    *out = NULL;
    *outLen = 0;

    if (!StPbkdf2Sha256((const unsigned char *)secret, secretLen, salt, ST_AES_BLOCK,
                        ST_BLOB_ITER, key, ST_SHA256_LEN))
        return 0;

    cap = plainLen + 32;                      /* 和旧实现一样：留足填充空间 */
    buf = (unsigned char *)calloc(1, (size_t)ST_BLOB_HDR + (size_t)cap);
    if (!buf) { StSecureZero(key, (int)sizeof key); return 0; }

    memcpy(buf, ST_BLOB_MAGIC, 4);
    Put32(buf + 4, ST_BLOB_VER);
    Put32(buf + 8, ST_BLOB_ITER);
    memcpy(buf + 12, salt, ST_AES_BLOCK);
    memcpy(buf + 28, iv, ST_AES_BLOCK);

    if (!StAes256CbcEncrypt(key, iv, (const unsigned char *)plain, plainLen,
                            buf + ST_BLOB_HDR, cap, &n)) {
        free(buf);
        StSecureZero(key, (int)sizeof key);
        return 0;
    }
    StSecureZero(key, (int)sizeof key);

    *out = buf;
    *outLen = ST_BLOB_HDR + n;
    return 1;
}

int StBlobOpen(const char *secret, int secretLen,
               const void *blob, int blobLen,
               unsigned char **out, int *outLen)
{
    const unsigned char *b = (const unsigned char *)blob;
    unsigned char salt[ST_AES_BLOCK], iv[ST_AES_BLOCK], key[ST_SHA256_LEN];
    unsigned char *buf = NULL;
    int iter = 0, clen = 0, n = 0;

    if (!secret || secretLen <= 0 || !out || !outLen) return 0;
    *out = NULL;
    *outLen = 0;

    if (!StBlobHeader(b, blobLen, NULL, &iter, salt, iv)) return 0;

    clen = blobLen - ST_BLOB_HDR;
    if (clen <= 0 || (clen & 15) != 0) return 0;

    if (!StPbkdf2Sha256((const unsigned char *)secret, secretLen, salt, ST_AES_BLOCK,
                        iter, key, ST_SHA256_LEN))
        return 0;

    buf = (unsigned char *)malloc((size_t)clen + 1);
    if (!buf) { StSecureZero(key, (int)sizeof key); return 0; }

    if (!StAes256CbcDecrypt(key, iv, b + ST_BLOB_HDR, clen, buf, clen, &n)) {
        free(buf);
        StSecureZero(key, (int)sizeof key);
        return 0;
    }
    StSecureZero(key, (int)sizeof key);

    buf[n] = 0;               /* 老代码里 ParseIniText 会用 strlen，留个终止符 */
    *out = buf;
    *outLen = n;
    return 1;
}
