/* VibeOS Drawing & Paint Studio — pure-integer canvas with RLE8 BMP export & reload. */

#define DRAW_W 240
#define DRAW_H 160
#define DRAW_PALETTE_COUNT 24
#define DRAW_Q_CAP 4096
#define DRAW_Q_MASK (DRAW_Q_CAP - 1)
#define DRAW_TOOLBAR_H 24
#define DRAW_PALETTE_H 22
#define DRAW_BTN_COUNT 13

enum DrawTool {
    DRAW_TOOL_PEN    = 0,
    DRAW_TOOL_BRUSH  = 1,
    DRAW_TOOL_LINE   = 2,
    DRAW_TOOL_RECT   = 3,
    DRAW_TOOL_CIRCLE = 4,
    DRAW_TOOL_FILL   = 5,
    DRAW_TOOL_PICK   = 6,
    DRAW_TOOL_ERASE  = 7
};

/* 24-color curated palette: index 0 is white canvas background, 1 is black. */
static const u32 draw_palette[DRAW_PALETTE_COUNT] = {
    RGB(255, 255, 255), /* 0:  white */
    RGB(0,   0,   0),   /* 1:  black */
    RGB(208, 213, 219), /* 2:  light gray */
    RGB(134, 142, 150), /* 3:  mid gray */
    RGB(66,  72,  80),  /* 4:  dark gray */
    RGB(224, 49,  49),  /* 5:  red */
    RGB(247, 103, 7),   /* 6:  orange */
    RGB(255, 212, 59),  /* 7:  yellow */
    RGB(130, 201, 30),  /* 8:  lime */
    RGB(47,  158, 68),  /* 9:  green */
    RGB(12,  166, 120), /* 10: teal */
    RGB(21,  170, 191), /* 11: cyan */
    RGB(77,  171, 247), /* 12: sky */
    RGB(34,  139, 230), /* 13: blue */
    RGB(76,  110, 245), /* 14: indigo */
    RGB(156, 54,  181), /* 15: purple */
    RGB(214, 51,  108), /* 16: magenta */
    RGB(247, 131, 172), /* 17: pink */
    RGB(139, 69,  19),  /* 18: brown */
    RGB(210, 180, 140), /* 19: tan */
    RGB(218, 165, 32),  /* 20: gold */
    RGB(25,  42,  86),  /* 21: navy */
    RGB(128, 24,  38),  /* 22: maroon */
    RGB(116, 128, 36)   /* 23: olive */
};

static const char *const draw_color_names[DRAW_PALETTE_COUNT] = {
    "White", "Black", "Lt Gray", "Gray", "Dk Gray", "Red",
    "Orange", "Yellow", "Lime", "Green", "Teal", "Cyan",
    "Sky", "Blue", "Indigo", "Purple", "Magenta", "Pink",
    "Brown", "Tan", "Gold", "Navy", "Maroon", "Olive"
};

static const char *const draw_tool_names[8] = {
    "Pen", "Brush", "Line", "Rect", "Circle", "Fill", "Pick", "Erase"
};

/* Static BSS (~83.2 KiB total: 38.4K canvas + 38.4K undo + 8K floodfill queue). */
static u8 draw_canvas[DRAW_W * DRAW_H];
static u8 draw_undo[DRAW_W * DRAW_H];
static u16 draw_q[DRAW_Q_CAP];

static int draw_tool;
static u8 draw_color;
static int draw_size;
static int draw_filled;
static int draw_inited;
static int draw_dirty;
static int draw_can_undo;
static int draw_dragging;
static int draw_x0, draw_y0, draw_x1, draw_y1;
static int draw_last_x, draw_last_y;
static char draw_status[64];
static char draw_last_path[64];

static void draw_set_status_pair(const char *prefix, const char *value)
{
    str_copy(draw_status, prefix, sizeof(draw_status));
    append_str(draw_status, sizeof(draw_status), value);
}

static void app_draw_init(void)
{
    k_memset(draw_canvas, 0, sizeof(draw_canvas));
    k_memset(draw_undo, 0, sizeof(draw_undo));
    draw_tool = DRAW_TOOL_PEN;
    draw_color = 1;
    draw_size = 1;
    draw_filled = 0;
    draw_dirty = 0;
    draw_can_undo = 0;
    draw_dragging = 0;
    draw_x0 = draw_y0 = draw_x1 = draw_y1 = 0;
    draw_last_x = draw_last_y = 0;
    draw_last_path[0] = 0;
    str_copy(draw_status, "Ready  1-8:Tool [/]:Sz Ctrl+S:Save", sizeof(draw_status));
    draw_inited = 1;
}

static void draw_push_undo(void)
{
    k_memcpy(draw_undo, draw_canvas, sizeof(draw_canvas));
    draw_can_undo = 1;
}

static void draw_do_undo(void)
{
    if (!draw_can_undo) {
        str_copy(draw_status, "Nothing to undo", sizeof(draw_status));
        return;
    }
    for (int i = 0; i < DRAW_W * DRAW_H; i++) {
        u8 tmp = draw_canvas[i];
        draw_canvas[i] = draw_undo[i];
        draw_undo[i] = tmp;
    }
    draw_dirty = 1;
    draw_dragging = 0;
    str_copy(draw_status, "Undo / Redo toggled", sizeof(draw_status));
}

static int draw_isqrt(int n)
{
    if (n <= 0) return 0;
    u32 x = (u32)n;
    u32 res = 0;
    u32 bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0) {
        if (x >= res + bit) {
            x -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return (int)res;
}

static void draw_set_px(int x, int y, u8 col)
{
    if ((unsigned)x < DRAW_W && (unsigned)y < DRAW_H) {
        draw_canvas[y * DRAW_W + x] = col;
    }
}

static void draw_plot_brush(int x, int y, u8 col, int radius)
{
    if (radius <= 0) {
        draw_set_px(x, y, col);
        return;
    }
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; dy++) {
        int py = y + dy;
        if ((unsigned)py >= DRAW_H) continue;
        u8 *row = draw_canvas + py * DRAW_W;
        for (int dx = -radius; dx <= radius; dx++) {
            if (dx * dx + dy * dy <= r2) {
                int px = x + dx;
                if ((unsigned)px < DRAW_W) row[px] = col;
            }
        }
    }
}

