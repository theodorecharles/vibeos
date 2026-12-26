/* VibeMatrix — 60 FPS Ambient Screensaver & Live Visualizer Suite for VibeOS
 * Native freestanding x86-64 ELF64 (640x360 pure integer math, zero libc).
 *
 * 5 Ambient Visualizers (switch via keys 1..5 or toggleable glass HUD):
 *   1. Digital Matrix Rain       — 80 columns of glowing falling phosphor glyphs
 *                                  with 4 palettes (Green, Cyan, Amber, Violet)
 *   2. Deep-Sea Aquarium         — swaying kelp fronds, rising bubbles, 14 colorful
 *                                  procedural swimming fish & glowing jellyfish
 *   3. Cozy Fireplace            — cellular roaring hearth embers, glowing oak logs,
 *                                  drifting sparks illuminating stone masonry bricks
 *   4. Galactic Clock            — 3D warp starfield, giant neon flip-clock uptime
 *                                  readout & orbiting 3D constellation ring
 *   5. Audio-Reactive Visualizer — queries vibe_audio_bus_peak(0..5) + master peak
 *                                  (with harmonic fallback when quiet), mirrored
 *                                  neon spectrum ribbons & bouncing peak caps
 *
 * CLI Modes:
 *   --help       Print usage and keyboard/HUD controls
 *   --self-test  Render & verify all 5 visualizers offscreen, save BMP, exit 0
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* ============================================================================
 * 1. Global Constants, Mode Definitions & Color Palettes
 * ============================================================================ */

enum VmMode {
    MODE_MATRIX = 0,
    MODE_AQUARIUM,
    MODE_FIREPLACE,
    MODE_CLOCK,
    MODE_AUDIO,
    MODE_COUNT
};

#define PAL_COUNT          4
#define AUTO_CYCLE_MS      15000u
#define TRANSITION_MS      220u

/* Mode 1: Matrix Rain (80 columns x 36 rows = 640 x 360) */
#define MX_COLS            80
#define MX_ROWS            36
#define MX_CELL_W          8
#define MX_CELL_H          10
#define MX_STREAMS         2

/* Mode 2: Deep-Sea Bioluminescent Aquarium */
#define AQ_KELP            16
#define AQ_FISH            14
#define AQ_JELLIES         4
#define AQ_BUBBLES         52
#define AQ_PLANKTON        44
#define AQ_CORALS          9

/* Mode 3: Cozy Fireplace (half-res 198x118 cellular fire -> 396x236 firebox) */
#define FP_BOX_X           122
#define FP_BOX_Y           72
#define FP_W               198
#define FP_H               118
#define FP_BOX_W           (FP_W * 2)
#define FP_BOX_H           (FP_H * 2)
#define FP_SPARKS          96
#define FP_COALS           42

/* Mode 4: Galactic Clock */
#define CLK_STARS          320
#define CLK_RING_NODES     12
#define CLK_COMET_TAIL     14

/* Mode 5: Audio-Reactive Visualizer */
#define AU_BUSES           6
#define AU_MASTER_BUS      255u
#define AU_BANDS           32
#define AU_HORIZON_Y       226
#define AU_BAR_MAX_H       146

static const char *const vm_mode_names[MODE_COUNT] = {
    "DIGITAL MATRIX RAIN",
    "DEEP-SEA AQUARIUM",
    "COZY FIREPLACE",
    "GALACTIC CLOCK",
    "AUDIO VISUALIZER"
};

static const char *const vm_mode_short[MODE_COUNT] = {
    "1 RAIN",
    "2 AQUA",
    "3 FIRE",
    "4 CLOCK",
    "5 AUDIO"
};

typedef struct {
    const char *name;
    unsigned bg;
    unsigned trail;
    unsigned mid;
    unsigned bright;
    unsigned lead;
    unsigned glow;
} VmPalette;

static const VmPalette vm_palettes[PAL_COUNT] = {
    { "GREEN",  0x010703u, 0x043a16u, 0x0ec448u, 0x4cff86u, 0xecfff2u, 0x16a34au },
    { "CYAN",   0x01060cu, 0x052c4cu, 0x0c9ae0u, 0x48f2ffu, 0xecfdffu, 0x0284c7u },
    { "AMBER",  0x080401u, 0x421804u, 0xd96e0cu, 0xffc62eu, 0xfff8e0u, 0xd97706u },
    { "VIOLET", 0x05020bu, 0x2a0b52u, 0x9030e8u, 0xdc76ffu, 0xf8ecffu, 0x9333eau }
};

/* ============================================================================
 * 2. Fast Pure-Integer Math, PRNG, Color & Graphics Primitives
 * ============================================================================ */

static int vm_sin_lut[256];
static unsigned vm_rng = 0x51a7c39du;

static unsigned vm_rand(void) {
    unsigned x = vm_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    vm_rng = x;
    return x;
}

static int vm_rand_range(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(vm_rand() % (unsigned)(hi - lo + 1));
}

static inline int vm_sin(int a) {
    return vm_sin_lut[a & 255];
}

static inline int vm_cos(int a) {
    return vm_sin_lut[(a + 64) & 255];
}

static void vm_init_math(void) {
    for (int i = 0; i < 256; ++i) {
        int deg_x16 = (i * 360 * 16) / 256;
        int d0 = deg_x16 >> 4;
        int frac = deg_x16 & 15;
        int s0 = ag_sin256(d0);
        int s1 = ag_sin256(d0 + 1);
        vm_sin_lut[i] = (s0 * (16 - frac) + s1 * frac) >> 4;
    }
}

static inline unsigned rgb_scale(unsigned c, int k) {
    if (k <= 0) return 0u;
    if (k >= 256) return c & 0xffffffu;
    unsigned r = (((c >> 16) & 255u) * (unsigned)k) >> 8;
    unsigned g = (((c >> 8) & 255u) * (unsigned)k) >> 8;
    unsigned b = ((c & 255u) * (unsigned)k) >> 8;
    return (r << 16) | (g << 8) | b;
}

static inline unsigned rgb_add(unsigned a, unsigned b) {
    unsigned r = ((a >> 16) & 255u) + ((b >> 16) & 255u);
    unsigned g = ((a >> 8) & 255u) + ((b >> 8) & 255u);
    unsigned bl = (a & 255u) + (b & 255u);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (bl > 255u) bl = 255u;
    return (r << 16) | (g << 8) | bl;
}

static inline unsigned rgb_mix(unsigned a, unsigned b, int t) {
    if (t <= 0) return a & 0xffffffu;
    if (t >= 256) return b & 0xffffffu;
    int it = 256 - t;
    unsigned r = ((((a >> 16) & 255u) * (unsigned)it) + (((b >> 16) & 255u) * (unsigned)t)) >> 8;
    unsigned g = ((((a >> 8) & 255u) * (unsigned)it) + (((b >> 8) & 255u) * (unsigned)t)) >> 8;
    unsigned bl = (((a & 255u) * (unsigned)it) + ((b & 255u) * (unsigned)t)) >> 8;
    return (r << 16) | (g << 8) | bl;
}

static inline void px_add(int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)AG_W && (unsigned)y < (unsigned)AG_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = rgb_add(*p, rgb);
    }
}

static inline void px_add_s(int x, int y, unsigned rgb, int scale) {
    if (scale <= 0) return;
    if ((unsigned)x < (unsigned)AG_W && (unsigned)y < (unsigned)AG_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = rgb_add(*p, rgb_scale(rgb, scale));
    }
}

