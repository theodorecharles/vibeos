#ifndef VIBE_ART_GFX_H
#define VIBE_ART_GFX_H

/* Shared 640x360 software framebuffer, crisp 5x7 font, studio UI widgets,
 * integer math, 24-bit BMP read/write, and PCM WAV export for VibeOS
 * native x86-64 ELF64 ArtCraft Creative Suite applications.
 * Freestanding C99 / C++17 compatible; requires zero host libc and zero
 * kernel RAM beyond the standard VIBE_CANVAS surface. */

#include "vibe.h"

#define AG_W 640
#define AG_H 360

/* ArtCraft Dark Studio palette */
#define AG_BG       0x10141du
#define AG_PANEL    0x181f2du
#define AG_PANEL2   0x212a3du
#define AG_WELL     0x0b0f17u
#define AG_BORDER   0x2e3a54u
#define AG_BORDER2  0x47597eu
#define AG_TEXT     0xe8eef8u
#define AG_MUTED    0x8899b4u
#define AG_ACCENT   0x38bdf8u
#define AG_ACCENT2  0xa855f7u
#define AG_OK       0x22c55eu
#define AG_WARN     0xf59e0bu
#define AG_DANGER   0xef4444u

static unsigned *ag_fb = (unsigned *)0;
static unsigned char *ag_io_scratch = (unsigned char *)0;

static inline int ag_abs(int v) { return v < 0 ? -v : v; }
static inline int ag_min(int a, int b) { return a < b ? a : b; }
static inline int ag_max(int a, int b) { return a > b ? a : b; }
static inline int ag_clamp(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline unsigned ag_rgb(int r, int g, int b) {
    r = ag_clamp(r, 0, 255);
    g = ag_clamp(g, 0, 255);
    b = ag_clamp(b, 0, 255);
    return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

static inline unsigned ag_blend(unsigned dst, unsigned src, int a) {
    if (a <= 0) return dst;
    if (a >= 255) return src & 0xffffffu;
    int ia = 255 - a;
    int r = ((((int)(src >> 16) & 255) * a) + (((int)(dst >> 16) & 255) * ia)) >> 8;
    int g = ((((int)(src >> 8) & 255) * a) + (((int)(dst >> 8) & 255) * ia)) >> 8;
    int b = ((((int)src & 255) * a) + (((int)dst & 255) * ia)) >> 8;
    return ag_rgb(r, g, b);
}

static inline unsigned ag_hsv(int h, int s, int v) {
    h %= 360;
    if (h < 0) h += 360;
    s = ag_clamp(s, 0, 255);
    v = ag_clamp(v, 0, 255);
    if (s == 0) return ag_rgb(v, v, v);
    int region = h / 60;
    int rem = ((h % 60) * 255) / 60;
    int p = (v * (255 - s)) >> 8;
    int q = (v * (255 - ((s * rem) >> 8))) >> 8;
    int t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
    switch (region) {
    case 0: return ag_rgb(v, t, p);
    case 1: return ag_rgb(q, v, p);
    case 2: return ag_rgb(p, v, t);
    case 3: return ag_rgb(p, q, v);
    case 4: return ag_rgb(t, p, v);
    default: return ag_rgb(v, p, q);
    }
}

static inline unsigned ag_isqrt(unsigned n) {
    unsigned res = 0u, bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0u) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

/* Quarter-wave sine table (0..90 deg) scaled to 0..256 */
static const unsigned short ag_sin_q[91] = {
      0,   4,   9,  13,  18,  22,  27,  31,  36,  40,
     44,  49,  53,  58,  62,  66,  71,  75,  79,  83,
     88,  92,  96, 100, 104, 108, 112, 116, 120, 124,
    128, 132, 136, 139, 143, 147, 150, 154, 158, 161,
    165, 168, 171, 175, 178, 181, 184, 187, 190, 193,
    196, 199, 202, 204, 207, 210, 212, 215, 217, 219,
    222, 224, 226, 228, 230, 232, 234, 236, 237, 239,
    241, 242, 243, 245, 246, 247, 248, 249, 250, 251,
    252, 253, 254, 254, 255, 255, 255, 256, 256, 256,
    256
};

static inline int ag_sin256(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    if (deg <= 90) return (int)ag_sin_q[deg];
    if (deg <= 180) return (int)ag_sin_q[180 - deg];
    if (deg <= 270) return -(int)ag_sin_q[deg - 180];
    return -(int)ag_sin_q[360 - deg];
}

static inline int ag_cos256(int deg) {
    return ag_sin256(deg + 90);
}

static inline int ag_init(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    long rc = vibe_canvas();
    if (rc < 0) return (int)rc;
    return 0;
}

static inline int ag_present(void) {
    long rc = vibe_canvas_blit(0, 0, AG_W, AG_H, ag_fb);
    if (rc < 0) return (int)rc;
    return (int)vibe_show();
}

static inline void ag_clear(unsigned rgb) {
    rgb &= 0xffffffu;
    for (int i = 0; i < AG_W * AG_H; ++i) ag_fb[i] = rgb;
}

static inline void ag_px(int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)AG_W && (unsigned)y < (unsigned)AG_H)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline unsigned ag_getpx(int x, int y) {
    if ((unsigned)x < (unsigned)AG_W && (unsigned)y < (unsigned)AG_H)
        return ag_fb[y * AG_W + x];
    return 0u;
}

static inline void ag_px_a(int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)AG_W && (unsigned)y < (unsigned)AG_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static inline void ag_rect(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, 0), y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, AG_W), y1 = ag_min(y + h, AG_H);
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static inline void ag_rect_a(int x, int y, int w, int h, unsigned rgb, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (a >= 255) { ag_rect(x, y, w, h, rgb); return; }
    int x0 = ag_max(x, 0), y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, AG_W), y1 = ag_min(y + h, AG_H);
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static inline void ag_frame(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    ag_rect(x, y, w, 1, rgb);
    ag_rect(x, y + h - 1, w, 1, rgb);
    ag_rect(x, y, 1, h, rgb);
    ag_rect(x + w - 1, y, 1, h, rgb);
}