static void draw_line_impl(int x0, int y0, int x1, int y1, u8 col, int radius)
{
    int dx = x1 - x0;
    int sx = dx >= 0 ? 1 : -1;
    if (dx < 0) dx = -dx;
    int dy = y1 - y0;
    int sy = dy >= 0 ? 1 : -1;
    if (dy < 0) dy = -dy;
    int err = dx - dy;
    for (;;) {
        draw_plot_brush(x0, y0, col, radius);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}

static void draw_rect_impl(int x0, int y0, int x1, int y1, u8 col, int filled, int radius)
{
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (filled) {
        int lx = x0 < 0 ? 0 : x0;
        int rx = x1 >= DRAW_W ? DRAW_W - 1 : x1;
        int ty = y0 < 0 ? 0 : y0;
        int by = y1 >= DRAW_H ? DRAW_H - 1 : y1;
        if (lx > rx || ty > by) return;
        u32 span = (u32)(rx - lx + 1);
        for (int y = ty; y <= by; y++) {
            k_memset(draw_canvas + y * DRAW_W + lx, col, span);
        }
        return;
    }
    draw_line_impl(x0, y0, x1, y0, col, radius);
    draw_line_impl(x0, y1, x1, y1, col, radius);
    draw_line_impl(x0, y0, x0, y1, col, radius);
    draw_line_impl(x1, y0, x1, y1, col, radius);
}

static void draw_hline_canvas(int x0, int x1, int y, u8 col)
{
    if ((unsigned)y >= DRAW_H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x1 < 0 || x0 >= DRAW_W) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= DRAW_W) x1 = DRAW_W - 1;
    k_memset(draw_canvas + y * DRAW_W + x0, col, (u32)(x1 - x0 + 1));
}

