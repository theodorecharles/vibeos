/* VibeScope — Dual-Channel Digital Storage Oscilloscope, Function Generator,
 * XY Lissajous & Real-Time 32-Band FFT Spectrum Analyzer for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer fixed-point DSP, Hann-windowed 64-pt integer DFT, rising/falling
 * edge trigger with hysteresis & holdoff, glowing CRT phosphor persistence,
 * automated live measurements, and 8-bit PCM WAV + 24-bit BMP export. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- DSP & Acquisition Constants --- */
#define VS_SAMPLE_RATE   8000u    /* 8000 Hz => 64-pt DFT bin spacing = 125 Hz exact */
#define VS_ACQ_LEN       2048     /* Deep acquisition memory (256 ms @ 8 kHz) */
#define VS_DFT_N         64       /* 64-point real DFT => 32 frequency bands */
#define VS_DFT_BANDS     32       /* Bins 0..31: 0 Hz .. 3875 Hz (125 Hz/bin) */
#define VS_BIN_HZ        125      /* Exact Hz per DFT bin (8000 / 64) */
#define VS_MEAS_LEN      512      /* Automated measurement window (64 ms) */
#define VS_WAV_SAMPLES   8000u    /* 1.00 s WAV export (<= 65492 WAV limit) */
#define VS_AUD_FRAMES    2000u    /* 250 ms audio preview burst */

/* --- 640x360 Studio Layout --- */
#define SCOPE_BEZEL_X    6
#define SCOPE_BEZEL_Y    26
#define SCOPE_BEZEL_W    424
#define SCOPE_BEZEL_H    264

#define SCOPE_X          8        /* Exact 420x260 CRT Phosphor Graticule */
#define SCOPE_Y          28
#define SCOPE_W          420
#define SCOPE_H          260
#define SCOPE_DIV_X      10       /* 10 horizontal major divisions (42 px each) */
#define SCOPE_DIV_Y      8        /* 8 vertical major divisions (32 px each) */
#define SCOPE_PX_DIV_X   42
#define SCOPE_PX_DIV_Y   32
#define SCOPE_TOP_PAD    2        /* (260 - 8*32) / 2 = 2 px top & bottom */
#define SCOPE_CY         130      /* Vertical center inside CRT (local Y) */
#define TRIG_LOCAL_X     84       /* 2 divisions pre-trigger (20% from left) */

#define MEAS_X           6
#define MEAS_Y           293
#define MEAS_W           424
#define MEAS_H           46

#define RACK_X           434
#define RACK_Y           26
#define RACK_W           200
#define RACK_H           313
#define RACK_IX          438
#define RACK_IW          192

/* --- CRT Phosphor & Instrument Palette --- */
#define COL_CRT_EDGE     0x04090fu
#define COL_CRT_CENTER   0x08131eu
#define COL_GRAT_MAJOR   0x173245u
#define COL_GRAT_AXIS    0x254f6bu
#define COL_GRAT_MINOR   0x102535u
#define COL_GRAT_TICK    0x33698cu

#define COL_CH1          0x22e8ffu /* Electric Cyan */
#define COL_CH1_CORE     0xb8f8ffu
#define COL_CH1_HALO     0x0c5c78u

#define COL_CH2          0xffb020u /* Warm Amber */
#define COL_CH2_CORE     0xffe49eu
#define COL_CH2_HALO     0x6b3e08u

#define COL_MATH         0xc084fcu /* Violet Overlay */
#define COL_MATH_CORE    0xead6ffu
#define COL_MATH_HALO    0x4d1d78u

#define COL_TRIG         0x22c55eu /* Trigger Reticle Green */
#define COL_TRIG_AUTO    0xf59e0bu /* Free-run Auto Amber */

/* --- Enumerations --- */
enum {
    MODE_TIME = 0,
    MODE_FFT  = 1,
    MODE_XY   = 2,
    MODE_COUNT = 3
};

enum {
    WF_SINE = 0,
    WF_SQUARE = 1,
    WF_TRIANGLE = 2,
    WF_SAWTOOTH = 3,
    WF_AM = 4,
    WF_FM = 5,
    WF_NOISE = 6,
    WF_COUNT = 7
};

enum {
    MATH_OFF = 0,
    MATH_ADD = 1,
    MATH_MUL = 2,
    MATH_COUNT = 3
};

enum {
    PERSIST_OFF = 0,
    PERSIST_LO  = 1,
    PERSIST_HI  = 2,
    PERSIST_COUNT = 3
};

enum {
    TRIG_RISING  = 0,
    TRIG_FALLING = 1
};

enum {
    ACQ_RUN    = 0,
    ACQ_HOLD   = 1,
    ACQ_SINGLE = 2
};

typedef struct {
    int enabled;
    int waveform;
    int freq_hz;    /* 125..3600 Hz */
    int amp_mv;     /* 200..4000 mV peak */
    int phase_deg;  /* 0..359 degrees */
    int duty;       /* 5..95 % (pulse width / skew / mod depth / BW) */
} ChannelCfg;

typedef struct {
    int freq_hz;    /* Measured via zero-crossing interpolation */
    int vpp_mv;     /* Measured peak-to-peak mV */
    int vrms_mv;    /* Measured true RMS mV */
    int min_mv;
    int max_mv;
    int peak_bin;   /* Dominant AC DFT bin (1..31) */
    int peak_hz;    /* peak_bin * 125 Hz */
    int peak_mv;    /* Peak bin magnitude in mV */
    int period_q8;  /* Measured period in samples * 256 */
    int first_rise_q8;
    int has_cross;
} ChannelMeas;

typedef struct {
    ChannelCfg ch[2];
    int sel_ch;          /* 0 = CH1, 1 = CH2 */
    int display_mode;    /* MODE_TIME / MODE_FFT / MODE_XY */
    int math_mode;       /* MATH_OFF / MATH_ADD / MATH_MUL */
    int acq_state;       /* ACQ_RUN / ACQ_HOLD / ACQ_SINGLE */
    int persist_mode;    /* PERSIST_OFF / PERSIST_LO / PERSIST_HI */
    int tb_idx;          /* 0..6 => 0.25, 0.5, 1, 2, 4, 8, 16 ms/div */
    int vdiv_idx;        /* 0 => 0.5V/div, 1 => 1.0V/div, 2 => 2.0V/div */
    int fft_db_scale;    /* 1 = 48 dB log scale, 0 = linear mV scale */
    int fft_cursor_bin;  /* -1 = auto peak, 0..31 = user clicked bin */

    int trig_src;        /* 0 = CH1, 1 = CH2 */
    int trig_slope;      /* TRIG_RISING / TRIG_FALLING */
    int trig_level_mv;   /* -4000..+4000 mV */
    int trig_holdoff;    /* 0..100 % */
    int trig_found;      /* 1 if locked on valid edge, 0 if auto free-run */
    int trig_idx;        /* Trigger sample index inside acquisition buffer */
    int trig_frac_q8;    /* Sub-sample fractional offset 0..255 */

    unsigned long long sample_tick;
    unsigned rng_state;

    int phase_diff_deg;  /* Measured CH2 - CH1 phase difference (-180..+180) */
    int phase_valid;

    ChannelMeas meas[2];
    int fft_mag[2][VS_DFT_BANDS];
    int fft_math[VS_DFT_BANDS];
    int fft_peak_hold[VS_DFT_BANDS];

    int pending_bmp;
    int phosphor_dirty;  /* Force phosphor clear+redraw (e.g. on mode change) */

    char status_msg[96];
    char top_badge[24];
    unsigned badge_until_ms;
} ScopeState;

static ScopeState g_sc;

/* Dynamically allocated buffers (zero static bloat) */
static int *g_ch_buf[2] = { (int *)0, (int *)0 };
static int *g_math_buf = (int *)0;
static unsigned *g_phosphor = (unsigned *)0;
static unsigned char *g_wav_buf = (unsigned char *)0;
static short *g_aud_buf = (short *)0;

static const char *const vs_wf_short[WF_COUNT] = {
    "SIN", "SQR", "TRI", "SAW", "AM", "FM", "NOI"
};

static const char *const vs_wf_names[WF_COUNT] = {
    "Sine", "Square", "Triangle", "Sawtooth", "AM Mod", "FM Sweep", "White Noise"
};

static const char *const vs_tb_labels[7] = {
    "0.25ms", "0.5ms", "1.0ms", "2.0ms", "4.0ms", "8.0ms", "16ms"
};

static const int vs_vdiv_mv[3] = { 500, 1000, 2000 };
static const char *const vs_vdiv_labels[3] = { "0.5V", "1.0V", "2.0V" };

/* --- String & Number Formatting Helpers (Zero Libc) --- */

static void vs_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len < cap - 1) dst[len++] = src[i++];
    dst[len] = 0;
}

static void vs_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    vs_cat(dst, cap, num);
}

static void vs_cat_pad2(char *dst, int cap, int v) {
    char b[3];
    if (v < 0) v = -v;
    v %= 100;
    b[0] = (char)('0' + (v / 10));
    b[1] = (char)('0' + (v % 10));
    b[2] = 0;
    vs_cat(dst, cap, b);
}

static void vs_fmt_volts(char *out, int cap, int mv) {
    int neg = 0;
    if (mv < 0) { neg = 1; mv = -mv; }
    int centi = (mv + 5) / 10;
    int whole = centi / 100;
    int frac = centi % 100;
    out[0] = 0;
    if (neg && centi > 0) vs_cat(out, cap, "-");
    vs_cat_int(out, cap, whole);
    vs_cat(out, cap, ".");
    vs_cat_pad2(out, cap, frac);
    vs_cat(out, cap, "V");
}

static void vs_fmt_volts1(char *out, int cap, int mv) {
    int neg = 0;
    if (mv < 0) { neg = 1; mv = -mv; }
    int deci = (mv + 50) / 100;
    int whole = deci / 10;
    int frac = deci % 10;
    out[0] = 0;
    if (neg && deci > 0) vs_cat(out, cap, "-");
    vs_cat_int(out, cap, whole);
    vs_cat(out, cap, ".");
    vs_cat_int(out, cap, frac);
    vs_cat(out, cap, "V");
}

static void vs_set_badge(const char *msg, unsigned now_ms, unsigned dur_ms) {
    ag_scpy(g_sc.top_badge, msg, (int)sizeof(g_sc.top_badge));
    g_sc.badge_until_ms = now_ms + dur_ms;
}

/* --- Pure Integer Math Helpers (Zero Float) --- */

