/* The LibWeb task supplies controls in document order. Never trust its string
 * boundaries or node handles. Keep all live edits here, including passwords:
 * they are never added to document.text, the clipboard or parser input. */
#include "font.inc"

#define FORM_FIELDS 64
#define FORM_OPTIONS 128
enum WebFieldKind {
    WF_TEXT = 1, WF_PASSWORD, WF_CHECK, WF_RADIO, WF_HIDDEN, WF_SUBMIT,
    WF_RESET, WF_BUTTON, WF_AREA, WF_SELECT, WF_UNAVAILABLE
};
enum WebFieldFlag {
    WF_DISABLED = 1, WF_CHECKED = 2, WF_REQUIRED = 4, WF_READONLY = 8,
    WF_POST = 16, WF_UNSUPPORTED = 32, WF_INVISIBLE = 64
};
struct WebField {
    u32 owner;
    u16 limit;
    u8 kind, flags, checked, first, count, selected, initial_option, seen;
    char name[96], initial[512], value[512], label[112], action[WEB_URL_MAX];
};
static struct WebField web_fields[FORM_FIELDS];
static struct WebOption { char value[96], label[96]; } web_options[FORM_OPTIONS];
static unsigned web_option_count;
static int web_focus = -1, web_cursor, web_anchor;

static int form_editable(const struct WebField *f)
{
    return f->kind == WF_TEXT || f->kind == WF_PASSWORD || f->kind == WF_AREA;
}

static int form_enabled(const struct WebField *f)
{
    return f->seen && f->kind != WF_HIDDEN && f->kind != WF_UNAVAILABLE &&
           !(f->flags & (WF_DISABLED | WF_INVISIBLE));
}

static int form_focused(void)
{
    return web_focus >= 0 && form_enabled(&web_fields[web_focus]) ? web_focus : -1;
}

static void form_blur(void)
{
    web_focus = -1;
    web_cursor = web_anchor = 0;
}

static void form_clear(void)
{
    form_blur();
    k_memset(web_fields, 0, sizeof web_fields);
    k_memset(web_options, 0, sizeof web_options);
    web_option_count = 0;
}

/* Resource loads and viewport changes may cause another render of this same
 * page. Carry edits across only if this node's control identity still matches. */
static void form_refresh(void)
{
    for (int i = 0; i < FORM_FIELDS; ++i) web_fields[i].seen = 0;
    web_option_count = 0;
}

static int form_string(const u8 **src, const u8 *end, char *dst, unsigned cap)
{
    const u8 *p = *src;
    unsigned len = 0;
    while (p < end && *p && len + 1 < cap) dst[len++] = *p++;
    if (p == end || *p) return 0;
    dst[len] = 0;
    *src = p + 1;
    return 1;
}

