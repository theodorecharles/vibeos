/* VibeStats - Interactive Probability, Monte Carlo, Distribution & Finance Studio (640x360)
 *   Lab 1: Monte Carlo Pi Estimator (Unit square + quarter-circle dartboard, convergence curve)
 *   Lab 2: Galton Board (Quincunx) & Bell Curve (12 peg rows, falling balls, Normal/Binomial/Poisson)
 *   Lab 3: Compound Growth & Scenario Visualizer (Principal/Rate/Years/Monthly stacked curve)
 *
 * Native x86-64 ELF64 freestanding C99 application for VibeOS.
 * Pure integer math; zero host libc; uses user/art_gfx.h and user/vibe_util.h. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Layout Geometry (640 x 360) --- */
#define VIEW_X 6
#define VIEW_Y 29
#define VIEW_W 432
#define VIEW_H 308

#define PANEL_X 444
#define PANEL_Y 28
#define PANEL_W 190
#define PANEL_H 310

/* --- Lab 1: Monte Carlo Pi Constants --- */
#define MC_BOARD_X   14
#define MC_BOARD_Y   50
#define MC_BOARD_SZ  204
#define MC_PLOT_X    228
#define MC_PLOT_Y    50
#define MC_PLOT_W    202
#define MC_PLOT_H    204
#define MC_SPARK_MAX 48
#define MC_HIST_MAX  192
#define MC_MAX_DARTS 50000000ULL
#define PI_TRUE_E5   314159

/* --- Lab 2: Galton Board Constants --- */
#define GALTON_ROWS      12
#define GALTON_BINS      13
#define GALTON_CX        (VIEW_X + VIEW_W / 2)
#define GALTON_PEG_DX    28
#define GALTON_PEG_HALF  14
#define GALTON_PEG_Y0    52
#define GALTON_PEG_DY    11
#define GALTON_HIST_TOP  186
#define GALTON_HIST_BOT  314
#define GALTON_HIST_H    (GALTON_HIST_BOT - GALTON_HIST_TOP)
#define GALTON_MAX_BALLS 48
#define GALTON_MAX_TOTAL 50000000ULL

/* --- Lab 3: Compound Finance Constants --- */
#define FIN_MAX_YEARS   40
#define FIN_MAX_MONTHS  (FIN_MAX_YEARS * 12)
#define FIN_CHART_X     62
#define FIN_CHART_Y     50
#define FIN_CHART_W     364
#define FIN_CHART_H     184

/* --- Studio Accent Palette Extensions --- */
#define COL_CYAN       0x38bdf8u
#define COL_CYAN_HI    0x67e8f9u
#define COL_CYAN_DIM   0x0284c7u
#define COL_ROSE       0xf43f5eu
#define COL_ROSE_HI    0xfb7185u
#define COL_ROSE_DIM   0xbe123cu
#define COL_GOLD       0xfbbf24u
#define COL_GOLD_HI    0xfef08au
#define COL_VIOLET     0xa855f7u
#define COL_VIOLET_HI  0xc084fcu
#define COL_EMERALD    0x22c55eu
#define COL_EMERALD_HI 0x86efacu
#define COL_BLUE       0x2563ebu
#define COL_BLUE_HI    0x60a5fau

typedef struct {
    vu_u64 s[4];
} Rng;

typedef struct {
    int active;
    int row;      /* -1 = funnel entry, 0..11 = peg row, 12 = bin drop */
    int col;      /* number of right bounces so far (0..row) */
    int dir;      /* -1 left, +1 right */
    int phase;    /* 0..15 sub-step interpolation */
} GaltonBall;

typedef struct {
    const char *label;
    int principal_k;  /* $1K..$100K */
    int rate_half;    /* 0.5% units (16 = 8.0%) */
    int years;        /* 1..40 */
    int monthly_50;   /* $50 units (10 = $500) */
} FinPreset;

typedef struct {
    unsigned char mc_map[MC_BOARD_SZ * MC_BOARD_SZ];
    short mc_spark_x[MC_SPARK_MAX];
    short mc_spark_y[MC_SPARK_MAX];
    unsigned char mc_spark_in[MC_SPARK_MAX];
    int mc_hist_pi[MC_HIST_MAX];
    vu_u64 mc_hist_n[MC_HIST_MAX];
    GaltonBall balls[GALTON_MAX_BALLS];
    unsigned char peg_glow[GALTON_ROWS][GALTON_ROWS];
    vu_i64 mon_total[FIN_MAX_MONTHS + 1];
    vu_i64 mon_contrib[FIN_MAX_MONTHS + 1];
    vu_i64 mon_low[FIN_MAX_MONTHS + 1];
    vu_i64 mon_high[FIN_MAX_MONTHS + 1];
} StatsMem;

static StatsMem *sm = (StatsMem *)0;
static Rng g_rng;

/* Global app state */
static int cur_tab = 0;   /* 0=Monte Carlo Pi, 1=Galton Board, 2=Compound Finance */
static int sim_speed = 5; /* Shared Speed slider 1..10 */

/* Lab 1 state: Monte Carlo Pi */
static int mc_play = 1;
static int mc_zoom = 0; /* 0 = wide [2.60..3.70], 1 = zoom [3.00..3.28] */
static vu_u64 mc_total = 0;
static vu_u64 mc_hits = 0;
static int mc_spark_head = 0;
static int mc_spark_count = 0;
static int mc_hist_len = 0;
static vu_u64 mc_hist_stride = 1;
static vu_u64 mc_hist_next = 1;
static int mc_ping_x = -1, mc_ping_y = -1, mc_ping_ttl = 0;

/* Lab 2 state: Galton Board & Distribution Explorer */
static int galton_play = 1;
static int galton_p = 50;    /* Right-bounce probability % (15..85, default 50) */
static int galton_dist = 0;  /* 0=GAUSSIAN, 1=BINOMIAL, 2=POISSON */
static vu_u64 galton_bins[GALTON_BINS];
static vu_u64 galton_total = 0;
static int galton_spawn_acc = 0;

static const int pascal_row12[GALTON_BINS] = {
    1, 12, 66, 220, 495, 792, 924, 792, 495, 220, 66, 12, 1
};

static const char *const dist_names[3] = {
    "GAUSSIAN", "BINOMIAL", "POISSON"
};

/* Lab 3 state: Compound Growth & Scenario Visualizer */
static int fin_principal_k = 10; /* $10,000 */
static int fin_rate_half = 16;   /* 8.0% */
static int fin_years = 25;       /* 25 years */
static int fin_monthly_50 = 10;  /* $500/mo */
static int fin_compare = 1;      /* Show -2% / +2% scenario curves */
static int fin_play = 0;         /* Animated year-by-year sweep */
static int fin_cursor_mon = 300; /* Active inspection month (0..fin_years*12) */
static int fin_sweep_acc = 0;
static int fin_dirty_calc = 1;

static const FinPreset fin_presets[3] = {
    { "SAFE",  10,  9, 20,  6 }, /* $10K,  4.5%, 20Y, $300/mo */
    { "INDEX", 10, 16, 25, 10 }, /* $10K,  8.0%, 25Y, $500/mo */
    { "GROW",  25, 22, 30, 20 }  /* $25K, 11.0%, 30Y, $1000/mo */
};

/* Toast notification */
static char toast_msg[64];
static unsigned toast_until = 0;

/* =========================================================================
 * PURE INTEGER PRNG, MATH & STRING FORMATTING
 * ========================================================================= */

static vu_u64 splitmix64_step(vu_u64 *x) {
    vu_u64 z = (*x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static void rng_seed(Rng *r, vu_u64 seed) {
    vu_u64 x = seed;
    r->s[0] = splitmix64_step(&x);
    r->s[1] = splitmix64_step(&x);
    r->s[2] = splitmix64_step(&x);
    r->s[3] = splitmix64_step(&x);
}

static vu_u64 rng_rotl(vu_u64 x, int k) {
    return (x << k) | (x >> (64 - k));
}

/* xoshiro256** - passes BigCrush with zero 2D lattice artifacts */
static vu_u64 rng_next(Rng *r) {
    vu_u64 result = rng_rotl(r->s[1] * 5ULL, 7) * 9ULL;
    vu_u64 t = r->s[1] << 17;
    r->s[2] ^= r->s[0];
    r->s[3] ^= r->s[1];
    r->s[1] ^= r->s[2];
    r->s[0] ^= r->s[3];
    r->s[2] ^= t;
    r->s[3] = rng_rotl(r->s[3], 45);
    return result;
}

/* Exact 64-bit integer square root via bitwise restoring algorithm */
static vu_u64 isqrt64(vu_u64 n) {
    vu_u64 res = 0ULL;
    vu_u64 bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0ULL) {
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

/* Pure integer exp(-u) where u = u_e6 / 10^6, returning result scaled to 10^6.
 * Uses range reduction u = m * ln(2) + r (0 <= r < ln(2)) and 8-term Taylor series. */
static vu_i64 exp_neg_e6(vu_i64 u_e6) {
    if (u_e6 <= 0) return 1000000LL;
    if (u_e6 >= 14500000LL) return 0LL;
    vu_i64 m = u_e6 / 693147LL;
    vu_i64 r = u_e6 - m * 693147LL;
    vu_i64 term = 1000000LL;
    vu_i64 sum = 1000000LL;
    for (int k = 1; k <= 8; ++k) {
        term = (term * r + (vu_i64)k * 500000LL) / ((vu_i64)k * 1000000LL);
        if (k & 1) sum -= term;
        else sum += term;
    }
    if (sum < 0) sum = 0;
    if (m >= 24) return 0LL;
    if (m > 0) sum = (sum + (1LL << (m - 1))) >> m;
    return sum;
}

static void str_append_char(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n + 1 < cap) {
        dst[n] = c;
        dst[n + 1] = 0;
    }
}

static void str_append(char *dst, int cap, const char *src) {
    if (!src) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n + 1 < cap) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void str_append_u64(char *dst, int cap, vu_u64 v) {
    char tmp[24];
    int k = 0;
    do {
        tmp[k++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    } while (v && k < 24);
    while (k > 0) str_append_char(dst, cap, tmp[--k]);
}

static void str_append_i64(char *dst, int cap, vu_i64 v) {
    if (v < 0) {
        str_append_char(dst, cap, '-');
        str_append_u64(dst, cap, (vu_u64)(-(v + 1LL)) + 1ULL);
    } else {
        str_append_u64(dst, cap, (vu_u64)v);
    }
}

/* Append fixed-point decimal: val / 10^decimals */
static void str_append_fixed(char *dst, int cap, vu_i64 val, int decimals, int show_plus) {
    vu_u64 u;
    if (val < 0) {
        str_append_char(dst, cap, '-');
        u = (vu_u64)(-(val + 1LL)) + 1ULL;
    } else {
        if (show_plus) str_append_char(dst, cap, '+');
        u = (vu_u64)val;
    }
    vu_u64 scale = 1ULL;
    for (int i = 0; i < decimals; ++i) scale *= 10ULL;
    vu_u64 whole = u / scale;
    vu_u64 frac = u % scale;
    str_append_u64(dst, cap, whole);
    if (decimals > 0) {
        str_append_char(dst, cap, '.');
        char fbuf[12];
        for (int i = decimals - 1; i >= 0; --i) {
            fbuf[i] = (char)('0' + (frac % 10ULL));
            frac /= 10ULL;
        }
        for (int i = 0; i < decimals; ++i) str_append_char(dst, cap, fbuf[i]);
    }
}

/* Format integer with commas: e.g. 548915 -> "548,915" */
static void str_append_commas(char *dst, int cap, vu_u64 v) {
    char raw[24];
    int len = 0;
    do {
        raw[len++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    } while (v && len < 24);
    for (int i = len - 1; i >= 0; --i) {
        str_append_char(dst, cap, raw[i]);
        if (i > 0 && (i % 3) == 0) str_append_char(dst, cap, ',');
    }
}

/* Format exact money string: "$548,915" */
static void str_append_money(char *dst, int cap, vu_i64 dollars) {
    if (dollars < 0) {
        str_append_char(dst, cap, '-');
        dollars = -dollars;
    }
    str_append_char(dst, cap, '$');
    str_append_commas(dst, cap, (vu_u64)dollars);
}

/* Format compact money string for axis ticks: "$0", "$50K", "$1.2M" */
static void str_append_money_short(char *dst, int cap, vu_i64 dollars) {
    if (dollars < 0) {
        str_append_char(dst, cap, '-');
        dollars = -dollars;
    }
    str_append_char(dst, cap, '$');
    if (dollars >= 1000000000LL) {
        vu_i64 t = (dollars + 50000000LL) / 100000000LL;
        str_append_fixed(dst, cap, t, 1, 0);
        str_append_char(dst, cap, 'B');
    } else if (dollars >= 10000000LL) {
        str_append_i64(dst, cap, (dollars + 500000LL) / 1000000LL);
        str_append_char(dst, cap, 'M');
    } else if (dollars >= 1000000LL) {
        vu_i64 t = (dollars + 50000LL) / 100000LL;
        if ((t % 10LL) == 0) str_append_i64(dst, cap, t / 10LL);
        else str_append_fixed(dst, cap, t, 1, 0);
        str_append_char(dst, cap, 'M');
    } else if (dollars >= 10000LL) {
        str_append_i64(dst, cap, (dollars + 500LL) / 1000LL);
        str_append_char(dst, cap, 'K');
    } else if (dollars >= 1000LL) {
        vu_i64 t = (dollars + 50LL) / 100LL;
        if ((t % 10LL) == 0) str_append_i64(dst, cap, t / 10LL);
        else str_append_fixed(dst, cap, t, 1, 0);
        str_append_char(dst, cap, 'K');
    } else {
        str_append_i64(dst, cap, dollars);
    }
}

/* Format compact count: "850", "12.5K", "1.2M" */
static void str_append_count_short(char *dst, int cap, vu_u64 n) {
    if (n >= 1000000ULL) {
        vu_i64 t = (vu_i64)((n + 50000ULL) / 100000ULL);
        str_append_fixed(dst, cap, t, 1, 0);
        str_append_char(dst, cap, 'M');
    } else if (n >= 10000ULL) {
        str_append_u64(dst, cap, (n + 500ULL) / 1000ULL);
        str_append_char(dst, cap, 'K');
    } else if (n >= 1000ULL) {
        vu_i64 t = (vu_i64)((n + 50ULL) / 100ULL);
        if ((t % 10LL) == 0) str_append_i64(dst, cap, t / 10LL);
        else str_append_fixed(dst, cap, t, 1, 0);
        str_append_char(dst, cap, 'K');
    } else {
        str_append_u64(dst, cap, n);
    }
}

/* =========================================================================
 * GRAPHICS & STUDIO WIDGET HELPERS
 * ========================================================================= */

static void draw_dashed_hline(int x0, int x1, int y, unsigned rgb, int dash, int gap) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    int period = dash + gap;
    if (period <= 0) period = 1;
    for (int x = x0; x <= x1; ++x) {
        if (((x - x0) % period) < dash) ag_px(x, y, rgb);
    }
}

static void draw_dashed_vline(int x, int y0, int y1, unsigned rgb, int dash, int gap) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    int period = dash + gap;
    if (period <= 0) period = 1;
    for (int y = y0; y <= y1; ++y) {
        if (((y - y0) % period) < dash) ag_px(x, y, rgb);
    }
}

static void draw_diamond(int cx, int cy, int r, unsigned rgb) {
    for (int dy = -r; dy <= r; ++dy) {
        int span = r - ag_abs(dy);
        for (int dx = -span; dx <= span; ++dx) {
            ag_px(cx + dx, cy + dy, rgb);
        }
    }
}

static void draw_kv_row(int x, int y, int w, const char *key, const char *val, unsigned val_col) {
    ag_text_clip(x, y, w - 40, key, AG_MUTED);
    int vw = ag_slen(val) * 6;
    int vx = x + w - vw;
    if (vx < x + 48) vx = x + 48;
    ag_text_clip(vx, y, x + w - vx, val, val_col);
}

/* Custom formatted studio slider with themed accent and formatted value readout */
static int vs_slider_fmt(int x, int y, int w, int h, const char *label,
                         int *val, int vmin, int vmax, const char *val_str,
                         unsigned accent, int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (x + 2), 0, ag_max(w - 4, 1));
        int span = ag_max(w - 4, 1);
        int nv = vmin + (rel * (vmax - vmin) + span / 2) / span;
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int pct = (vmax > vmin) ? ((v - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (pct > 0) ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, accent, 125));
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, accent);
    int vw = ag_slen(val_str) * 6;
    if (label) ag_text_clip(x + 5, y + (h - 7) / 2, ag_max(w - vw - 12, 12), label, AG_TEXT);
    ag_text(x + w - vw - 4, y + (h - 7) / 2, val_str, 0xffffffu);
    return changed;
}

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    toast_until = (now >= 0) ? ((unsigned)now + duration_ms) : duration_ms;
}

