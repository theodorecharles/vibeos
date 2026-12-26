/* VibeDSP — Interactive Digital Signal Processing & Biquad/FIR Filter Design Lab
 * Native freestanding x86-64 ELF64 graphical studio for VibeOS (640x360).
 * Pure integer fixed-point math (Q12 signal / Q16 biquad coefficients, ZERO FPU,
 * ZERO host libc):
 *   - Real 2nd-order IIR Biquad (Low-Pass, High-Pass, Band-Pass, Notch) via exact
 *     bilinear transform + Moving-Average FIR filter (2..18 taps)
 *   - 4 Synchronized Live Engineering Plots (2x2 Dashboard OR Full-Focus 1..4):
 *       1. Bode Magnitude Response (dB vs Hz, 0..4000 Hz) w/ -3 dB crosshair & peak
 *       2. Time-Domain Input vs Filtered Scope (Multi-Tone, Square, Chirp, Noisy)
 *       3. Impulse h[n] & Step s[n] Response w/ ringing & overshoot telemetry
 *       4. Z-Plane Pole-Zero Unit Circle w/ interactive pole click & stability badge
 *   - Live 8-bit PCM WAV (/home/user/filtered.wav), 24-bit BMP (/home/user/vibedsp.bmp),
 *     and real-time PCM audio audition via VibeOS audio mixer. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Core DSP Constants --- */
#define DSP_FS          8000      /* Sample rate: 8000 Hz (Nyquist = 4000 Hz) */
#define DSP_NYQ         4000
#define DSP_FC_MIN      200
#define DSP_FC_MAX      3600
#define DSP_Q_MIN       50        /* Q = 0.50 (stored as Q * 100) */
#define DSP_Q_MAX       800       /* Q = 8.00 (stored as Q * 100) */
#define DSP_FIR_MIN     2
#define DSP_FIR_MAX     18

/* Q12 signal fixed-point (1.0 = 4096) & Q16 coefficient fixed-point (1.0 = 65536) */
#define Q12_SHIFT       12
#define Q12_ONE         4096
#define Q16_SHIFT       16
#define Q16_ONE         65536
#define Q20_GUARD       8         /* 8 extra fractional bits in IIR state recursion */

#define BODE_N          401       /* 0..4000 Hz in exact 10 Hz steps */
#define BODE_DB_TOP     240       /* +24.0 dB (tenths of dB) */
#define BODE_DB_BOT     (-480)    /* -48.0 dB (tenths of dB) */

#define SCOPE_WIN       256       /* Visible time-domain window (32.0 ms @ 8 kHz) */
#define SCOPE_WARMUP    128       /* Settling lead-in samples before display window */
#define IMP_LEN         80        /* Impulse & step response length (10.0 ms) */
#define WAV_SAMPLES     8000u     /* 1.00 s WAV export @ 8000 Hz */
#define AUD_SAMPLES     4000u     /* 0.50 s PCM audio audition burst */

/* --- Studio Palette --- */
#define COL_WELL_DARK   0x070b12u
#define COL_GRID_MINOR  0x131e2eu
#define COL_GRID_MAJOR  0x1d2e45u
#define COL_GRID_AXIS   0x314a6bu
#define COL_BODE_LINE   0x38bdf8u
#define COL_BODE_FILL   0x0d2b40u
#define COL_BODE_M3DB   0xf59e0bu
#define COL_BODE_PEAK   0xc084fcu
#define COL_SCOPE_IN    0xc47e18u
#define COL_SCOPE_OUT   0x22e8ffu
#define COL_SCOPE_CORE  0xbff8ffu
#define COL_IMP_STEM    0xf59e0bu
#define COL_IMP_DOT     0xfde047u
#define COL_STEP_LINE   0x22c55eu
#define COL_STEP_FILL   0x0c2b1cu
#define COL_ZERO        0x38bdf8u
#define COL_POLE        0xf43f5eu
#define COL_POLE_MARG   0xf59e0bu
#define COL_ROC_IN      0x0c1724u
#define COL_UNIT_RING   0x4c688cu

/* --- Studio Layout (640x360) --- */
#define WS_X            6
#define WS_Y            26
#define WS_W            458
#define WS_H            314
#define QUAD_GAP        4
#define QUAD_W          227       /* 227 + 4 + 227 = 458 */
#define QUAD_H          155       /* 155 + 4 + 155 = 314 */

#define RACK_X          468
#define RACK_Y          26
#define RACK_W          166
#define RACK_H          314
#define RACK_IX         472
#define RACK_IW         158

/* --- Enumerations --- */
enum {
    FILT_LPF    = 0,
    FILT_HPF    = 1,
    FILT_BPF    = 2,
    FILT_NOTCH  = 3,
    FILT_MA_FIR = 4,
    FILT_COUNT  = 5
};

enum {
    SIG_MULTITONE = 0,
    SIG_SQUARE    = 1,
    SIG_CHIRP     = 2,
    SIG_NOISY     = 3,
    SIG_COUNT     = 4
};

enum {
    VIEW_QUAD   = 0,
    VIEW_BODE   = 1,
    VIEW_SCOPE  = 2,
    VIEW_IMP    = 3,
    VIEW_ZPLANE = 4
};

enum {
    STAB_STABLE   = 0,
    STAB_MARGINAL = 1,
    STAB_UNSTABLE = 2
};

/* --- Exact Quarter-Wave Sine Table in Q16 (129 entries: 0..pi/2) --- */
static const int dsp_sin_q16_tab[129] = {
        0,   804,  1608,  2412,  3216,  4019,  4821,  5623,
     6424,  7224,  8022,  8820,  9616, 10411, 11204, 11996,
    12785, 13573, 14359, 15143, 15924, 16703, 17479, 18253,
    19024, 19792, 20557, 21320, 22078, 22834, 23586, 24335,
    25080, 25821, 26558, 27291, 28020, 28745, 29466, 30182,
    30893, 31600, 32303, 33000, 33692, 34380, 35062, 35738,
    36410, 37076, 37736, 38391, 39040, 39683, 40320, 40951,
    41576, 42194, 42806, 43412, 44011, 44604, 45190, 45769,
    46341, 46906, 47464, 48015, 48559, 49095, 49624, 50146,
    50660, 51166, 51665, 52156, 52639, 53114, 53581, 54040,
    54491, 54934, 55368, 55794, 56212, 56621, 57022, 57414,
    57798, 58172, 58538, 58896, 59244, 59583, 59914, 60235,
    60547, 60851, 61145, 61429, 61705, 61971, 62228, 62476,
    62714, 62943, 63162, 63372, 63572, 63763, 63944, 64115,
    64277, 64429, 64571, 64704, 64827, 64940, 65043, 65137,
    65220, 65294, 65358, 65413, 65457, 65492, 65516, 65531,
    65536
};

/* --- Exact log2(1 + i/64) Table in Q12 (65 entries) --- */
static const int dsp_log2_q12_tab[65] = {
       0,   92,  182,  271,  358,  445,  530,  613,
     696,  778,  858,  937, 1016, 1093, 1169, 1244,
    1319, 1392, 1465, 1536, 1607, 1677, 1746, 1814,
    1882, 1949, 2015, 2080, 2145, 2208, 2272, 2334,
    2396, 2457, 2518, 2578, 2637, 2696, 2754, 2812,
    2869, 2926, 2982, 3037, 3092, 3146, 3200, 3254,
    3307, 3359, 3412, 3463, 3514, 3565, 3615, 3665,
    3715, 3764, 3812, 3861, 3908, 3956, 4003, 4050,
    4096
};

static const char *const g_filt_short[FILT_COUNT] = {
    "LPF", "HPF", "BPF", "NOTCH", "MA-FIR"
};

static const char *const g_filt_name[FILT_COUNT] = {
    "2nd-Order Low-Pass",
    "2nd-Order High-Pass",
    "2nd-Order Band-Pass",
    "2nd-Order Notch",
    "Moving-Average FIR"
};

static const char *const g_sig_short[SIG_COUNT] = {
    "SINE+", "SQUARE", "CHIRP", "NOISY"
};

static const char *const g_sig_name[SIG_COUNT] = {
    "Multi-Tone Sine",
    "320Hz Square Wave",
    "200-3600Hz Chirp",
    "250Hz + White Noise"
};

/* --- Complex Root & Filter State Structures --- */
typedef struct {
    int re; /* Q12 (-4096..+4096 = -1.0..+1.0) */
    int im; /* Q12 */
} ComplexQ12;

typedef struct {
    /* Direct Form I biquad state in Q20 (Q12 << Q20_GUARD) */
    vu_i64 x1, x2;
    vu_i64 y1, y2;
    /* Moving-Average FIR circular buffer in Q12 */
    int fir_buf[DSP_FIR_MAX];
    int fir_pos;
    vu_i64 fir_sum;
} FilterState;

typedef struct {
    /* Interactive parameters */
    int filt_type;
    int fc_hz;         /* 200..3600 Hz */
    int q_x100;        /* 50..800 => Q = 0.50..8.00 */
    int fir_taps;      /* 2..18 (synced with fc_hz in MA-FIR mode) */
    int sig_type;
    int view_mode;     /* 0 = 2x2 quad, 1..4 = full focus */
    int paused;
    unsigned anim_tick;

    /* Normalized Q16 biquad coefficients (a0 = Q16_ONE) */
    int b0, b1, b2;
    int a1, a2;

    /* Z-plane poles & zeros in Q12 */
    ComplexQ12 poles[2];
    int num_poles;
    int origin_pole_mult; /* > 0 for FIR poles at z = 0 */
    ComplexQ12 zeros[DSP_FIR_MAX];
    int num_zeros;
    int max_pole_r_q12;
    int pole_angle_deg;
    int stability;

    /* Computed Bode magnitude response in tenths of dB */
    int bode_db10[BODE_N];
    int peak_db10;
    int peak_hz;
    int min_db10;
    int min_hz;
    int m3db_hz;       /* Actual -3.0 dB crossing (or center/edge for BPF/Notch) */
    int bw_hz;         /* -3.0 dB bandwidth for BPF / Notch */
    int has_m3db;

    /* Computed Impulse & Step responses in Q12 */
    int imp_q12[IMP_LEN];
    int step_q12[IMP_LEN];
    int overshoot_pct;
    int settle_samp;
    int peak_imp_q12;
    int peak_step_q12;

    /* Live Time-Domain Scope buffers in Q12 */
    int scope_in[SCOPE_WIN];
    int scope_out[SCOPE_WIN];
    int rms_in_q12;
    int rms_out_q12;
    int scope_gain_db10;

    /* Dynamic scratch buffers for WAV / Audio */
    unsigned char *wav_pcm;
    short *aud_pcm;

    /* UI feedback & pending actions */
    int pending_bmp;
    char toast[56];
    unsigned toast_until_ms;
    char status_msg[84];
} DspLab;

static DspLab g_dsp;

/* --- Pure Integer Math Primitives --- */

static vu_u64 dsp_isqrt64(vu_u64 n) {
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

static int dsp_sin_q16(int ang) {
    unsigned a = (unsigned)ang & 65535u;
    unsigned quad = a >> 14;
    unsigned q = a & 16383u;
    if (quad & 1u) q = 16384u - q;
    unsigned idx = q >> 7;
    unsigned frac = q & 127u;
    int v;
    if (idx >= 128u) {
        v = dsp_sin_q16_tab[128];
    } else {
        int y0 = dsp_sin_q16_tab[idx];
        int y1 = dsp_sin_q16_tab[idx + 1u];
        v = y0 + (((y1 - y0) * (int)frac + 64) >> 7);
    }
    return (quad >= 2u) ? -v : v;
}

static int dsp_cos_q16(int ang) {
    return dsp_sin_q16(ang + 16384);
}

static vu_i64 dsp_log2_q12(vu_u64 x) {
    if (x <= 1ULL) return 0LL;
    int msb = 0;
    vu_u64 t = x;
    while (t > 1ULL) {
        t >>= 1;
        ++msb;
    }
    unsigned frac12;
    if (msb >= 12) {
        frac12 = (unsigned)((x >> (msb - 12)) & 4095ULL);
    } else {
        frac12 = (unsigned)((x << (12 - msb)) & 4095ULL);
    }
    unsigned idx = frac12 >> 6;
    unsigned rem = frac12 & 63u;
    int l0 = dsp_log2_q12_tab[idx];
    int l1 = dsp_log2_q12_tab[idx + 1u];
    int fl = l0 + (((l1 - l0) * (int)rem + 32) >> 6);
    return (vu_i64)msb * 4096LL + (vu_i64)fl;
}

/* Convert ratio num_sq / den_sq to tenths of dB: 100 * log10(num_sq / den_sq). */
static int dsp_ratio_sq_to_db10(vu_u64 num_sq, vu_u64 den_sq) {
    if (den_sq == 0ULL) return 300;
    if (num_sq == 0ULL) return -600;
    vu_i64 diff = dsp_log2_q12(num_sq) - dsp_log2_q12(den_sq);
    /* 100 * log10(2) = 30.103 -> (diff * 30103) / (4096 * 1000) */
    vu_i64 prod = diff * 30103LL;
    vu_i64 db10;
    if (prod >= 0LL) db10 = (prod + 2048000LL) / 4096000LL;
    else db10 = -((-prod + 2048000LL) / 4096000LL);
    return ag_clamp((int)db10, -600, 300);
}

/* Integer atan2 in degrees (-180..+180), accurate to < 0.3 deg. */
static int dsp_atan2_deg(int y, int x) {
    if (x == 0 && y == 0) return 0;
    int ax = ag_abs(x), ay = ag_abs(y);
    int deg;
    if (ax >= ay) {
        vu_i64 num = (vu_i64)ay * 45LL * (vu_i64)ax +
                     (vu_i64)ay * 16LL * (vu_i64)(ax - ay);
        vu_i64 den = (vu_i64)ax * (vu_i64)ax;
        deg = (den > 0LL) ? (int)((num + den / 2LL) / den) : 0;
    } else {
        vu_i64 num = (vu_i64)ax * 45LL * (vu_i64)ay +
                     (vu_i64)ax * 16LL * (vu_i64)(ay - ax);
        vu_i64 den = (vu_i64)ay * (vu_i64)ay;
        deg = 90 - ((den > 0LL) ? (int)((num + den / 2LL) / den) : 0);
    }
    if (x < 0) deg = 180 - deg;
    if (y < 0) deg = -deg;
    return deg;
}

static int dsp_div_round_i64(vu_i64 num, vu_i64 den) {
    if (den == 0LL) return 0;
    if (den < 0LL) { num = -num; den = -den; }
    if (num >= 0LL) return (int)((num + den / 2LL) / den);
    return -(int)((-num + den / 2LL) / den);
}

/* --- Small String Formatting Helpers --- */

static void s_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n + 1 < cap) dst[n++] = src[i++];
    if (cap > 0) dst[n] = 0;
}

static void s_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    s_cat(dst, cap, tmp);
}

/* Format tenths with optional sign, e.g., -35 -> "-3.5", +55 -> "+5.5". */
static void s_cat_tenths(char *dst, int cap, int v10, int show_plus) {
    if (v10 < 0) {
        s_cat(dst, cap, "-");
        v10 = -v10;
    } else if (show_plus) {
        s_cat(dst, cap, "+");
    }
    s_cat_int(dst, cap, v10 / 10);
    s_cat(dst, cap, ".");
    s_cat_int(dst, cap, v10 % 10);
}

