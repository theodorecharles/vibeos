/* VibeGolf - 9-Hole 2D Physics Mini-Golf Course for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer fixed-point physics, zero host libc; uses art_gfx.h & vibe_util.h. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Layout Constants (640x360) --- */
#define COURSE_X         6
#define COURSE_Y         28
#define COURSE_W         468
#define COURSE_H         310

#define SIDE_X           478
#define SIDE_Y           28
#define SIDE_W           156
#define SIDE_H           310

#define NUM_HOLES        9

/* --- Fixed-Point Physics Constants (Q24.8, Pure Integer) --- */
#define FP               256
#define FP_SHIFT         8
#define SUBSTEPS         8

#define BALL_R_PX        5
#define BALL_R           (BALL_R_PX * FP)
#define WALL_R_PX        4
#define WALL_R           (WALL_R_PX * FP)
#define CUP_R_PX         8
#define CUP_R            (CUP_R_PX * FP)

#define V_MAX            2400       /* 100% putt speed = 9.375 px/frame */
#define V_CLAMP_MAX      3200       /* Absolute ceiling even on turbo slopes */
#define CUP_CAPTURE_SPD  920        /* Max speed (~3.6 px/f) to drop into cup */
#define STOP_SPD         10         /* Threshold to settle ball at rest */

#define REST_WALL        820        /* Wooden rail restitution (820/1024 = 0.80) */
#define REST_PEG         950        /* Rubber bumper post restitution (0.93) */
#define REST_GATE        880        /* Moving gate restitution (0.86) */

#define MAX_POLY_VERTS   16
#define MAX_WALLS        6
#define MAX_PEGS         6
#define MAX_SANDS        4
#define MAX_WATERS       3
#define MAX_SLOPES       4
#define MAX_GATES        3

#define MAX_PARTICLES    128
#define MAX_TRAIL        28
#define MAX_PREVIEW      14

enum BallState {
    BALL_READY = 0,
    BALL_ROLLING,
    BALL_SINKING,
    BALL_SPLASH
};

enum ParticleKind {
    PK_CONFETTI = 0,
    PK_DROPLET,
    PK_RING,
    PK_SPARK
};

typedef struct {
    short x, y;
} Pt;

typedef struct {
    short x0, y0, x1, y1;
} WallSeg;

typedef struct {
    short x, y, r;
} BumperPeg;

typedef struct {
    short cx, cy, rx, ry;
} EllipseZone;

typedef struct {
    short x, y, w, h;
    short ax, ay;               /* Acceleration per frame in FP units */
} SlopeZone;

typedef struct {
    short x0, y0, x1, y1;       /* Center travel endpoints (pixels) */
    short hx, hy;               /* Half-extent vector from center (pixels) */
    short period;               /* Full oscillation period in frames */
    short phase;                /* Phase offset in frames */
} GateDef;

typedef struct {
    const char *name;
    const char *tag;
    int par;
    Pt tee;
    Pt cup;
    int default_aim;            /* Tenths of a degree (0..3599) */
    int n_poly;
    Pt poly[MAX_POLY_VERTS];
    int n_walls;
    WallSeg walls[MAX_WALLS];
    int n_pegs;
    BumperPeg pegs[MAX_PEGS];
    int n_sands;
    EllipseZone sands[MAX_SANDS];
    int n_waters;
    EllipseZone waters[MAX_WATERS];
    int n_slopes;
    SlopeZone slopes[MAX_SLOPES];
    int n_gates;
    GateDef gates[MAX_GATES];
} HoleDef;

typedef struct {
    int x, y;                   /* FP course coords */
    int vx, vy;                 /* FP velocity/frame */
    int life;
    int max_life;
    unsigned color;
    int size;
    int kind;
} Particle;

typedef struct {
    short x, y;
    short age;
    unsigned char surface;      /* 0=fairway, 1=sand, 2=slope */
} TrailDot;

typedef struct {
    short x, y;
    unsigned char bounced;
} PreviewDot;

/* --- 9 Distinct Handcrafted Mini-Golf Holes (Total Par = 27) --- */
static const HoleDef HOLES[NUM_HOLES] = {
    /* Hole 1: Meadow Straight (Par 2) - Welcoming opener with bunkers & bumper posts */
    {
        "MEADOW STRAIGHT", "CLASSIC OPENER", 2,
        { 84, 155 }, { 384, 155 }, 0,
        6,
        { { 34, 96 }, { 394, 96 }, { 434, 136 }, { 434, 174 }, { 394, 214 }, { 34, 214 } },
        0, { { 0, 0, 0, 0 } },
        2, { { 210, 122, 8 }, { 210, 188, 8 } },
        2, { { 285, 114, 30, 13 }, { 285, 196, 30, 13 } },
        0, { { 0, 0, 0, 0 } },
        0, { { 0, 0, 0, 0, 0, 0 } },
        0, { { 0, 0, 0, 0, 0, 0, 120, 0 } }
    },
    /* Hole 2: Dogleg Bank (Par 2) - 90-degree dogleg with 45-degree ace bank wall */
    {
        "DOGLEG BANK", "45 DEG BANK SHOT", 2,
        { 82, 237 }, { 342, 74 }, 0,
        7,
        { { 38, 198 }, { 292, 198 }, { 292, 36 }, { 392, 36 },
          { 392, 232 }, { 348, 276 }, { 38, 276 } },
        0, { { 0, 0, 0, 0 } },
        1, { { 304, 194, 7 } },
        1, { { 312, 136, 15, 24 } },
        0, { { 0, 0, 0, 0 } },
        1, { { 332, 116, 52, 42, 0, -14 } },
        0, { { 0, 0, 0, 0, 0, 0, 120, 0 } }
    },
    /* Hole 3: Sandy Pinball (Par 3) - Angled wooden baffles, rubber posts & bunkers */
    {
        "SANDY PINBALL", "BUMPER ARENA", 3,
        { 76, 155 }, { 392, 155 }, 0,
        8,
        { { 62, 44 }, { 406, 44 }, { 434, 72 }, { 434, 238 },
          { 406, 266 }, { 62, 266 }, { 34, 238 }, { 34, 72 } },
        2, { { 165, 112, 205, 86 }, { 165, 198, 205, 224 } },
        5, { { 228, 155, 10 }, { 278, 110, 9 }, { 278, 200, 9 },
             { 334, 126, 8 }, { 334, 184, 8 } },
        3, { { 142, 76, 28, 15 }, { 142, 234, 28, 15 }, { 298, 155, 18, 18 } },
        0, { { 0, 0, 0, 0 } },
        0, { { 0, 0, 0, 0, 0, 0 } },
        0, { { 0, 0, 0, 0, 0, 0, 120, 0 } }
    },
    /* Hole 4: Twin Lagoons (Par 3) - Emerald bridge flanked by sparkling water ponds */
    {
        "TWIN LAGOONS", "WATER BRIDGE", 3,
        { 74, 155 }, { 390, 155 }, 0,
        8,
        { { 56, 40 }, { 412, 40 }, { 436, 64 }, { 436, 246 },
          { 412, 270 }, { 56, 270 }, { 32, 246 }, { 32, 64 } },
        0, { { 0, 0, 0, 0 } },
        2, { { 332, 126, 7 }, { 332, 184, 7 } },
        2, { { 414, 155, 13, 42 }, { 346, 80, 22, 14 } },
        2, { { 232, 84, 74, 34 }, { 232, 226, 74, 34 } },
        1, { { 172, 130, 120, 50, 18, 0 } },
        0, { { 0, 0, 0, 0, 0, 0, 120, 0 } }
    },
    /* Hole 5: Windmill Gate (Par 3) - Counter-sliding mechanical bumper gates */
    {
        "WINDMILL GATE", "TIMED GATES", 3,
        { 72, 155 }, { 394, 155 }, 0,
        8,
        { { 52, 50 }, { 416, 50 }, { 436, 70 }, { 436, 240 },
          { 416, 260 }, { 52, 260 }, { 32, 240 }, { 32, 70 } },
        4, { { 194, 50, 194, 102 }, { 194, 208, 194, 260 },
             { 306, 50, 306, 102 }, { 306, 208, 306, 260 } },
        0, { { 0, 0, 0 } },
        2, { { 126, 86, 24, 14 }, { 250, 224, 26, 14 } },
        0, { { 0, 0, 0, 0 } },
        1, { { 222, 132, 56, 46, 16, 0 } },
        2, { { 194, 124, 194, 186, 0, 19, 150, 0 },
             { 306, 186, 306, 124, 0, 19, 150, 0 } }
    },
    /* Hole 6: Cascade Ramp (Par 3) - Uphill climb, slingshot hairpin, downhill chute */
    {
        "CASCADE RAMP", "SLOPE HAIRPIN", 3,
        { 76, 225 }, { 82, 85 }, 0,
        10,
        { { 34, 182 }, { 342, 182 }, { 342, 128 }, { 34, 128 }, { 34, 42 },
          { 388, 42 }, { 434, 88 }, { 434, 222 }, { 388, 268 }, { 34, 268 } },
        0, { { 0, 0, 0, 0 } },
        0, { { 0, 0, 0 } },
        2, { { 248, 250, 28, 11 }, { 150, 112, 24, 10 } },
        1, { { 308, 60, 22, 12 } },
        3, { { 146, 190, 126, 70, -20, 0 },
             { 350, 114, 74, 82, 0, -22 },
             { 170, 50, 134, 70, -22, 0 } },
        0, { { 0, 0, 0, 0, 0, 0, 120, 0 } }
    },
    /* Hole 7: S-Curve Rapids (Par 4) - Winding S-course with rivers & guarding gate */
    {
        "S-CURVE RAPIDS", "SERPENTINE PAR 4", 4,
        { 84, 236 }, { 389, 74 }, 2700,
        16,
        { { 32, 270 }, { 32, 68 }, { 60, 40 }, { 266, 40 },
          { 294, 68 }, { 294, 188 }, { 342, 188 }, { 342, 40 },
          { 436, 40 }, { 436, 242 }, { 408, 270 }, { 226, 270 },
          { 198, 242 }, { 198, 122 }, { 136, 122 }, { 136, 270 } },
        0, { { 0, 0, 0, 0 } },
        0, { { 0, 0, 0 } },
        2, { { 166, 56, 22, 11 }, { 318, 254, 24, 11 } },
        2, { { 118, 168, 13, 24 }, { 278, 152, 12, 24 } },
        2, { { 46, 134, 52, 56, 0, -16 }, { 350, 108, 78, 34, 0, 14 } },
        1, { { 364, 154, 414, 154, 16, 0, 140, 25 } }
    },
    /* Hole 8: Split Island (Par 3) - Risk-vs-reward turbo runway or banked boardwalks */
    {
        "SPLIT ISLAND", "RISK VS REWARD", 3,
        { 74, 155 }, { 394, 155 }, 0,
        8,
        { { 62, 36 }, { 406, 36 }, { 436, 66 }, { 436, 244 },
          { 406, 274 }, { 62, 274 }, { 32, 244 }, { 32, 66 } },
        0, { { 0, 0, 0, 0 } },
        2, { { 134, 114, 7 }, { 134, 196, 7 } },
        2, { { 228, 54, 24, 11 }, { 228, 256, 24, 11 } },
        2, { { 228, 106, 62, 26 }, { 228, 204, 62, 26 } },
        1, { { 168, 138, 120, 34, 26, 0 } },
        1, { { 326, 106, 326, 204, 0, 20, 136, 0 } }
    },
    /* Hole 9: Grand Finale (Par 4) - Championship course combining every hazard */
    {
        "GRAND FINALE", "CHAMPIONSHIP 9TH", 4,
        { 78, 234 }, { 366, 70 }, 2700,
        8,
        { { 74, 34 }, { 402, 34 }, { 438, 70 }, { 438, 238 },
          { 402, 274 }, { 56, 274 }, { 30, 248 }, { 30, 78 } },
        2, { { 154, 154, 154, 274 }, { 290, 34, 290, 166 } },
        2, { { 328, 78, 8 }, { 404, 78, 8 } },
        2, { { 224, 162, 24, 11 }, { 416, 140, 13, 26 } },
        1, { { 224, 244, 34, 17 } },
        2, { { 162, 54, 112, 46, 18, 12 }, { 302, 162, 92, 48, 0, -22 } },
        2, { { 220, 68, 220, 128, 0, 16, 148, 0 },
             { 328, 118, 396, 118, 17, 0, 132, 40 } }
    }
};

/* --- Dynamic Buffers (allocated via vibe_alloc) --- */
static unsigned *course_bg = (unsigned *)0;
static unsigned char *fairway_mask = (unsigned char *)0;

/* --- Game State --- */
static int cur_hole = 0;
static int ball_x = 0, ball_y = 0;
static int ball_vx = 0, ball_vy = 0;
static int last_safe_x = 0, last_safe_y = 0;
static int ball_state = BALL_READY;
static int state_timer = 0;
static int roll_frames = 0;
static int slow_frames = 0;

static int aim_deg10 = 0;       /* 0..3599 (tenths of a degree, 0=+X, 900=+Y) */
static int aim_power = 55;      /* 5..100 percent */
static int aim_target_x = 0, aim_target_y = 0;
static int aim_has_target = 0;
static int one_click_putt = 0;

static int hole_strokes[NUM_HOLES];
static int hole_finished[NUM_HOLES];
static int cur_strokes = 0;
static int hole_done = 0;
static int course_done = 0;
static int new_course_record = 0;

static int best_course_total = 0;
static int best_hole[NUM_HOLES];

static int sim_tick = 0;
static int bounce_count = 0;
static int water_penalties = 0;
static int sound_enabled = 1;
static int headless_mode = 0;
static int want_quit = 0;

static int peg_flash[MAX_PEGS];
static Particle particles[MAX_PARTICLES];
static TrailDot trail[MAX_TRAIL];
static int trail_head = 0;
static int trail_count = 0;

static PreviewDot preview_dots[MAX_PREVIEW];
static int preview_count = 0;
static int preview_dirty = 1;

static char toast_msg[64];
static unsigned toast_col = AG_ACCENT;
static int toast_ticks = 0;

static char callout_title[36];
static char callout_sub[48];
static unsigned callout_col = 0xfacc15u;
static int callout_ticks = 0;

static unsigned rng_state = 0x51a7c3d9u;

