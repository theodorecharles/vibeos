/* VibeFractal -- High-Speed 6-Mode Fractal Explorer & Deep Zoom Studio for VibeOS
 * Native x86-64 ELF64 freestanding C99 graphical application (640x360).
 *
 * Pure 64-bit fixed-point (int64_t Q28) zero-float rendering engine:
 *   1. Mandelbrot Set (O(1) cardioid & period-2 bulb skip, deep zoom > 100,000x)
 *   2. Julia Set (live Re/Im sliders, Space orbit animation, 4 classic presets)
 *   3. Burning Ship (|Re| + i|Im| flame silhouette & western armada)
 *   4. Tricorn / Mandelbar (antiholomorphic conj(z)^2 + c)
 *   5. Sierpinski & Barnsley Fern IFS (live chaos-game glowing fractals)
 *   6. Multibrot z^3 + c (3-fold symmetric cubic fractal)
 *
 * Features smooth 2x->1x progressive refinement, pure integer log2 continuous
 * coloring, 6 studio color palettes with instant zero-recompute switching,
 * deep landmarks, interactive navigation, and 24-bit BMP export. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Fixed-Point Q28 Types & Constants (Pure 64-bit Integer, Zero Float)
 * ========================================================================= */

typedef long long i64;
typedef unsigned long long u64;

#define FP_SHIFT    28
#define FP_ONE      (1LL << FP_SHIFT)         /* 268,435,456 = 1.0        */
#define FP_HALF     (1LL << (FP_SHIFT - 1))   /* 0.5                      */
#define FP_QUARTER  (1LL << (FP_SHIFT - 2))   /* 0.25                     */
#define FP_TWO      (2LL << FP_SHIFT)         /* 2.0                      */
#define FP_FOUR     (4LL << FP_SHIFT)         /* 4.0                      */
#define FP_SIXTEEN  (16LL << FP_SHIFT)        /* 16.0 (smooth escape R^2) */

/* Exact helper to build Q28 fixed-point constants from decimal millionths */
#define FP_MILLI(m) (((i64)(m) * FP_ONE) / 1000LL)
#define FP_MICRO(u) (((i64)(u) * FP_ONE) / 1000000LL)

/* =========================================================================
 * Viewport & Studio Layout Geometry (640 x 360)
 * ========================================================================= */

#define SB_X        3
#define SB_Y        26
#define SB_W        190
#define SB_H        314
#define IX          8
#define IW          180

#define VP_X        197
#define VP_Y        29
#define VP_W        440
#define VP_H        308
#define VP_PIXELS   (VP_W * VP_H)

#define ESC_INTERIOR 0xffffu
#define IFS_TAG_BIT  0x8000u
#define IFS_CNT_MASK 0x7fffu

#define MIN_ITERS   24
#define MAX_ITERS   256
#define DEF_ITERS   96

/* Refinement rows computed per progressive 1x slice */
#define REFINE_SLICE_ROWS 44

/* =========================================================================
 * Modes, Palettes, Tools & Landmarks
 * ========================================================================= */

enum FractalMode {
    MODE_MANDELBROT = 0,
    MODE_JULIA,
    MODE_BURNING_SHIP,
    MODE_TRICORN,
    MODE_IFS,
    MODE_MULTIBROT,
    MODE_COUNT
};

enum PaletteId {
    PAL_ULTRA = 0,
    PAL_MAGMA,
    PAL_OCEAN,
    PAL_CYBER,
    PAL_EMERALD,
    PAL_MONO,
    PAL_COUNT
};

enum ClickTool {
    TOOL_ZOOM_IN = 0,
    TOOL_ZOOM_OUT,
    TOOL_PAN,
    TOOL_COUNT
};

enum IfsSubMode {
    IFS_DUAL = 0,
    IFS_BARNSLEY,
    IFS_SIERPINSKI,
    IFS_SUB_COUNT
};

typedef struct {
    const char *name;
    i64 cr;
    i64 ci;
    i64 span_x;
    int min_iters;
} Landmark;

typedef struct {
    const char *name;
    int re_c;  /* hundredths (-150..+150) */
    int im_c;  /* hundredths (-150..+150) */
    i64 cr;    /* exact Q28 Re(c) */
    i64 ci;    /* exact Q28 Im(c) */
} JuliaPreset;

static const char *const MODE_LABELS[MODE_COUNT] = {
    "1:Mandelbrot",
    "2:Julia Set",
    "3:Burn Ship",
    "4:Tricorn",
    "5:Fern/Sierp",
    "6:Multibrot"
};

static const char *const MODE_TITLES[MODE_COUNT] = {
    "Mandelbrot Set (z^2 + c)",
    "Julia Set Studio",
    "Burning Ship (|Re|+i|Im|)^2",
    "Tricorn / Mandelbar",
    "Sierpinski & Barnsley IFS",
    "Multibrot (z^3 + c)"
};

static const char *const MODE_SHORT[MODE_COUNT] = {
    "Mandelbrot",
    "Julia",
    "BurnShip",
    "Tricorn",
    "IFS Fern",
    "Multibrot"
};

static const unsigned MODE_ACCENTS[MODE_COUNT] = {
    AG_ACCENT,
    AG_ACCENT2,
    AG_WARN,
    0xf43f5eu,
    AG_OK,
    0x06b6d4u
};

static const char *const PAL_NAMES[PAL_COUNT] = {
    "Ultra",
    "Magma",
    "Ocean",
    "Cyber",
    "Emerald",
    "Mono"
};

static const JuliaPreset JULIA_PRESETS[4] = {
    { "Dendrite",    0,  100, FP_MICRO(      0), FP_MICRO( 1000000) },
    { "Rabbit",    -12,   75, FP_MICRO(-123000), FP_MICRO(  745000) },
    { "Spiral",    -75,   19, FP_MICRO(-745000), FP_MICRO(  186000) },
    { "Dragon",    -80,   16, FP_MICRO(-800000), FP_MICRO(  156000) }
};

/* Deep landmarks for Mandelbrot, Burning Ship, Tricorn, and Multibrot */
static const Landmark LM_MANDEL[4] = {
    { "Full Set", FP_MICRO(-550000), FP_MICRO(      0), FP_MICRO(3500000),  96 },
    { "Seahorse", FP_MICRO(-743644), FP_MICRO( 131826), FP_MICRO(  13672), 192 },
    { "Elephant", FP_MICRO( 281718), FP_MICRO( 577105), FP_MICRO(  27344), 160 },
    { "MiniBrot", FP_MICRO(-1749759), FP_MICRO(     0), FP_MICRO(  13672), 192 }
};

static const Landmark LM_SHIP[4] = {
    { "Full Ship", FP_MICRO(-450000), FP_MICRO(-500000), FP_MICRO(3600000),  96 },
    { "Armada",    FP_MICRO(-1755000), FP_MICRO(-35000), FP_MICRO( 180000), 144 },
    { "Bow Spire", FP_MICRO(-1625000), FP_MICRO(-25000), FP_MICRO( 140000), 144 },
    { "Flames",    FP_MICRO(-500000), FP_MICRO(-580000), FP_MICRO( 750000), 128 }
};

static const Landmark LM_TRICORN[4] = {
    { "Full Set", FP_MICRO(-250000), FP_MICRO(      0), FP_MICRO(3800000),  96 },
    { "Crown",    FP_MICRO(-1150000), FP_MICRO(     0), FP_MICRO( 450000), 128 },
    { "Horn",     FP_MICRO( 180000), FP_MICRO( 620000), FP_MICRO( 240000), 144 },
    { "Tri-Mini", FP_MICRO(-560000), FP_MICRO( 640000), FP_MICRO( 120000), 160 }
};

static const Landmark LM_MULTI[4] = {
    { "Full Set", FP_MICRO(      0), FP_MICRO(      0), FP_MICRO(3200000),  96 },
    { "Petal",    FP_MICRO(-550000), FP_MICRO( 580000), FP_MICRO( 260000), 144 },
    { "Trident",  FP_MICRO(      0), FP_MICRO(1080000), FP_MICRO( 200000), 144 },
    { "Vortex",   FP_MICRO( 420000), FP_MICRO( 460000), FP_MICRO( 140000), 160 }
};

/* =========================================================================
 * Application State & Tables
 * ========================================================================= */

typedef struct {
    int mode;
    int palette;
    int color_phase;     /* 0..255 cyclic palette shift */
    int color_wave;      /* 1 = gentle palette cycle animation */
    int click_tool;      /* TOOL_ZOOM_IN / OUT / PAN */
    int max_iters;       /* 24..256 */
    int smooth_color;    /* 1 = continuous log2 potential, 0 = discrete */
    int show_reticle;    /* 1 = subtle crosshair reticle */

    /* View center & horizontal span in Q28 fixed point */
    i64 cx;
    i64 cy;
    i64 span_x;
    i64 default_span_x;

    /* Julia parameters */
    int julia_re_c;      /* slider -150..+150 (hundredths) */
    int julia_im_c;      /* slider -150..+150 (hundredths) */
    i64 julia_cr;        /* Q28 */
    i64 julia_ci;        /* Q28 */
    int julia_preset;    /* 0..3, or -1 if custom */
    int julia_orbit;     /* 1 = animating smooth orbit */
    int julia_angle;     /* 0..3599 (tenths of a degree) */

    /* IFS chaos-game state (Mode 5) */
    int ifs_sub;         /* IFS_DUAL / IFS_BARNSLEY / IFS_SIERPINSKI */
    int ifs_live;        /* 1 = continuously growing live */
    int ifs_glow;        /* 1 = bioluminescent halo glow */
    i64 fern_x;          /* Q28 running Barnsley point */
    i64 fern_y;
    i64 sierp_x;         /* Q28 running Sierpinski point */
    i64 sierp_y;
    u64 ifs_rng;         /* xorshift64 PRNG state */
    u64 ifs_total_pts;   /* accumulated chaos-game points */

    /* Progressive render state: 0 = need 2x pass, 1 = refining 1x, 2 = done */
    int render_stage;
    int refine_row;
    int recolor_dirty;
    int ui_dirty;

    /* Status toast & export counter */
    int export_seq;
    long toast_until_ms;
    char toast[72];
} AppState;

static AppState st;

