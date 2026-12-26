/* DesignCraft - Graphic Design, Poster & Brand Palette Studio for VibeOS.
 * Native x86-64 ELF64 graphical application (640x360 software framebuffer).
 * Features 4 professional layout templates, live HSV Color Harmony Engine
 * (5 rules + interactive color wheel + WCAG contrast telemetry + 5-swatch
 * brand palette with #RRGGBB tokens), 4 procedural geometric motifs, Dark/Light
 * base & Grid/Bleed guides, inline headline editor, and real 24-bit BMP &
 * CSS/HEX palette token exports. Freestanding C99, zero host libc. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants & Application State
 * ========================================================================= */

enum TemplateId {
    TMPL_POSTER = 0,
    TMPL_BADGE = 1,
    TMPL_ALBUM = 2,
    TMPL_PRODUCT = 3,
    TMPL_COUNT = 4
};

enum HarmonyRule {
    HARM_COMP = 0,
    HARM_ANALOG = 1,
    HARM_TRIAD = 2,
    HARM_SPLIT = 3,
    HARM_MONO = 4,
    HARM_COUNT = 5
};

enum MotifId {
    MOTIF_WAVES = 0,
    MOTIF_ORBIT = 1,
    MOTIF_BAUHAUS = 2,
    MOTIF_BURST = 3,
    MOTIF_COUNT = 4
};

#define PRESET_COUNT 6
#define HEADLINE_MAX 24

typedef struct {
    int x0, y0, x1, y1;
} ClipBox;

typedef struct {
    int x, y, w, h;
} RectBox;

typedef struct {
    const char *headline;
    const char *subtitle;
    const char *badge_role;
    const char *tag;
} CopyPreset;

static const CopyPreset COPY_PRESETS[PRESET_COUNT] = {
    { "VIBE SYNTHESIS", "GENERATIVE DESIGN SYSTEM", "CREATIVE LEAD", "EDITION 04" },
    { "FUTURE SIGNAL",  "NATIVE 64-BIT ARCHITECTURE", "KEYNOTE SPEAKER", "SUMMIT 26" },
    { "SOLAR ARCHITECT","CHROMATIC BRAND IDENTITY", "ART DIRECTOR", "STUDIO PRO" },
    { "NEON HORIZON",   "DIGITAL SOUND & GRAPHICS", "LIVE PERFORMER", "STEREO LP" },
    { "BAUHAUS 2026",   "FORM COLOR GEOMETRY LAB", "DESIGN FELLOW", "MONOGRAPH" },
    { "QUANTUM PULSE",  "HIGH CONTRAST VISUAL CRAFT", "ALL ACCESS VIP", "SERIES IX" }
};

static const char *const TMPL_NAMES[TMPL_COUNT] = {
    "Tech Poster", "Event Badge", "Album Cover", "Product Card"
};

static const char *const HARM_NAMES[HARM_COUNT] = {
    "Complementary", "Analogous", "Triadic", "Split-Comp", "Monochrome"
};

static const char *const HARM_FORMULAS[HARM_COUNT] = {
    "+0  +180", "-30 +0 +30", "+0 +120 +240", "+0 +150 +210", "TINT / SHADE"
};

static const char *const MOTIF_NAMES[MOTIF_COUNT] = {
    "Geometric Waves", "Orbit Rings", "Bauhaus Blocks", "Radial Burst"
};

static const char *const SWATCH_ROLES[5] = {
    "PRIMARY", "SECOND", "ACCENT", "SURFACE", "GROUND"
};

static const char *const SWATCH_CSS[5] = {
    "brand-primary", "brand-secondary", "brand-accent", "brand-surface", "brand-ground"
};

typedef struct {
    int tmpl;
    int harmony;
    int motif;
    int hue;              /* 0..359 */
    int sat;              /* 0..100 */
    int val;              /* 15..100 */
    int accent_intensity; /* 0..100 */
    int dark_base;        /* 1 = Dark, 0 = Light */
    int show_guides;      /* 1 = Grid/Bleed guides visible */
    int preset_idx;       /* 0..PRESET_COUNT-1 */
    int role_shift;       /* 0..2 rotates primary/secondary/accent */
    int selected_swatch;  /* 0..4 */
    int editing_text;     /* 1 = typing into headline */
    int cursor_on;        /* blinking cursor phase */
    unsigned rng_state;

    char headline[HEADLINE_MAX + 1];
    char status_msg[72];
    char top_badge[24];

    /* Computed 5-swatch palette + ink tokens */
    unsigned pal[5];
    int pal_hue[5];
    unsigned ink;
    unsigned muted_ink;
    int contrast_x10;     /* WCAG contrast ratio * 10 */
} StudioState;

/* =========================================================================
 * Bounded String & Formatting Helpers (Zero libc)
 * ========================================================================= */

typedef struct {
    char *buf;
    unsigned pos;
    unsigned cap;
} StrBuf;

static void sb_init(StrBuf *sb, char *buf, unsigned cap) {
    sb->buf = buf;
    sb->pos = 0;
    sb->cap = cap;
    if (cap > 0) sb->buf[0] = 0;
}

static void sb_putc(StrBuf *sb, char c) {
    if (sb->pos + 1u < sb->cap) {
        sb->buf[sb->pos++] = c;
        sb->buf[sb->pos] = 0;
    }
}

static void sb_puts(StrBuf *sb, const char *s) {
    if (!s) return;
    while (*s && sb->pos + 1u < sb->cap) {
        sb->buf[sb->pos++] = *s++;
    }
    if (sb->cap > 0) sb->buf[sb->pos] = 0;
}

static void sb_put_int(StrBuf *sb, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_puts(sb, tmp);
}

static void fmt_hex_rgb(char out[8], unsigned rgb) {
    static const char hex[] = "0123456789ABCDEF";
    out[0] = '#';
    out[1] = hex[(rgb >> 20) & 15u];
    out[2] = hex[(rgb >> 16) & 15u];
    out[3] = hex[(rgb >> 12) & 15u];
    out[4] = hex[(rgb >> 8) & 15u];
    out[5] = hex[(rgb >> 4) & 15u];
    out[6] = hex[rgb & 15u];
    out[7] = 0;
}

static void sb_put_hex(StrBuf *sb, unsigned rgb) {
    char hx[8];
    fmt_hex_rgb(hx, rgb);
    sb_puts(sb, hx);
}

static void sb_put_rgb_fn(StrBuf *sb, unsigned rgb) {
    sb_puts(sb, "rgb(");
    sb_put_int(sb, (long)((rgb >> 16) & 255u));
    sb_puts(sb, ", ");
    sb_put_int(sb, (long)((rgb >> 8) & 255u));
    sb_puts(sb, ", ");
    sb_put_int(sb, (long)(rgb & 255u));
    sb_putc(sb, ')');
}

static unsigned next_rng(StudioState *st) {
    unsigned x = st->rng_state;
    if (!x) x = 0x243f6a88u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    st->rng_state = x;
    return x;
}

/* =========================================================================
 * Integer Geometry, Trigonometry & Color Math
 * ========================================================================= */

static int wrap_hue(int h) {
    h %= 360;
    if (h < 0) h += 360;
    return h;
}

/* atan(k/32) in degrees for k = 0..32 (accurate within 0.5 deg) */
static const unsigned char ATAN_LUT[33] = {
     0,  2,  4,  5,  7,  9, 11, 12,
    14, 16, 17, 19, 21, 22, 24, 25,
    27, 28, 29, 31, 32, 33, 34, 36,
    37, 38, 39, 40, 41, 42, 43, 44, 45
};

/* Returns angle in 0..359 deg from +x axis toward +y axis. */
static int atan2_deg(int y, int x) {
    if (x == 0 && y == 0) return 0;
    int ax = ag_abs(x), ay = ag_abs(y);
    int a;
    if (ax >= ay) {
        int idx = (ay * 32 + ax / 2) / ax;
        if (idx > 32) idx = 32;
        a = (int)ATAN_LUT[idx];
    } else {
        int idx = (ax * 32 + ay / 2) / ay;
        if (idx > 32) idx = 32;
        a = 90 - (int)ATAN_LUT[idx];
    }
    int deg;
    if (x >= 0 && y >= 0) deg = a;
    else if (x < 0 && y >= 0) deg = 180 - a;
    else if (x < 0 && y < 0) deg = 180 + a;
    else deg = 360 - a;
    return wrap_hue(deg);
}

/* Relative luminance 0..1000 using quadratic sRGB gamma approximation */
static int rel_luminance(unsigned rgb) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    int lr = (r * r * 1000) / 65025;
    int lg = (g * g * 1000) / 65025;
    int lb = (b * b * 1000) / 65025;
    return (213 * lr + 715 * lg + 72 * lb) / 1000;
}

/* WCAG contrast ratio scaled by 10 (e.g., 75 => 7.5:1) */
static int contrast_ratio_x10(unsigned c1, unsigned c2) {
    int l1 = rel_luminance(c1);
    int l2 = rel_luminance(c2);
    int hi = ag_max(l1, l2);
    int lo = ag_min(l1, l2);
    return ((hi + 50) * 10) / (lo + 50);
}

/* Automatic high-contrast text color for any colored pill/button */
static unsigned ink_on(unsigned bg) {
    int r = (int)((bg >> 16) & 255u);
    int g = (int)((bg >> 8) & 255u);
    int b = (int)(bg & 255u);
    int luma = (299 * r + 587 * g + 114 * b) / 1000;
    return luma > 142 ? 0x0e1420u : 0xf8fafcu;
}

/* =========================================================================
 * Color Harmony Engine
 * ========================================================================= */