/* --- Pure Integer Math & String Utilities --- */
static unsigned next_rng(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static unsigned long long isqrt64(unsigned long long n) {
    unsigned long long res = 0ull;
    unsigned long long bit = 1ull << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0ull) {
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

static int wrap_deg10(int d10) {
    d10 %= 3600;
    if (d10 < 0) d10 += 3600;
    return d10;
}

/* Sine in [-1024..+1024] for angle in tenths of a degree (0..3599). */
static int sin1024_deg10(int d10) {
    d10 = wrap_deg10(d10);
    int deg = d10 / 10;
    int frac = d10 % 10;
    int s0 = ag_sin256(deg) * 4;
    int s1 = ag_sin256(deg + 1) * 4;
    return s0 + ((s1 - s0) * frac) / 10;
}

static int cos1024_deg10(int d10) {
    return sin1024_deg10(d10 + 900);
}

/* Exact 0.1-degree integer atan2 via 10-step binary search over [0..900]. */
static int atan2_deg10(int dy, int dx) {
    if (dx == 0 && dy == 0) return 0;
    int adx = ag_abs(dx);
    int ady = ag_abs(dy);
    int lo = 0, hi = 900;
    for (int it = 0; it < 10; ++it) {
        int mid = (lo + hi) >> 1;
        long long lhs = (long long)ady * (long long)cos1024_deg10(mid);
        long long rhs = (long long)adx * (long long)sin1024_deg10(mid);
        if (lhs > rhs) lo = mid + 1;
        else hi = mid;
    }
    int ang = lo;
    if (dx >= 0 && dy >= 0) return wrap_deg10(ang);
    if (dx < 0 && dy >= 0)  return wrap_deg10(1800 - ang);
    if (dx < 0 && dy < 0)   return wrap_deg10(1800 + ang);
    return wrap_deg10(3600 - ang);
}

static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void format_rel_par(char *out, int cap, int diff) {
    out[0] = 0;
    if (diff == 0) {
        ag_scpy(out, "E", cap);
    } else if (diff > 0) {
        str_cat(out, cap, "+");
        str_cat_int(out, cap, diff);
    } else {
        str_cat_int(out, cap, diff);
    }
}

static void set_toast(const char *msg, unsigned col, int ticks) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_col = col;
    toast_ticks = ticks;
}

static void set_callout(const char *title, const char *sub, unsigned col, int ticks) {
    ag_scpy(callout_title, title, (int)sizeof(callout_title));
    ag_scpy(callout_sub, sub ? sub : "", (int)sizeof(callout_sub));
    callout_col = col;
    callout_ticks = ticks;
}

static int total_course_par(void) {
    int sum = 0;
    for (int i = 0; i < NUM_HOLES; ++i) sum += HOLES[i].par;
    return sum;
}

static int total_played_strokes(int *played_par_out, int *completed_holes_out) {
    int st = 0, pp = 0, done = 0;
    for (int i = 0; i < NUM_HOLES; ++i) {
        if (hole_finished[i]) {
            st += hole_strokes[i];
            pp += HOLES[i].par;
            ++done;
        }
    }
    if (played_par_out) *played_par_out = pp;
    if (completed_holes_out) *completed_holes_out = done;
    return st;
}

/* --- Audio Synth Effects (Guarded for Headless Self-Test) --- */
static void sfx_putt(int power) {
    if (!sound_enabled || headless_mode) return;
    unsigned freq = (unsigned)(160 + (power * 180) / 100);
    unsigned vol = (unsigned)(35 + (power * 35) / 100);
    (void)vibe_audio_synth(0u, 1u, 1u, freq, vol, 55u);
}

static void sfx_wall(int impact_spd, int is_peg) {
    if (!sound_enabled || headless_mode) return;
    int strength = ag_clamp(impact_spd / 25, 18, 70);
    unsigned freq = is_peg ? (unsigned)(460 + (strength * 4)) : (unsigned)(220 + (strength * 2));
    (void)vibe_audio_synth(1u, 1u, is_peg ? 0u : 2u, freq, (unsigned)strength, 45u);
}

static void sfx_water(void) {
    if (!sound_enabled || headless_mode) return;
    (void)vibe_audio_synth(2u, 2u, 3u, 190u, 65u, 180u);
    (void)vibe_audio_synth(3u, 2u, 0u, 120u, 50u, 150u);
}

static void sfx_cup(int diff, int is_hio) {
    if (!sound_enabled || headless_mode) return;
    if (is_hio || diff <= -2) {
        (void)vibe_audio_synth(0u, 0u, 0u, 523u, 70u, 120u);
        (void)vibe_audio_synth(1u, 0u, 0u, 659u, 70u, 180u);
        (void)vibe_audio_synth(2u, 0u, 0u, 784u, 75u, 240u);
        (void)vibe_audio_synth(3u, 0u, 0u, 1046u, 80u, 320u);
    } else if (diff == -1) {
        (void)vibe_audio_synth(0u, 0u, 0u, 523u, 65u, 120u);
        (void)vibe_audio_synth(1u, 0u, 0u, 659u, 70u, 180u);
        (void)vibe_audio_synth(2u, 0u, 0u, 784u, 70u, 220u);
    } else {
        (void)vibe_audio_synth(0u, 0u, 0u, 440u, 60u, 110u);
        (void)vibe_audio_synth(1u, 0u, 0u, 587u, 65u, 160u);
    }
}

/* --- Persistent Course Best (/home/user/vibegolf.scores) & BMP Export --- */
static void make_numbered_path(char *out, int cap, const char *base, int idx, const char *ext) {
    out[0] = 0;
    str_cat(out, cap, base);
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_int(out, cap, idx);
    }
    str_cat(out, cap, ext);
}

static int serialize_scores(char *buf, int cap, int course_best, const int hole_bests[NUM_HOLES]) {
    buf[0] = 0;
    str_cat(buf, cap, "VIBEGOLF_SCORES 1\n");
    str_cat(buf, cap, "COURSE ");
    str_cat_int(buf, cap, course_best);
    str_cat(buf, cap, "\n");
    for (int i = 0; i < NUM_HOLES; ++i) {
        str_cat(buf, cap, "HOLE ");
        str_cat_int(buf, cap, i + 1);
        str_cat(buf, cap, " ");
        str_cat_int(buf, cap, hole_bests[i]);
        str_cat(buf, cap, "\n");
    }
    return ag_slen(buf);
}

static int parse_scores_buf(const char *buf, int len, int *course_best_out, int hole_bests_out[NUM_HOLES]) {
    int found = 0;
    int i = 0;
    while (i < len) {
        while (i < len && (buf[i] == ' ' || buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\t'))
            ++i;
        if (i + 7 < len &&
            buf[i] == 'C' && buf[i + 1] == 'O' && buf[i + 2] == 'U' &&
            buf[i + 3] == 'R' && buf[i + 4] == 'S' && buf[i + 5] == 'E' && buf[i + 6] == ' ') {
            i += 7;
            int val = 0, digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10 + (buf[i] - '0');
                ++digits;
                ++i;
            }
            if (digits > 0 && val >= NUM_HOLES && val <= 999) {
                if (*course_best_out == 0 || val < *course_best_out) *course_best_out = val;
                ++found;
            }
        } else if (i + 5 < len &&
                   buf[i] == 'H' && buf[i + 1] == 'O' && buf[i + 2] == 'L' &&
                   buf[i + 3] == 'E' && buf[i + 4] == ' ') {
            i += 5;
            int hid = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                hid = hid * 10 + (buf[i] - '0');
                ++i;
            }
            while (i < len && buf[i] == ' ') ++i;
            int val = 0, digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10 + (buf[i] - '0');
                ++digits;
                ++i;
            }
            if (digits > 0 && hid >= 1 && hid <= NUM_HOLES && val >= 1 && val <= 99) {
                int idx = hid - 1;
                if (hole_bests_out[idx] == 0 || val < hole_bests_out[idx])
                    hole_bests_out[idx] = val;
                ++found;
            }
        }
        while (i < len && buf[i] != '\n') ++i;
    }
    return found;
}

static void load_scores(void) {
    char buf[512];
    char path[64];
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibegolf", idx, ".scores");
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            parse_scores_buf(buf, (int)n, &best_course_total, best_hole);
        } else if (idx > 2) {
            break;
        }
    }
}

static int save_scores(void) {
    char buf[384];
    char path[64];
    int len = serialize_scores(buf, (int)sizeof(buf), best_course_total, best_hole);
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibegolf", idx, ".scores");
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) return 1;
        if (rc != -VIBE_EEXIST) return 0;
    }
    return 0;
}

static long save_screenshot_interactive(char *saved_path, int cap) {
    char path[64];
    for (int idx = 1; idx <= 32; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibegolf", idx, ".bmp");
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            ag_scpy(saved_path, path, cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* --- Particle System --- */
static void clear_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) particles[i].life = 0;
}

static void spawn_particle(int x_fp, int y_fp, int vx, int vy, int life,
                           unsigned color, int size, int kind) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) {
            particles[i].x = x_fp;
            particles[i].y = y_fp;
            particles[i].vx = vx;
            particles[i].vy = vy;
            particles[i].life = life;
            particles[i].max_life = life;
            particles[i].color = color;
            particles[i].size = size;
            particles[i].kind = kind;
            return;
        }
    }
}

static void spawn_celebration_burst(int cx_fp, int cy_fp, int count, int is_gold) {
    static const unsigned palette[8] = {
        0xfacc15u, 0x22c55eu, 0x38bdf8u, 0xf43f5eu,
        0xa855f7u, 0xf97316u, 0xfef08au, 0x4ade80u
    };
    /* Expanding golden shock rings */
    spawn_particle(cx_fp, cy_fp, 0, 0, 28, is_gold ? 0xfacc15u : 0x38bdf8u, 2, PK_RING);
    spawn_particle(cx_fp, cy_fp, 0, 0, 38, is_gold ? 0xfef08au : 0x22c55eu, 1, PK_RING);

    for (int i = 0; i < count; ++i) {
        unsigned r = next_rng();
        int ang = (int)(r % 3600u);
        int spd = 180 + (int)((r >> 12) % 720u);
        int vx = (cos1024_deg10(ang) * spd) >> 10;
        int vy = (sin1024_deg10(ang) * spd) >> 10;
        unsigned col = is_gold && ((i & 1) == 0) ? 0xfacc15u : palette[(r >> 20) & 7u];
        int life = 32 + (int)((r >> 24) % 34u);
        int sz = 2 + (int)((r >> 6) & 1u);
        int kind = (i % 4 == 0) ? PK_SPARK : PK_CONFETTI;
        spawn_particle(cx_fp, cy_fp, vx, vy, life, col, sz, kind);
    }
}

static void spawn_water_splash(int cx_fp, int cy_fp) {
    spawn_particle(cx_fp, cy_fp, 0, 0, 26, 0xe0f2feu, 2, PK_RING);
    spawn_particle(cx_fp, cy_fp, 0, 0, 36, 0x38bdf8u, 1, PK_RING);
    for (int i = 0; i < 22; ++i) {
        unsigned r = next_rng();
        int ang = (int)(r % 3600u);
        int spd = 110 + (int)((r >> 10) % 380u);
        int vx = (cos1024_deg10(ang) * spd) >> 10;
        int vy = (sin1024_deg10(ang) * spd) >> 10;
        unsigned col = (i & 1) ? 0xe0f2feu : 0x38bdf8u;
        spawn_particle(cx_fp, cy_fp, vx, vy, 20 + (int)((r >> 20) % 16u), col, 2, PK_DROPLET);
    }
}

static void spawn_sand_puff(int cx_fp, int cy_fp) {
    for (int i = 0; i < 2; ++i) {
        unsigned r = next_rng();
        int vx = (int)(r % 180u) - 90;
        int vy = (int)((r >> 8) % 180u) - 90;
        unsigned col = (r & 1u) ? 0xf4dc98u : 0xd4b05cu;
        spawn_particle(cx_fp, cy_fp, vx, vy, 14 + (int)((r >> 16) % 10u), col, 1, PK_DROPLET);
    }
}

static void spawn_impact_sparks(int cx_fp, int cy_fp, unsigned col, int count) {
    for (int i = 0; i < count; ++i) {
        unsigned r = next_rng();
        int ang = (int)(r % 3600u);
        int spd = 90 + (int)((r >> 10) % 240u);
        int vx = (cos1024_deg10(ang) * spd) >> 10;
        int vy = (sin1024_deg10(ang) * spd) >> 10;
        spawn_particle(cx_fp, cy_fp, vx, vy, 12 + (int)((r >> 18) % 10u), col, 1, PK_SPARK);
    }
}

static void update_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) continue;
        particles[i].life--;
        if (particles[i].kind != PK_RING) {
            particles[i].x += particles[i].vx;
            particles[i].y += particles[i].vy;
            particles[i].vx = (particles[i].vx * 960) >> 10;
            particles[i].vy = (particles[i].vy * 960) >> 10;
        }
    }
}

/* --- Geometry & Zone Predicates (Exact 64-bit Integer) --- */
static int in_ellipse_fp(int px_fp, int py_fp, const EllipseZone *e) {
    long long dx = (long long)px_fp - (long long)e->cx * FP;
    long long dy = (long long)py_fp - (long long)e->cy * FP;
    long long rx = (long long)e->rx * FP;
    long long ry = (long long)e->ry * FP;
    long long lx = dx * ry;
    long long ly = dy * rx;
    long long rr = rx * ry;
    /* Divide down by FP so squares stay well inside signed 64-bit */
    lx >>= FP_SHIFT;
    ly >>= FP_SHIFT;
    rr >>= FP_SHIFT;
    return (lx * lx + ly * ly) <= (rr * rr);
}

static int in_slope_fp(int px_fp, int py_fp, const SlopeZone *s) {
    int x0 = s->x * FP;
    int y0 = s->y * FP;
    int x1 = (s->x + s->w) * FP;
    int y1 = (s->y + s->h) * FP;
    return px_fp >= x0 && px_fp <= x1 && py_fp >= y0 && py_fp <= y1;
}

static int ball_in_sand(const HoleDef *h, int px_fp, int py_fp) {
    for (int i = 0; i < h->n_sands; ++i) {
        if (in_ellipse_fp(px_fp, py_fp, &h->sands[i])) return 1;
    }
    return 0;
}

static int ball_in_water(const HoleDef *h, int px_fp, int py_fp) {
    for (int i = 0; i < h->n_waters; ++i) {
        if (in_ellipse_fp(px_fp, py_fp, &h->waters[i])) return 1;
    }
    return 0;
}

static int ball_slope_accel(const HoleDef *h, int px_fp, int py_fp, int *ax_out, int *ay_out) {
    int ax = 0, ay = 0, hit = 0;
    for (int i = 0; i < h->n_slopes; ++i) {
        if (in_slope_fp(px_fp, py_fp, &h->slopes[i])) {
            ax += h->slopes[i].ax;
            ay += h->slopes[i].ay;
            hit = 1;
        }
    }
    *ax_out = ax;
    *ay_out = ay;
    return hit;
}

