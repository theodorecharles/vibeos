#include "net.h"
#include "cookies.h"
#include "http_codec.h"
#include "tls.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "runtime.h"

extern unsigned int platform_ticks_ms(void);

struct web_response web;
static struct tcp_pcb *connection;
static char host[DNS_MAX_NAME_LENGTH], authority[DNS_MAX_NAME_LENGTH + 8], path[WEB_URL_MAX];
static char header[16384], chunk_line[512];
static unsigned header_used, line_used, chunk_left, generation, activity, started;
static unsigned expected_length, peer_ip;
static int header_done, has_length, chunked, chunk_crlf, trailers, waiting_dhcp;
static u16_t port;
static const char *failure;
static struct pbuf *tls_pending;
static int tls_eof, tls_active;
static unsigned tls_sent, request_size, interim, trailer_size;
static char request[TCP_SND_BUF + 1];
static char *set_cookie[16];
static unsigned cookie_count;
static struct cookie_origin origin;

void web_clear_cookies(void)
{
    cookie_count = 0;
    cookie_reset();
}

static void state(enum web_state next, const char *message)
{
    if (next == WEB_DONE) {
        web.encoded_size = web.size;
        if (web.http_code != 204 && web.http_code != 205 && web.http_code != 304) {
            const char *error = web_decode(&web);
            if (error) {
                next = WEB_ERROR;
                message = error;
                web.size = web.body[0] = 0;
            }
        }
        if (next == WEB_DONE) {
            for (unsigned i = 0; i < cookie_count; i++) cookie_store(&origin, set_cookie[i]);
            net_observed_reply(peer_ip, host, web.secure);
        }
    }
    if (next == WEB_ERROR || next == WEB_DONE || next == WEB_IDLE) {
        memset(request, 0, request_size);
        request_size = 0;
        cookie_count = 0;
    }
    web.state = next;
    web.status = message;
    web.revision++;
}

static void detach(void)
{
    if (tls_pending) { pbuf_free(tls_pending); tls_pending = NULL; }
    if (!connection) return;
    tcp_recv(connection, NULL);
    tcp_err(connection, NULL);
    tcp_arg(connection, NULL);
}
static void finish(enum web_state next, const char *message)
{
    detach();
    if (connection) {
        if (next != WEB_DONE || tcp_close(connection) != ERR_OK) tcp_abort(connection);
        connection = NULL;
    }
    waiting_dhcp = 0;
    state(next, message);
}
void web_stop(void)
{
    generation++;
    if (web.state == WEB_CONNECT || web.state == WEB_DNS || web.state == WEB_RECEIVE)
        finish(WEB_IDLE, "Stopped");
}

static int invalid(const char *message)
{
    failure = message;
    return -1;
}
static int valid_number(const char *s, unsigned base, unsigned *out, const char **end)
{
    unsigned result = 0;
    const char *p = s;
    while (*p) {
        int digit;
        if (*p >= '0' && *p <= '9') digit = *p - '0';
        else if (base == 16 && *p >= 'a' && *p <= 'f') digit = *p - 'a' + 10;
        else if (base == 16 && *p >= 'A' && *p <= 'F') digit = *p - 'A' + 10;
        else break;
        if (result > (UINT_MAX - (unsigned)digit) / base) return 0;
        result = result * base + (unsigned)digit;
        p++;
    }
    if (p == s) return 0;
    *out = result;
    *end = p;
    return 1;
}
static char *trim(char *text)
{
    while (*text == ' ' || *text == '\t') text++;
    char *end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
    return text;
}

static void read_media_type(char *value)
{
    char *param = strchr(value, ';');
    if (param) *param++ = 0;
    value = trim(value);
    if (strlen(value) >= sizeof web.mime) return;
    for (unsigned i = 0; value[i]; ++i) web.mime[i] = (char)tolower(value[i]);
    web.is_html = !strcmp(web.mime, "text/html") || !strcmp(web.mime, "application/xhtml+xml");
    web.is_image = !strcmp(web.mime, "image/png") || !strcmp(web.mime, "image/jpeg");
    web.is_audio = !strncmp(web.mime, "audio/", 6);
    web.is_css = !strcmp(web.mime, "text/css");
    web.is_script = !strcmp(web.mime, "text/javascript") || !strcmp(web.mime, "application/javascript") ||
                    !strcmp(web.mime, "text/ecmascript") || !strcmp(web.mime, "application/ecmascript") ||
                    !strcmp(web.mime, "application/x-javascript");
    web.is_text = web.is_script || web.is_html || !strncmp(web.mime, "text/", 5) ||
                  !strcmp(web.mime, "application/json") || !strcmp(web.mime, "application/xml");
    while (param) {
        char *part = param;
        param = strchr(part, ';');
        if (param) *param++ = 0;
        char *arg = strchr(part, '=');
        if (!arg) continue;
        *arg++ = 0;
        if (strcasecmp(trim(part), "charset")) continue;
        arg = trim(arg);
        unsigned len = strlen(arg);
        if (len >= 2 && *arg == '"' && arg[len-1] == '"') arg++, len -= 2;
        if (len >= sizeof web.charset) return;
        for (unsigned i = 0; i < len; ++i) web.charset[i] = (char)tolower(arg[i]);
        return;
    }
}