static void draw_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    if (a >= 255) { ag_fill_circle(cx, cy, r, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) {
            row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

/* Soft quadratic-falloff additive halo glow */
static void draw_circle_add(int cx, int cy, int r, unsigned rgb, int strength) {
    if (r <= 0 || strength <= 0) return;
    int r2 = r * r;
    int y0 = ag_max(cy - r, 0);
    int y1 = ag_min(cy + r, AG_H - 1);
    int x0 = ag_max(cx - r, 0);
    int x1 = ag_min(cx + r, AG_W - 1);
    if (x0 > x1 || y0 > y1) return;

    int br = (int)((rgb >> 16) & 255u);
    int bg = (int)((rgb >> 8) & 255u);
    int bb = (int)(rgb & 255u);

    for (int y = y0; y <= y1; ++y) {
        int dy = y - cy;
        int dy2 = dy * dy;
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) {
            int dx = x - cx;
            int d2 = dx * dx + dy2;
            if (d2 >= r2) continue;
            int f = ((r2 - d2) * 256) / r2;
            int k = (f * f * strength) >> 16;
            if (k <= 0) continue;
            unsigned dst = row[x];
            unsigned nr = ((dst >> 16) & 255u) + (unsigned)((br * k) >> 8);
            unsigned ng = ((dst >> 8) & 255u) + (unsigned)((bg * k) >> 8);
            unsigned nb = (dst & 255u) + (unsigned)((bb * k) >> 8);
            if (nr > 255u) nr = 255u;
            if (ng > 255u) ng = 255u;
            if (nb > 255u) nb = 255u;
            row[x] = (nr << 16) | (ng << 8) | nb;
        }
    }
}

static void draw_ellipse_a(int cx, int cy, int rx, int ry, unsigned rgb, int a) {
    if (rx <= 0 || ry <= 0 || a <= 0) return;
    int y0 = ag_max(cy - ry, 0);
    int y1 = ag_min(cy + ry, AG_H - 1);
    int ry2 = ry * ry;
    for (int y = y0; y <= y1; ++y) {
        int dy = y - cy;
        int rem = ry2 - dy * dy;
        if (rem < 0) continue;
        int dx = (rx * (int)ag_isqrt((unsigned)(rem * 64))) / (ry * 8);
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        if (a >= 255) {
            for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void draw_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    if (a <= 0) return;
    if (a >= 255) { ag_line(x0, y0, x1, y1, rgb); return; }
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ag_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_line_add(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        px_add(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_glow_star(int cx, int cy, int arm, unsigned core, unsigned halo) {
    draw_circle_add(cx, cy, arm + 3, halo, 150);
    px_add(cx, cy, core);
    for (int i = 1; i <= arm; ++i) {
        int k = 256 - (i * 220) / (arm + 1);
        unsigned c = rgb_scale(core, k);
        px_add(cx - i, cy, c);
        px_add(cx + i, cy, c);
        px_add(cx, cy - i, c);
        px_add(cx, cy + i, c);
    }
}

static void sappend(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n + 1 < cap) {
        dst[n++] = src[i++];
    }
    if (n < cap) dst[n] = 0;
}

static void sappend_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sappend(dst, cap, tmp);
}

static void sappend_2d(char *dst, int cap, int v) {
    if (v < 0) v = 0;
    if (v > 99) v = 99;
    char buf[3];
    buf[0] = (char)('0' + (v / 10));
    buf[1] = (char)('0' + (v % 10));
    buf[2] = 0;
    sappend(dst, cap, buf);
}

static void sappend_3d(char *dst, int cap, int v) {
    if (v < 0) v = 0;
    if (v > 999) v = 999;
    char buf[4];
    buf[0] = (char)('0' + (v / 100));
    buf[1] = (char)('0' + ((v / 10) % 10));
    buf[2] = (char)('0' + (v % 10));
    buf[3] = 0;
    sappend(dst, cap, buf);
}

/* ============================================================================
 * 3. Application State & All 5 Visualizer Data Structures
 * ============================================================================ */

/* Mode 1: Matrix Rain */
typedef struct {
    int y_fp;       /* 8.8 fixed-point row head */
    int speed_fp;   /* 8.8 rows per 16ms tick */
    int len;        /* trail length in rows */
    int depth;      /* 0=distant dim, 1=crisp foreground */
    int prev_row;
} MxDrop;

typedef struct {
    MxDrop drops[MX_COLS][MX_STREAMS];
    unsigned char ch[MX_COLS][MX_ROWS];
    unsigned char shimmer[MX_COLS][MX_ROWS];
} MxState;

/* Mode 2: Deep-Sea Bioluminescent Aquarium */
typedef struct {
    int base_x;
    int base_y;
    int segs;
    int seg_h;
    int phase;
    int speed;
    int depth;
    unsigned col_stem;
    unsigned col_leaf;
} AqKelp;

typedef struct {
    int x_fp;
    int y_fp;
    int vx_fp;
    int base_y;
    int bob_amp;
    int bob_phase;
    int bob_speed;
    int size;
    int body_h;
    int tail_phase;
    int tail_speed;
    int depth;
    int pattern;
    unsigned col_body;
    unsigned col_accent;
    unsigned col_fin;
    unsigned col_glow;
} AqFish;

typedef struct {
    int x_fp;
    int y_fp;
    int vx_fp;
    int vy_fp;
    int rx;
    int ry;
    int phase;
    int speed;
    unsigned col_bell;
    unsigned col_core;
    unsigned col_halo;
} AqJelly;

typedef struct {
    int x_fp;
    int y_fp;
    int vy_fp;
    int rad;
    int phase;
    int amp;
} AqBubble;

typedef struct {
    int x_fp;
    int y_fp;
    int vx_fp;
    int vy_fp;
    int phase;
    unsigned col;
} AqPlankton;

typedef struct {
    int x;
    int y;
    int h;
    int branches;
    int style; /* 0=branching coral fan, 1=pulsing sea anemone */
    int phase;
    unsigned col;
    unsigned tip;
} AqCoral;

typedef struct {
    AqKelp kelp[AQ_KELP];
    AqFish fish[AQ_FISH];
    AqJelly jellies[AQ_JELLIES];
    AqBubble bubbles[AQ_BUBBLES];
    AqPlankton plankton[AQ_PLANKTON];
    AqCoral corals[AQ_CORALS];
    int floor_far[AG_W];
    int floor_near[AG_W];
} AqState;

/* Mode 3: Cozy Fireplace */
typedef struct {
    int x_fp;
    int y_fp;
    int vx_fp;
    int vy_fp;
    int life;
    int max_life;
    int phase;
    int bright;
} FpSpark;

typedef struct {
    int x;
    int y;
    int rx;
    int ry;
    int phase;
    int speed;
} FpCoal;

typedef struct {
    unsigned char heat[FP_H][FP_W];
    unsigned pal[256];
    FpSpark sparks[FP_SPARKS];
    FpCoal coals[FP_COALS];
    int fire_glow;      /* 120..255 flickering overall hearth light */
    int fire_sway;      /* -16..+16 flame sway offset */
} FpState;

/* Mode 4: Galactic Clock */
typedef struct {
    int x;
    int y;
    int z;
    int prev_z;
    unsigned col;
} ClkStar;

typedef struct {
    ClkStar stars[CLK_STARS];
    int ring_angle;
    int prev_digits[6];
    int flip_ms[6];
    unsigned sim_clock_ms;
    int use_sim_clock;
} ClkState;

/* Mode 5: Audio-Reactive Visualizer */
typedef struct {
    int bus_l[AU_BUSES + 1];     /* 0..5 kernel buses, 6 = master (0..1000) */
    int bus_r[AU_BUSES + 1];
    int peak_scale;              /* 100 or 255 auto-detected */
    int live_active;
    int quiet_ms;
    int fallback_mix;            /* 0=100% live, 256=100% harmonic fallback */
    int bar_h[AU_BANDS];         /* 8.8 fixed-point height in pixels */
    int cap_y[AU_BANDS];         /* 8.8 fixed-point cap height */
    int cap_vy[AU_BANDS];        /* 8.8 fixed-point cap velocity */
    int cap_hold[AU_BANDS];      /* hang frames before falling */
    int master_energy;           /* 0..1000 smoothed master glow */
    int chord_step;
} AuState;

typedef struct {
    int mode;
    int prev_mode;
    int palette;
    int paused;
    int auto_cycle;
    int hud_hidden;      /* 1 = pure cinema screensaver mode ('h') */
    int hud_alpha;       /* 0..255 smooth fade alpha */
    unsigned hud_idle_ms;
    unsigned auto_ms;
    unsigned transition_ms;
    unsigned tick;
    int fps;
    int mouse_x;
    int mouse_y;
    char toast[64];
    int toast_ms;
} VmApp;

static VmApp    g_app;
static MxState  g_mx;
static AqState  g_aq;
static FpState  g_fp;
static ClkState g_clk;
static AuState  g_au;

static void vm_set_toast(const char *msg, int ms) {
    ag_scpy(g_app.toast, msg, (int)sizeof(g_app.toast));
    g_app.toast_ms = ms;
}

/* ============================================================================
 * 4. MODE 1 — Digital Matrix Rain (80 Columns, Custom Katakana/Cyber Glyphs)
 * ============================================================================ */

/* 64 crisp 5x7 Matrix phosphor glyphs:
 * 0..31: Stylized half-width Katakana-inspired Matrix glyphs
 * 32..41: Digits 0..9
 * 42..63: Cyber hex & mathematical symbols */
static const unsigned char mx_glyphs[64][5] = {
    /* 0..7 Katakana-inspired glyphs */
    {0x01,0x41,0x3d,0x05,0x03}, {0x04,0x02,0x7d,0x02,0x01},
    {0x06,0x42,0x43,0x22,0x1e}, {0x42,0x42,0x7e,0x42,0x42},
    {0x12,0x4a,0x7f,0x02,0x02}, {0x04,0x44,0x3f,0x04,0x7c},
    {0x12,0x12,0x7f,0x12,0x12}, {0x06,0x41,0x21,0x11,0x0f},
    /* 8..15 */
    {0x08,0x44,0x27,0x14,0x0c}, {0x42,0x42,0x42,0x42,0x7e},
    {0x04,0x1f,0x04,0x44,0x3f}, {0x22,0x4a,0x4a,0x24,0x18},
    {0x41,0x21,0x15,0x29,0x47}, {0x04,0x7f,0x04,0x44,0x3c},
    {0x42,0x42,0x22,0x12,0x0e}, {0x08,0x46,0x25,0x15,0x0f},
    /* 16..23 */
    {0x0a,0x4a,0x3f,0x0a,0x0a}, {0x04,0x44,0x24,0x14,0x0f},
    {0x09,0x49,0x3f,0x09,0x09}, {0x00,0x7f,0x08,0x14,0x20},
    {0x04,0x44,0x3f,0x04,0x04}, {0x22,0x22,0x22,0x22,0x22},
    {0x42,0x22,0x1a,0x26,0x42}, {0x44,0x24,0x14,0x0f,0x04},
    /* 24..31 */
    {0x00,0x40,0x20,0x18,0x07}, {0x60,0x18,0x06,0x18,0x60},
    {0x7f,0x44,0x44,0x42,0x42}, {0x41,0x41,0x21,0x11,0x0f},
    {0x08,0x04,0x02,0x0c,0x30}, {0x10,0x48,0x7f,0x48,0x10},
    {0x02,0x42,0x22,0x1a,0x06}, {0x21,0x29,0x29,0x25,0x23},
    /* 32..41 Digits 0..9 */
    {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
    {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e},
    /* 42..63 Cyber Hex & Tech Symbols */
    {0x7e,0x11,0x11,0x11,0x7e}, {0x7f,0x49,0x49,0x49,0x36},
    {0x3e,0x41,0x41,0x41,0x22}, {0x7f,0x41,0x41,0x22,0x1c},
    {0x7f,0x49,0x49,0x49,0x41}, {0x7f,0x09,0x09,0x09,0x01},
    {0x41,0x63,0x55,0x49,0x41}, {0x60,0x1c,0x03,0x1c,0x60},
    {0x46,0x29,0x11,0x29,0x46}, {0x1c,0x22,0x7f,0x22,0x1c},
    {0x07,0x08,0x7f,0x08,0x07}, {0x02,0x7e,0x02,0x7e,0x02},
    {0x2a,0x2a,0x2a,0x2a,0x2a}, {0x22,0x14,0x08,0x14,0x22},
    {0x08,0x08,0x2a,0x08,0x08}, {0x03,0x14,0x78,0x14,0x03},
    {0x3e,0x49,0x7f,0x49,0x3e}, {0x3e,0x55,0x49,0x55,0x3e},
    {0x14,0x7f,0x14,0x7f,0x14}, {0x40,0x20,0x10,0x08,0x04},
    {0x04,0x08,0x10,0x20,0x40}, {0x1c,0x22,0x41,0x22,0x1c}
};

static void mx_spawn_drop(MxDrop *d, int depth, int initial_spread) {
    d->depth = depth;
    if (depth == 1) {
        d->speed_fp = vm_rand_range(40, 86);
        d->len = vm_rand_range(12, 26);
    } else {
        d->speed_fp = vm_rand_range(18, 38);
        d->len = vm_rand_range(10, 22);
    }
    if (initial_spread) {
        d->y_fp = vm_rand_range(-16, MX_ROWS + 18) * 256;
    } else {
        d->y_fp = -vm_rand_range(2, 20) * 256;
    }
    d->prev_row = d->y_fp >> 8;
}

static void mx_init(void) {
    vu_memset(&g_mx, 0, sizeof(g_mx));
    for (int c = 0; c < MX_COLS; ++c) {
        for (int r = 0; r < MX_ROWS; ++r) {
            g_mx.ch[c][r] = (unsigned char)(vm_rand() & 63u);
            g_mx.shimmer[c][r] = 0;
        }
        /* Stream 0 = background depth cascade, Stream 1 = foreground bright cascade */
        mx_spawn_drop(&g_mx.drops[c][0], 0, 1);
        mx_spawn_drop(&g_mx.drops[c][1], 1, 1);
    }
}

static void mx_step(unsigned dt_ms) {
    int step_mul = (int)dt_ms;
    if (step_mul < 4) step_mul = 4;

    /* Decay shimmer flashes */
    for (int c = 0; c < MX_COLS; ++c) {
        for (int r = 0; r < MX_ROWS; ++r) {
            if (g_mx.shimmer[c][r] > 0) --g_mx.shimmer[c][r];
        }
    }

    /* Random live glyph mutations across the matrix */
    for (int m = 0; m < 44; ++m) {
        int c = (int)(vm_rand() % (unsigned)MX_COLS);
        int r = (int)(vm_rand() % (unsigned)MX_ROWS);
        g_mx.ch[c][r] = (unsigned char)(vm_rand() & 63u);
        g_mx.shimmer[c][r] = 10;
    }

    for (int c = 0; c < MX_COLS; ++c) {
        for (int s = 0; s < MX_STREAMS; ++s) {
            MxDrop *d = &g_mx.drops[c][s];
            d->y_fp += (d->speed_fp * step_mul) >> 4;
            int row = d->y_fp >> 8;
            if (row != d->prev_row) {
                int lo = d->prev_row + 1;
                if (lo < 0) lo = 0;
                int hi = row;
                if (hi >= MX_ROWS) hi = MX_ROWS - 1;
                for (int r = lo; r <= hi; ++r) {
                    g_mx.ch[c][r] = (unsigned char)(vm_rand() & 63u);
                    g_mx.shimmer[c][r] = (d->depth == 1) ? 14 : 6;
                }
                d->prev_row = row;
            }
            if (row - d->len > MX_ROWS + 2) {
                mx_spawn_drop(d, d->depth, 0);
            }
        }
    }
}

static void mx_draw_glyph(int x, int y, unsigned char gidx, unsigned rgb, int additive) {
    const unsigned char *col = mx_glyphs[gidx & 63u];
    for (int i = 0; i < 5; ++i) {
        int px = x + i;
        if ((unsigned)px >= (unsigned)AG_W) continue;
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                int py = y + j;
                if ((unsigned)py >= (unsigned)AG_H) continue;
                unsigned *dst = &ag_fb[py * AG_W + px];
                if (additive) *dst = rgb_add(*dst, rgb);
                else *dst = rgb;
            }
        }
    }
}

static void mx_render(void) {
    const VmPalette *p = &vm_palettes[g_app.palette % PAL_COUNT];

    /* Subtle dark CRT phosphor backdrop gradient */
    unsigned bg_top = p->bg;
    unsigned bg_mid = rgb_mix(p->bg, p->trail, 36);
    for (int y = 0; y < AG_H; ++y) {
        int dist_c = ag_abs(y - AG_H / 2);
        int t = 256 - (dist_c * 256) / (AG_H / 2);
        unsigned row_c = rgb_mix(bg_top, bg_mid, t >> 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = row_c;
    }

    /* Render background depth streams first (s = 0), then bright foreground (s = 1) */
    for (int pass = 0; pass < MX_STREAMS; ++pass) {
        for (int c = 0; c < MX_COLS; ++c) {
            const MxDrop *d = &g_mx.drops[c][pass];
            int head = d->y_fp >> 8;
            int tail = head - d->len;
            int r0 = ag_max(tail, 0);
            int r1 = ag_min(head, MX_ROWS - 1);
            if (r0 > r1) continue;

            int gx = c * MX_CELL_W + 1;
            for (int r = r0; r <= r1; ++r) {
                int dist = head - r; /* 0 = lead head */
                int gy = r * MX_CELL_H + 1;
                unsigned char glyph = g_mx.ch[c][r];
                int shim = (int)g_mx.shimmer[c][r];

                if (pass == 0) {
                    /* Soft distant background stream for deep parallax */
                    int fade = 256 - (dist * 256) / (d->len + 1);
                    int k = (fade * fade) >> 9; /* 0..128 */
                    if (dist == 0) k = 150;
                    unsigned col = rgb_mix(p->trail, p->mid, k);
                    if (shim > 6) col = rgb_mix(col, p->bright, 64);
                    mx_draw_glyph(gx, gy, glyph, rgb_scale(col, 145), 1);
                } else {
                    /* Crisp glowing foreground phosphor cascade */
                    if (dist == 0) {
                        /* Blazing white-hot lead glyph + phosphor halo bloom */
                        draw_circle_add(gx + 2, gy + 3, 7, p->glow, 130);
                        mx_draw_glyph(gx, gy, glyph, p->lead, 0);
                        /* Subtle 1px horizontal phosphor bleed */
                        mx_draw_glyph(gx - 1, gy, glyph, rgb_scale(p->bright, 70), 1);
                        mx_draw_glyph(gx + 1, gy, glyph, rgb_scale(p->bright, 70), 1);
                    } else if (dist <= 2) {
                        int mix_t = (dist == 1) ? 140 : 60;
                        unsigned col = rgb_mix(p->bright, p->lead, mix_t);
                        mx_draw_glyph(gx, gy, glyph, rgb_scale(p->glow, 75), 1);
                        mx_draw_glyph(gx, gy, glyph, col, 0);
                    } else {
                        int rem = d->len - dist;
                        int frac = (rem * 256) / ag_max(d->len - 2, 1); /* 0..256 */
                        int curved = (frac * frac) >> 8;
                        unsigned col;
                        if (frac > 150) {
                            col = rgb_mix(p->mid, p->bright, ((frac - 150) * 256) / 106);
                        } else if (frac > 60) {
                            col = rgb_mix(p->trail, p->mid, ((frac - 60) * 256) / 90);
                        } else {
                            col = rgb_scale(p->trail, (curved * 256) / 60 + 28);
                        }
                        if (shim > 4 && frac > 50) {
                            col = rgb_mix(col, p->lead, shim * 9);
                        }
                        mx_draw_glyph(gx, gy, glyph, col, 1);
                    }
                }
            }
        }
    }

    /* Subtle CRT phosphor scanline texture on odd rows (fast bit-shift 87.5%) */
    for (int y = 1; y < AG_H; y += 2) {
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) {
            unsigned px = row[x];
            row[x] = ((px & 0xfefefeu) >> 1) + ((px & 0xfcfcfcu) >> 2) + ((px & 0xf8f8f8u) >> 3);
        }
    }
}

/* ============================================================================
 * 5. MODE 2 — Deep-Sea Bioluminescent Aquarium
 * ============================================================================ */

typedef struct {
    unsigned body;
    unsigned accent;
    unsigned fin;
    unsigned glow;
    int pattern;
    int size;
    int body_h;
} FishSpecies;

static const FishSpecies aq_species[AQ_FISH] = {
    /* 14 vibrant tropical & bioluminescent species */
    { 0xff6b1au, 0xfff8f0u, 0xff9f38u, 0xffb347u, 0, 14,  8 }, /* 0: Clownfish */
    { 0x1d68ffu, 0xfacc15u, 0x38bdf8u, 0x60a5fau, 1, 16, 10 }, /* 1: Royal Blue Tang */
    { 0x22d3eeu, 0xe0faffu, 0x06b6d4u, 0x67e8f9u, 1, 10,  5 }, /* 2: Neon Tetra */
    { 0xe11d8au, 0xfbbf24u, 0xf472b6u, 0xf9a8d4u, 3, 15, 11 }, /* 3: Coral Angelfish */
    { 0x10b981u, 0x5eead4u, 0x34d399u, 0x6ee7b7u, 2, 13,  7 }, /* 4: Emerald Wrasse */
    { 0xf59e0bu, 0xdc2626u, 0xfde047u, 0xfef08au, 0, 14,  9 }, /* 5: Sunset Butterfly */
    { 0x9333eau, 0xf472b6u, 0xc084fcu, 0xd8b4feu, 1, 12,  6 }, /* 6: Electric Violet Dart */
    { 0x2563ebu, 0xf97316u, 0x22d3eeu, 0x38bdf8u, 0, 13,  8 }, /* 7: Mandarin Dragonet */
    { 0xfb923cu, 0xfef08au, 0xfdba74u, 0xfde68au, 3, 11,  6 }, /* 8: Golden Anthias */
    { 0x312e81u, 0x22e8ffu, 0x6366f1u, 0x67e8f9u, 2, 12,  7 }, /* 9: Deep Lanternfish */
    { 0xe11d48u, 0xf472b6u, 0xfb7185u, 0xfda4afu, 3, 15,  8 }, /* 10: Ruby Betta */
    { 0x2dd4bfu, 0xcffafeu, 0x5eead4u, 0x99f6e4u, 1, 10,  6 }, /* 11: Aqua Chromis */
    { 0xe2e8f0u, 0x1e293bu, 0xfacc15u, 0xfef9c3u, 0, 16, 11 }, /* 12: Moorish Idol */
    { 0x06b6d4u, 0xf43f5eu, 0xfacc15u, 0x38bdf8u, 2, 17,  9 }  /* 13: Rainbow Parrotfish */
};

static void aq_init(void) {
    vu_memset(&g_aq, 0, sizeof(g_aq));

    /* Precompute rolling two-layer sandy seafloor profiles */
    for (int x = 0; x < AG_W; ++x) {
        int a1 = (x * 256) / 360;
        int a2 = (x * 256) / 145 + 42;
        int far_y = 322 + ((vm_sin(a1) * 8) >> 8) + ((vm_sin(a2) * 4) >> 8);
        int near_y = 334 + ((vm_sin(a1 + 70) * 10) >> 8) + ((vm_cos(a2 + 20) * 4) >> 8);
        g_aq.floor_far[x] = ag_clamp(far_y, 308, 344);
        g_aq.floor_near[x] = ag_clamp(near_y, 320, 354);
    }

    /* 16 swaying kelp fronds distributed across the reef */
    static const int kelp_xs[AQ_KELP] = {
        18, 42, 68, 102, 146, 198, 258, 304,
        356, 412, 464, 508, 542, 574, 602, 624
    };
    for (int i = 0; i < AQ_KELP; ++i) {
        AqKelp *k = &g_aq.kelp[i];
        k->depth = (i & 1);
        k->base_x = kelp_xs[i] + vm_rand_range(-6, 6);
        k->base_x = ag_clamp(k->base_x, 10, AG_W - 10);
        k->base_y = (k->depth == 0) ? g_aq.floor_far[k->base_x] + 4
                                    : g_aq.floor_near[k->base_x] + 6;
        k->segs = (k->depth == 0) ? vm_rand_range(12, 18) : vm_rand_range(10, 17);
        k->seg_h = (k->depth == 0) ? 10 : 11;
        k->phase = vm_rand_range(0, 255);
        k->speed = vm_rand_range(1, 2);
        if (k->depth == 0) {
            k->col_stem = 0x0a3d3cu;
            k->col_leaf = 0x0f5e56u;
        } else {
            k->col_stem = 0x0f6854u;
            k->col_leaf = (i % 3 == 0) ? 0x1cb892u : 0x169c7au;
        }
    }

    /* 9 bioluminescent corals & sea anemones */
    static const unsigned coral_cols[9] = {
        0xf43f5eu, 0x22d3eeu, 0xa855f7u, 0xf59e0bu, 0xec4899u,
        0x14b8a6u, 0x38bdf8u, 0xfb7185u, 0xc084fcu
    };
    static const int coral_xs[9] = { 54, 126, 186, 262, 326, 396, 468, 536, 592 };
    for (int i = 0; i < AQ_CORALS; ++i) {
        AqCoral *c = &g_aq.corals[i];
        c->x = coral_xs[i];
        c->y = g_aq.floor_near[c->x] + 4;
        c->h = vm_rand_range(20, 34);
        c->branches = vm_rand_range(4, 6);
        c->style = i & 1;
        c->phase = vm_rand_range(0, 255);
        c->col = coral_cols[i];
        c->tip = rgb_mix(coral_cols[i], 0xffffffu, 110);
    }

    /* 14 colorful procedural swimming fish */
    for (int i = 0; i < AQ_FISH; ++i) {
        AqFish *f = &g_aq.fish[i];
        const FishSpecies *sp = &aq_species[i];
        int dir = (i & 1) ? 1 : -1;
        f->x_fp = (40 + (i * 44) % 560) << 8;
        f->base_y = 48 + (i * 19) % 232;
        f->y_fp = f->base_y << 8;
        f->vx_fp = dir * vm_rand_range(120, 275);
        f->bob_amp = vm_rand_range(5, 15);
        f->bob_phase = vm_rand_range(0, 255);
        f->bob_speed = vm_rand_range(1, 3);
        f->size = sp->size;
        f->body_h = sp->body_h;
        f->tail_phase = vm_rand_range(0, 255);
        f->tail_speed = vm_rand_range(7, 13);
        f->depth = (i < 6) ? 0 : 1;
        f->pattern = sp->pattern;
        f->col_body = sp->body;
        f->col_accent = sp->accent;
        f->col_fin = sp->fin;
        f->col_glow = sp->glow;
    }

    /* 4 glowing bioluminescent jellyfish */
    static const unsigned j_bell[AQ_JELLIES] = { 0x22e8ffu, 0xff48c4u, 0xa855ffu, 0x38ffbau };
    static const unsigned j_core[AQ_JELLIES] = { 0xe0fcffu, 0xffd6f4u, 0xedd8ffu, 0xd8fff2u };
    static const unsigned j_halo[AQ_JELLIES] = { 0x06b6d4u, 0xdb2777u, 0x7c3aedu, 0x10b981u };
    static const int j_xs[AQ_JELLIES]        = { 130, 285, 455, 558 };
    static const int j_ys[AQ_JELLIES]        = { 118, 175, 102, 208 };
    for (int i = 0; i < AQ_JELLIES; ++i) {
        AqJelly *j = &g_aq.jellies[i];
        j->x_fp = j_xs[i] << 8;
        j->y_fp = j_ys[i] << 8;
        j->vx_fp = (i & 1) ? -34 : 38;
        j->vy_fp = -40;
        j->rx = 16 + (i % 2) * 4;
        j->ry = 12 + (i % 2) * 3;
        j->phase = i * 64;
        j->speed = 3;
        j->col_bell = j_bell[i];
        j->col_core = j_core[i];
        j->col_halo = j_halo[i];
    }

    /* 52 rising bubbles */
    for (int i = 0; i < AQ_BUBBLES; ++i) {
        AqBubble *b = &g_aq.bubbles[i];
        b->x_fp = vm_rand_range(16, AG_W - 16) << 8;
        b->y_fp = vm_rand_range(16, 340) << 8;
        b->rad = (i % 7 == 0) ? 4 : ((i % 3 == 0) ? 3 : ((i & 1) ? 2 : 1));
        b->vy_fp = 80 + b->rad * 42 + vm_rand_range(0, 45);
        b->phase = vm_rand_range(0, 255);
        b->amp = vm_rand_range(2, 6);
    }

    /* 44 twinkling bioluminescent plankton motes */
    static const unsigned p_cols[4] = { 0x22e8ffu, 0x5eead4u, 0xa855f7u, 0x38bdf8u };
    for (int i = 0; i < AQ_PLANKTON; ++i) {
        AqPlankton *p = &g_aq.plankton[i];
        p->x_fp = vm_rand_range(0, AG_W - 1) << 8;
        p->y_fp = vm_rand_range(20, 324) << 8;
        p->vx_fp = vm_rand_range(-28, 28);
        p->vy_fp = vm_rand_range(-22, 16);
        p->phase = vm_rand_range(0, 255);
        p->col = p_cols[i & 3];
    }
}

static void aq_step(unsigned dt_ms) {
    int mul = (int)dt_ms;
    if (mul < 4) mul = 4;

    /* Step 14 swimming fish */
    for (int i = 0; i < AQ_FISH; ++i) {
        AqFish *f = &g_aq.fish[i];
        f->x_fp += (f->vx_fp * mul) >> 4;
        f->bob_phase = (f->bob_phase + f->bob_speed) & 255;
        f->tail_phase = (f->tail_phase + f->tail_speed) & 255;
        int y_off = (vm_sin(f->bob_phase) * f->bob_amp) >> 8;
        f->y_fp = (f->base_y + y_off) << 8;

        int x = f->x_fp >> 8;
        if (f->vx_fp > 0 && x > AG_W + 38) {
            f->x_fp = -38 * 256;
            f->base_y = vm_rand_range(44, 286);
        } else if (f->vx_fp < 0 && x < -38) {
            f->x_fp = (AG_W + 38) * 256;
            f->base_y = vm_rand_range(44, 286);
        }
    }

    /* Step 4 glowing bioluminescent jellyfish with rhythmic bell propulsion */
    for (int i = 0; i < AQ_JELLIES; ++i) {
        AqJelly *j = &g_aq.jellies[i];
        j->phase = (j->phase + j->speed) & 255;
        int pulse = vm_sin(j->phase); /* -256..+256 */
        /* Rhythmic upward surge during bell contraction, graceful hang on relax */
        int thrust = (pulse > 0) ? -(pulse * 115) / 256 : (-pulse * 32) / 256;
        j->vy_fp = (j->vy_fp * 7 + (thrust - 16)) >> 3;
        int drift_x = j->vx_fp + ((vm_cos(j->phase >> 1) * 20) >> 8);
        j->x_fp += (drift_x * mul) >> 4;
        j->y_fp += (j->vy_fp * mul) >> 4;

        int x = j->x_fp >> 8;
        int y = j->y_fp >> 8;
        if (y < -42) {
            j->y_fp = 335 << 8;
            j->x_fp = vm_rand_range(60, AG_W - 60) << 8;
        } else if (y > 350) {
            j->y_fp = 260 << 8;
        }
        if (x < 36) j->vx_fp = ag_abs(j->vx_fp);
        if (x > AG_W - 36) j->vx_fp = -ag_abs(j->vx_fp);
    }

    /* Step 52 rising bubbles */
    for (int i = 0; i < AQ_BUBBLES; ++i) {
        AqBubble *b = &g_aq.bubbles[i];
        b->phase = (b->phase + 4) & 255;
        b->y_fp -= (b->vy_fp * mul) >> 4;
        b->x_fp += ((vm_sin(b->phase) * b->amp) >> 4);
        if ((b->y_fp >> 8) < 12) {
            int src_x = (i < 14) ? (g_aq.fish[i].x_fp >> 8) : vm_rand_range(20, AG_W - 20);
            int src_y = (i < 14) ? (g_aq.fish[i].y_fp >> 8) : vm_rand_range(312, 344);
            if (src_x < 14 || src_x > AG_W - 14) src_x = vm_rand_range(24, AG_W - 24);
            b->x_fp = src_x << 8;
            b->y_fp = src_y << 8;
            b->rad = vm_rand_range(1, 4);
            b->vy_fp = 84 + b->rad * 42 + vm_rand_range(0, 40);
        }
    }

    /* Step 44 twinkling bioluminescent plankton motes */
    for (int i = 0; i < AQ_PLANKTON; ++i) {
        AqPlankton *p = &g_aq.plankton[i];
        p->phase = (p->phase + 3) & 255;
        p->x_fp += (p->vx_fp * mul) >> 4;
        p->y_fp += (p->vy_fp * mul) >> 4;
        int x = p->x_fp >> 8;
        int y = p->y_fp >> 8;
        if (x < 0) p->x_fp = (AG_W - 1) << 8;
        if (x >= AG_W) p->x_fp = 0;
        if (y < 16) p->y_fp = 320 << 8;
        if (y > 324) p->y_fp = 18 << 8;
    }
}

static void aq_draw_kelp(const AqKelp *k, unsigned tick) {
    int prev_x = k->base_x;
    int prev_y = k->base_y;
    int t_ang = (int)((tick * (unsigned)k->speed) & 255u);
    int alpha = (k->depth == 0) ? 175 : 230;
    unsigned vein = (k->depth == 1) ? 0x38f8d4u : 0x168078u;

    for (int s = 1; s <= k->segs; ++s) {
        int sway_amp = (s * 14) / ag_max(k->segs, 1) + 2;
        int ang = (t_ang * 2 + k->phase + s * 19) & 255;
        int nx = k->base_x + ((vm_sin(ang) * sway_amp) >> 8);
        int ny = k->base_y - s * k->seg_h;

        /* Curved stem segment */
        draw_line_a(prev_x, prev_y, nx, ny, k->col_stem, alpha);
        draw_line_a(prev_x + 1, prev_y, nx + 1, ny, k->col_stem, alpha);

        /* Alternating curved kelp leaves along each joint */
        int side = (s & 1) ? 1 : -1;
        int leaf_len = 9 + ((k->segs - s) * 5) / ag_max(k->segs, 1);
        int lx = nx + side * leaf_len + ((vm_cos(ang) * 3) >> 8);
        int ly = ny - 3 + ((vm_sin(ang) * 2) >> 8);

        draw_line_a(nx, ny, lx, ly, k->col_leaf, alpha);
        draw_line_a(nx, ny + 1, lx, ly + 1, k->col_leaf, alpha);
        draw_line_a(nx, ny - 1, (nx + lx) >> 1, ly - 1, k->col_leaf, alpha - 30);
        if (k->depth == 1 && (s & 1)) {
            ag_px_a(lx, ly, vein, 160);
        }

        prev_x = nx;
        prev_y = ny;
    }
}

static void aq_draw_fish(const AqFish *f) {
    int cx = f->x_fp >> 8;
    int cy = f->y_fp >> 8;
    int dir = (f->vx_fp >= 0) ? 1 : -1;
    int sz = f->size;
    int bh = f->body_h;
    if (cx < -sz * 2 - 12 || cx > AG_W + sz * 2 + 12) return;

    int wag = (vm_sin(f->tail_phase) * 4) >> 8;
    int body_alpha = (f->depth == 0) ? 215 : 255;

    /* 1. Animated sweeping forked tail fin */
    int tail_base_x = cx - dir * (sz - 2);
    int tail_tip_x = cx - dir * (sz + sz / 2 + 4);
    int tail_spread = (bh * 5) / 4 + 2;
    ag_tri(tail_base_x, cy,
           tail_tip_x, cy - tail_spread + wag,
           tail_tip_x + dir * 3, cy + wag / 2,
           ag_blend(0x041a30u, f->col_fin, 200));
    ag_tri(tail_base_x, cy,
           tail_tip_x, cy + tail_spread + wag,
           tail_tip_x + dir * 3, cy + wag / 2,
           ag_blend(0x041a30u, f->col_fin, 185));

    /* 2. Dorsal & ventral fins */
    ag_tri(cx + dir * (sz / 4), cy - bh + 2,
           cx - dir * (sz / 2), cy - bh - (bh / 2) - 1,
           cx - dir * (sz - 3), cy - bh / 2 + 1,
           ag_blend(0x051f38u, f->col_fin, 175));
    ag_tri(cx - dir * (sz / 5), cy + bh - 2,
           cx - dir * (sz * 3 / 4), cy + bh + (bh / 3) + 1,
           cx - dir * (sz - 2), cy + bh / 2 - 1,
           ag_blend(0x051f38u, f->col_fin, 165));

    /* 3. Streamlined teardrop body with shading & species pattern */
    for (int dx = -sz; dx <= sz; ++dx) {
        int sx = cx + dx;
        if ((unsigned)sx >= (unsigned)AG_W) continue;
        /* u runs from -sz (tail) to +sz (nose) in fish-local coords */
        int u = dx * dir;
        /* Smooth teardrop profile: fuller toward nose, tapered toward tail */
        int norm = (u * 256) / sz; /* -256..+256 */
        int r_sq = 65536 - norm * norm;
        if (r_sq <= 0) continue;
        int half_h = (bh * (int)ag_isqrt((unsigned)r_sq)) >> 8;
        /* Slight extra taper on tail side */
        if (u < 0) half_h = (half_h * (256 + (u * 75) / sz)) >> 8;
        if (half_h < 1) half_h = 1;

        for (int dy = -half_h; dy <= half_h; ++dy) {
            int sy = cy + dy;
            if ((unsigned)sy >= (unsigned)AG_H) continue;

            /* Vertical cylindrical shading: lighter highlight on top, rich mid, soft belly */
            int v_pos = (dy * 128) / ag_max(half_h, 1); /* -128..+128 */
            unsigned col = f->col_body;
            if (v_pos < -36) {
                col = rgb_mix(col, 0xffffffu, (-v_pos - 36) / 2);
            } else if (v_pos > 48) {
                col = rgb_mix(col, 0x081828u, (v_pos - 48));
            }

            /* Apply species pattern */
            if (f->pattern == 0) {
                /* Vertical reef bands (clownfish, butterflyfish, idol) */
                int stripe = (u + sz) % 7;
                if (stripe == 2 || stripe == 3) col = f->col_accent;
                else if (stripe == 1 || stripe == 4) col = rgb_mix(col, 0x0c1420u, 90);
            } else if (f->pattern == 1) {
                /* Glowing bioluminescent lateral neon stripe */
                if (ag_abs(dy) <= 1 && u > -sz + 3 && u < sz - 2) {
                    col = f->col_glow;
                } else if (ag_abs(dy) == 2 && u > -sz + 4 && u < sz - 3) {
                    col = rgb_mix(col, f->col_accent, 140);
                }
            } else if (f->pattern == 2) {
                /* Bioluminescent spots / photophores */
                if (((u + 32) % 5 == 0) && ((dy + 16) % 4 == 0)) {
                    col = f->col_accent;
                }
            } else {
                /* Smooth horizontal gradient from head to tail */
                int gt = ((u + sz) * 256) / (sz * 2);
                col = rgb_mix(f->col_accent, col, gt);
            }

            if (body_alpha >= 255) ag_fb[sy * AG_W + sx] = col;
            else ag_px_a(sx, sy, col, body_alpha);
        }
    }

    /* 4. Subtle bioluminescent sheen & fluttering pectoral fin */
    int pec_y = cy + 1 + ((vm_sin(f->tail_phase + 64) * 2) >> 8);
    draw_line_a(cx + dir * 2, cy + 1, cx - dir * 3, pec_y + 2, f->col_fin, 170);
    draw_line_a(cx + dir * 2, cy + 2, cx - dir * 2, pec_y + 3, f->col_fin, 140);

    /* 5. Crisp eye with white sclera, dark pupil & glint */
    int eye_x = cx + dir * (sz * 5 / 9);
    int eye_y = cy - bh / 4;
    ag_fill_circle(eye_x, eye_y, 2, 0xf8fafcu);
    ag_px(eye_x + dir, eye_y, 0x050812u);
    ag_px(eye_x, eye_y, 0x050812u);
    ag_px(eye_x - dir, eye_y - 1, 0xffffffu);
}

static void aq_draw_jellyfish(const AqJelly *j, unsigned tick) {
    int cx = j->x_fp >> 8;
    int cy = j->y_fp >> 8;
    if (cy < -60 || cy > AG_H + 60) return;

    int pulse = vm_sin(j->phase); /* -256..+256 */
    /* Inverse squash-and-stretch during swimming propulsion */
    int rx = j->rx - (pulse * 3) / 256;
    int ry = j->ry + (pulse * 3) / 256;
    if (rx < 10) rx = 10;
    if (ry < 8) ry = 8;

    /* 1. Soft additive bioluminescent outer halo */
    draw_circle_add(cx, cy + 2, rx + 18, j->col_halo, 115);

    /* 2. 6 undulating translucent trailing tentacles + 2 frilly oral arms */
    for (int t = 0; t < 6; ++t) {
        int tx0 = cx - rx + 4 + (t * (rx * 2 - 8)) / 5;
        int ty0 = cy + 2;
        int segs = (t == 2 || t == 3) ? 11 : 8;
        int px = tx0, py = ty0;
        for (int s = 1; s <= segs; ++s) {
            int wave_a = (int)((tick * 5u + (unsigned)(j->phase + t * 37 - s * 22)) & 255u);
            int nx = tx0 + ((vm_sin(wave_a) * (3 + s)) >> 8);
            int ny = ty0 + s * 5;
            int fade = 210 - (s * 170) / segs;
            unsigned tcol = (t == 2 || t == 3) ? j->col_core : j->col_bell;
            draw_line_a(px, py, nx, ny, tcol, fade);
            if ((s & 1) && fade > 60) {
                px_add_s(nx, ny, j->col_core, fade);
            }
            px = nx;
            py = ny;
        }
    }

    /* 3. Translucent pulsing dome bell (upper semi-ellipse) */
    int ry2 = ry * ry;
    for (int dy = -ry; dy <= 2; ++dy) {
        int sy = cy + dy;
        if ((unsigned)sy >= (unsigned)AG_H) continue;
        int eff_dy = (dy > 0) ? 0 : dy;
        int rem = ry2 - eff_dy * eff_dy;
        if (rem < 0) continue;
        int half_w = (rx * (int)ag_isqrt((unsigned)(rem * 64))) / (ry * 8);
        int x0 = ag_max(cx - half_w, 0);
        int x1 = ag_min(cx + half_w, AG_W - 1);
        unsigned *row = ag_fb + sy * AG_W;
        for (int x = x0; x <= x1; ++x) {
            int dx = x - cx;
            int edge = (ag_abs(dx) * 256) / ag_max(half_w, 1); /* 0=center, 256=rim */
            unsigned c = rgb_mix(j->col_core, j->col_bell, edge);
            int a = 95 + (edge * 110) / 256;
            if (dy >= 0) {
                /* Bright scalloped bioluminescent bell margin */
                c = j->col_core;
                a = 210;
            }
            row[x] = ag_blend(row[x], c, a);
        }
    }

    /* 4. Glowing inner radial bioluminescent ribs & core */
    draw_ellipse_a(cx, cy - ry / 3, rx / 2, ry / 2, j->col_core, 110);
    for (int r = -2; r <= 2; ++r) {
        draw_line_a(cx, cy - ry + 2, cx + (r * rx) / 3, cy + 1, j->col_core, 125);
    }
}

static void aq_draw_coral(const AqCoral *c, unsigned tick) {
    int pulse = (vm_sin((int)((tick * 3u + (unsigned)c->phase) & 255u)) + 256) >> 1; /* 0..256 */
    if (c->style == 0) {
        /* Branching bioluminescent sea fan coral */
        for (int b = 0; b < c->branches; ++b) {
            int spread = -18 + (b * 36) / ag_max(c->branches - 1, 1);
            int sway = (vm_sin((int)((tick * 2u + (unsigned)(c->phase + b * 24)) & 255u)) * 3) >> 8;
            int mx = c->x + spread / 2 + sway / 2;
            int my = c->y - c->h / 2;
            int tx = c->x + spread + sway;
            int ty = c->y - c->h + ag_abs(spread) / 3;
            draw_line_a(c->x, c->y, mx, my, c->col, 210);
            draw_line_a(c->x + 1, c->y, mx + 1, my, c->col, 190);
            draw_line_a(mx, my, tx, ty, c->col, 220);
            draw_line_a(mx, my, tx + ((b & 1) ? 5 : -5), ty + 5, c->col, 190);
            draw_circle_add(tx, ty, 3, c->tip, 110 + (pulse >> 2));
        }
    } else {
        /* Pulsing sea anemone tuft */
        draw_ellipse_a(c->x, c->y, 10, 5, rgb_scale(c->col, 130), 210);
        for (int b = 0; b < 7; ++b) {
            int off = -12 + b * 4;
            int sway = (vm_sin((int)((tick * 4u + (unsigned)(c->phase + b * 18)) & 255u)) * 4) >> 8;
            int tx = c->x + off + sway;
            int ty = c->y - (c->h * 2 / 3) - ((b == 3) ? 5 : 0);
            draw_line_a(c->x + off / 2, c->y - 2, tx, ty, c->col, 215);
            ag_fill_circle(tx, ty, 1, c->tip);
            px_add_s(tx, ty, c->tip, 120 + (pulse >> 1));
        }
    }
}

static void aq_render(void) {
    unsigned t = g_app.tick;
    int pal = g_app.palette % PAL_COUNT;

    /* Subtle palette-harmonized ocean depth tint */
    unsigned top_c = (pal == 3) ? 0x0d1c48u : ((pal == 2) ? 0x0a293cu : 0x06304eu);
    unsigned mid_c = (pal == 3) ? 0x06102eu : 0x031830u;
    unsigned bot_c = 0x020916u;

    /* 1. Deep ocean vertical gradient */
    for (int y = 0; y < AG_H; ++y) {
        unsigned c = (y < 160) ? rgb_mix(top_c, mid_c, (y * 256) / 160)
                               : rgb_mix(mid_c, bot_c, ((y - 160) * 256) / (AG_H - 160));
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = c;
    }

    /* 2. Animated volumetric caustic sunbeams slanting from the surface */
    for (int beam = 0; beam < 5; ++beam) {
        int bx0 = 60 + beam * 124 + ((vm_sin((int)((t + (unsigned)beam * 48u) & 255u)) * 22) >> 8);
        int bw0 = 26 + (beam & 1) * 14;
        int pulse = 20 + ((vm_sin((int)((t * 2u + (unsigned)beam * 55u) & 255u)) + 256) >> 5);
        for (int y = 6; y < 290; y += 2) {
            int fade = ((290 - y) * pulse) / 290;
            if (fade <= 1) continue;
            int shift = (y * 28) / 100;
            int bw = bw0 + (y * 26) / 290;
            int x0 = ag_max(bx0 + shift - bw / 2, 0);
            int x1 = ag_min(bx0 + shift + bw / 2, AG_W - 1);
            unsigned ray_c = rgb_scale(0x38d8f8u, fade);
            for (int r = 0; r < 2 && y + r < AG_H; ++r) {
                unsigned *row = ag_fb + (y + r) * AG_W;
                for (int x = x0; x <= x1; ++x) {
                    row[x] = rgb_add(row[x], ray_c);
                }
            }
        }
    }

    /* 3. Shimmering surface water wave along y = 0..14 */
    for (int x = 0; x < AG_W; ++x) {
        int wy = 6 + ((vm_sin((x * 2 + (int)(t * 3u)) & 255) * 3) >> 8)
                   + ((vm_cos((x * 3 - (int)(t * 2u)) & 255) * 2) >> 8);
        for (int y = 0; y < wy; ++y) {
            ag_fb[y * AG_W + x] = rgb_mix(0x166084u, 0x38bdf8u, (y * 256) / ag_max(wy, 1));
        }
        ag_px_a(x, wy, 0xbae6fdu, 180);
        ag_px_a(x, wy + 1, 0x38bdf8u, 110);
    }

    /* 4. Far sandy seafloor ridge */
    for (int x = 0; x < AG_W; ++x) {
        int fy = g_aq.floor_far[x];
        for (int y = fy; y < AG_H; ++y) {
            ag_fb[y * AG_W + x] = (y == fy) ? 0x163d52u : 0x091f2eu;
        }
    }

    /* 5. Background kelp fronds + background swimming fish */
    for (int i = 0; i < AQ_KELP; ++i) {
        if (g_aq.kelp[i].depth == 0) aq_draw_kelp(&g_aq.kelp[i], t);
    }
    for (int i = 0; i < AQ_FISH; ++i) {
        if (g_aq.fish[i].depth == 0) aq_draw_fish(&g_aq.fish[i]);
    }

    /* 6. Twinkling bioluminescent plankton motes */
    for (int i = 0; i < AQ_PLANKTON; ++i) {
        const AqPlankton *p = &g_aq.plankton[i];
        int tw = (vm_sin(p->phase) + 256) >> 1; /* 0..256 */
        int px = p->x_fp >> 8;
        int py = p->y_fp >> 8;
        px_add_s(px, py, p->col, 90 + (tw >> 1));
        if (tw > 170) {
            px_add_s(px + 1, py, p->col, 80);
            px_add_s(px, py + 1, p->col, 80);
        }
    }

    /* 7. 4 Glowing bioluminescent jellyfish */
    for (int i = 0; i < AQ_JELLIES; ++i) {
        aq_draw_jellyfish(&g_aq.jellies[i], t);
    }

    /* 8. Near seafloor sand ridge, smooth boulders & bioluminescent corals */
    for (int x = 0; x < AG_W; ++x) {
        int ny = g_aq.floor_near[x];
        for (int y = ny; y < AG_H; ++y) {
            int depth_t = ((y - ny) * 256) / ag_max(AG_H - ny, 1);
            unsigned c = rgb_mix(0x163c4eu, 0x0a1e2cu, depth_t);
            if (((x * 13 + y * 7) & 31) == 0) c = rgb_add(c, 0x0a1a22u);
            ag_fb[y * AG_W + x] = c;
        }
        ag_px_a(x, ny, 0x2e7894u, 150);
    }

    /* Smooth dark ocean stones resting on sand */
    draw_ellipse_a(94, 342, 26, 12, 0x102838u, 240);
    draw_ellipse_a(230, 348, 32, 11, 0x0d2232u, 240);
    draw_ellipse_a(436, 344, 28, 12, 0x112b3cu, 240);
    draw_ellipse_a(566, 348, 24, 10, 0x0e2434u, 240);

    for (int i = 0; i < AQ_CORALS; ++i) {
        aq_draw_coral(&g_aq.corals[i], t);
    }

    /* 9. Foreground kelp fronds + foreground colorful fish */
    for (int i = 0; i < AQ_KELP; ++i) {
        if (g_aq.kelp[i].depth == 1) aq_draw_kelp(&g_aq.kelp[i], t);
    }
    for (int i = 0; i < AQ_FISH; ++i) {
        if (g_aq.fish[i].depth == 1) aq_draw_fish(&g_aq.fish[i]);
    }

    /* 10. 52 Rising wobbling bubbles with crisp specular highlights */
    for (int i = 0; i < AQ_BUBBLES; ++i) {
        const AqBubble *b = &g_aq.bubbles[i];
        int bx = b->x_fp >> 8;
        int by = b->y_fp >> 8;
        int r = b->rad;
        if (r <= 1) {
            ag_px_a(bx, by, 0xb8f4ffu, 200);
        } else {
            draw_circle_a(bx, by, r, 0x38bdf8u, 52);
            ag_circle(bx, by, r, 0x7dd3fcu);
            ag_px(bx - r / 2, by - r / 2, 0xffffffu);
        }
    }
}

/* ============================================================================
 * 6. MODE 3 — Cozy Fireplace (Cellular Fire, Glowing Logs & Lit Stone Bricks)
 * ============================================================================ */

static void fp_build_palette(void) {
    for (int i = 0; i < 256; ++i) {
        unsigned c;
        if (i < 28) {
            c = rgb_mix(0x000000u, 0x260400u, (i * 256) / 28);
        } else if (i < 84) {
            c = rgb_mix(0x260400u, 0xb81800u, ((i - 28) * 256) / 56);
        } else if (i < 156) {
            c = rgb_mix(0xb81800u, 0xff6c08u, ((i - 84) * 256) / 72);
        } else if (i < 214) {
            c = rgb_mix(0xff6c08u, 0xffe24cu, ((i - 156) * 256) / 58);
        } else {
            c = rgb_mix(0xffe24cu, 0xfffff2u, ((i - 214) * 256) / 42);
        }
        g_fp.pal[i] = c;
    }
}

static void fp_spawn_spark(FpSpark *sp, int init_spread) {
    sp->x_fp = vm_rand_range(FP_BOX_X + 46, FP_BOX_X + FP_BOX_W - 46) << 8;
    if (init_spread) {
        sp->y_fp = vm_rand_range(40, 290) << 8;
    } else {
        sp->y_fp = vm_rand_range(248, 296) << 8;
    }
    sp->vx_fp = vm_rand_range(-90, 90);
    sp->vy_fp = -vm_rand_range(120, 320);
    sp->max_life = vm_rand_range(40, 115);
    sp->life = init_spread ? vm_rand_range(10, sp->max_life) : sp->max_life;
    sp->phase = vm_rand_range(0, 255);
    sp->bright = vm_rand_range(175, 255);
}

static void fp_init(void) {
    vu_memset(&g_fp, 0, sizeof(g_fp));
    fp_build_palette();
    g_fp.fire_glow = 215;

    for (int i = 0; i < FP_COALS; ++i) {
        FpCoal *c = &g_fp.coals[i];
        c->x = FP_BOX_X + 36 + (i * (FP_BOX_W - 72)) / FP_COALS + vm_rand_range(-6, 6);
        c->y = 286 + (i % 3) * 6 + vm_rand_range(-2, 2);
        c->rx = vm_rand_range(7, 15);
        c->ry = vm_rand_range(4, 7);
        c->phase = vm_rand_range(0, 255);
        c->speed = vm_rand_range(2, 5);
    }

    for (int i = 0; i < FP_SPARKS; ++i) {
        fp_spawn_spark(&g_fp.sparks[i], 1);
    }

    /* Warm up cellular flame simulation so frame 1 is already roaring! */
    for (int w = 0; w < 65; ++w) {
        unsigned t = (unsigned)w;
        int sway = (vm_sin((int)((t * 3u) & 255u)) * 5) >> 8;
        for (int x = 18; x < FP_W - 18; ++x) {
            int dx = ag_abs(x - FP_W / 2);
            int base = 248 - (dx * 155) / (FP_W / 2);
            int wave = (vm_sin((x * 7 + (int)(t * 6u)) & 255) * 28) >> 8;
            int hot = ag_clamp(base + wave + vm_rand_range(-34, 34), 0, 255);
            g_fp.heat[FP_H - 1][x] = (unsigned char)hot;
            g_fp.heat[FP_H - 2][x] = (unsigned char)ag_clamp(hot - 6, 0, 255);
        }
        for (int y = 0; y < FP_H - 2; ++y) {
            for (int x = 1; x < FP_W - 1; ++x) {
                int sx = ag_clamp(x + ((int)(vm_rand() % 3u) - 1) + (sway >> 2), 1, FP_W - 2);
                int sum = (int)g_fp.heat[y + 1][sx]
                        + (int)g_fp.heat[y + 1][x]
                        + (int)g_fp.heat[y + 1][ag_clamp(x + 1, 0, FP_W - 1)]
                        + (int)g_fp.heat[y + 2][x];
                int avg = sum >> 2;
                int edge_cool = (ag_abs(x - FP_W / 2) * 5) / (FP_W / 2);
                int cool = (int)(vm_rand() % 4u) + 1 + edge_cool;
                avg -= cool;
                if (avg < 0) avg = 0;
                g_fp.heat[y][x] = (unsigned char)avg;
            }
        }
    }
}

static void fp_step(unsigned dt_ms) {
    unsigned t = g_app.tick;
    int mul = (int)dt_ms;
    if (mul < 4) mul = 4;

    /* Dynamic hearth glow flicker & gentle flame breeze sway */
    int fl1 = vm_sin((int)((t * 7u) & 255u));
    int fl2 = vm_cos((int)((t * 13u + 41u) & 255u));
    int fl3 = vm_sin((int)((t * 19u + 97u) & 255u));
    g_fp.fire_glow = ag_clamp(208 + ((fl1 * 18 + fl2 * 12 + fl3 * 8) >> 8), 160, 255);
    g_fp.fire_sway = (vm_sin((int)((t * 3u) & 255u)) * 12) >> 8;

    /* 1. Seed roaring hearth heat along coal bed & burning log crowns */
    for (int x = 0; x < FP_W; ++x) {
        int dx = ag_abs(x - FP_W / 2);
        if (dx > FP_W / 2 - 14) {
            g_fp.heat[FP_H - 1][x] = 0;
            g_fp.heat[FP_H - 2][x] = 0;
            continue;
        }
        int profile = 254 - (dx * 170) / (FP_W / 2);
        int tongues = ((vm_sin((x * 6 + (int)(t * 7u)) & 255) * 32) >> 8)
                    + ((vm_cos((x * 11 - (int)(t * 9u)) & 255) * 24) >> 8);
        int hot = ag_clamp(profile + tongues + vm_rand_range(-38, 42), 0, 255);
        g_fp.heat[FP_H - 1][x] = (unsigned char)hot;
        g_fp.heat[FP_H - 2][x] = (unsigned char)ag_clamp(hot - 4, 0, 255);
    }

    /* Extra ember heat rising directly off the stacked glowing logs (row ~92..100) */
    for (int x = 36; x < FP_W - 36; ++x) {
        if ((vm_rand() & 7u) == 0u) {
            int dx = ag_abs(x - FP_W / 2);
            int boost = 235 - dx;
            if (boost > 140) {
                int ly = FP_H - 16 - ((FP_W / 2 - dx) >> 4);
                if (ly >= 2 && ly < FP_H - 2 && (int)g_fp.heat[ly][x] < boost) {
                    g_fp.heat[ly][x] = (unsigned char)boost;
                }
            }
        }
    }

    /* 2. Propagate cellular plasma flames upward with turbulent convection */
    int wind = g_fp.fire_sway >> 2;
    for (int y = 0; y < FP_H - 2; ++y) {
        /* More horizontal curl higher up */
        int row_wind = ((FP_H - y) > 55) ? ((vm_sin((y * 3 + (int)(t * 5u)) & 255) * 2) >> 8) : 0;
        for (int x = 1; x < FP_W - 1; ++x) {
            int jitter = (int)(vm_rand() % 3u) - 1;
            int sx = ag_clamp(x + jitter + ((y & 3) == 0 ? wind : 0) + row_wind, 1, FP_W - 2);
            int sum = (int)g_fp.heat[y + 1][sx]
                    + (int)g_fp.heat[y + 1][x - 1]
                    + (int)g_fp.heat[y + 1][x + 1]
                    + (int)g_fp.heat[y + 2][sx];
            int avg = sum >> 2;
            int dx = ag_abs(x - FP_W / 2);
            int edge_cool = (dx * 5) / (FP_W / 2);
            int cool = (int)(vm_rand() % 4u) + 1 + edge_cool;
            avg -= cool;
            if (avg < 0) avg = 0;
            g_fp.heat[y][x] = (unsigned char)avg;
        }
    }

    /* 3. Step drifting sparks & glowing embers */
    for (int i = 0; i < FP_SPARKS; ++i) {
        FpSpark *sp = &g_fp.sparks[i];
        sp->phase = (sp->phase + 7) & 255;
        int eddy = (vm_sin(sp->phase) * 75) >> 8;
        sp->vx_fp = (sp->vx_fp * 15 + eddy + g_fp.fire_sway * 8) >> 4;
        sp->x_fp += (sp->vx_fp * mul) >> 4;
        sp->y_fp += (sp->vy_fp * mul) >> 4;
        --sp->life;
        int sy = sp->y_fp >> 8;
        if (sp->life <= 0 || sy < 14) {
            fp_spawn_spark(sp, 0);
        }
    }
}

/* Deterministic stone mineral color hash */
static unsigned fp_brick_base_color(int bx, int by, int inner) {
    unsigned h = (unsigned)(bx * 73856093) ^ (unsigned)(by * 19349663);
    h ^= h >> 13;
    int v = (int)(h & 31u) - 16;
    if (inner) {
        /* Dark soot-baked firebricks inside firebox */
        return ag_rgb(42 + v / 2, 27 + v / 3, 21 + v / 3);
    }
    /* Rustic granite/sandstone chimney surround */
    int warm = (int)((h >> 5) & 15u);
    return ag_rgb(64 + v + warm / 2, 54 + v + warm / 3, 48 + v);
}

static void fp_draw_lit_brick(int x, int y, int w, int h, int bx, int by,
                              int inner, int fire_cx, int fire_cy, int glow) {
    if (w <= 2 || h <= 2) return;
    int cx = x + w / 2;
    int cy = y + h / 2;
    int dx = cx - fire_cx;
    int dy = cy - fire_cy;
    unsigned d2 = (unsigned)(dx * dx + dy * dy);
    int dist = (int)ag_isqrt(d2);

    /* Compute warm firelight illumination intensity (0..256) */
    int max_r = inner ? 270 : 340;
    int light = 0;
    if (dist < max_r) {
        int f = ((max_r - dist) * 256) / max_r;
        light = (f * f * glow) >> 16;
        if (inner) light = ag_min(255, light + 36);
    }

    unsigned base = fp_brick_base_color(bx, by, inner);
    unsigned fire_tint = inner ? 0xff6a12u : 0xff8c2cu;
    unsigned face = rgb_mix(base, fire_tint, (light * (inner ? 180 : 145)) >> 8);
    unsigned mortar = rgb_mix(0x0c0a0cu, 0x3a1808u, light >> 2);

    /* Mortar outline + stone face */
    ag_rect(x, y, w, h, mortar);
    ag_rect(x + 1, y + 1, w - 2, h - 2, face);

    /* Beveled stone edges catching warm firelight from the facing side! */
    unsigned hi = rgb_mix(face, 0xffbe68u, ag_min(210, 48 + (light * 3) / 4));
    unsigned lo = rgb_scale(face, 145);

    /* Edge facing the fire gets brightest specular rim */
    if (dx < -40) {
        /* Left pillar: right edge faces fire */
        ag_rect(x + w - 2, y + 1, 1, h - 2, hi);
        ag_rect(x + 1, y + 1, w - 2, 1, rgb_mix(face, hi, 110));
        ag_rect(x + 1, y + h - 2, w - 2, 1, lo);
    } else if (dx > 40) {
        /* Right pillar: left edge faces fire */
        ag_rect(x + 1, y + 1, 1, h - 2, hi);
        ag_rect(x + 1, y + 1, w - 2, 1, rgb_mix(face, hi, 110));
        ag_rect(x + 1, y + h - 2, w - 2, 1, lo);
    } else {
        /* Arch / inner back / hearth: bottom or top edge faces fire */
        if (dy < 0) {
            ag_rect(x + 1, y + h - 2, w - 2, 1, hi);
            ag_rect(x + 1, y + 1, w - 2, 1, lo);
        } else {
            ag_rect(x + 1, y + 1, w - 2, 1, hi);
            ag_rect(x + 1, y + h - 2, w - 2, 1, lo);
        }
    }
}

/* Draw a charred oak log with glowing ember underside & pulsing bark cracks */
static void fp_draw_log(int x0, int y0, int x1, int y1, int rad, unsigned tick, int seed) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int steps = ag_max(ag_abs(dx), ag_abs(dy));
    if (steps < 1) steps = 1;
    int pulse = (vm_sin((int)((tick * 5u + (unsigned)seed * 37u) & 255u)) + 256) >> 1; /* 0..256 */

    for (int s = 0; s <= steps; ++s) {
        int lx = x0 + (dx * s) / steps;
        int ly = y0 + (dy * s) / steps;
        for (int oy = -rad; oy <= rad; ++oy) {
            int py = ly + oy;
            if ((unsigned)py >= (unsigned)AG_H || (unsigned)lx >= (unsigned)AG_W) continue;
            /* Cylindrical oak bark shading: dark charred top, hot glowing orange-red belly */
            unsigned col;
            if (oy > rad / 2) {
                int hot = ((oy - rad / 2) * 256) / ag_max(rad - rad / 2, 1);
                unsigned ember = rgb_mix(0x9a1c04u, 0xff7814u, (pulse * 180) >> 8);
                col = rgb_mix(0x2c170eu, ember, (hot * 220) >> 8);
            } else if (oy < -rad / 2) {
                col = 0x1e110cu;
            } else {
                int bark = ((s * 5 + oy * 11 + seed * 19) & 15);
                col = (bark < 4) ? 0x22120cu : ((bark < 11) ? 0x361e14u : 0x47281au);
            }
            /* Pulsing glowing ember fissures running along the charred wood */
            int crack = ((s + ((vm_sin((s * 7 + seed * 31) & 255) * 3) >> 8)) % 19);
            if (crack == 0 && oy >= -rad / 3 && oy <= rad - 2) {
                col = rgb_mix(0xd83204u, 0xffb824u, pulse);
            } else if (oy == rad / 2 && ((s + seed * 7) % 11) < 3) {
                col = rgb_mix(0xe04406u, 0xffd040u, pulse);
            }
            ag_fb[py * AG_W + lx] = col;
        }
    }

    /* Cut glowing log end-caps with concentric bark rings */
    draw_ellipse_a(x0, y0, rad / 2 + 2, rad, 0x3b2216u, 255);
    draw_ellipse_a(x0, y0, rad / 3 + 1, rad - 3, 0x563220u, 255);
    ag_circle(x0, y0, rad - 2, rgb_mix(0x882408u, 0xff7010u, pulse >> 1));

    draw_ellipse_a(x1, y1, rad / 2 + 2, rad, 0x341e14u, 255);
    draw_ellipse_a(x1, y1, rad / 3 + 1, rad - 3, 0x4c2c1cu, 255);
}

static void fp_render(void) {
    unsigned t = g_app.tick;
    int glow = g_fp.fire_glow;
    int fire_cx = 320 + g_fp.fire_sway;
    int fire_cy = 232;

    /* 1. Fill dark mortar background */
    ag_clear(0x0b090bu);

    /* 2. Inner soot-stained firebrick back wall (illuminated dynamically!) */
    int ibw = 36, ibh = 18;
    for (int row = 0; row < 14; ++row) {
        int y = FP_BOX_Y + row * ibh;
        if (y >= FP_BOX_Y + FP_BOX_H) break;
        int h = ag_min(ibh, FP_BOX_Y + FP_BOX_H - y);
        int off = (row & 1) ? -(ibw / 2) : 0;
        for (int col = 0; col < 13; ++col) {
            int x = FP_BOX_X + off + col * ibw;
            int x0 = ag_max(x, FP_BOX_X);
            int x1 = ag_min(x + ibw, FP_BOX_X + FP_BOX_W);
            if (x1 > x0) {
                fp_draw_lit_brick(x0, y, x1 - x0, h, col + 40, row + 20, 1,
                                  fire_cx, fire_cy, glow);
            }
        }
    }

    /* Subtle dark firebox shadow vignette around inner back corners */
    ag_rect_a(FP_BOX_X, FP_BOX_Y, FP_BOX_W, 24, 0x050304u, 110);
    ag_rect_a(FP_BOX_X, FP_BOX_Y, 18, FP_BOX_H, 0x050304u, 90);
    ag_rect_a(FP_BOX_X + FP_BOX_W - 18, FP_BOX_Y, 18, FP_BOX_H, 0x050304u, 90);

    /* 3. Glowing hearth ember coal bed underneath the logs */
    draw_ellipse_a(320, 296, 165, 22, 0x240a04u, 230);
    draw_circle_add(320, 286, 145, 0xc83804u, (glow * 120) >> 8);
    for (int i = 0; i < FP_COALS; ++i) {
        const FpCoal *c = &g_fp.coals[i];
        int p = (vm_sin((int)((t * (unsigned)c->speed + (unsigned)c->phase) & 255u)) + 256) >> 1;
        unsigned col = rgb_mix(0x5a1004u, 0xff620cu, (p * glow) >> 8);
        draw_ellipse_a(c->x, c->y, c->rx, c->ry, col, 245);
        if (p > 170) {
            draw_ellipse_a(c->x, c->y - 1, c->rx / 2, ag_max(c->ry / 2, 1), 0xffcc40u, 180);
        }
    }

    /* 4. Three stacked charred glowing oak logs */
    fp_draw_log(192, 276, 354, 248, 12, t, 1); /* Back-left angled log */
    fp_draw_log(448, 276, 286, 246, 12, t, 2); /* Back-right crossing log */
    fp_draw_log(212, 282, 428, 280, 14, t, 3); /* Heavy front hearth log */

    /* 5. Roaring cellular plasma flames composited smoothly over the logs & firebox */
    for (int y = 0; y < FP_H; ++y) {
        int sy = FP_BOX_Y + y * 2;
        unsigned *r0 = ag_fb + sy * AG_W;
        unsigned *r1 = ag_fb + (sy + 1) * AG_W;
        for (int x = 0; x < FP_W; ++x) {
            int v = (int)g_fp.heat[y][x];
            if (v < 22) continue;
            unsigned fc = g_fp.pal[v];
            int sx = FP_BOX_X + x * 2;
            /* Lower region partially blends behind/around front log; flames roar brightly! */
            int a = (v < 90) ? ((v - 22) * 210) / 68 : 230;
            if (y > 96 && x > 48 && x < FP_W - 48) {
                /* Let glowing front log silhouette shine through near base while licking flames glow */
                a = (a * 165) >> 8;
            }
            if (v > 145) {
                r0[sx]     = rgb_add(ag_blend(r0[sx], fc, a), rgb_scale(fc, 64));
                r0[sx + 1] = rgb_add(ag_blend(r0[sx + 1], fc, a), rgb_scale(fc, 64));
                r1[sx]     = rgb_add(ag_blend(r1[sx], fc, a), rgb_scale(fc, 64));
                r1[sx + 1] = rgb_add(ag_blend(r1[sx + 1], fc, a), rgb_scale(fc, 64));
            } else {
                r0[sx]     = ag_blend(r0[sx], fc, a);
                r0[sx + 1] = ag_blend(r0[sx + 1], fc, a);
                r1[sx]     = ag_blend(r1[sx], fc, a);
                r1[sx + 1] = ag_blend(r1[sx + 1], fc, a);
            }
        }
    }

    /* 6. Wrought-iron fireplace grate & andiron finials catching warm fire rim light */
    unsigned iron = 0x161418u;
    unsigned iron_rim = rgb_mix(0x3a2016u, 0xff8c28u, glow >> 1);
    ag_rect(176, 294, 288, 5, iron);
    ag_rect(176, 294, 288, 1, iron_rim);
    for (int bar = 0; bar < 5; ++bar) {
        int bx = 200 + bar * 60;
        ag_rect(bx, 272, 4, 26, iron);
        ag_rect(bx + ((bx < 320) ? 3 : 0), 272, 1, 24, iron_rim);
    }
    /* Twin wrought-iron andiron posts with brass/iron sphere finials */
    for (int side = 0; side < 2; ++side) {
        int ax = (side == 0) ? 168 : 472;
        ag_rect(ax - 3, 250, 6, 56, iron);
        ag_rect(ax + (side == 0 ? 2 : -3), 250, 1, 56, iron_rim);
        ag_fill_circle(ax, 246, 7, iron);
        ag_fill_circle(ax + (side == 0 ? 2 : -2), 245, 3, iron_rim);
    }

    /* 7. Surrounding stone brick chimney pillars & lintel arch (dynamically lit!) */
    int bw = 46, bh = 24;
    /* Left stone pillar: x = 0..122, y = 22..308 */
    for (int row = 0; row < 12; ++row) {
        int y = 22 + row * bh;
        int h = ag_min(bh, 308 - y);
        if (h <= 0) break;
        int off = (row & 1) ? -(bw / 2) : 0;
        for (int col = 0; col < 4; ++col) {
            int x0 = ag_max(off + col * bw, 0);
            int x1 = ag_min(off + (col + 1) * bw, FP_BOX_X);
            if (x1 > x0) {
                fp_draw_lit_brick(x0, y, x1 - x0, h, col, row, 0, fire_cx, fire_cy, glow);
            }
        }
    }
    /* Right stone pillar: x = 518..640, y = 22..308 */
    for (int row = 0; row < 12; ++row) {
        int y = 22 + row * bh;
        int h = ag_min(bh, 308 - y);
        if (h <= 0) break;
        int off = (row & 1) ? -(bw / 2) : 0;
        for (int col = 0; col < 4; ++col) {
            int x0 = ag_max(FP_BOX_X + FP_BOX_W + off + col * bw, FP_BOX_X + FP_BOX_W);
            int x1 = ag_min(FP_BOX_X + FP_BOX_W + off + (col + 1) * bw, AG_W);
            if (x1 > x0) {
                fp_draw_lit_brick(x0, y, x1 - x0, h, col + 10, row, 0, fire_cx, fire_cy, glow);
            }
        }
    }
    /* Upper stone hearth arch / lintel across firebox: x = 122..518, y = 22..72 */
    for (int row = 0; row < 2; ++row) {
        int y = 22 + row * 25;
        int h = 25;
        int off = (row & 1) ? 20 : 0;
        for (int col = 0; col < 10; ++col) {
            int x0 = ag_max(FP_BOX_X - off + col * 44, FP_BOX_X);
            int x1 = ag_min(FP_BOX_X - off + (col + 1) * 44, FP_BOX_X + FP_BOX_W);
            if (x1 > x0) {
                fp_draw_lit_brick(x0, y, x1 - x0, h, col + 20, row + 30, 0,
                                  fire_cx, fire_cy, glow);
            }
        }
    }
    /* Vaulted keystone bevel blocks at upper left & right corners of firebox */
    ag_tri(FP_BOX_X, FP_BOX_Y, FP_BOX_X + 24, FP_BOX_Y, FP_BOX_X, FP_BOX_Y + 24,
           rgb_mix(0x3a2a24u, 0xff8024u, glow >> 2));
    ag_tri(FP_BOX_X + FP_BOX_W, FP_BOX_Y, FP_BOX_X + FP_BOX_W - 24, FP_BOX_Y,
           FP_BOX_X + FP_BOX_W, FP_BOX_Y + 24,
           rgb_mix(0x3a2a24u, 0xff8024u, glow >> 2));

    /* 8. Heavy cut stone hearth apron floor (y = 308..360) with warm fire glow pool */
    for (int row = 0; row < 2; ++row) {
        int y = 308 + row * 26;
        int off = (row & 1) ? 44 : 0;
        for (int col = 0; col < 8; ++col) {
            int x0 = ag_max(-off + col * 92, 0);
            int x1 = ag_min(-off + (col + 1) * 92, AG_W);
            if (x1 > x0) {
                fp_draw_lit_brick(x0, y, x1 - x0, 26, col + 60, row + 50, 0,
                                  fire_cx, 286, glow);
            }
        }
    }
    /* Shimmering warm firelight pool cast across the hearth floor */
    draw_circle_add(fire_cx, 316, 155, 0xff6e14u, (glow * 72) >> 8);

    /* 9. Rustic dark walnut mantelpiece timber beam along y = 0..22 */
    for (int y = 0; y < 22; ++y) {
        int shade = (y < 16) ? (220 - y * 4) : (255 - (22 - y) * 18);
        unsigned wood = rgb_scale(0x4a2a18u, shade);
        if (y >= 18) {
            /* Warm orange firelight bouncing onto underside of wooden mantel! */
            wood = rgb_mix(wood, 0xff8424u, ((y - 17) * glow) >> 4);
        }
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) {
            int grain = ((vm_sin((x / 3 + y * 9) & 255) * 10) >> 8);
            row[x] = (grain > 3) ? rgb_add(wood, 0x070402u) : wood;
        }
    }
    ag_rect(0, 21, AG_W, 1, 0x120906u);

    /* 10. Drifting glowing sparks illuminating firebox & stone bricks! */
    for (int i = 0; i < FP_SPARKS; ++i) {
        const FpSpark *sp = &g_fp.sparks[i];
        int sx = sp->x_fp >> 8;
        int sy = sp->y_fp >> 8;
        int frac = (sp->life * 256) / ag_max(sp->max_life, 1); /* 256=new -> 0=dying */
        unsigned core = (frac > 170) ? 0xffffccu : ((frac > 90) ? 0xffa824u : 0xd83808u);
        int lum = (frac * sp->bright) >> 8;

        /* Warm additive glow halo cast onto nearby bricks & flames */
        if (lum > 90) {
            draw_circle_add(sx, sy, (lum > 180) ? 8 : 5, 0xff6a10u, lum >> 1);
        }
        /* Rising spark streak */
        int px = sx - (sp->vx_fp >> 7);
        int py = sy - (sp->vy_fp >> 7);
        draw_line_add(px, py, sx, sy, rgb_scale(core, lum));
        px_add(sx, sy, rgb_scale(0xffffffu, lum));
    }
}

/* ============================================================================
 * 7. MODE 4 — Galactic Clock (3D Warp Starfield, Flip-Clock & Constellation Ring)
 * ============================================================================ */

static void clk_spawn_star(ClkStar *st, int init_z) {
    /* Spread across 3D cone avoiding dead-center singularity */
    int x = vm_rand_range(-14000, 14000);
    int y = vm_rand_range(-9000, 9000);
    if (ag_abs(x) < 900 && ag_abs(y) < 900) {
        x = (x >= 0) ? 1400 : -1400;
    }
    st->x = x;
    st->y = y;
    st->z = init_z ? vm_rand_range(24, 512) : vm_rand_range(440, 512);
    st->prev_z = st->z;

    static const unsigned star_cols[6] = {
        0xffffffu, 0xbae6fdu, 0x7dd3fcu, 0xc4b5fdu, 0xfef08au, 0xe0f2feu
    };
    st->col = star_cols[vm_rand() % 6u];
}

static void clk_init(void) {
    vu_memset(&g_clk, 0, sizeof(g_clk));
    for (int i = 0; i < CLK_STARS; ++i) {
        clk_spawn_star(&g_clk.stars[i], 1);
    }
    for (int i = 0; i < 6; ++i) {
        g_clk.prev_digits[i] = -1;
        g_clk.flip_ms[i] = 0;
    }
    g_clk.sim_clock_ms = (12u * 3600u + 34u * 60u + 56u) * 1000u + 420u;
    g_clk.use_sim_clock = 0;
}

static void clk_step(unsigned dt_ms) {
    int warp_step = (int)((dt_ms * 5u) >> 4);
    if (warp_step < 3) warp_step = 3;

    for (int i = 0; i < CLK_STARS; ++i) {
        ClkStar *st = &g_clk.stars[i];
        st->prev_z = st->z;
        st->z -= warp_step;
        if (st->z <= 14) {
            clk_spawn_star(st, 0);
        }
    }

    g_clk.ring_angle = (g_clk.ring_angle + 1) % 3600;
    g_clk.sim_clock_ms += dt_ms;

    for (int i = 0; i < 6; ++i) {
        if (g_clk.flip_ms[i] > (int)dt_ms) g_clk.flip_ms[i] -= (int)dt_ms;
        else g_clk.flip_ms[i] = 0;
    }
}

/* Crisp beveled 7-segment neon digit renderer (40 x 72 px inside a 56 x 96 flip tile) */
static const unsigned char seg7_mask[10] = {
    0x3fu, /* 0: A B C D E F */
    0x06u, /* 1: B C */
    0x5bu, /* 2: A B D E G */
    0x4fu, /* 3: A B C D G */
    0x66u, /* 4: B C F G */
    0x6du, /* 5: A C D F G */
    0x7du, /* 6: A C D E F G */
    0x07u, /* 7: A B C */
    0x7fu, /* 8: A B C D E F G */
    0x6fu  /* 9: A B C D F G */
};

static void clk_draw_hseg(int x, int y, int len, int thick, unsigned body,
                          unsigned core, unsigned glow, int lit) {
    int half = thick / 2;
    if (!lit) {
        for (int dy = -half; dy <= half; ++dy) {
            int inset = ag_abs(dy);
            ag_rect_a(x + inset, y + dy, len - inset * 2, 1, 0x16223au, 150);
        }
        return;
    }
    /* Soft outer neon bloom */
    ag_rect_a(x - 1, y - half - 2, len + 2, thick + 4, glow, 48);
    ag_rect_a(x, y - half - 1, len, thick + 2, glow, 82);
    /* Crisp beveled neon segment body */
    for (int dy = -half; dy <= half; ++dy) {
        int inset = ag_abs(dy);
        ag_rect(x + inset, y + dy, len - inset * 2, 1, body);
    }
    /* White-hot inner filament */
    ag_rect(x + half, y - 1, len - half * 2, 2, core);
}

static void clk_draw_vseg(int x, int y, int len, int thick, unsigned body,
                          unsigned core, unsigned glow, int lit) {
    int half = thick / 2;
    if (!lit) {
        for (int dx = -half; dx <= half; ++dx) {
            int inset = ag_abs(dx);
            ag_rect_a(x + dx, y + inset, 1, len - inset * 2, 0x16223au, 150);
        }
        return;
    }
    ag_rect_a(x - half - 2, y - 1, thick + 4, len + 2, glow, 48);
    ag_rect_a(x - half - 1, y, thick + 2, len, glow, 82);
    for (int dx = -half; dx <= half; ++dx) {
        int inset = ag_abs(dx);
        ag_rect(x + dx, y + inset, 1, len - inset * 2, body);
    }
    ag_rect(x - 1, y + half, 2, len - half * 2, core);
}

static void clk_draw_flip_tile(int tx, int ty, int digit, int flip_rem,
                               unsigned neon, unsigned core, unsigned glow) {
    const int tw = 56, th = 96;
    int flash = (flip_rem * 256) / 180;
    if (flash > 256) flash = 256;

    /* Translucent obsidian glass flip-clock tile */
    ag_rect_a(tx, ty, tw, th, 0x050914u, 212);
    /* Glossy top-half split-flap sheen */
    ag_rect_a(tx + 1, ty + 1, tw - 2, th / 2 - 2, 0x14223cu, 72 + (flash >> 2));
    /* Neon perimeter frame (pulses brighter on digit flip) */
    unsigned bd = rgb_mix(rgb_scale(neon, 145), 0xffffffu, flash >> 1);
    ag_frame(tx, ty, tw, th, bd);
    ag_rect_a(tx + 2, ty + 1, tw - 4, 1, core, 90 + (flash >> 1));

    /* Giant crisp 7-segment neon digit centered inside tile */
    int gx = tx + 8;
    int gy = ty + 12;
    int hlen = 34;
    int vlen = 30;
    int thick = 6;
    unsigned char mask = seg7_mask[digit % 10];
    unsigned lit_body = rgb_mix(neon, 0xffffffu, flash >> 2);

    /* A: top, B: upper-right, C: lower-right, D: bottom, E: lower-left, F: upper-left, G: mid */
    clk_draw_hseg(gx + 3,  gy + 3,            hlen, thick, lit_body, core, glow, (mask & 0x01u) != 0);
    clk_draw_vseg(gx + 37, gy + 5,            vlen, thick, lit_body, core, glow, (mask & 0x02u) != 0);
    clk_draw_vseg(gx + 37, gy + 38,           vlen, thick, lit_body, core, glow, (mask & 0x04u) != 0);
    clk_draw_hseg(gx + 3,  gy + 70,           hlen, thick, lit_body, core, glow, (mask & 0x08u) != 0);
    clk_draw_vseg(gx + 3,  gy + 38,           vlen, thick, lit_body, core, glow, (mask & 0x10u) != 0);
    clk_draw_vseg(gx + 3,  gy + 5,            vlen, thick, lit_body, core, glow, (mask & 0x20u) != 0);
    clk_draw_hseg(gx + 3,  gy + 36,           hlen, thick, lit_body, core, glow, (mask & 0x40u) != 0);

    /* Split-flap mechanical center hinge gap & metallic side pins */
    ag_rect(tx + 1, ty + th / 2 - 1, tw - 2, 2, 0x02040au);
    ag_rect(tx - 1, ty + th / 2 - 4, 3, 8, bd);
    ag_rect(tx + tw - 2, ty + th / 2 - 4, 3, 8, bd);

    /* Brief flip-shutter gleam sweeping down from center hinge */
    if (flip_rem > 0) {
        int flap_h = ((180 - flip_rem) * (th / 2 - 2)) / 180;
        ag_rect_a(tx + 2, ty + th / 2 + 1, tw - 4, ag_max(2, flap_h / 2), neon, flash >> 1);
    }
}

/* Project a point on the 3D tilted orbiting constellation ellipse */
static void clk_ring_point(int deg, int rx, int ry, int tilt_deg, int *ox, int *oy, int *oz) {
    int cx = 320, cy = 178;
    int ca = ag_cos256(deg);
    int sa = ag_sin256(deg);
    int ex = (ca * rx) >> 8;
    int ey = (sa * ry) >> 8;
    int ct = ag_cos256(tilt_deg);
    int st = ag_sin256(tilt_deg);
    *ox = cx + ((ex * ct - ey * st) >> 8);
    *oy = cy + ((ex * st + ey * ct) >> 8);
    *oz = sa; /* -256 = far back, +256 = front */
}

static void clk_draw_ring_half(int front_pass, int tilt_deg, int base_deg,
                               int comet_deg, unsigned neon, unsigned accent) {
    const int rx = 286, ry = 144;

    /* 1. Delicate orbital track & 60 astrolabe degree ticks */
    int prev_x = 0, prev_y = 0, prev_valid = 0;
    for (int i = 0; i <= 60; ++i) {
        int deg = (i * 6 + base_deg / 3) % 360;
        int x, y, z;
        clk_ring_point(deg, rx, ry, tilt_deg, &x, &y, &z);
        int is_front = (z >= 0);
        if (is_front == front_pass) {
            int depth_a = front_pass ? (95 + (z * 95) / 256) : (40 + ((z + 256) * 45) / 256);
            if (prev_valid) {
                draw_line_a(prev_x, prev_y, x, y, neon, depth_a);
            }
            /* Radial astrolabe tick marks */
            int tx, ty, tz;
            int tick_in = (i % 5 == 0) ? 14 : 6;
            clk_ring_point(deg, rx - tick_in, ry - (tick_in >> 1), tilt_deg, &tx, &ty, &tz);
            draw_line_a(tx, ty, x, y, (i % 5 == 0) ? accent : neon,
                        (i % 5 == 0) ? ag_min(220, depth_a + 55) : depth_a);
            prev_valid = 1;
        } else {
            prev_valid = 0;
        }
        prev_x = x;
        prev_y = y;
    }

    /* 2. 12 Orbiting Constellation Star Nodes + Shimmering Asterism Bridges */
    int nx[CLK_RING_NODES], ny[CLK_RING_NODES], nz[CLK_RING_NODES];
    for (int i = 0; i < CLK_RING_NODES; ++i) {
        int deg = (i * 30 + base_deg) % 360;
        int r_jitter = (i & 1) ? 10 : -8;
        clk_ring_point(deg, rx + r_jitter, ry + (r_jitter >> 1), tilt_deg,
                       &nx[i], &ny[i], &nz[i]);
    }

    for (int i = 0; i < CLK_RING_NODES; ++i) {
        int j = (i + 1) % CLK_RING_NODES;
        int avg_z = (nz[i] + nz[j]) >> 1;
        if ((avg_z >= 0) == front_pass) {
            int la = front_pass ? 130 : 62;
            draw_line_a(nx[i], ny[i], nx[j], ny[j], accent, la);
            /* Subtle secondary constellation chord triangle */
            if ((i & 1) == 0) {
                int ax, ay, az;
                int mdeg = (i * 30 + 15 + base_deg) % 360;
                clk_ring_point(mdeg, rx - 24, ry - 12, tilt_deg, &ax, &ay, &az);
                draw_line_a(nx[i], ny[i], ax, ay, neon, la >> 1);
                draw_line_a(nx[j], ny[j], ax, ay, neon, la >> 1);
                px_add(ax, ay, 0xffffffu);
            }
        }
    }

    for (int i = 0; i < CLK_RING_NODES; ++i) {
        if ((nz[i] >= 0) == front_pass) {
            int arm = front_pass ? (4 + ((nz[i] > 140) ? 2 : 0)) : 2;
            unsigned ncol = (i % 3 == 0) ? 0xfef08au : ((i & 1) ? 0xffffffu : neon);
            draw_glow_star(nx[i], ny[i], arm, ncol, accent);
        }
    }

    /* 3. Live Seconds Orbiting Comet with 14-segment stardust tail */
    int prev_cx = 0, prev_cy = 0;
    for (int k = CLK_COMET_TAIL; k >= 0; --k) {
        int d = (comet_deg - k * 3 + 720) % 360;
        int cx, cy, cz;
        clk_ring_point(d, rx + 4, ry + 2, tilt_deg, &cx, &cy, &cz);
        if (k < CLK_COMET_TAIL && ((cz >= 0) == front_pass)) {
            int lum = 256 - (k * 235) / CLK_COMET_TAIL;
            unsigned tc = rgb_mix(accent, 0xffffffu, lum >> 1);
            draw_line_add(prev_cx, prev_cy, cx, cy, rgb_scale(tc, lum));
        }
        if (k == 0 && ((cz >= 0) == front_pass)) {
            draw_glow_star(cx, cy, 6, 0xffffffu, 0xfacc15u);
        }
        prev_cx = cx;
        prev_cy = cy;
    }
}

static void clk_render(void) {
    unsigned t = g_app.tick;
    int pal = g_app.palette % PAL_COUNT;

    /* Theme-harmonized Galactic Neon palette (defaulting to Electric Cyan on pal 0/1) */
    unsigned neon, core, glow, accent;
    if (pal == 0) {
        neon = 0x22e8ffu; core = 0xecfeffu; glow = 0x0284c7u; accent = 0xa855f7u;
    } else if (pal == 1) {
        neon = 0x38bdf8u; core = 0xf0f9ffu; glow = 0x2563ebu; accent = 0xf43f9eu;
    } else if (pal == 2) {
        neon = 0xffbe28u; core = 0xfffbe6u; glow = 0xd97706u; accent = 0xf43f5eu;
    } else {
        neon = 0xd86cffu; core = 0xfcf2ffu; glow = 0x9333eau; accent = 0x22e8ffu;
    }

    /* 1. Deep-space cosmic gradient */
    for (int y = 0; y < AG_H; ++y) {
        int dist_c = ag_abs(y - AG_H / 2);
        int f = 256 - (dist_c * 256) / (AG_H / 2);
        unsigned row_c = rgb_mix(0x02030au, 0x080c22u, f);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = row_c;
    }

    /* 2. Soft drifting deep-space nebula clouds */
    int neb1_x = 170 + ((vm_sin((int)((t >> 1) & 255u)) * 32) >> 8);
    int neb1_y = 115 + ((vm_cos((int)((t >> 1) & 255u)) * 18) >> 8);
    int neb2_x = 475 - ((vm_sin((int)((t >> 1) & 255u)) * 30) >> 8);
    int neb2_y = 248 + ((vm_sin((int)(((t >> 1) + 64u) & 255u)) * 16) >> 8);
    draw_circle_add(neb1_x, neb1_y, 115, accent, 42);
    draw_circle_add(neb2_x, neb2_y, 108, glow, 44);

    /* 3. 3D Warp Starfield with radial light streaks */
    int cam_ox = (vm_sin((int)((t >> 1) & 255u)) * 18) >> 8;
    int cam_oy = (vm_cos((int)((t >> 1) & 255u)) * 10) >> 8;
    int vcx = 320 + cam_ox;
    int vcy = 178 + cam_oy;

    for (int i = 0; i < CLK_STARS; ++i) {
        const ClkStar *st = &g_clk.stars[i];
        int sx = vcx + (st->x * 11) / (st->z * 2);
        int sy = vcy + (st->y * 11) / (st->z * 2);
        int px = vcx + (st->x * 11) / (st->prev_z * 2);
        int py = vcy + (st->y * 11) / (st->prev_z * 2);

        if ((unsigned)sx >= (unsigned)AG_W && (unsigned)px >= (unsigned)AG_W) continue;
        if ((unsigned)sy >= (unsigned)AG_H && (unsigned)py >= (unsigned)AG_H) continue;
        if (ag_abs(sx - px) > 96 || ag_abs(sy - py) > 96) continue;

        int bright = ag_clamp(256 - (st->z >> 1), 36, 256);
        unsigned sc = rgb_scale(st->col, bright);
        draw_line_add(px, py, sx, sy, sc);
        if (st->z < 160) {
            px_add(sx, sy, 0xffffffu);
            px_add(sx + 1, sy, sc);
            px_add(sx, sy + 1, sc);
        }
        if (st->z < 75) {
            px_add_s(sx - 1, sy, sc, 160);
            px_add_s(sx + 2, sy, sc, 160);
            px_add_s(sx, sy - 1, sc, 160);
            px_add_s(sx, sy + 2, sc, 160);
        }
    }

    /* 4. Live Uptime Clock Readout Calculation */
    unsigned ms_now = g_clk.use_sim_clock ? g_clk.sim_clock_ms : (unsigned)vibe_clock_ms();
    unsigned total_sec = ms_now / 1000u;
    unsigned ms_part = ms_now % 1000u;
    int hrs  = (int)((total_sec / 3600u) % 100u);
    int mins = (int)((total_sec / 60u) % 60u);
    int secs = (int)(total_sec % 60u);

    int digits[6];
    digits[0] = hrs / 10;
    digits[1] = hrs % 10;
    digits[2] = mins / 10;
    digits[3] = mins % 10;
    digits[4] = secs / 10;
    digits[5] = secs % 10;

    for (int i = 0; i < 6; ++i) {
        if (g_clk.prev_digits[i] >= 0 && g_clk.prev_digits[i] != digits[i]) {
            g_clk.flip_ms[i] = 180;
        }
        g_clk.prev_digits[i] = digits[i];
    }

    int tilt_deg = (ag_sin256((int)((t >> 1) % 360u)) * 12) >> 8;
    int base_deg = (g_clk.ring_angle / 3) % 360;
    int comet_deg = (int)((((unsigned)secs * 1000u + ms_part) * 360u) / 60000u + 270u) % 360;

    /* 5. Back half of 3D Orbiting Constellation Ring (passes behind the clock!) */
    clk_draw_ring_half(0, tilt_deg, base_deg, comet_deg, neon, accent);

    /* 6. Giant Neon Flip-Clock Tiles (HH : MM : SS) — centered symmetrically */
    static const int tile_xs[6] = { 107, 169, 261, 323, 415, 477 };
    const int tile_y = 128;

    /* Subtle cosmic aura behind the clock unit */
    draw_circle_add(320, 176, 130, glow, 52);

    for (int i = 0; i < 6; ++i) {
        clk_draw_flip_tile(tile_xs[i], tile_y, digits[i], g_clk.flip_ms[i], neon, core, glow);
    }

    /* Pulsing neon colons synced to half-second heartbeat */
    int colon_pulse = (ms_part < 500u) ? 255 : (255 - (int)((ms_part - 500u) * 160u / 500u));
    unsigned c_col = rgb_scale(neon, colon_pulse);
    unsigned c_core = rgb_scale(core, colon_pulse);
    static const int colon_xs[2] = { 243, 397 };
    for (int c = 0; c < 2; ++c) {
        int cx = colon_xs[c];
        draw_circle_add(cx, tile_y + 30, 10, glow, colon_pulse >> 1);
        draw_circle_add(cx, tile_y + 66, 10, glow, colon_pulse >> 1);
        ag_fill_circle(cx, tile_y + 30, 4, c_col);
        ag_fill_circle(cx, tile_y + 66, 4, c_col);
        ag_fill_circle(cx, tile_y + 30, 2, c_core);
        ag_fill_circle(cx, tile_y + 66, 2, c_core);
    }

    /* 7. Sub-readout Telemetry Strip & Sweeping Millisecond Bar */
    const int bar_x = 156, bar_y = 234, bar_w = 328;
    ag_rect_a(bar_x, bar_y, bar_w, 5, 0x0b1224u, 200);
    ag_frame(bar_x, bar_y, bar_w, 5, rgb_scale(neon, 120));
    int fill_w = (int)((ms_part * (unsigned)(bar_w - 2)) / 1000u);
    if (fill_w > 0) {
        ag_grad_h(bar_x + 1, bar_y + 1, fill_w, 3, accent, neon);
        px_add(bar_x + 1 + fill_w, bar_y + 2, 0xffffffu);
    }

    char info[64];
    ag_scpy(info, "VIBEOS GALACTIC UPTIME  T+", (int)sizeof(info));
    sappend_2d(info, (int)sizeof(info), hrs);
    sappend(info, (int)sizeof(info), ":");
    sappend_2d(info, (int)sizeof(info), mins);
    sappend(info, (int)sizeof(info), ":");
    sappend_2d(info, (int)sizeof(info), secs);
    sappend(info, (int)sizeof(info), ".");
    sappend_3d(info, (int)sizeof(info), (int)ms_part);

    int iw = ag_slen(info) * 6;
    ag_rect_a(320 - iw / 2 - 8, 245, iw + 16, 15, 0x060b18u, 170);
    ag_text(320 - iw / 2, 249, info, core);

    /* 8. Front half of 3D Orbiting Constellation Ring */
    clk_draw_ring_half(1, tilt_deg, base_deg, comet_deg, neon, accent);
}

/* ============================================================================
 * 8. MODE 5 — Audio-Reactive Visualizer (vibe_audio_bus_peak + Harmonic Fallback)
 * ============================================================================ */

static const char *const au_bus_tags[AU_BUSES + 1] = {
    "MUS", "SFX", "DMS", "SYS", "SYN", "NAT", "MST"
};

static const unsigned au_bus_cols[AU_BUSES + 1] = {
    0x38bdf8u, /* Music    */
    0xf97316u, /* DOOM SFX */
    0xec4899u, /* DOOM Mus */
    0x22c55eu, /* System   */
    0xa855f7u, /* Synth    */
    0x14b8a6u, /* Native   */
    0xfacc15u  /* Master   */
};

static void au_init(void) {
    vu_memset(&g_au, 0, sizeof(g_au));
    g_au.peak_scale = 100;
    g_au.fallback_mix = 256;
    g_au.quiet_ms = 600;
}

/* Optional gentle audition chord triggered explicitly by key 't' or HUD button */
static void au_trigger_test_chord(void) {
    static const unsigned chords[4][3] = {
        { 262u, 330u, 392u }, /* C major */
        { 220u, 262u, 330u }, /* A minor */
        { 175u, 220u, 262u }, /* F major */
        { 196u, 247u, 294u }  /* G major */
    };
    int idx = g_au.chord_step++ & 3;
    (void)vibe_audio_synth(0u, 4u, 0u, chords[idx][0], 72u, 520u);
    (void)vibe_audio_synth(1u, 4u, 3u, chords[idx][1], 66u, 520u);
    (void)vibe_audio_synth(2u, 0u, 0u, chords[idx][2], 62u, 520u);
    vm_set_toast("Synth chord pulsed -> live audio peaks!", 1200);
}

static void au_step(unsigned dt_ms, int poll_hw) {
    unsigned t = g_app.tick;
    int max_raw = 0;

    if (poll_hw) {
        /* Query all 6 per-app kernel audio buses (0..5) + master (255) */
        for (int b = 0; b <= AU_BUSES; ++b) {
            unsigned bus_id = (b < AU_BUSES) ? (unsigned)b : AU_MASTER_BUS;
            long prc = vibe_audio_bus_peak(bus_id);
            int pl = 0, pr = 0;
            if (prc >= 0) {
                unsigned pv = (unsigned)prc;
                pl = (int)(pv & 0xffu);
                pr = (int)((pv >> 8) & 0xffu);
            }
            if (pl > 100 || pr > 100) g_au.peak_scale = 255;
            int scale = (g_au.peak_scale > 0) ? g_au.peak_scale : 100;
            int nl = ag_clamp((pl * 1000) / scale, 0, 1000);
            int nr = ag_clamp((pr * 1000) / scale, 0, 1000);
            if (nl > max_raw) max_raw = nl;
            if (nr > max_raw) max_raw = nr;

            /* Fast attack, smooth studio release */
            int fall = ag_max((int)dt_ms * 2, 16);
            g_au.bus_l[b] = (nl >= g_au.bus_l[b]) ? nl : ag_max(nl, g_au.bus_l[b] - fall);
            g_au.bus_r[b] = (nr >= g_au.bus_r[b]) ? nr : ag_max(nr, g_au.bus_r[b] - fall);
        }
    }

    /* Crossfade smoothly between Live Kernel Audio and Animated Harmonic Fallback */
    if (max_raw > 14) {
        g_au.live_active = 1;
        g_au.quiet_ms = 0;
        g_au.fallback_mix = ag_max(0, g_au.fallback_mix - 48);
    } else {
        g_au.quiet_ms += (int)dt_ms;
        if (g_au.quiet_ms > 380) {
            g_au.live_active = 0;
            g_au.fallback_mix = ag_min(256, g_au.fallback_mix + 10);
        }
    }

    /* Animated harmonic fallback levels (musical 120 BPM bass + synth chords + shimmer) */
    int beat_ph = (int)((t * 4u) & 255u);
    int kick = (beat_ph < 72) ? (256 - (beat_ph * 256) / 72) : 0;
    kick = (kick * kick) >> 8; /* punchy exponential bass kick */

    int synth_l = 320 + kick * 2 + ((vm_sin((int)((t * 3u) & 255u)) * 180) >> 8);
    int synth_r = 320 + kick * 2 + ((vm_cos((int)((t * 3u + 22u) & 255u)) * 180) >> 8);
    int live_m = (g_au.bus_l[AU_BUSES] + g_au.bus_r[AU_BUSES]) >> 1;
    int fall_m = ag_clamp((synth_l + synth_r) >> 1, 0, 1000);
    int tgt_master = (live_m * (256 - g_au.fallback_mix) + fall_m * g_au.fallback_mix) >> 8;
    g_au.master_energy = (g_au.master_energy * 3 + tgt_master) >> 2;

    /* Compute 32 center-out stereo mirrored spectrum bands & physics bouncing caps */
    for (int b = 0; b < AU_BANDS; ++b) {
        /* Distance from center (0 = sub-bass heart, 15 = sparkling treble wings) */
        int is_right = (b >= 16);
        int dist = is_right ? (b - 16) : (15 - b); /* 0..15 */

        /* 1. Live kernel audio band target from the 6 buses + master */
        int live_val = 0;
        {
            int bus_idx = (dist * AU_BUSES) / 16; /* 0..5 */
            int bus_lvl = is_right ? g_au.bus_r[bus_idx] : g_au.bus_l[bus_idx];
            int mst_lvl = is_right ? g_au.bus_r[AU_BUSES] : g_au.bus_l[AU_BUSES];
            int neighbor = is_right ? g_au.bus_r[(bus_idx + 1) % AU_BUSES]
                                    : g_au.bus_l[(bus_idx + 1) % AU_BUSES];
            /* Combine bus energy + master bass weight + gentle harmonic ripple */
            int ripple = (vm_sin((int)((t * 5u + (unsigned)dist * 21u) & 255u)) * 110) >> 8;
            int bass_boost = (16 - dist) * 14;
            live_val = (bus_lvl * 5 + neighbor * 2 + mst_lvl * 4) / 11;
            if (live_val > 12) {
                live_val = ag_clamp(live_val + ((live_val * (ripple + bass_boost)) >> 10), 0, 1000);
            }
        }

        /* 2. Animated harmonic fallback spectrum target (lush multi-harmonic waves) */
        int harm_val = 0;
        {
            int w1 = (vm_sin((int)((t * 3u + (unsigned)dist * 17u + (is_right ? 18u : 0u)) & 255u)) + 256) >> 1;
            int w2 = (vm_cos((int)((t * 5u - (unsigned)dist * 29u) & 255u)) + 256) >> 1;
            int w3 = (vm_sin((int)((t * 9u + (unsigned)dist * 43u) & 255u)) + 256) >> 1;
            int bass_env = ((16 - dist) * kick * 3) >> 4;
            int mid_env  = (w1 * 320 + w2 * 220 + w3 * 120) >> 8;
            int taper    = 256 - (dist * 9);
            harm_val = ag_clamp(((bass_env + mid_env) * taper) >> 8, 45, 980);
        }

        int combined = (live_val * (256 - g_au.fallback_mix) + harm_val * g_au.fallback_mix) >> 8;
        int tgt_fp = ((combined * AU_BAR_MAX_H) / 1000) << 8;

        /* Responsive bar rise, silky release */
        int prev_h = g_au.bar_h[b];
        if (tgt_fp > prev_h) {
            g_au.bar_h[b] = prev_h + ((tgt_fp - prev_h) * 3) / 4;
        } else {
            g_au.bar_h[b] = prev_h - ag_max((prev_h - tgt_fp) >> 3, 180);
            if (g_au.bar_h[b] < 0) g_au.bar_h[b] = 0;
        }

        /* Bouncing gravity peak caps! */
        int surge = g_au.bar_h[b] - prev_h;
        if (g_au.bar_h[b] >= g_au.cap_y[b]) {
            g_au.cap_y[b] = g_au.bar_h[b];
            /* Launch cap slightly upward on strong transient punch! */
            int kick_v = ag_clamp(surge >> 2, 0, 520);
            if (kick_v > g_au.cap_vy[b]) g_au.cap_vy[b] = kick_v;
            g_au.cap_hold[b] = 7;
        } else {
            if (g_au.cap_vy[b] > 0) {
                /* Rising on bounce impulse */
                g_au.cap_y[b] += g_au.cap_vy[b];
                g_au.cap_vy[b] -= 62;
                if (g_au.cap_y[b] > ((AU_BAR_MAX_H + 14) << 8)) {
                    g_au.cap_y[b] = (AU_BAR_MAX_H + 14) << 8;
                    g_au.cap_vy[b] = 0;
                }
            } else if (g_au.cap_hold[b] > 0) {
                --g_au.cap_hold[b];
            } else {
                /* Gravity fall */
                g_au.cap_vy[b] -= 34;
                if (g_au.cap_vy[b] < -950) g_au.cap_vy[b] = -950;
                g_au.cap_y[b] += g_au.cap_vy[b];
                if (g_au.cap_y[b] < g_au.bar_h[b]) {
                    g_au.cap_y[b] = g_au.bar_h[b];
                    g_au.cap_vy[b] = 0;
                }
            }
        }
    }
}

/* Evaluate smooth glowing ribbon height at screen x using spectrum + harmonic waves */
static int au_ribbon_y(int x, int ribbon_idx, unsigned tick) {
    int bi = ag_clamp(((x - 16) * AU_BANDS) / (AG_W - 32), 0, AU_BANDS - 1);
    int b_next = ag_min(bi + 1, AU_BANDS - 1);
    int e = ((g_au.bar_h[bi] + g_au.bar_h[b_next]) >> 9); /* 0..146 */
    int freq = (ribbon_idx == 0) ? 2 : ((ribbon_idx == 1) ? 3 : 4);
    int spd  = (ribbon_idx == 0) ? 3 : ((ribbon_idx == 1) ? -5 : 7);
    int phase = (x * freq / 4 + (int)(tick * (unsigned)(spd + 16))) & 255;
    int wave = (vm_sin(phase) * (16 + e / 3)) >> 8;
    int base = AU_HORIZON_Y - 22 - ribbon_idx * 18 - (e * (4 + ribbon_idx)) / 9;
    return ag_clamp(base + wave, 36, AU_HORIZON_Y - 4);
}

static void au_render(void) {
    unsigned t = g_app.tick;
    int pal = g_app.palette % PAL_COUNT;

    /* 1. Deep neon studio backdrop + subtle perspective reflection floor */
    for (int y = 0; y < AG_H; ++y) {
        unsigned c;
        if (y < AU_HORIZON_Y) {
            c = rgb_mix(0x050712u, 0x100b26u, (y * 256) / AU_HORIZON_Y);
        } else {
            c = rgb_mix(0x130c2cu, 0x04060du, ((y - AU_HORIZON_Y) * 256) / (AG_H - AU_HORIZON_Y));
        }
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = c;
    }

    /* Subtle perspective cyber-grid lines on the reflective horizon floor */
    for (int gy = 1; gy <= 6; ++gy) {
        int y = AU_HORIZON_Y + gy * gy * 3 + 4;
        if (y < AG_H) ag_rect_a(0, y, AG_W, 1, 0x2e2460u, 90);
    }
    for (int gx = -6; gx <= 6; ++gx) {
        int x0 = 320 + gx * 36;
        int x1 = 320 + gx * 98;
        draw_line_a(x0, AU_HORIZON_Y, x1, AG_H - 1, 0x2a2058u, 72);
    }

    /* 2. Reactive central energy aura pulsing with Master audio peak */
    int aura_r = 76 + (g_au.master_energy * 84) / 1000;
    int aura_s = 50 + (g_au.master_energy * 85) / 1000;
    unsigned aura_c = (pal == 0) ? 0x0ea5e9u : ((pal == 2) ? 0xf59e0bu : 0xa855f7u);
    draw_circle_add(320, AU_HORIZON_Y - 40, aura_r, aura_c, aura_s);
    draw_circle_add(320, AU_HORIZON_Y - 12, aura_r / 2 + 24, 0xf43f9eu, aura_s >> 1);

    /* 3. Three layered glowing neon spectrum ribbons (upper + mirrored lower!) */
    static const unsigned rib_cols[3] = { 0xa855f7u, 0xf43f9eu, 0x22e8ffu };
    for (int r = 0; r < 3; ++r) {
        unsigned rcol = rib_cols[r];
        unsigned rcore = rgb_mix(rcol, 0xffffffu, 120);
        int px = 0;
        int py = au_ribbon_y(0, r, t);
        for (int x = 4; x < AG_W; x += 4) {
            int ny = au_ribbon_y(x, r, t);
            /* Soft vertical ribbon veil down toward horizon */
            int mid_y = (py + ny) >> 1;
            int vh = AU_HORIZON_Y - mid_y;
            if (vh > 0) {
                ag_rect_a(x - 3, mid_y, 4, ag_min(vh, 22), rcol, 24 + r * 6);
            }
            /* Luminous neon ribbon stroke */
            draw_line_add(px, py, x, ny, rcore);
            draw_line_add(px, py + 1, x, ny + 1, rgb_scale(rcol, 150));
            /* Mirrored ribbon shimmer below horizon */
            int my0 = AU_HORIZON_Y + ((AU_HORIZON_Y - py) >> 1);
            int my1 = AU_HORIZON_Y + ((AU_HORIZON_Y - ny) >> 1);
            draw_line_a(px, my0, x, my1, rcol, 62);
            px = x;
            py = ny;
        }
    }

    /* 4. 32 Mirrored Neon Spectrum Bars + Bouncing Physics Peak Caps */
    const int bar_w = 15;
    const int bar_pitch = 19;
    const int bar_x0 = 18;
    int hue_shift = (pal == 0) ? 185 : ((pal == 1) ? 195 : ((pal == 2) ? 20 : 270));

    for (int b = 0; b < AU_BANDS; ++b) {
        int bx = bar_x0 + b * bar_pitch;
        int h = g_au.bar_h[b] >> 8;
        int cap = g_au.cap_y[b] >> 8;
        int dist = (b >= 16) ? (b - 16) : (15 - b); /* 0 = center bass, 15 = edge treble */

        /* Hue flows symmetrically outward from center */
        int base_hue = (hue_shift + dist * 9 + (int)((t >> 2) % 360u)) % 360;
        unsigned c_bot = ag_hsv((base_hue + 24) % 360, 235, 195);
        unsigned c_top = ag_hsv((base_hue + 330) % 360, 225, 255);

        /* Upper segmented neon LED spectrum bar */
        if (h > 2) {
            for (int seg_y = 0; seg_y < h; seg_y += 4) {
                int sh = ag_min(3, h - seg_y);
                int frac = (seg_y * 256) / AU_BAR_MAX_H;
                unsigned seg_c = rgb_mix(c_bot, c_top, ag_min(256, frac + 30));
                if (seg_y > (AU_BAR_MAX_H * 3) / 4) {
                    seg_c = rgb_mix(seg_c, 0xffffffu, 105);
                }
                int sy = AU_HORIZON_Y - seg_y - sh;
                ag_rect(bx, sy, bar_w, sh, seg_c);
                /* Crisp neon center highlight inside each LED segment */
                ag_rect_a(bx + 2, sy, bar_w - 4, 1, 0xffffffu, 95);
            }
            /* Subtle top bloom on hot peaking bars */
            if (h > 70) {
                draw_circle_add(bx + bar_w / 2, AU_HORIZON_Y - h, 14, c_top, 70);
            }
        }

        /* Bouncing white-hot Peak Cap */
        if (cap > 3) {
            int cy = AU_HORIZON_Y - cap - 3;
            if (cy >= 28 && cy < AU_HORIZON_Y - 2) {
                ag_rect_a(bx - 1, cy - 1, bar_w + 2, 5, c_top, 95);
                ag_rect(bx, cy, bar_w, 3, 0xf8fcffu);
                ag_rect(bx, cy + 2, bar_w, 1, c_top);
            }
        }

        /* Translucent Mirrored Glass Reflection below Horizon */
        int refl_h = (h * 48) / 100;
        if (refl_h > 1) {
            for (int ry = 0; ry < refl_h; ry += 4) {
                int sh = ag_min(3, refl_h - ry);
                int fade = ((refl_h - ry) * 115) / ag_max(refl_h, 1);
                int wobble = (vm_sin((ry * 8 + (int)(t * 5u) + b * 11) & 255) * 2) >> 8;
                int frac = (ry * 256) / ag_max(AU_BAR_MAX_H / 2, 1);
                unsigned rc = rgb_mix(c_bot, c_top, ag_min(256, frac));
                ag_rect_a(bx + wobble, AU_HORIZON_Y + 2 + ry, bar_w, sh, rc, fade);
            }
        }
        /* Reflected bouncing peak cap shimmer */
        int rcap = (cap * 48) / 100;
        if (rcap > 2 && AU_HORIZON_Y + 2 + rcap < AG_H - 36) {
            ag_rect_a(bx, AU_HORIZON_Y + 2 + rcap, bar_w, 2, c_top, 85);
        }
    }

    /* 5. Glowing Neon Horizon Baseline */
    int hglow = 150 + (g_au.master_energy * 105) / 1000;
    ag_rect_a(0, AU_HORIZON_Y - 1, AG_W, 4, 0x38bdf8u, hglow >> 1);
    ag_rect(0, AU_HORIZON_Y, AG_W, 2, rgb_mix(0x38bdf8u, 0xffffffu, hglow >> 1));

    /* 6. Live Kernel Audio Bus Telemetry Strip (MUS SFX DMS SYS SYN NAT MST) */
    const int strip_y = 296;
    const int card_w = 64, card_gap = 6;
    const int strip_x0 = 18;
    for (int b = 0; b <= AU_BUSES; ++b) {
        int cx = strip_x0 + b * (card_w + card_gap);
        ag_rect_a(cx, strip_y, card_w, 24, 0x070b16u, 195);
        ag_frame(cx, strip_y, card_w, 24, rgb_scale(au_bus_cols[b], 130));
        ag_text(cx + 4, strip_y + 3, au_bus_tags[b], au_bus_cols[b]);

        /* Display live kernel bus peak (or gentle harmonic activity indicator) */
        int lv = g_au.bus_l[b];
        int rv = g_au.bus_r[b];
        if (!g_au.live_active && g_au.fallback_mix > 160) {
            int idx = (b * 2) % 16;
            lv = (g_au.bar_h[15 - idx] >> 8) * 1000 / AU_BAR_MAX_H;
            rv = (g_au.bar_h[16 + idx] >> 8) * 1000 / AU_BAR_MAX_H;
        }
        int wl = (lv * (card_w - 8)) / 1000;
        int wr = (rv * (card_w - 8)) / 1000;
        ag_rect(cx + 4, strip_y + 13, card_w - 8, 3, 0x131b2eu);
        ag_rect(cx + 4, strip_y + 18, card_w - 8, 3, 0x131b2eu);
        if (wl > 0) ag_rect(cx + 4, strip_y + 13, wl, 3, au_bus_cols[b]);
        if (wr > 0) ag_rect(cx + 4, strip_y + 18, wr, 3, rgb_mix(au_bus_cols[b], 0xffffffu, 64));
    }

    /* Live vs Harmonic status pill on right of bus strip */
    const int sx = strip_x0 + (AU_BUSES + 1) * (card_w + card_gap) + 6;
    const int sw = AG_W - sx - 18;
    unsigned st_col = g_au.live_active ? 0x22c55eu : 0xa855f7u;
    ag_rect_a(sx, strip_y, sw, 24, 0x070b16u, 200);
    ag_frame(sx, strip_y, sw, 24, st_col);
    ag_fill_circle(sx + 9, strip_y + 8, 3, st_col);
    ag_text(sx + 16, strip_y + 4, g_au.live_active ? "LIVE AUDIO" : "HARMONIC", st_col);
    ag_text(sx + 6, strip_y + 14, "[T] CHORD TEST", 0x94a3b8u);
}

/* ============================================================================
 * 9. Mode Switching, Smooth Transition, Glass HUD & BMP Snapshot Export
 * ============================================================================ */

static void vm_switch_mode(int next_mode) {
    next_mode = ((next_mode % MODE_COUNT) + MODE_COUNT) % MODE_COUNT;
    if (next_mode == g_app.mode) return;
    g_app.prev_mode = g_app.mode;
    g_app.mode = next_mode;
    g_app.transition_ms = TRANSITION_MS;
    g_app.auto_ms = 0u;
    g_app.hud_idle_ms = 0u;
}

static void vm_capture_bmp(void) {
    /* Primary target: /home/user/vibematrix.bmp; auto-increment if EEXIST */
    char path[48];
    long rc = ag_save_bmp_region("/home/user/vibematrix.bmp", 0, 0, AG_W, AG_H);
    if (rc >= 54) {
        vm_set_toast("Saved /home/user/vibematrix.bmp", 1800);
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 9; ++n) {
            ag_scpy(path, "/home/user/vibematrix", (int)sizeof(path));
            sappend_int(path, (int)sizeof(path), n);
            sappend(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 54) {
                char msg[64];
                ag_scpy(msg, "Saved ", (int)sizeof(msg));
                sappend(msg, (int)sizeof(msg), path);
                vm_set_toast(msg, 1800);
                return;
            }
        }
        vm_set_toast("/home/user/vibematrix.bmp already exists", 1800);
        return;
    }
    vm_set_toast("BMP export failed (check /home/user)", 1800);
}

