/* Rasterize the validated display list from the isolated HTML worker.
 * Preserve the desktop's damage and window clips even if a document box
 * extends outside the viewport. All coordinates include page zoom. */
#include "font.inc"

enum { PAINT_RECT = 1, PAINT_TEXT, PAINT_IMAGE, PAINT_FIELD };
#define PAINT_CLEAR 0x1000000u
#define PAINT_STEP 16

struct paint_clip { int left, top, right, bottom; };
struct paint_hit { int pos, link, form, action, end; };
static int paint_view_w, paint_view_h;

static struct paint_clip paint_intersect(int x, int y, int w, int h)
{
    struct paint_clip old = {clip_x, clip_y, clip_right, clip_bottom};
    if (x > clip_x) clip_x = x;
    if (y > clip_y) clip_y = y;
    if (x + w < clip_right) clip_right = x + w;
    if (y + h < clip_bottom) clip_bottom = y + h;
    return old;
}

static void paint_restore(struct paint_clip old)
{
    clip_x = old.left;
    clip_y = old.top;
    clip_right = old.right;
    clip_bottom = old.bottom;
}

/* Navigation retains the classic reader's line units. The pixel remainder
 * is shared by rasterization, hit testing, reveal and the scrollbar. */
static void paint_layout(int width, int height)
{
    paint_view_w = width > 0 ? width : 0;
    paint_view_h = height > 0 ? height : 0;
    browser_rows = paint_view_h / PAINT_STEP;
    if (!browser_rows) browser_rows = 1;
    int extra = paint_height - paint_view_h;
    int limit = extra > 0 ? (extra + PAINT_STEP - 1) / PAINT_STEP : 0;
    browser_line_count = browser_rows + limit;
    if (tab->scroll < 0) tab->scroll = tab->scroll_px = 0;
    if (tab->scroll > limit) tab->scroll = limit;
    if (tab->scroll == limit) tab->scroll_px = 0;
}

static int paint_offset(void)
{
    int extra = paint_height - paint_view_h;
    if (extra <= 0 || tab->scroll < 0) return 0;
    if (tab->scroll > extra / PAINT_STEP) return extra;
    int top = tab->scroll * PAINT_STEP + tab->scroll_px;
    return top > extra ? extra : top;
}

static int paint_scroll_pixels(int delta)
{
    int top = paint_offset(), next = top + delta;
    int limit = paint_height - paint_view_h;
    if (next > limit) next = limit;
    if (next < 0) next = 0;
    tab->scroll = next / PAINT_STEP;
    tab->scroll_px = next % PAINT_STEP;
    return next != top;
}

static void paint_reveal_y(int y)
{
    int top = paint_offset();
    int margin = paint_view_h > 96 ? 48 : paint_view_h / 3;
    if (y < top || y + margin > top + paint_view_h) {
        tab->scroll = (y - margin) / PAINT_STEP;
        tab->scroll_px = 0;
        paint_layout(paint_view_w, paint_view_h);
    }
}

static void paint_reveal(unsigned pos)
{
    for (unsigned i = 0; i < paint_count; i++) {
        const struct paint_cmd *c = &paint_commands[i];
        if (c->kind == PAINT_TEXT && pos >= c->pos && pos - c->pos < c->len) {
            paint_reveal_y(c->y);
            return;
        }
    }
    /* A linked image may have no rendered text. */
    if (focused_link >= 0) for (unsigned i = 0; i < paint_count; i++) {
        if (paint_commands[i].link == focused_link + 1) {
            paint_reveal_y(paint_commands[i].y);
            return;
        }
    }
}

static int paint_radius(int radius, int w, int h)
{
    if (2 * radius > w) radius = w / 2;
    if (2 * radius > h) radius = h / 2;
    return radius;
}

static int paint_inset(int y, int h, int radius)
{
    return glass_inset(y < h / 2 ? y : h - y - 1, radius);
}

/* Approximate subpixel coverage over the one-pixel fringe of a circular
 * corner. Distances from the circle center use half pixels. The derivative
 * of squared distance at the edge is 8r per pixel, avoiding a square root. */
static int paint_coverage(int col, int row, int r)
{
    if (col < 0 || row < 0) return 0;
    if (col >= r || row >= r) return 256;
    int dx = 2 * (r - col) - 1, dy = 2 * (r - row) - 1;
    int coverage = 128 + (4 * r * r - dx * dx - dy * dy) * 32 / r;
    return coverage < 0 ? 0 : coverage > 256 ? 256 : coverage;
}

/* Solid fills and the four sides of a square border use bulk writes.
 * Restrict per-pixel blending to the corners of rounded boxes. */