static inline void ag_panel(int x, int y, int w, int h, unsigned bg, unsigned border) {
    ag_rect(x, y, w, h, bg);
    ag_frame(x, y, w, h, border);
}

static inline void ag_grad_h(int x, int y, int w, int h, unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    for (int i = 0; i < w; ++i) {
        int a = w > 1 ? (i * 255) / (w - 1) : 0;
        ag_rect(x + i, y, 1, h, ag_blend(c0, c1, a));
    }
}

static inline void ag_grad_v(int x, int y, int w, int h, unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; ++j) {
        int a = h > 1 ? (j * 255) / (h - 1) : 0;
        ag_rect(x, y + j, w, 1, ag_blend(c0, c1, a));
    }
}

static inline void ag_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ag_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static inline void ag_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { ag_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
    }
}

static inline void ag_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { ag_px(cx, cy, rgb); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        ag_px(cx + x, cy + y, rgb); ag_px(cx + y, cy + x, rgb);
        ag_px(cx - y, cy + x, rgb); ag_px(cx - x, cy + y, rgb);
        ag_px(cx - x, cy - y, rgb); ag_px(cx - y, cy - x, rgb);
        ag_px(cx + y, cy - x, rgb); ag_px(cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static inline void ag_thick_line(int x0, int y0, int x1, int y1, int r, unsigned rgb) {
    if (r <= 1) { ag_line(x0, y0, x1, y1, rgb); return; }
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ag_fill_circle(x0, y0, r, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static inline void ag_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    for (int y = ag_max(y0, 0); y <= ag_min(y2, AG_H - 1); ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, 0), xb = ag_min(bx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = xa; x <= xb; ++x) row[x] = rgb & 0xffffffu;
    }
}

/* Crisp 5x7 ASCII font (chars 32..126), 5 columns of 7-bit bitmasks (LSB=top) */
static const unsigned char ag_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5f,0x00,0x00},
    {0x00,0x07,0x00,0x07,0x00}, {0x14,0x7f,0x14,0x7f,0x14},
    {0x24,0x2a,0x7f,0x2a,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1c,0x22,0x41,0x00}, {0x00,0x41,0x22,0x1c,0x00},
    {0x14,0x08,0x3e,0x08,0x14}, {0x08,0x08,0x3e,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08},
    {0x00,0x60,0x60,0x00,0x00}, {0x20,0x10,0x08,0x04,0x02},
    {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
    {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e},
    {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3e}, {0x7e,0x11,0x11,0x11,0x7e},
    {0x7f,0x49,0x49,0x49,0x36}, {0x3e,0x41,0x41,0x41,0x22},
    {0x7f,0x41,0x41,0x22,0x1c}, {0x7f,0x49,0x49,0x49,0x41},
    {0x7f,0x09,0x09,0x09,0x01}, {0x3e,0x41,0x49,0x49,0x7a},
    {0x7f,0x08,0x08,0x08,0x7f}, {0x00,0x41,0x7f,0x41,0x00},
    {0x20,0x40,0x41,0x3f,0x01}, {0x7f,0x08,0x14,0x22,0x41},
    {0x7f,0x40,0x40,0x40,0x40}, {0x7f,0x02,0x0c,0x02,0x7f},
    {0x7f,0x04,0x08,0x10,0x7f}, {0x3e,0x41,0x41,0x41,0x3e},
    {0x7f,0x09,0x09,0x09,0x06}, {0x3e,0x41,0x51,0x21,0x5e},
    {0x7f,0x09,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7f,0x01,0x01}, {0x3f,0x40,0x40,0x40,0x3f},
    {0x1f,0x20,0x40,0x20,0x1f}, {0x3f,0x40,0x38,0x40,0x3f},
    {0x63,0x14,0x08,0x14,0x63}, {0x07,0x08,0x70,0x08,0x07},
    {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7f,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7f,0x00},
    {0x04,0x02,0x01,0x02,0x04}, {0x40,0x40,0x40,0x40,0x40},
    {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
    {0x7f,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20},
    {0x38,0x44,0x44,0x48,0x7f}, {0x38,0x54,0x54,0x54,0x18},
    {0x08,0x7e,0x09,0x01,0x02}, {0x0c,0x52,0x52,0x52,0x3e},
    {0x7f,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7d,0x40,0x00},
    {0x20,0x40,0x44,0x3d,0x00}, {0x7f,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7f,0x40,0x00}, {0x7c,0x04,0x18,0x04,0x78},
    {0x7c,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38},
    {0x7c,0x14,0x14,0x14,0x08}, {0x08,0x14,0x14,0x18,0x7c},
    {0x7c,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3f,0x44,0x40,0x20}, {0x3c,0x40,0x40,0x20,0x7c},
    {0x1c,0x20,0x40,0x20,0x1c}, {0x3c,0x40,0x30,0x40,0x3c},
    {0x44,0x28,0x10,0x28,0x44}, {0x0c,0x50,0x50,0x50,0x3c},
    {0x44,0x64,0x54,0x4c,0x44}, {0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x7f,0x00,0x00}, {0x00,0x41,0x36,0x08,0x00},
    {0x08,0x04,0x08,0x10,0x08}
};

static inline void ag_char(int x, int y, char ch, unsigned rgb, int scale) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126 || scale < 1) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                if (scale == 1) ag_px(x + i, y + j, rgb);
                else ag_rect(x + i * scale, y + j * scale, scale, scale, rgb);
            }
        }
    }
}

