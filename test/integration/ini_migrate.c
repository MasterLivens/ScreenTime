/* =====================================================================
 * 集成测试：老版明文 config.ini 迁移成 config.dat 时，家长密码必须还是原来那个
 *
 * 为什么单独一个文件：这个坑不是加密实现的坑，是**调用顺序**的坑。
 * ConfigSave 会把内存里的明文口令清零（明文不许进文件），所以迁移时如果先
 * ConfigSave，哈希就来不及从明文口令生成；ConfigFinalizePassword 接着以为
 * "第一次运行"，把家长口令换成默认的 12345678 —— 用户的密码就这么被顶掉了。
 * 这个测试跑的就是 main.c 里那条真实顺序（Finalize 再 Save），并且钉住
 * "旧口令必须能验通、12345678 必须验不通"。
 *
 * 跑法：test/run_ini_migrate.ps1
 * ===================================================================== */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <strsafe.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <direct.h>

#include "config.h"
#include "crypt.h"
#include "passwd.h"

static int g_fails = 0;

static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok) g_fails++;
}

int main(void)
{
    WCHAR dat[MAX_PATH], ini[MAX_PATH], bak[MAX_PATH];
    Config cfg;
    const WCHAR *plainPw = L"hunter2";
    FILE *f;

    /* 放仓库里的 out/integration 下面（跟 cfg_roundtrip 一样）。
       注意别用 %TEMP%：这台机器上刚编出来的 exe 在 Temp 里建目录会被拒
       （CreateDirectoryW 返回 ERROR 5），测试会因为环境问题假失败。 */
    StringCchCopyW(dat, MAX_PATH, L"out/integration/ini_mig/");
    StringCchCatW(dat, MAX_PATH, L"config.dat");
    StringCchCopyW(ini, MAX_PATH, L"out/integration/ini_mig/");
    StringCchCatW(ini, MAX_PATH, L"config.ini");
    StringCchCopyW(bak, MAX_PATH, L"out/integration/ini_mig/");
    StringCchCatW(bak, MAX_PATH, L"config.ini.bak");
    /* _wmkdir 返回 0 = 成功；已存在返回 -1/errno=EEXIST，也算成功 */
    if (_wmkdir(L"out/integration/ini_mig") != 0 && errno != EEXIST) {
        wprintf(L"FAIL: can't create out/integration/ini_mig (errno=%d)\n", errno);
        return 1;
    }

    /* 上一次跑剩的文件先清掉，免得"迁移成功"是假象 */
    DeleteFileW(dat);
    DeleteFileW(ini);
    DeleteFileW(bak);
    /* config.dat 是隐藏文件，DeleteFileW 对隐藏文件也能删，但留着属性会干扰后面的判断 */
    SetFileAttributesW(dat, FILE_ATTRIBUTE_NORMAL);

    /* 1) 造一份老版明文配置（里面的口令就是用户原来设的那个） */
    f = _wfopen(ini, L"wb");
    if (!f) { printf("FAIL: can't write %ls (err=%lu)\n", ini, GetLastError()); return 1; }
    fputs("; old plaintext config\n"
          "session_minutes = 30\n"
          "break_minutes = 10\n"
          "password = hunter2\n", f);
    fclose(f);

    /* 2) 走 main.c 那条真实路径 */
    ConfigDefaults(&cfg);
    int src = ConfigLoad(&cfg, dat);
    Check(src == 2, "ConfigLoad 报告：读的是老版明文 ini");
    Check(cfg.session_minutes == 30, "老 ini 里的字段读进来了");
    Check(cfg.password[0] != 0, "明文口令先在内存里（还没被清掉）");

    /* 走产品入口 ConfigLoadMigrate —— main.c 用的就是它，顺序只有一份 */
    src = ConfigLoadMigrate(&cfg, dat);
    Check(src == 2, "ConfigLoadMigrate 也说这是老版明文配置");

    /* 3) 重新读回来，验口令 */
    memset(&cfg, 0, sizeof cfg);
    ConfigDefaults(&cfg);
    src = ConfigLoad(&cfg, dat);
    Check(src == 1, "第二次读的是加密 config.dat");
    Check(cfg.pw_hash[0] != 0 && cfg.pw_salt[0] != 0, "哈希和盐都生成了");
    Check(cfg.session_minutes == 30, "迁移后字段还在");
    Check(cfg.password[0] == 0, "明文口令没留在文件/内存里");

    Check(PwVerify(plainPw, cfg.pw_hash, cfg.pw_salt, cfg.pw_iterations, cfg.password) == 1,
          "原来的家长口令照样验通（迁移没把密码换掉）");
    Check(PwVerify(L"12345678", cfg.pw_hash, cfg.pw_salt, cfg.pw_iterations, cfg.password) == 0,
          "默认口令 12345678 验不通（说明没被首次运行的默认值顶掉）");

    /* 4) 老 ini 退休、config.dat 存在且隐藏 */
    Check(GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES, "老 config.ini 已不再当配置用");
    Check(GetFileAttributesW(bak) != INVALID_FILE_ATTRIBUTES, "老 config.ini 改名成 .ini.bak 保留着");
    {
        DWORD att = GetFileAttributesW(dat);
        Check(att != INVALID_FILE_ATTRIBUTES, "config.dat 写出来了");
        Check((att & FILE_ATTRIBUTE_HIDDEN) != 0, "config.dat 仍是隐藏文件");
    }

    /* 清场（留着 .bak 会让人误以为还在用老配置，所以也删） */
    SetFileAttributesW(dat, FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(dat);
    DeleteFileW(bak);
    DeleteFileW(ini);
    _wrmdir(L"out/integration/ini_mig");

    printf("=================================\n");
    if (g_fails) {
        printf("ini_migrate FAILED: %d\n", g_fails);
        return 1;
    }
    printf("ini_migrate OK: 老版明文配置迁移不会换掉家长密码\n");
    return 0;
}