static int read_header(void)
{
    char *line = header;
    char *end = strstr(line, "\r\n");
    if (!end) return invalid("Invalid HTTP response");
    *end = 0;
    if (strlen(line) < 12 || strncmp(line, "HTTP/1.", 7) ||
        (line[7] != '0' && line[7] != '1') || line[8] != ' ' ||
        line[9] < '1' || line[9] > '5' || line[10] < '0' || line[10] > '9' ||
        line[11] < '0' || line[11] > '9' || (line[12] && line[12] != ' '))
        return invalid("Server did not return an HTTP/1 response");
    unsigned code = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
    /* A server may send 100 Continue or 103 Early Hints before its final
     * response. Their headers must not seed the final metadata or cookie jar. */
    if (code < 200) {
        if (code == 101 || ++interim > 8) return invalid("Unsupported HTTP upgrade or interim response");
        header_used = 0;
        return 0;
    }
    web.http_code = code;
    int encoding = 0, media = 0;
    line = end + 2;
    while ((end = strstr(line, "\r\n")) && end != line) {
        *end = 0;
        char *value = strchr(line, ':');
        if (!value || value == line) return invalid("Malformed HTTP header");
        *value++ = 0;
        for (char *p = line; *p; p++)
            if (!isalnum(*p) && !strchr("!#$%&'*+-.^_`|~", *p)) return invalid("Malformed HTTP field name");
        value = trim(value);
        if (!strcasecmp(line, "Content-Length")) {
            const char *rest;
            unsigned length;
            if (!valid_number(value, 10, &length, &rest) || *rest || (has_length && expected_length != length))
                return invalid("Invalid HTTP content length");
            has_length = 1;
            expected_length = length;
        } else if (!strcasecmp(line, "Transfer-Encoding")) {
            if (chunked || strcasecmp(value, "chunked")) return invalid("Unsupported transfer encoding");
            chunked = 1;
        } else if (!strcasecmp(line, "Content-Encoding")) {
            if (encoding++) return invalid("Multiple content encodings are unsupported");
            if (!strcasecmp(value, "gzip") || !strcasecmp(value, "x-gzip")) web.coding = WEB_GZIP;
            else if (!strcasecmp(value, "deflate")) web.coding = WEB_DEFLATE;
            else if (strcasecmp(value, "identity")) return invalid("Unsupported content encoding");
        } else if (!strcasecmp(line, "Content-Type")) {
            if (media++) return invalid("Multiple HTTP content types");
            read_media_type(value);
        } else if (!strcasecmp(line, "Date")) {
            origin.date = value;
        } else if (!strcasecmp(line, "Set-Cookie")) {
            if (cookie_count < sizeof set_cookie / sizeof set_cookie[0]) set_cookie[cookie_count++] = value;
        } else if (!strcasecmp(line, "Location")) {
            if (*web.location || strlen(value) >= sizeof(web.location)) return invalid("Invalid redirect address");
            strcpy(web.location, value);
        }
        line = end + 2;
    }
    if (chunked && has_length) return invalid("Ambiguous HTTP response length");
    header_done = 1;
    if (code == 204 || code == 205 || code == 304) return 1;
    if (has_length && expected_length > WEB_DATA_MAX) return invalid("Page exceeds the 128 KiB reader limit");
    return has_length && !expected_length;
}