static void update_palette(StudioState *st) {
    int h = wrap_hue(st->hue);
    int s = (ag_clamp(st->sat, 0, 100) * 255) / 100;
    int v = (ag_clamp(st->val, 15, 100) * 255) / 100;
    int acc = ag_clamp(st->accent_intensity, 0, 100);
    int acc_delta = ((acc - 50) * 11) / 10; /* -55 .. +55 */

    int h0 = h, h1 = h, h2 = h, h3 = h, h4 = h;
    int s0 = s, v0 = v;
    int s1 = ag_clamp((s * 92) / 100, 14, 255);
    int v1 = ag_clamp((v * 95) / 100, 48, 255);
    int s2 = ag_clamp(s + acc_delta / 2 + 18, 20, 255);
    int v2 = ag_clamp(v + 20 + acc_delta / 3, 64, 255);

    switch (st->harmony) {
    case HARM_COMP:
        h1 = wrap_hue(h + 180);
        h2 = wrap_hue(h + 180);
        s1 = ag_clamp((s * 76) / 100, 16, 240);
        v1 = ag_clamp((v * 84) / 100, 56, 238);
        h3 = h;
        h4 = h;
        break;
    case HARM_ANALOG:
        h1 = wrap_hue(h + 30);
        h2 = wrap_hue(h - 30);
        h3 = wrap_hue(h + 15);
        h4 = wrap_hue(h - 15);
        break;
    case HARM_TRIAD:
        h1 = wrap_hue(h + 120);
        h2 = wrap_hue(h + 240);
        h3 = h;
        h4 = h;
        break;
    case HARM_SPLIT:
        h1 = wrap_hue(h + 150);
        h2 = wrap_hue(h + 210);
        h3 = h;
        h4 = h;
        break;
    default: /* HARM_MONO */
        h1 = h;
        h2 = h;
        s1 = ag_clamp((s * 58) / 100, 10, 225);
        v1 = ag_clamp((v * 76) / 100, 52, 232);
        s2 = ag_clamp((s * 36) / 100 + (acc * 90) / 100, 16, 255);
        v2 = ag_clamp(v + 36 + acc_delta / 4, 96, 255);
        h3 = h;
        h4 = h;
        break;
    }

    int s3, v3, s4, v4;
    if (st->dark_base) {
        s3 = ag_clamp((s * 28) / 100, 14, 78);
        v3 = ag_clamp(40 + (v * 18) / 255, 32, 68);
        s4 = ag_clamp((s * 38) / 100, 18, 92);
        v4 = ag_clamp(18 + (v * 10) / 255, 14, 34);
    } else {
        s3 = ag_clamp((s * 16) / 100, 8, 44);
        v3 = ag_clamp(228 - (acc * 8) / 100, 212, 236);
        s4 = ag_clamp((s * 8) / 100, 4, 22);
        v4 = 247;
    }

    unsigned c0 = ag_hsv(h0, s0, v0);
    unsigned c1 = ag_hsv(h1, s1, v1);
    unsigned c2 = ag_hsv(h2, s2, v2);
    unsigned c3 = ag_hsv(h3, s3, v3);
    unsigned c4 = ag_hsv(h4, s4, v4);

    /* Apply optional role rotation across the 3 chromatic brand swatches */
    unsigned trio[3] = { c0, c1, c2 };
    int trio_h[3] = { h0, h1, h2 };
    int rs = st->role_shift % 3;
    if (rs < 0) rs += 3;

    st->pal[0] = trio[rs % 3];
    st->pal[1] = trio[(rs + 1) % 3];
    st->pal[2] = trio[(rs + 2) % 3];
    st->pal[3] = c3;
    st->pal[4] = c4;

    st->pal_hue[0] = trio_h[rs % 3];
    st->pal_hue[1] = trio_h[(rs + 1) % 3];
    st->pal_hue[2] = trio_h[(rs + 2) % 3];
    st->pal_hue[3] = h3;
    st->pal_hue[4] = h4;

    if (st->dark_base) {
        st->ink = ag_blend(0xf4f7fcu, st->pal[0], 24);
        st->muted_ink = ag_blend(0x95a5beu, st->pal[0], 34);
    } else {
        st->ink = ag_blend(0x101726u, st->pal[0], 30);
        st->muted_ink = ag_blend(0x4b5972u, st->pal[0], 32);
    }
    st->contrast_x10 = contrast_ratio_x10(st->ink, st->pal[4]);
}

/* =========================================================================
 * Clipped 2D Graphics Primitives (Strict Artboard Bounds Safety)
 * ========================================================================= */

static ClipBox clip_make(int x, int y, int w, int h) {
    ClipBox cb;
    cb.x0 = ag_max(x, 0);
    cb.y0 = ag_max(y, 0);
    cb.x1 = ag_min(x + w, AG_W);
    cb.y1 = ag_min(y + h, AG_H);
    return cb;
}

static void c_px(ClipBox cb, int x, int y, unsigned rgb) {
    if (x >= cb.x0 && x < cb.x1 && y >= cb.y0 && y < cb.y1)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static void c_px_a(ClipBox cb, int x, int y, unsigned rgb, int a) {
    if (a <= 0) return;
    if (x >= cb.x0 && x < cb.x1 && y >= cb.y0 && y < cb.y1) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = (a >= 255) ? (rgb & 0xffffffu) : ag_blend(*p, rgb, a);
    }
}