/* Smooth oscillating moving gate center in FP units at sub-frame time (tick*SUBSTEPS + sub). */
static void gate_center_fp(const GateDef *g, int sub_tick, int *cx_out, int *cy_out) {
    int period_sub = (int)g->period * SUBSTEPS;
    if (period_sub <= 0) period_sub = SUBSTEPS;
    int t = (sub_tick + (int)g->phase * SUBSTEPS) % period_sub;
    if (t < 0) t += period_sub;
    int deg10 = (int)(((long long)t * 3600LL) / (long long)period_sub);
    /* u in [0..2048] smooth sinusoidal ease at endpoints */
    int u = 1024 + sin1024_deg10(deg10);
    int x0 = (int)g->x0 * FP, y0 = (int)g->y0 * FP;
    int x1 = (int)g->x1 * FP, y1 = (int)g->y1 * FP;
    *cx_out = x0 + (int)(((long long)(x1 - x0) * u) >> 11);
    *cy_out = y0 + (int)(((long long)(y1 - y0) * u) >> 11);
}

/* Exact fixed-point circle-vs-capsule elastic bounce physics (with moving bumper velocity). */
static int collide_capsule(int *px, int *py, int *vx, int *vy,
                           int ax, int ay, int bx, int by,
                           int bvx, int bvy, int seg_r, int rest_q10,
                           int *hit_spd_out) {
    int abx = bx - ax;
    int aby = by - ay;
    long long ab_len2 = (long long)abx * abx + (long long)aby * aby;

    int cx, cy;
    if (ab_len2 == 0LL) {
        cx = ax;
        cy = ay;
    } else {
        long long apx = (long long)(*px - ax);
        long long apy = (long long)(*py - ay);
        long long dot = apx * abx + apy * aby;
        if (dot <= 0LL) {
            cx = ax;
            cy = ay;
        } else if (dot >= ab_len2) {
            cx = bx;
            cy = by;
        } else {
            cx = ax + (int)((dot * abx) / ab_len2);
            cy = ay + (int)((dot * aby) / ab_len2);
        }
    }

    int dx = *px - cx;
    int dy = *py - cy;
    long long dist2 = (long long)dx * dx + (long long)dy * dy;
    int min_d = BALL_R + seg_r;
    long long min_d2 = (long long)min_d * min_d;
    if (dist2 >= min_d2) return 0;

    long long dist = (long long)isqrt64((unsigned long long)dist2);
    long long nx, ny; /* Normal in Q12 (scale 4096) */
    if (dist == 0LL) {
        long long sl = (long long)isqrt64((unsigned long long)ab_len2);
        if (sl > 0LL) {
            nx = ((long long)(-aby) * 4096LL) / sl;
            ny = ((long long)(abx) * 4096LL) / sl;
        } else {
            nx = 4096LL;
            ny = 0LL;
        }
    } else {
        nx = ((long long)dx * 4096LL) / dist;
        ny = ((long long)dy * 4096LL) / dist;
    }

    /* Separate penetration cleanly */
    long long pen = (long long)min_d - dist + 2LL;
    *px += (int)((nx * pen) >> 12);
    *py += (int)((ny * pen) >> 12);

    /* Relative normal velocity */
    long long rvx = (long long)(*vx - bvx);
    long long rvy = (long long)(*vy - bvy);
    long long vn = (rvx * nx + rvy * ny) >> 12;
    if (vn < 0LL) {
        long long imp = -(((1024LL + (long long)rest_q10) * vn) >> 10);
        *vx += (int)((imp * nx) >> 12);
        *vy += (int)((imp * ny) >> 12);

        /* Clamp extreme velocities after moving-gate strikes */
        long long spd2 = (long long)(*vx) * (*vx) + (long long)(*vy) * (*vy);
        if (spd2 > (long long)V_CLAMP_MAX * V_CLAMP_MAX) {
            long long spd = (long long)isqrt64((unsigned long long)spd2);
            if (spd > 0LL) {
                *vx = (int)(((long long)(*vx) * V_CLAMP_MAX) / spd);
                *vy = (int)(((long long)(*vy) * V_CLAMP_MAX) / spd);
            }
        }
        if (hit_spd_out) *hit_spd_out = (int)(-vn);
        return 1;
    }
    if (hit_spd_out) *hit_spd_out = 0;
    return 0;
}

/* --- Course Background Pre-Baker (Baked Once Per Hole Load) --- */
static void bg_px(int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)COURSE_W && (unsigned)y < (unsigned)COURSE_H)
        course_bg[y * COURSE_W + x] = rgb & 0xffffffu;
}

static void bg_px_a(int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)COURSE_W && (unsigned)y < (unsigned)COURSE_H) {
        unsigned *p = &course_bg[y * COURSE_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void bg_fill_circle(int cx, int cy, int r, unsigned rgb, int alpha) {
    if (r <= 0) { bg_px_a(cx, cy, rgb, alpha); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)COURSE_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, COURSE_W - 1);
        for (int x = x0; x <= x1; ++x) bg_px_a(x, y, rgb, alpha);
    }
}

static void bg_thick_seg(int x0, int y0, int x1, int y1, int r, unsigned rgb, int alpha) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        bg_fill_circle(x0, y0, r, rgb, alpha);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_wood_wall_bg(int x0, int y0, int x1, int y1) {
    /* Soft drop shadow onto turf */
    bg_thick_seg(x0 + 2, y0 + 3, x1 + 2, y1 + 3, WALL_R_PX, 0x05180du, 120);
    /* Dark mahogany outer casing */
    bg_thick_seg(x0, y0, x1, y1, WALL_R_PX, 0x4b2810u, 255);
    /* Warm oak timber core */
    bg_thick_seg(x0, y0, x1, y1, WALL_R_PX - 1, 0x945b2bu, 255);
    /* Sunlit upper bevel strip */
    bg_thick_seg(x0 - 1, y0 - 1, x1 - 1, y1 - 1, 1, 0xc98b4cu, 220);
}

static void draw_brass_cap_bg(int cx, int cy) {
    bg_fill_circle(cx, cy, WALL_R_PX, 0x5c3314u, 255);
    bg_fill_circle(cx, cy, WALL_R_PX - 1, 0xd4a448u, 255);
    bg_fill_circle(cx - 1, cy - 1, 1, 0xfef3c7u, 255);
}

static unsigned pos_hash(int x, int y, int seed) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static void bake_course_bg(int hidx) {
    const HoleDef *h = &HOLES[hidx];

    /* 1. Fill deep lush rough surround */
    for (int y = 0; y < COURSE_H; ++y) {
        unsigned *row = course_bg + y * COURSE_W;
        unsigned char *mrow = fairway_mask + y * COURSE_W;
        for (int x = 0; x < COURSE_W; ++x) {
            mrow[x] = 0;
            unsigned hv = pos_hash(x, y, hidx + 17);
            int stripe = ((x + y) >> 4) & 1;
            unsigned base = stripe ? 0x0f3b21u : 0x0c321cu;
            if ((hv & 31u) == 0u) base = ag_blend(base, 0x1a5632u, 110);
            else if ((hv & 31u) == 1u) base = ag_blend(base, 0x072011u, 110);
            /* Subtle outer border vignette */
            int edge = ag_min(ag_min(x, COURSE_W - 1 - x), ag_min(y, COURSE_H - 1 - y));
            if (edge < 10) base = ag_blend(0x061a0eu, base, (edge * 255) / 10);
            row[x] = base;
        }
    }

    /* 2. Scanline-fill fairway polygon into fairway_mask + lush striped emerald turf */
    int xs[MAX_POLY_VERTS];
    for (int y = 0; y < COURSE_H; ++y) {
        int cnt = 0;
        for (int i = 0; i < h->n_poly; ++i) {
            int j = (i + 1) % h->n_poly;
            int x0 = h->poly[i].x, y0 = h->poly[i].y;
            int x1 = h->poly[j].x, y1 = h->poly[j].y;
            if (y0 == y1) continue;
            if (y0 > y1) {
                int tx = x0, ty = y0;
                x0 = x1; y0 = y1;
                x1 = tx; y1 = ty;
            }
            if (y >= y0 && y < y1 && cnt < MAX_POLY_VERTS) {
                xs[cnt++] = x0 + ((x1 - x0) * (y - y0)) / (y1 - y0);
            }
        }
        /* Insertion sort crossings */
        for (int a = 1; a < cnt; ++a) {
            int key = xs[a], b = a - 1;
            while (b >= 0 && xs[b] > key) { xs[b + 1] = xs[b]; --b; }
            xs[b + 1] = key;
        }
        unsigned *row = course_bg + y * COURSE_W;
        unsigned char *mrow = fairway_mask + y * COURSE_W;
        for (int p = 0; p + 1 < cnt; p += 2) {
            int xa = ag_max(xs[p], 0);
            int xb = ag_min(xs[p + 1], COURSE_W - 1);
            for (int x = xa; x <= xb; ++x) {
                mrow[x] = 1;
                /* Lush diagonal mowed emerald fairway stripes */
                int band = ((x + (y >> 1)) / 18) & 1;
                unsigned col = band ? 0x26a452u : 0x1e8f45u;
                unsigned hv = pos_hash(x, y, hidx + 99);
                if ((hv & 15u) == 0u) col = ag_blend(col, 0x38bd66u, 55);
                else if ((hv & 15u) == 1u) col = ag_blend(col, 0x156c33u, 55);
                row[x] = col;
            }
        }
    }

    /* 3. Crisp darker mowed apron fringe inside the fairway perimeter */
    for (int y = 2; y < COURSE_H - 2; ++y) {
        for (int x = 2; x < COURSE_W - 2; ++x) {
            if (!fairway_mask[y * COURSE_W + x]) continue;
            if (!fairway_mask[(y - 2) * COURSE_W + x] ||
                !fairway_mask[(y + 2) * COURSE_W + x] ||
                !fairway_mask[y * COURSE_W + (x - 2)] ||
                !fairway_mask[y * COURSE_W + (x + 2)]) {
                course_bg[y * COURSE_W + x] = ag_blend(course_bg[y * COURSE_W + x], 0x115227u, 110);
            }
        }
    }

    /* 4. Decorative pine shrubs & tiny wildflowers in the rough outside the fairway */
    for (int t = 0; t < 26; ++t) {
        unsigned hv = pos_hash(t * 19, hidx * 31, 404);
        int tx = 14 + (int)(hv % (unsigned)(COURSE_W - 28));
        int ty = 14 + (int)((hv >> 10) % (unsigned)(COURSE_H - 28));
        int clear = 1;
        for (int dy = -12; dy <= 12 && clear; dy += 4) {
            for (int dx = -12; dx <= 12; dx += 4) {
                int sx = ag_clamp(tx + dx, 0, COURSE_W - 1);
                int sy = ag_clamp(ty + dy, 0, COURSE_H - 1);
                if (fairway_mask[sy * COURSE_W + sx]) { clear = 0; break; }
            }
        }
        if (!clear) continue;
        if ((t % 3) != 0) {
            int r = 6 + (int)((hv >> 20) % 5u);
            bg_fill_circle(tx + 2, ty + 2, r, 0x051a0du, 150);
            bg_fill_circle(tx, ty, r, 0x134e2au, 255);
            bg_fill_circle(tx - 1, ty - 1, r - 2, 0x1d6b3bu, 255);
            bg_fill_circle(tx - 2, ty - 2, ag_max(1, r - 4), 0x2c8a4fu, 210);
        } else {
            /* Wildflower cluster */
            unsigned fc = (t & 1) ? 0xfef08au : 0xf8fafcu;
            bg_px(tx, ty, fc);
            bg_px(tx + 3, ty + 2, fc);
            bg_px(tx - 2, ty + 3, 0x93c5fdu);
        }
    }

    /* 5. Slope Ramps (tinted gradient deck + neat dashed track border) */
    for (int i = 0; i < h->n_slopes; ++i) {
        const SlopeZone *s = &h->slopes[i];
        for (int dy = 0; dy < s->h; ++dy) {
            int y = s->y + dy;
            if ((unsigned)y >= (unsigned)COURSE_H) continue;
            for (int dx = 0; dx < s->w; ++dx) {
                int x = s->x + dx;
                if ((unsigned)x >= (unsigned)COURSE_W) continue;
                if (!fairway_mask[y * COURSE_W + x]) continue;
                /* Smooth directional sheen along slope vector (zero midpoint seam) */
                int grad = 45;
                if (ag_abs(s->ax) >= ag_abs(s->ay) && s->ax != 0)
                    grad = (s->ax > 0) ? (dx * 90) / ag_max(s->w, 1) : ((s->w - dx) * 90) / ag_max(s->w, 1);
                else if (s->ay != 0)
                    grad = (s->ay > 0) ? (dy * 90) / ag_max(s->h, 1) : ((s->h - dy) * 90) / ag_max(s->h, 1);
                unsigned tint = (grad >= 45) ? 0x6ee7b7u : 0x09472bu;
                int alpha = (ag_abs(grad - 45) * 95) / 45;
                bg_px_a(x, y, tint, alpha);
                /* Neat border rails */
                if (dx == 0 || dx == s->w - 1 || dy == 0 || dy == s->h - 1) {
                    if (((dx + dy) & 4) == 0) bg_px_a(x, y, 0xa7f3d0u, 150);
                }
            }
        }
    }

    /* 6. Sand Bunkers (recessed lip + sunlit stippled golden sand) */
    for (int i = 0; i < h->n_sands; ++i) {
        const EllipseZone *e = &h->sands[i];
        int rx = e->rx, ry = e->ry;
        for (int dy = -ry - 2; dy <= ry + 2; ++dy) {
            int y = e->cy + dy;
            if ((unsigned)y >= (unsigned)COURSE_H) continue;
            for (int dx = -rx - 2; dx <= rx + 2; ++dx) {
                int x = e->cx + dx;
                if ((unsigned)x >= (unsigned)COURSE_W) continue;
                if (!fairway_mask[y * COURSE_W + x]) continue;
                long long nx = (long long)dx * ry;
                long long ny = (long long)dy * rx;
                long long rr = (long long)rx * ry;
                long long d2 = nx * nx + ny * ny;
                long long outer2 = (rr + (long long)ag_max(rx, ry) * 2) * (rr + (long long)ag_max(rx, ry) * 2);
                if (d2 > outer2) continue;
                if (d2 > rr * rr) {
                    /* Soft recessed turf lip around bunker */
                    bg_px_a(x, y, 0x0c3d1eu, 130);
                } else {
                    unsigned hv = pos_hash(x, y, 701 + i);
                    /* Lit warmer toward bottom-right, deeper shadow on top-left lip */
                    int rim = (d2 * 100LL > rr * rr * 72LL);
                    unsigned col = 0xe6c778u;
                    if (rim && (dx + dy < 0)) col = 0xb89144u;
                    else if (rim && (dx + dy > 0)) col = 0xf4de9au;
                    if ((hv & 7u) == 0u) col = ag_blend(col, 0xfaf0c0u, 110);
                    else if ((hv & 7u) == 1u) col = ag_blend(col, 0xb88f42u, 95);
                    bg_px(x, y, col);
                }
            }
        }
    }

    /* 7. Water Ponds (stone/moss rim + radial shallow-turquoise to deep-sapphire gradient) */
    for (int i = 0; i < h->n_waters; ++i) {
        const EllipseZone *e = &h->waters[i];
        int rx = e->rx, ry = e->ry;
        for (int dy = -ry - 3; dy <= ry + 3; ++dy) {
            int y = e->cy + dy;
            if ((unsigned)y >= (unsigned)COURSE_H) continue;
            for (int dx = -rx - 3; dx <= rx + 3; ++dx) {
                int x = e->cx + dx;
                if ((unsigned)x >= (unsigned)COURSE_W) continue;
                long long nx = (long long)dx * ry;
                long long ny = (long long)dy * rx;
                long long rr = (long long)rx * ry;
                long long d2 = nx * nx + ny * ny;
                long long rim_r = rr + (long long)ag_max(rx, ry) * 3;
                if (d2 > rim_r * rim_r) continue;
                if (d2 > rr * rr) {
                    /* Natural stone/sandy water bank */
                    unsigned hv = pos_hash(x, y, 811 + i);
                    unsigned bank = (hv & 1u) ? 0x6b7c6eu : 0x4b5c50u;
                    bg_px_a(x, y, bank, 210);
                } else {
                    int pct = (int)((d2 * 255LL) / (rr * rr));
                    unsigned water = ag_blend(0x0b4c78u, 0x269cc8u, pct);
                    if (pct > 215) water = ag_blend(water, 0xbae6fdu, 90);
                    bg_px(x, y, water);
                }
            }
        }
    }

    /* 8. Moving Gate Recessed Track Slots */
    for (int i = 0; i < h->n_gates; ++i) {
        const GateDef *g = &h->gates[i];
        bg_thick_seg(g->x0, g->y0, g->x1, g->y1, 2, 0x0b1f14u, 200);
        bg_fill_circle(g->x0, g->y0, 3, 0x94a3b8u, 230);
        bg_fill_circle(g->x1, g->y1, 3, 0x94a3b8u, 230);
    }

    /* 9. Tee Box Mat */
    {
        int tx = h->tee.x, ty = h->tee.y;
        for (int dy = -11; dy <= 11; ++dy) {
            for (int dx = -11; dx <= 11; ++dx) {
                int x = tx + dx, y = ty + dy;
                if (dx == -11 || dx == 11 || dy == -11 || dy == 11) {
                    bg_px_a(x, y, 0x86efacu, 150);
                } else {
                    bg_px_a(x, y, 0x115e30u, 110);
                }
            }
        }
        /* Twin white tee markers */
        bg_fill_circle(tx, ty - 8, 2, 0xf8fafcu, 255);
        bg_fill_circle(tx, ty + 8, 2, 0xf8fafcu, 255);
    }

    /* 10. Cup & White Plastic Liner Rim */
    {
        int cx = h->cup.x, cy = h->cup.y;
        bg_fill_circle(cx, cy, CUP_R_PX + 2, 0x115227u, 160);
        bg_fill_circle(cx, cy, CUP_R_PX + 1, 0xe2e8f0u, 255);
        bg_fill_circle(cx, cy, CUP_R_PX - 1, 0x090d12u, 255);
        bg_fill_circle(cx + 1, cy + 1, CUP_R_PX - 3, 0x161d28u, 255);
    }

    /* 11. 3D Wooden Perimeter Walls + Internal Walls + Brass Corner Caps */
    for (int i = 0; i < h->n_poly; ++i) {
        int j = (i + 1) % h->n_poly;
        draw_wood_wall_bg(h->poly[i].x, h->poly[i].y, h->poly[j].x, h->poly[j].y);
    }
    for (int i = 0; i < h->n_walls; ++i) {
        draw_wood_wall_bg(h->walls[i].x0, h->walls[i].y0, h->walls[i].x1, h->walls[i].y1);
    }
    for (int i = 0; i < h->n_poly; ++i) {
        draw_brass_cap_bg(h->poly[i].x, h->poly[i].y);
    }
    for (int i = 0; i < h->n_walls; ++i) {
        draw_brass_cap_bg(h->walls[i].x0, h->walls[i].y0);
        draw_brass_cap_bg(h->walls[i].x1, h->walls[i].y1);
    }
}

