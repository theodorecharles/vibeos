/* VibeRacer - 60 FPS OutRun-Style Pseudo-3D Arcade Highway Racer for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer fixed-point math, zero host libc; uses art_gfx.h & vibe_util.h. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Engine Constants (Pure Integer Fixed-Point) --- */
#define TRACK_SEGS       900
#define SEG_LEN          200
#define TRACK_LEN        (TRACK_SEGS * SEG_LEN)   /* 180,000 world units/lap */
#define DRAW_DIST        150
#define PLAYER_Z_OFFSET  1000                     /* Camera sits 5 segs behind car */
#define HORIZON_Y        158
#define CAM_H            1100
#define CAM_DEPTH        160
#define ROAD_HALF_W      1500
#define TOTAL_LAPS       3

#define MAX_TRAFFIC      16
#define NUM_RACERS       11                       /* Race against 11 rivals => POS 1..12 */
#define MAX_PARTICLES    96

#define TRACK_COAST      0
#define TRACK_CYBER      1
#define TRACK_ALPINE     2
#define NUM_TRACKS       3

enum PropKind {
    PROP_NONE = 0,
    PROP_PALM,
    PROP_PINE,
    PROP_PYLON,
    PROP_SIGN_DIST,
    PROP_CHEVRON_R,
    PROP_CHEVRON_L,
    PROP_POST
};

enum ArchKind {
    ARCH_NONE = 0,
    ARCH_START,
    ARCH_NEON,
    ARCH_TIMBER
};

typedef struct {
    int y;                  /* Road elevation at segment start */
    int curve;              /* Curvature in 1/16 world units per seg^2 */
    unsigned char prop_l;
    unsigned char prop_r;
    unsigned char arch;
    unsigned char sign_id;
} TrackSeg;

typedef struct {
    int sx;                 /* Screen X of road center */
    int sy;                 /* Screen Y of road surface */
    int rw;                 /* Projected road half-width in pixels */
    int clip_y;             /* Hill-crest occlusion ceiling */
    int seg_idx;
    int valid;
} SegProj;

typedef struct {
    int z;                  /* Wrapped track Z [0..TRACK_LEN-1] */
    long total_z;           /* Cumulative distance for genuine POS calculation */
    int x;                  /* Lateral world X [-1200..+1200] */
    int target_x;
    int speed;              /* World units per frame */
    int base_speed;
    int color_id;           /* 0..3 livery */
    int is_racer;           /* 1 = race rival, 0 = ambient traffic */
    int passed_flag;
    int bounce_vx;
    int lane_timer;
} RivalCar;

typedef struct {
    int x, y;               /* Q4 fixed-point screen coords */
    int vx, vy;             /* Q4 velocity per frame */
    int life;
    int max_life;
    unsigned color;
    int size;
} Particle;

typedef struct {
    const char *name;
    const char *short_name;
    unsigned sky_top;
    unsigned sky_mid;
    unsigned sky_hor;
    unsigned sun_top;
    unsigned sun_bot;
    unsigned sun_glow;
    unsigned mtn_far;
    unsigned mtn_far_hi;
    unsigned mtn_near;
    unsigned mtn_near_hi;
    unsigned grass_a;
    unsigned grass_b;
    unsigned road_a;
    unsigned road_b;
    unsigned curb_a;
    unsigned curb_b;
    unsigned lane_col;
    unsigned edge_col;
    unsigned fog_col;
    unsigned accent;
    unsigned grid_col;      /* Non-zero draws glowing synthwave ground grid lines */
    int sky_style;          /* 0=sunset coast, 1=cyber night, 2=alpine daylight */
} TrackTheme;

static const TrackTheme track_themes[NUM_TRACKS] = {
    /* 0: Sunset Coast (Classic OutRun Synthwave) */
    {
        "SUNSET COAST", "1:COAST",
        0x140c36u, 0x7c1d6fu, 0xff7b39u,
        0xfff07cu, 0xec2f7bu, 0xff5e5bu,
        0x331652u, 0x7a2b6du, 0x1b0e36u, 0x451a58u,
        0x1e6b48u, 0x18573bu,
        0x2e313du, 0x262934u,
        0xef233cu, 0xf8fafcu,
        0xf8fafcu, 0xe2e8f0u,
        0xc95569u, 0xff6b35u, 0u, 0
    },
    /* 1: Cyber Neon Highway */
    {
        "CYBER NEON HIGHWAY", "2:CYBER",
        0x060718u, 0x1d1048u, 0x6b186bu,
        0xf43f8eu, 0x22d3eeu, 0xa855f7u,
        0x140d33u, 0x3b1f6eu, 0x0b0a20u, 0x22d3eeu,
        0x110c28u, 0x0c081eu,
        0x181a28u, 0x121420u,
        0xf43f5eu, 0xe0faffu,
        0x22d3eeu, 0xf43f8eu,
        0x36144du, 0x22d3eeu, 0x38bdf8u, 1
    },
    /* 2: Alpine Pass */
    {
        "ALPINE PASS", "3:ALPINE",
        0x164a8au, 0x4fa3d9u, 0xf8cfa0u,
        0xfffbe0u, 0xffb84du, 0xffe0a3u,
        0x3b5878u, 0xeef6ffu, 0x234438u, 0x396b52u,
        0x2d6a3eu, 0x245633u,
        0x3c414du, 0x333844u,
        0xdc2626u, 0xf8fafcu,
        0xfacc15u, 0xf1f5f9u,
        0x8fb5c9u, 0x38bdf8u, 0u, 2
    }
};

/* --- Game State --- */
static TrackSeg track[TRACK_SEGS];
static SegProj seg_proj[DRAW_DIST];
static RivalCar rivals[MAX_TRAFFIC];
static Particle particles[MAX_PARTICLES];

static int cur_track = TRACK_COAST;
static int player_z = 0;
static long player_total_z = 0;
static int player_x = 0;
static int player_speed = 0;
static int bounce_vx = 0;

static int steer_left_ticks = 0;
static int steer_right_ticks = 0;
static int gas_ticks = 0;
static int brake_ticks = 0;
static int auto_gas = 1;
static int steer_visual = 0;      /* -100..+100 smoothed visual bank */

static int turbo_charge = 1000;   /* 0..1000 */
static int turbo_burst = 0;
static int turbo_active = 0;
static int braking_now = 0;
static int gas_now = 0;
static int offroad_now = 0;

static int cur_lap = 1;
static unsigned lap_ms = 0;
static unsigned total_race_ms = 0;
static unsigned best_lap_ms[NUM_TRACKS] = { 0u, 0u, 0u };
static unsigned last_lap_ms = 0;
static int race_pos = 12;
static int overtakes = 0;
static int frame_num = 0;
static int ms_rem_acc = 0;        /* Exact 60Hz -> 1000ms accumulator */

static int paused = 0;
static int finished = 0;
static int want_quit = 0;

static int sky_offset = 0;        /* Horizontal parallax scroll in pixels*16 */
static int shake_ticks = 0;
static int hit_cd = 0;

static char toast_msg[64];
static unsigned toast_col = 0x38bdf8u;
static int toast_ticks = 0;

static char banner_msg[48];
static char banner_sub[48];
static int banner_ticks = 0;

static unsigned rng_state = 0x9e3779b9u;

/* --- Fast Integer Helpers & String Utils --- */
static unsigned next_rng(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static int wrap_seg(int idx) {
    idx %= TRACK_SEGS;
    if (idx < 0) idx += TRACK_SEGS;
    return idx;
}

static int wrap_z(int z) {
    z %= TRACK_LEN;
    if (z < 0) z += TRACK_LEN;
    return z;
}

static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void str_cat_uint(char *dst, int cap, unsigned v) {
    char tmp[16];
    ag_int_str(tmp, (long)v);
    str_cat(dst, cap, tmp);
}

static void format_time_ms(char *out, unsigned ms) {
    if (ms == 0u) {
        ag_scpy(out, "--:--.--", 16);
        return;
    }
    unsigned total_cs = ms / 10u;
    unsigned cs = total_cs % 100u;
    unsigned total_s = total_cs / 100u;
    unsigned sec = total_s % 60u;
    unsigned min = total_s / 60u;
    if (min > 99u) min = 99u;
    out[0] = (char)('0' + (min / 10u));
    out[1] = (char)('0' + (min % 10u));
    out[2] = ':';
    out[3] = (char)('0' + (sec / 10u));
    out[4] = (char)('0' + (sec % 10u));
    out[5] = '.';
    out[6] = (char)('0' + (cs / 10u));
    out[7] = (char)('0' + (cs % 10u));
    out[8] = 0;
}

static void set_toast(const char *msg, unsigned col, int ticks) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_col = col;
    toast_ticks = ticks;
}

static void set_banner(const char *title, const char *sub, int ticks) {
    ag_scpy(banner_msg, title, (int)sizeof(banner_msg));
    ag_scpy(banner_sub, sub ? sub : "", (int)sizeof(banner_sub));
    banner_ticks = ticks;
}

/* --- Persistent Best Lap Times (/home/user/viberacer.scores) --- */
static int serialize_scores(char *buf, int cap) {
    buf[0] = 0;
    str_cat(buf, cap, "VIBERACER_SCORES 1\n");
    for (int t = 0; t < NUM_TRACKS; ++t) {
        str_cat(buf, cap, "TRACK ");
        str_cat_uint(buf, cap, (unsigned)t);
        str_cat(buf, cap, " ");
        str_cat_uint(buf, cap, best_lap_ms[t]);
        str_cat(buf, cap, "\n");
    }
    return ag_slen(buf);
}

static int parse_scores_buf(const char *buf, int len, unsigned out_best[NUM_TRACKS]) {
    int found = 0;
    int i = 0;
    while (i < len) {
        while (i < len && (buf[i] == ' ' || buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\t'))
            ++i;
        if (i + 6 < len &&
            buf[i] == 'T' && buf[i + 1] == 'R' && buf[i + 2] == 'A' &&
            buf[i + 3] == 'C' && buf[i + 4] == 'K' && buf[i + 5] == ' ') {
            i += 6;
            int tid = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                tid = tid * 10 + (buf[i] - '0');
                ++i;
            }
            while (i < len && buf[i] == ' ') ++i;
            unsigned ms = 0u;
            int digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                ms = ms * 10u + (unsigned)(buf[i] - '0');
                ++digits;
                ++i;
            }
            if (digits > 0 && tid >= 0 && tid < NUM_TRACKS && ms >= 1000u) {
                if (out_best[tid] == 0u || ms < out_best[tid]) out_best[tid] = ms;
                ++found;
            }
        }
        while (i < len && buf[i] != '\n') ++i;
    }
    return found;
}

static void make_numbered_path(char *out, int cap, const char *base, int idx, const char *ext) {
    out[0] = 0;
    str_cat(out, cap, base);
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_uint(out, cap, (unsigned)idx);
    }
    str_cat(out, cap, ext);
}

static void load_scores(void) {
    char buf[512];
    char path[64];
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/viberacer", idx, ".scores");
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            parse_scores_buf(buf, (int)n, best_lap_ms);
        } else if (idx > 2) {
            break;
        }
    }
}

static int save_scores(void) {
    char buf[256];
    char path[64];
    int len = serialize_scores(buf, (int)sizeof(buf));
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/viberacer", idx, ".scores");
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) return 1;
        if (rc != -VIBE_EEXIST) return 0;
    }
    return 0;
}

static long save_screenshot_interactive(char *saved_path, int cap) {
    for (int idx = 1; idx <= 32; ++idx) {
        make_numbered_path(saved_path, cap, "/home/user/viberacer", idx, ".bmp");
        long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* --- Clipped Drawing Primitives --- */
static inline void draw_hline(int x0, int x1, int y, unsigned rgb) {
    if ((unsigned)y >= (unsigned)AG_H) return;
    if (x0 < 0) x0 = 0;
    if (x1 > AG_W) x1 = AG_W;
    if (x0 >= x1) return;
    unsigned *row = ag_fb + y * AG_W;
    rgb &= 0xffffffu;
    for (int x = x0; x < x1; ++x) row[x] = rgb;
}

static void fill_rect_clip(int x, int y, int w, int h, unsigned rgb, int clip_y) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, 0);
    int y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, AG_W);
    int y1 = ag_min(y + h, ag_min(clip_y, AG_H));
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static void fill_rect_a_clip(int x, int y, int w, int h, unsigned rgb, int a, int clip_y) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (a >= 255) { fill_rect_clip(x, y, w, h, rgb, clip_y); return; }
    int x0 = ag_max(x, 0);
    int y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, AG_W);
    int y1 = ag_min(y + h, ag_min(clip_y, AG_H));
    if (x0 >= x1 || y0 >= y1) return;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static void fill_tri_clip(int x0, int y0, int x1, int y1, int x2, int y2,
                          unsigned rgb, int clip_y) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int max_y = ag_min(y2, ag_min(clip_y - 1, AG_H - 1));
    int min_y = ag_max(y0, 0);
    if (min_y > max_y) return;
    int total_h = y2 - y0;
    rgb &= 0xffffffu;
    for (int y = min_y; y <= max_y; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, 0), xb = ag_min(bx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = xa; x <= xb; ++x) row[x] = rgb;
    }
}

static void fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

