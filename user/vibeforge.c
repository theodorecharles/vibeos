/* VibeForge — 6-Mode Artificial Life, Cellular Automata & Boids Flocking Lab
 * Native x86-64 ELF64 graphical application for VibeOS (640x360, pure integer math).
 *
 * 6 Real-Time Interactive Simulations:
 *   1. Game of Life / HighLife  (220x154 toroidal age-colored grid + presets)
 *   2. Langton's Ant Colony     (4 colored ants building emergent highways)
 *   3. Brian's Brain            (3-state Firing / Refractory / Ready neural waves)
 *   4. Wireworld Electronics    (110x77 working digital clocks + XOR gates + diodes)
 *   5. Reaction-Diffusion       (Q14 fixed-point Gray-Scott coral/spots/stripes)
 *   6. Boids Flocking           (96 oriented triangle boids + attractor/predator)
 *
 * CLI Modes:
 *   --help       Print usage and keyboard shortcuts
 *   --self-test  Step all 6 engines offscreen, verify evolution, save test BMP
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* ---- Studio Geometry (640x360) ---- */
#define VP_X 98
#define VP_Y 29
#define VP_W 440
#define VP_H 308

/* 2x-upscaled cellular grid (220x154 -> exact 2x -> 440x308) */
#define GW   220
#define GH   154
#define GPIX (GW * GH)

/* 4x-upscaled grid for Wireworld PCB & Gray-Scott PDE (110x77 -> 440x308) */
#define WW   110
#define WH   77
#define WPIX (WW * WH)

/* Boids flock size & fixed-point scale */
#define NUM_BOIDS 96
#define B_SHIFT   8
#define B_ONE     (1 << B_SHIFT)

/* Gray-Scott Q14 fixed-point scale */
#define RD_SHIFT  14
#define RD_ONE    (1 << RD_SHIFT)

/* Sparkline history buffer length */
#define SPARK_CAP 88

/* ---- Simulation Modes ---- */
enum VfMode {
    SIM_LIFE = 0,
    SIM_ANT,
    SIM_BRAIN,
    SIM_WIRE,
    SIM_TURING,
    SIM_BOIDS,
    SIM_COUNT
};

/* Wireworld cell states */
enum WireCell {
    W_EMPTY = 0,
    W_HEAD  = 1,
    W_TAIL  = 2,
    W_COND  = 3
};

/* Brian's Brain cell states */
enum BrainCell {
    B_READY  = 0,
    B_FIRING = 1,
    B_REFRAC = 2
};

/* Boids viewport click mode */
enum BoidMarkerMode {
    BMARK_NONE = 0,
    BMARK_ATTRACT = 1,
    BMARK_PREDATOR = 2
};

/* ---- Simulation State Buffers ---- */
/* 1. Game of Life / HighLife */
static unsigned char life_cur[GPIX];
static unsigned char life_nxt[GPIX];
static unsigned char life_trail[GPIX];
static unsigned      life_lut[256];

/* 2. Langton's Ant Colony */
struct VfAnt {
    int x;
    int y;
    int dir; /* 0=N, 1=E, 2=S, 3=W */
    unsigned head_rgb;
    unsigned trail_rgb;
};
static unsigned char ant_grid[GPIX];
static struct VfAnt  ants[4];

/* 3. Brian's Brain */
static unsigned char brain_cur[GPIX];
static unsigned char brain_nxt[GPIX];

/* 4. Wireworld Electronics */
static unsigned char wire_cur[WPIX];
static unsigned char wire_nxt[WPIX];

/* 5. Reaction-Diffusion (Gray-Scott) */
static short         rd_u0[WPIX];
static short         rd_v0[WPIX];
static short         rd_u1[WPIX];
static short         rd_v1[WPIX];
static unsigned      rd_lut[256];

/* 6. Boids Flocking */
struct VfBoid {
    int x;       /* Q8 in [0, VP_W * 256) */
    int y;       /* Q8 in [0, VP_H * 256) */
    int vx;      /* Q8 px/step */
    int vy;      /* Q8 px/step */
    int tx[4];   /* recent screen-local X trail */
    int ty[4];   /* recent screen-local Y trail */
    int near_n;  /* local neighbor count for glow tint */
};
static struct VfBoid boids[NUM_BOIDS];

/* ---- Global Lab State ---- */
struct VfState {
    int mode;
    int paused;
    int speed;          /* global speed slider 1..100 */
    int fps;
    int step_accum;     /* fixed-point frame accumulator for tick rate */

    /* Per-mode generation counters & metrics */
    unsigned long gen[SIM_COUNT];
    int metric_val;
    int metric_max_seen;

    /* Sparkline history */
    int spark[SPARK_CAP];
    int spark_len;

    /* Mode 1: Life / HighLife */
    int life_highlife;  /* 0 = B3/S23, 1 = B36/S23 */
    int life_brush;     /* 0 = 3x3 cross, 1 = 1x1 pixel, 2 = glider */

    /* Mode 2: Langton's Ant */
    int ant_steps_per_frame; /* 1..120 */
    int ant_rule;            /* 0 = Classic RL, 1 = Sym RLLR */
    int ant_next_click;      /* 0..3 ant to relocate on click */
    int ant_flipped;         /* count of active cells */

    /* Mode 3: Brian's Brain */
    int brain_density;  /* 5..50% */

    /* Mode 4: Wireworld */
    int wire_tool;      /* 0=Copper, 1=Head, 2=Tail, 3=Erase */
    int wire_preset;    /* 0=Clock+XOR, 1=Diode+Bus */

    /* Mode 5: Reaction-Diffusion */
    int rd_feed;        /* 10..80 (thousandths) */
    int rd_kill;        /* 45..70 (thousandths) */
    int rd_preset;      /* 0=Coral, 1=Spots, 2=Stripes, 3=Mitosis */
    int rd_flip;        /* ping-pong buffer selector */

    /* Mode 6: Boids */
    int boid_sep;       /* 0..100 */
    int boid_align;     /* 0..100 */
    int boid_cohes;     /* 0..100 */
    int boid_tool;      /* BMARK_ATTRACT or BMARK_PREDATOR */
    int boid_mark_mode; /* active marker on viewport */
    int boid_mark_x;    /* viewport-local X */
    int boid_mark_y;    /* viewport-local Y */
    int boid_pulse;     /* ring animation phase */

    /* BMP export & toast */
    int capture_seq;
    int capture_flash;
    char toast[96];
    int toast_timer;
};

static struct VfState st;

/* ---- Static Metadata Tables ---- */
static const char *const mode_labels[SIM_COUNT] = {
    "1 Life",
    "2 Ants",
    "3 Brain",
    "4 Wire",
    "5 Turing",
    "6 Boids"
};

static const char *const mode_subtitles[SIM_COUNT] = {
    "Game of Life / HighLife",
    "Langton's Ant Colony (4 Ants)",
    "Brian's Brain Neural Waves",
    "Wireworld Digital Electronics",
    "Gray-Scott Reaction-Diffusion",
    "96 Autonomous Flocking Boids"
};

static const unsigned mode_accents[SIM_COUNT] = {
    0x22c55eu, /* Life: emerald */
    0xf59e0bu, /* Ants: amber */
    0x38bdf8u, /* Brain: electric cyan */
    0xf97316u, /* Wire: copper orange */
    0xa855f7u, /* Turing: bioluminescent violet */
    0x14b8a6u  /* Boids: teal */
};

static const char *const mode_metric_names[SIM_COUNT] = {
    "Live",
    "Trail",
    "Fire",
    "Heads",
    "ChemV",
    "Align%"
};

static const char *const mode_tip1[SIM_COUNT] = {
    "Click: Paint",
    "Click: Move",
    "Click: Spark",
    "Click: Paint",
    "Click: Drop",
    "Click: Place"
};

static const char *const mode_tip2[SIM_COUNT] = {
    "live cells",
    "next ant",
    "neural wave",
    "wire/pulse",
    "V chemical",
    "attr / pred"
};

/* ---- Fast Deterministic xorshift32 PRNG ---- */
static unsigned vf_rng_state = 0x71a3e94du;

static unsigned vf_rand(void) {
    unsigned x = vf_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    vf_rng_state = x;
    return x;
}

static void vf_set_toast(const char *msg, int frames) {
    ag_scpy(st.toast, msg, (int)sizeof(st.toast));
    st.toast_timer = frames;
}

/* ---- Viewport-Clipped Drawing Primitives ---- */
static inline void vf_px_clip(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
    }
}

