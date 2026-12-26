/* One active browser view. Never alias these physical buffers into the
 * worker's page tables. The incoming frame is separate from the one being
 * painted, so a resize or event can relayout asynchronously. */
#define RICH_FRAME_BYTES (1024u * 1024)
#define RICH_PENDING ((u8 *)0x07900000u)
#define RICH_STABLE ((u8 *)0x07a00000u)
#define RICH_LIMIT 14000u
#define RICH_COORD 1000000
#define PAINT_RECORD_BYTES 40
struct paint_cmd {
    u8 kind, flags, font_px, radius;
    int x, y, w, h;
    u32 fg, bg;
    u16 link, id;
    u32 action, len;
    const u8 *payload;
    unsigned pos;
};
_Static_assert(__builtin_offsetof(struct paint_cmd, payload) == PAINT_RECORD_BYTES,
               "layout.rs record header mismatch");
_Static_assert(RICH_LIMIT * sizeof(struct paint_cmd) < 0x100000u,
               "display commands exceed their arena");
#define paint_commands ((struct paint_cmd *)0x07b00000u)
static unsigned paint_count;
static int paint_height, paint_active;
static int rich_available, rich_width, rich_zoom, rich_focus;
static u32 rich_view[66], rich_words;
static unsigned rich_deadline;
static int rich_scheduled;
static void form_clear(void);
static void form_refresh(void);
static int form_unpack(unsigned id, const u8 *src, unsigned len);
static int browser_remote(const char *url);
static void paint_layout(int width, int height);

static int rich_viewport(void)
{
    int index = window_for_app(APP_BROWSER);
    return index < 0 ? 800 : windows[index].w - 20;
}

static void rich_reset(void)
{
    rich_scheduled = rich_width = rich_zoom = paint_active = paint_count = 0;
    rich_focus = -1;
    form_clear();
    resources_cancel();
}

static void rich_schedule(unsigned wait_ms)
{
    rich_scheduled = 1;
    rich_deadline = platform_ticks_ms() + wait_ms;
}

/* URL payloads are not NUL terminated. Do not accept a hidden suffix,
 * line breaks, browser-local schemes or filesystem URLs from a page. */
static int rich_url(char *url, const u8 *bytes, unsigned size)
{
    if (!size || size >= WEB_URL_MAX) return 0;
    for (unsigned i = 0; i < size; i++) {
        if (bytes[i] <= 32 || bytes[i] == 127) return 0;
        url[i] = (char)bytes[i];
    }
    url[size] = 0;
    return browser_remote(url);
}

static int rich_decode(const u8 *bytes, unsigned size)
{
    unsigned offset = 8, ntitle, controls = 0, assets = 0;
    if (size < 8 || size > RICH_FRAME_BYTES || __builtin_memcmp(bytes, "VBL1", 4)) return 0;
    k_memcpy(&ntitle, bytes + 4, 4);
    if (ntitle >= sizeof(tab->title) || ntitle > size - offset) return 0;
    for (unsigned i = 0; i < ntitle; ++i)
        tab->title[i] = bytes[offset+i] < 32 ? ' ' : (char)bytes[offset+i];
    tab->title[ntitle] = 0;
    offset += ntitle;
    document.size = document.forms = document.count = paint_count = 0;
    form_refresh();
    while (size - offset >= PAINT_RECORD_BYTES) {
        struct paint_cmd c;
        k_memcpy(&c, bytes + offset, PAINT_RECORD_BYTES);
        offset += PAINT_RECORD_BYTES;
        if (c.len > size - offset || c.x < -RICH_COORD || c.x > RICH_COORD ||
            c.y < -RICH_COORD || c.y > RICH_COORD || c.h < 0 || c.h > RICH_COORD ||
            c.w < 0 || c.w > RICH_COORD || c.action > RICH_COORD ||
            c.fg > 0x1000000 || c.bg > 0x1000000) return 0;
        c.payload = bytes + offset;
        c.pos = document.size;
        offset += c.len;
        if (c.kind == 6) {
            if (offset != size || c.len) return 0;
            paint_height = c.h;
            document.text[document.size] = 0;
            serial_puts("Rich page: "); serial_put_u32(rich_width);
            serial_puts(" px, "); serial_put_u32(paint_count);
            serial_puts(" commands, "); serial_put_u32(paint_height);
            serial_puts(" px, "); serial_put_u32(assets);
            serial_puts(" resources, "); serial_put_u32(controls); serial_puts(" controls\n");
            return 1;
        }
        if (c.kind == 7) {
            char url[WEB_URL_MAX];
            if (++assets > RESOURCE_COUNT || c.id >= RESOURCE_COUNT ||
                !rich_url(url, c.payload, c.len)) return 0;
            resources_add(c.id, c.flags, url);
            continue;
        }
        if (c.kind == 5) {
            if (document.count >= WEB_LINKS || c.link != document.count + 1) return 0;
            struct reader_link *link = &document.links[document.count++];
            if (!rich_url(link->target, c.payload, c.len)) return 0;
            link->start = link->end = document.size;
            continue;
        }
        if (paint_count >= RICH_LIMIT || c.link > document.count) return 0;
        if (c.kind == 1) {
            if (c.len || c.id > 8) return 0;
        } else if (c.kind == 2) {
            if (c.font_px < 8 || c.font_px > 64 || !c.len) return 0;
            if (document.size && (c.flags & 48) && document.size < WEB_DATA_MAX)
                document.text[document.size++] = c.flags & 32 ? '\n' : ' ';
            if (c.len > WEB_DATA_MAX - document.size) return 0;
            c.pos = document.size;
            for (unsigned i = 0; i < c.len; ++i) {
                if (c.payload[i] < 32) return 0;
                document.text[document.size++] = (char)c.payload[i];
            }
        } else if (c.kind == 3) {
            if (c.id >= RESOURCE_COUNT || c.len > WEB_DATA_MAX) return 0;
        } else if (c.kind == 4) {
            if (c.id >= 64 || ++controls > 64 || !form_unpack(c.id, c.payload, c.len)) return 0;
        } else return 0;
        if (c.link) {
            struct reader_link *link = &document.links[c.link - 1];
            if (link->start == link->end) link->start = c.pos;
            link->end = document.size;
        }
        paint_commands[paint_count++] = c;
    }
    return 0;
}