/* --- Procedural Smooth Track Builder (C1 Continuous Hills & Curves) --- */
static void add_road_section(int *cursor, int *cur_y,
                             int enter, int hold, int leave,
                             int curve, int target_y) {
    int start_idx = *cursor;
    int total = enter + hold + leave;
    if (total <= 0) return;
    int start_y = *cur_y;

    for (int i = 0; i < total; ++i) {
        int idx = start_idx + i;
        if (idx >= TRACK_SEGS) break;

        /* Smooth curve envelope: quadratic ease-in, flat hold, ease-out */
        int c = 0;
        if (i < enter && enter > 0) {
            int p = (i * 256) / enter;
            c = (curve * p * p) / 65536;
        } else if (i < enter + hold) {
            c = curve;
        } else if (leave > 0) {
            int rem = total - 1 - i;
            int p = (rem * 256) / leave;
            c = (curve * p * p) / 65536;
        }

        /* Cosine S-curve elevation transition for zero-kink rolling crests */
        int deg = (i * 180) / total;
        int f = (256 - ag_cos256(deg)) / 2;
        int y = start_y + ((target_y - start_y) * f) / 256;

        track[idx].y = y;
        track[idx].curve = c;
    }

    *cursor = start_idx + total;
    if (*cursor > TRACK_SEGS) *cursor = TRACK_SEGS;
    *cur_y = target_y;
}

static void build_track(int track_id) {
    vu_memset(track, 0, sizeof(track));
    int cur = 0;
    int cur_y = 0;

    if (track_id == TRACK_COAST) {
        /* Track 1: Sunset Coast - scenic sweeping oceanfront curves & golden rollers */
        add_road_section(&cur, &cur_y, 8,  14,  8,    0,  320);   /* Launch climb */
        add_road_section(&cur, &cur_y, 14, 34, 16,   82, 1180);   /* Scenic right hill bend */
        add_road_section(&cur, &cur_y, 12, 20, 12,  -45,  220);   /* Ocean dip */
        add_road_section(&cur, &cur_y, 16, 40, 16,  -98,  840);   /* Long coastal left */
        add_road_section(&cur, &cur_y, 10, 26, 10,    0,  180);   /* Fast beach straight */
        add_road_section(&cur, &cur_y, 14, 24, 14,  118,  980);   /* Chicane right */
        add_road_section(&cur, &cur_y, 14, 24, 14, -118,  260);   /* Chicane left */
        add_road_section(&cur, &cur_y, 16, 44, 16,   68, -260);   /* Sunset boulevard drop */
        add_road_section(&cur, &cur_y, 16, 46, 16,  -88, 1260);   /* Headland climb */
        add_road_section(&cur, &cur_y, 14, 32, 14,   76,  140);   /* Fast downhill right */
        add_road_section(&cur, &cur_y, 18, 48, 18,  124,  760);   /* Double-apex right */
        add_road_section(&cur, &cur_y, 14, 36, 14, -104,  480);   /* Sweeping left */
        add_road_section(&cur, &cur_y, 12, 26, 12,   64,  240);   /* Penultimate bend */
    } else if (track_id == TRACK_CYBER) {
        /* Track 2: Cyber Neon Highway - high-speed skybridges & banked expressway */
        add_road_section(&cur, &cur_y, 8,  16,  8,    0,  520);   /* Neon viaduct launch */
        add_road_section(&cur, &cur_y, 14, 38, 14, -112, 1560);   /* Skybridge climb left */
        add_road_section(&cur, &cur_y, 12, 22, 12,   88,  180);   /* Express dive right */
        add_road_section(&cur, &cur_y, 16, 42, 16,  136, -420);   /* Underpass sweeper */
        add_road_section(&cur, &cur_y, 10, 22, 10,    0,  960);   /* Laser straight climb */
        add_road_section(&cur, &cur_y, 14, 28, 14, -142, 1780);   /* High-G cyber bank */
        add_road_section(&cur, &cur_y, 12, 24, 12,  138,  520);   /* Rapid reverse bank */
        add_road_section(&cur, &cur_y, 14, 36, 14,  -72, -320);   /* Midtown canyon */
        add_road_section(&cur, &cur_y, 16, 46, 16,  128, 1340);   /* Spiral skyway */
        add_road_section(&cur, &cur_y, 14, 30, 14, -124,  620);   /* Neon S-turn left */
        add_road_section(&cur, &cur_y, 14, 30, 14,  116,  180);   /* Neon S-turn right */
        add_road_section(&cur, &cur_y, 14, 34, 14,  -92,  760);   /* Final arc */
        add_road_section(&cur, &cur_y, 10, 20, 10,    0,  260);   /* Finish approach */
    } else {
        /* Track 3: Alpine Pass - thrilling rollercoaster crests & mountain hairpins */
        add_road_section(&cur, &cur_y, 8,  14,  8,    0,  640);   /* Mountain start climb */
        add_road_section(&cur, &cur_y, 14, 32, 14,  144, 1920);   /* Steep right ascent */
        add_road_section(&cur, &cur_y, 12, 24, 12, -152,  540);   /* Blind crest plunge */
        add_road_section(&cur, &cur_y, 14, 28, 14,  158, 1680);   /* Hairpin switchback */
        add_road_section(&cur, &cur_y, 12, 22, 12, -146, 2240);   /* Summit crest! */
        add_road_section(&cur, &cur_y, 12, 28, 12,   72,  420);   /* Alpine valley drop */
        add_road_section(&cur, &cur_y, 12, 22, 12, -162, -520);   /* Gorge hairpin */
        add_road_section(&cur, &cur_y, 14, 34, 14,  118, 1140);   /* Pine ridge climb */
        add_road_section(&cur, &cur_y, 14, 28, 14, -138, 1980);   /* Upper pass left */
        add_road_section(&cur, &cur_y, 12, 26, 12,  148,  680);   /* Rapid descent right */
        add_road_section(&cur, &cur_y, 14, 32, 14, -128, -240);   /* River bend */
        add_road_section(&cur, &cur_y, 14, 34, 14,   96,  860);   /* Foothill roller */
        add_road_section(&cur, &cur_y, 12, 24, 12,  -78,  320);   /* Final valley bend */
    }

    /* Smoothly close loop back to elevation y = 0 at finish line */
    if (cur < TRACK_SEGS) {
        int rem = TRACK_SEGS - cur;
        int e = rem / 3;
        int h = rem - 2 * e;
        add_road_section(&cur, &cur_y, e, h, e, 0, 0);
    }

    /* Populate roadside parallax sprites, curve chevrons, signs & overhead arches */
    track[2].arch = ARCH_START;
    track[2].sign_id = 0;

    for (int i = 8; i < TRACK_SEGS - 4; ++i) {
        int c = track[i].curve;

        /* Overhead arches at iconic checkpoints */
        if (track_id == TRACK_CYBER) {
            if (i == 46 || (i % 54) == 0) {
                track[i].arch = ARCH_NEON;
                track[i].sign_id = (unsigned char)((i / 54) & 3);
            }
        } else if (track_id == TRACK_COAST) {
            if (i == 52 || i == 190 || i == 360 || i == 540 || i == 720) {
                track[i].arch = ARCH_NEON;
                track[i].sign_id = (unsigned char)((i / 150) & 3);
            }
        } else {
            if (i == 50 || i == 220 || i == 450 || i == 680) {
                track[i].arch = ARCH_TIMBER;
                track[i].sign_id = (unsigned char)((i / 200) & 3);
            }
        }

        /* Sharp curve chevron warning signs on outer shoulder */
        if (c >= 72 && (i % 7) == 0) {
            track[i].prop_l = PROP_CHEVRON_R;
        } else if (c <= -72 && (i % 7) == 0) {
            track[i].prop_r = PROP_CHEVRON_L;
        }

        /* Distance / sponsor billboards periodically */
        if ((i % 48) == 22 && track[i].prop_r == PROP_NONE) {
            track[i].prop_r = PROP_SIGN_DIST;
            track[i].sign_id = (unsigned char)((i / 48) & 3);
        } else if ((i % 48) == 38 && track[i].prop_l == PROP_NONE) {
            track[i].prop_l = PROP_SIGN_DIST;
            track[i].sign_id = (unsigned char)(((i / 48) + 2) & 3);
        }

        /* Track-themed lush roadside foliage / cyber pylons */
        if (track_id == TRACK_COAST) {
            if ((i % 6) == 0 && track[i].prop_l == PROP_NONE) track[i].prop_l = PROP_PALM;
            if ((i % 6) == 3 && track[i].prop_r == PROP_NONE) track[i].prop_r = PROP_PALM;
            if ((i % 15) == 5 && track[i].prop_l == PROP_NONE) track[i].prop_l = PROP_POST;
        } else if (track_id == TRACK_CYBER) {
            if ((i % 8) == 0 && track[i].prop_l == PROP_NONE) track[i].prop_l = PROP_PYLON;
            if ((i % 8) == 4 && track[i].prop_r == PROP_NONE) track[i].prop_r = PROP_PYLON;
        } else {
            if ((i % 5) == 0 && track[i].prop_l == PROP_NONE) track[i].prop_l = PROP_PINE;
            if ((i % 5) == 2 && track[i].prop_r == PROP_NONE) track[i].prop_r = PROP_PINE;
            if ((i % 10) == 4 && track[i].prop_r == PROP_NONE) track[i].prop_r = PROP_POST;
            if ((i % 10) == 9 && track[i].prop_l == PROP_NONE) track[i].prop_l = PROP_POST;
        }
    }
}

/* --- Particles --- */
static void spawn_particle(int sx, int sy, int vx, int vy, unsigned col, int life, int size) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) {
            particles[i].x = sx << 4;
            particles[i].y = sy << 4;
            particles[i].vx = vx;
            particles[i].vy = vy;
            particles[i].color = col;
            particles[i].life = life;
            particles[i].max_life = life;
            particles[i].size = size;
            return;
        }
    }
}

static void spawn_crash_sparks(int sx, int sy, int count) {
    static const unsigned spark_cols[4] = { 0xffffffu, 0xfef08au, 0xf97316u, 0xef4444u };
    for (int i = 0; i < count; ++i) {
        unsigned r = next_rng();
        int vx = (int)((r & 127u) - 64);
        int vy = -((int)((r >> 8) & 111u) + 26);
        int life = 16 + (int)((r >> 16) & 15u);
        int sz = 2 + (int)((r >> 20) & 3u);
        spawn_particle(sx, sy, vx, vy, spark_cols[(r >> 22) & 3u], life, sz);
    }
}

static void update_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life > 0) {
            particles[i].x += particles[i].vx;
            particles[i].y += particles[i].vy;
            particles[i].vy += 4; /* Gravity */
            particles[i].life--;
        }
    }
}

static void draw_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) continue;
        int x = particles[i].x >> 4;
        int y = particles[i].y >> 4;
        int a = (particles[i].life * 255) / ag_max(particles[i].max_life, 1);
        ag_rect_a(x, y, particles[i].size, particles[i].size, particles[i].color, a);
    }
}

/* --- Race Initialization & Rival Setup --- */
static void reset_race(int track_id) {
    cur_track = ag_clamp(track_id, 0, NUM_TRACKS - 1);
    build_track(cur_track);

    player_z = 0;
    player_total_z = 0;
    player_x = 0;
    player_speed = 0;
    bounce_vx = 0;

    steer_left_ticks = 0;
    steer_right_ticks = 0;
    gas_ticks = 0;
    brake_ticks = 0;
    steer_visual = 0;

    turbo_charge = 1000;
    turbo_burst = 0;
    turbo_active = 0;
    braking_now = 0;
    gas_now = 0;
    offroad_now = 0;

    cur_lap = 1;
    lap_ms = 0;
    total_race_ms = 0;
    last_lap_ms = 0;
    overtakes = 0;
    frame_num = 0;
    ms_rem_acc = 0;
    paused = 0;
    finished = 0;
    sky_offset = 0;
    shake_ticks = 0;
    hit_cd = 0;
    toast_ticks = 0;

    vu_memset(particles, 0, sizeof(particles));
    vu_memset(rivals, 0, sizeof(rivals));

    static const int lane_xs[3] = { -960, 0, 960 };

    /* 11 competitive race rivals staggered smoothly across Lap 1 (no wrap overlap) */
    for (int i = 0; i < NUM_RACERS; ++i) {
        long start_dist;
        if (i == 0) start_dist = 2400;        /* Immediate visible rival in left lane */
        else if (i == 1) start_dist = 4800;   /* Second visible rival in right lane */
        else if (i == 2) start_dist = 7800;   /* Third visible rival in center lane */
        else start_dist = 16000L + (long)(i - 2) * 16500L; /* Up to 148,000 < TRACK_LEN */

        rivals[i].total_z = start_dist;
        rivals[i].z = wrap_z((int)(start_dist % TRACK_LEN));
        rivals[i].x = (i == 0) ? -920 : ((i == 1) ? 920 : lane_xs[(i * 2) % 3]);
        rivals[i].target_x = rivals[i].x;
        rivals[i].base_speed = 82 + (i * 4) + cur_track * 2;
        rivals[i].speed = rivals[i].base_speed;
        rivals[i].color_id = i & 3;
        rivals[i].is_racer = 1;
        rivals[i].passed_flag = 0;
        rivals[i].lane_timer = 110 + (i * 37) % 120;
    }

    /* 5 ambient highway traffic cars staggered cleanly ahead, recycling as you pass */
    for (int i = NUM_RACERS; i < MAX_TRAFFIC; ++i) {
        int k = i - NUM_RACERS;
        int z0 = 11500 + k * 17000;
        rivals[i].z = wrap_z(z0);
        rivals[i].total_z = z0;
        rivals[i].x = lane_xs[(k + 1) % 3];
        rivals[i].target_x = rivals[i].x;
        rivals[i].base_speed = 68 + (k * 7);
        rivals[i].speed = rivals[i].base_speed;
        rivals[i].color_id = (k + 2) & 3;
        rivals[i].is_racer = 0;
        rivals[i].lane_timer = 110 + k * 45;
    }

    race_pos = NUM_RACERS + 1;
    set_banner(track_themes[cur_track].name, "3 LAPS - GO!", 48);
}