/* --- Dotted Trajectory Preview (Real Physics Sub-Stepped Ghost Simulation) --- */
static void compute_aim_preview(void) {
    const HoleDef *h = &HOLES[cur_hole];
    preview_count = 0;
    preview_dirty = 0;
    if (ball_state != BALL_READY || hole_done || course_done) return;

    int px = ball_x, py = ball_y;
    int spd = (aim_power * V_MAX) / 100;
    if (spd < 60) spd = 60;
    int vx = (cos1024_deg10(aim_deg10) * spd) >> 10;
    int vy = (sin1024_deg10(aim_deg10) * spd) >> 10;
    int bounced = 0;
    int accum_dist = 0;
    int lx = px, ly = py;

    for (int frame = 0; frame < 34 && preview_count < MAX_PREVIEW; ++frame) {
        int sax = 0, say = 0;
        ball_slope_accel(h, px, py, &sax, &say);
        int hit_water = 0;

        for (int sub = 0; sub < SUBSTEPS; ++sub) {
            vx += sax / SUBSTEPS;
            vy += say / SUBSTEPS;
            px += vx / SUBSTEPS;
            py += vy / SUBSTEPS;

            if (ball_in_water(h, px, py)) {
                hit_water = 1;
                break;
            }
            for (int i = 0; i < h->n_poly; ++i) {
                int j = (i + 1) % h->n_poly;
                if (collide_capsule(&px, &py, &vx, &vy,
                                    h->poly[i].x * FP, h->poly[i].y * FP,
                                    h->poly[j].x * FP, h->poly[j].y * FP,
                                    0, 0, WALL_R, REST_WALL, (int *)0)) {
                    bounced = 1;
                }
            }
            for (int i = 0; i < h->n_walls; ++i) {
                if (collide_capsule(&px, &py, &vx, &vy,
                                    h->walls[i].x0 * FP, h->walls[i].y0 * FP,
                                    h->walls[i].x1 * FP, h->walls[i].y1 * FP,
                                    0, 0, WALL_R, REST_WALL, (int *)0)) {
                    bounced = 1;
                }
            }
            for (int i = 0; i < h->n_pegs; ++i) {
                int cx = h->pegs[i].x * FP, cy = h->pegs[i].y * FP;
                if (collide_capsule(&px, &py, &vx, &vy,
                                    cx, cy, cx, cy,
                                    0, 0, h->pegs[i].r * FP, REST_PEG, (int *)0)) {
                    bounced = 1;
                }
            }
        }

        int in_sand = ball_in_sand(h, px, py);
        if (in_sand) {
            vx = (vx * 932) >> 10;
            vy = (vy * 932) >> 10;
        } else {
            vx = (vx * 1008) >> 10;
            vy = (vy * 1008) >> 10;
        }

        int dx = (px - lx) >> FP_SHIFT;
        int dy = (py - ly) >> FP_SHIFT;
        accum_dist += (int)ag_isqrt((unsigned)(dx * dx + dy * dy));
        lx = px;
        ly = py;
        if (accum_dist >= 11) {
            accum_dist = 0;
            preview_dots[preview_count].x = (short)(px >> FP_SHIFT);
            preview_dots[preview_count].y = (short)(py >> FP_SHIFT);
            preview_dots[preview_count].bounced = (unsigned char)bounced;
            ++preview_count;
        }

        /* Stop preview on water or cup reach */
        if (hit_water) break;
        int cdx = (px >> FP_SHIFT) - h->cup.x;
        int cdy = (py >> FP_SHIFT) - h->cup.y;
        if (cdx * cdx + cdy * cdy <= (CUP_R_PX + 2) * (CUP_R_PX + 2)) break;
        if ((long long)vx * vx + (long long)vy * vy < 900LL) break;
    }
}

/* --- Hole Loading, Aiming & Putt Execution --- */
static void auto_aim_toward_cup(void) {
    const HoleDef *h = &HOLES[cur_hole];
    int dx = h->cup.x * FP - ball_x;
    int dy = h->cup.y * FP - ball_y;
    aim_deg10 = atan2_deg10(dy, dx);
    aim_has_target = 0;
    preview_dirty = 1;
}

static void load_hole(int hidx) {
    if (hidx < 0) hidx = 0;
    if (hidx >= NUM_HOLES) hidx = NUM_HOLES - 1;
    cur_hole = hidx;
    const HoleDef *h = &HOLES[cur_hole];

    ball_x = h->tee.x * FP;
    ball_y = h->tee.y * FP;
    last_safe_x = ball_x;
    last_safe_y = ball_y;
    ball_vx = 0;
    ball_vy = 0;
    ball_state = BALL_READY;
    state_timer = 0;
    roll_frames = 0;
    slow_frames = 0;

    cur_strokes = 0;
    hole_done = 0;
    course_done = 0;
    bounce_count = 0;
    water_penalties = 0;

    aim_deg10 = h->default_aim;
    aim_power = 58;
    aim_has_target = 0;
    preview_dirty = 1;

    trail_head = 0;
    trail_count = 0;
    for (int i = 0; i < MAX_PEGS; ++i) peg_flash[i] = 0;
    clear_particles();
    callout_ticks = 0;

    bake_course_bg(cur_hole);
}

static void reset_full_round(void) {
    for (int i = 0; i < NUM_HOLES; ++i) {
        hole_strokes[i] = 0;
        hole_finished[i] = 0;
    }
    new_course_record = 0;
    load_hole(0);
}

static void execute_putt(void) {
    if (ball_state != BALL_READY || hole_done || course_done) return;
    last_safe_x = ball_x;
    last_safe_y = ball_y;
    int spd = (aim_power * V_MAX) / 100;
    if (spd < 60) spd = 60;
    ball_vx = (cos1024_deg10(aim_deg10) * spd) >> 10;
    ball_vy = (sin1024_deg10(aim_deg10) * spd) >> 10;
    ball_state = BALL_ROLLING;
    roll_frames = 0;
    slow_frames = 0;
    ++cur_strokes;
    aim_has_target = 0;
    preview_count = 0;
    sfx_putt(aim_power);
    spawn_impact_sparks(ball_x, ball_y, 0xe2e8f0u, 5);
}

static void finish_current_hole(void) {
    const HoleDef *h = &HOLES[cur_hole];
    hole_done = 1;
    hole_strokes[cur_hole] = cur_strokes;
    hole_finished[cur_hole] = 1;

    int diff = cur_strokes - h->par;
    int is_hio = (cur_strokes == 1);
    const char *title = "PAR";
    unsigned col = 0x38bdf8u;
    int burst = 22;
    int gold = 0;

    if (is_hio) {
        title = "HOLE IN ONE!";
        col = 0xfacc15u;
        burst = 72;
        gold = 1;
    } else if (diff <= -3) {
        title = "ALBATROSS!";
        col = 0xfacc15u;
        burst = 64;
        gold = 1;
    } else if (diff == -2) {
        title = "EAGLE!";
        col = 0xfacc15u;
        burst = 54;
        gold = 1;
    } else if (diff == -1) {
        title = "BIRDIE!";
        col = 0x22c55eu;
        burst = 40;
        gold = 0;
    } else if (diff == 0) {
        title = "PAR!";
        col = 0x38bdf8u;
        burst = 24;
    } else if (diff == 1) {
        title = "BOGEY (+1)";
        col = 0xf59e0bu;
        burst = 10;
    } else if (diff == 2) {
        title = "DOUBLE BOGEY";
        col = 0xf97316u;
        burst = 6;
    } else {
        title = "OVER PAR";
        col = 0xef4444u;
        burst = 4;
    }

    char sub[48];
    sub[0] = 0;
    str_cat(sub, (int)sizeof(sub), "HOLE ");
    str_cat_int(sub, (int)sizeof(sub), cur_hole + 1);
    str_cat(sub, (int)sizeof(sub), ": ");
    str_cat_int(sub, (int)sizeof(sub), cur_strokes);
    str_cat(sub, (int)sizeof(sub), cur_strokes == 1 ? " STROKE (PAR " : " STROKES (PAR ");
    str_cat_int(sub, (int)sizeof(sub), h->par);
    str_cat(sub, (int)sizeof(sub), ")");

    set_callout(title, sub, col, 240);
    spawn_celebration_burst(h->cup.x * FP, h->cup.y * FP, burst, gold);
    sfx_cup(diff, is_hio);

    /* Update persistent per-hole and full 9-hole best records */
    int improved = 0;
    if (best_hole[cur_hole] == 0 || cur_strokes < best_hole[cur_hole]) {
        best_hole[cur_hole] = cur_strokes;
        improved = 1;
    }
    int done_cnt = 0;
    int tot = total_played_strokes((int *)0, &done_cnt);
    if (done_cnt == NUM_HOLES) {
        if (best_course_total == 0 || tot < best_course_total) {
            best_course_total = tot;
            new_course_record = 1;
            improved = 1;
        }
    }
    if (improved && !headless_mode) {
        (void)save_scores();
    }
}

static void advance_after_hole(void) {
    if (cur_hole + 1 < NUM_HOLES) {
        load_hole(cur_hole + 1);
    } else {
        int done_cnt = 0;
        (void)total_played_strokes((int *)0, &done_cnt);
        if (done_cnt == NUM_HOLES) {
            course_done = 1;
            hole_done = 0;
            spawn_celebration_burst((COURSE_W / 2) * FP, (COURSE_H / 2) * FP, 60, 1);
        } else {
            /* Find first unplayed hole */
            for (int i = 0; i < NUM_HOLES; ++i) {
                if (!hole_finished[i]) { load_hole(i); return; }
            }
            course_done = 1;
            hole_done = 0;
        }
    }
}

