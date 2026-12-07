/* src/core/http.c 的单测（P3b）。没有网络：把字节喂进解析器，检查分帧/头部/跳转。
 *
 * 重点是那些"平时不会错、错了要命"的情况：
 *   - 一次喂 1 个字节也必须解析出同样的结果（真网络就是乱序小块到达）
 *   - 两个不一样的 Content-Length 必须断掉（请求走私）
 *   - header 值里带 CR/LF 必须拒（响应分割/请求走私）
 *   - chunked 的扩展、trailer、缺终止块
 *   - 3xx 跟随时 Location 是相对路径
 */
#include "tinytest.h"
#include "core/http.h"
#include <stdio.h>
#include <string.h>

/* wantOk 只用来表达意图（读起来清楚），实际断言在下面分支里 */
#define UNUSED(x) ((void)(x))

static int FeedAll(StHttpResponse *r, const char *s)
{
    return StHttpResponseFeed(r, s, (int)strlen(s));
}

static int FeedOneByOne(StHttpResponse *r, const char *s)
{
    int i;
    for (i = 0; i < (int)strlen(s); i++) {
        if (!StHttpResponseFeed(r, s + i, 1)) return 0;
    }
    return 1;
}

static void UrlCase(const char *url, int wantOk, const char *wantHost, int wantPort,
                    const char *wantPath, const char *caseName)
{
    StUrl u;
    char why[128];
    memset(&u, 0, sizeof u);
    why[0] = 0;
    UNUSED(wantOk);
    if (!wantHost) {   /* 期望失败 */
        TT_OK(!StUrlParse(url, &u, why, (int)sizeof why), caseName);
        TT_OK(why[0] != 0, "失败时给了人话说明（不是只返回码）");
        return;
    }
    {
        int ok = StUrlParse(url, &u, why, (int)sizeof why);
        TT_OK(ok, caseName);          /* TT_OK 是语句宏，不能当表达式用 */
        if (!ok) return;
    }
    TT_EQS(u.host, wantHost, "主机名");
    TT_EQI(StUrlEffectivePort(&u), wantPort, "生效端口");
    TT_EQS(u.path, wantPath, "路径");
}

