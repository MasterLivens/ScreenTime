# ca/cacert.pem —— 随包发布的根证书列表

mbedTLS **不读操作系统信任库**（Windows 的 Cert Store、Linux 的 `/etc/ssl/certs` 都不读）。
所以要让 `https://api.openai.com` 这种地址能验通证书，必须自己带一份 CA bundle。

- 来源：<https://curl.se/ca/cacert.pem>（curl 项目维护的 Mozilla 根证书集，MPL-2.0）
- 取用日期：2026-12-07，113 张根证书，189,475 字节
  SHA-256：`e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12`
- 刷新：`curl -sSL -o ca/cacert.pem https://curl.se/ca/cacert.pem`，然后跑 `ctest`
  （`test/unit/net_test.c` 会解析这个文件，下载截断/格式变了会直接红）

运行时怎么找到它（`src/netutil.c: CaBundleUtf8`，按顺序）：

1. 环境变量 `ST_CA_FILE` 指向的文件（内网私有 CA、测试都用这个）
2. `ScreenTime.exe` 同目录的 `cacert.pem`（CMake 会在链接后拷一份到那儿）
3. 上一级目录（安装结构里后端 exe 在 `gl\` / `soft\` 下，父目录就是安装目录）
4. 上述两处各自的 `resources/ca/cacert.pem`

**找不到又没打开"跳过证书校验"时会直接报错**，不会悄悄降级成不校验——
那种"只在某些机器上不校验"的行为最难查。安装包（P8）里要把这个文件一起打进去。

许可：cacert.pem 由 curl 项目以 MPL-2.0 分发（Mozilla CA 证书本身各有策略）。