/* --- Track Interpolation Helpers --- */
static int interp_road_y(int z) {
    int wz = wrap_z(z);
    int s0 = wz / SEG_LEN;
    int s1 = wrap_seg(s0 + 1);
    int rem = wz % SEG_LEN;
    return track[s0].y + ((track[s1].y - track[s0].y) * rem) / SEG_LEN;
}

static int interp_road_curve(int z) {
    int wz = wrap_z(z);
    int s0 = wz / SEG_LEN;
    int s1 = wrap_seg(s0 + 1);
    int rem = wz % SEG_LEN;
    return track[s0].curve + ((track[s1].curve - track[s0].curve) * rem) / SEG_LEN;
}

/* --- Racing Physics Step (Deterministic 60 FPS Tick) --- */
static void step_physics(int allow_save_scores) {
    if (paused) return;
    ++frame_num;

    /* Exact 60 FPS -> 1000 ms clock advance (16, 17, 17 ms pattern) */
    int dt_ms = 16;
    ms_rem_acc += 2;
    if (ms_rem_acc >= 3) { ms_rem_acc -= 3; dt_ms = 17; }

    if (!finished) {
        lap_ms += (unsigned)dt_ms;
        total_race_ms += (unsigned)dt_ms;
    }

    if (toast_ticks > 0) --toast_ticks;
    if (banner_ticks > 0) --banner_ticks;
    if (shake_ticks > 0) --shake_ticks;
    if (hit_cd > 0) --hit_cd;

    /* Decay discrete input pulses */
    int steer_in = 0;
    if (steer_left_ticks > 0) {
        steer_in = -ag_min(100, steer_left_ticks * 12);
        --steer_left_ticks;
    } else if (steer_right_ticks > 0) {
        steer_in = ag_min(100, steer_right_ticks * 12);
        --steer_right_ticks;
    }
    steer_visual += (steer_in - steer_visual) / 3;
    if (steer_in == 0 && ag_abs(steer_visual) < 3) steer_visual = 0;

    braking_now = (brake_ticks > 0);
    if (brake_ticks > 0) --brake_ticks;

    gas_now = (!finished) && (!braking_now) && (auto_gas || gas_ticks > 0);
    if (gas_ticks > 0) --gas_ticks;

    /* Turbo Boost activation & burn */
    if (!finished && turbo_burst > 0 && turbo_charge > 0 && !braking_now) {
        turbo_active = 1;
        --turbo_burst;
        turbo_charge = ag_max(0, turbo_charge - 9);
        if (turbo_charge == 0) turbo_burst = 0;
    } else {
        turbo_active = 0;
        if (!finished && player_speed > 55 && turbo_charge < 1000) {
            turbo_charge = ag_min(1000, turbo_charge + 2);
        }
    }

    /* Check off-road surface */
    int abs_px = ag_abs(player_x);
    offroad_now = (abs_px > ROAD_HALF_W + 170);

    /* Longitudinal speed physics */
    int normal_max = 160 + cur_track * 4;
    int turbo_max = 214 + cur_track * 4;
    int offroad_max = 94;

    if (finished) {
        /* Smooth cooldown coast after checkered flag */
        if (player_speed > 65) player_speed -= 2;
        else if (player_speed < 60) player_speed += 1;
    } else if (braking_now) {
        player_speed -= 7;
        if (player_speed < 0) player_speed = 0;
    } else if (turbo_active) {
        int cap = offroad_now ? (offroad_max + 45) : turbo_max;
        if (player_speed < cap) player_speed = ag_min(cap, player_speed + 6);
        else player_speed = ag_max(cap, player_speed - 2);
    } else if (gas_now) {
        int cap = offroad_now ? offroad_max : normal_max;
        if (player_speed < cap) {
            int accel = (player_speed < 90) ? 4 : ((player_speed < 135) ? 3 : 2);
            player_speed = ag_min(cap, player_speed + accel);
        } else {
            player_speed = ag_max(cap, player_speed - 3);
        }
    } else {
        player_speed = ag_max(0, player_speed - 2);
    }

    /* Advance Z & detect lap crossings */
    int old_z = player_z;
    player_z += player_speed;
    player_total_z += (long)player_speed;

    if (player_z >= TRACK_LEN) {
        player_z -= TRACK_LEN;
        if (!finished) {
            last_lap_ms = lap_ms;
            int is_best = 0;
            if (best_lap_ms[cur_track] == 0u || lap_ms < best_lap_ms[cur_track]) {
                best_lap_ms[cur_track] = lap_ms;
                is_best = 1;
                if (allow_save_scores) save_scores();
            }

            char tbuf[16];
            format_time_ms(tbuf, last_lap_ms);

            if (cur_lap >= TOTAL_LAPS) {
                finished = 1;
                char sub[48];
                sub[0] = 0;
                str_cat(sub, (int)sizeof(sub), is_best ? "NEW BEST LAP " : "FINAL LAP ");
                str_cat(sub, (int)sizeof(sub), tbuf);
                set_banner("FINISH!", sub, 240);
            } else {
                ++cur_lap;
                lap_ms = 0;
                char title[48];
                char sub[48];
                title[0] = 0;
                str_cat(title, (int)sizeof(title), "LAP ");
                str_cat_uint(title, (int)sizeof(title), (unsigned)cur_lap);
                str_cat(title, (int)sizeof(title), "/");
                str_cat_uint(title, (int)sizeof(title), TOTAL_LAPS);
                sub[0] = 0;
                str_cat(sub, (int)sizeof(sub), "LAST ");
                str_cat(sub, (int)sizeof(sub), tbuf);
                if (is_best) str_cat(sub, (int)sizeof(sub), " *BEST*");
                set_banner(title, sub, 110);
            }
        }
    }

    /* Lateral steering + curve centrifugal push + collision bounce */
    int cur_curve = interp_road_curve(player_z);
    if (player_speed > 0) {
        int speed_fac = ag_min(player_speed, 140);
        int steer_dx = (steer_in * 58 * speed_fac) / (100 * 140);
        int centrifugal = (int)(((long long)cur_curve * (long long)player_speed * (long long)player_speed) / 115000LL);
        player_x += steer_dx - centrifugal + bounce_vx;

        /* Parallax sky rotation proportional to curve * speed */
        sky_offset += (cur_curve * player_speed) / 190;
        sky_offset %= (AG_W * 16);
        if (sky_offset < 0) sky_offset += AG_W * 16;
    } else {
        player_x += bounce_vx;
    }

    /* Damp lateral collision bounce */
    bounce_vx = (bounce_vx * 78) / 100;
    if (ag_abs(bounce_vx) < 4) bounce_vx = 0;

    /* Soft roadside guardrails */
    if (player_x < -2650) { player_x = -2650; bounce_vx = 35; }
    if (player_x >  2650) { player_x =  2650; bounce_vx = -35; }

    /* Exhaust nitro embers & tire dust/curb particles */
    if (turbo_active && (frame_num & 1) == 0) {
        unsigned r = next_rng();
        int side = (r & 1u) ? -22 : 22;
        int vx = (int)((r >> 2) & 31u) - 16 - (steer_visual / 4);
        int vy = 22 + (int)((r >> 8) & 31u);
        unsigned col = ((r >> 14) & 1u) ? 0x22d3eeu : 0x93c5fdu;
        spawn_particle(AG_W / 2 + side, 336, vx, vy, col, 14, 2);
    }
    if (offroad_now && player_speed > 45 && (frame_num % 2) == 0) {
        unsigned r = next_rng();
        int side = (r & 1u) ? -34 : 34;
        int vx = (int)((r >> 2) & 47u) - 24;
        int vy = -((int)((r >> 8) & 31u) + 12);
        unsigned dust = (cur_track == TRACK_CYBER) ? 0xa855f7u
                      : ((cur_track == TRACK_ALPINE) ? 0xe2e8f0u : 0xd6b27au);
        spawn_particle(AG_W / 2 + side, 338, vx, vy, dust, 16, 3);
    } else if (abs_px > ROAD_HALF_W - 60 && abs_px <= ROAD_HALF_W + 170 &&
               player_speed > 95 && (frame_num % 3) == 0) {
        /* Subtle curb sparks */
        int side = (player_x > 0) ? 34 : -34;
        spawn_particle(AG_W / 2 + side, 339, -side / 3, -18, 0xfef08au, 10, 2);
    }

    /* Update rival & traffic cars, overtakes, collisions, and live race position */
    static const int lane_xs[3] = { -960, 0, 960 };
    int ahead_racers = 0;

    for (int i = 0; i < MAX_TRAFFIC; ++i) {
        RivalCar *rc = &rivals[i];
        int old_rz = rc->z;

        /* Slight speed recovery after bump */
        if (rc->speed < rc->base_speed) rc->speed += 1;
        else if (rc->speed > rc->base_speed) rc->speed -= 1;

        rc->z = wrap_z(rc->z + rc->speed);
        rc->total_z += (long)rc->speed;

        /* Subtle lane changing for lively highway feel */
        if (--rc->lane_timer <= 0) {
            rc->lane_timer = 140 + (int)(next_rng() % 180u);
            rc->target_x = lane_xs[next_rng() % 3u];
        }
        if (rc->x < rc->target_x) rc->x = ag_min(rc->target_x, rc->x + 12);
        else if (rc->x > rc->target_x) rc->x = ag_max(rc->target_x, rc->x - 12);

        rc->x += rc->bounce_vx;
        rc->bounce_vx = (rc->bounce_vx * 75) / 100;
        rc->x = ag_clamp(rc->x, -1180, 1180);

        /* Recycle ambient traffic cars that fall far behind camera */
        if (!rc->is_racer) {
            int rel = rc->z - player_z;
            if (rel < -TRACK_LEN / 2) rel += TRACK_LEN;
            if (rel >  TRACK_LEN / 2) rel -= TRACK_LEN;
            if (rel < -3200) {
                rc->z = wrap_z(player_z + 26000 + (int)(next_rng() % 18000u));
                rc->x = lane_xs[next_rng() % 3u];
                rc->target_x = rc->x;
                rc->passed_flag = 0;
            }
        } else {
            if (rc->total_z > player_total_z) ++ahead_racers;
        }

        /* Compute signed Z distance along track */
        int dz = rc->z - player_z;
        if (dz < -TRACK_LEN / 2) dz += TRACK_LEN;
        if (dz >  TRACK_LEN / 2) dz -= TRACK_LEN;

        int old_dz = old_rz - old_z;
        if (old_dz < -TRACK_LEN / 2) old_dz += TRACK_LEN;
        if (old_dz >  TRACK_LEN / 2) old_dz -= TRACK_LEN;

        /* Collision check */
        int dx = player_x - rc->x;
        if (hit_cd == 0 && ag_abs(dz) < 175 && ag_abs(dx) < 520) {
            int push_dir = (dx >= 0) ? 1 : -1;
            bounce_vx = push_dir * 145;
            rc->bounce_vx = -push_dir * 95;
            player_speed = ag_min(player_speed, ag_max(40, (rc->speed * 82) / 100));
            rc->speed = ag_min(rc->base_speed + 25, rc->speed + 18);
            turbo_burst = 0;
            shake_ticks = 14;
            hit_cd = 22;
            int spark_x = AG_W / 2 - push_dir * 24;
            spawn_crash_sparks(spark_x, 320, 26);
            set_toast("COLLISION!", 0xef4444u, 45);
        } else if (old_dz > 0 && dz <= 0 && !finished && ag_abs(dz) < 600) {
            /* Clean overtake! */
            ++overtakes;
            if (ag_abs(dx) < 760) {
                turbo_charge = ag_min(1000, turbo_charge + 180);
                set_toast("CLOSE PASS! +TURBO", 0x22d3eeu, 55);
                spawn_crash_sparks(AG_W / 2 + ((dx >= 0) ? -38 : 38), 322, 10);
            } else {
                turbo_charge = ag_min(1000, turbo_charge + 60);
            }
        }
    }

    race_pos = ahead_racers + 1;
    update_particles();
}