/* =========================================================================
 * LAB 1: MONTE CARLO PI ESTIMATOR
 * ========================================================================= */

static void mc_reset(void) {
    mc_total = 0;
    mc_hits = 0;
    mc_spark_head = 0;
    mc_spark_count = 0;
    mc_hist_len = 0;
    mc_hist_stride = 1;
    mc_hist_next = 1;
    mc_ping_x = -1;
    mc_ping_y = -1;
    mc_ping_ttl = 0;
    if (sm) {
        vu_memset(sm->mc_map, 0, sizeof(sm->mc_map));
    }
}

static int mc_estimate_pi_e5(void) {
    if (mc_total == 0) return 0;
    return (int)((mc_hits * 400000ULL + mc_total / 2ULL) / mc_total);
}

static void mc_record_history(void) {
    if (!sm || mc_total == 0) return;
    int pi_e5 = mc_estimate_pi_e5();
    if (mc_hist_len >= MC_HIST_MAX) {
        /* Decimate by 2x in-place so full convergence history stays visible */
        int dst = 0;
        for (int i = 0; i < MC_HIST_MAX; i += 2) {
            sm->mc_hist_pi[dst] = sm->mc_hist_pi[i];
            sm->mc_hist_n[dst] = sm->mc_hist_n[i];
            ++dst;
        }
        mc_hist_len = dst;
        mc_hist_stride *= 2ULL;
    }
    sm->mc_hist_pi[mc_hist_len] = pi_e5;
    sm->mc_hist_n[mc_hist_len] = mc_total;
    ++mc_hist_len;
    mc_hist_next = mc_total + mc_hist_stride;
}

static void mc_plot_dart(int px, int py, int inside) {
    if (!sm) return;
    px = ag_clamp(px, 0, MC_BOARD_SZ - 1);
    py = ag_clamp(py, 0, MC_BOARD_SZ - 1);
    int idx = py * MC_BOARD_SZ + px;
    unsigned char cell = sm->mc_map[idx];
    if (inside) {
        int cnt = (cell & 0x80u) ? 1 : ((int)(cell & 0x7fu) + 1);
        if (cnt > 63) cnt = 63;
        sm->mc_map[idx] = (unsigned char)cnt;
    } else {
        int cnt = (cell & 0x80u) ? ((int)(cell & 0x7fu) + 1) : 1;
        if (cnt > 63) cnt = 63;
        sm->mc_map[idx] = (unsigned char)(0x80u | (unsigned)cnt);
    }
    sm->mc_spark_x[mc_spark_head] = (short)px;
    sm->mc_spark_y[mc_spark_head] = (short)py;
    sm->mc_spark_in[mc_spark_head] = (unsigned char)(inside ? 1u : 0u);
    mc_spark_head = (mc_spark_head + 1) % MC_SPARK_MAX;
    if (mc_spark_count < MC_SPARK_MAX) ++mc_spark_count;
}

static void mc_throw_darts(int count) {
    if (!sm || count <= 0) return;
    const vu_u64 r2_limit = 131072ULL * 131072ULL; /* (2 * 65536)^2 */
    for (int i = 0; i < count; ++i) {
        if (mc_total >= MC_MAX_DARTS) break;
        vu_u64 rv = rng_next(&g_rng);
        vu_u64 ux = (rv >> 16) & 0xffffULL;
        vu_u64 uy = (rv >> 40) & 0xffffULL;
        /* Cell-center coordinates (2*u + 1) avoid endpoint discretization bias */
        vu_u64 dx = (ux << 1) + 1ULL;
        vu_u64 dy = (uy << 1) + 1ULL;
        int inside = (dx * dx + dy * dy <= r2_limit) ? 1 : 0;
        ++mc_total;
        if (inside) ++mc_hits;

        int px = (int)((ux * (vu_u64)MC_BOARD_SZ) >> 16);
        int py = MC_BOARD_SZ - 1 - (int)((uy * (vu_u64)MC_BOARD_SZ) >> 16);
        mc_plot_dart(px, py, inside);

        if (mc_total >= mc_hist_next) {
            mc_record_history();
        }
    }
}

static void mc_handle_viewport_click(int mx, int my) {
    if (ag_hit(mx, my, MC_BOARD_X, MC_BOARD_Y, MC_BOARD_SZ, MC_BOARD_SZ)) {
        int px = mx - MC_BOARD_X;
        int py = my - MC_BOARD_Y;
        int ux = px;
        int uy = MC_BOARD_SZ - 1 - py;
        vu_u64 dx = (vu_u64)(2 * ux + 1);
        vu_u64 dy = (vu_u64)(2 * uy + 1);
        vu_u64 r = (vu_u64)(2 * MC_BOARD_SZ);
        int inside = (dx * dx + dy * dy <= r * r) ? 1 : 0;
        if (mc_total < MC_MAX_DARTS) {
            ++mc_total;
            if (inside) ++mc_hits;
            mc_plot_dart(px, py, inside);
            mc_record_history();
        }
        mc_ping_x = px;
        mc_ping_y = py;
        mc_ping_ttl = 18;
    } else if (ag_hit(mx, my, MC_PLOT_X, MC_PLOT_Y, MC_PLOT_W, MC_PLOT_H)) {
        mc_zoom = !mc_zoom;
    }
}

static int mc_pi_to_plot_y(int pi_e5, int y_min_e5, int y_max_e5, int top_y, int bot_y) {
    int clamped = ag_clamp(pi_e5, y_min_e5, y_max_e5);
    int span = y_max_e5 - y_min_e5;
    if (span <= 0) return (top_y + bot_y) / 2;
    return bot_y - (int)(((vu_i64)(clamped - y_min_e5) * (bot_y - top_y)) / span);
}