static inline void vf_px_clip_a(int x, int y, unsigned rgb, int a) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vf_line_clip(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vf_px_clip(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vf_circle_clip(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vf_px_clip(cx, cy, rgb); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        vf_px_clip(cx + x, cy + y, rgb); vf_px_clip(cx + y, cy + x, rgb);
        vf_px_clip(cx - y, cy + x, rgb); vf_px_clip(cx - x, cy + y, rgb);
        vf_px_clip(cx - x, cy - y, rgb); vf_px_clip(cx - y, cy - x, rgb);
        vf_px_clip(cx + y, cy - x, rgb); vf_px_clip(cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void vf_tri_clip(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int y_lo = ag_max(y0, VP_Y);
    int y_hi = ag_min(y2, VP_Y + VP_H - 1);
    unsigned col = rgb & 0xffffffu;
    for (int y = y_lo; y <= y_hi; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, VP_X);
        int xb = ag_min(bx, VP_X + VP_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = xa; x <= xb; ++x) row[x] = col;
    }
}

/* ---- Sparkline History ---- */
static void spark_reset(void) {
    st.spark_len = 0;
    st.metric_val = 0;
    st.metric_max_seen = 1;
    for (int i = 0; i < SPARK_CAP; ++i) st.spark[i] = 0;
}

static void spark_push(int v) {
    if (v < 0) v = 0;
    st.metric_val = v;
    if (v > st.metric_max_seen) st.metric_max_seen = v;
    if (st.spark_len < SPARK_CAP) {
        st.spark[st.spark_len++] = v;
    } else {
        for (int i = 0; i < SPARK_CAP - 1; ++i) st.spark[i] = st.spark[i + 1];
        st.spark[SPARK_CAP - 1] = v;
    }
}

/* ============================================================================
 * ENGINE 1: GAME OF LIFE / HIGHLIFE (220x154 toroidal, age-colored + trail)
 * ============================================================================ */

static void life_init_lut(void) {
    life_lut[0] = 0x070a12u;
    for (int a = 1; a < 256; ++a) {
        if (a <= 3) {
            life_lut[a] = ag_blend(0xe0fbffu, 0x38bdf8u, ((a - 1) * 255) / 3);
        } else if (a <= 15) {
            life_lut[a] = ag_blend(0x38bdf8u, 0x22c55eu, ((a - 4) * 255) / 11);
        } else if (a <= 50) {
            life_lut[a] = ag_blend(0x22c55eu, 0xf59e0bu, ((a - 16) * 255) / 34);
        } else if (a <= 140) {
            life_lut[a] = ag_blend(0xf59e0bu, 0xc084fcu, ((a - 51) * 255) / 89);
        } else {
            life_lut[a] = ag_blend(0xc084fcu, 0x818cf8u, ((a - 141) * 255) / 114);
        }
    }
}

static inline void life_set(int x, int y, unsigned char age) {
    int wx = ((x % GW) + GW) % GW;
    int wy = ((y % GH) + GH) % GH;
    int idx = wy * GW + wx;
    life_cur[idx] = age;
    if (age) life_trail[idx] = 255;
}

static void life_clear(void) {
    vu_memset(life_cur, 0, sizeof(life_cur));
    vu_memset(life_nxt, 0, sizeof(life_nxt));
    vu_memset(life_trail, 0, sizeof(life_trail));
    st.gen[SIM_LIFE] = 0;
}

static int life_count(void) {
    int pop = 0;
    for (int i = 0; i < GPIX; ++i) {
        if (life_cur[i]) ++pop;
    }
    return pop;
}

static void life_stamp_glider(int ox, int oy) {
    static const signed char pts[5][2] = {
        {1, 0}, {2, 1}, {0, 2}, {1, 2}, {2, 2}
    };
    for (int i = 0; i < 5; ++i) life_set(ox + pts[i][0], oy + pts[i][1], 1);
}

static void life_stamp_glider_gun(int ox, int oy) {
    static const unsigned char pts[36][2] = {
        {25,1},
        {23,2}, {25,2},
        {13,3}, {14,3}, {21,3}, {22,3}, {35,3}, {36,3},
        {12,4}, {16,4}, {21,4}, {22,4}, {35,4}, {36,4},
        {1,5},  {2,5},  {11,5}, {17,5}, {21,5}, {22,5},
        {1,6},  {2,6},  {11,6}, {15,6}, {17,6}, {18,6}, {23,6}, {25,6},
        {11,7}, {17,7}, {25,7},
        {12,8}, {16,8},
        {13,9}, {14,9}
    };
    for (int i = 0; i < 36; ++i) {
        life_set(ox + (int)pts[i][0], oy + (int)pts[i][1], 1);
    }
}

static void life_stamp_pulsar(int cx, int cy) {
    static const signed char q[12][2] = {
        {2, 1}, {3, 1}, {4, 1},
        {1, 2}, {1, 3}, {1, 4},
        {6, 2}, {6, 3}, {6, 4},
        {2, 6}, {3, 6}, {4, 6}
    };
    for (int i = 0; i < 12; ++i) {
        int dx = (int)q[i][0], dy = (int)q[i][1];
        life_set(cx + dx, cy + dy, 1);
        life_set(cx - dx, cy + dy, 1);
        life_set(cx + dx, cy - dy, 1);
        life_set(cx - dx, cy - dy, 1);
    }
}

static void life_stamp_acorn(int cx, int cy) {
    static const signed char pts[7][2] = {
        {-2, -1},
        { 0,  0},
        {-3,  1}, {-2, 1}, {1, 1}, {2, 1}, {3, 1}
    };
    for (int i = 0; i < 7; ++i) {
        life_set(cx + pts[i][0], cy + pts[i][1], 1);
    }
}

static void life_stamp_replicator(int cx, int cy) {
    static const signed char pts[12][2] = {
        {0, -2}, {1, -2}, {2, -2},
        {-1, -1}, {2, -1},
        {-2, 0}, {2, 0},
        {-2, 1}, {1, 1},
        {-2, 2}, {-1, 2}, {0, 2}
    };
    for (int i = 0; i < 12; ++i) {
        life_set(cx + pts[i][0], cy + pts[i][1], 1);
    }
}

static void life_load_preset(int preset) {
    life_clear();
    if (preset == 0) {
        /* Canonical Gosper Glider Gun + safe distant Pulsar */
        life_stamp_glider_gun(20, 18);
        life_stamp_pulsar(162, 42);
    } else if (preset == 1) {
        /* Triad of synchronized period-3 Pulsars */
        life_stamp_pulsar(110, 77);
        life_stamp_pulsar(56, 48);
        life_stamp_pulsar(164, 106);
        life_stamp_pulsar(164, 48);
        life_stamp_pulsar(56, 106);
    } else if (preset == 2) {
        /* Acorn methuselah (or HighLife Replicator if in HighLife mode!) */
        if (st.life_highlife) {
            life_stamp_replicator(110, 77);
        } else {
            life_stamp_acorn(110, 77);
        }
    } else {
        /* Random Soup */
        for (int y = 0; y < GH; ++y) {
            for (int x = 0; x < GW; ++x) {
                if ((vf_rand() % 100u) < 26u) {
                    life_set(x, y, 1);
                }
            }
        }
    }
}

static int life_step(void) {
    int pop = 0;
    int hl = st.life_highlife;
    for (int y = 0; y < GH; ++y) {
        int ym = (y == 0) ? (GH - 1) : (y - 1);
        int yp = (y == GH - 1) ? 0 : (y + 1);
        const unsigned char *r0 = life_cur + ym * GW;
        const unsigned char *r1 = life_cur + y * GW;
        const unsigned char *r2 = life_cur + yp * GW;
        unsigned char *dst = life_nxt + y * GW;
        unsigned char *tr  = life_trail + y * GW;
        for (int x = 0; x < GW; ++x) {
            int xm = (x == 0) ? (GW - 1) : (x - 1);
            int xp = (x == GW - 1) ? 0 : (x + 1);
            int n = (r0[xm] != 0) + (r0[x] != 0) + (r0[xp] != 0)
                  + (r1[xm] != 0)                + (r1[xp] != 0)
                  + (r2[xm] != 0) + (r2[x] != 0) + (r2[xp] != 0);
            unsigned char c = r1[x];
            unsigned char nc = 0;
            if (c) {
                if (n == 2 || n == 3) {
                    nc = (c < 255) ? (unsigned char)(c + 1) : 255;
                }
            } else {
                if (n == 3 || (hl && n == 6)) {
                    nc = 1;
                }
            }
            dst[x] = nc;
            if (nc) {
                ++pop;
                tr[x] = 255;
            } else if (tr[x] > 18) {
                tr[x] = (unsigned char)(tr[x] - 18);
            } else {
                tr[x] = 0;
            }
        }
    }
    vu_memcpy(life_cur, life_nxt, sizeof(life_cur));
    ++st.gen[SIM_LIFE];
    return pop;
}

static void life_click(int sx, int sy) {
    if (st.life_brush == 2) {
        life_stamp_glider(sx - 1, sy - 1);
        vf_set_toast("Stamped Glider", 60);
    } else if (st.life_brush == 1) {
        int idx = sy * GW + sx;
        life_set(sx, sy, life_cur[idx] ? 0 : 1);
        vf_set_toast("Toggled cell", 40);
    } else {
        /* 3x3 cross / spark brush */
        life_set(sx, sy, 1);
        life_set(sx - 1, sy, 1);
        life_set(sx + 1, sy, 1);
        life_set(sx, sy - 1, 1);
        life_set(sx, sy + 1, 1);
        vf_set_toast("Painted live cluster", 50);
    }
}

static void life_render(void) {
    for (int y = 0; y < GH; ++y) {
        const unsigned char *row = life_cur + y * GW;
        const unsigned char *tr  = life_trail + y * GW;
        unsigned *fb0 = ag_fb + (VP_Y + y * 2) * AG_W + VP_X;
        unsigned *fb1 = fb0 + AG_W;
        for (int x = 0; x < GW; ++x) {
            unsigned char age = row[x];
            unsigned c;
            if (age) {
                c = life_lut[age];
            } else if (tr[x]) {
                c = ag_blend(0x070a12u, 0x1e3a5fu, (int)(tr[x] >> 1));
            } else {
                c = ((x & 15) == 0 || (y & 15) == 0) ? 0x0b101cu : 0x070a12u;
            }
            int ox = x * 2;
            fb0[ox] = c;
            fb0[ox + 1] = c;
            fb1[ox] = c;
            fb1[ox + 1] = c;
        }
    }
}

/* ============================================================================
 * ENGINE 2: LANGTON'S ANT COLONY (4 colored ants, variable steps/frame)
 * ============================================================================ */

static void ant_init_colors(void) {
    ants[0].head_rgb = 0x38bdf8u; ants[0].trail_rgb = 0x0d4a6bu; /* Cyan */
    ants[1].head_rgb = 0xf472b6u; ants[1].trail_rgb = 0x6b1d4au; /* Magenta */
    ants[2].head_rgb = 0xfbbf24u; ants[2].trail_rgb = 0x664008u; /* Amber */
    ants[3].head_rgb = 0x4ade80u; ants[3].trail_rgb = 0x12542bu; /* Lime */
}

static void ant_reset(int randomize_pos) {
    vu_memset(ant_grid, 0, sizeof(ant_grid));
    ant_init_colors();
    if (randomize_pos) {
        for (int i = 0; i < 4; ++i) {
            ants[i].x = 24 + (int)(vf_rand() % (unsigned)(GW - 48));
            ants[i].y = 20 + (int)(vf_rand() % (unsigned)(GH - 40));
            ants[i].dir = (int)(vf_rand() & 3u);
        }
        /* Seed a few small scattered markers for interesting immediate deflection */
        for (int s = 0; s < 16; ++s) {
            int px = 20 + (int)(vf_rand() % (unsigned)(GW - 40));
            int py = 20 + (int)(vf_rand() % (unsigned)(GH - 40));
            ant_grid[py * GW + px] = (unsigned char)(1 + (s & 3));
        }
    } else {
        ants[0].x = 60;  ants[0].y = 48;  ants[0].dir = 0;
        ants[1].x = 160; ants[1].y = 48;  ants[1].dir = 1;
        ants[2].x = 60;  ants[2].y = 106; ants[2].dir = 3;
        ants[3].x = 160; ants[3].y = 106; ants[3].dir = 2;
    }
    st.ant_flipped = 0;
    for (int i = 0; i < GPIX; ++i) {
        if (ant_grid[i]) ++st.ant_flipped;
    }
    st.gen[SIM_ANT] = 0;
}

static int ant_step(int steps_to_run) {
    static const signed char dx[4] = { 0, 1, 0, -1 };
    static const signed char dy[4] = { -1, 0, 1, 0 };
    int rule = st.ant_rule;

    for (int s = 0; s < steps_to_run; ++s) {
        for (int i = 0; i < 4; ++i) {
            int idx = ants[i].y * GW + ants[i].x;
            unsigned char cell = ant_grid[idx];
            if (rule == 0) {
                /* Classic Langton's Ant (RL): produces emergent 104-step highways */
                if (cell == 0) {
                    ants[i].dir = (ants[i].dir + 1) & 3;
                    ant_grid[idx] = (unsigned char)(i + 1);
                    ++st.ant_flipped;
                } else {
                    ants[i].dir = (ants[i].dir + 3) & 3;
                    ant_grid[idx] = 0;
                    if (st.ant_flipped > 0) --st.ant_flipped;
                }
            } else {
                /* Symmetric 4-state RLLR rule: builds intricate symmetric crystals */
                unsigned char next_c = (unsigned char)((cell + 1) & 3);
                if (cell == 0 || cell == 3) {
                    ants[i].dir = (ants[i].dir + 1) & 3;
                } else {
                    ants[i].dir = (ants[i].dir + 3) & 3;
                }
                if (cell == 0 && next_c != 0) ++st.ant_flipped;
                else if (cell != 0 && next_c == 0 && st.ant_flipped > 0) --st.ant_flipped;
                ant_grid[idx] = next_c;
            }
            int nx = ants[i].x + (int)dx[ants[i].dir];
            int ny = ants[i].y + (int)dy[ants[i].dir];
            if (nx < 0) nx += GW; else if (nx >= GW) nx -= GW;
            if (ny < 0) ny += GH; else if (ny >= GH) ny -= GH;
            ants[i].x = nx;
            ants[i].y = ny;
        }
        ++st.gen[SIM_ANT];
    }
    return st.ant_flipped;
}

static void ant_click(int sx, int sy) {
    int id = st.ant_next_click & 3;
    ants[id].x = sx;
    ants[id].y = sy;
    ants[id].dir = (ants[id].dir + 1) & 3;
    st.ant_next_click = (id + 1) & 3;
    char msg[40];
    ag_scpy(msg, "Relocated Ant #", (int)sizeof(msg));
    int k = ag_slen(msg);
    msg[k++] = (char)('1' + id);
    msg[k] = 0;
    vf_set_toast(msg, 60);
}

static void ant_render(void) {
    static const unsigned sym_cols[4] = {
        0x070a12u, 0x164e63u, 0x581c87u, 0x9a3412u
    };
    int rule = st.ant_rule;
    for (int y = 0; y < GH; ++y) {
        const unsigned char *row = ant_grid + y * GW;
        unsigned *fb0 = ag_fb + (VP_Y + y * 2) * AG_W + VP_X;
        unsigned *fb1 = fb0 + AG_W;
        for (int x = 0; x < GW; ++x) {
            unsigned char v = row[x];
            unsigned c;
            if (v == 0) {
                c = ((x & 15) == 0 || (y & 15) == 0) ? 0x0b101cu : 0x070a12u;
            } else if (rule == 0) {
                c = ants[(v - 1) & 3].trail_rgb;
            } else {
                c = sym_cols[v & 3];
            }
            int ox = x * 2;
            fb0[ox] = c;
            fb0[ox + 1] = c;
            fb1[ox] = c;
            fb1[ox + 1] = c;
        }
    }

    /* Draw bright glowing ant bodies & directional antennae */
    for (int i = 0; i < 4; ++i) {
        int px = VP_X + ants[i].x * 2;
        int py = VP_Y + ants[i].y * 2;
        unsigned hc = ants[i].head_rgb;
        vf_px_clip(px, py, 0xffffffu);
        vf_px_clip(px + 1, py, hc);
        vf_px_clip(px, py + 1, hc);
        vf_px_clip(px + 1, py + 1, 0xffffffu);
        vf_px_clip(px - 1, py, hc);
        vf_px_clip(px + 2, py, hc);
        vf_px_clip(px, py - 1, hc);
        vf_px_clip(px, py + 2, hc);
    }
}

/* ============================================================================
 * ENGINE 3: BRIAN'S BRAIN (3-state Firing / Refractory / Ready neural waves)
 * ============================================================================ */

static void brain_clear(void) {
    vu_memset(brain_cur, 0, sizeof(brain_cur));
    vu_memset(brain_nxt, 0, sizeof(brain_nxt));
    st.gen[SIM_BRAIN] = 0;
}

static inline void brain_set(int x, int y, unsigned char v) {
    int wx = ((x % GW) + GW) % GW;
    int wy = ((y % GH) + GH) % GH;
    brain_cur[wy * GW + wx] = v;
}

static void brain_load_preset(int preset) {
    brain_clear();
    if (preset == 0) {
        /* Central neural soup that radiates endless gliders & waves */
        int rx = 56, ry = 40;
        int cx = GW / 2, cy = GH / 2;
        for (int y = cy - ry; y <= cy + ry; ++y) {
            for (int x = cx - rx; x <= cx + rx; ++x) {
                unsigned r = vf_rand() % 100u;
                if (r < (unsigned)st.brain_density) {
                    brain_set(x, y, B_FIRING);
                } else if (r < (unsigned)st.brain_density + 10u) {
                    brain_set(x, y, B_REFRAC);
                }
            }
        }
    } else if (preset == 1) {
        /* Concentric symmetrical neural mandala ring */
        int cx = GW / 2, cy = GH / 2;
        for (int dy = -26; dy <= 26; ++dy) {
            for (int dx = -26; dx <= 26; ++dx) {
                int d2 = dx * dx + dy * dy;
                if (d2 >= 440 && d2 <= 540) brain_set(cx + dx, cy + dy, B_FIRING);
                else if (d2 >= 360 && d2 < 440) brain_set(cx + dx, cy + dy, B_REFRAC);
                else if (d2 <= 16) brain_set(cx + dx, cy + dy, (dx + dy) & 1 ? B_FIRING : B_REFRAC);
            }
        }
    } else {
        /* Colliding symmetric glider / spark bursts */
        static const int seeds[4][2] = {
            {75, 55}, {145, 55}, {75, 99}, {145, 99}
        };
        for (int s = 0; s < 4; ++s) {
            int cx = seeds[s][0], cy = seeds[s][1];
            brain_set(cx, cy, B_FIRING);
            brain_set(cx + 1, cy, B_FIRING);
            brain_set(cx, cy + 1, B_REFRAC);
            brain_set(cx + 1, cy + 1, B_REFRAC);
            brain_set(cx - 2, cy, B_FIRING);
            brain_set(cx + 3, cy, B_FIRING);
            brain_set(cx, cy - 2, B_FIRING);
            brain_set(cx, cy + 3, B_FIRING);
        }
    }
}

static int brain_step(void) {
    int firing = 0;
    for (int y = 0; y < GH; ++y) {
        int ym = (y == 0) ? (GH - 1) : (y - 1);
        int yp = (y == GH - 1) ? 0 : (y + 1);
        const unsigned char *r0 = brain_cur + ym * GW;
        const unsigned char *r1 = brain_cur + y * GW;
        const unsigned char *r2 = brain_cur + yp * GW;
        unsigned char *dst = brain_nxt + y * GW;
        for (int x = 0; x < GW; ++x) {
            unsigned char c = r1[x];
            if (c == B_FIRING) {
                dst[x] = B_REFRAC;
            } else if (c == B_REFRAC) {
                dst[x] = B_READY;
            } else {
                int xm = (x == 0) ? (GW - 1) : (x - 1);
                int xp = (x == GW - 1) ? 0 : (x + 1);
                int nf = (r0[xm] == B_FIRING) + (r0[x] == B_FIRING) + (r0[xp] == B_FIRING)
                       + (r1[xm] == B_FIRING)                       + (r1[xp] == B_FIRING)
                       + (r2[xm] == B_FIRING) + (r2[x] == B_FIRING) + (r2[xp] == B_FIRING);
                if (nf == 2) {
                    dst[x] = B_FIRING;
                    ++firing;
                } else {
                    dst[x] = B_READY;
                }
            }
        }
    }
    vu_memcpy(brain_cur, brain_nxt, sizeof(brain_cur));
    ++st.gen[SIM_BRAIN];
    return firing;
}

static void brain_click(int sx, int sy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx * dx + dy * dy <= 5) {
                brain_set(sx + dx, sy + dy, ((dx ^ dy) & 1) ? B_FIRING : B_REFRAC);
            }
        }
    }
    vf_set_toast("Ignited neural spark!", 60);
}

