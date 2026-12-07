/* =====================================================================
 * ScreenTime —— 可移植加解密原语（见 crypto.h 的"为什么自己实现"）
 *
 * 只依赖 string.h / stdint.h。测试在 test/unit/crypto_test.c：
 *   SHA-256 / HMAC / PBKDF2 用公开实现（Python hashlib）算出来的定值；
 *   AES-256-CBC 用 NIST SP 800-38A 的公开向量（密钥取自 FIPS-197 附录 C.3）。
 *
 * 别改成"顺手用 openssl/CNG 就行"：两处实现 = 两种字节，老用户的 config.dat
 * 和家长密码哈希就可能只在一边解得开。
 * ===================================================================== */
#include "crypto.h"

#include <stdint.h>
#include <string.h>

/* =====================================================================
 * SHA-256（FIPS 180-4）
 * =================================================================== */

typedef struct {
    uint32_t      h[8];
    uint64_t      bits;      /* 已吞进去的消息比特数（不含填充） */
    unsigned char buf[64];
    int           buflen;
} Sha256Ctx;

static const uint32_t kShaK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha256_compress(Sha256Ctx *ctx, const unsigned char *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = ctx->h[0], b = ctx->h[1], cc = ctx->h[2], d = ctx->h[3];
    uint32_t e = ctx->h[4], f = ctx->h[5], g = ctx->h[6], hh = ctx->h[7];

    for (int t = 0; t < 64; t++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = hh + S1 + ch + kShaK[t] + w[t];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        hh = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }

    ctx->h[0] += a; ctx->h[1] += b; ctx->h[2] += cc; ctx->h[3] += d;
    ctx->h[4] += e; ctx->h[5] += f; ctx->h[6] += g; ctx->h[7] += hh;
}

/* 只吞数据，不动 bits（填充阶段要用） */
static void sha256_absorb(Sha256Ctx *ctx, const unsigned char *p, int len)
{
    while (len > 0) {
        int take = 64 - ctx->buflen;
        if (take > len) take = len;
        memcpy(ctx->buf + ctx->buflen, p, (size_t)take);
        ctx->buflen += take;
        p += take;
        len -= take;
        if (ctx->buflen == 64) {
            sha256_compress(ctx, ctx->buf);
            ctx->buflen = 0;
        }
    }
}

static void sha256_init(Sha256Ctx *ctx)
{
    ctx->h[0] = 0x6a09e667u; ctx->h[1] = 0xbb67ae85u;
    ctx->h[2] = 0x3c6ef372u; ctx->h[3] = 0xa54ff53au;
    ctx->h[4] = 0x510e527fu; ctx->h[5] = 0x9b05688cu;
    ctx->h[6] = 0x1f83d9abu; ctx->h[7] = 0x5be0cd19u;
    ctx->bits = 0;
    ctx->buflen = 0;
}

static void sha256_update(Sha256Ctx *ctx, const unsigned char *p, int len)
{
    if (len <= 0) return;
    ctx->bits += (uint64_t)len * 8u;
    sha256_absorb(ctx, p, len);
}