static void render_lab1_viewport(void) {
    /* Header inside viewport */
    ag_text(VIEW_X + 8, VIEW_Y + 6, "MONTE CARLO PI ESTIMATOR", AG_TEXT);
    ag_text(VIEW_X + 190, VIEW_Y + 6, "PI ~ 4 * (IN / TOTAL)", COL_CYAN);

    /* --- Left Box: Unit Square + Inscribed Quarter Circle --- */
    ag_frame(MC_BOARD_X - 1, MC_BOARD_Y - 1, MC_BOARD_SZ + 2, MC_BOARD_SZ + 2, AG_BORDER2);
    const vu_u64 r2_pix = (vu_u64)(2 * MC_BOARD_SZ) * (vu_u64)(2 * MC_BOARD_SZ);
    for (int py = 0; py < MC_BOARD_SZ; ++py) {
        int uy = MC_BOARD_SZ - 1 - py;
        vu_u64 dy = (vu_u64)(2 * uy + 1);
        vu_u64 dy2 = dy * dy;
        unsigned *fb_row = ag_fb + (MC_BOARD_Y + py) * AG_W + MC_BOARD_X;
        const unsigned char *map_row = sm->mc_map + py * MC_BOARD_SZ;
        int grid_y = (py == MC_BOARD_SZ / 4 || py == MC_BOARD_SZ / 2 || py == (MC_BOARD_SZ * 3) / 4);
        for (int px = 0; px < MC_BOARD_SZ; ++px) {
            unsigned char cell = map_row[px];
            if (cell != 0) {
                int cnt = (int)(cell & 0x7fu);
                if (cell & 0x80u) {
                    /* Outside miss -> Rose */
                    if (cnt >= 4) fb_row[px] = COL_ROSE_HI;
                    else if (cnt >= 2) fb_row[px] = COL_ROSE;
                    else fb_row[px] = COL_ROSE_DIM;
                } else {
                    /* Inside hit -> Cyan */
                    if (cnt >= 4) fb_row[px] = COL_CYAN_HI;
                    else if (cnt >= 2) fb_row[px] = COL_CYAN;
                    else fb_row[px] = COL_CYAN_DIM;
                }
            } else {
                vu_u64 dx = (vu_u64)(2 * px + 1);
                int in_q = (dx * dx + dy2 <= r2_pix);
                unsigned bg = in_q ? 0x0b1724u : 0x160d18u;
                if (grid_y || px == MC_BOARD_SZ / 4 || px == MC_BOARD_SZ / 2 || px == (MC_BOARD_SZ * 3) / 4) {
                    bg = ag_blend(bg, AG_BORDER, 90);
                }
                fb_row[px] = bg;
            }
        }
    }

    /* Crisp quarter-circle arc anchored at bottom-left (0,0) */
    int prev_ax = -1, prev_ay = -1;
    const vu_u64 arc_r2 = (vu_u64)(MC_BOARD_SZ - 1) * (vu_u64)(MC_BOARD_SZ - 1);
    for (int px = 0; px < MC_BOARD_SZ; ++px) {
        vu_u64 px2 = (vu_u64)px * (vu_u64)px;
        int uy = (px2 <= arc_r2) ? (int)isqrt64(arc_r2 - px2) : 0;
        int ax = MC_BOARD_X + px;
        int ay = MC_BOARD_Y + (MC_BOARD_SZ - 1 - uy);
        if (prev_ax >= 0) ag_line(prev_ax, prev_ay, ax, ay, 0xa5f3fcu);
        else ag_px(ax, ay, 0xa5f3fcu);
        prev_ax = ax;
        prev_ay = ay;
    }

    /* Sparkle highlights on most recent darts */
    int sparks = mc_spark_count;
    for (int i = 0; i < sparks; ++i) {
        int idx = (mc_spark_head - 1 - i + MC_SPARK_MAX) % MC_SPARK_MAX;
        int sx = MC_BOARD_X + sm->mc_spark_x[idx];
        int sy = MC_BOARD_Y + sm->mc_spark_y[idx];
        int is_in = sm->mc_spark_in[idx] != 0;
        unsigned col = is_in ? 0xe0f2feu : 0xffe4e6u;
        int alpha = 220 - i * 4;
        if (alpha < 40) alpha = 40;
        ag_px_a(sx, sy, col, alpha);
        if (i < 16) {
            ag_px_a(sx - 1, sy, col, alpha / 2);
            ag_px_a(sx + 1, sy, col, alpha / 2);
            ag_px_a(sx, sy - 1, col, alpha / 2);
            ag_px_a(sx, sy + 1, col, alpha / 2);
        }
    }

    /* Manual click crosshair ping */
    if (mc_ping_ttl > 0 && mc_ping_x >= 0) {
        int cx = MC_BOARD_X + mc_ping_x;
        int cy = MC_BOARD_Y + mc_ping_y;
        int r = 3 + (18 - mc_ping_ttl) / 3;
        ag_circle(cx, cy, r, COL_GOLD_HI);
    }

    /* Corner coordinate micro-labels */
    ag_text(MC_BOARD_X + 3, MC_BOARD_Y + 3, "0,1", AG_MUTED);
    ag_text(MC_BOARD_X + 3, MC_BOARD_Y + MC_BOARD_SZ - 10, "0,0", AG_MUTED);
    ag_text(MC_BOARD_X + MC_BOARD_SZ - 20, MC_BOARD_Y + MC_BOARD_SZ - 10, "1,0", AG_MUTED);

    /* --- Right Box: Live Pi Convergence Curve --- */
    ag_panel(MC_PLOT_X, MC_PLOT_Y, MC_PLOT_W, MC_PLOT_H, AG_WELL, AG_BORDER2);
    ag_text(MC_PLOT_X + 6, MC_PLOT_Y + 5, "CONVERGENCE", AG_TEXT);
    ag_text(MC_PLOT_X + MC_PLOT_W - 44, MC_PLOT_Y + 5, mc_zoom ? "ZOOM" : "WIDE", COL_GOLD);

    int py_top = MC_PLOT_Y + 18;
    int py_bot = MC_PLOT_Y + MC_PLOT_H - 18;
    int px_l = MC_PLOT_X + 32;
    int px_r = MC_PLOT_X + MC_PLOT_W - 6;

    int y_min_e5 = mc_zoom ? 300000 : 260000;
    int y_max_e5 = mc_zoom ? 328000 : 370000;
    int band_e5 = mc_zoom ? 1500 : 5000; /* +-0.015 or +-0.05 confidence band */

    /* Shaded target band around pi */
    int y_band_hi = mc_pi_to_plot_y(PI_TRUE_E5 + band_e5, y_min_e5, y_max_e5, py_top, py_bot);
    int y_band_lo = mc_pi_to_plot_y(PI_TRUE_E5 - band_e5, y_min_e5, y_max_e5, py_top, py_bot);
    ag_rect_a(px_l, y_band_hi, px_r - px_l + 1, ag_max(y_band_lo - y_band_hi, 1), COL_GOLD, 24);

    /* Horizontal Y-axis grid ticks */
    const int wide_ticks[4] = { 270000, 300000, 330000, 360000 };
    const int zoom_ticks[4] = { 302000, 310000, 318000, 326000 };
    const int *ticks = mc_zoom ? zoom_ticks : wide_ticks;
    for (int t = 0; t < 4; ++t) {
        int ty = mc_pi_to_plot_y(ticks[t], y_min_e5, y_max_e5, py_top, py_bot);
        ag_rect(px_l, ty, px_r - px_l + 1, 1, 0x172033u);
        char lbl[12];
        lbl[0] = 0;
        str_append_fixed(lbl, (int)sizeof(lbl), (vu_i64)(ticks[t] / 1000), 2, 0);
        ag_text(MC_PLOT_X + 4, ty - 3, lbl, AG_MUTED);
    }

    /* Axes border */
    ag_rect(px_l, py_top, 1, py_bot - py_top + 1, AG_BORDER);
    ag_rect(px_l, py_bot, px_r - px_l + 1, 1, AG_BORDER);

    /* True Pi reference line */
    int y_true = mc_pi_to_plot_y(PI_TRUE_E5, y_min_e5, y_max_e5, py_top, py_bot);
    draw_dashed_hline(px_l + 1, px_r, y_true, COL_GOLD, 4, 3);
    ag_text(px_r - 36, y_true - 9, "3.1416", COL_GOLD);

    /* Convergence trace polyline */
    if (mc_hist_len >= 2) {
        int prev_x = -1, prev_y = -1;
        for (int i = 0; i < mc_hist_len; ++i) {
            int cx = px_l + 1 + (i * (px_r - px_l - 2)) / (mc_hist_len - 1);
            int cy = mc_pi_to_plot_y(sm->mc_hist_pi[i], y_min_e5, y_max_e5, py_top, py_bot);
            if (prev_x >= 0) {
                ag_line(prev_x, prev_y, cx, cy, COL_CYAN);
                if (cy + 1 <= py_bot) ag_px_a(cx, cy + 1, COL_CYAN, 110);
            }
            prev_x = cx;
            prev_y = cy;
        }
        if (prev_x >= 0) ag_fill_circle(prev_x, prev_y, 2, 0xffffffu);
    } else if (mc_hist_len == 1) {
        int cy = mc_pi_to_plot_y(sm->mc_hist_pi[0], y_min_e5, y_max_e5, py_top, py_bot);
        ag_fill_circle(px_l + 4, cy, 2, 0xffffffu);
    } else {
        ag_text(px_l + 18, (py_top + py_bot) / 2 - 3, "PRESS SPACE / +1K", AG_MUTED);
    }

    /* X-axis sample count labels */
    ag_text(px_l, py_bot + 5, "N=1", AG_MUTED);
    if (mc_total > 0) {
        char nb[16];
        nb[0] = 0;
        str_append(nb, (int)sizeof(nb), "N=");
        str_append_count_short(nb, (int)sizeof(nb), mc_total);
        int nw = ag_slen(nb) * 6;
        ag_text(px_r - nw + 1, py_bot + 5, nb, COL_CYAN_HI);
    }

    /* --- Bottom KPI Summary Strip (y = 262..330) --- */
    int pi_e5 = mc_estimate_pi_e5();
    int err_e5 = pi_e5 - PI_TRUE_E5;
    int abs_err = ag_abs(err_e5);

    /* Card 1: Estimated Pi */
    ag_panel(14, 262, 134, 68, AG_PANEL, AG_BORDER);
    ag_text(21, 268, "ESTIMATED PI", AG_MUTED);
    char pi_str[16];
    pi_str[0] = 0;
    if (mc_total > 0) str_append_fixed(pi_str, (int)sizeof(pi_str), pi_e5, 5, 0);
    else ag_scpy(pi_str, "0.00000", (int)sizeof(pi_str));
    ag_text_s(21, 283, pi_str, COL_CYAN_HI, 2);
    ag_text(21, 306, "TRUE: 3.14159", COL_GOLD);
    ag_text(21, 318, "CLICK SQ: THROW", AG_MUTED);

    /* Card 2: Error & Theoretical SE */
    ag_panel(154, 262, 134, 68, AG_PANEL, AG_BORDER);
    ag_text(161, 268, "CONVERGENCE ERR", AG_MUTED);
    char err_str[20];
    err_str[0] = 0;
    if (mc_total > 0) str_append_fixed(err_str, (int)sizeof(err_str), err_e5, 5, 1);
    else ag_scpy(err_str, "---", (int)sizeof(err_str));
    unsigned err_col = (mc_total == 0) ? AG_MUTED :
                       (abs_err <= 1500) ? COL_EMERALD_HI :
                       (abs_err <= 5000) ? COL_GOLD : COL_ROSE_HI;
    ag_text(161, 282, err_str, err_col);

    char se_str[24];
    se_str[0] = 0;
    str_append(se_str, (int)sizeof(se_str), "SE ~ ");
    if (mc_total > 0) {
        vu_u64 root_n_e3 = isqrt64(mc_total * 1000000ULL);
        int se_e5 = (root_n_e3 > 0) ? (int)(164219000ULL / root_n_e3) : 164219;
        str_append_fixed(se_str, (int)sizeof(se_str), se_e5, 5, 0);
    } else {
        str_append(se_str, (int)sizeof(se_str), "---");
    }
    ag_text(161, 297, se_str, AG_TEXT);

    char pct_err[24];
    pct_err[0] = 0;
    str_append(pct_err, (int)sizeof(pct_err), "REL: ");
    if (mc_total > 0) {
        int rel_e2 = (int)(((vu_u64)abs_err * 10000ULL + (vu_u64)PI_TRUE_E5 / 2ULL) / (vu_u64)PI_TRUE_E5);
        str_append_fixed(pct_err, (int)sizeof(pct_err), rel_e2, 2, 0);
        str_append_char(pct_err, (int)sizeof(pct_err), '%');
    } else {
        str_append(pct_err, (int)sizeof(pct_err), "---");
    }
    ag_text(161, 312, pct_err, AG_MUTED);

    /* Card 3: Hit/Miss Ratio Bar */
    ag_panel(294, 262, 136, 68, AG_PANEL, AG_BORDER);
    ag_text(301, 268, "DART RATIO (PI/4)", AG_MUTED);
    int hit_e2 = (mc_total > 0) ? (int)((mc_hits * 10000ULL + mc_total / 2ULL) / mc_total) : 0;
    char hr_str[24];
    hr_str[0] = 0;
    str_append(hr_str, (int)sizeof(hr_str), "IN ");
    str_append_fixed(hr_str, (int)sizeof(hr_str), hit_e2, 2, 0);
    str_append(hr_str, (int)sizeof(hr_str), "%");
    ag_text(301, 281, hr_str, COL_CYAN_HI);

    /* Proportion bar */
    int bx = 301, by = 294, bw = 122, bh = 12;
    ag_panel(bx, by, bw, bh, AG_WELL, AG_BORDER);
    if (mc_total > 0) {
        int in_w = (int)((mc_hits * (vu_u64)(bw - 2) + mc_total / 2ULL) / mc_total);
        in_w = ag_clamp(in_w, 0, bw - 2);
        if (in_w > 0) ag_rect(bx + 1, by + 1, in_w, bh - 2, COL_CYAN);
        if (in_w < bw - 2) ag_rect(bx + 1 + in_w, by + 1, bw - 2 - in_w, bh - 2, COL_ROSE);
    }
    /* Golden marker at true pi/4 = 78.54% */
    int true_x = bx + 1 + ((bw - 2) * 7854) / 10000;
    ag_rect(true_x, by - 1, 1, bh + 2, COL_GOLD_HI);

    /* Legend */
    ag_rect(301, 314, 7, 7, COL_CYAN);
    ag_text(311, 314, "IN", COL_CYAN_HI);
    ag_rect(342, 314, 7, 7, COL_ROSE);
    ag_text(352, 314, "OUT", COL_ROSE_HI);
    ag_text(384, 314, "78.5%", COL_GOLD);
}

static void draw_lab1_panel(int clicked, int mx, int my) {
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    ag_text(ix, 62, "MONTE CARLO PI", COL_CYAN_HI);

    /* Play / Pause */
    if (ag_button(ix, 75, iw, 21, mc_play ? "PAUSE (SPACE)" : "PLAY (SPACE)",
                  mc_play, COL_CYAN, clicked, mx, my)) {
        mc_play = !mc_play;
    }

    /* Speed slider */
    char spd_s[12];
    spd_s[0] = 0;
    str_append_i64(spd_s, (int)sizeof(spd_s), sim_speed);
    str_append_char(spd_s, (int)sizeof(spd_s), 'x');
    vs_slider_fmt(ix, 101, iw, 20, "SPEED", &sim_speed, 1, 10, spd_s,
                  COL_CYAN, clicked, mx, my);

    /* Batch burst buttons */
    if (ag_button(ix, 126, 86, 20, "+1K DARTS", 0, COL_CYAN, clicked, mx, my)) {
        mc_throw_darts(1000);
    }
    if (ag_button(ix + 92, 126, 86, 20, "+10K DARTS", 0, COL_VIOLET, clicked, mx, my)) {
        mc_throw_darts(10000);
    }

    /* Plot scale toggle */
    if (ag_button(ix, 151, iw, 20, mc_zoom ? "PLOT: ZOOM (Z)" : "PLOT: WIDE (Z)",
                  mc_zoom, COL_GOLD, clicked, mx, my)) {
        mc_zoom = !mc_zoom;
    }

    /* Live Telemetry Card */
    ag_panel(ix, 177, iw, 129, AG_WELL, AG_BORDER);
    ag_text(ix + 6, 183, "LIVE TELEMETRY", COL_CYAN);
    ag_rect(ix + 6, 193, iw - 12, 1, AG_BORDER);

    char b[28];
    b[0] = 0; str_append_commas(b, (int)sizeof(b), mc_total);
    draw_kv_row(ix + 6, 199, iw - 12, "DARTS", b, AG_TEXT);

    b[0] = 0; str_append_commas(b, (int)sizeof(b), mc_hits);
    draw_kv_row(ix + 6, 213, iw - 12, "IN (CYAN)", b, COL_CYAN_HI);

    b[0] = 0; str_append_commas(b, (int)sizeof(b), mc_total - mc_hits);
    draw_kv_row(ix + 6, 227, iw - 12, "OUT (ROSE)", b, COL_ROSE_HI);

    b[0] = 0;
    if (mc_total > 0) {
        int hp = (int)((mc_hits * 10000ULL + mc_total / 2ULL) / mc_total);
        str_append_fixed(b, (int)sizeof(b), hp, 2, 0);
        str_append_char(b, (int)sizeof(b), '%');
    } else {
        str_append(b, (int)sizeof(b), "---");
    }
    draw_kv_row(ix + 6, 241, iw - 12, "HIT RATE", b, AG_TEXT);

    int pi_e5 = mc_estimate_pi_e5();
    b[0] = 0;
    if (mc_total > 0) str_append_fixed(b, (int)sizeof(b), pi_e5, 5, 0);
    else str_append(b, (int)sizeof(b), "---");
    draw_kv_row(ix + 6, 257, iw - 12, "EST PI", b, COL_CYAN_HI);

    draw_kv_row(ix + 6, 271, iw - 12, "EXACT PI", "3.14159", COL_GOLD);

    b[0] = 0;
    if (mc_total > 0) str_append_fixed(b, (int)sizeof(b), pi_e5 - PI_TRUE_E5, 5, 1);
    else str_append(b, (int)sizeof(b), "---");
    unsigned dc = (mc_total == 0) ? AG_MUTED :
                  (ag_abs(pi_e5 - PI_TRUE_E5) <= 1500) ? COL_EMERALD_HI :
                  (ag_abs(pi_e5 - PI_TRUE_E5) <= 5000) ? COL_GOLD : COL_ROSE_HI;
    draw_kv_row(ix + 6, 285, iw - 12, "DELTA", b, dc);
}

/* =========================================================================
 * LAB 2: GALTON BOARD (QUINCUNX) & BELL CURVE / DISTRIBUTION EXPLORER
 * ========================================================================= */

static void galton_reset(void) {
    for (int i = 0; i < GALTON_BINS; ++i) galton_bins[i] = 0;
    galton_total = 0;
    galton_spawn_acc = 0;
    if (sm) {
        vu_memset(sm->balls, 0, sizeof(sm->balls));
        vu_memset(sm->peg_glow, 0, sizeof(sm->peg_glow));
    }
}