/* --- Main 60 FPS Fixed-Point Physics Step --- */
static void step_physics(void) {
    const HoleDef *h = &HOLES[cur_hole];
    ++sim_tick;
    if (toast_ticks > 0) --toast_ticks;
    if (callout_ticks > 0) --callout_ticks;
    for (int i = 0; i < h->n_pegs; ++i) {
        if (peg_flash[i] > 0) --peg_flash[i];
    }
    update_particles();

    /* Age rolling trail */
    for (int i = 0; i < trail_count; ++i) {
        if (trail[i].age < 40) trail[i].age++;
    }

    if (ball_state == BALL_SINKING) {
        /* Smoothly spiral ball into cup center */
        int tx = h->cup.x * FP;
        int ty = h->cup.y * FP;
        ball_x += (tx - ball_x) / 3;
        ball_y += (ty - ball_y) / 3;
        ++state_timer;
        if (state_timer >= 16) {
            ball_x = tx;
            ball_y = ty;
            ball_vx = 0;
            ball_vy = 0;
            ball_state = BALL_READY;
            finish_current_hole();
        }
        return;
    }

    if (ball_state == BALL_SPLASH) {
        ++state_timer;
        if (state_timer >= 34) {
            ball_x = last_safe_x;
            ball_y = last_safe_y;
            ball_vx = 0;
            ball_vy = 0;
            ball_state = BALL_READY;
            auto_aim_toward_cup();
        }
        return;
    }

    if (ball_state != BALL_ROLLING) {
        if (preview_dirty) compute_aim_preview();
        return;
    }

    ++roll_frames;

    /* Record ball trail dot every 2 frames */
    if ((roll_frames & 1) == 0) {
        int idx = trail_head % MAX_TRAIL;
        trail[idx].x = (short)(ball_x >> FP_SHIFT);
        trail[idx].y = (short)(ball_y >> FP_SHIFT);
        trail[idx].age = 0;
        int sax = 0, say = 0;
        if (ball_in_sand(h, ball_x, ball_y)) trail[idx].surface = 1;
        else if (ball_slope_accel(h, ball_x, ball_y, &sax, &say)) trail[idx].surface = 2;
        else trail[idx].surface = 0;
        trail_head = (trail_head + 1) % MAX_TRAIL;
        if (trail_count < MAX_TRAIL) ++trail_count;
    }

    int base_sub = (sim_tick - 1) * SUBSTEPS;
    int max_impact = 0;
    int hit_peg_any = 0;
    int on_slope_any = 0;

    for (int sub = 0; sub < SUBSTEPS; ++sub) {
        int sax = 0, say = 0;
        if (ball_slope_accel(h, ball_x, ball_y, &sax, &say)) {
            on_slope_any = 1;
            ball_vx += sax / SUBSTEPS;
            ball_vy += say / SUBSTEPS;
        }

        ball_x += ball_vx / SUBSTEPS;
        ball_y += ball_vy / SUBSTEPS;

        /* 1. Check Water Hazard */
        if (ball_in_water(h, ball_x, ball_y)) {
            ++cur_strokes;
            ++water_penalties;
            ball_vx = 0;
            ball_vy = 0;
            ball_state = BALL_SPLASH;
            state_timer = 0;
            spawn_water_splash(ball_x, ball_y);
            sfx_water();
            set_callout("WATER HAZARD!", "+1 PENALTY STROKE", 0x38bdf8u, 52);
            return;
        }

        /* 2. Check Cup Rim Gravity, Capture Velocity Threshold & Lip-Out */
        {
            int cdx = ball_x - h->cup.x * FP;
            int cdy = ball_y - h->cup.y * FP;
            long long cd2 = (long long)cdx * cdx + (long long)cdy * cdy;
            long long rim_r = (long long)(CUP_R + 512);
            if (cd2 < rim_r * rim_r) {
                long long spd2 = (long long)ball_vx * ball_vx + (long long)ball_vy * ball_vy;
                long long spd = (long long)isqrt64((unsigned long long)spd2);
                long long cap_r = (long long)(CUP_R - 200);
                if (cd2 < cap_r * cap_r) {
                    if (spd <= (long long)CUP_CAPTURE_SPD) {
                        ball_state = BALL_SINKING;
                        state_timer = 0;
                        ball_vx = 0;
                        ball_vy = 0;
                        return;
                    } else {
                        /* Too fast: lip-out slight deflection & damping */
                        ball_vx = (ball_vx * 980) >> 10;
                        ball_vy = (ball_vy * 980) >> 10;
                    }
                } else if (spd < 1150LL && cd2 > 64LL) {
                    /* Gentle cup-edge rim pull */
                    long long d = (long long)isqrt64((unsigned long long)cd2);
                    ball_vx -= (int)(((long long)cdx * 16LL) / d);
                    ball_vy -= (int)(((long long)cdy * 16LL) / d);
                }
            }
        }

        /* 3. Collide Outer Fairway Perimeter Walls */
        for (int i = 0; i < h->n_poly; ++i) {
            int j = (i + 1) % h->n_poly;
            int imp = 0;
            if (collide_capsule(&ball_x, &ball_y, &ball_vx, &ball_vy,
                                h->poly[i].x * FP, h->poly[i].y * FP,
                                h->poly[j].x * FP, h->poly[j].y * FP,
                                0, 0, WALL_R, REST_WALL, &imp)) {
                ++bounce_count;
                if (imp > max_impact) max_impact = imp;
            }
        }

        /* 4. Collide Internal Baffle Walls */
        for (int i = 0; i < h->n_walls; ++i) {
            int imp = 0;
            if (collide_capsule(&ball_x, &ball_y, &ball_vx, &ball_vy,
                                h->walls[i].x0 * FP, h->walls[i].y0 * FP,
                                h->walls[i].x1 * FP, h->walls[i].y1 * FP,
                                0, 0, WALL_R, REST_WALL, &imp)) {
                ++bounce_count;
                if (imp > max_impact) max_impact = imp;
            }
        }

        /* 5. Collide Rubber Bumper Pegs */
        for (int i = 0; i < h->n_pegs; ++i) {
            int cx = h->pegs[i].x * FP, cy = h->pegs[i].y * FP;
            int imp = 0;
            if (collide_capsule(&ball_x, &ball_y, &ball_vx, &ball_vy,
                                cx, cy, cx, cy,
                                0, 0, h->pegs[i].r * FP, REST_PEG, &imp)) {
                ++bounce_count;
                peg_flash[i] = 10;
                hit_peg_any = 1;
                if (imp > max_impact) max_impact = imp;
            }
        }

        /* 6. Collide Moving Bumper Gates (with exact gate velocity) */
        for (int i = 0; i < h->n_gates; ++i) {
            const GateDef *g = &h->gates[i];
            int pcx, pcy, ccx, ccy;
            gate_center_fp(g, base_sub + sub, &pcx, &pcy);
            gate_center_fp(g, base_sub + sub + 1, &ccx, &ccy);
            int gvx = (ccx - pcx) * SUBSTEPS;
            int gvy = (ccy - pcy) * SUBSTEPS;
            int hx = g->hx * FP, hy = g->hy * FP;
            int imp = 0;
            if (collide_capsule(&ball_x, &ball_y, &ball_vx, &ball_vy,
                                ccx - hx, ccy - hy, ccx + hx, ccy + hy,
                                gvx, gvy, WALL_R, REST_GATE, &imp)) {
                ++bounce_count;
                if (imp > max_impact) max_impact = imp;
            }
        }

        /* Safety clamp inside course viewport */
        int min_x = 12 * FP, max_x = (COURSE_W - 12) * FP;
        int min_y = 12 * FP, max_y = (COURSE_H - 12) * FP;
        if (ball_x < min_x) { ball_x = min_x; if (ball_vx < 0) ball_vx = -ball_vx; }
        if (ball_x > max_x) { ball_x = max_x; if (ball_vx > 0) ball_vx = -ball_vx; }
        if (ball_y < min_y) { ball_y = min_y; if (ball_vy < 0) ball_vy = -ball_vy; }
        if (ball_y > max_y) { ball_y = max_y; if (ball_vy > 0) ball_vy = -ball_vy; }
    }

    if (max_impact > 180) {
        sfx_wall(max_impact, hit_peg_any);
        spawn_impact_sparks(ball_x, ball_y, hit_peg_any ? 0xfef08au : 0xd4a448u, 4);
    }

    /* Per-frame Surface Friction (Sand Trap vs Lush Fairway) */
    int in_sand = ball_in_sand(h, ball_x, ball_y);
    int drag_mul = in_sand ? 932 : 1008;
    int lin_drag = in_sand ? 10 : 2;
    ball_vx = (ball_vx * drag_mul) >> 10;
    ball_vy = (ball_vy * drag_mul) >> 10;

    long long spd2 = (long long)ball_vx * ball_vx + (long long)ball_vy * ball_vy;
    long long spd = (long long)isqrt64((unsigned long long)spd2);
    if (spd > (long long)lin_drag) {
        long long nspd = spd - (long long)lin_drag;
        ball_vx = (int)(((long long)ball_vx * nspd) / spd);
        ball_vy = (int)(((long long)ball_vy * nspd) / spd);
        spd = nspd;
    } else {
        ball_vx = 0;
        ball_vy = 0;
        spd = 0;
    }

    if (in_sand && spd > 90 && (roll_frames % 3) == 0) {
        spawn_sand_puff(ball_x, ball_y);
    }

    /* Check settle-at-rest condition (handles slopes & wall-pinned safety) */
    if (spd <= 24LL) ++slow_frames;
    else slow_frames = 0;

    if ((spd <= (long long)STOP_SPD && !on_slope_any) ||
        slow_frames >= 28 || roll_frames >= 720) {
        /* If ball stopped right on the lip of the cup, drop it in! */
        int cdx = ball_x - h->cup.x * FP;
        int cdy = ball_y - h->cup.y * FP;
        if ((long long)cdx * cdx + (long long)cdy * cdy <= (long long)CUP_R * CUP_R) {
            ball_state = BALL_SINKING;
            state_timer = 0;
            ball_vx = 0;
            ball_vy = 0;
            return;
        }
        ball_vx = 0;
        ball_vy = 0;
        ball_state = BALL_READY;
        last_safe_x = ball_x;
        last_safe_y = ball_y;
        auto_aim_toward_cup();
    }
}

/* --- Dynamic Course Rendering --- */
static void blit_course_bg(void) {
    for (int y = 0; y < COURSE_H; ++y) {
        unsigned *dst = ag_fb + (COURSE_Y + y) * AG_W + COURSE_X;
        const unsigned *src = course_bg + y * COURSE_W;
        for (int x = 0; x < COURSE_W; ++x) dst[x] = src[x];
    }
}

static void draw_water_shimmer(const HoleDef *h) {
    for (int i = 0; i < h->n_waters; ++i) {
        const EllipseZone *e = &h->waters[i];
        int rx = e->rx, ry = e->ry;
        for (int k = 0; k < 7; ++k) {
            int phase = (sim_tick + k * 23 + i * 41) % 120;
            int dy = -ry + 6 + ((k * (ry * 2 - 12)) / 6);
            int span_x = (int)ag_isqrt((unsigned)ag_max(1, (rx * rx) - (rx * rx * dy * dy) / ag_max(1, ry * ry)));
            if (span_x < 10) continue;
            int dx = ((phase * (span_x * 2 - 14)) / 120) - (span_x - 7);
            int wx = COURSE_X + e->cx + dx;
            int wy = COURSE_Y + e->cy + dy;
            int len = 7 + (k & 3);
            unsigned col = (k & 1) ? 0xbae6fdu : 0x7dd3fcu;
            int alpha = 85 + (ag_sin256((sim_tick * 4 + k * 55) % 360) / 5);
            for (int s = 0; s < len; ++s) {
                ag_px_a(wx + s, wy, col, alpha);
            }
        }
    }
}

static void draw_slope_arrows(const HoleDef *h) {
    for (int i = 0; i < h->n_slopes; ++i) {
        const SlopeZone *s = &h->slopes[i];
        /* Compute unit direction (ux, uy) in Q8 from (ax, ay) */
        int alen = (int)ag_isqrt((unsigned)(s->ax * s->ax + s->ay * s->ay));
        if (alen <= 0) continue;
        int ux = (s->ax * 256) / alen;
        int uy = (s->ay * 256) / alen;
        int px = -uy;
        int py = ux;

        /* Draw 3 scrolling chevron arrows centered in the slope rect */
        int cx0 = COURSE_X + s->x + s->w / 2;
        int cy0 = COURSE_Y + s->y + s->h / 2;
        int span = (ag_abs(ux) > ag_abs(uy)) ? (s->w - 16) : (s->h - 16);
        if (span < 18) span = 18;
        int scroll = (sim_tick * 2) % 24;

        for (int k = -1; k <= 1; ++k) {
            int off = k * 20 + scroll - 12;
            if (ag_abs(off) > span / 2) continue;
            int bx = cx0 + ((ux * off) >> 8);
            int by = cy0 + ((uy * off) >> 8);
            int tip_x = bx + ((ux * 5) >> 8);
            int tip_y = by + ((uy * 5) >> 8);
            int l_x = bx - ((ux * 3) >> 8) + ((px * 6) >> 8);
            int l_y = by - ((uy * 3) >> 8) + ((py * 6) >> 8);
            int r_x = bx - ((ux * 3) >> 8) - ((px * 6) >> 8);
            int r_y = by - ((uy * 3) >> 8) - ((py * 6) >> 8);
            int fade = 210 - (ag_abs(off) * 220) / ag_max(span, 1);
            if (fade < 70) fade = 70;
            unsigned col = ag_blend(0x1f8f45u, 0xd9f99du, fade);
            ag_line(l_x, l_y, tip_x, tip_y, col);
            ag_line(r_x, r_y, tip_x, tip_y, col);
            ag_line(l_x + 1, l_y, tip_x + 1, tip_y, col);
            ag_line(r_x + 1, r_y, tip_x + 1, tip_y, col);
        }
    }
}

static void draw_bumper_pegs(const HoleDef *h) {
    for (int i = 0; i < h->n_pegs; ++i) {
        int cx = COURSE_X + h->pegs[i].x;
        int cy = COURSE_Y + h->pegs[i].y;
        int r = h->pegs[i].r;
        /* Drop shadow */
        ag_fill_circle(cx + 2, cy + 2, r, 0x0b2a17u);
        if (peg_flash[i] > 0) {
            ag_fill_circle(cx, cy, r, 0xffffffu);
            ag_fill_circle(cx, cy, ag_max(1, r - 2), 0xfef08au);
        } else {
            ag_fill_circle(cx, cy, r, 0x991b1bu);
            ag_fill_circle(cx, cy, ag_max(1, r - 1), 0xef4444u);
            ag_fill_circle(cx, cy, ag_max(1, r - 3), 0xfacc15u);
            ag_fill_circle(cx - 2, cy - 2, ag_max(1, r / 3), 0xfef9c3u);
        }
    }
}

