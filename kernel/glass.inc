/*
 * The desktop composites back to front. A pane samples the pixels below it
 * before drawing its own rim, controls and text. Only glass pixels carry the
 * 0x80 marker in XRGB's spare byte on a flattened GPU surface. Isolated
 * GPU layers instead encode premultiplied RGB and remaining transparency.
 */
#define GLASS_MASK 0x80000000u
#define GLASS_SHADOW 10
#define GLASS_DROP 4

static inline u32 glass_mix(u32 a, u32 b, unsigned opacity)
{
    /* Two 16-bit lanes for red/blue, one for green. Opacity is 0..256. */
    unsigned inv = 256 - opacity;
    u32 rb = (a & 0xff00ff) * inv + (b & 0xff00ff) * opacity;
    u32 g = (a & 0xff00) * inv + (b & 0xff00) * opacity;
    return ((rb >> 8) & 0xff00ff) | ((g >> 8) & 0xff00);
}

/* Source-over on a layer. RGB is already premultiplied, so the same mix
 * works as for an opaque desktop. The GPU's layer protocol accepts both
 * XRGB byte conventions (00 and ff) for opaque pixels, reserves fe for
 * cleared texels and stores transparency in the intervening values. */
static inline u32 glass_over(u32 dst, u32 tint, unsigned opacity)
{
    u32 rgb = glass_mix(dst, tint, opacity);
    if (!gpu_paint_layer) return rgb;
    if (!opacity) return dst;
    unsigned transparent = dst >> 24;
    if (transparent == 255) return rgb;
    if (transparent == 254) transparent = 255;
    transparent = transparent * (256 - opacity) >> 8;
    if (transparent > 253) transparent = 253;
    return rgb | (transparent << 24);
}

static void glass_span(int x, int y, int w, u32 tint, unsigned opacity)
{
    if (y < clip_y || y >= clip_bottom) return;
    int end = x + w;
    if (x < clip_x) x = clip_x;
    if (end > clip_right) end = clip_right;
    if (x >= end) return;
    u32 *row = backbuffer + y * screen_w;
    for (int i = x; i < end; i++) row[i] = glass_over(row[i], tint, opacity);
}

/* Pixel-centre distance to the first covered pixel in a rounded corner. */
static int glass_inset(int row, int radius)
{
    if (row >= radius) return 0;
    int x = 0, dy = 2 * (radius - row) - 1;
    while (x < radius) {
        int dx = 2 * (radius - x) - 1;
        if (dx * dx + dy * dy <= 4 * radius * radius) break;
        x++;
    }
    return x;
}

static void glass_button(int x, int y, int w, int h, int radius, u32 tint, unsigned opacity)
{
    if (w <= 0 || h <= 0) return;
    if (x + w <= clip_x || x >= clip_right || y + h <= clip_y || y >= clip_bottom) return;
    for (int row = 0; row < h; row++) {
        int inset = glass_inset(row < h / 2 ? row : h - 1 - row, radius);
        glass_span(x + inset, y + row, w - 2 * inset, tint, opacity);
    }
    int edge = glass_inset(0, radius) + 1;
    glass_span(x + edge, y, w - 2 * edge, 0xffffff, 50);
}

/* The shadow may land on another pane. Keep that pane's GPU tag so its
 * blur and moving reflection continue all the way under the soft edge. */
static inline u32 glass_darken(u32 pixel, unsigned opacity)
{
    if (gpu_paint_layer) return glass_over(pixel, 0x010621, opacity);
    return glass_mix(pixel, 0x010621, opacity) | (pixel & 0xff000000);
}

static void glass_shadow(int x, int y, int w, int h)
{
    if (!setting_shadows || w <= 0 || h <= 0) return;
    static const u8 weight[GLASS_SHADOW] = {80, 65, 50, 38, 28, 20, 13, 8, 4, 2};
    int top = y - GLASS_SHADOW, bottom = y + h + GLASS_DROP + GLASS_SHADOW;
    int left = x > clip_x ? x : clip_x, right = x + w < clip_right ? x + w : clip_right;
    if (top < clip_y) top = clip_y;
    if (bottom > clip_bottom) bottom = clip_bottom;
    for (int py = top; py < bottom; py++) {
        u32 *row = backbuffer + py * screen_w;
        int dy = py - y - h;
        unsigned a = 0;
        if (py < y) a = weight[y - py - 1] / 2;
        else if (dy >= GLASS_DROP) a = weight[dy - GLASS_DROP];
        else if (dy >= 0) a = 112 - dy * 8;
        if (a) {
            for (int i = left; i < right; i++) row[i] = glass_darken(row[i], a);
        }
        /* A separable corner falloff outside the pane. */
        unsigned strength = a ? a * 3 : py < y + 8 ? (unsigned)(128 + (py - y) * 16) : 256u;
        if (strength > 256) strength = 256;
        for (int d = 0; d < GLASS_SHADOW; d++) {
            int l = x - d - 1, r = x + w + d;
            unsigned edge = weight[d] * strength >> 8;
            if (l >= clip_x && l < clip_right) row[l] = glass_darken(row[l], edge);
            if (r >= clip_x && r < clip_right) row[r] = glass_darken(row[r], edge);
        }
    }
}

#define GLASS_COLUMNS ((MAX_SCREEN_W + 3) / 4)

