/* VibePlot - Interactive Scientific Graphing Calculator, Parametric Curve
 * Plotter & CSV Data Visualizer for VibeOS (640x360).
 * Pure integer fixed-point math via art_gfx.h + vibe_util.h. Zero libc. */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * 1. Layout Geometry, Palette & Constants
 * ========================================================================= */

#define PLOT_X 6
#define PLOT_Y 50
#define PLOT_W 432 /* Exact 3:2 ratio with PLOT_H (3 * 144) */
#define PLOT_H 288 /* Exact 3:2 ratio with PLOT_W (2 * 144) */

#define SIDE_X 444
#define SIDE_Y 50
#define SIDE_W 190
#define SIDE_H 288

/* Export BMP exact 3:1 integer downsample of 432x288 viewport -> 144x96 */
#define BMP_W 144
#define BMP_H 96

/* Scientific Neon Palette (harmonized with ArtCraft Dark Studio) */
#define VP_PLOT_BG   0x070b12u
#define VP_GRID_MIN  0x0e1726u
#define VP_GRID_MAJ  0x1a2840u
#define VP_POLAR_RNG 0x1a2d4au
#define VP_POLAR_SPK 0x142238u
#define VP_AXIS      0x526b91u
#define VP_TICK_TXT  0x8ea4c8u

#define VP_C1        0x22d3eeu /* Neon Cyan    */
#define VP_C1_GLOW   0x0c4a6eu
#define VP_C2        0xf472b6u /* Neon Magenta */
#define VP_C2_GLOW   0x5b1d45u
#define VP_C3        0x4ade80u /* Neon Lime    */
#define VP_C3_GLOW   0x14532du
#define VP_DERIV     0xfbbf24u /* Neon Amber   */
#define VP_DERIV_GL  0x5c3c0au
#define VP_INT_POS   0x22d3eeu
#define VP_INT_NEG   0xf43f5eu
#define VP_CROSS     0xfde047u /* Bright Gold  */
#define VP_MEAN      0xf59e0bu

/* Application Modes */
enum {
    MODE_FUNC = 0,
    MODE_PARAM = 1,
    MODE_CSV = 2
};

/* Coordinate Grid Overlay Modes */
enum {
    GRID_CART = 0,
    GRID_POLAR = 1,
    GRID_BOTH = 2
};

/* Function Presets */
enum {
    FPRE_HARMONIC = 0,
    FPRE_DAMPED = 1,
    FPRE_POLY = 2,
    FPRE_FOURIER = 3
};

/* Fourier Waveforms */
enum {
    FWAVE_SQUARE = 0,
    FWAVE_TRIANGLE = 1,
    FWAVE_SAW = 2
};

/* Parametric / Polar Families */
enum {
    PFAM_LISSAJOUS = 0,
    PFAM_ROSE = 1,
    PFAM_SPIRO = 2
};

/* CSV Chart Types */
enum {
    CHART_LINE = 0,
    CHART_BAR = 1,
    CHART_SCATTER = 2
};

/* =========================================================================
 * 2. Fixed-Point Math Engine (FP_ONE = 10000 -> 4 decimal digits)
 * ========================================================================= */

#define FP_ONE      10000LL
#define FP_PI       31416LL
#define FP_TWO_PI   62832LL
#define FP_HALF_PI  15708LL

static inline vu_i64 fp_abs(vu_i64 v) { return v < 0 ? -v : v; }
static inline vu_i64 fp_min(vu_i64 a, vu_i64 b) { return a < b ? a : b; }
static inline vu_i64 fp_max(vu_i64 a, vu_i64 b) { return a > b ? a : b; }
static inline vu_i64 fp_clamp(vu_i64 v, vu_i64 lo, vu_i64 hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline vu_i64 fp_mul(vu_i64 a, vu_i64 b) {
    return (a * b) / FP_ONE;
}

static inline vu_i64 fp_div(vu_i64 a, vu_i64 b) {
    if (b == 0) return 0;
    return (a * FP_ONE) / b;
}

static int vp_gcd(int a, int b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    if (a == 0) return b > 0 ? b : 1;
    if (b == 0) return a;
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a > 0 ? a : 1;
}

/* Smooth interpolated sine using ag_sin256.
 * deg100: angle in hundredths of a degree (36000 = 360 deg = 2*pi rad).
 * Returns sin(angle) * FP_ONE in [-10000, +10000]. */
static vu_i64 fp_sin_deg100(vu_i64 deg100) {
    deg100 %= 36000LL;
    if (deg100 < 0) deg100 += 36000LL;
    int d0 = (int)(deg100 / 100LL);
    int frac = (int)(deg100 % 100LL);
    int s0 = ag_sin256(d0);
    int s1 = ag_sin256(d0 + 1);
    vu_i64 v25600 = (vu_i64)s0 * (100 - frac) + (vu_i64)s1 * frac;
    return (v25600 * FP_ONE) / 25600LL;
}

/* Smooth interpolated cosine using ag_cos256. */
static vu_i64 fp_cos_deg100(vu_i64 deg100) {
    deg100 %= 36000LL;
    if (deg100 < 0) deg100 += 36000LL;
    int d0 = (int)(deg100 / 100LL);
    int frac = (int)(deg100 % 100LL);
    int c0 = ag_cos256(d0);
    int c1 = ag_cos256(d0 + 1);
    vu_i64 v25600 = (vu_i64)c0 * (100 - frac) + (vu_i64)c1 * frac;
    return (v25600 * FP_ONE) / 25600LL;
}

/* Convert radians in FP_ONE units to hundredths of a degree.
 * 1 rad = 57.29578 deg = 5729.578 deg100. */
static inline vu_i64 fp_rad_to_deg100(vu_i64 rad_fp) {
    return (rad_fp * 572958LL) / 1000000LL;
}

static inline vu_i64 fp_sin_rad(vu_i64 rad_fp) {
    return fp_sin_deg100(fp_rad_to_deg100(rad_fp));
}

static inline vu_i64 fp_cos_rad(vu_i64 rad_fp) {
    return fp_cos_deg100(fp_rad_to_deg100(rad_fp));
}

/* Fixed-point e^(-u) for u >= 0 (u in FP_ONE units). Returns [0, FP_ONE]. */
static vu_i64 fp_exp_neg(vu_i64 u_fp) {
    static const int exp_neg_int[11] = {
        10000, 3679, 1353, 498, 183, 67, 25, 9, 3, 1, 0
    };
    if (u_fp <= 0) return FP_ONE;
    vu_i64 k = u_fp / FP_ONE;
    if (k >= 10) return 0;
    vu_i64 r = u_fp % FP_ONE;
    /* 8-term Taylor series for e^(-r), 0 <= r < 1 */
    vu_i64 sum = FP_ONE;
    vu_i64 term = FP_ONE;
    for (int n = 1; n <= 8; ++n) {
        term = (term * r) / (FP_ONE * (vu_i64)n);
        if (n & 1) sum -= term;
        else sum += term;
    }
    if (sum < 0) sum = 0;
    return ((vu_i64)exp_neg_int[k] * sum) / FP_ONE;
}

/* Fixed-point square root using ag_isqrt (for v >= 0 in FP_ONE units). */
static vu_i64 fp_sqrt(vu_i64 v_fp) {
    if (v_fp <= 0) return 0;
    vu_u64 v_u = (vu_u64)v_fp;
    if (v_u <= 400000ULL) {
        return (vu_i64)ag_isqrt((unsigned)(v_u * (vu_u64)FP_ONE));
    }
    if (v_u > 900000000000000ULL) {
        return (vu_i64)ag_isqrt((unsigned)(v_u / 1000000ULL)) * 100000LL;
    }
    vu_u64 n = v_u * (vu_u64)FP_ONE;
    vu_u64 tmp = n;
    int shift = 0;
    while (tmp > 0xffffffffULL) {
        tmp >>= 2;
        ++shift;
    }
    vu_u64 x = ((vu_u64)ag_isqrt((unsigned)tmp) + 1ULL) << shift;
    if (x == 0) x = 1;
    for (int i = 0; i < 8; ++i) {
        vu_u64 nx = (x + n / x) >> 1;
        if (nx >= x) break;
        x = nx;
    }
    return (vu_i64)x;
}

/* String helpers */
static void vp_scat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int i = ag_slen(dst);
    int j = 0;
    while (src[j] && i < cap - 1) dst[i++] = src[j++];
    dst[i] = 0;
}

static void vp_scat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vp_scat(dst, cap, tmp);
}

/* Format FP value with 2 decimal places (e.g. "+1.42", "-0.08", "12.50"). */
static void fp_fmt2(char *out, int cap, vu_i64 v_fp, int show_plus) {
    if (cap <= 0) return;
    int neg = 0;
    vu_i64 av = v_fp;
    if (av < 0) { neg = 1; av = -av; }
    /* Round to nearest 0.01 (100 in FP_ONE) */
    vu_i64 cents = (av + 50LL) / 100LL;
    if (cents == 0) neg = 0;
    vu_i64 whole = cents / 100LL;
    int frac = (int)(cents % 100LL);
    out[0] = 0;
    if (neg) vp_scat(out, cap, "-");
    else if (show_plus) vp_scat(out, cap, "+");
    vp_scat_int(out, cap, (long)whole);
    char dec[4];
    dec[0] = '.';
    dec[1] = (char)('0' + (frac / 10));
    dec[2] = (char)('0' + (frac % 10));
    dec[3] = 0;
    vp_scat(out, cap, dec);
}

/* Format FP value compactly for axis ticks ("-4", "0.5", "1.25"). */
static void fp_fmt_tick(char *out, int cap, vu_i64 v_fp) {
    if (cap <= 0) return;
    int neg = 0;
    vu_i64 av = v_fp;
    if (av < 0) { neg = 1; av = -av; }
    vu_i64 cents = (av + 50LL) / 100LL;
    if (cents == 0) neg = 0;
    vu_i64 whole = cents / 100LL;
    int frac = (int)(cents % 100LL);
    out[0] = 0;
    if (neg) vp_scat(out, cap, "-");
    vp_scat_int(out, cap, (long)whole);
    if (frac != 0) {
        char dec[4];
        dec[0] = '.';
        dec[1] = (char)('0' + (frac / 10));
        if ((frac % 10) != 0) {
            dec[2] = (char)('0' + (frac % 10));
            dec[3] = 0;
        } else {
            dec[2] = 0;
        }
        vp_scat(out, cap, dec);
    }
}

/* =========================================================================
 * 3. Clipped Plot Drawing Primitives
 * ========================================================================= */

static inline int in_plot(int x, int y) {
    return x > PLOT_X && x < PLOT_X + PLOT_W - 1 &&
           y > PLOT_Y && y < PLOT_Y + PLOT_H - 1;
}

static inline void plot_px(int x, int y, unsigned rgb) {
    if (in_plot(x, y)) ag_px(x, y, rgb);
}

static inline void plot_px_a(int x, int y, unsigned rgb, int a) {
    if (in_plot(x, y)) ag_px_a(x, y, rgb, a);
}

static void plot_rect_a(int x, int y, int w, int h, unsigned rgb, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    int x0 = ag_max(x, PLOT_X + 1);
    int y0 = ag_max(y, PLOT_Y + 1);
    int x1 = ag_min(x + w, PLOT_X + PLOT_W - 1);
    int y1 = ag_min(y + h, PLOT_Y + PLOT_H - 1);
    if (x0 >= x1 || y0 >= y1) return;
    ag_rect_a(x0, y0, x1 - x0, y1 - y0, rgb, a);
}

static void plot_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { plot_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y <= PLOT_Y || y >= PLOT_Y + PLOT_H - 1) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, PLOT_X + 1);
        int x1 = ag_min(cx + dx, PLOT_X + PLOT_W - 2);
        for (int x = x0; x <= x1; ++x) ag_px(x, y, rgb);
    }
}