static void c_rect(ClipBox cb, int x, int y, int w, int h, unsigned rgb) {
    int x0 = ag_max(x, cb.x0), y0 = ag_max(y, cb.y0);
    int x1 = ag_min(x + w, cb.x1), y1 = ag_min(y + h, cb.y1);
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static void c_rect_a(ClipBox cb, int x, int y, int w, int h, unsigned rgb, int a) {
    if (a <= 0) return;
    if (a >= 255) { c_rect(cb, x, y, w, h, rgb); return; }
    int x0 = ag_max(x, cb.x0), y0 = ag_max(y, cb.y0);
    int x1 = ag_min(x + w, cb.x1), y1 = ag_min(y + h, cb.y1);
    if (x0 >= x1 || y0 >= y1) return;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static void c_frame(ClipBox cb, int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    c_rect(cb, x, y, w, 1, rgb);
    c_rect(cb, x, y + h - 1, w, 1, rgb);
    c_rect(cb, x, y, 1, h, rgb);
    c_rect(cb, x + w - 1, y, 1, h, rgb);
}

static void c_grad_v(ClipBox cb, int x, int y, int w, int h, unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; ++j) {
        int a = h > 1 ? (j * 255) / (h - 1) : 0;
        c_rect(cb, x, y + j, w, 1, ag_blend(c0, c1, a));
    }
}

static void c_grad_h(ClipBox cb, int x, int y, int w, int h, unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    for (int i = 0; i < w; ++i) {
        int a = w > 1 ? (i * 255) / (w - 1) : 0;
        c_rect(cb, x + i, y, 1, h, ag_blend(c0, c1, a));
    }
}

static void c_line_a(ClipBox cb, int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        c_px_a(cb, x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void c_fill_circle_a(ClipBox cb, int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    int y_lo = ag_max(cy - r, cb.y0);
    int y_hi = ag_min(cy + r, cb.y1 - 1);
    for (int y = y_lo; y <= y_hi; ++y) {
        int dy = y - cy;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, cb.x0);
        int x1 = ag_min(cx + dx, cb.x1 - 1);
        unsigned *row = ag_fb + y * AG_W;
        if (a >= 255) {
            unsigned solid = rgb & 0xffffffu;
            for (int x = x0; x <= x1; ++x) row[x] = solid;
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void c_circle_a(ClipBox cb, int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        c_px_a(cb, cx + x, cy + y, rgb, a); c_px_a(cb, cx + y, cy + x, rgb, a);
        c_px_a(cb, cx - y, cy + x, rgb, a); c_px_a(cb, cx - x, cy + y, rgb, a);
        c_px_a(cb, cx - x, cy - y, rgb, a); c_px_a(cb, cx - y, cy - x, rgb, a);
        c_px_a(cb, cx + y, cy - x, rgb, a); c_px_a(cb, cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void c_tri_a(ClipBox cb, int x0, int y0, int x1, int y1, int x2, int y2,
                    unsigned rgb, int a) {
    int tmp;
    if (a <= 0) return;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int y_lo = ag_max(y0, cb.y0);
    int y_hi = ag_min(y2, cb.y1 - 1);
    for (int y = y_lo; y <= y_hi; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, cb.x0), xb = ag_min(bx, cb.x1 - 1);
        unsigned *row = ag_fb + y * AG_W;
        if (a >= 255) {
            unsigned solid = rgb & 0xffffffu;
            for (int x = xa; x <= xb; ++x) row[x] = solid;
        } else {
            for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void c_char(ClipBox cb, int x, int y, char ch, unsigned rgb, int scale) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126 || scale < 1) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                if (scale == 1) c_px(cb, x + i, y + j, rgb);
                else c_rect(cb, x + i * scale, y + j * scale, scale, scale, rgb);
            }
        }
    }
}

static void c_text(ClipBox cb, int x, int y, const char *s, unsigned rgb, int scale) {
    if (!s || scale < 1) return;
    int step = 6 * scale;
    while (*s) {
        c_char(cb, x, y, *s++, rgb, scale);
        x += step;
    }
}

static void c_text_bold(ClipBox cb, int x, int y, const char *s, unsigned rgb) {
    c_text(cb, x, y, s, rgb, 1);
    c_text(cb, x + 1, y, s, rgb, 1);
}

/* Smart 1-to-2 line display headline renderer (auto-scales & word wraps). */
static void c_headline(ClipBox cb, int x, int y, int max_w, const char *text,
                       unsigned color, unsigned accent, int centered, int allow_scale2) {
    int len = ag_slen(text);
    if (len <= 0) return;

    int max_c2 = max_w / 12;
    unsigned sh = ag_blend(accent, 0x080c14u, 120);
    if (allow_scale2 && max_c2 >= 6) {
        if (len <= max_c2) {
            int tw = len * 12 - 2;
            int tx = centered ? (x + (max_w - tw) / 2) : x;
            c_text(cb, tx + 1, y + 1, text, sh, 2);
            c_text(cb, tx, y, text, color, 2);
            return;
        }
        /* Split nicely into two lines near space if possible */
        int split = -1;
        for (int i = ag_min(len - 1, max_c2); i >= 1; --i) {
            if (text[i] == ' ') { split = i; break; }
        }
        int l2_start = split >= 0 ? (split + 1) : max_c2;
        int l1_len = split >= 0 ? split : max_c2;
        int l2_len = len - l2_start;
        if (l1_len <= max_c2 && l2_len > 0 && l2_len <= max_c2) {
            char line1[HEADLINE_MAX + 1];
            char line2[HEADLINE_MAX + 1];
            for (int i = 0; i < l1_len; ++i) line1[i] = text[i];
            line1[l1_len] = 0;
            for (int i = 0; i < l2_len; ++i) line2[i] = text[l2_start + i];
            line2[l2_len] = 0;
            int w1 = l1_len * 12 - 2;
            int w2 = l2_len * 12 - 2;
            int tx1 = centered ? (x + (max_w - w1) / 2) : x;
            int tx2 = centered ? (x + (max_w - w2) / 2) : x;
            c_text(cb, tx1 + 1, y + 1, line1, sh, 2);
            c_text(cb, tx1, y, line1, color, 2);
            c_text(cb, tx2 + 1, y + 18, line2, sh, 2);
            c_text(cb, tx2, y + 17, line2, color, 2);
            return;
        }
    }

    /* Fallback: crisp bold 1x (auto-wrapped up to 2 lines) */
    int max_c1 = ag_max(max_w / 6, 1);
    if (len <= max_c1) {
        int tw = len * 6;
        int tx = centered ? (x + (max_w - tw) / 2) : x;
        c_text_bold(cb, tx, y + 2, text, color);
        return;
    }
    int split = -1;
    for (int i = ag_min(len - 1, max_c1); i >= 1; --i) {
        if (text[i] == ' ') { split = i; break; }
    }
    int l1_len = split >= 0 ? split : max_c1;
    int l2_start = split >= 0 ? split + 1 : max_c1;
    char line1[HEADLINE_MAX + 1];
    char line2[HEADLINE_MAX + 1];
    for (int i = 0; i < l1_len && i < HEADLINE_MAX; ++i) line1[i] = text[i];
    line1[l1_len] = 0;
    int j = 0;
    while (text[l2_start + j] && j < max_c1 && j < HEADLINE_MAX) {
        line2[j] = text[l2_start + j];
        ++j;
    }
    line2[j] = 0;
    int tx1 = centered ? (x + (max_w - l1_len * 6) / 2) : x;
    int tx2 = centered ? (x + (max_w - j * 6) / 2) : x;
    c_text_bold(cb, tx1, y + 1, line1, color);
    c_text_bold(cb, tx2, y + 12, line2, color);
}

static void draw_barcode(ClipBox cb, int x, int y, int w, int h, unsigned col, unsigned seed) {
    int cx = x;
    unsigned s = seed ^ 0x9e3779b9u;
    while (cx < x + w - 2) {
        s = s * 1664525u + 1013904223u;
        int bar_w = 1 + (int)((s >> 24) % 3u);
        int gap_w = 1 + (int)((s >> 20) % 2u);
        if (cx + bar_w > x + w) bar_w = x + w - cx;
        c_rect(cb, cx, y, bar_w, h, col);
        cx += bar_w + gap_w;
    }
}

/* =========================================================================
 * 4 Procedural Motif Graphics (Clipped to Target Region)
 * ========================================================================= */

static void draw_motif_waves(ClipBox cb, int x, int y, int w, int h, const StudioState *st) {
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2], surf = st->pal[3];
    int acc = st->accent_intensity;
    int amp_scale = 12 + (acc * 18) / 100;
    int phase0 = (st->hue * 2) % 360;

    /* Subtle atmospheric gradient backdrop */
    c_grad_v(cb, x, y, w, h, ag_blend(surf, c0, 48 + acc / 3), ag_blend(surf, st->pal[4], 150));

    /* Subtle vertical cadence lines */
    int step_x = ag_max(w / 10, 12);
    for (int gx = x + step_x; gx < x + w; gx += step_x) {
        c_rect_a(cb, gx, y, 1, h, st->ink, 18);
    }

    /* 5 layered harmonic wave ribbons */
    for (int layer = 0; layer < 5; ++layer) {
        unsigned col = (layer == 0) ? c0 :
                       (layer == 1) ? c1 :
                       (layer == 2) ? ag_blend(c0, c2, 130) :
                       (layer == 3) ? c2 :
                                      ag_blend(c1, st->ink, 70);
        int base_y = y + (h * (28 + layer * 14)) / 100;
        int freq = 180 + layer * 55;
        int phase = phase0 + layer * 62;
        int amp = (amp_scale * (100 - layer * 10)) / 100;
        int alpha = ag_clamp(115 + layer * 22 + (acc * 45) / 100, 90, 235);
        int thick = ag_max(h / 9, 10) + (layer == 4 ? 6 : 0);
        unsigned ridge = ag_blend(col, 0xffffffu, 95);

        for (int dx = 0; dx < w; ++dx) {
            int deg1 = (dx * freq) / ag_max(w, 1) + phase;
            int deg2 = (dx * (freq * 2 - 40)) / ag_max(w, 1) - phase / 2;
            int wy = base_y + (ag_sin256(deg1) * amp) / 256
                            + (ag_cos256(deg2) * (amp / 3)) / 256;
            c_rect_a(cb, x + dx, wy, 1, thick, col, alpha);
            c_px_a(cb, x + dx, wy, ridge, ag_clamp(150 + acc, 120, 250));
            c_px_a(cb, x + dx, wy + 1, ridge, 100);
        }
    }

    /* Accent shimmer orb in upper corner */
    int ox = x + (w * 76) / 100;
    int oy = y + (h * 24) / 100;
    int orad = ag_min(w, h) / 7;
    c_fill_circle_a(cb, ox, oy, orad + 8, c2, 42 + acc / 2);
    c_fill_circle_a(cb, ox, oy, orad, c2, 185 + acc / 2);
    c_circle_a(cb, ox, oy, orad + 4, st->ink, 90);
}

static void draw_motif_orbit(ClipBox cb, int x, int y, int w, int h, const StudioState *st) {
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2], surf = st->pal[3];
    int acc = st->accent_intensity;
    int cx = x + w / 2;
    int cy = y + h / 2;
    int m = ag_min(w, h);

    c_grad_v(cb, x, y, w, h, ag_blend(surf, st->pal[4], 120), ag_blend(surf, c0, 40 + acc / 3));

    /* Fine architectural crosshair axes */
    c_rect_a(cb, x + 6, cy, w - 12, 1, st->ink, 28);
    c_rect_a(cb, cx, y + 6, 1, h - 12, st->ink, 28);

    /* Ambient concentric halo discs */
    int r_core = ag_max(m / 6, 14);
    c_fill_circle_a(cb, cx, cy, (m * 42) / 100, c0, 22 + acc / 4);
    c_fill_circle_a(cb, cx, cy, (m * 28) / 100, c1, 38 + acc / 3);
    c_circle_a(cb, cx, cy, (m * 44) / 100, c0, 120);
    c_circle_a(cb, cx, cy, (m * 31) / 100, c1, 145);

    /* 3 tilted parametric elliptical orbits */
    static const int tilts[3] = { -28, 22, 68 };
    for (int k = 0; k < 3; ++k) {
        int rx = (m * (44 - k * 6)) / 100;
        int ry = (m * (17 + k * 5)) / 100;
        int ang = tilts[k] + (st->hue / 6);
        int ca = ag_cos256(ang), sa = ag_sin256(ang);
        unsigned oc = (k == 0) ? c0 : (k == 1 ? c1 : c2);
        int alpha = ag_clamp(145 + acc, 120, 245);
        int prev_x = 0, prev_y = 0;

        for (int t = 0; t <= 360; t += 6) {
            int ex = (rx * ag_cos256(t)) / 256;
            int ey = (ry * ag_sin256(t)) / 256;
            int px = cx + (ex * ca - ey * sa) / 256;
            int py = cy + (ex * sa + ey * ca) / 256;
            if (t > 0) c_line_a(cb, prev_x, prev_y, px, py, oc, alpha);
            prev_x = px;
            prev_y = py;
        }

        /* Satellite node on orbit */
        int st_deg = 45 + k * 115 + st->hue;
        int sx = (rx * ag_cos256(st_deg)) / 256;
        int sy = (ry * ag_sin256(st_deg)) / 256;
        int nx = cx + (sx * ca - sy * sa) / 256;
        int ny = cy + (sx * sa + sy * ca) / 256;
        int nr = 4 + (k == 2 ? 2 : 0);
        c_fill_circle_a(cb, nx, ny, nr + 4, oc, 55 + acc / 2);
        c_fill_circle_a(cb, nx, ny, nr, oc, 255);
        c_circle_a(cb, nx, ny, nr + 1, 0xffffffu, 180);
    }

    /* Luminous layered planetary core */
    c_fill_circle_a(cb, cx, cy, r_core + 4, c2, 70 + acc / 2);
    c_fill_circle_a(cb, cx, cy, r_core, c0, 255);
    c_fill_circle_a(cb, cx - r_core / 4, cy - r_core / 4, (r_core * 60) / 100, c2, 160 + acc / 2);
    c_fill_circle_a(cb, cx - r_core / 3, cy - r_core / 3, ag_max(r_core / 4, 3), 0xffffffu, 140);
}

static void draw_motif_bauhaus(ClipBox cb, int x, int y, int w, int h, const StudioState *st) {
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2], surf = st->pal[3];
    int acc = st->accent_intensity;
    int bw = w / 3;
    int bh = h / 2;

    /* Clean architectural ground */
    c_rect(cb, x, y, w, h, surf);

    /* Large modernist color blocks */
    c_rect(cb, x, y, bw, bh, c0);
    c_rect(cb, x + bw, y + bh, w - bw, h - bh, ag_blend(surf, c1, 175 + acc / 2));

    /* Bold geometric quarter-circle & circle anchors */
    int cr = ag_min(bw, bh);
    c_fill_circle_a(cb, x + bw, y + bh, (cr * 72) / 100, c2, ag_clamp(185 + acc / 2, 160, 255));
    c_fill_circle_a(cb, x + bw, y + bh, (cr * 36) / 100, st->pal[4], 255);
    c_fill_circle_a(cb, x + (w * 78) / 100, y + (h * 28) / 100, ag_max(cr / 2, 14), c1, 240);

    /* Diagonal wedge triangle */
    c_tri_a(cb, x, y + h, x + bw + bw / 2, y + h, x, y + bh - 4,
            ag_blend(c0, c2, 90), 210);
    c_tri_a(cb, x + w, y, x + w - bw / 2, y, x + w, y + bh, c2, 190 + acc / 2);

    /* Bauhaus striped rhythm bars */
    int bx = x + bw + 8;
    int by = y + 10;
    for (int i = 0; i < 6; ++i) {
        c_rect(cb, bx, by + i * 6, ag_max(bw - 14, 16), 3,
               (i & 1) ? st->ink : c0);
    }

    /* Crisp Swiss dot matrix patch */
    int dx0 = x + w - 42;
    int dy0 = y + h - 38;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            c_fill_circle_a(cb, dx0 + c * 9, dy0 + r * 9, 2, st->ink, 170);
        }
    }

    /* Structural grid dividers */
    c_rect_a(cb, x + bw, y, 2, h, st->pal[4], 160);
    c_rect_a(cb, x, y + bh, w, 2, st->pal[4], 160);
}

static void draw_motif_burst(ClipBox cb, int x, int y, int w, int h, const StudioState *st) {
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2], surf = st->pal[3];
    int acc = st->accent_intensity;
    int cx = x + (w * 54) / 100;
    int cy = y + (h * 52) / 100;
    int diag = (int)ag_isqrt((unsigned)(w * w + h * h));
    int rad = (diag * 68) / 100;

    c_grad_v(cb, x, y, w, h, ag_blend(surf, st->pal[4], 100), ag_blend(surf, c0, 50));

    /* 20 alternating sunburst wedges */
    int rays = 20;
    int step = 360 / rays;
    int rot = st->hue / 2;
    for (int i = 0; i < rays; ++i) {
        int a0 = rot + i * step;
        int a1 = a0 + step / 2 + 2;
        int x1 = cx + (rad * ag_cos256(a0)) / 256;
        int y1 = cy + (rad * ag_sin256(a0)) / 256;
        int x2 = cx + (rad * ag_cos256(a1)) / 256;
        int y2 = cy + (rad * ag_sin256(a1)) / 256;
        unsigned rc = (i % 3 == 0) ? c0 : (i % 3 == 1 ? c1 : c2);
        int alpha = (i & 1) ? ag_clamp(90 + acc, 70, 210) : ag_clamp(140 + acc, 110, 240);
        c_tri_a(cb, cx, cy, x1, y1, x2, y2, rc, alpha);
    }

    /* Crisp vector beams & concentric target rings */
    int m = ag_min(w, h);
    for (int i = 0; i < 12; ++i) {
        int a = rot + i * 30;
        int ex = cx + ((m * 48) / 100 * ag_cos256(a)) / 256;
        int ey = cy + ((m * 48) / 100 * ag_sin256(a)) / 256;
        c_line_a(cb, cx, cy, ex, ey, st->ink, 50 + acc / 3);
    }
    c_circle_a(cb, cx, cy, (m * 40) / 100, st->ink, 110);
    c_circle_a(cb, cx, cy, (m * 28) / 100, c2, 185);
    c_fill_circle_a(cb, cx, cy, (m * 16) / 100 + 3, st->pal[4], 230);
    c_fill_circle_a(cb, cx, cy, (m * 13) / 100, c2, 255);
    c_fill_circle_a(cb, cx, cy, ag_max(m / 18, 4), 0xffffffu, 190);
}

static void draw_motif(ClipBox parent, int x, int y, int w, int h, const StudioState *st) {
    ClipBox cb;
    cb.x0 = ag_max(parent.x0, x);
    cb.y0 = ag_max(parent.y0, y);
    cb.x1 = ag_min(parent.x1, x + w);
    cb.y1 = ag_min(parent.y1, y + h);
    if (cb.x0 >= cb.x1 || cb.y0 >= cb.y1) return;

    switch (st->motif) {
    case MOTIF_WAVES:   draw_motif_waves(cb, x, y, w, h, st); break;
    case MOTIF_ORBIT:   draw_motif_orbit(cb, x, y, w, h, st); break;
    case MOTIF_BAUHAUS: draw_motif_bauhaus(cb, x, y, w, h, st); break;
    default:            draw_motif_burst(cb, x, y, w, h, st); break;
    }
}