static unsigned vs_xorshift32(unsigned *st) {
    unsigned x = *st;
    if (x == 0u) x = 0x6d2b79f5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

/* Safe wrapper around ag_isqrt (clamps away from 0xffffffffu overflow) */
static unsigned vs_isqrt_u64(unsigned long long v) {
    if (v == 0ULL) return 0u;
    if (v <= 0x7fffffffULL) return ag_isqrt((unsigned)v);
    /* Shift down by even power of two if larger than 31 bits */
    unsigned shift = 0u;
    while (v > 0x7fffffffULL) {
        v >>= 2;
        shift += 1u;
    }
    return ag_isqrt((unsigned)v) << shift;
}

/* 16-bit phase [0..65535] -> [-1024..+1024] using linearly interpolated ag_sin256 */
static int osc_sin1024(unsigned ph16) {
    ph16 &= 0xffffu;
    unsigned scaled = ph16 * 360u;
    int deg = (int)(scaled >> 16);
    int frac = (int)((scaled >> 8) & 255u);
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return (s0 << 2) + ((s1 - s0) * frac) / 64;
}

static int osc_cos1024(unsigned ph16) {
    return osc_sin1024(ph16 + 16384u);
}

/* Fixed-point log2(v) * 256 for v > 0 */
static int vs_log2_q8(unsigned v) {
    if (v == 0u) return 0;
    int msb = 0;
    unsigned tmp = v;
    while (tmp > 1u) { tmp >>= 1; ++msb; }
    int frac = 0;
    if (msb >= 8) {
        frac = (int)((v >> (msb - 8)) & 255u);
    } else {
        frac = (int)((v << (8 - msb)) & 255u);
    }
    return (msb << 8) + frac;
}

/* Convert magnitude (mV) relative to ref_mv into tenths of dB (0..-600) */
static int vs_mag_to_db10(int mv, int ref_mv) {
    if (mv <= 1 || ref_mv <= 1) return -600;
    int l_mv = vs_log2_q8((unsigned)mv);
    int l_ref = vs_log2_q8((unsigned)ref_mv);
    /* 20 * log10(2) * 10 = 60.206 tenths-dB per octave */
    int db10 = ((l_mv - l_ref) * 602) / 2560;
    return ag_clamp(db10, -600, 60);
}

/* --- Buffer Allocation --- */

static int vs_alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_ch_buf[0]) {
        g_ch_buf[0] = (int *)vibe_alloc((unsigned)VS_ACQ_LEN * (unsigned)sizeof(int));
        if (!g_ch_buf[0]) return -VIBE_ENOMEM;
    }
    if (!g_ch_buf[1]) {
        g_ch_buf[1] = (int *)vibe_alloc((unsigned)VS_ACQ_LEN * (unsigned)sizeof(int));
        if (!g_ch_buf[1]) return -VIBE_ENOMEM;
    }
    if (!g_math_buf) {
        g_math_buf = (int *)vibe_alloc((unsigned)VS_ACQ_LEN * (unsigned)sizeof(int));
        if (!g_math_buf) return -VIBE_ENOMEM;
    }
    if (!g_phosphor) {
        g_phosphor = (unsigned *)vibe_alloc((unsigned)(SCOPE_W * SCOPE_H) * 4u);
        if (!g_phosphor) return -VIBE_ENOMEM;
    }
    if (!g_wav_buf) {
        g_wav_buf = (unsigned char *)vibe_alloc(VS_WAV_SAMPLES);
        if (!g_wav_buf) return -VIBE_ENOMEM;
    }
    if (!g_aud_buf) {
        g_aud_buf = (short *)vibe_alloc(VS_AUD_FRAMES * (unsigned)sizeof(short));
        if (!g_aud_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

/* --- Dual-Channel Function Generator (Pure Integer DDS) --- */

static int synth_channel_sample(const ChannelCfg *c, unsigned long long t_smp,
                                unsigned *noise_rng, int *lp_state) {
    if (!c->enabled) return 0;

    unsigned long long ph_off = ((unsigned long long)c->phase_deg * 65536ULL) / 360ULL;
    unsigned long long cyc_q16 = (t_smp * (unsigned long long)c->freq_hz * 65536ULL) /
                                 (unsigned long long)VS_SAMPLE_RATE;
    unsigned ph16 = (unsigned)((cyc_q16 + ph_off) & 0xffffULL);
    int duty = ag_clamp(c->duty, 5, 95);
    int val_q10 = 0;

    switch (c->waveform) {
    case WF_SINE:
        val_q10 = osc_sin1024(ph16);
        break;

    case WF_SQUARE: {
        unsigned th = ((unsigned)duty * 65536u) / 100u;
        val_q10 = (ph16 < th) ? 1024 : -1024;
        break;
    }

    case WF_TRIANGLE: {
        /* Shift by +90 deg so rising zero-crossing aligns with sine ph=0 */
        unsigned p = (ph16 + 16384u) & 0xffffu;
        unsigned th = ((unsigned)duty * 65536u) / 100u;
        if (th < 1024u) th = 1024u;
        if (th > 64512u) th = 64512u;
        if (p < th) {
            val_q10 = -1024 + (int)(((unsigned long long)p * 2048ULL) / th);
        } else {
            val_q10 = 1024 - (int)(((unsigned long long)(p - th) * 2048ULL) / (65536u - th));
        }
        break;
    }

    case WF_SAWTOOTH: {
        /* Rising linear/curved sawtooth with zero-crossing near ph=0 */
        unsigned p = (ph16 + 32768u) & 0xffffu;
        int lin = (int)(p >> 5) - 1024; /* -1024..+1023 */
        /* Duty morphs concave (duty<50) -> linear (50) -> convex (duty>50) */
        int bend = (duty - 50) * 16; /* -720..+720 */
        int quad = 1024 - ((lin * lin) / 1024); /* 0..1024 arch */
        val_q10 = ag_clamp(lin + (quad * bend) / 1024, -1024, 1024);
        break;
    }

    case WF_AM: {
        /* AM carrier at freq_hz modulated by sub-carrier f_m = freq_hz / 8 */
        unsigned f_mod = (unsigned)ag_max(c->freq_hz / 8, 50);
        unsigned long long m_q16 = (t_smp * (unsigned long long)f_mod * 65536ULL) /
                                   (unsigned long long)VS_SAMPLE_RATE;
        int mod = osc_sin1024((unsigned)(m_q16 & 0xffffULL)); /* -1024..+1024 */
        int depth_q10 = (duty * 1024) / 100;
        /* Envelope in [1024 - depth .. 1024] */
        int env = 1024 - ((depth_q10 * (1024 - mod)) / 2048);
        val_q10 = (osc_sin1024(ph16) * env) / 1024;
        break;
    }

    case WF_FM: {
        /* Phase-integrated FM sweep: sin(wc*t + beta * sin(wm*t)) */
        unsigned f_mod = (unsigned)ag_max(c->freq_hz / 6, 40);
        unsigned long long m_q16 = (t_smp * (unsigned long long)f_mod * 65536ULL) /
                                   (unsigned long long)VS_SAMPLE_RATE;
        int mod = osc_sin1024((unsigned)(m_q16 & 0xffffULL)); /* -1024..+1024 */
        /* Modulation index controlled by duty (up to ~1.2 full cycles deviation) */
        int dev16 = (duty * 655);
        unsigned fm_ph = (unsigned)((int)ph16 + (mod * dev16) / 1024) & 0xffffu;
        val_q10 = osc_sin1024(fm_ph);
        break;
    }

    case WF_NOISE: {
        /* Broadband white noise (duty < 50 adds 1-pole low-pass shaping) */
        unsigned r = vs_xorshift32(noise_rng);
        int raw = (int)((r >> 21) & 2047u) - 1024; /* -1024..+1023 */
        if (duty < 50) {
            int alpha = ag_clamp(duty * 5, 16, 250); /* out of 256 */
            *lp_state = *lp_state + (((raw - *lp_state) * alpha) / 256);
            val_q10 = ag_clamp((*lp_state * 1400) / 1024, -1024, 1024);
        } else {
            *lp_state = raw;
            val_q10 = raw;
        }
        break;
    }

    default:
        val_q10 = 0;
        break;
    }

    return (val_q10 * c->amp_mv) / 1024;
}

static void compute_math_trace(void) {
    for (int i = 0; i < VS_ACQ_LEN; ++i) {
        int a = g_ch_buf[0][i];
        int b = g_ch_buf[1][i];
        if (g_sc.math_mode == MATH_ADD) {
            g_math_buf[i] = a + b;
        } else if (g_sc.math_mode == MATH_MUL) {
            /* Scaled product: 1.0V * 1.0V = 1.0V (in mV) */
            g_math_buf[i] = (int)(((long long)a * (long long)b) / 1000LL);
        } else {
            g_math_buf[i] = 0;
        }
    }
}

/* --- Real Rising / Falling Edge Trigger with Hysteresis & Holdoff --- */

static int vs_win_samples(void) {
    return 20 << ag_clamp(g_sc.tb_idx, 0, 6);
}

static void find_trigger_edge(void) {
    int win = vs_win_samples();
    int pre = win / 5;
    if (pre < 4) pre = 4;

    int src_ch = g_sc.trig_src & 1;
    const int *src = g_ch_buf[src_ch];
    int lvl = g_sc.trig_level_mv;
    int hyst = 60; /* 60 mV Schmitt hysteresis */

    /* Holdoff skips initial samples to stabilize AM / complex waveform locks */
    int holdoff_smp = (g_sc.trig_holdoff * win) / 200;
    int start_i = pre + holdoff_smp + 1;
    int end_i = VS_ACQ_LEN - win + pre - 2;
    if (end_i < start_i + 1) {
        start_i = pre + 1;
        end_i = VS_ACQ_LEN - win + pre - 2;
    }
    if (end_i >= VS_ACQ_LEN - 1) end_i = VS_ACQ_LEN - 2;
    if (start_i < 1) start_i = 1;

    int found = 0;
    int armed = 0;
    int t_idx = pre;
    int t_frac = 0;

    if (g_sc.ch[src_ch].enabled) {
        for (int i = start_i; i <= end_i; ++i) {
            int s0 = src[i - 1];
            int s1 = src[i];
            if (g_sc.trig_slope == TRIG_RISING) {
                if (!armed) {
                    if (s0 < lvl - hyst) armed = 1;
                }
                if (armed && s0 <= lvl && s1 > lvl) {
                    int dv = s1 - s0;
                    t_idx = i - 1;
                    t_frac = (dv > 0) ? ag_clamp(((lvl - s0) * 256) / dv, 0, 255) : 0;
                    found = 1;
                    break;
                }
            } else {
                if (!armed) {
                    if (s0 > lvl + hyst) armed = 1;
                }
                if (armed && s0 >= lvl && s1 < lvl) {
                    int dv = s0 - s1;
                    t_idx = i - 1;
                    t_frac = (dv > 0) ? ag_clamp(((s0 - lvl) * 256) / dv, 0, 255) : 0;
                    found = 1;
                    break;
                }
            }
        }
    }

    g_sc.trig_found = found;
    g_sc.trig_idx = found ? t_idx : pre;
    g_sc.trig_frac_q8 = found ? t_frac : 0;
}

/* --- Pure Integer 64-Point Hann-Windowed DFT (32 Frequency Bands) --- */

static void compute_dft_buffer(const int *samples, int *mag_out) {
    int xw[VS_DFT_N];
    for (int n = 0; n < VS_DFT_N; ++n) {
        /* Hann window: w[n] = (1 - cos(2*pi*n/64)) / 2 in [0..1024] */
        int w = (1024 - osc_cos1024((unsigned)n << 10)) / 2;
        xw[n] = (samples[n] * w) / 1024;
    }

    for (int k = 0; k < VS_DFT_BANDS; ++k) {
        long long re = 0;
        long long im = 0;
        for (int n = 0; n < VS_DFT_N; ++n) {
            unsigned ph = (unsigned)((k * n) & (VS_DFT_N - 1)) << 10;
            re += (long long)xw[n] * (long long)osc_cos1024(ph);
            im -= (long long)xw[n] * (long long)osc_sin1024(ph);
        }
        /* Coherent gain: Hann (0.5) * DFT (N/2 = 32) * trig (1024) = 16384 */
        long long rn = re / 16384LL;
        long long in_ = im / 16384LL;
        if (k == 0) {
            rn /= 2LL;
            in_ /= 2LL;
        }
        unsigned long long mag2 = (unsigned long long)(rn * rn + in_ * in_);
        mag_out[k] = (int)vs_isqrt_u64(mag2);
    }
}

/* --- Automated Live Measurements (Freq Hz, Vpp, Vrms, Phase Diff, Peak Bin) --- */

static void measure_channel(int ch_idx, int base_idx) {
    ChannelMeas *m = &g_sc.meas[ch_idx];
    const int *buf = g_ch_buf[ch_idx] + base_idx;

    if (!g_sc.ch[ch_idx].enabled) {
        m->freq_hz = 0;
        m->vpp_mv = 0;
        m->vrms_mv = 0;
        m->min_mv = 0;
        m->max_mv = 0;
        m->peak_bin = 0;
        m->peak_hz = 0;
        m->peak_mv = 0;
        m->period_q8 = 0;
        m->first_rise_q8 = 0;
        m->has_cross = 0;
        for (int k = 0; k < VS_DFT_BANDS; ++k) g_sc.fft_mag[ch_idx][k] = 0;
        return;
    }

    int lo = buf[0], hi = buf[0];
    unsigned long long sum_sq = 0ULL;
    for (int i = 0; i < VS_MEAS_LEN; ++i) {
        int v = buf[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        sum_sq += (unsigned long long)((long long)v * (long long)v);
    }

    m->min_mv = lo;
    m->max_mv = hi;
    m->vpp_mv = hi - lo;
    m->vrms_mv = (int)vs_isqrt_u64(sum_sq / (unsigned long long)VS_MEAS_LEN);

    /* Rising midpoint crossing frequency counter with sub-sample interpolation */
    int mid = (lo + hi) / 2;
    int hyst = ag_max(m->vpp_mv / 8, 50);
    int armed = 0;
    int n_cross = 0;
    int first_x = 0;
    int last_x = 0;

    if (m->vpp_mv >= 60) {
        for (int i = 1; i < VS_MEAS_LEN; ++i) {
            int s0 = buf[i - 1];
            int s1 = buf[i];
            if (!armed) {
                if (s0 < mid - hyst) armed = 1;
            } else if (s0 <= mid && s1 > mid) {
                int dv = s1 - s0;
                int frac = (dv > 0) ? ag_clamp(((mid - s0) * 256) / dv, 0, 255) : 0;
                int pos_q8 = ((i - 1) << 8) + frac;
                if (n_cross == 0) first_x = pos_q8;
                last_x = pos_q8;
                ++n_cross;
                armed = 0;
            }
        }
    }

    if (n_cross >= 2 && last_x > first_x) {
        int periods = n_cross - 1;
        unsigned long long span = (unsigned long long)(last_x - first_x);
        unsigned long long num = (unsigned long long)periods *
                                 (unsigned long long)VS_SAMPLE_RATE * 256ULL;
        m->freq_hz = (int)((num + (span >> 1)) / span);
        m->period_q8 = (int)(span / (unsigned long long)periods);
        m->first_rise_q8 = first_x;
        m->has_cross = 1;
    } else {
        m->freq_hz = 0;
        m->period_q8 = 0;
        m->first_rise_q8 = 0;
        m->has_cross = 0;
    }

    /* 64-point Integer DFT starting at base_idx */
    compute_dft_buffer(buf, g_sc.fft_mag[ch_idx]);

    int best_k = 1;
    int best_mag = g_sc.fft_mag[ch_idx][1];
    for (int k = 2; k < VS_DFT_BANDS; ++k) {
        if (g_sc.fft_mag[ch_idx][k] > best_mag) {
            best_mag = g_sc.fft_mag[ch_idx][k];
            best_k = k;
        }
    }
    m->peak_bin = best_k;
    m->peak_hz = best_k * VS_BIN_HZ;
    m->peak_mv = best_mag;
}

static void measure_phase_diff(int base_idx) {
    g_sc.phase_valid = 0;
    g_sc.phase_diff_deg = 0;

    if (!g_sc.ch[0].enabled || !g_sc.ch[1].enabled) return;
    if (!g_sc.meas[0].has_cross || !g_sc.meas[1].has_cross) return;
    if (g_sc.meas[0].period_q8 < 256) return;

    const int *b0 = g_ch_buf[0] + base_idx;
    const int *b1 = g_ch_buf[1] + base_idx;
    int mid0 = (g_sc.meas[0].min_mv + g_sc.meas[0].max_mv) / 2;
    int mid1 = (g_sc.meas[1].min_mv + g_sc.meas[1].max_mv) / 2;
    int h0 = ag_max(g_sc.meas[0].vpp_mv / 8, 50);
    int h1 = ag_max(g_sc.meas[1].vpp_mv / 8, 50);

    /* Find a CH1 rising edge near the middle of the measurement window */
    int ref_t1 = -1;
    int armed = 0;
    for (int i = 64; i < VS_MEAS_LEN - 64; ++i) {
        if (!armed) {
            if (b0[i - 1] < mid0 - h0) armed = 1;
        } else if (b0[i - 1] <= mid0 && b0[i] > mid0) {
            int dv = b0[i] - b0[i - 1];
            int frac = (dv > 0) ? ag_clamp(((mid0 - b0[i - 1]) * 256) / dv, 0, 255) : 0;
            ref_t1 = ((i - 1) << 8) + frac;
            break;
        }
    }
    if (ref_t1 < 0) return;

    /* Find the CH2 rising edge closest in time to ref_t1 */
    int best_delta = 0;
    int best_abs = 0x7fffffff;
    int found = 0;
    armed = 0;
    for (int i = 1; i < VS_MEAS_LEN; ++i) {
        if (!armed) {
            if (b1[i - 1] < mid1 - h1) armed = 1;
        } else if (b1[i - 1] <= mid1 && b1[i] > mid1) {
            int dv = b1[i] - b1[i - 1];
            int frac = (dv > 0) ? ag_clamp(((mid1 - b1[i - 1]) * 256) / dv, 0, 255) : 0;
            int t2 = ((i - 1) << 8) + frac;
            int delta = t2 - ref_t1;
            int ad = ag_abs(delta);
            if (ad < best_abs) {
                best_abs = ad;
                best_delta = delta;
                found = 1;
            }
            armed = 0;
        }
    }
    if (!found) return;

    /* Positive phase means CH2 leads CH1 (CH2 crosses earlier -> delta < 0) */
    int T = g_sc.meas[0].period_q8;
    int deg = (int)((-(long long)best_delta * 360LL) / (long long)T);
    while (deg > 180) deg -= 360;
    while (deg <= -180) deg += 360;
    g_sc.phase_diff_deg = deg;
    g_sc.phase_valid = 1;
}

static void acquire_and_analyze(void) {
    unsigned rng0 = g_sc.rng_state ^ 0x13579bdfu;
    unsigned rng1 = g_sc.rng_state ^ 0x2468ace1u;
    int lp0 = 0, lp1 = 0;

    for (int i = 0; i < VS_ACQ_LEN; ++i) {
        unsigned long long t = g_sc.sample_tick + (unsigned long long)i;
        g_ch_buf[0][i] = synth_channel_sample(&g_sc.ch[0], t, &rng0, &lp0);
        g_ch_buf[1][i] = synth_channel_sample(&g_sc.ch[1], t, &rng1, &lp1);
    }
    g_sc.rng_state = rng0 ^ (rng1 << 1);

    compute_math_trace();
    find_trigger_edge();

    int base_idx = g_sc.trig_idx;
    if (base_idx < 0) base_idx = 0;
    if (base_idx + VS_MEAS_LEN > VS_ACQ_LEN) base_idx = VS_ACQ_LEN - VS_MEAS_LEN;

    measure_channel(0, base_idx);
    measure_channel(1, base_idx);
    measure_phase_diff(base_idx);

    if (g_sc.math_mode != MATH_OFF) {
        compute_dft_buffer(g_math_buf + base_idx, g_sc.fft_math);
    } else {
        for (int k = 0; k < VS_DFT_BANDS; ++k) g_sc.fft_math[k] = 0;
    }

    /* Update FFT peak-hold indicators */
    int primary = g_sc.ch[0].enabled ? 0 : 1;
    for (int k = 0; k < VS_DFT_BANDS; ++k) {
        int cur = g_sc.fft_mag[primary][k];
        if (cur >= g_sc.fft_peak_hold[k]) {
            g_sc.fft_peak_hold[k] = cur;
        } else {
            g_sc.fft_peak_hold[k] = (g_sc.fft_peak_hold[k] * 242) / 256;
        }
    }
}

/* --- Phosphor Persistence Buffer & Glowing CRT Renderer --- */

static void phosphor_clear(void) {
    for (int i = 0; i < SCOPE_W * SCOPE_H; ++i) g_phosphor[i] = 0u;
}

static void phosphor_decay(void) {
    if (g_sc.persist_mode == PERSIST_OFF) {
        phosphor_clear();
        return;
    }
    int mul = (g_sc.persist_mode == PERSIST_HI) ? 204 : 138;
    for (int i = 0; i < SCOPE_W * SCOPE_H; ++i) {
        unsigned c = g_phosphor[i];
        if (c == 0u) continue;
        unsigned r = (((c >> 16) & 255u) * (unsigned)mul) >> 8;
        unsigned g = (((c >> 8) & 255u) * (unsigned)mul) >> 8;
        unsigned b = ((c & 255u) * (unsigned)mul) >> 8;
        g_phosphor[i] = (r << 16) | (g << 8) | b;
    }
}

static inline void phosphor_add_px(int lx, int ly, unsigned rgb) {
    if ((unsigned)lx >= (unsigned)SCOPE_W || (unsigned)ly >= (unsigned)SCOPE_H) return;
    unsigned *p = &g_phosphor[ly * SCOPE_W + lx];
    unsigned dst = *p;
    unsigned r = ((dst >> 16) & 255u) + ((rgb >> 16) & 255u);
    unsigned g = ((dst >> 8) & 255u) + ((rgb >> 8) & 255u);
    unsigned b = (dst & 255u) + (rgb & 255u);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    *p = (r << 16) | (g << 8) | b;
}

static void phosphor_glow_dot(int lx, int ly, unsigned core, unsigned halo) {
    phosphor_add_px(lx, ly, core);
    phosphor_add_px(lx - 1, ly, halo);
    phosphor_add_px(lx + 1, ly, halo);
    phosphor_add_px(lx, ly - 1, halo);
    phosphor_add_px(lx, ly + 1, halo);
}

static void phosphor_glow_line(int x0, int y0, int x1, int y1,
                               unsigned core, unsigned halo) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        phosphor_glow_dot(x0, y0, core, halo);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static int mv_to_local_y(int mv) {
    int vdiv = vs_vdiv_mv[ag_clamp(g_sc.vdiv_idx, 0, 2)];
    int dy = (mv * SCOPE_PX_DIV_Y) / vdiv;
    return ag_clamp(SCOPE_CY - dy, 1, SCOPE_H - 2);
}

static int local_y_to_mv(int ly) {
    int vdiv = vs_vdiv_mv[ag_clamp(g_sc.vdiv_idx, 0, 2)];
    int mv = ((SCOPE_CY - ly) * vdiv) / SCOPE_PX_DIV_Y;
    return ag_clamp(mv, -4000, 4000);
}

/* --- Trace Rasterizers Into Phosphor Buffer --- */

static void trace_time_channel(const int *buf, unsigned core, unsigned halo) {
    int win = vs_win_samples();
    int pre = win / 5;
    if (pre < 4) pre = 4;

    /* Sample position in Q8 corresponding to local x = 0 */
    int start_q8 = ((g_sc.trig_idx - pre) << 8) + g_sc.trig_frac_q8;
    if (start_q8 < 0) start_q8 = 0;

    int prev_x = 0;
    int prev_y = SCOPE_CY;

    for (int lx = 0; lx < SCOPE_W; ++lx) {
        int pos_q8 = start_q8 + (int)(((long long)lx * (long long)win * 256LL) /
                                      (long long)(SCOPE_W - 1));
        int idx = pos_q8 >> 8;
        int frac = pos_q8 & 255;
        int mv;
        if (idx < 0) {
            mv = buf[0];
        } else if (idx >= VS_ACQ_LEN - 1) {
            mv = buf[VS_ACQ_LEN - 1];
        } else {
            int s0 = buf[idx];
            int s1 = buf[idx + 1];
            mv = s0 + (((s1 - s0) * frac) >> 8);
        }
        int ly = mv_to_local_y(mv);
        if (lx == 0) {
            phosphor_glow_dot(lx, ly, core, halo);
        } else {
            phosphor_glow_line(prev_x, prev_y, lx, ly, core, halo);
        }
        prev_x = lx;
        prev_y = ly;
    }
}

static void render_phosphor_time(void) {
    if (g_sc.math_mode != MATH_OFF) {
        trace_time_channel(g_math_buf, COL_MATH, COL_MATH_HALO);
    }
    if (g_sc.ch[1].enabled) {
        trace_time_channel(g_ch_buf[1], COL_CH2, COL_CH2_HALO);
    }
    if (g_sc.ch[0].enabled) {
        trace_time_channel(g_ch_buf[0], COL_CH1, COL_CH1_HALO);
    }
}

static int fft_mag_to_local_y(int mag_mv) {
    /* FFT vertical plot area: y = 22..234 (212 px tall) */
    const int top_y = 22;
    const int bot_y = 234;
    const int span_y = bot_y - top_y;

    if (g_sc.fft_db_scale) {
        /* 0 dB (4000 mV) at top, -48 dB at bottom */
        int db10 = vs_mag_to_db10(mag_mv, 4000);
        int clamped = ag_clamp(db10, -480, 0);
        int h = ((clamped + 480) * span_y) / 480;
        return bot_y - h;
    } else {
        int clamped = ag_clamp(mag_mv, 0, 4000);
        int h = (clamped * span_y) / 4000;
        return bot_y - h;
    }
}

static void render_phosphor_fft(void) {
    /* Subtle phosphor glow outline across the 32 spectrum bins */
    const int x0 = 28;
    const int band_w = 12;

    for (int ch = 1; ch >= 0; --ch) {
        if (!g_sc.ch[ch].enabled) continue;
        unsigned core = (ch == 0) ? COL_CH1 : COL_CH2;
        unsigned halo = (ch == 0) ? COL_CH1_HALO : COL_CH2_HALO;
        int px = 0, py = 234;
        for (int k = 0; k < VS_DFT_BANDS; ++k) {
            int cx = x0 + k * band_w + 5;
            int cy = fft_mag_to_local_y(g_sc.fft_mag[ch][k]);
            if (k > 0) phosphor_glow_line(px, py, cx, cy, core, halo);
            px = cx;
            py = cy;
        }
    }

    if (g_sc.math_mode != MATH_OFF) {
        int px = 0, py = 234;
        for (int k = 0; k < VS_DFT_BANDS; ++k) {
            int cx = x0 + k * band_w + 5;
            int cy = fft_mag_to_local_y(g_sc.fft_math[k]);
            if (k > 0) phosphor_glow_line(px, py, cx, cy, COL_MATH, COL_MATH_HALO);
            px = cx;
            py = cy;
        }
    }
}

static void render_phosphor_xy(void) {
    /* Calibrated square XY plot centered at (210, 130), +/-112 px = +/-4 divisions */
    int vdiv = vs_vdiv_mv[ag_clamp(g_sc.vdiv_idx, 0, 2)];
    int cx = SCOPE_W / 2;
    int cy = SCOPE_CY;
    int base = g_sc.trig_idx;
    if (base < 0) base = 0;
    if (base + 320 > VS_ACQ_LEN) base = VS_ACQ_LEN - 320;

    int count = 256;

    /* Optional Math violet harmonic Lissajous overlay (X=CH1, Y=MATH) */
    if (g_sc.math_mode != MATH_OFF) {
        int px = cx, py = cy;
        for (int i = 0; i < count; ++i) {
            int vx = g_ch_buf[0][base + i];
            int vy = g_math_buf[base + i];
            int lx = ag_clamp(cx + (vx * 28) / vdiv, 10, SCOPE_W - 10);
            int ly = ag_clamp(cy - (vy * 28) / vdiv, 8, SCOPE_H - 8);
            if (i > 0) phosphor_glow_line(px, py, lx, ly, COL_MATH, COL_MATH_HALO);
            px = lx;
            py = ly;
        }
    }

    /* Primary XY Lissajous (X=CH1, Y=CH2) with glowing emerald-cyan phosphor */
    int px = cx, py = cy;
    int last_x = cx, last_y = cy;
    for (int i = 0; i < count; ++i) {
        int vx = g_ch_buf[0][base + i];
        int vy = g_ch_buf[1][base + i];
        int lx = ag_clamp(cx + (vx * 28) / vdiv, 10, SCOPE_W - 10);
        int ly = ag_clamp(cy - (vy * 28) / vdiv, 8, SCOPE_H - 8);
        unsigned core = (i > count - 28) ? COL_CH1_CORE : COL_CH1;
        unsigned halo = (i > count - 28) ? COL_CH2_HALO : COL_CH1_HALO;
        if (i == 0) {
            phosphor_glow_dot(lx, ly, core, halo);
        } else {
            phosphor_glow_line(px, py, lx, ly, core, halo);
        }
        px = lx;
        py = ly;
        last_x = lx;
        last_y = ly;
    }
    /* Bright phosphor electron beam spot at the trace head */
    phosphor_glow_dot(last_x, last_y, 0xffffffu, COL_CH2);
    phosphor_glow_dot(last_x - 1, last_y, COL_CH1_CORE, COL_CH1_HALO);
    phosphor_glow_dot(last_x + 1, last_y, COL_CH1_CORE, COL_CH1_HALO);
}

/* --- CRT Graticule, Additive Phosphor Composite & OSD Overlays --- */

static void draw_crt_background(void) {
    /* Metallic outer scope bezel */
    ag_panel(SCOPE_BEZEL_X, SCOPE_BEZEL_Y, SCOPE_BEZEL_W, SCOPE_BEZEL_H,
             0x0d1420u, AG_BORDER2);
    ag_frame(SCOPE_BEZEL_X + 1, SCOPE_BEZEL_Y + 1,
             SCOPE_BEZEL_W - 2, SCOPE_BEZEL_H - 2, 0x05090fu);

    /* Subtle dark phosphor glass gradient inside 420x260 CRT */
    for (int ly = 0; ly < SCOPE_H; ++ly) {
        int dist = ag_abs(ly - SCOPE_CY);
        int a = 255 - (dist * 255) / SCOPE_CY;
        unsigned row_col = ag_blend(COL_CRT_EDGE, COL_CRT_CENTER, a);
        unsigned *row = ag_fb + (SCOPE_Y + ly) * AG_W + SCOPE_X;
        for (int lx = 0; lx < SCOPE_W; ++lx) row[lx] = row_col;
    }
}

static void draw_graticule_time(void) {
    /* Vertical major division lines (10 divs * 42 px = 420 px) */
    for (int d = 1; d < SCOPE_DIV_X; ++d) {
        int x = SCOPE_X + d * SCOPE_PX_DIV_X;
        int is_axis = (d == SCOPE_DIV_X / 2);
        unsigned col = is_axis ? COL_GRAT_AXIS : COL_GRAT_MAJOR;
        for (int ly = 0; ly < SCOPE_H; ++ly) {
            if (is_axis || (ly & 3) != 3) ag_px(x, SCOPE_Y + ly, col);
        }
    }

    /* Horizontal major division lines (8 divs * 32 px = 256 px, centered) */
    for (int d = 0; d <= SCOPE_DIV_Y; ++d) {
        int y = SCOPE_Y + SCOPE_TOP_PAD + d * SCOPE_PX_DIV_Y;
        int is_axis = (d == SCOPE_DIV_Y / 2);
        unsigned col = is_axis ? COL_GRAT_AXIS : COL_GRAT_MAJOR;
        for (int lx = 0; lx < SCOPE_W; ++lx) {
            if (is_axis || (lx & 3) != 3) ag_px(SCOPE_X + lx, y, col);
        }
    }

    /* Minor tick subdivisions (5 ticks per major division along center axes) */
    int axis_y = SCOPE_Y + SCOPE_CY;
    for (int d = 0; d < SCOPE_DIV_X; ++d) {
        for (int sub = 1; sub < 5; ++sub) {
            int tx = SCOPE_X + d * SCOPE_PX_DIV_X + (sub * SCOPE_PX_DIV_X) / 5;
            ag_rect(tx, axis_y - 2, 1, 5, COL_GRAT_TICK);
            ag_rect(tx, SCOPE_Y + 2, 1, 2, COL_GRAT_MINOR);
            ag_rect(tx, SCOPE_Y + SCOPE_H - 4, 1, 2, COL_GRAT_MINOR);
        }
    }

    int axis_x = SCOPE_X + SCOPE_W / 2;
    for (int d = 0; d < SCOPE_DIV_Y; ++d) {
        for (int sub = 1; sub < 5; ++sub) {
            int ty = SCOPE_Y + SCOPE_TOP_PAD + d * SCOPE_PX_DIV_Y +
                     (sub * SCOPE_PX_DIV_Y) / 5;
            ag_rect(axis_x - 2, ty, 5, 1, COL_GRAT_TICK);
            ag_rect(SCOPE_X + 2, ty, 2, 1, COL_GRAT_MINOR);
            ag_rect(SCOPE_X + SCOPE_W - 4, ty, 2, 1, COL_GRAT_MINOR);
        }
    }
}

static void draw_graticule_fft(void) {
    const int px0 = SCOPE_X + 28;
    const int pw = 384; /* 32 bands * 12 px */
    const int py0 = SCOPE_Y + 22;
    const int ph = 212;

    /* Horizontal dB / linear amplitude grid lines (4 major divisions) */
    static const char *const db_lbl[5] = { "  0", "-12", "-24", "-36", "-48" };
    static const char *const lin_lbl[5] = { "4.0", "3.0", "2.0", "1.0", "0.0" };
    for (int d = 0; d <= 4; ++d) {
        int y = py0 + (d * ph) / 4;
        unsigned col = (d == 4) ? COL_GRAT_AXIS : COL_GRAT_MAJOR;
        for (int x = px0; x < px0 + pw; ++x) {
            if (d == 4 || (x & 3) != 3) ag_px(x, y, col);
        }
        const char *lbl = g_sc.fft_db_scale ? db_lbl[d] : lin_lbl[d];
        ag_text(SCOPE_X + 4, y - 3, lbl, AG_MUTED);
    }

    /* Vertical frequency grid lines every 4 bins (500 Hz increments) */
    static const char *const f_lbl[8] = {
        "0", "0.5k", "1.0k", "1.5k", "2.0k", "2.5k", "3.0k", "3.5k"
    };
    for (int b = 0; b < 8; ++b) {
        int x = px0 + b * 4 * 12;
        for (int y = py0; y <= py0 + ph; ++y) {
            if (b == 0 || (y & 3) != 3) ag_px(x, y, COL_GRAT_MAJOR);
        }
        ag_text(x - (b == 0 ? 1 : 9), SCOPE_Y + 240, f_lbl[b], AG_MUTED);
    }
    ag_frame(px0, py0, pw, ph + 1, COL_GRAT_AXIS);
}

static void draw_graticule_xy(void) {
    int cx = SCOPE_X + SCOPE_W / 2;
    int cy = SCOPE_Y + SCOPE_CY;
    int half = 112; /* 4 divisions * 28 px = 112 px */

    /* Square 8x8 division reticle */
    for (int d = -4; d <= 4; ++d) {
        int x = cx + d * 28;
        int y = cy + d * 28;
        unsigned col = (d == 0) ? COL_GRAT_AXIS : COL_GRAT_MAJOR;
        for (int k = -half; k <= half; ++k) {
            if (d == 0 || (k & 3) != 3) {
                ag_px(x, cy + k, col);
                ag_px(cx + k, y, col);
            }
        }
    }

    /* Concentric phase reference circles & 45-deg diagonals */
    ag_circle(cx, cy, 56, COL_GRAT_MINOR);
    ag_circle(cx, cy, 112, COL_GRAT_MAJOR);
    for (int k = -79; k <= 79; k += 4) {
        ag_px(cx + k, cy - k, COL_GRAT_MINOR);
        ag_px(cx + k, cy + k, COL_GRAT_MINOR);
    }

    /* Center axis minor ticks */
    for (int d = -4; d < 4; ++d) {
        for (int s = 1; s < 5; ++s) {
            int off = d * 28 + (s * 28) / 5;
            ag_rect(cx + off, cy - 2, 1, 5, COL_GRAT_TICK);
            ag_rect(cx - 2, cy + off, 5, 1, COL_GRAT_TICK);
        }
    }

    ag_text(cx + half + 6, cy - 3, "+X", COL_CH1);
    ag_text(cx - half - 18, cy - 3, "-X", COL_CH1);
    ag_text(cx - 6, cy - half - 10, "+Y", COL_CH2);
    ag_text(cx - 6, cy + half + 4, "-Y", COL_CH2);
}

static void composite_phosphor(void) {
    for (int ly = 0; ly < SCOPE_H; ++ly) {
        unsigned *dst = ag_fb + (SCOPE_Y + ly) * AG_W + SCOPE_X;
        const unsigned *src = g_phosphor + ly * SCOPE_W;
        for (int lx = 0; lx < SCOPE_W; ++lx) {
            unsigned ph = src[lx];
            if (ph == 0u) continue;
            unsigned bg = dst[lx];
            unsigned r = ((bg >> 16) & 255u) + ((ph >> 16) & 255u);
            unsigned g = ((bg >> 8) & 255u) + ((ph >> 8) & 255u);
            unsigned b = (bg & 255u) + (ph & 255u);
            if (r > 255u) r = 255u;
            if (g > 255u) g = 255u;
            if (b > 255u) b = 255u;
            dst[lx] = (r << 16) | (g << 8) | b;
        }
    }
}

static void draw_fft_bars_and_peak(void) {
    const int px0 = SCOPE_X + 28;
    const int bot_y = SCOPE_Y + 234;
    const int band_w = 12;
    int both = g_sc.ch[0].enabled && g_sc.ch[1].enabled;

    for (int k = 0; k < VS_DFT_BANDS; ++k) {
        int bx = px0 + k * band_w + 1;
        if (both) {
            /* Split bars: left 5px Electric Cyan (CH1), right 5px Warm Amber (CH2) */
            int y1 = SCOPE_Y + fft_mag_to_local_y(g_sc.fft_mag[0][k]);
            int h1 = bot_y - y1;
            if (h1 > 0) {
                ag_rect_a(bx, y1, 5, h1, COL_CH1, 155);
                ag_rect(bx, y1, 5, 2, COL_CH1_CORE);
            }
            int y2 = SCOPE_Y + fft_mag_to_local_y(g_sc.fft_mag[1][k]);
            int h2 = bot_y - y2;
            if (h2 > 0) {
                ag_rect_a(bx + 5, y2, 5, h2, COL_CH2, 155);
                ag_rect(bx + 5, y2, 5, 2, COL_CH2_CORE);
            }
        } else if (g_sc.ch[0].enabled) {
            int y1 = SCOPE_Y + fft_mag_to_local_y(g_sc.fft_mag[0][k]);
            int h1 = bot_y - y1;
            if (h1 > 0) {
                ag_rect_a(bx, y1, 10, h1, COL_CH1, 170);
                ag_rect(bx, y1, 10, 2, COL_CH1_CORE);
            }
        } else if (g_sc.ch[1].enabled) {
            int y2 = SCOPE_Y + fft_mag_to_local_y(g_sc.fft_mag[1][k]);
            int h2 = bot_y - y2;
            if (h2 > 0) {
                ag_rect_a(bx, y2, 10, h2, COL_CH2, 170);
                ag_rect(bx, y2, 10, 2, COL_CH2_CORE);
            }
        }

        /* Slowly decaying white-cyan peak-hold bar cap */
        if (g_sc.fft_peak_hold[k] > 20) {
            int py = SCOPE_Y + fft_mag_to_local_y(g_sc.fft_peak_hold[k]);
            ag_rect(bx, ag_max(py - 1, SCOPE_Y + 22), 10, 1, 0xe0f8ffu);
        }
    }

    /* Highlight dominant Peak Bin or user-clicked cursor bin */
    int primary = g_sc.ch[0].enabled ? 0 : 1;
    int pk = (g_sc.fft_cursor_bin >= 0 && g_sc.fft_cursor_bin < VS_DFT_BANDS)
             ? g_sc.fft_cursor_bin
             : g_sc.meas[primary].peak_bin;
    if (pk >= 0 && pk < VS_DFT_BANDS && (g_sc.ch[0].enabled || g_sc.ch[1].enabled)) {
        int pkx = px0 + pk * band_w + 5;
        int pky = SCOPE_Y + fft_mag_to_local_y(g_sc.fft_mag[primary][pk]);
        unsigned mcol = (g_sc.fft_cursor_bin >= 0) ? COL_MATH : COL_TRIG;
        /* Vertical hairline + diamond marker */
        for (int y = SCOPE_Y + 22; y < bot_y; y += 3) ag_px(pkx, y, mcol);
        ag_tri(pkx - 4, ag_max(pky - 8, SCOPE_Y + 23),
               pkx + 4, ag_max(pky - 8, SCOPE_Y + 23),
               pkx, ag_max(pky - 2, SCOPE_Y + 27), mcol);

        /* Peak/Cursor annotation badge */
        char tag[36];
        tag[0] = 0;
        vs_cat(tag, (int)sizeof(tag), (g_sc.fft_cursor_bin >= 0) ? "CUR B" : "PK B");
        vs_cat_pad2(tag, (int)sizeof(tag), pk);
        vs_cat(tag, (int)sizeof(tag), " ");
        vs_cat_int(tag, (int)sizeof(tag), (long)(pk * VS_BIN_HZ));
        vs_cat(tag, (int)sizeof(tag), "Hz ");
        char vbuf[12];
        vs_fmt_volts1(vbuf, (int)sizeof(vbuf), g_sc.fft_mag[primary][pk]);
        vs_cat(tag, (int)sizeof(tag), vbuf);
        int tw = ag_slen(tag) * 6 + 6;
        int tx = ag_clamp(pkx - tw / 2, px0 + 2, px0 + 382 - tw);
        int ty = SCOPE_Y + 25;
        ag_panel(tx, ty, tw, 13, 0x0b1422u, mcol);
        ag_text(tx + 3, ty + 3, tag, 0xffffffu);
    }
}

static void draw_scope_osd_time(void) {
    /* Trigger crosshair reticle & dashed trigger-level guide */
    int trig_y = SCOPE_Y + mv_to_local_y(g_sc.trig_level_mv);
    int trig_x = SCOPE_X + TRIG_LOCAL_X;
    unsigned tcol = g_sc.trig_found ? COL_TRIG : COL_TRIG_AUTO;

    for (int lx = 0; lx < SCOPE_W; lx += 6) {
        ag_rect(SCOPE_X + lx, trig_y, 3, 1, ag_blend(COL_CRT_CENTER, tcol, 140));
    }

    /* Vertical trigger time-position marker at top */
    ag_tri(trig_x - 3, SCOPE_Y + 2, trig_x + 3, SCOPE_Y + 2, trig_x, SCOPE_Y + 7, tcol);

    /* Crisp Trigger Crosshair at (trig_x, trig_y) */
    ag_rect(trig_x - 8, trig_y, 17, 1, tcol);
    ag_rect(trig_x, trig_y - 8, 1, 17, tcol);
    ag_frame(trig_x - 4, trig_y - 4, 9, 9, tcol);
    ag_px(trig_x, trig_y, 0xffffffu);

    /* Right-edge trigger level arrow (<T) and left-edge CH1/CH2 ground markers */
    ag_tri(SCOPE_X + SCOPE_W - 2, trig_y - 4,
           SCOPE_X + SCOPE_W - 2, trig_y + 4,
           SCOPE_X + SCOPE_W - 8, trig_y, tcol);
    int gnd_y = SCOPE_Y + SCOPE_CY;
    if (g_sc.ch[0].enabled) {
        ag_rect(SCOPE_X + 1, gnd_y - 5, 9, 9, COL_CH1);
        ag_char(SCOPE_X + 3, gnd_y - 4, '1', 0x050b12u, 1);
    }
    if (g_sc.ch[1].enabled) {
        ag_rect(SCOPE_X + 11, gnd_y - 5, 9, 9, COL_CH2);
        ag_char(SCOPE_X + 13, gnd_y - 4, '2', 0x050b12u, 1);
    }
}

static void draw_scope_hud(void) {
    /* Top-left compact HUD strip inside CRT */
    ag_rect_a(SCOPE_X + 2, SCOPE_Y + 2, SCOPE_W - 4, 14, 0x060c14u, 185);

    const char *mode_lbl = (g_sc.display_mode == MODE_TIME) ? "TIME"
                         : (g_sc.display_mode == MODE_FFT)  ? "FFT 32B"
                                                            : "XY LISS";
    ag_text(SCOPE_X + 6, SCOPE_Y + 5, mode_lbl, AG_TEXT);

    /* CH1 / CH2 V/div badges */
    char buf[24];
    int x = SCOPE_X + 60;
    if (g_sc.ch[0].enabled) {
        buf[0] = 0;
        vs_cat(buf, (int)sizeof(buf), "CH1:");
        vs_cat(buf, (int)sizeof(buf), vs_vdiv_labels[g_sc.vdiv_idx]);
        vs_cat(buf, (int)sizeof(buf), " ");
        vs_cat(buf, (int)sizeof(buf), vs_wf_short[g_sc.ch[0].waveform]);
        ag_text(x, SCOPE_Y + 5, buf, COL_CH1);
        x += ag_slen(buf) * 6 + 8;
    }
    if (g_sc.ch[1].enabled) {
        buf[0] = 0;
        vs_cat(buf, (int)sizeof(buf), "CH2:");
        vs_cat(buf, (int)sizeof(buf), vs_vdiv_labels[g_sc.vdiv_idx]);
        vs_cat(buf, (int)sizeof(buf), " ");
        vs_cat(buf, (int)sizeof(buf), vs_wf_short[g_sc.ch[1].waveform]);
        ag_text(x, SCOPE_Y + 5, buf, COL_CH2);
        x += ag_slen(buf) * 6 + 8;
    }
    if (g_sc.math_mode != MATH_OFF) {
        const char *ml = (g_sc.math_mode == MATH_ADD) ? "M:1+2" : "M:1*2";
        ag_text(x, SCOPE_Y + 5, ml, COL_MATH);
    }

    /* Top-right Trigger / Scale readout */
    char rbuf[32];
    rbuf[0] = 0;
    if (g_sc.display_mode == MODE_TIME) {
        vs_cat(rbuf, (int)sizeof(rbuf), (g_sc.trig_src == 0) ? "T1" : "T2");
        vs_cat(rbuf, (int)sizeof(rbuf), (g_sc.trig_slope == TRIG_RISING) ? "/ " : "\\ ");
        char lv[12];
        vs_fmt_volts1(lv, (int)sizeof(lv), g_sc.trig_level_mv);
        vs_cat(rbuf, (int)sizeof(rbuf), lv);
        vs_cat(rbuf, (int)sizeof(rbuf), g_sc.trig_found ? " LOCK" : " AUTO");
        int rw = ag_slen(rbuf) * 6;
        ag_text(SCOPE_X + SCOPE_W - rw - 6, SCOPE_Y + 5, rbuf,
                g_sc.trig_found ? COL_TRIG : COL_TRIG_AUTO);
    } else if (g_sc.display_mode == MODE_FFT) {
        vs_cat(rbuf, (int)sizeof(rbuf), g_sc.fft_db_scale ? "SCALE:48dB" : "SCALE:LIN");
        vs_cat(rbuf, (int)sizeof(rbuf), " 125Hz/B");
        int rw = ag_slen(rbuf) * 6;
        ag_text(SCOPE_X + SCOPE_W - rw - 6, SCOPE_Y + 5, rbuf, AG_ACCENT);
    } else {
        vs_cat(rbuf, (int)sizeof(rbuf), "X:CH1 Y:CH2");
        int rw = ag_slen(rbuf) * 6;
        ag_text(SCOPE_X + SCOPE_W - rw - 6, SCOPE_Y + 5, rbuf, COL_TRIG);
    }

    /* Bottom-right timebase / FFT span / XY ratio watermark */
    char bbuf[32];
    bbuf[0] = 0;
    if (g_sc.display_mode == MODE_TIME) {
        vs_cat(bbuf, (int)sizeof(bbuf), vs_tb_labels[g_sc.tb_idx]);
        vs_cat(bbuf, (int)sizeof(bbuf), "/div");
    } else if (g_sc.display_mode == MODE_FFT) {
        vs_cat(bbuf, (int)sizeof(bbuf), "SPAN 4.0kHz HANN");
    } else {
        vs_cat(bbuf, (int)sizeof(bbuf), "f1:");
        vs_cat_int(bbuf, (int)sizeof(bbuf), g_sc.ch[0].freq_hz);
        vs_cat(bbuf, (int)sizeof(bbuf), " f2:");
        vs_cat_int(bbuf, (int)sizeof(bbuf), g_sc.ch[1].freq_hz);
    }
    int bw = ag_slen(bbuf) * 6;
    if (g_sc.display_mode != MODE_FFT) {
        ag_rect_a(SCOPE_X + SCOPE_W - bw - 10, SCOPE_Y + SCOPE_H - 15,
                  bw + 8, 12, 0x060c14u, 175);
        ag_text(SCOPE_X + SCOPE_W - bw - 6, SCOPE_Y + SCOPE_H - 12, bbuf, AG_MUTED);
    }
}

static void render_scope_viewport(int clicked, int mx, int my) {
    /* Interactive click directly on CRT viewport */
    if (clicked && ag_hit(mx, my, SCOPE_X, SCOPE_Y + 16, SCOPE_W, SCOPE_H - 16)) {
        if (g_sc.display_mode == MODE_TIME) {
            g_sc.trig_level_mv = local_y_to_mv(my - SCOPE_Y);
            find_trigger_edge();
            g_sc.phosphor_dirty = 1;
            char lv[16];
            vs_fmt_volts1(lv, (int)sizeof(lv), g_sc.trig_level_mv);
            ag_scpy(g_sc.status_msg, "Trigger level set to ",
                    (int)sizeof(g_sc.status_msg));
            vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), lv);
        } else if (g_sc.display_mode == MODE_FFT) {
            int rel_x = mx - (SCOPE_X + 28);
            if (rel_x >= 0 && rel_x < 384) {
                int bin = rel_x / 12;
                if (g_sc.fft_cursor_bin == bin) {
                    g_sc.fft_cursor_bin = -1;
                    ag_scpy(g_sc.status_msg, "FFT cursor: auto peak tracking",
                            (int)sizeof(g_sc.status_msg));
                } else {
                    g_sc.fft_cursor_bin = bin;
                    ag_scpy(g_sc.status_msg, "FFT cursor locked to Bin ",
                            (int)sizeof(g_sc.status_msg));
                    vs_cat_pad2(g_sc.status_msg, (int)sizeof(g_sc.status_msg), bin);
                    vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), " (");
                    vs_cat_int(g_sc.status_msg, (int)sizeof(g_sc.status_msg),
                               (long)(bin * VS_BIN_HZ));
                    vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), " Hz)");
                }
            } else {
                g_sc.fft_db_scale = !g_sc.fft_db_scale;
                g_sc.phosphor_dirty = 1;
            }
        } else {
            phosphor_clear();
            g_sc.phosphor_dirty = 1;
            ag_scpy(g_sc.status_msg, "Cleared XY phosphor trails",
                    (int)sizeof(g_sc.status_msg));
        }
    }

    draw_crt_background();

    if (g_sc.display_mode == MODE_TIME) draw_graticule_time();
    else if (g_sc.display_mode == MODE_FFT) draw_graticule_fft();
    else draw_graticule_xy();

    composite_phosphor();

    if (g_sc.display_mode == MODE_TIME) draw_scope_osd_time();
    else if (g_sc.display_mode == MODE_FFT) draw_fft_bars_and_peak();

    draw_scope_hud();
}