/* Offscreen 440x308 escape-time / IFS hit-density buffer (271 KB via vibe_alloc) */
static unsigned short *iter_buf = (unsigned short *)0;

/* Precomputed integer log2 lookup (Q8) & 6 smooth 256-entry RGB palettes */
static unsigned short log2_lut[257];
static unsigned palette_lut[PAL_COUNT][256];

/* =========================================================================
 * Pure Integer Math Helpers (Log2, Interpolated Trig, String Formatting)
 * ========================================================================= */

static inline i64 i64_abs(i64 v) { return v < 0 ? -v : v; }

static void init_log2_lut(void) {
    for (int i = 0; i <= 256; ++i) {
        u64 x = (1ULL << 24) + ((u64)i << 16); /* Q24 in [1.0, 2.0] */
        unsigned res = 0;
        for (int b = 0; b < 9; ++b) {
            x = (x * x) >> 24;
            res <<= 1;
            if (x >= (2ULL << 24)) {
                x >>= 1;
                res |= 1u;
            }
        }
        log2_lut[i] = (unsigned short)((res + 1u) >> 1);
    }
}

/* Fast integer log2(v) in Q8 fixed point (1/256 accuracy) via hardware BSR */
static inline int log2_u64_q8(u64 v) {
    if (v <= 1ULL) return 0;
    int msb = 63 - __builtin_clzll(v);
    unsigned mant;
    if (msb >= 8) mant = (unsigned)((v >> (msb - 8)) & 255u);
    else mant = (unsigned)((v << (8 - msb)) & 255u);
    return (msb << 8) + (int)log2_lut[mant];
}

/* Smooth interpolated sine in Q28 for angle in 0..3599 (tenths of a degree) */
static i64 sin_q28_d10(int deg10) {
    deg10 %= 3600;
    if (deg10 < 0) deg10 += 3600;
    int neg = 0;
    if (deg10 >= 1800) { deg10 -= 1800; neg = 1; }
    if (deg10 > 900) deg10 = 1800 - deg10;
    int idx = deg10 / 10;
    int rem = deg10 % 10;
    int v0 = (int)ag_sin_q[idx];
    int v1 = (idx < 90) ? (int)ag_sin_q[idx + 1] : 256;
    /* v_x10 in 0..2560; scale to Q28: (v_x10 * FP_ONE) / 2560 */
    i64 v_x10 = (i64)(v0 * 10 + (v1 - v0) * rem);
    i64 res = (v_x10 << (FP_SHIFT - 8)) / 10LL;
    return neg ? -res : res;
}

static i64 cos_q28_d10(int deg10) {
    return sin_q28_d10(deg10 + 900);
}

static inline i64 get_span_y(i64 span_x) {
    /* Exact aspect ratio: VP_H / VP_W = 308 / 440 = 7 / 10 */
    return (span_x * 7LL) / 10LL;
}

static inline int mode_y_down(int mode) {
    return mode == MODE_BURNING_SHIP;
}

/* Compact string builders (zero libc) */
static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_cat_char(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n < cap - 1) {
        dst[n++] = c;
        dst[n] = 0;
    }
}

static void str_cat_u64(char *dst, int cap, u64 v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    } while (v && n < 23);
    while (n > 0) str_cat_char(dst, cap, tmp[--n]);
}

/* Format Q28 fixed-point value as +/-D.DDDD */
static void str_cat_fp(char *dst, int cap, i64 v, int digits, int force_plus) {
    u64 av;
    if (v < 0) {
        str_cat_char(dst, cap, '-');
        av = (u64)(-v);
    } else {
        if (force_plus) str_cat_char(dst, cap, '+');
        av = (u64)v;
    }
    u64 ip = av >> FP_SHIFT;
    u64 rem = av & ((1ULL << FP_SHIFT) - 1ULL);
    str_cat_u64(dst, cap, ip);
    if (digits > 0) {
        str_cat_char(dst, cap, '.');
        for (int d = 0; d < digits; ++d) {
            rem *= 10ULL;
            unsigned dig = (unsigned)(rem >> FP_SHIFT);
            rem &= ((1ULL << FP_SHIFT) - 1ULL);
            str_cat_char(dst, cap, (char)('0' + dig));
        }
    }
}

/* Format hundredths (-150..+150) as +/-D.DD */
static void fmt_hundredths(char *out, int cap, int v) {
    out[0] = 0;
    if (v < 0) {
        str_cat_char(out, cap, '-');
        v = -v;
    } else {
        str_cat_char(out, cap, '+');
    }
    str_cat_u64(out, cap, (u64)(v / 100));
    str_cat_char(out, cap, '.');
    int frac = v % 100;
    str_cat_char(out, cap, (char)('0' + frac / 10));
    str_cat_char(out, cap, (char)('0' + frac % 10));
}

static void fmt_zoom_str(char *out, int cap, i64 default_span, i64 cur_span) {
    out[0] = 0;
    if (cur_span <= 0) {
        str_cat(out, cap, "1x");
        return;
    }
    u64 z10 = ((u64)default_span * 10ULL + (u64)(cur_span >> 1)) / (u64)cur_span;
    if (z10 < 10ULL) {
        str_cat(out, cap, "0.");
        str_cat_u64(out, cap, z10);
        str_cat_char(out, cap, 'x');
    } else {
        str_cat_u64(out, cap, z10 / 10ULL);
        str_cat_char(out, cap, 'x');
    }
}

/* =========================================================================
 * 6 Smooth Cyclic Studio Color Palettes
 * ========================================================================= */

typedef struct {
    int pos; /* 0..256 */
    unsigned rgb;
} PalStop;

static void build_palette(int id, const PalStop *stops, int count) {
    for (int s = 0; s < count - 1; ++s) {
        int p0 = stops[s].pos;
        int p1 = stops[s + 1].pos;
        unsigned c0 = stops[s].rgb;
        unsigned c1 = stops[s + 1].rgb;
        int len = p1 - p0;
        if (len <= 0) continue;
        for (int i = p0; i < p1 && i < 256; ++i) {
            int t = ((i - p0) * 256) / len;
            /* Cubic Hermite smoothstep in 0..255 */
            int sm = (t * t * (768 - 2 * t)) >> 16;
            if (sm > 255) sm = 255;
            palette_lut[id][i] = ag_blend(c0, c1, sm);
        }
    }
}

static void init_palettes(void) {
    static const PalStop pal_ultra[] = {
        {   0, 0x000764u }, {  42, 0x206bcbu }, { 108, 0xedffffu },
        { 164, 0xffaa00u }, { 218, 0x310230u }, { 256, 0x000764u }
    };
    static const PalStop pal_magma[] = {
        {   0, 0x090418u }, {  52, 0x521280u }, { 108, 0xc02964u },
        { 164, 0xfa7c20u }, { 214, 0xfef4aau }, { 238, 0x7a1834u },
        { 256, 0x090418u }
    };
    static const PalStop pal_ocean[] = {
        {   0, 0x031126u }, {  56, 0x084f80u }, { 114, 0x0ea8acu },
        { 172, 0x8ef9f3u }, { 214, 0xe8ffffu }, { 238, 0x153d6cu },
        { 256, 0x031126u }
    };
    static const PalStop pal_cyber[] = {
        {   0, 0x0c0522u }, {  56, 0x7214c0u }, { 112, 0xff1ea8u },
        { 168, 0x00e5ffu }, { 216, 0xf2fffau }, { 238, 0x3c1274u },
        { 256, 0x0c0522u }
    };
    static const PalStop pal_emerald[] = {
        {   0, 0x04120bu }, {  54, 0x0b5230u }, { 112, 0x10b981u },
        { 168, 0x84f59au }, { 216, 0xeaffd0u }, { 238, 0x0e4429u },
        { 256, 0x04120bu }
    };
    static const PalStop pal_mono[] = {
        {   0, 0x07090du }, {  64, 0x3a4252u }, { 128, 0xa5b1c2u },
        { 184, 0xf5f8fcu }, { 228, 0x545e70u }, { 256, 0x07090du }
    };

    build_palette(PAL_ULTRA,   pal_ultra,   (int)(sizeof(pal_ultra) / sizeof(pal_ultra[0])));
    build_palette(PAL_MAGMA,   pal_magma,   (int)(sizeof(pal_magma) / sizeof(pal_magma[0])));
    build_palette(PAL_OCEAN,   pal_ocean,   (int)(sizeof(pal_ocean) / sizeof(pal_ocean[0])));
    build_palette(PAL_CYBER,   pal_cyber,   (int)(sizeof(pal_cyber) / sizeof(pal_cyber[0])));
    build_palette(PAL_EMERALD, pal_emerald, (int)(sizeof(pal_emerald) / sizeof(pal_emerald[0])));
    build_palette(PAL_MONO,    pal_mono,    (int)(sizeof(pal_mono) / sizeof(pal_mono[0])));
}

/* =========================================================================
 * Smooth Escape-Time Encoding (Pure Integer Log2 Potential)
 * Returns ESC_INTERIOR (0xFFFF) if bounded, else ((iter << 8) | frac) <= 0xFFFE
 * ========================================================================= */

static inline unsigned short pack_smooth_deg2_log2(int iter, int l2_r2) {
    /* Quadratic escape threshold R^2 = 16.0 -> log2(r2) in [4, 8],
     * log2(log2(r2)) in [2.0, 3.0] -> Q8 [512, 768]. */
    int frac = 0;
    if (l2_r2 > 256) {
        int l2_l2 = log2_u64_q8((u64)l2_r2) - (8 << 8);
        frac = ag_clamp(768 - l2_l2, 0, 255);
    }
    unsigned packed = ((unsigned)(iter & 255) << 8) | (unsigned)frac;
    if (packed >= ESC_INTERIOR) packed = ESC_INTERIOR - 1u;
    return (unsigned short)packed;
}

static inline unsigned short pack_smooth_deg2(int iter, i64 r2) {
    int l2_r2 = (r2 > FP_SIXTEEN) ? (log2_u64_q8((u64)r2) - (FP_SHIFT << 8)) : (4 << 8);
    return pack_smooth_deg2_log2(iter, l2_r2);
}

