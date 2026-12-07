# mbed TLS（vendor 进来的第三方库）

- 版本：**3.6.8**（3.6 LTS）
- 来源：https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
- SHA-256：`bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b`
- 许可证：Apache-2.0 / GPL-2.0 双许可（见 `LICENSE`；`3rdparty/everest` 与 `framework/` 各有自己的 LICENSE）

## 为什么 vendor 而不是系统库

`docs/porting/plan.md §7` 的决定（B 方案）：三平台只保留**一份** TLS 实现，静态链进可执行文件。

- 不引入 `libcurl.dll` / 系统 OpenSSL 依赖：deb、AppImage、Windows 包行为完全一致；
- 不会出现"Windows 能连、Linux 连不上"这类证书/代理/超时语义差异造成的难查 bug；
- 和 P3 换掉 CNG 是同一个理由：字节级 / 协议级行为只有一份实现，才敢声称跨平台。

不用 AWTK 自带的 `third_party/awtk/3rd/mbedtls`：那份是 **2.25.0（2020）**，没有 TLS 1.3、
已知 CVE 若干；而且 AWTK 只导出它自己的 `tk_iostream_mbedtls_*` 包装，并没有可链接的 mbedTLS 符号。

## vendor 时删掉了什么（只删不参与编译的部分）

- `tests/`（含 ~40MB 测试数据）、`programs/`、`docs/`、`doxygen/`、`.github/`、`visualc_files/`、
  顶层 `*.md`、`ChangeLog`、`DartConfiguration.tcl`、`configs/suite/`
- `framework/` 里删了 `tests/`、`docs/`、`psasim/`、`history/`（`framework/CMakeLists.txt` 本身必须留，
  mbed TLS 3.6 的构建系统会 `add_subdirectory(framework)`）

保留下来的东西都不改内容。**升级时**：重新解压官方 release tarball（别用 git 树，git 树缺生成文件，
`GEN_FILES=OFF` 会直接报错），按上面列表删，更新本文件的版本号与 SHA-256，然后跑
`ctest --test-dir build/<cfg>`（`test/unit/tls_test.c` 会在 127.0.0.1 上做真握手，并且断言
"没有 CA"和"域名不对"必须失败）。

## 编译开关（在 `cmake/mbedtls.cmake` 里统一设置）

`ENABLE_TESTING=OFF`、`ENABLE_PROGRAMS=OFF`、静态库 ON、共享库 OFF、`WARNINGS_AS_ERRORS=OFF`、
`GEN_FILES=OFF`。根 `CMakeLists.txt` 和 `test/unit/CMakeLists.txt` 都 include 同一份，避免两边漂移。
