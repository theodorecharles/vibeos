#ifndef VIBEOS_NET_H
#define VIBEOS_NET_H

#define WEB_URL_MAX 512
#define WEB_DATA_MAX (128 * 1024)
#define WEB_POST_MAX 4096
enum web_coding { WEB_IDENTITY, WEB_GZIP, WEB_DEFLATE };
enum web_state { WEB_IDLE, WEB_DNS, WEB_CONNECT, WEB_RECEIVE, WEB_DONE, WEB_ERROR };
struct web_response {
    enum web_state state;
    const char *status;
    unsigned int size;
    unsigned int revision;
    int is_html, is_text, is_image, is_audio, http_code, secure;
    int is_css, is_script;
    char mime[64], charset[32];
    enum web_coding coding;
    unsigned encoded_size; /* entity bytes before gzip/deflate, excluding chunk framing */
    char location[WEB_URL_MAX];
    unsigned char body[WEB_DATA_MAX + 1];
};
extern struct web_response web;
int net_ready(void);
int net_acquiring_address(void);
void net_observed_reply(unsigned peer_ip, const char *host, int secure);
void net_init(void);
void net_poll(void);
const char *net_status(void);
const char *net_configure(const char *address, const char *mask, const char *gateway, const char *dns);
void net_details(char *out, unsigned int capacity);
void web_start(const char *url);
/* Accept a NUL-terminated, URL-encoded form. The body is copied immediately.
 * The caller owns redirect policy. Never silently resend a form submission. */
void web_start_post(const char *url, const char *body);
void web_clear_cookies(void);
void web_stop(void);
#endif