/* =========================================================================
 * Artboard Geometry & 4 Professional Layout Templates
 * ========================================================================= */

static RectBox get_artboard_rect(int tmpl) {
    RectBox r;
    switch (tmpl) {
    case TMPL_POSTER:  r.x = 216; r.y = 38; r.w = 204; r.h = 272; break;
    case TMPL_BADGE:   r.x = 228; r.y = 42; r.w = 180; r.h = 264; break;
    case TMPL_ALBUM:   r.x = 186; r.y = 64; r.w = 220; r.h = 220; break;
    default:           r.x = 188; r.y = 78; r.w = 260; r.h = 192; break;
    }
    return r;
}

static void render_template_poster(const StudioState *st, RectBox a) {
    ClipBox cb = clip_make(a.x, a.y, a.w, a.h);
    const CopyPreset *pr = &COPY_PRESETS[st->preset_idx % PRESET_COUNT];
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2];
    unsigned surf = st->pal[3], gnd = st->pal[4];
    unsigned border_c = ag_blend(gnd, st->ink, 52);

    /* Subtle poster paper gradient */
    c_grad_v(cb, a.x, a.y, a.w, a.h, gnd, ag_blend(gnd, surf, 125));

    /* Top accent bar */
    c_grad_h(cb, a.x, a.y, a.w, 4, c0, c2);

    /* Top editorial metadata strip */
    int pill_w = ag_slen(pr->tag) * 6 + 10;
    c_rect(cb, a.x + 12, a.y + 11, pill_w, 13, c0);
    c_text(cb, a.x + 17, a.y + 14, pr->tag, ink_on(c0), 1);
    c_text(cb, a.x + a.w - 86, a.y + 14, "VIBEOS // 26", st->muted_ink, 1);
    c_rect(cb, a.x + 12, a.y + 28, a.w - 24, 1, border_c);

    /* Hero motif viewport */
    int mx = a.x + 12, my = a.y + 34, mw = a.w - 24, mh = 128;
    draw_motif(cb, mx, my, mw, mh, st);
    c_frame(cb, mx, my, mw, mh, border_c);
    c_rect(cb, mx, my, 3, mh, c2);
    /* Crisp registration marks in motif frame */
    c_rect(cb, mx + mw - 12, my + 6, 7, 1, 0xffffffu);
    c_rect(cb, mx + mw - 9, my + 3, 1, 7, 0xffffffu);

    /* Bold Typography Section */
    c_headline(cb, a.x + 12, a.y + 170, a.w - 24, st->headline, st->ink, c2, 0, 1);
    c_rect(cb, a.x + 12, a.y + 207, 46 + (st->accent_intensity * 40) / 100, 3, c2);
    c_text(cb, a.x + 12, a.y + 215, pr->subtitle, st->muted_ink, 1);

    /* Bottom Swiss spec footer + embedded brand swatches + barcode */
    c_rect(cb, a.x + 12, a.y + 229, a.w - 24, 1, border_c);
    for (int i = 0; i < 5; ++i) {
        c_rect(cb, a.x + 12 + i * 15, a.y + 236, 12, 12, st->pal[i]);
        c_frame(cb, a.x + 12 + i * 15, a.y + 236, 12, 12, border_c);
    }
    char hx[8];
    fmt_hex_rgb(hx, c0);
    c_text(cb, a.x + 12, a.y + 253, hx, st->muted_ink, 1);
    c_text(cb, a.x + 64, a.y + 253, HARM_NAMES[st->harmony], c1, 1);
    draw_barcode(cb, a.x + a.w - 58, a.y + 235, 46, 24, st->ink,
                 (unsigned)(st->hue * 73 + st->motif * 19));
}

static void render_template_badge(const StudioState *st, RectBox a) {
    ClipBox cb = clip_make(a.x, a.y, a.w, a.h);
    const CopyPreset *pr = &COPY_PRESETS[st->preset_idx % PRESET_COUNT];
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2];
    unsigned surf = st->pal[3], gnd = st->pal[4];
    unsigned border_c = ag_blend(gnd, st->ink, 58);

    c_grad_v(cb, a.x, a.y, a.w, a.h, gnd, ag_blend(gnd, surf, 110));

    /* Top lanyard header bar + punch-hole slot */
    c_rect(cb, a.x, a.y, a.w, 24, ag_blend(surf, c0, 65));
    int slot_w = 46, slot_h = 8;
    int slot_x = a.x + (a.w - slot_w) / 2;
    int slot_y = a.y + 8;
    c_rect(cb, slot_x, slot_y, slot_w, slot_h, AG_WELL);
    c_frame(cb, slot_x, slot_y, slot_w, slot_h, border_c);
    c_rect(cb, a.x, a.y + 24, a.w, 2, c2);

    /* Artwork hero banner */
    int mx = a.x + 8, my = a.y + 30, mw = a.w - 16, mh = 86;
    draw_motif(cb, mx, my, mw, mh, st);
    c_frame(cb, mx, my, mw, mh, border_c);

    /* Circular monogram emblem overlapping motif bottom */
    int ecx = a.x + a.w / 2;
    int ecy = my + mh - 2;
    c_fill_circle_a(cb, ecx, ecy, 25, gnd, 255);
    c_fill_circle_a(cb, ecx, ecy, 21, c0, 255);
    c_circle_a(cb, ecx, ecy, 21, c2, 230);
    c_circle_a(cb, ecx, ecy, 17, ink_on(c0), 90);
    /* Extract crisp 2-letter monogram from headline */
    char mono[3];
    mono[0] = st->headline[0] ? st->headline[0] : 'D';
    mono[1] = 'C';
    for (int i = 1; st->headline[i]; ++i) {
        if (st->headline[i - 1] == ' ' && st->headline[i] != ' ') {
            mono[1] = st->headline[i];
            break;
        }
        if (i == 1) mono[1] = st->headline[1];
    }
    mono[2] = 0;
    c_text(cb, ecx - 11, ecy - 7, mono, ink_on(c0), 2);

    /* Role accent ribbon */
    int rw = ag_slen(pr->badge_role) * 6 + 16;
    if (rw > a.w - 20) rw = a.w - 20;
    int rx = a.x + (a.w - rw) / 2;
    c_rect(cb, rx, a.y + 144, rw, 14, c2);
    c_text(cb, rx + (rw - ag_slen(pr->badge_role) * 6) / 2, a.y + 148,
           pr->badge_role, ink_on(c2), 1);

    /* Centered attendee / event headline + subtitle */
    c_headline(cb, a.x + 10, a.y + 165, a.w - 20, st->headline, st->ink, c1, 1, 1);
    int sub_len = ag_slen(pr->tag);
    int sub_x = a.x + (a.w - sub_len * 6) / 2;
    c_text(cb, sub_x, a.y + 206, pr->tag, st->muted_ink, 1);

    /* Bottom pass ID + barcode strip */
    c_rect(cb, a.x + 10, a.y + 220, a.w - 20, 1, border_c);
    c_text(cb, a.x + 12, a.y + 228, "PASS #0426", st->ink, 1);
    c_text(cb, a.x + 12, a.y + 240, "ACCESS: FULL", c1, 1);
    draw_barcode(cb, a.x + a.w - 72, a.y + 226, 60, 24, st->ink,
                 (unsigned)(st->hue * 37 + 911));
    c_grad_h(cb, a.x, a.y + a.h - 5, a.w, 5, c0, c2);
}

static void render_template_album(const StudioState *st, RectBox a) {
    ClipBox cb = clip_make(a.x, a.y, a.w, a.h);
    const CopyPreset *pr = &COPY_PRESETS[st->preset_idx % PRESET_COUNT];
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2];
    unsigned gnd = st->pal[4];

    /* Full-bleed motif artwork */
    draw_motif(cb, a.x, a.y, a.w, a.h, st);

    /* Editorial hairline inner frame */
    c_frame(cb, a.x + 8, a.y + 8, a.w - 16, a.h - 16, ag_blend(st->ink, c2, 80));

    /* Top-left vinyl catalog micro-stamp */
    c_rect_a(cb, a.x + 14, a.y + 14, 126, 15, gnd, 180);
    c_text(cb, a.x + 19, a.y + 18, "SIDE A // 33 RPM", st->ink, 1);

    /* Top-right circular edition seal */
    int scx = a.x + a.w - 28, scy = a.y + 28;
    c_fill_circle_a(cb, scx, scy, 13, c2, 235);
    c_circle_a(cb, scx, scy, 13, st->ink, 160);
    c_text(cb, scx - 8, scy - 3, "LP", ink_on(c2), 1);

    /* Lower frosted glass typography band */
    int band_y = a.y + a.h - 76;
    c_rect_a(cb, a.x + 8, band_y, a.w - 16, 68, gnd, 205);
    c_rect(cb, a.x + 8, band_y, a.w - 16, 2, c2);

    c_headline(cb, a.x + 16, band_y + 7, a.w - 32, st->headline, st->ink, c0, 0, 1);
    c_text(cb, a.x + 16, band_y + 42, pr->subtitle, st->muted_ink, 1);

    /* Mini 5-swatch studio strip + catalog box */
    for (int i = 0; i < 5; ++i) {
        c_rect(cb, a.x + 16 + i * 10, band_y + 56, 8, 6, st->pal[i]);
    }
    c_rect(cb, a.x + a.w - 54, band_y + 52, 38, 12, c1);
    c_text(cb, a.x + a.w - 50, band_y + 55, "DC-04", ink_on(c1), 1);
}

