#ifndef VIBEOS_BROWSER_FONT_INC
#define VIBEOS_BROWSER_FONT_INC

/* A validated UTF-8 scalar advances once, independent of its byte length.
 * Bad input advances one byte. The caller can always progress on hostile
 * or truncated text even when a display record splits a UTF-8 sequence. */
static unsigned web_codepoint(const char *s, unsigned remain, unsigned *consumed)
{
    *consumed = remain != 0;
    if (!remain) return 0;
    unsigned lead = (u8)*s;
    if (lead < 0x80) return lead;
    if (lead < 0xc2 || lead > 0xf4) return 0xfffd;
    unsigned count = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    if (count > remain) return 0xfffd;
    unsigned cp = lead & (0x7f >> count);
    for (unsigned i = 1; i < count; ++i) {
        unsigned tail = (u8)s[i];
        if ((tail & 0xc0) != 0x80) return 0xfffd;
        cp = (cp << 6) | (tail & 63);
    }
    if (cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000) ||
        (count == 3 && cp < 0x800) || (count == 4 && cp < 0x10000)) return 0xfffd;
    *consumed = count;
    return cp;
}

/* Keep advances in lockstep with the LibWeb worker's line breaking. */
static int web_advance(unsigned cp, int size, int flags)
{
    if ((unsigned)size > 256 || (cp >= 0x0300 && cp <= 0x036f) ||
        (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x202a && cp <= 0x202e) ||
        (cp >= 0x2060 && cp <= 0x206f) || (cp >= 0xfe00 && cp <= 0xfe0f) ||
        cp == 0xfeff) return 0;
    unsigned units = 8;
    if (!(flags & 8)) {
        if (cp == 0xa0) units = 4;
        else if (cp >= ' ' && cp < 127) {
            static const u8 advances[] = {
                4,4,8,8,8,10,8,4,6,6,8,8,4,8,4,8,
                8,8,8,8,8,8,8,8,8,8,4,4,8,8,8,8,
                10,8,8,8,8,8,8,8,8,4,8,8,8,10,8,8,
                8,8,8,8,8,8,8,10,8,8,8,6,8,6,8,8,
                4,8,8,8,8,8,6,8,8,4,4,8,4,10,8,8,
                8,8,8,8,6,8,8,10,8,8,8,6,4,6,8
            };
            _Static_assert(sizeof advances == 95, "one advance per ASCII scalar");
            units = advances[cp - ' '];
        }
    }
    return (size * units + 6) / 12;
}

/* Resample the desktop's 4-bit coverage masks in glyph space. */
static unsigned web_sample(const u32 *glyph, unsigned x, unsigned y)
{
    if (x >= FONT_W || y >= FONT_H) return 0;
    return glyph[y] >> (28 - x * 4) & 15;
}

static void web_fallback_glyph(int x, int y, unsigned cp, int size, int flags, u32 ink)
{
    int w = web_advance(cp, size, flags);
    if (!w || cp == ' ' || cp == 0xa0 || x >= clip_right || y >= clip_bottom ||
        x <= clip_x - w || y <= clip_y - size) return;
    if (cp < ' ' || cp > '~') cp = '?';
    const u32 *glyph = font_glyphs[cp - ' '];
    for (int dy = 0; dy < size; ++dy) {
        if (y + dy < clip_y || y + dy >= clip_bottom) continue;
        int sy = (2 * dy + 1) * FONT_H * 128 / size - 128;
        int row = sy >> 8, ry = sy & 255;
        int slant = (flags & 2) ? (size / 2 - dy) / 6 : 0;
        for (int dx = 0; dx < w; ++dx) {
            if (x + dx < clip_x || x + dx >= clip_right) continue;
            int sx = (2 * (dx - slant) + 1) * FONT_W * 128 / w - 128;
            int col = sx >> 8, rx = sx & 255;
            int a = web_sample(glyph, col, row) * (256 - rx) + web_sample(glyph, col + 1, row) * rx;
            int b = web_sample(glyph, col, row + 1) * (256 - rx) + web_sample(glyph, col + 1, row + 1) * rx;
            int alpha = (a * (256 - ry) + b * ry) >> 12;
            alpha = (flags & 1) ? (alpha * 2) : (alpha * 3 / 2 - 40);
            u32 *p = backbuffer + (y + dy) * screen_w + (x + dx);
            if (alpha > 0) *p = alpha >= 255 ? ink : glass_over(*p, ink, alpha);
        }
    }
}

/* The AppFS face uses the original VibeOS desktop's pen strokes. Each
 * normalized 24x36 sample grid stores distance to the stroke contour in
 * 1/64 design units. This keeps headings smooth without storing a bitmap
 * at every CSS size. A missing, damaged or unaddressable font falls back
 * to the built-in 8x12 face. Temporary masks share the same E820 region. */
struct WebFace {
    u32 magic, count;
    struct WebLetter { u32 cp; u8 field[36][24]; } letters[1024];
    struct WebMask { u32 key; u8 opacity[32][32]; } cache[128];
};
_Static_assert(sizeof(struct WebFace) <= 0x100000u, "web font region");
#ifndef WEB_FACE_ADDRESS
#define WEB_FACE_ADDRESS ((struct WebFace *)0x07800000u)
#endif

