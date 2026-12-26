#include "document.h"
#include "runtime.h"

struct reader_document document;

static void emit(char c)
{
    if (document.size < sizeof(document.text) - 1) document.text[document.size++] = c;
}
static void newline(void)
{
    if (document.size && document.text[document.size - 1] == ' ') document.size--;
    if (document.size && document.text[document.size - 1] != '\n') emit('\n');
}
static int named(const char *begin, const char *end, const char *name)
{
    return end - begin == (int)strlen(name) && !strncasecmp(begin, name, end - begin);
}

#ifdef LADYBIRD_ENTITIES
extern unsigned ladybird_match_entity(const char *, unsigned, unsigned, unsigned [2]);
void vibe_ladybird_bounds_fault(void) { __builtin_trap(); }

/* Keep both UTF-8 scalars for submitted values. The desktop's bitmap font
   still has ASCII glyphs only, so fold punctuation for display. */
static unsigned entity_scalar(char *out, unsigned cp, int attribute)
{
    if (cp < 128) { *out = (char)cp; return 1; }
    if (!attribute) {
        switch (cp) {
        case 0xa0: *out = ' '; break;
        case 0x2013: case 0x2014: case 0x2212: *out = '-'; break;
        case 0x2018: case 0x2019: *out = '\''; break;
        case 0x201c: case 0x201d: *out = '"'; break;
        default: *out = '?'; break;
        }
        return 1;
    }
    unsigned n = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
    for (unsigned i = n - 1; i; i--) {
        out[i] = (char)(0x80 | (cp & 63));
        cp >>= 6;
    }
    out[0] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | cp);
    return n;
}
#endif

/* A named reference expands to at most two Unicode scalars. */
static unsigned entity(const char *s, const char *end, int attribute, char out[9])
{
    out[1] = 0;
    if (end - s >= 5 && !memcmp(s, "&#39;", 5)) { *out = '\''; return 5; }
#ifdef LADYBIRD_ENTITIES
    unsigned cp[2];
    unsigned n = ladybird_match_entity(s + 1, end - s - 1, attribute, cp);
    if (!n) return 0;
    unsigned written = entity_scalar(out, cp[0], attribute);
    if (cp[1]) written += entity_scalar(out + written, cp[1], attribute);
    out[written] = 0;
    return n + 1;
#else
    (void)attribute;
    static const struct { const char *code; char value; } map[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''},
        {"&nbsp;", ' '}, {"&ndash;", '-'}, {"&mdash;", '-'}
    };
    for (unsigned i = 0; i < sizeof(map)/sizeof(map[0]); i++) {
        unsigned n = strlen(map[i].code);
        if (n <= (unsigned)(end - s) && !memcmp(s, map[i].code, n)) {
            *out = map[i].value;
            return n;
        }
    }
    return 0;
#endif
}