static inline unsigned short pack_smooth_deg2_big(int iter, i64 zr, i64 zi) {
    /* Exact log2(|z|^2) without overflow for |zr|,|zi| >= 4.0 by scaling >> 6 */
    i64 lim = 250LL << FP_SHIFT;
    i64 azr = i64_abs(zr);
    i64 azi = i64_abs(zi);
    if (azr > lim || azi > lim) return pack_smooth_deg2_log2(iter, 8 << 8);
    i64 sr = azr >> 6;
    i64 si = azi >> 6;
    i64 r2_div = ((sr * sr) >> FP_SHIFT) + ((si * si) >> FP_SHIFT);
    if (r2_div <= 0) return pack_smooth_deg2_log2(iter, 4 << 8);
    int l2_r2 = log2_u64_q8((u64)r2_div) - ((FP_SHIFT - 12) << 8);
    return pack_smooth_deg2_log2(iter, l2_r2);
}

static inline unsigned short pack_smooth_deg3_log2(int iter, int l2_r2) {
    /* Cubic escape threshold R^2 = 4.0 -> log2(r2) in [2, 6],
     * log2(log2(r2)) in [1.0, 2.585] -> Q8 [256, 662].
     * Scale by 256 / 406 ≈ 161 / 256. */
    int frac = 0;
    if (l2_r2 > 256) {
        int l2_l2 = log2_u64_q8((u64)l2_r2) - (8 << 8);
        frac = ag_clamp(((662 - l2_l2) * 161) >> 8, 0, 255);
    }
    unsigned packed = ((unsigned)(iter & 255) << 8) | (unsigned)frac;
    if (packed >= ESC_INTERIOR) packed = ESC_INTERIOR - 1u;
    return (unsigned short)packed;
}

static inline unsigned short pack_smooth_deg3(int iter, i64 r2) {
    int l2_r2 = (r2 > FP_FOUR) ? (log2_u64_q8((u64)r2) - (FP_SHIFT << 8)) : (2 << 8);
    return pack_smooth_deg3_log2(iter, l2_r2);
}

static inline unsigned short pack_smooth_deg3_big(int iter, i64 zr, i64 zi) {
    i64 lim = 250LL << FP_SHIFT;
    i64 azr = i64_abs(zr);
    i64 azi = i64_abs(zi);
    if (azr > lim || azi > lim) return pack_smooth_deg3_log2(iter, 6 << 8);
    i64 sr = azr >> 6;
    i64 si = azi >> 6;
    i64 r2_div = ((sr * sr) >> FP_SHIFT) + ((si * si) >> FP_SHIFT);
    if (r2_div <= 0) return pack_smooth_deg3_log2(iter, 2 << 8);
    int l2_r2 = log2_u64_q8((u64)r2_div) - ((FP_SHIFT - 12) << 8);
    return pack_smooth_deg3_log2(iter, l2_r2);
}

/* =========================================================================
 * Core 64-bit Q28 Fixed-Point Fractal Evaluators
 * ========================================================================= */

/* 1. Mandelbrot Set with O(1) Main Cardioid & Period-2 Bulb skip */
static unsigned short eval_mandelbrot(i64 cr, i64 ci, int max_iter) {
    /* O(1) Period-2 bulb check: (cr + 1)^2 + ci^2 < 1/16 */
    i64 cr1 = cr + FP_ONE;
    if (cr1 > -FP_QUARTER && cr1 < FP_QUARTER &&
        ci > -FP_QUARTER && ci < FP_QUARTER) {
        i64 b2 = (cr1 * cr1 + ci * ci) >> FP_SHIFT;
        if (b2 < (FP_ONE >> 4)) return ESC_INTERIOR;
    }

    /* O(1) Main Cardioid check: q*(q + (cr - 1/4)) < (1/4)*ci^2 */
    i64 lim_c = (FP_ONE * 3LL) >> 2; /* 0.75 */
    if (cr >= -lim_c && cr <= FP_QUARTER && ci >= -lim_c && ci <= lim_c) {
        i64 x = cr - FP_QUARTER;
        i64 x2 = (x * x) >> FP_SHIFT;
        i64 y2 = (ci * ci) >> FP_SHIFT;
        i64 q = x2 + y2;
        if (q * (q + x) < (y2 << (FP_SHIFT - 2))) return ESC_INTERIOR;
    }

    i64 zr = 0, zi = 0;
    for (int it = 0; it < max_iter; ++it) {
        if (zr >= FP_FOUR || zr <= -FP_FOUR || zi >= FP_FOUR || zi <= -FP_FOUR) {
            return pack_smooth_deg2_big(it, zr, zi);
        }
        i64 zr2 = (zr * zr) >> FP_SHIFT;
        i64 zi2 = (zi * zi) >> FP_SHIFT;
        i64 r2 = zr2 + zi2;
        if (r2 > FP_SIXTEEN) return pack_smooth_deg2(it, r2);
        i64 nzi = ((zr * zi) >> (FP_SHIFT - 1)) + ci;
        zr = zr2 - zi2 + cr;
        zi = nzi;
    }
    return ESC_INTERIOR;
}

/* 2. Julia Set: z_{n+1} = z_n^2 + c, starting at z_0 = pixel */
static unsigned short eval_julia(i64 zr, i64 zi, i64 cr, i64 ci, int max_iter) {
    for (int it = 0; it < max_iter; ++it) {
        if (zr >= FP_FOUR || zr <= -FP_FOUR || zi >= FP_FOUR || zi <= -FP_FOUR) {
            return pack_smooth_deg2_big(it, zr, zi);
        }
        i64 zr2 = (zr * zr) >> FP_SHIFT;
        i64 zi2 = (zi * zi) >> FP_SHIFT;
        i64 r2 = zr2 + zi2;
        if (r2 > FP_SIXTEEN) return pack_smooth_deg2(it, r2);
        i64 nzi = ((zr * zi) >> (FP_SHIFT - 1)) + ci;
        zr = zr2 - zi2 + cr;
        zi = nzi;
    }
    return ESC_INTERIOR;
}

/* 3. Burning Ship: z_{n+1} = (|Re(z_n)| + i|Im(z_n)|)^2 + c */
static unsigned short eval_burning_ship(i64 cr, i64 ci, int max_iter) {
    i64 zr = 0, zi = 0;
    for (int it = 0; it < max_iter; ++it) {
        if (zr >= FP_FOUR || zr <= -FP_FOUR || zi >= FP_FOUR || zi <= -FP_FOUR) {
            return pack_smooth_deg2_big(it, zr, zi);
        }
        i64 ar = i64_abs(zr);
        i64 ai = i64_abs(zi);
        i64 zr2 = (ar * ar) >> FP_SHIFT;
        i64 zi2 = (ai * ai) >> FP_SHIFT;
        i64 r2 = zr2 + zi2;
        if (r2 > FP_SIXTEEN) return pack_smooth_deg2(it, r2);
        i64 nzi = ((ar * ai) >> (FP_SHIFT - 1)) + ci;
        zr = zr2 - zi2 + cr;
        zi = nzi;
    }
    return ESC_INTERIOR;
}

/* 4. Tricorn (Mandelbar): z_{n+1} = conj(z_n)^2 + c */
static unsigned short eval_tricorn(i64 cr, i64 ci, int max_iter) {
    i64 zr = 0, zi = 0;
    for (int it = 0; it < max_iter; ++it) {
        if (zr >= FP_FOUR || zr <= -FP_FOUR || zi >= FP_FOUR || zi <= -FP_FOUR) {
            return pack_smooth_deg2_big(it, zr, zi);
        }
        i64 zr2 = (zr * zr) >> FP_SHIFT;
        i64 zi2 = (zi * zi) >> FP_SHIFT;
        i64 r2 = zr2 + zi2;
        if (r2 > FP_SIXTEEN) return pack_smooth_deg2(it, r2);
        i64 nzi = -((zr * zi) >> (FP_SHIFT - 1)) + ci;
        zr = zr2 - zi2 + cr;
        zi = nzi;
    }
    return ESC_INTERIOR;
}

/* 6. Multibrot z^3 + c: (zr^3 - 3*zr*zi^2 + cr) + i*(3*zr^2*zi - zi^3 + ci) */
static unsigned short eval_multibrot(i64 cr, i64 ci, int max_iter) {
    i64 zr = 0, zi = 0;
    for (int it = 0; it < max_iter; ++it) {
        /* Guard |zr|, |zi| < 2.0 so |zr * (zr^2 - 3*zi^2)| < 12 * 2^57 << INT64_MAX */
        if (zr >= FP_TWO || zr <= -FP_TWO || zi >= FP_TWO || zi <= -FP_TWO) {
            return pack_smooth_deg3_big(it, zr, zi);
        }
        i64 zr2 = (zr * zr) >> FP_SHIFT;
        i64 zi2 = (zi * zi) >> FP_SHIFT;
        i64 r2 = zr2 + zi2;
        if (r2 > FP_FOUR) return pack_smooth_deg3(it, r2);
        i64 nzr = ((zr * (zr2 - 3LL * zi2)) >> FP_SHIFT) + cr;
        i64 nzi = ((zi * (3LL * zr2 - zi2)) >> FP_SHIFT) + ci;
        zr = nzr;
        zi = nzi;
    }
    return ESC_INTERIOR;
}

static inline unsigned short eval_escape_pixel(i64 cr, i64 ci) {
    switch (st.mode) {
    case MODE_MANDELBROT:   return eval_mandelbrot(cr, ci, st.max_iters);
    case MODE_JULIA:        return eval_julia(cr, ci, st.julia_cr, st.julia_ci, st.max_iters);
    case MODE_BURNING_SHIP: return eval_burning_ship(cr, ci, st.max_iters);
    case MODE_TRICORN:      return eval_tricorn(cr, ci, st.max_iters);
    case MODE_MULTIBROT:    return eval_multibrot(cr, ci, st.max_iters);
    default:                return ESC_INTERIOR;
    }
}

/* =========================================================================
 * Mode 5: Live Sierpinski & Barnsley Fern Chaos-Game IFS (Pure Q28 Integer)
 * ========================================================================= */

static inline u64 ifs_next_rng(void) {
    u64 x = st.ifs_rng;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    st.ifs_rng = x;
    return x;
}

static void ifs_clear_buffer(void) {
    for (int i = 0; i < VP_PIXELS; ++i) iter_buf[i] = 0;
    st.fern_x = 0;
    st.fern_y = 0;
    st.sierp_x = 0;
    st.sierp_y = FP_ONE;
    st.ifs_total_pts = 0;
}