static struct WebFace *web_face(void)
{
    static struct WebFace *loaded;
    static int attempted;
    if (attempted) return loaded;
    attempted = 1;
    struct WebFace *face = WEB_FACE_ADDRESS;
    AppFile file;
    if (!memory_usable(0x07800000u, 0x07900000u) ||
        !appfs_open("/share/fonts/reader.vf", &file) ||
        !appfs_load(&file, face, __builtin_offsetof(struct WebFace, cache)) ||
        file.size < 8 || face->magic != 0x31464256 || !face->count || face->count > 1024 ||
        file.size != 8 + face->count * sizeof(struct WebLetter) ||
        face->letters[face->count - 1].cp != 0xfffd) return NULL;
    for (unsigned i = 1; i < face->count; ++i)
        if (face->letters[i - 1].cp >= face->letters[i].cp) return NULL;
    k_memset(face->cache, 0, sizeof face->cache);
    return loaded = face;
}

static const struct WebLetter *web_letter(const struct WebFace *face, u32 cp)
{
    unsigned lo = 0, hi = face->count;
    while (lo < hi) {
        unsigned i = (lo + hi) / 2;
        if (face->letters[i].cp < cp) lo = i + 1;
        else hi = i;
    }
    if (lo < face->count && face->letters[lo].cp == cp) return &face->letters[lo];
    /* Unknown scalars use exactly one replacement glyph. */
    return &face->letters[face->count - 1];
}

/* Interpolate at the destination pixel center, with fixed-point texture
 * coordinates. Give bold strokes an extra 0.22 design units on each side. */
static void web_mask_row(const struct WebLetter *glyph, u8 *out, int w, int h, int row, int flags)
{
    int v = (2 * row + 1) * (36 * 128) / h - 128;
    if (v < 0) v = 0;
    if (v > 35 * 256 - 1) v = 35 * 256 - 1;
    int y = v >> 8, fy = v & 255;
    const u8 *a = glyph->field[y], *b = glyph->field[y+1];
    int skew = flags & 2 ? ((h - 1 - row * 2) * 368) / w : 0;
    for (int x = 0; x < w; ++x) {
        int u = (2 * x + 1) * (24 * 128) / w - 128 - skew;
        if (u < -128 || u >= 24 * 256 - 128) { out[x] = 0; continue; }
        if (u < 0) u = 0;
        if (u > 23 * 256 - 1) u = 23 * 256 - 1;
        int i = u >> 8, fx = u & 255;
        int top = a[i] * (256 - fx) + a[i+1] * fx;
        int bottom = b[i] * (256 - fx) + b[i+1] * fx;
        int d = ((top * (256 - fy) + bottom * fy + 32768) >> 16) - (flags & 1 ? 114 : 128);
        int alpha = 128 + d * h / 3;
        out[x] = alpha <= 0 ? 0 : alpha >= 255 ? 255 : alpha;
    }
}

static void web_glyph(int x, int y, unsigned cp, int size, int flags, u32 ink)
{
    if (size <= 0 || size > 256 || cp <= ' ' || cp == 0xa0 || cp > 0x10ffff ||
        x >= clip_right || y >= clip_bottom || x <= clip_x - size || y <= clip_y - size)
        return;
    int combining = cp >= 0x300 && cp <= 0x36f;
    int width = web_advance(combining ? 'n' : cp, size, flags);
    if (!width) return;
    struct WebFace *face = web_face();
    if (!face) { web_fallback_glyph(x, y, cp, size, flags, ink); return; }
    /* Never cover an otherwise legible base with a missing-mark box. */
    if (combining && web_letter(face, cp)->cp != cp) return;
    if (flags & 8) {
        int narrow = web_advance(cp, size, 0);
        if (narrow && narrow < width) { x += (width - narrow) / 2; width = narrow; }
    }
    int left = x < clip_x ? clip_x - x : 0;
    int top = y < clip_y ? clip_y - y : 0;
    int bottom = y + size > clip_bottom ? clip_bottom - y : size;
    int right = x + width > clip_right ? clip_right - x : width;
    if (left >= right || top >= bottom) return;
    const struct WebLetter *glyph = NULL;
    struct WebMask *mask = NULL;
    if (size <= 32) {
        u32 key = cp | ((u32)size << 21) | ((flags & 11u) << 27);
        mask = &face->cache[(cp ^ (flags & 11u) * 53 ^ size * 31) & 127];
        if (mask->key != key) {
            glyph = web_letter(face, cp);
            for (int r = 0; r < size; ++r)
                web_mask_row(glyph, mask->opacity[r], width, size, r, flags);
            mask->key = key;
        }
    } else glyph = web_letter(face, cp);

    for (int row = top; row < bottom; ++row) {
        u8 scratch[256];
        const u8 *alpha = mask ? mask->opacity[row] : scratch;
        if (!mask) web_mask_row(glyph, scratch, width, size, row, flags);
        u32 *dst = backbuffer + (y + row) * screen_w + (x + left);
        for (int i = left; i < right; ++i, ++dst) {
            if (alpha[i] == 255) *dst = ink;
            else if (alpha[i]) *dst = glass_over(*dst, ink, alpha[i]);
        }
    }
}
#endif