static void sha256_final(Sha256Ctx *ctx, unsigned char out[ST_SHA256_LEN])
{
    unsigned char one = 0x80, zero = 0x00, lenbe[8];

    sha256_absorb(ctx, &one, 1);
    while (ctx->buflen != 56) sha256_absorb(ctx, &zero, 1);
    for (int i = 0; i < 8; i++)
        lenbe[i] = (unsigned char)((ctx->bits >> (56 - 8 * i)) & 0xFFu);
    sha256_absorb(ctx, lenbe, 8);          /* 56 -> 64：正好补满一块 */

    for (int i = 0; i < 8; i++) {
        out[i * 4]     = (unsigned char)(ctx->h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(ctx->h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(ctx->h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)ctx->h[i];
    }
}

int StSha256(const unsigned char *msg, int msgLen, unsigned char out[ST_SHA256_LEN])
{
    Sha256Ctx ctx;
    if (!out) return 0;
    if (msgLen < 0) return 0;
    sha256_init(&ctx);
    if (msg && msgLen > 0) sha256_update(&ctx, msg, msgLen);
    sha256_final(&ctx, out);
    return 1;
}

/* =====================================================================
 * HMAC-SHA256（RFC 2104）—— 内部版本支持两段消息，PBKDF2 直接用它，
 * 免得为了拼 salt||counter 再拷一块临时缓冲。
 * =================================================================== */

static void hmac_sha256(const unsigned char *key, int keyLen,
                        const unsigned char *m1, int l1,
                        const unsigned char *m2, int l2,
                        unsigned char out[ST_SHA256_LEN])
{
    unsigned char k0[64], kx[64], kh[ST_SHA256_LEN], inner[ST_SHA256_LEN];
    Sha256Ctx ctx;

    memset(k0, 0, sizeof k0);
    if (keyLen > 64) {
        StSha256(key, keyLen, kh);
        memcpy(k0, kh, ST_SHA256_LEN);
    } else if (keyLen > 0) {
        memcpy(k0, key, (size_t)keyLen);
    }

    for (int i = 0; i < 64; i++) kx[i] = (unsigned char)(k0[i] ^ 0x36);
    sha256_init(&ctx);
    sha256_update(&ctx, kx, 64);
    if (m1 && l1 > 0) sha256_update(&ctx, m1, l1);
    if (m2 && l2 > 0) sha256_update(&ctx, m2, l2);
    sha256_final(&ctx, inner);

    for (int i = 0; i < 64; i++) kx[i] = (unsigned char)(k0[i] ^ 0x5c);
    sha256_init(&ctx);
    sha256_update(&ctx, kx, 64);
    sha256_update(&ctx, inner, ST_SHA256_LEN);
    sha256_final(&ctx, out);

    StSecureZero(k0, (int)sizeof k0);
    StSecureZero(kx, (int)sizeof kx);
    StSecureZero(kh, (int)sizeof kh);
    StSecureZero(inner, (int)sizeof inner);
}

int StHmacSha256(const unsigned char *key, int keyLen,
                 const unsigned char *msg, int msgLen,
                 unsigned char out[ST_SHA256_LEN])
{
    if (!key || keyLen <= 0 || !out) return 0;
    if (msgLen < 0) return 0;
    hmac_sha256(key, keyLen, msg, msgLen, NULL, 0, out);
    return 1;
}

/* =====================================================================
 * PBKDF2-HMAC-SHA256（RFC 2898 §5.2）
 * 这就是家长密码哈希和 config.dat 密钥的来路，参数一个都不能改。
 * =================================================================== */

int StPbkdf2Sha256(const unsigned char *pass, int passLen,
                   const unsigned char *salt, int saltLen,
                   int iterations, unsigned char *out, int outLen)
{
    if (!pass || passLen <= 0 || !salt || saltLen <= 0 || !out || outLen <= 0) return 0;
    if (iterations <= 0) iterations = 1;

    int off = 0;
    for (uint32_t blk = 1; off < outLen; blk++) {
        unsigned char ctr[4], T[ST_SHA256_LEN], U[ST_SHA256_LEN];
        for (int i = 0; i < 4; i++)
            ctr[i] = (unsigned char)((blk >> (24 - 8 * i)) & 0xFFu);

        hmac_sha256(pass, passLen, salt, saltLen, ctr, 4, U);   /* U1 */
        memcpy(T, U, ST_SHA256_LEN);
        for (int it = 1; it < iterations; it++) {
            hmac_sha256(pass, passLen, U, ST_SHA256_LEN, NULL, 0, U);
            for (int i = 0; i < ST_SHA256_LEN; i++) T[i] ^= U[i];
        }

        int take = outLen - off;
        if (take > ST_SHA256_LEN) take = ST_SHA256_LEN;
        memcpy(out + off, T, (size_t)take);
        off += take;
        if (blk == 0xFFFFFFFFu) break;      /* 防溢出，实际到不了 */
    }

    return 1;
}

/* =====================================================================
 * AES-256（FIPS-197）+ CBC + PKCS#7
 * S 盒按定义现算（逆元 + 仿射），省掉两张 256 字节表被抄错的风险。
 * =================================================================== */

static unsigned char gSbox[256], gInvSbox[256];
static int gAesReady = 0;

static unsigned char xtime(unsigned char b)
{
    return (unsigned char)((b << 1) ^ ((b & 0x80) ? 0x1b : 0x00));
}

static unsigned char gmul(unsigned char a, unsigned char b)
{
    unsigned char r = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1) r ^= a;
        a = xtime(a);
        b = (unsigned char)(b >> 1);
    }
    return r;
}

static void aes_build_tables(void)
{
    unsigned char lg[256], ex[256], inv[256];

    memset(lg, 0, sizeof lg);
    memset(ex, 0, sizeof ex);
    /* 3 是 GF(2^8)* 的生成元：3^0..3^254 正好是全部非零元 */
    unsigned char v = 1;
    for (int i = 0; i < 255; i++) {
        lg[v] = (unsigned char)i;
        ex[i] = v;
        v = gmul(v, 3);
    }
    inv[0] = 0;
    /* (255 - lg[a]) 必须对 255 取模：a==1 时 lg[a]==0，否则会读到没写过的 ex[255] */
    for (int a = 1; a < 256; a++) inv[a] = ex[(255 - lg[a]) % 255];

    for (int a = 0; a < 256; a++) {
        unsigned char s = inv[a], r = s;
        for (int k = 1; k <= 4; k++)
            r ^= (unsigned char)((s << k) | (s >> (8 - k)));
        r ^= 0x63;
        gSbox[a] = r;
        gInvSbox[r] = (unsigned char)a;
    }
}

