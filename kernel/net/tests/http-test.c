/* Drive the production byte parser without a live network or a VM. */
#include <assert.h>
#include <sys/mman.h>
#include "http.c"
#include "picture.h"

static unsigned now, replies;
unsigned platform_ticks_ms(void) { return now; }
void net_observed_reply(unsigned ip, const char *h, int secure)
{
    (void)ip;
    (void)h;
    (void)secure;
    replies++;
}

static int parse(const void *p, unsigned size)
{
    const unsigned char *data = p;
    int result = 0;
    for (unsigned i = 0; i < size && !result; i++) result = receive_byte(data[i]);
    return result;
}

static void response(const char *headers, const void *body, unsigned size)
{
    memset(&web, 0, sizeof web);
    header_used = header_done = has_length = chunked = chunk_left = chunk_crlf = trailers = line_used = 0;
    interim = trailer_size = cookie_count = 0;
    int result = parse(headers, strlen(headers));
    if (!result) result = parse(body, size);
    if (!result) result = invalid("Unexpected end of response");
    state(result > 0 ? WEB_DONE : WEB_ERROR, result > 0 ? "ok" : failure);
}

static void transfer_test(const char *mode, const char *file, int ok, unsigned expected)
{
    static unsigned char data[WEB_DATA_MAX];
    FILE *f = fopen(file, "rb");
    assert(f);
    unsigned size = fread(data, 1, sizeof(data), f);
    assert(feof(f));
    fclose(f);
    char headers[256];
    snprintf(headers, sizeof headers,
             "HTTP/1.1 200 OK\r\nContent-Length: %u\r\nContent-Encoding: %s\r\n"
             "Set-Cookie: result=ok; Path=/\r\n\r\n", size, mode);
    unsigned before = replies;
    web_clear_cookies();
    response(headers, data, size);
    if (ok) {
        assert(web.state == WEB_DONE && web.size == expected && web.encoded_size == size);
        assert(!web.body[web.size] && replies == before + 1);
        for (unsigned i = 0; i < web.size; ++i) assert(web.body[i] == (i & 255));
    } else {
        assert(web.state == WEB_ERROR && !web.size && replies == before);
    }
    assert(build_request(NULL) == 1);
    assert(!!strstr(request, "Cookie: result=ok\r\n") == !!ok);
}

static void headers_test(void)
{
    const char *body = "3;foo=x\r\nabc\r\n2\r\nde\r\n0\r\nTrailer: none\r\n\r\n";
    response("HTTP/1.1 103 Early Hints\r\nSet-Cookie: ignored=1\r\n\r\n"
             "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
             "Content-Type: Text/CSS ; Charset = \"UTF-8\"\r\n\r\n", body, strlen(body));
    assert(web.state == WEB_DONE && web.size == 5 && !strcmp((char *)web.body, "abcde"));
    assert(web.is_css && web.is_text && !web.is_script && !strcmp(web.charset, "utf-8"));
    assert(build_request(NULL) == 1 && !strstr(request, "ignored="));
    response("HTTP/1.0 200 OK\r\nContent-Type: application/javascript\r\nContent-Length: 1\r\n\r\nx", NULL, 0);
    assert(web.is_script && web.is_text && !web.is_css && !web.charset[0]);
    const char *bad[] = {
        "Content-Length: 2\r\nContent-Length: 3",
        "Transfer-Encoding: chunked\r\nContent-Length: 4",
        "Content-Length: 4294967296",
        "Content-Encoding: br",
        "Content-Encoding: deflate\r\nContent-Encoding: gzip",
        "Transfer-Encoding: chunked\r\nTransfer-Encoding: chunked",
        "Location: /first\r\nLocation: /second",
        "Content-Length : 2",
        "Content-Length: 131073",
        "Transfer-Encoding: chunked\r\n\r\n1\r\nx\rX",
        "Transfer-Encoding: chunked\r\n\r\n20001",
        "Transfer-Encoding: chunked\r\n\r\nffffffffff",
        "Malformed\nFoo: bar",
        "Content-Length: 0\nIgnored: val",
        "X-Bad: field\rsmuggled"
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        char headers[256];
        snprintf(headers, sizeof headers, "HTTP/1.1 200 OK\r\n%s\r\n\r\n", bad[i]);
        response(headers, NULL, 0);
        assert(web.state == WEB_ERROR);
    }
}