static void draw_circle_impl(int cx, int cy, int r, u8 col, int filled)
{
    if (r < 0) r = -r;
    int br = filled ? 0 : draw_size / 2;
    if (r == 0) {
        draw_plot_brush(cx, cy, col, br);
        return;
    }
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        if (filled) {
            draw_hline_canvas(cx - x, cx + x, cy + y, col);
            draw_hline_canvas(cx - x, cx + x, cy - y, col);
            draw_hline_canvas(cx - y, cx + y, cy + x, col);
            draw_hline_canvas(cx - y, cx + y, cy - x, col);
        } else {
            draw_plot_brush(cx + x, cy + y, col, br);
            draw_plot_brush(cx + y, cy + x, col, br);
            draw_plot_brush(cx - y, cy + x, col, br);
            draw_plot_brush(cx - x, cy + y, col, br);
            draw_plot_brush(cx - x, cy - y, col, br);
            draw_plot_brush(cx - y, cy - x, col, br);
            draw_plot_brush(cx + y, cy - x, col, br);
            draw_plot_brush(cx + x, cy - y, col, br);
        }
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* Iterative scanline BFS flood fill using draw_q[4096] ring buffer (zero recursion). */
static void draw_flood_fill(int sx, int sy, u8 col)
{
    if ((unsigned)sx >= DRAW_W || (unsigned)sy >= DRAW_H) return;
    u8 target = draw_canvas[sy * DRAW_W + sx];
    if (target == col) return;

    int head = 0, tail = 0;
    draw_q[tail] = (u16)((sx & 255) | (sy << 8));
    tail = (tail + 1) & DRAW_Q_MASK;

    while (head != tail) {
        u16 packed = draw_q[head];
        head = (head + 1) & DRAW_Q_MASK;
        int x = (int)(packed & 255u);
        int y = (int)(packed >> 8);
        u8 *row = draw_canvas + y * DRAW_W;
        if (row[x] != target) continue;

        int lx = x;
        while (lx > 0 && row[lx - 1] == target) lx--;
        int rx = x;
        while (rx + 1 < DRAW_W && row[rx + 1] == target) rx++;
        k_memset(row + lx, col, (u32)(rx - lx + 1));

        for (int dir = -1; dir <= 1; dir += 2) {
            int ny = y + dir;
            if ((unsigned)ny >= DRAW_H) continue;
            const u8 *nrow = draw_canvas + ny * DRAW_W;
            int in_span = 0;
            for (int i = lx; i <= rx; i++) {
                if (nrow[i] == target) {
                    if (!in_span) {
                        int next_tail = (tail + 1) & DRAW_Q_MASK;
                        if (next_tail != head) {
                            draw_q[tail] = (u16)((i & 255) | (ny << 8));
                            tail = next_tail;
                        }
                        in_span = 1;
                    }
                } else {
                    in_span = 0;
                }
            }
        }
    }
}

static void draw_bmp_put_u32(u8 *out, u32 value)
{
    out[0] = (u8)(value & 0xffu);
    out[1] = (u8)((value >> 8) & 0xffu);
    out[2] = (u8)((value >> 16) & 0xffu);
    out[3] = (u8)((value >> 24) & 0xffu);
}

static u32 draw_bmp_get_u32(const u8 *in)
{
    return (u32)in[0] | ((u32)in[1] << 8) | ((u32)in[2] << 16) | ((u32)in[3] << 24);
}

/* Encode draw_canvas as a valid 8-bit RLE8 BMP (step=1 -> 240x160, step=2 -> 120x80). */
static u32 draw_encode_rle8(int step, int *out_w, int *out_h)
{
    int w = DRAW_W / step;
    int h = DRAW_H / step;
    const u32 offset = 54u + 256u * 4u;
    if (offset + 8u > FS_FILE_MAX) return 0;

    k_memset(file_buf, 0, offset);
    file_buf[0] = 'B';
    file_buf[1] = 'M';
    draw_bmp_put_u32(file_buf + 10, offset);
    draw_bmp_put_u32(file_buf + 14, 40u);
    draw_bmp_put_u32(file_buf + 18, (u32)w);
    draw_bmp_put_u32(file_buf + 22, (u32)h);
    file_buf[26] = 1;
    file_buf[28] = 8;
    draw_bmp_put_u32(file_buf + 30, 1u); /* BI_RLE8 */

    for (int i = 0; i < DRAW_PALETTE_COUNT; i++) {
        u32 rgb = draw_palette[i];
        u8 *entry = file_buf + 54 + i * 4;
        entry[0] = (u8)(rgb & 0xffu);         /* B */
        entry[1] = (u8)((rgb >> 8) & 0xffu);  /* G */
        entry[2] = (u8)((rgb >> 16) & 0xffu); /* R */
        entry[3] = 0;
    }

    u32 pos = offset;
    for (int y = h - 1; y >= 0; y--) {
        const u8 *line = draw_canvas + (y * step) * DRAW_W;
        int x = 0;
        while (x < w) {
            u8 val = line[x * step];
            if (val >= DRAW_PALETTE_COUNT) val = 0;
            int count = 1;
            while (count < 255 && x + count < w) {
                u8 nxt = line[(x + count) * step];
                if (nxt >= DRAW_PALETTE_COUNT) nxt = 0;
                if (nxt != val) break;
                count++;
            }
            if (pos + 6u > FS_FILE_MAX) return 0;
            file_buf[pos++] = (u8)count;
            file_buf[pos++] = val;
            x += count;
        }
        if (pos + 4u > FS_FILE_MAX) return 0;
        file_buf[pos++] = 0;
        file_buf[pos++] = 0; /* End of scanline */
    }
    if (pos + 2u > FS_FILE_MAX) return 0;
    file_buf[pos++] = 0;
    file_buf[pos++] = 1; /* End of bitmap */

    draw_bmp_put_u32(file_buf + 2, pos);
    draw_bmp_put_u32(file_buf + 34, pos - offset);
    *out_w = w;
    *out_h = h;
    return pos;
}

static int app_draw_save_bmp(void)
{
    if (!draw_inited) app_draw_init();
    if (fs_resolve("/home/user") < 0) {
        fs_mkdir_path("/home/user");
    }

    char path[64];
    int found = 0;
    for (int n = 1; n <= 64; n++) {
        str_copy(path, "/home/user/draw-", sizeof(path));
        append_u32(path, sizeof(path), (u32)n);
        append_str(path, sizeof(path), ".bmp");
        if (fs_resolve(path) < 0) {
            found = 1;
            break;
        }
    }
    if (!found) {
        str_copy(draw_status, "Save failed: draw-1..64 full", sizeof(draw_status));
        return 0;
    }

    int bw = 0, bh = 0;
    u32 size = draw_encode_rle8(1, &bw, &bh);
    if (!size) {
        size = draw_encode_rle8(2, &bw, &bh);
    }
    if (!size || !fs_write_file(path, file_buf, size)) {
        str_copy(draw_status, "Save failed (check free slots)", sizeof(draw_status));
        return 0;
    }

    str_copy(draw_last_path, path, sizeof(draw_last_path));
    draw_dirty = 0;
    str_copy(draw_status, "Saved ", sizeof(draw_status));
    append_str(draw_status, sizeof(draw_status), path);
    if (bw != DRAW_W) {
        append_str(draw_status, sizeof(draw_status), " (120x80)");
    }
    notify_post("Drawing Saved", path, NOTIFY_OK);
    return 1;
}

static u8 draw_nearest_palette(u8 r, u8 g, u8 b)
{
    u8 best = 0;
    u32 best_d = 0xffffffffu;
    for (int i = 0; i < DRAW_PALETTE_COUNT; i++) {
        int pr = (int)((draw_palette[i] >> 16) & 0xffu);
        int pg = (int)((draw_palette[i] >> 8) & 0xffu);
        int pb = (int)(draw_palette[i] & 0xffu);
        int dr = (int)r - pr;
        int dg = (int)g - pg;
        int db = (int)b - pb;
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < best_d) {
            best_d = d;
            best = (u8)i;
            if (d == 0) break;
        }
    }
    return best;
}