static void brain_render(void) {
    for (int y = 0; y < GH; ++y) {
        const unsigned char *row = brain_cur + y * GW;
        unsigned *fb0 = ag_fb + (VP_Y + y * 2) * AG_W + VP_X;
        unsigned *fb1 = fb0 + AG_W;
        for (int x = 0; x < GW; ++x) {
            unsigned char c = row[x];
            int ox = x * 2;
            if (c == B_FIRING) {
                /* Sparkling white-cyan hot core */
                fb0[ox]     = 0xf0fdffu;
                fb0[ox + 1] = 0x38bdf8u;
                fb1[ox]     = 0x38bdf8u;
                fb1[ox + 1] = 0x7dd3fcu;
            } else if (c == B_REFRAC) {
                /* Deep electric indigo-violet refractory wake */
                fb0[ox]     = 0x6366f1u;
                fb0[ox + 1] = 0x4338cau;
                fb1[ox]     = 0x4338cau;
                fb1[ox + 1] = 0x312e81u;
            } else {
                unsigned bg = ((x & 15) == 0 && (y & 15) == 0) ? 0x10182au : 0x060913u;
                fb0[ox]     = bg;
                fb0[ox + 1] = bg;
                fb1[ox]     = bg;
                fb1[ox + 1] = bg;
            }
        }
    }
}

/* ============================================================================
 * ENGINE 4: WIREWORLD ELECTRONICS (110x77 real Clocks + XOR Gates + Diodes)
 * ============================================================================ */

static void wire_clear(void) {
    vu_memset(wire_cur, 0, sizeof(wire_cur));
    vu_memset(wire_nxt, 0, sizeof(wire_nxt));
    st.gen[SIM_WIRE] = 0;
}

static inline void wire_set(int x, int y, unsigned char v) {
    if ((unsigned)x < (unsigned)WW && (unsigned)y < (unsigned)WH) {
        wire_cur[y * WW + x] = v;
    }
}

static void wire_hline(int x0, int x1, int y) {
    int step = x0 <= x1 ? 1 : -1;
    for (int x = x0; ; x += step) {
        wire_set(x, y, W_COND);
        if (x == x1) break;
    }
}

static void wire_vline(int x, int y0, int y1) {
    int step = y0 <= y1 ? 1 : -1;
    for (int y = y0; ; y += step) {
        wire_set(x, y, W_COND);
        if (y == y1) break;
    }
}

/* Chamfered Wireworld clock loop: period = 2 * bar_len + 2, tap exits right at (rx, cy). */
static void wire_build_clock(int rx, int cy, int bar_len, int phase_offset) {
    int x0 = rx - bar_len;
    int x1 = rx - 1;
    wire_hline(x0, x1, cy - 1);
    wire_hline(x0, x1, cy + 1);
    wire_set(x0 - 1, cy, W_COND);
    wire_set(rx, cy, W_COND);

    /* Place a directional clockwise pulse (Head + Tail) at phase_offset along top bar */
    int p = phase_offset % bar_len;
    if (p < 0) p += bar_len;
    int hx = x0 + p;
    if (hx == rx - 1) {
        wire_set(rx, cy, W_HEAD);
        wire_set(rx - 1, cy - 1, W_TAIL);
    } else {
        wire_set(hx + 1, cy - 1, W_HEAD);
        wire_set(hx, cy - 1, W_TAIL);
    }
}

/* Forward diode (L -> R passes; R -> L blocked by 3-Head rule).
 * Connects left wire at (dx - 1, cy) to right wire at (dx + 2, cy). */
static void wire_build_diode_r(int dx, int cy) {
    wire_set(dx,     cy - 1, W_COND);
    wire_set(dx + 1, cy - 1, W_COND);
    wire_set(dx,     cy,     W_COND);
    wire_set(dx + 1, cy,     W_EMPTY); /* hollow slot blocks reverse pulse */
    wire_set(dx,     cy + 1, W_COND);
    wire_set(dx + 1, cy + 1, W_COND);
}

/* Exact verified 14-cell Wireworld XOR gate centered vertically at cy.
 * Input A enters from left on (cy - 3) ending at (gx - 1, cy - 3).
 * Input B enters from left on (cy + 3) ending at (gx - 1, cy + 3).
 * Output Z exits right on cy starting at (gx + 3, cy). */
static void wire_build_xor(int gx, int cy) {
    /* Diagonal entries from input A (cy - 3) and input B (cy + 3) */
    wire_set(gx, cy - 2, W_COND);
    wire_set(gx, cy + 2, W_COND);

    /* Top & bottom 4-cell bars */
    wire_hline(gx - 1, gx + 2, cy - 1);
    wire_hline(gx - 1, gx + 2, cy + 1);

    /* Center row: left bridge & right 3-head combiner, hollow interior */
    wire_set(gx - 1, cy, W_COND);
    wire_set(gx,     cy, W_EMPTY);
    wire_set(gx + 1, cy, W_EMPTY);
    wire_set(gx + 2, cy, W_COND);
}

static void wire_load_preset(int preset) {
    wire_clear();
    st.wire_preset = preset;

    if (preset == 0) {
        /* ---- PRESET 0: Working Digital Clocks + Cascaded XOR Gates + Diodes ---- */

        /* Top decorative CPU bus oscillator (period 24) */
        wire_build_clock(22, 8, 11, 10);
        wire_hline(23, 82, 8);
        wire_build_diode_r(50, 8);
        wire_hline(83, 94, 7); /* forked LED output */
        wire_hline(83, 94, 9);

        /* Stage 1A: Clock A (Period 16, bar=7) & Clock B (Period 24, bar=11) -> XOR 1 */
        wire_build_clock(17, 20, 7, 6);
        wire_hline(18, 37, 20);
        wire_build_clock(17, 26, 11, 10);
        wire_hline(18, 37, 26);
        wire_build_xor(38, 23);

        /* XOR 1 output -> Diode -> chamfer down to Master XOR 3 Input A (y=35) */
        wire_hline(41, 69, 23);
        wire_build_diode_r(54, 23);
        wire_vline(70, 24, 34);
        wire_hline(71, 75, 35);

        /* Stage 1B: Clock C (Period 18, bar=8) & Clock D (Period 30, bar=14) -> XOR 2 */
        wire_build_clock(17, 50, 8, 7);
        wire_hline(18, 37, 50);
        wire_build_clock(17, 56, 14, 13);
        wire_hline(18, 37, 56);
        wire_build_xor(38, 53);

        /* XOR 2 output -> Diode -> chamfer up to Master XOR 3 Input B (y=41) */
        wire_hline(41, 69, 53);
        wire_build_diode_r(54, 53);
        wire_vline(70, 42, 52);
        wire_hline(71, 75, 41);

        /* Stage 2: Master XOR 3 combining XOR1 ^ XOR2 -> Output Chevron Indicator */
        wire_build_xor(76, 38);
        wire_hline(79, 96, 38);
        wire_hline(97, 103, 37);
        wire_hline(97, 103, 39);

        /* Bottom Ring Counter with Dual Opposing Diodes showcase */
        wire_build_clock(22, 68, 9, 4);
        wire_hline(23, 86, 68);
        wire_build_diode_r(44, 68);
        wire_build_diode_r(66, 68);
        wire_hline(87, 96, 67);
        wire_hline(87, 96, 69);
    } else {
        /* ---- PRESET 1: Multi-Clock Diode Bus & Delay-Loop Synthesizer ---- */
        static const int bars[4] = { 6, 9, 12, 15 };
        for (int i = 0; i < 4; ++i) {
            int cy = 12 + i * 16;
            wire_build_clock(22, cy, bars[i], bars[i] - 1);
            wire_hline(23, 96, cy);
            wire_build_diode_r(42 + i * 6, cy);
            wire_hline(97, 103, cy - 1);
            wire_hline(97, 103, cy + 1);
        }
        /* Cross-linked XOR Tap between Bus 1 (y=28) and Bus 2 (y=44) -> actually
         * add a compact dedicated XOR between a fast loop and slow loop at bottom */
        wire_build_clock(22, 68, 5, 4);
        wire_hline(23, 45, 68);
        wire_build_clock(22, 74, 8, 7);
        wire_hline(23, 45, 74);
        wire_build_xor(46, 71);
        wire_hline(49, 98, 71);
    }
}

static int wire_step(void) {
    int heads = 0;
    for (int y = 0; y < WH; ++y) {
        const unsigned char *r0 = (y > 0) ? (wire_cur + (y - 1) * WW) : (const unsigned char *)0;
        const unsigned char *r1 = wire_cur + y * WW;
        const unsigned char *r2 = (y + 1 < WH) ? (wire_cur + (y + 1) * WW) : (const unsigned char *)0;
        unsigned char *dst = wire_nxt + y * WW;
        for (int x = 0; x < WW; ++x) {
            unsigned char c = r1[x];
            if (c == W_EMPTY) {
                dst[x] = W_EMPTY;
            } else if (c == W_HEAD) {
                dst[x] = W_TAIL;
            } else if (c == W_TAIL) {
                dst[x] = W_COND;
            } else {
                int nh = 0;
                int x0 = (x > 0) ? (x - 1) : x;
                int x1 = (x + 1 < WW) ? (x + 1) : x;
                if (r0) {
                    for (int ix = x0; ix <= x1; ++ix) nh += (r0[ix] == W_HEAD);
                }
                if (x > 0) nh += (r1[x - 1] == W_HEAD);
                if (x + 1 < WW) nh += (r1[x + 1] == W_HEAD);
                if (r2) {
                    for (int ix = x0; ix <= x1; ++ix) nh += (r2[ix] == W_HEAD);
                }
                if (nh == 1 || nh == 2) {
                    dst[x] = W_HEAD;
                    ++heads;
                } else {
                    dst[x] = W_COND;
                }
            }
        }
    }
    vu_memcpy(wire_cur, wire_nxt, sizeof(wire_cur));
    ++st.gen[SIM_WIRE];
    return heads;
}