static void requests_test(void)
{
    static char max_body[WEB_POST_MAX + 2];
    memset(max_body, 'x', WEB_POST_MAX);
    assert(build_request(max_body) == 1);
    assert(request_size <= TCP_SND_BUF && strlen(request) == request_size);
    assert(!strcmp(strstr(request, "\r\n\r\n") + 4, max_body));
    max_body[WEB_POST_MAX] = 'x';
    assert(build_request(max_body) == -1);
    assert(build_request("a=x\r\ny") == -1);
    assert(build_request("x=a+b%3D") == 1);
    assert(!strncmp(request, "POST /abc HTTP/1.1\r\n", 20));
    assert(strstr(request, "Origin: http://example.org\r\n"));
    assert(strstr(request, "Content-Length: 8\r\n"));
    assert(strstr(request, "Content-Type: application/x-www-form-urlencoded\r\n"));
    assert(!strcmp(strstr(request, "\r\n\r\n") + 4, "x=a+b%3D"));
    assert(build_request("") == 1 && strstr(request, "Content-Length: 0\r\n"));
    assert(build_request(NULL) == 1 && !strstr(request, "Content-Length:"));
    assert(strstr(request, "Accept-Encoding: gzip, deflate\r\n"));
}

static void cookies_test(void)
{
    web_clear_cookies();
    now = UINT_MAX - 100;
    response("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n"
             "Set-Cookie: id=ok; Path=/; HttpOnly; SameSite=Lax\r\n"
             "Set-Cookie: id=local; Path=/abc; Max-Age=1\r\n"
             "Set-Cookie: bad=leak; Path=/; Secure\r\n"
             "Set-Cookie: bad2=leak; Domain=other.test\r\n"
             "Set-Cookie: __Host-id=leak; Path=/\r\n\r\n", NULL, 0);
    assert(build_request(NULL) == 1 && strstr(request, "Cookie: id=local; id=ok\r\n"));
    strcpy(path, "/abcdef");
    assert(build_request(NULL) == 1 && strstr(request, "Cookie: id=ok\r\n"));
    strcpy(path, "/abc?q=1");
    assert(build_request(NULL) == 1 && strstr(request, "id=local"));
    now += 1000;
    assert(build_request(NULL) == 1 && !strstr(request, "id=local"));
    web.secure = 1;
    assert(build_request(NULL) == 1 && !strstr(request, "Cookie:"));
    web.secure = 0;
    port++;
    assert(build_request(NULL) == 1 && !strstr(request, "Cookie:"));
    port--;
    strcpy(host, "sub.example.org");
    assert(build_request(NULL) == 1 && !strstr(request, "Cookie:"));
    strcpy(host, "example.org");
    assert(build_request(NULL) == 1 && strstr(request, "Cookie: id=ok\r\n"));
    response("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nSet-Cookie: id=; Max-Age=0; Path=/\r\n\r\n", NULL, 0);
    assert(build_request(NULL) == 1 && !strstr(request, "Cookie:"));
    response("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n"
             "Set-Cookie: stale=0; Expires=Wed, 28 Feb 2024 23:59:58 GMT\r\n"
             "Set-Cookie: live=1; Expires=Thu, 29-Feb-2024 00:00:01 GMT\r\n"
             "Date: Wed, 28 Feb 2024 23:59:59 GMT\r\n\r\n", NULL, 0);
    assert(build_request(NULL) == 1 && strstr(request, "Cookie: live=1\r\n"));
    now += 2000;
    assert(build_request(NULL) == 1 && !strstr(request, "Cookie:"));
}

int main(int argc, char **argv)
{
    void *scratch = (void *)0x06400000;
    assert(mmap(scratch, 0x400000, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == scratch);
    picture_enable();
    strcpy(path, "/abc");
    strcpy(host, "example.org");
    strcpy(authority, "example.org");
    port = 80;
    requests_test();
    headers_test();
    cookies_test();
    assert(argc == 9);
    transfer_test("gzip", argv[1], 1, WEB_DATA_MAX);
    transfer_test("gzip", argv[2], 1, WEB_DATA_MAX);
    transfer_test("deflate", argv[3], 1, WEB_DATA_MAX);
    transfer_test("deflate", argv[4], 1, WEB_DATA_MAX);
    transfer_test("gzip", argv[5], 0, 0);
    transfer_test("gzip", argv[6], 0, 0);
    transfer_test("deflate", argv[7], 0, 0);
    transfer_test("deflate", argv[8], 0, 0);
    puts("PASS bounded HTTP metadata, framing, POST, cookies, gzip and deflate");
    return 0;
}
