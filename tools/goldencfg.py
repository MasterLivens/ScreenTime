#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ScreenTime config.dat 的"另一套实现"（纯 Python，不依赖任何加密库）。

用途：
  * 给 test/unit/blob_test.c 生成金样（golden fixture）：C 那边解不开这个字节串，
    就是格式或算法被改坏了 -> CI 红。
  * 交叉验证：Windows/CNG 密封的文件这里能打开，这边密封的 C 那边能打开。
    两边独立实现，才算真的证明"换掉 CNG 之后老用户的 config.dat 还在"。

  python tools/goldencfg.py fixture                 # 打印 blob_test.c 要的金样
  python tools/goldencfg.py gen  plain.txt out.dat  # 密封（固定 salt/iv，可复现）
  python tools/goldencfg.py open in.dat             # 解开并打印
"""
import hashlib
import sys

SECRET = b"ScreenTime/cfg/v1/9f2c7a41b8e35d60"   # 和 src/crypt.c 里的 kSecret 一致
MAGIC = b"STCF"
VER = 1
ITER = 12000
HDR = 44
SALT = bytes(range(16))                          # 金样用固定盐/IV
IV = bytes(range(0xF0, 0x100))


# ---------------------------------------------------------------- AES（自己实现，独立于 C 代码）
def _xt(b):
    return ((b << 1) ^ 0x1B) & 0xFF if b & 0x80 else (b << 1)


def _gm(a, b):
    r = 0
    for _ in range(8):
        if b & 1:
            r ^= a
        a = _xt(a)
        b >>= 1
    return r


_S = [0] * 256
_INV = [0] * 256


def _build_sbox():
    lg, ex = [0] * 256, [0] * 256
    v = 1
    for i in range(255):
        lg[v] = i
        ex[i] = v
        v = _gm(v, 3)
    inv = [0] * 256
    for a in range(1, 256):
        inv[a] = ex[(255 - lg[a]) % 255]
    for a in range(256):
        s = inv[a]
        r = s
        for k in (1, 2, 3, 4):
            r ^= ((s << k) | (s >> (8 - k))) & 0xFF
        r ^= 0x63
        _S[a] = r
        _INV[r] = a


_build_sbox()
_RCON = [1, 2, 4, 8, 0x10, 0x20, 0x40]


def _expand(key):
    assert len(key) == 32
    w = [list(key[4 * i:4 * i + 4]) for i in range(8)]
    for i in range(8, 60):
        t = list(w[i - 1])
        if i % 8 == 0:
            t = [_S[t[1]] ^ _RCON[i // 8 - 1], _S[t[2]], _S[t[3]], _S[t[0]]]
        elif i % 8 == 4:
            t = [_S[x] for x in t]
        w.append([w[i - 8][j] ^ t[j] for j in range(4)])
    return w


def _enc_block(rk, blk):
    s = [[blk[4 * c + r] for r in range(4)] for c in range(4)]

    def ark(rnd):
        for c in range(4):
            for r in range(4):
                s[c][r] ^= rk[4 * rnd + c][r]

    ark(0)
    for rnd in range(1, 14):
        for c in range(4):
            for r in range(4):
                s[c][r] = _S[s[c][r]]
        for r in range(1, 4):
            row = [s[c][r] for c in range(4)]
            for c in range(4):
                s[c][r] = row[(c + r) % 4]
        for c in range(4):
            a = [s[c][r] for r in range(4)]
            s[c][0] = _gm(a[0], 2) ^ _gm(a[1], 3) ^ a[2] ^ a[3]
            s[c][1] = a[0] ^ _gm(a[1], 2) ^ _gm(a[2], 3) ^ a[3]
            s[c][2] = a[0] ^ a[1] ^ _gm(a[2], 2) ^ _gm(a[3], 3)
            s[c][3] = _gm(a[0], 3) ^ a[1] ^ a[2] ^ _gm(a[3], 2)
        ark(rnd)
    for c in range(4):
        for r in range(4):
            s[c][r] = _S[s[c][r]]
    for r in range(1, 4):
        row = [s[c][r] for c in range(4)]
        for c in range(4):
            s[c][r] = row[(c + r) % 4]
    ark(14)
    return bytes(s[c][r] for c in range(4) for r in range(4))


def _dec_block(rk, blk):
    s = [[blk[4 * c + r] for r in range(4)] for c in range(4)]

    def ark(rnd):
        for c in range(4):
            for r in range(4):
                s[c][r] ^= rk[4 * rnd + c][r]

    ark(14)
    for rnd in range(13, 0, -1):
        for r in range(1, 4):
            row = [s[c][r] for c in range(4)]
            for c in range(4):
                s[c][r] = row[(c - r) % 4]
        for c in range(4):
            for r in range(4):
                s[c][r] = _INV[s[c][r]]
        ark(rnd)
        for c in range(4):
            a = [s[c][r] for r in range(4)]
            s[c][0] = _gm(a[0], 0x0E) ^ _gm(a[1], 0x0B) ^ _gm(a[2], 0x0D) ^ _gm(a[3], 0x09)
            s[c][1] = _gm(a[0], 0x09) ^ _gm(a[1], 0x0E) ^ _gm(a[2], 0x0B) ^ _gm(a[3], 0x0D)
            s[c][2] = _gm(a[0], 0x0D) ^ _gm(a[1], 0x09) ^ _gm(a[2], 0x0E) ^ _gm(a[3], 0x0B)
            s[c][3] = _gm(a[0], 0x0B) ^ _gm(a[1], 0x0D) ^ _gm(a[2], 0x09) ^ _gm(a[3], 0x0E)
    for r in range(1, 4):
        row = [s[c][r] for c in range(4)]
        for c in range(4):
            s[c][r] = row[(c - r) % 4]
    for c in range(4):
        for r in range(4):
            s[c][r] = _INV[s[c][r]]
    ark(0)
    return bytes(s[c][r] for c in range(4) for r in range(4))


def _pad(b):
    n = 16 - len(b) % 16
    return b + bytes([n]) * n


def cbc_encrypt(key, iv, data):
    rk = _expand(key)
    out, prev = b"", iv
    for i in range(0, len(data), 16):
        blk = bytes(a ^ b for a, b in zip(data[i:i + 16], prev))
        c = _enc_block(rk, blk)
        out += c
        prev = c
    return out


def cbc_decrypt(key, iv, data):
    assert len(data) and len(data) % 16 == 0
    rk = _expand(key)
    out, prev = b"", iv
    for i in range(0, len(data), 16):
        blk = _dec_block(rk, data[i:i + 16])
        out += bytes(a ^ b for a, b in zip(blk, prev))
        prev = data[i:i + 16]
    n = out[-1]
    if n < 1 or n > 16 or out[-n:] != bytes([n]) * n:
        raise ValueError("bad PKCS#7 padding")
    return out[:-n]


# ---------------------------------------------------------------- STCF 容器
def derive(salt, iterations=ITER):
    return hashlib.pbkdf2_hmac("sha256", SECRET, salt, iterations, 32)


def seal(plain, salt=SALT, iv=IV, iterations=ITER):
    hdr = MAGIC + VER.to_bytes(4, "little") + iterations.to_bytes(4, "little") + salt + iv
    return hdr + cbc_encrypt(derive(salt, iterations), iv, _pad(plain))


def open_blob(blob):
    if blob[:4] != MAGIC:
        raise ValueError("not sealed (no STCF magic)")
    ver = int.from_bytes(blob[4:8], "little")
    it = int.from_bytes(blob[8:12], "little")
    salt, iv = blob[12:28], blob[28:44]
    if ver != VER:
        raise ValueError("unsupported version %d" % ver)
    if it < 1000 or it > 1000000:
        raise ValueError("suspicious iteration count %d" % it)
    return cbc_decrypt(derive(salt, it), iv, blob[HDR:])


FIXTURE_PLAIN = (
    "; ScreenTime 配置（金样，不是真用户数据）\r\n"
    "interface_version = 1.1.11\r\n"
    "limit_minutes = 45\r\n"
    "break_minutes = 10\r\n"
    "warn_minutes = 5\r\n"
    "note = 家长密码用 PBKDF2-HMAC-SHA256 存\r\n"
)


def fixture_snippet():
    blob = seal(FIXTURE_PLAIN.encode("utf-8"))
    h = blob.hex()
    lines = [h[i:i + 64] for i in range(0, len(h), 64)]
    out = ['static const char kBlobGoldenHex[] =']
    out += ['    "%s"' % l for l in lines]
    out += ['    ;']
    print("\n".join(out))
    print("\n/* length = %d bytes; plaintext = %d bytes */" % (len(blob), len(FIXTURE_PLAIN.encode("utf-8"))))
    print("/* plaintext (C string, \\r\\n kept, UTF-8): */")
    print('  "%s"' % FIXTURE_PLAIN.replace("\\", "\\\\").replace('"', '\\"').replace("\r", "\\r").replace("\n", "\\n"))


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    cmd = argv[1]
    if cmd == "fixture":
        fixture_snippet()
        return 0
    if cmd == "gen":
        plain = open(argv[2], "rb").read()
        open(argv[3], "wb").write(seal(plain))
        print("sealed %d bytes -> %s" % (len(plain), argv[3]))
        return 0
    if cmd == "open":
        sys.stdout.buffer.write(open_blob(open(argv[2], "rb").read()))
        return 0
    print("unknown command: %s" % cmd)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