static int galton_bernoulli_right(void) {
    /* Exact integer bias p% in 0..100 */
    return ((int)(rng_next(&g_rng) % 100ULL) < galton_p) ? 1 : 0;
}

static void galton_spawn_ball(void) {
    if (!sm) return;
    for (int i = 0; i < GALTON_MAX_BALLS; ++i) {
        if (!sm->balls[i].active) {
            sm->balls[i].active = 1;
            sm->balls[i].row = -1;
            sm->balls[i].col = 0;
            sm->balls[i].dir = galton_bernoulli_right() ? 1 : -1;
            sm->balls[i].phase = 0;
            return;
        }
    }
}

static void galton_drop_instant(int count) {
    for (int b = 0; b < count; ++b) {
        if (galton_total >= GALTON_MAX_TOTAL) break;
        int col = 0;
        for (int r = 0; r < GALTON_ROWS; ++r) {
            if (sm && b < 4) sm->peg_glow[r][col] = 8;
            if (galton_bernoulli_right()) ++col;
        }
        ++galton_bins[col];
        ++galton_total;
    }
}

static void galton_step(void) {
    if (!sm) return;

    /* Decay peg strike glow */
    for (int r = 0; r < GALTON_ROWS; ++r) {
        for (int j = 0; j <= r; ++j) {
            if (sm->peg_glow[r][j] > 0) --sm->peg_glow[r][j];
        }
    }

    /* Advance active bouncing balls */
    int phase_step = 2 + (sim_speed * 6) / 10;
    if (phase_step < 2) phase_step = 2;

    for (int i = 0; i < GALTON_MAX_BALLS; ++i) {
        GaltonBall *b = &sm->balls[i];
        if (!b->active) continue;
        b->phase += phase_step;
        while (b->phase >= 16 && b->active) {
            b->phase -= 16;
            if (b->row < 0) {
                /* Arrived at top peg (0,0) */
                b->row = 0;
                b->col = 0;
                b->dir = galton_bernoulli_right() ? 1 : -1;
                sm->peg_glow[0][0] = 10;
            } else if (b->row < GALTON_ROWS) {
                if (b->dir > 0) ++b->col;
                ++b->row;
                if (b->row < GALTON_ROWS) {
                    b->dir = galton_bernoulli_right() ? 1 : -1;
                    sm->peg_glow[b->row][b->col] = 10;
                }
            } else {
                /* Landed inside bin b->col */
                if (galton_total < GALTON_MAX_TOTAL) {
                    ++galton_bins[b->col];
                    ++galton_total;
                }
                b->active = 0;
            }
        }
    }

    /* Spawn new animated balls based on speed */
    static const int spawn_rate[11] = { 0, 2, 3, 5, 7, 10, 14, 18, 22, 26, 30 };
    galton_spawn_acc += spawn_rate[ag_clamp(sim_speed, 1, 10)];
    while (galton_spawn_acc >= 8) {
        galton_spawn_acc -= 8;
        galton_spawn_ball();
    }

    /* At high speeds (6..10), also run rapid Bernoulli drops for smooth convergence */
    static const int extra_drops[11] = { 0, 0, 0, 0, 0, 0, 4, 12, 35, 90, 220 };
    int extra = extra_drops[ag_clamp(sim_speed, 1, 10)];
    if (extra > 0) galton_drop_instant(extra);
}

/* Continuous Gaussian PDF scaled to 10^6 at bin coordinate x_e3 (0..12000) */
static vu_i64 gaussian_pdf_e6(vu_i64 x_e3, int p_pct) {
    vu_i64 mu_e3 = (vu_i64)GALTON_ROWS * (vu_i64)p_pct * 10LL; /* 12*p*10 */
    vu_i64 var_e6 = (vu_i64)GALTON_ROWS * (vu_i64)p_pct * (vu_i64)(100 - p_pct) * 100LL;
    if (var_e6 <= 0) return 0;
    vu_i64 sigma_e3 = (vu_i64)isqrt64((vu_u64)var_e6);
    if (sigma_e3 <= 0) sigma_e3 = 1;
    /* 1 / sqrt(2*pi) = 0.398942 */
    vu_i64 amp_e6 = (398942LL * 1000LL) / sigma_e3;
    vu_i64 dx = x_e3 - mu_e3;
    vu_i64 u_e6 = (dx * dx * 1000000LL) / (2LL * var_e6);
    return (amp_e6 * exp_neg_e6(u_e6) + 500000LL) / 1000000LL;
}

/* Exact Binomial PMF B(12, p) scaled to 10^6 */
static void compute_binomial_pmf_e6(vu_i64 out[GALTON_BINS], int p_pct) {
    int q_pct = 100 - p_pct;
    for (int k = 0; k < GALTON_BINS; ++k) {
        vu_i64 v = (vu_i64)pascal_row12[k] * 1000000000LL;
        for (int i = 0; i < k; ++i) v = (v * (vu_i64)p_pct + 50LL) / 100LL;
        for (int i = 0; i < GALTON_ROWS - k; ++i) v = (v * (vu_i64)q_pct + 50LL) / 100LL;
        out[k] = (v + 500LL) / 1000LL;
    }
}

/* Exact Poisson PMF(lambda = 12 * p) scaled to 10^6 */
static void compute_poisson_pmf_e6(vu_i64 out[GALTON_BINS], int p_pct) {
    vu_i64 lam_e3 = (vu_i64)GALTON_ROWS * (vu_i64)p_pct * 10LL;
    vu_i64 p_cur = exp_neg_e6(lam_e3 * 1000LL) * 1000LL; /* scaled to 10^9 */
    out[0] = (p_cur + 500LL) / 1000LL;
    for (int k = 1; k < GALTON_BINS; ++k) {
        p_cur = (p_cur * lam_e3 + (vu_i64)k * 500LL) / ((vu_i64)k * 1000LL);
        out[k] = (p_cur + 500LL) / 1000LL;
    }
}

static void compute_galton_stats(int *mean_e3_out, int *sd_e3_out, int *mode_bin_out) {
    int mode = 6;
    vu_u64 mode_cnt = 0;
    vu_u64 sum_k = 0;
    for (int k = 0; k < GALTON_BINS; ++k) {
        sum_k += (vu_u64)k * galton_bins[k];
        if (galton_bins[k] > mode_cnt) {
            mode_cnt = galton_bins[k];
            mode = k;
        }
    }
    if (mode_bin_out) *mode_bin_out = mode;
    if (galton_total == 0) {
        if (mean_e3_out) *mean_e3_out = 0;
        if (sd_e3_out) *sd_e3_out = 0;
        return;
    }
    vu_i64 mean_e3 = (vu_i64)((sum_k * 1000ULL + galton_total / 2ULL) / galton_total);
    vu_u64 sum_sq = 0;
    for (int k = 0; k < GALTON_BINS; ++k) {
        vu_i64 d = (vu_i64)k * 1000LL - mean_e3;
        sum_sq += galton_bins[k] * (vu_u64)(d * d);
    }
    vu_u64 var_e6 = (sum_sq + galton_total / 2ULL) / galton_total;
    if (mean_e3_out) *mean_e3_out = (int)mean_e3;
    if (sd_e3_out) *sd_e3_out = (int)isqrt64(var_e6);
}