static int form_equal(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* Field packet format in ports/ladybird/forms.rs: kind, flags, little-endian
 * u16 maximum, u32 form ID, four terminated strings. A select adds the option
 * count, default index and value/label pairs. IDs need never be dereferenced. */
static int form_unpack(unsigned id, const u8 *src, unsigned len)
{
    if (id >= FORM_FIELDS || web_fields[id].seen || !src || len < 12 || len > 8192 ||
        src[0] < WF_TEXT || src[0] > WF_UNAVAILABLE || src[1] > 127) return 0;
    struct WebField f = { .kind = src[0], .flags = src[1], .seen = 1 };
    f.limit = (unsigned)src[2] | (unsigned)src[3] << 8;
    f.owner = (u32)src[4] | (u32)src[5] << 8 | (u32)src[6] << 16 | (u32)src[7] << 24;
    const u8 *end = src + len;
    src += 8;
    if (f.limit >= sizeof f.value ||
        !form_string(&src, end, f.name, sizeof f.name) ||
        !form_string(&src, end, f.initial, sizeof f.initial) ||
        !form_string(&src, end, f.label, sizeof f.label) ||
        !form_string(&src, end, f.action, sizeof f.action)) return 0;
    if (f.kind == WF_SELECT) {
        if (end - src < 2 || src[0] > 24 || (src[0] ? src[1] >= src[0] : src[1] != 0)) return 0;
        f.count = *src++;
        f.selected = f.initial_option = *src++;
        if (!f.count) f.flags |= WF_DISABLED;
        int available = web_option_count + f.count <= FORM_OPTIONS;
        f.first = (u8)web_option_count;
        for (int i = 0; i < f.count; ++i) {
            struct WebOption unused;
            struct WebOption *opt = available ? &web_options[f.first + i] : &unused;
            if (!form_string(&src, end, opt->value, sizeof opt->value) ||
                !form_string(&src, end, opt->label, sizeof opt->label)) return 0;
        }
        if (!available) { f.flags |= WF_UNSUPPORTED; f.count = f.selected = f.initial_option = 0; }
    }
    if (src != end) return 0;
    web_option_count += f.count;
    struct WebField *old = &web_fields[id];
    int preserve = f.owner == old->owner && f.kind == old->kind && f.flags == old->flags &&
                   f.limit == old->limit && form_equal(f.name, old->name) &&
                   form_equal(f.initial, old->initial) && form_equal(f.action, old->action);
    f.checked = preserve ? old->checked : !!(f.flags & WF_CHECKED);
    if (preserve && old->selected < f.count) f.selected = old->selected;
    str_copy(f.value, preserve ? old->value : f.initial, sizeof f.value);
    if (!preserve && web_focus == (int)id) form_blur();
    if (f.kind == WF_RADIO && f.checked && *f.name)
        for (int i = 0; i < FORM_FIELDS; ++i) {
            struct WebField *r = &web_fields[i];
            if (r->seen && r->kind == WF_RADIO && r->owner == f.owner && form_equal(r->name, f.name))
                r->checked = 0;
        }
    *old = f;
    return 1;
}

static int form_focus(unsigned id)
{
    if (id >= FORM_FIELDS || !form_enabled(&web_fields[id])) return 0;
    web_focus = (int)id;
    web_cursor = k_strlen(web_fields[id].value);
    web_anchor = 0;
    focused_link = page_anchor = page_cursor = edit_form = -1;
    find_edit = tab->address_focus = 0;
    tab->notice[0] = 0;
    form_reveal(id);
    return 1;
}

static void form_notice(const char *text)
{
    str_copy(tab->notice, text, sizeof tab->notice);
}

/* HTML's application/x-www-form-urlencoded encoding operates on bytes.
 * Normalize newlines to CRLF, including textarea input and pasted text. */
static int form_escape(char *body, unsigned *n, const char *text)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *text; ++text) {
        u8 c = (u8)*text;
        if (c == '\r' || c == '\n') {
            if (*n + 6 > WEB_POST_MAX) return 0;
            k_memcpy(body + *n, "%0D%0A", 6);
            *n += 6;
            if (c == '\r' && text[1] == '\n') ++text;
        } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '*' || c == '-' || c == '.' || c == '_' || c == ' ') {
            if (*n >= WEB_POST_MAX) return 0;
            body[(*n)++] = c == ' ' ? '+' : c;
        } else {
            if (*n + 3 > WEB_POST_MAX) return 0;
            body[(*n)++] = '%';
            body[(*n)++] = hex[c >> 4];
            body[(*n)++] = hex[c & 15];
        }
    }
    return 1;
}

static int form_valid_action(const char *url)
{
    struct resource_origin origin;
    if (!resource_parse_origin(url, &origin)) return 0;
    for (const u8 *p = (const u8 *)url; *p; ++p)
        if (*p < 33 || *p >= 127 || *p == '\\') return 0;
    return origin.secure || !browser_scheme(tab->url, "https://");
}

static int form_radio_chosen(const struct WebField *f)
{
    for (int i = 0; i < FORM_FIELDS; ++i) {
        const struct WebField *g = &web_fields[i];
        if (form_enabled(g) && g->owner == f->owner && g->kind == WF_RADIO &&
            g->checked && form_equal(g->name, f->name)) return 1;
    }
    return 0;
}