/* Load a saved 8-bit RLE8 BMP (240x160, 120x80, or <= 240x160) back onto draw_canvas. */
static int app_draw_load_bmp(const char *path)
{
    if (!draw_inited) app_draw_init();
    if (!path || !*path) return 0;

    u32 size = 0;
    if (!fs_read_file(path, file_buf, FS_FILE_MAX, &size)) {
        str_copy(draw_status, "Load failed: file not found", sizeof(draw_status));
        return 0;
    }
    if (size < 54u || file_buf[0] != 'B' || file_buf[1] != 'M') {
        str_copy(draw_status, "Load failed: not a BMP", sizeof(draw_status));
        return 0;
    }

    u32 offset = draw_bmp_get_u32(file_buf + 10);
    u32 dib = draw_bmp_get_u32(file_buf + 14);
    if (offset > size || offset < 54u || dib < 40u || dib > offset - 14u) {
        str_copy(draw_status, "Load failed: bad BMP header", sizeof(draw_status));
        return 0;
    }
    if (file_buf[26] != 1 || file_buf[27] != 0) return 0;
    int bits = (int)file_buf[28] | ((int)file_buf[29] << 8);
    u32 compression = draw_bmp_get_u32(file_buf + 30);
    if (bits != 8 || compression != 1u) {
        str_copy(draw_status, "Load failed: need RLE8 BMP", sizeof(draw_status));
        return 0;
    }

    int w = (int)draw_bmp_get_u32(file_buf + 18);
    int h = (int)draw_bmp_get_u32(file_buf + 22);
    u32 colors = draw_bmp_get_u32(file_buf + 46);
    if (!colors) colors = 256u;
    if (w < 1 || w > DRAW_W || h < 1 || h > DRAW_H ||
        colors > 256u || colors * 4u > offset - dib - 14u) {
        str_copy(draw_status, "Load failed: unsupported size", sizeof(draw_status));
        return 0;
    }

    /* Pass 1: validate the entire RLE8 stream before touching draw_canvas. */
    u32 pos = offset;
    for (int row = 0; row < h; row++) {
        int x = 0;
        while (pos + 2u <= size) {
            u32 len = file_buf[pos++];
            u32 val = file_buf[pos++];
            if (len == 0u && val == 0u && x == w) break;
            if (len == 0u && val < 3u) {
                str_copy(draw_status, "Load failed: corrupt RLE8", sizeof(draw_status));
                return 0;
            }
            if (len > 0u) {
                if (val >= colors) return 0;
                x += (int)len;
            } else {
                u32 padded = (val + 1u) & ~1u;
                if (padded > size - pos) return 0;
                for (u32 i = 0; i < val; i++) {
                    if ((u32)file_buf[pos + i] >= colors) return 0;
                }
                pos += padded;
                x += (int)val;
            }
            if (x > w) return 0;
        }
        if (x != w) return 0;
    }
    if (pos + 2u > size || file_buf[pos] != 0 || file_buf[pos + 1] != 1) {
        str_copy(draw_status, "Load failed: missing BMP EOF", sizeof(draw_status));
        return 0;
    }

    /* Map BMP palette entries onto our 24-color palette (exact 1:1 for our own saves). */
    u8 pal_map[256];
    const u8 *pal_base = file_buf + 14u + dib;
    for (u32 i = 0; i < colors; i++) {
        const u8 *e = pal_base + i * 4u;
        pal_map[i] = draw_nearest_palette(e[2], e[1], e[0]);
    }

    draw_push_undo();
    k_memset(draw_canvas, 0, sizeof(draw_canvas));

    int upscale2 = (w * 2 == DRAW_W && h * 2 == DRAW_H);
    int ox = upscale2 ? 0 : (DRAW_W - w) / 2;
    int oy = upscale2 ? 0 : (DRAW_H - h) / 2;

    /* Pass 2: decode bottom-up scanlines onto draw_canvas. */
    pos = offset;
    for (int row = 0; row < h; row++) {
        int sy = h - 1 - row;
        int x = 0;
        while (x < w) {
            u32 len = file_buf[pos++];
            u32 val = file_buf[pos++];
            if (len > 0u) {
                u8 c = pal_map[val];
                for (u32 k = 0; k < len; k++) {
                    int sx = x + (int)k;
                    if (upscale2) {
                        int dx = sx * 2, dy = sy * 2;
                        draw_canvas[dy * DRAW_W + dx] = c;
                        draw_canvas[dy * DRAW_W + dx + 1] = c;
                        draw_canvas[(dy + 1) * DRAW_W + dx] = c;
                        draw_canvas[(dy + 1) * DRAW_W + dx + 1] = c;
                    } else {
                        draw_canvas[(oy + sy) * DRAW_W + (ox + sx)] = c;
                    }
                }
                x += (int)len;
            } else {
                for (u32 k = 0; k < val; k++) {
                    u8 c = pal_map[file_buf[pos + k]];
                    int sx = x + (int)k;
                    if (upscale2) {
                        int dx = sx * 2, dy = sy * 2;
                        draw_canvas[dy * DRAW_W + dx] = c;
                        draw_canvas[dy * DRAW_W + dx + 1] = c;
                        draw_canvas[(dy + 1) * DRAW_W + dx] = c;
                        draw_canvas[(dy + 1) * DRAW_W + dx + 1] = c;
                    } else {
                        draw_canvas[(oy + sy) * DRAW_W + (ox + sx)] = c;
                    }
                }
                x += (int)val;
                pos += (val + 1u) & ~1u;
            }
        }
        pos += 2u; /* Skip 0, 0 EOL */
    }

    str_copy(draw_last_path, path, sizeof(draw_last_path));
    draw_dirty = 0;
    draw_dragging = 0;
    draw_set_status_pair("Loaded ", path);
    return 1;
}

static int draw_find_latest_bmp(char *out, int cap)
{
    char p[64];
    for (int n = 64; n >= 1; n--) {
        str_copy(p, "/home/user/draw-", sizeof(p));
        append_u32(p, sizeof(p), (u32)n);
        append_str(p, sizeof(p), ".bmp");
        int node = fs_resolve(p);
        if (node >= 0 && fs_is_file(node)) {
            str_copy(out, p, cap);
            return node;
        }
    }
    return -1;
}

/* Shared layout helpers so drawing and click hitboxes always match exactly. */
static void draw_canvas_layout(int cx, int cy, int cw, int ch, int *ox, int *oy, int *scale)
{
    int avail_w = cw - 4;
    int avail_h = ch - 52;
    int s = (avail_w >= DRAW_W * 2 && avail_h >= DRAW_H * 2) ? 2 : 1;
    int mat_y = cy + DRAW_TOOLBAR_H;
    int mat_h = ch - DRAW_TOOLBAR_H - DRAW_PALETTE_H;
    *scale = s;
    *ox = cx + (cw - DRAW_W * s) / 2;
    *oy = mat_y + (mat_h - DRAW_H * s) / 2;
}

static void draw_toolbar_btn_rect(int cx, int cy, int cw, int idx,
                                  int *bx, int *by, int *bw, int *bh)
{
    static const int weights[DRAW_BTN_COUNT] = {
        4, 4, 4, 4, 4, 4, 4, 4, /* 8 tools */
        4, 5, 4, 3, 4           /* Sz, Fill, Undo, Clr, Save */
    };
    const int total_w = 52;
    int usable = cw - 8 - (DRAW_BTN_COUNT - 1) * 2 - 4;
    if (usable > 620) usable = 620;
    if (usable < 130) usable = 130;

    int x = cx + 4;
    for (int i = 0; i < idx; i++) {
        int w = usable * weights[i] / total_w;
        if (w < 10) w = 10;
        x += w + 2;
        if (i == 7) x += 4; /* Visual divider between tools and actions */
    }
    int w = usable * weights[idx] / total_w;
    if (w < 10) w = 10;
    *bx = x;
    *by = cy + 2;
    *bw = w;
    *bh = DRAW_TOOLBAR_H - 4;
}

