/* DeckCraft - Native x86-64 Presentation Slide Designer & Live Presenter
 * for VibeOS ArtCraft Creative Suite (640x360 freestanding ELF64).
 * Zero host libc; uses VibeOS syscalls via art_gfx.h and vibe_util.h. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants & Data Model
 * ========================================================================= */

#define DC_MAX_SLIDES   12
#define DC_MAX_BULLETS  6
#define DC_TITLE_MAX    64
#define DC_SUB_MAX      80
#define DC_BULLET_MAX   72
#define DC_PATH_MAX     128
#define DC_IO_BUF_SIZE  16384

#define DC_THUMB_W      96
#define DC_THUMB_H      54
#define DC_THUMBS_VIS   4

#define DC_STAGE_X      157
#define DC_STAGE_Y      60
#define DC_STAGE_W      448
#define DC_STAGE_H      252

#define DC_TRANS_MS     260

enum {
    LAYOUT_HERO    = 0,
    LAYOUT_BULLETS = 1,
    LAYOUT_TWO_COL = 2,
    LAYOUT_METRIC  = 3,
    LAYOUT_COUNT   = 4
};

enum {
    MOTIF_ORBIT = 0,
    MOTIF_PRISM = 1,
    MOTIF_WAVE  = 2,
    MOTIF_GRID  = 3,
    MOTIF_BURST = 4,
    MOTIF_COUNT = 5
};

enum {
    THEME_MIDNIGHT    = 0,
    THEME_SOLAR       = 1,
    THEME_EMERALD     = 2,
    THEME_ULTRAVIOLET = 3,
    THEME_COUNT       = 4
};

enum {
    EDIT_NONE     = -1,
    EDIT_TITLE    = 0,
    EDIT_SUBTITLE = 1,
    EDIT_BULLET0  = 2,
    EDIT_FIELD_COUNT = 2 + DC_MAX_BULLETS
};

enum {
    TRANS_WIPE_FWD = 0,
    TRANS_WIPE_REV = 1,
    TRANS_FADE     = 2
};

typedef struct {
    const char *name;
    const char *short_name;
    unsigned bg0;
    unsigned bg1;
    unsigned surface;
    unsigned surface2;
    unsigned border;
    unsigned title;
    unsigned subtitle;
    unsigned body;
    unsigned muted;
    unsigned accent;
    unsigned accent2;
    unsigned badge_fg;
    int is_light;
} DcTheme;

typedef struct {
    char title[DC_TITLE_MAX];
    char subtitle[DC_SUB_MAX];
    char bullets[DC_MAX_BULLETS][DC_BULLET_MAX];
    int bullet_count;
    int layout;
    int motif;
    int metrics[4];
} DcSlide;

typedef struct {
    int theme;
    int count;
    DcSlide slides[DC_MAX_SLIDES];
} DcDeck;

typedef struct {
    int x0, y0, x1, y1;
} DcClip;

typedef struct {
    int x, y, w, h;
    int valid;
} DcRect;

typedef struct {
    DcRect box[EDIT_FIELD_COUNT];
} DcHitMap;

/* =========================================================================
 * Themes & Metadata
 * ========================================================================= */

static const DcTheme g_themes[THEME_COUNT] = {
    /* 0: Midnight Studio (dark slate / cyan) */
    {
        "Midnight Studio", "Midnight",
        0x0b1220u, 0x162238u,
        0x16243bu, 0x1e304du, 0x2d456bu,
        0xf1f5f9u, 0x93c5fdu, 0xdbeafeu, 0x7389a8u,
        0x38bdf8u, 0x818cf8u, 0x07101eu, 0
    },
    /* 1: Solar Editorial (warm cream / amber) */
    {
        "Solar Editorial", "Solar",
        0xfdf6e9u, 0xf3e2c4u,
        0xfffbf2u, 0xf6e6cbu, 0xd9be96u,
        0x23170bu, 0x9a4a12u, 0x3b2a19u, 0x856e54u,
        0xd97706u, 0xc2410cu, 0xfffbf2u, 1
    },
    /* 2: Emerald Tech (deep forest / mint) */
    {
        "Emerald Tech", "Emerald",
        0x071a14u, 0x0f2f24u,
        0x103025u, 0x174234u, 0x245c49u,
        0xecfdf5u, 0x6ee7b7u, 0xd1fae5u, 0x6b9e8bu,
        0x34d399u, 0x2dd4bfu, 0x041d14u, 0
    },
    /* 3: Ultraviolet Keynote (indigo / magenta) */
    {
        "Ultraviolet Keynote", "Ultraviolet",
        0x130c2bu, 0x26134au,
        0x221444u, 0x311d5eu, 0x513191u,
        0xfaf5ffu, 0xf0abfcu, 0xe9d5ffu, 0x9d86c4u,
        0xe879f9u, 0x818cf8u, 0x16092eu, 0
    }
};

static const char *const g_layout_names[LAYOUT_COUNT] = {
    "Title Hero", "Title+Bullets", "Two-Column", "Metric Chart"
};

static const char *const g_motif_names[MOTIF_COUNT] = {
    "Orbit", "Prism", "Wave", "Grid", "Burst"
};

/* =========================================================================
 * Application State & Buffers
 * ========================================================================= */

static DcDeck g_deck;
static DcDeck g_tmp_deck;
static unsigned char g_io_buf[DC_IO_BUF_SIZE];

static unsigned *g_main_fb = (unsigned *)0;
static unsigned *g_buf_a   = (unsigned *)0;
static unsigned *g_buf_b   = (unsigned *)0;
static unsigned *g_thumbs  = (unsigned *)0;

static int g_thumb_dirty[DC_MAX_SLIDES];
static int g_cur_slide   = 0;
static int g_thumb_scroll = 0;
static int g_present_mode = 0;
static int g_edit_field   = EDIT_NONE;
static int g_quit_req     = 0;
static int g_blink_on     = 1;

static int g_trans_active = 0;
static int g_trans_style  = TRANS_WIPE_FWD;
static unsigned g_trans_start_ms = 0;
static int g_present_trans_toggle = 0;

static char g_status[96];
static char g_last_deck_path[DC_PATH_MAX];
static DcHitMap g_stage_hits;

/* =========================================================================
 * Freestanding String & Parsing Helpers
 * ========================================================================= */

static void dc_scat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void dc_scat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    dc_scat(dst, cap, num);
}

static void dc_set_status(const char *msg) {
    ag_scpy(g_status, msg, (int)sizeof(g_status));
}

static void dc_set_status2(const char *a, const char *b) {
    g_status[0] = 0;
    dc_scat(g_status, (int)sizeof(g_status), a);
    dc_scat(g_status, (int)sizeof(g_status), b);
}

static int dc_parse_int_prefix(const char *s, int *out, const char **next) {
    while (*s == ' ' || *s == '\t') ++s;
    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') ++s;
    if (*s < '0' || *s > '9') return 0;
    long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        if (v > 1000000) v = 1000000;
        ++s;
    }
    *out = neg ? (int)(-v) : (int)v;
    if (next) *next = s;
    return 1;
}

/* Extract the last integer in a metric bullet (e.g. "Blit Speed: 94%")
 * and populate a clean short label without the trailing number/colon. */
static int dc_parse_metric_bullet(const char *text, int fallback,
                                  char *label_out, int label_cap) {
    int len = ag_slen(text);
    int num_end = -1;
    int num_start = -1;
    for (int i = len - 1; i >= 0; --i) {
        if (text[i] >= '0' && text[i] <= '9') {
            num_end = i;
            while (i > 0 && text[i - 1] >= '0' && text[i - 1] <= '9') --i;
            num_start = i;
            break;
        }
    }
    int val = fallback;
    int cut = len;
    if (num_start >= 0 && num_end >= num_start) {
        int parsed = 0;
        for (int i = num_start; i <= num_end; ++i) {
            parsed = parsed * 10 + (text[i] - '0');
            if (parsed > 1000) parsed = 1000;
        }
        val = ag_clamp(parsed, 0, 100);
        cut = num_start;
        while (cut > 0 && (text[cut - 1] == ' ' || text[cut - 1] == ':' ||
                           text[cut - 1] == '-' || text[cut - 1] == '|')) {
            --cut;
        }
    }
    if (label_out && label_cap > 0) {
        int out_n = ag_min(cut, label_cap - 1);
        for (int i = 0; i < out_n; ++i) label_out[i] = text[i];
        label_out[out_n] = 0;
        if (out_n == 0) ag_scpy(label_out, "KPI", label_cap);
    }
    return ag_clamp(val, 0, 100);
}

static void dc_mark_all_thumbs_dirty(void) {
    for (int i = 0; i < DC_MAX_SLIDES; ++i) g_thumb_dirty[i] = 1;
}

static void dc_keep_thumb_visible(void) {
    if (g_cur_slide < g_thumb_scroll) g_thumb_scroll = g_cur_slide;
    if (g_cur_slide >= g_thumb_scroll + DC_THUMBS_VIS)
        g_thumb_scroll = g_cur_slide - DC_THUMBS_VIS + 1;
    int max_scroll = g_deck.count - DC_THUMBS_VIS;
    if (max_scroll < 0) max_scroll = 0;
    g_thumb_scroll = ag_clamp(g_thumb_scroll, 0, max_scroll);
}

/* =========================================================================
 * Clipped Alpha-Blended Drawing Primitives
 * ========================================================================= */

static inline void dc_px(const DcClip *c, int x, int y, unsigned rgb) {
    if (x >= c->x0 && x < c->x1 && y >= c->y0 && y < c->y1)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline void dc_px_a(const DcClip *c, int x, int y, unsigned rgb, int a) {
    if (a <= 0) return;
    if (x >= c->x0 && x < c->x1 && y >= c->y0 && y < c->y1) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = (a >= 255) ? (rgb & 0xffffffu) : ag_blend(*p, rgb, a);
    }
}

static void dc_rect(const DcClip *c, int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, c->x0), y0 = ag_max(y, c->y0);
    int x1 = ag_min(x + w, c->x1), y1 = ag_min(y + h, c->y1);
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static void dc_rect_a(const DcClip *c, int x, int y, int w, int h, unsigned rgb, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (a >= 255) { dc_rect(c, x, y, w, h, rgb); return; }
    int x0 = ag_max(x, c->x0), y0 = ag_max(y, c->y0);
    int x1 = ag_min(x + w, c->x1), y1 = ag_min(y + h, c->y1);
    if (x0 >= x1 || y0 >= y1) return;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static void dc_frame(const DcClip *c, int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    dc_rect(c, x, y, w, 1, rgb);
    dc_rect(c, x, y + h - 1, w, 1, rgb);
    dc_rect(c, x, y, 1, h, rgb);
    dc_rect(c, x + w - 1, y, 1, h, rgb);
}

static void dc_grad_v(const DcClip *c, int x, int y, int w, int h,
                      unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, c->x0), x1 = ag_min(x + w, c->x1);
    int y0 = ag_max(y, c->y0), y1 = ag_min(y + h, c->y1);
    if (x0 >= x1 || y0 >= y1) return;
    for (int j = y0; j < y1; ++j) {
        int a = (h > 1) ? ((j - y) * 255) / (h - 1) : 0;
        unsigned col = ag_blend(c0, c1, a);
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = col;
    }
}

static void dc_grad_h(const DcClip *c, int x, int y, int w, int h,
                      unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, c->x0), x1 = ag_min(x + w, c->x1);
    int y0 = ag_max(y, c->y0), y1 = ag_min(y + h, c->y1);
    if (x0 >= x1 || y0 >= y1) return;
    for (int i = x0; i < x1; ++i) {
        int a = (w > 1) ? ((i - x) * 255) / (w - 1) : 0;
        unsigned col = ag_blend(c0, c1, a);
        for (int j = y0; j < y1; ++j) ag_fb[j * AG_W + i] = col;
    }
}

/* Soft rounded card (1px clipped corners for clean modern look) */
static void dc_card(const DcClip *c, int x, int y, int w, int h,
                    unsigned bg, unsigned border, int alpha) {
    if (w < 4 || h < 4) { dc_rect_a(c, x, y, w, h, bg, alpha); return; }
    dc_rect_a(c, x + 1, y, w - 2, 1, bg, alpha);
    dc_rect_a(c, x, y + 1, w, h - 2, bg, alpha);
    dc_rect_a(c, x + 1, y + h - 1, w - 2, 1, bg, alpha);
    dc_rect(c, x + 1, y, w - 2, 1, border);
    dc_rect(c, x + 1, y + h - 1, w - 2, 1, border);
    dc_rect(c, x, y + 1, 1, h - 2, border);
    dc_rect(c, x + w - 1, y + 1, 1, h - 2, border);
}