static void render_template_product(const StudioState *st, RectBox a) {
    ClipBox cb = clip_make(a.x, a.y, a.w, a.h);
    const CopyPreset *pr = &COPY_PRESETS[st->preset_idx % PRESET_COUNT];
    unsigned c0 = st->pal[0], c1 = st->pal[1], c2 = st->pal[2];
    unsigned surf = st->pal[3], gnd = st->pal[4];
    unsigned border_c = ag_blend(gnd, st->ink, 48);

    c_grad_v(cb, a.x, a.y, a.w, a.h, gnd, ag_blend(gnd, surf, 90));
    c_grad_h(cb, a.x, a.y, a.w, 4, c0, c2);

    /* Left Visual Product Showcase Tile */
    int px = a.x + 12, py = a.y + 14, pw = 108, ph = a.h - 28;
    draw_motif(cb, px, py, pw, ph, st);
    c_frame(cb, px, py, pw, ph, border_c);

    /* Stylized isometric hardware prism silhouette centered in showcase */
    int pcx = px + pw / 2, pcy = py + ph / 2 + 4;
    c_fill_circle_a(cb, pcx, pcy, 34, c2, 48 + st->accent_intensity / 2);
    /* Top diamond face */
    c_tri_a(cb, pcx, pcy - 28, pcx + 26, pcy - 14, pcx, pcy, ag_blend(c0, 0xffffffu, 90), 240);
    c_tri_a(cb, pcx, pcy - 28, pcx - 26, pcy - 14, pcx, pcy, ag_blend(c0, 0xffffffu, 60), 240);
    /* Left & right isometric faces */
    c_tri_a(cb, pcx - 26, pcy - 14, pcx, pcy, pcx, pcy + 28, c0, 245);
    c_tri_a(cb, pcx - 26, pcy - 14, pcx - 26, pcy + 14, pcx, pcy + 28, c0, 245);
    c_tri_a(cb, pcx + 26, pcy - 14, pcx, pcy, pcx, pcy + 28, c1, 245);
    c_tri_a(cb, pcx + 26, pcy - 14, pcx + 26, pcy + 14, pcx, pcy + 28, c1, 245);
    /* Crisp edge highlights */
    c_line_a(cb, pcx, pcy - 28, pcx + 26, pcy - 14, 0xffffffu, 180);
    c_line_a(cb, pcx, pcy - 28, pcx - 26, pcy - 14, 0xffffffu, 180);
    c_line_a(cb, pcx, pcy, pcx, pcy + 28, 0xffffffu, 140);

    /* Corner NEW pill */
    c_rect(cb, px + 6, py + 6, 30, 12, c2);
    c_text(cb, px + 11, py + 9, "NEW", ink_on(c2), 1);

    /* Right Product Copy & Specs Column */
    int rx = a.x + 130, rw = a.w - 140;
    c_text_bold(cb, rx, a.y + 16, pr->tag, c2);
    c_headline(cb, rx, a.y + 28, rw, st->headline, st->ink, c0, 0, 0);
    c_rect(cb, rx, a.y + 56, rw, 1, border_c);

    /* 3 feature bullets with harmonic swatch dots */
    static const char *const feats[3] = {
        "HARMONIC PALETTE", "NATIVE 64-BIT GFX", "BMP + CSS EXPORT"
    };
    for (int i = 0; i < 3; ++i) {
        int fy = a.y + 66 + i * 17;
        c_fill_circle_a(cb, rx + 4, fy + 3, 3, st->pal[i], 255);
        c_text(cb, rx + 13, fy, feats[i], st->ink, 1);
    }

    /* Colorway swatch dots */
    c_text(cb, rx, a.y + 122, "COLORS:", st->muted_ink, 1);
    for (int i = 0; i < 5; ++i) {
        c_fill_circle_a(cb, rx + 50 + i * 13, a.y + 125, 4, st->pal[i], 255);
        c_circle_a(cb, rx + 50 + i * 13, a.y + 125, 5, border_c, 200);
    }

    /* Price + CTA Button row */
    c_rect(cb, rx, a.y + 138, rw, 1, border_c);
    c_text(cb, rx, a.y + 150, "$49", st->ink, 2);
    int cta_w = 72, cta_h = 22;
    int cta_x = rx + rw - cta_w;
    int cta_y = a.y + 148;
    c_rect(cb, cta_x, cta_y, cta_w, cta_h, c0);
    c_rect(cb, cta_x, cta_y, cta_w, 2, c2);
    c_text_bold(cb, cta_x + 14, cta_y + 8, "GET PRO", ink_on(c0));
}

static void render_artboard_artwork(const StudioState *st, RectBox a) {
    switch (st->tmpl) {
    case TMPL_POSTER:  render_template_poster(st, a); break;
    case TMPL_BADGE:   render_template_badge(st, a); break;
    case TMPL_ALBUM:   render_template_album(st, a); break;
    default:           render_template_product(st, a); break;
    }
}

static void draw_guides_overlay(RectBox a) {
    ClipBox stage = clip_make(172, 24, 292, 318);
    unsigned bleed_col = 0xef4444u;
    unsigned safe_col = 0x38bdf8u;
    unsigned grid_col = 0x22d3eeu;

    /* Dashed outer bleed frame (6px inset) */
    int bx = a.x + 6, by = a.y + 6, bw = a.w - 12, bh = a.h - 12;
    for (int i = 0; i < bw; i += 6) {
        c_rect_a(stage, bx + i, by, ag_min(3, bw - i), 1, bleed_col, 190);
        c_rect_a(stage, bx + i, by + bh - 1, ag_min(3, bw - i), 1, bleed_col, 190);
    }
    for (int j = 0; j < bh; j += 6) {
        c_rect_a(stage, bx, by + j, 1, ag_min(3, bh - j), bleed_col, 190);
        c_rect_a(stage, bx + bw - 1, by + j, 1, ag_min(3, bh - j), bleed_col, 190);
    }

    /* Safe margin box (12px inset) */
    c_frame(stage, a.x + 12, a.y + 12, a.w - 24, a.h - 24, ag_blend(0x182234u, safe_col, 120));

    /* 3x3 Rule-of-Thirds grid */
    for (int k = 1; k <= 2; ++k) {
        int gx = a.x + (a.w * k) / 3;
        int gy = a.y + (a.h * k) / 3;
        c_rect_a(stage, gx, a.y + 1, 1, a.h - 2, grid_col, 85);
        c_rect_a(stage, a.x + 1, gy, a.w - 2, 1, grid_col, 85);
    }

    /* Print corner crop marks outside the artboard */
    int cm = 8, gap = 3;
    unsigned mk = 0x94a3b8u;
    /* Top-left */
    c_rect(stage, a.x - gap - cm, a.y, cm, 1, mk);
    c_rect(stage, a.x, a.y - gap - cm, 1, cm, mk);
    /* Top-right */
    c_rect(stage, a.x + a.w + gap, a.y, cm, 1, mk);
    c_rect(stage, a.x + a.w - 1, a.y - gap - cm, 1, cm, mk);
    /* Bottom-left */
    c_rect(stage, a.x - gap - cm, a.y + a.h - 1, cm, 1, mk);
    c_rect(stage, a.x, a.y + a.h + gap, 1, cm, mk);
    /* Bottom-right */
    c_rect(stage, a.x + a.w + gap, a.y + a.h - 1, cm, 1, mk);
    c_rect(stage, a.x + a.w - 1, a.y + a.h + gap, 1, cm, mk);
}

/* =========================================================================
 * File Export Engine (24-bit BMP Poster + CSS/HEX Brand Palette)
 * ========================================================================= */

static unsigned build_palette_text(const StudioState *st, char *buf, unsigned cap) {
    StrBuf sb;
    sb_init(&sb, buf, cap);

    sb_puts(&sb, "/* DesignCraft Brand Palette Export\n");
    sb_puts(&sb, " * Template: "); sb_puts(&sb, TMPL_NAMES[st->tmpl]); sb_putc(&sb, '\n');
    sb_puts(&sb, " * Harmony:  "); sb_puts(&sb, HARM_NAMES[st->harmony]);
    sb_puts(&sb, " (H:"); sb_put_int(&sb, st->hue);
    sb_puts(&sb, " S:"); sb_put_int(&sb, st->sat);
    sb_puts(&sb, "% V:"); sb_put_int(&sb, st->val); sb_puts(&sb, "%)\n");
    sb_puts(&sb, " * Base:     "); sb_puts(&sb, st->dark_base ? "Dark" : "Light");
    sb_puts(&sb, "   Accent: "); sb_put_int(&sb, st->accent_intensity); sb_puts(&sb, "%\n");
    sb_puts(&sb, " * Motif:    "); sb_puts(&sb, MOTIF_NAMES[st->motif]); sb_putc(&sb, '\n');
    sb_puts(&sb, " * Headline: "); sb_puts(&sb, st->headline); sb_putc(&sb, '\n');
    sb_puts(&sb, " * Contrast: ");
    sb_put_int(&sb, st->contrast_x10 / 10); sb_putc(&sb, '.');
    sb_put_int(&sb, st->contrast_x10 % 10); sb_puts(&sb, ":1\n");
    sb_puts(&sb, " */\n\n:root {\n");

    for (int i = 0; i < 5; ++i) {
        sb_puts(&sb, "  --");
        sb_puts(&sb, SWATCH_CSS[i]);
        sb_puts(&sb, ": ");
        sb_put_hex(&sb, st->pal[i]);
        sb_puts(&sb, "; /* ");
        sb_put_rgb_fn(&sb, st->pal[i]);
        sb_puts(&sb, " */\n");
    }
    sb_puts(&sb, "  --brand-ink: ");
    sb_put_hex(&sb, st->ink);
    sb_puts(&sb, "; /* ");
    sb_put_rgb_fn(&sb, st->ink);
    sb_puts(&sb, " */\n}\n\n/* HEX Swatches */\n");

    for (int i = 0; i < 5; ++i) {
        sb_puts(&sb, SWATCH_ROLES[i]);
        sb_puts(&sb, " ");
        sb_put_hex(&sb, st->pal[i]);
        sb_putc(&sb, '\n');
    }
    sb_puts(&sb, "INK ");
    sb_put_hex(&sb, st->ink);
    sb_putc(&sb, '\n');
    return sb.pos;
}

static void make_numbered_path(char *out, unsigned cap, const char *base,
                               const char *ext, int num) {
    StrBuf sb;
    sb_init(&sb, out, cap);
    sb_puts(&sb, base);
    if (num > 1) {
        sb_putc(&sb, '-');
        sb_put_int(&sb, num);
    }
    sb_puts(&sb, ext);
}

static long export_poster_bmp_path(const StudioState *st, const char *path) {
    RectBox a = get_artboard_rect(st->tmpl);
    /* Render clean artboard without editor guides before capturing pixels */
    render_artboard_artwork(st, a);
    return ag_save_bmp_region(path, a.x, a.y, a.w, a.h);
}

static long export_palette_txt_path(const StudioState *st, const char *path) {
    char txt[1536];
    unsigned len = build_palette_text(st, txt, (unsigned)sizeof(txt));
    return vibe_save_file(path, txt, len);
}

static void set_status_export(StudioState *st, const char *kind, const char *path, long rc) {
    StrBuf sb;
    sb_init(&sb, st->status_msg, sizeof(st->status_msg));
    if (rc >= 0) {
        sb_puts(&sb, "Saved ");
        sb_puts(&sb, path);
        sb_puts(&sb, " (");
        sb_put_int(&sb, rc);
        sb_puts(&sb, " B)");
        ag_scpy(st->top_badge, kind, (int)sizeof(st->top_badge));
    } else {
        sb_puts(&sb, "Export failed (err ");
        sb_put_int(&sb, -rc);
        sb_puts(&sb, ")");
        ag_scpy(st->top_badge, "SAVE ERR", (int)sizeof(st->top_badge));
    }
}

static void action_export_bmp(StudioState *st) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_numbered_path(path, sizeof(path), "/home/user/poster", ".bmp", n);
        rc = export_poster_bmp_path(st, path);
        if (rc != -VIBE_EEXIST) break;
    }
    set_status_export(st, "BMP SAVED", path, rc);
}

static void action_export_palette(StudioState *st) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_numbered_path(path, sizeof(path), "/home/user/palette", ".txt", n);
        rc = export_palette_txt_path(st, path);
        if (rc != -VIBE_EEXIST) break;
    }
    set_status_export(st, "PAL SAVED", path, rc);
}

/* =========================================================================
 * Custom Studio Widgets (Rainbow Hue, Live Gradient Sliders & Color Wheel)
 * ========================================================================= */