static int vm_glass_pill(int x, int y, int w, int h, const char *label,
                         int active, unsigned accent, int alpha,
                         int clicked, int mx, int my) {
    int hover = ag_hit(mx, my, x, y, w, h);
    int bg_a = (alpha * (active ? 210 : (hover ? 185 : 150))) >> 8;
    unsigned bg = active ? ag_blend(0x0c1324u, accent, 80)
                         : (hover ? 0x1a2640u : 0x0b101cu);
    unsigned bd = active ? accent : (hover ? rgb_mix(0x3a4a6au, accent, 120) : 0x2d3b56u);
    unsigned fg = active ? 0xffffffu : (hover ? 0xf8fafcu : 0xcbd5e1u);

    ag_rect_a(x, y, w, h, bg, bg_a);
    if (alpha > 100) {
        ag_frame(x, y, w, h, rgb_scale(bd, alpha));
        if (active) ag_rect(x + 1, y + 1, w - 2, 2, rgb_scale(accent, alpha));
    }

    int lw = ag_slen(label) * 6;
    int tx = x + (w - lw) / 2;
    int ty = y + (h - 7) / 2;
    if (tx < x + 3) tx = x + 3;
    ag_text_clip(tx, ty, w - 4, label, rgb_scale(fg, alpha));
    return clicked && hover;
}

