/* VibeMarket - Real-Time Stock & Crypto Candlestick Charting Studio,
 * Technical Indicator Analyzer & Paper-Trading Portfolio Simulator (640x360)
 * Native x86-64 ELF64 graphical application for VibeOS.
 *
 * Pure integer cent-scaled financial math (zero host libc, zero FPU/libm):
 *   - 5 correlated animated tickers: VIBE, ARTC, KERN, NANO, DOOM (48 visible candles)
 *   - 430x210 OHLC Candlestick Chart Viewport with live dashed Last-Price line & pill,
 *     AVG entry cost line, clickable candle crosshair, and toggleable SMA-10 (cyan),
 *     EMA-20 (amber), and Bollinger Bands 20/2s (violet shaded envelope)
 *   - 430x66 synchronized Volume Histogram & Wilder RSI(14) Oscillator Sub-Panel
 *   - Right Paper-Trading Terminal: $10,000.00 starting cash, live Equity, exact-cent
 *     Unrealized & Realized P&L, Avg Cost, one-click BUY 1 / BUY 10 / SELL 1 / SELL ALL,
 *     5-ticker holdings watchlist, Pause/Speed, /home/user/portfolio.txt & BMP export
 *   - CLI modes: --help, --self-test */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Layout Geometry (640x360) --- */
#define LEFT_X      6
#define LEFT_W      430

#define TABS_Y      25
#define TABS_H      17

#define RIBBON_Y    43
#define RIBBON_H    16

#define CHART_X     LEFT_X
#define CHART_Y     60
#define CHART_W     430
#define CHART_H     210

#define PLOT_X      (CHART_X + 1)          /* 7 */
#define PLOT_W      384                    /* 48 candles * 8px exact */
#define AXIS_X      (PLOT_X + PLOT_W)      /* 391 */
#define AXIS_W      (CHART_X + CHART_W - 1 - AXIS_X) /* 44 */

#define SUB_X       LEFT_X
#define SUB_Y       272
#define SUB_W       430
#define SUB_H       66

#define PANEL_X     442
#define PANEL_Y     25
#define PANEL_W     192
#define PANEL_H     313

/* --- Chart & Market Constants --- */
#define NUM_TICKERS       5
#define VIS_CANDLES       48
#define HIST_CAP          96
#define CANDLE_PITCH      8
#define SUBTICKS_PER_BAR  6

#define SMA_PERIOD        10
#define EMA_PERIOD        20
#define BB_PERIOD         20
#define RSI_PERIOD        14

#define EMA_FP_SCALE      256LL
#define RSI_FP_SCALE      256LL

#define STARTING_CASH_CENTS 1000000LL   /* $10,000.00 */
#define MIN_PRICE_CENTS     100         /* $1.00 floor */
#define TRADE_LOG_CAP       16

/* --- Financial Terminal Color Palette --- */
#define COL_CHART_BG      0x090d15u
#define COL_GRID          0x151e30u
#define COL_GRID_V        0x121a2au
#define COL_BULL          0x16c784u
#define COL_BULL_HI       0x34d399u
#define COL_BULL_VOL      0x134e3au
#define COL_BULL_VOL_HI   0x1d8a60u
#define COL_BEAR          0xea3943u
#define COL_BEAR_HI       0xf87171u
#define COL_BEAR_VOL      0x581b25u
#define COL_BEAR_VOL_HI   0x9d2b3bu
#define COL_DOJI          0x94a3b8u
#define COL_SMA           0x38bdf8u   /* Cyan */
#define COL_EMA           0xf59e0bu   /* Amber */
#define COL_BB_LINE       0xa855f7u   /* Violet */
#define COL_BB_MID        0x6d28d9u
#define COL_BB_FILL       0x8b5cf6u
#define COL_RSI_NEUT      0x818cf8u
#define COL_RSI_OB        0xf87171u
#define COL_RSI_OS        0x34d399u
#define COL_AVG_COST      0xfbbf24u
#define COL_CROSSHAIR     0x64748bu

/* --- Data Structures --- */

typedef struct {
    int open;       /* cents */
    int high;       /* cents */
    int low;        /* cents */
    int close;      /* cents */
    int volume;     /* integer share volume */
} Candle;

typedef struct {
    const char *symbol;
    const char *name;
    int start_cents;
    int vol_bps;        /* base per-bar volatility (basis points) */
    int beta_pct;       /* market factor sensitivity (0..200) */
    int drift_bps;      /* subtle mean-reverting drift */
    int base_vol;       /* baseline candle volume */
} TickerSpec;

typedef struct {
    Candle bars[HIST_CAP];
    int count;              /* number of valid bars in bars[0..count-1] */
    int session_open;       /* reference price for session % change */
    int anchor_cents;       /* slow fair-value anchor */
    int vol_cluster;        /* ARCH-like volatility multiplier (100 = 1.0x) */
    int momentum;           /* short-term trend memory (-120..+120) */
    int shares;             /* currently held position shares */
    long long cost_basis;   /* exact total cent cost basis of held shares */
    long long realized_pnl; /* cumulative realized P&L in cents */
} TickerState;

typedef struct {
    int ticker;
    int is_buy;
    int qty;
    int price_cents;
    long long realized_cents;
    int bar_num;
} TradeFill;

typedef struct {
    int sma[HIST_CAP];
    int ema[HIST_CAP];
    int bb_mid[HIST_CAP];
    int bb_up[HIST_CAP];
    int bb_lo[HIST_CAP];
    int rsi_x10[HIST_CAP]; /* 0..1000 => 0.0..100.0 */
} IndicatorCache;

/* --- Static Ticker Specs & Global State --- */

static const TickerSpec g_specs[NUM_TICKERS] = {
    { "VIBE", "VibeOS Corp",      14850, 145, 115,  4, 4200 },
    { "ARTC", "ArtCraft Studios",  8640, 165,  95,  3, 3100 },
    { "KERN", "BareMetal Semi",   23480, 155, 130,  5, 5400 },
    { "NANO", "NanoBanana AI",     6220, 235, 145,  6, 7800 },
    { "DOOM", "IdTech Retro",      1975, 275,  85,  2, 9200 }
};

static TickerState g_tickers[NUM_TICKERS];
static IndicatorCache g_ind;

static long long g_cash_cents = STARTING_CASH_CENTS;
static int g_total_trades = 0;
static TradeFill g_trades[TRADE_LOG_CAP];
static int g_trade_head = 0;
static int g_trade_count = 0;

static unsigned g_rng_state = 0x56494245u;
static int g_mkt_regime = 12;      /* shared macro regime (-80..+80) */
static int g_subtick = 0;          /* 0..SUBTICKS_PER_BAR-1 */
static int g_bar_counter = 0;

static int g_active_ticker = 0;
static int g_inspect_vis = -1;     /* -1 = live latest bar, 0..47 = pinned bar */

static int g_show_sma = 1;
static int g_show_ema = 1;
static int g_show_bb  = 1;

static int g_paused = 0;
static int g_speed_idx = 0;        /* 0=1X, 1=2X, 2=4X */
static const unsigned g_speed_ms[3] = { 260u, 125u, 52u };
static const char *const g_speed_lbl[3] = { "1X", "2X", "4X" };

static char g_toast[72];
static unsigned g_toast_until = 0;
static unsigned g_toast_color = AG_ACCENT;

static char g_report_buf[8192];

/* --- Pure Integer Math & String Utilities --- */

static long long div_round_ll(long long num, long long den) {
    if (den == 0) return 0;
    if (den < 0) { num = -num; den = -den; }
    if (num >= 0) return (num + (den / 2)) / den;
    return -(((-num) + (den / 2)) / den);
}