static int draw_hue_slider(int x, int y, int w, int h, int *hue,
                           int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h)) {
        int rel = ag_clamp(mx - (x + 2), 0, ag_max(w - 5, 1));
        int nv = (rel * 359) / ag_max(w - 5, 1);
        nv = ag_clamp(nv, 0, 359);
        if (nv != *hue) { *hue = nv; changed = 1; }
    }
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    ag_text(x + 4, y + 2, "Hue", AG_MUTED);
    char num[16];
    StrBuf sb;
    sb_init(&sb, num, sizeof(num));
    sb_put_int(&sb, *hue);
    sb_puts(&sb, "d");
    ag_text(x + w - ag_slen(num) * 6 - 4, y + 2, num, AG_TEXT);

    int track_x = x + 3, track_y = y + 10, track_w = w - 6, track_h = h - 12;
    for (int i = 0; i < track_w; ++i) {
        int th = (i * 359) / ag_max(track_w - 1, 1);
        ag_rect(track_x + i, track_y, 1, track_h, ag_hsv(th, 235, 245));
    }
    int tx = track_x + (*hue * (track_w - 1)) / 359;
    ag_rect(tx - 1, track_y - 1, 3, track_h + 2, 0xffffffu);
    ag_rect(tx, track_y, 1, track_h, 0x000000u);
    return changed;
}

static int draw_grad_slider(int x, int y, int w, int h, const char *label,
                            int *val, int vmin, int vmax,
                            unsigned c_lo, unsigned c_hi,
                            int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (x + 3), 0, ag_max(w - 6, 1));
        int nv = vmin + (rel * (vmax - vmin)) / ag_max(w - 6, 1);
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    ag_text(x + 4, y + 2, label, AG_MUTED);
    char num[16];
    StrBuf sb;
    sb_init(&sb, num, sizeof(num));
    sb_put_int(&sb, *val);
    sb_putc(&sb, '%');
    ag_text(x + w - ag_slen(num) * 6 - 4, y + 2, num, AG_TEXT);

    int track_x = x + 3, track_y = y + 10, track_w = w - 6, track_h = h - 12;
    ag_grad_h(track_x, track_y, track_w, track_h, c_lo, c_hi);
    int v = ag_clamp(*val, vmin, vmax);
    int tx = track_x + ((v - vmin) * (track_w - 1)) / ag_max(vmax - vmin, 1);
    ag_rect(tx - 1, track_y - 1, 3, track_h + 2, 0xffffffu);
    ag_rect(tx, track_y, 1, track_h, 0x000000u);
    return changed;
}

static int draw_color_wheel(int cx, int cy, int r_in, int r_out, StudioState *st,
                            int clicked, int mx, int my) {
    int changed = 0;
    if (clicked) {
        int dx = mx - cx, dy = my - cy;
        int d2 = dx * dx + dy * dy;
        if (d2 >= 16 && d2 <= (r_out + 4) * (r_out + 4)) {
            int nh = atan2_deg(dx, -dy);
            if (nh != st->hue) {
                st->hue = nh;
                changed = 1;
            }
        }
    }

    int sv_s = (ag_clamp(st->sat, 25, 100) * 255) / 100;
    int sv_v = (ag_clamp(st->val, 40, 100) * 255) / 100;
    int ri2 = r_in * r_in, ro2 = r_out * r_out;

    for (int dy = -r_out; dy <= r_out; ++dy) {
        for (int dx = -r_out; dx <= r_out; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= ri2 && d2 <= ro2) {
                int deg = atan2_deg(dx, -dy);
                ag_px(cx + dx, cy + dy, ag_hsv(deg, sv_s, sv_v));
            }
        }
    }
    ag_circle(cx, cy, r_out, AG_BORDER2);
    ag_circle(cx, cy, r_in, AG_BORDER);

    /* Draw harmony polygon lines inside the ring */
    int rm = (r_in + r_out) / 2;
    int px[3], py[3];
    for (int i = 0; i < 3; ++i) {
        int h = st->pal_hue[i];
        px[i] = cx + (rm * ag_sin256(h)) / 256;
        py[i] = cy - (rm * ag_cos256(h)) / 256;
    }
    ClipBox wcb = clip_make(cx - r_out - 4, cy - r_out - 4, r_out * 2 + 8, r_out * 2 + 8);
    c_line_a(wcb, cx, cy, px[0], py[0], 0xffffffu, 150);
    c_line_a(wcb, px[0], py[0], px[1], py[1], st->pal[1], 210);
    c_line_a(wcb, px[0], py[0], px[2], py[2], st->pal[2], 210);
    if (st->harmony == HARM_TRIAD || st->harmony == HARM_SPLIT || st->harmony == HARM_ANALOG) {
        c_line_a(wcb, px[1], py[1], px[2], py[2], 0x94a3b8u, 140);
    }

    /* Center base color preview dot */
    ag_fill_circle(cx, cy, 5, st->pal[0]);
    ag_circle(cx, cy, 5, 0xffffffu);

    /* Harmony node markers on the ring */
    for (int i = 2; i >= 0; --i) {
        int nr = (i == 0) ? 4 : 3;
        ag_fill_circle(px[i], py[i], nr, st->pal[i]);
        ag_circle(px[i], py[i], nr + 1, i == 0 ? 0xffffffu : 0x0b0f17u);
    }
    return changed;
}

/* =========================================================================
 * Full 640x360 Studio Render & Immediate-Mode UI Interaction
 * ========================================================================= */

static void apply_preset(StudioState *st, int idx) {
    idx %= PRESET_COUNT;
    if (idx < 0) idx += PRESET_COUNT;
    st->preset_idx = idx;
    ag_scpy(st->headline, COPY_PRESETS[idx].headline, (int)sizeof(st->headline));
}

static void reset_defaults(StudioState *st) {
    st->tmpl = TMPL_POSTER;
    st->harmony = HARM_TRIAD;
    st->motif = MOTIF_WAVES;
    st->hue = 205;
    st->sat = 82;
    st->val = 94;
    st->accent_intensity = 76;
    st->dark_base = 1;
    st->show_guides = 1;
    st->role_shift = 0;
    st->selected_swatch = 0;
    st->editing_text = 0;
    apply_preset(st, 0);
    update_palette(st);
    ag_scpy(st->top_badge, "TRIADIC", (int)sizeof(st->top_badge));
    ag_scpy(st->status_msg,
            "1-4:Tmpl R:Harm M:Motif D:Base G:Grid E:Edit S:BMP P:Pal Q:Quit",
            (int)sizeof(st->status_msg));
}

static void randomize_studio(StudioState *st) {
    st->hue = (int)(next_rng(st) % 360u);
    st->sat = 58 + (int)(next_rng(st) % 38u);
    st->val = 74 + (int)(next_rng(st) % 24u);
    st->accent_intensity = 45 + (int)(next_rng(st) % 52u);
    st->harmony = (int)(next_rng(st) % (unsigned)HARM_COUNT);
    st->motif = (int)(next_rng(st) % (unsigned)MOTIF_COUNT);
    st->role_shift = 0;
    update_palette(st);
    ag_scpy(st->top_badge, "RANDOMIZED", (int)sizeof(st->top_badge));
    ag_scpy(st->status_msg, "Generated fresh harmonious brand palette & motif.",
            (int)sizeof(st->status_msg));
}