/* Render subtle translucent hover/toggleable HUD. Returns 1 if click was consumed. */
static int vm_render_hud(int clicked, int mx, int my, int *want_save, int *want_quit) {
    /* Pure cinema screensaver mode ('h'): ZERO HUD rendered! */
    if (g_app.hud_hidden || g_app.hud_alpha < 12) {
        return 0;
    }

    int a = g_app.hud_alpha;
    const VmPalette *p = &vm_palettes[g_app.palette % PAL_COUNT];
    unsigned accent = (g_app.mode == MODE_MATRIX) ? p->bright
                    : ((g_app.mode == MODE_AQUARIUM) ? 0x22e8ffu
                    : ((g_app.mode == MODE_FIREPLACE) ? 0xff8c28u
                    : ((g_app.mode == MODE_CLOCK) ? 0x38bdf8u : 0xf43f9eu)));

    int consumed = 0;

    /* --- Top Subtle Floating Glass Bar (y = 6..28) --- */
    ag_rect_a(8, 6, AG_W - 16, 22, 0x080c16u, (a * 175) >> 8);
    if (a > 90) {
        ag_frame(8, 6, AG_W - 16, 22, rgb_scale(0x2d3d5cu, a));
        ag_rect(12, 10, 3, 14, rgb_scale(accent, a));
    }

    ag_text(20, 14, "VIBEMATRIX", rgb_scale(0xf8fafcu, a));
    ag_text(88, 14, vm_mode_names[g_app.mode], rgb_scale(accent, a));

    /* Live FPS badge */
    char fps_str[16];
    ag_int_str(fps_str, g_app.fps > 0 ? g_app.fps : 60);
    sappend(fps_str, (int)sizeof(fps_str), " FPS");
    ag_text(246, 14, fps_str, rgb_scale(0x94a3b8u, a));

    /* Top right interactive pill buttons */
    int bx = AG_W - 14;
    bx -= 40;
    if (vm_glass_pill(bx, 9, 40, 16, "QUIT", 0, 0xef4444u, a, clicked, mx, my)) {
        *want_quit = 1;
        consumed = 1;
    }
    bx -= 44;
    if (vm_glass_pill(bx, 9, 40, 16, "HIDE", 0, 0x94a3b8u, a, clicked, mx, my)) {
        g_app.hud_hidden = 1;
        consumed = 1;
    }
    bx -= 44;
    if (vm_glass_pill(bx, 9, 40, 16, "BMP", 0, 0x22c55eu, a, clicked, mx, my)) {
        *want_save = 1;
        consumed = 1;
    }
    bx -= 48;
    if (vm_glass_pill(bx, 9, 44, 16, g_app.auto_cycle ? "AUTO*" : "AUTO",
                      g_app.auto_cycle, 0xf59e0bu, a, clicked, mx, my)) {
        g_app.auto_cycle = !g_app.auto_cycle;
        g_app.auto_ms = 0u;
        vm_set_toast(g_app.auto_cycle ? "Auto-Tour ON (15s)" : "Auto-Tour OFF", 1200);
        consumed = 1;
    }
    bx -= 54;
    if (vm_glass_pill(bx, 9, 50, 16, p->name, 1, p->bright, a, clicked, mx, my)) {
        g_app.palette = (g_app.palette + 1) % PAL_COUNT;
        char tmsg[48];
        ag_scpy(tmsg, "Palette: ", (int)sizeof(tmsg));
        sappend(tmsg, (int)sizeof(tmsg), vm_palettes[g_app.palette].name);
        vm_set_toast(tmsg, 1100);
        consumed = 1;
    }
    if (g_app.mode == MODE_AUDIO) {
        bx -= 50;
        if (vm_glass_pill(bx, 9, 46, 16, "PULSE", 0, 0xec4899u, a, clicked, mx, my)) {
            au_trigger_test_chord();
            consumed = 1;
        }
    }

    /* --- Bottom Mode Selector Floating Glass Dock (y = 330..354) --- */
    ag_rect_a(8, 330, AG_W - 16, 24, 0x080c16u, (a * 175) >> 8);
    if (a > 90) ag_frame(8, 330, AG_W - 16, 24, rgb_scale(0x2d3d5cu, a));

    int dx = 14;
    for (int m = 0; m < MODE_COUNT; ++m) {
        int active = (g_app.mode == m);
        if (vm_glass_pill(dx, 333, 66, 18, vm_mode_short[m], active, accent, a,
                          clicked, mx, my)) {
            vm_switch_mode(m);
            consumed = 1;
        }
        dx += 70;
    }

    /* Quick color palette swatches (always clickable; super vivid in Mode 1 Matrix!) */
    int sx = dx + 10;
    for (int pi = 0; pi < PAL_COUNT; ++pi) {
        int sel = (g_app.palette == pi);
        int swx = sx + pi * 18;
        ag_rect_a(swx, 336, 12, 12, vm_palettes[pi].bright, a);
        ag_frame(swx, 336, 12, 12, sel ? 0xffffffu : rgb_scale(0x475569u, a));
        if (clicked && ag_hit(mx, my, swx - 2, 334, 16, 16)) {
            g_app.palette = pi;
            char tmsg[48];
            ag_scpy(tmsg, "Palette: ", (int)sizeof(tmsg));
            sappend(tmsg, (int)sizeof(tmsg), vm_palettes[pi].name);
            vm_set_toast(tmsg, 1100);
            consumed = 1;
        }
    }

    /* Right shortcut whisper hint */
    ag_text(AG_W - 162, 339, "[1-5] [C]Pal [H]Hide [S]BMP", rgb_scale(0x8fa3c0u, a));

    /* Floating toast banner */
    if (g_app.toast_ms > 0 && g_app.toast[0]) {
        int tw = ag_slen(g_app.toast) * 6 + 18;
        int tx = (AG_W - tw) / 2;
        ag_rect_a(tx, 34, tw, 17, 0x0a1222u, 215);
        ag_frame(tx, 34, tw, 17, accent);
        ag_text(tx + 9, 39, g_app.toast, 0xf8fafcu);
    }

    return consumed;
}