static void draw_swatch_rect(int cx, int cy, int cw, int ch, int idx,
                             int *sx, int *sy, int *sw, int *sh)
{
    int py = cy + ch - DRAW_PALETTE_H;
    int step = 14;
    int max_strip = cw - 34;
    if (max_strip < DRAW_PALETTE_COUNT * step) {
        step = max_strip / DRAW_PALETTE_COUNT;
        if (step < 6) step = 6;
    }
    int w = step > 8 ? step - 1 : step;
    *sx = cx + 28 + idx * step;
    *sy = py + 3;
    *sw = w;
    *sh = 16;
}

static int draw_map_canvas(int cx, int cy, int cw, int ch, int mx, int my,
                           int clamp, int *px, int *py)
{
    int ox, oy, scale;
    draw_canvas_layout(cx, cy, cw, ch, &ox, &oy, &scale);
    int cw_px = DRAW_W * scale;
    int ch_px = DRAW_H * scale;
    int inside = (mx >= ox && mx < ox + cw_px && my >= oy && my < oy + ch_px);
    if (!inside && !clamp) return 0;
    int x = mx - ox;
    int y = my - oy;
    x = x < 0 ? 0 : x / scale;
    y = y < 0 ? 0 : y / scale;
    if (x >= DRAW_W) x = DRAW_W - 1;
    if (y >= DRAW_H) y = DRAW_H - 1;
    *px = x;
    *py = y;
    return inside;
}

/* Live rubberband preview helpers (render directly on screen without altering draw_canvas). */
static void draw_preview_brush(int ox, int oy, int scale, int x, int y, u32 rgb, int radius)
{
    if (radius <= 0) {
        if ((unsigned)x < DRAW_W && (unsigned)y < DRAW_H) {
            fill_rect(ox + x * scale, oy + y * scale, scale, scale, rgb);
        }
        return;
    }
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; dy++) {
        int py = y + dy;
        if ((unsigned)py >= DRAW_H) continue;
        for (int dx = -radius; dx <= radius; dx++) {
            if (dx * dx + dy * dy <= r2) {
                int px = x + dx;
                if ((unsigned)px < DRAW_W) {
                    fill_rect(ox + px * scale, oy + py * scale, scale, scale, rgb);
                }
            }
        }
    }
}

static void draw_preview_line(int ox, int oy, int scale,
                              int x0, int y0, int x1, int y1, u32 rgb, int radius)
{
    int dx = x1 - x0;
    int sx = dx >= 0 ? 1 : -1;
    if (dx < 0) dx = -dx;
    int dy = y1 - y0;
    int sy = dy >= 0 ? 1 : -1;
    if (dy < 0) dy = -dy;
    int err = dx - dy;
    for (;;) {
        draw_preview_brush(ox, oy, scale, x0, y0, rgb, radius);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}

static void draw_preview_hline(int ox, int oy, int scale, int x0, int x1, int y, u32 rgb)
{
    if ((unsigned)y >= DRAW_H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x1 < 0 || x0 >= DRAW_W) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= DRAW_W) x1 = DRAW_W - 1;
    fill_rect(ox + x0 * scale, oy + y * scale, (x1 - x0 + 1) * scale, scale, rgb);
}

static void draw_preview_shape(int ox, int oy, int scale)
{
    if (!draw_dragging) return;
    u32 rgb = draw_palette[draw_color];
    int br = draw_size / 2;

    if (draw_tool == DRAW_TOOL_LINE) {
        draw_preview_line(ox, oy, scale, draw_x0, draw_y0, draw_x1, draw_y1, rgb, br);
    } else if (draw_tool == DRAW_TOOL_RECT) {
        int lx = draw_x0 < draw_x1 ? draw_x0 : draw_x1;
        int rx = draw_x0 < draw_x1 ? draw_x1 : draw_x0;
        int ty = draw_y0 < draw_y1 ? draw_y0 : draw_y1;
        int by = draw_y0 < draw_y1 ? draw_y1 : draw_y0;
        if (draw_filled) {
            if (lx < 0) lx = 0;
            if (rx >= DRAW_W) rx = DRAW_W - 1;
            if (ty < 0) ty = 0;
            if (by >= DRAW_H) by = DRAW_H - 1;
            if (lx <= rx && ty <= by) {
                fill_rect(ox + lx * scale, oy + ty * scale,
                          (rx - lx + 1) * scale, (by - ty + 1) * scale, rgb);
            }
        } else {
            draw_preview_line(ox, oy, scale, lx, ty, rx, ty, rgb, br);
            draw_preview_line(ox, oy, scale, lx, by, rx, by, rgb, br);
            draw_preview_line(ox, oy, scale, lx, ty, lx, by, rgb, br);
            draw_preview_line(ox, oy, scale, rx, ty, rx, by, rgb, br);
        }
    } else if (draw_tool == DRAW_TOOL_CIRCLE) {
        int dx = draw_x1 - draw_x0;
        int dy = draw_y1 - draw_y0;
        int r = draw_isqrt(dx * dx + dy * dy);
        if (r == 0) {
            draw_preview_brush(ox, oy, scale, draw_x0, draw_y0, rgb, draw_filled ? 0 : br);
        } else {
            int x = r, y = 0, err = 1 - r;
            while (x >= y) {
                if (draw_filled) {
                    draw_preview_hline(ox, oy, scale, draw_x0 - x, draw_x0 + x, draw_y0 + y, rgb);
                    draw_preview_hline(ox, oy, scale, draw_x0 - x, draw_x0 + x, draw_y0 - y, rgb);
                    draw_preview_hline(ox, oy, scale, draw_x0 - y, draw_x0 + y, draw_y0 + x, rgb);
                    draw_preview_hline(ox, oy, scale, draw_x0 - y, draw_x0 + y, draw_y0 - x, rgb);
                } else {
                    draw_preview_brush(ox, oy, scale, draw_x0 + x, draw_y0 + y, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 + y, draw_y0 + x, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 - y, draw_y0 + x, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 - x, draw_y0 + y, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 - x, draw_y0 - y, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 - y, draw_y0 - x, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 + y, draw_y0 - x, rgb, br);
                    draw_preview_brush(ox, oy, scale, draw_x0 + x, draw_y0 - y, rgb, br);
                }
                y++;
                if (err < 0) {
                    err += 2 * y + 1;
                } else {
                    x--;
                    err += 2 * (y - x) + 1;
                }
            }
        }
    }
}