static void render_studio(StudioState *st, int clicked, int mx, int my) {
    /* If user clicks outside the headline box while editing, finish text edit */
    if (clicked && st->editing_text && !ag_hit(mx, my, 26, 145, 120, 17)) {
        st->editing_text = 0;
        if (!st->headline[0]) apply_preset(st, st->preset_idx);
    }

    ag_clear(AG_BG);

    /* Top Chrome Bar */
    ag_topbar("DESIGNCRAFT", "Graphic & Brand Studio", st->top_badge);

    /* =====================================================================
     * LEFT PANEL (x = 0..172, y = 24..342)
     * ===================================================================== */
    ag_panel(0, 24, 172, 318, AG_PANEL, AG_BORDER);

    ag_text(6, 28, "TEMPLATE", AG_MUTED);
    if (ag_button(6, 37, 78, 17, "Tech Poster", st->tmpl == TMPL_POSTER,
                  st->pal[0], clicked, mx, my)) {
        st->tmpl = TMPL_POSTER;
        ag_scpy(st->top_badge, "TECH POSTER", (int)sizeof(st->top_badge));
    }
    if (ag_button(88, 37, 78, 17, "Event Badge", st->tmpl == TMPL_BADGE,
                  st->pal[0], clicked, mx, my)) {
        st->tmpl = TMPL_BADGE;
        ag_scpy(st->top_badge, "EVENT BADGE", (int)sizeof(st->top_badge));
    }
    if (ag_button(6, 57, 78, 17, "Album Cover", st->tmpl == TMPL_ALBUM,
                  st->pal[0], clicked, mx, my)) {
        st->tmpl = TMPL_ALBUM;
        ag_scpy(st->top_badge, "ALBUM COVER", (int)sizeof(st->top_badge));
    }
    if (ag_button(88, 57, 78, 17, "Product Card", st->tmpl == TMPL_PRODUCT,
                  st->pal[0], clicked, mx, my)) {
        st->tmpl = TMPL_PRODUCT;
        ag_scpy(st->top_badge, "PRODUCT CRD", (int)sizeof(st->top_badge));
    }

    ag_rect(6, 78, 160, 1, AG_BORDER);
    ag_text(6, 82, "MOTIF GRAPHIC", AG_MUTED);
    if (ag_button(6, 91, 78, 17, "Geo Waves", st->motif == MOTIF_WAVES,
                  st->pal[1], clicked, mx, my)) {
        st->motif = MOTIF_WAVES;
    }
    if (ag_button(88, 91, 78, 17, "Orbit Rings", st->motif == MOTIF_ORBIT,
                  st->pal[1], clicked, mx, my)) {
        st->motif = MOTIF_ORBIT;
    }
    if (ag_button(6, 111, 78, 17, "Bauhaus", st->motif == MOTIF_BAUHAUS,
                  st->pal[1], clicked, mx, my)) {
        st->motif = MOTIF_BAUHAUS;
    }
    if (ag_button(88, 111, 78, 17, "Radial Burst", st->motif == MOTIF_BURST,
                  st->pal[1], clicked, mx, my)) {
        st->motif = MOTIF_BURST;
    }

    ag_rect(6, 132, 160, 1, AG_BORDER);
    ag_text(6, 136, "HEADLINE & CANVAS", AG_MUTED);

    /* Headline Preset Switcher + Inline Edit Field */
    if (ag_button(6, 145, 18, 17, "<", 0, AG_ACCENT, clicked, mx, my)) {
        st->editing_text = 0;
        apply_preset(st, st->preset_idx - 1);
    }
    {
        unsigned bd = st->editing_text ? AG_WARN : AG_BORDER2;
        unsigned bg = st->editing_text ? 0x1a2233u : AG_WELL;
        ag_panel(26, 145, 120, 17, bg, bd);
        if (st->editing_text) {
            ag_rect(27, 146, 118, 1, AG_WARN);
            char disp[HEADLINE_MAX + 2];
            ag_scpy(disp, st->headline, HEADLINE_MAX + 1);
            int dl = ag_slen(disp);
            if (st->cursor_on && dl < HEADLINE_MAX + 1) {
                disp[dl] = '_';
                disp[dl + 1] = 0;
            }
            ag_text_clip(30, 150, 112, disp, 0xffffffu);
        } else {
            ag_text_clip(30, 150, 112, st->headline, AG_TEXT);
        }
        if (clicked && ag_hit(mx, my, 26, 145, 120, 17)) {
            st->editing_text = !st->editing_text;
            if (st->editing_text) {
                ag_scpy(st->top_badge, "EDIT TEXT", (int)sizeof(st->top_badge));
                ag_scpy(st->status_msg, "EDIT MODE: Type headline, Backspace, Enter=Done",
                        (int)sizeof(st->status_msg));
            } else {
                if (!st->headline[0]) apply_preset(st, st->preset_idx);
                ag_scpy(st->top_badge, HARM_NAMES[st->harmony], (int)sizeof(st->top_badge));
            }
        }
    }
    if (ag_button(148, 145, 18, 17, ">", 0, AG_ACCENT, clicked, mx, my)) {
        st->editing_text = 0;
        apply_preset(st, st->preset_idx + 1);
    }

    /* Dark/Light Base & Grid/Bleed Guides Toggles */
    if (ag_button(6, 165, 78, 17, st->dark_base ? "Base: Dark" : "Base: Light",
                  !st->dark_base, AG_WARN, clicked, mx, my)) {
        st->dark_base = !st->dark_base;
        update_palette(st);
    }
    if (ag_button(88, 165, 78, 17, st->show_guides ? "Guides: On" : "Guides: Off",
                  st->show_guides, AG_ACCENT, clicked, mx, my)) {
        st->show_guides = !st->show_guides;
    }

    /* Accent Intensity Slider */
    if (draw_grad_slider(6, 185, 160, 18, "Accent", &st->accent_intensity, 0, 100,
                         ag_blend(st->pal[3], st->pal[2], 60), st->pal[2],
                         clicked, mx, my)) {
        update_palette(st);
    }

    ag_rect(6, 206, 160, 1, AG_BORDER);
    ag_text(6, 210, "COLOR ENGINE", AG_MUTED);

    /* Base Hue / Saturation / Value Sliders */
    if (draw_hue_slider(6, 219, 160, 19, &st->hue, clicked, mx, my)) {
        update_palette(st);
    }
    if (draw_grad_slider(6, 241, 160, 19, "Saturation", &st->sat, 0, 100,
                         ag_hsv(st->hue, 0, (st->val * 255) / 100),
                         ag_hsv(st->hue, 255, (st->val * 255) / 100),
                         clicked, mx, my)) {
        update_palette(st);
    }
    if (draw_grad_slider(6, 263, 160, 19, "Value", &st->val, 15, 100,
                         0x141820u,
                         ag_hsv(st->hue, (st->sat * 255) / 100, 255),
                         clicked, mx, my)) {
        update_palette(st);
    }

    ag_rect(6, 286, 160, 1, AG_BORDER);
    ag_text(6, 290, "EXPORT & STUDIO", AG_MUTED);

    if (ag_button(6, 299, 78, 18, "Export BMP", 0, AG_OK, clicked, mx, my)) {
        action_export_bmp(st);
    }
    if (ag_button(88, 299, 78, 18, "Export Pal", 0, AG_ACCENT2, clicked, mx, my)) {
        action_export_palette(st);
    }
    if (ag_button(6, 320, 78, 17, "Randomize", 0, AG_ACCENT, clicked, mx, my)) {
        randomize_studio(st);
    }
    if (ag_button(88, 320, 78, 17, "Reset", 0, AG_DANGER, clicked, mx, my)) {
        reset_defaults(st);
    }

    /* =====================================================================
     * CENTER ARTBOARD STAGE (x = 172..464, y = 24..342)
     * ===================================================================== */
    ag_rect(172, 24, 292, 318, AG_WELL);
    /* Subtle studio cutting-mat dot matrix */
    for (int gy = 32; gy < 336; gy += 12) {
        for (int gx = 180; gx < 458; gx += 12) {
            ag_px(gx, gy, 0x192232u);
        }
    }

    RectBox art = get_artboard_rect(st->tmpl);

    /* For Album Cover, draw a realistic vinyl disc peeking behind the right edge */
    if (st->tmpl == TMPL_ALBUM) {
        ClipBox stage = clip_make(172, 24, 292, 318);
        int vcx = art.x + art.w - 44;
        int vcy = art.y + art.h / 2;
        int vr = 94;
        c_fill_circle_a(stage, vcx + 4, vcy + 4, vr, 0x000000u, 110);
        c_fill_circle_a(stage, vcx, vcy, vr, 0x11151eu, 255);
        for (int gr = 42; gr < vr - 4; gr += 5) {
            c_circle_a(stage, vcx, vcy, gr, 0x263147u, 115);
        }
        c_circle_a(stage, vcx, vcy, vr, 0x3b4963u, 220);
        c_fill_circle_a(stage, vcx, vcy, 30, st->pal[0], 255);
        c_circle_a(stage, vcx, vcy, 26, st->pal[2], 220);
        c_fill_circle_a(stage, vcx, vcy, 5, AG_WELL, 255);
    }

    /* Soft layered drop shadow behind active artboard */
    ag_rect_a(art.x + 6, art.y + 6, art.w, art.h, 0x000000u, 95);
    ag_rect_a(art.x + 3, art.y + 3, art.w, art.h, 0x000000u, 115);

    /* Render active poster/card artwork */
    render_artboard_artwork(st, art);
    ag_frame(art.x - 1, art.y - 1, art.w + 2, art.h + 2, AG_BORDER2);

    /* Optional Grid / Bleed guides */
    if (st->show_guides) draw_guides_overlay(art);

    /* Subtle artboard dimension & spec caption at stage bottom */
    {
        char cap[64];
        StrBuf sb;
        sb_init(&sb, cap, sizeof(cap));
        sb_puts(&sb, TMPL_NAMES[st->tmpl]);
        sb_puts(&sb, "  ");
        sb_put_int(&sb, art.w);
        sb_putc(&sb, 'x');
        sb_put_int(&sb, art.h);
        sb_puts(&sb, "  ");
        sb_puts(&sb, st->dark_base ? "DARK" : "LIGHT");
        sb_puts(&sb, "  ");
        sb_puts(&sb, HARM_NAMES[st->harmony]);
        int cw = ag_slen(cap) * 6;
        ag_text(172 + (292 - cw) / 2, 328, cap, AG_MUTED);
    }

    /* =====================================================================
     * RIGHT SIDEBAR: HARMONY RULES, COLOR WHEEL & 5-SWATCH PALETTE
     * (x = 464..640, w = 176, y = 24..342)
     * ===================================================================== */
    ag_panel(464, 24, 176, 318, AG_PANEL, AG_BORDER);

    ag_text(470, 28, "HARMONY RULE", AG_MUTED);
    if (ag_button(470, 37, 90, 16, "Complementary", st->harmony == HARM_COMP,
                  st->pal[0], clicked, mx, my)) {
        st->harmony = HARM_COMP;
        update_palette(st);
        ag_scpy(st->top_badge, "COMPLEMENT", (int)sizeof(st->top_badge));
    }
    if (ag_button(564, 37, 70, 16, "Triadic", st->harmony == HARM_TRIAD,
                  st->pal[0], clicked, mx, my)) {
        st->harmony = HARM_TRIAD;
        update_palette(st);
        ag_scpy(st->top_badge, "TRIADIC", (int)sizeof(st->top_badge));
    }
    if (ag_button(470, 56, 80, 16, "Analogous", st->harmony == HARM_ANALOG,
                  st->pal[0], clicked, mx, my)) {
        st->harmony = HARM_ANALOG;
        update_palette(st);
        ag_scpy(st->top_badge, "ANALOGOUS", (int)sizeof(st->top_badge));
    }
    if (ag_button(554, 56, 80, 16, "Split-Comp", st->harmony == HARM_SPLIT,
                  st->pal[0], clicked, mx, my)) {
        st->harmony = HARM_SPLIT;
        update_palette(st);
        ag_scpy(st->top_badge, "SPLIT-COMP", (int)sizeof(st->top_badge));
    }
    if (ag_button(470, 75, 80, 16, "Monochrome", st->harmony == HARM_MONO,
                  st->pal[0], clicked, mx, my)) {
        st->harmony = HARM_MONO;
        update_palette(st);
        ag_scpy(st->top_badge, "MONOCHROME", (int)sizeof(st->top_badge));
    }
    /* Harmony angle readout pill */
    ag_panel(554, 75, 80, 16, AG_WELL, AG_BORDER);
    {
        const char *f = HARM_FORMULAS[st->harmony];
        int fw = ag_slen(f) * 6;
        ag_text(554 + ag_max((80 - fw) / 2, 2), 80, f, AG_ACCENT);
    }

    /* Interactive HSV Harmony Wheel + Contrast Telemetry Card */
    ag_panel(470, 95, 164, 72, AG_WELL, AG_BORDER);
    if (draw_color_wheel(504, 131, 18, 28, st, clicked, mx, my)) {
        update_palette(st);
    }
    {
        char line[24];
        StrBuf sb;
        sb_init(&sb, line, sizeof(line));
        sb_puts(&sb, "H: "); sb_put_int(&sb, st->hue); sb_puts(&sb, " deg");
        ag_text(540, 101, line, AG_TEXT);

        sb_init(&sb, line, sizeof(line));
        sb_puts(&sb, "S: "); sb_put_int(&sb, st->sat); sb_puts(&sb, "%");
        ag_text(540, 113, line, AG_TEXT);

        sb_init(&sb, line, sizeof(line));
        sb_puts(&sb, "V: "); sb_put_int(&sb, st->val); sb_puts(&sb, "%");
        ag_text(540, 125, line, AG_TEXT);

        ag_rect(540, 136, 88, 1, AG_BORDER);
        ag_text(540, 141, "CONTRAST", AG_MUTED);

        const char *grade = (st->contrast_x10 >= 70) ? "AAA" :
                            (st->contrast_x10 >= 45) ? "AA" :
                            (st->contrast_x10 >= 30) ? "AA-L" : "LOW";
        unsigned gc = (st->contrast_x10 >= 45) ? AG_OK :
                      (st->contrast_x10 >= 30) ? AG_WARN : AG_DANGER;
        sb_init(&sb, line, sizeof(line));
        sb_put_int(&sb, st->contrast_x10 / 10);
        sb_putc(&sb, '.');
        sb_put_int(&sb, st->contrast_x10 % 10);
        sb_puts(&sb, ":1 ");
        sb_puts(&sb, grade);
        ag_text(540, 153, line, gc);
    }

    /* 5-Swatch Brand Palette Header + Role Swap Button */
    ag_text(470, 173, "BRAND PALETTE (5)", AG_MUTED);
    if (ag_button(594, 170, 40, 13, "Swap", 0, st->pal[2], clicked, mx, my)) {
        st->role_shift = (st->role_shift + 1) % 3;
        update_palette(st);
    }

    /* 5 Live Swatch Cards with Exact #RRGGBB Hex + RGB Triples */
    for (int i = 0; i < 5; ++i) {
        int cy = 186 + i * 30;
        int sel = (st->selected_swatch == i);
        unsigned card_bg = sel ? AG_PANEL2 : AG_WELL;
        unsigned card_bd = sel ? st->pal[i] : AG_BORDER;
        ag_panel(470, cy, 164, 28, card_bg, card_bd);
        if (sel) ag_rect(470, cy + 1, 2, 26, st->pal[i]);

        /* Swatch Color Tile */
        ag_rect(474, cy + 3, 24, 22, st->pal[i]);
        ag_frame(474, cy + 3, 24, 22, sel ? 0xffffffu : AG_BORDER2);

        /* Role label & Exact #RRGGBB Hex Code */
        char hx[8];
        fmt_hex_rgb(hx, st->pal[i]);
        ag_text(503, cy + 4, SWATCH_ROLES[i], sel ? 0xffffffu : AG_TEXT);
        ag_text(586, cy + 4, hx, sel ? AG_ACCENT : 0xffffffu);

        /* Exact RGB readout */
        char rgb_s[24];
        StrBuf sb;
        sb_init(&sb, rgb_s, sizeof(rgb_s));
        sb_puts(&sb, "RGB ");
        sb_put_int(&sb, (long)((st->pal[i] >> 16) & 255u));
        sb_putc(&sb, ',');
        sb_put_int(&sb, (long)((st->pal[i] >> 8) & 255u));
        sb_putc(&sb, ',');
        sb_put_int(&sb, (long)(st->pal[i] & 255u));
        ag_text(503, cy + 16, rgb_s, AG_MUTED);

        if (clicked && ag_hit(mx, my, 470, cy, 164, 28)) {
            st->selected_swatch = i;
            StrBuf sb2;
            sb_init(&sb2, st->status_msg, sizeof(st->status_msg));
            sb_puts(&sb2, "--");
            sb_puts(&sb2, SWATCH_CSS[i]);
            sb_puts(&sb2, ": ");
            sb_puts(&sb2, hx);
            sb_puts(&sb2, "  (");
            sb_puts(&sb2, rgb_s);
            sb_putc(&sb2, ')');
        }
    }

    /* Bottom Status Bar */
    {
        char right[28];
        StrBuf sb;
        sb_init(&sb, right, sizeof(right));
        if (st->editing_text) {
            sb_puts(&sb, "EDIT: ENTER=DONE");
        } else {
            char hx[8];
            fmt_hex_rgb(hx, st->pal[st->selected_swatch]);
            sb_puts(&sb, SWATCH_ROLES[st->selected_swatch]);
            sb_putc(&sb, ' ');
            sb_puts(&sb, hx);
        }
        ag_statusbar(st->status_msg, right);
    }
}