static void draw_moving_gates(const HoleDef *h) {
    int cur_sub = sim_tick * SUBSTEPS;
    for (int i = 0; i < h->n_gates; ++i) {
        const GateDef *g = &h->gates[i];
        int ccx_fp, ccy_fp;
        gate_center_fp(g, cur_sub, &ccx_fp, &ccy_fp);
        int cx = COURSE_X + (ccx_fp >> FP_SHIFT);
        int cy = COURSE_Y + (ccy_fp >> FP_SHIFT);
        int x0 = cx - g->hx, y0 = cy - g->hy;
        int x1 = cx + g->hx, y1 = cy + g->hy;

        /* Shadow */
        ag_thick_line(x0 + 2, y0 + 3, x1 + 2, y1 + 3, WALL_R_PX, 0x092414u);
        /* Dark metal casing */
        ag_thick_line(x0, y0, x1, y1, WALL_R_PX, 0x334155u);
        /* Crimson & ivory hazard core */
        ag_thick_line(x0, y0, x1, y1, WALL_R_PX - 1, 0xdc2626u);
        /* Center ivory stripe */
        int mx0 = cx - g->hx / 3, my0 = cy - g->hy / 3;
        int mx1 = cx + g->hx / 3, my1 = cy + g->hy / 3;
        ag_thick_line(mx0, my0, mx1, my1, WALL_R_PX - 1, 0xf8fafcu);
        /* Brass caps */
        ag_fill_circle(x0, y0, WALL_R_PX - 1, 0xfacc15u);
        ag_fill_circle(x1, y1, WALL_R_PX - 1, 0xfacc15u);
    }
}

static void draw_ball_trail(void) {
    for (int i = 0; i < trail_count; ++i) {
        int age = trail[i].age;
        if (age >= 36) continue;
        int alpha = ((36 - age) * 120) / 36;
        unsigned col = 0xffffffu;
        if (trail[i].surface == 1) col = 0xf4dc98u;
        else if (trail[i].surface == 2) col = 0xa7f3d0u;
        int sx = COURSE_X + trail[i].x;
        int sy = COURSE_Y + trail[i].y;
        ag_px_a(sx, sy, col, alpha);
        ag_px_a(sx + 1, sy, col, alpha / 2);
        ag_px_a(sx, sy + 1, col, alpha / 2);
    }
}

static void draw_aim_guide(void) {
    if (ball_state != BALL_READY || hole_done || course_done) return;

    int bx = COURSE_X + (ball_x >> FP_SHIFT);
    int by = COURSE_Y + (ball_y >> FP_SHIFT);

    /* Subtle aiming ring around the ball */
    ag_circle(bx, by, BALL_R_PX + 5, 0x86efacu);

    /* Dotted preview trajectory line from real physics ghost simulation */
    for (int i = 0; i < preview_count; ++i) {
        int sx = COURSE_X + preview_dots[i].x;
        int sy = COURSE_Y + preview_dots[i].y;
        int r = (i < 6) ? 2 : 1;
        unsigned col = preview_dots[i].bounced ? 0xfacc15u : 0xf8fafcu;
        int alpha = 235 - (i * 12);
        if (alpha < 70) alpha = 70;
        if (r == 2) {
            ag_px_a(sx, sy, col, alpha);
            ag_px_a(sx + 1, sy, col, alpha);
            ag_px_a(sx - 1, sy, col, alpha);
            ag_px_a(sx, sy + 1, col, alpha);
            ag_px_a(sx, sy - 1, col, alpha);
        } else {
            ag_px_a(sx, sy, col, alpha);
            ag_px_a(sx + 1, sy, col, alpha / 2);
        }
    }

    /* Power vector line & glowing reticle */
    int len = 16 + (aim_power * 78) / 100;
    int tx = bx + ((cos1024_deg10(aim_deg10) * len) >> 10);
    int ty = by + ((sin1024_deg10(aim_deg10) * len) >> 10);
    tx = ag_clamp(tx, COURSE_X + 4, COURSE_X + COURSE_W - 5);
    ty = ag_clamp(ty, COURSE_Y + 4, COURSE_Y + COURSE_H - 5);

    unsigned pcol = (aim_power < 45) ? 0x4ade80u :
                    (aim_power < 78) ? 0xfacc15u : 0xf97316u;
    ag_circle(tx, ty, 5, pcol);
    ag_px(tx, ty, 0xffffffu);
    ag_line(tx - 7, ty, tx - 3, ty, pcol);
    ag_line(tx + 3, ty, tx + 7, ty, pcol);
    ag_line(tx, ty - 7, tx, ty - 3, pcol);
    ag_line(tx, ty + 3, tx, ty + 7, pcol);
}

static void draw_golf_ball(void) {
    if (ball_state == BALL_SPLASH) return;
    int bx = COURSE_X + (ball_x >> FP_SHIFT);
    int by = COURSE_Y + (ball_y >> FP_SHIFT);
    int r = BALL_R_PX;
    if (ball_state == BALL_SINKING) {
        r = BALL_R_PX - (state_timer / 4);
        if (r < 1) return;
    }

    /* Soft shadow */
    if (ball_state != BALL_SINKING) {
        ag_fill_circle(bx + 2, by + 2, r, 0x0b351bu);
    }
    /* Shaded 3D white dimpled golf ball */
    ag_fill_circle(bx, by, r, 0x94a3b8u);
    if (r >= 2) ag_fill_circle(bx, by, r - 1, 0xe2e8f0u);
    if (r >= 3) ag_fill_circle(bx - 1, by - 1, r - 2, 0xffffffu);
    ag_px(bx - 1, by - 1, 0xffffffu);
}

static void draw_cup_flag(const HoleDef *h) {
    int cx = COURSE_X + h->cup.x;
    int cy = COURSE_Y + h->cup.y;

    /* Lift flag gracefully when ball approaches or sinks into cup */
    int lift = 0;
    int bdx = (ball_x >> FP_SHIFT) - h->cup.x;
    int bdy = (ball_y >> FP_SHIFT) - h->cup.y;
    int d2 = bdx * bdx + bdy * bdy;
    if (ball_state == BALL_SINKING || hole_done) lift = 10;
    else if (d2 < 24 * 24) lift = 6;

    int base_y = cy - lift;
    int pole_h = 30;
    int top_y = base_y - pole_h;

    /* Diagonal ground shadow of flag pole */
    ag_line(cx + 1, cy, cx + 16, cy - 8, 0x104724u);

    /* Slender metallic flag pole */
    ag_rect(cx, top_y, 2, pole_h, 0xe2e8f0u);
    ag_rect(cx + 1, top_y, 1, pole_h, 0x94a3b8u);
    /* Brass finial tip */
    ag_fill_circle(cx, top_y, 2, 0xfacc15u);

    /* Fluttering animated pennant flag (travelling sine wave!) */
    int flag_w = 20;
    int flag_h = 12;
    for (int i = 0; i < flag_w; ++i) {
        int wave = (ag_sin256((sim_tick * 9 - i * 16) % 360) * (i + 3)) / 780;
        int taper = (i * (flag_h / 2)) / flag_w;
        int y0 = top_y + 1 + wave + (taper / 2);
        int y1 = top_y + flag_h - (taper / 2) + wave;
        unsigned col = (i < 11) ? 0xef4444u : 0xdc2626u;
        if (wave > 0) col = ag_blend(col, 0xfca5a5u, 70);
        else if (wave < 0) col = ag_blend(col, 0x991b1bu, 70);
        for (int y = y0; y <= y1; ++y) {
            ag_px(cx + 2 + i, y, col);
        }
        /* Crisp golden hem on top edge */
        ag_px(cx + 2 + i, y0, 0xfacc15u);
    }

    /* Hole number printed on flag */
    char num = (char)('1' + cur_hole);
    int w_mid = (ag_sin256((sim_tick * 9 - 80) % 360) * 8) / 780;
    ag_char(cx + 5, top_y + 3 + w_mid, num, 0xffffffu, 1);
}

static void draw_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        const Particle *p = &particles[i];
        if (p->life <= 0) continue;
        int sx = COURSE_X + (p->x >> FP_SHIFT);
        int sy = COURSE_Y + (p->y >> FP_SHIFT);
        int alpha = (p->life * 255) / ag_max(1, p->max_life);
        if (p->kind == PK_RING) {
            int rad = 4 + ((p->max_life - p->life) * 24) / ag_max(1, p->max_life);
            ag_circle(sx, sy, rad, ag_blend(0x1f8f45u, p->color, alpha));
        } else if (p->kind == PK_SPARK) {
            ag_px_a(sx, sy, 0xffffffu, alpha);
            ag_px_a(sx - 1, sy, p->color, alpha);
            ag_px_a(sx + 1, sy, p->color, alpha);
            ag_px_a(sx, sy - 1, p->color, alpha);
            ag_px_a(sx, sy + 1, p->color, alpha);
        } else {
            ag_rect_a(sx - p->size / 2, sy - p->size / 2, p->size, p->size, p->color, alpha);
        }
    }
}

/* --- Overlays (Hole Complete Banner, Callouts & 9-Hole Championship Summary) --- */
static void draw_course_overlays(void) {
    if (course_done) {
        int ox = COURSE_X + 54, oy = COURSE_Y + 34, ow = 360, oh = 242;
        ag_rect_a(COURSE_X, COURSE_Y, COURSE_W, COURSE_H, 0x050911u, 155);
        ag_panel(ox, oy, ow, oh, 0x111927u, 0xfacc15u);
        ag_grad_h(ox + 1, oy + 1, ow - 2, 24, 0x164e34u, 0x1e3a5fu);
        ag_text_s(ox + 72, oy + 6, "9-HOLE COURSE COMPLETE!", 0xfacc15u, 1);

        int tot_par = total_course_par();
        int tot_st = total_played_strokes((int *)0, (int *)0);
        int diff = tot_st - tot_par;
        char rbuf[16];
        format_rel_par(rbuf, (int)sizeof(rbuf), diff);

        char line[64];
        line[0] = 0;
        str_cat(line, (int)sizeof(line), "FINAL SCORE: ");
        str_cat_int(line, (int)sizeof(line), tot_st);
        str_cat(line, (int)sizeof(line), "  (PAR ");
        str_cat_int(line, (int)sizeof(line), tot_par);
        str_cat(line, (int)sizeof(line), ", ");
        str_cat(line, (int)sizeof(line), rbuf);
        str_cat(line, (int)sizeof(line), ")");
        ag_text(ox + 58, oy + 36, line, diff <= 0 ? 0x4ade80u : 0xf8fafcu);

        if (new_course_record) {
            ag_panel(ox + 92, oy + 52, 176, 16, 0x3b2f0au, 0xfacc15u);
            ag_text(ox + 104, oy + 56, "NEW COURSE BEST RECORD!", 0xfef08au);
        }

        /* Compact 9-hole breakdown table */
        int ty = oy + 76;
        ag_text(ox + 18, ty, "HOLE  1   2   3   4   5   6   7   8   9  TOT", AG_MUTED);
        ag_rect(ox + 14, ty + 10, ow - 28, 1, AG_BORDER);
        ag_text(ox + 18, ty + 16, "PAR", AG_MUTED);
        ag_text(ox + 18, ty + 30, "STR", AG_TEXT);
        ag_text(ox + 18, ty + 44, "BST", 0xfacc15u);

        for (int i = 0; i < NUM_HOLES; ++i) {
            int cx = ox + 54 + i * 24;
            ag_text_int(cx, ty + 16, HOLES[i].par, AG_MUTED);
            unsigned sc = (hole_strokes[i] < HOLES[i].par) ? 0x4ade80u :
                          (hole_strokes[i] == HOLES[i].par) ? 0xf8fafcu : 0xf59e0bu;
            ag_text_int(cx, ty + 30, hole_strokes[i], sc);
            if (best_hole[i] > 0) ag_text_int(cx, ty + 44, best_hole[i], 0xfacc15u);
            else ag_text(cx, ty + 44, "-", AG_MUTED);
        }
        ag_text_int(ox + 270, ty + 16, tot_par, AG_MUTED);
        ag_text_int(ox + 270, ty + 30, tot_st, 0x38bdf8u);
        if (best_course_total > 0) ag_text_int(ox + 270, ty + 44, best_course_total, 0xfacc15u);
        else ag_text(ox + 270, ty + 44, "--", AG_MUTED);

        /* Rank Badge */
        const char *rank = (diff <= -5) ? "TOUR CHAMPION" :
                           (diff <= -2) ? "PRO GOLFER" :
                           (diff <= 0)  ? "PAR MASTER" :
                           (diff <= 4)  ? "CLUB REGULAR" : "WEEKEND PUTTER";
        ag_panel(ox + 64, oy + 142, 232, 22, AG_WELL, AG_BORDER2);
        line[0] = 0;
        str_cat(line, (int)sizeof(line), "RANK: ");
        str_cat(line, (int)sizeof(line), rank);
        int rw = ag_slen(line) * 6;
        ag_text(ox + (ow - rw) / 2, oy + 149, line, 0x38bdf8u);

        ag_text(ox + 34, oy + 178, "Scores saved to /home/user/vibegolf.scores", AG_MUTED);

        /* Action Buttons */
        ag_button(ox + 44, oy + 198, 126, 26, "PLAY AGAIN (SPACE)", 1, 0x22c55eu, 0, 0, 0);
        ag_button(ox + 188, oy + 198, 126, 26, "SAVE BMP (E)", 0, 0x38bdf8u, 0, 0, 0);
        return;
    }

    if (hole_done) {
        int bx = COURSE_X + 104, by = COURSE_Y + 98, bw = 260, bh = 104;
        ag_rect_a(bx - 3, by - 3, bw + 6, bh + 6, 0x050911u, 150);
        ag_panel(bx, by, bw, bh, 0x111927u, callout_col);
        ag_rect(bx + 1, by + 1, bw - 2, 3, callout_col);

        int tw = ag_slen(callout_title) * 12;
        ag_text_s(bx + (bw - tw) / 2, by + 16, callout_title, callout_col, 2);

        int sw = ag_slen(callout_sub) * 6;
        ag_text(bx + (bw - sw) / 2, by + 40, callout_sub, AG_TEXT);

        const char *btn_lbl = (cur_hole + 1 < NUM_HOLES) ? "NEXT HOLE (SPACE)" : "VIEW SUMMARY (SPACE)";
        ag_button(bx + 44, by + 60, 172, 24, btn_lbl, 1, 0x22c55eu, 0, 0, 0);
        ag_text(bx + 70, by + 90, "R: Retry Hole  1-9: Jump", AG_MUTED);
        return;
    }

    /* Transient mid-hole callout (e.g. WATER HAZARD +1) */
    if (callout_ticks > 0) {
        int bw = 200, bh = 38;
        int bx = COURSE_X + (COURSE_W - bw) / 2;
        int by = COURSE_Y + 14;
        ag_rect_a(bx, by, bw, bh, 0x0c1424u, 210);
        ag_frame(bx, by, bw, bh, callout_col);
        int tw = ag_slen(callout_title) * 6;
        int sw = ag_slen(callout_sub) * 6;
        ag_text(bx + (bw - tw) / 2, by + 8, callout_title, callout_col);
        ag_text(bx + (bw - sw) / 2, by + 22, callout_sub, AG_TEXT);
    }
}