static inline void ifs_plot_world(i64 wx, i64 wy, i64 x_min, i64 x_max,
                                  i64 y_min, i64 y_max, i64 span_x, i64 span_y,
                                  unsigned short tag_bit) {
    if (wx < x_min || wx >= x_max || wy <= y_min || wy > y_max) return;
    int px = (int)(((wx - x_min) * (i64)VP_W) / span_x);
    int py = (int)(((y_max - wy) * (i64)VP_H) / span_y);
    if ((unsigned)px >= (unsigned)VP_W || (unsigned)py >= (unsigned)VP_H) return;
    unsigned short *cell = &iter_buf[py * VP_W + px];
    unsigned cnt = (unsigned)(*cell & IFS_CNT_MASK);
    if (cnt < IFS_CNT_MASK) ++cnt;
    *cell = (unsigned short)(cnt | tag_bit);
}

static void ifs_step_chaos(int total_steps) {
    /* Barnsley Fern affine coefficients in exact Q28 fixed-point */
    static const i64 C_085 = 228170138LL;
    static const i64 C_004 =  10737418LL;
    static const i64 C_160 = 429496730LL;
    static const i64 C_016 =  42949673LL;
    static const i64 C_020 =  53687091LL;
    static const i64 C_026 =  69793219LL;
    static const i64 C_023 =  61740155LL;
    static const i64 C_022 =  59055800LL;
    static const i64 C_015 =  40265318LL;
    static const i64 C_028 =  75161928LL;
    static const i64 C_024 =  64424509LL;
    static const i64 C_044 = 118111601LL;

    i64 span_x = st.span_x;
    i64 span_y = get_span_y(span_x);
    if (span_x <= 0 || span_y <= 0) return;
    i64 x_min = st.cx - (span_x >> 1);
    i64 x_max = x_min + span_x;
    i64 y_min = st.cy - (span_y >> 1);
    i64 y_max = y_min + span_y;

    int do_fern = (st.ifs_sub == IFS_BARNSLEY || st.ifs_sub == IFS_DUAL);
    int do_sierp = (st.ifs_sub == IFS_SIERPINSKI || st.ifs_sub == IFS_DUAL);
    int fern_steps = do_fern ? (do_sierp ? (total_steps * 3) / 5 : total_steps) : 0;
    int sierp_steps = do_sierp ? (total_steps - fern_steps) : 0;

    if (fern_steps > 0) {
        i64 x = st.fern_x;
        i64 y = st.fern_y;
        i64 shift_x = (st.ifs_sub == IFS_DUAL) ? FP_MILLI(3500) : 0LL;

        for (int i = 0; i < fern_steps; ++i) {
            unsigned r = (unsigned)(ifs_next_rng() % 100ULL);
            i64 nx, ny;
            if (r == 0u) {
                /* f1 (1%): stem */
                nx = 0;
                ny = (C_016 * y) >> FP_SHIFT;
            } else if (r < 86u) {
                /* f2 (85%): successively smaller leaflets */
                nx = ((C_085 * x + C_004 * y) >> FP_SHIFT);
                ny = ((-C_004 * x + C_085 * y) >> FP_SHIFT) + C_160;
            } else if (r < 93u) {
                /* f3 (7%): largest left leaflet */
                nx = ((C_020 * x - C_026 * y) >> FP_SHIFT);
                ny = ((C_023 * x + C_022 * y) >> FP_SHIFT) + C_160;
            } else {
                /* f4 (7%): largest right leaflet */
                nx = ((-C_015 * x + C_028 * y) >> FP_SHIFT);
                ny = ((C_026 * x + C_024 * y) >> FP_SHIFT) + C_044;
            }
            x = nx;
            y = ny;
            /* Skip first 16 burn-in steps right after reset */
            if (st.ifs_total_pts + (u64)i >= 16ULL) {
                ifs_plot_world(x + shift_x, y, x_min, x_max, y_min, y_max,
                               span_x, span_y, 0u);
            }
        }
        st.fern_x = x;
        st.fern_y = y;
        st.ifs_total_pts += (u64)fern_steps;
    }

    if (sierp_steps > 0) {
        /* 3 equilateral Sierpinski vertices */
        i64 vx[3], vy[3];
        if (st.ifs_sub == IFS_DUAL) {
            vx[0] = FP_MILLI(-3800); vy[0] = FP_MILLI(9200);
            vx[1] = FP_MILLI(-7200); vy[1] = FP_MILLI(1200);
            vx[2] = FP_MILLI( -400); vy[2] = FP_MILLI(1200);
        } else {
            vx[0] = FP_MILLI(    0); vy[0] = FP_MILLI( 950);
            vx[1] = FP_MILLI(-1120); vy[1] = FP_MILLI(-920);
            vx[2] = FP_MILLI( 1120); vy[2] = FP_MILLI(-920);
        }
        i64 sx = st.sierp_x;
        i64 sy = st.sierp_y;
        for (int i = 0; i < sierp_steps; ++i) {
            unsigned k = (unsigned)(ifs_next_rng() % 3ULL);
            sx = (sx + vx[k]) >> 1;
            sy = (sy + vy[k]) >> 1;
            if (i >= 12 || st.ifs_total_pts >= 32ULL) {
                ifs_plot_world(sx, sy, x_min, x_max, y_min, y_max,
                               span_x, span_y, IFS_TAG_BIT);
            }
        }
        st.sierp_x = sx;
        st.sierp_y = sy;
        st.ifs_total_pts += (u64)sierp_steps;
    }
}

/* =========================================================================
 * Shading: iter_buf -> 440x308 Viewport in ag_fb
 * ========================================================================= */

static inline unsigned shade_escape_val(unsigned short val, const unsigned *pal,
                                        unsigned interior_rgb) {
    if (val == ESC_INTERIOR) return interior_rgb;
    unsigned v = st.smooth_color ? (unsigned)val : ((unsigned)val & 0xff00u);
    /* 1 palette cycle every 32 iterations (smooth 8 steps per iteration) */
    unsigned idx = ((v >> 5) + (unsigned)st.color_phase) & 255u;
    return pal[idx];
}

static void shade_escape_rows(int y0, int y1) {
    const unsigned *pal = palette_lut[st.palette];
    unsigned interior_rgb = ag_blend(0x04060au, pal[0], 36);
    y0 = ag_clamp(y0, 0, VP_H);
    y1 = ag_clamp(y1, 0, VP_H);
    for (int y = y0; y < y1; ++y) {
        const unsigned short *src = iter_buf + y * VP_W;
        unsigned *dst = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; ++x) {
            dst[x] = shade_escape_val(src[x], pal, interior_rgb);
        }
    }
}

static void shade_ifs_viewport(void) {
    const unsigned *pal = palette_lut[st.palette];
    unsigned bg = ag_blend(0x05080fu, pal[0], 32);

    for (int y = 0; y < VP_H; ++y) {
        const unsigned short *row = iter_buf + y * VP_W;
        unsigned *dst = ag_fb + (VP_Y + y) * AG_W + VP_X;

        for (int x = 0; x < VP_W; ++x) {
            unsigned short raw = row[x];
            unsigned cnt = (unsigned)(raw & IFS_CNT_MASK);
            int is_sierp = (raw & IFS_TAG_BIT) != 0u;

            if (cnt > 0u) {
                /* Logarithmic HDR density mapping in pure integer */
                int l2 = log2_u64_q8((u64)cnt * 16ULL + 16ULL) - 1024;
                int gain = ag_clamp((l2 * 260) >> 10, 48, 255);
                int pal_base = is_sierp ? 128 : 96;
                if (st.palette == PAL_EMERALD && !is_sierp) pal_base = 104;
                int pal_idx = (pal_base + ((gain * 108) >> 8) + st.color_phase) & 255;
                unsigned col = pal[pal_idx];
                /* Boost luminous frond core on dense veins */
                if (gain > 196) {
                    col = ag_blend(col, 0xf2fff8u, (gain - 196) * 2);
                }
                dst[x] = ag_blend(bg, col, ag_clamp(gain + 48, 0, 255));
            } else if (st.ifs_glow) {
                /* Bioluminescent 4-neighbor micro-halo around bright fronds */
                unsigned n_sum = 0;
                int n_sierp = 0;
                if (x > 0) {
                    unsigned c = (unsigned)(row[x - 1] & IFS_CNT_MASK);
                    if (c) { n_sum += c; if (row[x - 1] & IFS_TAG_BIT) n_sierp = 1; }
                }
                if (x + 1 < VP_W) {
                    unsigned c = (unsigned)(row[x + 1] & IFS_CNT_MASK);
                    if (c) { n_sum += c; if (row[x + 1] & IFS_TAG_BIT) n_sierp = 1; }
                }
                if (y > 0) {
                    unsigned short u = iter_buf[(y - 1) * VP_W + x];
                    unsigned c = (unsigned)(u & IFS_CNT_MASK);
                    if (c) { n_sum += c; if (u & IFS_TAG_BIT) n_sierp = 1; }
                }
                if (y + 1 < VP_H) {
                    unsigned short d = iter_buf[(y + 1) * VP_W + x];
                    unsigned c = (unsigned)(d & IFS_CNT_MASK);
                    if (c) { n_sum += c; if (d & IFS_TAG_BIT) n_sierp = 1; }
                }
                if (n_sum > 0u) {
                    int halo = ag_clamp(24 + (log2_u64_q8((u64)n_sum + 1ULL) >> 4), 24, 96);
                    int pidx = ((n_sierp ? 136 : 108) + st.color_phase) & 255;
                    dst[x] = ag_blend(bg, pal[pidx], halo);
                } else {
                    dst[x] = bg;
                }
            } else {
                dst[x] = bg;
            }
        }
    }
}

/* =========================================================================
 * Progressive 2x -> 1x Fractal Renderer
 * ========================================================================= */