static void render_lab2_viewport(void) {
    /* Header inside viewport */
    ag_text(VIEW_X + 8, VIEW_Y + 5, "GALTON BOARD (12 ROWS)", AG_TEXT);
    char hdr[36];
    hdr[0] = 0;
    str_append(hdr, (int)sizeof(hdr), dist_names[galton_dist]);
    str_append(hdr, (int)sizeof(hdr), " P=");
    str_append_i64(hdr, (int)sizeof(hdr), galton_p);
    str_append_char(hdr, (int)sizeof(hdr), '%');
    int hw = ag_slen(hdr) * 6;
    ag_text(VIEW_X + VIEW_W - hw - 8, VIEW_Y + 5, hdr,
            galton_dist == 0 ? COL_GOLD :
            galton_dist == 1 ? COL_EMERALD_HI : COL_ROSE_HI);

    /* Subtle dark board backdrop */
    ag_rect(VIEW_X + 2, VIEW_Y + 15, VIEW_W - 4, VIEW_H - 17, 0x0a0e17u);

    /* Top funnel neck & angled glass walls around the 12 peg rows */
    ag_line(GALTON_CX - 18, VIEW_Y + 15, GALTON_CX - 6, GALTON_PEG_Y0 - 9, AG_BORDER2);
    ag_line(GALTON_CX + 18, VIEW_Y + 15, GALTON_CX + 6, GALTON_PEG_Y0 - 9, AG_BORDER2);
    ag_line(GALTON_CX - 6, GALTON_PEG_Y0 - 9, GALTON_CX - 182, GALTON_HIST_TOP, AG_BORDER);
    ag_line(GALTON_CX + 6, GALTON_PEG_Y0 - 9, GALTON_CX + 182, GALTON_HIST_TOP, AG_BORDER);

    /* Compute theoretical distributions */
    vu_i64 binom_e6[GALTON_BINS];
    vu_i64 poiss_e6[GALTON_BINS];
    compute_binomial_pmf_e6(binom_e6, galton_p);
    compute_poisson_pmf_e6(poiss_e6, galton_p);

    vu_i64 max_thy_e6 = gaussian_pdf_e6((vu_i64)GALTON_ROWS * (vu_i64)galton_p * 10LL, galton_p);
    for (int k = 0; k < GALTON_BINS; ++k) {
        if (binom_e6[k] > max_thy_e6) max_thy_e6 = binom_e6[k];
        if (galton_dist == 2 && poiss_e6[k] > max_thy_e6) max_thy_e6 = poiss_e6[k];
    }
    if (max_thy_e6 < 100000LL) max_thy_e6 = 100000LL;

    vu_u64 max_bin = 0;
    for (int k = 0; k < GALTON_BINS; ++k) {
        if (galton_bins[k] > max_bin) max_bin = galton_bins[k];
    }

    /* Unified vertical scale (milli-balls):
     * Below 40 balls, fix scale to 40-ball expected peak so early balls visibly stack up;
     * above 40 balls, lock smoothly to N so bars converge right onto the theoretical curve! */
    vu_u64 eff_n = (galton_total < 40ULL) ? 40ULL : galton_total;
    vu_u64 peak_e3 = (eff_n * (vu_u64)max_thy_e6) / 1000ULL;
    vu_u64 actual_e3 = max_bin * 1000ULL;
    vu_u64 y_cap_e3 = (peak_e3 * 116ULL) / 100ULL;
    vu_u64 act_cap = (actual_e3 * 108ULL) / 100ULL;
    if (act_cap > y_cap_e3) y_cap_e3 = act_cap;
    if (y_cap_e3 < 8000ULL) y_cap_e3 = 8000ULL;

    int bar_area_h = GALTON_HIST_H - 6;

    /* Histogram background gridlines & Y-axis % labels */
    int bins_left = GALTON_CX - 182;
    int bins_right = GALTON_CX + 182;
    for (int g = 1; g <= 3; ++g) {
        int gy = GALTON_HIST_BOT - (bar_area_h * g) / 3;
        ag_rect(bins_left, gy, bins_right - bins_left + 1, 1, 0x151e30u);
        /* Convert grid height to % probability relative to eff_n */
        vu_u64 pct_val = (((y_cap_e3 * (vu_u64)g) / 3ULL) + eff_n * 5ULL) / (eff_n * 10ULL);
        char plbl[8];
        plbl[0] = 0;
        str_append_u64(plbl, (int)sizeof(plbl), pct_val);
        str_append_char(plbl, (int)sizeof(plbl), '%');
        ag_text(VIEW_X + 6, gy - 3, plbl, AG_MUTED);
    }

    /* Draw 13 histogram bars */
    int emp_mean_e3 = 0, emp_sd_e3 = 0, mode_bin = 6;
    compute_galton_stats(&emp_mean_e3, &emp_sd_e3, &mode_bin);
    int thy_mean_e3 = GALTON_ROWS * galton_p * 10;

    for (int k = 0; k < GALTON_BINS; ++k) {
        int bx = bins_left + k * GALTON_PEG_DX;
        int bh = (int)((galton_bins[k] * 1000ULL * (vu_u64)bar_area_h + y_cap_e3 / 2ULL) / y_cap_e3);
        bh = ag_clamp(bh, 0, bar_area_h);

        /* Distance from theoretical mean tints bar from bright cyan-violet to deep indigo */
        int dist_c = ag_abs(k * 1000 - thy_mean_e3);
        int mix = ag_clamp(255 - dist_c / 20, 40, 255);
        unsigned bar_top = ag_blend(0x6366f1u, COL_CYAN, mix);
        unsigned bar_bot = ag_blend(0x1e1b4bu, 0x1d4ed8u, mix);

        if (bh > 0) {
            ag_grad_v(bx + 2, GALTON_HIST_BOT - bh, GALTON_PEG_DX - 4, bh, bar_top, bar_bot);
            ag_rect(bx + 2, GALTON_HIST_BOT - bh, GALTON_PEG_DX - 4, 2, ag_blend(bar_top, 0xffffffu, 90));
        }

        /* Vertical glass bin divider */
        ag_rect(bx, GALTON_HIST_TOP, 1, GALTON_HIST_H, AG_BORDER);

        /* Bin index label below baseline */
        char kb[4];
        kb[0] = 0;
        str_append_i64(kb, (int)sizeof(kb), k);
        int kw = ag_slen(kb) * 6;
        ag_text(bx + (GALTON_PEG_DX - kw) / 2, GALTON_HIST_BOT + 4, kb,
                (galton_total > 0 && k == mode_bin) ? COL_CYAN_HI : AG_MUTED);
    }
    /* Rightmost bin divider & bottom floor */
    ag_rect(bins_right, GALTON_HIST_TOP, 1, GALTON_HIST_H, AG_BORDER);
    ag_rect(bins_left, GALTON_HIST_BOT, bins_right - bins_left + 1, 1, AG_BORDER2);

    /* Sample Mean vertical dashed marker & +-1 SD ticks */
    if (galton_total > 0) {
        int mean_x = GALTON_CX + ((emp_mean_e3 - 6000) * GALTON_PEG_DX) / 1000;
        mean_x = ag_clamp(mean_x, bins_left + 2, bins_right - 2);
        draw_dashed_vline(mean_x, GALTON_HIST_TOP + 2, GALTON_HIST_BOT - 1, COL_CYAN_HI, 3, 3);
        int sd_px = (emp_sd_e3 * GALTON_PEG_DX) / 1000;
        if (sd_px >= 4) {
            int xl = ag_clamp(mean_x - sd_px, bins_left + 1, bins_right - 1);
            int xr = ag_clamp(mean_x + sd_px, bins_left + 1, bins_right - 1);
            ag_rect(xl, GALTON_HIST_TOP + 3, xr - xl + 1, 1, COL_CYAN_DIM);
            ag_rect(xl, GALTON_HIST_TOP + 1, 1, 5, COL_CYAN);
            ag_rect(xr, GALTON_HIST_TOP + 1, 1, 5, COL_CYAN);
        }
    }

    /* Overlay 1: Smooth Theoretical Gaussian Bell Curve */
    int prev_gx = -1, prev_gy = -1;
    int x_start = bins_left + 2;
    int x_end = bins_right - 2;
    for (int px = x_start; px <= x_end; px += 2) {
        vu_i64 x_e3 = 6000LL + ((vu_i64)(px - GALTON_CX) * 1000LL) / (vu_i64)GALTON_PEG_DX;
        vu_i64 pdf_e6 = gaussian_pdf_e6(x_e3, galton_p);
        vu_u64 h_px = ((eff_n * (vu_u64)pdf_e6) / 1000ULL) * (vu_u64)bar_area_h / y_cap_e3;
        int gy = GALTON_HIST_BOT - ag_clamp((int)h_px, 0, bar_area_h);
        if (prev_gx >= 0) {
            if (galton_dist == 0) {
                /* Primary Gaussian bell curve - thick glowing gold */
                ag_line(prev_gx, prev_gy, px, gy, COL_GOLD);
                ag_line(prev_gx, prev_gy - 1, px, gy - 1, COL_GOLD_HI);
            } else {
                /* Reference dashed Gaussian behind Binomial/Poisson */
                if (((px - x_start) & 4) == 0) {
                    ag_line(prev_gx, prev_gy, px, gy, ag_blend(AG_WELL, COL_GOLD, 120));
                }
            }
        }
        prev_gx = px;
        prev_gy = gy;
    }

    /* Overlay 2 or 3: Exact Discrete Binomial or Poisson PMF Envelope + Markers */
    if (galton_dist == 1 || galton_dist == 2) {
        const vu_i64 *pmf = (galton_dist == 1) ? binom_e6 : poiss_e6;
        unsigned col = (galton_dist == 1) ? COL_EMERALD_HI : COL_ROSE_HI;
        unsigned col2 = (galton_dist == 1) ? COL_EMERALD : COL_ROSE;
        int prev_bx = -1, prev_by = -1;
        for (int k = 0; k < GALTON_BINS; ++k) {
            int cx = bins_left + k * GALTON_PEG_DX + GALTON_PEG_HALF;
            vu_u64 h_px = ((eff_n * (vu_u64)pmf[k]) / 1000ULL) * (vu_u64)bar_area_h / y_cap_e3;
            int cy = GALTON_HIST_BOT - ag_clamp((int)h_px, 0, bar_area_h);
            if (prev_bx >= 0) {
                ag_line(prev_bx, prev_by, cx, cy, col2);
                ag_line(prev_bx, prev_by - 1, cx, cy - 1, col);
            }
            if (galton_dist == 1) draw_diamond(cx, cy, 3, col);
            else ag_rect(cx - 2, cy - 2, 5, 5, col);
            prev_bx = cx;
            prev_by = cy;
        }
    }

    /* Draw 12 rows of metallic pegs */
    for (int r = 0; r < GALTON_ROWS; ++r) {
        int py = GALTON_PEG_Y0 + r * GALTON_PEG_DY;
        for (int j = 0; j <= r; ++j) {
            int px = GALTON_CX + (2 * j - r) * GALTON_PEG_HALF;
            int g = sm->peg_glow[r][j];
            unsigned pcol = (g > 0) ? ag_blend(0x64748bu, COL_GOLD_HI, g * 24) : 0x64748bu;
            ag_fill_circle(px, py, 2, pcol);
            ag_px(px - 1, py - 1, g > 0 ? 0xffffffu : 0xcbd5e1u);
        }
    }

    /* Draw active falling balls with parabolic bounce trajectories */
    for (int i = 0; i < GALTON_MAX_BALLS; ++i) {
        const GaltonBall *b = &sm->balls[i];
        if (!b->active) continue;
        int bx, by;
        if (b->row < 0) {
            /* Dropping from funnel mouth to row 0 peg */
            bx = GALTON_CX;
            by = (GALTON_PEG_Y0 - 11) + (b->phase * 9) / 16;
        } else if (b->row < GALTON_ROWS) {
            int x0 = GALTON_CX + (2 * b->col - b->row) * GALTON_PEG_HALF;
            int y0 = GALTON_PEG_Y0 + b->row * GALTON_PEG_DY;
            int hop = (b->phase * (16 - b->phase)) / 24;
            bx = x0 + (b->dir * GALTON_PEG_HALF * b->phase) / 16;
            by = y0 - 3 + (GALTON_PEG_DY * b->phase * b->phase) / 256 - hop;
        } else {
            /* Falling into target bin */
            bx = GALTON_CX + (2 * b->col - GALTON_ROWS) * GALTON_PEG_HALF;
            int y0 = GALTON_PEG_Y0 + GALTON_ROWS * GALTON_PEG_DY - 2;
            by = y0 + (b->phase * 14) / 16;
        }
        ag_fill_circle(bx, by, 2, COL_GOLD_HI);
        ag_px(bx - 1, by - 1, 0xffffffu);
    }

    /* Bottom inline legend inside viewport */
    int ly = GALTON_HIST_BOT + 13;
    ag_rect(VIEW_X + 10, ly + 1, 7, 5, COL_CYAN);
    ag_text(VIEW_X + 20, ly, "HIST", AG_MUTED);
    ag_rect(VIEW_X + 54, ly + 2, 10, 2, COL_GOLD);
    ag_text(VIEW_X + 67, ly, "BELL", COL_GOLD);
    if (galton_dist == 1) {
        ag_rect(VIEW_X + 102, ly + 1, 7, 5, COL_EMERALD_HI);
        ag_text(VIEW_X + 112, ly, "BINOM", COL_EMERALD_HI);
    } else if (galton_dist == 2) {
        ag_rect(VIEW_X + 102, ly + 1, 7, 5, COL_ROSE_HI);
        ag_text(VIEW_X + 112, ly, "POISS", COL_ROSE_HI);
    }
    char mstat[40];
    mstat[0] = 0;
    str_append(mstat, (int)sizeof(mstat), "MU=");
    str_append_fixed(mstat, (int)sizeof(mstat), emp_mean_e3 / 10, 2, 0);
    str_append(mstat, (int)sizeof(mstat), " SD=");
    str_append_fixed(mstat, (int)sizeof(mstat), emp_sd_e3 / 10, 2, 0);
    int mw = ag_slen(mstat) * 6;
    ag_text(VIEW_X + VIEW_W - mw - 8, ly, mstat, COL_CYAN_HI);
}

static void draw_lab2_panel(int clicked, int mx, int my) {
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    ag_text(ix, 62, "GALTON & BELL CURVE", COL_VIOLET_HI);

    /* Play / Pause */
    if (ag_button(ix, 75, iw, 20, galton_play ? "PAUSE (SPACE)" : "PLAY (SPACE)",
                  galton_play, COL_VIOLET, clicked, mx, my)) {
        galton_play = !galton_play;
    }

    /* Speed slider */
    char sbuf[12];
    sbuf[0] = 0;
    str_append_i64(sbuf, (int)sizeof(sbuf), sim_speed);
    str_append_char(sbuf, (int)sizeof(sbuf), 'x');
    vs_slider_fmt(ix, 100, iw, 19, "SPEED", &sim_speed, 1, 10, sbuf,
                  COL_VIOLET, clicked, mx, my);

    /* Bias p% slider (resets bins cleanly when adjusted so histogram matches p) */
    char pbuf[12];
    pbuf[0] = 0;
    str_append_i64(pbuf, (int)sizeof(pbuf), galton_p);
    str_append_char(pbuf, (int)sizeof(pbuf), '%');
    if (vs_slider_fmt(ix, 123, iw, 19, "BIAS P%", &galton_p, 15, 85, pbuf,
                      COL_GOLD, clicked, mx, my)) {
        galton_reset();
    }

    /* Theoretical Distribution Overlay Selector: NORM / BINOM / POISS */
    const char *dlab[3] = { "NORM", "BINOM", "POISS" };
    const unsigned dcol[3] = { COL_GOLD, COL_EMERALD, COL_ROSE };
    for (int d = 0; d < 3; ++d) {
        if (ag_button(ix + d * 60, 147, 58, 19, dlab[d],
                      galton_dist == d, dcol[d], clicked, mx, my)) {
            galton_dist = d;
        }
    }

    /* Burst drop buttons */
    if (ag_button(ix, 170, 86, 19, "+100 BALLS", 0, COL_CYAN, clicked, mx, my)) {
        galton_drop_instant(100);
    }
    if (ag_button(ix + 92, 170, 86, 19, "+1K BALLS", 0, COL_VIOLET, clicked, mx, my)) {
        galton_drop_instant(1000);
    }

    /* Live Statistics Card */
    ag_panel(ix, 194, iw, 112, AG_WELL, AG_BORDER);
    ag_text(ix + 6, 200, "LIVE DISTRIBUTION", COL_VIOLET_HI);
    ag_rect(ix + 6, 210, iw - 12, 1, AG_BORDER);

    int emp_mean_e3 = 0, emp_sd_e3 = 0, mode_bin = 6;
    compute_galton_stats(&emp_mean_e3, &emp_sd_e3, &mode_bin);
    int thy_mean_e3 = GALTON_ROWS * galton_p * 10;
    vu_u64 thy_var_e6 = (vu_u64)GALTON_ROWS * (vu_u64)galton_p * (vu_u64)(100 - galton_p) * 100ULL;
    int thy_sd_e3 = (int)isqrt64(thy_var_e6);

    char b[28];
    b[0] = 0; str_append_commas(b, (int)sizeof(b), galton_total);
    draw_kv_row(ix + 6, 216, iw - 12, "BALLS", b, AG_TEXT);

    b[0] = 0;
    if (galton_total > 0) str_append_fixed(b, (int)sizeof(b), emp_mean_e3 / 10, 2, 0);
    else str_append(b, (int)sizeof(b), "---");
    draw_kv_row(ix + 6, 229, iw - 12, "EMP MEAN", b, COL_CYAN_HI);

    b[0] = 0; str_append_fixed(b, (int)sizeof(b), thy_mean_e3 / 10, 2, 0);
    draw_kv_row(ix + 6, 242, iw - 12, "THY MEAN", b, COL_GOLD);

    b[0] = 0;
    if (galton_total > 0) str_append_fixed(b, (int)sizeof(b), emp_sd_e3 / 10, 2, 0);
    else str_append(b, (int)sizeof(b), "---");
    draw_kv_row(ix + 6, 255, iw - 12, "EMP SD", b, COL_CYAN_HI);

    b[0] = 0; str_append_fixed(b, (int)sizeof(b), thy_sd_e3 / 10, 2, 0);
    draw_kv_row(ix + 6, 268, iw - 12, "THY SD", b, COL_GOLD);

    /* Left/Right balance symmetry */
    vu_u64 left_sum = 0, right_sum = 0;
    for (int k = 0; k < 6; ++k) left_sum += galton_bins[k];
    for (int k = 7; k < GALTON_BINS; ++k) right_sum += galton_bins[k];
    b[0] = 0;
    if (galton_total > 0) {
        int lp = (int)((left_sum * 100ULL + galton_total / 2ULL) / galton_total);
        int rp = (int)((right_sum * 100ULL + galton_total / 2ULL) / galton_total);
        str_append(b, (int)sizeof(b), "L");
        str_append_i64(b, (int)sizeof(b), lp);
        str_append(b, (int)sizeof(b), "% R");
        str_append_i64(b, (int)sizeof(b), rp);
        str_append_char(b, (int)sizeof(b), '%');
    } else {
        str_append(b, (int)sizeof(b), "---");
    }
    draw_kv_row(ix + 6, 281, iw - 12, "L/R TAIL", b, AG_TEXT);

    b[0] = 0;
    str_append(b, (int)sizeof(b), "BIN ");
    str_append_i64(b, (int)sizeof(b), mode_bin);
    if (galton_total > 0) {
        int mp = (int)((galton_bins[mode_bin] * 1000ULL + galton_total / 2ULL) / galton_total);
        str_append(b, (int)sizeof(b), " (");
        str_append_fixed(b, (int)sizeof(b), mp, 1, 0);
        str_append(b, (int)sizeof(b), "%)");
    }
    draw_kv_row(ix + 6, 294, iw - 12, "PEAK", b, COL_EMERALD_HI);
}

/* =========================================================================
 * LAB 3: COMPOUND GROWTH & SCENARIO VISUALIZER
 * ========================================================================= */