static inline void ag_text_s(int x, int y, const char *s, unsigned rgb, int scale) {
    if (!s || scale < 1) return;
    int step = 6 * scale;
    while (*s) {
        ag_char(x, y, *s++, rgb, scale);
        x += step;
    }
}

static inline void ag_text(int x, int y, const char *s, unsigned rgb) {
    ag_text_s(x, y, s, rgb, 1);
}

static inline void ag_text_clip(int x, int y, int max_w, const char *s, unsigned rgb) {
    if (!s || max_w < 6) return;
    int x_end = x + max_w - 5;
    while (*s && x <= x_end) {
        ag_char(x, y, *s++, rgb, 1);
        x += 6;
    }
}

static inline int ag_slen(const char *s) {
    int n = 0;
    while (s && s[n]) ++n;
    return n;
}

static inline int ag_streq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static inline void ag_scpy(char *dst, const char *src, int cap) {
    if (cap <= 0) return;
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
}

static inline int ag_int_str(char *out, long v) {
    char tmp[24];
    int n = 0, neg = 0;
    unsigned long u;
    if (v < 0) { neg = 1; u = (unsigned long)(-(v + 1)) + 1ul; }
    else u = (unsigned long)v;
    do { tmp[n++] = (char)('0' + (u % 10ul)); u /= 10ul; } while (u);
    int k = 0;
    if (neg) out[k++] = '-';
    while (n > 0) out[k++] = tmp[--n];
    out[k] = 0;
    return k;
}

static inline void ag_text_int(int x, int y, long v, unsigned rgb) {
    char buf[24];
    ag_int_str(buf, v);
    ag_text(x, y, buf, rgb);
}