/* Format hundredths, e.g. 180 -> "1.80". */
static void s_cat_x100(char *dst, int cap, int v100) {
    if (v100 < 0) {
        s_cat(dst, cap, "-");
        v100 = -v100;
    }
    int whole = v100 / 100;
    int frac = v100 % 100;
    s_cat_int(dst, cap, whole);
    s_cat(dst, cap, ".");
    if (frac < 10) s_cat(dst, cap, "0");
    s_cat_int(dst, cap, frac);
}

/* Format Q16 or Q12 value as fixed 3-decimal signed number, e.g. "-1.142". */
static void s_cat_fixed3(char *dst, int cap, int val, int one, int pad_plus) {
    int neg = 0;
    vu_i64 v = (vu_i64)val;
    if (v < 0LL) { neg = 1; v = -v; }
    int milli = (int)((v * 1000LL + (vu_i64)(one / 2)) / (vu_i64)one);
    if (neg) s_cat(dst, cap, "-");
    else if (pad_plus) s_cat(dst, cap, " ");
    s_cat_int(dst, cap, milli / 1000);
    s_cat(dst, cap, ".");
    int f = milli % 1000;
    if (f < 100) s_cat(dst, cap, "0");
    if (f < 10) s_cat(dst, cap, "0");
    s_cat_int(dst, cap, f);
}

static void dsp_set_toast(const char *msg, unsigned now_ms, unsigned dur_ms) {
    ag_scpy(g_dsp.toast, msg, (int)sizeof(g_dsp.toast));
    g_dsp.toast_until_ms = now_ms + dur_ms;
}

/* --- Clipped Drawing Helpers (zero bleed outside plot viewport) --- */

typedef struct {
    int x0, y0, x1, y1; /* inclusive bounds */
} ClipRect;

static void clip_px(const ClipRect *c, int x, int y, unsigned rgb) {
    if (x >= c->x0 && x <= c->x1 && y >= c->y0 && y <= c->y1) {
        ag_px(x, y, rgb);
    }
}

static void clip_px_a(const ClipRect *c, int x, int y, unsigned rgb, int a) {
    if (x >= c->x0 && x <= c->x1 && y >= c->y0 && y <= c->y1) {
        ag_px_a(x, y, rgb, a);
    }
}

