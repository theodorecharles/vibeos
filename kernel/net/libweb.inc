/* The Ladybird LibWeb HTML worker receives the active page, a snapshot
 * of its viewport and events, and numbered resources owned by that page.
 * A new navigation, tab switch or window close revokes its slot. No kernel
 * address, socket, disk access or framebuffer is shared with the worker. */
static struct browser_tab *libweb_owner;
static u8 libweb_bytes[WEB_DATA_MAX];
static u8 libweb_headings[(WEB_DATA_MAX + 7) / 8];
static unsigned libweb_size;
static int libweb_overflow;
static int form_focused(void);
static void form_blur(void);

static long long libweb_read(unsigned op, const char *path, u8 *dst, unsigned cap, unsigned offset)
{
    if (!libweb_owner || libweb_owner != tab) return -VIBE_EACCES;
    const u8 *src;
    unsigned size, dims[2];
    if (str_eq_ci(path, "/dev/page")) {
        src = libweb_owner->response.body;
        size = libweb_owner->response.size;
    } else if (str_eq_ci(path, "/dev/base")) {
        src = (u8 *)libweb_owner->url;
        size = k_strlen(libweb_owner->url);
    } else if (rich_available && str_eq_ci(path, "/dev/view")) {
        src = (const u8 *)rich_view;
        size = rich_words * sizeof rich_view[0];
    } else if (rich_available && k_strlen(path) == 11 && !__builtin_memcmp(path, "/dev/res/", 9) &&
               path[9] >= '0' && path[9] <= '9' && path[10] >= '0' && path[10] <= '9') {
        unsigned id = (path[9] - '0') * 10 + path[10] - '0';
        src = resources_text(id, &size);
        if (!src) {
            const struct picture *p = resources_image(id);
            if (!p) return -VIBE_ENOENT;
            /* The worker lays out the image but never sees its pixels. */
            dims[0] = p->w;
            dims[1] = p->h;
            src = (const u8 *)dims;
            size = sizeof dims;
        }
    } else return -VIBE_EACCES;
    if (op == VIBE_FILE_SIZE) return size;
    if (op == VIBE_READ_FILE && cap < size) return -VIBE_ENOSPC;
    if (offset >= size || !cap) return 0;
    if (cap > size - offset) cap = size - offset;
    k_memcpy(dst, src + offset, cap);
    return cap;
}

static void libweb_putc(char c)
{
    if (!libweb_owner || libweb_owner != tab) return;
    u8 *pending = rich_available ? RICH_PENDING : libweb_bytes;
    unsigned limit = rich_available ? RICH_FRAME_BYTES : sizeof libweb_bytes;
    if (libweb_size < limit) pending[libweb_size++] = (u8)c;
    else libweb_overflow = 1;
}

static const struct X64Services libweb_services = {
    libweb_putc, platform_ticks_ms, libweb_read, NULL, NULL, NULL
};

/* Validate the length-delimited child output as untrusted data. SOH, STX
 * and ETX delimit a link's destination and visible text. EOT and ENQ wrap
 * headings. Strip all markers so text selection and links use byte offsets
 * in the displayed document, including links nested inside headings. */