/* --- Live Automated Measurements Strip (5 Cards Below CRT) --- */

static void draw_measurements_strip(void) {
    ag_panel(MEAS_X, MEAS_Y, MEAS_W, MEAS_H, AG_PANEL, AG_BORDER);

    static const int card_x[5] = { 8, 93, 176, 259, 342 };
    static const int card_w[5] = { 82, 80, 80, 80, 86 };
    static const char *const titles[5] = {
        "FREQ (Hz)", "Vpp", "Vrms", "PHASE DIFF", "PEAK BIN"
    };

    for (int i = 0; i < 5; ++i) {
        ag_panel(card_x[i], MEAS_Y + 2, card_w[i], MEAS_H - 4, AG_WELL, AG_BORDER);
        ag_text(card_x[i] + 4, MEAS_Y + 5, titles[i], AG_MUTED);
    }

    char s1[24], s2[24];

    /* Card 0: Freq (Hz) */
    if (g_sc.ch[0].enabled && g_sc.meas[0].freq_hz > 0) {
        s1[0] = 0;
        vs_cat(s1, (int)sizeof(s1), "1:");
        vs_cat_int(s1, (int)sizeof(s1), g_sc.meas[0].freq_hz);
        vs_cat(s1, (int)sizeof(s1), "Hz");
    } else {
        ag_scpy(s1, "1:---", (int)sizeof(s1));
    }
    if (g_sc.ch[1].enabled && g_sc.meas[1].freq_hz > 0) {
        s2[0] = 0;
        vs_cat(s2, (int)sizeof(s2), "2:");
        vs_cat_int(s2, (int)sizeof(s2), g_sc.meas[1].freq_hz);
        vs_cat(s2, (int)sizeof(s2), "Hz");
    } else {
        ag_scpy(s2, "2:---", (int)sizeof(s2));
    }
    ag_text_clip(card_x[0] + 4, MEAS_Y + 17, card_w[0] - 6, s1, COL_CH1);
    ag_text_clip(card_x[0] + 4, MEAS_Y + 29, card_w[0] - 6, s2, COL_CH2);

    /* Card 1: Vpp */
    if (g_sc.ch[0].enabled) {
        char vb[16];
        vs_fmt_volts(vb, (int)sizeof(vb), g_sc.meas[0].vpp_mv);
        ag_scpy(s1, "1:", (int)sizeof(s1));
        vs_cat(s1, (int)sizeof(s1), vb);
    } else {
        ag_scpy(s1, "1:OFF", (int)sizeof(s1));
    }
    if (g_sc.ch[1].enabled) {
        char vb[16];
        vs_fmt_volts(vb, (int)sizeof(vb), g_sc.meas[1].vpp_mv);
        ag_scpy(s2, "2:", (int)sizeof(s2));
        vs_cat(s2, (int)sizeof(s2), vb);
    } else {
        ag_scpy(s2, "2:OFF", (int)sizeof(s2));
    }
    ag_text_clip(card_x[1] + 4, MEAS_Y + 17, card_w[1] - 6, s1, COL_CH1);
    ag_text_clip(card_x[1] + 4, MEAS_Y + 29, card_w[1] - 6, s2, COL_CH2);

    /* Card 2: Vrms */
    if (g_sc.ch[0].enabled) {
        char vb[16];
        vs_fmt_volts(vb, (int)sizeof(vb), g_sc.meas[0].vrms_mv);
        ag_scpy(s1, "1:", (int)sizeof(s1));
        vs_cat(s1, (int)sizeof(s1), vb);
    } else {
        ag_scpy(s1, "1:OFF", (int)sizeof(s1));
    }
    if (g_sc.ch[1].enabled) {
        char vb[16];
        vs_fmt_volts(vb, (int)sizeof(vb), g_sc.meas[1].vrms_mv);
        ag_scpy(s2, "2:", (int)sizeof(s2));
        vs_cat(s2, (int)sizeof(s2), vb);
    } else {
        ag_scpy(s2, "2:OFF", (int)sizeof(s2));
    }
    ag_text_clip(card_x[2] + 4, MEAS_Y + 17, card_w[2] - 6, s1, COL_CH1);
    ag_text_clip(card_x[2] + 4, MEAS_Y + 29, card_w[2] - 6, s2, COL_CH2);

    /* Card 3: Phase Diff (CH2 - CH1) */
    if (g_sc.phase_valid) {
        s1[0] = 0;
        if (g_sc.phase_diff_deg > 0) vs_cat(s1, (int)sizeof(s1), "+");
        vs_cat_int(s1, (int)sizeof(s1), g_sc.phase_diff_deg);
        vs_cat(s1, (int)sizeof(s1), " deg");
    } else {
        ag_scpy(s1, "---", (int)sizeof(s1));
    }
    ag_text_clip(card_x[3] + 4, MEAS_Y + 17, card_w[3] - 6, s1, AG_TEXT);
    ag_text_clip(card_x[3] + 4, MEAS_Y + 29, card_w[3] - 6,
                 g_sc.trig_found ? "TRIG LOCK" : "TRIG AUTO",
                 g_sc.trig_found ? COL_TRIG : COL_TRIG_AUTO);

    /* Card 4: Peak Bin (from 64-pt Integer DFT) */
    int p_ch = g_sc.ch[g_sc.sel_ch].enabled ? g_sc.sel_ch
               : (g_sc.ch[0].enabled ? 0 : 1);
    if (g_sc.ch[p_ch].enabled) {
        s1[0] = 0;
        vs_cat(s1, (int)sizeof(s1), "B");
        vs_cat_pad2(s1, (int)sizeof(s1), g_sc.meas[p_ch].peak_bin);
        vs_cat(s1, (int)sizeof(s1), " ");
        vs_cat_int(s1, (int)sizeof(s1), g_sc.meas[p_ch].peak_hz);
        vs_cat(s1, (int)sizeof(s1), "Hz");

        char vb[16];
        vs_fmt_volts(vb, (int)sizeof(vb), g_sc.meas[p_ch].peak_mv);
        s2[0] = 0;
        vs_cat(s2, (int)sizeof(s2), (p_ch == 0) ? "C1 " : "C2 ");
        vs_cat(s2, (int)sizeof(s2), vb);
    } else {
        ag_scpy(s1, "B--", (int)sizeof(s1));
        ag_scpy(s2, "NO SIG", (int)sizeof(s2));
    }
    ag_text_clip(card_x[4] + 4, MEAS_Y + 17, card_w[4] - 6, s1,
                 (p_ch == 0) ? COL_CH1 : COL_CH2);
    ag_text_clip(card_x[4] + 4, MEAS_Y + 29, card_w[4] - 6, s2, AG_MUTED);
}

