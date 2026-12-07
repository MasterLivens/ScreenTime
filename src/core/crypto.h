/* =====================================================================
 * ScreenTime —— 可移植加解密原语（无平台依赖，不链任何加密库）
 *
 * config.dat 的密封（AES-256-CBC，密钥由 PBKDF2-HMAC-SHA256 派生）和家长密码
 * 哈希只用这几样。为什么自己实现，而不是搬 CNG / mbedTLS：
 *   1) 三平台只有**一处**实现，解出来的字节才可能一致。参数一漂移（哈希算法、
 *      编码、迭代次数、填充），现网用户的家长密码就解不开了 —— 这是移植里最贵
 *      的错误，见 docs/porting/plan.md §2 的 P3 门。
 *   2) 放在 core 里就能用 NIST/RFC 测试向量钉死，Windows/Linux/macOS 的 CI 都跑。
 *   3) 不引第三方库，deb / AppImage 也不用带 mbedTLS/openssl 依赖。
 *
 * 全部只吃字节数组：不碰 WCHAR、不碰文件、不碰注册表。WCHAR→UTF-8、读写文件
 * 这些还在 src/passwd.c / src/config.c 里。
 * ===================================================================== */
#ifndef ST_CORE_CRYPTO_H
#define ST_CORE_CRYPTO_H

#define ST_SHA256_LEN 32
#define ST_AES_BLOCK  16

/* SHA-256（FIPS 180-4）。 */
int StSha256(const unsigned char *msg, int msgLen, unsigned char out[ST_SHA256_LEN]);

/* HMAC-SHA256（RFC 2104）。msgLen 可以是 0。 */
int StHmacSha256(const unsigned char *key, int keyLen,
                 const unsigned char *msg, int msgLen,
                 unsigned char out[ST_SHA256_LEN]);

/* PBKDF2-HMAC-SHA256（RFC 2898）。iterations <= 0 按 1 处理。
 * outLen 上限 = 2^29 之类的大值没意义，这里只保证 <= 64 的常用长度。 */
int StPbkdf2Sha256(const unsigned char *pass, int passLen,
                   const unsigned char *salt, int saltLen,
                   int iterations, unsigned char *out, int outLen);

/* AES-256-CBC，PKCS#7 填充（和 CNG 的 BCRYPT_BLOCK_PADDING 一致）。
 * 加密：outCap 必须 >= ((inLen/16)+1)*16。
 * 解密：填充不合法就返回 0（CNG 也是失败退出），inLen 必须是 16 的倍数且 > 0。 */
int StAes256CbcEncrypt(const unsigned char key[32], const unsigned char iv[ST_AES_BLOCK],
                       const unsigned char *in, int inLen,
                       unsigned char *out, int outCap, int *outLen);
int StAes256CbcDecrypt(const unsigned char key[32], const unsigned char iv[ST_AES_BLOCK],
                       const unsigned char *in, int inLen,
                       unsigned char *out, int outCap, int *outLen);

/* 常量时间比较（密码校验用，别换成 memcmp）。 */
int StConstTimeEq(const unsigned char *a, const unsigned char *b, int n);

/* 清掉敏感内存，编译器不会当死代码优化掉。 */
void StSecureZero(void *p, int n);

#endif /* ST_CORE_CRYPTO_H */