static void render_pass_2x(void) {
    if (st.mode == MODE_IFS) {
        ifs_clear_buffer();
        /* Instant rich initial burst (boosted when zoomed into fine fern leaflets) */
        int burst = 52000;
        if (st.span_x > 0 && st.span_x < st.default_span_x) {
            u64 z = (u64)st.default_span_x / (u64)st.span_x;
            if (z > 4ULL) z = 4ULL;
            burst = (int)(52000ULL * z);
        }
        ifs_step_chaos(burst);
        shade_ifs_viewport();
        st.render_stage = 2;
        st.refine_row = VP_H;
        return;
    }

    i64 span_x = st.span_x;
    i64 span_y = get_span_y(span_x);
    i64 x0 = st.cx - (span_x >> 1);
    int y_dn = mode_y_down(st.mode);
    i64 y_edge = y_dn ? (st.cy - (span_y >> 1)) : (st.cy + (span_y >> 1));

    for (int y = 0; y < VP_H; y += 2) {
        i64 ci = y_dn ? (y_edge + (span_y * (i64)y) / (i64)VP_H)
                      : (y_edge - (span_y * (i64)y) / (i64)VP_H);
        unsigned short *r0 = iter_buf + y * VP_W;
        unsigned short *r1 = iter_buf + (y + 1) * VP_W;
        for (int x = 0; x < VP_W; x += 2) {
            i64 cr = x0 + (span_x * (i64)x) / (i64)VP_W;
            unsigned short v = eval_escape_pixel(cr, ci);
            r0[x] = v;
            r0[x + 1] = v;
            r1[x] = v;
            r1[x + 1] = v;
        }
    }
    shade_escape_rows(0, VP_H);
    st.render_stage = 1;
    st.refine_row = 0;
}

/* Refine a horizontal slice of rows to exact 1x resolution (skipping already-computed even/even) */
static void render_refine_1x_slice(int max_rows) {
    if (st.mode == MODE_IFS || st.render_stage != 1) return;

    i64 span_x = st.span_x;
    i64 span_y = get_span_y(span_x);
    i64 x0 = st.cx - (span_x >> 1);
    int y_dn = mode_y_down(st.mode);
    i64 y_edge = y_dn ? (st.cy - (span_y >> 1)) : (st.cy + (span_y >> 1));

    int y_start = st.refine_row;
    int y_end = ag_min(y_start + max_rows, VP_H);

    for (int y = y_start; y < y_end; ++y) {
        i64 ci = y_dn ? (y_edge + (span_y * (i64)y) / (i64)VP_H)
                      : (y_edge - (span_y * (i64)y) / (i64)VP_H);
        unsigned short *row = iter_buf + y * VP_W;
        if ((y & 1) == 0) {
            /* Even row: even x already computed in 2x pass, compute odd x */
            for (int x = 1; x < VP_W; x += 2) {
                i64 cr = x0 + (span_x * (i64)x) / (i64)VP_W;
                row[x] = eval_escape_pixel(cr, ci);
            }
        } else {
            /* Odd row: compute all x */
            for (int x = 0; x < VP_W; ++x) {
                i64 cr = x0 + (span_x * (i64)x) / (i64)VP_W;
                row[x] = eval_escape_pixel(cr, ci);
            }
        }
    }

    shade_escape_rows(y_start, y_end);
    st.refine_row = y_end;
    if (st.refine_row >= VP_H) {
        st.render_stage = 2;
    }
}

static void finish_full_1x(void) {
    if (st.render_stage == 0) render_pass_2x();
    while (st.render_stage == 1) render_refine_1x_slice(VP_H);
}

static void invalidate_fractal(void) {
    st.render_stage = 0;
    st.refine_row = 0;
    st.ui_dirty = 1;
}

/* =========================================================================
 * View Control, Mode Switching, Landmarks & Navigation
 * ========================================================================= */

static void set_toast(const char *msg, long duration_ms) {
    ag_scpy(st.toast, msg, (int)sizeof(st.toast));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    st.toast_until_ms = now + duration_ms;
    st.ui_dirty = 1;
}

static void apply_julia_preset(int idx) {
    idx = ag_clamp(idx, 0, 3);
    st.julia_preset = idx;
    st.julia_re_c = JULIA_PRESETS[idx].re_c;
    st.julia_im_c = JULIA_PRESETS[idx].im_c;
    st.julia_cr = JULIA_PRESETS[idx].cr;
    st.julia_ci = JULIA_PRESETS[idx].ci;
    st.julia_orbit = 0;
}

static void reset_mode_view(int mode) {
    st.mode = ag_clamp(mode, 0, MODE_COUNT - 1);
    switch (st.mode) {
    case MODE_MANDELBROT:
        st.cx = LM_MANDEL[0].cr;
        st.cy = LM_MANDEL[0].ci;
        st.span_x = LM_MANDEL[0].span_x;
        st.default_span_x = LM_MANDEL[0].span_x;
        break;
    case MODE_JULIA:
        st.cx = 0;
        st.cy = 0;
        st.span_x = FP_MICRO(3500000);
        st.default_span_x = FP_MICRO(3500000);
        if (st.julia_preset < 0) apply_julia_preset(2); /* Spiral default */
        break;
    case MODE_BURNING_SHIP:
        st.cx = LM_SHIP[0].cr;
        st.cy = LM_SHIP[0].ci;
        st.span_x = LM_SHIP[0].span_x;
        st.default_span_x = LM_SHIP[0].span_x;
        break;
    case MODE_TRICORN:
        st.cx = LM_TRICORN[0].cr;
        st.cy = LM_TRICORN[0].ci;
        st.span_x = LM_TRICORN[0].span_x;
        st.default_span_x = LM_TRICORN[0].span_x;
        break;
    case MODE_IFS:
        if (st.ifs_sub == IFS_BARNSLEY) {
            st.cx = FP_MILLI(250);
            st.cy = FP_MILLI(5000);
            st.span_x = FP_MILLI(15200);
        } else if (st.ifs_sub == IFS_SIERPINSKI) {
            st.cx = 0;
            st.cy = FP_MILLI(20);
            st.span_x = FP_MILLI(3200);
        } else {
            /* Dual IFS: Sierpinski left, Barnsley Fern right */
            st.cx = 0;
            st.cy = FP_MILLI(5000);
            st.span_x = FP_MILLI(15600);
        }
        st.default_span_x = st.span_x;
        break;
    case MODE_MULTIBROT:
        st.cx = LM_MULTI[0].cr;
        st.cy = LM_MULTI[0].ci;
        st.span_x = LM_MULTI[0].span_x;
        st.default_span_x = LM_MULTI[0].span_x;
        break;
    }
    invalidate_fractal();
}

static const Landmark *current_landmarks(void) {
    switch (st.mode) {
    case MODE_MANDELBROT:   return LM_MANDEL;
    case MODE_BURNING_SHIP: return LM_SHIP;
    case MODE_TRICORN:      return LM_TRICORN;
    case MODE_MULTIBROT:    return LM_MULTI;
    default:                return (const Landmark *)0;
    }
}

static void apply_landmark(int idx) {
    const Landmark *lm = current_landmarks();
    if (!lm || idx < 0 || idx >= 4) return;
    st.cx = lm[idx].cr;
    st.cy = lm[idx].ci;
    st.span_x = lm[idx].span_x;
    if (idx == 0) {
        st.max_iters = DEF_ITERS;
    } else if (st.max_iters < lm[idx].min_iters) {
        st.max_iters = lm[idx].min_iters;
    }
    invalidate_fractal();
}

static void zoom_by(int zoom_in) {
    /* Min span = 3584 Q28 units (~262,144x zoom at default 3.5 -> 8 units/px!).
     * Max span = 4x default view (~14.0..62.0). */
    i64 min_span = 3584LL;
    i64 max_span = st.default_span_x << 2;
    if (max_span > (64LL << FP_SHIFT)) max_span = (64LL << FP_SHIFT);
    if (zoom_in) {
        i64 ns = st.span_x >> 1;
        if (ns < min_span) ns = min_span;
        if (ns != st.span_x) {
            st.span_x = ns;
            invalidate_fractal();
        }
    } else {
        i64 ns = st.span_x << 1;
        if (ns > max_span) ns = max_span;
        if (ns != st.span_x) {
            st.span_x = ns;
            invalidate_fractal();
        }
    }
}

static void pan_view(int dx_dir, int dy_dir) {
    i64 step_x = st.span_x / 5LL;
    i64 step_y = get_span_y(st.span_x) / 5LL;
    if (step_x < 1) step_x = 1;
    if (step_y < 1) step_y = 1;
    st.cx += (i64)dx_dir * step_x;
    if (mode_y_down(st.mode)) {
        st.cy += (i64)dy_dir * step_y;
    } else {
        st.cy -= (i64)dy_dir * step_y;
    }
    /* Keep center safely bounded within [-32, +32] */
    i64 lim = 32LL << FP_SHIFT;
    if (st.cx < -lim) st.cx = -lim;
    if (st.cx > lim) st.cx = lim;
    if (st.cy < -lim) st.cy = -lim;
    if (st.cy > lim) st.cy = lim;
    invalidate_fractal();
}

static void handle_viewport_click(int lx, int ly) {
    i64 span_x = st.span_x;
    i64 span_y = get_span_y(span_x);
    i64 click_r = st.cx - (span_x >> 1) + (span_x * (i64)lx) / (i64)VP_W;
    i64 click_i;
    if (mode_y_down(st.mode)) {
        click_i = st.cy - (span_y >> 1) + (span_y * (i64)ly) / (i64)VP_H;
    } else {
        click_i = st.cy + (span_y >> 1) - (span_y * (i64)ly) / (i64)VP_H;
    }
    st.cx = click_r;
    st.cy = click_i;
    if (st.click_tool == TOOL_ZOOM_IN) {
        zoom_by(1);
    } else if (st.click_tool == TOOL_ZOOM_OUT) {
        zoom_by(0);
    }
    invalidate_fractal();
}

/* =========================================================================
 * BMP Export (/home/user/fractal.bmp with auto-numbering on EEXIST)
 * ========================================================================= */