/* --- Custom Accent-Colored Slider Widget --- */

static int vs_slider_fmt(int x, int y, int w, int h, const char *label,
                         const char *val_str, int *val, int vmin, int vmax,
                         unsigned accent, int clicked, int mx, int my) {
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
    if (pct > 0) ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, accent, 120));
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, accent);
    int ty = y + (h - 7) / 2;
    if (label) ag_text_clip(x + 4, ty, w - 48, label, AG_TEXT);
    if (val_str) {
        int vw = ag_slen(val_str) * 6;
        ag_text(x + w - vw - 4, ty, val_str, 0xffffffu);
    }
    return changed;
}

/* --- Export WAV, Export BMP & Audio Audition --- */

static long vs_save_wav_capture(char *saved_path, int cap) {
    /* Synthesize 1.0 s (8000 samples @ 8 kHz) of live mixed scope output */
    unsigned rng0 = g_sc.rng_state ^ 0x91e10da5u;
    unsigned rng1 = g_sc.rng_state ^ 0x5a0d1e19u;
    int lp0 = 0, lp1 = 0;
    int active_n = (g_sc.ch[0].enabled ? 1 : 0) + (g_sc.ch[1].enabled ? 1 : 0);
    if (active_n == 0) active_n = 1;

    for (unsigned i = 0; i < VS_WAV_SAMPLES; ++i) {
        unsigned long long t = g_sc.sample_tick + (unsigned long long)i;
        int s0 = synth_channel_sample(&g_sc.ch[0], t, &rng0, &lp0);
        int s1 = synth_channel_sample(&g_sc.ch[1], t, &rng1, &lp1);
        int mix;
        if (g_sc.math_mode == MATH_MUL && g_sc.ch[0].enabled && g_sc.ch[1].enabled) {
            mix = (int)(((long long)s0 * (long long)s1) / 1000LL);
        } else {
            mix = (s0 + s1) / active_n;
        }
        /* Map +/-4000 mV cleanly onto 8-bit unsigned PCM [8..248] */
        int u = 128 + (mix * 120) / 4000;
        g_wav_buf[i] = (unsigned char)ag_clamp(u, 0, 255);
    }

    char path[64];
    ag_scpy(path, "/home/user/scope.wav", (int)sizeof(path));
    long rc = ag_save_wav_u8(path, g_wav_buf, VS_WAV_SAMPLES, VS_SAMPLE_RATE);
    for (int n = 2; rc == -VIBE_EEXIST && n <= 99; ++n) {
        ag_scpy(path, "/home/user/scope-", (int)sizeof(path));
        vs_cat_int(path, (int)sizeof(path), n);
        vs_cat(path, (int)sizeof(path), ".wav");
        rc = ag_save_wav_u8(path, g_wav_buf, VS_WAV_SAMPLES, VS_SAMPLE_RATE);
    }
    if (saved_path) ag_scpy(saved_path, path, cap);
    return rc;
}