static void dc_fill_circle_a(const DcClip *c, int cx, int cy, int r,
                             unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    int dy0 = ag_max(-r, c->y0 - cy);
    int dy1 = ag_min(r, c->y1 - 1 - cy);
    for (int dy = dy0; dy <= dy1; ++dy) {
        int y = cy + dy;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, c->x0);
        int x1 = ag_min(cx + dx, c->x1 - 1);
        unsigned *row = ag_fb + y * AG_W;
        if (a >= 255) {
            unsigned col = rgb & 0xffffffu;
            for (int x = x0; x <= x1; ++x) row[x] = col;
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void dc_ring_a(const DcClip *c, int cx, int cy, int r, int thick,
                      unsigned rgb, int a) {
    if (r <= 0 || thick <= 0 || a <= 0) return;
    int r_out = r + thick / 2;
    int r_in  = ag_max(0, r_out - thick);
    int ro2 = r_out * r_out;
    int ri2 = r_in * r_in;
    int dy0 = ag_max(-r_out, c->y0 - cy);
    int dy1 = ag_min(r_out, c->y1 - 1 - cy);
    for (int dy = dy0; dy <= dy1; ++dy) {
        int y = cy + dy;
        int dy2 = dy * dy;
        int dx_out = (int)ag_isqrt((unsigned)(ro2 - dy2));
        int dx_in  = (dy2 < ri2) ? (int)ag_isqrt((unsigned)(ri2 - dy2)) : -1;
        unsigned *row = ag_fb + y * AG_W;
        if (dx_in < 0) {
            int x0 = ag_max(cx - dx_out, c->x0);
            int x1 = ag_min(cx + dx_out, c->x1 - 1);
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
        } else {
            int lx0 = ag_max(cx - dx_out, c->x0);
            int lx1 = ag_min(cx - dx_in, c->x1 - 1);
            for (int x = lx0; x <= lx1; ++x) row[x] = ag_blend(row[x], rgb, a);
            int rx0 = ag_max(cx + dx_in, c->x0);
            int rx1 = ag_min(cx + dx_out, c->x1 - 1);
            for (int x = rx0; x <= rx1; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void dc_line_a(const DcClip *c, int x0, int y0, int x1, int y1,
                      unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dc_px_a(c, x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void dc_tri_a(const DcClip *c, int x0, int y0, int x1, int y1,
                     int x2, int y2, unsigned rgb, int a) {
    if (a <= 0) return;
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int ys = ag_max(y0, c->y0), ye = ag_min(y2, c->y1 - 1);
    for (int y = ys; y <= ye; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, c->x0), xb = ag_min(bx, c->x1 - 1);
        unsigned *row = ag_fb + y * AG_W;
        if (a >= 255) {
            unsigned col = rgb & 0xffffffu;
            for (int x = xa; x <= xb; ++x) row[x] = col;
        } else {
            for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void dc_char(const DcClip *c, int x, int y, char ch, unsigned rgb, int scale) {
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126 || scale < 1) return;
    const unsigned char *col = ag_font5x7[uc - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                if (scale == 1) dc_px(c, x + i, y + j, rgb);
                else dc_rect(c, x + i * scale, y + j * scale, scale, scale, rgb);
            }
        }
    }
}

static void dc_text_s(const DcClip *c, int x, int y, int max_w,
                      const char *s, unsigned rgb, int scale) {
    if (!s || scale < 1 || max_w < 5 * scale) return;
    int step = 6 * scale;
    int x_end = x + max_w - 5 * scale;
    while (*s && x <= x_end) {
        dc_char(c, x, y, *s++, rgb, scale);
        x += step;
    }
}

/* Word-wrapped clipped text renderer. Returns total height used in pixels. */
static int dc_draw_wrapped(const DcClip *c, int x, int y, int max_w,
                           int max_lines, const char *s, unsigned rgb,
                           int scale, int shadow, unsigned shadow_col) {
    if (!s || !*s || scale < 1 || max_lines < 1) return 0;
    int step = 6 * scale;
    int max_chars = max_w / step;
    if (max_chars < 1) max_chars = 1;
    int line_h = 7 * scale + (scale >= 3 ? 5 : (scale == 2 ? 4 : 3));
    int drawn = 0;
    const char *p = s;

    while (*p && drawn < max_lines) {
        while (*p == ' ') ++p;
        if (!*p) break;

        int len = 0;
        int last_space = -1;
        while (p[len] && len < max_chars) {
            if (p[len] == ' ') last_space = len;
            ++len;
        }
        int take = len;
        if (p[len] && last_space > 0) take = last_space;
        if (drawn == max_lines - 1 && p[take]) {
            /* Last line: clamp cleanly with ellipsis if truncated */
            int draw_n = take;
            if (draw_n > max_chars - 2 && max_chars >= 4) draw_n = max_chars - 2;
            for (int i = 0; i < draw_n; ++i) {
                if (shadow) dc_char(c, x + i * step + 1, y + drawn * line_h + 1,
                                    p[i], shadow_col, scale);
                dc_char(c, x + i * step, y + drawn * line_h, p[i], rgb, scale);
            }
            if (max_chars >= 4) {
                dc_char(c, x + draw_n * step, y + drawn * line_h, '.', rgb, scale);
                dc_char(c, x + (draw_n + 1) * step, y + drawn * line_h, '.', rgb, scale);
            }
            ++drawn;
            break;
        }
        for (int i = 0; i < take; ++i) {
            if (shadow) dc_char(c, x + i * step + 1, y + drawn * line_h + 1,
                                p[i], shadow_col, scale);
            dc_char(c, x + i * step, y + drawn * line_h, p[i], rgb, scale);
        }
        p += take;
        ++drawn;
    }
    return drawn * line_h;
}

static int dc_measure_lines(const char *s, int max_w, int scale) {
    if (!s || !*s) return 1;
    int max_chars = max_w / (6 * scale);
    if (max_chars < 1) max_chars = 1;
    int lines = 0;
    const char *p = s;
    while (*p && lines < 16) {
        while (*p == ' ') ++p;
        if (!*p) break;
        int len = 0, last_space = -1;
        while (p[len] && len < max_chars) {
            if (p[len] == ' ') last_space = len;
            ++len;
        }
        int take = (p[len] && last_space > 0) ? last_space : len;
        p += take;
        ++lines;
    }
    return lines > 0 ? lines : 1;
}

/* =========================================================================
 * 5 Accent Graphic Motifs (Virtual 640x360 Mapped to Any Viewport)
 * ========================================================================= */

#define VX(x) (sx + ((x) * sw) / 640)
#define VY(y) (sy + ((y) * sh) / 360)
#define VW(w) (((w) * sw) / 640)
#define VH(h) (((h) * sh) / 360)

static void dc_draw_motif(const DcClip *c, int sx, int sy, int sw, int sh,
                          int motif, const DcTheme *th) {
    int a_soft = th->is_light ? 30 : 28;
    int a_mid  = th->is_light ? 54 : 46;
    int a_hi   = th->is_light ? 90 : 84;

    switch (motif % MOTIF_COUNT) {
    case MOTIF_ORBIT: {
        int cx = VX(524), cy = VY(138);
        dc_fill_circle_a(c, cx, cy, VW(142), th->accent2, a_soft);
        dc_fill_circle_a(c, cx, cy, VW(92),  th->accent,  a_soft);
        dc_ring_a(c, cx, cy, VW(152), ag_max(1, VW(2)), th->accent,  a_mid);
        dc_ring_a(c, cx, cy, VW(110), ag_max(1, VW(2)), th->accent2, a_hi);
        dc_ring_a(c, cx, cy, VW(68),  ag_max(1, VW(2)), th->accent,  a_hi);
        dc_fill_circle_a(c, cx, cy, VW(26), th->accent, a_mid);
        /* Orbiting nodes using sin/cos */
        for (int k = 0; k < 3; ++k) {
            int deg = 35 + k * 115;
            int rr = (k == 0) ? VW(152) : ((k == 1) ? VW(110) : VW(68));
            int nx = cx + (rr * ag_cos256(deg)) / 256;
            int ny = cy + (rr * ag_sin256(deg)) / 256;
            dc_fill_circle_a(c, nx, ny, ag_max(3, VW(6)),
                             (k & 1) ? th->accent2 : th->accent, 180);
        }
        /* Subtle corner counter-glow */
        dc_fill_circle_a(c, VX(44), VY(336), VW(96), th->accent, a_soft);
        break;
    }
    case MOTIF_PRISM: {
        /* Layered geometric shards on right & bottom-left */
        dc_tri_a(c, VX(420), VY(0),   VX(640), VY(0),   VX(640), VY(240), th->accent2, a_soft);
        dc_tri_a(c, VX(485), VY(0),   VX(640), VY(0),   VX(640), VY(170), th->accent,  a_mid);
        dc_tri_a(c, VX(520), VY(165), VX(640), VY(75),  VX(640), VY(335), th->accent2, a_mid);
        dc_tri_a(c, VX(468), VY(360), VX(640), VY(210), VX(640), VY(360), th->accent,  a_soft);
        dc_tri_a(c, VX(0),   VY(265), VX(120), VY(360), VX(0),   VY(360), th->accent2, a_soft);
        dc_line_a(c, VX(420), VY(0),   VX(640), VY(240), th->accent,  a_hi);
        dc_line_a(c, VX(485), VY(0),   VX(640), VY(170), th->accent2, a_hi);
        dc_line_a(c, VX(468), VY(360), VX(640), VY(210), th->accent,  a_hi);
        break;
    }
    case MOTIF_WAVE: {
        /* Multi-layered harmonic sine ribbons across lower backdrop */
        for (int layer = 0; layer < 3; ++layer) {
            int base_y = 266 + layer * 24;
            int amp = 26 - layer * 5;
            int phase = layer * 68;
            unsigned col = (layer == 1) ? th->accent2 : th->accent;
            int alpha = a_soft + layer * 10;
            int step = ag_max(2, sw / 160);
            for (int px = 0; px < sw; px += step) {
                int deg = (px * 420) / ag_max(1, sw) + phase;
                int wy = VY(base_y) + (VH(amp) * ag_sin256(deg)) / 256;
                int h = (sy + sh) - wy;
                if (h > 0) dc_rect_a(c, sx + px, wy, step, h, col, alpha);
                dc_rect_a(c, sx + px, wy, step, ag_max(1, VH(2)), col, a_hi);
            }
        }
        /* Subtle glowing crest dots */
        for (int d = 0; d < 6; ++d) {
            int vx = 72 + d * 102;
            int deg = (vx * 420) / 640;
            int vy = 266 + (26 * ag_sin256(deg)) / 256;
            dc_fill_circle_a(c, VX(vx), VY(vy), ag_max(2, VW(4)), th->accent, 150);
        }
        break;
    }
    case MOTIF_GRID: {
        /* Isometric / tech dot grid + circuit traces */
        int gx_step = ag_max(12, VW(28));
        int gy_step = ag_max(10, VH(28));
        for (int gy = sy + VH(18); gy < sy + sh - VH(12); gy += gy_step) {
            for (int gx = sx + VW(18); gx < sx + sw - VW(12); gx += gx_step) {
                dc_rect_a(c, gx, gy, ag_max(1, VW(2)), ag_max(1, VH(2)),
                          th->accent, a_mid);
            }
        }
        /* Circuit corner traces on top-right & bottom-right */
        dc_rect_a(c, VX(496), VY(22), VW(124), ag_max(1, VH(2)), th->accent, a_hi);
        dc_rect_a(c, VX(540), VY(38), VW(80),  ag_max(1, VH(2)), th->accent2, a_hi);
        dc_rect_a(c, VX(618), VY(22), ag_max(1, VW(2)), VH(94),  th->accent, a_hi);
        dc_fill_circle_a(c, VX(496), VY(22), ag_max(2, VW(4)), th->accent, 180);
        dc_fill_circle_a(c, VX(540), VY(38), ag_max(2, VW(4)), th->accent2, 180);
        dc_fill_circle_a(c, VX(618), VY(116), ag_max(2, VW(4)), th->accent, 180);
        dc_rect_a(c, VX(440), VY(324), VW(180), ag_max(1, VH(2)), th->accent2, a_mid);
        dc_fill_circle_a(c, VX(440), VY(324), ag_max(2, VW(4)), th->accent2, 160);
        break;
    }
    case MOTIF_BURST:
    default: {
        /* Radiant sunburst arcs + floating accent diamonds */
        int cx = VX(558), cy = VY(282);
        dc_fill_circle_a(c, cx, cy, VW(165), th->accent2, a_soft);
        dc_fill_circle_a(c, cx, cy, VW(112), th->accent,  a_soft);
        for (int deg = 175; deg <= 325; deg += 15) {
            int x1 = cx + (VW(220) * ag_cos256(deg)) / 256;
            int y1 = cy + (VW(220) * ag_sin256(deg)) / 256;
            dc_line_a(c, cx, cy, x1, y1, (deg % 30 == 0) ? th->accent : th->accent2, a_mid);
        }
        dc_ring_a(c, cx, cy, VW(82),  ag_max(1, VW(2)), th->accent, a_hi);
        dc_ring_a(c, cx, cy, VW(134), ag_max(1, VW(2)), th->accent2, a_mid);
        /* Accent diamond accents */
        for (int k = 0; k < 3; ++k) {
            int dx = VX(480 + k * 48), dy = VY(54 + k * 24), r = ag_max(4, VW(9 - k));
            unsigned col = (k & 1) ? th->accent2 : th->accent;
            dc_tri_a(c, dx, dy - r, dx + r, dy, dx - r, dy, col, a_hi);
            dc_tri_a(c, dx, dy + r, dx + r, dy, dx - r, dy, col, a_mid);
        }
        break;
    }
    }
}

/* =========================================================================
 * Full & Stage Slide Renderer (4 Distinct Layouts)
 * ========================================================================= */

static void dc_record_hit(DcHitMap *hits, int field, int x, int y, int w, int h) {
    if (!hits || field < 0 || field >= EDIT_FIELD_COUNT) return;
    hits->box[field].x = x;
    hits->box[field].y = y;
    hits->box[field].w = w;
    hits->box[field].h = h;
    hits->box[field].valid = 1;
}

static void dc_draw_edit_outline(const DcClip *c, const DcHitMap *hits,
                                 int edit_field, unsigned accent) {
    if (!hits || edit_field < 0 || edit_field >= EDIT_FIELD_COUNT) return;
    if (!hits->box[edit_field].valid) return;
    DcRect r = hits->box[edit_field];
    dc_frame(c, r.x - 2, r.y - 2, r.w + 4, r.h + 4, accent);
    dc_rect_a(c, r.x - 1, r.y - 1, r.w + 2, r.h + 2, accent, 26);
}

static void dc_render_slide(const DcSlide *sl, const DcTheme *th,
                            int slide_idx, int total_slides,
                            int sx, int sy, int sw, int sh,
                            DcHitMap *hits, int edit_field) {
    DcClip clip;
    clip.x0 = ag_max(sx, 0);
    clip.y0 = ag_max(sy, 0);
    clip.x1 = ag_min(sx + sw, AG_W);
    clip.y1 = ag_min(sy + sh, AG_H);
    const DcClip *c = &clip;

    if (hits) vu_memset(hits, 0, sizeof(*hits));

    int is_full = (sw >= 560);
    int shadow = th->is_light ? 0 : 1;
    unsigned shadow_col = 0x050810u;

    /* 1. Gradient background + top accent bar */
    dc_grad_v(c, sx, sy, sw, sh, th->bg0, th->bg1);
    dc_grad_h(c, sx, sy, sw, ag_max(2, VH(4)), th->accent, th->accent2);

    /* 2. Accent graphic motif */
    dc_draw_motif(c, sx, sy, sw, sh, sl->motif, th);

    /* 3. Layout-specific composition */
    switch (sl->layout % LAYOUT_COUNT) {
    case LAYOUT_HERO: {
        /* Eyebrow badge */
        char eyebrow[40];
        eyebrow[0] = 0;
        dc_scat(eyebrow, (int)sizeof(eyebrow), "SLIDE ");
        dc_scat_int(eyebrow, (int)sizeof(eyebrow), slide_idx + 1);
        dc_scat(eyebrow, (int)sizeof(eyebrow), " OF ");
        dc_scat_int(eyebrow, (int)sizeof(eyebrow), total_slides);
        dc_scat(eyebrow, (int)sizeof(eyebrow), "  |  ");
        dc_scat(eyebrow, (int)sizeof(eyebrow), th->short_name);

        int bx = VX(48), by = VY(56);
        int bw = ag_min(VW(320), ag_slen(eyebrow) * 6 + 16);
        int bh = ag_max(13, VH(20));
        dc_card(c, bx, by, bw, bh, th->surface, th->accent, 215);
        dc_text_s(c, bx + 8, by + (bh - 7) / 2, bw - 12, eyebrow, th->accent, 1);

        /* Accent bar above title */
        dc_grad_h(c, VX(48), VY(88), VW(64), ag_max(2, VH(4)), th->accent, th->accent2);

        /* Giant Hero Title */
        int tx = VX(48), ty = VY(104), tw = VW(544);
        int t_scale = is_full ? 3 : 2;
        if (dc_measure_lines(sl->title, tw, t_scale) > 2 && t_scale > 1) --t_scale;
        int th_used = dc_draw_wrapped(c, tx, ty, tw, 2,
                                      sl->title[0] ? sl->title : "(Untitled Slide)",
                                      th->title, t_scale, shadow, shadow_col);
        if (th_used < 18) th_used = 18;
        dc_record_hit(hits, EDIT_TITLE, tx, ty, tw, th_used);

        /* Subtitle */
        int sub_y = ty + th_used + VH(10);
        int sub_scale = (is_full && ag_slen(sl->subtitle) <= 42) ? 2 : 1;
        int sub_h = dc_draw_wrapped(c, tx, sub_y, VW(520), 2,
                                    sl->subtitle[0] ? sl->subtitle : "(Click to add subtitle)",
                                    th->subtitle, sub_scale, 0, 0);
        if (sub_h < 12) sub_h = 12;
        dc_record_hit(hits, EDIT_SUBTITLE, tx, sub_y, VW(520), sub_h);

        /* Feature highlight chips for bullets (up to 6 in 1 or 2 rows of 3) */
        int n = ag_clamp(sl->bullet_count, 0, DC_MAX_BULLETS);
        if (n > 0) {
            int cols = (n <= 3) ? n : 3;
            int rows = (n <= 3) ? 1 : 2;
            int chip_gap = ag_max(6, VW(12));
            int total_w = VW(544);
            int chip_w = (total_w - chip_gap * (cols - 1)) / cols;
            int chip_h = (rows == 1) ? ag_max(24, VH(38)) : ag_max(18, VH(28));
            int start_y = (rows == 1) ? VY(258) : VY(238);

            for (int i = 0; i < n; ++i) {
                int r = i / 3;
                int col = i % 3;
                int cx = VX(48) + col * (chip_w + chip_gap);
                int cy = start_y + r * (chip_h + ag_max(5, VH(8)));
                unsigned ac = (i & 1) ? th->accent2 : th->accent;
                dc_card(c, cx, cy, chip_w, chip_h, th->surface, th->border, 225);
                dc_rect(c, cx + 1, cy + 2, ag_max(2, VW(4)), chip_h - 4, ac);
                int pad_x = ag_max(7, VW(11));
                int max_l = (chip_h >= 24) ? 2 : 1;
                int lines = dc_measure_lines(sl->bullets[i], chip_w - pad_x - 4, 1);
                if (lines > max_l) lines = max_l;
                int text_h = lines * 10 - 3;
                int text_y = cy + ag_max(3, (chip_h - text_h) / 2);
                dc_draw_wrapped(c, cx + pad_x, text_y, chip_w - pad_x - 4,
                                max_l, sl->bullets[i], th->body, 1, 0, 0);
                dc_record_hit(hits, EDIT_BULLET0 + i, cx, cy, chip_w, chip_h);
            }
        }
        break;
    }

    case LAYOUT_BULLETS: {
        /* Left accent bar + header */
        int hx = VX(36), hy = VY(22);
        dc_grad_v(c, hx, hy + 2, ag_max(3, VW(5)), VH(52), th->accent, th->accent2);

        int tx = VX(50), tw = VW(550);
        int t_scale = 2;
        if (!is_full && ag_slen(sl->title) > 32) t_scale = 1;
        int th_used = dc_draw_wrapped(c, tx, hy, tw, 1,
                                      sl->title[0] ? sl->title : "(Untitled)",
                                      th->title, t_scale, shadow, shadow_col);
        if (th_used < 14) th_used = 14;
        dc_record_hit(hits, EDIT_TITLE, tx, hy, tw, th_used);

        int sub_y = hy + th_used + VH(4);
        int sub_h = dc_draw_wrapped(c, tx, sub_y, tw, 1,
                                    sl->subtitle[0] ? sl->subtitle : "(Subtitle)",
                                    th->subtitle, 1, 0, 0);
        if (sub_h < 10) sub_h = 10;
        dc_record_hit(hits, EDIT_SUBTITLE, tx, sub_y, tw, sub_h);

        /* Divider */
        int div_y = VY(84);
        dc_rect_a(c, VX(36), div_y, VW(568), 1, th->border, 220);

        /* Bullet rows */
        int n = ag_clamp(sl->bullet_count, 0, DC_MAX_BULLETS);
        if (n > 0) {
            int area_y = VY(96);
            int area_h = VY(324) - area_y;
            int gap = ag_max(4, VH(7));
            int row_h = (area_h - gap * (n - 1)) / n;
            int max_row_h = VH(48);
            if (row_h > max_row_h) row_h = max_row_h;

            /* Choose scale=2 in full Present mode if all bullets fit in 1 line */
            int b_scale = 1;
            if (is_full && row_h >= 34 && n <= 5) {
                int all_fit = 1;
                for (int i = 0; i < n; ++i) {
                    if (ag_slen(sl->bullets[i]) > 42) { all_fit = 0; break; }
                }
                if (all_fit) b_scale = 2;
            }

            int bw = VW(568);
            for (int i = 0; i < n; ++i) {
                int ry = area_y + i * (row_h + gap);
                unsigned card_bg = (i & 1) ? th->surface2 : th->surface;
                unsigned ac = (i & 1) ? th->accent2 : th->accent;
                dc_card(c, VX(36), ry, bw, row_h, card_bg, th->border, 215);

                /* Numbered accent pill */
                int pill_w = is_full ? 26 : 18;
                int pill_h = ag_min(row_h - 6, is_full ? 18 : 13);
                int pill_x = VX(44);
                int pill_y = ry + (row_h - pill_h) / 2;
                dc_card(c, pill_x, pill_y, pill_w, pill_h, ac, ac, 240);
                char idx_s[4];
                idx_s[0] = '0';
                idx_s[1] = (char)('1' + i);
                idx_s[2] = 0;
                dc_text_s(c, pill_x + (pill_w - 12) / 2, pill_y + (pill_h - 7) / 2,
                          14, idx_s, th->badge_fg, 1);

                /* Bullet text */
                int text_x = pill_x + pill_w + ag_max(6, VW(10));
                int text_w = (VX(36) + bw) - text_x - ag_max(6, VW(10));
                int max_l = (row_h >= 24 && b_scale == 1) ? 2 : 1;
                int lines = dc_measure_lines(sl->bullets[i], text_w, b_scale);
                if (lines > max_l) lines = max_l;
                int lh = 7 * b_scale + (b_scale == 2 ? 4 : 3);
                int th_b = lines * lh - (b_scale == 2 ? 4 : 3);
                int text_y = ry + ag_max(3, (row_h - th_b) / 2);
                dc_draw_wrapped(c, text_x, text_y, text_w, max_l,
                                sl->bullets[i], th->body, b_scale, 0, 0);
                dc_record_hit(hits, EDIT_BULLET0 + i, VX(36), ry, bw, row_h);
            }
        }
        break;
    }

    case LAYOUT_TWO_COL: {
        /* Header */
        int tx = VX(36), hy = VY(20), tw = VW(568);
        int t_scale = 2;
        if (!is_full && ag_slen(sl->title) > 32) t_scale = 1;
        int th_used = dc_draw_wrapped(c, tx, hy, tw, 1,
                                      sl->title[0] ? sl->title : "(Untitled)",
                                      th->title, t_scale, shadow, shadow_col);
        if (th_used < 14) th_used = 14;
        dc_record_hit(hits, EDIT_TITLE, tx, hy, tw, th_used);

        int sub_y = hy + th_used + VH(4);
        int sub_h = dc_draw_wrapped(c, tx, sub_y, tw, 1,
                                    sl->subtitle[0] ? sl->subtitle : "(Subtitle)",
                                    th->subtitle, 1, 0, 0);
        if (sub_h < 10) sub_h = 10;
        dc_record_hit(hits, EDIT_SUBTITLE, tx, sub_y, tw, sub_h);

        dc_rect_a(c, VX(36), VY(82), VW(568), 1, th->border, 220);

        /* Two side-by-side column cards */
        int cy = VY(94), ch = VY(324) - cy;
        int cw = VW(274);
        int lx = VX(36), rx = VX(330);

        dc_card(c, lx, cy, cw, ch, th->surface,  th->border, 225);
        dc_card(c, rx, cy, cw, ch, th->surface2, th->border, 225);
        dc_rect(c, lx + 1, cy + 1, cw - 2, ag_max(2, VH(4)), th->accent);
        dc_rect(c, rx + 1, cy + 1, cw - 2, ag_max(2, VH(4)), th->accent2);

        /* Column headers */
        int chdr_y = cy + ag_max(8, VH(13));
        dc_fill_circle_a(c, lx + 12, chdr_y + 3, 3, th->accent, 255);
        dc_text_s(c, lx + 20, chdr_y, cw - 26, "COLUMN 01", th->accent, 1);
        dc_fill_circle_a(c, rx + 12, chdr_y + 3, 3, th->accent2, 255);
        dc_text_s(c, rx + 20, chdr_y, cw - 26, "COLUMN 02", th->accent2, 1);

        int col_top = chdr_y + ag_max(14, VH(20));
        int slot_h = (cy + ch - col_top - 8) / 3;

        int n = ag_clamp(sl->bullet_count, 0, DC_MAX_BULLETS);
        for (int i = 0; i < n; ++i) {
            int is_right = (i >= 3);
            int slot = i % 3;
            int bx = (is_right ? rx : lx) + ag_max(8, VW(12));
            int by = col_top + slot * slot_h;
            int bw = cw - ag_max(16, VW(24));
            unsigned ac = is_right ? th->accent2 : th->accent;

            /* Subtle separator between items */
            if (slot > 0) dc_rect_a(c, bx, by - 3, bw, 1, th->border, 150);

            /* Bullet marker + wrapped text */
            dc_rect(c, bx, by + 4, 4, 4, ac);
            int max_l = (slot_h >= 34) ? 3 : ((slot_h >= 22) ? 2 : 1);
            dc_draw_wrapped(c, bx + 9, by + 2, bw - 10, max_l,
                            sl->bullets[i], th->body, 1, 0, 0);
            dc_record_hit(hits, EDIT_BULLET0 + i, bx - 2, by, bw + 4, slot_h - 4);
        }
        break;
    }

    case LAYOUT_METRIC:
    default: {
        /* Header */
        int tx = VX(36), hy = VY(18), tw = VW(568);
        int t_scale = 2;
        if (!is_full && ag_slen(sl->title) > 32) t_scale = 1;
        int th_used = dc_draw_wrapped(c, tx, hy, tw, 1,
                                      sl->title[0] ? sl->title : "(Untitled)",
                                      th->title, t_scale, shadow, shadow_col);
        if (th_used < 14) th_used = 14;
        dc_record_hit(hits, EDIT_TITLE, tx, hy, tw, th_used);

        int sub_y = hy + th_used + VH(3);
        int sub_h = dc_draw_wrapped(c, tx, sub_y, tw, 1,
                                    sl->subtitle[0] ? sl->subtitle : "(Subtitle)",
                                    th->subtitle, 1, 0, 0);
        if (sub_h < 10) sub_h = 10;
        dc_record_hit(hits, EDIT_SUBTITLE, tx, sub_y, tw, sub_h);

        /* Parse 4 metric bars from bullets 0..3 (or slide->metrics fallback) */
        int vals[4];
        char labels[4][24];
        int sum = 0, peak = 0;
        for (int i = 0; i < 4; ++i) {
            if (i < sl->bullet_count && sl->bullets[i][0]) {
                vals[i] = dc_parse_metric_bullet(sl->bullets[i], sl->metrics[i],
                                                 labels[i], 24);
            } else {
                vals[i] = ag_clamp(sl->metrics[i], 0, 100);
                labels[i][0] = 'M';
                labels[i][1] = (char)('1' + i);
                labels[i][2] = 0;
            }
            sum += vals[i];
            if (vals[i] > peak) peak = vals[i];
        }
        int avg = (sum + 2) / 4;

        /* Left Chart Card */
        int cx = VX(36), cy = VY(86), cw = VW(362), ch = VY(326) - cy;
        dc_card(c, cx, cy, cw, ch, th->surface, th->border, 232);
        dc_text_s(c, cx + 10, cy + 8, cw - 20, "METRIC CHART (LIVE FROM BULLETS 1-4)",
                  th->muted, 1);

        int plot_x = cx + ag_max(28, VW(38));
        int plot_y = cy + ag_max(24, VH(34));
        int plot_w = cw - ag_max(38, VW(52));
        int plot_h = ch - ag_max(50, VH(70));

        /* Gridlines at 0, 25, 50, 75, 100% */
        for (int g = 0; g <= 4; ++g) {
            int gy = plot_y + plot_h - (plot_h * g) / 4;
            dc_rect_a(c, plot_x, gy, plot_w, 1, th->border, (g == 0) ? 240 : 120);
            if (g == 0 || g == 2 || g == 4) {
                char tick[8];
                ag_int_str(tick, g * 25);
                dc_text_s(c, cx + 6, gy - 3, 26, tick, th->muted, 1);
            }
        }

        /* 4 Vertical Gradient Bars */
        int col_w = plot_w / 4;
        int bar_w = ag_max(14, (col_w * 58) / 100);
        for (int i = 0; i < 4; ++i) {
            int bx = plot_x + i * col_w + (col_w - bar_w) / 2;
            int bh = ag_max(3, (plot_h * vals[i]) / 100);
            int by = plot_y + plot_h - bh;
            unsigned top_c = (i & 1) ? th->accent2 : th->accent;
            unsigned bot_c = ag_blend(th->surface2, top_c, 150);

            dc_grad_v(c, bx, by, bar_w, bh, top_c, bot_c);
            dc_rect(c, bx, by, bar_w, ag_max(2, VH(3)), th->title);
            dc_frame(c, bx, by, bar_w, bh, top_c);

            /* Value pill above bar */
            char vstr[8];
            ag_int_str(vstr, vals[i]);
            dc_scat(vstr, (int)sizeof(vstr), "%");
            int vw = ag_slen(vstr) * 6;
            dc_text_s(c, bx + (bar_w - vw) / 2, ag_max(plot_y - 10, by - 10),
                      col_w, vstr, th->title, 1);

            /* Category label under axis */
            int max_ch = (col_w - 4) / 6;
            if (max_ch < 3) max_ch = 3;
            char short_lbl[16];
            int copy_n = ag_min(max_ch, 15);
            ag_scpy(short_lbl, labels[i], copy_n + 1);
            int lw = ag_slen(short_lbl) * 6;
            dc_text_s(c, plot_x + i * col_w + ag_max(2, (col_w - lw) / 2),
                      plot_y + plot_h + 6, col_w - 2, short_lbl, th->body, 1);

            if (i < sl->bullet_count) {
                dc_record_hit(hits, EDIT_BULLET0 + i,
                              plot_x + i * col_w + 2, plot_y, col_w - 4, plot_h + 18);
            }
        }

        /* Right KPI Hero Card */
        int kx = VX(410), ky = VY(86), kw = VW(194), kh = VH(104);
        dc_card(c, kx, ky, kw, kh, th->surface2, th->accent, 238);
        dc_grad_h(c, kx + 1, ky + 1, kw - 2, ag_max(2, VH(4)), th->accent, th->accent2);
        dc_text_s(c, kx + 10, ky + ag_max(8, VH(12)), kw - 18, "COMPOSITE AVG", th->muted, 1);

        char avg_s[8];
        ag_int_str(avg_s, avg);
        dc_scat(avg_s, (int)sizeof(avg_s), "%");
        int k_scale = is_full ? 3 : 2;
        dc_text_s(c, kx + 10, ky + ag_max(20, VH(30)), kw - 18, avg_s, th->accent, k_scale);

        char peak_s[24];
        peak_s[0] = 0;
        dc_scat(peak_s, (int)sizeof(peak_s), "PEAK ");
        dc_scat_int(peak_s, (int)sizeof(peak_s), peak);
        dc_scat(peak_s, (int)sizeof(peak_s), "%  |  4 KPI");
        dc_text_s(c, kx + 10, ky + kh - ag_max(14, VH(20)), kw - 16, peak_s, th->subtitle, 1);

        /* Right Bottom Key Takeaways Card (bullets 4 & 5) */
        int iy = ky + kh + ag_max(6, VH(10));
        int ih = VY(326) - iy;
        dc_card(c, kx, iy, kw, ih, th->surface, th->border, 228);
        dc_text_s(c, kx + 10, iy + 7, kw - 18, "KEY INSIGHTS", th->accent2, 1);

        int ins_y = iy + ag_max(18, VH(24));
        int shown = 0;
        for (int i = 4; i < sl->bullet_count && i < DC_MAX_BULLETS; ++i) {
            int slot_ih = (iy + ih - ins_y - 4) / ag_max(1, sl->bullet_count - 4);
            dc_rect(c, kx + 10, ins_y + 3, 3, 3, th->accent2);
            dc_draw_wrapped(c, kx + 17, ins_y, kw - 24, (slot_ih >= 26) ? 3 : 2,
                            sl->bullets[i], th->body, 1, 0, 0);
            dc_record_hit(hits, EDIT_BULLET0 + i, kx + 4, ins_y - 2, kw - 8, slot_ih);
            ins_y += slot_ih;
            ++shown;
        }
        if (shown == 0) {
            dc_draw_wrapped(c, kx + 10, ins_y, kw - 20, 3,
                            "Edit Bullets 1-4 to update bars live, or add Bullet 5 for notes.",
                            th->muted, 1, 0, 0);
        }
        break;
    }
    }

    /* 4. Slide footer strip */
    int fy = sy + sh - ag_max(12, VH(18));
    dc_rect_a(c, sx + VW(36), fy - 3, sw - VW(72), 1, th->border, 120);
    dc_rect(c, sx + VW(36), fy + 1, 5, 5, th->accent);
    dc_text_s(c, sx + VW(36) + 9, fy, VW(240), "DECKCRAFT", th->muted, 1);

    char fnum[16];
    fnum[0] = 0;
    if (slide_idx + 1 < 10) dc_scat(fnum, (int)sizeof(fnum), "0");
    dc_scat_int(fnum, (int)sizeof(fnum), slide_idx + 1);
    dc_scat(fnum, (int)sizeof(fnum), " / ");
    if (total_slides < 10) dc_scat(fnum, (int)sizeof(fnum), "0");
    dc_scat_int(fnum, (int)sizeof(fnum), total_slides);
    int fnw = ag_slen(fnum) * 6;
    dc_text_s(c, sx + sw - VW(36) - fnw, fy, fnw + 4, fnum, th->muted, 1);

    /* 5. Active inline-edit highlight box on stage */
    if (hits && edit_field != EDIT_NONE) {
        dc_draw_edit_outline(c, hits, edit_field, th->accent);
    }
}

#undef VX
#undef VY
#undef VW
#undef VH

/* =========================================================================
 * Box-Filter Thumbnail Cache (Full 640x360 -> Crisp 96x54 Miniatures)
 * ========================================================================= */

static void dc_update_thumb(int idx) {
    if (idx < 0 || idx >= g_deck.count || !g_buf_a || !g_thumbs) return;

    /* Render full 640x360 slide into g_buf_a */
    unsigned *saved_fb = ag_fb;
    ag_fb = g_buf_a;
    dc_render_slide(&g_deck.slides[idx], &g_themes[g_deck.theme],
                    idx, g_deck.count, 0, 0, AG_W, AG_H,
                    (DcHitMap *)0, EDIT_NONE);
    ag_fb = saved_fb;

    /* Area-average (box filter) 640x360 -> 96x54 */
    unsigned *dst = g_thumbs + (unsigned)idx * (DC_THUMB_W * DC_THUMB_H);
    for (int ty = 0; ty < DC_THUMB_H; ++ty) {
        int sy0 = (ty * AG_H) / DC_THUMB_H;
        int sy1 = ((ty + 1) * AG_H) / DC_THUMB_H;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int tx = 0; tx < DC_THUMB_W; ++tx) {
            int sx0 = (tx * AG_W) / DC_THUMB_W;
            int sx1 = ((tx + 1) * AG_W) / DC_THUMB_W;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            unsigned sr = 0, sg = 0, sb = 0, cnt = 0;
            for (int y = sy0; y < sy1; ++y) {
                const unsigned *row = g_buf_a + y * AG_W;
                for (int x = sx0; x < sx1; ++x) {
                    unsigned p = row[x];
                    sr += (p >> 16) & 255u;
                    sg += (p >> 8) & 255u;
                    sb += p & 255u;
                    ++cnt;
                }
            }
            if (cnt == 0) cnt = 1;
            dst[ty * DC_THUMB_W + tx] =
                ((sr / cnt) << 16) | ((sg / cnt) << 8) | (sb / cnt);
        }
    }
    g_thumb_dirty[idx] = 0;
}

static void dc_blit_thumb(int idx, int dx, int dy) {
    if (!g_thumbs || idx < 0 || idx >= g_deck.count) return;
    if (g_thumb_dirty[idx]) dc_update_thumb(idx);
    const unsigned *src = g_thumbs + (unsigned)idx * (DC_THUMB_W * DC_THUMB_H);
    for (int y = 0; y < DC_THUMB_H; ++y) {
        int py = dy + y;
        if ((unsigned)py >= (unsigned)AG_H) continue;
        unsigned *dst = ag_fb + py * AG_W;
        const unsigned *srow = src + y * DC_THUMB_W;
        for (int x = 0; x < DC_THUMB_W; ++x) {
            int px = dx + x;
            if ((unsigned)px < (unsigned)AG_W) dst[px] = srow[x];
        }
    }
}

/* =========================================================================
 * Starter 5-Slide "VibeOS & ArtCraft Showcase" Deck & Slide Operations
 * ========================================================================= */

static void dc_init_slide(DcSlide *sl, int layout, int motif,
                          const char *title, const char *subtitle,
                          int m0, int m1, int m2, int m3) {
    vu_memset(sl, 0, sizeof(*sl));
    sl->layout = layout % LAYOUT_COUNT;
    sl->motif  = motif % MOTIF_COUNT;
    ag_scpy(sl->title, title, DC_TITLE_MAX);
    ag_scpy(sl->subtitle, subtitle, DC_SUB_MAX);
    sl->metrics[0] = m0;
    sl->metrics[1] = m1;
    sl->metrics[2] = m2;
    sl->metrics[3] = m3;
}

static void dc_add_bullet_text(DcSlide *sl, const char *text) {
    if (sl->bullet_count >= DC_MAX_BULLETS) return;
    ag_scpy(sl->bullets[sl->bullet_count], text, DC_BULLET_MAX);
    sl->bullet_count++;
}

static void dc_load_starter(DcDeck *dk) {
    vu_memset(dk, 0, sizeof(*dk));
    dk->theme = THEME_MIDNIGHT;
    dk->count = 5;

    /* Slide 1: Title Hero */
    dc_init_slide(&dk->slides[0], LAYOUT_HERO, MOTIF_ORBIT,
                  "VibeOS & ArtCraft",
                  "Native 64-Bit Creative Suite on Bare Metal",
                  96, 92, 88, 94);
    dc_add_bullet_text(&dk->slides[0], "x86-64 Ring-3 ELF64");
    dc_add_bullet_text(&dk->slides[0], "640x360 Studio Canvas");
    dc_add_bullet_text(&dk->slides[0], "Zero Libc Freestanding");

    /* Slide 2: Title + Bullets */
    dc_init_slide(&dk->slides[1], LAYOUT_BULLETS, MOTIF_GRID,
                  "Micro-Kernel Architecture",
                  "Isolated 64-Bit Userland with Clean Syscall ABI",
                  90, 86, 92, 95);
    dc_add_bullet_text(&dk->slides[1], "i386 desktop shell hosts 64-bit Ring-3 ELF binaries");
    dc_add_bullet_text(&dk->slides[1], "Dual-slot paged memory arenas protect kernel & apps");
    dc_add_bullet_text(&dk->slides[1], "Direct 32-bit RGB canvas blit at 640x360 resolution");
    dc_add_bullet_text(&dk->slides[1], "Unified VibeFS & AppFS streaming file I/O syscalls");
    dc_add_bullet_text(&dk->slides[1], "Preemptive scheduler with responsive input queues");

    /* Slide 3: Two-Column */
    dc_init_slide(&dk->slides[2], LAYOUT_TWO_COL, MOTIF_PRISM,
                  "ArtCraft Studio Workflow",
                  "Design, Present, and Export Without Leaving VibeOS",
                  88, 91, 84, 93);
    dc_add_bullet_text(&dk->slides[2], "4 Layouts: Hero, Bullets, Two-Column, Metric Chart");
    dc_add_bullet_text(&dk->slides[2], "4 Curated Themes: Instant studio palette switching");
    dc_add_bullet_text(&dk->slides[2], "Inline Editing: Click any title or bullet to type");
    dc_add_bullet_text(&dk->slides[2], "Live Presenter: Full-screen transitions & counter");
    dc_add_bullet_text(&dk->slides[2], "Native .deck Files: Save & reload under /home/user");
    dc_add_bullet_text(&dk->slides[2], "24-Bit BMP Export: Capture any slide as an image");

    /* Slide 4: Metric Chart Card */
    dc_init_slide(&dk->slides[3], LAYOUT_METRIC, MOTIF_WAVE,
                  "Platform Benchmarks",
                  "Real-Time Native Performance & Efficiency Scores",
                  94, 98, 91, 89);
    dc_add_bullet_text(&dk->slides[3], "Blit Speed: 94%");
    dc_add_bullet_text(&dk->slides[3], "Mem Efficiency: 98%");
    dc_add_bullet_text(&dk->slides[3], "Boot-to-App: 91%");
    dc_add_bullet_text(&dk->slides[3], "ELF Compact: 89%");
    dc_add_bullet_text(&dk->slides[3], "Freestanding C99 binaries with zero host runtime");
    dc_add_bullet_text(&dk->slides[3], "Edit Bullets 1-4 to update chart values live");

    /* Slide 5: Title Hero Closing */
    dc_init_slide(&dk->slides[4], LAYOUT_HERO, MOTIF_BURST,
                  "Build With VibeOS",
                  "Press P to Present, T for Themes, or Click to Edit",
                  100, 95, 90, 88);
    dc_add_bullet_text(&dk->slides[4], "DeckCraft Studio v1.0");
    dc_add_bullet_text(&dk->slides[4], "Up to 12 Custom Slides");
    dc_add_bullet_text(&dk->slides[4], "Save .deck & Export BMP");
}

static void dc_action_add_slide(void) {
    if (g_deck.count >= DC_MAX_SLIDES) {
        dc_set_status("Limit reached: maximum 12 slides per deck");
        return;
    }
    int ins = g_cur_slide + 1;
    for (int i = g_deck.count; i > ins; --i) {
        vu_memcpy(&g_deck.slides[i], &g_deck.slides[i - 1], sizeof(DcSlide));
    }
    g_deck.count++;
    int next_layout = (g_deck.slides[g_cur_slide].layout + 1) % LAYOUT_COUNT;
    int next_motif  = (g_deck.slides[g_cur_slide].motif + 1) % MOTIF_COUNT;

    char title[DC_TITLE_MAX];
    title[0] = 0;
    dc_scat(title, DC_TITLE_MAX, "New Slide ");
    dc_scat_int(title, DC_TITLE_MAX, ins + 1);

    dc_init_slide(&g_deck.slides[ins], next_layout, next_motif,
                  title, "Click any title or bullet on stage to edit inline",
                  84, 72, 91, 66);
    if (next_layout == LAYOUT_METRIC) {
        dc_add_bullet_text(&g_deck.slides[ins], "Adoption: 84%");
        dc_add_bullet_text(&g_deck.slides[ins], "Velocity: 72%");
        dc_add_bullet_text(&g_deck.slides[ins], "Quality: 91%");
        dc_add_bullet_text(&g_deck.slides[ins], "Coverage: 66%");
        dc_add_bullet_text(&g_deck.slides[ins], "Click any bar to adjust its metric value");
    } else {
        dc_add_bullet_text(&g_deck.slides[ins], "Key point one - click to customize");
        dc_add_bullet_text(&g_deck.slides[ins], "Switch themes and layouts anytime");
        dc_add_bullet_text(&g_deck.slides[ins], "Present full-screen with P or Present button");
    }
    g_cur_slide = ins;
    g_edit_field = EDIT_NONE;
    dc_mark_all_thumbs_dirty();
    dc_keep_thumb_visible();
    dc_set_status("Added new slide");
}

static void dc_action_del_slide(void) {
    if (g_deck.count <= 1) {
        dc_set_status("Cannot delete the only slide in deck");
        return;
    }
    for (int i = g_cur_slide; i < g_deck.count - 1; ++i) {
        vu_memcpy(&g_deck.slides[i], &g_deck.slides[i + 1], sizeof(DcSlide));
    }
    g_deck.count--;
    if (g_cur_slide >= g_deck.count) g_cur_slide = g_deck.count - 1;
    g_edit_field = EDIT_NONE;
    dc_mark_all_thumbs_dirty();
    dc_keep_thumb_visible();
    dc_set_status("Deleted slide");
}

static void dc_action_move_slide(int dir) {
    int target = g_cur_slide + dir;
    if (target < 0 || target >= g_deck.count) return;
    DcSlide tmp;
    vu_memcpy(&tmp, &g_deck.slides[g_cur_slide], sizeof(DcSlide));
    vu_memcpy(&g_deck.slides[g_cur_slide], &g_deck.slides[target], sizeof(DcSlide));
    vu_memcpy(&g_deck.slides[target], &tmp, sizeof(DcSlide));
    g_cur_slide = target;
    g_edit_field = EDIT_NONE;
    dc_mark_all_thumbs_dirty();
    dc_keep_thumb_visible();
    dc_set_status(dir < 0 ? "Moved slide earlier" : "Moved slide later");
}

static void dc_action_add_bullet(void) {
    DcSlide *sl = &g_deck.slides[g_cur_slide];
    if (sl->bullet_count >= DC_MAX_BULLETS) {
        dc_set_status("Maximum 6 bullets per slide");
        return;
    }
    int idx = sl->bullet_count;
    char def[DC_BULLET_MAX];
    def[0] = 0;
    if (sl->layout == LAYOUT_METRIC && idx < 4) {
        dc_scat(def, DC_BULLET_MAX, "Metric ");
        dc_scat_int(def, DC_BULLET_MAX, idx + 1);
        dc_scat(def, DC_BULLET_MAX, ": 80%");
    } else {
        dc_scat(def, DC_BULLET_MAX, "Point ");
        dc_scat_int(def, DC_BULLET_MAX, idx + 1);
    }
    dc_add_bullet_text(sl, def);
    g_edit_field = EDIT_BULLET0 + idx;
    g_thumb_dirty[g_cur_slide] = 1;
    dc_set_status("Added bullet (typing inline)");
}

static void dc_action_del_bullet(void) {
    DcSlide *sl = &g_deck.slides[g_cur_slide];
    if (sl->bullet_count <= 0) {
        dc_set_status("No bullets to remove");
        return;
    }
    int rm = sl->bullet_count - 1;
    if (g_edit_field >= EDIT_BULLET0 &&
        g_edit_field < EDIT_BULLET0 + sl->bullet_count) {
        rm = g_edit_field - EDIT_BULLET0;
    }
    for (int i = rm; i < sl->bullet_count - 1; ++i) {
        ag_scpy(sl->bullets[i], sl->bullets[i + 1], DC_BULLET_MAX);
    }
    sl->bullet_count--;
    sl->bullets[sl->bullet_count][0] = 0;
    if (g_edit_field >= EDIT_BULLET0 + sl->bullet_count)
        g_edit_field = EDIT_NONE;
    g_thumb_dirty[g_cur_slide] = 1;
    dc_set_status("Removed bullet");
}

/* =========================================================================
 * .deck Serialization, Deserialization, Save/Load & BMP Export
 * ========================================================================= */

static int dc_buf_append(unsigned char *buf, int cap, int pos, const char *s) {
    while (*s && pos < cap - 1) {
        unsigned char c = (unsigned char)*s++;
        if (c == '\n' || c == '\r') c = ' ';
        if (c < 32 || c > 126) continue;
        buf[pos++] = c;
    }
    return pos;
}

static int dc_buf_append_nl(unsigned char *buf, int cap, int pos) {
    if (pos < cap - 1) buf[pos++] = '\n';
    return pos;
}

static int dc_buf_append_int(unsigned char *buf, int cap, int pos, long v) {
    char num[24];
    ag_int_str(num, v);
    return dc_buf_append(buf, cap, pos, num);
}

static int dc_serialize(const DcDeck *dk, unsigned char *buf, int cap) {
    int p = 0;
    p = dc_buf_append(buf, cap, p, "DECKCRAFT 1");
    p = dc_buf_append_nl(buf, cap, p);
    p = dc_buf_append(buf, cap, p, "THEME ");
    p = dc_buf_append_int(buf, cap, p, dk->theme);
    p = dc_buf_append_nl(buf, cap, p);
    p = dc_buf_append(buf, cap, p, "COUNT ");
    p = dc_buf_append_int(buf, cap, p, dk->count);
    p = dc_buf_append_nl(buf, cap, p);

    for (int i = 0; i < dk->count && i < DC_MAX_SLIDES; ++i) {
        const DcSlide *sl = &dk->slides[i];
        p = dc_buf_append(buf, cap, p, "SLIDE");
        p = dc_buf_append_nl(buf, cap, p);
        p = dc_buf_append(buf, cap, p, "LAYOUT ");
        p = dc_buf_append_int(buf, cap, p, sl->layout);
        p = dc_buf_append_nl(buf, cap, p);
        p = dc_buf_append(buf, cap, p, "MOTIF ");
        p = dc_buf_append_int(buf, cap, p, sl->motif);
        p = dc_buf_append_nl(buf, cap, p);
        p = dc_buf_append(buf, cap, p, "METRICS ");
        for (int m = 0; m < 4; ++m) {
            if (m > 0) p = dc_buf_append(buf, cap, p, " ");
            p = dc_buf_append_int(buf, cap, p, sl->metrics[m]);
        }
        p = dc_buf_append_nl(buf, cap, p);
        p = dc_buf_append(buf, cap, p, "TITLE ");
        p = dc_buf_append(buf, cap, p, sl->title);
        p = dc_buf_append_nl(buf, cap, p);
        p = dc_buf_append(buf, cap, p, "SUBTITLE ");
        p = dc_buf_append(buf, cap, p, sl->subtitle);
        p = dc_buf_append_nl(buf, cap, p);
        for (int b = 0; b < sl->bullet_count && b < DC_MAX_BULLETS; ++b) {
            p = dc_buf_append(buf, cap, p, "BULLET ");
            p = dc_buf_append(buf, cap, p, sl->bullets[b]);
            p = dc_buf_append_nl(buf, cap, p);
        }
        p = dc_buf_append(buf, cap, p, "END");
        p = dc_buf_append_nl(buf, cap, p);
    }
    buf[p] = 0;
    return p;
}

static int dc_starts_with(const char *line, const char *prefix) {
    while (*prefix) {
        if (*line != *prefix) return 0;
        ++line; ++prefix;
    }
    return 1;
}

static int dc_deserialize(const unsigned char *buf, int len, DcDeck *out) {
    vu_memset(out, 0, sizeof(*out));
    int pos = 0;
    int got_header = 0;
    int in_slide = 0;
    DcSlide cur;
    vu_memset(&cur, 0, sizeof(cur));

    char line[160];
    while (pos < len) {
        int ln = 0;
        while (pos < len && buf[pos] != '\n') {
            unsigned char c = buf[pos++];
            if (c != '\r' && ln < (int)sizeof(line) - 1) line[ln++] = (char)c;
        }
        if (pos < len && buf[pos] == '\n') ++pos;
        line[ln] = 0;
        if (ln == 0) continue;

        if (!got_header) {
            if (!ag_streq(line, "DECKCRAFT 1")) return -VIBE_EINVAL;
            got_header = 1;
            continue;
        }
        if (dc_starts_with(line, "THEME ")) {
            int t = 0;
            if (dc_parse_int_prefix(line + 6, &t, (const char **)0))
                out->theme = ag_clamp(t, 0, THEME_COUNT - 1);
        } else if (dc_starts_with(line, "COUNT ")) {
            /* Informational; actual count comes from SLIDE..END blocks */
        } else if (ag_streq(line, "SLIDE")) {
            vu_memset(&cur, 0, sizeof(cur));
            cur.metrics[0] = 80; cur.metrics[1] = 75;
            cur.metrics[2] = 85; cur.metrics[3] = 70;
            in_slide = 1;
        } else if (in_slide && dc_starts_with(line, "LAYOUT ")) {
            int v = 0;
            if (dc_parse_int_prefix(line + 7, &v, (const char **)0))
                cur.layout = ag_clamp(v, 0, LAYOUT_COUNT - 1);
        } else if (in_slide && dc_starts_with(line, "MOTIF ")) {
            int v = 0;
            if (dc_parse_int_prefix(line + 6, &v, (const char **)0))
                cur.motif = ag_clamp(v, 0, MOTIF_COUNT - 1);
        } else if (in_slide && dc_starts_with(line, "METRICS ")) {
            const char *p = line + 8;
            for (int m = 0; m < 4; ++m) {
                int v = 75;
                if (dc_parse_int_prefix(p, &v, &p))
                    cur.metrics[m] = ag_clamp(v, 0, 100);
            }
        } else if (in_slide && dc_starts_with(line, "TITLE ")) {
            ag_scpy(cur.title, line + 6, DC_TITLE_MAX);
        } else if (in_slide && dc_starts_with(line, "SUBTITLE ")) {
            ag_scpy(cur.subtitle, line + 9, DC_SUB_MAX);
        } else if (in_slide && dc_starts_with(line, "BULLET ")) {
            dc_add_bullet_text(&cur, line + 7);
        } else if (in_slide && ag_streq(line, "END")) {
            if (out->count < DC_MAX_SLIDES) {
                vu_memcpy(&out->slides[out->count], &cur, sizeof(DcSlide));
                out->count++;
            }
            in_slide = 0;
        }
    }
    if (!got_header || out->count <= 0) return -VIBE_EINVAL;
    return out->count;
}

static long dc_load_file(const char *path, DcDeck *out) {
    long n = vibe_read_file(path, g_io_buf, DC_IO_BUF_SIZE - 1u);
    if (n < 0) return n;
    g_io_buf[n] = 0;
    return (long)dc_deserialize(g_io_buf, (int)n, out);
}

/* VibeFS vibe_save_file refuses overwriting existing files (-VIBE_EEXIST).
 * Try primary path first, then fall back to numbered revisions (-2..-99). */
static void dc_make_rev_path(char *out, int cap, const char *base,
                             const char *ext, int rev) {
    out[0] = 0;
    dc_scat(out, cap, base);
    if (rev > 1) {
        dc_scat(out, cap, "-");
        dc_scat_int(out, cap, rev);
    }
    dc_scat(out, cap, ext);
}

static void dc_action_save_deck(void) {
    int len = dc_serialize(&g_deck, g_io_buf, DC_IO_BUF_SIZE);
    if (len <= 0) {
        dc_set_status("Save failed: serialization error");
        return;
    }
    char path[DC_PATH_MAX];
    long rc = -VIBE_EEXIST;
    for (int rev = 1; rev <= 99; ++rev) {
        dc_make_rev_path(path, DC_PATH_MAX, "/home/user/presentation", ".deck", rev);
        rc = vibe_save_file(path, g_io_buf, (unsigned)len);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }
    if (rc >= 0) {
        ag_scpy(g_last_deck_path, path, DC_PATH_MAX);
        dc_set_status2("Saved ", path);
    } else {
        g_status[0] = 0;
        dc_scat(g_status, (int)sizeof(g_status), "Save failed (err ");
        dc_scat_int(g_status, (int)sizeof(g_status), -rc);
        dc_scat(g_status, (int)sizeof(g_status), ")");
    }
}

static void dc_action_load_deck(void) {
    const char *path = g_last_deck_path[0] ? g_last_deck_path
                                           : "/home/user/presentation.deck";
    long rc = dc_load_file(path, &g_tmp_deck);
    if (rc < 0 && g_last_deck_path[0]) {
        path = "/home/user/presentation.deck";
        rc = dc_load_file(path, &g_tmp_deck);
    }
    if (rc > 0) {
        vu_memcpy(&g_deck, &g_tmp_deck, sizeof(DcDeck));
        g_cur_slide = 0;
        g_thumb_scroll = 0;
        g_edit_field = EDIT_NONE;
        dc_mark_all_thumbs_dirty();
        dc_set_status2("Loaded ", path);
    } else {
        dc_set_status2("Load failed: ", path);
    }
}

static void dc_action_export_bmp(void) {
    if (!g_buf_a) {
        dc_set_status("BMP export unavailable");
        return;
    }
    /* Render clean full-frame slide (zero Studio chrome) into g_buf_a */
    unsigned *saved_fb = ag_fb;
    ag_fb = g_buf_a;
    dc_render_slide(&g_deck.slides[g_cur_slide], &g_themes[g_deck.theme],
                    g_cur_slide, g_deck.count, 0, 0, AG_W, AG_H,
                    (DcHitMap *)0, EDIT_NONE);

    char path[DC_PATH_MAX];
    long rc = -VIBE_EEXIST;
    for (int rev = 1; rev <= 99; ++rev) {
        dc_make_rev_path(path, DC_PATH_MAX, "/home/user/slide", ".bmp", rev);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }
    ag_fb = saved_fb;

    if (rc >= 0) {
        dc_set_status2("Exported ", path);
    } else {
        g_status[0] = 0;
        dc_scat(g_status, (int)sizeof(g_status), "BMP export failed (err ");
        dc_scat_int(g_status, (int)sizeof(g_status), -rc);
        dc_scat(g_status, (int)sizeof(g_status), ")");
    }
}

/* =========================================================================
 * Inline Edit Helpers
 * ========================================================================= */

static char *dc_edit_buffer(int field, int *cap_out) {
    DcSlide *sl = &g_deck.slides[g_cur_slide];
    if (field == EDIT_TITLE) {
        if (cap_out) *cap_out = DC_TITLE_MAX;
        return sl->title;
    }
    if (field == EDIT_SUBTITLE) {
        if (cap_out) *cap_out = DC_SUB_MAX;
        return sl->subtitle;
    }
    if (field >= EDIT_BULLET0 && field < EDIT_BULLET0 + sl->bullet_count) {
        if (cap_out) *cap_out = DC_BULLET_MAX;
        return sl->bullets[field - EDIT_BULLET0];
    }
    return (char *)0;
}

static void dc_edit_field_label(int field, char *out, int cap) {
    if (field == EDIT_TITLE) ag_scpy(out, "TITLE", cap);
    else if (field == EDIT_SUBTITLE) ag_scpy(out, "SUBTITLE", cap);
    else if (field >= EDIT_BULLET0 && field < EDIT_FIELD_COUNT) {
        out[0] = 0;
        dc_scat(out, cap, "BULLET ");
        dc_scat_int(out, cap, (field - EDIT_BULLET0) + 1);
    } else {
        ag_scpy(out, "NONE", cap);
    }
}

static void dc_edit_next_field(void) {
    DcSlide *sl = &g_deck.slides[g_cur_slide];
    int max_f = 2 + sl->bullet_count;
    if (g_edit_field == EDIT_NONE) g_edit_field = EDIT_TITLE;
    else g_edit_field = (g_edit_field + 1) % max_f;
}

/* =========================================================================
 * Present Mode & Smooth Wipe / Fade Transition Engine
 * ========================================================================= */

static void dc_render_slide_into(unsigned *dst_buf, int idx) {
    unsigned *saved = ag_fb;
    ag_fb = dst_buf;
    dc_render_slide(&g_deck.slides[idx], &g_themes[g_deck.theme],
                    idx, g_deck.count, 0, 0, AG_W, AG_H,
                    (DcHitMap *)0, EDIT_NONE);
    ag_fb = saved;
}

static void dc_enter_present(void) {
    g_edit_field = EDIT_NONE;
    g_present_mode = 1;
    g_trans_active = 0;
    if (g_buf_b) dc_render_slide_into(g_buf_b, g_cur_slide);
}

static void dc_exit_present(void) {
    g_present_mode = 0;
    g_trans_active = 0;
    dc_keep_thumb_visible();
    dc_set_status("Returned to Studio Mode");
}

static void dc_present_step(int delta) {
    if (g_deck.count <= 1) return;
    int prev = g_cur_slide;
    int next = (g_cur_slide + delta) % g_deck.count;
    if (next < 0) next += g_deck.count;
    g_cur_slide = next;

    if (g_buf_a && g_buf_b) {
        dc_render_slide_into(g_buf_a, prev);
        dc_render_slide_into(g_buf_b, next);
        g_trans_active = 1;
        g_trans_start_ms = (unsigned)vibe_clock_ms();
        /* Alternate smooth feathered wipe and silky cross-fade */
        if (g_present_trans_toggle) {
            g_trans_style = TRANS_FADE;
        } else {
            g_trans_style = (delta >= 0) ? TRANS_WIPE_FWD : TRANS_WIPE_REV;
        }
        g_present_trans_toggle ^= 1;
    }
}

static void dc_present_composite(int progress255) {
    const DcTheme *th = &g_themes[g_deck.theme];
    /* Smoothstep ease: t' = t*t*(3 - 2*t) in 0..255 */
    int t = ag_clamp(progress255, 0, 255);
    int ease = (t * t * (765 - 2 * t)) / (255 * 255);
    ease = ag_clamp(ease, 0, 255);

    if (g_trans_style == TRANS_FADE) {
        for (int i = 0; i < AG_W * AG_H; ++i) {
            ag_fb[i] = ag_blend(g_buf_a[i], g_buf_b[i], ease);
        }
    } else {
        /* Smooth feathered horizontal wipe with glowing accent sheen */
        int feather = 96;
        int span = AG_W + feather;
        int edge = (ease * span) / 255;
        int rev = (g_trans_style == TRANS_WIPE_REV);

        for (int y = 0; y < AG_H; ++y) {
            unsigned *dst = ag_fb + y * AG_W;
            const unsigned *sa = g_buf_a + y * AG_W;
            const unsigned *sb = g_buf_b + y * AG_W;
            for (int x = 0; x < AG_W; ++x) {
                int pos = rev ? (AG_W - 1 - x) : x;
                int d = edge - pos;
                if (d >= feather) {
                    dst[x] = sb[x];
                } else if (d <= 0) {
                    dst[x] = sa[x];
                } else {
                    int a = (d * 255) / feather;
                    unsigned px = ag_blend(sa[x], sb[x], a);
                    if (d >= feather / 2 - 2 && d <= feather / 2 + 2) {
                        px = ag_blend(px, th->accent, 110);
                    }
                    dst[x] = px;
                }
            }
        }
    }
}

/* Returns 1 if click triggered a state mutation needing immediate redraw */
static int dc_draw_present(int clicked, int mx, int my) {
    const DcTheme *th = &g_themes[g_deck.theme];
    int mutated = 0;

    if (g_trans_active && g_buf_a && g_buf_b) {
        unsigned now = (unsigned)vibe_clock_ms();
        unsigned elapsed = now - g_trans_start_ms;
        if (elapsed >= (unsigned)DC_TRANS_MS) {
            g_trans_active = 0;
            vu_memcpy(ag_fb, g_buf_b, AG_W * AG_H * 4u);
        } else {
            int p255 = (int)((elapsed * 255u) / (unsigned)DC_TRANS_MS);
            dc_present_composite(p255);
        }
    } else {
        dc_render_slide(&g_deck.slides[g_cur_slide], th,
                        g_cur_slide, g_deck.count, 0, 0, AG_W, AG_H,
                        (DcHitMap *)0, EDIT_NONE);
    }

    /* Bottom thin presentation progress bar */
    int prog_w = ((g_cur_slide + 1) * AG_W) / ag_max(1, g_deck.count);
    ag_rect_a(0, AG_H - 3, AG_W, 3, 0x050810u, 150);
    ag_grad_h(0, AG_H - 3, prog_w, 3, th->accent, th->accent2);

    /* Floating glass Slide Counter Pill at bottom-right */
    int px = 488, py = 330, pw = 142, ph = 22;
    DcClip full_c = {0, 0, AG_W, AG_H};
    dc_card(&full_c, px, py, pw, ph, 0x0b101cu, th->accent, 205);

    /* Prev '<' zone */
    int prev_x = px + 4, prev_w = 18;
    ag_text(prev_x + 5, py + 7, "<", 0xdbeafeu);

    /* Slide counter text "1 / 5" */
    char cnt[20];
    cnt[0] = 0;
    dc_scat_int(cnt, (int)sizeof(cnt), g_cur_slide + 1);
    dc_scat(cnt, (int)sizeof(cnt), " / ");
    dc_scat_int(cnt, (int)sizeof(cnt), g_deck.count);
    int cw = ag_slen(cnt) * 6;
    ag_text(px + 22 + (62 - cw) / 2, py + 7, cnt, 0xffffffu);

    /* Next '>' zone */
    ag_text(px + 89, py + 7, ">", 0xdbeafeu);

    /* Divider + Exit 'P' pill */
    ag_rect(px + 104, py + 4, 1, ph - 8, 0x3b4d6eu);
    int ex_x = px + 108, ex_w = 30;
    ag_text(ex_x + 3, py + 7, "EXIT", th->accent);

    /* Subtle helper hint at bottom-left */
    dc_card(&full_c, 10, 332, 230, 18, 0x0b101cu, 0x2a3954u, 165);
    ag_text(17, 337, "Space/Click:Next  Bksp:Prev  P:Edit", 0xb6c7e0u);

    /* Present Mode click handling */
    if (clicked) {
        if (ag_hit(mx, my, ex_x - 2, py, ex_w + 4, ph)) {
            dc_exit_present();
            mutated = 1;
        } else if (ag_hit(mx, my, prev_x - 2, py, prev_w + 4, ph)) {
            dc_present_step(-1);
            mutated = 1;
        } else {
            /* Click anywhere else (including '>' or slide stage) advances */
            dc_present_step(1);
            mutated = 1;
        }
    }
    return mutated;
}

/* =========================================================================
 * Studio Mode UI Renderer & Immediate-Mode Dispatch
 * ========================================================================= */

/* Returns 1 if a click changed state and an immediate redraw is warranted */
static int dc_draw_studio(int clicked, int mx, int my) {
    int mutated = 0;
    const DcTheme *th = &g_themes[g_deck.theme];
    DcSlide *sl = &g_deck.slides[g_cur_slide];

    ag_clear(AG_BG);

    /* 1. Top Studio Header Bar (y = 0..23) */
    char top_badge[48];
    top_badge[0] = 0;
    dc_scat(top_badge, (int)sizeof(top_badge), "Slide ");
    dc_scat_int(top_badge, (int)sizeof(top_badge), g_cur_slide + 1);
    dc_scat(top_badge, (int)sizeof(top_badge), "/");
    dc_scat_int(top_badge, (int)sizeof(top_badge), g_deck.count);
    dc_scat(top_badge, (int)sizeof(top_badge), " | ");
    dc_scat(top_badge, (int)sizeof(top_badge), th->short_name);
    ag_topbar("DECKCRAFT", "Presentation Studio", top_badge);

    /* 2. Top Studio Toolbar (y = 24..49) */
    ag_rect(0, 24, AG_W, 26, AG_PANEL);
    ag_rect(0, 49, AG_W, 1, AG_BORDER);

    int ty = 27, bh = 20;
    if (ag_button(6, ty, 22, bh, "<", 0, AG_ACCENT, clicked, mx, my)) {
        g_cur_slide = (g_cur_slide + g_deck.count - 1) % g_deck.count;
        g_edit_field = EDIT_NONE;
        dc_keep_thumb_visible();
        mutated = 1;
    }
    if (ag_button(31, ty, 22, bh, ">", 0, AG_ACCENT, clicked, mx, my)) {
        g_cur_slide = (g_cur_slide + 1) % g_deck.count;
        g_edit_field = EDIT_NONE;
        dc_keep_thumb_visible();
        mutated = 1;
    }
    if (ag_button(57, ty, 46, bh, "+Slide", 0, AG_OK, clicked, mx, my)) {
        dc_action_add_slide();
        mutated = 1;
    }
    if (ag_button(106, ty, 38, bh, "-Del", 0, AG_DANGER, clicked, mx, my)) {
        dc_action_del_slide();
        mutated = 1;
    }
    if (ag_button(148, ty, 48, bh, "Theme", 0, th->accent, clicked, mx, my)) {
        g_deck.theme = (g_deck.theme + 1) % THEME_COUNT;
        dc_mark_all_thumbs_dirty();
        dc_set_status2("Theme: ", g_themes[g_deck.theme].name);
        mutated = 1;
    }
    if (ag_button(199, ty, 50, bh, "Layout", 0, AG_ACCENT2, clicked, mx, my)) {
        sl->layout = (sl->layout + 1) % LAYOUT_COUNT;
        g_thumb_dirty[g_cur_slide] = 1;
        dc_set_status2("Layout: ", g_layout_names[sl->layout]);
        mutated = 1;
    }
    if (ag_button(252, ty, 44, bh, "Motif", 0, AG_ACCENT, clicked, mx, my)) {
        sl->motif = (sl->motif + 1) % MOTIF_COUNT;
        g_thumb_dirty[g_cur_slide] = 1;
        dc_set_status2("Motif: ", g_motif_names[sl->motif]);
        mutated = 1;
    }
    if (ag_button(300, ty, 42, bh, "Edit", g_edit_field != EDIT_NONE,
                  AG_WARN, clicked, mx, my)) {
        if (g_edit_field == EDIT_NONE) {
            g_edit_field = EDIT_TITLE;
            dc_set_status("Editing Title (Enter:Done, Tab:Next field)");
        } else {
            g_edit_field = EDIT_NONE;
            dc_set_status("Finished editing");
        }
        mutated = 1;
    }
    if (ag_button(346, ty, 40, bh, "Save", 0, AG_OK, clicked, mx, my)) {
        dc_action_save_deck();
        mutated = 1;
    }
    if (ag_button(389, ty, 40, bh, "Load", 0, AG_ACCENT, clicked, mx, my)) {
        dc_action_load_deck();
        mutated = 1;
    }
    if (ag_button(432, ty, 36, bh, "BMP", 0, AG_ACCENT2, clicked, mx, my)) {
        dc_action_export_bmp();
        mutated = 1;
    }
    if (ag_button(472, ty, 36, bh, "+Bul", 0, AG_OK, clicked, mx, my)) {
        dc_action_add_bullet();
        mutated = 1;
    }
    if (ag_button(511, ty, 36, bh, "-Bul", 0, AG_DANGER, clicked, mx, my)) {
        dc_action_del_bullet();
        mutated = 1;
    }
    if (ag_button(552, ty, 82, bh, "> PRESENT", 1, AG_ACCENT, clicked, mx, my)) {
        dc_enter_present();
        return 1;
    }

    /* Refresh pointer in case load/add/del changed active slide */
    sl = &g_deck.slides[g_cur_slide];
    th = &g_themes[g_deck.theme];

    /* 3. Left Slide Thumbnail Strip (x = 0..121, y = 50..341) */
    ag_rect(0, 50, 122, 292, AG_PANEL);
    ag_rect(121, 50, 1, 292, AG_BORDER);

    ag_text(8, 55, "SLIDES", AG_MUTED);
    char sc_txt[16];
    sc_txt[0] = 0;
    dc_scat_int(sc_txt, (int)sizeof(sc_txt), g_deck.count);
    dc_scat(sc_txt, (int)sizeof(sc_txt), "/12");
    ag_text(48, 55, sc_txt, AG_ACCENT);

    int max_scroll = ag_max(0, g_deck.count - DC_THUMBS_VIS);
    if (ag_button(80, 52, 18, 14, "^", g_thumb_scroll > 0, AG_ACCENT, clicked, mx, my)) {
        if (g_thumb_scroll > 0) { g_thumb_scroll--; mutated = 1; }
    }
    if (ag_button(100, 52, 18, 14, "v", g_thumb_scroll < max_scroll, AG_ACCENT, clicked, mx, my)) {
        if (g_thumb_scroll < max_scroll) { g_thumb_scroll++; mutated = 1; }
    }

    for (int slot = 0; slot < DC_THUMBS_VIS; ++slot) {
        int idx = g_thumb_scroll + slot;
        if (idx >= g_deck.count) break;
        int y0 = 70 + slot * 63;
        int active = (idx == g_cur_slide);

        /* Slide number badge on left */
        char idx_s[6];
        ag_int_str(idx_s, idx + 1);
        if (active) ag_rect(2, y0 + 10, 2, 34, AG_ACCENT);
        ag_text(idx + 1 >= 10 ? 5 : 8, y0 + 23, idx_s, active ? AG_ACCENT : AG_MUTED);

        /* Thumbnail preview */
        dc_blit_thumb(idx, 19, y0);
        if (active) {
            ag_frame(17, y0 - 2, DC_THUMB_W + 4, DC_THUMB_H + 4, AG_ACCENT);
            ag_frame(18, y0 - 1, DC_THUMB_W + 2, DC_THUMB_H + 2, 0xffffffu);
        } else {
            ag_frame(18, y0 - 1, DC_THUMB_W + 2, DC_THUMB_H + 2, AG_BORDER2);
        }

        if (clicked && ag_hit(mx, my, 4, y0 - 2, 114, DC_THUMB_H + 4)) {
            if (g_cur_slide != idx) {
                g_cur_slide = idx;
                g_edit_field = EDIT_NONE;
                mutated = 1;
            }
        }
    }

    /* Bottom slide reorder buttons in left strip */
    if (ag_button(8, 324, 50, 15, "Move Up", 0, AG_ACCENT, clicked, mx, my)) {
        dc_action_move_slide(-1);
        mutated = 1;
    }
    if (ag_button(63, 324, 52, 15, "Move Dn", 0, AG_ACCENT, clicked, mx, my)) {
        dc_action_move_slide(1);
        mutated = 1;
    }

    /* 4. Center 16:9 Stage Backdrop & Live Preview (448 x 252) */
    ag_rect(DC_STAGE_X + 4, DC_STAGE_Y + 4, DC_STAGE_W, DC_STAGE_H, 0x06090fu);
    dc_render_slide(sl, th, g_cur_slide, g_deck.count,
                    DC_STAGE_X, DC_STAGE_Y, DC_STAGE_W, DC_STAGE_H,
                    &g_stage_hits, g_edit_field);
    ag_frame(DC_STAGE_X - 1, DC_STAGE_Y - 1, DC_STAGE_W + 2, DC_STAGE_H + 2,
             (g_edit_field != EDIT_NONE) ? AG_WARN : AG_BORDER2);

    /* Click-to-edit directly on stage elements */
    if (clicked && ag_hit(mx, my, DC_STAGE_X, DC_STAGE_Y, DC_STAGE_W, DC_STAGE_H)) {
        int found = EDIT_NONE;
        for (int f = 0; f < EDIT_FIELD_COUNT; ++f) {
            if (g_stage_hits.box[f].valid &&
                ag_hit(mx, my, g_stage_hits.box[f].x - 2, g_stage_hits.box[f].y - 2,
                       g_stage_hits.box[f].w + 4, g_stage_hits.box[f].h + 4)) {
                found = f;
                break;
            }
        }
        g_edit_field = found;
        if (found != EDIT_NONE) {
            char flbl[20];
            dc_edit_field_label(found, flbl, (int)sizeof(flbl));
            dc_set_status2("Inline editing ", flbl);
        } else {
            dc_set_status("Stage deselected");
        }
        mutated = 1;
    }

    /* 5. Bottom Inline Editor / Quick-Field Strip (x = 130..632, y = 317..337) */
    int ey = 317, eh = 20;
    if (g_edit_field != EDIT_NONE) {
        char flbl[20];
        dc_edit_field_label(g_edit_field, flbl, (int)sizeof(flbl));
        ag_panel(130, ey, 60, eh, ag_blend(AG_PANEL2, AG_WARN, 85), AG_WARN);
        int lw = ag_slen(flbl) * 6;
        ag_text(130 + ag_max(3, (60 - lw) / 2), ey + 6, flbl, 0xffffffu);

        /* Live text input box with horizontal scroll + blinking cursor */
        int ix = 193, iw = 345;
        ag_panel(ix, ey, iw, eh, AG_WELL, AG_ACCENT);
        int cap = 0;
        char *buf = dc_edit_buffer(g_edit_field, &cap);
        if (buf) {
            int len = ag_slen(buf);
            int max_vis = (iw - 16) / 6;
            int start = (len > max_vis) ? (len - max_vis) : 0;
            ag_text_clip(ix + 6, ey + 6, iw - 12, buf + start, 0xffffffu);
            if (g_blink_on) {
                int cx = ix + 6 + (len - start) * 6;
                if (cx < ix + iw - 6) ag_rect(cx, ey + 4, 2, 12, AG_ACCENT);
            }
        }

        if (ag_button(542, ey, 42, eh, "Next", 0, AG_ACCENT, clicked, mx, my)) {
            dc_edit_next_field();
            mutated = 1;
        }
        if (ag_button(587, ey, 45, eh, "Done", 1, AG_OK, clicked, mx, my)) {
            g_edit_field = EDIT_NONE;
            dc_set_status("Saved inline edit");
            mutated = 1;
        }
    } else {
        /* Quick field edit buttons: Title, Sub, B1..B6 */
        if (ag_button(130, ey, 42, eh, "Title", 0, AG_ACCENT, clicked, mx, my)) {
            g_edit_field = EDIT_TITLE;
            dc_set_status("Editing Title (type text, Enter:Done, Tab:Next)");
            mutated = 1;
        }
        if (ag_button(175, ey, 34, eh, "Sub", 0, AG_ACCENT, clicked, mx, my)) {
            g_edit_field = EDIT_SUBTITLE;
            dc_set_status("Editing Subtitle (type text, Enter:Done, Tab:Next)");
            mutated = 1;
        }
        for (int b = 0; b < DC_MAX_BULLETS; ++b) {
            char blbl[4];
            blbl[0] = 'B';
            blbl[1] = (char)('1' + b);
            blbl[2] = 0;
            int bx = 213 + b * 27;
            int exists = (b < sl->bullet_count);
            if (ag_button(bx, ey, 24, eh, blbl, exists,
                          exists ? AG_ACCENT2 : AG_BORDER, clicked, mx, my)) {
                if (b < sl->bullet_count) {
                    g_edit_field = EDIT_BULLET0 + b;
                    dc_set_status2("Editing ", blbl);
                } else {
                    dc_action_add_bullet();
                }
                mutated = 1;
            }
        }

        /* Slide configuration pill on right */
        char info[64];
        info[0] = 0;
        dc_scat(info, (int)sizeof(info), g_layout_names[sl->layout]);
        dc_scat(info, (int)sizeof(info), " | ");
        dc_scat(info, (int)sizeof(info), g_motif_names[sl->motif]);
        dc_scat(info, (int)sizeof(info), " | ");
        dc_scat(info, (int)sizeof(info), th->short_name);
        ag_panel(379, ey, 253, eh, AG_WELL, AG_BORDER);
        ag_text_clip(386, ey + 6, 240, info, AG_MUTED);
    }

    /* 6. Bottom Status Bar (y = 342..359) */
    if (g_edit_field != EDIT_NONE) {
        ag_statusbar("EDIT MODE: Type ASCII, Bksp:Del, Tab:Next Field, Enter:Done",
                     "Esc:Quit");
    } else {
        ag_statusbar(g_status, "P:Show T:Thm Q:Quit");
    }
    return mutated;
}

/* =========================================================================
 * Keyboard Input Handlers
 * ========================================================================= */

static int dc_handle_key(int k) {
    if (k == 27) {
        g_quit_req = 1;
        return 1;
    }

    /* Present Mode Keys */
    if (g_present_mode) {
        if (k == 'p' || k == 'P' || k == 'e' || k == 'E') {
            dc_exit_present();
            return 1;
        }
        if (k == 'q' || k == 'Q') {
            g_quit_req = 1;
            return 1;
        }
        if (k == ' ' || k == '\n' || k == '\r' || k == '>' || k == '.' ||
            k == ']' || k == 'd' || k == 'D' || k == 'n' || k == 'N' || k == 29) {
            dc_present_step(1);
            return 1;
        }
        if (k == '\b' || k == 127 || k == '<' || k == ',' ||
            k == '[' || k == 'a' || k == 'A' || k == 'b' || k == 'B' || k == 28) {
            dc_present_step(-1);
            return 1;
        }
        if (k == 't' || k == 'T') {
            g_deck.theme = (g_deck.theme + 1) % THEME_COUNT;
            dc_mark_all_thumbs_dirty();
            g_trans_active = 0;
            return 1;
        }
        if (k >= '1' && k <= '9') {
            int idx = k - '1';
            if (idx < g_deck.count && idx != g_cur_slide) {
                dc_present_step(idx - g_cur_slide);
                return 1;
            }
        }
        return 0;
    }

    /* Studio Inline Text Editing Keys */
    if (g_edit_field != EDIT_NONE) {
        if (k == '\n' || k == '\r') {
            g_edit_field = EDIT_NONE;
            dc_set_status("Inline edit saved");
            return 1;
        }
        if (k == '\t') {
            dc_edit_next_field();
            return 1;
        }
        int cap = 0;
        char *buf = dc_edit_buffer(g_edit_field, &cap);
        if (!buf) {
            g_edit_field = EDIT_NONE;
            return 1;
        }
        int len = ag_slen(buf);
        if (k == '\b' || k == 127) {
            if (len > 0) {
                buf[len - 1] = 0;
                g_thumb_dirty[g_cur_slide] = 1;
                return 1;
            }
            return 0;
        }
        if (k >= 32 && k <= 126) {
            if (len < cap - 1) {
                buf[len] = (char)k;
                buf[len + 1] = 0;
                g_thumb_dirty[g_cur_slide] = 1;
                return 1;
            }
        }
        return 0;
    }

    /* Studio Command Keys (not editing) */
    DcSlide *sl = &g_deck.slides[g_cur_slide];
    switch (k) {
    case 'q': case 'Q':
        g_quit_req = 1;
        return 1;
    case 'p': case 'P':
        dc_enter_present();
        return 1;
    case 't': case 'T':
        g_deck.theme = (g_deck.theme + 1) % THEME_COUNT;
        dc_mark_all_thumbs_dirty();
        dc_set_status2("Theme: ", g_themes[g_deck.theme].name);
        return 1;
    case 'l': case 'L':
        sl->layout = (sl->layout + 1) % LAYOUT_COUNT;
        g_thumb_dirty[g_cur_slide] = 1;
        dc_set_status2("Layout: ", g_layout_names[sl->layout]);
        return 1;
    case 'm': case 'M':
        sl->motif = (sl->motif + 1) % MOTIF_COUNT;
        g_thumb_dirty[g_cur_slide] = 1;
        dc_set_status2("Motif: ", g_motif_names[sl->motif]);
        return 1;
    case 'e': case 'E': case '\n':
        g_edit_field = EDIT_TITLE;
        dc_set_status("Editing Title (Enter:Done, Tab:Next field)");
        return 1;
    case 'n': case 'N': case '+': case '=':
        dc_action_add_slide();
        return 1;
    case 'x': case 'X':
        dc_action_del_slide();
        return 1;
    case 's': case 'S':
        dc_action_save_deck();
        return 1;
    case 'o': case 'O':
        dc_action_load_deck();
        return 1;
    case 'b': case 'B':
        dc_action_export_bmp();
        return 1;
    case '[': case ',': case '\b': case 'a': case 'A':
        g_cur_slide = (g_cur_slide + g_deck.count - 1) % g_deck.count;
        dc_keep_thumb_visible();
        return 1;
    case ']': case '.': case ' ': case 'd': case 'D':
        g_cur_slide = (g_cur_slide + 1) % g_deck.count;
        dc_keep_thumb_visible();
        return 1;
    default:
        if (k >= '1' && k <= '9') {
            int idx = k - '1';
            if (idx < g_deck.count) {
                g_cur_slide = idx;
                dc_keep_thumb_visible();
                return 1;
            }
        }
        return 0;
    }
}

/* =========================================================================
 * CLI Modes (--help, --self-test) & Main Entry
 * ========================================================================= */

static void dc_print_help(void) {
    vibe_print("DeckCraft - VibeOS Presentation Slide Designer & Live Presenter\n");
    vibe_print("Usage: deckcraft [file.deck] | --help | --self-test\n\n");
    vibe_print("Studio Shortcuts:\n");
    vibe_print("  P          Enter full-screen Present Mode (640x360)\n");
    vibe_print("  T / L / M  Cycle Theme / Layout / Accent Motif\n");
    vibe_print("  E / Click  Edit Title, Subtitle, or Bullets inline\n");
    vibe_print("  N / X      Add / Delete slide (up to 12 slides)\n");
    vibe_print("  S / O      Save / Load /home/user/presentation.deck\n");
    vibe_print("  B          Export current slide to /home/user/slide.bmp\n");
    vibe_print("  [ / ]      Previous / Next slide (or click thumbnails)\n");
    vibe_print("  Q / Esc    Quit cleanly\n\n");
    vibe_print("Present Mode:\n");
    vibe_print("  Space / Click  Advance slide with wipe/fade transition\n");
    vibe_print("  Backspace      Previous slide\n");
    vibe_print("  P              Return to Studio Mode\n");
}

static int dc_run_self_test(void) {
    const char *test_path = "/home/user/deckcraft-test.deck";
    dc_load_starter(&g_deck);
    if (g_deck.count != 5) {
        vibe_print("deckcraft: FAIL starter slide count != 5\n");
        return 1;
    }

    int len = dc_serialize(&g_deck, g_io_buf, DC_IO_BUF_SIZE);
    if (len <= 0) {
        vibe_print("deckcraft: FAIL serialize\n");
        return 1;
    }

    long wrc = vibe_save_file(test_path, g_io_buf, (unsigned)len);
    if (wrc < 0 && wrc != -VIBE_EEXIST) {
        vibe_print("deckcraft: FAIL save_file err=");
        vu_print_i64(-wrc);
        vibe_print("\n");
        return 1;
    }

    long rrc = dc_load_file(test_path, &g_tmp_deck);
    if (rrc < 0) {
        vibe_print("deckcraft: FAIL reload err=");
        vu_print_i64(-rrc);
        vibe_print("\n");
        return 1;
    }

    if (g_tmp_deck.count != 5) {
        vibe_print("deckcraft: FAIL reloaded slide count=");
        vu_print_i64(g_tmp_deck.count);
        vibe_print("\n");
        return 1;
    }

    if (!ag_streq(g_tmp_deck.slides[0].title, g_deck.slides[0].title) ||
        g_tmp_deck.slides[3].layout != LAYOUT_METRIC) {
        vibe_print("deckcraft: FAIL content mismatch\n");
        return 1;
    }

    vibe_print("deckcraft: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    const char *load_arg = (const char *)0;
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            dc_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return dc_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("deckcraft: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            dc_print_help();
            return 1;
        }
        load_arg = argv[i];
    }

    /* Load starter showcase deck, or user-provided .deck file */
    dc_load_starter(&g_deck);
    dc_set_status("Ready: Click stage text to edit, or press P to Present!");
    if (load_arg) {
        long rc = dc_load_file(load_arg, &g_tmp_deck);
        if (rc > 0) {
            vu_memcpy(&g_deck, &g_tmp_deck, sizeof(DcDeck));
            ag_scpy(g_last_deck_path, load_arg, DC_PATH_MAX);
            dc_set_status2("Loaded ", load_arg);
        } else {
            dc_set_status2("Could not load ", load_arg);
        }
    }

    if (ag_init() < 0) {
        vibe_print("deckcraft: failed to open 640x360 canvas\n");
        return 1;
    }
    g_main_fb = ag_fb;

    /* Allocate auxiliary slide transition buffers & thumbnail cache */
    g_buf_a  = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
    g_buf_b  = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
    g_thumbs = (unsigned *)vibe_alloc(DC_MAX_SLIDES * DC_THUMB_W * DC_THUMB_H * 4u);
    if (!g_buf_a || !g_buf_b || !g_thumbs) {
        vibe_print("deckcraft: out of memory\n");
        return 1;
    }
    dc_mark_all_thumbs_dirty();

    int dirty = 1;
    unsigned long last_blink_tick = 0;

    while (!g_quit_req) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { g_quit_req = 1; break; }
            if (k == 0) break;
            if (dc_handle_key((int)k)) dirty = 1;
            if (g_quit_req) break;
        }
        if (g_quit_req) break;

        /* 2. Consume one click event per frame */
        int clicked = 0, mx = 0, my = 0;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 3. Animate Present Mode transitions or inline edit caret blink */
        if (g_present_mode && g_trans_active) {
            dirty = 1;
        } else if (!g_present_mode && g_edit_field != EDIT_NONE) {
            unsigned long tick = (unsigned long)vibe_clock_ms() / 420ul;
            if (tick != last_blink_tick) {
                last_blink_tick = tick;
                g_blink_on ^= 1;
                dirty = 1;
            }
        }

        /* 4. Render & present frame */
        if (dirty) {
            ag_fb = g_main_fb;
            int mutated = g_present_mode
                        ? dc_draw_present(clicked, mx, my)
                        : dc_draw_studio(clicked, mx, my);
            if (mutated && !g_quit_req) {
                /* Re-render immediately so clicks have zero 1-frame lag */
                ag_fb = g_main_fb;
                if (g_present_mode) (void)dc_draw_present(0, 0, 0);
                else (void)dc_draw_studio(0, 0, 0);
            }
            if (g_quit_req) break;
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep((g_present_mode && g_trans_active) ? 16u : 20u);
    }

    return 0;
}