/* --- Sky, Glowing Sun, Stars/Clouds & 2-Layer Parallax Skyline --- */
static void draw_sky_and_skyline(const TrackTheme *th) {
    /* 1. Smooth 3-stop vertical sky gradient down to HORIZON_Y */
    int mid_y = (HORIZON_Y * 56) / 100;
    for (int y = 0; y < HORIZON_Y; ++y) {
        unsigned col;
        if (y < mid_y) {
            int a = (y * 255) / ag_max(mid_y, 1);
            col = ag_blend(th->sky_top, th->sky_mid, a);
        } else {
            int a = ((y - mid_y) * 255) / ag_max(HORIZON_Y - mid_y, 1);
            col = ag_blend(th->sky_mid, th->sky_hor, a);
        }
        draw_hline(0, AG_W, y, col);
    }

    /* 2. Twinkling stars (Coast & Cyber) or soft clouds (Alpine) */
    int star_shift = (sky_offset >> 6);
    if (th->sky_style != 2) {
        int num_stars = (th->sky_style == 1) ? 52 : 28;
        int max_sy = (th->sky_style == 1) ? (HORIZON_Y - 24) : (HORIZON_Y / 2);
        for (int i = 0; i < num_stars; ++i) {
            int sx = ((i * 97 + 41 - star_shift) % AG_W + AG_W) % AG_W;
            int sy = 28 + ((i * 53 + 17) % ag_max(max_sy - 28, 10));
            unsigned twinkle = ((frame_num / 8 + i) & 3) == 0 ? 0xffffffu : 0x94a3b8u;
            ag_px(sx, sy, twinkle);
            if ((i & 7) == 0) ag_px(sx + 1, sy, 0x64748bu);
        }
    } else {
        /* Wispy Alpine clouds */
        int cloud_shift = (sky_offset >> 5);
        for (int i = 0; i < 6; ++i) {
            int cx = ((i * 131 + 60 - cloud_shift) % (AG_W + 120) + (AG_W + 120)) % (AG_W + 120) - 60;
            int cy = 42 + (i % 3) * 18;
            int cw = 52 + (i % 3) * 22;
            ag_rect_a(cx - cw / 2, cy, cw, 6, 0xf8fafcu, 105);
            ag_rect_a(cx - cw / 3, cy - 4, (cw * 2) / 3, 5, 0xffffffu, 120);
        }
    }

    /* 3. Glowing Sun / Synthwave Moon with horizontal scanline stripes */
    int sun_shift = (sky_offset >> 6);
    int sun_x = ((AG_W / 2 + 40 - sun_shift) % (AG_W + 120) + (AG_W + 120)) % (AG_W + 120) - 60;
    int sun_y = (th->sky_style == 2) ? (HORIZON_Y - 58) : (HORIZON_Y - 36);
    int sun_r = (th->sky_style == 2) ? 26 : 38;

    fill_circle_a(sun_x, sun_y, sun_r + 22, th->sun_glow, 38);
    fill_circle_a(sun_x, sun_y, sun_r + 11, th->sun_glow, 64);

    int r2 = sun_r * sun_r;
    for (int dy = -sun_r; dy <= sun_r; ++dy) {
        int y = sun_y + dy;
        if (y < 0 || y >= HORIZON_Y) continue;
        /* OutRun synthwave horizontal sun cutouts in lower half */
        if (th->sky_style != 2 && dy > 2) {
            int stripe = dy - 2;
            if ((stripe % 7) >= (5 - stripe / 14)) continue;
        }
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int t = ((dy + sun_r) * 255) / (2 * sun_r);
        unsigned col = ag_blend(th->sun_top, th->sun_bot, t);
        draw_hline(sun_x - dx, sun_x + dx + 1, y, col);
    }

    /* 4. Parallax Layer 1 (Far Mountains or Cyber Megacity Towers) */
    int far_shift = (sky_offset >> 5);
    if (th->sky_style == 1) {
        /* Far cyber skyscrapers */
        for (int b = -1; b < 22; ++b) {
            int bx = b * 32 - (far_shift % 32);
            int idx = (b + (far_shift / 32) + 256) & 63;
            int bh = 22 + ((idx * 37 + 13) % 42);
            int bw = 20 + (idx % 10);
            int top = HORIZON_Y - bh;
            fill_rect_clip(bx, top, bw, bh, th->mtn_far, HORIZON_Y);
            fill_rect_clip(bx, top, bw, 2, th->mtn_far_hi, HORIZON_Y);
            if ((idx & 3) == 0) {
                /* Rooftop antenna & glowing beacon */
                fill_rect_clip(bx + bw / 2, top - 8, 1, 8, th->mtn_far_hi, HORIZON_Y);
                ag_px(bx + bw / 2, top - 9, 0xf43f5eu);
            }
        }
    } else {
        /* Far mountain range silhouette with sunlit/snowy peaks */
        for (int x = 0; x < AG_W; ++x) {
            int wx = x + far_shift;
            int w1 = ag_sin256((wx * 3) / 4);
            int w2 = ag_sin256((wx * 13) / 6 + 47);
            int w3 = ag_sin256((wx * 29) / 8 + 112);
            int h = (th->sky_style == 2)
                  ? (34 + (w1 * 18 + ag_abs(w2) * 16 + w3 * 7) / 256)
                  : (26 + (w1 * 14 + w2 * 10 + w3 * 4) / 256);
            if (h < 6) h = 6;
            int top = HORIZON_Y - h;
            int snow_line = HORIZON_Y - 34 + (w3 / 42);
            for (int y = top; y < HORIZON_Y; ++y) {
                unsigned col = th->mtn_far;
                if (th->sky_style == 2 && y < snow_line) {
                    /* Crisp snow only on high Alpine peaks above snow line */
                    col = (y < snow_line - 3) ? th->mtn_far_hi : 0xcbd5e1u;
                } else if (th->sky_style != 2 && y < top + 2) {
                    col = th->mtn_far_hi;
                }
                ag_fb[y * AG_W + x] = col;
            }
        }
    }

    /* 5. Parallax Layer 2 (Near Hills or Lit Cyberpunk Skyline) */
    int near_shift = (sky_offset >> 4);
    if (th->sky_style == 1) {
        /* Near cyberpunk towers with glowing neon windows */
        for (int b = -1; b < 18; ++b) {
            int bx = b * 40 - (near_shift % 40);
            int idx = (b + (near_shift / 40) + 256) & 63;
            int bh = 14 + ((idx * 53 + 7) % 30);
            int bw = 26 + (idx % 12);
            int top = HORIZON_Y - bh;
            fill_rect_clip(bx, top, bw, bh, th->mtn_near, HORIZON_Y);
            /* Vertical neon edge strip */
            unsigned edge = (idx & 1) ? 0x22d3eeu : 0xf43f8eu;
            fill_rect_clip(bx, top, 2, bh, edge, HORIZON_Y);
            /* Lit pixel windows */
            for (int wy = top + 4; wy < HORIZON_Y - 3; wy += 5) {
                for (int wx = bx + 5; wx < bx + bw - 4; wx += 5) {
                    if (((wx * 7 + wy * 13 + idx) & 3) != 0) {
                        unsigned wcol = ((wx + wy + idx) & 4) ? 0x38bdf8u : 0xfacc15u;
                        fill_rect_clip(wx, wy, 2, 2, wcol, HORIZON_Y);
                    }
                }
            }
        }
        /* Horizon neon laser line */
        draw_hline(0, AG_W, HORIZON_Y - 1, 0xf43f8eu);
    } else {
        for (int x = 0; x < AG_W; ++x) {
            int wx = x + near_shift;
            int w1 = ag_sin256(wx + 25);
            int w2 = ag_sin256((wx * 11) / 4 + 90);
            int h = 12 + (w1 * 8 + w2 * 5) / 256;
            if (h < 4) h = 4;
            int top = HORIZON_Y - h;
            for (int y = top; y < HORIZON_Y; ++y) {
                ag_fb[y * AG_W + x] = (y < top + 2) ? th->mtn_near_hi : th->mtn_near;
            }
        }
        if (th->sky_style == 0) {
            /* Subtle shimmering sunset coastal horizon glow */
            draw_hline(0, AG_W, HORIZON_Y - 1, ag_blend(th->sky_hor, 0xffffffu, 60));
        }
    }

    /* 6. Base horizon-to-bottom ground fill (eliminates gaps on steep downhills) */
    for (int y = HORIZON_Y; y < AG_H; ++y) {
        int dy = y - HORIZON_Y;
        unsigned col = (dy < 36) ? ag_blend(th->fog_col, th->grass_a, (dy * 255) / 36)
                                 : th->grass_a;
        draw_hline(0, AG_W, y, col);
    }
}

/* --- Pseudo-3D Scanline Road Renderer --- */
static void render_road(const TrackTheme *th, int shake_x, int shake_y) {
    int cam_z = wrap_z(player_z - PLAYER_Z_OFFSET);
    int base_seg = cam_z / SEG_LEN;
    int base_pct = cam_z % SEG_LEN;
    int cam_y = interp_road_y(player_z) + CAM_H;
    int horizon = HORIZON_Y + shake_y;

    /* Pre-integrate C1-continuous curve across DRAW_DIST segments */
    long long curve_x[DRAW_DIST + 1];
    long long dx = 0;
    long long x_acc = 0;
    int rem0 = SEG_LEN - base_pct;
    int c0 = track[base_seg].curve;

    curve_x[0] = 0;
    x_acc = ((long long)c0 * (long long)rem0 * (long long)rem0) / (2LL * SEG_LEN * SEG_LEN);
    dx = ((long long)c0 * (long long)rem0) / SEG_LEN;
    curve_x[1] = x_acc;

    for (int n = 1; n < DRAW_DIST; ++n) {
        int seg_i = wrap_seg(base_seg + n);
        int ci = track[seg_i].curve;
        x_acc += dx + (ci / 2);
        dx += ci;
        curve_x[n + 1] = x_acc;
    }

    /* Anchor lateral camera at player segment (n = 5) for exact lane alignment */
    long long player_curve_off = curve_x[5] >> 4;
    long long cam_x = (long long)player_x + player_curve_off;

    int max_y = AG_H;
    for (int n = 0; n < DRAW_DIST; ++n) seg_proj[n].valid = 0;

    for (int n = 0; n < DRAW_DIST; ++n) {
        int seg_i = wrap_seg(base_seg + n);
        int next_i = wrap_seg(seg_i + 1);

        int wz0 = n * SEG_LEN - base_pct;
        int wz1 = (n + 1) * SEG_LEN - base_pct;
        if (wz0 < 120) {
            seg_proj[n].clip_y = max_y;
            continue;
        }

        long long wx0 = (curve_x[n] >> 4) - cam_x;
        long long wx1 = (curve_x[n + 1] >> 4) - cam_x;
        long long wy0 = (long long)track[seg_i].y - (long long)cam_y;
        long long wy1 = (long long)track[next_i].y - (long long)cam_y;

        int sx0 = (AG_W / 2) + shake_x + (int)((wx0 * CAM_DEPTH) / wz0);
        int sy0 = horizon - (int)((wy0 * CAM_DEPTH) / wz0);
        int rw0 = (ROAD_HALF_W * CAM_DEPTH) / wz0;

        int sx1 = (AG_W / 2) + shake_x + (int)((wx1 * CAM_DEPTH) / wz1);
        int sy1 = horizon - (int)((wy1 * CAM_DEPTH) / wz1);
        int rw1 = (ROAD_HALF_W * CAM_DEPTH) / wz1;

        seg_proj[n].sx = sx0;
        seg_proj[n].sy = sy0;
        seg_proj[n].rw = rw0;
        seg_proj[n].clip_y = max_y;
        seg_proj[n].seg_idx = seg_i;
        seg_proj[n].valid = 1;

        /* Occluded behind closer hill crest */
        if (sy1 >= max_y || sy0 <= sy1) continue;

        int y_top = ag_max(sy1, 0);
        int y_bot = ag_min(sy0, max_y);
        if (y_top >= y_bot) continue;

        /* Alternating 3-segment rumble/asphalt/dash bands */
        int band = (seg_i / 3) & 1;
        unsigned c_grass = band ? th->grass_a : th->grass_b;
        unsigned c_road  = band ? th->road_a  : th->road_b;
        unsigned c_curb  = band ? th->curb_a  : th->curb_b;
        unsigned c_lane  = th->lane_col;
        unsigned c_edge  = th->edge_col;
        int show_dash = (((seg_i / 3) & 1) == 0);
        int is_finish = (seg_i >= 0 && seg_i <= 2);

        /* Subtle distance fog on far segments */
        if (n > DRAW_DIST - 42) {
            int fog = ((n - (DRAW_DIST - 42)) * 185) / 42;
            c_grass = ag_blend(c_grass, th->fog_col, fog);
            c_road  = ag_blend(c_road,  th->fog_col, fog);
            c_curb  = ag_blend(c_curb,  th->fog_col, fog);
            c_lane  = ag_blend(c_lane,  th->fog_col, fog);
            c_edge  = ag_blend(c_edge,  th->fog_col, fog);
        }

        int denom = sy0 - sy1;
        int grid_band = (th->grid_col != 0u) && ((seg_i % 4) == 0) && (n < 72);
        unsigned c_grid = th->grid_col;
        if (grid_band && n > 24) {
            int gf = ((n - 24) * 210) / 48;
            c_grid = ag_blend(th->grid_col, c_grass, ag_clamp(gf, 0, 230));
        }

        for (int y = y_top; y < y_bot; ++y) {
            int t = y - sy1;
            int cx = sx1 + ((sx0 - sx1) * t) / denom;
            int rw = rw1 + ((rw0 - rw1) * t) / denom;
            if (rw < 2) rw = 2;

            int curb_w = ag_max(2, (rw * 17) / 100);
            int rl = cx - rw;
            int rr = cx + rw;
            int cl = rl - curb_w;
            int cr = rr + curb_w;

            unsigned row_grass = (grid_band && y == y_top) ? c_grid : c_grass;

            /* Off-road terrain */
            draw_hline(0, cl, y, row_grass);
            draw_hline(cr, AG_W, y, row_grass);

            /* Alternating rumble curbs */
            draw_hline(cl, rl, y, c_curb);
            draw_hline(rr, cr, y, c_curb);

            /* Asphalt surface */
            draw_hline(rl, rr, y, c_road);

            /* Outer edge lines */
            int ew = ag_max(1, rw / 44);
            draw_hline(rl + ew, rl + ew * 2, y, c_edge);
            draw_hline(rr - ew * 2, rr - ew, y, c_edge);

            /* Checkered Start/Finish line or 3-lane dashed road stripes */
            if (is_finish) {
                int cols = 12;
                int row_par = ((y - y_top) / ag_max(1, (y_bot - y_top) / 2 + 1)) ^ (seg_i & 1);
                for (int k = 0; k < cols; ++k) {
                    int fx0 = rl + (k * (rr - rl)) / cols;
                    int fx1 = rl + ((k + 1) * (rr - rl)) / cols;
                    unsigned fcol = ((k ^ row_par) & 1) ? 0xf8fafcu : 0x111827u;
                    draw_hline(fx0, fx1, y, fcol);
                }
            } else if (show_dash) {
                int lw = ag_max(1, rw / 42);
                int l1 = cx - rw / 3;
                int l2 = cx + rw / 3;
                draw_hline(l1 - lw, l1 + lw + 1, y, c_lane);
                draw_hline(l2 - lw, l2 + lw + 1, y, c_lane);
            }
        }

        if (y_top < max_y) max_y = y_top;
    }
}