static void wire_click(int wx, int wy) {
    wx = ag_clamp(wx, 0, WW - 1);
    wy = ag_clamp(wy, 0, WH - 1);
    if (st.wire_tool == 0) {
        wire_set(wx, wy, W_COND);
        vf_set_toast("Painted Copper conductor", 50);
    } else if (st.wire_tool == 1) {
        wire_set(wx, wy, W_HEAD);
        vf_set_toast("Injected Electron Head", 50);
    } else if (st.wire_tool == 2) {
        wire_set(wx, wy, W_TAIL);
        vf_set_toast("Placed Electron Tail", 50);
    } else {
        wire_set(wx, wy, W_EMPTY);
        vf_set_toast("Erased Wireworld cell", 50);
    }
}

static void wire_randomize(void) {
    /* Reload active preset and inject fresh phase-shifted electron pulses onto conductors */
    wire_load_preset(st.wire_preset);
    int injected = 0;
    for (int tries = 0; tries < 200 && injected < 6; ++tries) {
        int x = 22 + (int)(vf_rand() % (unsigned)(WW - 32));
        int y = 4 + (int)(vf_rand() % (unsigned)(WH - 8));
        if (wire_cur[y * WW + x] == W_COND && wire_cur[y * WW + x - 1] == W_COND) {
            wire_cur[y * WW + x] = W_HEAD;
            wire_cur[y * WW + x - 1] = W_TAIL;
            ++injected;
        }
    }
}

static void wire_render(void) {
    for (int y = 0; y < WH; ++y) {
        const unsigned char *row = wire_cur + y * WW;
        int py = VP_Y + y * 4;
        for (int x = 0; x < WW; ++x) {
            unsigned char c = row[x];
            int px = VP_X + x * 4;
            unsigned main_c, hi_c, lo_c;
            if (c == W_EMPTY) {
                unsigned bg = 0x090e18u;
                unsigned dot = ((x & 3) == 0 && (y & 3) == 0) ? 0x152035u : bg;
                for (int dy = 0; dy < 4; ++dy) {
                    unsigned *fb = ag_fb + (py + dy) * AG_W + px;
                    fb[0] = (dy == 0) ? dot : bg;
                    fb[1] = bg;
                    fb[2] = bg;
                    fb[3] = bg;
                }
                continue;
            } else if (c == W_COND) {
                main_c = 0xd97706u;
                hi_c   = 0xfbbf24u;
                lo_c   = 0x92400eu;
            } else if (c == W_HEAD) {
                main_c = 0x38bdf8u;
                hi_c   = 0xe0faffu;
                lo_c   = 0x0284c7u;
            } else {
                main_c = 0xef4444u;
                hi_c   = 0xfb923cu;
                lo_c   = 0x991b1bu;
            }
            unsigned *f0 = ag_fb + (py + 0) * AG_W + px;
            unsigned *f1 = ag_fb + (py + 1) * AG_W + px;
            unsigned *f2 = ag_fb + (py + 2) * AG_W + px;
            unsigned *f3 = ag_fb + (py + 3) * AG_W + px;
            f0[0] = hi_c;   f0[1] = hi_c;   f0[2] = hi_c;   f0[3] = main_c;
            f1[0] = hi_c;   f1[1] = main_c; f1[2] = main_c; f1[3] = lo_c;
            f2[0] = main_c; f2[1] = main_c; f2[2] = main_c; f2[3] = lo_c;
            f3[0] = main_c; f3[1] = lo_c;   f3[2] = lo_c;   f3[3] = lo_c;
        }
    }
}

/* ============================================================================
 * ENGINE 5: REACTION-DIFFUSION (Q14 fixed-point Gray-Scott Turing Patterns)
 * ============================================================================ */

static void rd_init_lut(void) {
    for (int i = 0; i < 256; ++i) {
        if (i < 32) {
            rd_lut[i] = ag_blend(0x060b16u, 0x102042u, (i * 255) / 31);
        } else if (i < 96) {
            rd_lut[i] = ag_blend(0x102042u, 0x0ea5e9u, ((i - 32) * 255) / 63);
        } else if (i < 168) {
            rd_lut[i] = ag_blend(0x0ea5e9u, 0x34d399u, ((i - 96) * 255) / 71);
        } else if (i < 224) {
            rd_lut[i] = ag_blend(0x34d399u, 0xfbbf24u, ((i - 168) * 255) / 55);
        } else {
            rd_lut[i] = ag_blend(0xfbbf24u, 0xfff7edu, ((i - 224) * 255) / 31);
        }
    }
}

static void rd_clear(void) {
    for (int i = 0; i < WPIX; ++i) {
        rd_u0[i] = (short)RD_ONE;
        rd_v0[i] = 0;
        rd_u1[i] = (short)RD_ONE;
        rd_v1[i] = 0;
    }
    st.rd_flip = 0;
    st.gen[SIM_TURING] = 0;
}

static void rd_drop_seed(int cx, int cy, int rad) {
    short *u = st.rd_flip ? rd_u1 : rd_u0;
    short *v = st.rd_flip ? rd_v1 : rd_v0;
    int r2 = rad * rad;
    for (int dy = -rad; dy <= rad; ++dy) {
        for (int dx = -rad; dx <= rad; ++dx) {
            if (dx * dx + dy * dy > r2) continue;
            int wx = ((cx + dx) % WW + WW) % WW;
            int wy = ((cy + dy) % WH + WH) % WH;
            int idx = wy * WW + wx;
            int jitter = (int)(vf_rand() & 511u);
            u[idx] = (short)(8000 - (jitter >> 1));
            v[idx] = (short)(4800 + jitter);
        }
    }
}

static int rd_step(int iters) {
    int F_q  = (st.rd_feed * RD_ONE + 500) / 1000;
    int FK_q = ((st.rd_feed + st.rd_kill) * RD_ONE + 500) / 1000;

    for (int it = 0; it < iters; ++it) {
        const short *u_src = st.rd_flip ? rd_u1 : rd_u0;
        const short *v_src = st.rd_flip ? rd_v1 : rd_v0;
        short *u_dst = st.rd_flip ? rd_u0 : rd_u1;
        short *v_dst = st.rd_flip ? rd_v0 : rd_v1;

        for (int y = 0; y < WH; ++y) {
            int ym = (y == 0) ? (WH - 1) : (y - 1);
            int yp = (y == WH - 1) ? 0 : (y + 1);
            const short *u0 = u_src + ym * WW;
            const short *u1 = u_src + y  * WW;
            const short *u2 = u_src + yp * WW;
            const short *v0 = v_src + ym * WW;
            const short *v1 = v_src + y  * WW;
            const short *v2 = v_src + yp * WW;
            short *ud = u_dst + y * WW;
            short *vd = v_dst + y * WW;

            for (int x = 0; x < WW; ++x) {
                int xm = (x == 0) ? (WW - 1) : (x - 1);
                int xp = (x == WW - 1) ? 0 : (x + 1);

                int uc = (int)u1[x];
                int vc = (int)v1[x];

                /* Exact 9-point Laplacian: 4*51 + 4*13 = 256 (0.2 ortho, 0.05 diag) */
                int u_ortho = (int)u0[x] + (int)u2[x] + (int)u1[xm] + (int)u1[xp];
                int u_diag  = (int)u0[xm] + (int)u0[xp] + (int)u2[xm] + (int)u2[xp];
                int lap_u   = ((51 * u_ortho + 13 * u_diag + 128) >> 8) - uc;

                int v_ortho = (int)v0[x] + (int)v2[x] + (int)v1[xm] + (int)v1[xp];
                int v_diag  = (int)v0[xm] + (int)v0[xp] + (int)v2[xm] + (int)v2[xp];
                int lap_v   = ((51 * v_ortho + 13 * v_diag + 128) >> 8) - vc;

                int v2q = (vc * vc + (RD_ONE >> 1)) >> RD_SHIFT;
                int uvv = (uc * v2q + (RD_ONE >> 1)) >> RD_SHIFT;

                int feed_t = (F_q * (RD_ONE - uc) + (RD_ONE >> 1)) >> RD_SHIFT;
                int kill_t = (FK_q * vc + (RD_ONE >> 1)) >> RD_SHIFT;

                int nu = uc + lap_u - uvv + feed_t;
                int nv = vc + (lap_v / 2) + uvv - kill_t;

                if (nu < 0) nu = 0; else if (nu > RD_ONE) nu = RD_ONE;
                if (nv < 0) nv = 0; else if (nv > RD_ONE) nv = RD_ONE;

                ud[x] = (short)nu;
                vd[x] = (short)nv;
            }
        }
        st.rd_flip ^= 1;
        ++st.gen[SIM_TURING];
    }

    const short *v_cur = st.rd_flip ? rd_v1 : rd_v0;
    long v_sum = 0;
    for (int i = 0; i < WPIX; ++i) v_sum += (long)v_cur[i];
    /* Average V scaled to 0..1000 */
    return (int)((v_sum * 1000L) / ((long)WPIX * (long)RD_ONE));
}

static void rd_load_preset(int preset, int warmup_iters) {
    static const int feed_tbl[4] = { 55, 30, 40, 37 }; /* Coral, Spots, Stripes, Mitosis */
    static const int kill_tbl[4] = { 62, 62, 60, 65 };
    preset = ag_clamp(preset, 0, 3);
    st.rd_preset = preset;
    st.rd_feed = feed_tbl[preset];
    st.rd_kill = kill_tbl[preset];
    rd_clear();

    /* Plant organic seed colonies across the Petri dish */
    rd_drop_seed(WW / 2, WH / 2, 5);
    for (int s = 0; s < 12; ++s) {
        int sx = 12 + (int)(vf_rand() % (unsigned)(WW - 24));
        int sy = 10 + (int)(vf_rand() % (unsigned)(WH - 20));
        rd_drop_seed(sx, sy, 3 + (int)(vf_rand() & 1u));
    }
    if (warmup_iters > 0) {
        rd_step(warmup_iters);
    }
}

static void rd_render(void) {
    /* Bilinearly upsample 110x77 chemical V -> 220x154 -> 2x2 blit to 440x308 */
    const short *v = st.rd_flip ? rd_v1 : rd_v0;
    for (int gy = 0; gy < GH; ++gy) {
        int y0 = gy >> 1;
        int y1 = (y0 + 1 < WH) ? (y0 + 1) : 0;
        int fy = gy & 1; /* 0 or 1 (weight 0.0 or 0.5) */
        const short *r0 = v + y0 * WW;
        const short *r1 = v + y1 * WW;
        unsigned *fb0 = ag_fb + (VP_Y + gy * 2) * AG_W + VP_X;
        unsigned *fb1 = fb0 + AG_W;

        for (int gx = 0; gx < GW; ++gx) {
            int x0 = gx >> 1;
            int x1 = (x0 + 1 < WW) ? (x0 + 1) : 0;
            int fx = gx & 1;

            int val;
            if (!fx && !fy) {
                val = (int)r0[x0];
            } else if (fx && !fy) {
                val = ((int)r0[x0] + (int)r0[x1]) >> 1;
            } else if (!fx && fy) {
                val = ((int)r0[x0] + (int)r1[x0]) >> 1;
            } else {
                val = ((int)r0[x0] + (int)r0[x1] + (int)r1[x0] + (int)r1[x1]) >> 2;
            }

            /* Map typical Gray-Scott V range (0..~7200) smoothly to 0..255 */
            int idx = (val * 255) / 7000;
            if (idx < 0) idx = 0;
            else if (idx > 255) idx = 255;

            unsigned c = rd_lut[idx];
            int ox = gx * 2;
            fb0[ox]     = c;
            fb0[ox + 1] = c;
            fb1[ox]     = c;
            fb1[ox + 1] = c;
        }
    }
}

/* ============================================================================
 * ENGINE 6: BOIDS FLOCKING (96 oriented triangles, Sep/Align/Cohes + Marker)
 * ============================================================================ */

static void boids_reset(int calm_ring) {
    for (int i = 0; i < NUM_BOIDS; ++i) {
        int bx, by, ang;
        if (calm_ring) {
            ang = (i * 360) / NUM_BOIDS;
            int rad = 75 + (i % 3) * 18;
            bx = (VP_W / 2) + (ag_cos256(ang) * rad) / 256;
            by = (VP_H / 2) + (ag_sin256(ang) * rad) / 256;
            ang = (ang + 90) % 360;
        } else {
            bx = 24 + (int)(vf_rand() % (unsigned)(VP_W - 48));
            by = 24 + (int)(vf_rand() % (unsigned)(VP_H - 48));
            ang = (int)(vf_rand() % 360u);
        }
        boids[i].x  = bx << B_SHIFT;
        boids[i].y  = by << B_SHIFT;
        boids[i].vx = (ag_cos256(ang) * 520) / 256;
        boids[i].vy = (ag_sin256(ang) * 520) / 256;
        boids[i].near_n = 0;
        for (int t = 0; t < 4; ++t) {
            boids[i].tx[t] = bx;
            boids[i].ty[t] = by;
        }
    }
    if (calm_ring) {
        st.boid_mark_mode = BMARK_NONE;
    }
    st.gen[SIM_BOIDS] = 0;
}

