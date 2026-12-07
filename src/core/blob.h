/* =====================================================================
 * ScreenTime —— config.dat 的密封格式（无平台依赖）
 *
 * 这就是硬盘上那 44 字节头 + AES 密文的格式。**字节日记一字节都不能改**：
 * 现网用户的 config.dat 是按这个格式写的，改了就等于把用户的配置和家长密码扔掉。
 *
 *   偏移  长度  内容
 *    0     4   "STCF"
 *    4     4   版本号，小端 u32（现在是 1）
 *    8     4   PBKDF2 迭代次数，小端 u32（现在是 12000）
 *   12    16   盐
 *   28    16   AES-CBC 的 IV
 *   44    ...  AES-256-CBC(PKCS#7) 密文
 *
 * 密钥 = PBKDF2-HMAC-SHA256(口令的 UTF-8, 盐, 迭代次数, 32)
 *
 * 随机数不在这里要（那是平台的事）：调用方把 salt/iv 传进来，所以这个函数是
 * 确定性的，能写出金样（golden fixture）做跨平台对比。
 * ===================================================================== */
#ifndef ST_CORE_BLOB_H
#define ST_CORE_BLOB_H

#include "crypto.h"

#define ST_BLOB_MAGIC "STCF"
#define ST_BLOB_VER   1
#define ST_BLOB_ITER  12000
#define ST_BLOB_HDR   44          /* 4 magic + 4 ver + 4 iter + 16 salt + 16 iv */

/* 是不是密封过的（调用方也用它区分"老版明文配置"） */
int StBlobIsSealed(const void *blob, int blobLen);

/* 读头部（诊断/测试用）。返回 1 = 头合法 */
int StBlobHeader(const unsigned char *blob, int blobLen,
                 int *version, int *iterations,
                 unsigned char salt[ST_AES_BLOCK], unsigned char iv[ST_AES_BLOCK]);

/* 密封。salt/iv 由调用方给（确定性好测）。成功时 *out 是 malloc 出来的，调用方 free。 */
int StBlobSealEx(const char *secret, int secretLen,
                 const unsigned char salt[ST_AES_BLOCK],
                 const unsigned char iv[ST_AES_BLOCK],
                 const void *plain, int plainLen,
                 unsigned char **out, int *outLen);

/* 解开。成功时 *out 是 malloc 出来的、末尾多一个 '\0'（老代码依赖），调用方 free。 */
int StBlobOpen(const char *secret, int secretLen,
               const void *blob, int blobLen,
               unsigned char **out, int *outLen);

#endif /* ST_CORE_BLOB_H */