static void aes_ensure_tables(void)
{
    /* 单线程为主；真出现并发，最坏也只是两个线程各算一遍同样的表 */
    if (!gAesReady) {
        aes_build_tables();
        gAesReady = 1;
    }
}

/* 轮密钥按 rk[round*16 + col*4 + row] 平铺，和状态的 s[row + 4*col] 同序 */
static void aes256_expand(const unsigned char key[32], unsigned char rk[240])
{
    memcpy(rk, key, 32);
    unsigned char rcon = 1;
    for (int i = 8; i < 60; i++) {
        unsigned char t[4];
        memcpy(t, rk + 4 * (i - 1), 4);
        if (i % 8 == 0) {
            unsigned char first = t[0];
            t[0] = (unsigned char)(gSbox[t[1]] ^ rcon);
            t[1] = gSbox[t[2]];
            t[2] = gSbox[t[3]];
            t[3] = gSbox[first];
            rcon = xtime(rcon);
        } else if (i % 8 == 4) {
            for (int j = 0; j < 4; j++) t[j] = gSbox[t[j]];
        }
        for (int j = 0; j < 4; j++)
            rk[4 * i + j] = (unsigned char)(rk[4 * (i - 8) + j] ^ t[j]);
    }
}

static void add_round_key(unsigned char s[16], const unsigned char rk[240], int round)
{
    for (int i = 0; i < 16; i++) s[i] ^= rk[round * 16 + i];
}

static void sub_bytes(unsigned char s[16])
{
    for (int i = 0; i < 16; i++) s[i] = gSbox[s[i]];
}

static void inv_sub_bytes(unsigned char s[16])
{
    for (int i = 0; i < 16; i++) s[i] = gInvSbox[s[i]];
}

static void shift_rows(unsigned char s[16])
{
    unsigned char t, t2;

    t = s[1];  s[1] = s[5];  s[5] = s[9];  s[9] = s[13]; s[13] = t;

    t = s[2]; t2 = s[6];
    s[2] = s[10]; s[6] = s[14]; s[10] = t; s[14] = t2;

    t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
}

static void inv_shift_rows(unsigned char s[16])
{
    unsigned char t, t2;

    t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;

    /* 第 2 行移 2 格，正反都是对换 (2<->10, 6<->14) */
    t = s[2]; t2 = s[6];
    s[2] = s[10]; s[6] = s[14]; s[10] = t; s[14] = t2;

    t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
}

static void mix_columns(unsigned char s[16])
{
    for (int c = 0; c < 4; c++) {
        unsigned char *p = s + 4 * c;
        unsigned char a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
        p[0] = (unsigned char)(gmul(a0, 2) ^ gmul(a1, 3) ^ a2 ^ a3);
        p[1] = (unsigned char)(a0 ^ gmul(a1, 2) ^ gmul(a2, 3) ^ a3);
        p[2] = (unsigned char)(a0 ^ a1 ^ gmul(a2, 2) ^ gmul(a3, 3));
        p[3] = (unsigned char)(gmul(a0, 3) ^ a1 ^ a2 ^ gmul(a3, 2));
    }
}

static void inv_mix_columns(unsigned char s[16])
{
    for (int c = 0; c < 4; c++) {
        unsigned char *p = s + 4 * c;
        unsigned char a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
        p[0] = (unsigned char)(gmul(a0, 0x0e) ^ gmul(a1, 0x0b) ^ gmul(a2, 0x0d) ^ gmul(a3, 0x09));
        p[1] = (unsigned char)(gmul(a0, 0x09) ^ gmul(a1, 0x0e) ^ gmul(a2, 0x0b) ^ gmul(a3, 0x0d));
        p[2] = (unsigned char)(gmul(a0, 0x0d) ^ gmul(a1, 0x09) ^ gmul(a2, 0x0e) ^ gmul(a3, 0x0b));
        p[3] = (unsigned char)(gmul(a0, 0x0b) ^ gmul(a1, 0x0d) ^ gmul(a2, 0x09) ^ gmul(a3, 0x0e));
    }
}