static int boids_step(void) {
    static const int R_SEP2 = 18 * 18;
    static const int R_PER2 = 48 * 48;
    static const int MIN_SPD = 340;
    static const int MAX_SPD = 820;

    int nvx[NUM_BOIDS];
    int nvy[NUM_BOIDS];
    int nnear[NUM_BOIDS];

    int sum_ux = 0, sum_uy = 0;
    int speed_mul = 48 + (st.speed * 130) / 100; /* 48..178 out of 128 */

    for (int i = 0; i < NUM_BOIDS; ++i) {
        int xi = boids[i].x >> B_SHIFT;
        int yi = boids[i].y >> B_SHIFT;
        int vxi = boids[i].vx;
        int vyi = boids[i].vy;

        int sep_x = 0, sep_y = 0, sep_cnt = 0;
        int ali_x = 0, ali_y = 0;
        int coh_x = 0, coh_y = 0;
        int per_cnt = 0;

        for (int j = 0; j < NUM_BOIDS; ++j) {
            if (j == i) continue;
            int dx = (boids[j].x >> B_SHIFT) - xi;
            int dy = (boids[j].y >> B_SHIFT) - yi;
            if (dx > VP_W / 2) dx -= VP_W;
            else if (dx < -VP_W / 2) dx += VP_W;
            if (dy > VP_H / 2) dy -= VP_H;
            else if (dy < -VP_H / 2) dy += VP_H;

            int d2 = dx * dx + dy * dy;
            if (d2 == 0 || d2 >= R_PER2) continue;

            if (d2 < R_SEP2) {
                sep_x -= (dx * 512) / (d2 + 16);
                sep_y -= (dy * 512) / (d2 + 16);
                ++sep_cnt;
            }
            ali_x += boids[j].vx;
            ali_y += boids[j].vy;
            coh_x += dx;
            coh_y += dy;
            ++per_cnt;
        }

        int ax = 0, ay = 0;
        if (sep_cnt > 0) {
            ax += (sep_x * st.boid_sep) / 30;
            ay += (sep_y * st.boid_sep) / 30;
        }
        if (per_cnt > 0) {
            int avx = ali_x / per_cnt;
            int avy = ali_y / per_cnt;
            ax += ((avx - vxi) * st.boid_align) / 700;
            ay += ((avy - vyi) * st.boid_align) / 700;

            int cx = coh_x / per_cnt;
            int cy = coh_y / per_cnt;
            ax += (cx * st.boid_cohes) / 32;
            ay += (cy * st.boid_cohes) / 32;
        }

        /* Attractor / Predator viewport marker force */
        if (st.boid_mark_mode != BMARK_NONE) {
            int mdx = st.boid_mark_x - xi;
            int mdy = st.boid_mark_y - yi;
            int md2 = mdx * mdx + mdy * mdy;
            if (st.boid_mark_mode == BMARK_ATTRACT && md2 < 170 * 170) {
                int md = (int)ag_isqrt((unsigned)md2) + 20;
                /* Pull inward + gentle tangential swirl for graceful orbiting */
                ax += (mdx * 110 - mdy * 35) / md;
                ay += (mdy * 110 + mdx * 35) / md;
            } else if (st.boid_mark_mode == BMARK_PREDATOR && md2 < 115 * 115) {
                int md = (int)ag_isqrt((unsigned)md2) + 8;
                ax -= (mdx * 560) / md;
                ay -= (mdy * 560) / md;
            }
        }

        /* Clamp acceleration for smooth turning */
        ax = ag_clamp(ax, -95, 95);
        ay = ag_clamp(ay, -95, 95);

        int vx = vxi + ax;
        int vy = vyi + ay;
        int spd = (int)ag_isqrt((unsigned)(vx * vx + vy * vy));
        if (spd < 1) {
            vx = MIN_SPD;
            vy = 0;
            spd = MIN_SPD;
        } else if (spd < MIN_SPD) {
            vx = (vx * MIN_SPD) / spd;
            vy = (vy * MIN_SPD) / spd;
            spd = MIN_SPD;
        } else if (spd > MAX_SPD) {
            vx = (vx * MAX_SPD) / spd;
            vy = (vy * MAX_SPD) / spd;
            spd = MAX_SPD;
        }

        nvx[i] = vx;
        nvy[i] = vy;
        nnear[i] = per_cnt;

        sum_ux += (vx * 256) / spd;
        sum_uy += (vy * 256) / spd;
    }

    int max_x = VP_W << B_SHIFT;
    int max_y = VP_H << B_SHIFT;

    for (int i = 0; i < NUM_BOIDS; ++i) {
        for (int t = 3; t > 0; --t) {
            boids[i].tx[t] = boids[i].tx[t - 1];
            boids[i].ty[t] = boids[i].ty[t - 1];
        }
        boids[i].tx[0] = boids[i].x >> B_SHIFT;
        boids[i].ty[0] = boids[i].y >> B_SHIFT;

        boids[i].vx = nvx[i];
        boids[i].vy = nvy[i];
        boids[i].near_n = nnear[i];

        boids[i].x += (boids[i].vx * speed_mul) >> 7;
        boids[i].y += (boids[i].vy * speed_mul) >> 7;

        if (boids[i].x < 0) boids[i].x += max_x;
        else if (boids[i].x >= max_x) boids[i].x -= max_x;
        if (boids[i].y < 0) boids[i].y += max_y;
        else if (boids[i].y >= max_y) boids[i].y -= max_y;
    }

    ++st.gen[SIM_BOIDS];
    st.boid_pulse = (st.boid_pulse + 1) % 32;

    /* Flock alignment polarization metric (0..100%) */
    int ax_avg = sum_ux / NUM_BOIDS;
    int ay_avg = sum_uy / NUM_BOIDS;
    int mag = (int)ag_isqrt((unsigned)(ax_avg * ax_avg + ay_avg * ay_avg));
    return ag_clamp((mag * 100) / 256, 0, 100);
}

static void boids_click(int vx, int vy) {
    st.boid_mark_x = ag_clamp(vx, 8, VP_W - 8);
    st.boid_mark_y = ag_clamp(vy, 8, VP_H - 8);
    st.boid_mark_mode = (st.boid_tool == BMARK_PREDATOR) ? BMARK_PREDATOR : BMARK_ATTRACT;
    vf_set_toast(st.boid_mark_mode == BMARK_PREDATOR
                 ? "Placed Predator threat!"
                 : "Placed Flock Attractor!", 70);
}

static void boids_render(void) {
    /* Deep navy sky with subtle sonar grid */
    ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x070c16u);
    for (int x = VP_X + 44; x < VP_X + VP_W; x += 44) {
        ag_rect(x, VP_Y, 1, VP_H, 0x0d1526u);
    }
    for (int y = VP_Y + 44; y < VP_Y + VP_H; y += 44) {
        ag_rect(VP_X, y, VP_W, 1, 0x0d1526u);
    }

    /* Draw active Attractor or Predator pulsing beacon */
    if (st.boid_mark_mode != BMARK_NONE) {
        int mx = VP_X + st.boid_mark_x;
        int my = VP_Y + st.boid_mark_y;
        unsigned mc = (st.boid_mark_mode == BMARK_PREDATOR) ? 0xef4444u : 0x38bdf8u;
        unsigned mc2 = ag_blend(0x070c16u, mc, 110);
        int pulse_r = 10 + (st.boid_pulse / 2);
        vf_circle_clip(mx, my, pulse_r, mc2);
        vf_circle_clip(mx, my, 6, mc);
        vf_line_clip(mx - 4, my, mx + 4, my, 0xffffffu);
        vf_line_clip(mx, my - 4, mx, my + 4, 0xffffffu);
    }

    /* Draw slipstream tails and oriented triangle boids */
    for (int i = 0; i < NUM_BOIDS; ++i) {
        int cx = VP_X + (boids[i].x >> B_SHIFT);
        int cy = VP_Y + (boids[i].y >> B_SHIFT);

        /* Color smoothly shifts from cyan (solo) -> emerald -> warm gold (dense flock) */
        unsigned body_c;
        int nn = ag_clamp(boids[i].near_n, 0, 12);
        if (st.boid_mark_mode == BMARK_PREDATOR) {
            int mdx = (boids[i].x >> B_SHIFT) - st.boid_mark_x;
            int mdy = (boids[i].y >> B_SHIFT) - st.boid_mark_y;
            if (mdx * mdx + mdy * mdy < 85 * 85) {
                body_c = 0xfb7185u; /* startled coral near predator */
            } else {
                body_c = ag_blend(0x38bdf8u, 0x34d399u, (nn * 255) / 12);
            }
        } else if (nn <= 6) {
            body_c = ag_blend(0x38bdf8u, 0x34d399u, (nn * 255) / 6);
        } else {
            body_c = ag_blend(0x34d399u, 0xfbbf24u, ((nn - 6) * 255) / 6);
        }

        /* Draw fading wake segments (skip wrap-around jumps) */
        int px = cx, py = cy;
        for (int t = 0; t < 4; ++t) {
            int tx = VP_X + boids[i].tx[t];
            int ty = VP_Y + boids[i].ty[t];
            if (ag_abs(tx - px) < 24 && ag_abs(ty - py) < 24) {
                unsigned tc = ag_blend(0x070c16u, body_c, 150 - t * 32);
                vf_line_clip(px, py, tx, ty, tc);
            }
            px = tx;
            py = ty;
        }

        /* Exact integer orientation from velocity vector */
        int vx = boids[i].vx;
        int vy = boids[i].vy;
        int spd = (int)ag_isqrt((unsigned)(vx * vx + vy * vy));
        if (spd < 1) spd = 1;
        int fx = (vx * 256) / spd;
        int fy = (vy * 256) / spd;
        int rx = -fy;
        int ry = fx;

        int x0 = cx + (fx * 7) / 256;
        int y0 = cy + (fy * 7) / 256;
        int x1 = cx + (-fx * 4 - rx * 4) / 256;
        int y1 = cy + (-fy * 4 - ry * 4) / 256;
        int x2 = cx + (-fx * 4 + rx * 4) / 256;
        int y2 = cy + (-fy * 4 + ry * 4) / 256;

        vf_tri_clip(x0, y0, x1, y1, x2, y2, body_c);
        vf_px_clip(x0, y0, 0xffffffu); /* crisp bright nose tip */
    }
}

/* ============================================================================
 * UNIFIED SIMULATION DISPATCHER & BMP CAPTURE
 * ============================================================================ */

static void vf_init_all_engines(void) {
    life_init_lut();
    rd_init_lut();

    st.mode = SIM_LIFE;
    st.paused = 0;
    st.speed = 60;
    st.fps = 60;
    st.step_accum = 0;

    st.life_highlife = 0;
    st.life_brush = 0;

    st.ant_steps_per_frame = 24;
    st.ant_rule = 0;
    st.ant_next_click = 0;

    st.brain_density = 18;

    st.wire_tool = 0;
    st.wire_preset = 0;

    st.rd_preset = 0;
    st.rd_feed = 55;
    st.rd_kill = 62;

    st.boid_sep = 55;
    st.boid_align = 60;
    st.boid_cohes = 50;
    st.boid_tool = BMARK_ATTRACT;
    st.boid_mark_mode = BMARK_NONE;
    st.boid_mark_x = VP_W / 2;
    st.boid_mark_y = VP_H / 2;
    st.boid_pulse = 0;

    st.capture_seq = 0;
    st.capture_flash = 0;
    st.toast[0] = 0;
    st.toast_timer = 0;

    /* Preload rich default setups for all 6 labs */
    life_load_preset(0);        /* Gosper Glider Gun + Pulsar */
    ant_reset(0);               /* 4 symmetric colored ants */
    brain_load_preset(0);       /* Neural soup */
    wire_load_preset(0);        /* Digital Clocks + Cascaded XOR Gates */
    rd_load_preset(0, 90);      /* Coral Turing pattern pre-bloomed */
    boids_reset(0);             /* 96 flocking boids */

    spark_reset();
    spark_push(life_count());
}

static int vf_step_single_tick(int mode) {
    switch (mode) {
    case SIM_LIFE:   return life_step();
    case SIM_ANT:    return ant_step(st.ant_steps_per_frame);
    case SIM_BRAIN:  return brain_step();
    case SIM_WIRE:   return wire_step();
    case SIM_TURING: return rd_step(4);
    case SIM_BOIDS:  return boids_step();
    default:         return 0;
    }
}

static void vf_step_active_frame(void) {
    if (st.mode == SIM_ANT) {
        int mult = 1 + (st.speed * 2) / 100;
        int steps = ag_clamp((st.ant_steps_per_frame * mult + 1) / 2, 1, 180);
        spark_push(ant_step(steps));
        return;
    }
    if (st.mode == SIM_TURING) {
        int iters = 1 + (st.speed * 13) / 100;
        spark_push(rd_step(iters));
        return;
    }
    if (st.mode == SIM_BOIDS) {
        spark_push(boids_step());
        return;
    }

    /* Discrete cellular automata (Life, Brain, Wire): smooth speed accumulator */
    int rate;
    if (st.mode == SIM_WIRE) {
        rate = 12 + (st.speed * 116) / 100; /* ~0.1x .. 1.0x steps/frame */
    } else {
        rate = 10 + (st.speed * 180) / 100; /* ~0.08x .. 1.5x steps/frame */
    }
    st.step_accum += rate;
    int ticks = st.step_accum >> 7;
    if (ticks > 3) ticks = 3;
    st.step_accum &= 127;

    int m = st.metric_val;
    for (int i = 0; i < ticks; ++i) {
        if (st.mode == SIM_LIFE) m = life_step();
        else if (st.mode == SIM_BRAIN) m = brain_step();
        else if (st.mode == SIM_WIRE) m = wire_step();
    }
    if (ticks > 0) spark_push(m);
}