/* --- Roadside Props, Overhead Arches & Rival Car Sprites --- */
static void draw_palm_frond(int x0, int y0, int mx, int my, int x1, int y1,
                            int thick, unsigned col_dark, unsigned col_hi, int clip_y) {
    /* Arching 2-segment tropical palm frond (slender curve with sunlit upper edge) */
    fill_tri_clip(x0, y0, mx, my - thick, mx, my + thick / 2, col_hi, clip_y);
    fill_tri_clip(x0, y0, mx, my + thick / 2, mx, my + thick, col_dark, clip_y);
    fill_tri_clip(mx, my - thick, x1, y1, mx, my + thick / 2, col_hi, clip_y);
    fill_tri_clip(mx, my + thick / 2, x1, y1, mx, my + thick, col_dark, clip_y);
}

static void draw_palm_tree(int x, int by, int rw, int side, int clip_y) {
    int h = (158 * rw) / 240;
    if (h < 6) return;
    int tw = ag_max(2, h / 15);
    int lean = side * (h / 5);

    /* Curved segmented bark trunk */
    int segs = 7;
    for (int i = 0; i < segs; ++i) {
        int y0 = by - (i * h) / segs;
        int y1 = by - ((i + 1) * h) / segs;
        int cx0 = x + (lean * i * i) / (segs * segs);
        int w = ag_max(2, tw - (i * tw) / (segs + 3));
        unsigned bcol = (i & 1) ? 0x7c4a26u : 0x5c361bu;
        fill_rect_clip(cx0 - w / 2, y1, w, y0 - y1 + 1, bcol, clip_y);
    }

    int tx = x + lean;
    int ty = by - h;
    int fr = ag_max(6, (h * 46) / 100);
    int thk = ag_max(2, fr / 6);

    /* 6 graceful arching palm fronds fanning in classic OutRun silhouette */
    draw_palm_frond(tx, ty, tx - (fr * 6) / 10, ty - fr / 5, tx - (fr * 11) / 10, ty + fr / 3, thk, 0x14532du, 0x16a34au, clip_y);
    draw_palm_frond(tx, ty, tx + (fr * 6) / 10, ty - fr / 5, tx + (fr * 11) / 10, ty + fr / 3, thk, 0x14532du, 0x16a34au, clip_y);
    draw_palm_frond(tx, ty, tx - (fr * 5) / 10, ty - (fr * 5) / 10, tx - fr, ty - fr / 10, thk, 0x15803du, 0x22c55eu, clip_y);
    draw_palm_frond(tx, ty, tx + (fr * 5) / 10, ty - (fr * 5) / 10, tx + fr, ty - fr / 10, thk, 0x15803du, 0x22c55eu, clip_y);
    draw_palm_frond(tx, ty, tx - fr / 3, ty - (fr * 6) / 10, tx - (fr * 6) / 10, ty - (fr * 4) / 10, ag_max(2, thk - 1), 0x16a34au, 0x4ade80u, clip_y);
    draw_palm_frond(tx, ty, tx + fr / 3, ty - (fr * 6) / 10, tx + (fr * 6) / 10, ty - (fr * 4) / 10, ag_max(2, thk - 1), 0x16a34au, 0x4ade80u, clip_y);

    /* Coconut cluster at crown */
    int cr = ag_max(2, tw);
    fill_rect_clip(tx - cr / 2, ty - 1, cr, cr, 0x451a03u, clip_y);
}

static void draw_pine_tree(int x, int by, int rw, int clip_y) {
    int h = (148 * rw) / 240;
    if (h < 6) return;
    int tw = ag_max(2, h / 11);
    int trunk_h = ag_max(2, h / 5);
    fill_rect_clip(x - tw / 2, by - trunk_h, tw, trunk_h, 0x5c3a21u, clip_y);

    /* 3 stacked evergreen pine tiers with crisp snow-dusted peaks */
    int bw = ag_max(5, (h * 46) / 100);
    for (int tier = 0; tier < 3; ++tier) {
        int ty_bot = by - trunk_h - (tier * (h - trunk_h)) / 4;
        int ty_top = ty_bot - ((h - trunk_h) * 44) / 100;
        int w = (bw * (10 - tier * 2)) / 10;
        unsigned gcol = (tier == 0) ? 0x14532du : ((tier == 1) ? 0x166534u : 0x15803du);
        fill_tri_clip(x, ty_top, x - w, ty_bot, x + w, ty_bot, gcol, clip_y);
        /* Snow cap highlight on top half of each tier */
        int sh = (ty_bot - ty_top) / 3;
        int sw = (w * 38) / 100;
        if (sh >= 2 && sw >= 2) {
            fill_tri_clip(x, ty_top, x - sw, ty_top + sh, x + sw, ty_top + sh, 0xeef6ffu, clip_y);
        }
    }
}

static void draw_cyber_pylon(int x, int by, int rw, int sign_id, int clip_y) {
    int h = (140 * rw) / 240;
    if (h < 6) return;
    int w = ag_max(3, h / 8);
    unsigned neon = (sign_id & 1) ? 0x22d3eeu : 0xf43f8eu;
    fill_rect_clip(x - w / 2, by - h, w, h, 0x161b2eu, clip_y);
    fill_rect_clip(x - ag_max(1, w / 4), by - h + 2, ag_max(1, w / 2), h - 4, neon, clip_y);
    /* Glowing floating holo beacon cap */
    int cap_w = ag_max(4, w + 4);
    fill_rect_clip(x - cap_w / 2, by - h - ag_max(2, h / 14), cap_w, ag_max(2, h / 14), neon, clip_y);
    fill_rect_clip(x - cap_w / 3, by - h - ag_max(2, h / 14), (cap_w * 2) / 3, ag_max(1, h / 22), 0xffffffu, clip_y);
}

static void draw_chevron_sign(int x, int by, int rw, int dir_right, int clip_y) {
    int h = (72 * rw) / 240;
    if (h < 5) return;
    int bw = ag_max(6, (h * 68) / 100);
    int bh = ag_max(5, (h * 46) / 100);
    int pw = ag_max(1, bw / 7);
    fill_rect_clip(x - pw / 2, by - h + bh, pw, h - bh, 0x94a3b8u, clip_y);

    int bx = x - bw / 2;
    int top = by - h;
    unsigned bg = (cur_track == TRACK_CYBER) ? 0x0f172au : 0xfacc15u;
    unsigned fg = (cur_track == TRACK_CYBER) ? 0x22d3eeu : 0x111827u;
    fill_rect_clip(bx, top, bw, bh, bg, clip_y);
    fill_rect_clip(bx, top, bw, 1, fg, clip_y);
    fill_rect_clip(bx, top + bh - 1, bw, 1, fg, clip_y);

    /* Crisp directional chevron triangle */
    int cy = top + bh / 2;
    int m = ag_max(2, bw / 5);
    if (dir_right) {
        fill_tri_clip(bx + m, top + 2, bx + bw - m, cy, bx + m, top + bh - 2, fg, clip_y);
    } else {
        fill_tri_clip(bx + bw - m, top + 2, bx + m, cy, bx + bw - m, top + bh - 2, fg, clip_y);
    }
}

static void draw_dist_sign(int x, int by, int rw, int sign_id, int clip_y) {
    int h = (84 * rw) / 240;
    if (h < 6) return;
    int bw = ag_max(8, (h * 92) / 100);
    int bh = ag_max(5, (h * 46) / 100);
    int pw = ag_max(1, bw / 10);
    int bx = x - bw / 2;
    int top = by - h;

    /* Twin steel posts */
    fill_rect_clip(bx + bw / 5, top + bh, pw, h - bh, 0x94a3b8u, clip_y);
    fill_rect_clip(bx + (bw * 4) / 5 - pw, top + bh, pw, h - bh, 0x94a3b8u, clip_y);

    unsigned border = (sign_id & 1) ? 0x38bdf8u : 0xf97316u;
    unsigned fill = (cur_track == TRACK_CYBER) ? 0x0d1226u : 0x1e293bu;
    fill_rect_clip(bx, top, bw, bh, border, clip_y);
    if (bw > 4 && bh > 4) {
        fill_rect_clip(bx + 2, top + 2, bw - 4, bh - 4, fill, clip_y);
        /* Crisp billboard stripe + readable label when close enough */
        int sh = ag_max(1, bh / 5);
        fill_rect_clip(bx + 3, top + bh - sh - 2, bw - 6, sh, border, clip_y);
        if (bw >= 34 && top + 4 < clip_y - 7) {
            static const char *const labels[4] = { "500M", "VIBE", "GT", "GO!" };
            const char *lbl = labels[sign_id & 3];
            int lw = ag_slen(lbl) * 6;
            ag_text(x - lw / 2, top + 4, lbl, 0xf8fafcu);
        }
    }
}

static void draw_road_post(int x, int by, int rw, int clip_y) {
    int h = (42 * rw) / 240;
    if (h < 3) return;
    int w = ag_max(2, h / 6);
    fill_rect_clip(x - w / 2, by - h, w, h, 0xf1f5f9u, clip_y);
    fill_rect_clip(x - w / 2, by - h + ag_max(1, h / 5), w, ag_max(2, h / 4), 0xef4444u, clip_y);
}

static void draw_arch(int sx, int sy, int rw, int kind, int clip_y) {
    int h = (138 * rw) / 240;
    if (h < 8) return;
    int span = (rw * 128) / 100;
    int lx = sx - span;
    int rx = sx + span;
    int pw = ag_max(2, (12 * rw) / 240);
    int bh = ag_max(4, h / 5);
    int top = sy - h;

    unsigned pillar_col = (kind == ARCH_TIMBER) ? 0x78350fu : 0x1e2436u;
    unsigned accent1 = (kind == ARCH_START) ? 0x22c55eu
                     : ((kind == ARCH_TIMBER) ? 0xef4444u : 0xf43f8eu);
    unsigned accent2 = (kind == ARCH_START) ? 0xfacc15u
                     : ((kind == ARCH_TIMBER) ? 0xf8fafcu : 0x22d3eeu);

    /* Left & right structural pillars */
    fill_rect_clip(lx - pw / 2, top, pw, h, pillar_col, clip_y);
    fill_rect_clip(rx - pw / 2, top, pw, h, pillar_col, clip_y);
    fill_rect_clip(lx - pw / 2, top + h / 3, pw, ag_max(2, h / 10), accent1, clip_y);
    fill_rect_clip(rx - pw / 2, top + h / 3, pw, ag_max(2, h / 10), accent1, clip_y);

    /* Overhead bridge beam */
    int bw = (rx - lx) + pw;
    int bx = lx - pw / 2;
    fill_rect_clip(bx, top, bw, bh, 0x111827u, clip_y);
    fill_rect_clip(bx, top, bw, ag_max(2, bh / 5), accent1, clip_y);
    fill_rect_clip(bx, top + bh - ag_max(2, bh / 5), bw, ag_max(2, bh / 5), accent2, clip_y);

    if (kind == ARCH_START) {
        /* Checkered racing banner across start gantry */
        int checks = 16;
        int cy = top + ag_max(2, bh / 5);
        int ch = ag_max(2, bh - 2 * ag_max(2, bh / 5));
        for (int k = 0; k < checks; ++k) {
            int cx0 = bx + (k * bw) / checks;
            int cx1 = bx + ((k + 1) * bw) / checks;
            fill_rect_clip(cx0, cy, cx1 - cx0, ch, (k & 1) ? 0xf8fafcu : 0x0f172au, clip_y);
        }
    } else if (kind == ARCH_NEON) {
        /* Pulsing synthwave neon bar lamps */
        int lights = 10;
        int pulse = (frame_num / 6) & 1;
        for (int k = 0; k < lights; ++k) {
            int lx0 = bx + ((k * 2 + 1) * bw) / (lights * 2) - ag_max(2, bw / 40);
            int lw = ag_max(2, bw / 20);
            unsigned lcol = ((k ^ pulse) & 1) ? 0x22d3eeu : 0xf43f8eu;
            fill_rect_clip(lx0, top + bh / 3, lw, ag_max(2, bh / 3), lcol, clip_y);
        }
    } else {
        /* Alpine red/white warning blocks */
        int blocks = 12;
        for (int k = 0; k < blocks; ++k) {
            int cx0 = bx + (k * bw) / blocks;
            int cx1 = bx + ((k + 1) * bw) / blocks;
            fill_rect_clip(cx0, top + bh / 3, cx1 - cx0, ag_max(2, bh / 3),
                           (k & 1) ? 0xef4444u : 0xf8fafcu, clip_y);
        }
    }
}