/* Simulate exact monthly compounding in 1/10,000 dollar units (zero float, zero overflow) */
static void simulate_compound_series(vu_i64 *out_total, vu_i64 *out_contrib,
                                     int principal_dollars, int rate_tenths_pct,
                                     int years, int monthly_dollars) {
    int total_months = years * 12;
    if (total_months > FIN_MAX_MONTHS) total_months = FIN_MAX_MONTHS;
    if (rate_tenths_pct < 0) rate_tenths_pct = 0;

    vu_i64 bal = (vu_i64)principal_dollars * 10000LL;
    vu_i64 contrib = bal;
    vu_i64 mon_add = (vu_i64)monthly_dollars * 10000LL;

    if (out_total) out_total[0] = (vu_i64)principal_dollars;
    if (out_contrib) out_contrib[0] = (vu_i64)principal_dollars;

    for (int m = 1; m <= total_months; ++m) {
        vu_i64 interest = (bal * (vu_i64)rate_tenths_pct + 6000LL) / 12000LL;
        bal += interest + mon_add;
        contrib += mon_add;
        if (out_total) out_total[m] = (bal + 5000LL) / 10000LL;
        if (out_contrib) out_contrib[m] = (contrib + 5000LL) / 10000LL;
    }
}

static void fin_recalc(void) {
    if (!sm) return;
    int prin = fin_principal_k * 1000;
    int mon = fin_monthly_50 * 50;
    int r_base = fin_rate_half * 5;           /* tenths of %: 16 -> 80 (8.0%) */
    int r_low = ag_max(r_base - 20, 0);       /* -2.0% scenario */
    int r_high = r_base + 20;                 /* +2.0% scenario */

    simulate_compound_series(sm->mon_total, sm->mon_contrib, prin, r_base, fin_years, mon);
    simulate_compound_series(sm->mon_low, (vu_i64 *)0, prin, r_low, fin_years, mon);
    simulate_compound_series(sm->mon_high, (vu_i64 *)0, prin, r_high, fin_years, mon);

    int max_m = fin_years * 12;
    if (fin_cursor_mon > max_m) fin_cursor_mon = max_m;
    fin_dirty_calc = 0;
}

static void fin_apply_preset(int idx) {
    if (idx < 0 || idx >= 3) return;
    fin_principal_k = fin_presets[idx].principal_k;
    fin_rate_half = fin_presets[idx].rate_half;
    fin_years = fin_presets[idx].years;
    fin_monthly_50 = fin_presets[idx].monthly_50;
    fin_cursor_mon = fin_years * 12;
    fin_play = 0;
    fin_dirty_calc = 1;
}

static void fin_reset(void) {
    fin_apply_preset(1); /* INDEX default: $10K, 8.0%, 25Y, $500/mo */
    fin_compare = 1;
}

static vu_i64 fin_nice_ceiling(vu_i64 v) {
    if (v <= 4000LL) return 4000LL;
    vu_i64 target = (v * 106LL) / 100LL;
    vu_i64 mag = 1000LL;
    while (mag * 10LL <= target && mag < 100000000000LL) mag *= 10LL;
    static const int mults[10] = { 12, 16, 20, 24, 32, 40, 60, 80, 100, 120 };
    for (int i = 0; i < 10; ++i) {
        vu_i64 cand = (mag * (vu_i64)mults[i]) / 10LL;
        if (cand >= target) return cand;
    }
    return mag * 12LL;
}

static int fin_val_to_y(vu_i64 val, vu_i64 y_max) {
    int y_bot = FIN_CHART_Y + FIN_CHART_H - 1;
    if (y_max <= 0) return y_bot;
    if (val < 0) val = 0;
    if (val > y_max) val = y_max;
    int px = (int)((val * (vu_i64)(FIN_CHART_H - 7) + y_max / 2LL) / y_max);
    return y_bot - ag_clamp(px, 0, FIN_CHART_H - 7);
}

static vu_i64 fin_sample_series(const vu_i64 *arr, int total_mon, int px, int width) {
    if (width <= 1 || total_mon <= 0) return arr[0];
    int m_q8 = (px * total_mon * 256) / (width - 1);
    int m0 = m_q8 >> 8;
    int frac = m_q8 & 255;
    if (m0 >= total_mon) return arr[total_mon];
    return arr[m0] + (((arr[m0 + 1] - arr[m0]) * (vu_i64)frac) >> 8);
}

static void fin_handle_viewport_click(int mx, int my) {
    if (ag_hit(mx, my, FIN_CHART_X, FIN_CHART_Y, FIN_CHART_W, FIN_CHART_H)) {
        int rel = ag_clamp(mx - FIN_CHART_X, 0, FIN_CHART_W - 1);
        int total_mon = fin_years * 12;
        fin_cursor_mon = (rel * total_mon + (FIN_CHART_W - 1) / 2) / (FIN_CHART_W - 1);
        fin_cursor_mon = ag_clamp(fin_cursor_mon, 0, total_mon);
        fin_play = 0;
    }
}

static void render_lab3_viewport(void) {
    if (fin_dirty_calc) fin_recalc();

    int total_mon = fin_years * 12;
    int cur_m = ag_clamp(fin_cursor_mon, 0, total_mon);
    vu_i64 init_prin = (vu_i64)fin_principal_k * 1000LL;

    /* Header */
    ag_text(VIEW_X + 8, VIEW_Y + 5, "COMPOUND GROWTH VISUALIZER", AG_TEXT);
    char sub[32];
    sub[0] = 0;
    str_append_fixed(sub, (int)sizeof(sub), fin_rate_half * 5, 1, 0);
    str_append(sub, (int)sizeof(sub), "% APR MONTHLY");
    int sw = ag_slen(sub) * 6;
    ag_text(VIEW_X + VIEW_W - sw - 8, VIEW_Y + 5, sub, COL_EMERALD_HI);

    /* Determine clean Y-axis ceiling */
    vu_i64 raw_max = sm->mon_total[total_mon];
    if (fin_compare && sm->mon_high[total_mon] > raw_max) raw_max = sm->mon_high[total_mon];
    vu_i64 y_max = fin_nice_ceiling(raw_max);

    /* Chart frame & dark well */
    ag_panel(FIN_CHART_X, FIN_CHART_Y, FIN_CHART_W, FIN_CHART_H, AG_WELL, AG_BORDER);

    /* Horizontal Y-axis gridlines & smart labels */
    for (int g = 0; g <= 4; ++g) {
        vu_i64 gv = (y_max * (vu_i64)g) / 4LL;
        int gy = fin_val_to_y(gv, y_max);
        if (g > 0 && g < 4) ag_rect(FIN_CHART_X + 1, gy, FIN_CHART_W - 2, 1, 0x151f33u);
        char gl[16];
        gl[0] = 0;
        str_append_money_short(gl, (int)sizeof(gl), gv);
        int gw = ag_slen(gl) * 6;
        ag_text(FIN_CHART_X - gw - 4, gy - 3, gl, AG_MUTED);
    }

    /* Vertical year grid ticks */
    int yr_step = (fin_years <= 10) ? 2 : (fin_years <= 25) ? 5 : 10;
    for (int yr = 0; yr <= fin_years; yr += yr_step) {
        int gx = FIN_CHART_X + (yr * (FIN_CHART_W - 1)) / fin_years;
        if (yr > 0 && yr < fin_years) ag_rect(gx, FIN_CHART_Y + 1, 1, FIN_CHART_H - 2, 0x141d2fu);
        char yl[8];
        yl[0] = 0;
        str_append_i64(yl, (int)sizeof(yl), yr);
        str_append_char(yl, (int)sizeof(yl), 'Y');
        int yw = ag_slen(yl) * 6;
        int lx = ag_clamp(gx - yw / 2, FIN_CHART_X, FIN_CHART_X + FIN_CHART_W - yw);
        ag_text(lx, FIN_CHART_Y + FIN_CHART_H + 3, yl, AG_MUTED);
    }

    /* Active cursor pixel X */
    int cursor_px = (total_mon > 0) ? (cur_m * (FIN_CHART_W - 1)) / total_mon : 0;
    int y_bot = FIN_CHART_Y + FIN_CHART_H - 1;
    int y_init_line = fin_val_to_y(init_prin, y_max);

    /* Render stacked area: Initial Principal (blue) + Contributions (cyan) + Interest (emerald) */
    int prev_yt = -1, prev_yc = -1, prev_yl = -1, prev_yh = -1;
    for (int px = 1; px < FIN_CHART_W - 1; ++px) {
        vu_i64 vt = fin_sample_series(sm->mon_total, total_mon, px, FIN_CHART_W);
        vu_i64 vc = fin_sample_series(sm->mon_contrib, total_mon, px, FIN_CHART_W);
        int yt = fin_val_to_y(vt, y_max);
        int yc = fin_val_to_y(vc, y_max);
        int yi = ag_max(y_init_line, yc);
        int sx = FIN_CHART_X + px;
        int dim = (px > cursor_px) ? 1 : 0;

        /* Interest layer (top) */
        if (yt < yc) {
            unsigned ic = dim ? ag_blend(AG_WELL, COL_EMERALD, 55) : ag_blend(0x0f5132u, COL_EMERALD, 185);
            ag_rect(sx, yt, 1, yc - yt, ic);
        }
        /* Monthly contributions layer (middle) */
        if (yc < yi) {
            unsigned cc = dim ? ag_blend(AG_WELL, COL_CYAN_DIM, 55) : COL_CYAN_DIM;
            ag_rect(sx, yc, 1, yi - yc, cc);
        }
        /* Initial principal layer (bottom) */
        if (yi < y_bot) {
            unsigned pc = dim ? ag_blend(AG_WELL, COL_BLUE, 55) : COL_BLUE;
            ag_rect(sx, yi, 1, y_bot - yi, pc);
        }

        /* Crisp boundary curves */
        if (prev_yt >= 0) {
            ag_line(sx - 1, prev_yc, sx, yc, dim ? 0x1e4e6bu : COL_CYAN_HI);
            ag_line(sx - 1, prev_yt, sx, yt, dim ? 0x1e6b3eu : COL_EMERALD_HI);
        }
        prev_yt = yt;
        prev_yc = yc;

        /* Optional -2% / +2% scenario comparison curves */
        if (fin_compare) {
            vu_i64 vl = fin_sample_series(sm->mon_low, total_mon, px, FIN_CHART_W);
            vu_i64 vh = fin_sample_series(sm->mon_high, total_mon, px, FIN_CHART_W);
            int yl = fin_val_to_y(vl, y_max);
            int yh = fin_val_to_y(vh, y_max);
            if (prev_yl >= 0 && ((px & 3) < 2)) {
                ag_line(sx - 1, prev_yl, sx, yl, COL_GOLD);
                ag_line(sx - 1, prev_yh, sx, yh, COL_VIOLET_HI);
            }
            prev_yl = yl;
            prev_yh = yh;
        }
    }

    /* Scenario tags near right edge */
    if (fin_compare) {
        int yh_end = fin_val_to_y(sm->mon_high[total_mon], y_max);
        int yl_end = fin_val_to_y(sm->mon_low[total_mon], y_max);
        ag_text(FIN_CHART_X + FIN_CHART_W - 22, ag_clamp(yh_end - 8, FIN_CHART_Y + 3, y_bot - 10), "+2%", COL_VIOLET_HI);
        ag_text(FIN_CHART_X + FIN_CHART_W - 22, ag_clamp(yl_end + 3, FIN_CHART_Y + 12, y_bot - 8), "-2%", COL_GOLD);
    }

    /* Inspection cursor line & year callout */
    int cx_screen = FIN_CHART_X + ag_clamp(cursor_px, 1, FIN_CHART_W - 2);
    int cy_tot = fin_val_to_y(sm->mon_total[cur_m], y_max);
    int cy_con = fin_val_to_y(sm->mon_contrib[cur_m], y_max);
    if (cur_m < total_mon) {
        draw_dashed_vline(cx_screen, FIN_CHART_Y + 2, y_bot - 1, 0xffffffu, 3, 2);
    }
    ag_fill_circle(cx_screen, cy_tot, 3, COL_EMERALD_HI);
    ag_fill_circle(cx_screen, cy_con, 2, COL_CYAN_HI);

    /* Compact callout pill inside top-left of chart */
    char pill[36];
    pill[0] = 0;
    str_append(pill, (int)sizeof(pill), "YR ");
    str_append_i64(pill, (int)sizeof(pill), cur_m / 12);
    if ((cur_m % 12) != 0) {
        str_append_char(pill, (int)sizeof(pill), '.');
        str_append_i64(pill, (int)sizeof(pill), ((cur_m % 12) * 10) / 12);
    }
    str_append(pill, (int)sizeof(pill), ": ");
    str_append_money(pill, (int)sizeof(pill), sm->mon_total[cur_m]);
    int pw = ag_slen(pill) * 6 + 10;
    ag_panel(FIN_CHART_X + 6, FIN_CHART_Y + 5, pw, 15, 0x0d1524u, COL_EMERALD);
    ag_text(FIN_CHART_X + 11, FIN_CHART_Y + 9, pill, COL_EMERALD_HI);

    /* Legend strip (y = 248) */
    int ly = 249;
    ag_rect(14, ly + 1, 7, 6, COL_BLUE);
    ag_text(24, ly, "INIT", AG_MUTED);
    ag_rect(58, ly + 1, 7, 6, COL_CYAN_DIM);
    ag_text(68, ly, "CONTRIB", COL_CYAN_HI);
    ag_rect(120, ly + 1, 7, 6, COL_EMERALD);
    ag_text(130, ly, "INTEREST", COL_EMERALD_HI);
    if (fin_compare) {
        ag_rect(190, ly + 3, 9, 2, COL_VIOLET_HI);
        ag_text(202, ly, "+2%", COL_VIOLET_HI);
        ag_rect(228, ly + 3, 9, 2, COL_GOLD);
        ag_text(240, ly, "-2%", COL_GOLD);
    }
    ag_text(286, ly, "CLICK CHART: INSPECT", AG_MUTED);

    /* --- Bottom 3 KPI Projection Cards (y = 261..322) --- */
    vu_i64 tot = sm->mon_total[cur_m];
    vu_i64 con = sm->mon_contrib[cur_m];
    vu_i64 gain = tot - con;
    if (gain < 0) gain = 0;

    /* Card 1: Exact Total Projection */
    ag_panel(14, 261, 144, 59, AG_PANEL, COL_EMERALD);
    ag_text(20, 267, cur_m == total_mon ? "EXACT PROJECTION" : "AT SELECTED YEAR", AG_MUTED);
    char tstr[24];
    tstr[0] = 0;
    str_append_money(tstr, (int)sizeof(tstr), tot);
    int tscale = (ag_slen(tstr) <= 10) ? 2 : 1;
    ag_text_s(20, tscale == 2 ? 280 : 284, tstr, COL_EMERALD_HI, tscale);

    char mstr[24];
    mstr[0] = 0;
    str_append(mstr, (int)sizeof(mstr), "MULT: ");
    if (con > 0) {
        vu_i64 mult_e2 = (tot * 100LL + con / 2LL) / con;
        str_append_fixed(mstr, (int)sizeof(mstr), mult_e2, 2, 0);
        str_append_char(mstr, (int)sizeof(mstr), 'x');
    } else {
        str_append(mstr, (int)sizeof(mstr), "1.00x");
    }
    ag_text(20, 305, mstr, AG_TEXT);

    /* Card 2: Total Principal Contributed */
    ag_panel(164, 261, 130, 59, AG_PANEL, AG_BORDER);
    ag_text(170, 267, "TOTAL PRINCIPAL", AG_MUTED);
    char cstr[24];
    cstr[0] = 0;
    str_append_money(cstr, (int)sizeof(cstr), con);
    ag_text(170, 282, cstr, COL_CYAN_HI);
    char istr[24];
    istr[0] = 0;
    str_append(istr, (int)sizeof(istr), "INIT ");
    str_append_money_short(istr, (int)sizeof(istr), init_prin);
    ag_text(170, 296, istr, COL_BLUE_HI);
    char psh[24];
    psh[0] = 0;
    str_append(psh, (int)sizeof(psh), "SHARE ");
    int prin_pct = (tot > 0) ? (int)((con * 1000LL + tot / 2LL) / tot) : 1000;
    str_append_fixed(psh, (int)sizeof(psh), prin_pct, 1, 0);
    str_append_char(psh, (int)sizeof(psh), '%');
    ag_text(170, 308, psh, AG_MUTED);

    /* Card 3: Compounded Interest Earned */
    ag_panel(300, 261, 130, 59, AG_PANEL, AG_BORDER);
    ag_text(306, 267, "COMPOUND INTEREST", AG_MUTED);
    char gstr[24];
    gstr[0] = 0;
    str_append_money(gstr, (int)sizeof(gstr), gain);
    ag_text(306, 282, gstr, COL_EMERALD_HI);
    char gsh[24];
    gsh[0] = 0;
    str_append(gsh, (int)sizeof(gsh), "GAIN ");
    int gain_pct = (tot > 0) ? (1000 - prin_pct) : 0;
    if (gain_pct < 0) gain_pct = 0;
    str_append_fixed(gsh, (int)sizeof(gsh), gain_pct, 1, 0);
    str_append(gsh, (int)sizeof(gsh), "% OF TOT");
    ag_text(306, 296, gsh, COL_GOLD);
    char roi[24];
    roi[0] = 0;
    str_append(roi, (int)sizeof(roi), "ROI +");
    if (con > 0) {
        vu_i64 roi_pct = (gain * 100LL + con / 2LL) / con;
        str_append_i64(roi, (int)sizeof(roi), roi_pct);
        str_append_char(roi, (int)sizeof(roi), '%');
    } else {
        str_append(roi, (int)sizeof(roi), "0%");
    }
    ag_text(306, 308, roi, AG_MUTED);

    /* Bottom composition bar splitting Init / Contrib / Interest */
    int bx = 14, by = 324, bw = 416, bh = 8;
    ag_panel(bx, by, bw, bh, AG_WELL, AG_BORDER);
    if (tot > 0) {
        int w_init = (int)((init_prin * (vu_i64)(bw - 2)) / tot);
        int w_con = (int)((con * (vu_i64)(bw - 2)) / tot);
        w_init = ag_clamp(w_init, 0, bw - 2);
        w_con = ag_clamp(w_con, w_init, bw - 2);
        if (w_init > 0) ag_rect(bx + 1, by + 1, w_init, bh - 2, COL_BLUE);
        if (w_con > w_init) ag_rect(bx + 1 + w_init, by + 1, w_con - w_init, bh - 2, COL_CYAN);
        if (bw - 2 > w_con) ag_rect(bx + 1 + w_con, by + 1, (bw - 2) - w_con, bh - 2, COL_EMERALD);
    }
}