/* Return 1 for an entire verified message, 0 for more bytes, -1 on error. */
static int receive_byte(unsigned char c)
{
    if (!header_done) {
        if ((c < 32 && c != '\t' && c != '\r' && c != '\n') || c == 127 ||
            ((c == '\n') != (header_used && header[header_used - 1] == '\r')) ||
            header_used + 1 >= sizeof(header)) return invalid("Invalid or oversized HTTP headers");
        header[header_used++] = (char)c;
        if (header_used >= 4 && !memcmp(header + header_used - 4, "\r\n\r\n", 4)) {
            header[header_used] = 0;
            return read_header();
        }
        return 0;
    }
    if (chunked && !chunk_left) {
        if (chunk_crlf) {
            if (c != (chunk_crlf == 2 ? '\r' : '\n')) return invalid("Malformed chunk framing");
            chunk_crlf--;
            return 0;
        }
        if (!c || line_used + 1 >= sizeof(chunk_line) ||
            ((c == '\n') != (line_used && chunk_line[line_used - 1] == '\r')) ||
            (trailers && ++trailer_size > sizeof(header))) return invalid("Invalid or oversized chunk framing");
        chunk_line[line_used++] = (char)c;
        if (line_used < 2 || c != '\n' || chunk_line[line_used - 2] != '\r') return 0;
        chunk_line[line_used - 2] = 0;
        line_used = 0;
        if (trailers) return !chunk_line[0];
        const char *rest;
        if (!valid_number(chunk_line, 16, &chunk_left, &rest) || (*rest && *rest != ';'))
            return invalid("Malformed chunk length");
        if (chunk_left > WEB_DATA_MAX - web.size) return invalid("Page exceeds the 128 KiB reader limit");
        if (!chunk_left) trailers = 1;
        return 0;
    }
    if (web.size >= WEB_DATA_MAX) return invalid("Page exceeds the 128 KiB reader limit");
    web.body[web.size++] = c;
    web.body[web.size] = 0;
    if (chunked && --chunk_left == 0) chunk_crlf = 2;
    return has_length && web.size == expected_length;
}

static err_t received(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    (void)arg;
    (void)err;
    if (web.secure) {
        if (!p) tls_eof = 1;
        else {
            if (tls_pending) pbuf_cat(tls_pending, p);
            else tls_pending = p;
            activity = platform_ticks_ms();
        }
        return ERR_OK;
    }
    int result = 0;
    if (!p) {
        if (header_done && !chunked && (!has_length || web.size == expected_length)) result = 1;
        else result = invalid("Connection ended before the response was complete");
    } else {
        activity = platform_ticks_ms();
        for (struct pbuf *part = p; part && !result; part = part->next) {
            unsigned char *bytes = part->payload;
            for (unsigned i = 0; i < part->len && !result; i++) result = receive_byte(bytes[i]);
        }
        tcp_recved(pcb, p->tot_len);
        pbuf_free(p);
    }
    if (result) {
        /* Abort on parse errors. tcp_abort invalidates this PCB immediately. */
        detach();
        connection = NULL;
        if (result < 0 || tcp_close(pcb) != ERR_OK) {
            tcp_abort(pcb);
            state(result < 0 ? WEB_ERROR : WEB_DONE, result < 0 ? failure : "Loaded over HTTP");
            return ERR_ABRT;
        }
        state(WEB_DONE, "Loaded over HTTP");
    }
    return ERR_OK;
}

static void tcp_failure(void *arg, err_t err)
{
    (void)arg;
    connection = NULL;
    detach(); /* The PCB is gone, but queued ciphertext still belongs to us. */
    tls_active = 0;
    state(WEB_ERROR, err == ERR_RST ? "Connection refused or reset" : "Connection lost; retry");
}
/* Build the request before starting DNS. The caller can immediately
 * release its form text, and changing a tab cannot change an in-flight POST. */
static int build_request(const char *body)
{
    unsigned len = 0;
    if (body) {
        for (; body[len]; ++len) {
            unsigned char c = body[len];
            if (len >= WEB_POST_MAX || c <= 32 || c >= 127)
                return invalid("Invalid or oversized encoded form");
        }
    }
    int n = snprintf(request, sizeof(request),
        "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: VibeOS/1\r\nAccept: */*\r\n"
        "Accept-Encoding: %s\r\nConnection: close\r\n",
        body ? "POST" : "GET", path, authority, web_codec_available() ? "gzip, deflate" : "identity");
    if (n < 0 || (unsigned)n >= sizeof request) return invalid("Request headers are too large");
    if (body) {
        /* The form layer only permits same-origin POSTs. */
        int m = snprintf(request + n, sizeof(request) - n,
            "Origin: %s://%s\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: %u\r\n",
            web.secure ? "https" : "http", authority, len);
        if (m <= 0 || (unsigned)m >= sizeof(request) - n) return invalid("Form headers are too large");
        n += m;
    }
    if (n + len + 2 > TCP_SND_BUF) return invalid("Request is too large");
    origin = (struct cookie_origin){host, path, port, web.secure, NULL};
    n += cookie_header(&origin, request + n, TCP_SND_BUF - n - len - 2);
    request[n++] = '\r';
    request[n++] = '\n';
    if (len) memcpy(request + n, body, len);
    request_size = n + len;
    request[request_size] = 0;
    return 1;
}