/* --- Chrome: Top Bar, 9-Hole Par Scorecard Sidebar & Status Bar --- */
static void draw_topbar(void) {
    const HoleDef *h = &HOLES[cur_hole];
    ag_grad_h(0, 0, AG_W, 24, 0x0f251bu, 0x162438u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, 0x22c55eu);
    ag_text(14, 8, "VIBEGOLF", 0xffffffu);

    char hdr[64];
    hdr[0] = 0;
    str_cat(hdr, (int)sizeof(hdr), "H");
    str_cat_int(hdr, (int)sizeof(hdr), cur_hole + 1);
    str_cat(hdr, (int)sizeof(hdr), "/9 ");
    str_cat(hdr, (int)sizeof(hdr), h->name);
    str_cat(hdr, (int)sizeof(hdr), " (P");
    str_cat_int(hdr, (int)sizeof(hdr), h->par);
    str_cat(hdr, (int)sizeof(hdr), ")");
    ag_text_clip(72, 8, 224, hdr, 0x86efacu);

    /* Interactive top buttons */
    ag_button(302, 4, 38, 16, "PREV", 0, AG_ACCENT, 0, 0, 0);
    ag_button(343, 4, 38, 16, "NEXT", 0, AG_ACCENT, 0, 0, 0);
    ag_button(384, 4, 44, 16, "RETRY", 0, AG_WARN, 0, 0, 0);
    ag_button(431, 4, 34, 16, "BMP", 0, AG_ACCENT, 0, 0, 0);
    ag_button(468, 4, 36, 16, sound_enabled ? "SFX" : "MUTE", sound_enabled, 0x22c55eu, 0, 0, 0);

    /* Live stroke & course total badge */
    int pp = 0, done = 0;
    int st_done = total_played_strokes(&pp, &done);
    char pill[32];
    pill[0] = 0;
    str_cat(pill, (int)sizeof(pill), "STR:");
    str_cat_int(pill, (int)sizeof(pill), cur_strokes);
    str_cat(pill, (int)sizeof(pill), " TOT:");
    if (done > 0) {
        char rb[12];
        format_rel_par(rb, (int)sizeof(rb), st_done - pp);
        str_cat(pill, (int)sizeof(pill), rb);
    } else {
        str_cat(pill, (int)sizeof(pill), "--");
    }
    ag_panel(510, 4, 124, 16, AG_WELL, AG_BORDER);
    ag_text_clip(515, 8, 116, pill, 0xfacc15u);
}

static void draw_sidebar(void) {
    const HoleDef *h = &HOLES[cur_hole];

    /* 1. 9-Hole Par Scorecard Panel (y = 28..166) */
    ag_panel(SIDE_X, 28, SIDE_W, 138, AG_PANEL, AG_BORDER);
    ag_grad_h(SIDE_X + 1, 29, SIDE_W - 2, 13, 0x123023u, 0x1c283cu);
    ag_text(SIDE_X + 6, 32, "9-HOLE SCORECARD", 0x86efacu);
    ag_text(SIDE_X + 120, 32, "P27", 0xfacc15u);

    ag_text(SIDE_X + 10, 44, "H   PAR  STR  +/-  BST", AG_MUTED);
    ag_rect(SIDE_X + 4, 52, SIDE_W - 8, 1, AG_BORDER);

    for (int i = 0; i < NUM_HOLES; ++i) {
        int ry = 54 + i * 11;
        int is_cur = (i == cur_hole);
        if (is_cur) {
            ag_rect(SIDE_X + 2, ry - 1, SIDE_W - 4, 10, 0x1b3a2bu);
            ag_rect(SIDE_X + 2, ry - 1, 2, 10, 0x22c55eu);
        } else if ((i & 1) == 1) {
            ag_rect(SIDE_X + 2, ry - 1, SIDE_W - 4, 10, 0x141b28u);
        }

        if (is_cur) ag_text(SIDE_X + 4, ry, ">", 0x4ade80u);
        ag_text_int(SIDE_X + 10, ry, i + 1, is_cur ? 0xffffffu : AG_TEXT);
        ag_text_int(SIDE_X + 40, ry, HOLES[i].par, AG_MUTED);

        if (hole_finished[i]) {
            int st = hole_strokes[i];
            int df = st - HOLES[i].par;
            unsigned dc = (df <= -2) ? 0xfacc15u :
                          (df == -1) ? 0x4ade80u :
                          (df == 0)  ? 0xe2e8f0u :
                          (df == 1)  ? 0xf59e0bu : 0xf87171u;
            ag_text_int(SIDE_X + 70, ry, st, dc);
            char rb[10];
            format_rel_par(rb, (int)sizeof(rb), df);
            ag_text(SIDE_X + 96, ry, rb, dc);
        } else if (is_cur && cur_strokes > 0) {
            ag_text_int(SIDE_X + 70, ry, cur_strokes, 0x38bdf8u);
            ag_text(SIDE_X + 96, ry, "..", AG_MUTED);
        } else {
            ag_text(SIDE_X + 70, ry, "-", AG_MUTED);
            ag_text(SIDE_X + 96, ry, "-", AG_MUTED);
        }

        /* Best mark per hole on far right */
        if (best_hole[i] > 0) {
            ag_text_int(SIDE_X + 130, ry, best_hole[i], 0xfacc15u);
        } else {
            ag_text(SIDE_X + 130, ry, "-", 0x475569u);
        }
    }

    /* Total row */
    ag_rect(SIDE_X + 4, 153, SIDE_W - 8, 1, AG_BORDER);
    ag_text(SIDE_X + 6, 156, "TOT", 0xfacc15u);
    ag_text_int(SIDE_X + 37, 156, total_course_par(), AG_TEXT);
    int pp = 0, done = 0;
    int st_tot = total_played_strokes(&pp, &done);
    if (done > 0) {
        ag_text_int(SIDE_X + 67, 156, st_tot, 0x38bdf8u);
        char rb[12];
        format_rel_par(rb, (int)sizeof(rb), st_tot - pp);
        unsigned dc = (st_tot < pp) ? 0x4ade80u : (st_tot == pp ? 0xffffffu : 0xf59e0bu);
        ag_text(SIDE_X + 96, 156, rb, dc);
    } else {
        ag_text(SIDE_X + 67, 156, "--", AG_MUTED);
        ag_text(SIDE_X + 96, 156, "--", AG_MUTED);
    }
    if (best_course_total > 0) {
        ag_text_int(SIDE_X + 127, 156, best_course_total, 0xfacc15u);
    } else {
        ag_text(SIDE_X + 127, 156, "--", 0x475569u);
    }

    /* 2. Course Best Record Panel (y = 170..202) */
    ag_panel(SIDE_X, 170, SIDE_W, 32, AG_PANEL, AG_BORDER);
    ag_text(SIDE_X + 6, 175, "COURSE BEST:", AG_MUTED);
    if (best_course_total > 0) {
        char cb[24];
        cb[0] = 0;
        str_cat_int(cb, (int)sizeof(cb), best_course_total);
        str_cat(cb, (int)sizeof(cb), " (");
        char rb[10];
        format_rel_par(rb, (int)sizeof(rb), best_course_total - total_course_par());
        str_cat(cb, (int)sizeof(cb), rb);
        str_cat(cb, (int)sizeof(cb), ")");
        ag_text(SIDE_X + 82, 175, cb, 0xfacc15u);
    } else {
        ag_text(SIDE_X + 82, 175, "NONE YET", AG_MUTED);
    }
    ag_text(SIDE_X + 6, 189, "HOLE BEST  :", AG_MUTED);
    if (best_hole[cur_hole] > 0) {
        ag_text_int(SIDE_X + 82, 189, best_hole[cur_hole], 0x4ade80u);
    } else {
        ag_text(SIDE_X + 82, 189, "--", AG_MUTED);
    }

    /* 3. Aim & Power Meter Panel (y = 206..298) */
    ag_panel(SIDE_X, 206, SIDE_W, 92, AG_PANEL, AG_BORDER);
    ag_text(SIDE_X + 6, 211, "POWER", AG_TEXT);
    {
        char pbuf[12];
        pbuf[0] = 0;
        str_cat_int(pbuf, (int)sizeof(pbuf), aim_power);
        str_cat(pbuf, (int)sizeof(pbuf), "%");
        ag_text(SIDE_X + 124, 211, pbuf, aim_power > 80 ? 0xf97316u : 0x4ade80u);
    }
    /* Power Gauge Bar (clickable: x = SIDE_X+6..SIDE_X+150, y = 221..235) */
    {
        int bx = SIDE_X + 6, by = 221, bw = SIDE_W - 12, bh = 14;
        ag_panel(bx, by, bw, bh, AG_WELL, AG_BORDER);
        int fill_w = (aim_power * (bw - 4)) / 100;
        for (int i = 0; i < fill_w; ++i) {
            int pct = (i * 100) / ag_max(1, bw - 4);
            unsigned c = (pct < 50) ? ag_blend(0x22c55eu, 0xfacc15u, (pct * 255) / 50)
                                    : ag_blend(0xfacc15u, 0xef4444u, ((pct - 50) * 255) / 50);
            ag_rect(bx + 2 + i, by + 2, 1, bh - 4, c);
        }
        /* Tick marks at 25%, 50%, 75% */
        for (int t = 1; t <= 3; ++t) {
            int tx = bx + 2 + ((bw - 4) * t) / 4;
            ag_rect(tx, by + 2, 1, bh - 4, 0x0b0f17u);
        }
    }

    /* Angle Readout + Fine Controls (y = 240..255) */
    {
        char abuf[16];
        abuf[0] = 0;
        str_cat(abuf, (int)sizeof(abuf), "ANG ");
        str_cat_int(abuf, (int)sizeof(abuf), aim_deg10 / 10);
        str_cat(abuf, (int)sizeof(abuf), "d");
        ag_text(SIDE_X + 6, 244, abuf, AG_TEXT);
        ag_button(SIDE_X + 62, 240, 21, 15, "-5", 0, AG_ACCENT, 0, 0, 0);
        ag_button(SIDE_X + 85, 240, 20, 15, "-1", 0, AG_ACCENT, 0, 0, 0);
        ag_button(SIDE_X + 107, 240, 20, 15, "+1", 0, AG_ACCENT, 0, 0, 0);
        ag_button(SIDE_X + 129, 240, 21, 15, "+5", 0, AG_ACCENT, 0, 0, 0);
    }

    /* PUTT! & 1-CLICK Buttons (y = 259..277) */
    {
        int ready = (ball_state == BALL_READY && !hole_done && !course_done);
        ag_button(SIDE_X + 6, 259, 86, 18, "PUTT! (SPC)", ready, 0x22c55eu, 0, 0, 0);
        ag_button(SIDE_X + 96, 259, 54, 18, one_click_putt ? "1-CLK*" : "1-CLK",
                  one_click_putt, 0x38bdf8u, 0, 0, 0);
    }

    /* Current Lie Surface Status */
    {
        int sax = 0, say = 0;
        const char *lie = "FAIRWAY";
        unsigned lc = 0x4ade80u;
        if (ball_state == BALL_SPLASH) { lie = "WATER (+1)"; lc = 0x38bdf8u; }
        else if (ball_state == BALL_SINKING || hole_done) { lie = "IN CUP!"; lc = 0xfacc15u; }
        else if (ball_in_sand(h, ball_x, ball_y)) { lie = "SAND TRAP"; lc = 0xf4dc98u; }
        else if (ball_slope_accel(h, ball_x, ball_y, &sax, &say)) { lie = "SLOPE RAMP"; lc = 0xa7f3d0u; }
        ag_text(SIDE_X + 6, 283, "LIE:", AG_MUTED);
        ag_text(SIDE_X + 34, 283, lie, lc);
    }

    /* 4. Course Hazard Legend (y = 302..338) */
    ag_panel(SIDE_X, 302, SIDE_W, 36, AG_PANEL, AG_BORDER);
    ag_text(SIDE_X + 6, 306, h->tag, 0x38bdf8u);

    ag_rect(SIDE_X + 6, 319, 7, 7, 0xe6c778u);
    ag_text(SIDE_X + 16, 319, "SAND", h->n_sands ? AG_TEXT : AG_MUTED);

    ag_rect(SIDE_X + 46, 319, 7, 7, 0x1d8bb8u);
    ag_text(SIDE_X + 56, 319, "H2O", h->n_waters ? AG_TEXT : AG_MUTED);

    ag_rect(SIDE_X + 80, 319, 7, 7, 0x6ee7b7u);
    ag_text(SIDE_X + 90, 319, "SLP", h->n_slopes ? AG_TEXT : AG_MUTED);

    ag_rect(SIDE_X + 114, 319, 7, 7, 0xdc2626u);
    ag_text(SIDE_X + 124, 319, "GATE", h->n_gates ? AG_TEXT : AG_MUTED);
}

static void draw_bottom_status(void) {
    if (toast_ticks > 0) {
        ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
        ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
        ag_text_clip(8, AG_H - 12, AG_W - 140, toast_msg, toast_col);
        ag_text(AG_W - 120, AG_H - 12, "Q/Esc:Quit M:SFX", AG_TEXT);
        return;
    }
    const char *hint = one_click_putt
        ? "1-CLICK ON: Click course to aim & putt | A/D angle W/S power | 1-9 hole"
        : "Click course to aim, click target or Space to putt | A/D ang W/S pwr";
    ag_statusbar(hint, "Q/Esc:Quit M:SFX");
}

/* --- Master Frame Renderer --- */
static void render_frame(void) {
    const HoleDef *h = &HOLES[cur_hole];
    ag_clear(AG_BG);

    /* Course frame & baked turf */
    ag_frame(COURSE_X - 1, COURSE_Y - 1, COURSE_W + 2, COURSE_H + 2, AG_BORDER2);
    blit_course_bg();

    /* Dynamic course features */
    draw_water_shimmer(h);
    draw_slope_arrows(h);
    draw_moving_gates(h);
    draw_bumper_pegs(h);
    draw_ball_trail();
    draw_aim_guide();
    draw_golf_ball();
    draw_cup_flag(h);
    draw_particles();
    draw_course_overlays();

    /* Studio Chrome */
    draw_topbar();
    draw_sidebar();
    draw_bottom_status();
}

/* --- Input Handling --- */
static void handle_screenshot_action(void) {
    char spath[64];
    long rc = save_screenshot_interactive(spath, (int)sizeof(spath));
    if (rc >= 0) {
        char msg[64];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "SAVED ");
        str_cat(msg, (int)sizeof(msg), spath);
        set_toast(msg, 0x22c55eu, 120);
    } else {
        set_toast("BMP SAVE FAILED", 0xef4444u, 90);
    }
}