static void draw_rival_car(int cx, int by, int rw, int color_id, int clip_y) {
    int w = (88 * rw) / 240;
    int h = (42 * rw) / 240;
    if (w < 3 || h < 2) return;

    static const unsigned body_main[4] = { 0xfacc15u, 0x10b981u, 0x3b82f6u, 0xc084fcu };
    static const unsigned body_dark[4] = { 0xb45309u, 0x047857u, 0x1d4ed8u, 0x7e22ceu };
    static const unsigned body_hi[4]   = { 0xfef08au, 0x6ee7b7u, 0x93c5fdu, 0xe9d5ffu };
    int cid = color_id & 3;

    if (w < 8) {
        /* Compact crisp far-distance car silhouette */
        fill_rect_clip(cx - w / 2, by - h, w, h, body_main[cid], clip_y);
        fill_rect_clip(cx - w / 2, by - ag_max(1, h / 2), w, 1, 0xef4444u, clip_y);
        return;
    }

    int x0 = cx - w / 2;
    int top = by - h;

    /* Ground shadow */
    fill_rect_a_clip(x0 - 2, by - ag_max(1, h / 10), w + 4, ag_max(2, h / 8), 0x05070du, 150, clip_y);

    /* Wide rear tires */
    int tw = ag_max(2, (w * 19) / 100);
    int th = ag_max(3, (h * 34) / 100);
    fill_rect_clip(x0 + 1, by - th, tw, th, 0x11151eu, clip_y);
    fill_rect_clip(x0 + w - tw - 1, by - th, tw, th, 0x11151eu, clip_y);

    /* Lower rear bumper & diffuser */
    int bh = ag_max(3, (h * 48) / 100);
    fill_rect_clip(x0, by - bh, w, bh - ag_max(1, th / 3), body_dark[cid], clip_y);
    fill_rect_clip(x0 + tw, by - ag_max(2, bh / 3), w - 2 * tw, ag_max(2, bh / 3), 0x1e2433u, clip_y);

    /* Main sculpted rear deck */
    int body_y = by - (h * 64) / 100;
    int body_h = ag_max(3, (h * 36) / 100);
    fill_rect_clip(x0 + 1, body_y, w - 2, body_h, body_main[cid], clip_y);
    fill_rect_clip(x0 + 2, body_y, w - 4, ag_max(1, h / 14), body_hi[cid], clip_y);

    /* Fastback cabin & dark tinted rear glass */
    int cab_w = (w * 64) / 100;
    int cab_h = ag_max(3, (h * 38) / 100);
    int cab_x = cx - cab_w / 2;
    fill_rect_clip(cab_x, top, cab_w, cab_h, body_main[cid], clip_y);
    int gl_w = ag_max(2, cab_w - ag_max(4, w / 10));
    int gl_h = ag_max(2, cab_h - ag_max(2, h / 12));
    fill_rect_clip(cx - gl_w / 2, top + ag_max(1, h / 16), gl_w, gl_h, 0x111c33u, clip_y);
    if (gl_w >= 8) {
        fill_rect_clip(cx - gl_w / 2 + 2, top + ag_max(1, h / 16) + 1, gl_w / 3, ag_max(1, gl_h / 4), 0x60a5fau, clip_y);
    }

    /* Rear spoiler wing */
    int sp_w = (w * 86) / 100;
    int sp_h = ag_max(1, h / 11);
    fill_rect_clip(cx - sp_w / 2, body_y - sp_h, sp_w, sp_h, 0x181f2eu, clip_y);

    /* Twin glowing red taillights */
    int tl_w = ag_max(2, (w * 20) / 100);
    int tl_h = ag_max(2, (h * 14) / 100);
    int tl_y = body_y + ag_max(1, body_h / 3);
    fill_rect_clip(x0 + ag_max(2, w / 16), tl_y, tl_w, tl_h, 0xff1e38u, clip_y);
    fill_rect_clip(x0 + w - ag_max(2, w / 16) - tl_w, tl_y, tl_w, tl_h, 0xff1e38u, clip_y);
    if (tl_w >= 4) {
        fill_rect_clip(x0 + ag_max(2, w / 16) + 1, tl_y + 1, tl_w - 2, ag_max(1, tl_h / 2), 0xffa3b1u, clip_y);
        fill_rect_clip(x0 + w - ag_max(2, w / 16) - tl_w + 1, tl_y + 1, tl_w - 2, ag_max(1, tl_h / 2), 0xffa3b1u, clip_y);
    }
}

/* --- Back-to-Front Painter Pass for Roadside Sprites, Arches & Rivals --- */
static void render_sprites_and_rivals(void) {
    int cam_z = wrap_z(player_z - PLAYER_Z_OFFSET);
    int base_seg = cam_z / SEG_LEN;

    for (int n = DRAW_DIST - 1; n >= 3; --n) {
        if (!seg_proj[n].valid) continue;
        int sx = seg_proj[n].sx;
        int sy = seg_proj[n].sy;
        int rw = seg_proj[n].rw;
        int clip_y = seg_proj[n].clip_y;
        int seg_i = seg_proj[n].seg_idx;

        if (sy <= 0 || rw < 3) continue;

        /* 1. Left & right roadside props */
        int lx = sx - (rw * 142) / 100;
        int rx = sx + (rw * 142) / 100;

        switch (track[seg_i].prop_l) {
        case PROP_PALM:      draw_palm_tree(lx, sy, rw, -1, clip_y); break;
        case PROP_PINE:      draw_pine_tree(lx, sy, rw, clip_y); break;
        case PROP_PYLON:     draw_cyber_pylon(lx, sy, rw, seg_i, clip_y); break;
        case PROP_CHEVRON_R: draw_chevron_sign(sx - (rw * 124) / 100, sy, rw, 1, clip_y); break;
        case PROP_SIGN_DIST: draw_dist_sign(lx - rw / 8, sy, rw, track[seg_i].sign_id, clip_y); break;
        case PROP_POST:      draw_road_post(sx - (rw * 122) / 100, sy, rw, clip_y); break;
        default: break;
        }

        switch (track[seg_i].prop_r) {
        case PROP_PALM:      draw_palm_tree(rx, sy, rw, 1, clip_y); break;
        case PROP_PINE:      draw_pine_tree(rx, sy, rw, clip_y); break;
        case PROP_PYLON:     draw_cyber_pylon(rx, sy, rw, seg_i + 1, clip_y); break;
        case PROP_CHEVRON_L: draw_chevron_sign(sx + (rw * 124) / 100, sy, rw, 0, clip_y); break;
        case PROP_SIGN_DIST: draw_dist_sign(rx + rw / 8, sy, rw, track[seg_i].sign_id, clip_y); break;
        case PROP_POST:      draw_road_post(sx + (rw * 122) / 100, sy, rw, clip_y); break;
        default: break;
        }

        /* 2. Overhead arches (Start/Finish, Cyber Neon, Alpine Timber) */
        if (track[seg_i].arch != ARCH_NONE) {
            draw_arch(sx, sy, rw, track[seg_i].arch, clip_y);
        }

        /* 3. Rival traffic cars occupying this segment */
        for (int c = 0; c < MAX_TRAFFIC; ++c) {
            int rseg = rivals[c].z / SEG_LEN;
            if (rseg != seg_i) continue;
            /* Sub-segment interpolation toward next closer segment for silky motion */
            int r_rem = rivals[c].z % SEG_LEN;
            int csx = sx, csy = sy, crw = rw;
            if (n + 1 < DRAW_DIST && seg_proj[n + 1].valid) {
                csx = sx + ((seg_proj[n + 1].sx - sx) * r_rem) / SEG_LEN;
                csy = sy + ((seg_proj[n + 1].sy - sy) * r_rem) / SEG_LEN;
                crw = rw + ((seg_proj[n + 1].rw - rw) * r_rem) / SEG_LEN;
            }
            /* Only draw cars ahead of player (segment >= 5) or smoothly passing */
            int rel_segs = (rseg - base_seg + TRACK_SEGS) % TRACK_SEGS;
            if (rel_segs < 5) continue;
            int car_sx = csx + (rivals[c].x * crw) / ROAD_HALF_W;
            draw_rival_car(car_sx, csy, crw, rivals[c].color_id, clip_y);
        }
    }
}