static void paint_box(int x, int y, int w, int h, int radius, int border, u32 fg, u32 bg)
{
    if (w <= 0 || h <= 0) return;
    if (fg == PAINT_CLEAR) border = 0;
    if (!border && bg == PAINT_CLEAR) return;
    radius = paint_radius(radius, w, h);
    if (2 * border >= w || 2 * border >= h) { bg = fg; border = 0; }
    if (!radius) {
        if (bg != PAINT_CLEAR) fill_rect(x, y, w, h, bg);
        if (border) {
            fill_rect(x, y, w, border, fg);
            fill_rect(x, y + h - border, w, border, fg);
            fill_rect(x, y, border, h, fg);
            fill_rect(x + w - border, y, border, h, fg);
        }
        return;
    }
    int start = y < clip_y ? clip_y : y;
    int bottom = y + h < clip_bottom ? y + h : clip_bottom;
    for (int py = start; py < bottom; py++) {
        int row = py - y;
        if (row >= h / 2) row = h - row - 1;
        if (row >= radius) {
            if (row < border) fill_rect(x, py, w, 1, fg);
            else {
                if (bg != PAINT_CLEAR) fill_rect(x + border, py, w - 2 * border, 1, bg);
                if (border) {
                    fill_rect(x, py, border, 1, fg);
                    fill_rect(x + w - border, py, border, 1, fg);
                }
            }
            continue;
        }
        u32 center = row < border ? fg : bg;
        if (center != PAINT_CLEAR) fill_rect(x + radius, py, w - 2 * radius, 1, center);
        for (int side = 0; side < 2; side++) {
            int left = side ? x + w - radius : x;
            int end = left + radius;
            if (left < clip_x) left = clip_x;
            if (end > clip_right) end = clip_right;
            for (int px = left; px < end; px++) {
                int col = side ? x + w - px - 1 : px - x;
                int outer = paint_coverage(col, row, radius);
                if (!outer) continue;
                int inner = border ? paint_coverage(col - border, row - border, radius - border) : outer;
                u32 *dst = backbuffer + py * screen_w + px;
                if (outer > inner) *dst = glass_over(*dst, fg, bg == PAINT_CLEAR ? outer - inner : outer);
                if (inner && bg != PAINT_CLEAR) *dst = glass_over(*dst, bg, inner);
            }
        }
    }
}

/* Decode one base character and any following combining marks as a hit
 * target. Selection offsets refer to the UTF-8 document, never glyph indices.
 * The same advances are used for painting, hit testing and line breaking. */
static void paint_run(const struct paint_cmd *c, int x, int y, int hit_x, struct paint_hit *hit)
{
    const char *s = (const char *)c->payload;
    int size = c->font_px, flags = c->flags;
    int focused = c->link && c->link == focused_link + 1;
    int lo = page_anchor, hi = page_cursor;
    if (lo > hi) { lo = page_cursor; hi = page_anchor; }
    int left = x;
    if (!hit && c->bg != PAINT_CLEAR) fill_rect(x, y, c->w, c->h, c->bg);
    for (unsigned i = 0; i < c->len && (hit || x < clip_right); ) {
        unsigned n;
        unsigned cp = web_codepoint(s + i, c->len - i, &n);
        int advance = web_advance(cp, size, flags);
        unsigned end = i + n;
        while (end < c->len) {
            unsigned m;
            unsigned mark = web_codepoint(s + end, c->len - end, &m);
            if (mark < 0x0300 || mark > 0x036f) break;
            end += m;
        }
        if (hit) {
            if (hit_x < x + advance) {
                hit->pos = c->pos + i;
                hit->end = c->pos + end;
                break;
            }
        } else if (x + advance > clip_x) {
            int selected = lo >= 0 && lo < hi && c->pos + i < (unsigned)hi && c->pos + end > (unsigned)lo;
            u32 ink = c->fg;
            if (selected || focused) {
                fill_rect(x, y, advance, size, 0x176ab5);
                ink = 0xffffff;
            }
            if (ink != PAINT_CLEAR) {
                web_glyph(x, y, cp, size, flags, ink);
                /* Cap the number of superimposed accents that a single
                 * display cell can ask the rasterizer to draw. */
                for (unsigned j = i + n, marks = 0; j < end && marks < 4; marks++) {
                    cp = web_codepoint(s + j, end - j, &n);
                    web_glyph(x, y, cp, size, flags, ink);
                    j += n;
                }
            }
        }
        i = end;
        x += advance;
    }
    if (!hit && (flags & 4) && c->fg != PAINT_CLEAR)
        fill_rect(left, y + size - 1, x - left, 1, focused ? 0xffffff : c->fg);
}

/* Inline pictures are opaque RGB. Bilinear interpolation from texel centers,
 * clamped at both edges, handles single-row and single-column images too.
 * The decoder caps dimensions at 4096, so 16.16 source positions fit int. */