static void vf_render_active(void) {
    switch (st.mode) {
    case SIM_LIFE:   life_render();  break;
    case SIM_ANT:    ant_render();   break;
    case SIM_BRAIN:  brain_render(); break;
    case SIM_WIRE:   wire_render();  break;
    case SIM_TURING: rd_render();    break;
    case SIM_BOIDS:  boids_render(); break;
    default:         break;
    }
}

static void vf_select_mode(int mode) {
    if (mode < 0 || mode >= SIM_COUNT) return;
    st.mode = mode;
    st.step_accum = 0;
    spark_reset();
    switch (mode) {
    case SIM_LIFE:   spark_push(life_count()); break;
    case SIM_ANT:    spark_push(st.ant_flipped); break;
    case SIM_BRAIN: {
        int nf = 0;
        for (int i = 0; i < GPIX; ++i) nf += (brain_cur[i] == B_FIRING);
        spark_push(nf);
        break;
    }
    case SIM_WIRE: {
        int nh = 0;
        for (int i = 0; i < WPIX; ++i) nh += (wire_cur[i] == W_HEAD);
        spark_push(nh);
        break;
    }
    case SIM_TURING: spark_push(rd_step(1)); break;
    case SIM_BOIDS:  spark_push(50); break;
    default: break;
    }
}

static void vf_randomize_active(void) {
    spark_reset();
    switch (st.mode) {
    case SIM_LIFE:
        life_load_preset(3);
        spark_push(life_count());
        vf_set_toast("Life: Randomized soup", 70);
        break;
    case SIM_ANT:
        ant_reset(1);
        spark_push(st.ant_flipped);
        vf_set_toast("Ants: Randomized colony & seeds", 70);
        break;
    case SIM_BRAIN:
        brain_load_preset(0);
        spark_push(brain_step());
        vf_set_toast("Brain: Fresh neural soup", 70);
        break;
    case SIM_WIRE:
        wire_randomize();
        spark_push(wire_step());
        vf_set_toast("Wire: Injected live electron pulses", 70);
        break;
    case SIM_TURING:
        rd_load_preset(st.rd_preset, 50);
        spark_push(rd_step(1));
        vf_set_toast("Turing: Seeded fresh chemical dish", 70);
        break;
    case SIM_BOIDS:
        boids_reset(0);
        spark_push(boids_step());
        vf_set_toast("Boids: Scattered 96 boids", 70);
        break;
    default:
        break;
    }
}

static void vf_clear_active(void) {
    spark_reset();
    switch (st.mode) {
    case SIM_LIFE:
        life_clear();
        spark_push(0);
        vf_set_toast("Life: Cleared grid (click to paint)", 70);
        break;
    case SIM_ANT:
        ant_reset(0);
        spark_push(0);
        vf_set_toast("Ants: Cleared arena & reset 4 ants", 70);
        break;
    case SIM_BRAIN:
        brain_clear();
        spark_push(0);
        vf_set_toast("Brain: Cleared grid (click to spark)", 70);
        break;
    case SIM_WIRE:
        wire_clear();
        spark_push(0);
        vf_set_toast("Wire: Blank PCB (select Copper/Head)", 70);
        break;
    case SIM_TURING:
        rd_clear();
        spark_push(0);
        vf_set_toast("Turing: Cleared dish (click to drop V)", 70);
        break;
    case SIM_BOIDS:
        boids_reset(1);
        spark_push(boids_step());
        vf_set_toast("Boids: Reset calm ring & cleared marker", 70);
        break;
    default:
        break;
    }
}

static void vf_handle_viewport_click(int mx, int my) {
    int vx = mx - VP_X;
    int vy = my - VP_Y;
    int sx = ag_clamp(vx / 2, 0, GW - 1);
    int sy = ag_clamp(vy / 2, 0, GH - 1);
    int wx = ag_clamp(vx / 4, 0, WW - 1);
    int wy = ag_clamp(vy / 4, 0, WH - 1);

    switch (st.mode) {
    case SIM_LIFE:   life_click(sx, sy); break;
    case SIM_ANT:    ant_click(sx, sy); break;
    case SIM_BRAIN:  brain_click(sx, sy); break;
    case SIM_WIRE:   wire_click(wx, wy); break;
    case SIM_TURING:
        rd_drop_seed(wx, wy, 4);
        vf_set_toast("Dropped chemical V seed!", 60);
        break;
    case SIM_BOIDS:  boids_click(vx, vy); break;
    default:         break;
    }
}

/* ---- BMP Export (/home/user/vibeforge.bmp with sequence fallback) ---- */
static void vf_build_capture_path(char *out, int cap, int seq) {
    if (seq <= 0) {
        ag_scpy(out, "/home/user/vibeforge.bmp", cap);
        return;
    }
    const char *prefix = "/home/user/vibeforge-";
    int k = 0;
    while (prefix[k] && k < cap - 12) { out[k] = prefix[k]; ++k; }
    char num[16];
    ag_int_str(num, seq + 1);
    for (int i = 0; num[i] && k < cap - 6; ++i) out[k++] = num[i];
    const char *ext = ".bmp";
    for (int i = 0; ext[i] && k < cap - 1; ++i) out[k++] = ext[i];
    out[k] = 0;
}

static long vf_export_bmp(void) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int tries = 0; tries < 99; ++tries) {
        vf_build_capture_path(path, (int)sizeof(path), st.capture_seq);
        rc = ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
        if (rc != -VIBE_EEXIST) break;
        ++st.capture_seq;
    }
    if (rc >= 0) {
        ++st.capture_seq;
        char msg[96];
        int k = 0;
        const char *hdr = "Saved ";
        while (hdr[k]) { msg[k] = hdr[k]; ++k; }
        for (int i = 0; path[i] && k < 72; ++i) msg[k++] = path[i];
        msg[k++] = ' '; msg[k++] = '(';
        char sz[16];
        ag_int_str(sz, rc);
        for (int i = 0; sz[i] && k < 88; ++i) msg[k++] = sz[i];
        msg[k++] = 'B'; msg[k++] = ')'; msg[k] = 0;
        vf_set_toast(msg, 180);
        st.capture_flash = 60;
    } else {
        vf_set_toast("BMP export failed (check /home/user)", 150);
    }
    return rc;
}

/* ============================================================================
 * STUDIO UI CHROME, SPARKLINE & MODE CONTROLS
 * ============================================================================ */

static void vf_draw_sparkline(int x, int y, int w, int h, unsigned accent) {
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    int gx = x + 2, gy = y + 2, gw = w - 4, gh = h - 4;

    /* Subtle reference gridlines */
    ag_rect(gx, gy + gh / 4, gw, 1, 0x131a28u);
    ag_rect(gx, gy + gh / 2, gw, 1, 0x172033u);
    ag_rect(gx, gy + (gh * 3) / 4, gw, 1, 0x131a28u);

    if (st.spark_len <= 0) return;

    int vmin = st.spark[0], vmax = st.spark[0];
    for (int i = 1; i < st.spark_len; ++i) {
        if (st.spark[i] < vmin) vmin = st.spark[i];
        if (st.spark[i] > vmax) vmax = st.spark[i];
    }
    int span = vmax - vmin;
    if (span < 8) {
        vmin = ag_max(0, vmax - 8);
        span = ag_max(8, vmax - vmin);
    }

    unsigned fill_c = ag_blend(AG_WELL, accent, 55);
    int prev_px = -1, prev_py = -1;
    int start_x = gx + gw - st.spark_len;
    if (start_x < gx) start_x = gx;

    for (int i = 0; i < st.spark_len && i < gw; ++i) {
        int val = st.spark[i];
        int py = gy + gh - 2 - (((val - vmin) * (gh - 4)) / span);
        py = ag_clamp(py, gy + 1, gy + gh - 2);
        int px = start_x + i;
        if (py < gy + gh - 1) {
            ag_rect(px, py, 1, (gy + gh - 1) - py, fill_c);
        }
        if (prev_px >= 0) {
            ag_line(prev_px, prev_py, px, py, accent);
        } else {
            ag_px(px, py, accent);
        }
        prev_px = px;
        prev_py = py;
    }

    /* Highlight latest sample point */
    if (prev_px >= 0) {
        ag_rect(prev_px - 1, prev_py - 1, 2, 2, 0xffffffu);
    }
}

static void vf_draw_left_legend(void) {
    int lx = 4, ly = 243, lw = 88, lh = 50;
    ag_panel(lx, ly, lw, lh, AG_WELL, AG_BORDER);

    switch (st.mode) {
    case SIM_LIFE:
        ag_text(lx + 4, ly + 4, st.life_highlife ? "B36/S23" : "B3/S23", mode_accents[SIM_LIFE]);
        ag_rect(lx + 4, ly + 15, 7, 7, 0x38bdf8u); ag_text(lx + 14, ly + 15, "Newborn", AG_TEXT);
        ag_rect(lx + 4, ly + 26, 7, 7, 0x22c55eu); ag_text(lx + 14, ly + 26, "Mature", AG_TEXT);
        ag_rect(lx + 4, ly + 37, 7, 7, 0xc084fcu); ag_text(lx + 14, ly + 37, "Ancient", AG_TEXT);
        break;
    case SIM_ANT:
        ag_text(lx + 4, ly + 4, st.ant_rule ? "RULE RLLR" : "RULE RL", mode_accents[SIM_ANT]);
        ag_rect(lx + 4,  ly + 16, 8, 8, ants[0].head_rgb); ag_text(lx + 15, ly + 16, "A1", AG_TEXT);
        ag_rect(lx + 46, ly + 16, 8, 8, ants[1].head_rgb); ag_text(lx + 57, ly + 16, "A2", AG_TEXT);
        ag_rect(lx + 4,  ly + 30, 8, 8, ants[2].head_rgb); ag_text(lx + 15, ly + 30, "A3", AG_TEXT);
        ag_rect(lx + 46, ly + 30, 8, 8, ants[3].head_rgb); ag_text(lx + 57, ly + 30, "A4", AG_TEXT);
        break;
    case SIM_BRAIN:
        ag_text(lx + 4, ly + 4, "3-STATE", mode_accents[SIM_BRAIN]);
        ag_rect(lx + 4, ly + 15, 7, 7, 0x38bdf8u); ag_text(lx + 14, ly + 15, "Firing", AG_TEXT);
        ag_rect(lx + 4, ly + 26, 7, 7, 0x6366f1u); ag_text(lx + 14, ly + 26, "Refrac", AG_TEXT);
        ag_rect(lx + 4, ly + 37, 7, 7, 0x1e293bu); ag_text(lx + 14, ly + 37, "Ready", AG_MUTED);
        break;
    case SIM_WIRE:
        ag_text(lx + 4, ly + 4, "WIREWORLD", mode_accents[SIM_WIRE]);
        ag_rect(lx + 4, ly + 15, 7, 7, 0xf59e0bu); ag_text(lx + 14, ly + 15, "Copper", AG_TEXT);
        ag_rect(lx + 4, ly + 26, 7, 7, 0x38bdf8u); ag_text(lx + 14, ly + 26, "E-Head", AG_TEXT);
        ag_rect(lx + 4, ly + 37, 7, 7, 0xef4444u); ag_text(lx + 14, ly + 37, "E-Tail", AG_TEXT);
        break;
    case SIM_TURING: {
        ag_text(lx + 4, ly + 4, "GRAY-SCOTT", mode_accents[SIM_TURING]);
        ag_frame(lx + 4, ly + 15, lw - 8, 10, AG_BORDER);
        for (int i = 0; i < lw - 10; ++i) {
            ag_rect(lx + 5 + i, ly + 16, 1, 8, rd_lut[(i * 255) / (lw - 11)]);
        }
        char fk[20];
        fk[0] = 'F'; fk[1] = ':';
        int k = 2 + ag_int_str(fk + 2, st.rd_feed);
        fk[k++] = ' '; fk[k++] = 'k'; fk[k++] = ':';
        ag_int_str(fk + k, st.rd_kill);
        ag_text(lx + 4, ly + 32, fk, AG_TEXT);
        break;
    }
    case SIM_BOIDS:
        ag_text(lx + 4, ly + 4, "96 BOIDS", mode_accents[SIM_BOIDS]);
        ag_rect(lx + 4, ly + 15, 7, 7, 0x38bdf8u); ag_text(lx + 14, ly + 15, "Cruise", AG_TEXT);
        ag_rect(lx + 4, ly + 26, 7, 7, 0x34d399u); ag_text(lx + 14, ly + 26, "Flock", AG_TEXT);
        ag_rect(lx + 4, ly + 37, 7, 7, 0xef4444u);
        ag_text(lx + 14, ly + 37,
                st.boid_mark_mode == BMARK_PREDATOR ? "Predator"
                : (st.boid_mark_mode == BMARK_ATTRACT ? "Attract" : "Free"),
                AG_TEXT);
        break;
    default:
        break;
    }
}

