# TLS 测试用的自签名证书

**只能用于本地回环测试**，绝不能进产品代码，也不能拿去签任何真服务。

- `gen.cnf` + `server.crt` + `server.key`：`CN=localhost`，SAN 含 `DNS:localhost, IP:127.0.0.1`，
  有效期到 2126 年（免得出 CI 里过期flake）。
- 重新生成：
  `openssl req -x509 -newkey rsa:2048 -keyout server.key -out server.crt -days 36500 -nodes -config gen.cnf -extensions v3_req`
  （在 git bash 里 `-subj "/CN=localhost"` 会被 MSYS 改路径，所以用 config 文件。）
- `test/unit/tls_test.c` 把 PEM 内嵌进源码（免去找文件路径的麻烦），改完证书要把新的 PEM 贴进去。