/* Studio Chrome & Immediate-Mode Widgets */
static inline int ag_hit(int mx, int my, int x, int y, int w, int h) {
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

static inline void ag_topbar(const char *app_name, const char *subtitle, const char *status) {
    ag_grad_h(0, 0, AG_W, 24, 0x161d2bu, 0x1e2840u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, app_name, AG_TEXT);
    int x = 14 + ag_slen(app_name) * 6 + 10;
    if (subtitle && subtitle[0]) ag_text(x, 8, subtitle, AG_MUTED);
    if (status && status[0]) {
        int sw = ag_slen(status) * 6;
        ag_panel(AG_W - sw - 16, 4, sw + 10, 16, AG_WELL, AG_BORDER);
        ag_text(AG_W - sw - 11, 8, status, AG_ACCENT);
    }
}

static inline void ag_statusbar(const char *left, const char *right) {
    ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
    if (left) ag_text_clip(8, AG_H - 12, AG_W - 140, left, AG_MUTED);
    if (right) {
        int rw = ag_slen(right) * 6;
        ag_text(AG_W - rw - 8, AG_H - 12, right, AG_TEXT);
    }
}

static inline int ag_button(int x, int y, int w, int h, const char *label,
                            int active, unsigned accent, int clicked, int mx, int my) {
    unsigned bg = active ? ag_blend(AG_PANEL2, accent, 90) : AG_PANEL2;
    unsigned bd = active ? accent : AG_BORDER;
    unsigned fg = active ? 0xffffffu : AG_TEXT;
    ag_panel(x, y, w, h, bg, bd);
    if (active) ag_rect(x + 1, y + 1, w - 2, 2, accent);
    int lw = ag_slen(label) * 6;
    int tx = x + (w - lw) / 2;
    int ty = y + (h - 7) / 2;
    if (tx < x + 3) tx = x + 3;
    ag_text_clip(tx, ty, w - 6, label, fg);
    return clicked && ag_hit(mx, my, x, y, w, h);
}

static inline int ag_slider(int x, int y, int w, int h, const char *label,
                            int *val, int vmin, int vmax, int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (x + 2), 0, ag_max(w - 4, 1));
        int nv = vmin + (rel * (vmax - vmin)) / ag_max(w - 4, 1);
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int pct = (vmax > vmin) ? ((v - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (pct > 0) ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, AG_ACCENT, 140));
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, AG_ACCENT);
    if (label) ag_text_clip(x + 5, y + (h - 7) / 2, w - 34, label, AG_TEXT);
    char num[16];
    ag_int_str(num, v);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, y + (h - 7) / 2, num, AG_TEXT);
    return changed;
}

static inline int ag_swatch(int x, int y, int sz, unsigned rgb, int selected,
                            int clicked, int mx, int my) {
    ag_rect(x, y, sz, sz, rgb);
    ag_frame(x, y, sz, sz, selected ? 0xffffffu : AG_BORDER);
    if (selected && sz >= 6) ag_frame(x + 1, y + 1, sz - 2, sz - 2, 0x000000u);
    return clicked && ag_hit(mx, my, x, y, sz, sz);
}

/* Save any canvas rectangle as a valid 24-bit uncompressed BMP (auto-scaled
 * to fit <= 160x120 = 57,654 bytes, strictly within VIBE_IO_MAX = 65536). */