static err_t connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK || !request_size) {
        finish(WEB_ERROR, "Could not send the request");
        return ERR_ABRT;
    }
    if (web.secure) {
        const char *error = tls_start(host);
        if (error) { finish(WEB_ERROR, error); return ERR_ABRT; }
        tls_active = 1;
        state(WEB_CONNECT, "Checking server certificate");
        return ERR_OK;
    }
    if (tcp_write(pcb, request, (u16_t)request_size, TCP_WRITE_FLAG_COPY) != ERR_OK) {
        finish(WEB_ERROR, "Could not send the request");
        return ERR_ABRT;
    }
    tcp_output(pcb);
    activity = platform_ticks_ms();
    state(WEB_RECEIVE, "Receiving page");
    return ERR_OK;
}
static void resolved(const char *name, const ip_addr_t *ip, void *token)
{
    (void)name;
    if ((uintptr_t)token != generation || web.state != WEB_DNS) return;
    if (!ip) { finish(WEB_ERROR, "DNS could not resolve this name"); return; }
    peer_ip = ip4_addr_get_u32(ip_2_ip4(ip));
    connection = tcp_new();
    if (!connection) { finish(WEB_ERROR, "No free connection; retry"); return; }
    tcp_recv(connection, received);
    tcp_err(connection, tcp_failure);
    activity = platform_ticks_ms();
    state(WEB_CONNECT, "Connecting to server");
    if (tcp_connect(connection, ip, port, connected) != ERR_OK) finish(WEB_ERROR, "No route to this server");
}
static void lookup(void)
{
    waiting_dhcp = 0;
    activity = platform_ticks_ms();
    state(WEB_DNS, "Resolving name");
    ip_addr_t ip;
    err_t err = dns_gethostbyname(host, &ip, resolved, (void *)(uintptr_t)generation);
    if (err == ERR_OK) resolved(host, &ip, (void *)(uintptr_t)generation);
    else if (err != ERR_INPROGRESS) finish(WEB_ERROR, "Name lookup unavailable; retry");
}
static void start_request(const char *url, const char *body)
{
    web_stop();
    unsigned revision = web.revision;
    memset(&web, 0, __builtin_offsetof(struct web_response, body) + 1);
    web.revision = revision;
    cookie_count = interim = trailer_size = 0;
    header_used = header_done = has_length = chunked = chunk_left = chunk_crlf = trailers = line_used = 0;
    web.secure = !strncasecmp(url, "https://", 8);
    tls_active = tls_eof = tls_sent = 0;
    if (!web.secure && strncasecmp(url, "http://", 7)) { state(WEB_ERROR, "Enter an HTTP or HTTPS address"); return; }
    const char *src = url + (web.secure ? 8 : 7);
    for (const char *p = src; *p; p++) {
        if ((unsigned char)*p <= ' ' || (unsigned char)*p > 126 || *p == '\\') {
            state(WEB_ERROR, "Invalid character in address"); return;
        }
    }
    unsigned n = 0;
    while (src[n] && src[n] != '/' && src[n] != '?' && src[n] != '#') n++;
    if (!n || n >= sizeof(authority)) { state(WEB_ERROR, "Invalid or oversized host"); return; }
    memcpy(authority, src, n);
    authority[n] = 0;
    const char *colon = strchr(authority, ':');
    unsigned hlen = colon ? (unsigned)(colon - authority) : n;
    if (!hlen || hlen >= sizeof(host)) { state(WEB_ERROR, "Invalid host name"); return; }
    for (unsigned i = 0; i < hlen; i++) {
        char c = authority[i];
        if (!isalnum(c) && c != '.' && c != '-') { state(WEB_ERROR, "Unsupported host name"); return; }
    }
    memcpy(host, authority, hlen);
    host[hlen] = 0;
    unsigned value = web.secure ? 443 : 80;
    const char *rest;
    if (colon && (!valid_number(colon + 1, 10, &value, &rest) || *rest || !value || value > 65535)) {
        state(WEB_ERROR, "Invalid port number"); return;
    }
    port = (u16_t)value;
    const char *target = src + n;
    const char *fragment = strchr(target, '#');
    unsigned len = fragment ? (unsigned)(fragment - target) : strlen(target);
    unsigned prefix = *target != '/';
    if (len + prefix >= sizeof(path)) { state(WEB_ERROR, "Address path too long"); return; }
    path[0] = '/';
    memcpy(path + prefix, target, len);
    path[len + prefix] = 0;
    if (build_request(body) < 0) { state(WEB_ERROR, failure); return; }
    activity = started = platform_ticks_ms();
    if (net_ready()) lookup();
    else if (net_acquiring_address()) {
        waiting_dhcp = 1;
        state(WEB_DNS, "Waiting for the network connection");
    } else state(WEB_ERROR, net_status());
}
void web_start(const char *url) { start_request(url, NULL); }
void web_start_post(const char *url, const char *body) { start_request(url, body ? body : ""); }