static void draw_lab3_panel(int clicked, int mx, int my) {
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    ag_text(ix, 62, "COMPOUND FINANCE", COL_EMERALD_HI);

    /* 4 Interactive Parameter Sliders */
    char vbuf[16];
    int was_end = (fin_cursor_mon >= fin_years * 12);

    vbuf[0] = 0;
    str_append_char(vbuf, (int)sizeof(vbuf), '$');
    str_append_i64(vbuf, (int)sizeof(vbuf), fin_principal_k);
    str_append_char(vbuf, (int)sizeof(vbuf), 'K');
    if (vs_slider_fmt(ix, 74, iw, 20, "PRINCIPAL", &fin_principal_k, 1, 100, vbuf,
                      COL_BLUE_HI, clicked, mx, my)) {
        fin_dirty_calc = 1;
    }

    vbuf[0] = 0;
    str_append_fixed(vbuf, (int)sizeof(vbuf), fin_rate_half * 5, 1, 0);
    str_append_char(vbuf, (int)sizeof(vbuf), '%');
    if (vs_slider_fmt(ix, 98, iw, 20, "RATE %/YR", &fin_rate_half, 1, 40, vbuf,
                      COL_EMERALD, clicked, mx, my)) {
        fin_dirty_calc = 1;
    }

    vbuf[0] = 0;
    str_append_i64(vbuf, (int)sizeof(vbuf), fin_years);
    str_append(vbuf, (int)sizeof(vbuf), " YR");
    if (vs_slider_fmt(ix, 122, iw, 20, "YEARS", &fin_years, 1, FIN_MAX_YEARS, vbuf,
                      COL_GOLD, clicked, mx, my)) {
        fin_dirty_calc = 1;
        if (was_end) fin_cursor_mon = fin_years * 12;
        else fin_cursor_mon = ag_clamp(fin_cursor_mon, 0, fin_years * 12);
    }

    vbuf[0] = 0;
    str_append_char(vbuf, (int)sizeof(vbuf), '$');
    str_append_i64(vbuf, (int)sizeof(vbuf), fin_monthly_50 * 50);
    if (vs_slider_fmt(ix, 146, iw, 20, "MONTHLY", &fin_monthly_50, 0, 40, vbuf,
                      COL_CYAN, clicked, mx, my)) {
        fin_dirty_calc = 1;
    }

    /* 3 Scenario Presets */
    for (int p = 0; p < 3; ++p) {
        int active = (fin_principal_k == fin_presets[p].principal_k &&
                      fin_rate_half == fin_presets[p].rate_half &&
                      fin_years == fin_presets[p].years &&
                      fin_monthly_50 == fin_presets[p].monthly_50);
        if (ag_button(ix + p * 60, 171, 58, 19, fin_presets[p].label,
                      active, COL_EMERALD, clicked, mx, my)) {
            fin_apply_preset(p);
        }
    }

    /* Sweep Play/Pause + Compare +-2% toggle */
    if (ag_button(ix, 194, 86, 19, fin_play ? "PAUSE" : "SWEEP",
                  fin_play, COL_CYAN, clicked, mx, my)) {
        if (!fin_play && fin_cursor_mon >= fin_years * 12) fin_cursor_mon = 0;
        fin_play = !fin_play;
    }
    if (ag_button(ix + 92, 194, 86, 19, fin_compare ? "CMP +-2%" : "CMP OFF",
                  fin_compare, COL_VIOLET, clicked, mx, my)) {
        fin_compare = !fin_compare;
    }

    /* Speed slider (controls animated timeline sweep rate) */
    vbuf[0] = 0;
    str_append_i64(vbuf, (int)sizeof(vbuf), sim_speed);
    str_append_char(vbuf, (int)sizeof(vbuf), 'x');
    vs_slider_fmt(ix, 217, iw, 18, "SPEED", &sim_speed, 1, 10, vbuf,
                  COL_EMERALD, clicked, mx, my);

    if (fin_dirty_calc) fin_recalc();
    int total_mon = fin_years * 12;

    /* Scenario Summary Card */
    ag_panel(ix, 239, iw, 67, AG_WELL, AG_BORDER);
    ag_text(ix + 6, 244, "SCENARIO SUMMARY", COL_EMERALD_HI);
    ag_rect(ix + 6, 253, iw - 12, 1, AG_BORDER);

    char b[28];
    /* Rule of 72 doubling time = 72 / rate */
    b[0] = 0;
    int r_tenths = fin_rate_half * 5;
    int dbl_e1 = (r_tenths > 0) ? (7200 + r_tenths / 2) / r_tenths : 999;
    str_append_fixed(b, (int)sizeof(b), dbl_e1, 1, 0);
    str_append(b, (int)sizeof(b), " YR");
    draw_kv_row(ix + 6, 258, iw - 12, "RULE 72", b, AG_TEXT);

    b[0] = 0; str_append_money_short(b, (int)sizeof(b), sm->mon_total[total_mon]);
    draw_kv_row(ix + 6, 270, iw - 12, "BASE", b, COL_EMERALD_HI);

    b[0] = 0; str_append_money_short(b, (int)sizeof(b), sm->mon_high[total_mon]);
    draw_kv_row(ix + 6, 282, iw - 12, "+2% SCEN", b, COL_VIOLET_HI);

    b[0] = 0; str_append_money_short(b, (int)sizeof(b), sm->mon_low[total_mon]);
    draw_kv_row(ix + 6, 294, iw - 12, "-2% SCEN", b, COL_GOLD);
}

/* =========================================================================
 * UNIFIED STUDIO RENDERER, BMP EXPORT & INPUT HANDLING
 * ========================================================================= */

static void render_active_viewport(void) {
    ag_rect(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, AG_WELL);
    if (cur_tab == 0) render_lab1_viewport();
    else if (cur_tab == 1) render_lab2_viewport();
    else render_lab3_viewport();
}