/* One 4x4 box, with the final partial box clamped to the pane. */
static u32 glass_sample(const u32 *src, int w, int h)
{
    u32 rb = 0, g = 0;
    if (w >= 4 && h >= 4) {
        for (int row = 0; row < 4; row++) {
            const u32 *p = src + row * screen_w;
            rb += (p[0] & 0xff00ff) + (p[1] & 0xff00ff) + (p[2] & 0xff00ff) + (p[3] & 0xff00ff);
            g += (p[0] & 0xff00) + (p[1] & 0xff00) + (p[2] & 0xff00) + (p[3] & 0xff00);
        }
    } else {
        for (int row = 0; row < 4; row++) {
            const u32 *p = src + (row < h ? row : h - 1) * screen_w;
            for (int col = 0; col < 4; col++) {
                u32 s = p[col < w ? col : w - 1];
                rb += s & 0xff00ff;
                g += s & 0xff00;
            }
        }
    }
    return ((rb >> 4) & 0xff00ff) | ((g >> 4) & 0xff00);
}

static inline u32 glass_average(u32 a, u32 b)
{
    return (a & b) + (((a ^ b) & 0xfefefe) >> 1);
}

/* The separable blur uses three reduced lines and two filtered output
 * lines, never a full-window copy. The next input line is always read
 * before the in-place upsampling pass can overwrite it. */
static void glass_reduce(u32 *dst, const u32 *src, int w, int h)
{
    u32 prev = glass_sample(src, w, h), curr = prev;
    for (int offset = 0; offset < w; offset += 4) {
        int next = offset + 4;
        u32 future = next < w ? glass_sample(src + next, w - next, h) : curr;
        *dst++ = glass_average(curr, glass_average(prev, future));
        prev = curr;
        curr = future;
    }
}

static void glass_blur(int x, int y, int w, int h, int rt, int rb, u32 tint, unsigned opacity)
{
    static u32 input[3][GLASS_COLUMNS], output[2][GLASS_COLUMNS + 1];
    int columns = (w + 3) / 4;
    u32 *base = backbuffer + y * screen_w + x;
    u32 *a = input[0], *b = input[1], *c = input[2];
    u32 *last = output[0], *next = output[1];
    glass_reduce(b, base, w, h);
    k_memcpy(a, b, columns * sizeof(*a));
    for (int row = 0; row < h + 4; row += 4) {
        if (row + 4 < h) glass_reduce(c, base + (row + 4) * screen_w, w, h - row - 4);
        else k_memcpy(c, b, columns * sizeof(*b));
        for (int i = 0; i < columns; i++)
            next[i] = glass_mix(glass_average(b[i], glass_average(a[i], c[i])), tint, opacity);
        next[columns] = next[columns - 1];
        if (row) {
            for (int j = 0; j < 4 && row - 4 + j < h; j++) {
                int py = row - 4 + j;
                int edge = glass_inset(py, rt) + glass_inset(h - 1 - py, rb);
                u32 *line = base + py * screen_w;
                /* Interpolate between filtered samples with midpoint sums. */
                int left = edge & ~3;
                u32 l = glass_mix(last[left / 4], next[left / 4], j * 64);
                for (int px = left; px < w - edge; px += 4) {
                    int i = px / 4 + 1;
                    u32 r = glass_mix(last[i], next[i], j * 64);
                    u32 m = glass_average(l, r);
                    if (px >= edge && px + 4 <= w - edge) {
                        line[px] = l;
                        line[px + 1] = glass_average(l, m);
                        line[px + 2] = m;
                        line[px + 3] = glass_average(m, r);
                    } else {
                        for (int k = 0; k < 4; k++)
                            if (px + k >= edge && px + k < w - edge)
                                line[px + k] = glass_mix(l, r, k * 64);
                    }
                    l = r;
                }
            }
        }
        u32 *tmp = last; last = next; next = tmp;
        tmp = a; a = b; b = c; c = tmp;
    }
}

static void glass_panel(int x, int y, int w, int h, int rt, int rb, u32 tint, unsigned opacity)
{
    if (w <= 0 || h <= 0) return;
    if (x + w <= clip_x || x >= clip_right || y + h <= clip_y || y >= clip_bottom) return;
    /* The software compositor expands damage to complete panels before
     * sampling. Partial or clipped panels can always use straight alpha. */
    int blur = !desktop_gpu && !gpu_paint_layer && x >= clip_x && y >= clip_y &&
               x + w <= clip_right && y + h <= clip_bottom && w >= 2 * (rt + rb) && h >= rt + rb;
    if (blur) glass_blur(x, y, w, h, rt, rb, tint, opacity);
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < clip_y || py >= clip_bottom) continue;
        int inset = glass_inset(j, rt) + glass_inset(h - 1 - j, rb);
        int left = x + inset, right = x + w - inset;
        if (gpu_paint_layer || (!desktop_gpu && !blur)) {
            glass_span(left, py, right - left, tint, opacity);
        } else if (!blur) {
            int start = left < clip_x ? clip_x : left;
            int end = right > clip_right ? clip_right : right;
            u32 *line = backbuffer + py * screen_w;
            for (int i = start; i < end; i++) line[i] = glass_mix(line[i], tint, opacity) | GLASS_MASK;
        }
        if (j < 7 && rt) glass_span(left, py, right - left, 0xe0faff, j ? 23 - 3 * j : 115);
        if (j == h - 1 && rb) glass_span(left, py, right - left, 0xc9e5ff, 55);
        if (rt || rb) {
            glass_span(left, py, 1, 0xd6f2ff, 80);
            glass_span(right - 1, py, 1, 0xd6f2ff, 52);
        }
    }
}

static void glass_dialog(int x, int y, int w, int h)
{
    glass_shadow(x, y, w, h);
    glass_panel(x, y, w, h, 10, 10, RGB(12, 24, 50), 188);
}