static void tls_pump(void)
{
    br_ssl_engine_context *eng = &tls_client.eng;
    for (int budget = 0; budget < 8 && connection; budget++) {
        unsigned flags = br_ssl_engine_current_state(eng);
        size_t len;
        if (flags == BR_SSL_CLOSED) {
            if (br_ssl_engine_last_error(eng)) finish(WEB_ERROR, tls_error());
            else if (header_done && !chunked && !has_length) finish(WEB_DONE, "Loaded over HTTPS");
            else finish(WEB_ERROR, "TLS closed before the response was complete");
            return;
        }
        if (flags & BR_SSL_SENDREC) {
            unsigned char *src = br_ssl_engine_sendrec_buf(eng, &len);
            if (len > tcp_sndbuf(connection)) len = tcp_sndbuf(connection);
            if (!len || tcp_write(connection, src, (u16_t)len, TCP_WRITE_FLAG_COPY) != ERR_OK) return;
            br_ssl_engine_sendrec_ack(eng, len);
            tcp_output(connection);
        } else if (flags & BR_SSL_RECVAPP) {
            unsigned char *src = br_ssl_engine_recvapp_buf(eng, &len);
            int result = 0;
            for (unsigned i = 0; i < len && !result; i++) result = receive_byte(src[i]);
            br_ssl_engine_recvapp_ack(eng, len);
            if (result) finish(result > 0 ? WEB_DONE : WEB_ERROR, result > 0 ? "Loaded over HTTPS" : failure);
        } else if ((flags & BR_SSL_SENDAPP) && tls_sent < request_size) {
            unsigned char *dst = br_ssl_engine_sendapp_buf(eng, &len);
            if (!len) return;
            if (len > request_size - tls_sent) len = request_size - tls_sent;
            memcpy(dst, request + tls_sent, len);
            br_ssl_engine_sendapp_ack(eng, len);
            tls_sent += len;
            br_ssl_engine_flush(eng, 0);
            if (tls_sent == request_size)
                state(WEB_RECEIVE, "Receiving verified HTTPS response");
        } else if ((flags & BR_SSL_RECVREC) && tls_pending) {
            unsigned char *dst = br_ssl_engine_recvrec_buf(eng, &len);
            if (len > tls_pending->tot_len) len = tls_pending->tot_len;
            pbuf_copy_partial(tls_pending, dst, (u16_t)len, 0);
            tls_pending = pbuf_free_header(tls_pending, (u16_t)len);
            tcp_recved(connection, (u16_t)len);
            br_ssl_engine_recvrec_ack(eng, len);
        } else {
            if (tls_eof && !tls_pending) finish(WEB_ERROR, "TLS connection ended unexpectedly");
            return;
        }
    }
}

void web_service(void)
{
    if (web.state != WEB_DNS && web.state != WEB_CONNECT && web.state != WEB_RECEIVE) return;
    unsigned now = platform_ticks_ms();
    if (web.secure && connection && tls_active) tls_pump();
    if (web.state == WEB_DONE || web.state == WEB_ERROR) return;
    if (waiting_dhcp && net_ready()) lookup();
    else if (!net_ready() && (!waiting_dhcp || !net_acquiring_address())) finish(WEB_ERROR, net_status());
    else if (now - activity > 15000 || now - started > 90000) finish(WEB_ERROR, "Timed out; check connection and retry");
}