static inline void ag_wr16(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
}
static inline void ag_wr32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}
static inline unsigned ag_rd16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}
static inline unsigned ag_rd32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static inline long ag_save_bmp_region(const char *path, int sx, int sy, int sw, int sh) {
    if (!ag_fb || !ag_io_scratch || sw <= 0 || sh <= 0) return -VIBE_EINVAL;
    int ow = sw, oh = sh;
    if (ow > 160) { oh = (oh * 160) / ow; ow = 160; }
    if (oh > 120) { ow = (ow * 120) / oh; oh = 120; }
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    unsigned stride = ((unsigned)ow * 3u + 3u) & ~3u;
    unsigned pix_bytes = stride * (unsigned)oh;
    unsigned total = 54u + pix_bytes;
    if (total > 65536u) return -VIBE_ENOSPC;
    for (unsigned i = 0; i < 54u; ++i) ag_io_scratch[i] = 0;
    ag_io_scratch[0] = 'B'; ag_io_scratch[1] = 'M';
    ag_wr32(ag_io_scratch + 2, total);
    ag_wr32(ag_io_scratch + 10, 54u);
    ag_wr32(ag_io_scratch + 14, 40u);
    ag_wr32(ag_io_scratch + 18, (unsigned)ow);
    ag_wr32(ag_io_scratch + 22, (unsigned)oh);
    ag_wr16(ag_io_scratch + 26, 1u);
    ag_wr16(ag_io_scratch + 28, 24u);
    ag_wr32(ag_io_scratch + 34, pix_bytes);
    for (int y = 0; y < oh; ++y) {
        int src_y = ag_clamp(sy + (y * sh) / oh, 0, AG_H - 1);
        unsigned char *row = ag_io_scratch + 54u + (unsigned)(oh - 1 - y) * stride;
        for (int x = 0; x < ow; ++x) {
            int src_x = ag_clamp(sx + (x * sw) / ow, 0, AG_W - 1);
            unsigned px = ag_fb[src_y * AG_W + src_x];
            row[x * 3 + 0] = (unsigned char)(px & 0xffu);
            row[x * 3 + 1] = (unsigned char)((px >> 8) & 0xffu);
            row[x * 3 + 2] = (unsigned char)((px >> 16) & 0xffu);
        }
        for (unsigned p = (unsigned)ow * 3u; p < stride; ++p) row[p] = 0;
    }
    return vibe_save_file(path, ag_io_scratch, total);
}

/* Load a 24-bit uncompressed BMP into dst[dst_w * dst_h] (nearest scaled). */
static inline long ag_load_bmp_24(const char *path, unsigned *dst, int dst_w, int dst_h) {
    if (!ag_io_scratch || !dst || dst_w <= 0 || dst_h <= 0) return -VIBE_EINVAL;
    long n = vibe_read_file(path, ag_io_scratch, 65536u);
    if (n < 54) return n < 0 ? n : -VIBE_EINVAL;
    if (ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') return -VIBE_EINVAL;
    unsigned off = ag_rd32(ag_io_scratch + 10);
    int bw = (int)ag_rd32(ag_io_scratch + 18);
    int bh = (int)ag_rd32(ag_io_scratch + 22);
    unsigned bpp = ag_rd16(ag_io_scratch + 28);
    unsigned comp = ag_rd32(ag_io_scratch + 30);
    int top_down = 0;
    if (bh < 0) { top_down = 1; bh = -bh; }
    if (bw <= 0 || bh <= 0 || bpp != 24u || comp != 0u) return -VIBE_EINVAL;
    unsigned stride = ((unsigned)bw * 3u + 3u) & ~3u;
    if (off + stride * (unsigned)bh > (unsigned)n) return -VIBE_EINVAL;
    for (int y = 0; y < dst_h; ++y) {
        int sy = (y * bh) / dst_h;
        int row_idx = top_down ? sy : (bh - 1 - sy);
        const unsigned char *row = ag_io_scratch + off + (unsigned)row_idx * stride;
        for (int x = 0; x < dst_w; ++x) {
            int sx = (x * bw) / dst_w;
            dst[y * dst_w + x] = ((unsigned)row[sx * 3 + 2] << 16) |
                                 ((unsigned)row[sx * 3 + 1] << 8) |
                                 (unsigned)row[sx * 3 + 0];
        }
    }
    return n;
}

/* Save unsigned 8-bit mono PCM WAV (<= 65492 samples) to VibeFS. */
static inline long ag_save_wav_u8(const char *path, const unsigned char *pcm,
                                  unsigned count, unsigned sample_rate) {
    if (!ag_io_scratch || !pcm || count > 65492u) return -VIBE_EINVAL;
    unsigned total = 44u + count;
    unsigned char *h = ag_io_scratch;
    h[0]='R'; h[1]='I'; h[2]='F'; h[3]='F';
    ag_wr32(h + 4, total - 8u);
    h[8]='W'; h[9]='A'; h[10]='V'; h[11]='E';
    h[12]='f'; h[13]='m'; h[14]='t'; h[15]=' ';
    ag_wr32(h + 16, 16u);
    ag_wr16(h + 20, 1u);
    ag_wr16(h + 22, 1u);
    ag_wr32(h + 24, sample_rate);
    ag_wr32(h + 28, sample_rate);
    ag_wr16(h + 32, 1u);
    ag_wr16(h + 34, 8u);
    h[36]='d'; h[37]='a'; h[38]='t'; h[39]='a';
    ag_wr32(h + 40, count);
    for (unsigned i = 0; i < count; ++i) h[44u + i] = pcm[i];
    return vibe_save_file(path, h, total);
}

#endif