static const char *draw_btn_label(int idx, int bw, char buf[8])
{
    static const char *const full_tools[8] = {
        "Pen", "Brsh", "Line", "Rect", "Circ", "Fill", "Pick", "Eras"
    };
    static const char *const short_tools[8] = {
        "Pen", "Brs", "Lin", "Rct", "Cir", "Fil", "Pck", "Ers"
    };
    static const char *const tiny_tools[8] = {
        "P", "B", "L", "R", "O", "F", "K", "E"
    };
    if (idx < 8) {
        if (bw >= 34) return full_tools[idx];
        if (bw >= 26) return short_tools[idx];
        return tiny_tools[idx];
    }
    if (idx == 8) {
        buf[0] = 0;
        if (bw >= 34) {
            str_copy(buf, "Sz:", 8);
            append_u32(buf, 8, (u32)draw_size);
        } else if (bw >= 26) {
            str_copy(buf, "S:", 8);
            append_u32(buf, 8, (u32)draw_size);
        } else {
            append_u32(buf, 8, (u32)draw_size);
        }
        return buf;
    }
    if (idx == 9) {
        if (bw >= 50) return draw_filled ? "Fill:Y" : "Fill:N";
        if (bw >= 34) return draw_filled ? "Fl:Y" : "Fl:N";
        if (bw >= 26) return draw_filled ? "F:Y" : "F:N";
        return draw_filled ? "Y" : "N";
    }
    if (idx == 10) return bw >= 34 ? "Undo" : bw >= 26 ? "Und" : "U";
    if (idx == 11) return bw >= 26 ? "Clr" : "C";
    return bw >= 34 ? "Save" : bw >= 26 ? "Sav" : "S";
}

static void app_draw_draw(struct Window *w, int cx, int cy, int cw, int ch)
{
    (void)w;
    if (!draw_inited) app_draw_init();
    if (cw < 40 || ch < DRAW_TOOLBAR_H + DRAW_PALETTE_H + 8) return;

    /* 1. Top toolbar (24px). */
    fill_rect(cx, cy, cw, DRAW_TOOLBAR_H, RGB(236, 240, 244));
    ui_hline(cx, cy + DRAW_TOOLBAR_H - 1, cw, RGB(188, 198, 206));

    for (int i = 0; i < DRAW_BTN_COUNT; i++) {
        int bx, by, bw, bh;
        draw_toolbar_btn_rect(cx, cy, cw, i, &bx, &by, &bw, &bh);
        if (i == 8) {
            fill_rect(bx - 3, cy + 4, 1, DRAW_TOOLBAR_H - 8, RGB(188, 198, 206));
        }
        char label_buf[8];
        const char *label = draw_btn_label(i, bw, label_buf);
        int active = (i < 8 && i == draw_tool) || (i == 9 && draw_filled);
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, bx, by, bw, bh);
        ui_button(bx, by, bw, bh, label, active, hovered);
    }

    /* 2. Center dark slate mat + scaled canvas. */
    int mat_y = cy + DRAW_TOOLBAR_H;
    int mat_h = ch - DRAW_TOOLBAR_H - DRAW_PALETTE_H;
    fill_rect(cx, mat_y, cw, mat_h, RGB(34, 42, 52));

    int ox, oy, scale;
    draw_canvas_layout(cx, cy, cw, ch, &ox, &oy, &scale);
    int cw_px = DRAW_W * scale;
    int ch_px = DRAW_H * scale;

    /* Drop shadow & canvas border. */
    fill_rect(ox + 3, oy + 3, cw_px, ch_px, RGB(18, 23, 30));
    draw_rect(ox - 1, oy - 1, cw_px + 2, ch_px + 2, RGB(78, 92, 108));

    /* Span-batched canvas blit (fast horizontal runs). */
    for (int y = 0; y < DRAW_H; y++) {
        const u8 *row = draw_canvas + y * DRAW_W;
        int py = oy + y * scale;
        int x = 0;
        while (x < DRAW_W) {
            u8 c = row[x];
            if (c >= DRAW_PALETTE_COUNT) c = 0;
            int run = 1;
            while (x + run < DRAW_W && row[x + run] == c) run++;
            fill_rect(ox + x * scale, py, run * scale, scale, draw_palette[c]);
            x += run;
        }
    }

    /* Live rubberband preview for Line / Rect / Circle. */
    draw_preview_shape(ox, oy, scale);

    /* 3. Bottom palette strip (22px). */
    int pal_y = cy + ch - DRAW_PALETTE_H;
    fill_rect(cx, pal_y, cw, DRAW_PALETTE_H, RGB(232, 238, 242));
    ui_hline(cx, pal_y, cw, RGB(188, 198, 206));

    /* Active color indicator swatch on the left. */
    fill_rect(cx + 4, pal_y + 3, 20, 16, draw_palette[draw_color]);
    draw_rect(cx + 4, pal_y + 3, 20, 16, RGB(28, 36, 44));
    draw_rect(cx + 5, pal_y + 4, 18, 14, RGB(255, 255, 255));

    /* 24 clickable color swatches. */
    int last_sx_end = cx + 28;
    for (int i = 0; i < DRAW_PALETTE_COUNT; i++) {
        int sx, sy, sw, sh;
        draw_swatch_rect(cx, cy, cw, ch, i, &sx, &sy, &sw, &sh);
        int selected = (i == (int)draw_color);
        if (selected) {
            sy -= 1;
            sh += 1;
        }
        fill_rect(sx, sy, sw, sh, draw_palette[i]);
        draw_rect(sx, sy, sw, sh, selected ? RGB(16, 22, 30) : RGB(136, 148, 158));
        if (selected && sw >= 6) {
            draw_rect(sx + 1, sy + 1, sw - 2, sh - 2, RGB(255, 255, 255));
        }
        last_sx_end = sx + sw;
    }

    /* Status text on the right side of the palette bar. */
    int st_x = last_sx_end + 8;
    int st_w = cx + cw - st_x - 4;
    if (st_w >= 24) {
        char st[72];
        str_copy(st, draw_dirty ? "*" : "", sizeof(st));
        append_str(st, sizeof(st), draw_status);
        wm_text_fit(st_x, pal_y + 5, st_w, st, RGB(34, 48, 60), RGB(232, 238, 242));
    }
}