static void vm_render_transition(void) {
    if (g_app.transition_ms == 0u) return;
    int dark = (int)((g_app.transition_ms * 190u) / TRANSITION_MS);
    if (dark > 0) ag_rect_a(0, 0, AG_W, AG_H, 0x02040au, dark);
}

static void vm_step_all(unsigned dt_ms, int poll_audio_hw) {
    if (g_app.transition_ms > 0u) {
        if (dt_ms >= g_app.transition_ms) g_app.transition_ms = 0u;
        else g_app.transition_ms -= dt_ms;
    }
    if (g_app.toast_ms > 0) {
        if ((int)dt_ms >= g_app.toast_ms) g_app.toast_ms = 0;
        else g_app.toast_ms -= (int)dt_ms;
    }

    /* Smooth HUD alpha fade (pure zero in cinema mode; gentle hover/active reveal otherwise) */
    if (g_app.hud_hidden) {
        g_app.hud_alpha = 0;
    } else {
        g_app.hud_idle_ms += dt_ms;
        int hover_edge = (g_app.mouse_y >= 0 && (g_app.mouse_y < 38 || g_app.mouse_y > AG_H - 42));
        int want_alpha = (hover_edge || g_app.hud_idle_ms < 5500u || g_app.toast_ms > 0) ? 240 : 120;
        if (g_app.hud_alpha < want_alpha) {
            g_app.hud_alpha = ag_min(want_alpha, g_app.hud_alpha + 24);
        } else if (g_app.hud_alpha > want_alpha) {
            g_app.hud_alpha = ag_max(want_alpha, g_app.hud_alpha - 6);
        }
    }

    if (g_app.paused) return;

    ++g_app.tick;

    switch (g_app.mode) {
    case MODE_MATRIX:    mx_step(dt_ms); break;
    case MODE_AQUARIUM:  aq_step(dt_ms); break;
    case MODE_FIREPLACE: fp_step(dt_ms); break;
    case MODE_CLOCK:     clk_step(dt_ms); break;
    case MODE_AUDIO:     au_step(dt_ms, poll_audio_hw); break;
    default:             mx_step(dt_ms); break;
    }

    if (g_app.auto_cycle) {
        g_app.auto_ms += dt_ms;
        if (g_app.auto_ms >= AUTO_CYCLE_MS) {
            vm_switch_mode((g_app.mode + 1) % MODE_COUNT);
        }
    }
}