static void form_submit(struct WebField *trigger)
{
    if (!trigger->owner) { form_notice("This control has no form."); return; }
    if (trigger->kind != WF_SUBMIT)
        for (int i = 0; i < FORM_FIELDS; ++i) {
            struct WebField *f = &web_fields[i];
            if (form_enabled(f) && f->owner == trigger->owner && f->kind == WF_SUBMIT) {
                trigger = f;
                break;
            }
        }
    int post = trigger->flags & WF_POST;
    if (!form_valid_action(trigger->action)) {
        form_notice("The form destination is invalid or would downgrade HTTPS.");
        return;
    }
    if (post && !resource_same_origin(tab->url, trigger->action)) {
        form_notice("Cross-origin POST is unavailable.");
        return;
    }
    char body[WEB_POST_MAX + 1], url[WEB_URL_MAX];
    unsigned n = 0;
    for (int i = 0; i < FORM_FIELDS; ++i) {
        struct WebField *f = &web_fields[i];
        if (!f->seen || f->owner != trigger->owner || (f->flags & WF_DISABLED) ||
            f->kind == WF_BUTTON || f->kind == WF_RESET ||
            (f->kind == WF_SUBMIT && f != trigger)) continue;
        if (f->flags & WF_UNSUPPORTED) {
            form_notice("This form has unsupported or oversized fields.");
            return;
        }
        const char *value = f->kind == WF_SELECT && f->count ?
            web_options[f->first + f->selected].value : f->value;
        int missing = f->kind == WF_CHECK ? !f->checked :
                      f->kind == WF_RADIO ? !form_radio_chosen(f) : !*value;
        if (missing && (f->flags & WF_REQUIRED) && !(f->flags & WF_READONLY) &&
            f->kind != WF_HIDDEN && f->kind != WF_SUBMIT) {
            form_focus(i);
            form_notice("Please complete this required field.");
            return;
        }
        if (!*f->name || ((f->kind == WF_RADIO || f->kind == WF_CHECK) && !f->checked)) continue;
        if (f->kind == WF_PASSWORD && *value && (!post || !browser_scheme(tab->url, "https://"))) {
            form_notice("Passwords require same-origin HTTPS POST.");
            return;
        }
        if (n >= WEB_POST_MAX) goto too_long;
        if (n) body[n++] = '&';
        if (!form_escape(body, &n, f->name) || n == WEB_POST_MAX) goto too_long;
        body[n++] = '=';
        if (!form_escape(body, &n, value)) goto too_long;
    }
    body[n] = 0;
    str_copy(url, trigger->action, sizeof url);
    for (int j = 0; url[j]; ++j) {
        if (url[j] == '#' || (!post && url[j] == '?')) { url[j] = 0; break; }
    }
    if (!post && n) {
        if ((unsigned)k_strlen(url) + n + 1 >= sizeof url) goto too_long;
        append_str(url, sizeof url, "?");
        append_str(url, sizeof url, body);
    }
    form_blur();
    if (post) browser_form_post(url, body);
    else browser_go(url);
    k_memset(body, 0, sizeof body);
    return;
too_long:
    form_notice("The encoded form exceeds the request limit.");
}

static void rich_action(unsigned action);

static void form_activate(struct WebField *f)
{
    if (f->kind == WF_CHECK) f->checked = !f->checked;
    else if (f->kind == WF_RADIO) {
        for (int i = 0; i < FORM_FIELDS; ++i) {
            struct WebField *g = &web_fields[i];
            if (g->seen && g->kind == WF_RADIO && g->owner == f->owner &&
                *f->name && form_equal(g->name, f->name)) g->checked = 0;
        }
        f->checked = 1;
    } else if (f->kind == WF_SELECT && f->count) {
        f->selected = (f->selected + 1) % f->count;
    } else if (f->kind == WF_BUTTON || (f->kind == WF_SUBMIT && !f->owner)) {
        /* Re-find the command in case a resource changed the layout while
         * this control had focus. Only explicit activation runs a handler. */
        unsigned id = f - web_fields;
        form_reveal(id);
        if ((unsigned)rich_focus < paint_count && paint_commands[rich_focus].id == id &&
            paint_commands[rich_focus].action) rich_action(paint_commands[rich_focus].action);
    } else if (f->kind == WF_SUBMIT) {
        form_submit(f);
    } else if (f->kind == WF_RESET && f->owner) {
        for (int i = 0; i < FORM_FIELDS; ++i) {
            struct WebField *g = &web_fields[i];
            if (!g->seen || g->owner != f->owner) continue;
            str_copy(g->value, g->initial, sizeof g->value);
            g->checked = !!(g->flags & WF_CHECKED);
            g->selected = g->initial_option;
        }
        form_notice("Form reset.");
    }
}

static int form_click(unsigned id)
{
    if (!form_focus(id)) return 0;
    if (!form_editable(&web_fields[id])) form_activate(&web_fields[id]);
    return 1;
}

static int form_previous(const char *s, int p)
{
    if (p) --p;
    while (p > 0 && ((u8)s[p] & 0xc0) == 0x80) --p;
    return p;
}

static int form_next(const char *s, int p, int n)
{
    if (p < n) ++p;
    while (p < n && ((u8)s[p] & 0xc0) == 0x80) ++p;
    return p;
}