static long vs_save_bmp_capture(char *saved_path, int cap) {
    char path[64];
    ag_scpy(path, "/home/user/vibescope.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    for (int n = 2; rc == -VIBE_EEXIST && n <= 99; ++n) {
        ag_scpy(path, "/home/user/vibescope-", (int)sizeof(path));
        vs_cat_int(path, (int)sizeof(path), n);
        vs_cat(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    }
    if (saved_path) ag_scpy(saved_path, path, cap);
    return rc;
}

static void vs_do_wav_export(unsigned now_ms) {
    char path[64];
    long rc = vs_save_wav_capture(path, (int)sizeof(path));
    if (rc > 0) {
        ag_scpy(g_sc.status_msg, "Saved WAV: ", (int)sizeof(g_sc.status_msg));
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), path);
        vs_set_badge("WAV SAVED", now_ms, 1800u);
    } else {
        ag_scpy(g_sc.status_msg, "WAV export failed (err ",
                (int)sizeof(g_sc.status_msg));
        vs_cat_int(g_sc.status_msg, (int)sizeof(g_sc.status_msg), rc);
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), ")");
        vs_set_badge("WAV ERR", now_ms, 1800u);
    }
}

static void vs_do_bmp_export(unsigned now_ms) {
    char path[64];
    long rc = vs_save_bmp_capture(path, (int)sizeof(path));
    if (rc > 0) {
        ag_scpy(g_sc.status_msg, "Saved BMP: ", (int)sizeof(g_sc.status_msg));
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), path);
        vs_set_badge("BMP SAVED", now_ms, 1800u);
    } else {
        ag_scpy(g_sc.status_msg, "BMP export failed (err ",
                (int)sizeof(g_sc.status_msg));
        vs_cat_int(g_sc.status_msg, (int)sizeof(g_sc.status_msg), rc);
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), ")");
        vs_set_badge("BMP ERR", now_ms, 1800u);
    }
}