static unsigned long long isqrt64(unsigned long long n) {
    if (n <= 1ULL) return n;
    int shift = 0;
    unsigned long long t = n;
    while (t > 1ULL) {
        t >>= 2;
        ++shift;
    }
    unsigned long long x = 1ULL << (shift + 1);
    unsigned long long y = (x + n / x) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

static unsigned rng_next(void) {
    unsigned x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x ? x : 0x13579bdfu;
    return g_rng_state;
}

/* Approximate zero-mean Gaussian in [-512..+512], std dev ~148 */
static int rng_gauss(void) {
    int sum = 0;
    for (int i = 0; i < 4; ++i) {
        int u = (int)(rng_next() & 255u) - 128;
        sum += u;
    }
    return sum;
}

static void s_append(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n + 1 < cap) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void s_append_ch(char *dst, int cap, char c) {
    if (!dst || cap <= 0) return;
    int n = ag_slen(dst);
    if (n + 1 < cap) {
        dst[n++] = c;
        dst[n] = 0;
    }
}

static void s_append_ll(char *dst, int cap, long long v) {
    char tmp[28];
    int n = 0;
    int neg = 0;
    unsigned long long u;
    if (v < 0) {
        neg = 1;
        u = (unsigned long long)(-(v + 1LL)) + 1ULL;
    } else {
        u = (unsigned long long)v;
    }
    do {
        tmp[n++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
    } while (u && n < 24);
    if (neg) s_append_ch(dst, cap, '-');
    while (n > 0) s_append_ch(dst, cap, tmp[--n]);
}

static void s_append_commas_u64(char *dst, int cap, unsigned long long v) {
    char rev[32];
    int n = 0;
    int digits = 0;
    do {
        if (digits > 0 && (digits % 3) == 0) rev[n++] = ',';
        rev[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
        ++digits;
    } while (v && n < 30);
    while (n > 0) s_append_ch(dst, cap, rev[--n]);
}

/* Format cent value as "$10,248.50", "+$248.50", "-$0.05", etc. */
static void fmt_money(char *dst, int cap, long long cents, int show_plus, int commas) {
    if (!dst || cap <= 0) return;
    dst[0] = 0;
    unsigned long long u;
    if (cents < 0) {
        s_append_ch(dst, cap, '-');
        u = (unsigned long long)(-(cents + 1LL)) + 1ULL;
    } else {
        if (show_plus && cents > 0) s_append_ch(dst, cap, '+');
        u = (unsigned long long)cents;
    }
    s_append_ch(dst, cap, '$');
    unsigned long long dollars = u / 100ULL;
    unsigned c = (unsigned)(u % 100ULL);
    if (commas) s_append_commas_u64(dst, cap, dollars);
    else s_append_ll(dst, cap, (long long)dollars);
    s_append_ch(dst, cap, '.');
    s_append_ch(dst, cap, (char)('0' + (c / 10u)));
    s_append_ch(dst, cap, (char)('0' + (c % 10u)));
}

/* Compact axis price format (fits <= 7 chars inside 44px Y-axis strip) */
static void fmt_axis_price(char *dst, int cap, int cents) {
    if (!dst || cap <= 0) return;
    dst[0] = 0;
    if (cents < 0) cents = 0;
    int dollars = cents / 100;
    int rem = cents % 100;
    if (dollars >= 1000) {
        s_append_ll(dst, cap, dollars);
        s_append_ch(dst, cap, '.');
        s_append_ch(dst, cap, (char)('0' + (rem / 10)));
    } else {
        s_append_ch(dst, cap, '$');
        s_append_ll(dst, cap, dollars);
        s_append_ch(dst, cap, '.');
        s_append_ch(dst, cap, (char)('0' + (rem / 10)));
        s_append_ch(dst, cap, (char)('0' + (rem % 10)));
    }
}

/* Format basis points (100 bps = 1.00%) as "+2.48%" or "-0.75%" */
static void fmt_pct_bps(char *dst, int cap, long long bps, int show_plus, int two_dec) {
    if (!dst || cap <= 0) return;
    dst[0] = 0;
    unsigned long long u;
    if (bps < 0) {
        s_append_ch(dst, cap, '-');
        u = (unsigned long long)(-(bps + 1LL)) + 1ULL;
    } else {
        if (show_plus && bps > 0) s_append_ch(dst, cap, '+');
        u = (unsigned long long)bps;
    }
    if (two_dec) {
        s_append_ll(dst, cap, (long long)(u / 100ULL));
        s_append_ch(dst, cap, '.');
        unsigned frac = (unsigned)(u % 100ULL);
        s_append_ch(dst, cap, (char)('0' + (frac / 10u)));
        s_append_ch(dst, cap, (char)('0' + (frac % 10u)));
    } else {
        unsigned long long tenths = (u + 5ULL) / 10ULL;
        s_append_ll(dst, cap, (long long)(tenths / 10ULL));
        s_append_ch(dst, cap, '.');
        s_append_ch(dst, cap, (char)('0' + (unsigned)(tenths % 10ULL)));
    }
    s_append_ch(dst, cap, '%');
}

/* Format tenths value like RSI 584 -> "58.4" */
static void fmt_tenths(char *dst, int cap, int x10) {
    if (!dst || cap <= 0) return;
    dst[0] = 0;
    if (x10 < 0) {
        s_append(dst, cap, "--.-");
        return;
    }
    s_append_ll(dst, cap, x10 / 10);
    s_append_ch(dst, cap, '.');
    s_append_ch(dst, cap, (char)('0' + (x10 % 10)));
}

static void fmt_vol(char *dst, int cap, int vol) {
    if (!dst || cap <= 0) return;
    dst[0] = 0;
    if (vol < 0) vol = 0;
    if (vol >= 100000) {
        s_append_ll(dst, cap, (vol + 500) / 1000);
        s_append_ch(dst, cap, 'K');
    } else if (vol >= 1000) {
        int tenths = (vol + 50) / 100;
        s_append_ll(dst, cap, tenths / 10);
        s_append_ch(dst, cap, '.');
        s_append_ch(dst, cap, (char)('0' + (tenths % 10)));
        s_append_ch(dst, cap, 'K');
    } else {
        s_append_ll(dst, cap, vol);
    }
}

static void set_toast(const char *msg, unsigned col, unsigned duration_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_color = col;
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    g_toast_until = (unsigned)now + duration_ms;
}

/* --- Clipped Drawing Primitives --- */

static void clip_px(int x, int y, unsigned rgb, int x0, int y0, int x1, int y1) {
    if (x >= x0 && x <= x1 && y >= y0 && y <= y1) {
        ag_px(x, y, rgb);
    }
}

static void clip_px_a(int x, int y, unsigned rgb, int a, int x0, int y0, int x1, int y1) {
    if (x >= x0 && x <= x1 && y >= y0 && y <= y1) {
        ag_px_a(x, y, rgb, a);
    }
}

static void clip_line(int ax, int ay, int bx, int by, unsigned rgb,
                      int x0, int y0, int x1, int y1) {
    int dx = ag_abs(bx - ax), sx = ax < bx ? 1 : -1;
    int dy = -ag_abs(by - ay), sy = ay < by ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        clip_px(ax, ay, rgb, x0, y0, x1, y1);
        if (ax == bx && ay == by) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; ax += sx; }
        if (e2 <= dx) { err += dx; ay += sy; }
    }
}

static void clip_hline_dashed(int lx, int rx, int y, unsigned rgb, int dash, int gap,
                              int x0, int y0, int x1, int y1) {
    if (y < y0 || y > y1 || dash <= 0) return;
    int period = dash + gap;
    if (period <= 0) period = 1;
    int s = ag_max(lx, x0);
    int e = ag_min(rx, x1);
    for (int x = s; x <= e; ++x) {
        if (((x - lx) % period) < dash) {
            ag_px(x, y, rgb);
        }
    }
}

static void clip_vline_dashed(int x, int ty, int by, unsigned rgb, int dash, int gap,
                              int x0, int y0, int x1, int y1) {
    if (x < x0 || x > x1 || dash <= 0) return;
    int period = dash + gap;
    if (period <= 0) period = 1;
    int s = ag_max(ty, y0);
    int e = ag_min(by, y1);
    for (int y = s; y <= e; ++y) {
        if (((y - ty) % period) < dash) {
            ag_px(x, y, rgb);
        }
    }
}

/* --- Pure Integer Technical Indicators (SMA, EMA, Bollinger Bands, Wilder RSI) --- */

static int calc_sma_at(const Candle *bars, int idx, int period) {
    if (!bars || period <= 0 || idx < period - 1) return -1;
    long long sum = 0;
    for (int k = idx - period + 1; k <= idx; ++k) {
        sum += (long long)bars[k].close;
    }
    return (int)div_round_ll(sum, (long long)period);
}

static void calc_sma_series(const Candle *bars, int count, int period, int *out) {
    for (int i = 0; i < count; ++i) {
        out[i] = calc_sma_at(bars, i, period);
    }
}

static void calc_ema_series(const Candle *bars, int count, int period, int *out) {
    for (int i = 0; i < count; ++i) out[i] = -1;
    if (!bars || period <= 0 || count < period) return;

    long long sum = 0;
    for (int k = 0; k < period; ++k) sum += (long long)bars[k].close;
    long long ema_fp = div_round_ll(sum * EMA_FP_SCALE, (long long)period);
    out[period - 1] = (int)div_round_ll(ema_fp, EMA_FP_SCALE);

    long long denom = (long long)(period + 1);
    for (int i = period; i < count; ++i) {
        long long c_fp = (long long)bars[i].close * EMA_FP_SCALE;
        long long delta = div_round_ll((c_fp - ema_fp) * 2LL, denom);
        ema_fp += delta;
        out[i] = (int)div_round_ll(ema_fp, EMA_FP_SCALE);
    }
}

static void calc_bollinger_at(const Candle *bars, int idx, int period,
                              int *mid_out, int *up_out, int *lo_out) {
    if (!bars || period <= 0 || idx < period - 1) {
        if (mid_out) *mid_out = -1;
        if (up_out)  *up_out  = -1;
        if (lo_out)  *lo_out  = -1;
        return;
    }
    long long sum = 0;
    for (int k = idx - period + 1; k <= idx; ++k) {
        sum += (long long)bars[k].close;
    }
    long long mean_x16 = div_round_ll(sum * 16LL, (long long)period);
    int mid = (int)div_round_ll(sum, (long long)period);

    /* Population variance scaled by 256 (16^2) for exact sub-cent stddev */
    unsigned long long var_sum_x256 = 0;
    for (int k = idx - period + 1; k <= idx; ++k) {
        long long d = (long long)bars[k].close * 16LL - mean_x16;
        var_sum_x256 += (unsigned long long)(d * d);
    }
    unsigned long long var_x256 = var_sum_x256 / (unsigned long long)period;
    unsigned long long sd_x16 = isqrt64(var_x256);
    int two_sd = (int)((sd_x16 * 2ULL + 8ULL) / 16ULL);

    if (mid_out) *mid_out = mid;
    if (up_out)  *up_out  = mid + two_sd;
    if (lo_out)  *lo_out  = ag_max(MIN_PRICE_CENTS, mid - two_sd);
}

static void calc_bollinger_series(const Candle *bars, int count, int period,
                                  int *mid_out, int *up_out, int *lo_out) {
    for (int i = 0; i < count; ++i) {
        calc_bollinger_at(bars, i, period, &mid_out[i], &up_out[i], &lo_out[i]);
    }
}

/* Wilder's Smoothed RSI(period), scaled 0..1000 (0.0..100.0) */
static void calc_rsi_series(const Candle *bars, int count, int period, int *out_x10) {
    for (int i = 0; i < count; ++i) out_x10[i] = -1;
    if (!bars || period <= 0 || count <= period) return;

    long long sum_gain = 0;
    long long sum_loss = 0;
    for (int k = 1; k <= period; ++k) {
        long long diff = (long long)bars[k].close - (long long)bars[k - 1].close;
        if (diff > 0) sum_gain += diff;
        else if (diff < 0) sum_loss += -diff;
    }

    long long avg_gain = div_round_ll(sum_gain * RSI_FP_SCALE, (long long)period);
    long long avg_loss = div_round_ll(sum_loss * RSI_FP_SCALE, (long long)period);

    for (int i = period; i < count; ++i) {
        if (i > period) {
            long long diff = (long long)bars[i].close - (long long)bars[i - 1].close;
            long long g = (diff > 0) ? (diff * RSI_FP_SCALE) : 0LL;
            long long l = (diff < 0) ? ((-diff) * RSI_FP_SCALE) : 0LL;
            avg_gain = div_round_ll(avg_gain * (long long)(period - 1) + g, (long long)period);
            avg_loss = div_round_ll(avg_loss * (long long)(period - 1) + l, (long long)period);
        }
        long long denom = avg_gain + avg_loss;
        if (denom <= 0) {
            out_x10[i] = 500;
        } else if (avg_loss == 0) {
            out_x10[i] = 1000;
        } else if (avg_gain == 0) {
            out_x10[i] = 0;
        } else {
            int val = (int)div_round_ll(avg_gain * 1000LL, denom);
            out_x10[i] = ag_clamp(val, 0, 1000);
        }
    }
}

static void compute_indicators_for(const TickerState *t, IndicatorCache *out) {
    calc_sma_series(t->bars, t->count, SMA_PERIOD, out->sma);
    calc_ema_series(t->bars, t->count, EMA_PERIOD, out->ema);
    calc_bollinger_series(t->bars, t->count, BB_PERIOD, out->bb_mid, out->bb_up, out->bb_lo);
    calc_rsi_series(t->bars, t->count, RSI_PERIOD, out->rsi_x10);
}

/* --- Correlated Multi-Ticker Stochastic Market Engine --- */

static int ticker_last_price(int tidx) {
    const TickerState *t = &g_tickers[tidx];
    if (t->count <= 0) return g_specs[tidx].start_cents;
    return t->bars[t->count - 1].close;
}

static long long ticker_change_bps(int tidx) {
    const TickerState *t = &g_tickers[tidx];
    if (t->session_open <= 0) return 0;
    long long last = (long long)ticker_last_price(tidx);
    long long open = (long long)t->session_open;
    return div_round_ll((last - open) * 10000LL, open);
}

static void push_new_bar(TickerState *t, int open_price) {
    if (open_price < MIN_PRICE_CENTS) open_price = MIN_PRICE_CENTS;
    if (t->count >= HIST_CAP) {
        for (int i = 1; i < HIST_CAP; ++i) {
            t->bars[i - 1] = t->bars[i];
        }
        t->count = HIST_CAP - 1;
    }
    Candle *c = &t->bars[t->count++];
    c->open = open_price;
    c->high = open_price;
    c->low = open_price;
    c->close = open_price;
    c->volume = 1;
}

static void step_market_subtick(void) {
    /* Update shared macro regime with slow mean reversion & occasional turns */
    int reg_shock = rng_gauss() / 16;
    g_mkt_regime = (g_mkt_regime * 93) / 100 + reg_shock;
    if ((rng_next() & 63u) == 0u) {
        g_mkt_regime += (rng_gauss() / 4);
    }
    g_mkt_regime = ag_clamp(g_mkt_regime, -75, 75);

    int mkt_z = rng_gauss();
    int open_new_candle = (g_subtick == 0);

    for (int i = 0; i < NUM_TICKERS; ++i) {
        TickerState *t = &g_tickers[i];
        const TickerSpec *sp = &g_specs[i];

        if (t->count <= 0) {
            push_new_bar(t, sp->start_cents);
        } else if (open_new_candle) {
            int prev_close = t->bars[t->count - 1].close;
            /* Tiny realistic opening gap/spread (-0.08% .. +0.08%) */
            int gap = (int)div_round_ll((long long)prev_close * (long long)(rng_gauss() / 32), 20000LL);
            int op = ag_max(MIN_PRICE_CENTS, prev_close + gap);
            push_new_bar(t, op);
        }

        Candle *bar = &t->bars[t->count - 1];
        int cur = bar->close;

        /* Correlated shock: market beta + idiosyncratic factor */
        int idio_z = rng_gauss();
        int beta = sp->beta_pct;
        int idio_w = ag_max(40, 200 - beta);
        int z = (beta * mkt_z + idio_w * idio_z) / 200;

        /* Subtle slow anchor drift & gentle elastic mean-reversion */
        if (open_new_candle) {
            int drift = (int)div_round_ll((long long)t->anchor_cents * (long long)sp->drift_bps, 200000LL);
            t->anchor_cents = ag_clamp(t->anchor_cents + drift,
                                       sp->start_cents / 2, sp->start_cents * 3);
        }
        int pull_bps = (int)div_round_ll((long long)(t->anchor_cents - cur) * 280LL,
                                         (long long)ag_max(t->anchor_cents, 100));
        pull_bps = ag_clamp(pull_bps, -35, 35);

        /* Momentum memory + shared macro regime */
        t->momentum = (t->momentum * 78) / 100 + (z / 18);
        t->momentum = ag_clamp(t->momentum, -90, 90);

        /* Effective sub-tick volatility (ARCH volatility clustering) */
        int vol_eff = (sp->vol_bps * t->vol_cluster) / 100;
        long long move_num = (long long)cur * (long long)vol_eff * (long long)z;
        /* Divide by 148 (gaussian sigma) * 10000 (bps) * sqrt(6) (~2.45) => ~3626000 */
        int stoch_dp = (int)div_round_ll(move_num, 3600000LL);
        int trend_bps = (g_mkt_regime / 6) + (t->momentum / 8) + (pull_bps / 3) + (sp->drift_bps / 2);
        int trend_dp = (int)div_round_ll((long long)cur * (long long)trend_bps, 10000LL * SUBTICKS_PER_BAR);

        int dp = stoch_dp + trend_dp;
        /* Guarantee visible motion on quiet ticks */
        if (dp == 0 && (z > 65 || z < -65)) dp = (z > 0) ? 1 : -1;

        int next_c = ag_max(MIN_PRICE_CENTS, cur + dp);

        /* Micro intra-tick wick excursion so candles have crisp realistic wicks */
        int wick_span = ag_abs(dp) + (int)div_round_ll((long long)cur * (long long)vol_eff, 650000LL);
        if (wick_span > 0) {
            int probe_hi = next_c + (int)(((unsigned)wick_span * (rng_next() & 7u)) / 14u);
            int probe_lo = ag_max(MIN_PRICE_CENTS,
                                  next_c - (int)(((unsigned)wick_span * (rng_next() & 7u)) / 14u));
            if (probe_hi > bar->high) bar->high = probe_hi;
            if (probe_lo < bar->low)  bar->low  = probe_lo;
        }

        bar->close = next_c;
        if (next_c > bar->high) bar->high = next_c;
        if (next_c < bar->low)  bar->low  = next_c;

        /* Update ARCH volatility cluster */
        int abs_z = ag_abs(z);
        t->vol_cluster = (t->vol_cluster * 88) / 100 + 12 + (abs_z / 14);
        t->vol_cluster = ag_clamp(t->vol_cluster, 65, 220);

        /* Realistic volume proportional to baseline liquidity + price impulse */
        int rel_move_bps = (int)div_round_ll((long long)ag_abs(dp) * 10000LL, (long long)ag_max(cur, 100));
        int tick_vol = (sp->base_vol / SUBTICKS_PER_BAR) * (70 + (int)(rng_next() & 63u)) / 100;
        tick_vol += (sp->base_vol * rel_move_bps) / 180;
        if (tick_vol < 10) tick_vol = 10;
        bar->volume += tick_vol;
    }

    ++g_subtick;
    if (g_subtick >= SUBTICKS_PER_BAR) {
        g_subtick = 0;
        ++g_bar_counter;
    }
}

static void step_full_candle(void) {
    int rem = SUBTICKS_PER_BAR - g_subtick;
    if (rem <= 0) rem = SUBTICKS_PER_BAR;
    for (int s = 0; s < rem; ++s) {
        step_market_subtick();
    }
}

/* --- Paper-Trading Portfolio Accounting (Exact-Cent Conservation) --- */

static void portfolio_reset_account(void) {
    g_cash_cents = STARTING_CASH_CENTS;
    g_total_trades = 0;
    g_trade_head = 0;
    g_trade_count = 0;
    for (int i = 0; i < NUM_TICKERS; ++i) {
        g_tickers[i].shares = 0;
        g_tickers[i].cost_basis = 0;
        g_tickers[i].realized_pnl = 0;
    }
}

static void market_init_all(unsigned seed) {
    g_rng_state = seed ? seed : 0x56494245u;
    g_mkt_regime = 14;
    g_subtick = 0;
    g_bar_counter = 0;
    g_inspect_vis = -1;

    portfolio_reset_account();

    for (int i = 0; i < NUM_TICKERS; ++i) {
        TickerState *t = &g_tickers[i];
        t->count = 0;
        t->session_open = g_specs[i].start_cents;
        t->anchor_cents = g_specs[i].start_cents;
        t->vol_cluster = 100;
        t->momentum = 0;
        push_new_bar(t, g_specs[i].start_cents);
    }

    /* Warm up HIST_CAP - 1 completed bars so all 48 visible candles have full
     * SMA-10, EMA-20, Bollinger(20), and Wilder RSI(14) lookback history. */
    for (int b = 0; b < HIST_CAP - 1; ++b) {
        step_full_candle();
    }
    /* Anchor session open to the first visible candle's open so % change matches chart */
    for (int i = 0; i < NUM_TICKERS; ++i) {
        int vis_start = ag_max(0, g_tickers[i].count - VIS_CANDLES);
        g_tickers[i].session_open = g_tickers[i].bars[vis_start].open;
    }
}

static int ticker_avg_cost(int tidx) {
    const TickerState *t = &g_tickers[tidx];
    if (t->shares <= 0) return 0;
    return (int)div_round_ll(t->cost_basis, (long long)t->shares);
}

static long long ticker_market_value(int tidx) {
    return (long long)g_tickers[tidx].shares * (long long)ticker_last_price(tidx);
}

static long long ticker_unrealized_pnl(int tidx) {
    return ticker_market_value(tidx) - g_tickers[tidx].cost_basis;
}

static long long portfolio_market_value(void) {
    long long mv = 0;
    for (int i = 0; i < NUM_TICKERS; ++i) mv += ticker_market_value(i);
    return mv;
}

static long long portfolio_unrealized_pnl(void) {
    long long upnl = 0;
    for (int i = 0; i < NUM_TICKERS; ++i) upnl += ticker_unrealized_pnl(i);
    return upnl;
}

static long long portfolio_realized_pnl(void) {
    long long rpnl = 0;
    for (int i = 0; i < NUM_TICKERS; ++i) rpnl += g_tickers[i].realized_pnl;
    return rpnl;
}

static long long portfolio_equity(void) {
    return g_cash_cents + portfolio_market_value();
}

static long long portfolio_total_pnl(void) {
    return portfolio_equity() - STARTING_CASH_CENTS;
}

static long long portfolio_return_bps(void) {
    return div_round_ll(portfolio_total_pnl() * 10000LL, STARTING_CASH_CENTS);
}

static void record_fill(int tidx, int is_buy, int qty, int price, long long realized) {
    TradeFill *f = &g_trades[g_trade_head];
    f->ticker = tidx;
    f->is_buy = is_buy;
    f->qty = qty;
    f->price_cents = price;
    f->realized_cents = realized;
    f->bar_num = g_bar_counter;
    g_trade_head = (g_trade_head + 1) % TRADE_LOG_CAP;
    if (g_trade_count < TRADE_LOG_CAP) ++g_trade_count;
}

/* Execute paper BUY of qty shares on ticker tidx. Returns 1 on fill, 0 on reject. */
static int trade_buy(int tidx, int qty, int notify) {
    if (tidx < 0 || tidx >= NUM_TICKERS || qty <= 0) return 0;
    int price = ticker_last_price(tidx);
    long long cost = (long long)qty * (long long)price;
    if (cost <= 0 || g_cash_cents < cost) {
        if (notify) set_toast("INSUFFICIENT CASH", AG_DANGER, 2200u);
        return 0;
    }

    TickerState *t = &g_tickers[tidx];
    g_cash_cents -= cost;
    t->shares += qty;
    t->cost_basis += cost;
    ++g_total_trades;
    record_fill(tidx, 1, qty, price, 0LL);

    if (notify) {
        char msg[72], pbuf[24];
        msg[0] = 0;
        fmt_money(pbuf, (int)sizeof(pbuf), (long long)price, 0, 0);
        s_append(msg, (int)sizeof(msg), "BUY ");
        s_append_ll(msg, (int)sizeof(msg), qty);
        s_append(msg, (int)sizeof(msg), " ");
        s_append(msg, (int)sizeof(msg), g_specs[tidx].symbol);
        s_append(msg, (int)sizeof(msg), " @ ");
        s_append(msg, (int)sizeof(msg), pbuf);
        set_toast(msg, AG_OK, 2400u);
    }
    return 1;
}

/* Execute paper SELL of qty shares (qty < 0 means SELL ALL). Returns filled qty. */
static int trade_sell(int tidx, int qty, int notify) {
    if (tidx < 0 || tidx >= NUM_TICKERS) return 0;
    TickerState *t = &g_tickers[tidx];
    if (t->shares <= 0) {
        if (notify) set_toast("NO POSITION TO SELL", AG_WARN, 2000u);
        return 0;
    }

    int sell_qty = (qty < 0 || qty >= t->shares) ? t->shares : qty;
    if (sell_qty <= 0) return 0;

    int price = ticker_last_price(tidx);
    long long proceeds = (long long)sell_qty * (long long)price;
    long long sold_cost;
    if (sell_qty == t->shares) {
        sold_cost = t->cost_basis;
    } else {
        sold_cost = div_round_ll(t->cost_basis * (long long)sell_qty, (long long)t->shares);
    }
    long long realized = proceeds - sold_cost;

    g_cash_cents += proceeds;
    t->shares -= sell_qty;
    t->cost_basis -= sold_cost;
    if (t->shares == 0) t->cost_basis = 0;
    t->realized_pnl += realized;
    ++g_total_trades;
    record_fill(tidx, 0, sell_qty, price, realized);

    if (notify) {
        char msg[72], rbuf[24];
        msg[0] = 0;
        fmt_money(rbuf, (int)sizeof(rbuf), realized, 1, 0);
        s_append(msg, (int)sizeof(msg), "SELL ");
        s_append_ll(msg, (int)sizeof(msg), sell_qty);
        s_append(msg, (int)sizeof(msg), " ");
        s_append(msg, (int)sizeof(msg), g_specs[tidx].symbol);
        s_append(msg, (int)sizeof(msg), " ");
        s_append(msg, (int)sizeof(msg), rbuf);
        set_toast(msg, realized >= 0 ? AG_OK : AG_DANGER, 2600u);
    }
    return sell_qty;
}

/* --- File Export: Portfolio Text Statement & Chart 24-bit BMP --- */

static void build_portfolio_report(char *buf, int cap) {
    buf[0] = 0;
    char m1[28], m2[28], m3[28], m4[28];

    s_append(buf, cap, "========================================================================\n");
    s_append(buf, cap, "               VIBEMARKET PAPER-TRADING PORTFOLIO REPORT                \n");
    s_append(buf, cap, "========================================================================\n");
    s_append(buf, cap, "Market Bar: #");
    s_append_ll(buf, cap, g_bar_counter);
    s_append(buf, cap, "   Active Ticker: ");
    s_append(buf, cap, g_specs[g_active_ticker].symbol);
    s_append(buf, cap, "   Total Executed Trades: ");
    s_append_ll(buf, cap, g_total_trades);
    s_append(buf, cap, "\n\nACCOUNT SUMMARY\n");
    s_append(buf, cap, "------------------------------------------------------------------------\n");

    fmt_money(m1, (int)sizeof(m1), STARTING_CASH_CENTS, 0, 1);
    fmt_money(m2, (int)sizeof(m2), g_cash_cents, 0, 1);
    fmt_money(m3, (int)sizeof(m3), portfolio_market_value(), 0, 1);
    fmt_money(m4, (int)sizeof(m4), portfolio_equity(), 0, 1);
    s_append(buf, cap, "Starting Cash : "); s_append(buf, cap, m1); s_append(buf, cap, "\n");
    s_append(buf, cap, "Cash Balance  : "); s_append(buf, cap, m2); s_append(buf, cap, "\n");
    s_append(buf, cap, "Holdings Val  : "); s_append(buf, cap, m3); s_append(buf, cap, "\n");
    s_append(buf, cap, "Total Equity  : "); s_append(buf, cap, m4); s_append(buf, cap, "\n");

    fmt_money(m1, (int)sizeof(m1), portfolio_unrealized_pnl(), 1, 1);
    fmt_money(m2, (int)sizeof(m2), portfolio_realized_pnl(), 1, 1);
    fmt_money(m3, (int)sizeof(m3), portfolio_total_pnl(), 1, 1);
    fmt_pct_bps(m4, (int)sizeof(m4), portfolio_return_bps(), 1, 1);
    s_append(buf, cap, "Unrealized P&L: "); s_append(buf, cap, m1); s_append(buf, cap, "\n");
    s_append(buf, cap, "Realized P&L  : "); s_append(buf, cap, m2); s_append(buf, cap, "\n");
    s_append(buf, cap, "Total Return  : "); s_append(buf, cap, m3);
    s_append(buf, cap, " ("); s_append(buf, cap, m4); s_append(buf, cap, ")\n\n");

    s_append(buf, cap, "TICKERS, POSITIONS & TECHNICAL SNAPSHOT\n");
    s_append(buf, cap, "------------------------------------------------------------------------\n");
    s_append(buf, cap, "SYM   LAST      CHG      SHARES  AVG COST   UNREAL P&L   SMA10     RSI14\n");

    for (int i = 0; i < NUM_TICKERS; ++i) {
        IndicatorCache tmp;
        compute_indicators_for(&g_tickers[i], &tmp);
        int last_idx = g_tickers[i].count - 1;
        int sma10 = (last_idx >= 0) ? tmp.sma[last_idx] : -1;
        int rsi = (last_idx >= 0) ? tmp.rsi_x10[last_idx] : -1;

        s_append(buf, cap, g_specs[i].symbol);
        s_append(buf, cap, "  ");

        fmt_money(m1, (int)sizeof(m1), (long long)ticker_last_price(i), 0, 0);
        s_append(buf, cap, m1);
        for (int p = ag_slen(m1); p < 10; ++p) s_append_ch(buf, cap, ' ');

        fmt_pct_bps(m2, (int)sizeof(m2), ticker_change_bps(i), 1, 1);
        s_append(buf, cap, m2);
        for (int p = ag_slen(m2); p < 9; ++p) s_append_ch(buf, cap, ' ');

        char shb[16]; shb[0] = 0;
        s_append_ll(shb, (int)sizeof(shb), g_tickers[i].shares);
        s_append(buf, cap, shb);
        for (int p = ag_slen(shb); p < 8; ++p) s_append_ch(buf, cap, ' ');

        if (g_tickers[i].shares > 0) {
            fmt_money(m3, (int)sizeof(m3), (long long)ticker_avg_cost(i), 0, 0);
        } else {
            ag_scpy(m3, "--", (int)sizeof(m3));
        }
        s_append(buf, cap, m3);
        for (int p = ag_slen(m3); p < 11; ++p) s_append_ch(buf, cap, ' ');

        fmt_money(m4, (int)sizeof(m4), ticker_unrealized_pnl(i), 1, 0);
        s_append(buf, cap, m4);
        for (int p = ag_slen(m4); p < 13; ++p) s_append_ch(buf, cap, ' ');

        if (sma10 > 0) fmt_money(m1, (int)sizeof(m1), (long long)sma10, 0, 0);
        else ag_scpy(m1, "--", (int)sizeof(m1));
        s_append(buf, cap, m1);
        for (int p = ag_slen(m1); p < 10; ++p) s_append_ch(buf, cap, ' ');

        fmt_tenths(m2, (int)sizeof(m2), rsi);
        s_append(buf, cap, m2);
        s_append(buf, cap, "\n");
    }

    s_append(buf, cap, "\nRECENT ORDER FILLS\n");
    s_append(buf, cap, "------------------------------------------------------------------------\n");
    if (g_trade_count == 0) {
        s_append(buf, cap, "(No trades executed yet)\n");
    } else {
        int start = (g_trade_head - g_trade_count + TRADE_LOG_CAP) % TRADE_LOG_CAP;
        for (int k = 0; k < g_trade_count; ++k) {
            const TradeFill *f = &g_trades[(start + k) % TRADE_LOG_CAP];
            s_append(buf, cap, "Bar #");
            s_append_ll(buf, cap, f->bar_num);
            s_append(buf, cap, f->is_buy ? "  BUY  " : "  SELL ");
            s_append_ll(buf, cap, f->qty);
            s_append(buf, cap, " ");
            s_append(buf, cap, g_specs[f->ticker].symbol);
            s_append(buf, cap, " @ ");
            fmt_money(m1, (int)sizeof(m1), (long long)f->price_cents, 0, 0);
            s_append(buf, cap, m1);
            if (!f->is_buy) {
                fmt_money(m2, (int)sizeof(m2), f->realized_cents, 1, 0);
                s_append(buf, cap, "  Realized: ");
                s_append(buf, cap, m2);
            }
            s_append(buf, cap, "\n");
        }
    }
}

static long save_portfolio_txt(char *saved_path, int saved_cap) {
    build_portfolio_report(g_report_buf, (int)sizeof(g_report_buf));
    unsigned len = (unsigned)ag_slen(g_report_buf);
    const char *base = "/home/user/portfolio.txt";
    long rc = vibe_save_file(base, g_report_buf, len);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            s_append(alt, (int)sizeof(alt), "/home/user/portfolio-");
            s_append_ll(alt, (int)sizeof(alt), n);
            s_append(alt, (int)sizeof(alt), ".txt");
            rc = vibe_save_file(alt, g_report_buf, len);
            if (rc >= 0) {
                if (saved_path) ag_scpy(saved_path, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static long export_chart_bmp(const char *explicit_path, char *saved_path, int saved_cap) {
    int rx = LEFT_X;
    int ry = TABS_Y;
    int rw = LEFT_W;
    int rh = (SUB_Y + SUB_H) - TABS_Y; /* 430x313 -> scaled cleanly to 160x116 */

    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, rx, ry, rw, rh);
        if (rc >= 0 && saved_path) ag_scpy(saved_path, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibemarket.bmp";
    long rc = ag_save_bmp_region(base, rx, ry, rw, rh);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            s_append(alt, (int)sizeof(alt), "/home/user/vibemarket-");
            s_append_ll(alt, (int)sizeof(alt), n);
            s_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, rx, ry, rw, rh);
            if (rc >= 0) {
                if (saved_path) ag_scpy(saved_path, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void trigger_save_portfolio(void) {
    char saved[48], msg[72];
    saved[0] = 0; msg[0] = 0;
    long rc = save_portfolio_txt(saved, (int)sizeof(saved));
    if (rc >= 0) {
        s_append(msg, (int)sizeof(msg), "SAVED ");
        s_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, AG_OK, 3000u);
    } else {
        s_append(msg, (int)sizeof(msg), "SAVE TXT ERR (");
        s_append_ll(msg, (int)sizeof(msg), rc);
        s_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, AG_DANGER, 3000u);
    }
}

static void trigger_export_bmp(void) {
    char saved[48], msg[72];
    saved[0] = 0; msg[0] = 0;
    long rc = export_chart_bmp((const char *)0, saved, (int)sizeof(saved));
    if (rc >= 0) {
        s_append(msg, (int)sizeof(msg), "SAVED ");
        s_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, AG_OK, 3000u);
    } else {
        s_append(msg, (int)sizeof(msg), "BMP ERR (");
        s_append_ll(msg, (int)sizeof(msg), rc);
        s_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, AG_DANGER, 3000u);
    }
}

/* --- Candlestick Viewport Renderer (430x210) --- */

static int price_to_y(int price, int p_min, int p_max, int py0, int py1) {
    if (p_max <= p_min) return (py0 + py1) / 2;
    long long span = (long long)(p_max - p_min);
    long long h = (long long)(py1 - py0);
    int y = py1 - (int)div_round_ll((long long)(price - p_min) * h, span);
    return ag_clamp(y, py0, py1);
}

static void render_candlestick_chart(const TickerState *t, const IndicatorCache *ind,
                                     int vis_start, int vis_n) {
    /* Chart frame & deep obsidian well */
    ag_panel(CHART_X, CHART_Y, CHART_W, CHART_H, COL_CHART_BG, AG_BORDER2);
    /* Right Y-axis strip divider */
    ag_rect(AXIS_X, CHART_Y + 1, AXIS_W, CHART_H - 2, 0x0d121du);
    ag_rect(AXIS_X, CHART_Y + 1, 1, CHART_H - 2, AG_BORDER);

    int px0 = PLOT_X;
    int px1 = AXIS_X - 1;
    int py0 = CHART_Y + 15;             /* top pad for live indicator legend */
    int py1 = CHART_Y + CHART_H - 7;    /* bottom pad */

    if (vis_n <= 0) return;

    /* Auto-scale Y bounds across visible candles & active overlays */
    int p_min = t->bars[vis_start].low;
    int p_max = t->bars[vis_start].high;
    for (int i = 0; i < vis_n; ++i) {
        int idx = vis_start + i;
        const Candle *c = &t->bars[idx];
        if (c->low < p_min) p_min = c->low;
        if (c->high > p_max) p_max = c->high;
        if (g_show_bb && ind->bb_up[idx] > 0) {
            if (ind->bb_lo[idx] < p_min) p_min = ind->bb_lo[idx];
            if (ind->bb_up[idx] > p_max) p_max = ind->bb_up[idx];
        }
        if (g_show_sma && ind->sma[idx] > 0) {
            if (ind->sma[idx] < p_min) p_min = ind->sma[idx];
            if (ind->sma[idx] > p_max) p_max = ind->sma[idx];
        }
        if (g_show_ema && ind->ema[idx] > 0) {
            if (ind->ema[idx] < p_min) p_min = ind->ema[idx];
            if (ind->ema[idx] > p_max) p_max = ind->ema[idx];
        }
    }

    int span = p_max - p_min;
    if (span < 40) {
        int mid = (p_min + p_max) / 2;
        p_min = ag_max(MIN_PRICE_CENTS, mid - 20);
        p_max = p_min + 40;
        span = p_max - p_min;
    }
    int pad = ag_max(8, span / 14);
    p_min = ag_max(MIN_PRICE_CENTS - 10, p_min - pad);
    p_max = p_max + pad;

    /* Vertical time gridlines every 8 candles */
    for (int i = 7; i < vis_n; i += 8) {
        int gx = PLOT_X + i * CANDLE_PITCH + 4;
        ag_rect(gx, CHART_Y + 1, 1, CHART_H - 2, COL_GRID_V);
    }

    /* Precompute live last-price Y and pill bounds to avoid Y-axis label collision */
    const Candle *last_c = &t->bars[t->count - 1];
    int last_bull = (last_c->close >= last_c->open);
    unsigned pill_col = last_bull ? COL_BULL : COL_BEAR;
    int y_last = price_to_y(last_c->close, p_min, p_max, py0, py1);
    int pill_y = ag_clamp(y_last - 5, CHART_Y + 2, CHART_Y + CHART_H - 13);

    /* 5 horizontal price gridlines + right Y-axis labels */
    for (int g = 0; g < 5; ++g) {
        int gy = py0 + ((py1 - py0) * g) / 4;
        ag_rect(px0, gy, px1 - px0 + 1, 1, COL_GRID);
        if (gy + 4 < pill_y || gy - 4 > pill_y + 11) {
            int gp = p_max - (int)div_round_ll((long long)(p_max - p_min) * (long long)g, 4LL);
            char lbl[16];
            fmt_axis_price(lbl, (int)sizeof(lbl), gp);
            ag_text_clip(AXIS_X + 2, gy - 3, AXIS_W - 2, lbl, AG_MUTED);
        }
    }

    /* 1. Bollinger Bands Shaded Violet Envelope + Mid/Upper/Lower Curves */
    if (g_show_bb) {
        int prev_x = -1, prev_yu = 0, prev_yl = 0, prev_ym = 0;
        for (int i = 0; i < vis_n; ++i) {
            int idx = vis_start + i;
            if (ind->bb_up[idx] <= 0) { prev_x = -1; continue; }
            int cx = PLOT_X + i * CANDLE_PITCH + 4;
            int yu = price_to_y(ind->bb_up[idx], p_min, p_max, py0, py1);
            int yl = price_to_y(ind->bb_lo[idx], p_min, p_max, py0, py1);
            int ym = price_to_y(ind->bb_mid[idx], p_min, p_max, py0, py1);
            if (prev_x >= 0) {
                int dx = cx - prev_x;
                int x_end = (i == vis_n - 1) ? cx : (cx - 1);
                for (int x = prev_x; x <= x_end; ++x) {
                    int t_u = prev_yu + ((yu - prev_yu) * (x - prev_x)) / dx;
                    int t_l = prev_yl + ((yl - prev_yl) * (x - prev_x)) / dx;
                    if (t_u > t_l) { int tmp = t_u; t_u = t_l; t_l = tmp; }
                    for (int y = t_u; y <= t_l; ++y) {
                        clip_px_a(x, y, COL_BB_FILL, 32, px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
                    }
                }
                clip_line(prev_x, prev_yu, cx, yu, COL_BB_LINE, px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
                clip_line(prev_x, prev_yl, cx, yl, COL_BB_LINE, px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
                if ((i & 1) == 0) {
                    clip_line(prev_x, prev_ym, cx, ym, COL_BB_MID, px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
                }
            }
            prev_x = cx; prev_yu = yu; prev_yl = yl; prev_ym = ym;
        }
    }

    /* 2. Average Entry Cost Horizontal Dashed Line (when holding shares) */
    if (t->shares > 0) {
        int avg_c = ticker_avg_cost(g_active_ticker);
        if (avg_c >= p_min && avg_c <= p_max) {
            int y_avg = price_to_y(avg_c, p_min, p_max, py0, py1);
            clip_hline_dashed(px0, px1, y_avg, COL_AVG_COST, 3, 3,
                              px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
            ag_rect(px0 + 2, ag_clamp(y_avg - 5, CHART_Y + 2, CHART_Y + CHART_H - 12), 22, 9, 0x3b2c0au);
            ag_text(px0 + 4, ag_clamp(y_avg - 4, CHART_Y + 3, CHART_Y + CHART_H - 11), "AVG", COL_AVG_COST);
        }
    }

    /* 3. OHLC Candlesticks (48 crisp candles with centered wicks & bodies) */
    for (int i = 0; i < vis_n; ++i) {
        int idx = vis_start + i;
        const Candle *c = &t->bars[idx];
        int cx = PLOT_X + i * CANDLE_PITCH + 4;
        int yh = price_to_y(c->high,  p_min, p_max, py0, py1);
        int yl = price_to_y(c->low,   p_min, p_max, py0, py1);
        int yo = price_to_y(c->open,  p_min, p_max, py0, py1);
        int yc = price_to_y(c->close, p_min, p_max, py0, py1);

        int bull = (c->close >= c->open);
        int doji = (c->close == c->open);
        unsigned body_col = doji ? COL_DOJI : (bull ? COL_BULL : COL_BEAR);
        unsigned hi_col   = doji ? 0xcbd5e1u : (bull ? COL_BULL_HI : COL_BEAR_HI);

        /* Highlight inspected candle column subtly */
        if (g_inspect_vis == i) {
            ag_rect_a(cx - 3, CHART_Y + 1, 7, CHART_H - 2, 0x38bdf8u, 22);
        }

        /* Vertical high-low wick */
        if (yl >= yh) {
            ag_rect(cx, yh, 1, yl - yh + 1, hi_col);
        }

        /* Candle body (5px wide, crisp 1px edge highlight on tall candles) */
        int btop = ag_min(yo, yc);
        int bbot = ag_max(yo, yc);
        int bh = bbot - btop + 1;
        if (bh < 1) bh = 1;
        ag_rect(cx - 2, btop, 5, bh, body_col);
        if (bh >= 3) {
            ag_rect(cx - 2, btop, 5, 1, hi_col);
        }
    }

    /* 4. EMA-20 (amber) & SMA-10 (cyan) Overlays */
    if (g_show_ema) {
        int prev_x = -1, prev_y = 0;
        for (int i = 0; i < vis_n; ++i) {
            int idx = vis_start + i;
            if (ind->ema[idx] <= 0) { prev_x = -1; continue; }
            int cx = PLOT_X + i * CANDLE_PITCH + 4;
            int cy = price_to_y(ind->ema[idx], p_min, p_max, py0, py1);
            if (prev_x >= 0) {
                clip_line(prev_x, prev_y, cx, cy, COL_EMA,
                          px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
            }
            prev_x = cx; prev_y = cy;
        }
    }

    if (g_show_sma) {
        int prev_x = -1, prev_y = 0;
        for (int i = 0; i < vis_n; ++i) {
            int idx = vis_start + i;
            if (ind->sma[idx] <= 0) { prev_x = -1; continue; }
            int cx = PLOT_X + i * CANDLE_PITCH + 4;
            int cy = price_to_y(ind->sma[idx], p_min, p_max, py0, py1);
            if (prev_x >= 0) {
                clip_line(prev_x, prev_y, cx, cy, COL_SMA,
                          px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
            }
            prev_x = cx; prev_y = cy;
        }
    }

    /* 5. Inspected Candle Vertical Crosshair */
    if (g_inspect_vis >= 0 && g_inspect_vis < vis_n) {
        int cx = PLOT_X + g_inspect_vis * CANDLE_PITCH + 4;
        clip_vline_dashed(cx, CHART_Y + 1, CHART_Y + CHART_H - 2, COL_CROSSHAIR, 2, 2,
                          px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);
    }

    /* 6. Live Horizontal Last-Price Dashed Line & Bright Right-Axis Price Pill */
    clip_hline_dashed(px0, px1, y_last, pill_col, 4, 3,
                      px0, CHART_Y + 1, px1, CHART_Y + CHART_H - 2);

    ag_rect(AXIS_X, pill_y, AXIS_W, 11, pill_col);
    char plbl[16];
    fmt_axis_price(plbl, (int)sizeof(plbl), last_c->close);
    ag_text_clip(AXIS_X + 2, pill_y + 2, AXIS_W - 2, plbl, 0x060a10u);

    /* 7. Crisp Top-Left Overlay Indicator Legend inside Chart */
    int ref_idx = (g_inspect_vis >= 0 && g_inspect_vis < vis_n)
                    ? (vis_start + g_inspect_vis)
                    : (t->count - 1);
    int lx = px0 + 4;
    int ly = CHART_Y + 4;
    ag_text_clip(lx, ly, 108, g_specs[g_active_ticker].name, AG_TEXT);
    lx += ag_slen(g_specs[g_active_ticker].name) * 6 + 8;

    char num[20];
    if (g_show_sma && ind->sma[ref_idx] > 0) {
        fmt_axis_price(num, (int)sizeof(num), ind->sma[ref_idx]);
        ag_text(lx, ly, "S10:", COL_SMA);
        ag_text(lx + 24, ly, num, COL_SMA);
        lx += 24 + ag_slen(num) * 6 + 6;
    }
    if (g_show_ema && ind->ema[ref_idx] > 0) {
        fmt_axis_price(num, (int)sizeof(num), ind->ema[ref_idx]);
        ag_text(lx, ly, "E20:", COL_EMA);
        ag_text(lx + 24, ly, num, COL_EMA);
        lx += 24 + ag_slen(num) * 6 + 6;
    }
    if (g_show_bb && ind->bb_up[ref_idx] > 0 && lx < AXIS_X - 54) {
        int spread = ind->bb_up[ref_idx] - ind->bb_lo[ref_idx];
        fmt_axis_price(num, (int)sizeof(num), spread);
        ag_text(lx, ly, "BW:", COL_BB_LINE);
        ag_text_clip(lx + 18, ly, AXIS_X - (lx + 20), num, COL_BB_LINE);
    }
}

/* --- Synchronized Volume Bar & RSI(14) Oscillator Sub-Panel (430x66) --- */

static int rsi_to_y(int rsi_x10, int ry0, int ry1) {
    int clamped = ag_clamp(rsi_x10, 0, 1000);
    return ry1 - ((clamped * (ry1 - ry0) + 500) / 1000);
}

static void render_volume_rsi_subpanel(const TickerState *t, const IndicatorCache *ind,
                                       int vis_start, int vis_n) {
    ag_panel(SUB_X, SUB_Y, SUB_W, SUB_H, COL_CHART_BG, AG_BORDER2);
    ag_rect(AXIS_X, SUB_Y + 1, AXIS_W, SUB_H - 2, 0x0d121du);
    ag_rect(AXIS_X, SUB_Y + 1, 1, SUB_H - 2, AG_BORDER);

    int px0 = PLOT_X;
    int px1 = AXIS_X - 1;
    int ry0 = SUB_Y + 11;             /* RSI 100 top */
    int ry1 = SUB_Y + SUB_H - 4;      /* RSI 0 bottom (51px tall) */
    int vol_bot = SUB_Y + SUB_H - 2;
    int vol_max_h = 24;

    if (vis_n <= 0) return;

    /* Vertical alignment gridlines matching candlestick chart above */
    for (int i = 7; i < vis_n; i += 8) {
        int gx = PLOT_X + i * CANDLE_PITCH + 4;
        ag_rect(gx, SUB_Y + 1, 1, SUB_H - 2, COL_GRID_V);
    }

    /* Shaded RSI 30..70 neutral band */
    int y70 = rsi_to_y(700, ry0, ry1);
    int y50 = rsi_to_y(500, ry0, ry1);
    int y30 = rsi_to_y(300, ry0, ry1);
    ag_rect_a(px0, y70, px1 - px0 + 1, y30 - y70 + 1, 0x6366f1u, 18);

    /* Find max visible volume */
    int max_vol = 1;
    for (int i = 0; i < vis_n; ++i) {
        int v = t->bars[vis_start + i].volume;
        if (v > max_vol) max_vol = v;
    }

    /* 1. Synchronized Volume Histogram Bars */
    for (int i = 0; i < vis_n; ++i) {
        int idx = vis_start + i;
        const Candle *c = &t->bars[idx];
        int cx = PLOT_X + i * CANDLE_PITCH + 4;
        int bh = (int)(((long long)c->volume * (long long)vol_max_h) / (long long)max_vol);
        if (bh < 1) bh = 1;
        int bull = (c->close >= c->open);
        int sel = (g_inspect_vis == i);
        unsigned vcol = bull ? (sel ? COL_BULL_VOL_HI : COL_BULL_VOL)
                             : (sel ? COL_BEAR_VOL_HI : COL_BEAR_VOL);
        ag_rect(cx - 2, vol_bot - bh + 1, 5, bh, vcol);
    }

    /* 2. RSI(14) Reference Lines (70 overbought, 50 mid, 30 oversold) */
    clip_hline_dashed(px0, px1, y70, 0x7f1d1du, 3, 3, px0, SUB_Y + 1, px1, SUB_Y + SUB_H - 2);
    clip_hline_dashed(px0, px1, y50, 0x253047u, 2, 4, px0, SUB_Y + 1, px1, SUB_Y + SUB_H - 2);
    clip_hline_dashed(px0, px1, y30, 0x14532du, 3, 3, px0, SUB_Y + 1, px1, SUB_Y + SUB_H - 2);

    int last_rsi = ind->rsi_x10[t->count - 1];
    int rsi_pill_y = -100;
    if (last_rsi >= 0) {
        int ly_p = rsi_to_y(last_rsi, ry0, ry1);
        rsi_pill_y = ag_clamp(ly_p - 5, SUB_Y + 2, SUB_Y + SUB_H - 13);
    }
    if (y70 + 4 < rsi_pill_y || y70 - 4 > rsi_pill_y + 11) {
        ag_text(AXIS_X + 4, y70 - 3, "70", COL_BEAR_HI);
    }
    if (y30 + 4 < rsi_pill_y || y30 - 4 > rsi_pill_y + 11) {
        ag_text(AXIS_X + 4, y30 - 3, "30", COL_BULL_HI);
    }

    /* 3. RSI(14) Oscillator Polyline (color-coded OB/OS/neutral) */
    int prev_x = -1, prev_y = 0, prev_r = 500;
    for (int i = 0; i < vis_n; ++i) {
        int idx = vis_start + i;
        int r = ind->rsi_x10[idx];
        if (r < 0) { prev_x = -1; continue; }
        int cx = PLOT_X + i * CANDLE_PITCH + 4;
        int cy = rsi_to_y(r, ry0, ry1);
        if (prev_x >= 0) {
            int avg_r = (prev_r + r) / 2;
            unsigned rcol = (avg_r >= 700) ? COL_RSI_OB
                          : (avg_r <= 300) ? COL_RSI_OS
                          : COL_RSI_NEUT;
            clip_line(prev_x, prev_y, cx, cy, rcol,
                      px0, SUB_Y + 1, px1, SUB_Y + SUB_H - 2);
        }
        prev_x = cx; prev_y = cy; prev_r = r;
    }

    /* Highlight rightmost live RSI point */
    int ref_idx = (g_inspect_vis >= 0 && g_inspect_vis < vis_n)
                    ? (vis_start + g_inspect_vis)
                    : (t->count - 1);
    int ref_rsi = ind->rsi_x10[ref_idx];

    if (last_rsi >= 0) {
        int lx = PLOT_X + (vis_n - 1) * CANDLE_PITCH + 4;
        int ly = rsi_to_y(last_rsi, ry0, ry1);
        unsigned pcol = (last_rsi >= 700) ? COL_RSI_OB
                      : (last_rsi <= 300) ? COL_RSI_OS
                      : COL_RSI_NEUT;
        ag_fill_circle(lx, ly, 2, pcol);

        /* Right-axis live RSI pill */
        ag_rect(AXIS_X + 1, rsi_pill_y, AXIS_W - 1, 11, pcol);
        char rbuf[12];
        fmt_tenths(rbuf, (int)sizeof(rbuf), last_rsi);
        ag_text_clip(AXIS_X + 4, rsi_pill_y + 2, AXIS_W - 4, rbuf, 0x060a10u);
    }

    /* Synchronized vertical crosshair if inspecting a candle */
    if (g_inspect_vis >= 0 && g_inspect_vis < vis_n) {
        int cx = PLOT_X + g_inspect_vis * CANDLE_PITCH + 4;
        clip_vline_dashed(cx, SUB_Y + 1, SUB_Y + SUB_H - 2, COL_CROSSHAIR, 2, 2,
                          px0, SUB_Y + 1, px1, SUB_Y + SUB_H - 2);
    }

    /* Top-left compact sub-panel header */
    char hdr[48], rstr[12], vstr[16];
    fmt_tenths(rstr, (int)sizeof(rstr), ref_rsi);
    fmt_vol(vstr, (int)sizeof(vstr), t->bars[ref_idx].volume);
    hdr[0] = 0;
    s_append(hdr, (int)sizeof(hdr), "VOL + RSI(14): ");
    s_append(hdr, (int)sizeof(hdr), rstr);
    s_append(hdr, (int)sizeof(hdr), "   V:");
    s_append(hdr, (int)sizeof(hdr), vstr);
    unsigned hcol = (ref_rsi >= 700) ? COL_RSI_OB
                  : (ref_rsi <= 300) ? COL_RSI_OS
                  : AG_TEXT;
    ag_text_clip(px0 + 4, SUB_Y + 3, 250, hdr, hcol);
}

/* --- Main Studio Frame Renderer & Immediate-Mode UI --- */

static void render_and_handle_ui(int clicked, int mx, int my,
                                 int *out_do_save_txt, int *out_do_export_bmp) {
    if (out_do_save_txt) *out_do_save_txt = 0;
    if (out_do_export_bmp) *out_do_export_bmp = 0;

    ag_clear(AG_BG);

    /* 1. 5 Animated Market Ticker Tabs (1..5) */
    for (int i = 0; i < NUM_TICKERS; ++i) {
        int tx = LEFT_X + i * 86;
        int tw = (i == NUM_TICKERS - 1) ? 86 : 85;
        int active = (i == g_active_ticker);
        long long bps = ticker_change_bps(i);
        unsigned acc = (bps >= 0) ? COL_BULL : COL_BEAR;
        unsigned bg = active ? ag_blend(AG_PANEL2, AG_ACCENT, 70) : AG_PANEL;
        unsigned bd = active ? AG_ACCENT : AG_BORDER;
        ag_panel(tx, TABS_Y, tw, TABS_H, bg, bd);
        if (active) ag_rect(tx + 1, TABS_Y + 1, tw - 2, 2, AG_ACCENT);

        char tlbl[20], chg[12];
        tlbl[0] = (char)('1' + i);
        tlbl[1] = ' ';
        tlbl[2] = 0;
        s_append(tlbl, (int)sizeof(tlbl), g_specs[i].symbol);
        ag_text(tx + 4, TABS_Y + 5, tlbl, active ? 0xffffffu : AG_TEXT);

        fmt_pct_bps(chg, (int)sizeof(chg), bps, 1, 0);
        int cw = ag_slen(chg) * 6;
        ag_text(tx + tw - cw - 3, TABS_Y + 5, chg, acc);

        if (clicked && ag_hit(mx, my, tx, TABS_Y, tw, TABS_H)) {
            if (g_active_ticker != i) {
                g_active_ticker = i;
                g_inspect_vis = -1;
            }
        }
    }

    /* Recompute indicators for active ticker */
    TickerState *at = &g_tickers[g_active_ticker];
    compute_indicators_for(at, &g_ind);
    int vis_n = ag_min(VIS_CANDLES, at->count);
    int vis_start = at->count - vis_n;

    /* Handle click inside candlestick chart or sub-panel -> inspect candle crosshair */
    if (clicked &&
        (ag_hit(mx, my, PLOT_X, CHART_Y, PLOT_W, CHART_H) ||
         ag_hit(mx, my, PLOT_X, SUB_Y, PLOT_W, SUB_H))) {
        int ci = (mx - PLOT_X) / CANDLE_PITCH;
        if (ci >= 0 && ci < vis_n) {
            g_inspect_vis = (g_inspect_vis == ci) ? -1 : ci;
        }
    }

    /* 2. Quote & Technical Indicator Toggle Ribbon */
    ag_panel(LEFT_X, RIBBON_Y, LEFT_W, RIBBON_H, AG_PANEL, AG_BORDER);
    int ref_idx = (g_inspect_vis >= 0 && g_inspect_vis < vis_n)
                    ? (vis_start + g_inspect_vis)
                    : (at->count - 1);
    const Candle *rc = &at->bars[ref_idx];
    long long chg_bps = ticker_change_bps(g_active_ticker);

    char qbuf[64], p1[16], p2[16], p3[16], p4[16];
    qbuf[0] = 0;
    if (g_inspect_vis >= 0) {
        fmt_axis_price(p1, (int)sizeof(p1), rc->open);
        fmt_axis_price(p2, (int)sizeof(p2), rc->high);
        fmt_axis_price(p3, (int)sizeof(p3), rc->low);
        fmt_axis_price(p4, (int)sizeof(p4), rc->close);
        s_append(qbuf, (int)sizeof(qbuf), "O:"); s_append(qbuf, (int)sizeof(qbuf), p1);
        s_append(qbuf, (int)sizeof(qbuf), " H:"); s_append(qbuf, (int)sizeof(qbuf), p2);
        s_append(qbuf, (int)sizeof(qbuf), " L:"); s_append(qbuf, (int)sizeof(qbuf), p3);
        s_append(qbuf, (int)sizeof(qbuf), " C:"); s_append(qbuf, (int)sizeof(qbuf), p4);
        ag_text_clip(LEFT_X + 5, RIBBON_Y + 5, 282, qbuf, AG_ACCENT);
    } else {
        fmt_money(p1, (int)sizeof(p1), (long long)rc->close, 0, 0);
        fmt_pct_bps(p2, (int)sizeof(p2), chg_bps, 1, 1);
        fmt_axis_price(p3, (int)sizeof(p3), rc->high);
        fmt_axis_price(p4, (int)sizeof(p4), rc->low);

        ag_text(LEFT_X + 5, RIBBON_Y + 5, g_specs[g_active_ticker].symbol, AG_TEXT);
        ag_text(LEFT_X + 34, RIBBON_Y + 5, p1, 0xffffffu);
        int cx_q = LEFT_X + 34 + ag_slen(p1) * 6 + 6;
        ag_text(cx_q, RIBBON_Y + 5, p2, chg_bps >= 0 ? COL_BULL_HI : COL_BEAR_HI);
        cx_q += ag_slen(p2) * 6 + 8;

        s_append(qbuf, (int)sizeof(qbuf), "H:"); s_append(qbuf, (int)sizeof(qbuf), p3);
        s_append(qbuf, (int)sizeof(qbuf), " L:"); s_append(qbuf, (int)sizeof(qbuf), p4);
        if (cx_q < 290) {
            ag_text_clip(cx_q, RIBBON_Y + 5, 292 - cx_q, qbuf, AG_MUTED);
        }
    }

    if (ag_button(296, RIBBON_Y + 1, 46, 14, "SMA10", g_show_sma, COL_SMA, clicked, mx, my)) {
        g_show_sma = !g_show_sma;
    }
    if (ag_button(344, RIBBON_Y + 1, 46, 14, "EMA20", g_show_ema, COL_EMA, clicked, mx, my)) {
        g_show_ema = !g_show_ema;
    }
    if (ag_button(392, RIBBON_Y + 1, 42, 14, "BB20", g_show_bb, COL_BB_LINE, clicked, mx, my)) {
        g_show_bb = !g_show_bb;
    }

    /* 3. Candlestick Chart Viewport (430x210) & Volume/RSI Sub-Panel (430x66) */
    render_candlestick_chart(at, &g_ind, vis_start, vis_n);
    render_volume_rsi_subpanel(at, &g_ind, vis_start, vis_n);

    /* 4. Right Paper-Trading Terminal Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 180 */

    /* Section A: Live Account Equity & P&L Card */
    ag_text(ix, 29, "PAPER TERMINAL", AG_MUTED);
    char badge[16];
    badge[0] = 0;
    if (g_paused) {
        s_append(badge, (int)sizeof(badge), "PAUSED");
    } else {
        s_append(badge, (int)sizeof(badge), "LIVE ");
        s_append(badge, (int)sizeof(badge), g_speed_lbl[g_speed_idx]);
    }
    int bw = ag_slen(badge) * 6;
    ag_text(ix + iw - bw, 29, badge, g_paused ? AG_WARN : COL_BULL_HI);

    ag_panel(ix, 39, iw, 62, AG_WELL, AG_BORDER);
    long long eq   = portfolio_equity();
    long long upnl = portfolio_unrealized_pnl();
    long long rpnl = portfolio_realized_pnl();
    long long tpnl = portfolio_total_pnl();
    long long rbps = portfolio_return_bps();

    char v1[28], v2[28], v3[40];
    fmt_money(v1, (int)sizeof(v1), eq, 0, 1);
    ag_text(ix + 5, 44, "EQUITY", AG_MUTED);
    ag_text(ix + iw - ag_slen(v1) * 6 - 5, 44, v1, 0xffffffu);

    fmt_money(v1, (int)sizeof(v1), g_cash_cents, 0, 1);
    ag_text(ix + 5, 55, "CASH", AG_MUTED);
    ag_text(ix + iw - ag_slen(v1) * 6 - 5, 55, v1, AG_TEXT);

    fmt_money(v1, (int)sizeof(v1), upnl, 1, 1);
    ag_text(ix + 5, 66, "UNREAL", AG_MUTED);
    ag_text(ix + iw - ag_slen(v1) * 6 - 5, 66, v1,
            upnl > 0 ? COL_BULL_HI : (upnl < 0 ? COL_BEAR_HI : AG_MUTED));

    fmt_money(v1, (int)sizeof(v1), rpnl, 1, 1);
    ag_text(ix + 5, 77, "REALZD", AG_MUTED);
    ag_text(ix + iw - ag_slen(v1) * 6 - 5, 77, v1,
            rpnl > 0 ? COL_BULL_HI : (rpnl < 0 ? COL_BEAR_HI : AG_MUTED));

    fmt_money(v1, (int)sizeof(v1), tpnl, 1, 0);
    fmt_pct_bps(v2, (int)sizeof(v2), rbps, 1, 1);
    v3[0] = 0;
    s_append(v3, (int)sizeof(v3), v1);
    s_append(v3, (int)sizeof(v3), " ");
    s_append(v3, (int)sizeof(v3), v2);
    ag_text(ix + 5, 88, "P&L", AG_MUTED);
    int v3w = ag_slen(v3) * 6;
    ag_text_clip(ag_max(ix + 28, ix + iw - v3w - 5), 88, iw - 32, v3,
                 tpnl > 0 ? COL_BULL_HI : (tpnl < 0 ? COL_BEAR_HI : AG_TEXT));

    /* Section B: Active Ticker Position Details */
    char pos_hdr[24];
    pos_hdr[0] = 0;
    s_append(pos_hdr, (int)sizeof(pos_hdr), "POS: ");
    s_append(pos_hdr, (int)sizeof(pos_hdr), g_specs[g_active_ticker].symbol);
    ag_text(ix, 105, pos_hdr, AG_ACCENT);

    fmt_money(v1, (int)sizeof(v1), (long long)ticker_last_price(g_active_ticker), 0, 0);
    ag_text(ix + iw - ag_slen(v1) * 6, 105, v1, 0xffffffu);

    ag_panel(ix, 114, iw, 50, AG_WELL, AG_BORDER);

    char sh_buf[28];
    sh_buf[0] = 0;
    s_append_ll(sh_buf, (int)sizeof(sh_buf), at->shares);
    s_append(sh_buf, (int)sizeof(sh_buf), " sh");
    ag_text(ix + 5, 119, "SHARES", AG_MUTED);
    ag_text(ix + iw - ag_slen(sh_buf) * 6 - 5, 119, sh_buf,
            at->shares > 0 ? AG_ACCENT : AG_MUTED);

    ag_text(ix + 5, 130, "AVG COST", AG_MUTED);
    if (at->shares > 0) {
        fmt_money(v1, (int)sizeof(v1), (long long)ticker_avg_cost(g_active_ticker), 0, 0);
        ag_text(ix + iw - ag_slen(v1) * 6 - 5, 130, v1, COL_AVG_COST);
    } else {
        ag_text(ix + iw - 17, 130, "--", AG_MUTED);
    }

    long long pos_u = ticker_unrealized_pnl(g_active_ticker);
    long long pos_bps = (at->cost_basis > 0)
                          ? div_round_ll(pos_u * 10000LL, at->cost_basis)
                          : 0LL;
    ag_text(ix + 5, 141, "POS P&L", AG_MUTED);
    if (at->shares > 0) {
        fmt_money(v1, (int)sizeof(v1), pos_u, 1, 0);
        fmt_pct_bps(v2, (int)sizeof(v2), pos_bps, 1, 0);
        v3[0] = 0;
        s_append(v3, (int)sizeof(v3), v1);
        s_append(v3, (int)sizeof(v3), " ");
        s_append(v3, (int)sizeof(v3), v2);
        int pw = ag_slen(v3) * 6;
        ag_text_clip(ag_max(ix + 50, ix + iw - pw - 5), 141, iw - 54, v3,
                     pos_u >= 0 ? COL_BULL_HI : COL_BEAR_HI);
    } else {
        ag_text(ix + iw - 17, 141, "--", AG_MUTED);
    }

    int cur_rsi = g_ind.rsi_x10[at->count - 1];
    const char *rsi_sig = (cur_rsi >= 700) ? "OVERBOT"
                        : (cur_rsi <= 300) ? "OVERSLD"
                        : "NEUTRAL";
    unsigned rsig_col = (cur_rsi >= 700) ? COL_RSI_OB
                      : (cur_rsi <= 300) ? COL_RSI_OS
                      : COL_RSI_NEUT;
    fmt_tenths(v1, (int)sizeof(v1), cur_rsi);
    v3[0] = 0;
    s_append(v3, (int)sizeof(v3), v1);
    s_append(v3, (int)sizeof(v3), " ");
    s_append(v3, (int)sizeof(v3), rsi_sig);
    ag_text(ix + 5, 152, "RSI(14)", AG_MUTED);
    ag_text(ix + iw - ag_slen(v3) * 6 - 5, 152, v3, rsig_col);

    /* Section C: One-Click Paper Order Execution Desk */
    ag_text(ix, 168, "ORDER DESK", AG_MUTED);
    char tr_buf[20];
    tr_buf[0] = 0;
    s_append(tr_buf, (int)sizeof(tr_buf), "FILLS:");
    s_append_ll(tr_buf, (int)sizeof(tr_buf), g_total_trades);
    ag_text(ix + iw - ag_slen(tr_buf) * 6, 168, tr_buf, AG_MUTED);

    if (ag_button(ix, 177, 88, 17, "BUY 1 (b)", 1, COL_BULL, clicked, mx, my)) {
        trade_buy(g_active_ticker, 1, 1);
    }
    if (ag_button(ix + 92, 177, 88, 17, "BUY 10 (B)", 1, COL_BULL, clicked, mx, my)) {
        trade_buy(g_active_ticker, 10, 1);
    }
    if (ag_button(ix, 197, 88, 17, "SELL 1 (x)", at->shares > 0, COL_BEAR, clicked, mx, my)) {
        trade_sell(g_active_ticker, 1, 1);
    }
    if (ag_button(ix + 92, 197, 88, 17, "SELL ALL(X)", at->shares > 0, COL_BEAR, clicked, mx, my)) {
        trade_sell(g_active_ticker, -1, 1);
    }

    /* Section D: 5-Ticker Holdings Watchlist (clickable rows) */
    ag_text(ix, 217, "WATCHLIST & HOLDINGS", AG_MUTED);
    ag_panel(ix, 226, iw, 52, AG_WELL, AG_BORDER);
    for (int i = 0; i < NUM_TICKERS; ++i) {
        int ry = 228 + i * 10;
        int is_act = (i == g_active_ticker);
        if (is_act) {
            ag_rect(ix + 1, ry - 1, iw - 2, 10, 0x1a263cu);
        }
        long long cbps = ticker_change_bps(i);
        ag_rect(ix + 4, ry + 2, 3, 4, cbps >= 0 ? COL_BULL : COL_BEAR);
        ag_text(ix + 10, ry, g_specs[i].symbol, is_act ? 0xffffffu : AG_TEXT);

        if (g_tickers[i].shares > 0) {
            char hs[12]; hs[0] = 0;
            s_append_ll(hs, (int)sizeof(hs), g_tickers[i].shares);
            s_append_ch(hs, (int)sizeof(hs), 's');
            ag_text(ix + 40, ry, hs, COL_AVG_COST);
        } else {
            ag_text(ix + 40, ry, "-", 0x3b4860u);
        }

        fmt_axis_price(v1, (int)sizeof(v1), ticker_last_price(i));
        ag_text(ix + 78, ry, v1, AG_TEXT);

        fmt_pct_bps(v2, (int)sizeof(v2), cbps, 1, 0);
        ag_text(ix + iw - ag_slen(v2) * 6 - 4, ry, v2,
                cbps >= 0 ? COL_BULL_HI : COL_BEAR_HI);

        if (clicked && ag_hit(mx, my, ix + 1, ry - 1, iw - 2, 10)) {
            if (g_active_ticker != i) {
                g_active_ticker = i;
                g_inspect_vis = -1;
            }
        }
    }

    /* Section E: Playback, Indicator Reset & File Exports */
    if (ag_button(ix, 282, 104, 16, g_paused ? "RESUME (Spc)" : "PAUSE (Spc)",
                  1, g_paused ? AG_WARN : COL_BULL, clicked, mx, my)) {
        g_paused = !g_paused;
    }
    char spd_btn[16];
    spd_btn[0] = 0;
    s_append(spd_btn, (int)sizeof(spd_btn), "SPD ");
    s_append(spd_btn, (int)sizeof(spd_btn), g_speed_lbl[g_speed_idx]);
    if (ag_button(ix + 108, 282, 72, 16, spd_btn, g_speed_idx > 0, AG_ACCENT, clicked, mx, my)) {
        g_speed_idx = (g_speed_idx + 1) % 3;
    }

    if (ag_button(ix, 301, 88, 16, "SAVE TXT(e)", 0, AG_ACCENT2, clicked, mx, my)) {
        if (out_do_save_txt) *out_do_save_txt = 1;
    }
    if (ag_button(ix + 92, 301, 88, 16, "BMP (s)", 0, COL_BULL, clicked, mx, my)) {
        if (out_do_export_bmp) *out_do_export_bmp = 1;
    }

    if (ag_button(ix, 320, 57, 15, "STEP +1", 0, AG_ACCENT, clicked, mx, my)) {
        step_full_candle();
    }
    int all_ind = g_show_sma && g_show_ema && g_show_bb;
    if (ag_button(ix + 61, 320, 58, 15, all_ind ? "IND ON" : "IND ALL",
                  all_ind, COL_BB_LINE, clicked, mx, my)) {
        int next = !all_ind;
        g_show_sma = next;
        g_show_ema = next;
        g_show_bb  = next;
    }
    if (ag_button(ix + 123, 320, 57, 15, "RESET", 0, AG_DANGER, clicked, mx, my)) {
        market_init_all(0x56494245u ^ (unsigned)vibe_clock_ms());
        set_toast("PORTFOLIO RESET $10,000", AG_ACCENT, 2200u);
    }

    /* 5. Topbar & Statusbar */
    long now_ms = vibe_clock_ms();
    int show_toast = (g_toast[0] != 0 && now_ms >= 0 && (unsigned)now_ms < g_toast_until);

    char top_pill[48];
    top_pill[0] = 0;
    if (show_toast) {
        ag_scpy(top_pill, g_toast, (int)sizeof(top_pill));
    } else {
        fmt_money(v1, (int)sizeof(v1), eq, 0, 1);
        fmt_pct_bps(v2, (int)sizeof(v2), rbps, 1, 1);
        s_append(top_pill, (int)sizeof(top_pill), "EQ ");
        s_append(top_pill, (int)sizeof(top_pill), v1);
        s_append(top_pill, (int)sizeof(top_pill), " ");
        s_append(top_pill, (int)sizeof(top_pill), v2);
    }
    ag_topbar("VIBEMARKET", "Candlestick & Paper-Trading Studio", top_pill);
    if (show_toast) {
        /* Tint topbar status pill border with toast accent color */
        int sw = ag_slen(top_pill) * 6;
        ag_frame(AG_W - sw - 16, 4, sw + 10, 16, g_toast_color);
    }

    char right_stat[32];
    right_stat[0] = 0;
    s_append(right_stat, (int)sizeof(right_stat), "BAR #");
    s_append_ll(right_stat, (int)sizeof(right_stat), g_bar_counter);
    s_append(right_stat, (int)sizeof(right_stat), g_paused ? " PAUSE" : " ");
    if (!g_paused) s_append(right_stat, (int)sizeof(right_stat), g_speed_lbl[g_speed_idx]);

    const char *left_stat = show_toast
        ? g_toast
        : "1-5:Tkr b/B:Buy x/X:Sell Spc:Pause f:Spd m/a/o:Ind e:Txt s:BMP q:Quit";
    ag_statusbar(left_stat, right_stat);
}

/* --- Offscreen Buffer Setup (for --self-test without opening GUI canvas) --- */

static int alloc_offscreen_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

/* --- CLI Help & Automated Self-Test --- */

static void print_usage(void) {
    vibe_print(
        "VibeMarket - Real-Time Candlestick Charting & Paper-Trading Studio (640x360)\n"
        "Usage: vibemarket [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify exact SMA/EMA/Bollinger/RSI(14) math and Buy/Sell\n"
        "               portfolio accounting invariants, export /home/user/vibemarket-test.bmp,\n"
        "               print 'vibemarket: OK', and exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  1-5          Switch ticker (VIBE, ARTC, KERN, NANO, DOOM)\n"
        "  b / B        Buy 1 share / Buy 10 shares of active ticker\n"
        "  x / X        Sell 1 share / Sell ALL shares of active ticker\n"
        "  Space        Pause / Resume live market tape\n"
        "  f            Cycle simulation speed (1X / 2X / 4X)\n"
        "  n            Advance 1 full candle manually\n"
        "  m / a / o    Toggle SMA-10 (cyan) / EMA-20 (amber) / Bollinger Bands (violet)\n"
        "  Click chart  Pin / unpin candle OHLC crosshair inspector\n"
        "  e            Save portfolio statement to /home/user/portfolio.txt\n"
        "  s            Export chart 24-bit BMP to /home/user/vibemarket.bmp\n"
        "  r            Reset paper portfolio ($10,000.00) & market seed\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_offscreen_buffers() < 0) {
        vibe_print("vibemarket: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify exact SMA-10, EMA-20, and Bollinger Bands math */
    static Candle synth[24];
    static int out_sma[24], out_ema[24], out_bm[24], out_bu[24], out_bl[24], out_rsi[24];

    /* 1a. Arithmetic ramp: 1000, 1100, ..., 1900 -> exact SMA-10 at idx 9 = 1450 */
    for (int i = 0; i < 20; ++i) {
        int c = 1000 + i * 100;
        synth[i].open = c; synth[i].high = c; synth[i].low = c; synth[i].close = c; synth[i].volume = 100;
    }
    calc_sma_series(synth, 20, SMA_PERIOD, out_sma);
    if (out_sma[8] != -1 || out_sma[9] != 1450 || out_sma[19] != 2450) {
        vibe_print("vibemarket: FAIL sma arithmetic\n");
        return 1;
    }

    /* 1b. Constant series 2500 -> SMA-10 = 2500, EMA-20 = 2500, BB = [2500, 2500, 2500] */
    for (int i = 0; i < 24; ++i) {
        synth[i].open = 2500; synth[i].high = 2500; synth[i].low = 2500; synth[i].close = 2500; synth[i].volume = 100;
    }
    calc_sma_series(synth, 24, SMA_PERIOD, out_sma);
    calc_ema_series(synth, 24, EMA_PERIOD, out_ema);
    calc_bollinger_series(synth, 24, BB_PERIOD, out_bm, out_bu, out_bl);
    if (out_sma[23] != 2500 || out_ema[23] != 2500 ||
        out_bm[23] != 2500 || out_bu[23] != 2500 || out_bl[23] != 2500) {
        vibe_print("vibemarket: FAIL constant indicators\n");
        return 1;
    }

    /* 1c. Exact Bollinger 2-sigma step test: 10 bars @ 1000, 10 bars @ 2000
     * Mean = 1500, population stddev = 500 -> upper = 2500, lower = 500 exact */
    for (int i = 0; i < 20; ++i) {
        int c = (i < 10) ? 1000 : 2000;
        synth[i].open = c; synth[i].high = c; synth[i].low = c; synth[i].close = c; synth[i].volume = 100;
    }
    calc_bollinger_series(synth, 20, BB_PERIOD, out_bm, out_bu, out_bl);
    if (out_bm[19] != 1500 || out_bu[19] != 2500 || out_bl[19] != 500) {
        vibe_print("vibemarket: FAIL bollinger 2sigma\n");
        return 1;
    }

    /* 2. Verify exact Wilder RSI(14) math */
    /* 2a. Strictly rising (+100/bar) -> RSI(14) = 1000 (100.0) */
    for (int i = 0; i < 20; ++i) {
        int c = 1000 + i * 100;
        synth[i].open = c; synth[i].high = c; synth[i].low = c; synth[i].close = c; synth[i].volume = 100;
    }
    calc_rsi_series(synth, 20, RSI_PERIOD, out_rsi);
    if (out_rsi[13] != -1 || out_rsi[14] != 1000 || out_rsi[19] != 1000) {
        vibe_print("vibemarket: FAIL rsi rising\n");
        return 1;
    }

    /* 2b. Strictly falling (-100/bar) -> RSI(14) = 0 (0.0) */
    for (int i = 0; i < 20; ++i) {
        int c = 5000 - i * 100;
        synth[i].open = c; synth[i].high = c; synth[i].low = c; synth[i].close = c; synth[i].volume = 100;
    }
    calc_rsi_series(synth, 20, RSI_PERIOD, out_rsi);
    if (out_rsi[14] != 0 || out_rsi[19] != 0) {
        vibe_print("vibemarket: FAIL rsi falling\n");
        return 1;
    }

    /* 2c. Balanced alternating (+100, -100, ... across 14 steps) -> RSI(14) at idx 14 = 500 (50.0) */
    for (int i = 0; i < 16; ++i) {
        int c = (i & 1) ? 2100 : 2000;
        synth[i].open = c; synth[i].high = c; synth[i].low = c; synth[i].close = c; synth[i].volume = 100;
    }
    calc_rsi_series(synth, 16, RSI_PERIOD, out_rsi);
    if (out_rsi[14] != 500) {
        vibe_print("vibemarket: FAIL rsi balanced\n");
        return 1;
    }

    /* 2d. Asymmetric ratio: 10 gains of +300 (sum=3000) and 4 losses of -100 (sum=400)
     * Exact RSI = 1000 * 3000 / 3400 = 882 (88.2%) */
    synth[0].close = 2000;
    for (int i = 1; i <= 14; ++i) {
        int prev = synth[i - 1].close;
        int c = (i <= 10) ? (prev + 300) : (prev - 100);
        synth[i].open = c; synth[i].high = c; synth[i].low = c; synth[i].close = c; synth[i].volume = 100;
    }
    calc_rsi_series(synth, 15, RSI_PERIOD, out_rsi);
    if (out_rsi[14] != 882) {
        vibe_print("vibemarket: FAIL rsi asymmetric\n");
        return 1;
    }

    /* 3. Verify exact Paper-Trading Buy/Sell Cash & Position P&L Accounting Invariants */
    market_init_all(0x56494245u);
    int last_i = g_tickers[0].count - 1;
    g_tickers[0].bars[last_i].close = 10000; /* $100.00 */

    if (g_cash_cents != 1000000LL || portfolio_equity() != 1000000LL) {
        vibe_print("vibemarket: FAIL initial cash\n");
        return 1;
    }

    /* Buy 10 @ $100.00 */
    if (!trade_buy(0, 10, 0)) {
        vibe_print("vibemarket: FAIL buy 10\n");
        return 1;
    }
    if (g_cash_cents != 900000LL || g_tickers[0].shares != 10 ||
        g_tickers[0].cost_basis != 100000LL || ticker_avg_cost(0) != 10000 ||
        portfolio_equity() != 1000000LL || portfolio_unrealized_pnl() != 0LL) {
        vibe_print("vibemarket: FAIL post-buy1 accounting\n");
        return 1;
    }

    /* Price rises to $120.00 -> unrealized = +$200.00, equity = $10,200.00 */
    g_tickers[0].bars[last_i].close = 12000;
    if (ticker_unrealized_pnl(0) != 20000LL || portfolio_equity() != 1020000LL ||
        portfolio_realized_pnl() + portfolio_unrealized_pnl() != portfolio_total_pnl()) {
        vibe_print("vibemarket: FAIL unrealized rally\n");
        return 1;
    }

    /* Buy 10 more @ $120.00 -> 20 sh, cost $2,200.00, avg cost $110.00 exact */
    if (!trade_buy(0, 10, 0)) {
        vibe_print("vibemarket: FAIL buy2 10\n");
        return 1;
    }
    if (g_cash_cents != 780000LL || g_tickers[0].shares != 20 ||
        g_tickers[0].cost_basis != 220000LL || ticker_avg_cost(0) != 11000 ||
        portfolio_unrealized_pnl() != 20000LL || portfolio_equity() != 1020000LL) {
        vibe_print("vibemarket: FAIL avg cost accounting\n");
        return 1;
    }

    /* Price rises to $130.00 -> partial SELL 5 sh -> realized +$100.00, unrealized +$300.00 */
    g_tickers[0].bars[last_i].close = 13000;
    if (trade_sell(0, 5, 0) != 5) {
        vibe_print("vibemarket: FAIL partial sell\n");
        return 1;
    }
    if (g_cash_cents != 845000LL || g_tickers[0].shares != 15 ||
        g_tickers[0].cost_basis != 165000LL || ticker_avg_cost(0) != 11000 ||
        portfolio_realized_pnl() != 10000LL || portfolio_unrealized_pnl() != 30000LL ||
        portfolio_equity() != 1040000LL ||
        portfolio_realized_pnl() + portfolio_unrealized_pnl() != portfolio_total_pnl()) {
        vibe_print("vibemarket: FAIL partial sell invariant\n");
        return 1;
    }

    /* Price drops to $105.00 -> SELL ALL 15 sh -> trade P&L -$75.00, net realized +$25.00 */
    g_tickers[0].bars[last_i].close = 10500;
    if (trade_sell(0, -1, 0) != 15) {
        vibe_print("vibemarket: FAIL sell all\n");
        return 1;
    }
    if (g_tickers[0].shares != 0 || g_tickers[0].cost_basis != 0LL ||
        g_cash_cents != 1002500LL || portfolio_equity() != 1002500LL ||
        portfolio_realized_pnl() != 2500LL || portfolio_unrealized_pnl() != 0LL ||
        portfolio_realized_pnl() + portfolio_unrealized_pnl() != portfolio_total_pnl()) {
        vibe_print("vibemarket: FAIL sell-all invariant\n");
        return 1;
    }

    /* Verify insufficient cash buy & empty-position sell are cleanly rejected */
    if (trade_buy(0, 1000, 0) != 0 || trade_sell(0, 1, 0) != 0 ||
        g_cash_cents != 1002500LL || g_tickers[0].shares != 0) {
        vibe_print("vibemarket: FAIL trade rejection guards\n");
        return 1;
    }

    /* 4. Re-initialize correlated 5-ticker live simulation, step 18 sub-ticks,
     * execute realistic sample trades, validate OHLC invariants, and render frame */
    market_init_all(0x56494245u);
    for (int s = 0; s < 18; ++s) step_market_subtick();
    trade_buy(0, 10, 0);
    trade_buy(3, 10, 0);
    for (int s = 0; s < 12; ++s) step_market_subtick();

    for (int i = 0; i < NUM_TICKERS; ++i) {
        const TickerState *t = &g_tickers[i];
        if (t->count < VIS_CANDLES) {
            vibe_print("vibemarket: FAIL candle count\n");
            return 1;
        }
        for (int b = 0; b < t->count; ++b) {
            const Candle *c = &t->bars[b];
            if (c->low < MIN_PRICE_CENTS || c->low > c->open || c->low > c->close ||
                c->high < c->open || c->high < c->close || c->volume <= 0) {
                vibe_print("vibemarket: FAIL ohlc invariant\n");
                return 1;
            }
        }
        compute_indicators_for(t, &g_ind);
        int lr = g_ind.rsi_x10[t->count - 1];
        if (lr < 0 || lr > 1000) {
            vibe_print("vibemarket: FAIL live rsi bounds\n");
            return 1;
        }
    }

    /* Verify exact conservation across live multi-ticker positions */
    if (portfolio_realized_pnl() + portfolio_unrealized_pnl() != portfolio_total_pnl()) {
        vibe_print("vibemarket: FAIL live conservation\n");
        return 1;
    }

    /* Render complete 640x360 frame with all indicators active */
    g_active_ticker = 0;
    g_show_sma = 1;
    g_show_ema = 1;
    g_show_bb  = 1;
    g_paused = 0;
    render_and_handle_ui(0, 0, 0, (int *)0, (int *)0);

    /* Verify non-flat candlestick viewport contrast */
    int bright_px = 0, dark_px = 0;
    for (int y = 0; y < CHART_H; y += 2) {
        for (int x = 0; x < CHART_W; x += 2) {
            unsigned px = ag_getpx(CHART_X + x, CHART_Y + y);
            int lum = (int)((px >> 16) & 255u) +
                      (int)((px >> 8) & 255u) +
                      (int)(px & 255u);
            if (lum >= 220) ++bright_px;
            else if (lum <= 60) ++dark_px;
        }
    }
    if (bright_px < 200 || dark_px < 1000) {
        vibe_print("vibemarket: FAIL chart render contrast\n");
        return 1;
    }

    /* 5. Export verified 24-bit BMP snapshot to /home/user/vibemarket-test.bmp */
    const char *test_bmp = "/home/user/vibemarket-test.bmp";
    long rc = export_chart_bmp(test_bmp, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(test_bmp);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(test_bmp, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibemarket: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibemarket: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibemarket: OK\n");
    return 0;
}

/* --- Interactive Studio Main Loop --- */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibemarket: unknown option\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibemarket: unable to open 640x360 canvas\n");
        return 1;
    }

    long t0 = vibe_clock_ms();
    unsigned init_seed = 0x56494245u ^ ((t0 > 0) ? (unsigned)t0 : 0x12345u);
    market_init_all(init_seed);

    g_active_ticker = 0;
    g_show_sma = 1;
    g_show_ema = 1;
    g_show_bb  = 1;
    g_paused   = 0;
    g_speed_idx = 0;

    unsigned last_tick_ms = (t0 > 0) ? (unsigned)t0 : 0u;
    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int key_save_txt = 0;
        int key_export_bmp = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k >= '1' && k <= '5') {
                int nt = (int)(k - '1');
                if (nt != g_active_ticker) {
                    g_active_ticker = nt;
                    g_inspect_vis = -1;
                }
                dirty = 1;
            } else if (k == 'b') {
                trade_buy(g_active_ticker, 1, 1);
                dirty = 1;
            } else if (k == 'B') {
                trade_buy(g_active_ticker, 10, 1);
                dirty = 1;
            } else if (k == 'x') {
                trade_sell(g_active_ticker, 1, 1);
                dirty = 1;
            } else if (k == 'X') {
                trade_sell(g_active_ticker, -1, 1);
                dirty = 1;
            } else if (k == ' ') {
                g_paused = !g_paused;
                long now_k = vibe_clock_ms();
                if (now_k >= 0) last_tick_ms = (unsigned)now_k;
                dirty = 1;
            } else if (k == 'f' || k == 'F' || k == '+' || k == '=') {
                g_speed_idx = (g_speed_idx + 1) % 3;
                dirty = 1;
            } else if (k == '-') {
                g_speed_idx = (g_speed_idx + 2) % 3;
                dirty = 1;
            } else if (k == 'n' || k == 'N') {
                step_full_candle();
                dirty = 1;
            } else if (k == 'm' || k == 'M') {
                g_show_sma = !g_show_sma;
                dirty = 1;
            } else if (k == 'a' || k == 'A') {
                g_show_ema = !g_show_ema;
                dirty = 1;
            } else if (k == 'o' || k == 'O') {
                g_show_bb = !g_show_bb;
                dirty = 1;
            } else if (k == 'e' || k == 'E') {
                key_save_txt = 1;
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                key_export_bmp = 1;
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                long now_r = vibe_clock_ms();
                market_init_all(0x56494245u ^ ((now_r > 0) ? (unsigned)now_r : 0x777u));
                set_toast("PORTFOLIO RESET $10,000", AG_ACCENT, 2200u);
                dirty = 1;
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

        /* Real-time tape clock & toast expiry */
        long now = vibe_clock_ms();
        unsigned now_u = (now > 0) ? (unsigned)now : last_tick_ms;

        if (g_toast[0] != 0 && now >= 0 && now_u >= g_toast_until) {
            g_toast[0] = 0;
            dirty = 1;
        }

        if (!g_paused) {
            unsigned interval = g_speed_ms[g_speed_idx];
            if ((now_u - last_tick_ms) >= interval) {
                step_market_subtick();
                last_tick_ms = now_u;
                dirty = 1;
            }
        }

        if (dirty) {
            int btn_save_txt = 0;
            int btn_export_bmp = 0;
            render_and_handle_ui(clicked, mx, my, &btn_save_txt, &btn_export_bmp);

            int need_redraw = 0;
            if (key_save_txt || btn_save_txt) {
                trigger_save_portfolio();
                need_redraw = 1;
            }
            if (key_export_bmp || btn_export_bmp) {
                trigger_export_bmp();
                need_redraw = 1;
            }
            if (need_redraw) {
                render_and_handle_ui(0, 0, 0, (int *)0, (int *)0);
            }

            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(24u);
    }

    return 0;
}
