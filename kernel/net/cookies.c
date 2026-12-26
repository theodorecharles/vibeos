/* Small, memory-only HTTP cookie jar. Deliberately isolate scheme, host
 * and port. No domain sharing, filesystem access or scripting interface. */
#include "net.h"
#include "cookies.h"
#include "runtime.h"
#include <limits.h>
extern unsigned platform_ticks_ms(void);

#define COOKIE_COUNT 16u
static struct Cookie {
    char host[256], path[160], pair[384];
    unsigned port, created, lifetime;
    int secure;
} cookies[COOKIE_COUNT];
static unsigned replacement;

/* Last-resort cleanup at clear-history, independent of cookie lifetimes. */
void cookie_reset(void)
{
    memset(cookies, 0, sizeof cookies);
    replacement = 0;
}

static int same_site(const struct Cookie *c, const struct cookie_origin *o)
{
    return c->port == o->port && c->secure == o->secure && !strcasecmp(c->host, o->host);
}

static void expire(unsigned now)
{
    for (unsigned i = 0; i < COOKIE_COUNT; i++) {
        struct Cookie *c = cookies + i;
        if (c->port && c->lifetime && now - c->created >= c->lifetime)
            memset(c, 0, sizeof *c);
    }
}

/* IMF-fixdate, also accepting "22-Dec-2026" as used by older sites. Dates
 * are relative to the server's Date header, so the VM need not agree with
 * its clock. Reject malformed and out-of-range values conservatively. */
static unsigned digits(const char *p, unsigned n)
{
    unsigned value = 0;
    while (n--) {
        if (*p < '0' || *p > '9') return UINT_MAX;
        value = value * 10 + (*p++ - '0');
    }
    return value;
}

static unsigned http_seconds(const char *date)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static const unsigned char days[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (!date || strlen(date) != 29 || date[3] != ',' || date[4] != ' ' ||
        (date[7] != ' ' && date[7] != '-') || date[11] != date[7] ||
        date[16] != ' ' || date[19] != ':' || date[22] != ':' ||
        strcasecmp(date + 25, " GMT")) return 0;
    unsigned month = 0;
    while (month < 12 && strncasecmp(months + 3 * month, date + 8, 3)) ++month;
    unsigned day = digits(date + 5, 2), year = digits(date + 12, 4);
    unsigned hour = digits(date + 17, 2), minute = digits(date + 20, 2), second = digits(date + 23, 2);
    int leap = !(year % 4) && (year % 100 || !(year % 400));
    if (year < 1970 || year > 2105 || month >= 12 || !day ||
        day > (unsigned)days[month] + (month == 1 && leap) ||
        hour > 23 || minute > 59 || second > 59) return 0;
    unsigned d = day - 1 + (year - 1970) * 365;
    for (unsigned y = 1970; y < year; y++) d += !(y % 4) && (y % 100 || !(y % 400));
    for (unsigned m = 0; m < month; m++) d += days[m] + (m == 1 && leap);
    return d * 86400 + hour * 3600 + minute * 60 + second;
}