static void vs_audition_audio(unsigned now_ms) {
    unsigned rng0 = g_sc.rng_state ^ 0x77aa3311u;
    unsigned rng1 = g_sc.rng_state ^ 0x1133aa77u;
    int lp0 = 0, lp1 = 0;
    int active_n = (g_sc.ch[0].enabled ? 1 : 0) + (g_sc.ch[1].enabled ? 1 : 0);
    if (active_n == 0) active_n = 1;

    for (unsigned i = 0; i < VS_AUD_FRAMES; ++i) {
        unsigned long long t = g_sc.sample_tick + (unsigned long long)i;
        int s0 = synth_channel_sample(&g_sc.ch[0], t, &rng0, &lp0);
        int s1 = synth_channel_sample(&g_sc.ch[1], t, &rng1, &lp1);
        int mix = (s0 + s1) / active_n;
        /* Soft fade-in / fade-out envelope (128 samples) to avoid click */
        int env = 256;
        if (i < 128u) env = (int)(i * 2u);
        else if (i > VS_AUD_FRAMES - 128u) env = (int)((VS_AUD_FRAMES - i) * 2u);
        int pcm = ((mix * 5) * env) / 256; /* +/-4000 mV -> +/-20000 s16 */
        g_aud_buf[i] = (short)ag_clamp(pcm, -30000, 30000);
    }

    long rc = vibe_audio_pcm_push(g_aud_buf, VS_AUD_FRAMES, VS_SAMPLE_RATE, 0);
    if (rc >= 0) {
        ag_scpy(g_sc.status_msg, "Auditioned 250ms scope waveform @ 8kHz",
                (int)sizeof(g_sc.status_msg));
        vs_set_badge("AUDIO OUT", now_ms, 1000u);
    } else {
        ag_scpy(g_sc.status_msg, "Audio device unavailable",
                (int)sizeof(g_sc.status_msg));
    }
}

/* --- Signal Generator Presets --- */

static void vs_load_preset(int preset_id) {
    if (preset_id == 0) {
        /* DUAL: Classic Harmonic Scope (CH1 500Hz Sine, CH2 1000Hz Triangle) */
        g_sc.ch[0].enabled = 1; g_sc.ch[0].waveform = WF_SINE;
        g_sc.ch[0].freq_hz = 500; g_sc.ch[0].amp_mv = 2800;
        g_sc.ch[0].phase_deg = 0; g_sc.ch[0].duty = 50;

        g_sc.ch[1].enabled = 1; g_sc.ch[1].waveform = WF_TRIANGLE;
        g_sc.ch[1].freq_hz = 1000; g_sc.ch[1].amp_mv = 1800;
        g_sc.ch[1].phase_deg = 90; g_sc.ch[1].duty = 50;

        g_sc.math_mode = MATH_OFF;
        g_sc.tb_idx = 2; /* 1.0 ms/div */
        g_sc.trig_src = 0;
        g_sc.trig_level_mv = 0;
        ag_scpy(g_sc.status_msg, "Preset: Dual Harmonic (500Hz Sin + 1kHz Tri)",
                (int)sizeof(g_sc.status_msg));
    } else if (preset_id == 1) {
        /* LISS: Classic 3:2 Lissajous Knot */
        g_sc.ch[0].enabled = 1; g_sc.ch[0].waveform = WF_SINE;
        g_sc.ch[0].freq_hz = 750; g_sc.ch[0].amp_mv = 3000;
        g_sc.ch[0].phase_deg = 0; g_sc.ch[0].duty = 50;

        g_sc.ch[1].enabled = 1; g_sc.ch[1].waveform = WF_SINE;
        g_sc.ch[1].freq_hz = 500; g_sc.ch[1].amp_mv = 3000;
        g_sc.ch[1].phase_deg = 90; g_sc.ch[1].duty = 50;

        g_sc.math_mode = MATH_OFF;
        g_sc.display_mode = MODE_XY;
        g_sc.persist_mode = PERSIST_HI;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Preset: 3:2 Lissajous Phase Figure (750:500Hz)",
                (int)sizeof(g_sc.status_msg));
    } else if (preset_id == 2) {
        /* AM/FM: RF Modulation Showcase */
        g_sc.ch[0].enabled = 1; g_sc.ch[0].waveform = WF_AM;
        g_sc.ch[0].freq_hz = 1500; g_sc.ch[0].amp_mv = 3000;
        g_sc.ch[0].phase_deg = 0; g_sc.ch[0].duty = 80;

        g_sc.ch[1].enabled = 1; g_sc.ch[1].waveform = WF_FM;
        g_sc.ch[1].freq_hz = 1000; g_sc.ch[1].amp_mv = 2200;
        g_sc.ch[1].phase_deg = 0; g_sc.ch[1].duty = 65;

        g_sc.math_mode = MATH_OFF;
        g_sc.tb_idx = 3; /* 2.0 ms/div */
        g_sc.trig_holdoff = 35;
        ag_scpy(g_sc.status_msg, "Preset: AM Carrier + FM Sweep Modulation",
                (int)sizeof(g_sc.status_msg));
    } else if (preset_id == 3) {
        /* BEAT: Two-Tone Interference + Violet Math Sum */
        g_sc.ch[0].enabled = 1; g_sc.ch[0].waveform = WF_SINE;
        g_sc.ch[0].freq_hz = 1000; g_sc.ch[0].amp_mv = 1800;
        g_sc.ch[0].phase_deg = 0; g_sc.ch[0].duty = 50;

        g_sc.ch[1].enabled = 1; g_sc.ch[1].waveform = WF_SINE;
        g_sc.ch[1].freq_hz = 1125; g_sc.ch[1].amp_mv = 1800;
        g_sc.ch[1].phase_deg = 0; g_sc.ch[1].duty = 50;

        g_sc.math_mode = MATH_ADD;
        g_sc.tb_idx = 3; /* 2.0 ms/div */
        ag_scpy(g_sc.status_msg, "Preset: Beat Envelope (1000Hz + 1125Hz Math ADD)",
                (int)sizeof(g_sc.status_msg));
    } else {
        /* PWM: Asymmetric Pulse + Sawtooth + Ring Modulator */
        g_sc.ch[0].enabled = 1; g_sc.ch[0].waveform = WF_SQUARE;
        g_sc.ch[0].freq_hz = 625; g_sc.ch[0].amp_mv = 2400;
        g_sc.ch[0].phase_deg = 0; g_sc.ch[0].duty = 25;

        g_sc.ch[1].enabled = 1; g_sc.ch[1].waveform = WF_SAWTOOTH;
        g_sc.ch[1].freq_hz = 625; g_sc.ch[1].amp_mv = 2400;
        g_sc.ch[1].phase_deg = 45; g_sc.ch[1].duty = 50;

        g_sc.math_mode = MATH_MUL;
        g_sc.tb_idx = 2; /* 1.0 ms/div */
        ag_scpy(g_sc.status_msg, "Preset: 25% PWM Square + Sawtooth (CH1*CH2)",
                (int)sizeof(g_sc.status_msg));
    }
    g_sc.phosphor_dirty = 1;
}

/* --- Right Instrument Control Rack (x=434..634, y=26..339) --- */