static int libweb_unpack(void)
{
    int link = 0, heading = 0;
    unsigned first = 0, length = 0;
    document.size = document.count = document.forms = 0;
    for (unsigned i = 0; i < libweb_size; ++i) {
        u8 c = libweb_bytes[i];
        if (c == 1) {
            if (link) return 0;
            first = i + 1;
            link = 1;
        } else if (c == 2) {
            if (link != 1) return 0;
            length = i - first;
            link = 2;
            if (length && length < WEB_URL_MAX && document.count < WEB_LINKS) {
                struct reader_link *l = &document.links[document.count];
                l->start = document.size;
                k_memcpy(l->target, libweb_bytes + first, length);
                l->target[length] = 0;
            }
        } else if (c == 3) {
            if (link != 2) return 0;
            link = 0;
            if (length && length < WEB_URL_MAX && document.count < WEB_LINKS) {
                struct reader_link *l = &document.links[document.count];
                if (l->start < document.size) {
                    l->end = document.size;
                    document.count++;
                }
            }
        } else if (link == 1) {
            if (c < 32 || c == 127) return 0;
        } else if (c == 4 || c == 5) {
            if (heading == (c == 4)) return 0;
            heading = c == 4;
            /* Spend the opening marker byte on a heading's top margin.
             * The decoded stream is still bounded by the input length. */
            if (heading && !link && document.size > 1 &&
                document.text[document.size-1] == '\n' && document.text[document.size-2] != '\n')
                document.text[document.size++] = '\n';
        } else {
            if (c < 32 && c != '\n' && c != '\t') return 0;
            if (heading) libweb_headings[document.size >> 3] |= 1u << (document.size & 7);
            document.text[document.size++] = c == '\t' ? ' ' : (char)c;
        }
    }
    document.text[document.size] = 0;
    return !link && !heading;
}

static int libweb_accept_frame(void)
{
    if (rich_available && libweb_size >= 4 && !__builtin_memcmp(RICH_PENDING, "VBL1", 4)) {
        /* Paint commands retain payload pointers for as long as this frame
         * is visible. A subsequent worker writes only to RICH_PENDING. */
        k_memcpy(RICH_STABLE, RICH_PENDING, libweb_size);
        if (!rich_decode(RICH_STABLE, libweb_size)) return 0;
        paint_active = 1;
        return 1;
    }
    /* Older workers can still return the compact reader representation. */
    if (libweb_size > sizeof libweb_bytes) return 0;
    if (rich_available) k_memcpy(libweb_bytes, RICH_PENDING, libweb_size);
    k_memset(libweb_headings, 0, sizeof libweb_headings);
    paint_active = paint_count = 0;
    form_clear();
    return libweb_unpack();
}

static void libweb_finish(int success)
{
    struct browser_tab *owner = libweb_owner;
    libweb_owner = NULL;
    if (!owner || owner != tab) return;
    browser_cols = 0;
    if (!success || libweb_overflow || !libweb_accept_frame()) {
        rich_reset();
        focused_link = edit_form = page_cursor = page_anchor = -1;
        document.size = document.count = document.forms = 0;
        document.text[0] = 0;
        tab->title[0] = 0;
        str_copy(tab->notice, "HTML worker stopped. Choose Reader for the classic view.", sizeof tab->notice);
        return;
    }
    if (focused_link >= document.count) focused_link = -1;
    if (edit_form >= document.forms) edit_form = -1;
    if (rich_focus >= (int)paint_count) rich_focus = -1;
    if (form_focused() < 0) form_blur();
    if (page_cursor > (int)document.size || page_anchor > (int)document.size)
        page_cursor = page_anchor = -1;
    serial_puts("LibWeb HTML: ");
    serial_put_u32(document.size); serial_puts(" bytes, ");
    serial_put_u32(document.count); serial_puts(" links\n");
}

static void libweb_cancel(void)
{
    if (!libweb_owner) return;
    libweb_owner = NULL;
    native_end(&processes[native_web_slot], "cancelled", -1, 1);
}

static void libweb_start(void)
{
    if (libweb_owner) return;
    const char *const args[] = {"lady", "/dev/page"};
    tab->notice[0] = 0;
    libweb_size = libweb_overflow = 0;
    rich_scheduled = 0;
    rich_view[0] = rich_width = rich_viewport();
    rich_view[1] = rich_zoom = text_zoom;
    rich_words = 2;
    for (unsigned i = 0; i < (unsigned)tab->click_count && i < 64; i++)
        rich_view[rich_words++] = tab->clicks[i];
    const char *error = native_start(2, args, &libweb_services, libweb_finish);
    if (error) str_copy(tab->notice, error, sizeof tab->notice);
    else libweb_owner = tab;
}

static int libweb_page(void)
{
    return libweb_installed && tab->response.state == WEB_DONE && tab->response.is_html;
}