static long export_interactive_bmp(void) {
    /* Ensure crisp 1x full resolution with pure unoccluded viewport */
    finish_full_1x();
    if (st.mode == MODE_IFS) shade_ifs_viewport();
    else shade_escape_rows(0, VP_H);

    char path[64];
    long rc = -VIBE_EEXIST;

    if (st.export_seq == 0) {
        ag_scpy(path, "/home/user/fractal.bmp", (int)sizeof(path));
        rc = ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
        if (rc >= 54) {
            st.export_seq = 1;
        }
    }

    if (rc == -VIBE_EEXIST) {
        for (int n = st.export_seq > 0 ? st.export_seq : 1; n < 100; ++n) {
            path[0] = 0;
            str_cat(path, (int)sizeof(path), "/home/user/fractal-");
            str_cat_u64(path, (int)sizeof(path), (u64)n);
            str_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
            if (rc >= 54) {
                st.export_seq = n + 1;
                break;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 54) {
        char msg[72];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Saved ");
        str_cat(msg, (int)sizeof(msg), path);
        set_toast(msg, 3000);
    } else {
        set_toast("BMP export failed (check /home/user)", 2500);
    }
    return rc;
}

/* =========================================================================
 * Custom Studio Slider (Formatted Fixed-Point +/-D.DD for Julia Re/Im)
 * ========================================================================= */

static int vf_slider_fp2(int x, int y, int w, int h, const char *label,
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
    int mid = (vmax > vmin) ? ((0 - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    /* Zero tick mark */
    ag_rect(x + 2 + mid, y + 2, 1, h - 4, AG_BORDER2);
    /* Fill from zero to value */
    int fx0 = ag_min(mid, pct), fx1 = ag_max(mid, pct);
    if (fx1 > fx0) ag_rect(x + 2 + fx0, y + 2, fx1 - fx0, h - 4, ag_blend(AG_PANEL2, AG_ACCENT2, 145));
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, AG_ACCENT2);
    if (label) ag_text_clip(x + 5, y + (h - 7) / 2, w - 42, label, AG_TEXT);
    char num[16];
    fmt_hundredths(num, (int)sizeof(num), v);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, y + (h - 7) / 2, num, AG_TEXT);
    return changed;
}

/* =========================================================================
 * Studio UI Chrome, Sidebar Controls & Reticle Overlay
 * ========================================================================= */

static int draw_and_interact_ui(int clicked, int mx, int my, int *quit_out) {
    int ui_action = 0;

    /* Workspace background (never clobbering the 440x308 fractal pixels!) */
    ag_rect(0, 24, VP_X, AG_H - 42, AG_BG);
    ag_rect(VP_X, 24, AG_W - VP_X, VP_Y - 24, AG_BG);
    ag_rect(VP_X, VP_Y + VP_H, AG_W - VP_X, AG_H - 18 - (VP_Y + VP_H), AG_BG);
    ag_rect(VP_X + VP_W, VP_Y, AG_W - (VP_X + VP_W), VP_H, AG_BG);

    /* Viewport double-bevel studio frame */
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_BORDER2);

    /* Subtle refinement progress bar along bottom viewport border */
    if (st.mode != MODE_IFS && st.render_stage == 1) {
        int pw = (st.refine_row * VP_W) / VP_H;
        ag_rect(VP_X, VP_Y + VP_H, pw, 2, MODE_ACCENTS[st.mode]);
    }

    /* Optional subtle center reticle overlay (restore underlying pixels first so alpha never compounds) */
    if (st.show_reticle && st.mode != MODE_IFS) {
        const unsigned *pal = palette_lut[st.palette];
        unsigned interior_rgb = ag_blend(0x04060au, pal[0], 36);
        int rx0 = VP_W / 2;
        int ry0 = VP_H / 2;
        for (int dx = -9; dx <= 9; ++dx) {
            unsigned rgb = shade_escape_val(iter_buf[ry0 * VP_W + rx0 + dx], pal, interior_rgb);
            ag_px(VP_X + rx0 + dx, VP_Y + ry0, rgb);
        }
        for (int dy = -9; dy <= 9; ++dy) {
            unsigned rgb = shade_escape_val(iter_buf[(ry0 + dy) * VP_W + rx0], pal, interior_rgb);
            ag_px(VP_X + rx0, VP_Y + ry0 + dy, rgb);
        }
        int rcx = VP_X + rx0;
        int rcy = VP_Y + ry0;
        ag_rect_a(rcx - 9, rcy, 6, 1, 0xffffffu, 160);
        ag_rect_a(rcx + 4, rcy, 6, 1, 0xffffffu, 160);
        ag_rect_a(rcx, rcy - 9, 1, 6, 0xffffffu, 160);
        ag_rect_a(rcx, rcy + 4, 1, 6, 0xffffffu, 160);
    }

    /* Handle viewport click */
    if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        handle_viewport_click(mx - VP_X, my - VP_Y);
        ui_action = 1;
    }

    /* Top Bar */
    char badge[28];
    badge[0] = 0;
    if (st.mode == MODE_IFS) {
        str_cat(badge, (int)sizeof(badge), "IFS ");
        if (st.ifs_total_pts >= 1000000ULL) {
            str_cat_u64(badge, (int)sizeof(badge), st.ifs_total_pts / 1000000ULL);
            str_cat_char(badge, (int)sizeof(badge), '.');
            str_cat_u64(badge, (int)sizeof(badge), (st.ifs_total_pts % 1000000ULL) / 100000ULL);
            str_cat_char(badge, (int)sizeof(badge), 'M');
        } else {
            str_cat_u64(badge, (int)sizeof(badge), st.ifs_total_pts / 1000ULL);
            str_cat_char(badge, (int)sizeof(badge), 'K');
        }
    } else {
        str_cat(badge, (int)sizeof(badge), "Z:");
        char zbuf[16];
        fmt_zoom_str(zbuf, (int)sizeof(zbuf), st.default_span_x, st.span_x);
        str_cat(badge, (int)sizeof(badge), zbuf);
        int is_crisp_1x = (st.render_stage >= 2) &&
                          !(st.mode == MODE_JULIA && st.julia_orbit);
        str_cat(badge, (int)sizeof(badge), is_crisp_1x ? " 1x" : " 2x");
    }

    char subtitle[44];
    ag_scpy(subtitle, MODE_TITLES[st.mode], (int)sizeof(subtitle));
    if (st.mode == MODE_JULIA) {
        if (st.julia_orbit) str_cat(subtitle, (int)sizeof(subtitle), " [Orbit]");
        else if (st.julia_preset >= 0) {
            str_cat(subtitle, (int)sizeof(subtitle), " [");
            str_cat(subtitle, (int)sizeof(subtitle), JULIA_PRESETS[st.julia_preset].name);
            str_cat(subtitle, (int)sizeof(subtitle), "]");
        }
    }
    ag_topbar("VibeFractal", subtitle, badge);

    /* Left Studio Sidebar Panel */
    ag_panel(SB_X, SB_Y, SB_W, SB_H, AG_PANEL, AG_BORDER);

    /* Section 1: 6 Fractal Modes (y = 30..96) */
    ag_text(IX, 30, "FRACTAL MODES (1-6)", AG_MUTED);
    for (int m = 0; m < MODE_COUNT; ++m) {
        int bx = IX + (m & 1) * 92;
        int by = 40 + (m >> 1) * 19;
        if (ag_button(bx, by, 88, 17, MODE_LABELS[m],
                      st.mode == m, MODE_ACCENTS[m], clicked, mx, my)) {
            reset_mode_view(m);
            ui_action = 1;
        }
    }
    ag_rect(IX, 98, IW, 1, AG_BORDER);

    /* Section 2: Parameters & Mode Controls (y = 102..195) */
    if (ag_slider(IX, 102, IW, 16, st.mode == MODE_IFS ? "RATE" : "ITERS",
                  &st.max_iters, MIN_ITERS, MAX_ITERS, clicked, mx, my)) {
        if (st.mode != MODE_IFS) invalidate_fractal();
        ui_action = 1;
    }

    if (st.mode == MODE_JULIA) {
        if (vf_slider_fp2(IX, 121, IW, 16, "Re(c)", &st.julia_re_c, -150, 150,
                          clicked, mx, my)) {
            st.julia_cr = ((i64)st.julia_re_c * FP_ONE) / 100LL;
            st.julia_preset = -1;
            st.julia_orbit = 0;
            invalidate_fractal();
            ui_action = 1;
        }
        if (vf_slider_fp2(IX, 140, IW, 16, "Im(c)", &st.julia_im_c, -150, 150,
                          clicked, mx, my)) {
            st.julia_ci = ((i64)st.julia_im_c * FP_ONE) / 100LL;
            st.julia_preset = -1;
            st.julia_orbit = 0;
            invalidate_fractal();
            ui_action = 1;
        }
        /* Presets: Dendrite, Rabbit, Spiral, Dragon + Orbit toggle */
        for (int p = 0; p < 3; ++p) {
            int bx = IX + p * 61;
            if (ag_button(bx, 159, 58, 16, JULIA_PRESETS[p].name,
                          st.julia_preset == p && !st.julia_orbit,
                          AG_ACCENT2, clicked, mx, my)) {
                apply_julia_preset(p);
                reset_mode_view(MODE_JULIA);
                ui_action = 1;
            }
        }
        if (ag_button(IX, 178, 88, 16, JULIA_PRESETS[3].name,
                      st.julia_preset == 3 && !st.julia_orbit,
                      AG_ACCENT2, clicked, mx, my)) {
            apply_julia_preset(3);
            reset_mode_view(MODE_JULIA);
            ui_action = 1;
        }
        if (ag_button(IX + 92, 178, 88, 16, st.julia_orbit ? "Orbit: ON" : "Orbit:OFF",
                      st.julia_orbit, AG_OK, clicked, mx, my)) {
            st.julia_orbit = !st.julia_orbit;
            if (!st.julia_orbit) {
                st.render_stage = 1;
                st.refine_row = 0;
            }
            ui_action = 1;
        }
    } else if (st.mode == MODE_IFS) {
        ag_text(IX, 121, "IFS CHAOS GAME", AG_MUTED);
        if (ag_button(IX, 131, 88, 17, "Barnsley",
                      st.ifs_sub == IFS_BARNSLEY, AG_OK, clicked, mx, my)) {
            st.ifs_sub = IFS_BARNSLEY;
            reset_mode_view(MODE_IFS);
            ui_action = 1;
        }
        if (ag_button(IX + 92, 131, 88, 17, "Sierpinski",
                      st.ifs_sub == IFS_SIERPINSKI, AG_ACCENT, clicked, mx, my)) {
            st.ifs_sub = IFS_SIERPINSKI;
            reset_mode_view(MODE_IFS);
            ui_action = 1;
        }
        if (ag_button(IX, 151, 88, 17, "Dual IFS",
                      st.ifs_sub == IFS_DUAL, AG_ACCENT2, clicked, mx, my)) {
            st.ifs_sub = IFS_DUAL;
            reset_mode_view(MODE_IFS);
            ui_action = 1;
        }
        if (ag_button(IX + 92, 151, 88, 17, st.ifs_live ? "Live: ON" : "Live:OFF",
                      st.ifs_live, AG_OK, clicked, mx, my)) {
            st.ifs_live = !st.ifs_live;
            ui_action = 1;
        }
        if (ag_button(IX, 171, 88, 17, "Regrow", 0, AG_WARN, clicked, mx, my)) {
            invalidate_fractal();
            ui_action = 1;
        }
        if (ag_button(IX + 92, 171, 88, 17, st.ifs_glow ? "Glow: ON" : "Glow:OFF",
                      st.ifs_glow, AG_ACCENT, clicked, mx, my)) {
            st.ifs_glow = !st.ifs_glow;
            st.recolor_dirty = 1;
            ui_action = 1;
        }
    } else {
        const Landmark *lm = current_landmarks();
        ag_text(IX, 121, "LANDMARKS & SHADE", AG_MUTED);
        if (lm) {
            for (int i = 0; i < 4; ++i) {
                int bx = IX + (i & 1) * 92;
                int by = 131 + (i >> 1) * 20;
                int active = (i64_abs(st.cx - lm[i].cr) < (lm[i].span_x >> 3)) &&
                             (i64_abs(st.cy - lm[i].ci) < (lm[i].span_x >> 3)) &&
                             (st.span_x == lm[i].span_x);
                if (ag_button(bx, by, 88, 17, lm[i].name, active,
                              MODE_ACCENTS[st.mode], clicked, mx, my)) {
                    apply_landmark(i);
                    ui_action = 1;
                }
            }
        }
        if (ag_button(IX, 171, 88, 17, st.smooth_color ? "Smooth:ON" : "Smooth:OF",
                      st.smooth_color, AG_ACCENT, clicked, mx, my)) {
            st.smooth_color = !st.smooth_color;
            st.recolor_dirty = 1;
            ui_action = 1;
        }
        if (ag_button(IX + 92, 171, 88, 17, st.show_reticle ? "Cross: ON" : "Cross:OFF",
                      st.show_reticle, AG_ACCENT2, clicked, mx, my)) {
            st.show_reticle = !st.show_reticle;
            st.recolor_dirty = 1;
            ui_action = 1;
        }
    }
    ag_rect(IX, 197, IW, 1, AG_BORDER);

    /* Section 3: 6 Palettes + Live Gradient Bar (y = 201..246) */
    ag_text(IX, 201, "PALETTE", AG_MUTED);
    /* Live 130x7 palette preview strip */
    int gx = IX + 50, gw = 130;
    ag_frame(gx - 1, 200, gw + 2, 9, AG_BORDER);
    for (int i = 0; i < gw; ++i) {
        int pidx = (((i * 256) / gw) + st.color_phase) & 255;
        ag_rect(gx + i, 201, 1, 7, palette_lut[st.palette][pidx]);
    }
    for (int p = 0; p < PAL_COUNT; ++p) {
        int bx = IX + (p % 3) * 61;
        int by = 211 + (p / 3) * 18;
        if (ag_button(bx, by, 58, 16, PAL_NAMES[p],
                      st.palette == p, palette_lut[p][140], clicked, mx, my)) {
            st.palette = p;
            st.recolor_dirty = 1;
            ui_action = 1;
        }
    }
    ag_rect(IX, 248, IW, 1, AG_BORDER);

    /* Section 4: Click Tool, Zoom, Export & Telemetry (y = 252..338) */
    ag_text(IX, 252, "CLICK TOOL & ACTIONS", AG_MUTED);
    if (ag_button(IX, 262, 58, 16, "Zoom +",
                  st.click_tool == TOOL_ZOOM_IN, AG_ACCENT, clicked, mx, my)) {
        st.click_tool = TOOL_ZOOM_IN;
        ui_action = 1;
    }
    if (ag_button(IX + 61, 262, 58, 16, "Zoom -",
                  st.click_tool == TOOL_ZOOM_OUT, AG_WARN, clicked, mx, my)) {
        st.click_tool = TOOL_ZOOM_OUT;
        ui_action = 1;
    }
    if (ag_button(IX + 122, 262, 58, 16, "Pan",
                  st.click_tool == TOOL_PAN, AG_OK, clicked, mx, my)) {
        st.click_tool = TOOL_PAN;
        ui_action = 1;
    }

    if (ag_button(IX, 281, 43, 16, "+2x", 0, AG_ACCENT, clicked, mx, my)) {
        zoom_by(1);
        ui_action = 1;
    }
    if (ag_button(IX + 45, 281, 43, 16, "-2x", 0, AG_WARN, clicked, mx, my)) {
        zoom_by(0);
        ui_action = 1;
    }
    if (ag_button(IX + 90, 281, 43, 16, "Reset", 0, AG_ACCENT2, clicked, mx, my)) {
        st.max_iters = DEF_ITERS;
        st.color_phase = 0;
        st.color_wave = 0;
        st.julia_orbit = 0;
        reset_mode_view(st.mode);
        ui_action = 1;
    }
    if (ag_button(IX + 135, 281, 45, 16, "Phase", st.color_wave, AG_OK, clicked, mx, my)) {
        st.color_phase = (st.color_phase + 24) & 255;
        st.recolor_dirty = 1;
        ui_action = 1;
    }

    if (ag_button(IX, 300, 120, 16, "Export BMP", 0, AG_OK, clicked, mx, my)) {
        export_interactive_bmp();
        ui_action = 1;
    }
    if (ag_button(IX + 124, 300, 56, 16, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        if (quit_out) *quit_out = 1;
        ui_action = 1;
    }

    /* Live Coordinate & Zoom Telemetry Well (y = 319..337) */
    ag_panel(IX, 319, IW, 19, AG_WELL, AG_BORDER);
    char line1[36];
    line1[0] = 0;
    str_cat(line1, (int)sizeof(line1), "R:");
    str_cat_fp(line1, (int)sizeof(line1), st.cx, 4, 1);
    str_cat(line1, (int)sizeof(line1), " I:");
    str_cat_fp(line1, (int)sizeof(line1), st.cy, 4, 1);
    ag_text_clip(IX + 4, 321, IW - 8, line1, AG_TEXT);

    char line2[36];
    line2[0] = 0;
    if (st.mode == MODE_IFS) {
        str_cat(line2, (int)sizeof(line2), "Pts:");
        str_cat_u64(line2, (int)sizeof(line2), st.ifs_total_pts);
        str_cat(line2, (int)sizeof(line2), " ");
        str_cat(line2, (int)sizeof(line2), PAL_NAMES[st.palette]);
    } else {
        str_cat(line2, (int)sizeof(line2), "Z:");
        char zbuf[16];
        fmt_zoom_str(zbuf, (int)sizeof(zbuf), st.default_span_x, st.span_x);
        str_cat(line2, (int)sizeof(line2), zbuf);
        str_cat(line2, (int)sizeof(line2), " It:");
        str_cat_u64(line2, (int)sizeof(line2), (u64)st.max_iters);
        str_cat(line2, (int)sizeof(line2), " ");
        str_cat(line2, (int)sizeof(line2), PAL_NAMES[st.palette]);
    }
    ag_text_clip(IX + 4, 330, IW - 8, line2, AG_ACCENT);

    /* Bottom Status Bar */
    long now = vibe_clock_ms();
    int show_toast = (now >= 0 && now < st.toast_until_ms && st.toast[0] != 0);
    const char *left_hint;
    if (show_toast) {
        left_hint = st.toast;
    } else if (st.mode == MODE_JULIA) {
        left_hint = "Click:Zoom WASD:Pan Space:Orbit +/-:Zoom P:Palette S/E:BMP R:Reset Q:Quit";
    } else if (st.mode == MODE_IFS) {
        left_hint = "Click:Zoom WASD:Pan Space:Live +/-:Zoom P:Palette S/E:BMP R:Reset Q:Quit";
    } else {
        left_hint = "Click:Zoom WASD:Pan +/-:Zoom 1-6:Mode P:Palette S/E:BMP R:Reset Q:Quit";
    }

    char right_stat[32];
    right_stat[0] = 0;
    str_cat(right_stat, (int)sizeof(right_stat), MODE_SHORT[st.mode]);
    str_cat(right_stat, (int)sizeof(right_stat), " ");
    str_cat(right_stat, (int)sizeof(right_stat), PAL_NAMES[st.palette]);
    ag_statusbar(left_hint, right_stat);

    return ui_action;
}

/* =========================================================================
 * Allocation, Initialization, CLI Usage & Self-Test
 * ========================================================================= */

static int alloc_buffers(int open_canvas) {
    if (open_canvas) {
        int rc = ag_init();
        if (rc < 0) return rc;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }
    if (!iter_buf) {
        iter_buf = (unsigned short *)vibe_alloc((unsigned)(VP_PIXELS * sizeof(unsigned short)));
        if (!iter_buf) return -VIBE_ENOMEM;
    }
    init_log2_lut();
    init_palettes();
    return 0;
}

static void init_app_state(void) {
    vu_memset(&st, 0, sizeof(st));
    st.mode = MODE_MANDELBROT;
    st.palette = PAL_ULTRA;
    st.click_tool = TOOL_ZOOM_IN;
    st.max_iters = DEF_ITERS;
    st.smooth_color = 1;
    st.show_reticle = 0;
    st.ifs_sub = IFS_DUAL;
    st.ifs_live = 1;
    st.ifs_glow = 1;
    st.ifs_rng = 0x9e3779b97f4a7c15ULL;
    apply_julia_preset(2); /* Spiral preset ready */
    reset_mode_view(MODE_MANDELBROT);
}

static void print_usage(void) {
    vibe_print(
        "VibeFractal - 6-Mode Fractal Explorer & Deep Zoom Studio (640x360)\n"
        "Usage: vibefractal [--help | --self-test]\n"
        "  --help       Print this usage message and exit 0\n"
        "  --self-test  Verify Mandelbrot (0,0) interior & (2,0) exterior escape,\n"
        "               render all 6 modes offscreen, export /home/user/vibefractal-test.bmp,\n"
        "               print 'vibefractal: OK', and exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  1-6          Switch fractal mode (Mandelbrot, Julia, Burning Ship,\n"
        "               Tricorn, Sierpinski & Barnsley Fern IFS, Multibrot z^3+c)\n"
        "  Click view   Center & zoom 2x in (or Zoom Out / Pan via sidebar tool)\n"
        "  + / -        Zoom 2x in / Zoom 2x out (up to 262,144x deep zoom)\n"
        "  w/a/s/d      Pan view (Up / Left / Down / Right)\n"
        "  Space        Toggle Julia smooth orbit / IFS live chaos-game growth\n"
        "  [ / ]        Decrease / Increase max iterations (24..256)\n"
        "  p / c        Cycle 6 palettes / Shift color phase\n"
        "  z            Cycle click tool (Zoom+ / Zoom- / Pan)\n"
        "  r            Reset view for current fractal mode\n"
        "  Shift+S / e  Export viewport as 24-bit BMP (/home/user/fractal.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_buffers(0) < 0) {
        vibe_print("vibefractal: FAIL alloc\n");
        return 1;
    }
    init_app_state();

    /* 1. Verify Mandelbrot interior (0,0) & period-2 bulb (-1,0) */
    unsigned short m_origin = eval_mandelbrot(0, 0, 128);
    if (m_origin != ESC_INTERIOR) {
        vibe_print("vibefractal: FAIL mandelbrot(0,0) expected interior\n");
        return 1;
    }
    unsigned short m_bulb = eval_mandelbrot(-FP_ONE, 0, 128);
    if (m_bulb != ESC_INTERIOR) {
        vibe_print("vibefractal: FAIL mandelbrot(-1,0) expected interior\n");
        return 1;
    }

    /* 2. Verify Mandelbrot exterior (2,0) escapes rapidly (z0=0, z1=2, z2=6) */
    unsigned short m_ext = eval_mandelbrot(FP_TWO, 0, 128);
    int ext_iter = (int)(m_ext >> 8);
    if (m_ext == ESC_INTERIOR || ext_iter < 1 || ext_iter > 4) {
        vibe_print("vibefractal: FAIL mandelbrot(2,0) unexpected escape count\n");
        return 1;
    }

    /* 3. Verify Multibrot (0,0) interior & (2,0) exterior */
    if (eval_multibrot(0, 0, 96) != ESC_INTERIOR ||
        eval_multibrot(FP_TWO, 0, 96) == ESC_INTERIOR) {
        vibe_print("vibefractal: FAIL multibrot check\n");
        return 1;
    }

    /* 4. Exercise all 6 fractal modes offscreen (including IFS chaos game) */
    for (int m = MODE_COUNT - 1; m >= 0; --m) {
        reset_mode_view(m);
        render_pass_2x();
        if (m == MODE_IFS) {
            int lit = 0;
            for (int i = 0; i < VP_PIXELS; ++i) {
                if ((iter_buf[i] & IFS_CNT_MASK) != 0u) ++lit;
            }
            if (lit < 500) {
                vibe_print("vibefractal: FAIL ifs chaos game density\n");
                return 1;
            }
        }
    }

    /* 5. Render full-resolution 1x Mandelbrot studio frame & verify contrast */
    reset_mode_view(MODE_MANDELBROT);
    finish_full_1x();
    draw_and_interact_ui(0, 0, 0, (int *)0);

    int interior_px = 0, exterior_px = 0;
    for (int i = 0; i < VP_PIXELS; ++i) {
        if (iter_buf[i] == ESC_INTERIOR) ++interior_px;
        else ++exterior_px;
    }
    if (interior_px < 10000 || exterior_px < 50000) {
        vibe_print("vibefractal: FAIL mandelbrot viewport coverage\n");
        return 1;
    }

    /* 6. Export verified 24-bit BMP to /home/user/vibefractal-test.bmp */
    const char *out_path = "/home/user/vibefractal-test.bmp";
    long rc = ag_save_bmp_region(out_path, VP_X, VP_Y, VP_W, VP_H);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibefractal: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibefractal: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibefractal: OK\n");
    return 0;
}

/* =========================================================================
 * Interactive Main Loop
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
        vibe_print("vibefractal: unknown argument\n");
        print_usage();
        return 1;
    }

    if (alloc_buffers(1) < 0) {
        vibe_print("vibefractal: unable to open 640x360 canvas\n");
        return 1;
    }

    init_app_state();
    long last_anim_ms = vibe_clock_ms();
    if (last_anim_ms < 0) last_anim_ms = 0;

    int quit = 0;
    while (!quit) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                quit = 1;
                break;
            }
            if (k >= '1' && k <= '6') {
                reset_mode_view((int)(k - '1'));
            } else if (k == '+' || k == '=') {
                zoom_by(1);
            } else if (k == '-' || k == '_') {
                zoom_by(0);
            } else if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                pan_view(0, -1);
            } else if (k == 's' || k == 'k' || k == 'K') {
                pan_view(0, 1);
            } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                pan_view(-1, 0);
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                pan_view(1, 0);
            } else if (k == 'r' || k == 'R') {
                st.max_iters = DEF_ITERS;
                st.color_phase = 0;
                st.color_wave = 0;
                st.julia_orbit = 0;
                reset_mode_view(st.mode);
            } else if (k == 'p' || k == 'P') {
                st.palette = (st.palette + 1) % PAL_COUNT;
                st.recolor_dirty = 1;
            } else if (k == 'c' || k == 'C') {
                st.color_phase = (st.color_phase + 24) & 255;
                st.recolor_dirty = 1;
            } else if (k == ' ') {
                if (st.mode == MODE_JULIA) {
                    st.julia_orbit = !st.julia_orbit;
                    if (!st.julia_orbit) {
                        st.render_stage = 1;
                        st.refine_row = 0;
                    }
                    st.ui_dirty = 1;
                } else if (st.mode == MODE_IFS) {
                    st.ifs_live = !st.ifs_live;
                    st.ui_dirty = 1;
                } else {
                    st.color_wave = !st.color_wave;
                    st.ui_dirty = 1;
                }
            } else if (k == '[') {
                st.max_iters = ag_clamp(st.max_iters - 16, MIN_ITERS, MAX_ITERS);
                if (st.mode != MODE_IFS) invalidate_fractal();
                else st.ui_dirty = 1;
            } else if (k == ']') {
                st.max_iters = ag_clamp(st.max_iters + 16, MIN_ITERS, MAX_ITERS);
                if (st.mode != MODE_IFS) invalidate_fractal();
                else st.ui_dirty = 1;
            } else if (k == 'z' || k == 'Z') {
                st.click_tool = (st.click_tool + 1) % TOOL_COUNT;
                st.ui_dirty = 1;
            } else if (k == 'S' || k == 'e' || k == 'E') {
                export_interactive_bmp();
            }
        }
        if (quit) break;

        /* 2. Drain mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (draw_and_interact_ui(1, (int)mx, (int)my, &quit)) {
                st.ui_dirty = 1;
            }
            if (quit) break;
        }
        if (quit) break;

        /* 3. Live time-stepped animations (Julia orbit, IFS chaos game, color wave) */
        long now_ms = vibe_clock_ms();
        if (now_ms < 0) now_ms = last_anim_ms + 16;
        long dt = now_ms - last_anim_ms;

        int animating = (st.mode == MODE_JULIA && st.julia_orbit) ||
                        (st.mode == MODE_IFS && st.ifs_live) ||
                        st.color_wave;

        if (animating && dt >= 32) {
            last_anim_ms = now_ms;
            if (st.mode == MODE_JULIA && st.julia_orbit) {
                /* Classic 0.7885 * e^(i*theta) tour hugging the Mandelbrot cardioid */
                st.julia_angle = (st.julia_angle + 16) % 3600;
                i64 r = FP_MICRO(788500);
                st.julia_cr = (r * cos_q28_d10(st.julia_angle)) >> FP_SHIFT;
                st.julia_ci = (r * sin_q28_d10(st.julia_angle)) >> FP_SHIFT;
                st.julia_re_c = ag_clamp((int)((st.julia_cr * 100LL) >> FP_SHIFT), -150, 150);
                st.julia_im_c = ag_clamp((int)((st.julia_ci * 100LL) >> FP_SHIFT), -150, 150);
                st.julia_preset = -1;
                /* Fast 2x real-time morphing while animating; snaps to 1x when paused */
                render_pass_2x();
                st.render_stage = 2; /* stay 2x until paused */
                st.ui_dirty = 1;
            }
            if (st.mode == MODE_IFS && st.ifs_live && st.render_stage >= 2) {
                int batch = st.max_iters * 96;
                ifs_step_chaos(batch);
                st.recolor_dirty = 1;
            }
            if (st.color_wave) {
                st.color_phase = (st.color_phase + 2) & 255;
                st.recolor_dirty = 1;
            }
        }

        /* 4. Progressive 2x -> 1x rendering & frame presentation */
        int need_present = 0;

        if (st.render_stage == 0) {
            render_pass_2x();
            st.recolor_dirty = 0;
            need_present = 1;
        } else if (st.render_stage == 1) {
            render_refine_1x_slice(REFINE_SLICE_ROWS);
            if (st.recolor_dirty) {
                shade_escape_rows(0, VP_H);
                st.recolor_dirty = 0;
            }
            need_present = 1;
        } else if (st.recolor_dirty) {
            if (st.mode == MODE_IFS) shade_ifs_viewport();
            else shade_escape_rows(0, VP_H);
            st.recolor_dirty = 0;
            need_present = 1;
        }

        if (need_present || st.ui_dirty) {
            draw_and_interact_ui(0, 0, 0, (int *)0);
            st.ui_dirty = 0;
            if (ag_present() < 0) break;
        }

        /* 5. Yield or sleep cleanly */
        if (st.render_stage == 1) {
            if (vibe_sleep(0) < 0) break;
        } else if (animating) {
            if (vibe_sleep(16) < 0) break;
        } else {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