static void draw_control_rack(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(RACK_X, RACK_Y, RACK_W, RACK_H, AG_PANEL, AG_BORDER);

    /* Row 1: Display Modes (1 TIME, 2 FFT, 3 XY) */
    if (ag_button(RACK_IX, 30, 62, 18, "1 TIME", g_sc.display_mode == MODE_TIME,
                  AG_ACCENT, clicked, mx, my)) {
        g_sc.display_mode = MODE_TIME;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Mode: Time-Domain Dual-Channel Scope",
                (int)sizeof(g_sc.status_msg));
    }
    if (ag_button(RACK_IX + 65, 30, 62, 18, "2 FFT", g_sc.display_mode == MODE_FFT,
                  AG_ACCENT, clicked, mx, my)) {
        g_sc.display_mode = MODE_FFT;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Mode: 32-Band Integer DFT Spectrum Analyzer",
                (int)sizeof(g_sc.status_msg));
    }
    if (ag_button(RACK_IX + 130, 30, 62, 18, "3 XY", g_sc.display_mode == MODE_XY,
                  AG_ACCENT, clicked, mx, my)) {
        g_sc.display_mode = MODE_XY;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Mode: XY Lissajous Phase Plot (CH1 vs CH2)",
                (int)sizeof(g_sc.status_msg));
    }

    /* Row 2: Transport & Exports (RUN/HOLD, SGL, WAV, BMP) */
    const char *run_lbl = (g_sc.acq_state == ACQ_HOLD) ? "HOLD" : "RUN";
    unsigned run_col = (g_sc.acq_state == ACQ_HOLD) ? AG_DANGER : AG_OK;
    if (ag_button(RACK_IX, 51, 46, 18, run_lbl, 1, run_col, clicked, mx, my)) {
        g_sc.acq_state = (g_sc.acq_state == ACQ_HOLD) ? ACQ_RUN : ACQ_HOLD;
        ag_scpy(g_sc.status_msg,
                (g_sc.acq_state == ACQ_HOLD) ? "Acquisition FROZEN (HOLD)"
                                             : "Acquisition RUNNING",
                (int)sizeof(g_sc.status_msg));
    }
    if (ag_button(RACK_IX + 49, 51, 46, 18, "SGL",
                  g_sc.acq_state == ACQ_SINGLE, AG_WARN, clicked, mx, my)) {
        g_sc.acq_state = ACQ_SINGLE;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Single Trigger ARMED...",
                (int)sizeof(g_sc.status_msg));
    }
    if (ag_button(RACK_IX + 98, 51, 45, 18, "WAV", 0, COL_CH1, clicked, mx, my)) {
        vs_do_wav_export(now_ms);
    }
    if (ag_button(RACK_IX + 146, 51, 46, 18, "BMP", 0, COL_CH2, clicked, mx, my)) {
        g_sc.pending_bmp = 1;
    }

    /* Row 3: Time/Div Slider + CRT Phosphor Persistence Button */
    if (vs_slider_fmt(RACK_IX, 72, 148, 16, "Time/Div",
                      vs_tb_labels[g_sc.tb_idx], &g_sc.tb_idx, 0, 6,
                      AG_ACCENT, clicked, mx, my)) {
        g_sc.phosphor_dirty = 1;
    }
    static const char *const phs_lbl[PERSIST_COUNT] = { "P:OF", "P:LO", "P:HI" };
    if (ag_button(RACK_IX + 151, 72, 41, 16, phs_lbl[g_sc.persist_mode],
                  g_sc.persist_mode != PERSIST_OFF, COL_TRIG, clicked, mx, my)) {
        g_sc.persist_mode = (g_sc.persist_mode + 1) % PERSIST_COUNT;
        if (g_sc.persist_mode == PERSIST_OFF) phosphor_clear();
        ag_scpy(g_sc.status_msg, "CRT Phosphor persistence updated",
                (int)sizeof(g_sc.status_msg));
    }

    /* Row 4: Trigger & Math Overlay Section */
    ag_rect(RACK_IX, 93, RACK_IW, 1, AG_BORDER);
    ag_text(RACK_IX, 96, "TRIGGER & MATH", AG_MUTED);

    const char *tsrc_lbl = (g_sc.trig_src == 0) ? "T:CH1" : "T:CH2";
    if (ag_button(RACK_IX, 105, 46, 16, tsrc_lbl, 1,
                  (g_sc.trig_src == 0) ? COL_CH1 : COL_CH2, clicked, mx, my)) {
        g_sc.trig_src ^= 1;
        g_sc.phosphor_dirty = 1;
    }
    const char *edge_lbl = (g_sc.trig_slope == TRIG_RISING) ? "RISE" : "FALL";
    if (ag_button(RACK_IX + 49, 105, 46, 16, edge_lbl, 1,
                  COL_TRIG, clicked, mx, my)) {
        g_sc.trig_slope ^= 1;
        g_sc.phosphor_dirty = 1;
    }
    static const char *const math_lbl[MATH_COUNT] = {
        "MATH:OFF", "M:CH1+CH2", "M:CH1*CH2"
    };
    if (ag_button(RACK_IX + 98, 105, 94, 16, math_lbl[g_sc.math_mode],
                  g_sc.math_mode != MATH_OFF, COL_MATH, clicked, mx, my)) {
        g_sc.math_mode = (g_sc.math_mode + 1) % MATH_COUNT;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg,
                g_sc.math_mode == MATH_OFF ? "Math trace OFF"
                : (g_sc.math_mode == MATH_ADD ? "Math trace: CH1 + CH2 (Violet)"
                                              : "Math trace: CH1 * CH2 (Violet)"),
                (int)sizeof(g_sc.status_msg));
    }

    char tl_str[12];
    vs_fmt_volts1(tl_str, (int)sizeof(tl_str), g_sc.trig_level_mv);
    int tl_step = g_sc.trig_level_mv / 100;
    if (vs_slider_fmt(RACK_IX, 124, 112, 15, "Trig", tl_str,
                      &tl_step, -40, 40, COL_TRIG, clicked, mx, my)) {
        g_sc.trig_level_mv = tl_step * 100;
        g_sc.phosphor_dirty = 1;
    }
    char ho_str[10];
    ho_str[0] = 0;
    vs_cat_int(ho_str, (int)sizeof(ho_str), g_sc.trig_holdoff);
    vs_cat(ho_str, (int)sizeof(ho_str), "%");
    vs_slider_fmt(RACK_IX + 115, 124, 77, 15, "Hld", ho_str,
                  &g_sc.trig_holdoff, 0, 100, AG_WARN, clicked, mx, my);

    /* Row 5: Dual-Channel Function Generator */
    ag_rect(RACK_IX, 143, RACK_IW, 1, AG_BORDER);

    if (ag_button(RACK_IX, 147, 64, 18, "CH1 GEN", g_sc.sel_ch == 0,
                  COL_CH1, clicked, mx, my)) {
        g_sc.sel_ch = 0;
    }
    if (ag_button(RACK_IX + 66, 147, 28, 18, g_sc.ch[0].enabled ? "ON" : "OF",
                  g_sc.ch[0].enabled, COL_CH1, clicked, mx, my)) {
        g_sc.ch[0].enabled = !g_sc.ch[0].enabled;
        g_sc.phosphor_dirty = 1;
    }
    if (ag_button(RACK_IX + 98, 147, 64, 18, "CH2 GEN", g_sc.sel_ch == 1,
                  COL_CH2, clicked, mx, my)) {
        g_sc.sel_ch = 1;
    }
    if (ag_button(RACK_IX + 164, 147, 28, 18, g_sc.ch[1].enabled ? "ON" : "OF",
                  g_sc.ch[1].enabled, COL_CH2, clicked, mx, my)) {
        g_sc.ch[1].enabled = !g_sc.ch[1].enabled;
        g_sc.phosphor_dirty = 1;
    }

    ChannelCfg *ac = &g_sc.ch[g_sc.sel_ch];
    unsigned ch_col = (g_sc.sel_ch == 0) ? COL_CH1 : COL_CH2;

    /* 7 Waveforms across two tidy rows */
    static const int wf_x[7] = { 0, 49, 98, 146, 0, 65, 130 };
    static const int wf_y[7] = { 169, 169, 169, 169, 188, 188, 188 };
    static const int wf_w[7] = { 46, 46, 45, 46, 62, 62, 62 };
    static const char *const wf_btn[7] = {
        "SINE", "SQR", "TRI", "SAW", "AM MOD", "FM SWP", "NOISE"
    };
    for (int w = 0; w < WF_COUNT; ++w) {
        if (ag_button(RACK_IX + wf_x[w], wf_y[w], wf_w[w], 16, wf_btn[w],
                      ac->waveform == w, ch_col, clicked, mx, my)) {
            ac->waveform = w;
            g_sc.phosphor_dirty = 1;
            ag_scpy(g_sc.status_msg, (g_sc.sel_ch == 0) ? "CH1 wave: " : "CH2 wave: ",
                    (int)sizeof(g_sc.status_msg));
            vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), vs_wf_names[w]);
        }
    }

    /* 4 Live Parameter Sliders (Freq, Amp, Phase, Duty) */
    char vbuf[16];

    vbuf[0] = 0;
    vs_cat_int(vbuf, (int)sizeof(vbuf), ac->freq_hz);
    vs_cat(vbuf, (int)sizeof(vbuf), "Hz");
    int freq_step = ac->freq_hz / 25; /* 25 Hz crisp steps: 125..3600 Hz */
    if (vs_slider_fmt(RACK_IX, 208, RACK_IW, 17, "FREQ", vbuf,
                      &freq_step, 5, 144, ch_col, clicked, mx, my)) {
        ac->freq_hz = freq_step * 25;
    }

    vs_fmt_volts1(vbuf, (int)sizeof(vbuf), ac->amp_mv);
    int amp_step = ac->amp_mv / 100; /* 0.1V steps: 0.2V..4.0V peak */
    if (vs_slider_fmt(RACK_IX, 228, RACK_IW, 17, "AMP", vbuf,
                      &amp_step, 2, 40, ch_col, clicked, mx, my)) {
        ac->amp_mv = amp_step * 100;
    }

    vbuf[0] = 0;
    vs_cat_int(vbuf, (int)sizeof(vbuf), ac->phase_deg);
    vs_cat(vbuf, (int)sizeof(vbuf), "d");
    vs_slider_fmt(RACK_IX, 248, RACK_IW, 17, "PHASE", vbuf,
                  &ac->phase_deg, 0, 359, ch_col, clicked, mx, my);

    vbuf[0] = 0;
    vs_cat_int(vbuf, (int)sizeof(vbuf), ac->duty);
    vs_cat(vbuf, (int)sizeof(vbuf), "%");
    vs_slider_fmt(RACK_IX, 268, RACK_IW, 17, "DUTY", vbuf,
                  &ac->duty, 5, 95, ch_col, clicked, mx, my);

    /* Row 6: Curated Signal Presets & Audio Audition */
    ag_rect(RACK_IX, 289, RACK_IW, 1, AG_BORDER);
    ag_text(RACK_IX, 292, "PRESETS & AUDIO", AG_MUTED);

    if (ag_button(RACK_IX, 302, 62, 16, "DUAL", 0, COL_CH1, clicked, mx, my)) {
        vs_load_preset(0);
    }
    if (ag_button(RACK_IX + 65, 302, 62, 16, "LISS", 0, COL_TRIG, clicked, mx, my)) {
        vs_load_preset(1);
    }
    if (ag_button(RACK_IX + 130, 302, 62, 16, "AM/FM", 0, COL_CH2, clicked, mx, my)) {
        vs_load_preset(2);
    }

    if (ag_button(RACK_IX, 320, 62, 16, "BEAT", 0, COL_MATH, clicked, mx, my)) {
        vs_load_preset(3);
    }
    if (ag_button(RACK_IX + 65, 320, 62, 16, "PWM", 0, AG_ACCENT, clicked, mx, my)) {
        vs_load_preset(4);
    }
    if (ag_button(RACK_IX + 130, 320, 62, 16, "AUD", 0, AG_OK, clicked, mx, my)) {
        vs_audition_audio(now_ms);
    }
}

/* --- Full Studio Frame Composition --- */

static void draw_full_frame(int clicked, int mx, int my, unsigned now_ms) {
    ag_clear(AG_BG);

    /* Top Bar Pill */
    char pill[32];
    if (g_sc.top_badge[0] && (int)(g_sc.badge_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_sc.top_badge, (int)sizeof(pill));
    } else if (g_sc.acq_state == ACQ_HOLD) {
        ag_scpy(pill, "HOLD  FROZEN", (int)sizeof(pill));
    } else if (g_sc.acq_state == ACQ_SINGLE) {
        ag_scpy(pill, "SINGLE ARMED", (int)sizeof(pill));
    } else {
        ag_scpy(pill, g_sc.trig_found ? "RUN  TRIG'D" : "RUN  AUTO",
                (int)sizeof(pill));
    }
    ag_topbar("VIBESCOPE", "Dual-Ch DSO, FFT & Lissajous", pill);

    render_scope_viewport(clicked, mx, my);
    draw_measurements_strip();
    draw_control_rack(clicked, mx, my, now_ms);

    /* Right status bar readout */
    char right[40];
    right[0] = 0;
    vs_cat(right, (int)sizeof(right), "8kHz ");
    vs_cat(right, (int)sizeof(right), vs_tb_labels[g_sc.tb_idx]);
    vs_cat(right, (int)sizeof(right), "/d ");
    vs_cat(right, (int)sizeof(right), vs_vdiv_labels[g_sc.vdiv_idx]);
    vs_cat(right, (int)sizeof(right), "/d");

    ag_statusbar(g_sc.status_msg, right);
}

/* --- Keyboard Controls --- */