static int attr(const char *s, const char *end, const char *key, char *out, unsigned capacity)
{
    while (s < end) {
        while (s < end && isspace(*s)) s++;
        const char *begin = s;
        while (s < end && !isspace(*s) && *s != '=') s++;
        const char *name_end = s;
        while (s < end && isspace(*s)) s++;
        if (s == end || *s != '=') continue;
        s++;
        while (s < end && isspace(*s)) s++;
        char quote = s < end && (*s == '\'' || *s == '"') ? *s++ : 0;
        const char *value = s;
        while (s < end && (quote ? *s != quote : !isspace(*s))) s++;
        if (named(begin, name_end, key)) {
            if ((unsigned)(s - value) >= capacity) return -1;
            unsigned n = 0;
            while (value < s) {
                char decoded[9];
                unsigned step = *value == '&' ? entity(value, s, 1, decoded) : 0;
                unsigned length = step ? strlen(decoded) : 1;
                if (n + length >= capacity) { out[n] = 0; return -1; }
                memcpy(out + n, step ? decoded : value, length);
                n += length;
                value += step ? step : 1;
            }
            out[n] = 0;
            return 1;
        }
        if (quote && s < end) s++;
    }
    return 0;
}
static int encoded(char *out, unsigned capacity, const char *value)
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned pos = strlen(out);
    while (*value) {
        unsigned char c = (unsigned char)*value++;
        int plain = isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == ' ';
        if (pos + (plain ? 1 : 3) >= capacity) { out[pos] = 0; return 0; }
        if (plain) out[pos++] = c == ' ' ? '+' : (char)c;
        else { out[pos++] = '%'; out[pos++] = hex[c >> 4]; out[pos++] = hex[c & 15]; }
    }
    out[pos] = 0;
    return 1;
}
static int query_pair(char *out, unsigned capacity, const char *name, const char *value)
{
    unsigned n = strlen(out);
    if (n + 2 >= capacity) return 0;
    if (n) { out[n++] = '&'; out[n] = 0; }
    if (!encoded(out, capacity, name)) return 0;
    n = strlen(out);
    if (n + 1 >= capacity) return 0;
    out[n++] = '=';
    out[n] = 0;
    return encoded(out, capacity, value);
}
int reader_search_url(const char *query, char out[WEB_URL_MAX])
{
    strcpy(out, "https://lite.duckduckgo.com/lite/?q=");
    return encoded(out, WEB_URL_MAX, query);
}
int reader_address(const char *input, char out[WEB_URL_MAX])
{
    if (strlen(input) >= WEB_URL_MAX || !input[0]) return 0;
    if (strstr(input, "://")) { strcpy(out, input); return 1; }
    if (!strchr(input, ' ') && (strchr(input, '.') || !strncmp(input, "localhost", 9))) {
        const char *prefix = strchr(input, ':') || !strncmp(input, "localhost", 9) ? "http://" : "https://";
        if (strlen(prefix) + strlen(input) >= WEB_URL_MAX) return 0;
        strcpy(out, prefix);
        strcat(out, input);
        return 1;
    }
    return reader_search_url(input, out);
}
int reader_form_url(const char *base, const struct reader_form *form, const char *value, char out[WEB_URL_MAX])
{
    if (!form->supported || !form->has_text) return 0;
    if (form->action[0]) {
        if (!reader_resolve(base, form->action, out)) return 0;
    } else strcpy(out, base);
    char *tail = out;
    while (*tail && *tail != '?' && *tail != '#') tail++;
    if ((unsigned)(tail - out) + strlen(form->hidden) + 2 >= WEB_URL_MAX) return 0;
    *tail++ = '?';
    strcpy(tail, form->hidden);
    return query_pair(tail, WEB_URL_MAX - (unsigned)(tail - out), form->name, value);
}