/* --- Player Hero Pixel-Art Sports Car: VibeGT --- */
static void draw_player_vibegt(int shake_x, int shake_y) {
    /* Subtle engine/road suspension bounce & steering body tilt */
    int bounce = 0;
    if (player_speed > 20) {
        bounce = ((player_z / 180) & 1) ? -1 : 0;
        if (offroad_now) bounce += ((frame_num & 1) ? -2 : 1);
    }

    int tilt = ag_clamp(steer_visual / 22, -4, 4);
    int cx = AG_W / 2 + tilt + shake_x;
    int by = 338 + bounce + shake_y;

    /* 1. Ground contact shadow */
    ag_rect_a(cx - 52, by - 4, 104, 8, 0x04060bu, 175);
    ag_rect_a(cx - 46, by + 2, 92, 4, 0x04060bu, 110);

    /* 2. Turbo Speed Lines at Screen Borders + Blue Ground Underglow */
    if (turbo_active) {
        for (int i = 0; i < 10; ++i) {
            int ly = 44 + ((i * 31 + frame_num * 9) % 290);
            int len = 24 + ((i * 17 + frame_num * 5) % 44);
            int side = (i & 1);
            unsigned lcol = (i % 3 == 0) ? 0xffffffu : 0x22d3eeu;
            if (side == 0) ag_rect_a(4, ly, len, 2, lcol, 130);
            else           ag_rect_a(AG_W - 4 - len, ly, len, 2, lcol, 130);
        }
        /* Cyan-blue plasma glow reflected on asphalt behind exhausts */
        fill_circle_a(cx - 22, by + 1, 20, 0x2563ebu, 75);
        fill_circle_a(cx + 22, by + 1, 20, 0x2563ebu, 75);
    }

    /* 3. Wide Rear Racing Tires with Animated Rolling Tread */
    int tread = (player_z >> 5) & 3;
    int lx_tire = cx - 47 + (tilt < 0 ? tilt / 2 : 0);
    int rx_tire = cx + 29 + (tilt > 0 ? tilt / 2 : 0);
    ag_rect(lx_tire, by - 17, 18, 18, 0x11141cu);
    ag_rect(rx_tire, by - 17, 18, 18, 0x11141cu);
    ag_rect(lx_tire + 2, by - 16, 14, 16, 0x1b202du);
    ag_rect(rx_tire + 2, by - 16, 14, 16, 0x1b202du);
    for (int ty = by - 15 + tread; ty < by; ty += 4) {
        ag_rect(lx_tire + 3, ty, 12, 2, 0x0b0e14u);
        ag_rect(rx_tire + 3, ty, 12, 2, 0x0b0e14u);
    }

    /* 4. Rear Carbon Aerodynamic Diffuser & Quad Chrome Exhausts */
    ag_rect(cx - 32, by - 13, 64, 11, 0x161b26u);
    for (int f = -12; f <= 12; f += 6) {
        ag_rect(cx + f, by - 12, 2, 10, 0x2e374au);
    }
    /* Quad exhaust tips (left pair & right pair) */
    int ex[4] = { cx - 28, cx - 21, cx + 17, cx + 24 };
    for (int e = 0; e < 4; ++e) {
        ag_rect(ex[e], by - 10, 5, 5, 0x94a3b8u);
        ag_rect(ex[e] + 1, by - 9, 3, 3, turbo_active ? 0x67e8f9u : 0x090d16u);
    }

    /* 5. Sculpted Widebody Lower Chassis (VibeGT Racing Crimson) */
    ag_rect(cx - 46, by - 25, 92, 14, 0x991124u);
    ag_rect(cx - 48, by - 23, 96, 10, 0xdc1e38u);
    /* Sleek flank reveal when banking left or right */
    if (tilt < -1) ag_rect(cx + 46, by - 22, -tilt + 2, 9, 0x7f0e1eu);
    if (tilt >  1) ag_rect(cx - 48 - tilt, by - 22, tilt + 2, 9, 0x7f0e1eu);

    /* Side aero fender intakes */
    ag_rect(cx - 45, by - 20, 7, 5, 0x151924u);
    ag_rect(cx + 38, by - 20, 7, 5, 0x151924u);

    /* Upper sculpted haunches & specular highlight ridge */
    ag_rect(cx - 44 + tilt / 2, by - 31, 88, 9, 0xe11d48u);
    ag_rect(cx - 41 + tilt / 2, by - 32, 82, 3, 0xff5a78u);

    /* Recessed black rear light fascia + VIBE license plate */
    ag_rect(cx - 38 + tilt / 2, by - 25, 76, 8, 0x131620u);
    ag_rect(cx - 11 + tilt / 2, by - 21, 22, 8, 0x1d4ed8u);
    ag_rect(cx - 10 + tilt / 2, by - 20, 20, 6, 0xf8fafcu);
    ag_rect(cx - 8 + tilt / 2,  by - 18, 16, 2, 0x1e293bu);

    /* 6. Fastback Cabin, Roofline & Tinted Rear Glass with Engine Louvers */
    int ct = tilt;
    ag_tri(cx - 34 + ct, by - 32, cx - 24 + ct, by - 44, cx - 24 + ct, by - 32, 0xbe123cu);
    ag_tri(cx + 34 + ct, by - 32, cx + 24 + ct, by - 44, cx + 24 + ct, by - 32, 0xbe123cu);
    ag_rect(cx - 25 + ct, by - 45, 50, 14, 0xdc1e38u);
    ag_rect(cx - 22 + ct, by - 46, 44, 3,  0xff6b84u); /* Metallic roof sheen */

    /* Wraparound dark sapphire rear glass */
    ag_rect(cx - 21 + ct, by - 42, 42, 10, 0x0f1a2eu);
    /* Sky reflection diagonal streaks */
    ag_rect(cx - 18 + ct, by - 41, 14, 2, 0x38bdf8u);
    ag_rect(cx - 14 + ct, by - 38, 10, 2, 0x7dd3fcu);
    /* Supercar rear louvers */
    ag_rect(cx - 19 + ct, by - 36, 38, 1, 0x1e293bu);
    ag_rect(cx - 19 + ct, by - 33, 38, 1, 0x1e293bu);

    /* 7. High-Mount GT Carbon Rear Wing Spoiler */
    int wt = tilt + (tilt / 2);
    /* Wing struts */
    ag_rect(cx - 22 + ct, by - 37, 3, 7, 0x0f172au);
    ag_rect(cx + 19 + ct, by - 37, 3, 7, 0x0f172au);
    /* Sweeping carbon wing blade + crimson endplates */
    ag_rect(cx - 43 + wt, by - 39, 86, 4, 0x1e2433u);
    ag_rect(cx - 41 + wt, by - 40, 82, 2, 0x64748bu);
    ag_rect(cx - 45 + wt, by - 41, 4, 8, 0xe11d48u);
    ag_rect(cx + 41 + wt, by - 41, 4, 8, 0xe11d48u);

    /* 8. LED Taillights & Blazing Brake Glow */
    int tl_y = by - 24;
    if (braking_now) {
        /* Intense bright brake lamp bloom! */
        fill_circle_a(cx - 28 + tilt / 2, tl_y + 2, 16, 0xff1e38u, 115);
        fill_circle_a(cx + 28 + tilt / 2, tl_y + 2, 16, 0xff1e38u, 115);
        ag_rect(cx - 37 + tilt / 2, tl_y - 1, 21, 7, 0xff1e38u);
        ag_rect(cx + 16 + tilt / 2, tl_y - 1, 21, 7, 0xff1e38u);
        ag_rect(cx - 35 + tilt / 2, tl_y + 1, 17, 3, 0xffffffu);
        ag_rect(cx + 18 + tilt / 2, tl_y + 1, 17, 3, 0xffffffu);
        /* Center high-mount brake strip on wing */
        ag_rect(cx - 12 + wt, by - 38, 24, 2, 0xff2a44u);
    } else {
        ag_rect(cx - 36 + tilt / 2, tl_y, 19, 5, 0xef233cu);
        ag_rect(cx + 17 + tilt / 2, tl_y, 19, 5, 0xef233cu);
        ag_rect(cx - 34 + tilt / 2, tl_y + 1, 15, 2, 0xff8fa3u);
        ag_rect(cx + 19 + tilt / 2, tl_y + 1, 15, 2, 0xff8fa3u);
    }

    /* 9. Blazing Blue-Cyan Turbo Nitro Flame Bursts! */
    if (turbo_active) {
        for (int e = 0; e < 4; ++e) {
            int fx = ex[e] + 2;
            int fy = by - 6;
            int flen = 12 + (int)((next_rng() + (unsigned)(e * 7)) % 14u);
            /* Outer royal-blue plasma cone */
            ag_tri(fx - 5, fy, fx + 5, fy, fx - tilt / 2, fy + flen + 5, 0x2563ebu);
            /* Mid electric cyan jet */
            ag_tri(fx - 3, fy, fx + 3, fy, fx - tilt / 3, fy + flen, 0x22d3eeu);
            /* White-hot nitro core */
            ag_tri(fx - 2, fy, fx + 2, fy, fx, fy + (flen * 55) / 100, 0xf0fdffu);
        }
    }
}

/* --- HUD, Mini-Track Bar, Gauges & Overlays --- */
static void draw_hud(const TrackTheme *th) {
    /* 1. Top translucent HUD bar (y = 0..27) */
    ag_rect_a(0, 0, AG_W, 27, 0x090d16u, 205);
    ag_rect(0, 26, AG_W, 1, th->accent);

    /* Track selector pills (1..3) */
    static const int bx[3] = { 6, 65, 124 };
    static const int bw[3] = { 56, 56, 60 };
    for (int t = 0; t < NUM_TRACKS; ++t) {
        int act = (t == cur_track);
        unsigned bg = act ? ag_blend(0x161f32u, track_themes[t].accent, 110) : 0x161f32u;
        unsigned bd = act ? track_themes[t].accent : 0x334155u;
        ag_panel(bx[t], 4, bw[t], 18, bg, bd);
        int lw = ag_slen(track_themes[t].short_name) * 6;
        ag_text(bx[t] + (bw[t] - lw) / 2, 10, track_themes[t].short_name, act ? 0xffffffu : 0x94a3b8u);
    }

    /* LAP 1/3 */
    char buf[32];
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "LAP ");
    str_cat_uint(buf, (int)sizeof(buf), (unsigned)cur_lap);
    str_cat(buf, (int)sizeof(buf), "/");
    str_cat_uint(buf, (int)sizeof(buf), TOTAL_LAPS);
    ag_text(192, 10, buf, 0xfacc15u);

    /* TIME MM:SS.cc */
    char tstr[16];
    format_time_ms(tstr, lap_ms);
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "TIME ");
    str_cat(buf, (int)sizeof(buf), tstr);
    ag_text(242, 10, buf, 0x38bdf8u);

    /* BEST MM:SS.cc */
    format_time_ms(tstr, best_lap_ms[cur_track]);
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "BEST ");
    str_cat(buf, (int)sizeof(buf), tstr);
    ag_text(328, 10, buf, 0xfde047u);

    /* POS X/12 & PASS N */
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "POS ");
    str_cat_uint(buf, (int)sizeof(buf), (unsigned)race_pos);
    str_cat(buf, (int)sizeof(buf), "/12");
    ag_text(414, 10, buf, (race_pos == 1) ? 0x4ade80u : 0xf8fafcu);

    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "PASS ");
    str_cat_uint(buf, (int)sizeof(buf), (unsigned)overtakes);
    ag_text(476, 10, buf, 0xe2e8f0u);

    /* Clickable [AUTO] Gas toggle & [E:BMP] button */
    ag_panel(534, 4, 44, 18, auto_gas ? 0x14532du : 0x1e293bu, auto_gas ? 0x22c55eu : 0x475569u);
    ag_text(544, 10, "AUTO", auto_gas ? 0x86efacu : 0x94a3b8u);

    ag_panel(582, 4, 52, 18, 0x1e293bu, 0x475569u);
    ag_text(593, 10, "E:BMP", 0xe2e8f0u);

    /* 2. Mini-Track Progress Bar (centered below top bar) */
    int mx = 200, my = 31, mw = 240, mh = 14;
    ag_rect_a(mx, my, mw, mh, 0x090d16u, 175);
    ag_frame(mx, my, mw, mh, 0x334155u);
    ag_text(mx + 4, my + 4, "TRK", 0x94a3b8u);
    int tx = mx + 26, tw = 200;
    ag_rect(tx, my + 6, tw, 2, 0x475569u);

    /* Filled lap progress bar */
    int prog = (player_z * tw) / TRACK_LEN;
    if (prog > 0) ag_rect(tx, my + 6, prog, 2, th->accent);

    /* Checkered finish flag pip at right end */
    ag_rect(tx + tw, my + 3, 3, 4, 0xffffffu);
    ag_rect(tx + tw + 3, my + 3, 3, 4, 0x111827u);
    ag_rect(tx + tw, my + 7, 3, 4, 0x111827u);
    ag_rect(tx + tw + 3, my + 7, 3, 4, 0xffffffu);

    /* Rival dots on mini-track */
    for (int i = 0; i < NUM_RACERS; ++i) {
        int rx = tx + (rivals[i].z * tw) / TRACK_LEN;
        ag_rect(rx - 1, my + 5, 2, 4, 0xf97316u);
    }
    /* Player glowing chevron marker */
    int px = tx + prog;
    ag_rect(px - 2, my + 3, 5, 8, 0x22d3eeu);
    ag_rect(px - 1, my + 4, 3, 6, 0xffffffu);

    /* 3. Upcoming Sharp Curve Warning Indicator */
    int look_curve = interp_road_curve(player_z + 3200);
    if (!paused && !finished && ag_abs(look_curve) >= 92) {
        int blink = ((frame_num / 6) & 1);
        if (blink) {
            const char *cmsg = (look_curve > 0) ? "CURVE RIGHT >>>" : "<<< CURVE LEFT";
            int cw = ag_slen(cmsg) * 6;
            ag_rect_a(AG_W / 2 - cw / 2 - 8, 50, cw + 16, 15, 0x090d16u, 190);
            ag_frame(AG_W / 2 - cw / 2 - 8, 50, cw + 16, 15, 0xfacc15u);
            ag_text(AG_W / 2 - cw / 2, 54, cmsg, 0xfacc15u);
        }
    }

    /* 4. Bottom-Left Instrument Pod: RPM / Gear & Turbo Boost Gauge */
    int lx = 8, ly = 294, lw = 154, lh = 58;
    ag_rect_a(lx, ly, lw, lh, 0x090d16u, 200);
    ag_frame(lx, ly, lw, lh, 0x334155u);
    ag_rect(lx + 1, ly + 1, lw - 2, 2, th->accent);

    /* Compute 6-speed gearbox & RPM from speed */
    int kmh = (player_speed * 165) / 100;
    int gear = 1;
    int rpm_pct = 0;
    if (kmh < 60)       { gear = 1; rpm_pct = (kmh * 100) / 60; }
    else if (kmh < 115) { gear = 2; rpm_pct = 35 + ((kmh - 60) * 65) / 55; }
    else if (kmh < 170) { gear = 3; rpm_pct = 40 + ((kmh - 115) * 60) / 55; }
    else if (kmh < 225) { gear = 4; rpm_pct = 45 + ((kmh - 170) * 55) / 55; }
    else if (kmh < 280) { gear = 5; rpm_pct = 50 + ((kmh - 225) * 50) / 55; }
    else                { gear = 6; rpm_pct = ag_min(100, 65 + ((kmh - 280) * 35) / 70); }

    if (turbo_active) rpm_pct = ag_min(100, rpm_pct + 22);

    ag_text(lx + 7, ly + 6, "RPM", 0x94a3b8u);
    buf[0] = 'G'; buf[1] = (char)('0' + gear); buf[2] = 0;
    ag_text(lx + lw - 20, ly + 6, buf, 0xfacc15u);

    /* 16-LED segmented RPM bar */
    int lit_leds = (rpm_pct * 16 + 50) / 100;
    for (int b = 0; b < 16; ++b) {
        unsigned lcol = 0x1e293bu;
        if (b < lit_leds) {
            if (b < 10) lcol = 0x22c55eu;
            else if (b < 13) lcol = 0xf59e0bu;
            else lcol = (turbo_active && (frame_num & 2)) ? 0x22d3eeu : 0xef4444u;
        }
        ag_rect(lx + 7 + b * 9, ly + 16, 7, 10, lcol);
    }

    /* Turbo Boost Gauge */
    ag_text(lx + 7, ly + 31, turbo_active ? "TURBO BOOSTING!" : "TURBO [SPACE]",
            turbo_active ? 0x22d3eeu : 0x94a3b8u);
    ag_panel(lx + 7, ly + 41, 140, 11, 0x0f172au, turbo_active ? 0x22d3eeu : 0x334155u);
    int tw_fill = (turbo_charge * 136) / 1000;
    if (tw_fill > 0) {
        unsigned t0 = turbo_active ? 0x22d3eeu : 0x2563ebu;
        unsigned t1 = turbo_active ? 0xffffffu : 0x38bdf8u;
        ag_grad_h(lx + 9, ly + 43, tw_fill, 7, t0, t1);
    }

    /* 5. Bottom-Right Instrument Pod: Digital KM/H Speedometer */
    int rx = 482, ry = 294, rw_box = 150, rh_box = 58;
    ag_rect_a(rx, ry, rw_box, rh_box, 0x090d16u, 200);
    ag_frame(rx, ry, rw_box, rh_box, turbo_active ? 0x22d3eeu : 0x334155u);
    ag_rect(rx + 1, ry + 1, rw_box - 2, 2, turbo_active ? 0x22d3eeu : th->accent);

    char spdbuf[16];
    ag_int_str(spdbuf, kmh);
    int slen = ag_slen(spdbuf);
    int digits_w = slen * 18;
    unsigned spd_col = turbo_active ? 0x22d3eeu
                     : ((kmh >= 240) ? 0xfacc15u : 0xf8fafcu);
    ag_text_s(rx + 84 - digits_w, ry + 9, spdbuf, spd_col, 3);
    ag_text(rx + 92, ry + 23, "KM/H", 0x94a3b8u);

    /* Driving indicator badges */
    ag_panel(rx + 8,  ry + 39, 32, 13, gas_now ? 0x14532du : 0x161d2bu, gas_now ? 0x22c55eu : 0x334155u);
    ag_text(rx + 15,  ry + 42, "GAS", gas_now ? 0x86efacu : 0x64748bu);

    ag_panel(rx + 43, ry + 39, 32, 13, braking_now ? 0x7f1d1du : 0x161d2bu, braking_now ? 0xef4444u : 0x334155u);
    ag_text(rx + 50,  ry + 42, "BRK", braking_now ? 0xfca5a5u : 0x64748bu);

    ag_panel(rx + 78, ry + 39, 32, 13, turbo_active ? 0x164e63u : 0x161d2bu, turbo_active ? 0x22d3eeu : 0x334155u);
    ag_text(rx + 85,  ry + 42, "TRB", turbo_active ? 0xa5f3fcu : 0x64748bu);

    ag_panel(rx + 113, ry + 39, 30, 13, offroad_now ? 0x78350fu : 0x161d2bu, offroad_now ? 0xf59e0bu : 0x334155u);
    ag_text(rx + 119, ry + 42, "DRT", offroad_now ? 0xfde68au : 0x64748bu);

    /* 6. Subtle bottom controls hint bar */
    ag_rect_a(170, 347, 300, 12, 0x090d16u, 175);
    ag_text(179, 350, "A/D:Steer W/S:Gas/Brk SPC:Turbo P:Pause R:Reset", 0x94a3b8u);

    /* 7. Dynamic Floating Toast (Overtake / Collision / Screenshot) */
    if (toast_ticks > 0 && toast_msg[0]) {
        int tw_msg = ag_slen(toast_msg) * 6;
        int tx0 = AG_W / 2 - tw_msg / 2 - 10;
        ag_rect_a(tx0, 72, tw_msg + 20, 17, 0x090d16u, 210);
        ag_frame(tx0, 72, tw_msg + 20, 17, toast_col);
        ag_text(tx0 + 10, 77, toast_msg, toast_col);
    }

    /* 8. Stage / Lap Banner (positioned high so glowing sun remains visible) */
    if (banner_ticks > 0 && banner_msg[0] && !paused && !finished) {
        int bw_m = ag_slen(banner_msg) * 12;
        int bw_s = ag_slen(banner_sub) * 6;
        int box_w = ag_max(bw_m, bw_s) + 32;
        int bx0 = AG_W / 2 - box_w / 2;
        ag_rect_a(bx0, 52, box_w, 40, 0x090d16u, 195);
        ag_frame(bx0, 52, box_w, 40, th->accent);
        ag_text_s(AG_W / 2 - bw_m / 2, 59, banner_msg, 0xffffffu, 2);
        if (banner_sub[0]) {
            ag_text(AG_W / 2 - bw_s / 2, 79, banner_sub, 0xfacc15u);
        }
    }

    /* 9. Pause Overlay */
    if (paused) {
        ag_rect_a(180, 112, 280, 116, 0x090d16u, 230);
        ag_frame(180, 112, 280, 116, th->accent);
        ag_text_s(284, 124, "PAUSED", 0xffffffu, 2);
        ag_text(204, 152, "A/D or Click L/R : Steer", 0xe2e8f0u);
        ag_text(204, 166, "W / S / Space    : Gas / Brake / Turbo", 0xe2e8f0u);
        ag_text(204, 180, "1/2/3 / G / E    : Track / AutoGas / BMP", 0xe2e8f0u);
        ag_text(204, 200, "P: Resume   R: Restart   Q: Quit", 0xfacc15u);
    }

    /* 10. Race Complete Victory Summary */
    if (finished) {
        ag_rect_a(156, 90, 328, 154, 0x090d16u, 232);
        ag_frame(156, 90, 328, 154, 0xfacc15u);
        ag_text_s(244, 102, "RACE FINISH!", 0xfacc15u, 2);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "TRACK      : ");
        str_cat(buf, (int)sizeof(buf), th->name);
        ag_text(178, 130, buf, 0x38bdf8u);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "POSITION   : ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)race_pos);
        str_cat(buf, (int)sizeof(buf), " / 12   OVERTAKES: ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)overtakes);
        ag_text(178, 146, buf, (race_pos <= 3) ? 0x4ade80u : 0xf8fafcu);

        format_time_ms(tstr, total_race_ms);
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "TOTAL TIME : ");
        str_cat(buf, (int)sizeof(buf), tstr);
        ag_text(178, 162, buf, 0xe2e8f0u);

        format_time_ms(tstr, best_lap_ms[cur_track]);
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "BEST LAP   : ");
        str_cat(buf, (int)sizeof(buf), tstr);
        ag_text(178, 178, buf, 0xfde047u);

        ag_text(178, 198, "Best lap times saved to /home/user/viberacer.scores", 0x94a3b8u);
        ag_text(178, 218, "R: Race Again   1-3: Track   E: BMP   Q: Quit", 0x22d3eeu);
    }
}