static long export_viewport_bmp(const char *fixed_path, char *saved_path, int saved_cap) {
    render_active_viewport();
    if (fixed_path) {
        long rc = ag_save_bmp_region(fixed_path, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
        if (saved_path) ag_scpy(saved_path, fixed_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibestats.bmp";
    long rc = ag_save_bmp_region(base, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibestats-");
            str_append_i64(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
            if (rc >= 0) {
                if (saved_path) ag_scpy(saved_path, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void trigger_interactive_export(void) {
    char saved[48];
    saved[0] = 0;
    long rc = export_viewport_bmp((const char *)0, saved, (int)sizeof(saved));
    if (rc >= 54) {
        char msg[64];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "SAVED ");
        const char *name = saved;
        for (int i = 0; saved[i]; ++i) {
            if (saved[i] == '/') name = saved + i + 1;
        }
        str_append(msg, (int)sizeof(msg), name);
        set_toast(msg, 2800u);
    } else {
        set_toast("BMP EXPORT FAILED", 2800u);
    }
}

static void reset_current_lab(void) {
    if (cur_tab == 0) {
        mc_reset();
        mc_play = 1;
        set_toast("RESET MONTE CARLO", 1400u);
    } else if (cur_tab == 1) {
        galton_p = 50;
        galton_dist = 0;
        galton_reset();
        galton_play = 1;
        set_toast("RESET GALTON BOARD", 1400u);
    } else {
        fin_reset();
        set_toast("RESET FINANCE LAB", 1400u);
    }
}

static int draw_control_panel_pass(int clicked, int mx, int my, int *do_export_out) {
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);

    int ix = PANEL_X + 6;
    const int tw[3] = { 57, 58, 57 };
    const int tx[3] = { ix, ix + 60, ix + 121 };
    const char *tlabels[3] = { "1:PI", "2:GALTON", "3:FIN" };
    const unsigned tcols[3] = { COL_CYAN, COL_VIOLET, COL_EMERALD };
    int tab_clicked = 0;
    for (int t = 0; t < 3; ++t) {
        if (ag_button(tx[t], 33, tw[t], 20, tlabels[t],
                      cur_tab == t, tcols[t], clicked, mx, my)) {
            cur_tab = t;
            tab_clicked = 1;
        }
    }
    ag_rect(ix, 56, PANEL_W - 12, 1, AG_BORDER);

    int sub_click = clicked && !tab_clicked;
    if (cur_tab == 0) draw_lab1_panel(sub_click, mx, my);
    else if (cur_tab == 1) draw_lab2_panel(sub_click, mx, my);
    else draw_lab3_panel(sub_click, mx, my);

    /* Bottom action buttons */
    if (ag_button(ix, 312, 104, 20, "SAVE BMP (S)", 0, COL_EMERALD, sub_click, mx, my)) {
        if (do_export_out) *do_export_out = 1;
    }
    if (ag_button(ix + 110, 312, 68, 20, "RESET", 0, COL_GOLD, sub_click, mx, my)) {
        reset_current_lab();
    }
    return clicked && ag_hit(mx, my, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
}

static void render_and_handle_ui(int clicked, int mx, int my) {
    if (clicked && ag_hit(mx, my, VIEW_X, VIEW_Y, VIEW_W, VIEW_H)) {
        if (cur_tab == 0) {
            mc_handle_viewport_click(mx, my);
        } else if (cur_tab == 1) {
            for (int i = 0; i < 12; ++i) galton_spawn_ball();
        } else {
            fin_handle_viewport_click(mx, my);
        }
    }

    ag_clear(AG_BG);

    int do_export = 0;
    if (draw_control_panel_pass(clicked, mx, my, &do_export)) {
        draw_control_panel_pass(0, 0, 0, (int *)0);
    }

    ag_frame(VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2, VIEW_H + 2, AG_BORDER2);
    if (do_export) {
        trigger_interactive_export();
    } else {
        render_active_viewport();
    }

    /* Top bar */
    long now_ms = vibe_clock_ms();
    int show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);

    const char *sub = (cur_tab == 0) ? "Monte Carlo Pi Lab" :
                      (cur_tab == 1) ? "Galton & Bell Curve" :
                                       "Compound Finance";

    char badge[32];
    badge[0] = 0;
    if (show_toast) {
        ag_scpy(badge, toast_msg, (int)sizeof(badge));
    } else if (cur_tab == 0) {
        str_append(badge, (int)sizeof(badge), "PI ");
        if (mc_total > 0) str_append_fixed(badge, (int)sizeof(badge), mc_estimate_pi_e5(), 4, 0);
        else str_append(badge, (int)sizeof(badge), "---");
    } else if (cur_tab == 1) {
        str_append(badge, (int)sizeof(badge), "N=");
        str_append_count_short(badge, (int)sizeof(badge), galton_total);
        str_append(badge, (int)sizeof(badge), galton_play ? " RUN" : " PAUSE");
    } else {
        if (fin_dirty_calc) fin_recalc();
        str_append_money_short(badge, (int)sizeof(badge), sm->mon_total[fin_years * 12]);
    }
    ag_topbar("VIBESTATS", sub, badge);

    /* Bottom status bar */
    const char *left_stat;
    if (show_toast) {
        left_stat = toast_msg;
    } else if (cur_tab == 0) {
        left_stat = "1-3:Labs Space:Play +/-:Speed Z:Zoom B:+1K R:Reset S:BMP Q:Quit";
    } else if (cur_tab == 1) {
        left_stat = "1-3:Labs Space:Play D:Curve []:Bias Click:Drop R:Reset S:BMP";
    } else {
        left_stat = "1-3:Labs Space:Sweep P:Preset C:Cmp+-2% Click:Inspect S:BMP";
    }

    char right_stat[28];
    right_stat[0] = 0;
    if (cur_tab == 0) {
        str_append(right_stat, (int)sizeof(right_stat), "N=");
        str_append_count_short(right_stat, (int)sizeof(right_stat), mc_total);
        str_append(right_stat, (int)sizeof(right_stat), " SPD ");
        str_append_i64(right_stat, (int)sizeof(right_stat), sim_speed);
        str_append_char(right_stat, (int)sizeof(right_stat), 'x');
    } else if (cur_tab == 1) {
        str_append(right_stat, (int)sizeof(right_stat), dist_names[galton_dist]);
        str_append(right_stat, (int)sizeof(right_stat), " P=");
        str_append_i64(right_stat, (int)sizeof(right_stat), galton_p);
        str_append_char(right_stat, (int)sizeof(right_stat), '%');
    } else {
        str_append_fixed(right_stat, (int)sizeof(right_stat), fin_rate_half * 5, 1, 0);
        str_append(right_stat, (int)sizeof(right_stat), "% ");
        str_append_i64(right_stat, (int)sizeof(right_stat), fin_years);
        str_append_char(right_stat, (int)sizeof(right_stat), 'Y');
    }
    ag_statusbar(left_stat, right_stat);
}

/* =========================================================================
 * ALLOCATION, CLI HELP, SELF-TEST & MAIN LOOP
 * ========================================================================= */

static int alloc_stats_buffers(int open_canvas) {
    if (!sm) {
        sm = (StatsMem *)vibe_alloc((unsigned)sizeof(StatsMem));
        if (!sm) return -VIBE_ENOMEM;
    }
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
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeStats - Probability, Monte Carlo & Finance Visualizer (640x360)\n"
        "Usage: vibestats [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Run 10,000 Monte Carlo Pi samples (3.05..3.25) & Galton\n"
        "               symmetry checks, save /home/user/vibestats-test.bmp, exit 0\n"
        "\n"
        "Interactive Labs & Controls:\n"
        "  1 / 2 / 3    Switch Lab: 1=Monte Carlo Pi, 2=Galton Board, 3=Finance\n"
        "  Space        Play / Pause simulation (or year sweep in Finance)\n"
        "  - / +        Adjust Speed (1x..10x)\n"
        "  r / s        Reset active lab / Export BMP (/home/user/vibestats.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int verify_viewport_nonblank(void) {
    int bright = 0, dark = 0;
    for (int y = 0; y < VIEW_H; ++y) {
        for (int x = 0; x < VIEW_W; ++x) {
            unsigned px = ag_getpx(VIEW_X + x, VIEW_Y + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 220) ++bright;
            if (lum <= 90) ++dark;
        }
    }
    return bright >= 300 && dark >= 2000;
}

static int run_self_test(void) {
    if (alloc_stats_buffers(0) < 0) {
        vibe_print("vibestats: FAIL alloc\n");
        return 1;
    }

    /* Deterministic high-quality PRNG seed for reproducible verification */
    rng_seed(&g_rng, 0x5649424553544154ULL);

    /* 1. Monte Carlo Pi: run 10,000 samples and verify 3.05 <= pi <= 3.25 */
    mc_reset();
    mc_throw_darts(10000);
    int pi_e5 = mc_estimate_pi_e5();
    if (mc_total != 10000ULL || pi_e5 < 305000 || pi_e5 > 325000) {
        vibe_print("vibestats: FAIL monte carlo pi\n");
        return 1;
    }

    /* 2. Galton Board: drop 4,000 balls through 12 peg rows at p=50% and verify symmetry */
    galton_p = 50;
    galton_dist = 0;
    galton_reset();
    galton_drop_instant(4000);
    if (galton_total != 4000ULL) {
        vibe_print("vibestats: FAIL galton count\n");
        return 1;
    }
    vu_u64 bin_sum = 0, left_sum = 0, right_sum = 0;
    for (int k = 0; k < GALTON_BINS; ++k) {
        bin_sum += galton_bins[k];
        if (k < 6) left_sum += galton_bins[k];
        else if (k > 6) right_sum += galton_bins[k];
    }
    int emp_mean_e3 = 0, emp_sd_e3 = 0, mode_bin = 0;
    compute_galton_stats(&emp_mean_e3, &emp_sd_e3, &mode_bin);
    int lr_diff = ag_abs((int)left_sum - (int)right_sum);
    vu_u64 center_mass = galton_bins[5] + galton_bins[6] + galton_bins[7];
    vu_u64 tail_mass = galton_bins[0] + galton_bins[1] + galton_bins[11] + galton_bins[12];
    if (bin_sum != 4000ULL ||
        emp_mean_e3 < 5650 || emp_mean_e3 > 6350 ||
        emp_sd_e3 < 1500 || emp_sd_e3 > 1980 ||
        mode_bin < 5 || mode_bin > 7 ||
        lr_diff > 280 || center_mass <= tail_mass * 8ULL) {
        vibe_print("vibestats: FAIL galton symmetry\n");
        return 1;
    }

    /* 3. Verify theoretical Gaussian, Binomial & Poisson math helpers */
    vu_i64 binom_e6[GALTON_BINS];
    vu_i64 poiss_e6[GALTON_BINS];
    compute_binomial_pmf_e6(binom_e6, 50);
    compute_poisson_pmf_e6(poiss_e6, 20);
    vu_i64 bsum = 0;
    for (int k = 0; k < GALTON_BINS; ++k) bsum += binom_e6[k];
    if (bsum < 999000LL || bsum > 1001000LL || binom_e6[6] < 224000LL || binom_e6[6] > 227000LL) {
        vibe_print("vibestats: FAIL binomial pmf\n");
        return 1;
    }
    if (poiss_e6[2] < 258000LL || poiss_e6[2] > 264000LL) {
        vibe_print("vibestats: FAIL poisson pmf\n");
        return 1;
    }
    vu_i64 gpeak = gaussian_pdf_e6(6000LL, 50);
    if (gpeak < 228000LL || gpeak > 233000LL) {
        vibe_print("vibestats: FAIL gaussian pdf\n");
        return 1;
    }

    /* 4. Verify Compound Growth math ($10K, 8.0%, 25Y, $500/mo -> ~$548,915) */
    fin_reset();
    fin_recalc();
    vu_i64 fin_tot = sm->mon_total[25 * 12];
    vu_i64 fin_con = sm->mon_contrib[25 * 12];
    if (fin_con != 160000LL || fin_tot < 546000LL || fin_tot > 552000LL ||
        sm->mon_high[25 * 12] <= fin_tot || sm->mon_low[25 * 12] >= fin_tot) {
        vibe_print("vibestats: FAIL compound finance\n");
        return 1;
    }

    /* 5. Render all 3 labs offscreen and verify non-blank contrast */
    cur_tab = 2;
    render_and_handle_ui(0, 0, 0);
    if (!verify_viewport_nonblank()) {
        vibe_print("vibestats: FAIL lab3 render\n");
        return 1;
    }

    cur_tab = 1;
    render_and_handle_ui(0, 0, 0);
    if (!verify_viewport_nonblank()) {
        vibe_print("vibestats: FAIL lab2 render\n");
        return 1;
    }

    cur_tab = 0;
    render_and_handle_ui(0, 0, 0);
    if (!verify_viewport_nonblank()) {
        vibe_print("vibestats: FAIL lab1 render\n");
        return 1;
    }

    /* 6. Export test BMP to /home/user/vibestats-test.bmp (idempotent if already present) */
    const char *out_path = "/home/user/vibestats-test.bmp";
    long rc = export_viewport_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2];
        hdr[0] = 0; hdr[1] = 0;
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibestats: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibestats: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibestats: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibestats: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_stats_buffers(1) < 0) {
        vibe_print("vibestats: unable to open 640x360 canvas\n");
        return 1;
    }

    long clk_seed = vibe_clock_ms();
    rng_seed(&g_rng, 0x5649424553544154ULL ^ (vu_u64)(clk_seed > 0 ? clk_seed : 1337));

    mc_reset();
    galton_reset();
    fin_reset();
    fin_recalc();

    /* Seed a few initial falling balls in Galton so switching to Tab 2 feels immediately alive */
    for (int i = 0; i < 6; ++i) galton_spawn_ball();

    static const int mc_rate[11] = { 0, 4, 12, 30, 75, 180, 400, 800, 1500, 3000, 6000 };

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k == '1') { cur_tab = 0; dirty = 1; }
            else if (k == '2') { cur_tab = 1; dirty = 1; }
            else if (k == '3') { cur_tab = 2; dirty = 1; }
            else if (k == 's' || k == 'S') {
                trigger_interactive_export();
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                reset_current_lab();
                dirty = 1;
            } else if (k == '-') {
                sim_speed = ag_clamp(sim_speed - 1, 1, 10);
                dirty = 1;
            } else if (k == '=' || k == '+') {
                sim_speed = ag_clamp(sim_speed + 1, 1, 10);
                dirty = 1;
            } else if (k == ' ') {
                if (cur_tab == 0) mc_play = !mc_play;
                else if (cur_tab == 1) galton_play = !galton_play;
                else {
                    if (!fin_play && fin_cursor_mon >= fin_years * 12) fin_cursor_mon = 0;
                    fin_play = !fin_play;
                }
                dirty = 1;
            } else if (cur_tab == 0) {
                if (k == 'z' || k == 'Z') { mc_zoom = !mc_zoom; dirty = 1; }
                else if (k == 'b' || k == 'B') { mc_throw_darts(1000); dirty = 1; }
            } else if (cur_tab == 1) {
                if (k == 'd' || k == 'D') { galton_dist = (galton_dist + 1) % 3; dirty = 1; }
                else if (k == '[') {
                    galton_p = ag_clamp(galton_p - 5, 15, 85);
                    galton_reset();
                    dirty = 1;
                } else if (k == ']') {
                    galton_p = ag_clamp(galton_p + 5, 15, 85);
                    galton_reset();
                    dirty = 1;
                } else if (k == 'b' || k == 'B') {
                    galton_drop_instant(100);
                    dirty = 1;
                }
            } else if (cur_tab == 2) {
                if (k == 'c' || k == 'C') { fin_compare = !fin_compare; dirty = 1; }
                else if (k == 'p' || k == 'P') {
                    int next = 1;
                    for (int p = 0; p < 3; ++p) {
                        if (fin_principal_k == fin_presets[p].principal_k &&
                            fin_rate_half == fin_presets[p].rate_half &&
                            fin_years == fin_presets[p].years &&
                            fin_monthly_50 == fin_presets[p].monthly_50) {
                            next = (p + 1) % 3;
                            break;
                        }
                    }
                    fin_apply_preset(next);
                    dirty = 1;
                }
            }
        }
        if (!running) break;

        /* Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long x = vibe_mouse_x();
            long y = vibe_mouse_y();
            if (x < 0 || y < 0) break;
            mx = (int)x;
            my = (int)y;
            clicked = 1;
            dirty = 1;
        }

        /* Advance active simulation */
        int animating = 0;
        if (cur_tab == 0) {
            if (mc_play && mc_total < MC_MAX_DARTS) {
                mc_throw_darts(mc_rate[ag_clamp(sim_speed, 1, 10)]);
                animating = 1;
                dirty = 1;
            }
            if (mc_ping_ttl > 0) {
                --mc_ping_ttl;
                animating = 1;
                dirty = 1;
            }
        } else if (cur_tab == 1) {
            if (galton_play) {
                galton_step();
                animating = 1;
                dirty = 1;
            }
        } else {
            if (fin_play) {
                int max_m = fin_years * 12;
                fin_sweep_acc += sim_speed;
                while (fin_sweep_acc >= 2 && fin_cursor_mon < max_m) {
                    fin_sweep_acc -= 2;
                    ++fin_cursor_mon;
                }
                if (fin_cursor_mon >= max_m) {
                    fin_cursor_mon = max_m;
                    fin_play = 0;
                }
                animating = 1;
                dirty = 1;
            }
        }

        /* Expire toast cleanly */
        if (toast_msg[0] != 0) {
            long now = vibe_clock_ms();
            if (now >= 0 && (int)((unsigned)now - toast_until) >= 0) {
                toast_msg[0] = 0;
                dirty = 1;
            }
        }

        if (dirty) {
            render_and_handle_ui(clicked, mx, my);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(animating ? 16u : 25u);
    }

    return 0;
}