static void form_replace(struct WebField *f, const char *insert)
{
    if (f->flags & WF_READONLY) return;
    int a = web_cursor, b = web_anchor;
    if (a > b) { int t = a; a = b; b = t; }
    int n = k_strlen(f->value);
    char changed[sizeof f->value];
    k_memcpy(changed, f->value, a);
    int pos = a;
    for (; *insert; ++insert) {
        unsigned c = (u8)*insert;
        if (c == '\r') continue;
        if (c == '\n' && f->kind != WF_AREA) c = ' ';
        if ((c < 32 && c != '\n') || c == 127) continue;
        if (pos + n - b >= f->limit) {
            form_notice("This field is full.");
            return;
        }
        changed[pos++] = c;
    }
    k_memcpy(changed + pos, f->value + b, n - b + 1);
    str_copy(f->value, changed, sizeof f->value);
    web_anchor = web_cursor = pos;
    tab->notice[0] = 0;
}

static int form_key(int key)
{
    if (key == 7) { /* Ctrl+G, go to the first visible text field. */
        for (int i = 0; i < FORM_FIELDS; ++i)
            if (form_editable(&web_fields[i]) && form_focus(i)) return 1;
        return 0;
    }
    int id = form_focused();
    if (id < 0) return 0;
    if (key == KEY_ESC) { form_blur(); rich_focus = -1; return 1; }
    if (tab->address_focus || key == 12 || key == 6 || find_edit) { form_blur(); return 0; }
    /* Browser handles Tab across controls and links. Leave history navigation
     * and clearing history alone even when editing a text value. */
    if (key == KEY_TAB || (keyboard_alt && (key == KEY_LEFT || key == KEY_RIGHT)) ||
        (keyboard_ctrl && keyboard_shift && key == KEY_DELETE)) return 0;
    struct WebField *f = &web_fields[id];
    if (!form_editable(f)) {
        /* Ctrl+A selects the page when the control has no editable text. */
        if (key == 1) { form_blur(); rich_focus = -1; return 0; }
        if (key == KEY_ENTER || key == ' ') { form_activate(f); return 1; }
        if (f->kind == WF_SELECT && f->count && (key == KEY_UP || key == KEY_DOWN)) {
            f->selected = (f->selected + f->count + (key == KEY_UP ? -1 : 1)) % f->count;
            return 1;
        }
        return 0;
    }
    int len = k_strlen(f->value);
    if (key == KEY_ENTER) {
        if (f->kind == WF_AREA && !keyboard_ctrl) form_replace(f, "\n");
        else form_submit(f);
    } else if (key == 1) {
        web_anchor = 0; web_cursor = len;
    } else if (key == 3 || key == 24) {
        if (web_cursor != web_anchor && f->kind != WF_PASSWORD) {
            int i = web_cursor < web_anchor ? web_cursor : web_anchor;
            clipboard_set(f->value + i, web_cursor + web_anchor - 2 * i);
            if (key == 24) form_replace(f, "");
        }
    } else if (key == 22) {
        form_replace(f, desktop_clipboard);
    } else if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_HOME || key == KEY_END) {
        if (key == KEY_HOME) web_cursor = 0;
        else if (key == KEY_END) web_cursor = len;
        else if (web_cursor != web_anchor && !keyboard_shift) {
            if ((web_cursor < web_anchor) == (key == KEY_RIGHT)) web_cursor = web_anchor;
        } else if (key == KEY_LEFT) web_cursor = form_previous(f->value, web_cursor);
        else web_cursor = form_next(f->value, web_cursor, len);
        if (!keyboard_shift) web_anchor = web_cursor;
    } else if (key == KEY_BACKSPACE || key == KEY_DELETE) {
        if (web_cursor == web_anchor)
            web_anchor = key == KEY_BACKSPACE ? form_previous(f->value, web_cursor) :
                                                form_next(f->value, web_cursor, len);
        form_replace(f, "");
    } else if (key >= 32 && key <= 126) {
        char letter[2] = { (char)key, 0 };
        form_replace(f, letter);
    } else return 0;
    return 1;
}

static void paint_box(int x, int y, int w, int h, int radius, int border, u32 fg, u32 bg);

/* Position scalars twice to keep the cursor in view without allocating a
 * per-control glyph buffer. Coordinates stay inside the renderer's clip. */