void HttpTestsRun(void)
{
    StUrl u;
    char why[160], out[ST_URL_MAX];

    TT_CASE("http: URL 解析");
    UrlCase("http://192.168.6.220:8177/v1/models", 1, "192.168.6.220", 8177, "/v1/models",
            "局域网明文接口（产品现在就是这么配的）");
    UrlCase("https://api.openai.com/v1/chat/completions", 1, "api.openai.com", 443,
            "/v1/chat/completions", "https 默认端口 443");
    UrlCase("http://example.com", 1, "example.com", 80, "/", "没写路径要补 /");
    UrlCase("http://example.com/v1?a=1&b=2", 1, "example.com", 80, "/v1?a=1&b=2", "query 保留");
    TT_OK(StUrlParse("HTTP://Example.COM./x", &u, why, (int)sizeof why), "大小写 + 末尾点也能解析");
    TT_EQS(u.host, "example.com", "FQDN 末尾点去掉（跟 example.com 是同一台）");
    TT_EQI(StUrlIsTls(&u), 0, "http 不是 TLS");
    TT_OK(StUrlParse("https://h/p", &u, why, (int)sizeof why), "https 解析");
    TT_EQI(StUrlIsTls(&u), 1, "https 是 TLS");
    TT_OK(StUrlParse("http://[::1]:8177/v1", &u, why, (int)sizeof why), "IPv6 字面量");
    TT_EQS(u.host, "::1", "IPv6 去掉方括号（getaddrinfo 要裸地址）");
    TT_EQI(StUrlEffectivePort(&u), 8177, "IPv6 端口");

    TT_CASE("http: URL 必须拒掉的写法");
    UrlCase("", 0, NULL, 0, NULL, "空 URL");
    UrlCase("192.168.6.220:8177/v1", 0, NULL, 0, NULL, "缺 ://（用户最常这么打错）");
    UrlCase("ftp://h/x", 0, NULL, 0, NULL, "非 http/https");
    UrlCase("http://", 0, NULL, 0, NULL, "没有主机名");
    UrlCase("http://:8080/", 0, NULL, 0, NULL, "主机名为空");
    UrlCase("http://h:99999", 0, NULL, 0, NULL, "端口超范围");
    UrlCase("http://h:abc", 0, NULL, 0, NULL, "端口不是数字");
    UrlCase("http://h:80", 1, "h", 80, "/", "端口后面没路径也行");
    UrlCase("http://h/a b", 0, NULL, 0, NULL, "URL 里有空格");
    UrlCase("http://u:p@h/x", 0, NULL, 0, NULL, "URL 内嵌账号密码：拒（要用 Authorization）");
    UrlCase("http://h\\x", 0, NULL, 0, NULL, "反斜杠（手打的 Windows 路径味）");
    {
        char big[ST_URL_MAX + 64];
        memset(big, 0, sizeof big);
        memcpy(big, "http://h/", 9);
        memset(big + 9, 'a', sizeof big - 10);
        UrlCase(big, 0, NULL, 0, NULL, "超长 URL");
    }

    TT_CASE("http: Host 头 / 拼回 URL");
    TT_OK(StUrlParse("http://h:80/x", &u, why, (int)sizeof why), "parse");
    StUrlHostHeader(&u, out, (int)sizeof out);
    TT_EQS(out, "h", "默认端口不写进 Host");
    StUrlFormat(&u, out, (int)sizeof out);
    TT_EQS(out, "http://h/x", "拼回来也不带 :80");
    TT_OK(StUrlParse("http://h:8177/v1", &u, why, (int)sizeof why), "parse");
    StUrlHostHeader(&u, out, (int)sizeof out);
    TT_EQS(out, "h:8177", "非默认端口要写全");
    TT_OK(StUrlParse("http://[::1]:8177/v1", &u, why, (int)sizeof why), "parse v6");
    StUrlHostHeader(&u, out, (int)sizeof out);
    TT_EQS(out, "[::1]:8177", "IPv6 的 Host 头要带方括号");

    TT_CASE("http: 相对 Location");
    TT_OK(StUrlParse("http://h/a/b/c.json", &u, why, (int)sizeof why), "base");
    {
        StUrl n;
        TT_OK(StUrlResolve(&u, "/v2/x", &n, why, (int)sizeof why), "绝对路径 Location");
        StUrlFormat(&n, out, (int)sizeof out);
        TT_EQS(out, "http://h/v2/x", "/v2/x 解析结果");

        TT_OK(StUrlResolve(&u, "?p=2", &n, why, (int)sizeof why), "只有 query 的 Location");
        StUrlFormat(&n, out, (int)sizeof out);
        TT_EQS(out, "http://h/a/b/c.json?p=2", "?p=2 挂在原路径后面");

        TT_OK(StUrlResolve(&u, "../y", &n, why, (int)sizeof why), "../y");
        StUrlFormat(&n, out, (int)sizeof out);
        TT_EQS(out, "http://h/a/y", "../ 退一层");

        TT_OK(StUrlResolve(&u, "./z", &n, why, (int)sizeof why), "./z");
        StUrlFormat(&n, out, (int)sizeof out);
        TT_EQS(out, "http://h/a/b/z", "./ 折叠掉");

        TT_OK(StUrlResolve(&u, "http://other/t", &n, why, (int)sizeof why), "跨主机绝对 Location");
        StUrlFormat(&n, out, (int)sizeof out);
        TT_EQS(out, "http://other/t", "跨主机照解析（日志里要能看出被指到别处）");

        TT_OK(!StUrlResolve(&u, "", &n, why, (int)sizeof why), "空 Location 拒");
        TT_OK(!StUrlResolve(&u, "#frag", &n, why, (int)sizeof why), "只有锚点的 Location 拒");
    }

    TT_CASE("http: 请求拼装");
    {
        char req[4096];
        int n;
        StHttpHeader h[2];
        const char *body = "{\"a\":1}";

        TT_OK(StUrlParse("http://192.168.6.220:8177/v1/models", &u, why, (int)sizeof why), "url");
        n = StHttpBuildRequest(req, (int)sizeof req, &u, "GET", NULL, 0, NULL, 0);
        TT_OK(n > 0, "GET 请求拼出来了");
        TT_OK(!strncmp(req, "GET /v1/models HTTP/1.1\r\n", 25), "请求行");
        TT_OK(strstr(req, "Host: 192.168.6.220:8177\r\n") != NULL, "Host 头");
        TT_OK(strstr(req, "Content-Length: 0\r\n") != NULL, "没 body 也要写 Content-Length: 0");
        TT_OK(strstr(req, "Accept-Encoding: identity\r\n") != NULL,
              "明确不要压缩（我们不解 gzip，服务端偷偷 gzip 就会变垃圾）");
        TT_OK(strstr(req, "Connection: close\r\n") != NULL, "一连接一请求");
        TT_OK(n == (int)strlen(req) && !strcmp(req + n - 2, "\r\n"), "以空行结束");

        n = StHttpBuildRequest(req, (int)sizeof req, &u, "POST", NULL, 0, body, 8);
        TT_OK(n > 0 && !strcmp(req + n - 8, body), "POST 的 body 原样在最后");
        TT_OK(strstr(req, "Content-Length: 8\r\n") != NULL, "Content-Length 等于字节数");

        h[0].name = "Authorization"; h[0].value = "Bearer sk-测试";
        h[1].name = "Content-Type";  h[1].value = "application/json";
        n = StHttpBuildRequest(req, (int)sizeof req, &u, "POST", h, 2, body, 8);
        TT_OK(n > 0 && strstr(req, "Authorization: Bearer sk-测试\r\n") != NULL, "自定义头（含中文）");

        h[0].name = "X-Ok"; h[0].value = "a\r\nX-Evil: 1";
        TT_EQI(StHttpBuildRequest(req, (int)sizeof req, &u, "POST", h, 1, NULL, 0), 0,
               "头值里带 CR/LF 直接拒（请求走私的入口）");
        h[0].name = "Host"; h[0].value = "evil";
        TT_EQI(StHttpBuildRequest(req, (int)sizeof req, &u, "POST", h, 1, NULL, 0), 0,
               "调用方不许自己塞 Host（会重复）");
        h[0].name = "Content-Length"; h[0].value = "5";
        TT_EQI(StHttpBuildRequest(req, (int)sizeof req, &u, "POST", h, 1, NULL, 0), 0,
               "调用方不许自己塞 Content-Length");
        h[0].name = "Bad Name"; h[0].value = "x";
        TT_EQI(StHttpBuildRequest(req, (int)sizeof req, &u, "POST", h, 1, NULL, 0), 0,
               "头名里有空格 -> 不是 token，拒");
        TT_EQI(StHttpBuildRequest(req, (int)sizeof req, &u, "G T", NULL, 0, NULL, 0), 0,
               "方法里有空格，拒");
        TT_EQI(StHttpBuildRequest(req, 20, &u, "GET", NULL, 0, NULL, 0), 0,
               "缓冲装不下 -> 0（不能截断半个请求发出去）");
    }

    TT_CASE("http: 响应分帧");
    {
        StHttpResponse r;
        const char *p;
        int blen;
        char text[256];

        StHttpResponseInit(&r);
        TT_OK(FeedAll(&r, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                          "Content-Length: 5\r\n\r\nhello"), "喂一整块");
        TT_EQI(r.statusCode, 200, "状态码");
        TT_EQS(r.reason, "OK", "原因短语");
        TT_EQI(StHttpResponseFinished(&r), 1, "Content-Length 齐了就完成");
        StHttpResponseBodyText(&r, text, (int)sizeof text);
        TT_EQS(text, "hello", "body");
        TT_OK(StHttpResponseHeader(&r, "content-type", text, (int)sizeof text), "头按名字取（大小写不敏感）");
        TT_EQS(text, "application/json", "Content-Type 值");
        StHttpResponseFree(&r);

        /* 同样的东西，一次一个字节喂：结果必须一样（真网络就是小块到达） */
        StHttpResponseInit(&r);
        TT_OK(FeedOneByOne(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"), "一次一字节喂完");
        TT_EQI(StHttpResponseFinished(&r), 1, "一次一字节也判定完成");
        StHttpResponseBody(&r, &p, &blen);
        TT_EQI(blen, 5, "body 长度不被切块影响");
        StHttpResponseFree(&r);

        /* 没给长度：读到关闭为止 */
        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nall of it");
        TT_EQI(StHttpResponseFinished(&r), 0, "没长度时不能自己宣布完成");
        StHttpResponseFinish(&r);
        TT_EQI(StHttpResponseFinished(&r), 1, "连接关闭 -> 完成");
        StHttpResponseBodyText(&r, text, (int)sizeof text);
        TT_EQS(text, "all of it", "EOF 型 body");
        StHttpResponseFree(&r);

        /* 204/304 没有 body */
        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 204 No Content\r\n\r\n");
        TT_EQI(StHttpResponseFinished(&r), 1, "204 立刻完成");
        StHttpResponseBody(&r, &p, &blen);
        TT_EQI(blen, 0, "204 没有 body");
        StHttpResponseFree(&r);
        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 304 Not Modified\r\n\r\n");
        TT_EQI(StHttpResponseFinished(&r), 1, "304 立刻完成");
        StHttpResponseFree(&r);

        /* body 齐了之后对端还塞字节：不能被污染 */
        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhiTRAILINGGARBAGE");
        StHttpResponseBody(&r, &p, &blen);
        TT_EQI(blen, 2, "body 只取 Content-Length 那么多");
        TT_EQI(StHttpResponseFinished(&r), 1, "多给的字节不参与");
        StHttpResponseFree(&r);
    }

    TT_CASE("http: chunked");
    {
        StHttpResponse r;
        char text[256];
        const char *parts[] = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r",
            "\n6;ext=x\r\n worl",
            "d\r\n0\r\nX-Trail: 1\r\n\r\n"
        };
        size_t i;

        StHttpResponseInit(&r);
        TT_OK(FeedAll(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                          "5\r\nhello\r\n6;ext=x\r\n world\r\n0\r\nX-Trail: 1\r\n\r\n"),
              "chunked 一次喂完（带扩展和 trailer）");
        StHttpResponseBodyText(&r, text, (int)sizeof text);
        TT_EQS(text, "hello world", "chunk 拼起来（扩展 ;ext=x 丢掉、trailer 不进 body）");
        TT_EQI(StHttpResponseFinished(&r), 1, "见到 0 长块 + 空行才算完成");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        for (i = 0; i < sizeof parts / sizeof parts[0]; i++) {
            if (!StHttpResponseFeed(&r, parts[i], (int)strlen(parts[i]))) break;
        }
        StHttpResponseBodyText(&r, text, (int)sizeof text);
        TT_EQS(text, "hello world", "块被切在 CRLF 中间也要对");
        TT_EQI(StHttpResponseFinished(&r), 1, "ragged 喂完之后完成");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel");
        StHttpResponseFinish(&r);
        TT_EQI(r.state, ST_HTTP_RESP_BAD, "chunked 没收到终止块就说连接关了 -> 协议错误");

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\nx\r\n");
        TT_EQI(r.state, ST_HTTP_RESP_BAD, "chunk 尺寸不是十六进制 -> 协议错误");
        StHttpResponseFree(&r);
    }

    TT_CASE("http: 必须判为协议错误的响应");
    {
        StHttpResponse r;

        StHttpResponseInit(&r);
        FeedAll(&r, "NOTHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        TT_EQI(r.state, ST_HTTP_RESP_BAD, "不是 HTTP/ 开头（对端可能是代理或明文端口对 https）");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 abc OK\r\nContent-Length: 0\r\n\r\n");
        TT_EQI(r.state, ST_HTTP_RESP_BAD, "状态码不是数字");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\nhello");
        TT_EQI(r.state, ST_HTTP_RESP_BAD, "两个不一样的 Content-Length -> 断掉（走私形状）");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 5\r\n\r\nhello");
        TT_EQI(StHttpResponseFinished(&r), 1, "两个一样的 Content-Length 放过（无害）");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5x\r\n\r\nhello");
        TT_EQI(r.state, ST_HTTP_RESP_BAD, "Content-Length 带尾巴字符");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        {
            char many[8192];
            int i, n = snprintf(many, sizeof many, "HTTP/1.1 200 OK\r\n");
            for (i = 0; i < 70; i++) n += snprintf(many + n, sizeof many - (size_t)n, "X-N%d: v\r\n", i);
            n += snprintf(many + n, sizeof many - (size_t)n, "\r\n");
            FeedAll(&r, many);
            TT_EQI(r.state, ST_HTTP_RESP_BAD, "头部条数超上限（对端乱塞也要有界）");
        }
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\nContent-Length: 2\n\nhi");
        TT_EQI(StHttpResponseFinished(&r), 1, "只发 LF 的行尾也认（见过这种测试服务器）");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\nContent-Length: 2\r\n\r\nhi");
        TT_EQI(StHttpResponseFinished(&r), 1, "行尾混用也照收：我们是按 LF 切行、多余 CR 去掉，不歧义");
        StHttpResponseFree(&r);
    }

    TT_CASE("http: 跳转策略");
    {
        StHttpResponse r;
        char target[ST_URL_MAX];

        TT_OK(StUrlParse("http://h/v1/models", &u, why, (int)sizeof why), "原 URL");

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 302 Found\r\nLocation: /v2/models\r\nContent-Length: 0\r\n\r\n");
        TT_EQI(StHttpRedirectTarget(&r, &u, target, (int)sizeof target, why, (int)sizeof why), 1,
               "302 + 相对 Location 可以跟");
        TT_EQS(target, "http://h/v2/models", "跟过去的目标");
        TT_EQI(StHttpRedirectForcesGet(r.statusCode), 1, "302 跟进时要换成 GET");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        TT_EQI(StHttpRedirectTarget(&r, &u, target, (int)sizeof target, why, (int)sizeof why), 0,
               "200 不是跳转");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 304 Not Modified\r\n\r\n");
        TT_EQI(StHttpRedirectTarget(&r, &u, target, (int)sizeof target, why, (int)sizeof why), 0,
               "304 不是跳转");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 307 Temporary Redirect\r\nContent-Length: 0\r\n\r\n");
        TT_EQI(StHttpRedirectTarget(&r, &u, target, (int)sizeof target, why, (int)sizeof why), -1,
               "3xx 但不给 Location -> 没法跟（不是无限重试）");
        TT_OK(why[0] != 0, "没法跟也说清楚为什么");
        TT_EQI(StHttpRedirectForcesGet(r.statusCode), 0, "307 保持原方法");
        StHttpResponseFree(&r);

        StHttpResponseInit(&r);
        FeedAll(&r, "HTTP/1.1 302 Found\r\nLocation: ftp://h/x\r\nContent-Length: 0\r\n\r\n");
        TT_EQI(StHttpRedirectTarget(&r, &u, target, (int)sizeof target, why, (int)sizeof why), -1,
               "跳到 ftp:// 不跟");
        StHttpResponseFree(&r);
    }
}