static void paint_image(const struct paint_cmd *c, int x, int y)
{
    int w = c->w, h = c->h;
    int radius = paint_radius(c->radius, w, h);
    const struct picture *src = resources_image(c->id);
    if (!src || !src->pixels) {
        paint_box(x, y, w, h, radius, 1, 0xd6dfe8, 0xf3f6f9);
        if (c->len && w >= 12 && h >= 10) {
            struct paint_cmd alt = *c;
            alt.kind = PAINT_TEXT;
            alt.fg = 0x506375;
            alt.bg = PAINT_CLEAR;
            alt.font_px = h > 14 ? 14 : h;
            alt.pos = WEB_DATA_MAX + 1;
            paint_run(&alt, x + 6, y + (h - alt.font_px) / 2, 0, NULL);
        }
        return;
    }
    int dx = (src->w << 16) / w, dy = (src->h << 16) / h;
    int v = (clip_y - y) * dy + dy / 2 - 32768;
    for (int py = clip_y; py < clip_bottom; py++, v += dy) {
        int inset = paint_inset(py - y, h, radius);
        int left = clip_x > x + inset ? clip_x : x + inset;
        int right = clip_right < x + w - inset ? clip_right : x + w - inset;
        if (right <= left) continue;
        int fy = v < 0 ? 0 : v, row = fy >> 16;
        const u32 *a = src->pixels + row * src->w;
        u32 *dst = backbuffer + py * screen_w + left;
        if (w == src->w && h == src->h) {
            k_memcpy(dst, a + (left - x), (right - left) * sizeof(u32));
            continue;
        }
        const u32 *b = row + 1 < src->h ? a + src->w : a;
        int u = (left - x) * dx + dx / 2 - 32768;
        for (int px = left; px < right; px++, u += dx) {
            int fx = u < 0 ? 0 : u, i = fx >> 16;
            int j = i + 1 < src->w ? i + 1 : i;
            unsigned t = (fx >> 8) & 255;
            *dst++ = glass_mix(glass_mix(a[i], a[j], t),
                               glass_mix(b[i], b[j], t), (fy >> 8) & 255);
        }
    }
}

/* Guard against untrusted commands which repeatedly cover the entire page.
 * Account in viewport space independent of damage, so a partial repaint and
 * a mouse click agree about which elements are actually on screen. */
static unsigned paint_limit(void)
{
    int top = paint_offset();
    unsigned work = 0;
    for (unsigned i = 0; i < paint_count; i++) {
        const struct paint_cmd *c = &paint_commands[i];
        int l = c->x > 0 ? c->x : 0, r = c->x + c->w;
        int t = c->y > top ? c->y : top, b = c->y + c->h;
        if (r > paint_view_w) r = paint_view_w;
        if (b > top + paint_view_h) b = top + paint_view_h;
        if (l >= r || t >= b) continue;
        unsigned pixels = (r - l + 8) * (b - t);
        work += pixels * (c->kind == PAINT_RECT ? 1 : 4);
        if (work > 32 * 1024 * 1024) return i;
    }
    return paint_count;
}

/* Later entries paint over earlier entries. Walk in reverse when picking. */
static struct paint_hit paint_hit(int px, int py)
{
    struct paint_hit hit = {-1, -1, -1, -1, -1};
    if ((unsigned)px >= (unsigned)paint_view_w || (unsigned)py >= (unsigned)paint_view_h) return hit;
    py += paint_offset();
    for (unsigned i = paint_limit(); i; i--) {
        const struct paint_cmd *c = &paint_commands[i - 1];
        int x = px - c->x, y = py - c->y;
        if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h) continue;
        int inset = paint_inset(y, c->h, paint_radius(c->radius, c->w, c->h));
        if (x < inset || x >= c->w - inset) continue;
        if (c->kind == PAINT_RECT && !c->link && !c->action && c->bg == PAINT_CLEAR) continue;
        if (c->kind == PAINT_TEXT) paint_run(c, 0, 0, x, &hit);
        if (c->kind == PAINT_FIELD) hit.form = c->id;
        if (c->action) hit.action = c->action;
        hit.link = (int)c->link - 1;
        break;
    }
    return hit;
}

static void paint_page(int x, int y, int width, int height)
{
    paint_layout(width, height);
    struct paint_clip old = paint_intersect(x, y, width, height);
    int top = y - paint_offset();
    unsigned count = paint_limit();
    for (unsigned i = 0; i < count; i++) {
        const struct paint_cmd *c = &paint_commands[i];
        int left = x + c->x, row = top + c->y;
        if (left >= clip_right || row >= clip_bottom || left + c->w <= clip_x || row + c->h <= clip_y) continue;
        struct paint_clip pane = paint_intersect(left, row, c->w, c->h);
        if (clip_x < clip_right && clip_y < clip_bottom) {
            switch (c->kind) {
            case PAINT_RECT:
                paint_box(left, row, c->w, c->h, c->radius, c->id, c->fg, c->bg);
                break;
            case PAINT_TEXT:
                paint_run(c, left, row, 0, NULL);
                break;
            case PAINT_IMAGE:
                paint_image(c, left, row);
                if (c->link && c->link == focused_link + 1)
                    paint_box(left, row, c->w, c->h, c->radius, 2, 0x176ab5, PAINT_CLEAR);
                break;
            case PAINT_FIELD:
                form_draw(c->id, left, row, c->w, c->h,
                          c->fg, c->bg, c->radius, c->font_px);
                break;
            }
        }
        paint_restore(pane);
    }
    if (paint_height > height && height >= 32 && width >= 10) {
        int track = height - 6;
        int thumb = track * height / paint_height;
        if (thumb < 18) thumb = 18;
        int offset = (track - thumb) * paint_offset() / (paint_height - height);
        glass_button(x + width - 6, y + 3 + offset, 4, thumb, 2, 0x526978, 150);
    }
    paint_restore(old);
}