static int app_draw_click(struct Window *w, int cx, int cy, int cw, int ch, int mx, int my)
{
    (void)w;
    if (!draw_inited) app_draw_init();
    if (!point_in_rect(mx, my, cx, cy, cw, ch)) return 0;

    /* 1. Top toolbar click. */
    if (my >= cy && my < cy + DRAW_TOOLBAR_H) {
        for (int i = 0; i < DRAW_BTN_COUNT; i++) {
            int bx, by, bw, bh;
            draw_toolbar_btn_rect(cx, cy, cw, i, &bx, &by, &bw, &bh);
            if (!point_in_rect(mx, my, bx, by, bw, bh)) continue;

            if (i < 8) {
                draw_tool = i;
                draw_dragging = 0;
                draw_set_status_pair("Tool: ", draw_tool_names[i]);
            } else if (i == 8) {
                draw_size = draw_size == 1 ? 3 : (draw_size == 3 ? 5 : 1);
                str_copy(draw_status, "Size: ", sizeof(draw_status));
                append_u32(draw_status, sizeof(draw_status), (u32)draw_size);
                append_str(draw_status, sizeof(draw_status), "px");
            } else if (i == 9) {
                draw_filled = !draw_filled;
                str_copy(draw_status, draw_filled ? "Shapes: Filled" : "Shapes: Outline",
                         sizeof(draw_status));
            } else if (i == 10) {
                draw_do_undo();
            } else if (i == 11) {
                draw_push_undo();
                k_memset(draw_canvas, 0, sizeof(draw_canvas));
                draw_dirty = 1;
                draw_dragging = 0;
                str_copy(draw_status, "Canvas cleared", sizeof(draw_status));
            } else if (i == 12) {
                app_draw_save_bmp();
            }
            return 1;
        }
        return 1;
    }

    /* 2. Bottom palette strip click. */
    if (my >= cy + ch - DRAW_PALETTE_H) {
        for (int i = 0; i < DRAW_PALETTE_COUNT; i++) {
            int sx, sy, sw, sh;
            draw_swatch_rect(cx, cy, cw, ch, i, &sx, &sy, &sw, &sh);
            if (point_in_rect(mx, my, sx, sy - 2, sw + 1, sh + 4)) {
                draw_color = (u8)i;
                draw_set_status_pair("Color: ", draw_color_names[i]);
                return 1;
            }
        }
        return 1;
    }

    /* 3. Canvas hit -> returns 2 so kernel.c enters drag_mode = 4. */
    int px = 0, py = 0;
    if (draw_map_canvas(cx, cy, cw, ch, mx, my, 0, &px, &py)) {
        if (draw_tool == DRAW_TOOL_PICK) {
            u8 picked = draw_canvas[py * DRAW_W + px];
            if (picked >= DRAW_PALETTE_COUNT) picked = 0;
            draw_color = picked;
            draw_dragging = 0;
            draw_set_status_pair("Picked ", draw_color_names[picked]);
            return 2;
        }
        if (draw_tool == DRAW_TOOL_FILL) {
            if (draw_canvas[py * DRAW_W + px] != draw_color) {
                draw_push_undo();
                draw_flood_fill(px, py, draw_color);
                draw_dirty = 1;
                str_copy(draw_status, "Filled region", sizeof(draw_status));
            }
            draw_dragging = 0;
            return 2;
        }
        if (draw_tool == DRAW_TOOL_PEN) {
            draw_push_undo();
            draw_plot_brush(px, py, draw_color, 0);
            draw_last_x = px;
            draw_last_y = py;
            draw_dirty = 1;
            draw_dragging = 1;
            return 2;
        }
        if (draw_tool == DRAW_TOOL_BRUSH) {
            draw_push_undo();
            draw_plot_brush(px, py, draw_color, (draw_size + 1) / 2);
            draw_last_x = px;
            draw_last_y = py;
            draw_dirty = 1;
            draw_dragging = 1;
            return 2;
        }
        if (draw_tool == DRAW_TOOL_ERASE) {
            draw_push_undo();
            draw_plot_brush(px, py, 0, (draw_size + 1) / 2);
            draw_last_x = px;
            draw_last_y = py;
            draw_dirty = 1;
            draw_dragging = 1;
            return 2;
        }
        /* Line, Rect, Circle: begin rubberband drag. */
        draw_x0 = draw_x1 = px;
        draw_y0 = draw_y1 = py;
        draw_dragging = 1;
        return 2;
    }

    return 1;
}