static void vm_render_scene(void) {
    switch (g_app.mode) {
    case MODE_MATRIX:    mx_render(); break;
    case MODE_AQUARIUM:  aq_render(); break;
    case MODE_FIREPLACE: fp_render(); break;
    case MODE_CLOCK:     clk_render(); break;
    case MODE_AUDIO:     au_render(); break;
    default:             mx_render(); break;
    }
    vm_render_transition();
}

static void vm_init_all(void) {
    vu_memset(&g_app, 0, sizeof(g_app));
    g_app.mode = MODE_MATRIX;
    g_app.palette = 0;
    g_app.hud_alpha = 240;
    g_app.fps = 60;
    g_app.mouse_x = -1;
    g_app.mouse_y = -1;

    vm_init_math();
    mx_init();
    aq_init();
    fp_init();
    clk_init();
    au_init();
}

/* ============================================================================
 * 10. CLI Usage & Offscreen --self-test Verification
 * ============================================================================ */

static void vm_print_usage(void) {
    vibe_print("VibeMatrix — 60 FPS Ambient Screensaver & Live Visualizer Suite (640x360)\n");
    vibe_print("Usage: vibematrix [--help | --self-test]\n\n");
    vibe_print("5 Ambient Visualizer Modes:\n");
    vibe_print("  1  Digital Matrix Rain       (80 columns, 4 phosphor palettes)\n");
    vibe_print("  2  Deep-Sea Aquarium         (kelp, bubbles, 14 fish, glowing jellyfish)\n");
    vibe_print("  3  Cozy Fireplace            (roaring hearth embers, glowing logs, lit bricks)\n");
    vibe_print("  4  Galactic Clock            (3D warp stars, neon flip-clock, constellations)\n");
    vibe_print("  5  Audio-Reactive Visualizer (live kernel bus peaks + harmonic fallback)\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1..5         Switch visualizer mode\n");
    vibe_print("  Tab / [ / ]  Next / Previous mode\n");
    vibe_print("  C / P        Cycle color palette (Green, Cyan, Amber, Violet)\n");
    vibe_print("  H            Hide / Show HUD (pure full-screen cinema screensaver)\n");
    vibe_print("  A            Toggle 15-second auto-tour mode\n");
    vibe_print("  T            Audition synth chord (Mode 5 live audio peak test)\n");
    vibe_print("  Space        Pause / Resume animation\n");
    vibe_print("  S            Save 24-bit BMP to /home/user/vibematrix.bmp\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

static int vm_verify_frame(void) {
    unsigned first = ag_fb[40 * AG_W + 40];
    int non_black = 0;
    int varied = 0;
    int bright = 0;

    for (int y = 24; y < AG_H - 24; y += 4) {
        const unsigned *row = ag_fb + y * AG_W;
        for (int x = 12; x < AG_W - 12; x += 6) {
            unsigned px = row[x];
            if (px != 0u) ++non_black;
            if (px != first) ++varied;
            unsigned r = (px >> 16) & 255u;
            unsigned g = (px >> 8) & 255u;
            unsigned b = px & 255u;
            if (r > 110u || g > 110u || b > 110u) ++bright;
        }
    }
    return non_black >= 200 && varied >= 80 && bright >= 28;
}

static int vm_run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibematrix: alloc framebuffer failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibematrix: alloc scratch failed\n");
            return 1;
        }
    }

    vm_init_all();
    g_clk.use_sim_clock = 1;
    g_app.hud_hidden = 0;
    g_app.hud_alpha = 220;

    /* Step and render ALL 5 visualizers offscreen and verify every mode produces rich pixels */
    for (int m = 0; m < MODE_COUNT; ++m) {
        g_app.mode = m;
        g_app.transition_ms = 0u;
        for (int f = 0; f < 16; ++f) {
            vm_step_all(16u, 0);
        }
        if (m == MODE_MATRIX) {
            /* Exercise all 4 Matrix phosphor palettes */
            for (int pal = 0; pal < PAL_COUNT; ++pal) {
                g_app.palette = pal;
                vm_render_scene();
                if (!vm_verify_frame()) {
                    vibe_print("vibematrix: matrix palette check failed\n");
                    return 1;
                }
            }
            g_app.palette = 0;
        } else {
            vm_render_scene();
            if (!vm_verify_frame()) {
                vibe_print("vibematrix: mode ");
                vibe_print_uint((unsigned long)(m + 1));
                vibe_print(" render check failed\n");
                return 1;
            }
        }
    }

    /* Render iconic Digital Matrix Rain (Classic Green) showcase frame & save test BMP */
    g_app.mode = MODE_MATRIX;
    g_app.palette = 0;
    g_app.transition_ms = 0u;
    g_app.hud_hidden = 0;
    g_app.hud_alpha = 230;
    vm_render_scene();
    int dummy_s = 0, dummy_q = 0;
    (void)vm_render_hud(0, -1, -1, &dummy_s, &dummy_q);

    const char *test_bmp = "/home/user/vibematrix-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibematrix: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibematrix: test bmp export failed\n");
        return 1;
    }

    vibe_print("vibematrix: OK\n");
    return 0;
}