void reader_parse(const unsigned char *source, unsigned size, int html)
{
    document.forms = document.count = document.size = 0;
    struct reader_form *form = NULL;
    const char *p = (const char *)source, *end = p + size;
    int link = -1, pre = 0;
    const char *hidden = NULL;
    while (p < end) {
        if (html && *p == '<') {
            if (end - p >= 4 && !memcmp(p, "<!--", 4)) {
                p += 4;
                while (end - p >= 3 && memcmp(p, "-->", 3)) p++;
                p = end - p >= 3 ? p + 3 : end;
                continue;
            }
            const char *tag = p + 1;
            int closing = tag < end && *tag == '/';
            if (closing) tag++;
            const char *name_end = tag;
            while (name_end < end && isalnum(*name_end)) name_end++;
            const char *q = name_end;
            char quote = 0;
            while (q < end && (quote || *q != '>')) {
                if (quote && *q == quote) quote = 0;
                else if (!quote && (*q == '\'' || *q == '"')) quote = *q;
                q++;
            }
            if (q == end) break;
            p = q + 1;
            if (hidden) {
                if (closing && named(tag, name_end, hidden)) hidden = NULL;
                continue;
            }
            if (!closing && named(tag, name_end, "head")) hidden = "head";
            else if (!closing && named(tag, name_end, "script")) hidden = "script";
            else if (!closing && named(tag, name_end, "style")) hidden = "style";
            else if (named(tag, name_end, "form")) {
                if (!closing && document.forms < WEB_FORMS) {
                    form = &document.form[document.forms++];
                    memset(form, 0, sizeof(*form));
                    char method[16] = "get";
                    form->supported = attr(name_end, q, "method", method, sizeof(method)) >= 0 && !strcasecmp(method, "get") &&
                        attr(name_end, q, "action", form->action, sizeof(form->action)) >= 0;
                } else form = NULL;
            } else if (!closing && form && (named(tag, name_end, "select") || named(tag, name_end, "textarea"))) {
                form->supported = 0;
            } else if (!closing && form && named(tag, name_end, "input")) {
                char type[16] = "text", name[48] = "", value[128] = "";
                int valid = attr(name_end, q, "type", type, sizeof(type)) >= 0 &&
                    attr(name_end, q, "name", name, sizeof(name)) >= 0 &&
                    attr(name_end, q, "value", value, sizeof(value)) >= 0;
                if (!valid) form->supported = 0;
                else if (!strcasecmp(type, "text") || !strcasecmp(type, "search")) {
                    if (form->has_text || !name[0]) form->supported = 0;
                    form->has_text = 1;
                    strcpy(form->name, name);
                    strcpy(form->value, value);
                    newline();
                    form->start = document.size;
                    emit('[');
                    for (const char *v = name; *v; v++) emit(*v);
                    for (const char *v = ": edit field]"; *v; v++) emit(*v);
                    form->end = document.size;
                    newline();
                } else if (!strcasecmp(type, "hidden") && name[0]) {
                    if (!query_pair(form->hidden, sizeof(form->hidden), name, value)) form->supported = 0;
                } else if (strcasecmp(type, "submit") || name[0]) form->supported = 0;
            } else if (!closing && named(tag, name_end, "img")) {
                char alt[80] = "Image";
                attr(name_end, q, "alt", alt, sizeof(alt));
                newline();
                int image_link = -1;
                if (link < 0 && document.count < WEB_LINKS &&
                    attr(name_end, q, "src", document.links[document.count].target, WEB_URL_MAX) == 1) {
                    image_link = document.count++;
                    document.links[image_link].start = document.size;
                }
                emit('[');
                const char *label = *alt ? alt : "Image";
                while (*label) emit(*label++);
                emit(']');
                if (image_link >= 0) document.links[image_link].end = document.size;
                newline();
            } else if (named(tag, name_end, "a")) {
                if (link >= 0) document.links[link].end = document.size;
                link = -1;
                if (!closing && document.count < WEB_LINKS && attr(name_end, q, "href", document.links[document.count].target, WEB_URL_MAX) == 1) {
                    link = document.count++;
                    document.links[link].start = document.links[link].end = document.size;
                }
            } else if (named(tag, name_end, "br") || named(tag, name_end, "p") ||
                       named(tag, name_end, "div") || named(tag, name_end, "li") ||
                       named(tag, name_end, "tr") || named(tag, name_end, "pre") ||
                       (name_end - tag == 2 && (*tag == 'h' || *tag == 'H') && tag[1] >= '1' && tag[1] <= '6')) {
                newline();
                if (named(tag, name_end, "pre")) pre = !closing;
                if (!closing && named(tag, name_end, "li")) { emit('*'); emit(' '); }
            }
            continue;
        }
        char decoded[9];
        unsigned step = html && *p == '&' ? entity(p, end, 0, decoded) : 0;
        char c = step ? decoded[0] : *p;
        p += step ? step : 1;
        if (hidden || c == '\r') continue;
        if (html && !pre && isspace(c)) {
            if (document.size && document.text[document.size-1] != ' ' && document.text[document.size-1] != '\n') emit(' ');
        } else if (c == '\n' || (c >= 32 && c <= 126)) emit(c);
        else if (c == '\t') emit(' ');
        else if (((unsigned char)c & 0xc0) != 0x80) emit('?');
        if (step && decoded[1]) emit(decoded[1]);
    }
    if (link >= 0) document.links[link].end = document.size;
    document.text[document.size] = 0;
}

int reader_resolve(const char *base, const char *relative, char out[WEB_URL_MAX])
{
    unsigned prefix;
    const char *scheme = strstr(base, "://");
    if (!scheme || !*relative) return 0;
    const char *root = scheme + 3;
    while (*root && *root != '/' && *root != '?' && *root != '#') root++;
    const char *special = relative;
    while (*special && *special != ':' && *special != '/' && *special != '?' && *special != '#') special++;
    if (*special == ':') prefix = 0;
    else if (!strncmp(relative, "//", 2)) prefix = (unsigned)(scheme + 1 - base);
    else if (*relative == '/') prefix = (unsigned)(root - base);
    else {
        const char *tail = root;
        while (*tail && *tail != '?' && *tail != '#') tail++;
        if (*relative == '#') {
            while (*tail && *tail != '#') tail++;
        } else if (*relative != '?') {
            while (tail > root && tail[-1] != '/') tail--;
        }
        prefix = (unsigned)(tail - base);
        if (tail == root && root[0] != '/' && *relative != '?' && *relative != '#') {
            if (prefix + 1 + strlen(relative) >= WEB_URL_MAX) return 0;
            memcpy(out, base, prefix);
            out[prefix++] = '/';
            strcpy(out + prefix, relative);
            return 1;
        }
    }
    if (prefix + strlen(relative) >= WEB_URL_MAX) return 0;
    memcpy(out, base, prefix);
    strcpy(out + prefix, relative);
    return 1;
}