static int vf_draw_ui(int clicked, int mx, int my, int *want_capture, int *want_step) {
    int keep_running = 1;
    unsigned accent = mode_accents[st.mode];

    /* Top bar with live PAUSED or FPS badge */
    char badge[20];
    if (st.paused) {
        ag_scpy(badge, "PAUSED", (int)sizeof(badge));
    } else {
        int k = ag_int_str(badge, st.fps);
        badge[k++] = ' '; badge[k++] = 'F'; badge[k++] = 'P'; badge[k++] = 'S'; badge[k] = 0;
    }
    ag_topbar("VibeForge", mode_subtitles[st.mode], badge);

    /* Viewport bezel strips */
    ag_rect(96, 24, 444, 5, AG_BG);
    ag_rect(96, 337, 444, 5, AG_BG);
    ag_rect(96, 29, 2, 308, AG_BG);
    ag_rect(538, 29, 2, 308, AG_BG);
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_BORDER2);

    /* ---- LEFT SIDEBAR: 6 Simulation Tabs + Legend + Tip ---- */
    ag_rect(0, 24, 96, 318, AG_PANEL);
    ag_rect(95, 24, 1, 318, AG_BORDER);
    ag_text(7, 30, "ALIFE [1-6]", AG_ACCENT);
    ag_rect(4, 40, 88, 1, AG_BORDER);

    for (int i = 0; i < SIM_COUNT; ++i) {
        int by = 44 + i * 32;
        if (ag_button(3, by, 90, 28, mode_labels[i], st.mode == i,
                      mode_accents[i], clicked, mx, my)) {
            vf_select_mode(i);
        }
    }

    ag_rect(4, 238, 88, 1, AG_BORDER);
    vf_draw_left_legend();

    ag_panel(4, 297, 88, 40, AG_WELL, AG_BORDER);
    ag_text(8, 301, "INTERACT", accent);
    ag_text_clip(8, 313, 80, mode_tip1[st.mode], AG_TEXT);
    ag_text_clip(8, 324, 80, mode_tip2[st.mode], AG_MUTED);

    /* ---- RIGHT SIDEBAR: Live Activity Sparkline + Mode Controls + Transport ---- */
    ag_rect(540, 24, 100, 318, AG_PANEL);
    ag_rect(540, 24, 1, 318, AG_BORDER);

    /* Activity header + live numeric value */
    ag_text(544, 28, mode_metric_names[st.mode], accent);
    char mnum[16];
    ag_int_str(mnum, st.metric_val);
    int mnw = ag_slen(mnum) * 6;
    ag_text(636 - mnw, 28, mnum, AG_TEXT);

    vf_draw_sparkline(544, 38, 92, 38, accent);

    /* Generation counter line */
    char gline[24];
    ag_scpy(gline, "Gen ", (int)sizeof(gline));
    ag_int_str(gline + 4, (long)st.gen[st.mode]);
    ag_text_clip(545, 80, 90, gline, AG_MUTED);
    ag_rect(544, 90, 92, 1, AG_BORDER);

    /* Mode-specific controls region: y = 94 .. 214 */
    switch (st.mode) {
    case SIM_LIFE: {
        ag_text(545, 95, "LIFE RULES", accent);
        if (ag_button(544, 106, 44, 18, "Life", !st.life_highlife, accent, clicked, mx, my)) {
            st.life_highlife = 0;
            vf_set_toast("Rule: Conway B3/S23", 60);
        }
        if (ag_button(592, 106, 44, 18, "HiLife", st.life_highlife, accent, clicked, mx, my)) {
            st.life_highlife = 1;
            vf_set_toast("Rule: HighLife B36/S23", 60);
        }

        ag_text(545, 129, "PRESETS", AG_MUTED);
        if (ag_button(544, 139, 44, 19, "Gun", 0, accent, clicked, mx, my)) {
            life_load_preset(0); spark_reset(); spark_push(life_count());
            vf_set_toast("Loaded Gosper Glider Gun", 70);
        }
        if (ag_button(592, 139, 44, 19, "Pulsar", 0, accent, clicked, mx, my)) {
            life_load_preset(1); spark_reset(); spark_push(life_count());
            vf_set_toast("Loaded Pulsar Triad", 70);
        }
        if (ag_button(544, 162, 44, 19, st.life_highlife ? "Replic" : "Acorn", 0, accent, clicked, mx, my)) {
            life_load_preset(2); spark_reset(); spark_push(life_count());
            vf_set_toast(st.life_highlife ? "Loaded HighLife Replicator" : "Loaded Acorn Methuselah", 70);
        }
        if (ag_button(592, 162, 44, 19, "Soup", 0, accent, clicked, mx, my)) {
            life_load_preset(3); spark_reset(); spark_push(life_count());
            vf_set_toast("Loaded Random Soup", 70);
        }

        const char *blbl = (st.life_brush == 0) ? "Brush: 3x3"
                         : (st.life_brush == 1 ? "Brush: 1x1" : "Brush: Gldr");
        if (ag_button(544, 186, 92, 20, blbl, 0, AG_ACCENT, clicked, mx, my)) {
            st.life_brush = (st.life_brush + 1) % 3;
        }
        break;
    }

    case SIM_ANT:
        ag_text(545, 95, "ANT COLONY", accent);
        ag_slider(544, 108, 92, 20, "Stp/F", &st.ant_steps_per_frame, 1, 120, clicked, mx, my);

        ag_text(545, 134, "TURNING RULE", AG_MUTED);
        if (ag_button(544, 145, 44, 20, "RL", st.ant_rule == 0, accent, clicked, mx, my)) {
            st.ant_rule = 0; ant_reset(0); spark_reset(); spark_push(0);
            vf_set_toast("Rule RL: Emergent highways", 70);
        }
        if (ag_button(592, 145, 44, 20, "RLLR", st.ant_rule == 1, accent, clicked, mx, my)) {
            st.ant_rule = 1; ant_reset(0); spark_reset(); spark_push(0);
            vf_set_toast("Rule RLLR: Symmetric crystals", 70);
        }

        if (ag_button(544, 171, 92, 20, "Highway +1k", 0, AG_ACCENT, clicked, mx, my)) {
            spark_push(ant_step(1000));
            vf_set_toast("Fast-forwarded +1000 ant steps", 70);
        }
        break;

    case SIM_BRAIN:
        ag_text(545, 95, "NEURAL LAB", accent);
        ag_slider(544, 108, 92, 20, "Dens%", &st.brain_density, 5, 50, clicked, mx, my);

        ag_text(545, 134, "PATTERNS", AG_MUTED);
        if (ag_button(544, 145, 44, 20, "Soup", 0, accent, clicked, mx, my)) {
            brain_load_preset(0); spark_reset(); spark_push(brain_step());
            vf_set_toast("Brian's Brain: Neural soup", 70);
        }
        if (ag_button(592, 145, 44, 20, "Ring", 0, accent, clicked, mx, my)) {
            brain_load_preset(1); spark_reset(); spark_push(brain_step());
            vf_set_toast("Brian's Brain: Mandala ring", 70);
        }
        if (ag_button(544, 170, 92, 20, "Glider Clash", 0, AG_ACCENT2, clicked, mx, my)) {
            brain_load_preset(2); spark_reset(); spark_push(brain_step());
            vf_set_toast("Brian's Brain: Glider collision", 70);
        }
        break;

    case SIM_WIRE:
        ag_text(545, 95, "PAINT TOOL", accent);
        if (ag_button(544, 106, 44, 19, "Copper", st.wire_tool == 0, 0xf59e0bu, clicked, mx, my)) {
            st.wire_tool = 0;
        }
        if (ag_button(592, 106, 44, 19, "Head", st.wire_tool == 1, 0x38bdf8u, clicked, mx, my)) {
            st.wire_tool = 1;
        }
        if (ag_button(544, 129, 44, 19, "Tail", st.wire_tool == 2, 0xef4444u, clicked, mx, my)) {
            st.wire_tool = 2;
        }
        if (ag_button(592, 129, 44, 19, "Erase", st.wire_tool == 3, AG_MUTED, clicked, mx, my)) {
            st.wire_tool = 3;
        }

        ag_text(545, 154, "CIRCUITS", AG_MUTED);
        if (ag_button(544, 165, 92, 19, "Clock + XOR", st.wire_preset == 0, accent, clicked, mx, my)) {
            wire_load_preset(0); spark_reset(); spark_push(wire_step());
            vf_set_toast("Loaded Digital Clocks + XOR Gates", 80);
        }
        if (ag_button(544, 188, 92, 19, "Diode Bus", st.wire_preset == 1, accent, clicked, mx, my)) {
            wire_load_preset(1); spark_reset(); spark_push(wire_step());
            vf_set_toast("Loaded 4-Channel Diode Bus", 80);
        }
        break;

    case SIM_TURING:
        ag_text(545, 95, "GRAY-SCOTT", accent);
        ag_slider(544, 106, 92, 19, "Feed", &st.rd_feed, 10, 80, clicked, mx, my);
        ag_slider(544, 129, 92, 19, "Kill", &st.rd_kill, 45, 70, clicked, mx, my);

        ag_text(545, 153, "MORPHOGENESIS", AG_MUTED);
        if (ag_button(544, 163, 44, 19, "Coral", st.rd_preset == 0, accent, clicked, mx, my)) {
            rd_load_preset(0, 90); spark_reset(); spark_push(rd_step(1));
            vf_set_toast("Turing: Coral (F=0.055 k=0.062)", 80);
        }
        if (ag_button(592, 163, 44, 19, "Spots", st.rd_preset == 1, accent, clicked, mx, my)) {
            rd_load_preset(1, 90); spark_reset(); spark_push(rd_step(1));
            vf_set_toast("Turing: Spots (F=0.030 k=0.062)", 80);
        }
        if (ag_button(544, 186, 44, 19, "Stripe", st.rd_preset == 2, accent, clicked, mx, my)) {
            rd_load_preset(2, 90); spark_reset(); spark_push(rd_step(1));
            vf_set_toast("Turing: Stripes (F=0.040 k=0.060)", 80);
        }
        if (ag_button(592, 186, 44, 19, "Divide", st.rd_preset == 3, accent, clicked, mx, my)) {
            rd_load_preset(3, 90); spark_reset(); spark_push(rd_step(1));
            vf_set_toast("Turing: Mitosis (F=0.037 k=0.065)", 80);
        }
        break;

    case SIM_BOIDS:
        ag_text(545, 95, "FLOCK RULES", accent);
        ag_slider(544, 106, 92, 19, "Sep",   &st.boid_sep,   0, 100, clicked, mx, my);
        ag_slider(544, 129, 92, 19, "Align", &st.boid_align, 0, 100, clicked, mx, my);
        ag_slider(544, 152, 92, 19, "Cohes", &st.boid_cohes, 0, 100, clicked, mx, my);

        ag_text(545, 175, "CLICK MARKER", AG_MUTED);
        if (ag_button(544, 186, 30, 19, "Attr", st.boid_tool == BMARK_ATTRACT, 0x38bdf8u, clicked, mx, my)) {
            st.boid_tool = BMARK_ATTRACT;
            if (st.boid_mark_mode != BMARK_NONE) st.boid_mark_mode = BMARK_ATTRACT;
        }
        if (ag_button(576, 186, 30, 19, "Pred", st.boid_tool == BMARK_PREDATOR, 0xef4444u, clicked, mx, my)) {
            st.boid_tool = BMARK_PREDATOR;
            if (st.boid_mark_mode != BMARK_NONE) st.boid_mark_mode = BMARK_PREDATOR;
        }
        if (ag_button(608, 186, 28, 19, "Off", st.boid_mark_mode == BMARK_NONE, AG_MUTED, clicked, mx, my)) {
            st.boid_mark_mode = BMARK_NONE;
            vf_set_toast("Cleared attractor/predator", 60);
        }
        break;

    default:
        break;
    }

    /* ---- GLOBAL TRANSPORT & EXPORT CONTROLS (y = 216 .. 337) ---- */
    ag_rect(544, 214, 92, 1, AG_BORDER);
    ag_slider(544, 219, 92, 19, "Speed", &st.speed, 1, 100, clicked, mx, my);

    if (ag_button(544, 243, 50, 20, st.paused ? "Play" : "Pause",
                  st.paused, st.paused ? AG_WARN : AG_OK, clicked, mx, my)) {
        st.paused = !st.paused;
    }
    if (ag_button(598, 243, 38, 20, "Step", 0, AG_ACCENT, clicked, mx, my)) {
        *want_step = 1;
    }

    if (ag_button(544, 267, 44, 20, "Rand", 0, AG_ACCENT, clicked, mx, my)) {
        vf_randomize_active();
    }
    if (ag_button(592, 267, 44, 20, "Clear", 0, AG_WARN, clicked, mx, my)) {
        vf_clear_active();
    }

    if (ag_button(544, 291, 92, 20,
                  st.capture_flash > 0 ? "Saved BMP!" : "Export [S]",
                  st.capture_flash > 0,
                  st.capture_flash > 0 ? AG_OK : AG_ACCENT2, clicked, mx, my)) {
        *want_capture = 1;
    }
    if (ag_button(544, 315, 92, 21, "Quit [Q]", 0, AG_DANGER, clicked, mx, my)) {
        keep_running = 0;
    }

    /* Status Bar */
    const char *left_msg = (st.toast_timer > 0 && st.toast[0])
        ? st.toast
        : "[1-6] Lab  [Spc] Play/Pause  [N] Step  [R] Rand  [C] Clear  [S] BMP  [Q] Quit";
    char right_msg[32];
    ag_scpy(right_msg, st.mode == SIM_BOIDS ? "440x308  "
                     : (st.mode == SIM_WIRE || st.mode == SIM_TURING ? "110x77   " : "220x154  "),
            (int)sizeof(right_msg));
    int rk = ag_slen(right_msg);
    const char *mn = mode_labels[st.mode] + 2;
    for (int i = 0; mn[i] && rk < (int)sizeof(right_msg) - 1; ++i) right_msg[rk++] = mn[i];
    right_msg[rk] = 0;
    ag_statusbar(left_msg, right_msg);

    if (st.toast_timer > 0) --st.toast_timer;
    if (st.capture_flash > 0) --st.capture_flash;

    return keep_running;
}

