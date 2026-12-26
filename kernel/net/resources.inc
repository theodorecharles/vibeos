/* The browser multiplexes page and resource requests on one HTTP client.
 * Only the active document can name resources. IDs are stable across its
 * two layout passes and are discarded on navigation or a tab change. */
#define RESOURCE_COUNT 32
#define RESOURCE_BASE  (X64_END + X64_SLOT_STRIDE)
#define RESOURCE_SINGLE_BASE  (X64_ARENA + X64_SLOT_STRIDE)
#define RESOURCE_BYTES (16u * 1024 * 1024)
_Static_assert(RESOURCE_SINGLE_BASE >= X64_END + NATIVE_MAX_IMAGE,
               "resource storage overlaps the ELF staging area");
#define RESOURCE_TIMEOUT_MS 8000u
#define RESOURCE_BATCH_MS 20000u

enum resource_kind { RESOURCE_CSS = 1, RESOURCE_JS, RESOURCE_IMAGE };
enum resource_state { RESOURCE_EMPTY, RESOURCE_QUEUED, RESOURCE_READY, RESOURCE_FAILED };
struct page_resource {
    enum resource_state state;
    unsigned kind, size;
    char url[WEB_URL_MAX];
    u8 *data;
    struct picture image;
};
static struct {
    struct browser_tab *owner;
    struct page_resource items[RESOURCE_COUNT], *active;
    unsigned next, end, loaded, failed, redirects, started, batch;
    char request[WEB_URL_MAX];
} resources;

/* Check the exact scheme, DNS host and effective port independently of
 * the worker. In particular a prefix of a DNS name is not an origin. */
struct resource_origin {
    const char *host;
    unsigned length, port;
    int secure;
};
static int resource_parse_origin(const char *url, struct resource_origin *o)
{
    const char *scheme = "HTTP";
    while (*scheme) if (upper_char(*url++) != *scheme++) return 0;
    o->secure = upper_char(*url) == 'S';
    if (o->secure) url++;
    if (*url++ != ':' || *url++ != '/' || *url++ != '/') return 0;
    o->host = url;
    while (*url && *url != '/' && *url != '?' && *url != '#' && *url != ':') {
        char c = upper_char(*url++);
        if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '-' && c != '.') return 0;
    }
    o->length = url - o->host;
    o->port = o->secure ? 443 : 80;
    if (*url == ':') {
        unsigned port = 0;
        ++url;
        while (*url >= '0' && *url <= '9') {
            port = 10 * port + *url++ - '0';
            if (port > 65535) return 0;
        }
        if (!port || (*url && *url != '/' && *url != '?' && *url != '#')) return 0;
        o->port = port;
    }
    return o->length != 0;
}
static int resource_same_origin(const char *source, const char *url)
{
    struct resource_origin a, b;
    if (!source || !url || k_strlen(url) >= WEB_URL_MAX ||
        !resource_parse_origin(source, &a) || !resource_parse_origin(url, &b) ||
        a.secure != b.secure || a.port != b.port || a.length != b.length) return 0;
    for (unsigned i = 0; i < a.length; ++i)
        if (upper_char(a.host[i]) != upper_char(b.host[i])) return 0;
    for (const u8 *p = (const u8 *)url; *p; ++p)
        if (*p <= 32 || *p >= 127 || *p == '\\') return 0;
    return 1;
}
static int resource_allowed(const char *url)
{
    return resources.owner && resources.owner == tab && resource_same_origin(tab->url, url);
}

static int resources_busy(void) { return resources.active != NULL; }

static void resources_cancel(void)
{
    if (resources_busy() && !transfer_tab) web_stop();
    /* Drop all references to the previous page before reusing its arena.
     * No caller can read outside an individual committed data range. */
    k_memset(&resources, 0, sizeof resources);
}

static void resources_begin(void)
{
    resources_cancel();
    /* On 256 MiB guests the second address space is unavailable. Its
     * otherwise unused prefix, immediately beyond ELF staging, can still
     * back the page cache. On larger guests use RAM beyond both slots. */
    unsigned base = native_web_slot ? RESOURCE_BASE : RESOURCE_SINGLE_BASE;
    if (!memory_usable(base, base + RESOURCE_BYTES)) return;
    resources.owner = tab;
    resources.next = base;
    resources.end = base + RESOURCE_BYTES;
}

/* The worker de-duplicates identical URLs. Never replace an existing ID,
 * including one that already failed, on a subsequent layout pass. */
static int resources_add(unsigned id, unsigned kind, const char *url)
{
    if (id >= RESOURCE_COUNT || kind < RESOURCE_CSS || kind > RESOURCE_IMAGE ||
        !resource_allowed(url)) return 0;
    struct page_resource *r = &resources.items[id];
    if (r->state != RESOURCE_EMPTY)
        return r->kind == kind && !__builtin_memcmp(r->url, url, k_strlen(url) + 1);
    r->kind = kind;
    str_copy(r->url, url, sizeof r->url);
    r->state = RESOURCE_QUEUED;
    return 1;
}