/* ============================================================================
 * 11. Main 60 FPS Ambient Display Loop
 * ============================================================================ */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            vm_print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return vm_run_self_test();
        }
        vibe_print("vibematrix: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        vm_print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibematrix: failed to open 640x360 canvas\n");
        return 1;
    }

    vm_init_all();

    unsigned last_ms = (unsigned)vibe_clock_ms();
    unsigned fps_ms = last_ms;
    int fps_frames = 0;
    int running = 1;

    while (running) {
        unsigned frame_start = (unsigned)vibe_clock_ms();
        unsigned dt_ms = frame_start - last_ms;
        if (dt_ms > 80u) dt_ms = 80u;
        if (dt_ms == 0u) dt_ms = 16u;
        last_ms = frame_start;

        int want_save = 0;
        int want_quit = 0;

        /* Drain keyboard queue */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            g_app.hud_idle_ms = 0u;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '5') {
                vm_switch_mode((int)(k - '1'));
            } else if (k == '\t' || k == ']') {
                vm_switch_mode((g_app.mode + 1) % MODE_COUNT);
            } else if (k == '[') {
                vm_switch_mode((g_app.mode + MODE_COUNT - 1) % MODE_COUNT);
            } else if (k == 'c' || k == 'C' || k == 'p' || k == 'P') {
                g_app.palette = (g_app.palette + 1) % PAL_COUNT;
                char msg[48];
                ag_scpy(msg, "Palette: ", (int)sizeof(msg));
                sappend(msg, (int)sizeof(msg), vm_palettes[g_app.palette].name);
                vm_set_toast(msg, 1100);
            } else if (k == 'h' || k == 'H') {
                g_app.hud_hidden = !g_app.hud_hidden;
                if (!g_app.hud_hidden) {
                    g_app.hud_alpha = 240;
                    g_app.hud_idle_ms = 0u;
                }
            } else if (k == 'a' || k == 'A') {
                g_app.auto_cycle = !g_app.auto_cycle;
                g_app.auto_ms = 0u;
                vm_set_toast(g_app.auto_cycle ? "Auto-Tour ON (15s)" : "Auto-Tour OFF", 1200);
            } else if (k == ' ') {
                g_app.paused = !g_app.paused;
                vm_set_toast(g_app.paused ? "Paused [Space]" : "Resumed", 900);
            } else if (k == 's' || k == 'S') {
                want_save = 1;
            } else if ((k == 't' || k == 'T') && g_app.mode == MODE_AUDIO) {
                au_trigger_test_chord();
            }
        }
        if (!running) break;

        /* Poll mouse click & cursor position */
        int clicked = 0;
        long cl = vibe_click();
        if (cl < 0) break;
        if (cl > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            g_app.mouse_x = (int)rx;
            g_app.mouse_y = (int)ry;
            g_app.hud_idle_ms = 0u;
        }

        /* Advance active visualizer & render full 640x360 frame */
        vm_step_all(dt_ms, 1);
        vm_render_scene();

        /* Render toggleable glass HUD & handle clicks */
        if (g_app.hud_hidden && clicked) {
            /* Gentle escape hatch for mouse-only users in cinema mode: click wakes HUD */
            g_app.hud_hidden = 0;
            g_app.hud_alpha = 240;
            g_app.hud_idle_ms = 0u;
        } else {
            int consumed = vm_render_hud(clicked, g_app.mouse_x, g_app.mouse_y,
                                         &want_save, &want_quit);
            if (want_quit) break;
            if (clicked && !consumed) {
                if (g_app.mode == MODE_MATRIX) {
                    /* Clicking rain canvas cycles phosphor palette playfully */
                    g_app.palette = (g_app.palette + 1) % PAL_COUNT;
                    char msg[48];
                    ag_scpy(msg, "Palette: ", (int)sizeof(msg));
                    sappend(msg, (int)sizeof(msg), vm_palettes[g_app.palette].name);
                    vm_set_toast(msg, 1100);
                } else {
                    vm_switch_mode((g_app.mode + 1) % MODE_COUNT);
                }
            }
        }

        /* Export 24-bit BMP snapshot if requested */
        if (want_save) {
            vm_capture_bmp();
            int ds = 0, dq = 0;
            (void)vm_render_hud(0, g_app.mouse_x, g_app.mouse_y, &ds, &dq);
        }

        /* Blit & present frame cleanly via single VIBE_CANVAS_BLIT */
        if (ag_present() < 0) break;

        /* Live FPS measurement */
        ++fps_frames;
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned fps_dt = now_ms - fps_ms;
        if (fps_dt >= 500u) {
            g_app.fps = (int)(((unsigned)fps_frames * 1000u) / fps_dt);
            if (g_app.fps > 999) g_app.fps = 999;
            fps_frames = 0;
            fps_ms = now_ms;
        }

        /* Target crisp ~60 FPS pacing while cooperating nicely with scheduler */
        unsigned elapsed = now_ms - frame_start;
        if (elapsed < 16u) {
            vibe_sleep(16u - elapsed);
        } else {
            vibe_sleep(0u);
        }
    }

    return 0;
}