/* ============================================================================
 * CLI HELP & OFFSCREEN SELF-TEST (ALL 6 ENGINES + WIREWORLD XOR PROOF + BMP)
 * ============================================================================ */

static void vf_print_usage(void) {
    vibe_print("VibeForge -- 6-Mode Artificial Life, Cellular Automata & Boids Lab (640x360)\n");
    vibe_print("Usage: vibeforge [--help | --self-test]\n\n");
    vibe_print("Modes:\n");
    vibe_print("  (default)    Launch interactive 640x360 Artificial Life laboratory\n");
    vibe_print("  --help       Print this help message and exit\n");
    vibe_print("  --self-test  Verify all 6 engines offscreen, export test BMP, exit 0\n\n");
    vibe_print("Simulations:\n");
    vibe_print("  1  Game of Life / HighLife  (Toroidal age-colored grid, Gun/Pulsar/Acorn/Soup)\n");
    vibe_print("  2  Langton's Ant Colony     (4 colored ants, emergent highways, steps/frame)\n");
    vibe_print("  3  Brian's Brain            (3-state Firing / Refractory / Ready neural waves)\n");
    vibe_print("  4  Wireworld Electronics    (Working digital clocks, diodes & XOR logic gates)\n");
    vibe_print("  5  Reaction-Diffusion       (Fixed-point Gray-Scott Coral / Spots / Stripes)\n");
    vibe_print("  6  Boids Flocking           (96 triangle boids, Sep/Align/Cohes, Attr/Pred)\n\n");
    vibe_print("Keyboard Shortcuts:\n");
    vibe_print("  1..6         Switch simulation lab\n");
    vibe_print("  Space        Play / Pause simulation\n");
    vibe_print("  N            Single step\n");
    vibe_print("  R            Randomize current simulation\n");
    vibe_print("  C            Clear current simulation\n");
    vibe_print("  S            Export viewport BMP (/home/user/vibeforge.bmp)\n");
    vibe_print("  [ / ]        Decrease / Increase Speed\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

static int vf_verify_viewport_nonuniform(void) {
    unsigned first = ag_fb[VP_Y * AG_W + VP_X];
    int diff = 0;
    for (int y = 0; y < VP_H; y += 6) {
        const unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; x += 9) {
            if (row[x] != first) ++diff;
        }
    }
    return diff >= 24;
}

static int vf_verify_wireworld_xor_gate(void) {
    /* Case 1: 1 XOR 0 -> must produce output head at (42, 23) with zero leak into B */
    wire_clear();
    wire_hline(34, 37, 20);
    wire_hline(34, 37, 26);
    wire_build_xor(38, 23);
    wire_hline(41, 46, 23);
    wire_set(36, 20, W_HEAD);
    wire_set(35, 20, W_TAIL);

    int out_seen_10 = 0;
    int leak_b = 0;
    for (int t = 0; t < 12; ++t) {
        wire_step();
        if (wire_cur[23 * WW + 43] == W_HEAD) ++out_seen_10;
        if (wire_cur[26 * WW + 36] == W_HEAD) ++leak_b;
    }
    if (out_seen_10 != 1 || leak_b != 0) return 0;

    /* Case 2: 1 XOR 1 -> destructive cancellation -> ZERO output at (43, 23) */
    wire_clear();
    wire_hline(34, 37, 20);
    wire_hline(34, 37, 26);
    wire_build_xor(38, 23);
    wire_hline(41, 46, 23);
    wire_set(36, 20, W_HEAD);
    wire_set(35, 20, W_TAIL);
    wire_set(36, 26, W_HEAD);
    wire_set(35, 26, W_TAIL);

    int out_seen_11 = 0;
    for (int t = 0; t < 12; ++t) {
        wire_step();
        if (wire_cur[23 * WW + 43] == W_HEAD) ++out_seen_11;
    }
    return out_seen_11 == 0;
}

static int vf_run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibeforge: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibeforge: alloc scratch failed\n");
            return 1;
        }
    }

    vf_init_all_engines();

    /* 1. Verify Game of Life / HighLife evolution */
    life_load_preset(0);
    unsigned h0 = vu_crc32_update(0u, life_cur, sizeof(life_cur));
    int pop0 = life_count();
    int pop1 = 0;
    for (int i = 0; i < 36; ++i) pop1 = life_step();
    unsigned h1 = vu_crc32_update(0u, life_cur, sizeof(life_cur));
    life_render();
    if (h0 == h1 || pop1 <= pop0 || !vf_verify_viewport_nonuniform()) {
        vibe_print("vibeforge: life self-test failed\n");
        return 1;
    }

    /* 2. Verify Langton's Ant Colony evolution */
    ant_reset(0);
    int ax0 = ants[0].x, ay0 = ants[0].y;
    int flipped = ant_step(400);
    ant_render();
    if (flipped < 40 || (ants[0].x == ax0 && ants[0].y == ay0) || !vf_verify_viewport_nonuniform()) {
        vibe_print("vibeforge: ant self-test failed\n");
        return 1;
    }

    /* 3. Verify Brian's Brain evolution */
    brain_load_preset(0);
    unsigned bh0 = vu_crc32_update(0u, brain_cur, sizeof(brain_cur));
    int bfire = 0;
    for (int i = 0; i < 20; ++i) bfire = brain_step();
    unsigned bh1 = vu_crc32_update(0u, brain_cur, sizeof(brain_cur));
    int brefrac = 0;
    for (int i = 0; i < GPIX; ++i) brefrac += (brain_cur[i] == B_REFRAC);
    brain_render();
    if (bh0 == bh1 || bfire <= 0 || brefrac <= 0 || !vf_verify_viewport_nonuniform()) {
        vibe_print("vibeforge: brain self-test failed\n");
        return 1;
    }

    /* 4. Verify Wireworld XOR truth table + full preloaded Clock+XOR circuit evolution */
    if (!vf_verify_wireworld_xor_gate()) {
        vibe_print("vibeforge: wireworld XOR gate logic failed\n");
        return 1;
    }
    wire_load_preset(0);
    unsigned wh0 = vu_crc32_update(0u, wire_cur, sizeof(wire_cur));
    int wheads = 0;
    for (int i = 0; i < 40; ++i) wheads = wire_step();
    unsigned wh1 = vu_crc32_update(0u, wire_cur, sizeof(wire_cur));
    wire_render();
    if (wh0 == wh1 || wheads <= 0 || !vf_verify_viewport_nonuniform()) {
        vibe_print("vibeforge: wireworld circuit self-test failed\n");
        return 1;
    }

    /* 5. Verify Reaction-Diffusion (Gray-Scott) evolution */
    rd_load_preset(0, 0);
    const short *v_before = st.rd_flip ? rd_v1 : rd_v0;
    unsigned rh0 = vu_crc32_update(0u, v_before, sizeof(rd_v0));
    int r_avg = rd_step(80);
    const short *v_after = st.rd_flip ? rd_v1 : rd_v0;
    unsigned rh1 = vu_crc32_update(0u, v_after, sizeof(rd_v0));
    int vmax = 0;
    for (int i = 0; i < WPIX; ++i) {
        if ((int)v_after[i] > vmax) vmax = (int)v_after[i];
    }
    rd_render();
    if (rh0 == rh1 || r_avg <= 0 || vmax < 1500 || !vf_verify_viewport_nonuniform()) {
        vibe_print("vibeforge: reaction-diffusion self-test failed\n");
        return 1;
    }

    /* 6. Verify Boids Flocking evolution + attractor interaction */
    boids_reset(0);
    int bx0[NUM_BOIDS], by0[NUM_BOIDS];
    for (int i = 0; i < NUM_BOIDS; ++i) {
        bx0[i] = boids[i].x;
        by0[i] = boids[i].y;
    }
    st.boid_mark_mode = BMARK_ATTRACT;
    st.boid_mark_x = VP_W / 2;
    st.boid_mark_y = VP_H / 2;
    int align_pct = 0;
    for (int i = 0; i < 30; ++i) align_pct = boids_step();
    int moved = 0;
    for (int i = 0; i < NUM_BOIDS; ++i) {
        if (boids[i].x != bx0[i] || boids[i].y != by0[i]) ++moved;
    }
    st.mode = SIM_BOIDS;
    spark_reset();
    spark_push(align_pct);
    int dcap = 0, dstep = 0;
    vf_draw_ui(0, -1, -1, &dcap, &dstep);
    boids_render();
    if (moved < 90 || !vf_verify_viewport_nonuniform()) {
        vibe_print("vibeforge: boids self-test failed\n");
        return 1;
    }

    /* Render showcase Reaction-Diffusion Coral frame for test BMP export */
    st.mode = SIM_TURING;
    rd_load_preset(0, 140);
    vf_draw_ui(0, -1, -1, &dcap, &dstep);
    rd_render();

    const char *test_bmp = "/home/user/vibeforge-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, VP_X, VP_Y, VP_W, VP_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibeforge: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibeforge: bmp export failed\n");
        return 1;
    }

    vibe_print("vibeforge: OK\n");
    return 0;
}

/* ============================================================================
 * MAIN INTERACTIVE LOOP
 * ============================================================================ */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            vf_print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return vf_run_self_test();
        }
        vibe_print("vibeforge: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        vf_print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibeforge: failed to initialize 640x360 canvas\n");
        return 1;
    }

    vf_init_all_engines();

    unsigned long fps_ms = (unsigned long)vibe_clock_ms();
    int fps_frames = 0;
    int running = 1;

    while (running) {
        unsigned long frame_start = (unsigned long)vibe_clock_ms();
        int want_capture = 0;
        int want_step = 0;

        /* Drain pending keyboard events */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '6') {
                vf_select_mode((int)(k - '1'));
            } else if (k == ' ') {
                st.paused = !st.paused;
            } else if (k == 'n' || k == 'N') {
                want_step = 1;
            } else if (k == 'r' || k == 'R') {
                vf_randomize_active();
            } else if (k == 'c' || k == 'C') {
                vf_clear_active();
            } else if (k == 's' || k == 'S') {
                want_capture = 1;
            } else if (k == '[') {
                st.speed = ag_clamp(st.speed - 5, 1, 100);
            } else if (k == ']') {
                st.speed = ag_clamp(st.speed + 5, 1, 100);
            }
        }
        if (!running) break;

        /* Poll mouse click */
        int clicked = 0, mx = -1, my = -1;
        long cl = vibe_click();
        if (cl < 0) break;
        if (cl > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
            vf_handle_viewport_click(mx, my);
        }

        /* Draw Studio Chrome + Sidebars and process widget interactions */
        if (!vf_draw_ui(clicked, mx, my, &want_capture, &want_step)) {
            break;
        }

        /* Advance simulation */
        if (want_step) {
            st.paused = 1;
            spark_push(vf_step_single_tick(st.mode));
        } else if (!st.paused) {
            vf_step_active_frame();
        }

        /* Render active simulation viewport */
        vf_render_active();

        /* Export BMP after rendering fresh viewport pixels */
        if (want_capture) {
            vf_export_bmp();
            int icap = 0, istep = 0;
            vf_draw_ui(0, -1, -1, &icap, &istep);
        }

        /* Present framebuffer to VibeOS */
        if (ag_present() < 0) break;

        /* Live FPS measurement */
        ++fps_frames;
        unsigned long now_ms = (unsigned long)vibe_clock_ms();
        unsigned long fps_dt = now_ms - fps_ms;
        if (fps_dt >= 500ul) {
            st.fps = (int)(((unsigned long)fps_frames * 1000ul) / fps_dt);
            if (st.fps > 999) st.fps = 999;
            fps_frames = 0;
            fps_ms = now_ms;
        }

        /* Cooperative ~60 FPS pacing */
        unsigned long elapsed = now_ms - frame_start;
        if (elapsed < 16ul) {
            vibe_sleep((unsigned)(16ul - elapsed));
        } else {
            vibe_sleep(0u);
        }
    }

    return 0;
}
