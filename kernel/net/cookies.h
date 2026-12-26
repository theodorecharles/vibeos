#ifndef VIBEOS_HTTP_COOKIES_H
#define VIBEOS_HTTP_COOKIES_H

struct cookie_origin {
    const char *host, *path;
    unsigned port;
    int secure;
    const char *date;
};

void cookie_reset(void);
void cookie_store(const struct cookie_origin *origin, char *field);
unsigned cookie_header(const struct cookie_origin *origin, char *dst, unsigned cap);

#endif