static int handle_key(int key, unsigned now_ms) {
    if (key == 'q' || key == 'Q' || key == 27) return 1;

    ChannelCfg *ac = &g_sc.ch[g_sc.sel_ch];

    if (key == '1') {
        g_sc.display_mode = MODE_TIME;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Mode 1: Time-Domain Dual Scope",
                (int)sizeof(g_sc.status_msg));
    } else if (key == '2') {
        g_sc.display_mode = MODE_FFT;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Mode 2: FFT 32-Band Magnitude Spectrum",
                (int)sizeof(g_sc.status_msg));
    } else if (key == '3') {
        g_sc.display_mode = MODE_XY;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Mode 3: XY Lissajous Phase Plot",
                (int)sizeof(g_sc.status_msg));
    } else if (key == ' ') {
        g_sc.acq_state = (g_sc.acq_state == ACQ_HOLD) ? ACQ_RUN : ACQ_HOLD;
        ag_scpy(g_sc.status_msg,
                (g_sc.acq_state == ACQ_HOLD) ? "Scope FROZEN (Space to resume)"
                                             : "Scope RUNNING",
                (int)sizeof(g_sc.status_msg));
    } else if (key == 't' || key == 'T') {
        g_sc.acq_state = ACQ_SINGLE;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Single Trigger ARMED",
                (int)sizeof(g_sc.status_msg));
    } else if (key == 'm' || key == 'M') {
        g_sc.math_mode = (g_sc.math_mode + 1) % MATH_COUNT;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg,
                g_sc.math_mode == MATH_OFF ? "Math trace: OFF"
                : (g_sc.math_mode == MATH_ADD ? "Math trace: CH1 + CH2 (Violet)"
                                              : "Math trace: CH1 * CH2 (Violet)"),
                (int)sizeof(g_sc.status_msg));
    } else if (key == 'w' || key == 'W') {
        vs_do_wav_export(now_ms);
    } else if (key == 's' || key == 'S') {
        g_sc.pending_bmp = 1;
    } else if (key == 'e' || key == 'E') {
        g_sc.trig_slope ^= 1;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg,
                (g_sc.trig_slope == TRIG_RISING) ? "Trigger Edge: RISING"
                                                 : "Trigger Edge: FALLING",
                (int)sizeof(g_sc.status_msg));
    } else if (key == 'r' || key == 'R') {
        g_sc.trig_src ^= 1;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg,
                (g_sc.trig_src == 0) ? "Trigger Source: CH1"
                                     : "Trigger Source: CH2",
                (int)sizeof(g_sc.status_msg));
    } else if (key == '\t' || key == 'c' || key == 'C') {
        g_sc.sel_ch ^= 1;
        ag_scpy(g_sc.status_msg,
                (g_sc.sel_ch == 0) ? "Selected Generator: CH1 (Cyan)"
                                   : "Selected Generator: CH2 (Amber)",
                (int)sizeof(g_sc.status_msg));
    } else if (key == 'x' || key == 'X') {
        ac->enabled = !ac->enabled;
        g_sc.phosphor_dirty = 1;
    } else if (key == 'f' || key == 'F') {
        ac->waveform = (ac->waveform + 1) % WF_COUNT;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, (g_sc.sel_ch == 0) ? "CH1 wave: " : "CH2 wave: ",
                (int)sizeof(g_sc.status_msg));
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg),
               vs_wf_names[ac->waveform]);
    } else if (key == 'p' || key == 'P') {
        g_sc.persist_mode = (g_sc.persist_mode + 1) % PERSIST_COUNT;
        if (g_sc.persist_mode == PERSIST_OFF) phosphor_clear();
    } else if (key == 'd' || key == 'D') {
        g_sc.fft_db_scale = !g_sc.fft_db_scale;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg,
                g_sc.fft_db_scale ? "FFT scale: 48 dB logarithmic"
                                  : "FFT scale: Linear mV",
                (int)sizeof(g_sc.status_msg));
    } else if (key == 'v' || key == 'V') {
        g_sc.vdiv_idx = (g_sc.vdiv_idx + 1) % 3;
        g_sc.phosphor_dirty = 1;
        ag_scpy(g_sc.status_msg, "Vertical scale: ", (int)sizeof(g_sc.status_msg));
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg),
               vs_vdiv_labels[g_sc.vdiv_idx]);
        vs_cat(g_sc.status_msg, (int)sizeof(g_sc.status_msg), "/div");
    } else if (key == '[' || key == '{') {
        g_sc.tb_idx = ag_clamp(g_sc.tb_idx - 1, 0, 6);
        g_sc.phosphor_dirty = 1;
    } else if (key == ']' || key == '}') {
        g_sc.tb_idx = ag_clamp(g_sc.tb_idx + 1, 0, 6);
        g_sc.phosphor_dirty = 1;
    } else if (key == '+' || key == '=') {
        ac->freq_hz = ag_clamp(ac->freq_hz + 125, 125, 3600);
    } else if (key == '-' || key == '_') {
        ac->freq_hz = ag_clamp(ac->freq_hz - 125, 125, 3600);
    } else if (key == '.' || key == '>') {
        ac->phase_deg = (ac->phase_deg + 15) % 360;
    } else if (key == ',' || key == '<') {
        ac->phase_deg = (ac->phase_deg + 345) % 360;
    } else if (key == 'a' || key == 'A') {
        vs_audition_audio(now_ms);
    }

    return 0;
}

/* --- Initialization --- */

static void vs_init_defaults(void) {
    vu_memset(&g_sc, 0, sizeof(g_sc));
    g_sc.rng_state = 0x5c0be713u;
    g_sc.display_mode = MODE_TIME;
    g_sc.acq_state = ACQ_RUN;
    g_sc.persist_mode = PERSIST_LO;
    g_sc.tb_idx = 2; /* 1.0 ms/div */
    g_sc.vdiv_idx = 1; /* 1.0 V/div */
    g_sc.fft_db_scale = 1;
    g_sc.fft_cursor_bin = -1;
    g_sc.trig_src = 0;
    g_sc.trig_slope = TRIG_RISING;
    g_sc.trig_level_mv = 0;
    g_sc.trig_holdoff = 10;
    g_sc.phosphor_dirty = 1;

    /* Default vivid dual-channel demo configuration */
    g_sc.ch[0].enabled = 1;
    g_sc.ch[0].waveform = WF_SINE;
    g_sc.ch[0].freq_hz = 500;
    g_sc.ch[0].amp_mv = 2600;
    g_sc.ch[0].phase_deg = 0;
    g_sc.ch[0].duty = 50;

    g_sc.ch[1].enabled = 1;
    g_sc.ch[1].waveform = WF_SINE;
    g_sc.ch[1].freq_hz = 1000;
    g_sc.ch[1].amp_mv = 1800;
    g_sc.ch[1].phase_deg = 90;
    g_sc.ch[1].duty = 50;

    ag_scpy(g_sc.status_msg,
            "1-3:Mode Spc:Run T:Single M:Math F:Wave W:WAV S:BMP Q:Quit",
            (int)sizeof(g_sc.status_msg));
}

static void render_current_phosphor(int fresh) {
    if (fresh) phosphor_clear();
    else phosphor_decay();

    if (g_sc.display_mode == MODE_TIME) render_phosphor_time();
    else if (g_sc.display_mode == MODE_FFT) render_phosphor_fft();
    else render_phosphor_xy();
}

/* --- CLI Help & Automated Self-Test --- */

static void vs_print_help(void) {
    vibe_print(
        "VibeScope - Dual-Channel Digital Storage Oscilloscope & FFT Analyzer\n"
        "Usage: run vibescope [options]\n"
        "  (no args)     Launch 640x360 interactive CRT oscilloscope studio\n"
        "  --self-test   Verify integer DFT peak bin detection & export /home/user/vibescope-test.bmp\n"
        "  --help        Show this usage message\n"
        "Controls:\n"
        "  1-3: Mode (Time / FFT 32-Band / XY Lissajous)   Space: Run/Freeze\n"
        "  T: Single Trigger   E: Rising/Falling Edge   R: Trig Source (CH1/CH2)\n"
        "  M: Math Overlay (CH1+CH2 / CH1*CH2)   Tab: Select CH1/CH2   F: Waveform\n"
        "  [/]: Time/Div   V: V/Div   -/+: Freq   ,/.: Phase   P: Phosphor   D: dB/Lin\n"
        "  W: Export /home/user/scope.wav   S: Export /home/user/vibescope.bmp   Q/Esc: Quit\n"
    );
}

static int vs_run_self_test(void) {
    if (vs_alloc_buffers() < 0) {
        vibe_print("vibescope: FAIL (alloc)\n");
        return 1;
    }

    vs_init_defaults();
    g_sc.sample_tick = 0ULL;

    /* Test 1: Known 1000 Hz pure Sine wave on CH1 (exact DFT bin 8 @ 8000 Hz / 64) */
    g_sc.ch[0].enabled = 1;
    g_sc.ch[0].waveform = WF_SINE;
    g_sc.ch[0].freq_hz = 1000;
    g_sc.ch[0].amp_mv = 2000; /* 4.00 Vpp, ~1.414 Vrms */
    g_sc.ch[0].phase_deg = 0;
    g_sc.ch[0].duty = 50;

    g_sc.ch[1].enabled = 1;
    g_sc.ch[1].waveform = WF_SINE;
    g_sc.ch[1].freq_hz = 1000;
    g_sc.ch[1].amp_mv = 2000;
    g_sc.ch[1].phase_deg = 90; /* +90 deg lead */
    g_sc.ch[1].duty = 50;

    g_sc.math_mode = MATH_ADD;
    g_sc.trig_src = 0;
    g_sc.trig_slope = TRIG_RISING;
    g_sc.trig_level_mv = 0;
    g_sc.trig_holdoff = 0;

    acquire_and_analyze();

    if (g_sc.meas[0].peak_bin != 8 || g_sc.meas[0].peak_hz != 1000) {
        vibe_print("vibescope: FAIL (dft bin 1000Hz got ");
        vu_print_i64(g_sc.meas[0].peak_bin);
        vibe_print(")\n");
        return 1;
    }
    if (g_sc.meas[0].peak_mv < 1800 || g_sc.meas[0].peak_mv > 2200) {
        vibe_print("vibescope: FAIL (dft mag)\n");
        return 1;
    }
    if (g_sc.fft_mag[0][20] > 40) {
        vibe_print("vibescope: FAIL (dft noise floor)\n");
        return 1;
    }
    if (g_sc.meas[0].freq_hz < 990 || g_sc.meas[0].freq_hz > 1010) {
        vibe_print("vibescope: FAIL (freq meas)\n");
        return 1;
    }
    if (g_sc.meas[0].vpp_mv < 3850 || g_sc.meas[0].vpp_mv > 4150) {
        vibe_print("vibescope: FAIL (vpp meas)\n");
        return 1;
    }
    if (g_sc.meas[0].vrms_mv < 1350 || g_sc.meas[0].vrms_mv > 1480) {
        vibe_print("vibescope: FAIL (vrms meas)\n");
        return 1;
    }
    if (!g_sc.phase_valid || g_sc.phase_diff_deg < 82 || g_sc.phase_diff_deg > 98) {
        vibe_print("vibescope: FAIL (phase diff)\n");
        return 1;
    }
    if (!g_sc.trig_found) {
        vibe_print("vibescope: FAIL (rising trigger)\n");
        return 1;
    }

    /* Test 2: Known 2000 Hz pure Sine wave => exact DFT bin 16 */
    g_sc.ch[0].freq_hz = 2000;
    g_sc.trig_slope = TRIG_FALLING;
    acquire_and_analyze();

    if (g_sc.meas[0].peak_bin != 16 || g_sc.meas[0].peak_hz != 2000) {
        vibe_print("vibescope: FAIL (dft bin 2000Hz got ");
        vu_print_i64(g_sc.meas[0].peak_bin);
        vibe_print(")\n");
        return 1;
    }
    if (!g_sc.trig_found) {
        vibe_print("vibescope: FAIL (falling trigger)\n");
        return 1;
    }

    /* Test 3: Verify CH1*CH2 math overlay & render all 3 modes offscreen */
    vs_load_preset(0);
    g_sc.math_mode = MATH_ADD;
    acquire_and_analyze();

    g_sc.display_mode = MODE_XY;
    render_current_phosphor(1);
    draw_full_frame(0, 0, 0, 0u);

    g_sc.display_mode = MODE_FFT;
    render_current_phosphor(1);
    draw_full_frame(0, 0, 0, 0u);

    g_sc.display_mode = MODE_TIME;
    render_current_phosphor(1);
    draw_full_frame(0, 0, 0, 0u);

    /* Test 4: Export 24-bit BMP snapshot to /home/user/vibescope-test.bmp */
    const char *test_bmp = "/home/user/vibescope-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibescope: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 14) != 40u ||
        ag_rd16(ag_io_scratch + 26) != 1u ||
        ag_rd16(ag_io_scratch + 28) != 24u ||
        ag_rd32(ag_io_scratch + 18) == 0u ||
        ag_rd32(ag_io_scratch + 22) == 0u) {
        vibe_print("vibescope: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibescope: OK\n");
    return 0;
}

/* --- Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vs_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vs_run_self_test();
        }
        vibe_print("vibescope: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vs_print_help();
        return 1;
    }

    if (vs_alloc_buffers() < 0) {
        vibe_print("vibescope: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibescope: failed to open 640x360 canvas\n");
        return 1;
    }

    vs_init_defaults();
    unsigned seed = (unsigned)vibe_clock_ms();
    if (seed != 0u) g_sc.rng_state = seed ^ 0x5c0be713u;

    acquire_and_analyze();
    render_current_phosphor(1);
    g_sc.phosphor_dirty = 0;

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 120u) dt_ms = 120u;
        last_ms = now_ms;

        /* Drain keyboard queue */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms)) { quit = 1; break; }
        }
        if (quit) break;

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
        }

        /* Advance continuous acquisition clock when running or armed */
        if (g_sc.acq_state == ACQ_RUN) {
            unsigned adv = (dt_ms * VS_SAMPLE_RATE) / 1000u;
            if (adv < 32u) adv = 32u;
            g_sc.sample_tick += (unsigned long long)adv;
            acquire_and_analyze();
            render_current_phosphor(g_sc.phosphor_dirty);
            g_sc.phosphor_dirty = 0;
        } else if (g_sc.acq_state == ACQ_SINGLE) {
            unsigned adv = (dt_ms * VS_SAMPLE_RATE) / 1000u;
            if (adv < 32u) adv = 32u;
            g_sc.sample_tick += (unsigned long long)adv;
            acquire_and_analyze();
            if (g_sc.trig_found) {
                g_sc.acq_state = ACQ_HOLD;
                render_current_phosphor(1);
                g_sc.phosphor_dirty = 0;
                ag_scpy(g_sc.status_msg, "Single Trigger CAPTURED & FROZEN",
                        (int)sizeof(g_sc.status_msg));
                vs_set_badge("TRIG CAPTURED", now_ms, 1800u);
            } else {
                render_current_phosphor(g_sc.phosphor_dirty);
                g_sc.phosphor_dirty = 0;
            }
        } else if (g_sc.phosphor_dirty) {
            /* Mode/scale changed while HOLD: re-render captured buffer cleanly */
            compute_math_trace();
            find_trigger_edge();
            render_current_phosphor(1);
            g_sc.phosphor_dirty = 0;
        }

        draw_full_frame(clicked, mx, my, now_ms);

        /* If click altered settings/mode, immediately refresh scope & UI */
        if (clicked) {
            if (g_sc.acq_state != ACQ_HOLD) {
                acquire_and_analyze();
                render_current_phosphor(g_sc.phosphor_dirty);
                g_sc.phosphor_dirty = 0;
            } else if (g_sc.phosphor_dirty) {
                compute_math_trace();
                find_trigger_edge();
                render_current_phosphor(1);
                g_sc.phosphor_dirty = 0;
            }
            draw_full_frame(0, 0, 0, now_ms);
        }

        /* Export BMP from clean rendered framebuffer if requested */
        if (g_sc.pending_bmp) {
            g_sc.pending_bmp = 0;
            vs_do_bmp_export(now_ms);
            draw_full_frame(0, 0, 0, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(25);
    }

    return 0;
}