void cookie_store(const struct cookie_origin *o, char *field)
{
    unsigned now = platform_ticks_ms();
    expire(now);
    char *attr = strchr(field, ';');
    if (attr) *attr++ = 0;
    char *equals = strchr(field, '=');
    if (!equals || equals == field || strlen(field) >= sizeof cookies[0].pair ||
        strlen(o->host) >= sizeof cookies[0].host) return;
    for (const char *p = field; p < equals; ++p)
        if (!isalnum(*p) && !strchr("!#$%&'*+-.^_`|~", *p)) return;
    for (const char *p = equals + 1; *p; ++p)
        if ((unsigned char)*p <= 32 || (unsigned char)*p >= 127 ||
            *p == ',' || *p == '"' || *p == '\\') return;

    int secure = 0, domain = 0, any_site = 0, max_age = 0, remove = 0;
    unsigned seconds = 0;
    const char *path = NULL, *expires = NULL;
    while (attr) {
        char *a = attr;
        attr = strchr(a, ';');
        if (attr) *attr++ = 0;
        while (*a == ' ' || *a == '\t') a++;
        char *end = a + strlen(a);
        while (end > a && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
        char *arg = strchr(a, '=');
        if (arg) {
            end = arg;
            *arg++ = 0;
            while (end > a && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
            while (*arg == ' ' || *arg == '\t') ++arg;
        } else arg = end;
        if (!strcasecmp(a, "Secure")) secure = 1;
        else if (!strcasecmp(a, "Domain")) {
            domain = 1;
            if (strcasecmp(*arg == '.' ? arg + 1 : arg, o->host)) return;
        } else if (!strcasecmp(a, "Path") && *arg == '/') path = arg;
        else if (!strcasecmp(a, "Max-Age")) {
            int negative = *arg == '-';
            arg += negative;
            if (!*arg) return;
            seconds = 0;
            for (; *arg; arg++) {
                if (*arg < '0' || *arg > '9') return;
                if (seconds < 86400u) seconds = seconds * 10u + (*arg - '0');
            }
            max_age = 1;
            remove = negative || !seconds;
        } else if (!strcasecmp(a, "Expires")) expires = arg;
        else if (!strcasecmp(a, "SameSite")) {
            /* The queue does not carry a top-level initiator. Decline
             * cookies whose required initiator policy cannot be honored. */
            if (!strcasecmp(arg, "Strict")) return;
            any_site = !strcasecmp(arg, "None");
        } else if (!strcasecmp(a, "Partitioned")) return;
    }
    if ((secure && !o->secure) || (any_site && !secure)) return;
    if (!strncasecmp(field, "__Secure-", 9) && !secure) return;
    if (!strncasecmp(field, "__Host-", 7) && (!secure || domain || !path || strcmp(path, "/"))) return;
    if (expires && !max_age) {
        unsigned date = http_seconds(o->date), expiry = http_seconds(expires);
        remove = !date || expiry <= date;
        if (!remove) seconds = expiry - date;
    }
    if (seconds > 86400u) seconds = 86400u;
    unsigned len = 1;
    if (path) len = strlen(path);
    else {
        path = o->path;
        for (unsigned i = 1; path[i] && path[i] != '?'; i++)
            if (path[i] == '/') len = i;
    }
    if (len >= sizeof cookies[0].path) return;
    struct Cookie *slot = NULL;
    unsigned prefix = (unsigned)(equals + 1 - field);
    for (unsigned i = 0; i < COOKIE_COUNT; i++) {
        struct Cookie *c = cookies + i;
        if (!c->port) {
            if (!slot) slot = c;
        } else if (same_site(c, o) && !strncmp(c->pair, field, prefix) &&
                   strlen(c->path) == len && !memcmp(c->path, path, len)) {
            if (remove) { memset(c, 0, sizeof *c); return; }
            slot = c;
            break;
        }
    }
    if (remove) return;
    if (!slot) slot = cookies + (replacement++ % COOKIE_COUNT);
    strcpy(slot->host, o->host);
    strcpy(slot->pair, field);
    memcpy(slot->path, path, len);
    slot->path[len] = 0;
    slot->port = o->port;
    slot->created = now;
    slot->lifetime = 1000u * seconds;
    slot->secure = o->secure;
}

unsigned cookie_header(const struct cookie_origin *o, char *dst, unsigned cap)
{
    unsigned n = 0, count = 0;
    struct Cookie *order[COOKIE_COUNT];
    expire(platform_ticks_ms());
    for (unsigned i = 0; i < COOKIE_COUNT; i++) {
        struct Cookie *c = cookies + i;
        if (!same_site(c, o)) continue;
        unsigned len = strlen(c->path);
        if (strncmp(c->path, o->path, len)) continue;
        if (c->path[len - 1] != '/' && o->path[len] && o->path[len] != '/' && o->path[len] != '?') continue;
        unsigned j = count++;
        while (j && strlen(order[j - 1]->path) < len) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = c;
    }
    for (unsigned i = 0; i < count; ++i) {
        unsigned len = strlen(order[i]->pair);
        unsigned sep = n ? 2 : 8;
        if (sep + len + 2 > cap - n) continue;
        memcpy(dst + n, n ? "; " : "Cookie: ", sep);
        memcpy(dst + n + sep, order[i]->pair, len);
        n += sep + len;
    }
    if (n) { dst[n++] = '\r'; dst[n++] = '\n'; }
    return n;
}
