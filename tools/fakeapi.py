#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""假 OpenAI 接口，只给本地/CI 测试用（P3b）。

只监听 127.0.0.1，明文 HTTP。测的是**我们的**客户端（src/core/http.c +
src/platform/http_transport.c）怎么拼请求、怎么解析响应，不是测真厂商。

    python tools/fakeapi.py --port 18080

看到的行为会打到 stdout（跑测试时重定向到文件，失败时给人看）：
    REQ GET /v1/models auth=Bearer sk-test
断言点都写在 handler 里，故意包含：chunked、多余空行、非 ASCII、超大 header 容忍。
"""
import argparse
import json
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MODELS = {
    "object": "list",
    "data": [
        {"id": "alpha-vl", "object": "model"},
        {"id": "beta-mini", "object": "model"},
        {"id": "中文模型名", "object": "model"},
    ],
}

CHAT = {
    "object": "chat.completion",
    "choices": [{"message": {"content": "画面里有人在看屏幕"}, "finish_reason": "stop"}],
}


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stdout.write(("LOG " + fmt) % args + "\n")
        sys.stdout.flush()

    def _seen(self, method):
        auth = self.headers.get("Authorization", "-")
        enc = self.headers.get("Accept-Encoding", "-")
        host = self.headers.get("Host", "-")
        sys.stdout.write("REQ %s %s host=%s auth=%s accept-encoding=%s conn=%s\n"
                         % (method, self.path, host, auth, enc,
                            self.headers.get("Connection", "-")))
        sys.stdout.flush()

    def do_GET(self):
        self._seen("GET")
        if self.path.rstrip("/") == "/v1/models":
            body = json.dumps(MODELS, ensure_ascii=False).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/v1/chunked":
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for piece in (b'{"obj', b'ect":"list","data":[{"id":"alpha-vl","object":"model"},',
                          b'{"id":"beta-mini","object":"model"},',
                          b'{"id":"\xe4\xb8\xad\xe6\x96\x87\xe6\xa8\xa1\xe5\x9e\x8b\xe5\x90\x8d",',
                          b'"object":"model"}]}'):
                self.wfile.write(b"%x\r\n%s\r\n" % (len(piece), piece))
            self.wfile.write(b"0\r\n\r\n")
        elif "boom" in self.path:      # ModelsFetch 会追加 /models，路径是 /v1/boom/models
            self.send_response(401)
            body = b'{"error":{"message":"Invalid API key"}}'
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/v1/redirect":
            self.send_response(302)
            self.send_header("Location", "/v1/models")
            self.send_header("Content-Length", "0")
            self.end_headers()
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()

    def do_POST(self):
        self._seen("POST")
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b""
        try:
            req = json.loads(raw.decode("utf-8"))
        except Exception as exc:            # noqa: BLE001
            sys.stdout.write("BADJSON %s\n" % exc)
            sys.stdout.flush()
        sys.stdout.write("POSTBYTES %d model=%s\n"
                         % (n, (req or {}).get("model", "-")))
        sys.stdout.flush()
        body = json.dumps(CHAT, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=18080)
    ap.add_argument("--chunked", action="store_true",
                    help="/v1/models 也用 chunked（客户端必须拼回来）")
    args = ap.parse_args()

    srv = ThreadingHTTPServer(("127.0.0.1", args.port), H)
    if args.chunked:
        orig = H.do_GET

        def get(self):
            if self.path.rstrip("/") == "/v1/models":
                self.path = "/v1/chunked"
            orig(self)
        H.do_GET = get

    sys.stdout.write("FAKEAPI listening on 127.0.0.1:%d\n" % args.port)
    sys.stdout.flush()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