static void aes_encrypt_block(const unsigned char rk[240], const unsigned char in[16],
                              unsigned char out[16])
{
    memcpy(out, in, 16);
    add_round_key(out, rk, 0);
    for (int r = 1; r < 14; r++) {
        sub_bytes(out);
        shift_rows(out);
        mix_columns(out);
        add_round_key(out, rk, r);
    }
    sub_bytes(out);
    shift_rows(out);
    add_round_key(out, rk, 14);
}

static void aes_decrypt_block(const unsigned char rk[240], const unsigned char in[16],
                              unsigned char out[16])
{
    memcpy(out, in, 16);
    add_round_key(out, rk, 14);
    for (int r = 13; r >= 1; r--) {
        inv_shift_rows(out);
        inv_sub_bytes(out);
        add_round_key(out, rk, r);
        inv_mix_columns(out);
    }
    inv_shift_rows(out);
    inv_sub_bytes(out);
    add_round_key(out, rk, 0);
}

int StAes256CbcEncrypt(const unsigned char key[32], const unsigned char iv[ST_AES_BLOCK],
                       const unsigned char *in, int inLen,
                       unsigned char *out, int outCap, int *outLen)
{
    unsigned char rk[240], prev[ST_AES_BLOCK], blk[ST_AES_BLOCK];

    if (!key || !iv || !in || !out || !outLen || inLen < 0) return 0;
    int blocks = inLen / 16 + 1;
    int need = blocks * 16;
    if (outCap < need) return 0;

    aes_ensure_tables();
    aes256_expand(key, rk);
    memcpy(prev, iv, ST_AES_BLOCK);

    int i = 0;
    for (; i + 16 <= inLen; i += 16) {
        for (int j = 0; j < 16; j++) blk[j] = (unsigned char)(in[i + j] ^ prev[j]);
        aes_encrypt_block(rk, blk, out + i);
        memcpy(prev, out + i, ST_AES_BLOCK);
    }

    /* 最后一块：PKCS#7（rem==0 时整块填 0x10，和 CNG 一致） */
    int rem = inLen - i;
    memset(blk, 0, sizeof blk);
    if (rem > 0) memcpy(blk, in + i, (size_t)rem);
    unsigned char pad = (unsigned char)(16 - rem);
    for (int j = rem; j < 16; j++) blk[j] = pad;
    for (int j = 0; j < 16; j++) blk[j] ^= prev[j];
    aes_encrypt_block(rk, blk, out + i);

    *outLen = need;
    StSecureZero(rk, (int)sizeof rk);
    StSecureZero(blk, (int)sizeof blk);
    StSecureZero(prev, (int)sizeof prev);
    return 1;
}

int StAes256CbcDecrypt(const unsigned char key[32], const unsigned char iv[ST_AES_BLOCK],
                       const unsigned char *in, int inLen,
                       unsigned char *out, int outCap, int *outLen)
{
    unsigned char rk[240], prev[ST_AES_BLOCK], blk[ST_AES_BLOCK];

    if (!key || !iv || !in || !out || !outLen) return 0;
    if (inLen <= 0 || (inLen % 16) != 0 || outCap < inLen) return 0;

    aes_ensure_tables();
    aes256_expand(key, rk);
    memcpy(prev, iv, ST_AES_BLOCK);

    for (int i = 0; i < inLen; i += 16) {
        aes_decrypt_block(rk, in + i, blk);
        for (int j = 0; j < 16; j++) out[i + j] = (unsigned char)(blk[j] ^ prev[j]);
        memcpy(prev, in + i, ST_AES_BLOCK);
    }

    /* 填充不合法就当"解不开"（CNG 的 BCRYPT_BLOCK_PADDING 也是失败退出） */
    int pad = out[inLen - 1];
    if (pad < 1 || pad > 16 || pad > inLen) {
        StSecureZero(rk, (int)sizeof rk);
        return 0;
    }
    for (int j = inLen - pad; j < inLen; j++) {
        if (out[j] != (unsigned char)pad) {
            StSecureZero(rk, (int)sizeof rk);
            return 0;
        }
    }

    *outLen = inLen - pad;
    StSecureZero(rk, (int)sizeof rk);
    StSecureZero(blk, (int)sizeof blk);
    StSecureZero(prev, (int)sizeof prev);
    return 1;
}

/* =====================================================================
 * 杂项
 * =================================================================== */

int StConstTimeEq(const unsigned char *a, const unsigned char *b, int n)
{
    if (!a || !b || n <= 0) return 0;
    unsigned char diff = 0;
    for (int i = 0; i < n; i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0 ? 1 : 0;
}

void StSecureZero(void *p, int n)
{
    if (!p || n <= 0) return;
    volatile unsigned char *v = (volatile unsigned char *)p;
    for (int i = 0; i < n; i++) v[i] = 0;
}