/* --- Master Frame Renderer --- */
static void render_frame(void) {
    const TrackTheme *th = &track_themes[cur_track];
    int shake_x = 0, shake_y = 0;
    if (shake_ticks > 0) {
        unsigned r = next_rng();
        int amp = ag_min(5, (shake_ticks + 2) / 3);
        shake_x = (int)(r % (unsigned)(amp * 2 + 1)) - amp;
        shake_y = (int)((r >> 8) % (unsigned)(amp * 2 + 1)) - amp;
    }

    draw_sky_and_skyline(th);
    render_road(th, shake_x, shake_y);
    render_sprites_and_rivals();
    draw_player_vibegt(shake_x, shake_y);
    draw_particles();
    draw_hud(th);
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
        set_toast(msg, 0x22c55eu, 110);
    } else {
        set_toast("BMP SAVE FAILED", 0xef4444u, 90);
    }
}

static void handle_key(int k) {
    switch (k) {
    case 'q': case 'Q': case 27:
        want_quit = 1;
        break;
    case 'a': case 'A':
        steer_left_ticks = 14;
        steer_right_ticks = 0;
        break;
    case 'd': case 'D':
        steer_right_ticks = 14;
        steer_left_ticks = 0;
        break;
    case 'w': case 'W':
        gas_ticks = 22;
        brake_ticks = 0;
        break;
    case 's': case 'S':
        brake_ticks = 16;
        turbo_burst = 0;
        break;
    case ' ':
        if (!paused && !finished) {
            if (turbo_charge >= 80) {
                turbo_burst = 75;
                brake_ticks = 0;
            } else {
                set_toast("TURBO CHARGING...", 0xf59e0bu, 35);
            }
        }
        break;
    case 'g': case 'G':
        auto_gas = !auto_gas;
        set_toast(auto_gas ? "AUTO-GAS: ON" : "AUTO-GAS: OFF (HOLD W)", 0x38bdf8u, 70);
        break;
    case 'p': case 'P':
        if (!finished) paused = !paused;
        break;
    case 'r': case 'R':
        reset_race(cur_track);
        break;
    case '1':
        reset_race(TRACK_COAST);
        break;
    case '2':
        reset_race(TRACK_CYBER);
        break;
    case '3':
        reset_race(TRACK_ALPINE);
        break;
    case 'e': case 'E':
        handle_screenshot_action();
        break;
    default:
        break;
    }
}

static void handle_click(int mx, int my) {
    /* Top HUD button hits */
    if (my < 28) {
        if (ag_hit(mx, my, 6, 4, 56, 18))   { reset_race(TRACK_COAST);  return; }
        if (ag_hit(mx, my, 65, 4, 56, 18))  { reset_race(TRACK_CYBER);  return; }
        if (ag_hit(mx, my, 124, 4, 60, 18)) { reset_race(TRACK_ALPINE); return; }
        if (ag_hit(mx, my, 534, 4, 44, 18)) {
            auto_gas = !auto_gas;
            set_toast(auto_gas ? "AUTO-GAS: ON" : "AUTO-GAS: OFF", 0x38bdf8u, 70);
            return;
        }
        if (ag_hit(mx, my, 582, 4, 52, 18)) { handle_screenshot_action(); return; }
        return;
    }

    /* Click left/right half of screen to steer! */
    if (!paused && !finished) {
        if (mx < AG_W / 2) {
            steer_left_ticks = 18;
            steer_right_ticks = 0;
        } else {
            steer_right_ticks = 18;
            steer_left_ticks = 0;
        }
    }
}

/* --- Offscreen Allocation & CLI Modes --- */
static int alloc_buffers(void) {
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

static void print_help(void) {
    vibe_print("VibeRacer - 60 FPS OutRun-Style Pseudo-3D Arcade Racer (VibeOS)\n");
    vibe_print("Usage: viberacer [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 highway racing game\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Simulate 60 frames, verify physics & lap tracking, export test BMP\n\n");
    vibe_print("Tracks:\n");
    vibe_print("  1            Sunset Coast (synthwave sunset, palms & coastal sweepers)\n");
    vibe_print("  2            Cyber Neon Highway (midnight skyline, neon arches & skybridges)\n");
    vibe_print("  3            Alpine Pass (snow-capped peaks, steep crests & hairpins)\n\n");
    vibe_print("Controls:\n");
    vibe_print("  A / D        Steer left / right (or click left/right half of screen)\n");
    vibe_print("  W / S        Accelerate / Brake (auto-gas ON by default; G toggles auto-gas)\n");
    vibe_print("  Space        Turbo Boost (recharges passively & on close overtakes)\n");
    vibe_print("  1 / 2 / 3    Switch track\n");
    vibe_print("  P / R        Pause / Restart race\n");
    vibe_print("  E            Save BMP screenshot to /home/user/viberacer.bmp\n");
    vibe_print("  Q / Esc      Quit\n");
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("viberacer: FAIL (alloc)\n");
        return 1;
    }

    /* Verify all 3 track layouts generate cleanly */
    reset_race(TRACK_CYBER);
    reset_race(TRACK_ALPINE);
    reset_race(TRACK_COAST);

    /* Simulate 60 frames of racing physics with steering & turbo burst */
    int start_z = player_z;
    for (int f = 0; f < 60; ++f) {
        if (f == 25) handle_key(' ');       /* Engage Turbo Boost for juicy test frame */
        if (f >= 35 && f < 55) steer_right_ticks = 10;
        step_physics(0);
    }

    /* Verify genuine forward progress, velocity & physics response */
    if (player_z <= start_z + 3000 || player_speed < 120 || lap_ms < 900u) {
        vibe_print("viberacer: FAIL (physics progress)\n");
        return 1;
    }

    /* Render iconic race frame at frame 60 (curves, hills, palms, arch, rivals, nitro!) */
    render_frame();

    /* Verify non-blank rich framebuffer content */
    int distinct = 0;
    unsigned prev = ag_fb[0];
    for (int i = 1; i < AG_W * AG_H; i += 37) {
        if (ag_fb[i] != prev) { ++distinct; prev = ag_fb[i]; }
    }
    if (distinct < 200) {
        vibe_print("viberacer: FAIL (render)\n");
        return 1;
    }

    /* Export race frame BMP to /home/user/viberacer-test.bmp */
    const char *test_bmp = "/home/user/viberacer-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("viberacer: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    /* Verify saved BMP integrity */
    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("viberacer: FAIL (bmp verify)\n");
        return 1;
    }

    /* Verify lap rollover & best lap tracking cleanly across finish line */
    best_lap_ms[TRACK_COAST] = 0u;
    player_z = TRACK_LEN - 250;
    lap_ms = 18500u;
    cur_lap = 1;
    for (int f = 0; f < 5; ++f) step_physics(0);
    if (cur_lap != 2 || best_lap_ms[TRACK_COAST] < 18500u || lap_ms > 500u) {
        vibe_print("viberacer: FAIL (lap tracking)\n");
        return 1;
    }

    /* Verify score serialization & parsing round-trip in memory */
    char sbuf[256];
    int slen = serialize_scores(sbuf, (int)sizeof(sbuf));
    unsigned parsed[NUM_TRACKS] = { 0u, 0u, 0u };
    parse_scores_buf(sbuf, slen, parsed);
    if (parsed[TRACK_COAST] != best_lap_ms[TRACK_COAST]) {
        vibe_print("viberacer: FAIL (score parse)\n");
        return 1;
    }

    vibe_print("viberacer: OK\n");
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
        vibe_print("viberacer: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("viberacer: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("viberacer: failed to open 640x360 canvas\n");
        return 1;
    }

    load_scores();
    reset_race(TRACK_COAST);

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

        /* 3. Step 60 FPS racing physics & render frame */
        step_physics(1);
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