static void form_draw(unsigned id, int x, int y, int w, int h,
                      u32 color, u32 background, int rounding, int font_px)
{
    if (id >= FORM_FIELDS || w <= 2 || h <= 2) return;
    const struct WebField *f = &web_fields[id];
    if (!f->seen || f->kind == WF_HIDDEN) return;
    int focus = form_focused() == (int)id;
    int active = form_enabled(f);
    int button = f->kind == WF_SUBMIT || f->kind == WF_RESET || f->kind == WF_BUTTON;
    int toggle = f->kind == WF_CHECK || f->kind == WF_RADIO;
    int filled = (toggle && f->checked) || f->kind == WF_SUBMIT;
    u32 border = focus ? 0x0962cd : filled ? 0x124f9c : 0xa3b4c6;
    u32 bg = !active ? 0xeaeef2 : filled ? 0x1766bd : button ? 0xeaf2fa : 0xffffff;
    u32 ink = !active ? 0x6f7e8c : filled ? 0xffffff : 0x173145;
    if (active && !toggle && background < 0x1000000) {
        if (!focus) border = background;
        bg = background;
        ink = color;
    }
    int radius = f->kind == WF_RADIO ? 36 : toggle ? 3 : rounding ? rounding : 5;
    int edge = focus ? 2 : 1;
    paint_box(x, y, w, h, radius, edge, border, bg);
    if (toggle) {
        if (!f->checked) return;
        int side = w < h ? w : h;
        if (side > 64) side = 64;
        if (f->kind == WF_RADIO) paint_box(x + w/2 - side/4, y + h/2 - side/4, side/2, side/2, 32, 0, ink, ink);
        else {
            int u = x + w/2 - side/3, v = y + h/2;
            for (int i = 0; i < side * 2 / 3; ++i)
                fill_rect(u + i, v + (i < side/5 ? i : 2*(side/5) - i) - 1, 2, 2, ink);
        }
        return;
    }
    if (w < 14 || h < 10) return;
    int area = f->kind == WF_AREA;
    int editing = focus && form_editable(f);
    const char *text = f->value;
    if (button || f->kind == WF_UNAVAILABLE) text = f->label;
    if (f->kind == WF_SELECT && f->count) text = web_options[f->first + f->selected].label;
    if (form_editable(f) && !*text && !focus) { text = f->label; ink = 0x718397; }
    int masked = f->kind == WF_PASSWORD && text == f->value;
    int size = font_px;
    if (size > h - 6) size = h - 6;
    if (size < 8) size = 8;
    if (size > 38) size = 38;
    int line = (size * 4 + 2) / 3;
    int flags = button ? 1 : 0;
    int width = w - 14;
    if (f->kind == WF_SELECT && width > 20) {
        width -= 15;
        for (int i = 0; i < 4; ++i) fill_rect(x + w - 16 + i, y + h/2 - 2 + i, 8 - i*2, 1, ink);
    }
    int len = k_strlen(text);
    int start_x = x + 7, start_y = area ? y + 4 : y + (h - size) / 2;
    int cursor_x = 0, cursor_y = 0;
    for (int pass = 0; pass < 2; ++pass) {
        int sx = 0, sy = 0;
        for (int p = 0; p <= len; ) {
            unsigned used = 0;
            unsigned cp = web_codepoint(text + p, len - p, &used);
            if (masked) cp = '*';
            int adv = p == len ? 0 : web_advance(cp, size, flags);
            int newline = area && cp == '\n';
            if (area && !newline && sx && sx + adv > width) { sy += line; sx = 0; }
            if (editing && p == web_cursor) {
                cursor_x = sx; cursor_y = sy;
                if (pass) fill_rect(start_x + sx, start_y + sy, 1, size, 0x1766bd);
            }
            if (p == len) break;
            if (newline) { sy += line; sx = 0; p += used; continue; }
            if (pass && start_x + sx >= x + 3 && start_x + sx + adv <= x + w - 3 &&
                start_y + sy >= y + 2 && start_y + sy + size <= y + h - 2) {
                if (editing && ((web_anchor <= p && p < web_cursor) || (web_cursor <= p && p < web_anchor)))
                    fill_rect(start_x + sx, start_y + sy, adv, size, 0xc1e2ff);
                web_glyph(start_x + sx, start_y + sy, cp, size, flags, ink);
            }
            p += used;
            sx += adv;
        }
        if (!pass) {
            if (button && sx < width) start_x += (width - sx) / 2;
            if (!area && cursor_x >= width) start_x -= cursor_x - width + 1;
            if (area && cursor_y + size > h - 8) start_y -= cursor_y + size - h + 8;
        }
    }
}
