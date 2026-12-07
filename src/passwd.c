#include "passwd.h"
#include "util.h"
#ifdef ST_PWDEBUG
#include "logger.h"
#endif
#include "core/crypto.h"
#include <strsafe.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "platform/platform.h"

/* 随机盐：加密级随机数向平台层要（src/platform，Win 用 BCryptGenRandom、
 * POSIX 用 getrandom）。拿不到就填上确定的垃圾并返回失败 —— 宁可"设密失败"，
 * 也不能用时间当盐（旧版这里曾经这么兜底，实际上也是返回失败，语义没变）。 */
int PwRandomSalt(unsigned char *salt, int len)
{
    if (salt == NULL || len <= 0) return 0;
    if (StRandomBytes(salt, len)) return 1;
    for (int i = 0; i < len; i++) salt[i] = (unsigned char)(0xA5 ^ i);
    return 0;
}

/* PBKDF2-HMAC-SHA256(password, salt, iterations) -> 32 字节 */
int PwDerive(const WCHAR *pass, const unsigned char *salt, int saltLen,
             int iterations, unsigned char out[32])
{
    if (!pass || !*pass || !salt || saltLen <= 0 || !out) return 0;

    char pwbuf[512];
    int n = WToUtf8(pass, pwbuf, (int)sizeof(pwbuf));
    if (n <= 0) return 0;

    /* PBKDF2-HMAC-SHA256 现在是可移植实现（src/core/crypto.c）。参数一个都没动：
     * 口令按 UTF-8、盐按原始字节、迭代次数取配置值、输出 32 字节。
     * 和 CNG 的一致性由 test/run_cfgcompat.ps1 证明（含中文口令）。 */
    int ok = StPbkdf2Sha256((const unsigned char *)pwbuf, n, salt, saltLen,
                            iterations > 0 ? iterations : ST_PW_DEFAULT_ITER,
                            out, 32);

    StSecureZero(pwbuf, (int)sizeof pwbuf);
    return ok;
}

void PwHexEncode(const unsigned char *in, int n, WCHAR *out)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    for (int i = 0; i < n; i++) {
        out[i * 2]     = hex[(in[i] >> 4) & 0xF];
        out[i * 2 + 1] = hex[in[i] & 0xF];
    }
    out[n * 2] = 0;
}

static int HexNibble(WCHAR c)
{
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

int PwHexDecode(const WCHAR *in, unsigned char *out, int maxOut)
{
    if (!in || !out) return 0;
    int n = 0;
    while (in[n * 2] && in[n * 2 + 1] && n < maxOut) {
        int hi = HexNibble(in[n * 2]);
        int lo = HexNibble(in[n * 2 + 1]);
        if (hi < 0 || lo < 0) break;
        out[n++] = (unsigned char)((hi << 4) | lo);
    }
    return n;
}

int PwVerify(const WCHAR *pass, const WCHAR *hexHash, const WCHAR *hexSalt,
             int iterations, const WCHAR *plainFallback)
{
    if (!pass || !*pass) return 0;

    if (hexHash && hexHash[0] && hexSalt && hexSalt[0]) {
        unsigned char salt[64], want[64], got[64];
        int saltLen = PwHexDecode(hexSalt, salt, (int)sizeof(salt));
        int wantLen = PwHexDecode(hexHash, want, (int)sizeof(want));
#ifdef ST_PWDEBUG
        LogEventW(L"[pwdbg] passlen=%d iter=%d saltLen=%d wantLen=%d hashlen=%d saltstrlen=%d",
                  (int)wcslen(pass), iterations, saltLen, wantLen,
                  (int)wcslen(hexHash), (int)wcslen(hexSalt));
#endif
        if (saltLen <= 0 || wantLen != 32) return 0;
        if (!PwDerive(pass, salt, saltLen, iterations, got)) return 0;

        int same = StConstTimeEq(got, want, 32);   /* 常量时间比较 */
#ifdef ST_PWDEBUG
        {
            WCHAR gotHex[80], wantHex[80];
            PwHexEncode(got, 32, gotHex);
            PwHexEncode(want, 32, wantHex);
            LogEventW(L"[pwdbg] got=%ls want=%ls match=%d", gotHex, wantHex, 1 - same);
        }
#endif
        return same;
    }

    if (plainFallback && plainFallback[0])
        return wcscmp(pass, plainFallback) == 0 ? 1 : 0;

    return 0;
}