static void handle_key(int k) {
    switch (k) {
    case 'q': case 'Q': case 27:
        want_quit = 1;
        break;
    case 'a': case 'j':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_deg10 = wrap_deg10(aim_deg10 - (k == 'j' ? 10 : 30));
            aim_has_target = 0;
            preview_dirty = 1;
        }
        break;
    case 'A':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_deg10 = wrap_deg10(aim_deg10 - 10);
            aim_has_target = 0;
            preview_dirty = 1;
        }
        break;
    case 'd': case 'l':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_deg10 = wrap_deg10(aim_deg10 + (k == 'l' ? 10 : 30));
            aim_has_target = 0;
            preview_dirty = 1;
        }
        break;
    case 'D':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_deg10 = wrap_deg10(aim_deg10 + 10);
            aim_has_target = 0;
            preview_dirty = 1;
        }
        break;
    case 'w': case 'i':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_power = ag_clamp(aim_power + 5, 5, 100);
            preview_dirty = 1;
        }
        break;
    case 'W':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_power = ag_clamp(aim_power + 1, 5, 100);
            preview_dirty = 1;
        }
        break;
    case 's': case 'k':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_power = ag_clamp(aim_power - 5, 5, 100);
            preview_dirty = 1;
        }
        break;
    case 'S':
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            aim_power = ag_clamp(aim_power - 1, 5, 100);
            preview_dirty = 1;
        }
        break;
    case ' ': case '\n': case '\r':
        if (course_done) {
            reset_full_round();
        } else if (hole_done) {
            advance_after_hole();
        } else if (ball_state == BALL_READY) {
            execute_putt();
        }
        break;
    case 'r': case 'R':
        if (course_done) reset_full_round();
        else load_hole(cur_hole);
        break;
    case 'n': case 'N':
        load_hole((cur_hole + 1) % NUM_HOLES);
        break;
    case 'p': case 'P':
        load_hole((cur_hole + NUM_HOLES - 1) % NUM_HOLES);
        break;
    case 'e': case 'E':
        handle_screenshot_action();
        break;
    case 'm': case 'M':
        sound_enabled = !sound_enabled;
        set_toast(sound_enabled ? "SOUND FX: ON" : "SOUND FX: MUTED", AG_ACCENT, 70);
        break;
    case '1': case '2': case '3': case '4': case '5':
    case '6': case '7': case '8': case '9':
        load_hole(k - '1');
        break;
    default:
        break;
    }
}

static void handle_click(int mx, int my) {
    /* 1. Topbar Buttons */
    if (my < 24) {
        if (ag_hit(mx, my, 302, 4, 38, 16)) { load_hole((cur_hole + NUM_HOLES - 1) % NUM_HOLES); return; }
        if (ag_hit(mx, my, 343, 4, 38, 16)) { load_hole((cur_hole + 1) % NUM_HOLES); return; }
        if (ag_hit(mx, my, 384, 4, 44, 16)) {
            if (course_done) reset_full_round();
            else load_hole(cur_hole);
            return;
        }
        if (ag_hit(mx, my, 431, 4, 34, 16)) { handle_screenshot_action(); return; }
        if (ag_hit(mx, my, 468, 4, 36, 16)) {
            sound_enabled = !sound_enabled;
            set_toast(sound_enabled ? "SOUND FX: ON" : "SOUND FX: MUTED", AG_ACCENT, 70);
            return;
        }
        return;
    }

    /* 2. Sidebar Controls */
    if (mx >= SIDE_X) {
        /* Scorecard hole jump rows */
        for (int i = 0; i < NUM_HOLES; ++i) {
            int ry = 53 + i * 11;
            if (ag_hit(mx, my, SIDE_X + 2, ry, SIDE_W - 4, 10)) {
                load_hole(i);
                return;
            }
        }
        /* Power Gauge direct click */
        if (ag_hit(mx, my, SIDE_X + 6, 221, SIDE_W - 12, 14) &&
            ball_state == BALL_READY && !hole_done && !course_done) {
            int rel = mx - (SIDE_X + 8);
            int span = SIDE_W - 16;
            aim_power = ag_clamp((rel * 100) / ag_max(1, span), 5, 100);
            preview_dirty = 1;
            return;
        }
        /* Angle fine nudge buttons */
        if (ball_state == BALL_READY && !hole_done && !course_done) {
            if (ag_hit(mx, my, SIDE_X + 62, 240, 21, 15))  { aim_deg10 = wrap_deg10(aim_deg10 - 50); preview_dirty = 1; return; }
            if (ag_hit(mx, my, SIDE_X + 85, 240, 20, 15))  { aim_deg10 = wrap_deg10(aim_deg10 - 10); preview_dirty = 1; return; }
            if (ag_hit(mx, my, SIDE_X + 107, 240, 20, 15)) { aim_deg10 = wrap_deg10(aim_deg10 + 10); preview_dirty = 1; return; }
            if (ag_hit(mx, my, SIDE_X + 129, 240, 21, 15)) { aim_deg10 = wrap_deg10(aim_deg10 + 50); preview_dirty = 1; return; }
        }
        /* PUTT! button */
        if (ag_hit(mx, my, SIDE_X + 6, 259, 86, 18)) {
            if (course_done) reset_full_round();
            else if (hole_done) advance_after_hole();
            else if (ball_state == BALL_READY) execute_putt();
            return;
        }
        /* 1-CLICK mode toggle */
        if (ag_hit(mx, my, SIDE_X + 96, 259, 54, 18)) {
            one_click_putt = !one_click_putt;
            set_toast(one_click_putt ? "1-CLICK PUTT: ON" : "1-CLICK PUTT: OFF (AIM FIRST)", AG_ACCENT, 80);
            return;
        }
        return;
    }

    /* 3. Playfield Clicks */
    if (!ag_hit(mx, my, COURSE_X, COURSE_Y, COURSE_W, COURSE_H)) return;

    if (course_done) {
        int ox = COURSE_X + 54, oy = COURSE_Y + 34;
        if (ag_hit(mx, my, ox + 188, oy + 198, 126, 26)) {
            handle_screenshot_action();
        } else {
            reset_full_round();
        }
        return;
    }

    if (hole_done) {
        advance_after_hole();
        return;
    }

    if (ball_state != BALL_READY) return;

    int cx = mx - COURSE_X;
    int cy = my - COURSE_Y;
    int bx = ball_x >> FP_SHIFT;
    int by = ball_y >> FP_SHIFT;
    int dx = cx - bx;
    int dy = cy - by;
    int dist = (int)ag_isqrt((unsigned)(dx * dx + dy * dy));

    /* Clicking directly on the ball fires current aim! */
    if (dist <= 11) {
        execute_putt();
        return;
    }

    int new_deg10 = atan2_deg10(dy, dx);
    int new_power = ag_clamp(((dist - 8) * 100) / 110, 8, 100);

    int near_prev = 0;
    if (aim_has_target) {
        int tdx = cx - aim_target_x;
        int tdy = cy - aim_target_y;
        if (tdx * tdx + tdy * tdy <= 18 * 18) near_prev = 1;
    }

    aim_deg10 = new_deg10;
    aim_power = new_power;
    aim_target_x = cx;
    aim_target_y = cy;
    aim_has_target = 1;
    preview_dirty = 1;

    if (one_click_putt || near_prev) {
        execute_putt();
    } else {
        set_toast("AIM SET - CLICK TARGET AGAIN OR PRESS SPACE TO PUTT", 0x4ade80u, 75);
    }
}

/* --- Buffer Allocation & CLI Modes --- */
static int alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!course_bg) {
        course_bg = (unsigned *)vibe_alloc((unsigned)(COURSE_W * COURSE_H * 4));
        if (!course_bg) return -VIBE_ENOMEM;
    }
    if (!fairway_mask) {
        fairway_mask = (unsigned char *)vibe_alloc((unsigned)(COURSE_W * COURSE_H));
        if (!fairway_mask) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_help(void) {
    vibe_print("VibeGolf - 9-Hole 2D Physics Mini-Golf Course (VibeOS)\n");
    vibe_print("Usage: vibegolf [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 9-hole mini-golf game\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Verify wall reflection, friction stop, cup capture & export test BMP\n\n");
    vibe_print("9 Handcrafted Holes (Par 27):\n");
    vibe_print("  1: Meadow Straight (P2)   2: Dogleg Bank (P2)    3: Sandy Pinball (P3)\n");
    vibe_print("  4: Twin Lagoons (P3)      5: Windmill Gate (P3)  6: Cascade Ramp (P3)\n");
    vibe_print("  7: S-Curve Rapids (P4)    8: Split Island (P3)   9: Grand Finale (P4)\n\n");
    vibe_print("Controls:\n");
    vibe_print("  Mouse Click  Click around ball to aim & set power; click target again to putt\n");
    vibe_print("  A / D        Rotate aim left / right (Shift or J/L for fine 1-deg aim)\n");
    vibe_print("  W / S        Adjust power up / down (Shift for fine 1% step)\n");
    vibe_print("  Space/Enter  Putt (or advance to next hole)\n");
    vibe_print("  1-9 / N / P  Jump to hole / Next / Previous hole\n");
    vibe_print("  R            Retry current hole\n");
    vibe_print("  E            Export BMP screenshot to /home/user/vibegolf.bmp\n");
    vibe_print("  M            Toggle sound effects\n");
    vibe_print("  Q / Esc      Quit\n");
}

static int run_self_test(void) {
    headless_mode = 1;
    if (alloc_buffers() < 0) {
        vibe_print("vibegolf: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify all 9 handcrafted holes load & bake cleanly */
    for (int i = 0; i < NUM_HOLES; ++i) {
        if (HOLES[i].par < 2 || HOLES[i].par > 4 || HOLES[i].n_poly < 4) {
            vibe_print("vibegolf: FAIL (hole def)\n");
            return 1;
        }
        load_hole(i);
    }

    /* 2. Verify Wall Reflection Physics (top horizontal wall on Hole 1, y=96) */
    reset_full_round();
    ball_x = 140 * FP;
    ball_y = 128 * FP;
    ball_vx = 900;
    ball_vy = -900;
    ball_state = BALL_ROLLING;
    bounce_count = 0;
    for (int f = 0; f < 60 && bounce_count == 0; ++f) {
        step_physics();
    }
    if (bounce_count < 1 || ball_vy <= 0 || ball_vx <= 0 || ball_y < 96 * FP) {
        vibe_print("vibegolf: FAIL (wall reflection)\n");
        return 1;
    }

    /* 3. Verify Friction Stop Physics (gentle 28% putt settles cleanly on fairway) */
    reset_full_round();
    aim_deg10 = 0;
    aim_power = 28;
    execute_putt();
    for (int f = 0; f < 260 && ball_state == BALL_ROLLING; ++f) {
        step_physics();
    }
    if (ball_state != BALL_READY || ball_vx != 0 || ball_vy != 0 ||
        ball_x <= (HOLES[0].tee.x + 50) * FP || hole_done) {
        vibe_print("vibegolf: FAIL (friction stop)\n");
        return 1;
    }

    /* 4. Verify Sand Trap High Friction & Water Hazard Penalty Reset */
    load_hole(0);
    ball_x = HOLES[0].sands[0].cx * FP;
    ball_y = HOLES[0].sands[0].cy * FP;
    ball_vx = 800;
    ball_vy = 0;
    ball_state = BALL_ROLLING;
    for (int f = 0; f < 26; ++f) step_physics();
    if (ball_vx > 140) {
        vibe_print("vibegolf: FAIL (sand friction)\n");
        return 1;
    }

    load_hole(3); /* Hole 4: Twin Lagoons */
    ball_x = 180 * FP;
    ball_y = 110 * FP;
    last_safe_x = HOLES[3].tee.x * FP;
    last_safe_y = HOLES[3].tee.y * FP;
    ball_vx = 600;
    ball_vy = -400;
    ball_state = BALL_ROLLING;
    cur_strokes = 1;
    for (int f = 0; f < 80; ++f) step_physics();
    if (water_penalties < 1 || cur_strokes < 2 || ball_state != BALL_READY ||
        ball_x != HOLES[3].tee.x * FP) {
        vibe_print("vibegolf: FAIL (water hazard)\n");
        return 1;
    }

    /* 5. Verify Exact Cup Capture Across Hole 1 (Hole-in-One!) */
    reset_full_round();
    aim_deg10 = 0;
    aim_power = 70;
    execute_putt();
    for (int f = 0; f < 260 && !hole_done; ++f) {
        step_physics();
    }
    if (!hole_done || hole_strokes[0] != 1) {
        vibe_print("vibegolf: FAIL (cup capture)\n");
        return 1;
    }

    /* Advance 5 frames so Hole-in-One confetti burst expands vividly for BMP capture */
    for (int f = 0; f < 5; ++f) step_physics();
    render_frame();

    /* Verify non-blank rich framebuffer content */
    int distinct = 0;
    unsigned prev = ag_fb[0];
    for (int i = 1; i < AG_W * AG_H; i += 37) {
        if (ag_fb[i] != prev) { ++distinct; prev = ag_fb[i]; }
    }
    if (distinct < 200) {
        vibe_print("vibegolf: FAIL (render)\n");
        return 1;
    }

    /* 6. Save & Verify /home/user/vibegolf-test.bmp */
    const char *test_bmp = "/home/user/vibegolf-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibegolf: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }
    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibegolf: FAIL (bmp verify)\n");
        return 1;
    }

    /* 7. Verify Score Serialization & Parse Round-Trip */
    int sample_holes[NUM_HOLES] = { 1, 2, 3, 2, 3, 3, 4, 2, 4 };
    char sbuf[384];
    int slen = serialize_scores(sbuf, (int)sizeof(sbuf), 24, sample_holes);
    int parsed_course = 0;
    int parsed_holes[NUM_HOLES];
    for (int i = 0; i < NUM_HOLES; ++i) parsed_holes[i] = 0;
    parse_scores_buf(sbuf, slen, &parsed_course, parsed_holes);
    if (parsed_course != 24 || parsed_holes[0] != 1 || parsed_holes[8] != 4) {
        vibe_print("vibegolf: FAIL (score parse)\n");
        return 1;
    }

    vibe_print("vibegolf: OK\n");
    return 0;
}

/* --- Main Entry Point --- */
int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibegolf: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibegolf: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibegolf: failed to open 640x360 canvas\n");
        return 1;
    }

    load_scores();
    reset_full_round();

    while (!want_quit) {
        unsigned long t0 = (unsigned long)vibe_clock_ms();

        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            handle_key((int)k);
            if (want_quit) return 0;
        }

        /* 2. Drain canvas click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) return 0;
            if (clk == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            handle_click(mx, my);
        }

        /* 3. Step 60 FPS physics & render frame */
        step_physics();
        render_frame();

        /* 4. Present framebuffer (exit cleanly on window close / Esc) */
        if (ag_present() < 0) return 0;

        /* 5. Pace to ~60 FPS (16ms frame target) */
        unsigned long dt = (unsigned long)vibe_clock_ms() - t0;
        if (dt < 16ul) vibe_sleep((unsigned)(16ul - dt));
        else vibe_sleep(1u);
    }

    return 0;
}