static const u8 *resources_text(unsigned id, unsigned *size)
{
    *size = 0;
    if (id >= RESOURCE_COUNT || resources.owner != tab) return NULL;
    const struct page_resource *r = &resources.items[id];
    if (r->state != RESOURCE_READY || r->kind == RESOURCE_IMAGE) return NULL;
    *size = r->size;
    return r->data;
}
static const struct picture *resources_image(unsigned id)
{
    if (id >= RESOURCE_COUNT || resources.owner != tab) return NULL;
    const struct page_resource *r = &resources.items[id];
    return r->state == RESOURCE_READY && r->kind == RESOURCE_IMAGE ? &r->image : NULL;
}

static u8 *resources_alloc(unsigned bytes)
{
    if (bytes > resources.end - resources.next) return NULL;
    u8 *data = (u8 *)(__UINTPTR_TYPE__)resources.next;
    resources.next += (bytes + 3u) & ~3u;
    return data;
}

static int resource_commit(struct page_resource *r)
{
    if (web.http_code / 100 != 2 || web.http_code == 206 || web.size > WEB_DATA_MAX) return 0;
    if (r->kind == RESOURCE_IMAGE) {
        /* Only borrow a Wuffs decode surface during the copy. Files may
         * independently own the other surface for the whole operation. */
        struct picture tmp = {0};
        if (!web.is_image || picture_decode(web.body, web.size, &tmp)) return 0;
        unsigned bytes = (unsigned)tmp.w * tmp.h * sizeof(u32);
        u8 *pixels = resources_alloc(bytes);
        if (pixels) {
            k_memcpy(pixels, tmp.pixels, bytes);
            r->image = (struct picture){(u32 *)pixels, tmp.w, tmp.h};
        }
        picture_release(&tmp);
        if (!pixels) return 0;
        serial_puts("LibWeb resource: image ");
        serial_put_u32(r->image.w); serial_puts("x"); serial_put_u32(r->image.h); serial_puts("\n");
    } else {
        if (r->kind == RESOURCE_CSS ? !web.is_css : !web.is_script) return 0;
        r->data = resources_alloc(web.size + 1);
        if (!r->data) return 0;
        k_memcpy(r->data, web.body, web.size);
        r->data[web.size] = 0;
        r->size = web.size;
        serial_puts(r->kind == RESOURCE_CSS ? "LibWeb resource: CSS " : "LibWeb resource: JS ");
        serial_put_u32(r->size); serial_puts(" bytes\n");
    }
    return 1;
}

/* Start one transfer or advance an active one without blocking the desktop.
 * Return 1 once per completed batch to trigger the layout pass that uses it. */
static int resources_tick(void)
{
    if (!resources.owner) return 0;
    if (resources.owner != tab) { resources_cancel(); return 0; }
    if (transfer_tab) return 0;
    unsigned now = platform_ticks_ms();
    struct page_resource *r = resources.active;
    if (r) {
        if (now - resources.started >= RESOURCE_TIMEOUT_MS || now - resources.batch >= RESOURCE_BATCH_MS) {
            web_stop();
        } else if (web.state == WEB_DONE) {
            if (web.http_code / 100 == 3 && web.location[0] && resources.redirects++ < 4) {
                char next[WEB_URL_MAX];
                if (reader_resolve(resources.request, web.location, next) && resource_allowed(next)) {
                    str_copy(resources.request, next, sizeof resources.request);
                    web_start(resources.request);
                    return 0;
                }
            }
            if (resource_commit(r)) r->state = RESOURCE_READY;
        } else if (web.state != WEB_ERROR && web.state != WEB_IDLE) return 0;
        if (r->state == RESOURCE_READY) resources.loaded++;
        else { r->state = RESOURCE_FAILED; resources.failed++; }
        resources.active = NULL;
    }
    for (unsigned i = 0; i < RESOURCE_COUNT; ++i) {
        struct page_resource *next = &resources.items[i];
        if (next->state != RESOURCE_QUEUED) continue;
        if (!resources.loaded && !resources.failed) resources.batch = now;
        if (now - resources.batch >= RESOURCE_BATCH_MS) {
            next->state = RESOURCE_FAILED;
            resources.failed++;
            continue;
        }
        /* Queued document navigations take priority between assets. */
        for (int j = 0; j < BROWSER_TABS; ++j) if (tabs[j].queued) return 0;
        resources.active = next;
        resources.started = now;
        resources.redirects = 0;
        str_copy(resources.request, next->url, sizeof resources.request);
        web_start(resources.request);
        return 0;
    }
    if (!resources.loaded && !resources.failed) return 0;
    serial_puts("LibWeb resources: "); serial_put_u32(resources.loaded);
    serial_puts(" loaded, "); serial_put_u32(resources.failed); serial_puts(" failed\n");
    int changed = resources.loaded != 0;
    resources.loaded = resources.failed = 0;
    return changed;
}