static void app_draw_drag(struct Window *w, int cx, int cy, int cw, int ch, int mx, int my)
{
    (void)w;
    if (!draw_inited) return;

    int nx = 0, ny = 0;
    draw_map_canvas(cx, cy, cw, ch, mx, my, 1, &nx, &ny);

    if (draw_tool == DRAW_TOOL_PICK) {
        u8 picked = draw_canvas[ny * DRAW_W + nx];
        if (picked >= DRAW_PALETTE_COUNT) picked = 0;
        draw_color = picked;
        draw_set_status_pair("Picked ", draw_color_names[picked]);
        return;
    }
    if (!draw_dragging) return;

    if (draw_tool == DRAW_TOOL_PEN) {
        draw_line_impl(draw_last_x, draw_last_y, nx, ny, draw_color, 0);
        draw_last_x = nx;
        draw_last_y = ny;
        draw_dirty = 1;
    } else if (draw_tool == DRAW_TOOL_BRUSH) {
        draw_line_impl(draw_last_x, draw_last_y, nx, ny, draw_color, (draw_size + 1) / 2);
        draw_last_x = nx;
        draw_last_y = ny;
        draw_dirty = 1;
    } else if (draw_tool == DRAW_TOOL_ERASE) {
        draw_line_impl(draw_last_x, draw_last_y, nx, ny, 0, (draw_size + 1) / 2);
        draw_last_x = nx;
        draw_last_y = ny;
        draw_dirty = 1;
    } else if (draw_tool == DRAW_TOOL_LINE || draw_tool == DRAW_TOOL_RECT ||
               draw_tool == DRAW_TOOL_CIRCLE) {
        draw_x1 = nx;
        draw_y1 = ny;
    }
}

static void app_draw_release(void)
{
    if (!draw_dragging) return;

    if (draw_tool == DRAW_TOOL_LINE) {
        draw_push_undo();
        draw_line_impl(draw_x0, draw_y0, draw_x1, draw_y1, draw_color, draw_size / 2);
        draw_dirty = 1;
    } else if (draw_tool == DRAW_TOOL_RECT) {
        draw_push_undo();
        draw_rect_impl(draw_x0, draw_y0, draw_x1, draw_y1, draw_color, draw_filled, draw_size / 2);
        draw_dirty = 1;
    } else if (draw_tool == DRAW_TOOL_CIRCLE) {
        draw_push_undo();
        int dx = draw_x1 - draw_x0;
        int dy = draw_y1 - draw_y0;
        int r = draw_isqrt(dx * dx + dy * dy);
        draw_circle_impl(draw_x0, draw_y0, r, draw_color, draw_filled);
        draw_dirty = 1;
    }
    draw_dragging = 0;
}

static int app_draw_key(int key)
{
    if (!draw_inited) app_draw_init();

    if (key >= '1' && key <= '8') {
        draw_tool = key - '1';
        draw_dragging = 0;
        draw_set_status_pair("Tool: ", draw_tool_names[draw_tool]);
        return 1;
    }
    if (key == '[') {
        draw_size = draw_size == 5 ? 3 : 1;
        str_copy(draw_status, "Size: ", sizeof(draw_status));
        append_u32(draw_status, sizeof(draw_status), (u32)draw_size);
        append_str(draw_status, sizeof(draw_status), "px");
        return 1;
    }
    if (key == ']') {
        draw_size = draw_size == 1 ? 3 : 5;
        str_copy(draw_status, "Size: ", sizeof(draw_status));
        append_u32(draw_status, sizeof(draw_status), (u32)draw_size);
        append_str(draw_status, sizeof(draw_status), "px");
        return 1;
    }
    if (key == 'f' || key == 'F') {
        draw_filled = !draw_filled;
        str_copy(draw_status, draw_filled ? "Shapes: Filled" : "Shapes: Outline",
                 sizeof(draw_status));
        return 1;
    }
    if (key == 'c' || key == 'C') {
        draw_push_undo();
        k_memset(draw_canvas, 0, sizeof(draw_canvas));
        draw_dirty = 1;
        draw_dragging = 0;
        str_copy(draw_status, "Canvas cleared", sizeof(draw_status));
        return 1;
    }
    if (key == ',' || key == '.') {
        int next = (int)draw_color + (key == ',' ? DRAW_PALETTE_COUNT - 1 : 1);
        draw_color = (u8)(next % DRAW_PALETTE_COUNT);
        draw_set_status_pair("Color: ", draw_color_names[draw_color]);
        return 1;
    }
    if (key == 26) { /* Ctrl+Z: undo/redo toggle */
        draw_do_undo();
        return 1;
    }
    if (key == 19) { /* Ctrl+S: save RLE8 BMP */
        app_draw_save_bmp();
        return 1;
    }
    if (key == 15) { /* Ctrl+O: open saved BMP in Files */
        int node = draw_last_path[0] ? fs_resolve(draw_last_path) : -1;
        if (node < 0 || !fs_is_file(node)) {
            char latest[64];
            node = draw_find_latest_bmp(latest, sizeof(latest));
            if (node >= 0) str_copy(draw_last_path, latest, sizeof(draw_last_path));
        }
        if (node >= 0 && fs_is_file(node)) {
            files_open_item(node);
            str_copy(draw_status, "Opened in Files", sizeof(draw_status));
        } else {
            str_copy(draw_status, "No saved BMP (press Ctrl+S)", sizeof(draw_status));
        }
        return 1;
    }
    if (key == 12) { /* Ctrl+L: reload saved BMP back onto canvas */
        if (draw_last_path[0] && fs_resolve(draw_last_path) >= 0) {
            app_draw_load_bmp(draw_last_path);
        } else {
            char latest[64];
            if (draw_find_latest_bmp(latest, sizeof(latest)) >= 0) {
                app_draw_load_bmp(latest);
            } else {
                str_copy(draw_status, "No saved BMP to reload", sizeof(draw_status));
            }
        }
        return 1;
    }
    if (key == KEY_ESC && draw_dragging) {
        draw_dragging = 0;
        str_copy(draw_status, "Cancelled", sizeof(draw_status));
        return 1;
    }
    return 0;
}