static void plot_ring(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) return;
    if (r > 2000) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        plot_px(cx + x, cy + y, rgb); plot_px(cx + y, cy + x, rgb);
        plot_px(cx - y, cy + x, rgb); plot_px(cx - x, cy + y, rgb);
        plot_px(cx - x, cy - y, rgb); plot_px(cx - y, cy - x, rgb);
        plot_px(cx + y, cy - x, rgb); plot_px(cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

/* Cohen-Sutherland outcode clipping to interior of plot viewport */
static int cs_code(int x, int y) {
    int c = 0;
    if (x < PLOT_X + 1) c |= 1;
    else if (x > PLOT_X + PLOT_W - 2) c |= 2;
    if (y < PLOT_Y + 1) c |= 4;
    else if (y > PLOT_Y + PLOT_H - 2) c |= 8;
    return c;
}

static int clip_segment(int *x0p, int *y0p, int *x1p, int *y1p) {
    int x0 = *x0p, y0 = *y0p, x1 = *x1p, y1 = *y1p;
    int xmin = PLOT_X + 1, xmax = PLOT_X + PLOT_W - 2;
    int ymin = PLOT_Y + 1, ymax = PLOT_Y + PLOT_H - 2;
    int c0 = cs_code(x0, y0), c1 = cs_code(x1, y1);
    for (int iter = 0; iter < 16; ++iter) {
        if ((c0 | c1) == 0) {
            *x0p = x0; *y0p = y0; *x1p = x1; *y1p = y1;
            return 1;
        }
        if (c0 & c1) return 0;
        int out = c0 ? c0 : c1;
        int x = 0, y = 0;
        if (out & 8) {
            y = ymax;
            x = (y1 != y0) ? x0 + (int)(((vu_i64)(x1 - x0) * (ymax - y0)) / (y1 - y0)) : x0;
        } else if (out & 4) {
            y = ymin;
            x = (y1 != y0) ? x0 + (int)(((vu_i64)(x1 - x0) * (ymin - y0)) / (y1 - y0)) : x0;
        } else if (out & 2) {
            x = xmax;
            y = (x1 != x0) ? y0 + (int)(((vu_i64)(y1 - y0) * (xmax - x0)) / (x1 - x0)) : y0;
        } else {
            x = xmin;
            y = (x1 != x0) ? y0 + (int)(((vu_i64)(y1 - y0) * (xmin - x0)) / (x1 - x0)) : y0;
        }
        if (out == c0) { x0 = x; y0 = y; c0 = cs_code(x0, y0); }
        else { x1 = x; y1 = y; c1 = cs_code(x1, y1); }
    }
    return 0;
}

static void plot_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    if (!clip_segment(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        plot_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Glowing 2px neon curve segment: bright core + subtle vertical/horizontal halo */
static void plot_neon_seg(int x0, int y0, int x1, int y1, unsigned rgb, unsigned glow) {
    if (!clip_segment(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        plot_px_a(x0, y0 - 1, glow, 140);
        plot_px_a(x0, y0 + 1, glow, 140);
        plot_px_a(x0 - 1, y0, glow, 100);
        plot_px_a(x0 + 1, y0, glow, 100);
        plot_px(x0, y0, rgb);
        if (dx >= -dy) plot_px_a(x0, y0 + 1, rgb, 150);
        else plot_px_a(x0 + 1, y0, rgb, 150);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void plot_dashed_h(int y, unsigned rgb, int a) {
    if (y <= PLOT_Y || y >= PLOT_Y + PLOT_H - 1) return;
    for (int x = PLOT_X + 2; x < PLOT_X + PLOT_W - 2; ++x) {
        if (((x - PLOT_X) & 7) < 4) plot_px_a(x, y, rgb, a);
    }
}

static void plot_dashed_v(int x, unsigned rgb, int a) {
    if (x <= PLOT_X || x >= PLOT_X + PLOT_W - 1) return;
    for (int y = PLOT_Y + 2; y < PLOT_Y + PLOT_H - 2; ++y) {
        if (((y - PLOT_Y) & 7) < 4) plot_px_a(x, y, rgb, a);
    }
}

/* =========================================================================
 * 4. Application State & CSV Storage
 * ========================================================================= */

#define CSV_MAX_ROWS 256
#define CSV_MAX_COLS 12

typedef struct {
    int rows;
    int cols;
    char source_name[48];
    char col_names[CSV_MAX_COLS][20];
    char row_labels[CSV_MAX_ROWS][16];
    vu_i64 vals[CSV_MAX_ROWS][CSV_MAX_COLS];
    unsigned char valid[CSV_MAX_ROWS][CSV_MAX_COLS];
} CsvData;

typedef struct {
    int count;
    vu_i64 min_v;
    vu_i64 max_v;
    vu_i64 sum_v;
    vu_i64 mean_v;
    vu_i64 std_v;
} ColStats;

static CsvData *csv_data = (CsvData *)0;

/* Core State */
static int app_mode = MODE_FUNC;
static int grid_mode = GRID_CART;
static int anim_on = 0;
static int want_quit = 0;

/* Viewport World Space (square aspect ratio: view_hx = view_hy * 3 / 2) */
static vu_i64 view_cx = 0;
static vu_i64 view_cy = 0;
static vu_i64 view_hy = 40000LL; /* Default Y in [-4, 4], X in [-6, 6] */

/* Crosshair Inspector */
static int cross_active = 1;
static vu_i64 cross_wx = 12500LL; /* Default inspected x = +1.25 */
static vu_i64 cross_wy = 10000LL; /* Default inspected y = +1.00 */
static int csv_sel_row = 4;       /* Highlighted row in CSV mode */

/* Mode 1: Function Curves State */
static int func_preset = FPRE_HARMONIC;
static int curve_on[3] = { 1, 1, 1 };
static int show_integral = 0;
static int show_deriv = 0;
static vu_i64 last_integral_fp = 0;

/* Function parameters */
static int fp_harm_a = 2;       /* 1..6 */
static int fp_harm_b = 3;       /* 1..6 */
static int fp_phase_deg = 0;    /* 0..360 */
static int fp_damp_w = 4;       /* 1..8 */
static int fp_damp_d = 3;       /* 1..10 -> 0.1..1.0 */
static int fp_poly_a = 10;      /* -20..20 -> -2.0..2.0 */
static int fp_poly_b = 10;      /* -20..20 -> -2.0..2.0 */
static int fp_poly_c = 0;       /* -30..30 -> -3.0..3.0 */
static int fp_four_wave = FWAVE_SQUARE;
static int fp_four_n = 5;       /* 1..11 harmonics */
static int fp_four_freq = 1;    /* 1..4 */

/* Mode 2: Parametric & Polar State */
static int param_fam = PFAM_LISSAJOUS;
static int par_liss_a = 3;      /* 1..9 */
static int par_liss_b = 2;      /* 1..9 */
static int par_phase = 90;      /* 0..360 deg */
static int par_rose_k = 5;      /* 1..9 */
static int par_rose_d = 1;      /* 1..5 */
static int par_rose_rot = 0;    /* 0..360 deg */
static int par_spiro_R = 5;     /* 2..10 */
static int par_spiro_r = 2;     /* 1..7 */
static int par_spiro_d = 5;     /* 1..10 */
static int par_rainbow = 1;
static int par_tracer = 1;
static int par_tracer_t = 0;    /* 0..35999 */
/* Nearest parametric point to crosshair */
static vu_i64 par_near_x = 0;
static vu_i64 par_near_y = 0;
static int par_near_deg = 0;

/* Mode 3: CSV Chart State */
static int csv_chart = CHART_LINE;
static int csv_col_y = 1;       /* Selected Y numeric column */
static int csv_col_x = 0;       /* Selected X numeric column (Scatter) */
static int csv_all_cols = 0;    /* Multi-series toggle in Line mode */
static char cli_csv_path[256];  /* Optional argv[1] CSV path */

/* Status Feedback */
static char status_msg[96];

static void set_status(const char *s) {
    ag_scpy(status_msg, s, (int)sizeof(status_msg));
}

static inline vu_i64 view_hx(void) {
    return (view_hy * (vu_i64)PLOT_W) / (vu_i64)PLOT_H;
}

static void reset_view(void) {
    view_cx = 0;
    view_cy = 0;
    view_hy = 40000LL;
}

static void zoom_in(void) {
    vu_i64 nh = (view_hy * 4LL) / 5LL;
    if (nh < 2500LL) nh = 2500LL;
    view_hy = nh;
}

static void zoom_out(void) {
    vu_i64 nh = (view_hy * 5LL) / 4LL;
    if (nh > 500000LL) nh = 500000LL;
    view_hy = nh;
}

static void pan_view(int dx_dir, int dy_dir) {
    vu_i64 step = view_hy / 4LL;
    if (step < 500LL) step = 500LL;
    view_cx = fp_clamp(view_cx + (vu_i64)dx_dir * step, -5000000LL, 5000000LL);
    view_cy = fp_clamp(view_cy + (vu_i64)dy_dir * step, -5000000LL, 5000000LL);
}

/* Coordinate Transforms (clamped to prevent int overflow on steep curves) */
static int wx_to_px(vu_i64 wx) {
    vu_i64 hx = view_hx();
    vu_i64 xmin = view_cx - hx;
    vu_i64 num = (wx - xmin) * (vu_i64)(PLOT_W - 1);
    vu_i64 rel = num / (2LL * hx);
    rel = fp_clamp(rel, -10000LL, 10000LL);
    return PLOT_X + (int)rel;
}

static int wy_to_py(vu_i64 wy) {
    vu_i64 ymin = view_cy - view_hy;
    vu_i64 num = (wy - ymin) * (vu_i64)(PLOT_H - 1);
    vu_i64 rel = num / (2LL * view_hy);
    rel = fp_clamp(rel, -10000LL, 10000LL);
    return PLOT_Y + (PLOT_H - 1) - (int)rel;
}

static vu_i64 px_to_wx(int px) {
    vu_i64 hx = view_hx();
    return (view_cx - hx) + ((vu_i64)(px - PLOT_X) * (2LL * hx)) / (vu_i64)(PLOT_W - 1);
}

static vu_i64 py_to_wy(int py) {
    return (view_cy - view_hy) +
           ((vu_i64)((PLOT_Y + PLOT_H - 1) - py) * (2LL * view_hy)) / (vu_i64)(PLOT_H - 1);
}

/* Choose a clean tick interval in FP units so 4..10 major lines span view_hy*2 */
static vu_i64 choose_tick_step(vu_i64 span_fp) {
    static const vu_i64 steps[] = {
        1000LL, 2000LL, 2500LL, 5000LL,
        10000LL, 20000LL, 25000LL, 50000LL,
        100000LL, 200000LL, 250000LL, 500000LL,
        1000000LL, 2000000LL, 5000000LL, 10000000LL
    };
    int n = (int)(sizeof(steps) / sizeof(steps[0]));
    for (int i = 0; i < n; ++i) {
        if (span_fp / steps[i] <= 9LL) return steps[i];
    }
    return steps[n - 1];
}

/* Floor division for negative numbers */
static vu_i64 floor_div(vu_i64 a, vu_i64 b) {
    vu_i64 q = a / b;
    vu_i64 r = a % b;
    if (r < 0) --q;
    return q;
}

/* =========================================================================
 * 5. Cartesian & Polar Coordinate Viewport Grid
 * ========================================================================= */

static void draw_plot_axes_and_grid(int effective_grid) {
    ag_panel(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, VP_PLOT_BG, AG_BORDER2);

    vu_i64 hx = view_hx();
    vu_i64 xmin = view_cx - hx, xmax = view_cx + hx;
    vu_i64 ymin = view_cy - view_hy, ymax = view_cy + view_hy;

    vu_i64 major = choose_tick_step(2LL * view_hy);
    vu_i64 minor = major / 2LL;

    int ox = wx_to_px(0);
    int oy = wy_to_py(0);

    /* Cartesian Grid */
    if (effective_grid == GRID_CART || effective_grid == GRID_BOTH) {
        if (minor >= 500LL) {
            vu_i64 kx0 = floor_div(xmin, minor);
            vu_i64 kx1 = floor_div(xmax, minor) + 1;
            for (vu_i64 k = kx0; k <= kx1; ++k) {
                int px = wx_to_px(k * minor);
                if (px > PLOT_X && px < PLOT_X + PLOT_W - 1)
                    ag_rect(px, PLOT_Y + 1, 1, PLOT_H - 2, VP_GRID_MIN);
            }
            vu_i64 ky0 = floor_div(ymin, minor);
            vu_i64 ky1 = floor_div(ymax, minor) + 1;
            for (vu_i64 k = ky0; k <= ky1; ++k) {
                int py = wy_to_py(k * minor);
                if (py > PLOT_Y && py < PLOT_Y + PLOT_H - 1)
                    ag_rect(PLOT_X + 1, py, PLOT_W - 2, 1, VP_GRID_MIN);
            }
        }
        vu_i64 kx0 = floor_div(xmin, major);
        vu_i64 kx1 = floor_div(xmax, major) + 1;
        for (vu_i64 k = kx0; k <= kx1; ++k) {
            int px = wx_to_px(k * major);
            if (px > PLOT_X && px < PLOT_X + PLOT_W - 1)
                ag_rect(px, PLOT_Y + 1, 1, PLOT_H - 2, VP_GRID_MAJ);
        }
        vu_i64 ky0 = floor_div(ymin, major);
        vu_i64 ky1 = floor_div(ymax, major) + 1;
        for (vu_i64 k = ky0; k <= ky1; ++k) {
            int py = wy_to_py(k * major);
            if (py > PLOT_Y && py < PLOT_Y + PLOT_H - 1)
                ag_rect(PLOT_X + 1, py, PLOT_W - 2, 1, VP_GRID_MAJ);
        }
    }

    /* Polar Concentric Rings & 30-degree Radial Spokes */
    if (effective_grid == GRID_POLAR || effective_grid == GRID_BOTH) {
        /* 12 spokes every 30 degrees */
        for (int deg = 0; deg < 180; deg += 30) {
            vu_i64 cs = fp_cos_deg100((vu_i64)deg * 100LL);
            vu_i64 sn = fp_sin_deg100((vu_i64)deg * 100LL);
            vu_i64 span = hx + view_hy + fp_abs(view_cx) + fp_abs(view_cy);
            int x0 = wx_to_px(-fp_mul(cs, span));
            int y0 = wy_to_py(-fp_mul(sn, span));
            int x1 = wx_to_px(fp_mul(cs, span));
            int y1 = wy_to_py(fp_mul(sn, span));
            plot_line(x0, y0, x1, y1, VP_POLAR_SPK);
        }
        /* Concentric rings at multiples of major */
        int px_per_major = ag_abs(wx_to_px(major) - ox);
        if (px_per_major >= 8) {
            for (int r_idx = 1; r_idx <= 12; ++r_idx) {
                int r_px = r_idx * px_per_major;
                if (r_px > PLOT_W + PLOT_H) break;
                plot_ring(ox, oy, r_px, (r_idx % 2 == 0) ? 0x22385au : VP_POLAR_RNG);
            }
        }
        /* Subtle angle labels around ring 3 (if visible) */
        if (px_per_major >= 16) {
            int r_lbl = ag_min(3 * px_per_major, 118);
            static const int adegs[4] = { 30, 60, 120, 150 };
            static const char *albls[4] = { "30", "60", "120", "150" };
            for (int i = 0; i < 4; ++i) {
                int lx = ox + (int)((fp_cos_deg100((vu_i64)adegs[i] * 100LL) * r_lbl) / FP_ONE) - 6;
                int ly = oy - (int)((fp_sin_deg100((vu_i64)adegs[i] * 100LL) * r_lbl) / FP_ONE) - 4;
                if (lx > PLOT_X + 6 && lx < PLOT_X + PLOT_W - 22 &&
                    ly > PLOT_Y + 6 && ly < PLOT_Y + PLOT_H - 12) {
                    ag_text(lx, ly, albls[i], 0x4b6a96u);
                }
            }
        }
    }

    /* Main X and Y Axes */
    int axis_y = ag_clamp(oy, PLOT_Y + 14, PLOT_Y + PLOT_H - 16);
    int axis_x = ag_clamp(ox, PLOT_X + 26, PLOT_X + PLOT_W - 14);
    if (oy > PLOT_Y && oy < PLOT_Y + PLOT_H - 1) {
        ag_rect(PLOT_X + 1, oy, PLOT_W - 2, 1, VP_AXIS);
        /* Right arrow head on X axis */
        plot_px(PLOT_X + PLOT_W - 4, oy - 2, VP_AXIS);
        plot_px(PLOT_X + PLOT_W - 3, oy - 1, VP_AXIS);
        plot_px(PLOT_X + PLOT_W - 3, oy + 1, VP_AXIS);
        plot_px(PLOT_X + PLOT_W - 4, oy + 2, VP_AXIS);
        ag_text(PLOT_X + PLOT_W - 10, ag_clamp(oy - 10, PLOT_Y + 4, PLOT_Y + PLOT_H - 10), "X", AG_MUTED);
    }
    if (ox > PLOT_X && ox < PLOT_X + PLOT_W - 1) {
        ag_rect(ox, PLOT_Y + 1, 1, PLOT_H - 2, VP_AXIS);
        /* Top arrow head on Y axis */
        plot_px(ox - 2, PLOT_Y + 4, VP_AXIS);
        plot_px(ox - 1, PLOT_Y + 3, VP_AXIS);
        plot_px(ox + 1, PLOT_Y + 3, VP_AXIS);
        plot_px(ox + 2, PLOT_Y + 4, VP_AXIS);
        ag_text(ag_clamp(ox + 5, PLOT_X + 4, PLOT_X + PLOT_W - 10), PLOT_Y + 4, "Y", AG_MUTED);
    }

    /* Axis Tick Marks & Numeric Labels */
    char tbuf[16];
    vu_i64 kx0 = floor_div(xmin, major);
    vu_i64 kx1 = floor_div(xmax, major) + 1;
    for (vu_i64 k = kx0; k <= kx1; ++k) {
        if (k == 0) continue;
        vu_i64 wx = k * major;
        int px = wx_to_px(wx);
        if (px <= PLOT_X + 14 || px >= PLOT_X + PLOT_W - 16) continue;
        if (oy > PLOT_Y + 3 && oy < PLOT_Y + PLOT_H - 4)
            ag_rect(px, oy - 2, 1, 5, VP_AXIS);
        fp_fmt_tick(tbuf, (int)sizeof(tbuf), wx);
        int lw = ag_slen(tbuf) * 6;
        int lx = px - lw / 2;
        int ly = (oy > PLOT_Y + 10 && oy < PLOT_Y + PLOT_H - 14) ? (oy + 5) : (axis_y + 3);
        if (lx > PLOT_X + 2 && lx + lw < PLOT_X + PLOT_W - 4 &&
            ly > PLOT_Y + 2 && ly < PLOT_Y + PLOT_H - 9) {
            ag_text(lx, ly, tbuf, VP_TICK_TXT);
        }
    }

    vu_i64 ky0 = floor_div(ymin, major);
    vu_i64 ky1 = floor_div(ymax, major) + 1;
    for (vu_i64 k = ky0; k <= ky1; ++k) {
        if (k == 0) continue;
        vu_i64 wy = k * major;
        int py = wy_to_py(wy);
        if (py <= PLOT_Y + 10 || py >= PLOT_Y + PLOT_H - 12) continue;
        if (ox > PLOT_X + 3 && ox < PLOT_X + PLOT_W - 4)
            ag_rect(ox - 2, py, 5, 1, VP_AXIS);
        fp_fmt_tick(tbuf, (int)sizeof(tbuf), wy);
        int lw = ag_slen(tbuf) * 6;
        int lx = (ox > PLOT_X + lw + 6 && ox < PLOT_X + PLOT_W - 6) ? (ox - lw - 4) : (axis_x - lw - 2);
        if (lx < PLOT_X + 3) lx = PLOT_X + 3;
        int ly = py - 3;
        if (ly > PLOT_Y + 2 && ly < PLOT_Y + PLOT_H - 9) {
            ag_text(lx, ly, tbuf, VP_TICK_TXT);
        }
    }
}

/* =========================================================================
 * 6. Mode 1: Function Curves, Fourier Synthesis, Derivative & Integral
 * ========================================================================= */

/* Evaluate Fourier Partial Sum S_N(x) for wave_type with N in [1..11]. */
static vu_i64 eval_fourier_sum(vu_i64 x_fp, int wave_type, int harmonics_n, int freq) {
    int n = ag_clamp(harmonics_n, 1, 11);
    int f = ag_clamp(freq, 1, 4);
    vu_i64 base_deg100 = fp_rad_to_deg100(x_fp * (vu_i64)f);
    vu_i64 acc = 0;

    if (wave_type == FWAVE_SQUARE) {
        /* S_N(x) = (4/pi)*2 * sum_{k=1..N} sin((2k-1)*w*x) / (2k-1) */
        for (int k = 1; k <= n; ++k) {
            int m = 2 * k - 1;
            vu_i64 s = fp_sin_deg100(base_deg100 * (vu_i64)m);
            acc += (s * 25465LL) / ((vu_i64)m * FP_ONE);
        }
        return acc;
    }
    if (wave_type == FWAVE_TRIANGLE) {
        /* T_N(x) = (8/pi^2)*2 * sum_{k=1..N} (-1)^(k-1) * sin((2k-1)*w*x) / (2k-1)^2 */
        for (int k = 1; k <= n; ++k) {
            int m = 2 * k - 1;
            vu_i64 s = fp_sin_deg100(base_deg100 * (vu_i64)m);
            vu_i64 term = (s * 16211LL) / ((vu_i64)(m * m) * FP_ONE);
            if ((k & 1) == 0) acc -= term;
            else acc += term;
        }
        return acc;
    }
    /* FWAVE_SAW: W_N(x) = (2/pi)*2 * sum_{k=1..N} (-1)^(k-1) * sin(k*w*x) / k */
    for (int k = 1; k <= n; ++k) {
        vu_i64 s = fp_sin_deg100(base_deg100 * (vu_i64)k);
        vu_i64 term = (s * 12732LL) / ((vu_i64)k * FP_ONE);
        if ((k & 1) == 0) acc -= term;
        else acc += term;
    }
    return acc;
}

/* Ideal reference waveform (amplitude +-2.0) for Fourier comparison */
static vu_i64 eval_fourier_ideal(vu_i64 x_fp, int wave_type, int freq) {
    int f = ag_clamp(freq, 1, 4);
    vu_i64 d = fp_rad_to_deg100(x_fp * (vu_i64)f) % 36000LL;
    if (d < 0) d += 36000LL;
    if (wave_type == FWAVE_SQUARE) {
        if (d == 0 || d == 18000LL) return 0;
        return (d < 18000LL) ? 20000LL : -20000LL;
    }
    if (wave_type == FWAVE_TRIANGLE) {
        /* Ramps 0->+2 over [0,90], +2->-2 over [90,270], -2->0 over [270,360] */
        if (d <= 9000LL) return (d * 20000LL) / 9000LL;
        if (d <= 27000LL) return 20000LL - ((d - 9000LL) * 40000LL) / 18000LL;
        return -20000LL + ((d - 27000LL) * 20000LL) / 9000LL;
    }
    /* Sawtooth: ramps 0->+2 over [0,180), jumps to -2->0 over [180,360) */
    if (d < 18000LL) return (d * 20000LL) / 18000LL;
    return -20000LL + ((d - 18000LL) * 20000LL) / 18000LL;
}

/* Evaluate one of the 3 simultaneous curves for current Function preset */
static vu_i64 eval_func_curve(int idx, vu_i64 x_fp) {
    vu_i64 phi100 = (vu_i64)fp_phase_deg * 100LL;

    if (func_preset == FPRE_HARMONIC) {
        vu_i64 da = fp_rad_to_deg100(x_fp * (vu_i64)fp_harm_a) + phi100;
        vu_i64 db = fp_rad_to_deg100(x_fp * (vu_i64)fp_harm_b);
        if (idx == 0) return fp_sin_deg100(da) + fp_cos_deg100(db);
        if (idx == 1) return (fp_sin_deg100(da) * 15000LL) / FP_ONE;
        return (fp_cos_deg100(db) * 15000LL) / FP_ONE;
    }

    if (func_preset == FPRE_DAMPED) {
        /* decay_rate = fp_damp_d * 0.1 -> u = |x| * d / 10 */
        vu_i64 u = (fp_abs(x_fp) * (vu_i64)fp_damp_d) / 10LL;
        vu_i64 env = (30000LL * fp_exp_neg(u)) / FP_ONE;
        if (idx == 0) {
            vu_i64 dw = fp_rad_to_deg100(x_fp * (vu_i64)fp_damp_w) + phi100;
            return fp_mul(env, fp_cos_deg100(dw));
        }
        if (idx == 1) return env;
        return -env;
    }

    if (func_preset == FPRE_POLY) {
        vu_i64 xc = fp_clamp(x_fp, -5000000LL, 5000000LL);
        vu_i64 x2 = fp_mul(xc, xc);
        vu_i64 x3 = fp_mul(x2, xc);
        vu_i64 a_fp = (vu_i64)fp_poly_a * 1000LL; /* -2.0 .. +2.0 */
        vu_i64 b_fp = (vu_i64)fp_poly_b * 1000LL;
        vu_i64 c_fp = (vu_i64)fp_poly_c * 1000LL; /* -3.0 .. +3.0 */
        if (idx == 0) {
            /* Cubic: 0.15*a*x^3 - 0.8*b*x + c */
            vu_i64 t3 = fp_mul((1500LL * a_fp) / FP_ONE, x3);
            vu_i64 t1 = fp_mul((8000LL * b_fp) / FP_ONE, xc);
            return t3 - t1 + c_fp;
        }
        if (idx == 1) {
            /* Parabola: 0.25*b*x^2 - 1.8 + 0.5*c */
            vu_i64 t2 = fp_mul((2500LL * b_fp) / FP_ONE, x2);
            return t2 - 18000LL + c_fp / 2LL;
        }
        /* Linear / Secant: 0.5*a*x + c */
        return fp_mul((5000LL * a_fp) / FP_ONE, xc) + c_fp;
    }

    /* FPRE_FOURIER */
    vu_i64 s_n = eval_fourier_sum(x_fp, fp_four_wave, fp_four_n, fp_four_freq);
    if (idx == 0) return s_n;
    vu_i64 id = eval_fourier_ideal(x_fp, fp_four_wave, fp_four_freq);
    if (idx == 1) return id;
    return id - s_n; /* Residual synthesis error */
}

static int primary_active_curve(void) {
    if (curve_on[0]) return 0;
    if (curve_on[1]) return 1;
    if (curve_on[2]) return 2;
    return 0;
}

/* Numerical central-difference derivative f'(x) */
static vu_i64 eval_func_deriv(int idx, vu_i64 x_fp) {
    vu_i64 h = fp_clamp(view_hy / 80LL, 400LL, 2000LL);
    vu_i64 ym = eval_func_curve(idx, x_fp - h);
    vu_i64 yp = eval_func_curve(idx, x_fp + h);
    return ((yp - ym) * FP_ONE) / (2LL * h);
}

static void render_func_plot(void) {
    draw_plot_axes_and_grid(grid_mode);

    static const unsigned c_col[3]  = { VP_C1, VP_C2, VP_C3 };
    static const unsigned c_glow[3] = { VP_C1_GLOW, VP_C2_GLOW, VP_C3_GLOW };

    int p_idx = primary_active_curve();
    int oy = wy_to_py(0);
    int oy_clamped = ag_clamp(oy, PLOT_Y + 1, PLOT_Y + PLOT_H - 2);

    /* 1. Optional Integral Area Shading under primary curve + Trapezoidal sum */
    last_integral_fp = 0;
    if (show_integral && (curve_on[0] || curve_on[1] || curve_on[2])) {
        vu_i64 prev_x = px_to_wx(PLOT_X + 1);
        vu_i64 prev_y = eval_func_curve(p_idx, prev_x);
        for (int px = PLOT_X + 1; px < PLOT_X + PLOT_W - 1; ++px) {
            vu_i64 wx = px_to_wx(px);
            vu_i64 wy = eval_func_curve(p_idx, wx);
            if (px > PLOT_X + 1) {
                vu_i64 dx = wx - prev_x;
                last_integral_fp += (((prev_y + wy) / 2LL) * dx) / FP_ONE;
            }
            prev_x = wx;
            prev_y = wy;

            int py = ag_clamp(wy_to_py(wy), PLOT_Y + 1, PLOT_Y + PLOT_H - 2);
            int y_top = ag_min(py, oy_clamped);
            int y_bot = ag_max(py, oy_clamped);
            unsigned col = (wy >= 0) ? VP_INT_POS : VP_INT_NEG;
            int alpha = (((px - PLOT_X) % 6) == 0) ? 95 : 46;
            if (y_bot > y_top) {
                plot_rect_a(px, y_top, 1, y_bot - y_top, col, alpha);
            }
        }
    }

    /* 2. Plot up to 3 simultaneous curves (draw f3, f2, then f1 on top) */
    for (int ci = 2; ci >= 0; --ci) {
        if (!curve_on[ci]) continue;
        int prev_px = 0, prev_py = 0, has_prev = 0;
        for (int px = PLOT_X + 1; px < PLOT_X + PLOT_W - 1; ++px) {
            vu_i64 wx = px_to_wx(px);
            vu_i64 wy = eval_func_curve(ci, wx);
            int py = wy_to_py(wy);
            if (has_prev) {
                plot_neon_seg(prev_px, prev_py, px, py, c_col[ci], c_glow[ci]);
            }
            prev_px = px;
            prev_py = py;
            has_prev = 1;
        }
    }

    /* 3. Optional Numerical Derivative f'(x) Overlay */
    if (show_deriv && (curve_on[0] || curve_on[1] || curve_on[2])) {
        int prev_px = 0, prev_py = 0, has_prev = 0;
        for (int px = PLOT_X + 1; px < PLOT_X + PLOT_W - 1; ++px) {
            vu_i64 wx = px_to_wx(px);
            vu_i64 dy = eval_func_deriv(p_idx, wx);
            int py = wy_to_py(dy);
            if (has_prev) {
                plot_neon_seg(prev_px, prev_py, px, py, VP_DERIV, VP_DERIV_GL);
            }
            prev_px = px;
            prev_py = py;
            has_prev = 1;
        }
    }

    /* 4. Crosshair Inspector & Snapped Curve Beads */
    if (cross_active) {
        int cxp = wx_to_px(cross_wx);
        int cyp = wy_to_py(cross_wy);
        if (cxp > PLOT_X + 1 && cxp < PLOT_X + PLOT_W - 2)
            plot_dashed_v(cxp, VP_CROSS, 115);
        if (cyp > PLOT_Y + 1 && cyp < PLOT_Y + PLOT_H - 2)
            plot_dashed_h(cyp, VP_CROSS, 90);
        if (in_plot(cxp, cyp)) {
            plot_ring(cxp, cyp, 4, VP_CROSS);
            plot_px(cxp, cyp, 0xffffffu);
        }
        /* Highlight f1(x), f2(x), f3(x) dots on vertical crosshair line */
        for (int ci = 0; ci < 3; ++ci) {
            if (!curve_on[ci]) continue;
            vu_i64 fy = eval_func_curve(ci, cross_wx);
            int fpy = wy_to_py(fy);
            if (in_plot(cxp, fpy)) {
                plot_fill_circle(cxp, fpy, 3, c_col[ci]);
                plot_px(cxp, fpy, 0xffffffu);
            }
        }
        if (show_deriv) {
            vu_i64 dy = eval_func_deriv(p_idx, cross_wx);
            int dpy = wy_to_py(dy);
            if (in_plot(cxp, dpy)) {
                plot_fill_circle(cxp, dpy, 2, VP_DERIV);
            }
        }
    }

    /* Top-left Plot Badge */
    char badge[48];
    badge[0] = 0;
    if (func_preset == FPRE_HARMONIC) {
        vp_scat(badge, (int)sizeof(badge), "Harmonic: sin(");
        vp_scat_int(badge, (int)sizeof(badge), fp_harm_a);
        vp_scat(badge, (int)sizeof(badge), "x)+cos(");
        vp_scat_int(badge, (int)sizeof(badge), fp_harm_b);
        vp_scat(badge, (int)sizeof(badge), "x)");
    } else if (func_preset == FPRE_DAMPED) {
        vp_scat(badge, (int)sizeof(badge), "Damped: e^(-0.");
        vp_scat_int(badge, (int)sizeof(badge), fp_damp_d);
        vp_scat(badge, (int)sizeof(badge), "|x|)cos(");
        vp_scat_int(badge, (int)sizeof(badge), fp_damp_w);
        vp_scat(badge, (int)sizeof(badge), "x)");
    } else if (func_preset == FPRE_POLY) {
        vp_scat(badge, (int)sizeof(badge), "Polynomial: Cubic / Parabola");
    } else {
        const char *wn = (fp_four_wave == FWAVE_SQUARE) ? "Square" :
                         (fp_four_wave == FWAVE_TRIANGLE) ? "Triangle" : "Sawtooth";
        vp_scat(badge, (int)sizeof(badge), "Fourier ");
        vp_scat(badge, (int)sizeof(badge), wn);
        vp_scat(badge, (int)sizeof(badge), " (N=");
        vp_scat_int(badge, (int)sizeof(badge), fp_four_n);
        vp_scat(badge, (int)sizeof(badge), ")");
    }
    int bw = ag_slen(badge) * 6 + 10;
    ag_rect_a(PLOT_X + 6, PLOT_Y + 6, bw, 15, 0x0b1220u, 210);
    ag_frame(PLOT_X + 6, PLOT_Y + 6, bw, 15, AG_BORDER);
    ag_text(PLOT_X + 11, PLOT_Y + 10, badge, AG_TEXT);

    /* Bottom-left Crosshair HUD Pill */
    if (cross_active) {
        char hud[48], sx[14], sf[14];
        fp_fmt2(sx, 14, cross_wx, 1);
        fp_fmt2(sf, 14, eval_func_curve(p_idx, cross_wx), 1);
        hud[0] = 0;
        vp_scat(hud, 48, "x="); vp_scat(hud, 48, sx);
        vp_scat(hud, 48, "  f(x)="); vp_scat(hud, 48, sf);
        int hw = ag_slen(hud) * 6 + 10;
        ag_rect_a(PLOT_X + 6, PLOT_Y + PLOT_H - 20, hw, 14, 0x0b1220u, 210);
        ag_frame(PLOT_X + 6, PLOT_Y + PLOT_H - 20, hw, 14, AG_BORDER);
        ag_text(PLOT_X + 11, PLOT_Y + PLOT_H - 16, hud, VP_CROSS);
    }
}

/* =========================================================================
 * 7. Mode 2: Parametric & Polar (Lissajous, Rose Curves, Spirograph)
 * ========================================================================= */

static void eval_parametric_pt(vu_i64 t_deg100, vu_i64 *ox_fp, vu_i64 *oy_fp) {
    if (param_fam == PFAM_LISSAJOUS) {
        vu_i64 ax = (vu_i64)par_liss_a * t_deg100 + (vu_i64)par_phase * 100LL;
        vu_i64 by = (vu_i64)par_liss_b * t_deg100;
        *ox_fp = (33000LL * fp_sin_deg100(ax)) / FP_ONE;
        *oy_fp = (28000LL * fp_sin_deg100(by)) / FP_ONE;
        return;
    }

    if (param_fam == PFAM_ROSE) {
        /* r = 3.2 * cos((k / d) * theta) with optional rotation */
        vu_i64 k_th = (t_deg100 * (vu_i64)par_rose_k) / (vu_i64)ag_max(par_rose_d, 1);
        vu_i64 r = (32000LL * fp_cos_deg100(k_th)) / FP_ONE;
        vu_i64 th_rot = t_deg100 + (vu_i64)par_rose_rot * 100LL;
        *ox_fp = fp_mul(r, fp_cos_deg100(th_rot));
        *oy_fp = fp_mul(r, fp_sin_deg100(th_rot));
        return;
    }

    /* PFAM_SPIRO: Epitrochoid
     * x = (R+r)cos(t) - d*cos(((R+r)/r)*t + phi)
     * y = (R+r)sin(t) - d*sin(((R+r)/r)*t + phi) */
    int R = ag_clamp(par_spiro_R, 2, 10);
    int r = ag_clamp(par_spiro_r, 1, 7);
    int d = ag_clamp(par_spiro_d, 1, 10);
    vu_i64 sum_rr = (vu_i64)(R + r);
    vu_i64 max_rad = sum_rr + (vu_i64)d;
    vu_i64 scale = 33000LL / max_rad; /* Normalized to ~3.3 units */

    vu_i64 inner_ang = (sum_rr * t_deg100) / (vu_i64)r + (vu_i64)par_phase * 100LL;
    vu_i64 x = (sum_rr * scale * fp_cos_deg100(t_deg100) -
                (vu_i64)d * scale * fp_cos_deg100(inner_ang)) / FP_ONE;
    vu_i64 y = (sum_rr * scale * fp_sin_deg100(t_deg100) -
                (vu_i64)d * scale * fp_sin_deg100(inner_ang)) / FP_ONE;
    *ox_fp = x;
    *oy_fp = y;
}

static int parametric_period_revs(void) {
    if (param_fam == PFAM_LISSAJOUS) return 1;
    if (param_fam == PFAM_ROSE) {
        int g = vp_gcd(par_rose_k, par_rose_d);
        int dn = par_rose_d / g;
        return ag_clamp(dn, 1, 5);
    }
    int g = vp_gcd(par_spiro_R, par_spiro_r);
    int revs = par_spiro_r / g;
    return ag_clamp(revs, 1, 7);
}

static void render_param_plot(void) {
    /* In Rose mode default visually to Polar or Both unless user picked Cart explicitly?
     * Even better: respect grid_mode, and auto-switch grid_mode when user picks Rose! */
    draw_plot_axes_and_grid(grid_mode);

    int revs = parametric_period_revs();
    vu_i64 max_deg100 = (vu_i64)revs * 36000LL;
    int steps = ag_clamp(revs * 360, 360, 1260);

    vu_i64 best_d2 = 0x7fffffffffffffffLL;
    int prev_px = 0, prev_py = 0;

    for (int i = 0; i <= steps; ++i) {
        vu_i64 t = (max_deg100 * (vu_i64)i) / (vu_i64)steps;
        vu_i64 wx = 0, wy = 0;
        eval_parametric_pt(t, &wx, &wy);
        int px = wx_to_px(wx);
        int py = wy_to_py(wy);

        if (cross_active) {
            vu_i64 dx = (wx - cross_wx) / 10LL;
            vu_i64 dy = (wy - cross_wy) / 10LL;
            vu_i64 d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                par_near_x = wx;
                par_near_y = wy;
                par_near_deg = (int)(t / 100LL);
            }
        }

        if (i > 0) {
            unsigned col = VP_C1;
            unsigned gl = VP_C1_GLOW;
            if (par_rainbow) {
                int hue = (180 + (i * 360) / steps) % 360;
                col = ag_hsv(hue, 225, 250);
                gl = ag_hsv(hue, 240, 110);
            }
            plot_neon_seg(prev_px, prev_py, px, py, col, gl);
        }
        prev_px = px;
        prev_py = py;
    }

    /* Animated glowing tracer bead + radius vector in Polar Rose mode */
    if (par_tracer) {
        vu_i64 t_bead = ((vu_i64)par_tracer_t * (vu_i64)revs) % max_deg100;
        vu_i64 bx = 0, by = 0;
        eval_parametric_pt(t_bead, &bx, &by);
        int bpx = wx_to_px(bx);
        int bpy = wy_to_py(by);
        if (param_fam == PFAM_ROSE) {
            plot_line(wx_to_px(0), wy_to_py(0), bpx, bpy, 0x38bdf8u);
        }
        plot_fill_circle(bpx, bpy, 5, 0x0ea5e9u);
        plot_fill_circle(bpx, bpy, 3, 0xffffffu);
    }

    /* Crosshair & Nearest Curve Point */
    if (cross_active) {
        int cxp = wx_to_px(cross_wx);
        int cyp = wy_to_py(cross_wy);
        if (cxp > PLOT_X + 1 && cxp < PLOT_X + PLOT_W - 2)
            plot_dashed_v(cxp, VP_CROSS, 90);
        if (cyp > PLOT_Y + 1 && cyp < PLOT_Y + PLOT_H - 2)
            plot_dashed_h(cyp, VP_CROSS, 90);
        int npx = wx_to_px(par_near_x);
        int npy = wy_to_py(par_near_y);
        if (in_plot(npx, npy)) {
            plot_ring(npx, npy, 5, VP_CROSS);
            plot_fill_circle(npx, npy, 2, VP_CROSS);
        }
    }

    /* Top-left Plot Badge */
    char badge[52];
    badge[0] = 0;
    if (param_fam == PFAM_LISSAJOUS) {
        vp_scat(badge, (int)sizeof(badge), "Lissajous ");
        vp_scat_int(badge, (int)sizeof(badge), par_liss_a);
        vp_scat(badge, (int)sizeof(badge), ":");
        vp_scat_int(badge, (int)sizeof(badge), par_liss_b);
        vp_scat(badge, (int)sizeof(badge), " phi=");
        vp_scat_int(badge, (int)sizeof(badge), par_phase);
        vp_scat(badge, (int)sizeof(badge), "d");
    } else if (param_fam == PFAM_ROSE) {
        vp_scat(badge, (int)sizeof(badge), "Rose: r=cos(");
        vp_scat_int(badge, (int)sizeof(badge), par_rose_k);
        if (par_rose_d > 1) {
            vp_scat(badge, (int)sizeof(badge), "/");
            vp_scat_int(badge, (int)sizeof(badge), par_rose_d);
        }
        vp_scat(badge, (int)sizeof(badge), "*th)");
    } else {
        vp_scat(badge, (int)sizeof(badge), "Spirograph R=");
        vp_scat_int(badge, (int)sizeof(badge), par_spiro_R);
        vp_scat(badge, (int)sizeof(badge), " r=");
        vp_scat_int(badge, (int)sizeof(badge), par_spiro_r);
        vp_scat(badge, (int)sizeof(badge), " d=");
        vp_scat_int(badge, (int)sizeof(badge), par_spiro_d);
    }
    int bw = ag_slen(badge) * 6 + 10;
    ag_rect_a(PLOT_X + 6, PLOT_Y + 6, bw, 15, 0x0b1220u, 210);
    ag_frame(PLOT_X + 6, PLOT_Y + 6, bw, 15, AG_BORDER);
    ag_text(PLOT_X + 11, PLOT_Y + 10, badge, AG_TEXT);

    /* Bottom-left Nearest Point HUD Pill */
    if (cross_active) {
        char hud[52], sx[14], sy[14];
        fp_fmt2(sx, 14, par_near_x, 1);
        fp_fmt2(sy, 14, par_near_y, 1);
        hud[0] = 0;
        vp_scat(hud, 52, "t="); vp_scat_int(hud, 52, par_near_deg);
        vp_scat(hud, 52, "d ("); vp_scat(hud, 52, sx);
        vp_scat(hud, 52, ","); vp_scat(hud, 52, sy);
        vp_scat(hud, 52, ")");
        int hw = ag_slen(hud) * 6 + 10;
        ag_rect_a(PLOT_X + 6, PLOT_Y + PLOT_H - 20, hw, 14, 0x0b1220u, 210);
        ag_frame(PLOT_X + 6, PLOT_Y + PLOT_H - 20, hw, 14, AG_BORDER);
        ag_text(PLOT_X + 11, PLOT_Y + PLOT_H - 16, hud, VP_CROSS);
    }
}

/* =========================================================================
 * 8. Mode 3: CSV Parser, Built-in Telemetry Dataset, Stats & Charts
 * ========================================================================= */

static const char builtin_telemetry_csv[] =
    "Tick,CPU_Pct,Mem_MiB,Net_KBps,Temp_C\n"
    "T00,18.5,112.0,42.5,41.2\n"
    "T01,24.0,118.4,68.0,42.1\n"
    "T02,41.2,126.8,115.5,44.8\n"
    "T03,67.5,141.2,184.0,49.5\n"
    "T04,82.4,158.6,236.5,54.2\n"
    "T05,74.8,164.0,210.0,55.6\n"
    "T06,53.6,159.5,162.4,52.8\n"
    "T07,46.2,152.0,138.2,50.1\n"
    "T08,59.0,161.4,175.8,51.9\n"
    "T09,78.5,172.8,248.6,56.4\n"
    "T10,64.2,168.0,192.0,54.0\n"
    "T11,35.6,149.2,96.4,47.5\n";

/* Parse signed fixed-point decimal string into FP_ONE (10000) units.
 * Returns 1 on valid number, 0 otherwise. */
static int parse_fp_decimal(const char *s, vu_i64 *out_fp) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') ++s;
    if (!*s) return 0;
    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') ++s;

    int has_digit = 0;
    vu_i64 whole = 0;
    while (*s >= '0' && *s <= '9') {
        has_digit = 1;
        if (whole < 1000000000LL) whole = whole * 10LL + (*s - '0');
        ++s;
    }

    vu_i64 frac = 0;
    vu_i64 scale = 1000LL;
    if (*s == '.') {
        ++s;
        while (*s >= '0' && *s <= '9') {
            has_digit = 1;
            if (scale >= 1LL) {
                frac += (vu_i64)(*s - '0') * scale;
                scale /= 10LL;
            }
            ++s;
        }
    }

    while (*s == ' ' || *s == '\t' || *s == '\r') ++s;
    if (!has_digit || *s != 0) return 0;

    vu_i64 val = whole * FP_ONE + frac;
    *out_fp = neg ? -val : val;
    return 1;
}

/* Extract next CSV field from *pp until comma/newline/NUL; handles quotes. */
static int csv_next_field(const char **pp, char *dst, int cap, int *end_of_line) {
    const char *p = *pp;
    *end_of_line = 0;
    if (!p || !*p) return 0;

    int len = 0;
    if (*p == '"') {
        ++p;
        while (*p) {
            if (*p == '"' && p[1] == '"') {
                if (len < cap - 1) dst[len++] = '"';
                p += 2;
            } else if (*p == '"') {
                ++p;
                break;
            } else {
                if (len < cap - 1) dst[len++] = *p;
                ++p;
            }
        }
        while (*p && *p != ',' && *p != '\n' && *p != '\r') ++p;
    } else {
        while (*p && *p != ',' && *p != '\n' && *p != '\r') {
            if (len < cap - 1) dst[len++] = *p;
            ++p;
        }
    }
    /* Trim leading/trailing spaces */
    dst[len] = 0;
    int s0 = 0;
    while (s0 < len && (dst[s0] == ' ' || dst[s0] == '\t')) ++s0;
    int s1 = len;
    while (s1 > s0 && (dst[s1 - 1] == ' ' || dst[s1 - 1] == '\t')) --s1;
    if (s0 > 0) {
        for (int i = 0; i < s1 - s0; ++i) dst[i] = dst[s0 + i];
    }
    dst[s1 - s0] = 0;

    if (*p == ',') {
        ++p;
    } else {
        *end_of_line = 1;
        if (*p == '\r') ++p;
        if (*p == '\n') ++p;
    }
    *pp = p;
    return 1;
}

/* Parse CSV text into csv_data, auto-detecting headers & numeric columns. */
static int parse_csv_text(const char *text, const char *src_name) {
    if (!csv_data || !text) return 0;
    vu_memset(csv_data, 0, sizeof(CsvData));
    ag_scpy(csv_data->source_name, src_name, (int)sizeof(csv_data->source_name));

    /* First pass: inspect raw columns (up to 16) across rows to detect header
     * and count numeric cells per raw column. */
    enum { RAW_MAX = 16 };
    char header_raw[RAW_MAX][20];
    int raw_num_count[RAW_MAX];
    int row0_num_count = 0;
    int row0_fields = 0;
    int max_raw_cols = 0;

    for (int c = 0; c < RAW_MAX; ++c) {
        header_raw[c][0] = 0;
        raw_num_count[c] = 0;
    }

    const char *p = text;
    int raw_row = 0;
    while (*p && raw_row < CSV_MAX_ROWS + 1) {
        /* Skip blank lines */
        while (*p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        int col = 0;
        int eol = 0;
        while (!eol && *p) {
            char cell[48];
            if (!csv_next_field(&p, cell, (int)sizeof(cell), &eol)) break;
            if (col < RAW_MAX) {
                vu_i64 tmp_fp = 0;
                int is_num = parse_fp_decimal(cell, &tmp_fp);
                if (raw_row == 0) {
                    ag_scpy(header_raw[col], cell, 20);
                    if (is_num) ++row0_num_count;
                    ++row0_fields;
                } else {
                    if (is_num) ++raw_num_count[col];
                }
            }
            ++col;
        }
        if (col > max_raw_cols) max_raw_cols = ag_min(col, RAW_MAX);
        ++raw_row;
    }

    if (raw_row == 0 || max_raw_cols == 0) return 0;

    /* Treat row 0 as header if it contains non-numeric cells and there are >=2 rows */
    int has_header = (raw_row >= 2 && row0_num_count < row0_fields);
    if (!has_header) {
        /* Include row 0 numbers in raw_num_count */
        for (int c = 0; c < max_raw_cols; ++c) {
            vu_i64 tmp_fp = 0;
            if (parse_fp_decimal(header_raw[c], &tmp_fp)) ++raw_num_count[c];
        }
    }

    /* Map raw numeric columns to compact csv_data->cols */
    int raw_to_num[RAW_MAX];
    int n_cols = 0;
    for (int c = 0; c < max_raw_cols; ++c) {
        if (raw_num_count[c] > 0 && n_cols < CSV_MAX_COLS) {
            raw_to_num[c] = n_cols;
            if (has_header && header_raw[c][0]) {
                ag_scpy(csv_data->col_names[n_cols], header_raw[c], 20);
            } else {
                csv_data->col_names[n_cols][0] = 0;
                vp_scat(csv_data->col_names[n_cols], 20, "Col");
                vp_scat_int(csv_data->col_names[n_cols], 20, n_cols + 1);
            }
            ++n_cols;
        } else {
            raw_to_num[c] = -1;
        }
    }

    if (n_cols == 0) return 0;

    /* Second pass: populate values and row labels */
    p = text;
    int line_idx = 0;
    int out_row = 0;
    while (*p && out_row < CSV_MAX_ROWS) {
        while (*p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        int col = 0;
        int eol = 0;
        char first_cell[16];
        first_cell[0] = 0;
        int any_valid = 0;

        while (!eol && *p) {
            char cell[48];
            if (!csv_next_field(&p, cell, (int)sizeof(cell), &eol)) break;
            if (line_idx > 0 || !has_header) {
                if (col == 0) ag_scpy(first_cell, cell, (int)sizeof(first_cell));
                if (col < max_raw_cols && raw_to_num[col] >= 0) {
                    int nc = raw_to_num[col];
                    vu_i64 v = 0;
                    if (parse_fp_decimal(cell, &v)) {
                        csv_data->vals[out_row][nc] = v;
                        csv_data->valid[out_row][nc] = 1;
                        any_valid = 1;
                    }
                }
            }
            ++col;
        }

        if (line_idx > 0 || !has_header) {
            if (any_valid) {
                if (first_cell[0] && raw_to_num[0] < 0) {
                    ag_scpy(csv_data->row_labels[out_row], first_cell, 16);
                } else {
                    csv_data->row_labels[out_row][0] = 0;
                    vp_scat(csv_data->row_labels[out_row], 16, "#");
                    vp_scat_int(csv_data->row_labels[out_row], 16, out_row + 1);
                }
                ++out_row;
            }
        }
        ++line_idx;
    }

    csv_data->rows = out_row;
    csv_data->cols = n_cols;
    csv_col_y = 0;
    csv_col_x = (n_cols >= 2) ? 0 : 0;
    if (n_cols >= 2) csv_col_y = 1;
    csv_sel_row = ag_clamp(out_row / 2, 0, ag_max(out_row - 1, 0));
    return out_row > 0;
}

static int load_csv_from_path(const char *path) {
    unsigned long sz = 0;
    char *buf = vu_read_all(path, &sz);
    if (!buf || sz == 0) return 0;
    /* Extract basename for clean UI display */
    const char *base = path;
    for (const char *s = path; *s; ++s) {
        if (*s == '/') base = s + 1;
    }
    return parse_csv_text(buf, base[0] ? base : path);
}

static void load_builtin_telemetry(void) {
    parse_csv_text(builtin_telemetry_csv, "VibeOS Telemetry");
    csv_col_x = 0; /* CPU_Pct */
    csv_col_y = 0; /* CPU_Pct default for Line/Bar */
    if (csv_data && csv_data->cols >= 4) {
        csv_col_y = 0; /* CPU_Pct */
        csv_col_x = 3; /* Temp_C for scatter */
    }
}

static void load_preferred_csv(void) {
    if (cli_csv_path[0] && load_csv_from_path(cli_csv_path)) {
        char msg[96];
        msg[0] = 0;
        vp_scat(msg, (int)sizeof(msg), "Loaded ");
        vp_scat(msg, (int)sizeof(msg), csv_data->source_name);
        vp_scat(msg, (int)sizeof(msg), " (");
        vp_scat_int(msg, (int)sizeof(msg), csv_data->rows);
        vp_scat(msg, (int)sizeof(msg), "r x ");
        vp_scat_int(msg, (int)sizeof(msg), csv_data->cols);
        vp_scat(msg, (int)sizeof(msg), "c)");
        set_status(msg);
        return;
    }
    if (load_csv_from_path("/home/user/sheet.csv")) {
        char msg[96];
        msg[0] = 0;
        vp_scat(msg, (int)sizeof(msg), "Loaded /home/user/sheet.csv (");
        vp_scat_int(msg, (int)sizeof(msg), csv_data->rows);
        vp_scat(msg, (int)sizeof(msg), "r x ");
        vp_scat_int(msg, (int)sizeof(msg), csv_data->cols);
        vp_scat(msg, (int)sizeof(msg), "c)");
        set_status(msg);
        return;
    }
    load_builtin_telemetry();
    set_status("Loaded built-in VibeOS Telemetry dataset (12 rows, 4 cols)");
}

static ColStats compute_col_stats(int col) {
    ColStats st;
    vu_memset(&st, 0, sizeof(st));
    if (!csv_data || col < 0 || col >= csv_data->cols || csv_data->rows <= 0)
        return st;

    int first = 1;
    for (int r = 0; r < csv_data->rows; ++r) {
        if (!csv_data->valid[r][col]) continue;
        vu_i64 v = csv_data->vals[r][col];
        if (first) {
            st.min_v = v;
            st.max_v = v;
            first = 0;
        } else {
            if (v < st.min_v) st.min_v = v;
            if (v > st.max_v) st.max_v = v;
        }
        st.sum_v += v;
        ++st.count;
    }
    if (st.count == 0) return st;

    /* Rounded mean */
    if (st.sum_v >= 0) st.mean_v = (st.sum_v + st.count / 2) / st.count;
    else st.mean_v = (st.sum_v - st.count / 2) / st.count;

    /* Population standard deviation via fp_sqrt */
    vu_i64 var_acc = 0;
    for (int r = 0; r < csv_data->rows; ++r) {
        if (!csv_data->valid[r][col]) continue;
        vu_i64 d = (csv_data->vals[r][col] - st.mean_v);
        /* Scale by /100 before squaring to keep variance safe for large CSV values */
        vu_i64 ds = d / 100LL;
        var_acc += ds * ds;
    }
    vu_i64 mean_sq = var_acc / (vu_i64)st.count; /* scaled by FP_ONE^2 / 10000 = 10000 */
    st.std_v = fp_sqrt(mean_sq);
    return st;
}

/* CSV Chart Plot Sub-Rect inside PLOT_X..PLOT_W leaving room for crisp axis labels */
#define C_LX (PLOT_X + 46)
#define C_RX (PLOT_X + PLOT_W - 12)
#define C_TY (PLOT_Y + 26)
#define C_BY (PLOT_Y + PLOT_H - 24)
#define C_W  (C_RX - C_LX)
#define C_H  (C_BY - C_TY)

static int csv_val_to_py(vu_i64 v, vu_i64 y_lo, vu_i64 y_hi) {
    if (y_hi <= y_lo) return (C_TY + C_BY) / 2;
    vu_i64 rel = ((v - y_lo) * (vu_i64)C_H) / (y_hi - y_lo);
    rel = fp_clamp(rel, -2000LL, 2000LL);
    return C_BY - (int)rel;
}

static int csv_val_to_px(vu_i64 v, vu_i64 x_lo, vu_i64 x_hi) {
    if (x_hi <= x_lo) return (C_LX + C_RX) / 2;
    vu_i64 rel = ((v - x_lo) * (vu_i64)C_W) / (x_hi - x_lo);
    rel = fp_clamp(rel, -2000LL, 2000LL);
    return C_LX + (int)rel;
}

static void render_csv_plot(void) {
    ag_panel(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, VP_PLOT_BG, AG_BORDER2);
    if (!csv_data || csv_data->rows <= 0 || csv_data->cols <= 0) {
        ag_text(PLOT_X + 120, PLOT_Y + 135, "No numeric CSV data loaded.", AG_MUTED);
        return;
    }

    int col_y = ag_clamp(csv_col_y, 0, csv_data->cols - 1);
    int col_x = ag_clamp(csv_col_x, 0, csv_data->cols - 1);
    int rows = csv_data->rows;
    ColStats st_y = compute_col_stats(col_y);

    static const unsigned s_col[3]  = { VP_C1, VP_C2, VP_C3 };
    static const unsigned s_glow[3] = { VP_C1_GLOW, VP_C2_GLOW, VP_C3_GLOW };

    /* Determine Y bounds */
    vu_i64 y_lo = st_y.min_v, y_hi = st_y.max_v;
    if (csv_chart == CHART_LINE && csv_all_cols) {
        int show_n = ag_min(csv_data->cols, 3);
        for (int c = 0; c < show_n; ++c) {
            ColStats sc = compute_col_stats(c);
            if (sc.count > 0) {
                if (sc.min_v < y_lo) y_lo = sc.min_v;
                if (sc.max_v > y_hi) y_hi = sc.max_v;
            }
        }
    }
    if (csv_chart == CHART_BAR) {
        if (y_lo > 0) y_lo = 0;
        if (y_hi < 0) y_hi = 0;
    }
    if (y_hi == y_lo) {
        y_lo -= FP_ONE;
        y_hi += FP_ONE;
    } else {
        vu_i64 pad = (y_hi - y_lo) / 10LL;
        if (pad < 1000LL) pad = 1000LL;
        y_hi += pad;
        if (csv_chart != CHART_BAR || y_lo < 0) y_lo -= pad;
    }

    /* Draw horizontal gridlines + Y labels (5 bands) */
    char tbuf[20];
    for (int i = 0; i <= 4; ++i) {
        vu_i64 v = y_lo + ((y_hi - y_lo) * (vu_i64)i) / 4LL;
        int py = C_BY - (C_H * i) / 4;
        ag_rect(C_LX, py, C_W, 1, (i == 0) ? VP_AXIS : VP_GRID_MAJ);
        fp_fmt_tick(tbuf, (int)sizeof(tbuf), v);
        int lw = ag_slen(tbuf) * 6;
        ag_text(ag_max(PLOT_X + 3, C_LX - lw - 4), py - 3, tbuf, VP_TICK_TXT);
    }
    /* Left Y axis border */
    ag_rect(C_LX, C_TY, 1, C_H + 1, VP_AXIS);

    if (csv_chart == CHART_LINE) {
        /* Vertical gridlines for rows */
        int lbl_step = ag_max(1, (rows + 7) / 8);
        for (int r = 0; r < rows; ++r) {
            int px = (rows > 1) ? (C_LX + (r * C_W) / (rows - 1)) : (C_LX + C_W / 2);
            if ((r % lbl_step) == 0 || r == rows - 1) {
                ag_rect(px, C_TY, 1, C_H, VP_GRID_MIN);
                int lw = ag_slen(csv_data->row_labels[r]) * 6;
                int lx = ag_clamp(px - lw / 2, PLOT_X + 4, PLOT_X + PLOT_W - lw - 4);
                ag_text_clip(lx, C_BY + 7, 36, csv_data->row_labels[r], VP_TICK_TXT);
            }
        }

        /* Mean dashed reference line for active column */
        int mean_py = csv_val_to_py(st_y.mean_v, y_lo, y_hi);
        for (int x = C_LX + 1; x < C_RX; ++x) {
            if (((x - C_LX) & 7) < 4) plot_px_a(x, mean_py, VP_MEAN, 145);
        }

        /* Plot series */
        int show_n = csv_all_cols ? ag_min(csv_data->cols, 3) : 1;
        for (int si = show_n - 1; si >= 0; --si) {
            int c = csv_all_cols ? si : col_y;
            unsigned col = s_col[si];
            unsigned gl = s_glow[si];
            int prev_px = 0, prev_py = 0, has_prev = 0;

            for (int r = 0; r < rows; ++r) {
                if (!csv_data->valid[r][c]) continue;
                int px = (rows > 1) ? (C_LX + (r * C_W) / (rows - 1)) : (C_LX + C_W / 2);
                int py = csv_val_to_py(csv_data->vals[r][c], y_lo, y_hi);

                /* Subtle translucent area fill in single-series mode */
                if (!csv_all_cols && has_prev && px > prev_px) {
                    for (int x = prev_px; x <= px; ++x) {
                        int iy = prev_py + ((py - prev_py) * (x - prev_px)) / (px - prev_px);
                        int y_top = ag_clamp(iy, C_TY, C_BY);
                        if (C_BY > y_top) plot_rect_a(x, y_top, 1, C_BY - y_top, col, 32);
                    }
                }
                if (has_prev) plot_neon_seg(prev_px, prev_py, px, py, col, gl);
                prev_px = px;
                prev_py = py;
                has_prev = 1;
            }
            /* Data point markers */
            for (int r = 0; r < rows; ++r) {
                if (!csv_data->valid[r][c]) continue;
                int px = (rows > 1) ? (C_LX + (r * C_W) / (rows - 1)) : (C_LX + C_W / 2);
                int py = csv_val_to_py(csv_data->vals[r][c], y_lo, y_hi);
                plot_fill_circle(px, py, (r == csv_sel_row && c == col_y) ? 4 : 2,
                                 (r == csv_sel_row && c == col_y) ? VP_CROSS : col);
                plot_px(px, py, 0xffffffu);
            }
        }

        /* Crosshair vertical indicator on selected row */
        if (csv_sel_row >= 0 && csv_sel_row < rows && csv_data->valid[csv_sel_row][col_y]) {
            int sx = (rows > 1) ? (C_LX + (csv_sel_row * C_W) / (rows - 1)) : (C_LX + C_W / 2);
            plot_dashed_v(sx, VP_CROSS, 95);
        }

        /* Legend when All Cols is ON */
        if (csv_all_cols) {
            int lx = C_RX - 8;
            for (int si = show_n - 1; si >= 0; --si) {
                int tw = ag_slen(csv_data->col_names[si]) * 6 + 12;
                lx -= tw + 4;
                if (lx > PLOT_X + 120) {
                    ag_rect(lx, PLOT_Y + 9, 6, 6, s_col[si]);
                    ag_text(lx + 9, PLOT_Y + 9, csv_data->col_names[si], AG_TEXT);
                }
            }
        }
    } else if (csv_chart == CHART_BAR) {
        int zero_py = ag_clamp(csv_val_to_py(0, y_lo, y_hi), C_TY, C_BY);
        ag_rect(C_LX, zero_py, C_W, 1, VP_AXIS);

        int slot_w = ag_max(2, C_W / ag_max(rows, 1));
        int bar_w = ag_max(1, slot_w - ag_clamp(slot_w / 4, 1, 6));
        int lbl_step = ag_max(1, (rows + 7) / 8);

        for (int r = 0; r < rows; ++r) {
            int bx = C_LX + (r * C_W) / rows + (slot_w - bar_w) / 2;
            if (csv_data->valid[r][col_y]) {
                vu_i64 v = csv_data->vals[r][col_y];
                int py = ag_clamp(csv_val_to_py(v, y_lo, y_hi), C_TY, C_BY);
                int y0 = ag_min(py, zero_py);
                int bh = ag_abs(zero_py - py);
                if (bh < 1) bh = 1;
                int sel = (r == csv_sel_row);
                unsigned base_c = (v >= 0) ? VP_C1 : VP_INT_NEG;
                unsigned top_c = sel ? VP_CROSS : ag_blend(base_c, 0xffffffu, 60);
                unsigned bot_c = ag_blend(base_c, VP_PLOT_BG, 140);
                ag_grad_v(bx, y0, bar_w, bh, top_c, bot_c);
                ag_frame(bx, y0, bar_w, bh, sel ? 0xffffffu : base_c);
                if (sel) {
                    fp_fmt_tick(tbuf, (int)sizeof(tbuf), v);
                    int tw = ag_slen(tbuf) * 6;
                    int tx = ag_clamp(bx + (bar_w - tw) / 2, C_LX + 2, C_RX - tw - 2);
                    int ty = ag_max(C_TY + 2, y0 - 10);
                    ag_text(tx, ty, tbuf, VP_CROSS);
                }
            }
            if ((r % lbl_step) == 0) {
                int lx = ag_clamp(bx, PLOT_X + 4, PLOT_X + PLOT_W - 24);
                ag_text_clip(lx, C_BY + 7, ag_max(18, slot_w * lbl_step), csv_data->row_labels[r], VP_TICK_TXT);
            }
        }

        /* Mean dashed line */
        int mean_py = csv_val_to_py(st_y.mean_v, y_lo, y_hi);
        for (int x = C_LX + 1; x < C_RX; ++x) {
            if (((x - C_LX) & 7) < 4) plot_px_a(x, mean_py, VP_MEAN, 165);
        }
    } else {
        /* CHART_SCATTER: X-col vs Y-col + OLS linear regression trendline */
        int use_idx_x = (csv_data->cols < 2);
        vu_i64 x_lo = 0, x_hi = (vu_i64)ag_max(rows - 1, 1) * FP_ONE;
        ColStats st_x;
        vu_memset(&st_x, 0, sizeof(st_x));
        if (!use_idx_x) {
            st_x = compute_col_stats(col_x);
            x_lo = st_x.min_v;
            x_hi = st_x.max_v;
        }
        if (x_hi == x_lo) { x_lo -= FP_ONE; x_hi += FP_ONE; }
        else {
            vu_i64 xpad = (x_hi - x_lo) / 10LL;
            if (xpad < 1000LL) xpad = 1000LL;
            x_lo -= xpad;
            x_hi += xpad;
        }

        /* Vertical gridlines + X tick labels */
        for (int i = 0; i <= 4; ++i) {
            vu_i64 xv = x_lo + ((x_hi - x_lo) * (vu_i64)i) / 4LL;
            int px = C_LX + (C_W * i) / 4;
            ag_rect(px, C_TY, 1, C_H, (i == 0) ? VP_AXIS : VP_GRID_MAJ);
            fp_fmt_tick(tbuf, (int)sizeof(tbuf), xv);
            int lw = ag_slen(tbuf) * 6;
            int lx = ag_clamp(px - lw / 2, PLOT_X + 4, PLOT_X + PLOT_W - lw - 4);
            ag_text(lx, C_BY + 7, tbuf, VP_TICK_TXT);
        }

        /* OLS Linear Regression: y = m*(x - mx) + my */
        vu_i64 sum_x = 0, sum_y = 0;
        int n_pairs = 0;
        for (int r = 0; r < rows; ++r) {
            if (!csv_data->valid[r][col_y]) continue;
            if (!use_idx_x && !csv_data->valid[r][col_x]) continue;
            vu_i64 xv = use_idx_x ? ((vu_i64)r * FP_ONE) : csv_data->vals[r][col_x];
            sum_x += xv;
            sum_y += csv_data->vals[r][col_y];
            ++n_pairs;
        }
        if (n_pairs >= 2) {
            vu_i64 mx = sum_x / n_pairs;
            vu_i64 my = sum_y / n_pairs;
            vu_i64 sxx = 0, sxy = 0;
            for (int r = 0; r < rows; ++r) {
                if (!csv_data->valid[r][col_y]) continue;
                if (!use_idx_x && !csv_data->valid[r][col_x]) continue;
                vu_i64 xv = use_idx_x ? ((vu_i64)r * FP_ONE) : csv_data->vals[r][col_x];
                vu_i64 dx = (xv - mx) / 100LL;
                vu_i64 dy = (csv_data->vals[r][col_y] - my) / 100LL;
                sxx += dx * dx;
                sxy += dx * dy;
            }
            if (sxx > 0) {
                vu_i64 y0 = my + (sxy * (x_lo - mx)) / sxx;
                vu_i64 y1 = my + (sxy * (x_hi - mx)) / sxx;
                plot_neon_seg(csv_val_to_px(x_lo, x_lo, x_hi), csv_val_to_py(y0, y_lo, y_hi),
                              csv_val_to_px(x_hi, x_lo, x_hi), csv_val_to_py(y1, y_lo, y_hi),
                              VP_C2, VP_C2_GLOW);
            }
        }

        /* Draw scatter markers */
        for (int r = 0; r < rows; ++r) {
            if (!csv_data->valid[r][col_y]) continue;
            if (!use_idx_x && !csv_data->valid[r][col_x]) continue;
            vu_i64 xv = use_idx_x ? ((vu_i64)r * FP_ONE) : csv_data->vals[r][col_x];
            vu_i64 yv = csv_data->vals[r][col_y];
            int px = csv_val_to_px(xv, x_lo, x_hi);
            int py = csv_val_to_py(yv, y_lo, y_hi);
            int sel = (r == csv_sel_row);
            plot_fill_circle(px, py, sel ? 5 : 3, sel ? VP_CROSS : VP_C1);
            plot_px(px, py, 0xffffffu);
        }
    }

    /* Top-left CSV Chart Badge */
    char badge[54];
    badge[0] = 0;
    const char *cn = (csv_chart == CHART_LINE) ? "Line" :
                     (csv_chart == CHART_BAR) ? "Bar" : "Scatter";
    vp_scat(badge, (int)sizeof(badge), cn);
    vp_scat(badge, (int)sizeof(badge), ": ");
    if (csv_chart == CHART_SCATTER && csv_data->cols >= 2) {
        vp_scat(badge, (int)sizeof(badge), csv_data->col_names[col_x]);
        vp_scat(badge, (int)sizeof(badge), " vs ");
    }
    vp_scat(badge, (int)sizeof(badge), csv_data->col_names[col_y]);
    int bw = ag_min(ag_slen(badge) * 6 + 10, PLOT_W - 20);
    ag_rect_a(PLOT_X + 6, PLOT_Y + 5, bw, 15, 0x0b1220u, 220);
    ag_frame(PLOT_X + 6, PLOT_Y + 5, bw, 15, AG_BORDER);
    ag_text_clip(PLOT_X + 11, PLOT_Y + 9, bw - 8, badge, AG_TEXT);
}

/* =========================================================================
 * 9. Real 24-bit BMP Exporter (144x96 exact 3:1 filtered plot capture)
 * ========================================================================= */

static unsigned sample_plot_3x3(int bx, int by) {
    int sx = PLOT_X + bx * 3;
    int sy = PLOT_Y + by * 3;
    int sum_r = 0, sum_g = 0, sum_b = 0;
    int best_lum = -1;
    unsigned best_px = VP_PLOT_BG;

    for (int dy = 0; dy < 3; ++dy) {
        for (int dx = 0; dx < 3; ++dx) {
            unsigned px = ag_getpx(sx + dx, sy + dy);
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8) & 255u);
            int b = (int)(px & 255u);
            sum_r += r;
            sum_g += g;
            sum_b += b;
            int lum = r * 2 + g * 4 + b;
            if (lum > best_lum) {
                best_lum = lum;
                best_px = px;
            }
        }
    }
    /* Preserve bright curve/text/axis pixels against dark grid background */
    if (best_lum > 380) return best_px;
    return ag_rgb(sum_r / 9, sum_g / 9, sum_b / 9);
}

static long save_plot_bmp(const char *path) {
    if (!ag_fb || !ag_io_scratch) return -VIBE_EINVAL;
    unsigned stride = ((unsigned)BMP_W * 3u + 3u) & ~3u;
    unsigned pix_bytes = stride * (unsigned)BMP_H;
    unsigned total = 54u + pix_bytes;
    if (total > 65536u) return -VIBE_ENOSPC;

    vu_memset(ag_io_scratch, 0, 54u);
    ag_io_scratch[0] = 'B';
    ag_io_scratch[1] = 'M';
    ag_wr32(ag_io_scratch + 2, total);
    ag_wr32(ag_io_scratch + 10, 54u);
    ag_wr32(ag_io_scratch + 14, 40u);
    ag_wr32(ag_io_scratch + 18, (unsigned)BMP_W);
    ag_wr32(ag_io_scratch + 22, (unsigned)BMP_H);
    ag_wr16(ag_io_scratch + 26, 1u);
    ag_wr16(ag_io_scratch + 28, 24u);
    ag_wr32(ag_io_scratch + 34, pix_bytes);

    for (int y = 0; y < BMP_H; ++y) {
        unsigned char *row = ag_io_scratch + 54u + (unsigned)(BMP_H - 1 - y) * stride;
        for (int x = 0; x < BMP_W; ++x) {
            unsigned px = sample_plot_3x3(x, y);
            row[x * 3 + 0] = (unsigned char)(px & 0xffu);
            row[x * 3 + 1] = (unsigned char)((px >> 8) & 0xffu);
            row[x * 3 + 2] = (unsigned char)((px >> 16) & 0xffu);
        }
        for (unsigned p = (unsigned)BMP_W * 3u; p < stride; ++p) row[p] = 0;
    }
    return vibe_save_file(path, ag_io_scratch, total);
}

static void export_plot_interactive(void) {
    long rc = save_plot_bmp("/home/user/vibeplot.bmp");
    if (rc > 0) {
        set_status("Exported 24-bit BMP -> /home/user/vibeplot.bmp (144x96)");
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int i = 1; i <= 99; ++i) {
            char path[64];
            path[0] = 0;
            vp_scat(path, (int)sizeof(path), "/home/user/vibeplot-");
            vp_scat_int(path, (int)sizeof(path), i);
            vp_scat(path, (int)sizeof(path), ".bmp");
            rc = save_plot_bmp(path);
            if (rc > 0) {
                char msg[96];
                msg[0] = 0;
                vp_scat(msg, (int)sizeof(msg), "Exported BMP -> ");
                vp_scat(msg, (int)sizeof(msg), path);
                set_status(msg);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    set_status("BMP export failed (check /home/user permissions/space)");
}

/* =========================================================================
 * 10. UI Widgets, Sidebar Inspector & Interactive Render Loop
 * ========================================================================= */

static int vp_checkbox(int x, int y, int w, int h, const char *label,
                       int *checked, unsigned swatch_rgb, int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h)) {
        *checked = !(*checked);
        changed = 1;
    }
    int box_y = y + (h - 10) / 2;
    ag_panel(x, box_y, 10, 10, *checked ? ag_blend(AG_WELL, swatch_rgb, 110) : AG_WELL,
             *checked ? swatch_rgb : AG_BORDER2);
    if (*checked) {
        ag_rect(x + 2, box_y + 2, 6, 6, swatch_rgb);
    }
    int tx = x + 14;
    if (swatch_rgb) {
        ag_rect(tx, y + (h - 6) / 2, 3, 6, swatch_rgb);
        tx += 6;
    }
    ag_text_clip(tx, y + (h - 7) / 2, w - (tx - x) - 2, label,
                 *checked ? AG_TEXT : AG_MUTED);
    return changed;
}

static int vp_slider_fmt(int x, int y, int w, int h, const char *label,
                         const char *val_str, int *val, int vmin, int vmax,
                         unsigned accent, int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (x + 2), 0, ag_max(w - 4, 1));
        int nv = vmin + (rel * (vmax - vmin) + (w - 4) / 2) / ag_max(w - 4, 1);
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int pct = (vmax > vmin) ? ((v - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (pct > 0) ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, accent, 120));
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, accent);
    int nw = ag_slen(val_str) * 6;
    if (label) ag_text_clip(x + 5, y + (h - 7) / 2, w - nw - 12, label, AG_TEXT);
    ag_text(x + w - nw - 4, y + (h - 7) / 2, val_str, 0xffffffu);
    return changed;
}

static void handle_plot_click(int mx, int my) {
    if (app_mode == MODE_CSV) {
        if (!csv_data || csv_data->rows <= 0) return;
        int rows = csv_data->rows;
        if (csv_chart == CHART_SCATTER) {
            int col_y = ag_clamp(csv_col_y, 0, csv_data->cols - 1);
            int col_x = ag_clamp(csv_col_x, 0, csv_data->cols - 1);
            int use_idx_x = (csv_data->cols < 2);
            ColStats sy = compute_col_stats(col_y);
            vu_i64 y_lo = sy.min_v, y_hi = sy.max_v;
            if (y_hi == y_lo) { y_lo -= FP_ONE; y_hi += FP_ONE; }
            else { vu_i64 p = (y_hi - y_lo) / 10LL; y_lo -= p; y_hi += p; }
            vu_i64 x_lo = 0, x_hi = (vu_i64)ag_max(rows - 1, 1) * FP_ONE;
            if (!use_idx_x) {
                ColStats sx = compute_col_stats(col_x);
                x_lo = sx.min_v; x_hi = sx.max_v;
            }
            if (x_hi == x_lo) { x_lo -= FP_ONE; x_hi += FP_ONE; }
            else { vu_i64 p = (x_hi - x_lo) / 10LL; x_lo -= p; x_hi += p; }
            int best_d2 = 0x7fffffff;
            for (int r = 0; r < rows; ++r) {
                if (!csv_data->valid[r][col_y]) continue;
                vu_i64 xv = use_idx_x ? ((vu_i64)r * FP_ONE) : csv_data->vals[r][col_x];
                int px = csv_val_to_px(xv, x_lo, x_hi);
                int py = csv_val_to_py(csv_data->vals[r][col_y], y_lo, y_hi);
                int d2 = (px - mx) * (px - mx) + (py - my) * (py - my);
                if (d2 < best_d2) { best_d2 = d2; csv_sel_row = r; }
            }
        } else {
            int rel = ag_clamp(mx - C_LX, 0, C_W);
            int r = (csv_chart == CHART_BAR)
                        ? (rel * rows) / ag_max(C_W, 1)
                        : ((rows > 1) ? ((rel * (rows - 1) + C_W / 2) / C_W) : 0);
            csv_sel_row = ag_clamp(r, 0, rows - 1);
        }
        return;
    }

    cross_active = 1;
    cross_wx = px_to_wx(mx);
    cross_wy = py_to_wy(my);
}

static int render_sidebar_func(int clicked, int mx, int my) {
    int changed = 0;
    int sx = SIDE_X + 6;
    int sw = SIDE_W - 12;
    int y = SIDE_Y + 6;

    ag_text(sx, y, "FUNCTION PRESETS", AG_MUTED);
    y += 11;
    int bw = (sw - 4) / 2;
    if (ag_button(sx, y, bw, 16, "Harmonic", func_preset == FPRE_HARMONIC, AG_ACCENT, clicked, mx, my)) {
        func_preset = FPRE_HARMONIC; changed = 1;
    }
    if (ag_button(sx + bw + 4, y, bw, 16, "Damped", func_preset == FPRE_DAMPED, AG_ACCENT, clicked, mx, my)) {
        func_preset = FPRE_DAMPED; changed = 1;
    }
    y += 19;
    if (ag_button(sx, y, bw, 16, "Cubic/Par", func_preset == FPRE_POLY, AG_ACCENT, clicked, mx, my)) {
        func_preset = FPRE_POLY; changed = 1;
    }
    if (ag_button(sx + bw + 4, y, bw, 16, "Fourier", func_preset == FPRE_FOURIER, AG_ACCENT, clicked, mx, my)) {
        func_preset = FPRE_FOURIER; changed = 1;
    }
    y += 21;

    /* Curve toggles */
    ag_text(sx, y, "CURVES & CALCULUS", AG_MUTED);
    y += 10;
    const char *l1 = "f1: sin(ax)+cos(bx)";
    const char *l2 = "f2: 1.5*sin(ax)";
    const char *l3 = "f3: 1.5*cos(bx)";
    if (func_preset == FPRE_DAMPED) {
        l1 = "f1: e^(-dx)cos(wx)";
        l2 = "f2: +3*e^(-d|x|)";
        l3 = "f3: -3*e^(-d|x|)";
    } else if (func_preset == FPRE_POLY) {
        l1 = "f1: Cubic ax^3-bx+c";
        l2 = "f2: Parabola bx^2";
        l3 = "f3: Linear ax+c";
    } else if (func_preset == FPRE_FOURIER) {
        l1 = "f1: Fourier Sum S_N";
        l2 = "f2: Ideal Target";
        l3 = "f3: Error (Id-S_N)";
    }
    if (vp_checkbox(sx, y, sw, 13, l1, &curve_on[0], VP_C1, clicked, mx, my)) changed = 1;
    y += 14;
    if (vp_checkbox(sx, y, sw, 13, l2, &curve_on[1], VP_C2, clicked, mx, my)) changed = 1;
    y += 14;
    if (vp_checkbox(sx, y, sw, 13, l3, &curve_on[2], VP_C3, clicked, mx, my)) changed = 1;
    y += 16;

    /* Integral & Derivative checkboxes */
    if (vp_checkbox(sx, y, bw, 14, "Integral", &show_integral, VP_INT_POS, clicked, mx, my)) changed = 1;
    if (vp_checkbox(sx + bw + 4, y, bw, 14, "f'(x)", &show_deriv, VP_DERIV, clicked, mx, my)) changed = 1;
    y += 18;

    /* Preset-specific Sliders */
    char vbuf[16];
    if (func_preset == FPRE_HARMONIC) {
        ag_int_str(vbuf, fp_harm_a);
        if (vp_slider_fmt(sx, y, sw, 15, "Freq a", vbuf, &fp_harm_a, 1, 6, VP_C1, clicked, mx, my)) changed = 1;
        y += 18;
        ag_int_str(vbuf, fp_harm_b);
        if (vp_slider_fmt(sx, y, sw, 15, "Freq b", vbuf, &fp_harm_b, 1, 6, VP_C2, clicked, mx, my)) changed = 1;
        y += 18;
        vbuf[0] = 0; vp_scat_int(vbuf, 16, fp_phase_deg); vp_scat(vbuf, 16, "d");
        if (vp_slider_fmt(sx, y, sw, 15, "Phase", vbuf, &fp_phase_deg, 0, 360, AG_ACCENT, clicked, mx, my)) changed = 1;
    } else if (func_preset == FPRE_DAMPED) {
        ag_int_str(vbuf, fp_damp_w);
        if (vp_slider_fmt(sx, y, sw, 15, "Freq w", vbuf, &fp_damp_w, 1, 8, VP_C1, clicked, mx, my)) changed = 1;
        y += 18;
        vbuf[0] = 0; vp_scat(vbuf, 16, "0."); vp_scat_int(vbuf, 16, fp_damp_d);
        if (fp_damp_d == 10) ag_scpy(vbuf, "1.0", 16);
        if (vp_slider_fmt(sx, y, sw, 15, "Decay d", vbuf, &fp_damp_d, 1, 10, VP_C2, clicked, mx, my)) changed = 1;
        y += 18;
        vbuf[0] = 0; vp_scat_int(vbuf, 16, fp_phase_deg); vp_scat(vbuf, 16, "d");
        if (vp_slider_fmt(sx, y, sw, 15, "Phase", vbuf, &fp_phase_deg, 0, 360, AG_ACCENT, clicked, mx, my)) changed = 1;
    } else if (func_preset == FPRE_POLY) {
        fp_fmt_tick(vbuf, 16, (vu_i64)fp_poly_a * 1000LL);
        if (vp_slider_fmt(sx, y, sw, 15, "Coeff a", vbuf, &fp_poly_a, -20, 20, VP_C1, clicked, mx, my)) changed = 1;
        y += 18;
        fp_fmt_tick(vbuf, 16, (vu_i64)fp_poly_b * 1000LL);
        if (vp_slider_fmt(sx, y, sw, 15, "Coeff b", vbuf, &fp_poly_b, -20, 20, VP_C2, clicked, mx, my)) changed = 1;
        y += 18;
        fp_fmt_tick(vbuf, 16, (vu_i64)fp_poly_c * 1000LL);
        if (vp_slider_fmt(sx, y, sw, 15, "Shift c", vbuf, &fp_poly_c, -30, 30, VP_C3, clicked, mx, my)) changed = 1;
    } else {
        int tw = (sw - 6) / 3;
        if (ag_button(sx, y, tw, 15, "Sqr", fp_four_wave == FWAVE_SQUARE, VP_C1, clicked, mx, my)) {
            fp_four_wave = FWAVE_SQUARE; changed = 1;
        }
        if (ag_button(sx + tw + 3, y, tw, 15, "Tri", fp_four_wave == FWAVE_TRIANGLE, VP_C1, clicked, mx, my)) {
            fp_four_wave = FWAVE_TRIANGLE; changed = 1;
        }
        if (ag_button(sx + (tw + 3) * 2, y, tw, 15, "Saw", fp_four_wave == FWAVE_SAW, VP_C1, clicked, mx, my)) {
            fp_four_wave = FWAVE_SAW; changed = 1;
        }
        y += 18;
        ag_int_str(vbuf, fp_four_n);
        if (vp_slider_fmt(sx, y, sw, 15, "Harm N", vbuf, &fp_four_n, 1, 11, VP_C1, clicked, mx, my)) changed = 1;
        y += 18;
        ag_int_str(vbuf, fp_four_freq);
        if (vp_slider_fmt(sx, y, sw, 15, "Freq f", vbuf, &fp_four_freq, 1, 4, VP_C2, clicked, mx, my)) changed = 1;
    }

    /* Crosshair Inspector Card at bottom of sidebar */
    int iy = SIDE_Y + 200;
    ag_panel(sx, iy, sw, 82, AG_WELL, AG_BORDER);
    ag_text(sx + 5, iy + 4, "CROSSHAIR INSPECTOR", AG_ACCENT);

    char line[36], n1[16], n2[16];
    fp_fmt2(n1, 16, cross_wx, 1);
    fp_fmt2(n2, 16, cross_wy, 1);
    line[0] = 0;
    vp_scat(line, 36, "X:"); vp_scat(line, 36, n1);
    vp_scat(line, 36, " Y:"); vp_scat(line, 36, n2);
    ag_text_clip(sx + 5, iy + 16, sw - 8, line, VP_CROSS);

    vu_i64 f1 = eval_func_curve(0, cross_wx);
    vu_i64 f2 = eval_func_curve(1, cross_wx);
    vu_i64 f3 = eval_func_curve(2, cross_wx);

    fp_fmt2(n1, 16, f1, 1);
    line[0] = 0; vp_scat(line, 36, "f1(x) = "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 28, sw - 8, line, curve_on[0] ? VP_C1 : AG_MUTED);

    fp_fmt2(n1, 16, f2, 1);
    line[0] = 0; vp_scat(line, 36, "f2(x) = "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 39, sw - 8, line, curve_on[1] ? VP_C2 : AG_MUTED);

    fp_fmt2(n1, 16, f3, 1);
    line[0] = 0; vp_scat(line, 36, "f3(x) = "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 50, sw - 8, line, curve_on[2] ? VP_C3 : AG_MUTED);

    int p_idx = primary_active_curve();
    if (show_deriv) {
        fp_fmt2(n1, 16, eval_func_deriv(p_idx, cross_wx), 1);
        line[0] = 0; vp_scat(line, 36, "f'(x) = "); vp_scat(line, 36, n1);
        ag_text_clip(sx + 5, iy + 61, sw - 8, line, VP_DERIV);
    } else if (show_integral) {
        fp_fmt2(n1, 16, last_integral_fp, 1);
        line[0] = 0; vp_scat(line, 36, "Area  = "); vp_scat(line, 36, n1);
        ag_text_clip(sx + 5, iy + 61, sw - 8, line, VP_INT_POS);
    } else {
        ag_text_clip(sx + 5, iy + 61, sw - 8, "Click plot to inspect", AG_MUTED);
    }

    if (show_deriv && show_integral) {
        fp_fmt2(n1, 16, last_integral_fp, 1);
        line[0] = 0; vp_scat(line, 36, "Int   = "); vp_scat(line, 36, n1);
        ag_text_clip(sx + 5, iy + 72, sw - 8, line, VP_INT_POS);
    } else {
        ag_text_clip(sx + 5, iy + 72, sw - 8, "WASD:Pan  +/-:Zoom", AG_MUTED);
    }

    return changed;
}

static int render_sidebar_param(int clicked, int mx, int my) {
    int changed = 0;
    int sx = SIDE_X + 6;
    int sw = SIDE_W - 12;
    int y = SIDE_Y + 6;

    ag_text(sx, y, "PARAMETRIC & POLAR", AG_MUTED);
    y += 11;
    int bw = (sw - 6) / 3;
    if (ag_button(sx, y, bw, 17, "Lissaj", param_fam == PFAM_LISSAJOUS, AG_ACCENT, clicked, mx, my)) {
        param_fam = PFAM_LISSAJOUS; changed = 1;
    }
    if (ag_button(sx + bw + 3, y, bw, 17, "Rose", param_fam == PFAM_ROSE, AG_ACCENT, clicked, mx, my)) {
        param_fam = PFAM_ROSE;
        if (grid_mode == GRID_CART) grid_mode = GRID_POLAR;
        changed = 1;
    }
    if (ag_button(sx + (bw + 3) * 2, y, bw, 17, "Spiro", param_fam == PFAM_SPIRO, AG_ACCENT, clicked, mx, my)) {
        param_fam = PFAM_SPIRO; changed = 1;
    }
    y += 23;

    ag_text(sx, y, "PARAMETERS", AG_MUTED);
    y += 11;
    char vbuf[16];
    if (param_fam == PFAM_LISSAJOUS) {
        ag_int_str(vbuf, par_liss_a);
        if (vp_slider_fmt(sx, y, sw, 16, "Freq A", vbuf, &par_liss_a, 1, 9, VP_C1, clicked, mx, my)) changed = 1;
        y += 20;
        ag_int_str(vbuf, par_liss_b);
        if (vp_slider_fmt(sx, y, sw, 16, "Freq B", vbuf, &par_liss_b, 1, 9, VP_C2, clicked, mx, my)) changed = 1;
        y += 20;
        vbuf[0] = 0; vp_scat_int(vbuf, 16, par_phase); vp_scat(vbuf, 16, "d");
        if (vp_slider_fmt(sx, y, sw, 16, "Phase", vbuf, &par_phase, 0, 360, VP_C3, clicked, mx, my)) changed = 1;
        y += 22;
    } else if (param_fam == PFAM_ROSE) {
        ag_int_str(vbuf, par_rose_k);
        if (vp_slider_fmt(sx, y, sw, 16, "Num k", vbuf, &par_rose_k, 1, 9, VP_C1, clicked, mx, my)) changed = 1;
        y += 20;
        ag_int_str(vbuf, par_rose_d);
        if (vp_slider_fmt(sx, y, sw, 16, "Den d", vbuf, &par_rose_d, 1, 5, VP_C2, clicked, mx, my)) changed = 1;
        y += 20;
        vbuf[0] = 0; vp_scat_int(vbuf, 16, par_rose_rot); vp_scat(vbuf, 16, "d");
        if (vp_slider_fmt(sx, y, sw, 16, "Rotate", vbuf, &par_rose_rot, 0, 360, VP_C3, clicked, mx, my)) changed = 1;
        y += 22;
    } else {
        ag_int_str(vbuf, par_spiro_R);
        if (vp_slider_fmt(sx, y, sw, 15, "Fixed R", vbuf, &par_spiro_R, 2, 10, VP_C1, clicked, mx, my)) changed = 1;
        y += 18;
        ag_int_str(vbuf, par_spiro_r);
        if (vp_slider_fmt(sx, y, sw, 15, "Roll r", vbuf, &par_spiro_r, 1, 7, VP_C2, clicked, mx, my)) changed = 1;
        y += 18;
        ag_int_str(vbuf, par_spiro_d);
        if (vp_slider_fmt(sx, y, sw, 15, "Pen d", vbuf, &par_spiro_d, 1, 10, VP_C3, clicked, mx, my)) changed = 1;
        y += 18;
        vbuf[0] = 0; vp_scat_int(vbuf, 16, par_phase); vp_scat(vbuf, 16, "d");
        if (vp_slider_fmt(sx, y, sw, 15, "Phase", vbuf, &par_phase, 0, 360, AG_ACCENT, clicked, mx, my)) changed = 1;
        y += 18;
    }

    /* Visual Options */
    int hw = (sw - 4) / 2;
    if (vp_checkbox(sx, y, hw, 14, "Rainbow", &par_rainbow, AG_ACCENT2, clicked, mx, my)) changed = 1;
    if (vp_checkbox(sx + hw + 4, y, hw, 14, "Tracer", &par_tracer, VP_C1, clicked, mx, my)) changed = 1;
    y += 17;
    if (vp_checkbox(sx, y, sw, 14, "Live Phase Anim", &anim_on, AG_OK, clicked, mx, my)) changed = 1;

    /* Live Formula Card */
    int fy = SIDE_Y + 160;
    ag_panel(sx, fy, sw, 34, AG_WELL, AG_BORDER);
    ag_text(sx + 5, fy + 4, "EQUATION", AG_MUTED);
    if (param_fam == PFAM_LISSAJOUS) {
        ag_text_clip(sx + 5, fy + 14, sw - 8, "x = 3.3 sin(A*t + phi)", VP_C1);
        ag_text_clip(sx + 5, fy + 24, sw - 8, "y = 2.8 sin(B*t)", VP_C2);
    } else if (param_fam == PFAM_ROSE) {
        ag_text_clip(sx + 5, fy + 14, sw - 8, "r = 3.2 cos((k/d)*th)", VP_C1);
        ag_text_clip(sx + 5, fy + 24, sw - 8, "x=r cos(th) y=r sin(th)", VP_C2);
    } else {
        ag_text_clip(sx + 5, fy + 14, sw - 8, "(R+r)cos t - d cos(mt)", VP_C1);
        ag_text_clip(sx + 5, fy + 24, sw - 8, "m = (R+r)/r  Epitrochoid", VP_C2);
    }

    /* Parametric Inspector Card */
    int iy = SIDE_Y + 200;
    ag_panel(sx, iy, sw, 82, AG_WELL, AG_BORDER);
    ag_text(sx + 5, iy + 4, "CURVE INSPECTOR", AG_ACCENT);

    char line[36], n1[16], n2[16];
    fp_fmt2(n1, 16, cross_wx, 1);
    fp_fmt2(n2, 16, cross_wy, 1);
    line[0] = 0;
    vp_scat(line, 36, "Cur:"); vp_scat(line, 36, n1);
    vp_scat(line, 36, ","); vp_scat(line, 36, n2);
    ag_text_clip(sx + 5, iy + 17, sw - 8, line, AG_MUTED);

    line[0] = 0;
    vp_scat(line, 36, "Near t = ");
    vp_scat_int(line, 36, par_near_deg);
    vp_scat(line, 36, " deg");
    ag_text_clip(sx + 5, iy + 29, sw - 8, line, VP_CROSS);

    fp_fmt2(n1, 16, par_near_x, 1);
    line[0] = 0; vp_scat(line, 36, "x(t) = "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 41, sw - 8, line, VP_C1);

    fp_fmt2(n1, 16, par_near_y, 1);
    line[0] = 0; vp_scat(line, 36, "y(t) = "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 53, sw - 8, line, VP_C2);

    /* Radius r = sqrt(x^2 + y^2) */
    vu_i64 r_fp = fp_sqrt(fp_mul(par_near_x, par_near_x) + fp_mul(par_near_y, par_near_y));
    fp_fmt2(n1, 16, r_fp, 0);
    line[0] = 0; vp_scat(line, 36, "r(t) = "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 65, sw - 8, line, VP_C3);

    return changed;
}

static int render_sidebar_csv(int clicked, int mx, int my) {
    int changed = 0;
    int sx = SIDE_X + 6;
    int sw = SIDE_W - 12;
    int y = SIDE_Y + 6;

    ag_text(sx, y, "CSV CHART STYLE", AG_MUTED);
    y += 11;
    int bw = (sw - 6) / 3;
    if (ag_button(sx, y, bw, 17, "Line", csv_chart == CHART_LINE, AG_ACCENT, clicked, mx, my)) {
        csv_chart = CHART_LINE; changed = 1;
    }
    if (ag_button(sx + bw + 3, y, bw, 17, "Bar", csv_chart == CHART_BAR, AG_ACCENT, clicked, mx, my)) {
        csv_chart = CHART_BAR; changed = 1;
    }
    if (ag_button(sx + (bw + 3) * 2, y, bw, 17, "Scat", csv_chart == CHART_SCATTER, AG_ACCENT, clicked, mx, my)) {
        csv_chart = CHART_SCATTER; changed = 1;
    }
    y += 22;

    /* Dataset buttons */
    int hw = (sw - 4) / 2;
    if (ag_button(sx, y, hw, 16, "Load CSV", 0, AG_OK, clicked, mx, my)) {
        load_preferred_csv(); changed = 1;
    }
    if (ag_button(sx + hw + 4, y, hw, 16, "Telemetry", 0, AG_ACCENT2, clicked, mx, my)) {
        load_builtin_telemetry();
        set_status("Loaded built-in VibeOS Telemetry dataset");
        changed = 1;
    }
    y += 20;

    /* Column selectors */
    int ncols = csv_data ? csv_data->cols : 0;
    int col_y = (ncols > 0) ? ag_clamp(csv_col_y, 0, ncols - 1) : 0;
    int col_x = (ncols > 0) ? ag_clamp(csv_col_x, 0, ncols - 1) : 0;

    ag_text(sx, y, "Y COLUMN", AG_MUTED);
    y += 10;
    if (ag_button(sx, y, 22, 16, "<", 0, AG_ACCENT, clicked, mx, my) && ncols > 0) {
        csv_col_y = (col_y + ncols - 1) % ncols; changed = 1;
    }
    ag_panel(sx + 25, y, sw - 50, 16, AG_WELL, AG_BORDER);
    if (ncols > 0) ag_text_clip(sx + 29, y + 4, sw - 58, csv_data->col_names[col_y], VP_C1);
    if (ag_button(sx + sw - 22, y, 22, 16, ">", 0, AG_ACCENT, clicked, mx, my) && ncols > 0) {
        csv_col_y = (col_y + 1) % ncols; changed = 1;
    }
    y += 20;

    if (csv_chart == CHART_SCATTER && ncols >= 2) {
        ag_text(sx, y, "X COLUMN (SCATTER)", AG_MUTED);
        y += 10;
        if (ag_button(sx, y, 22, 16, "<", 0, AG_ACCENT, clicked, mx, my)) {
            csv_col_x = (col_x + ncols - 1) % ncols; changed = 1;
        }
        ag_panel(sx + 25, y, sw - 50, 16, AG_WELL, AG_BORDER);
        ag_text_clip(sx + 29, y + 4, sw - 58, csv_data->col_names[col_x], VP_C2);
        if (ag_button(sx + sw - 22, y, 22, 16, ">", 0, AG_ACCENT, clicked, mx, my)) {
            csv_col_x = (col_x + 1) % ncols; changed = 1;
        }
        y += 20;
    } else if (csv_chart == CHART_LINE) {
        if (vp_checkbox(sx, y, sw, 15, "Plot All Columns (3)", &csv_all_cols, VP_C2, clicked, mx, my))
            changed = 1;
        y += 20;
    }

    /* Live Statistics Card */
    int iy = SIDE_Y + 148;
    ag_panel(sx, iy, sw, 134, AG_WELL, AG_BORDER);
    ag_text(sx + 5, iy + 5, "LIVE STATISTICS", AG_ACCENT);

    ColStats st = compute_col_stats(col_y);
    char line[36], n1[16];

    line[0] = 0;
    vp_scat(line, 36, "Src: ");
    if (csv_data) vp_scat(line, 36, csv_data->source_name);
    ag_text_clip(sx + 5, iy + 18, sw - 8, line, AG_MUTED);

    line[0] = 0;
    vp_scat(line, 36, "Count: ");
    vp_scat_int(line, 36, st.count);
    vp_scat(line, 36, " rows");
    ag_text_clip(sx + 5, iy + 30, sw - 8, line, AG_TEXT);

    fp_fmt2(n1, 16, st.min_v, 0);
    line[0] = 0; vp_scat(line, 36, "Min  : "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 43, sw - 8, line, VP_C1);

    fp_fmt2(n1, 16, st.max_v, 0);
    line[0] = 0; vp_scat(line, 36, "Max  : "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 55, sw - 8, line, VP_C2);

    fp_fmt2(n1, 16, st.mean_v, 0);
    line[0] = 0; vp_scat(line, 36, "Mean : "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 67, sw - 8, line, VP_MEAN);

    fp_fmt2(n1, 16, st.sum_v, 0);
    line[0] = 0; vp_scat(line, 36, "Sum  : "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 79, sw - 8, line, VP_C3);

    fp_fmt2(n1, 16, st.std_v, 0);
    line[0] = 0; vp_scat(line, 36, "StdDv: "); vp_scat(line, 36, n1);
    ag_text_clip(sx + 5, iy + 91, sw - 8, line, AG_TEXT);

    /* Selected Point Inspector */
    ag_rect(sx + 4, iy + 104, sw - 8, 1, AG_BORDER);
    if (csv_data && csv_sel_row >= 0 && csv_sel_row < csv_data->rows &&
        csv_data->valid[csv_sel_row][col_y]) {
        fp_fmt2(n1, 16, csv_data->vals[csv_sel_row][col_y], 0);
        line[0] = 0;
        vp_scat(line, 36, "Pt[");
        vp_scat(line, 36, csv_data->row_labels[csv_sel_row]);
        vp_scat(line, 36, "]: ");
        vp_scat(line, 36, n1);
        ag_text_clip(sx + 5, iy + 109, sw - 8, line, VP_CROSS);
        ag_text_clip(sx + 5, iy + 121, sw - 8, "Click chart to inspect", AG_MUTED);
    }

    return changed;
}

static int render_and_interact(int clicked, int mx, int my) {
    int changed = 0;
    ag_clear(AG_BG);

    /* 1. Top Studio Header */
    const char *mode_badge = (app_mode == MODE_FUNC) ? "FUNCTIONS" :
                             (app_mode == MODE_PARAM) ? "PARAMETRIC" : "CSV DATA";
    ag_topbar("VibePlot", "Scientific Grapher & Data Studio", mode_badge);

    /* 2. Mode & Viewport Action Ribbon (y = 24..46) */
    ag_rect(0, 24, AG_W, 22, AG_PANEL);
    ag_rect(0, 45, AG_W, 1, AG_BORDER);

    if (ag_button(6, 26, 94, 17, "1:Functions", app_mode == MODE_FUNC, AG_ACCENT, clicked, mx, my)) {
        app_mode = MODE_FUNC; changed = 1;
    }
    if (ag_button(104, 26, 98, 17, "2:Parametric", app_mode == MODE_PARAM, AG_ACCENT2, clicked, mx, my)) {
        app_mode = MODE_PARAM; anim_on = 1; changed = 1;
    }
    if (ag_button(206, 26, 92, 17, "3:CSV Chart", app_mode == MODE_CSV, AG_OK, clicked, mx, my)) {
        app_mode = MODE_CSV; changed = 1;
    }

    if (ag_button(306, 26, 22, 17, "+", 0, AG_ACCENT, clicked, mx, my)) {
        zoom_in(); changed = 1;
    }
    if (ag_button(330, 26, 22, 17, "-", 0, AG_ACCENT, clicked, mx, my)) {
        zoom_out(); changed = 1;
    }
    if (ag_button(354, 26, 36, 17, "Rst", 0, AG_ACCENT, clicked, mx, my)) {
        reset_view(); changed = 1;
    }
    const char *g_lbl = (grid_mode == GRID_CART) ? "Grid:XY" :
                        (grid_mode == GRID_POLAR) ? "Grid:Pol" : "Grid:All";
    if (ag_button(394, 26, 66, 17, g_lbl, grid_mode != GRID_CART, AG_ACCENT, clicked, mx, my)) {
        grid_mode = (grid_mode + 1) % 3; changed = 1;
    }
    if (ag_button(464, 26, 46, 17, anim_on ? "Pause" : "Anim", anim_on, AG_WARN, clicked, mx, my)) {
        anim_on = !anim_on; changed = 1;
    }
    int want_export = ag_button(514, 26, 80, 17, "Export BMP", 0, AG_OK, clicked, mx, my);
    if (ag_button(598, 26, 36, 17, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
        return 1;
    }

    /* 3. Handle Click Inside Main Plot Viewport */
    if (clicked && ag_hit(mx, my, PLOT_X + 1, PLOT_Y + 1, PLOT_W - 2, PLOT_H - 2)) {
        handle_plot_click(mx, my);
        changed = 1;
    }

    /* 4. Render Plot Viewport */
    if (app_mode == MODE_FUNC) render_func_plot();
    else if (app_mode == MODE_PARAM) render_param_plot();
    else render_csv_plot();

    /* Perform BMP export AFTER viewport is cleanly rendered */
    if (want_export) {
        export_plot_interactive();
        changed = 1;
    }

    /* 5. Render Right Sidebar Panel */
    ag_panel(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL, AG_BORDER);
    if (app_mode == MODE_FUNC) {
        if (render_sidebar_func(clicked, mx, my)) changed = 1;
    } else if (app_mode == MODE_PARAM) {
        if (render_sidebar_param(clicked, mx, my)) changed = 1;
    } else {
        if (render_sidebar_csv(clicked, mx, my)) changed = 1;
    }

    /* 6. Bottom Status Bar */
    char right_stat[40], x0s[12], x1s[12], y0s[12], y1s[12];
    if (app_mode == MODE_CSV && csv_data) {
        right_stat[0] = 0;
        vp_scat(right_stat, 40, "CSV ");
        vp_scat_int(right_stat, 40, csv_data->rows);
        vp_scat(right_stat, 40, "x");
        vp_scat_int(right_stat, 40, csv_data->cols);
    } else {
        vu_i64 hx = view_hx();
        fp_fmt_tick(x0s, 12, view_cx - hx);
        fp_fmt_tick(x1s, 12, view_cx + hx);
        fp_fmt_tick(y0s, 12, view_cy - view_hy);
        fp_fmt_tick(y1s, 12, view_cy + view_hy);
        right_stat[0] = 0;
        vp_scat(right_stat, 40, "X["); vp_scat(right_stat, 40, x0s);
        vp_scat(right_stat, 40, ".."); vp_scat(right_stat, 40, x1s);
        vp_scat(right_stat, 40, "] Y["); vp_scat(right_stat, 40, y0s);
        vp_scat(right_stat, 40, ".."); vp_scat(right_stat, 40, y1s);
        vp_scat(right_stat, 40, "]");
    }
    const char *left_stat = status_msg[0]
        ? status_msg
        : "WASD:Pan +/-:Zoom R:Reset G:Grid E/S:BMP 1-3:Mode Space:Anim Q:Quit";
    ag_statusbar(left_stat, right_stat);

    return changed;
}

static int handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) {
        want_quit = 1;
        return 1;
    }
    /* Mode switching */
    if (k == '1') { app_mode = MODE_FUNC; return 1; }
    if (k == '2') { app_mode = MODE_PARAM; anim_on = 1; return 1; }
    if (k == '3') { app_mode = MODE_CSV; return 1; }

    /* Viewport Zoom, Pan, Reset, Grid */
    if (k == '+' || k == '=') { zoom_in(); return 1; }
    if (k == '-' || k == '_') { zoom_out(); return 1; }
    if (k == 'r' || k == 'R') { reset_view(); set_status("View reset to X[-6..6] Y[-4..4]"); return 1; }
    if (k == 'w' || k == 'W' || k == 'i') { pan_view(0, 1); return 1; }
    if (k == 's' || k == 'k') { pan_view(0, -1); return 1; }
    if (k == 'a' || k == 'A' || k == 'j') { pan_view(-1, 0); return 1; }
    if (k == 'd' || k == 'D' || k == 'l') { pan_view(1, 0); return 1; }
    if (k == 'g' || k == 'G') { grid_mode = (grid_mode + 1) % 3; return 1; }
    if (k == ' ') { anim_on = !anim_on; return 1; }

    /* Export BMP (Shift+S, e/E, Ctrl+S) */
    if (k == 'S' || k == 'e' || k == 'E' || k == 19) {
        /* Render current frame cleanly first, then export */
        render_and_interact(0, 0, 0);
        export_plot_interactive();
        return 1;
    }

    /* Mode-specific convenience hotkeys */
    if (app_mode == MODE_FUNC) {
        if (k == 'f' || k == 'F') { show_deriv = !show_deriv; return 1; }
        if (k == 'n' || k == 'N') { show_integral = !show_integral; return 1; }
        if (k == '[') {
            if (func_preset == FPRE_FOURIER) fp_four_n = ag_clamp(fp_four_n - 1, 1, 11);
            else func_preset = (func_preset + 3) % 4;
            return 1;
        }
        if (k == ']') {
            if (func_preset == FPRE_FOURIER) fp_four_n = ag_clamp(fp_four_n + 1, 1, 11);
            else func_preset = (func_preset + 1) % 4;
            return 1;
        }
        if (k == '\t') { func_preset = (func_preset + 1) % 4; return 1; }
    } else if (app_mode == MODE_PARAM) {
        if (k == '\t') { param_fam = (param_fam + 1) % 3; return 1; }
        if (k == '[') { par_phase = (par_phase + 350) % 360; return 1; }
        if (k == ']') { par_phase = (par_phase + 10) % 360; return 1; }
    } else if (app_mode == MODE_CSV && csv_data && csv_data->cols > 0) {
        if (k == '\t') { csv_chart = (csv_chart + 1) % 3; return 1; }
        if (k == '[') { csv_col_y = (csv_col_y + csv_data->cols - 1) % csv_data->cols; return 1; }
        if (k == ']') { csv_col_y = (csv_col_y + 1) % csv_data->cols; return 1; }
    }

    return 0;
}

/* =========================================================================
 * 11. Buffer Allocation, CLI Modes (--help / --self-test) & Main Entry
 * ========================================================================= */

static int alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!csv_data) {
        csv_data = (CsvData *)vibe_alloc((unsigned)sizeof(CsvData));
        if (!csv_data) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_help(void) {
    vibe_print("VibePlot - Scientific Graphing Calculator & CSV Data Studio (VibeOS)\n");
    vibe_print("Usage: vibeplot [--help | --self-test | <file.csv>]\n");
    vibe_print("  (no args)    Launch interactive 640x360 graphing studio\n");
    vibe_print("  <file.csv>   Open CSV file directly in CSV Data Chart mode\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Verify Fourier synthesis & CSV stats offscreen, export BMP\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1 / 2 / 3    Switch mode: Functions / Parametric & Polar / CSV Chart\n");
    vibe_print("  + / -        Zoom In / Zoom Out\n");
    vibe_print("  w / a / s / d  Pan viewport Up / Left / Down / Right\n");
    vibe_print("  r            Reset viewport to X[-6..6], Y[-4..4]\n");
    vibe_print("  g            Cycle grid mode (Cartesian / Polar / Both)\n");
    vibe_print("  Space        Play / Pause live animation\n");
    vibe_print("  Click plot   Place crosshair inspector & read exact (x, y) / f(x)\n");
    vibe_print("  e / S / Ctrl+S  Export plot as 24-bit BMP (/home/user/vibeplot.bmp)\n");
    vibe_print("  q / Esc      Quit cleanly\n");
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("vibeplot: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify fixed-point trig & exp primitives */
    if (fp_sin_deg100(0) != 0 || fp_sin_deg100(9000) != FP_ONE ||
        fp_sin_deg100(27000) != -FP_ONE || fp_cos_deg100(0) != FP_ONE ||
        fp_cos_deg100(18000) != -FP_ONE) {
        vibe_print("vibeplot: FAIL (trig)\n");
        return 1;
    }
    vu_i64 e1 = fp_exp_neg(FP_ONE);
    if (fp_abs(e1 - 3679LL) > 10LL) {
        vibe_print("vibeplot: FAIL (exp)\n");
        return 1;
    }

    /* 2. Verify Fourier Square & Triangle synthesis convergence (N = 1..11) */
    vu_i64 sq_n1  = eval_fourier_sum(FP_HALF_PI, FWAVE_SQUARE, 1, 1);
    vu_i64 sq_n11 = eval_fourier_sum(FP_HALF_PI, FWAVE_SQUARE, 11, 1);
    if (fp_abs(sq_n1 - 25465LL) > 150LL ||
        fp_abs(sq_n11 - 20000LL) >= fp_abs(sq_n1 - 20000LL) ||
        fp_abs(sq_n11 - 20000LL) > 1500LL) {
        vibe_print("vibeplot: FAIL (fourier square)\n");
        return 1;
    }
    vu_i64 tri_n1  = eval_fourier_sum(FP_HALF_PI, FWAVE_TRIANGLE, 1, 1);
    vu_i64 tri_n11 = eval_fourier_sum(FP_HALF_PI, FWAVE_TRIANGLE, 11, 1);
    if (tri_n11 <= tri_n1 || fp_abs(tri_n11 - 20000LL) > 500LL) {
        vibe_print("vibeplot: FAIL (fourier triangle)\n");
        return 1;
    }

    /* 3. Verify Numerical Derivative f'(x) on Harmonic wave f1 = sin(1*x) + cos(1*x)
     * At x = 0: f'(0) = cos(0) - sin(0) = +1.0000 */
    func_preset = FPRE_HARMONIC;
    fp_harm_a = 1;
    fp_harm_b = 1;
    fp_phase_deg = 0;
    vu_i64 df0 = eval_func_deriv(0, 0);
    if (fp_abs(df0 - FP_ONE) > 500LL) {
        vibe_print("vibeplot: FAIL (deriv)\n");
        return 1;
    }

    /* 4. Verify CSV parsing & exact Min / Max / Mean / Sum statistics */
    static const char test_csv[] =
        "Tag,ValA,ValB\n"
        "R1,10.0,2.5\n"
        "R2,20.0,5.0\n"
        "R3,30.0,7.5\n"
        "R4,40.0,10.0\n";
    if (!parse_csv_text(test_csv, "unit.csv") || csv_data->rows != 4 || csv_data->cols != 2) {
        vibe_print("vibeplot: FAIL (csv parse)\n");
        return 1;
    }
    ColStats sa = compute_col_stats(0);
    ColStats sb = compute_col_stats(1);
    if (sa.count != 4 || sa.min_v != 100000LL || sa.max_v != 400000LL ||
        sa.sum_v != 1000000LL || sa.mean_v != 250000LL ||
        sb.count != 4 || sb.min_v != 25000LL || sb.max_v != 100000LL ||
        sb.sum_v != 250000LL || sb.mean_v != 62500LL) {
        vibe_print("vibeplot: FAIL (csv stats)\n");
        return 1;
    }

    /* Verify built-in Telemetry dataset & render all 3 chart styles offscreen */
    load_builtin_telemetry();
    if (csv_data->rows != 12 || csv_data->cols != 4) {
        vibe_print("vibeplot: FAIL (telemetry)\n");
        return 1;
    }
    app_mode = MODE_CSV;
    csv_chart = CHART_LINE;    render_and_interact(0, 0, 0);
    csv_chart = CHART_BAR;     render_and_interact(0, 0, 0);
    csv_chart = CHART_SCATTER; render_and_interact(0, 0, 0);

    /* Render all Parametric & Polar families offscreen */
    app_mode = MODE_PARAM;
    param_fam = PFAM_LISSAJOUS; render_and_interact(0, 0, 0);
    param_fam = PFAM_ROSE;      render_and_interact(0, 0, 0);
    param_fam = PFAM_SPIRO;     render_and_interact(0, 0, 0);

    /* Render Function Curves (Fourier Square N=7 + Integral + Derivative) offscreen */
    app_mode = MODE_FUNC;
    grid_mode = GRID_CART;
    func_preset = FPRE_FOURIER;
    fp_four_wave = FWAVE_SQUARE;
    fp_four_n = 7;
    fp_four_freq = 1;
    show_integral = 1;
    show_deriv = 1;
    render_and_interact(0, 0, 0);

    /* Export 24-bit BMP offscreen to /home/user/vibeplot-test.bmp */
    const char *test_path = "/home/user/vibeplot-test.bmp";
    long rc = save_plot_bmp(test_path);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibeplot: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    /* Verify valid 24-bit BMP header on disk */
    long got = vibe_read_file(test_path, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 14) != 40u ||
        ag_rd32(ag_io_scratch + 18) != (unsigned)BMP_W ||
        ag_rd32(ag_io_scratch + 22) != (unsigned)BMP_H ||
        ag_rd16(ag_io_scratch + 26) != 1u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibeplot: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibeplot: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    cli_csv_path[0] = 0;
    int start_in_csv = 0;

    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        if (argv[1][0] == '-') {
            vibe_print("vibeplot: unknown option: ");
            vibe_print(argv[1]);
            vibe_print("\n");
            print_help();
            return 1;
        }
        ag_scpy(cli_csv_path, argv[1], (int)sizeof(cli_csv_path));
        start_in_csv = 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibeplot: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibeplot: failed to open 640x360 canvas\n");
        return 1;
    }

    load_preferred_csv();
    if (start_in_csv) app_mode = MODE_CSV;
    else status_msg[0] = 0;

    unsigned long last_anim_ms = (unsigned long)vibe_clock_ms();
    int dirty = 1;

    while (!want_quit) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (want_quit) return 0;
        }

        /* 2. Step live animation */
        if (anim_on) {
            unsigned long now = (unsigned long)vibe_clock_ms();
            if (now - last_anim_ms >= 33ul) {
                last_anim_ms = now;
                if (app_mode == MODE_FUNC) {
                    fp_phase_deg = (fp_phase_deg + 4) % 360;
                    dirty = 1;
                } else if (app_mode == MODE_PARAM) {
                    par_tracer_t = (par_tracer_t + 450) % 36000;
                    if (param_fam == PFAM_LISSAJOUS || param_fam == PFAM_SPIRO)
                        par_phase = (par_phase + 2) % 360;
                    else if (param_fam == PFAM_ROSE)
                        par_rose_rot = (par_rose_rot + 2) % 360;
                    dirty = 1;
                }
            }
        }

        /* 3. Poll discrete canvas click */
        long clk = vibe_click();
        if (clk < 0) return 0;
        int clicked = (clk > 0);
        int mx = 0, my = 0;
        if (clicked) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 4. Render & present */
        if (dirty) {
            int state_changed = render_and_interact(clicked, mx, my);
            if (want_quit) return 0;
            if (state_changed) {
                render_and_interact(0, 0, 0);
            }
            if (ag_present() < 0) return 0;
            dirty = 0;
            if (!anim_on) last_anim_ms = (unsigned long)vibe_clock_ms();
        }

        vibe_sleep(16);
    }

    return 0;
}