/* =========================================================================
 * Keyboard Event Handling
 * ========================================================================= */

/* Returns 1 if application should exit cleanly, 0 otherwise. */
static int handle_key(StudioState *st, int key) {
    if (key == 27) return 1; /* Esc */

    if (st->editing_text) {
        if (key == '\n' || key == '\r') {
            st->editing_text = 0;
            if (!st->headline[0]) apply_preset(st, st->preset_idx);
            ag_scpy(st->top_badge, HARM_NAMES[st->harmony], (int)sizeof(st->top_badge));
            ag_scpy(st->status_msg, "Headline updated.", (int)sizeof(st->status_msg));
            return 0;
        }
        if (key == '\b' || key == 127) {
            int len = ag_slen(st->headline);
            if (len > 0) st->headline[len - 1] = 0;
            return 0;
        }
        if (key >= 32 && key <= 126) {
            int len = ag_slen(st->headline);
            if (len < HEADLINE_MAX) {
                st->headline[len] = vu_toupper((char)key);
                st->headline[len + 1] = 0;
            }
        }
        return 0;
    }

    switch (key) {
    case 'q':
    case 'Q':
        return 1;
    case '1': st->tmpl = TMPL_POSTER;  ag_scpy(st->top_badge, "TECH POSTER", (int)sizeof(st->top_badge)); break;
    case '2': st->tmpl = TMPL_BADGE;   ag_scpy(st->top_badge, "EVENT BADGE", (int)sizeof(st->top_badge)); break;
    case '3': st->tmpl = TMPL_ALBUM;   ag_scpy(st->top_badge, "ALBUM COVER", (int)sizeof(st->top_badge)); break;
    case '4': st->tmpl = TMPL_PRODUCT; ag_scpy(st->top_badge, "PRODUCT CRD", (int)sizeof(st->top_badge)); break;
    case 'r':
    case 'R':
        st->harmony = (st->harmony + 1) % HARM_COUNT;
        update_palette(st);
        ag_scpy(st->top_badge, HARM_NAMES[st->harmony], (int)sizeof(st->top_badge));
        break;
    case 'm':
    case 'M':
        st->motif = (st->motif + 1) % MOTIF_COUNT;
        break;
    case 'd':
    case 'D':
        st->dark_base = !st->dark_base;
        update_palette(st);
        break;
    case 'g':
    case 'G':
        st->show_guides = !st->show_guides;
        break;
    case 't':
    case 'T':
    case '\t':
        apply_preset(st, st->preset_idx + 1);
        break;
    case 'e':
    case 'E':
        st->editing_text = 1;
        ag_scpy(st->top_badge, "EDIT TEXT", (int)sizeof(st->top_badge));
        ag_scpy(st->status_msg, "EDIT MODE: Type headline, Backspace, Enter=Done",
                (int)sizeof(st->status_msg));
        break;
    case 'h':
    case '[':
        st->hue = wrap_hue(st->hue - 10);
        update_palette(st);
        break;
    case 'H':
    case ']':
        st->hue = wrap_hue(st->hue + 10);
        update_palette(st);
        break;
    case 'u':
        st->sat = ag_clamp(st->sat - 8, 0, 100);
        update_palette(st);
        break;
    case 'U':
        st->sat = ag_clamp(st->sat + 8, 0, 100);
        update_palette(st);
        break;
    case 'v':
        st->val = ag_clamp(st->val - 8, 15, 100);
        update_palette(st);
        break;
    case 'V':
        st->val = ag_clamp(st->val + 8, 15, 100);
        update_palette(st);
        break;
    case '-':
    case '_':
        st->accent_intensity = ag_clamp(st->accent_intensity - 10, 0, 100);
        update_palette(st);
        break;
    case '=':
    case '+':
        st->accent_intensity = ag_clamp(st->accent_intensity + 10, 0, 100);
        update_palette(st);
        break;
    case 'c':
    case 'C':
        st->role_shift = (st->role_shift + 1) % 3;
        update_palette(st);
        break;
    case 'x':
    case 'X':
        randomize_studio(st);
        break;
    case 's':
    case 'S':
        action_export_bmp(st);
        break;
    case 'p':
    case 'P':
        action_export_palette(st);
        break;
    default:
        break;
    }
    return 0;
}

/* =========================================================================
 * CLI Usage & Headless Self-Test Mode
 * ========================================================================= */

static void print_usage(void) {
    vibe_print("DesignCraft - Graphic Design, Poster & Brand Palette Studio\n");
    vibe_print("Usage: run designcraft [--help | --self-test]\n\n");
    vibe_print("Options:\n");
    vibe_print("  --help        Show this help message and exit\n");
    vibe_print("  --self-test   Generate Triadic palette + Tech Poster, export\n");
    vibe_print("                /home/user/designcraft-test.bmp and\n");
    vibe_print("                /home/user/designcraft-test.txt, verify, and exit\n\n");
    vibe_print("Interactive Controls (640x360 Studio):\n");
    vibe_print("  1-4           Switch template (Tech Poster, Event Badge, Album, Product)\n");
    vibe_print("  r             Cycle Color Harmony (Comp, Analog, Triadic, Split, Mono)\n");
    vibe_print("  m             Cycle Motif (Waves, Orbit, Bauhaus, Radial Burst)\n");
    vibe_print("  h/H, u/U, v/V Adjust Hue / Saturation / Value (or drag sliders/wheel)\n");
    vibe_print("  -/+           Adjust Accent intensity\n");
    vibe_print("  d / g / c     Toggle Dark/Light base, Grid/Bleed guides, Swap roles\n");
    vibe_print("  t / e         Cycle headline presets / Inline headline editor\n");
    vibe_print("  s / p         Export /home/user/poster.bmp & /home/user/palette.txt\n");
    vibe_print("  q / Esc       Quit cleanly\n");
}

static int run_self_test(void) {
    static StudioState st;
    vu_memset(&st, 0, sizeof(st));

    /* Allocate offscreen framebuffer + I/O scratch without opening GUI canvas */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("designcraft: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("designcraft: alloc io scratch failed\n");
            return 1;
        }
    }

    /* Exercise all 5 harmony rules & 4 templates/motifs offscreen */
    reset_defaults(&st);
    for (int h = 0; h < HARM_COUNT; ++h) {
        st.harmony = h;
        st.tmpl = h % TMPL_COUNT;
        st.motif = h % MOTIF_COUNT;
        update_palette(&st);
        render_studio(&st, 0, -1, -1);
    }

    /* Configure canonical Triadic + Tech Poster for self-test export */
    reset_defaults(&st);
    st.harmony = HARM_TRIAD;
    st.tmpl = TMPL_POSTER;
    st.motif = MOTIF_WAVES;
    st.hue = 205;
    st.sat = 82;
    st.val = 94;
    st.accent_intensity = 76;
    st.dark_base = 1;
    update_palette(&st);

    /* Verify Triadic harmony produced distinct chromatic swatches & high contrast */
    if (st.pal[0] == st.pal[1] || st.pal[1] == st.pal[2] || st.contrast_x10 < 45) {
        vibe_print("designcraft: triadic palette check failed\n");
        return 1;
    }

    const char *bmp_path = "/home/user/designcraft-test.bmp";
    const char *txt_path = "/home/user/designcraft-test.txt";

    long rc_bmp = export_poster_bmp_path(&st, bmp_path);
    if (rc_bmp < 0 && rc_bmp != -VIBE_EEXIST) {
        vibe_print("designcraft: bmp export failed\n");
        return 1;
    }
    long rc_txt = export_palette_txt_path(&st, txt_path);
    if (rc_txt < 0 && rc_txt != -VIBE_EEXIST) {
        vibe_print("designcraft: palette export failed\n");
        return 1;
    }

    /* Verify exported files on disk */
    unsigned char hdr[64];
    long rd_bmp = vibe_pread_file(bmp_path, hdr, sizeof(hdr), 0);
    if (rd_bmp < 54 || hdr[0] != 'B' || hdr[1] != 'M' || ag_rd16(hdr + 28) != 24u) {
        vibe_print("designcraft: bmp verify failed\n");
        return 1;
    }
    long sz_txt = vibe_file_size(txt_path);
    if (sz_txt < 120) {
        vibe_print("designcraft: palette verify failed\n");
        return 1;
    }

    vibe_print("designcraft: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("designcraft: unknown argument: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("designcraft: failed to open 640x360 studio canvas\n");
        return 1;
    }

    static StudioState st;
    vu_memset(&st, 0, sizeof(st));
    st.rng_state = (unsigned)vibe_clock_ms() ^ 0x51a7c3d1u;
    reset_defaults(&st);

    int dirty = 1;
    int last_blink = 0;

    for (;;) {
        if (dirty) {
            render_studio(&st, 0, -1, -1);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        int need_redraw = 0;

        long k = vibe_key();
        if (k < 0) break;
        while (k > 0) {
            if (handle_key(&st, (int)k)) return 0;
            need_redraw = 1;
            k = vibe_key();
            if (k < 0) return 0;
        }

        long cl = vibe_click();
        if (cl < 0) break;
        while (cl > 0) {
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            render_studio(&st, 1, mx, my);
            need_redraw = 1;
            cl = vibe_click();
            if (cl < 0) return 0;
        }

        if (st.editing_text) {
            unsigned long now = (unsigned long)vibe_clock_ms();
            int blink = (int)((now / 400ul) & 1ul);
            if (blink != last_blink) {
                last_blink = blink;
                st.cursor_on = blink;
                need_redraw = 1;
            }
        }

        if (need_redraw) {
            dirty = 1;
            continue;
        }

        if (vibe_sleep(20) < 0) break;
    }

    return 0;
}