static void clip_line(const ClipRect *c, int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        clip_px(c, x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void clip_line_a(const ClipRect *c, int x0, int y0, int x1, int y1,
                        unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        clip_px_a(c, x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void clip_hline_dash(const ClipRect *c, int x0, int x1, int y,
                            unsigned rgb, int on_len, int off_len) {
    if (y < c->y0 || y > c->y1) return;
    int period = on_len + off_len;
    if (period <= 0) return;
    int xa = ag_max(x0, c->x0);
    int xb = ag_min(x1, c->x1);
    for (int x = xa; x <= xb; ++x) {
        if (((x - x0) % period) < on_len) ag_px(x, y, rgb);
    }
}

static void clip_vline_dash(const ClipRect *c, int x, int y0, int y1,
                            unsigned rgb, int on_len, int off_len) {
    if (x < c->x0 || x > c->x1) return;
    int period = on_len + off_len;
    if (period <= 0) return;
    int ya = ag_max(y0, c->y0);
    int yb = ag_min(y1, c->y1);
    for (int y = ya; y <= yb; ++y) {
        if (((y - y0) % period) < on_len) ag_px(x, y, rgb);
    }
}

static void clip_circle(const ClipRect *c, int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { clip_px(c, cx, cy, rgb); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        clip_px(c, cx + x, cy + y, rgb); clip_px(c, cx + y, cy + x, rgb);
        clip_px(c, cx - y, cy + x, rgb); clip_px(c, cx - x, cy + y, rgb);
        clip_px(c, cx - x, cy - y, rgb); clip_px(c, cx - y, cy - x, rgb);
        clip_px(c, cx + y, cy - x, rgb); clip_px(c, cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void clip_fill_circle(const ClipRect *c, int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { clip_px(c, cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < c->y0 || y > c->y1) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, c->x0);
        int x1 = ag_min(cx + dx, c->x1);
        for (int x = x0; x <= x1; ++x) ag_px(x, y, rgb);
    }
}

static void clip_cross(const ClipRect *c, int cx, int cy, int r, unsigned rgb) {
    clip_line(c, cx - r, cy - r, cx + r, cy + r, rgb);
    clip_line(c, cx - r, cy + r, cx + r, cy - r, rgb);
    clip_line(c, cx - r + 1, cy - r, cx + r, cy + r - 1, rgb);
    clip_line(c, cx - r, cy + r - 1, cx + r - 1, cy - r, rgb);
}

/* --- Digital Filter Design & Fixed-Point Engine --- */

static void filter_state_reset(FilterState *st) {
    vu_memset(st, 0, sizeof(*st));
}

/* Map fc (200..3600 Hz) to exact -3 dB Moving-Average tap length (2..18):
 * f_{-3dB} ~= 0.443 * Fs / N => N ~= 3544 / fc. */
static int fir_taps_from_fc(int fc_hz) {
    if (fc_hz <= 0) return DSP_FIR_MAX;
    int n = (3544 + fc_hz / 2) / fc_hz;
    return ag_clamp(n, DSP_FIR_MIN, DSP_FIR_MAX);
}

static int fir_fc_from_taps(int taps) {
    taps = ag_clamp(taps, DSP_FIR_MIN, DSP_FIR_MAX);
    int fc = (3544 + taps / 2) / taps;
    return ag_clamp(fc, DSP_FC_MIN, DSP_FC_MAX);
}

/* Run one sample (Q12 in, Q12 out) through the currently designed filter. */
static int dsp_filter_sample(FilterState *st, int x_q12) {
    if (g_dsp.filt_type == FILT_MA_FIR) {
        int n = ag_clamp(g_dsp.fir_taps, DSP_FIR_MIN, DSP_FIR_MAX);
        st->fir_sum -= (vu_i64)st->fir_buf[st->fir_pos];
        st->fir_buf[st->fir_pos] = x_q12;
        st->fir_sum += (vu_i64)x_q12;
        st->fir_pos++;
        if (st->fir_pos >= n) st->fir_pos = 0;
        return dsp_div_round_i64(st->fir_sum, (vu_i64)n);
    }

    /* Direct Form I 2nd-order IIR Biquad in Q20 internal state (Q16 coeffs) */
    vu_i64 x0 = (vu_i64)x_q12 << Q20_GUARD;
    vu_i64 acc = (vu_i64)g_dsp.b0 * x0
               + (vu_i64)g_dsp.b1 * st->x1
               + (vu_i64)g_dsp.b2 * st->x2
               - (vu_i64)g_dsp.a1 * st->y1
               - (vu_i64)g_dsp.a2 * st->y2;
    vu_i64 y0;
    if (acc >= 0LL) y0 = (acc + (Q16_ONE / 2)) >> Q16_SHIFT;
    else y0 = -(((-acc) + (Q16_ONE / 2)) >> Q16_SHIFT);

    /* Guard against runaway if ever forced near instability */
    vu_i64 lim = (vu_i64)(32 * Q12_ONE) << Q20_GUARD;
    if (y0 > lim) y0 = lim;
    if (y0 < -lim) y0 = -lim;

    st->x2 = st->x1;
    st->x1 = x0;
    st->y2 = st->y1;
    st->y1 = y0;

    if (y0 >= 0LL) return (int)((y0 + (1LL << (Q20_GUARD - 1))) >> Q20_GUARD);
    return -(int)(((-y0) + (1LL << (Q20_GUARD - 1))) >> Q20_GUARD);
}

/* Compute exact frequency response |H(e^{jw})| in tenths of dB at freq_hz. */
static int dsp_eval_bode_db10(int freq_hz) {
    int ang = (int)(((vu_i64)freq_hz * 65536LL + (DSP_FS / 2)) / DSP_FS);

    if (g_dsp.filt_type == FILT_MA_FIR) {
        int n = ag_clamp(g_dsp.fir_taps, DSP_FIR_MIN, DSP_FIR_MAX);
        vu_i64 nr = 0LL, ni = 0LL;
        for (int k = 0; k < n; ++k) {
            int ka = (ang * k) & 65535;
            nr += (vu_i64)dsp_cos_q16(ka);
            ni -= (vu_i64)dsp_sin_q16(ka);
        }
        /* Scale down slightly before squaring so sum fits comfortably */
        vu_i64 nr_s = nr >> 4;
        vu_i64 ni_s = ni >> 4;
        vu_u64 num_sq = (vu_u64)(nr_s * nr_s) + (vu_u64)(ni_s * ni_s);
        vu_i64 d = ((vu_i64)n * (vu_i64)Q16_ONE) >> 4;
        vu_u64 den_sq = (vu_u64)(d * d);
        return dsp_ratio_sq_to_db10(num_sq, den_sq);
    }

    int c1 = dsp_cos_q16(ang);
    int s1 = dsp_sin_q16(ang);
    int c2 = dsp_cos_q16(ang * 2);
    int s2 = dsp_sin_q16(ang * 2);

    vu_i64 nr = ((vu_i64)g_dsp.b0 * Q16_ONE + (vu_i64)g_dsp.b1 * c1 + (vu_i64)g_dsp.b2 * c2) >> 12;
    vu_i64 ni = (-(vu_i64)g_dsp.b1 * s1 - (vu_i64)g_dsp.b2 * s2) >> 12;
    vu_i64 dr = ((vu_i64)Q16_ONE * Q16_ONE + (vu_i64)g_dsp.a1 * c1 + (vu_i64)g_dsp.a2 * c2) >> 12;
    vu_i64 di = (-(vu_i64)g_dsp.a1 * s1 - (vu_i64)g_dsp.a2 * s2) >> 12;

    vu_u64 num_sq = (vu_u64)(nr * nr) + (vu_u64)(ni * ni);
    vu_u64 den_sq = (vu_u64)(dr * dr) + (vu_u64)(di * di);
    return dsp_ratio_sq_to_db10(num_sq, den_sq);
}

/* Solve quadratic A*z^2 + B*z + C = 0 (Q16 coeffs) into up to 2 Q12 roots. */
static void solve_quad_q12(vu_i64 A, vu_i64 B, vu_i64 C,
                           ComplexQ12 *r0, ComplexQ12 *r1) {
    if (A == 0LL) {
        r0->re = 0; r0->im = 0;
        r1->re = 0; r1->im = 0;
        return;
    }
    if (A < 0LL) { A = -A; B = -B; C = -C; }

    /* disc = B^2 - 4*A*C */
    vu_i64 disc = B * B - 4LL * A * C;
    vu_i64 twoA = 2LL * A;

    if (disc >= 0LL) {
        vu_i64 sq = (vu_i64)dsp_isqrt64((vu_u64)disc);
        r0->re = dsp_div_round_i64((-B + sq) * (vu_i64)Q12_ONE, twoA);
        r0->im = 0;
        r1->re = dsp_div_round_i64((-B - sq) * (vu_i64)Q12_ONE, twoA);
        r1->im = 0;
    } else {
        vu_i64 sq = (vu_i64)dsp_isqrt64((vu_u64)(-disc));
        int re = dsp_div_round_i64((-B) * (vu_i64)Q12_ONE, twoA);
        int im = dsp_div_round_i64(sq * (vu_i64)Q12_ONE, twoA);
        r0->re = re; r0->im = im;
        r1->re = re; r1->im = -im;
    }
}

/* Recompute filter coefficients, Z-plane poles/zeros, Bode curve, and Impulse/Step. */
static void dsp_design_and_analyze(void) {
    g_dsp.fc_hz = ag_clamp(g_dsp.fc_hz, DSP_FC_MIN, DSP_FC_MAX);
    g_dsp.q_x100 = ag_clamp(g_dsp.q_x100, DSP_Q_MIN, DSP_Q_MAX);
    g_dsp.fir_taps = ag_clamp(g_dsp.fir_taps, DSP_FIR_MIN, DSP_FIR_MAX);

    if (g_dsp.filt_type == FILT_MA_FIR) {
        int n = g_dsp.fir_taps;
        g_dsp.b0 = dsp_div_round_i64((vu_i64)Q16_ONE, (vu_i64)n);
        g_dsp.b1 = g_dsp.b0;
        g_dsp.b2 = (n >= 3) ? g_dsp.b0 : 0;
        g_dsp.a1 = 0;
        g_dsp.a2 = 0;

        /* MA-FIR has (N-1) poles at origin z = 0, and (N-1) zeros on unit circle
         * at z_k = exp(j * 2*pi*k / N) for k = 1 .. N-1. */
        g_dsp.num_poles = 0;
        g_dsp.origin_pole_mult = n - 1;
        g_dsp.max_pole_r_q12 = 0;
        g_dsp.pole_angle_deg = 0;
        g_dsp.stability = STAB_STABLE;

        g_dsp.num_zeros = n - 1;
        for (int k = 1; k < n; ++k) {
            int ang = (int)(((vu_i64)k * 65536LL + (n / 2)) / n);
            g_dsp.zeros[k - 1].re = dsp_cos_q16(ang) >> 4;
            g_dsp.zeros[k - 1].im = dsp_sin_q16(ang) >> 4;
        }
    } else {
        /* RBJ Audio EQ Cookbook 2nd-Order IIR Biquad via Bilinear Transform */
        int ang = (int)(((vu_i64)g_dsp.fc_hz * 65536LL + (DSP_FS / 2)) / DSP_FS);
        int cw = dsp_cos_q16(ang);
        int sw = dsp_sin_q16(ang);

        /* alpha = sin(w0) / (2 * Q) = (50 * sin(w0)) / q_x100 */
        vu_i64 alpha = ((vu_i64)sw * 50LL + (vu_i64)(g_dsp.q_x100 / 2)) / (vu_i64)g_dsp.q_x100;
        if (alpha < 1LL) alpha = 1LL;

        vu_i64 a0 = (vu_i64)Q16_ONE + alpha;
        vu_i64 a1_raw = -2LL * (vu_i64)cw;
        vu_i64 a2_raw = (vu_i64)Q16_ONE - alpha;

        vu_i64 b0_raw = 0LL, b1_raw = 0LL, b2_raw = 0LL;
        if (g_dsp.filt_type == FILT_LPF) {
            vu_i64 omc = (vu_i64)Q16_ONE - (vu_i64)cw;
            b0_raw = omc / 2LL;
            b1_raw = omc;
            b2_raw = omc / 2LL;
        } else if (g_dsp.filt_type == FILT_HPF) {
            vu_i64 opc = (vu_i64)Q16_ONE + (vu_i64)cw;
            b0_raw = opc / 2LL;
            b1_raw = -opc;
            b2_raw = opc / 2LL;
        } else if (g_dsp.filt_type == FILT_BPF) {
            /* Constant 0 dB peak gain Band-Pass */
            b0_raw = alpha;
            b1_raw = 0LL;
            b2_raw = -alpha;
        } else {
            /* Notch (Band-Stop) */
            b0_raw = (vu_i64)Q16_ONE;
            b1_raw = -2LL * (vu_i64)cw;
            b2_raw = (vu_i64)Q16_ONE;
        }

        g_dsp.b0 = dsp_div_round_i64(b0_raw * (vu_i64)Q16_ONE, a0);
        g_dsp.b1 = dsp_div_round_i64(b1_raw * (vu_i64)Q16_ONE, a0);
        g_dsp.b2 = dsp_div_round_i64(b2_raw * (vu_i64)Q16_ONE, a0);
        /* Preserve exact symmetric numerator relation so LPF/HPF double zeros sit at z = +/-1 */
        if (g_dsp.filt_type == FILT_LPF) {
            g_dsp.b2 = g_dsp.b0;
            g_dsp.b1 = 2 * g_dsp.b0;
        } else if (g_dsp.filt_type == FILT_HPF) {
            g_dsp.b2 = g_dsp.b0;
            g_dsp.b1 = -2 * g_dsp.b0;
        }
        g_dsp.a1 = dsp_div_round_i64(a1_raw * (vu_i64)Q16_ONE, a0);
        g_dsp.a2 = dsp_div_round_i64(a2_raw * (vu_i64)Q16_ONE, a0);

        /* Solve exact Poles: z^2 + a1*z + a2 = 0 */
        g_dsp.origin_pole_mult = 0;
        g_dsp.num_poles = 2;
        solve_quad_q12((vu_i64)Q16_ONE, (vu_i64)g_dsp.a1, (vu_i64)g_dsp.a2,
                       &g_dsp.poles[0], &g_dsp.poles[1]);

        /* Solve exact Zeros: b0*z^2 + b1*z + b2 = 0 */
        g_dsp.num_zeros = 2;
        solve_quad_q12((vu_i64)g_dsp.b0, (vu_i64)g_dsp.b1, (vu_i64)g_dsp.b2,
                       &g_dsp.zeros[0], &g_dsp.zeros[1]);

        /* Compute max pole radius |p| and angle */
        int r_max = 0;
        for (int i = 0; i < 2; ++i) {
            vu_u64 r2 = (vu_u64)((vu_i64)g_dsp.poles[i].re * g_dsp.poles[i].re +
                                 (vu_i64)g_dsp.poles[i].im * g_dsp.poles[i].im);
            int r = (int)dsp_isqrt64(r2);
            if (r > r_max) r_max = r;
        }
        g_dsp.max_pole_r_q12 = r_max;
        g_dsp.pole_angle_deg = ag_abs(dsp_atan2_deg(g_dsp.poles[0].im, g_dsp.poles[0].re));

        if (r_max >= Q12_ONE) g_dsp.stability = STAB_UNSTABLE;
        else if (r_max >= 3891) g_dsp.stability = STAB_MARGINAL; /* |p| >= 0.95 */
        else g_dsp.stability = STAB_STABLE;
    }

    /* 1. Compute 401-point Bode Magnitude Response (0..4000 Hz, 10 Hz steps) */
    g_dsp.peak_db10 = -600;
    g_dsp.peak_hz = 0;
    g_dsp.min_db10 = 300;
    g_dsp.min_hz = 0;
    for (int i = 0; i < BODE_N; ++i) {
        int hz = i * 10;
        int db = dsp_eval_bode_db10(hz);
        g_dsp.bode_db10[i] = db;
        if (db > g_dsp.peak_db10) {
            g_dsp.peak_db10 = db;
            g_dsp.peak_hz = hz;
        }
        if (db < g_dsp.min_db10) {
            g_dsp.min_db10 = db;
            g_dsp.min_hz = hz;
        }
    }

    /* Find exact -3.0 dB crossing / bandwidth from actual Bode curve */
    g_dsp.has_m3db = 0;
    g_dsp.m3db_hz = g_dsp.fc_hz;
    g_dsp.bw_hz = 0;

    if (g_dsp.filt_type == FILT_LPF || g_dsp.filt_type == FILT_MA_FIR) {
        for (int i = 1; i < BODE_N; ++i) {
            if (g_dsp.bode_db10[i - 1] >= -30 && g_dsp.bode_db10[i] < -30) {
                int d0 = g_dsp.bode_db10[i - 1] - (-30);
                int span = g_dsp.bode_db10[i - 1] - g_dsp.bode_db10[i];
                int sub = (span > 0) ? (d0 * 10) / span : 0;
                g_dsp.m3db_hz = (i - 1) * 10 + sub;
                g_dsp.has_m3db = 1;
                break;
            }
        }
    } else if (g_dsp.filt_type == FILT_HPF) {
        for (int i = BODE_N - 2; i >= 0; --i) {
            if (g_dsp.bode_db10[i + 1] >= -30 && g_dsp.bode_db10[i] < -30) {
                int d0 = g_dsp.bode_db10[i + 1] - (-30);
                int span = g_dsp.bode_db10[i + 1] - g_dsp.bode_db10[i];
                int sub = (span > 0) ? (d0 * 10) / span : 0;
                g_dsp.m3db_hz = (i + 1) * 10 - sub;
                g_dsp.has_m3db = 1;
                break;
            }
        }
    } else if (g_dsp.filt_type == FILT_BPF) {
        int pk_i = g_dsp.peak_hz / 10;
        int f_lo = 0, f_hi = DSP_NYQ;
        for (int i = pk_i; i > 0; --i) {
            if (g_dsp.bode_db10[i] >= -30 && g_dsp.bode_db10[i - 1] < -30) {
                int d0 = g_dsp.bode_db10[i] - (-30);
                int span = g_dsp.bode_db10[i] - g_dsp.bode_db10[i - 1];
                f_lo = i * 10 - ((span > 0) ? (d0 * 10) / span : 0);
                break;
            }
        }
        for (int i = pk_i; i < BODE_N - 1; ++i) {
            if (g_dsp.bode_db10[i] >= -30 && g_dsp.bode_db10[i + 1] < -30) {
                int d0 = g_dsp.bode_db10[i] - (-30);
                int span = g_dsp.bode_db10[i] - g_dsp.bode_db10[i + 1];
                f_hi = i * 10 + ((span > 0) ? (d0 * 10) / span : 0);
                break;
            }
        }
        g_dsp.m3db_hz = g_dsp.peak_hz;
        g_dsp.bw_hz = ag_max(f_hi - f_lo, 10);
        g_dsp.has_m3db = 1;
    } else {
        /* Notch: find -3.0 dB stopband edges around notch center */
        int mn_i = g_dsp.min_hz / 10;
        int f_lo = g_dsp.fc_hz, f_hi = g_dsp.fc_hz;
        for (int i = mn_i; i > 0; --i) {
            if (g_dsp.bode_db10[i] <= -30 && g_dsp.bode_db10[i - 1] > -30) {
                f_lo = i * 10;
                break;
            }
        }
        for (int i = mn_i; i < BODE_N - 1; ++i) {
            if (g_dsp.bode_db10[i] <= -30 && g_dsp.bode_db10[i + 1] > -30) {
                f_hi = i * 10;
                break;
            }
        }
        g_dsp.m3db_hz = g_dsp.min_hz;
        g_dsp.bw_hz = ag_max(f_hi - f_lo, 10);
        g_dsp.has_m3db = 1;
    }

    /* 2. Compute exact Impulse h[n] and Step s[n] responses via real filter */
    FilterState st;
    filter_state_reset(&st);
    int max_imp = 0;
    for (int n = 0; n < IMP_LEN; ++n) {
        int y = dsp_filter_sample(&st, (n == 0) ? Q12_ONE : 0);
        g_dsp.imp_q12[n] = y;
        if (ag_abs(y) > max_imp) max_imp = ag_abs(y);
    }
    g_dsp.peak_imp_q12 = max_imp;

    filter_state_reset(&st);
    int max_step = 0;
    int max_step_signed = -100000;
    for (int n = 0; n < IMP_LEN; ++n) {
        int y = dsp_filter_sample(&st, Q12_ONE);
        g_dsp.step_q12[n] = y;
        if (ag_abs(y) > max_step) max_step = ag_abs(y);
        if (y > max_step_signed) max_step_signed = y;
    }
    g_dsp.peak_step_q12 = max_step;

    /* Overshoot % relative to steady state (1.0 for LPF/MA-FIR/Notch; 0 for HPF/BPF) */
    int ss = (g_dsp.filt_type == FILT_HPF || g_dsp.filt_type == FILT_BPF) ? 0 : Q12_ONE;
    if (ss == Q12_ONE && max_step_signed > Q12_ONE) {
        g_dsp.overshoot_pct = ((max_step_signed - Q12_ONE) * 100 + (Q12_ONE / 2)) / Q12_ONE;
    } else if (ss == 0) {
        /* Report peak step excursion as % of unity for HPF/BPF */
        g_dsp.overshoot_pct = (max_step * 100 + (Q12_ONE / 2)) / Q12_ONE;
    } else {
        g_dsp.overshoot_pct = 0;
    }

    /* Settling time: last sample where |s[n] - ss| > 5% of unity (205 in Q12) */
    int settle = 0;
    for (int n = 0; n < IMP_LEN; ++n) {
        if (ag_abs(g_dsp.step_q12[n] - ss) > 205) settle = n + 1;
    }
    g_dsp.settle_samp = settle;
}

/* --- Test Signal Synthesis (Q12, full scale ~ +/- 4096) --- */

static vu_u32 dsp_hash32(vu_u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* Generate sample n of selected test signal in Q12.
 * total_win is the sweep span (for Chirp Sweep). */
static int dsp_gen_test_sample(int sig_type, int n, int total_win, unsigned anim_tick) {
    if (sig_type == SIG_MULTITONE) {
        /* Multi-Tone Sine: 250 Hz (low) + 1800 Hz (mid) + 3200 Hz (high) */
        vu_i64 t = (vu_i64)n + (vu_i64)anim_tick * 2LL;
        int a1 = (int)(((t * 250LL * 65536LL) / DSP_FS) & 65535LL);
        int a2 = (int)(((t * 1800LL * 65536LL) / DSP_FS) & 65535LL);
        int a3 = (int)(((t * 3200LL * 65536LL) / DSP_FS) & 65535LL);
        /* Weights: 0.50 + 0.20 + 0.30 = 1.00 (in Q12: 2048, 819, 1229) */
        vu_i64 s = ((vu_i64)dsp_sin_q16(a1) * 2048LL
                  + (vu_i64)dsp_sin_q16(a2) * 819LL
                  + (vu_i64)dsp_sin_q16(a3) * 1229LL) >> 16;
        return (int)s;
    }

    if (sig_type == SIG_SQUARE) {
        /* 320 Hz Square Wave (exact 25 samples/cycle @ 8000 Hz) */
        int t = n + (int)(anim_tick & 1023u);
        int cyc = t % 25;
        if (cyc < 0) cyc += 25;
        return (cyc < 12) ? 3100 : -3100;
    }

    if (sig_type == SIG_CHIRP) {
        /* Linear Chirp Sweep: 200 Hz -> 3600 Hz across total_win samples!
         * Instantaneous phase: phi(k) = 2*pi * (f0*k + 0.5*(f1-f0)*k^2 / W) / Fs */
        int k = ag_clamp(n, 0, total_win);
        vu_i64 f0 = 200LL;
        vu_i64 df = 3400LL; /* 200 -> 3600 Hz */
        vu_i64 w = (total_win > 0) ? (vu_i64)total_win : 256LL;
        /* Binary phase turns (65536 = 2*pi) + animated carrier ripple */
        vu_i64 lin_term = (f0 * (vu_i64)k * 65536LL) / DSP_FS;
        vu_i64 quad_term = (df * (vu_i64)k * (vu_i64)k * 32768LL) / (w * DSP_FS);
        vu_i64 anim_ph = ((vu_i64)anim_tick * 4096LL);
        int ang = (int)((lin_term + quad_term + anim_ph) & 65535LL);
        return (int)(((vu_i64)dsp_sin_q16(ang) * 3400LL) >> 16);
    }

    /* SIG_NOISY: Clean 250 Hz sine + broadband white noise */
    vu_i64 t = (vu_i64)n + (vu_i64)anim_tick * 2LL;
    int a = (int)(((t * 250LL * 65536LL) / DSP_FS) & 65535LL);
    int sine = (int)(((vu_i64)dsp_sin_q16(a) * 2500LL) >> 16);
    vu_u32 h = dsp_hash32((vu_u32)(t * 2654435761u + 0x9e3779b9u));
    /* Uniform noise in [-1450, +1450] */
    int noise = (int)((h >> 16) & 0x7fffu);
    noise = ((noise * 2900) >> 15) - 1450;
    return sine + noise;
}

/* Run live time-domain simulation into scope_in / scope_out and compute RMS/gain. */
static void dsp_update_scope(void) {
    FilterState st;
    filter_state_reset(&st);

    if (g_dsp.sig_type == SIG_CHIRP) {
        /* Brief 200 Hz lead-in so left edge is in steady state */
        for (int i = -48; i < 0; ++i) {
            int ang = (int)((((vu_i64)i * 200LL * 65536LL) / DSP_FS +
                             (vu_i64)g_dsp.anim_tick * 4096LL) & 65535LL);
            int x = (int)(((vu_i64)dsp_sin_q16(ang) * 3400LL) >> 16);
            (void)dsp_filter_sample(&st, x);
        }
        for (int i = 0; i < SCOPE_WIN; ++i) {
            int x = dsp_gen_test_sample(SIG_CHIRP, i, SCOPE_WIN, g_dsp.anim_tick);
            int y = dsp_filter_sample(&st, x);
            g_dsp.scope_in[i] = x;
            g_dsp.scope_out[i] = y;
        }
    } else {
        for (int i = 0; i < SCOPE_WARMUP; ++i) {
            int x = dsp_gen_test_sample(g_dsp.sig_type, i - SCOPE_WARMUP,
                                        SCOPE_WIN, g_dsp.anim_tick);
            (void)dsp_filter_sample(&st, x);
        }
        for (int i = 0; i < SCOPE_WIN; ++i) {
            int x = dsp_gen_test_sample(g_dsp.sig_type, i, SCOPE_WIN, g_dsp.anim_tick);
            int y = dsp_filter_sample(&st, x);
            g_dsp.scope_in[i] = x;
            g_dsp.scope_out[i] = y;
        }
    }

    vu_u64 sum_in = 0ULL, sum_out = 0ULL;
    for (int i = 0; i < SCOPE_WIN; ++i) {
        vu_i64 xi = g_dsp.scope_in[i];
        vu_i64 yo = g_dsp.scope_out[i];
        sum_in += (vu_u64)(xi * xi);
        sum_out += (vu_u64)(yo * yo);
    }
    g_dsp.rms_in_q12 = (int)dsp_isqrt64(sum_in / (vu_u64)SCOPE_WIN);
    g_dsp.rms_out_q12 = (int)dsp_isqrt64(sum_out / (vu_u64)SCOPE_WIN);
    g_dsp.scope_gain_db10 = dsp_ratio_sq_to_db10(sum_out, sum_in);
}

/* --- WAV Export, Audio Audition, and BMP Export --- */

static void dsp_export_wav(unsigned now_ms) {
    if (!g_dsp.wav_pcm) {
        dsp_set_toast("WAV ALLOC FAIL", now_ms, 2200u);
        return;
    }

    FilterState st;
    filter_state_reset(&st);

    /* Warmup 128 samples so WAV has no startup click */
    for (int i = -128; i < 0; ++i) {
        int x = (g_dsp.sig_type == SIG_CHIRP)
              ? (int)(((vu_i64)dsp_sin_q16((int)((((vu_i64)i * 200LL * 65536LL) / DSP_FS) & 65535LL)) * 3400LL) >> 16)
              : dsp_gen_test_sample(g_dsp.sig_type, i, (int)WAV_SAMPLES, 0u);
        (void)dsp_filter_sample(&st, x);
    }

    /* Two-pass scaling: keep true attenuation if <= 1.0, safely scale down if resonant > 1.0 */
    int peak = Q12_ONE;
    for (unsigned i = 0; i < WAV_SAMPLES; ++i) {
        int x = dsp_gen_test_sample(g_dsp.sig_type, (int)i, (int)WAV_SAMPLES, 0u);
        int y = dsp_filter_sample(&st, x);
        if (ag_abs(y) > peak) peak = ag_abs(y);
    }

    /* Re-run identically with deterministic state to encode u8 PCM cleanly */
    filter_state_reset(&st);
    for (int i = -128; i < 0; ++i) {
        int x = (g_dsp.sig_type == SIG_CHIRP)
              ? (int)(((vu_i64)dsp_sin_q16((int)((((vu_i64)i * 200LL * 65536LL) / DSP_FS) & 65535LL)) * 3400LL) >> 16)
              : dsp_gen_test_sample(g_dsp.sig_type, i, (int)WAV_SAMPLES, 0u);
        (void)dsp_filter_sample(&st, x);
    }
    for (unsigned i = 0; i < WAV_SAMPLES; ++i) {
        int x = dsp_gen_test_sample(g_dsp.sig_type, (int)i, (int)WAV_SAMPLES, 0u);
        int y = dsp_filter_sample(&st, x);
        int s = 128 + (int)(((vu_i64)y * 116LL) / (vu_i64)peak);
        g_dsp.wav_pcm[i] = (unsigned char)ag_clamp(s, 0, 255);
    }

    /* Try /home/user/filtered.wav first, then numbered fallback on EEXIST */
    char path[48];
    ag_scpy(path, "/home/user/filtered.wav", (int)sizeof(path));
    long rc = ag_save_wav_u8(path, g_dsp.wav_pcm, WAV_SAMPLES, (unsigned)DSP_FS);
    if (rc == -VIBE_EEXIST) {
        for (int idx = 2; idx <= 9; ++idx) {
            path[0] = 0;
            s_cat(path, (int)sizeof(path), "/home/user/filtered-");
            s_cat_int(path, (int)sizeof(path), idx);
            s_cat(path, (int)sizeof(path), ".wav");
            rc = ag_save_wav_u8(path, g_dsp.wav_pcm, WAV_SAMPLES, (unsigned)DSP_FS);
            if (rc >= 0 || rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 0) {
        char msg[56];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "WAV SAVED");
        dsp_set_toast(msg, now_ms, 2400u);
        g_dsp.status_msg[0] = 0;
        s_cat(g_dsp.status_msg, (int)sizeof(g_dsp.status_msg), "Exported 8kHz PCM WAV: ");
        s_cat(g_dsp.status_msg, (int)sizeof(g_dsp.status_msg), path);
    } else {
        dsp_set_toast("WAV SAVE ERR", now_ms, 2400u);
        ag_scpy(g_dsp.status_msg, "WAV export failed (VibeFS full or exists)",
                (int)sizeof(g_dsp.status_msg));
    }
}

static void dsp_export_bmp(unsigned now_ms) {
    char path[48];
    ag_scpy(path, "/home/user/vibedsp.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int idx = 2; idx <= 9; ++idx) {
            path[0] = 0;
            s_cat(path, (int)sizeof(path), "/home/user/vibedsp-");
            s_cat_int(path, (int)sizeof(path), idx);
            s_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 0 || rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 54) {
        dsp_set_toast("BMP SAVED", now_ms, 2400u);
        g_dsp.status_msg[0] = 0;
        s_cat(g_dsp.status_msg, (int)sizeof(g_dsp.status_msg), "Exported 24-bit BMP: ");
        s_cat(g_dsp.status_msg, (int)sizeof(g_dsp.status_msg), path);
    } else {
        dsp_set_toast("BMP SAVE ERR", now_ms, 2400u);
        ag_scpy(g_dsp.status_msg, "BMP export failed (VibeFS full or exists)",
                (int)sizeof(g_dsp.status_msg));
    }
}

static void dsp_audition_audio(unsigned now_ms) {
    if (!g_dsp.aud_pcm || vibe_audio_info() < 0) {
        dsp_set_toast("AUDIO N/A", now_ms, 1800u);
        ag_scpy(g_dsp.status_msg, "Audio hardware unavailable",
                (int)sizeof(g_dsp.status_msg));
        return;
    }

    FilterState st;
    filter_state_reset(&st);
    int peak = Q12_ONE;
    for (unsigned i = 0; i < AUD_SAMPLES; ++i) {
        int x = dsp_gen_test_sample(g_dsp.sig_type, (int)i, (int)AUD_SAMPLES, 0u);
        int y = dsp_filter_sample(&st, x);
        if (ag_abs(y) > peak) peak = ag_abs(y);
    }

    filter_state_reset(&st);
    for (unsigned i = 0; i < AUD_SAMPLES; ++i) {
        int x = dsp_gen_test_sample(g_dsp.sig_type, (int)i, (int)AUD_SAMPLES, 0u);
        int y = dsp_filter_sample(&st, x);
        int s16 = (int)(((vu_i64)y * 24000LL) / (vu_i64)peak);
        g_dsp.aud_pcm[i] = (short)ag_clamp(s16, -32767, 32767);
    }

    long rc = vibe_audio_pcm_push(g_dsp.aud_pcm, AUD_SAMPLES, (unsigned)DSP_FS, 0);
    if (rc >= 0) {
        dsp_set_toast("AUDITION 0.5s", now_ms, 1500u);
        ag_scpy(g_dsp.status_msg, "Playing 0.5s filtered PCM preview @ 8kHz",
                (int)sizeof(g_dsp.status_msg));
    } else {
        dsp_set_toast("AUDIO BUSY", now_ms, 1500u);
    }
}

/* --- Custom Studio Slider with Formatted Value Readout --- */

static int dsp_slider(int x, int y, int w, int h, const char *label,
                      const char *val_str, int *val, int vmin, int vmax,
                      unsigned col, int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int span = ag_max(w - 4, 1);
        int rel = ag_clamp(mx - (x + 2), 0, span);
        int nv = vmin + (rel * (vmax - vmin) + span / 2) / span;
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int pct = (vmax > vmin) ? ((v - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (pct > 0) ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, col, 125));
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, col);
    int ty = y + (h - 7) / 2;
    if (label) ag_text_clip(x + 5, ty, 52, label, AG_TEXT);
    if (val_str) {
        int vw = ag_slen(val_str) * 6;
        ag_text(x + w - vw - 4, ty, val_str, 0xffffffu);
    }
    return changed;
}

/* --- Plot Panel Header & Zoom Click Handler --- */

static int draw_plot_chrome(int x, int y, int w, int h, int plot_id,
                            const char *title, const char *metric,
                            unsigned accent, int clicked, int mx, int my) {
    ag_panel(x, y, w, h, AG_PANEL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 15, 0x141b28u);
    ag_rect(x + 1, y + 16, w - 2, 1, AG_BORDER);
    ag_rect(x + 2, y + 3, 3, 11, accent);

    /* Plot number badge [1..4] */
    char badge[4];
    badge[0] = (char)('0' + plot_id);
    badge[1] = 0;
    ag_panel(x + 7, y + 3, 11, 11, AG_WELL, accent);
    ag_text(x + 10, y + 5, badge, accent);

    ag_text_clip(x + 21, y + 5, w - 92, title, AG_TEXT);

    if (metric && metric[0]) {
        int mw = ag_slen(metric) * 6;
        int mx_pos = x + w - mw - 5;
        if (mx_pos > x + 22) {
            ag_text(mx_pos, y + 5, metric, accent);
        }
    }

    /* Clicking the header strip toggles full focus for this plot */
    return clicked && ag_hit(mx, my, x, y, w, 16);
}

/* --- Plot 1: Bode Magnitude Response (dB vs Hz, 0..4000 Hz) --- */

static void draw_plot_bode(int x, int y, int w, int h, int focused,
                           int clicked, int mx, int my, int *param_dirty) {
    char metric[32];
    metric[0] = 0;
    if (g_dsp.filt_type == FILT_NOTCH) {
        s_cat(metric, (int)sizeof(metric), "MIN:");
        s_cat_tenths(metric, (int)sizeof(metric), ag_max(g_dsp.min_db10, -480), 0);
        s_cat(metric, (int)sizeof(metric), "dB");
    } else if (g_dsp.peak_db10 >= 5) {
        s_cat(metric, (int)sizeof(metric), "PK:");
        s_cat_tenths(metric, (int)sizeof(metric), g_dsp.peak_db10, 1);
        s_cat(metric, (int)sizeof(metric), "dB");
    } else {
        s_cat(metric, (int)sizeof(metric), "-3dB:");
        s_cat_int(metric, (int)sizeof(metric), g_dsp.m3db_hz);
        s_cat(metric, (int)sizeof(metric), "Hz");
    }

    if (draw_plot_chrome(x, y, w, h, 1,
                         focused ? "BODE MAGNITUDE (dB vs Hz)" : "BODE MAGNITUDE",
                         metric, COL_BODE_LINE, clicked, mx, my)) {
        g_dsp.view_mode = (g_dsp.view_mode == VIEW_BODE) ? VIEW_QUAD : VIEW_BODE;
        return;
    }

    int pad_l = focused ? 32 : 24;
    int pad_r = 8;
    int pad_t = 22;
    int pad_b = focused ? 24 : 15;
    int cx = x + pad_l;
    int cy = y + pad_t;
    int cw = w - pad_l - pad_r;
    int ch = h - pad_t - pad_b;
    if (cw < 40 || ch < 30) return;

    /* Interactive direct manipulation: click inside Bode chart to tune fc! */
    if (clicked && ag_hit(mx, my, cx, cy, cw, ch)) {
        int hz = ((mx - cx) * DSP_NYQ) / ag_max(cw - 1, 1);
        hz = ((hz + 12) / 25) * 25;
        hz = ag_clamp(hz, DSP_FC_MIN, DSP_FC_MAX);
        if (hz != g_dsp.fc_hz) {
            g_dsp.fc_hz = hz;
            if (g_dsp.filt_type == FILT_MA_FIR) {
                g_dsp.fir_taps = fir_taps_from_fc(hz);
            }
            *param_dirty = 1;
        }
    }

    ag_panel(cx, cy, cw, ch, COL_WELL_DARK, AG_BORDER);
    ClipRect clip = { cx + 1, cy + 1, cx + cw - 2, cy + ch - 2 };

    /* Horizontal dB grid lines: +24, +12, 0, -12, -24, -36, -48 dB */
    int db_span = BODE_DB_TOP - BODE_DB_BOT; /* 720 tenths = 72 dB */
    for (int db = -480; db <= 240; db += 120) {
        int py = cy + ((BODE_DB_TOP - db) * (ch - 1)) / db_span;
        unsigned gc = (db == 0) ? COL_GRID_AXIS : COL_GRID_MAJOR;
        if (py > cy && py < cy + ch - 1) ag_rect(cx + 1, py, cw - 2, 1, gc);

        /* Y-axis dB labels */
        if (focused || db == 240 || db == 0 || db == -240 || db == -480) {
            char lb[8];
            lb[0] = 0;
            if (db > 0) s_cat(lb, (int)sizeof(lb), "+");
            s_cat_int(lb, (int)sizeof(lb), db / 10);
            int lw = ag_slen(lb) * 6;
            ag_text(cx - lw - 2, ag_clamp(py - 3, y + 18, cy + ch - 7), lb,
                    (db == 0) ? AG_TEXT : AG_MUTED);
        }
    }

    /* Dashed -3.0 dB reference line */
    int y_m3 = cy + ((BODE_DB_TOP - (-30)) * (ch - 1)) / db_span;
    clip_hline_dash(&clip, cx + 1, cx + cw - 2, y_m3, COL_BODE_M3DB, 3, 3);

    /* Vertical frequency grid: 500 Hz in focus, 1000 Hz in 2x2 */
    int f_step = focused ? 500 : 1000;
    for (int f = f_step; f < DSP_NYQ; f += f_step) {
        int px = cx + (f * (cw - 1)) / DSP_NYQ;
        unsigned gc = ((f % 1000) == 0) ? COL_GRID_MAJOR : COL_GRID_MINOR;
        ag_rect(px, cy + 1, 1, ch - 2, gc);
    }

    /* X-axis frequency labels */
    int ly = cy + ch + 3;
    for (int f = 0; f <= DSP_NYQ; f += 1000) {
        int px = cx + (f * (cw - 1)) / DSP_NYQ;
        char flb[8];
        flb[0] = 0;
        if (f == 0) s_cat(flb, (int)sizeof(flb), "0");
        else {
            s_cat_int(flb, (int)sizeof(flb), f / 1000);
            s_cat(flb, (int)sizeof(flb), "k");
        }
        int fw = ag_slen(flb) * 6;
        int tx = ag_clamp(px - fw / 2, cx, cx + cw - fw);
        ag_text(tx, ly, flb, AG_MUTED);
    }

    /* Vertical dashed crosshair at design fc */
    int x_fc = cx + (g_dsp.fc_hz * (cw - 1)) / DSP_NYQ;
    clip_vline_dash(&clip, x_fc, cy + 1, cy + ch - 2, COL_BODE_M3DB, 3, 3);

    /* Draw translucent shaded region under Bode curve + crisp bright trace */
    int prev_x = -1, prev_y = -1;
    for (int px = 0; px < cw; ++px) {
        /* Map pixel X to exact Bode table index (0..400) with linear interp */
        int idx_f = (px * (BODE_N - 1) * 16) / ag_max(cw - 1, 1);
        int i0 = idx_f >> 4;
        int frac = idx_f & 15;
        if (i0 >= BODE_N - 1) { i0 = BODE_N - 2; frac = 16; }
        int db = g_dsp.bode_db10[i0] +
                 (((g_dsp.bode_db10[i0 + 1] - g_dsp.bode_db10[i0]) * frac) >> 4);
        int db_c = ag_clamp(db, BODE_DB_BOT, BODE_DB_TOP);
        int py = cy + ((BODE_DB_TOP - db_c) * (ch - 1)) / db_span;
        int sx = cx + px;

        /* Subtle vertical gradient fill below curve */
        if (sx > cx && sx < cx + cw - 1 && py < cy + ch - 2) {
            for (int fy = ag_max(py + 1, cy + 1); fy < cy + ch - 1; ++fy) {
                ag_px_a(sx, fy, COL_BODE_FILL, 150);
            }
        }

        if (prev_x >= 0) {
            clip_line(&clip, prev_x, prev_y, sx, py, COL_BODE_LINE);
            if (focused) {
                clip_line_a(&clip, prev_x, prev_y - 1, sx, py - 1, COL_BODE_LINE, 120);
            }
        }
        prev_x = sx;
        prev_y = py;
    }

    /* Highlight -3 dB crossing marker on the curve */
    if (g_dsp.has_m3db &&
        (g_dsp.filt_type == FILT_LPF || g_dsp.filt_type == FILT_HPF ||
         g_dsp.filt_type == FILT_MA_FIR)) {
        int xm3 = cx + (g_dsp.m3db_hz * (cw - 1)) / DSP_NYQ;
        clip_fill_circle(&clip, xm3, y_m3, 3, COL_BODE_M3DB);
        clip_circle(&clip, xm3, y_m3, 4, 0xffffffu);
    }

    /* Highlight resonant peak dot if > +0.5 dB */
    if (g_dsp.peak_db10 >= 5) {
        int xpk = cx + (g_dsp.peak_hz * (cw - 1)) / DSP_NYQ;
        int db_p = ag_clamp(g_dsp.peak_db10, BODE_DB_BOT, BODE_DB_TOP);
        int ypk = cy + ((BODE_DB_TOP - db_p) * (ch - 1)) / db_span;
        clip_fill_circle(&clip, xpk, ypk, 3, COL_BODE_PEAK);
        clip_circle(&clip, xpk, ypk, 4, 0xffffffu);
    }

    /* Inline badges inside Bode well */
    char tag[40];
    tag[0] = 0;
    s_cat(tag, (int)sizeof(tag), "fc=");
    s_cat_int(tag, (int)sizeof(tag), g_dsp.fc_hz);
    s_cat(tag, (int)sizeof(tag), "Hz");
    if (g_dsp.filt_type == FILT_BPF || g_dsp.filt_type == FILT_NOTCH) {
        s_cat(tag, (int)sizeof(tag), " BW=");
        s_cat_int(tag, (int)sizeof(tag), g_dsp.bw_hz);
        s_cat(tag, (int)sizeof(tag), "Hz");
    } else if (g_dsp.filt_type == FILT_MA_FIR) {
        s_cat(tag, (int)sizeof(tag), " N=");
        s_cat_int(tag, (int)sizeof(tag), g_dsp.fir_taps);
    } else {
        s_cat(tag, (int)sizeof(tag), " Q=");
        s_cat_x100(tag, (int)sizeof(tag), g_dsp.q_x100);
    }
    ag_text_clip(cx + 4, cy + 3, cw - 8, tag, COL_BODE_M3DB);

    if (focused) {
        /* Extra focus-mode engineering strip below X axis */
        char foot[80];
        foot[0] = 0;
        s_cat(foot, (int)sizeof(foot), "DC:");
        s_cat_tenths(foot, (int)sizeof(foot), g_dsp.bode_db10[0], 1);
        s_cat(foot, (int)sizeof(foot), "dB  250Hz:");
        s_cat_tenths(foot, (int)sizeof(foot), g_dsp.bode_db10[25], 1);
        s_cat(foot, (int)sizeof(foot), "dB  1kHz:");
        s_cat_tenths(foot, (int)sizeof(foot), g_dsp.bode_db10[100], 1);
        s_cat(foot, (int)sizeof(foot), "dB  3kHz:");
        s_cat_tenths(foot, (int)sizeof(foot), g_dsp.bode_db10[300], 1);
        s_cat(foot, (int)sizeof(foot), "dB");
        ag_text_clip(cx, y + h - 10, cw, foot, AG_TEXT);
    }
}

/* --- Plot 2: Live Time-Domain Input vs Filtered Scope --- */

static void draw_plot_scope(int x, int y, int w, int h, int focused,
                            int clicked, int mx, int my) {
    char metric[28];
    metric[0] = 0;
    s_cat(metric, (int)sizeof(metric), "G:");
    s_cat_tenths(metric, (int)sizeof(metric), g_dsp.scope_gain_db10, 1);
    s_cat(metric, (int)sizeof(metric), "dB");

    if (draw_plot_chrome(x, y, w, h, 2,
                         focused ? "TIME SCOPE (IN vs FILTERED)" : "TIME SCOPE",
                         metric, COL_SCOPE_OUT, clicked, mx, my)) {
        g_dsp.view_mode = (g_dsp.view_mode == VIEW_SCOPE) ? VIEW_QUAD : VIEW_SCOPE;
        return;
    }

    int pad_l = focused ? 28 : 8;
    int pad_r = 8;
    int pad_t = 22;
    int pad_b = focused ? 24 : 15;
    int cx = x + pad_l;
    int cy = y + pad_t;
    int cw = w - pad_l - pad_r;
    int ch = h - pad_t - pad_b;
    if (cw < 40 || ch < 30) return;

    ag_panel(cx, cy, cw, ch, COL_WELL_DARK, AG_BORDER);
    ClipRect clip = { cx + 1, cy + 1, cx + cw - 2, cy + ch - 2 };

    int mid_y = cy + ch / 2;

    /* Scope graticule: 4 vertical divisions, 4/8 horizontal divisions */
    int vdivs = focused ? 8 : 4;
    for (int d = 1; d < vdivs; ++d) {
        int gx = cx + (d * (cw - 1)) / vdivs;
        ag_rect(gx, cy + 1, 1, ch - 2, COL_GRID_MINOR);
    }
    int q1_y = cy + ch / 4;
    int q3_y = cy + (3 * ch) / 4;
    ag_rect(cx + 1, q1_y, cw - 2, 1, COL_GRID_MINOR);
    ag_rect(cx + 1, q3_y, cw - 2, 1, COL_GRID_MINOR);
    ag_rect(cx + 1, mid_y, cw - 2, 1, COL_GRID_AXIS);

    /* Dynamic vertical scale: nominal +/- 1.25 (5120 Q12), expand cleanly if resonant peak exceeds it */
    int full_scale = 5200;
    for (int i = 0; i < SCOPE_WIN; ++i) {
        int a = ag_abs(g_dsp.scope_out[i]);
        if (a > full_scale) full_scale = a + 400;
    }
    if (full_scale > 24000) full_scale = 24000;

    if (focused) {
        ag_text(x + 4, cy + 2, "+FS", AG_MUTED);
        ag_text(x + 12, mid_y - 3, "0", AG_TEXT);
        ag_text(x + 4, cy + ch - 8, "-FS", AG_MUTED);
    }

    int n_disp = (focused || g_dsp.sig_type == SIG_CHIRP) ? SCOPE_WIN : 128;
    int half_h = (ch / 2) - 4;

    /* Trace 1: Raw Input x[n] (warm muted amber) */
    int px_prev = -1, py_prev = -1;
    for (int i = 0; i < n_disp; ++i) {
        int sx = cx + 1 + (i * (cw - 3)) / ag_max(n_disp - 1, 1);
        int sy = mid_y - (int)(((vu_i64)g_dsp.scope_in[i] * half_h) / full_scale);
        if (px_prev >= 0) {
            clip_line(&clip, px_prev, py_prev, sx, sy, COL_SCOPE_IN);
        }
        px_prev = sx;
        py_prev = sy;
    }

    /* Trace 2: Filtered Output y[n] (bright electric cyan with subtle glow) */
    px_prev = -1; py_prev = -1;
    for (int i = 0; i < n_disp; ++i) {
        int sx = cx + 1 + (i * (cw - 3)) / ag_max(n_disp - 1, 1);
        int sy = mid_y - (int)(((vu_i64)g_dsp.scope_out[i] * half_h) / full_scale);
        if (px_prev >= 0) {
            clip_line(&clip, px_prev, py_prev, sx, sy, COL_SCOPE_OUT);
            if (focused) {
                clip_line_a(&clip, px_prev, py_prev + 1, sx, sy + 1, COL_SCOPE_OUT, 110);
            }
        }
        px_prev = sx;
        py_prev = sy;
    }

    /* Legend overlay inside top of scope well */
    ag_rect(cx + 4, cy + 5, 8, 2, COL_SCOPE_IN);
    ag_text(cx + 14, cy + 3, "IN", COL_SCOPE_IN);
    ag_rect(cx + 32, cy + 5, 8, 2, COL_SCOPE_OUT);
    ag_text(cx + 42, cy + 3, "OUT", COL_SCOPE_OUT);

    const char *sname = g_sig_short[g_dsp.sig_type];
    int snw = ag_slen(sname) * 6;
    ag_text(cx + cw - snw - 4, cy + 3, sname, AG_MUTED);

    /* Bottom time labels */
    int ly = cy + ch + 3;
    if (g_dsp.sig_type == SIG_CHIRP) {
        ag_text(cx, ly, "200Hz", AG_MUTED);
        ag_text(cx + cw / 2 - 12, ly, "1.9k", AG_MUTED);
        ag_text(cx + cw - 30, ly, "3.6kHz", AG_MUTED);
    } else {
        ag_text(cx, ly, "0ms", AG_MUTED);
        int tot_ms = (n_disp * 1000) / DSP_FS;
        char ms_mid[12], ms_end[12];
        ms_mid[0] = 0; ms_end[0] = 0;
        s_cat_int(ms_mid, (int)sizeof(ms_mid), tot_ms / 2);
        s_cat(ms_mid, (int)sizeof(ms_mid), "ms");
        s_cat_int(ms_end, (int)sizeof(ms_end), tot_ms);
        s_cat(ms_end, (int)sizeof(ms_end), "ms");
        ag_text(cx + cw / 2 - (ag_slen(ms_mid) * 6) / 2, ly, ms_mid, AG_MUTED);
        ag_text(cx + cw - ag_slen(ms_end) * 6, ly, ms_end, AG_MUTED);
    }

    if (focused) {
        char foot[80];
        foot[0] = 0;
        s_cat(foot, (int)sizeof(foot), "SRC:");
        s_cat(foot, (int)sizeof(foot), g_sig_name[g_dsp.sig_type]);
        s_cat(foot, (int)sizeof(foot), "  INrms:");
        s_cat_fixed3(foot, (int)sizeof(foot), g_dsp.rms_in_q12, Q12_ONE, 0);
        s_cat(foot, (int)sizeof(foot), " OUTrms:");
        s_cat_fixed3(foot, (int)sizeof(foot), g_dsp.rms_out_q12, Q12_ONE, 0);
        ag_text_clip(cx, y + h - 10, cw, foot, AG_TEXT);
    }
}

/* --- Plot 3: Impulse h[n] & Step s[n] Response --- */

static void draw_plot_impulse_step(int x, int y, int w, int h, int focused,
                                   int clicked, int mx, int my) {
    char metric[28];
    metric[0] = 0;
    if (g_dsp.filt_type == FILT_HPF || g_dsp.filt_type == FILT_BPF) {
        s_cat(metric, (int)sizeof(metric), "PK:");
        s_cat_int(metric, (int)sizeof(metric), g_dsp.overshoot_pct);
        s_cat(metric, (int)sizeof(metric), "%");
    } else {
        s_cat(metric, (int)sizeof(metric), "OS:");
        s_cat_int(metric, (int)sizeof(metric), g_dsp.overshoot_pct);
        s_cat(metric, (int)sizeof(metric), "%");
    }

    if (draw_plot_chrome(x, y, w, h, 3,
                         focused ? "IMPULSE h[n] & STEP s[n] RESPONSE" : "IMPULSE & STEP",
                         metric, COL_STEP_LINE, clicked, mx, my)) {
        g_dsp.view_mode = (g_dsp.view_mode == VIEW_IMP) ? VIEW_QUAD : VIEW_IMP;
        return;
    }

    int pad_l = focused ? 28 : 20;
    int pad_r = 8;
    int pad_t = 22;
    int pad_b = focused ? 24 : 15;
    int cx = x + pad_l;
    int cy = y + pad_t;
    int cw = w - pad_l - pad_r;
    int ch = h - pad_t - pad_b;
    if (cw < 40 || ch < 30) return;

    ag_panel(cx, cy, cw, ch, COL_WELL_DARK, AG_BORDER);
    ClipRect clip = { cx + 1, cy + 1, cx + cw - 2, cy + ch - 2 };

    /* Determine vertical range in Q12 so both unity (1.0) and any resonant ringing fit */
    int y_top = 6656;    /* +1.625 default headroom */
    int y_bot = -3072;   /* -0.75 default */
    for (int n = 0; n < IMP_LEN; ++n) {
        if (g_dsp.step_q12[n] + 1200 > y_top) y_top = g_dsp.step_q12[n] + 1200;
        if (g_dsp.imp_q12[n] + 1200 > y_top) y_top = g_dsp.imp_q12[n] + 1200;
        if (g_dsp.step_q12[n] - 600 < y_bot) y_bot = g_dsp.step_q12[n] - 600;
        if (g_dsp.imp_q12[n] - 600 < y_bot) y_bot = g_dsp.imp_q12[n] - 600;
    }
    if (y_top > 12288) y_top = 12288;
    if (y_bot < -8192) y_bot = -8192;
    int y_span = ag_max(y_top - y_bot, 1024);

    int y0_px = cy + ((y_top - 0) * (ch - 1)) / y_span;
    int y1_px = cy + ((y_top - Q12_ONE) * (ch - 1)) / y_span;

    /* Vertical sample grid */
    int n_disp = focused ? IMP_LEN : 60;
    for (int n = 10; n < n_disp; n += 10) {
        int gx = cx + 3 + (n * (cw - 6)) / ag_max(n_disp - 1, 1);
        ag_rect(gx, cy + 1, 1, ch - 2, COL_GRID_MINOR);
    }

    /* Reference lines: 0.0 solid axis, +1.0 dashed unity target */
    if (y0_px > cy && y0_px < cy + ch - 1) {
        ag_rect(cx + 1, y0_px, cw - 2, 1, COL_GRID_AXIS);
        ag_text(cx - 10, ag_clamp(y0_px - 3, cy, cy + ch - 7), "0", AG_TEXT);
    }
    if (y1_px > cy && y1_px < cy + ch - 1) {
        clip_hline_dash(&clip, cx + 1, cx + cw - 2, y1_px, 0x38664bu, 3, 3);
        ag_text(cx - 10, ag_clamp(y1_px - 3, cy, cy + ch - 7), "1", COL_STEP_LINE);
    }

    /* Draw Step Response s[n] with subtle translucent fill toward 0.0 */
    int prev_x = -1, prev_y = -1;
    for (int n = 0; n < n_disp; ++n) {
        int sx = cx + 3 + (n * (cw - 6)) / ag_max(n_disp - 1, 1);
        int sv = ag_clamp(g_dsp.step_q12[n], y_bot, y_top);
        int sy = cy + ((y_top - sv) * (ch - 1)) / y_span;

        if (prev_x >= 0) {
            /* Fill under step curve cleanly */
            int midx = (prev_x + sx) / 2;
            int ya = ag_min(sy, y0_px);
            int yb = ag_max(sy, y0_px);
            for (int fy = ag_max(ya, cy + 1); fy <= ag_min(yb, cy + ch - 2); ++fy) {
                ag_px_a(midx, fy, COL_STEP_FILL, 130);
            }
            clip_line(&clip, prev_x, prev_y, sx, sy, COL_STEP_LINE);
            if (focused) {
                clip_line_a(&clip, prev_x, prev_y - 1, sx, sy - 1, COL_STEP_LINE, 110);
            }
        }
        prev_x = sx;
        prev_y = sy;
    }

    /* Draw Impulse Response h[n] as crisp discrete DSP stems + tip dots */
    for (int n = 0; n < n_disp; ++n) {
        int sx = cx + 3 + (n * (cw - 6)) / ag_max(n_disp - 1, 1);
        int hv = ag_clamp(g_dsp.imp_q12[n], y_bot, y_top);
        int hy = cy + ((y_top - hv) * (ch - 1)) / y_span;

        clip_line(&clip, sx, y0_px, sx, hy, COL_IMP_STEM);
        if (focused) {
            clip_fill_circle(&clip, sx, hy, 2, COL_IMP_DOT);
        } else {
            clip_px(&clip, sx, hy, COL_IMP_DOT);
            clip_px(&clip, sx, hy - 1, COL_IMP_DOT);
        }
    }

    /* Legend overlay (top-right, clear of left-edge step overshoot peak) */
    int leg_x = cx + cw - 78;
    ag_rect(leg_x, cy + 5, 8, 2, COL_STEP_LINE);
    ag_text(leg_x + 10, cy + 3, "s[n]", COL_STEP_LINE);
    ag_rect(leg_x + 38, cy + 5, 8, 2, COL_IMP_STEM);
    ag_text(leg_x + 48, cy + 3, "h[n]", COL_IMP_STEM);

    /* X-axis sample labels */
    int ly = cy + ch + 3;
    ag_text(cx, ly, "n=0", AG_MUTED);
    char mid_n[10], end_n[10];
    mid_n[0] = 0; end_n[0] = 0;
    s_cat_int(mid_n, (int)sizeof(mid_n), n_disp / 2);
    s_cat_int(end_n, (int)sizeof(end_n), n_disp);
    ag_text(cx + cw / 2 - (ag_slen(mid_n) * 6) / 2, ly, mid_n, AG_MUTED);
    ag_text(cx + cw - ag_slen(end_n) * 6, ly, end_n, AG_MUTED);

    if (focused) {
        char foot[80];
        foot[0] = 0;
        s_cat(foot, (int)sizeof(foot), "SETTLE(5%):");
        s_cat_int(foot, (int)sizeof(foot), g_dsp.settle_samp);
        s_cat(foot, (int)sizeof(foot), "smp (");
        s_cat_tenths(foot, (int)sizeof(foot), (g_dsp.settle_samp * 10 + 4) / 8, 0);
        s_cat(foot, (int)sizeof(foot), "ms)  h_pk:");
        s_cat_fixed3(foot, (int)sizeof(foot), g_dsp.peak_imp_q12, Q12_ONE, 0);
        s_cat(foot, (int)sizeof(foot), "  s_pk:");
        s_cat_fixed3(foot, (int)sizeof(foot), g_dsp.peak_step_q12, Q12_ONE, 0);
        ag_text_clip(cx, y + h - 10, cw, foot, AG_TEXT);
    }
}

/* --- Plot 4: Z-Plane Pole-Zero Unit Circle --- */

static void draw_plot_zplane(int x, int y, int w, int h, int focused,
                             int clicked, int mx, int my, int *param_dirty) {
    const char *stab_str = (g_dsp.stability == STAB_UNSTABLE) ? "UNSTABLE"
                         : ((g_dsp.stability == STAB_MARGINAL) ? "MARGINAL" : "STABLE");
    unsigned stab_col = (g_dsp.stability == STAB_UNSTABLE) ? AG_DANGER
                      : ((g_dsp.stability == STAB_MARGINAL) ? AG_WARN : AG_OK);

    if (draw_plot_chrome(x, y, w, h, 4,
                         focused ? "Z-PLANE POLE-ZERO UNIT CIRCLE" : "Z-PLANE POLE-ZERO",
                         stab_str, stab_col, clicked, mx, my)) {
        g_dsp.view_mode = (g_dsp.view_mode == VIEW_ZPLANE) ? VIEW_QUAD : VIEW_ZPLANE;
        return;
    }

    int pad_l = 8;
    int pad_r = 8;
    int pad_t = 22;
    int pad_b = focused ? 24 : 15;
    int cx = x + pad_l;
    int cy = y + pad_t;
    int cw = w - pad_l - pad_r;
    int ch = h - pad_t - pad_b;
    if (cw < 40 || ch < 30) return;

    ag_panel(cx, cy, cw, ch, COL_WELL_DARK, AG_BORDER);
    ClipRect clip = { cx + 1, cy + 1, cx + cw - 2, cy + ch - 2 };

    int ox = cx + cw / 2;
    int oy = cy + ch / 2;
    int min_dim = ag_min(cw, ch);
    int R = (min_dim * 38) / 100; /* Unit circle radius |z|=1 with ~1.3x frame margin */
    if (R < 20) R = 20;

    /* Interactive Z-Plane pole placement in Biquad mode! */
    if (clicked && g_dsp.filt_type != FILT_MA_FIR && ag_hit(mx, my, cx, cy, cw, ch)) {
        int dx = mx - ox;
        int dy = oy - my; /* +Im is up */
        vu_u64 r2_px = (vu_u64)((vu_i64)dx * dx + (vu_i64)dy * dy);
        int r_px = (int)dsp_isqrt64(r2_px);
        if (r_px >= 4 && r_px < R) {
            int deg = ag_abs(dsp_atan2_deg(dy, dx));
            int new_fc = ag_clamp((deg * DSP_NYQ) / 180, DSP_FC_MIN, DSP_FC_MAX);
            new_fc = ((new_fc + 12) / 25) * 25;
            new_fc = ag_clamp(new_fc, DSP_FC_MIN, DSP_FC_MAX);

            /* a2 = r^2 = (1 - alpha) / (1 + alpha) => alpha = (1 - r^2) / (1 + r^2) */
            vu_i64 r_q12 = ((vu_i64)r_px * Q12_ONE) / R;
            if (r_q12 > 4055LL) r_q12 = 4055LL;
            vu_i64 r2_q12 = (r_q12 * r_q12) >> Q12_SHIFT;
            vu_i64 alpha_q16 = ((Q12_ONE - r2_q12) * (vu_i64)Q16_ONE) / (Q12_ONE + r2_q12);
            if (alpha_q16 < 100LL) alpha_q16 = 100LL;
            int ang = (int)(((vu_i64)new_fc * 65536LL + (DSP_FS / 2)) / DSP_FS);
            int sw = dsp_sin_q16(ang);
            int new_q = (int)(((vu_i64)sw * 50LL + alpha_q16 / 2LL) / alpha_q16);
            new_q = ag_clamp(new_q, DSP_Q_MIN, DSP_Q_MAX);

            g_dsp.fc_hz = new_fc;
            g_dsp.q_x100 = new_q;
            *param_dirty = 1;
        }
    }

    /* Shaded stability interior |z| < 1 */
    clip_fill_circle(&clip, ox, oy, R, COL_ROC_IN);

    /* Subtle |z| = 0.5 inner dashed ring */
    int r_half = R / 2;
    for (int d = 0; d < 360; d += 12) {
        int px = ox + (ag_cos256(d) * r_half) / 256;
        int py = oy - (ag_sin256(d) * r_half) / 256;
        clip_px(&clip, px, py, COL_GRID_MAJOR);
    }

    /* Real & Imaginary axes */
    ag_rect(cx + 1, oy, cw - 2, 1, COL_GRID_AXIS);
    ag_rect(ox, cy + 1, 1, ch - 2, COL_GRID_AXIS);

    /* Crisp Unit Circle |z| = 1 */
    clip_circle(&clip, ox, oy, R, COL_UNIT_RING);

    /* Axis reference labels */
    ag_text(ox + R + 7, oy - 3, "+1", AG_MUTED);
    ag_text(ox - R - 19, oy - 3, "-1", AG_MUTED);
    ag_text(ox + 3, oy - R - 8, "+j", AG_MUTED);
    ag_text(ox + 3, oy + R + 2, "-j", AG_MUTED);

    if (focused) {
        /* Extra unit-circle frequency markers at 1k, 2k, 3k Hz */
        int x1k = ox + (R * 707) / 1000;
        int y1k = oy - (R * 707) / 1000;
        clip_px(&clip, x1k, y1k, AG_TEXT);
        ag_text(x1k + 4, y1k - 7, "1kHz", AG_MUTED);
        ag_text(ox - 12, oy - R - 18, "2kHz", AG_MUTED);
        int x3k = ox - (R * 707) / 1000;
        int y3k = oy - (R * 707) / 1000;
        ag_text(x3k - 28, y3k - 7, "3kHz", AG_MUTED);
    }

    /* Plot Zeros ('O' rings in cyan) */
    for (int i = 0; i < g_dsp.num_zeros; ++i) {
        int zx = ox + (g_dsp.zeros[i].re * R) / Q12_ONE;
        int zy = oy - (g_dsp.zeros[i].im * R) / Q12_ONE;
        int zr = focused ? 5 : 4;
        clip_circle(&clip, zx, zy, zr, COL_ZERO);
        clip_circle(&clip, zx, zy, zr - 1, COL_ZERO);
    }

    /* Indicate double zero multiplicity (e.g. LPF at -1, HPF at +1) */
    if (g_dsp.num_zeros == 2 &&
        ag_abs(g_dsp.zeros[0].re - g_dsp.zeros[1].re) < 32 &&
        ag_abs(g_dsp.zeros[0].im - g_dsp.zeros[1].im) < 32) {
        int zx = ox + (g_dsp.zeros[0].re * R) / Q12_ONE;
        int zy = oy - (g_dsp.zeros[0].im * R) / Q12_ONE;
        int tx = (zx > ox) ? (zx - 16) : (zx + 6);
        ag_text(tx, zy + 6, "x2", COL_ZERO);
    }

    /* Plot Poles ('X' crosses in coral/amber) + radial magnitude vectors */
    unsigned pcol = (g_dsp.stability == STAB_MARGINAL) ? COL_POLE_MARG : COL_POLE;
    if (g_dsp.origin_pole_mult > 0) {
        clip_cross(&clip, ox, oy, focused ? 5 : 4, pcol);
        char mult[8];
        mult[0] = 'x'; mult[1] = 0;
        s_cat_int(mult, (int)sizeof(mult), g_dsp.origin_pole_mult);
        ag_text(ox + 6, oy + 4, mult, pcol);
    } else {
        for (int i = 0; i < g_dsp.num_poles; ++i) {
            int px = ox + (g_dsp.poles[i].re * R) / Q12_ONE;
            int py = oy - (g_dsp.poles[i].im * R) / Q12_ONE;
            clip_line_a(&clip, ox, oy, px, py, pcol, 90);
            clip_cross(&clip, px, py, focused ? 5 : 4, pcol);
        }
    }

    /* Top-left |p| telemetry + Top-right Stability Pill inside Z-plane */
    char rbuf[20];
    rbuf[0] = 0;
    s_cat(rbuf, (int)sizeof(rbuf), "|p|=");
    s_cat_fixed3(rbuf, (int)sizeof(rbuf), g_dsp.max_pole_r_q12, Q12_ONE, 0);
    ag_text(cx + 4, cy + 3, rbuf, pcol);

    ag_text(cx + 4, cy + ch - 10, "X:POLE O:ZERO", AG_MUTED);

    /* Bottom info line */
    int ly = cy + ch + 3;
    if (!focused) {
        char info[36];
        info[0] = 0;
        if (g_dsp.filt_type == FILT_MA_FIR) {
            s_cat(info, (int)sizeof(info), "FIR: ");
            s_cat_int(info, (int)sizeof(info), g_dsp.num_zeros);
            s_cat(info, (int)sizeof(info), " zeros on |z|=1");
        } else {
            s_cat(info, (int)sizeof(info), "p=");
            s_cat_fixed3(info, (int)sizeof(info), g_dsp.poles[0].re, Q12_ONE, 0);
            s_cat(info, (int)sizeof(info), "+/-j");
            s_cat_fixed3(info, (int)sizeof(info), ag_abs(g_dsp.poles[0].im), Q12_ONE, 0);
        }
        ag_text_clip(cx, ly, cw, info, AG_MUTED);
    } else {
        char foot[80];
        foot[0] = 0;
        if (g_dsp.filt_type == FILT_MA_FIR) {
            s_cat(foot, (int)sizeof(foot), "ALL-ZERO FIR: ");
            s_cat_int(foot, (int)sizeof(foot), g_dsp.origin_pole_mult);
            s_cat(foot, (int)sizeof(foot), " poles at z=0, ");
            s_cat_int(foot, (int)sizeof(foot), g_dsp.num_zeros);
            s_cat(foot, (int)sizeof(foot), " zeros on |z|=1 (Always STABLE)");
        } else {
            s_cat(foot, (int)sizeof(foot), "POLE: ");
            s_cat_fixed3(foot, (int)sizeof(foot), g_dsp.poles[0].re, Q12_ONE, 0);
            s_cat(foot, (int)sizeof(foot), "+/-j");
            s_cat_fixed3(foot, (int)sizeof(foot), ag_abs(g_dsp.poles[0].im), Q12_ONE, 0);
            s_cat(foot, (int)sizeof(foot), "  ang=");
            s_cat_int(foot, (int)sizeof(foot), g_dsp.pole_angle_deg);
            s_cat(foot, (int)sizeof(foot), "d  margin=");
            s_cat_fixed3(foot, (int)sizeof(foot), Q12_ONE - g_dsp.max_pole_r_q12, Q12_ONE, 0);
        }
        ag_text_clip(cx, y + h - 10, cw, foot, AG_TEXT);
    }
}

/* --- Right Engineering Control Rack --- */

static void draw_control_rack(int clicked, int mx, int my, unsigned now_ms,
                              int *param_dirty, int *scope_dirty) {
    ag_panel(RACK_X, RACK_Y, RACK_W, RACK_H, AG_PANEL, AG_BORDER);

    /* Section 1: View Mode (2x2 Dashboard or Focus 1..4) */
    ag_text(RACK_IX, 31, "VIEW (0:2x2 1-4)", AG_MUTED);
    if (ag_button(RACK_IX, 40, 34, 16, "2x2", g_dsp.view_mode == VIEW_QUAD,
                  AG_ACCENT, clicked, mx, my)) {
        g_dsp.view_mode = VIEW_QUAD;
    }
    static const char *const vlbl[4] = { "1", "2", "3", "4" };
    for (int i = 0; i < 4; ++i) {
        int bx = RACK_IX + 36 + i * 31;
        if (ag_button(bx, 40, 29, 16, vlbl[i], g_dsp.view_mode == (i + 1),
                      AG_ACCENT, clicked, mx, my)) {
            g_dsp.view_mode = (g_dsp.view_mode == (i + 1)) ? VIEW_QUAD : (i + 1);
        }
    }

    ag_rect(RACK_IX, 59, RACK_IW, 1, AG_BORDER);

    /* Section 2: Filter Topology (Biquad IIR + Moving-Average FIR) */
    ag_text(RACK_IX, 63, "FILTER TOPOLOGY", AG_MUTED);
    if (ag_button(RACK_IX, 72, 51, 16, "LPF", g_dsp.filt_type == FILT_LPF,
                  AG_ACCENT, clicked, mx, my)) {
        g_dsp.filt_type = FILT_LPF;
        *param_dirty = 1;
    }
    if (ag_button(RACK_IX + 53, 72, 51, 16, "HPF", g_dsp.filt_type == FILT_HPF,
                  AG_ACCENT, clicked, mx, my)) {
        g_dsp.filt_type = FILT_HPF;
        *param_dirty = 1;
    }
    if (ag_button(RACK_IX + 106, 72, 52, 16, "BPF", g_dsp.filt_type == FILT_BPF,
                  AG_ACCENT, clicked, mx, my)) {
        g_dsp.filt_type = FILT_BPF;
        *param_dirty = 1;
    }
    if (ag_button(RACK_IX, 90, 78, 16, "NOTCH", g_dsp.filt_type == FILT_NOTCH,
                  AG_ACCENT2, clicked, mx, my)) {
        g_dsp.filt_type = FILT_NOTCH;
        *param_dirty = 1;
    }
    if (ag_button(RACK_IX + 80, 90, 78, 16, "MA-FIR", g_dsp.filt_type == FILT_MA_FIR,
                  AG_OK, clicked, mx, my)) {
        g_dsp.filt_type = FILT_MA_FIR;
        g_dsp.fir_taps = fir_taps_from_fc(g_dsp.fc_hz);
        *param_dirty = 1;
    }

    ag_rect(RACK_IX, 109, RACK_IW, 1, AG_BORDER);

    /* Section 3: Interactive Cutoff Frequency & Resonance/Q (or FIR Taps) Sliders */
    ag_text(RACK_IX, 113, "DESIGN (Fs=8000Hz)", AG_MUTED);

    char fbuf[16];
    fbuf[0] = 0;
    s_cat_int(fbuf, (int)sizeof(fbuf), g_dsp.fc_hz);
    s_cat(fbuf, (int)sizeof(fbuf), "Hz");
    int fc_step = g_dsp.fc_hz / 25; /* 25 Hz crisp steps: 200..3600 Hz */
    if (dsp_slider(RACK_IX, 122, RACK_IW, 17, "CUTOFF", fbuf,
                   &fc_step, DSP_FC_MIN / 25, DSP_FC_MAX / 25,
                   COL_BODE_M3DB, clicked, mx, my)) {
        g_dsp.fc_hz = fc_step * 25;
        if (g_dsp.filt_type == FILT_MA_FIR) {
            g_dsp.fir_taps = fir_taps_from_fc(g_dsp.fc_hz);
        }
        *param_dirty = 1;
    }

    if (g_dsp.filt_type == FILT_MA_FIR) {
        char tbuf[16];
        tbuf[0] = 0;
        s_cat_int(tbuf, (int)sizeof(tbuf), g_dsp.fir_taps);
        s_cat(tbuf, (int)sizeof(tbuf), " tap");
        if (dsp_slider(RACK_IX, 141, RACK_IW, 17, "FIR N", tbuf,
                       &g_dsp.fir_taps, DSP_FIR_MIN, DSP_FIR_MAX,
                       AG_OK, clicked, mx, my)) {
            g_dsp.fc_hz = fir_fc_from_taps(g_dsp.fir_taps);
            *param_dirty = 1;
        }
    } else {
        char qbuf[16];
        qbuf[0] = 0;
        s_cat_x100(qbuf, (int)sizeof(qbuf), g_dsp.q_x100);
        int q_step = g_dsp.q_x100 / 5; /* 0.05 Q steps: 0.50..8.00 */
        if (dsp_slider(RACK_IX, 141, RACK_IW, 17, "RES Q", qbuf,
                       &q_step, DSP_Q_MIN / 5, DSP_Q_MAX / 5,
                       AG_ACCENT2, clicked, mx, my)) {
            g_dsp.q_x100 = q_step * 5;
            *param_dirty = 1;
        }
    }

    ag_rect(RACK_IX, 161, RACK_IW, 1, AG_BORDER);

    /* Section 4: Test Signal Selector */
    ag_text(RACK_IX, 165, "TEST SIGNAL", AG_MUTED);
    if (ag_button(RACK_IX, 174, 78, 16, "SINE+", g_dsp.sig_type == SIG_MULTITONE,
                  COL_SCOPE_OUT, clicked, mx, my)) {
        g_dsp.sig_type = SIG_MULTITONE;
        *scope_dirty = 1;
    }
    if (ag_button(RACK_IX + 80, 174, 78, 16, "SQUARE", g_dsp.sig_type == SIG_SQUARE,
                  COL_SCOPE_OUT, clicked, mx, my)) {
        g_dsp.sig_type = SIG_SQUARE;
        *scope_dirty = 1;
    }
    if (ag_button(RACK_IX, 192, 78, 16, "CHIRP", g_dsp.sig_type == SIG_CHIRP,
                  COL_SCOPE_OUT, clicked, mx, my)) {
        g_dsp.sig_type = SIG_CHIRP;
        *scope_dirty = 1;
    }
    if (ag_button(RACK_IX + 80, 192, 78, 16, "NOISY", g_dsp.sig_type == SIG_NOISY,
                  COL_SCOPE_OUT, clicked, mx, my)) {
        g_dsp.sig_type = SIG_NOISY;
        *scope_dirty = 1;
    }

    ag_rect(RACK_IX, 211, RACK_IW, 1, AG_BORDER);

    /* Section 5: Real-Time Coefficients & Filter Telemetry Well */
    ag_panel(RACK_IX, 214, RACK_IW, 70, AG_WELL, AG_BORDER);
    char l[36];

    if (g_dsp.filt_type == FILT_MA_FIR) {
        ag_text_clip(RACK_IX + 4, 219, RACK_IW - 8, "MOVING-AVG FIR (ALL-ZERO)", AG_OK);

        l[0] = 0;
        s_cat(l, (int)sizeof(l), "TAPS:");
        s_cat_int(l, (int)sizeof(l), g_dsp.fir_taps);
        s_cat(l, (int)sizeof(l), "  b[k]:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.b0, Q16_ONE, 0);
        ag_text_clip(RACK_IX + 4, 229, RACK_IW - 8, l, AG_TEXT);

        l[0] = 0;
        s_cat(l, (int)sizeof(l), "POLES:0  ZEROS:");
        s_cat_int(l, (int)sizeof(l), g_dsp.num_zeros);
        ag_text_clip(RACK_IX + 4, 239, RACK_IW - 8, l, AG_MUTED);
    } else {
        l[0] = 0;
        s_cat(l, (int)sizeof(l), "b0:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.b0, Q16_ONE, 1);
        s_cat(l, (int)sizeof(l), " b1:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.b1, Q16_ONE, 1);
        ag_text_clip(RACK_IX + 4, 219, RACK_IW - 8, l, AG_TEXT);

        l[0] = 0;
        s_cat(l, (int)sizeof(l), "b2:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.b2, Q16_ONE, 1);
        s_cat(l, (int)sizeof(l), " a1:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.a1, Q16_ONE, 1);
        ag_text_clip(RACK_IX + 4, 229, RACK_IW - 8, l, AG_TEXT);

        l[0] = 0;
        s_cat(l, (int)sizeof(l), "a2:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.a2, Q16_ONE, 1);
        s_cat(l, (int)sizeof(l), " |p|:");
        s_cat_fixed3(l, (int)sizeof(l), g_dsp.max_pole_r_q12, Q12_ONE, 0);
        ag_text_clip(RACK_IX + 4, 239, RACK_IW - 8, l, COL_BODE_LINE);
    }

    l[0] = 0;
    s_cat(l, (int)sizeof(l), "-3dB:");
    s_cat_int(l, (int)sizeof(l), g_dsp.m3db_hz);
    s_cat(l, (int)sizeof(l), " PK:");
    s_cat_tenths(l, (int)sizeof(l), g_dsp.peak_db10, 1);
    ag_text_clip(RACK_IX + 4, 249, RACK_IW - 8, l, COL_BODE_M3DB);

    l[0] = 0;
    s_cat(l, (int)sizeof(l), "250:");
    s_cat_tenths(l, (int)sizeof(l), ag_max(g_dsp.bode_db10[25], -480), 1);
    s_cat(l, (int)sizeof(l), " 3k:");
    s_cat_tenths(l, (int)sizeof(l), ag_max(g_dsp.bode_db10[300], -480), 1);
    ag_text_clip(RACK_IX + 4, 259, RACK_IW - 8, l, AG_MUTED);

    /* Stability status & overshoot line */
    unsigned st_col = (g_dsp.stability == STAB_UNSTABLE) ? AG_DANGER
                    : ((g_dsp.stability == STAB_MARGINAL) ? AG_WARN : AG_OK);
    const char *st_txt = (g_dsp.stability == STAB_UNSTABLE) ? "UNSTABLE"
                       : ((g_dsp.stability == STAB_MARGINAL) ? "MARGINAL" : "STABLE");
    l[0] = 0;
    s_cat(l, (int)sizeof(l), "OS:");
    s_cat_int(l, (int)sizeof(l), g_dsp.overshoot_pct);
    s_cat(l, (int)sizeof(l), "%");
    ag_text(RACK_IX + 4, 271, l, COL_STEP_LINE);
    int stw = ag_slen(st_txt) * 6;
    ag_text(RACK_IX + RACK_IW - stw - 4, 271, st_txt, st_col);

    ag_rect(RACK_IX, 287, RACK_IW, 1, AG_BORDER);

    /* Section 6: Actions & WAV/BMP Exports */
    if (ag_button(RACK_IX, 291, 51, 19, g_dsp.paused ? "HOLD" : "RUN",
                  !g_dsp.paused, g_dsp.paused ? AG_WARN : AG_OK, clicked, mx, my)) {
        g_dsp.paused = !g_dsp.paused;
    }
    if (ag_button(RACK_IX + 53, 291, 51, 19, "AUD", 0, AG_ACCENT2, clicked, mx, my)) {
        dsp_audition_audio(now_ms);
    }
    if (ag_button(RACK_IX + 106, 291, 52, 19, "RST", 0, AG_BORDER2, clicked, mx, my)) {
        g_dsp.filt_type = FILT_LPF;
        g_dsp.fc_hz = 1000;
        g_dsp.q_x100 = 180;
        g_dsp.fir_taps = fir_taps_from_fc(1000);
        g_dsp.sig_type = SIG_MULTITONE;
        g_dsp.view_mode = VIEW_QUAD;
        g_dsp.paused = 0;
        *param_dirty = 1;
        dsp_set_toast("RESET DEFAULTS", now_ms, 1500u);
    }

    if (ag_button(RACK_IX, 313, 78, 21, "WAV (W)", 0, AG_ACCENT, clicked, mx, my)) {
        dsp_export_wav(now_ms);
    }
    if (ag_button(RACK_IX + 80, 313, 78, 21, "BMP (S)", 0, AG_OK, clicked, mx, my)) {
        g_dsp.pending_bmp = 1;
    }
}

/* --- Full 640x360 Studio Frame Render --- */

static void dsp_render_frame(int clicked, int mx, int my, unsigned now_ms,
                             int *param_dirty, int *scope_dirty) {
    ag_clear(AG_BG);

    /* Top Bar Pill */
    char pill[40];
    pill[0] = 0;
    if (g_dsp.toast[0] && (int)(g_dsp.toast_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_dsp.toast, (int)sizeof(pill));
    } else {
        s_cat(pill, (int)sizeof(pill), g_filt_short[g_dsp.filt_type]);
        s_cat(pill, (int)sizeof(pill), " ");
        s_cat_int(pill, (int)sizeof(pill), g_dsp.fc_hz);
        s_cat(pill, (int)sizeof(pill), "Hz ");
        if (g_dsp.filt_type == FILT_MA_FIR) {
            s_cat(pill, (int)sizeof(pill), "N=");
            s_cat_int(pill, (int)sizeof(pill), g_dsp.fir_taps);
        } else {
            s_cat(pill, (int)sizeof(pill), "Q=");
            s_cat_x100(pill, (int)sizeof(pill), g_dsp.q_x100);
        }
    }
    ag_topbar("VIBEDSP", "Biquad & FIR Filter Lab", pill);

    /* Left Plot Workspace: 2x2 Dashboard OR Full-Focus 1..4 */
    if (g_dsp.view_mode == VIEW_QUAD) {
        int x0 = WS_X;
        int x1 = WS_X + QUAD_W + QUAD_GAP;
        int y0 = WS_Y;
        int y1 = WS_Y + QUAD_H + QUAD_GAP;
        draw_plot_bode(x0, y0, QUAD_W, QUAD_H, 0, clicked, mx, my, param_dirty);
        draw_plot_scope(x1, y0, QUAD_W, QUAD_H, 0, clicked, mx, my);
        draw_plot_impulse_step(x0, y1, QUAD_W, QUAD_H, 0, clicked, mx, my);
        draw_plot_zplane(x1, y1, QUAD_W, QUAD_H, 0, clicked, mx, my, param_dirty);
    } else if (g_dsp.view_mode == VIEW_BODE) {
        draw_plot_bode(WS_X, WS_Y, WS_W, WS_H, 1, clicked, mx, my, param_dirty);
    } else if (g_dsp.view_mode == VIEW_SCOPE) {
        draw_plot_scope(WS_X, WS_Y, WS_W, WS_H, 1, clicked, mx, my);
    } else if (g_dsp.view_mode == VIEW_IMP) {
        draw_plot_impulse_step(WS_X, WS_Y, WS_W, WS_H, 1, clicked, mx, my);
    } else {
        draw_plot_zplane(WS_X, WS_Y, WS_W, WS_H, 1, clicked, mx, my, param_dirty);
    }

    /* Right Engineering Control Rack */
    draw_control_rack(clicked, mx, my, now_ms, param_dirty, scope_dirty);

    /* Bottom Status Bar */
    const char *left = g_dsp.status_msg[0]
        ? g_dsp.status_msg
        : "0:2x2 1-4:Zoom F:Filt G:Sig +/-:Fc ,/.:Q W:WAV S:BMP Q:Quit";
    ag_statusbar(left, g_filt_name[g_dsp.filt_type]);
}

/* --- Initialization & Memory Allocation --- */

static int dsp_alloc_buffers(int open_canvas) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_dsp.wav_pcm) {
        g_dsp.wav_pcm = (unsigned char *)vibe_alloc(WAV_SAMPLES);
        if (!g_dsp.wav_pcm) return -VIBE_ENOMEM;
    }
    if (!g_dsp.aud_pcm) {
        g_dsp.aud_pcm = (short *)vibe_alloc(AUD_SAMPLES * sizeof(short));
        if (!g_dsp.aud_pcm) return -VIBE_ENOMEM;
    }
    if (open_canvas) {
        return ag_init();
    }
    return 0;
}

static void dsp_reset_params(void) {
    g_dsp.filt_type = FILT_LPF;
    g_dsp.fc_hz = 1000;
    g_dsp.q_x100 = 180; /* Q = 1.80: crisp resonant peak, visible ringing & poles */
    g_dsp.fir_taps = fir_taps_from_fc(1000);
    g_dsp.sig_type = SIG_MULTITONE;
    g_dsp.view_mode = VIEW_QUAD;
    g_dsp.paused = 0;
    g_dsp.anim_tick = 0u;
    g_dsp.pending_bmp = 0;
    g_dsp.toast[0] = 0;
    ag_scpy(g_dsp.status_msg,
            "0:2x2 1-4:Zoom F:Filt G:Sig +/-:Fc ,/.:Q W:WAV S:BMP Q:Quit",
            (int)sizeof(g_dsp.status_msg));
}

static void dsp_init_defaults(void) {
    unsigned char *saved_wav = g_dsp.wav_pcm;
    short *saved_aud = g_dsp.aud_pcm;
    vu_memset(&g_dsp, 0, sizeof(g_dsp));
    g_dsp.wav_pcm = saved_wav;
    g_dsp.aud_pcm = saved_aud;
    dsp_reset_params();
}

/* --- Keyboard Handler --- */

static int dsp_handle_key(int key, unsigned now_ms, int *param_dirty, int *scope_dirty) {
    if (key == 'q' || key == 'Q' || key == 27) return 1;

    if (key == '0' || key == '\t') {
        g_dsp.view_mode = VIEW_QUAD;
        ag_scpy(g_dsp.status_msg, "View: 2x2 Synchronized DSP Dashboard",
                (int)sizeof(g_dsp.status_msg));
    } else if (key >= '1' && key <= '4') {
        int v = key - '0';
        g_dsp.view_mode = (g_dsp.view_mode == v) ? VIEW_QUAD : v;
        if (g_dsp.view_mode == VIEW_QUAD) {
            ag_scpy(g_dsp.status_msg, "View: 2x2 Synchronized DSP Dashboard",
                    (int)sizeof(g_dsp.status_msg));
        } else if (v == VIEW_BODE) {
            ag_scpy(g_dsp.status_msg, "Focus 1: Bode Magnitude (click plot to tune Fc)",
                    (int)sizeof(g_dsp.status_msg));
        } else if (v == VIEW_SCOPE) {
            ag_scpy(g_dsp.status_msg, "Focus 2: Live Time-Domain Input vs Filtered Scope",
                    (int)sizeof(g_dsp.status_msg));
        } else if (v == VIEW_IMP) {
            ag_scpy(g_dsp.status_msg, "Focus 3: Discrete Impulse h[n] & Step s[n] Response",
                    (int)sizeof(g_dsp.status_msg));
        } else {
            ag_scpy(g_dsp.status_msg, "Focus 4: Z-Plane Pole-Zero (click circle to place pole)",
                    (int)sizeof(g_dsp.status_msg));
        }
    } else if (key == 'f' || key == 'F') {
        g_dsp.filt_type = (g_dsp.filt_type + 1) % FILT_COUNT;
        if (g_dsp.filt_type == FILT_MA_FIR) {
            g_dsp.fir_taps = fir_taps_from_fc(g_dsp.fc_hz);
        }
        *param_dirty = 1;
    } else if (key == 'g' || key == 'G') {
        g_dsp.sig_type = (g_dsp.sig_type + 1) % SIG_COUNT;
        *scope_dirty = 1;
    } else if (key == '-' || key == '_' || key == '[') {
        g_dsp.fc_hz = ag_clamp(g_dsp.fc_hz - 50, DSP_FC_MIN, DSP_FC_MAX);
        if (g_dsp.filt_type == FILT_MA_FIR) g_dsp.fir_taps = fir_taps_from_fc(g_dsp.fc_hz);
        *param_dirty = 1;
    } else if (key == '=' || key == '+' || key == ']') {
        g_dsp.fc_hz = ag_clamp(g_dsp.fc_hz + 50, DSP_FC_MIN, DSP_FC_MAX);
        if (g_dsp.filt_type == FILT_MA_FIR) g_dsp.fir_taps = fir_taps_from_fc(g_dsp.fc_hz);
        *param_dirty = 1;
    } else if (key == ',' || key == '<') {
        if (g_dsp.filt_type == FILT_MA_FIR) {
            g_dsp.fir_taps = ag_clamp(g_dsp.fir_taps - 1, DSP_FIR_MIN, DSP_FIR_MAX);
            g_dsp.fc_hz = fir_fc_from_taps(g_dsp.fir_taps);
        } else {
            g_dsp.q_x100 = ag_clamp(g_dsp.q_x100 - 20, DSP_Q_MIN, DSP_Q_MAX);
        }
        *param_dirty = 1;
    } else if (key == '.' || key == '>') {
        if (g_dsp.filt_type == FILT_MA_FIR) {
            g_dsp.fir_taps = ag_clamp(g_dsp.fir_taps + 1, DSP_FIR_MIN, DSP_FIR_MAX);
            g_dsp.fc_hz = fir_fc_from_taps(g_dsp.fir_taps);
        } else {
            g_dsp.q_x100 = ag_clamp(g_dsp.q_x100 + 20, DSP_Q_MIN, DSP_Q_MAX);
        }
        *param_dirty = 1;
    } else if (key == ' ') {
        g_dsp.paused = !g_dsp.paused;
        ag_scpy(g_dsp.status_msg,
                g_dsp.paused ? "Scope HOLD (Space to resume)" : "Scope RUNNING",
                (int)sizeof(g_dsp.status_msg));
    } else if (key == 'w' || key == 'W') {
        dsp_export_wav(now_ms);
    } else if (key == 's' || key == 'S') {
        g_dsp.pending_bmp = 1;
    } else if (key == 'a' || key == 'A') {
        dsp_audition_audio(now_ms);
    } else if (key == 'r' || key == 'R') {
        g_dsp.filt_type = FILT_LPF;
        g_dsp.fc_hz = 1000;
        g_dsp.q_x100 = 180;
        g_dsp.fir_taps = fir_taps_from_fc(1000);
        g_dsp.sig_type = SIG_MULTITONE;
        g_dsp.view_mode = VIEW_QUAD;
        g_dsp.paused = 0;
        *param_dirty = 1;
        dsp_set_toast("RESET DEFAULTS", now_ms, 1500u);
    }

    return 0;
}

/* --- CLI Help & Automated Self-Test --- */

static void dsp_print_help(void) {
    vibe_print(
        "VibeDSP - Interactive Biquad IIR & FIR Digital Filter Design Laboratory (640x360)\n"
        "Usage: vibedsp [--help | --self-test]\n"
        "  (no args)    Launch 640x360 interactive 4-plot DSP studio\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify LPF (passes 250Hz, attenuates 3000Hz), HPF (blocks DC,\n"
        "               passes 3000Hz), BPF/Notch/FIR math, export /home/user/vibedsp-test.bmp,\n"
        "               and print 'vibedsp: OK'\n"
        "\n"
        "Interactive Controls:\n"
        "  0 / Tab      2x2 Synchronized Studio Dashboard\n"
        "  1-4          Full-Focus toggle (1:Bode 2:Scope 3:Impulse/Step 4:Z-Plane)\n"
        "  F            Cycle Filter (LPF, HPF, BPF, Notch, Moving-Average FIR)\n"
        "  G            Cycle Test Signal (Multi-Tone Sine, Square, Chirp, Noisy)\n"
        "  - / +        Adjust Cutoff Frequency (200..3600 Hz) [or click Bode plot]\n"
        "  , / .        Adjust Resonance Q (0.50..8.00) / FIR Taps [or click Z-Plane]\n"
        "  Space        Pause / Resume live scope animation\n"
        "  A            Audition 0.5s filtered signal via VibeOS audio\n"
        "  W            Export filtered signal WAV (/home/user/filtered.wav)\n"
        "  S            Export studio screenshot BMP (/home/user/vibedsp.bmp)\n"
        "  R            Reset default filter & view\n"
        "  Q / Esc      Quit cleanly\n"
    );
}

/* Measure steady-state RMS of the currently designed filter driven by pure tone (or DC if freq=0). */
static int measure_filter_tone_rms(int freq_hz) {
    FilterState st;
    filter_state_reset(&st);
    vu_u64 sum_sq = 0ULL;
    const int warmup = 256;
    const int meas = 256;

    for (int n = 0; n < warmup + meas; ++n) {
        int x;
        if (freq_hz == 0) {
            x = Q12_ONE;
        } else {
            int ang = (int)(((vu_i64)n * (vu_i64)freq_hz * 65536LL / DSP_FS) & 65535LL);
            x = dsp_sin_q16(ang) >> 4; /* Amplitude = Q12_ONE (4096) */
        }
        int y = dsp_filter_sample(&st, x);
        if (n >= warmup) {
            sum_sq += (vu_u64)((vu_i64)y * (vu_i64)y);
        }
    }
    return (int)dsp_isqrt64(sum_sq / (vu_u64)meas);
}

static int dsp_run_self_test(void) {
    dsp_init_defaults();
    if (dsp_alloc_buffers(0) < 0) {
        vibe_print("vibedsp: FAIL alloc\n");
        return 1;
    }

    /* 1. Low-Pass Biquad (fc = 1000 Hz, Q = 0.71 Butterworth):
     *    Must pass 250 Hz and strongly attenuate 3000 Hz (both Bode and time-domain!). */
    g_dsp.filt_type = FILT_LPF;
    g_dsp.fc_hz = 1000;
    g_dsp.q_x100 = 71;
    dsp_design_and_analyze();

    if (g_dsp.stability != STAB_STABLE || g_dsp.max_pole_r_q12 >= Q12_ONE) {
        vibe_print("vibedsp: FAIL LPF stability\n");
        return 1;
    }
    if (g_dsp.bode_db10[25] < -20 || g_dsp.bode_db10[300] > -150) {
        vibe_print("vibedsp: FAIL LPF Bode response\n");
        return 1;
    }
    int lpf_rms_250 = measure_filter_tone_rms(250);
    int lpf_rms_3000 = measure_filter_tone_rms(3000);
    /* Ideal input sine RMS = 4096 / sqrt(2) ~= 2896.
     * LPF @ 1kHz passes 250Hz (~2888) and attenuates 3000Hz (~120). */
    if (lpf_rms_250 < 2400 || lpf_rms_3000 > 400) {
        vibe_print("vibedsp: FAIL LPF time-domain filtering\n");
        return 1;
    }

    /* 2. High-Pass Biquad (fc = 1000 Hz, Q = 0.71):
     *    Must attenuate DC and cleanly pass 3000 Hz (both Bode and time-domain!). */
    g_dsp.filt_type = FILT_HPF;
    g_dsp.fc_hz = 1000;
    g_dsp.q_x100 = 71;
    dsp_design_and_analyze();

    if (g_dsp.stability != STAB_STABLE || g_dsp.max_pole_r_q12 >= Q12_ONE) {
        vibe_print("vibedsp: FAIL HPF stability\n");
        return 1;
    }
    if (g_dsp.bode_db10[0] > -400 || g_dsp.bode_db10[300] < -20) {
        vibe_print("vibedsp: FAIL HPF Bode response\n");
        return 1;
    }
    int hpf_rms_dc = measure_filter_tone_rms(0);
    int hpf_rms_3000 = measure_filter_tone_rms(3000);
    if (hpf_rms_dc > 30 || hpf_rms_3000 < 2400) {
        vibe_print("vibedsp: FAIL HPF time-domain filtering\n");
        return 1;
    }

    /* 3. Verify Band-Pass, Notch, and Moving-Average FIR designs */
    g_dsp.filt_type = FILT_BPF;
    g_dsp.fc_hz = 1000;
    g_dsp.q_x100 = 200;
    dsp_design_and_analyze();
    if (g_dsp.bode_db10[100] < -10 || g_dsp.bode_db10[25] > -60 || g_dsp.bode_db10[300] > -60) {
        vibe_print("vibedsp: FAIL BPF response\n");
        return 1;
    }

    g_dsp.filt_type = FILT_NOTCH;
    g_dsp.fc_hz = 1000;
    g_dsp.q_x100 = 200;
    dsp_design_and_analyze();
    if (g_dsp.bode_db10[100] > -200 || g_dsp.bode_db10[25] < -30 || g_dsp.bode_db10[300] < -30) {
        vibe_print("vibedsp: FAIL Notch response\n");
        return 1;
    }

    g_dsp.filt_type = FILT_MA_FIR;
    g_dsp.fc_hz = 500;
    g_dsp.fir_taps = fir_taps_from_fc(500);
    dsp_design_and_analyze();
    if (g_dsp.stability != STAB_STABLE || g_dsp.max_pole_r_q12 != 0 ||
        g_dsp.num_zeros != g_dsp.fir_taps - 1 ||
        g_dsp.bode_db10[0] < -5 || g_dsp.bode_db10[300] > -60 ||
        g_dsp.imp_q12[g_dsp.fir_taps] != 0) {
        vibe_print("vibedsp: FAIL MA-FIR response\n");
        return 1;
    }

    /* 4. Render showcase 2x2 studio frame offscreen & export /home/user/vibedsp-test.bmp */
    dsp_reset_params();
    dsp_design_and_analyze();
    dsp_update_scope();
    int p_dirty = 0, s_dirty = 0;
    dsp_render_frame(0, 0, 0, 0u, &p_dirty, &s_dirty);

    const char *test_bmp = "/home/user/vibedsp-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibedsp: FAIL bmp save\n");
        return 1;
    }
    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 14) != 40u ||
        ag_rd16(ag_io_scratch + 26) != 1u ||
        ag_rd16(ag_io_scratch + 28) != 24u ||
        ag_rd32(ag_io_scratch + 18) == 0u ||
        ag_rd32(ag_io_scratch + 22) == 0u) {
        vibe_print("vibedsp: FAIL bmp verify\n");
        return 1;
    }

    vibe_print("vibedsp: OK\n");
    return 0;
}

/* --- Main Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            dsp_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return dsp_run_self_test();
        }
        vibe_print("vibedsp: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        dsp_print_help();
        return 1;
    }

    dsp_init_defaults();
    if (dsp_alloc_buffers(1) < 0) {
        vibe_print("vibedsp: failed to open 640x360 canvas\n");
        return 1;
    }

    dsp_design_and_analyze();
    dsp_update_scope();

    int running = 1;
    int dirty = 1;

    while (running) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        int param_dirty = 0;
        int scope_dirty = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (dsp_handle_key((int)k, now_ms, &param_dirty, &scope_dirty)) {
                running = 0;
                break;
            }
            dirty = 1;
        }
        if (!running) break;

        /* Poll next mouse click */
        int clicked = 0, mx = 0, my = 0;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
            dirty = 1;
        }

        /* Expire toast cleanly */
        if (g_dsp.toast[0] && (int)(now_ms - g_dsp.toast_until_ms) >= 0) {
            g_dsp.toast[0] = 0;
            dirty = 1;
        }

        /* Animate live time-domain scope waveform when running */
        if (!g_dsp.paused) {
            g_dsp.anim_tick++;
            scope_dirty = 1;
            dirty = 1;
        }

        if (param_dirty) {
            dsp_design_and_analyze();
            scope_dirty = 1;
            dirty = 1;
        }
        if (scope_dirty) {
            dsp_update_scope();
        }

        if (dirty) {
            int old_view = g_dsp.view_mode;
            int ui_param_dirty = 0;
            int ui_scope_dirty = 0;
            dsp_render_frame(clicked, mx, my, now_ms, &ui_param_dirty, &ui_scope_dirty);

            /* If a mouse click modified filter/signal/view state, immediately recompute & repaint */
            if (ui_param_dirty || ui_scope_dirty || g_dsp.view_mode != old_view) {
                if (ui_param_dirty) {
                    dsp_design_and_analyze();
                    ui_scope_dirty = 1;
                }
                if (ui_scope_dirty) dsp_update_scope();
                int d1 = 0, d2 = 0;
                dsp_render_frame(0, 0, 0, now_ms, &d1, &d2);
            }

            /* Export clean rendered BMP if requested via 's' or BMP button */
            if (g_dsp.pending_bmp) {
                g_dsp.pending_bmp = 0;
                dsp_export_bmp(now_ms);
                int d1 = 0, d2 = 0;
                dsp_render_frame(0, 0, 0, now_ms, &d1, &d2);
            }

            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(g_dsp.paused ? 30u : 28u);
    }

    return 0;
}
