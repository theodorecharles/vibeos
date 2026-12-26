/* VibeLaunch - Real-Time 2D Rocket Launch, Lunar Lander & Orbital Trajectory
 * Physics Simulator Game for VibeOS (640x360).
 *
 * Native freestanding x86-64 ELF64 graphical application.
 * Pure integer fixed-point physics, zero host libc, zero floating point.
 * Uses user/art_gfx.h and user/vibe_util.h.
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Modes & States --- */
#define MODE_LANDER       0
#define MODE_ORBIT        1

#define LANDER_FLYING     0
#define LANDER_LANDED     1
#define LANDER_CRASHED    2

#define ORB_PAD           0
#define ORB_ASCENT        1
#define ORB_ORBIT         2
#define ORB_CRASHED       3
#define ORB_ESCAPED       4

/* --- Viewport Geometry --- */
#define VIEW_Y0           24
#define VIEW_Y1           338
#define VIEW_H            (VIEW_Y1 - VIEW_Y0)

/* --- Lunar Lander Physics Constants (Q12: 1 px = 4096 units) --- */
#define L_FP              4096
#define L_SHIFT           12
#define L_MPS_UNIT        384     /* 1.0 m/s = 384 Q12-units/frame (0.09375 px/frame) */
#define L_SAFE_VSPD       1920    /* 5.0 m/s safe vertical impact limit */
#define L_SAFE_HSPD       1152    /* 3.0 m/s safe horizontal impact limit */
#define L_SAFE_TILT       12      /* +/- 12 degrees safe touchdown tilt */
#define L_FUEL_MAX        1000
#define NUM_SITES         5

/* --- Orbital Insertion Constants (Q20 pos/vel, Q12 radius = 4096/px) --- */
#define ORB_CX            320
#define ORB_CY            186
#define ORB_R_PX          46
#define ORB_ATMO_PX       62      /* 80 km Karman atmosphere boundary (1 px = 5 km) */
#define ORB_KM_PER_PX     5
#define ORB_R_Q12         (ORB_R_PX * 4096LL)      /* 188416 */
#define ORB_ATMO_Q12      (ORB_ATMO_PX * 4096LL)   /* 253952 */
#define ORB_MU_Q12        256000000000LL           /* G*M in Q12^3 / frame^2 */
#define ORB_MIN_PERI_KM   100
#define ORB_MAX_APO_KM    650
#define ORB_S1_FUEL_MAX   760
#define ORB_S2_FUEL_MAX   840

/* --- Effects & Visual Pools --- */
#define MAX_PARTICLES     160
#define MAX_STARS         112
#define MAX_TRAIL         128
#define MAX_BOULDERS      24

typedef struct {
    const char *name;
    const char *short_name;
    const char *body_name;
    int is_mars;
    int gravity_q12;
    int gravity_x100;
    int thrust_q12;
    int wind_q12;
    unsigned sky_top;
    unsigned sky_bot;
    unsigned far_col;
    unsigned far_hi;
    unsigned surf_top;
    unsigned surf_mid;
    unsigned surf_deep;
    unsigned crater_rim;
    int pad_x[2];
    int pad_w[2];
    int pad_mult[2];
    unsigned seed;
} LanderSite;

typedef struct {
    int x, y;          /* Q4 screen coordinates */
    int vx, vy;        /* Q4 velocity per frame */
    int grav;          /* Q4 gravity per frame (0 for space) */
    int life;
    int max_life;
    unsigned color;
    int size;
    int kind;          /* 0=spark/plume, 1=dust/smoke, 2=ring, 3=debris */
} Particle;

typedef struct {
    int x, y;
    unsigned color;
    int phase;
    int bright;
} Star;

typedef struct {
    int x;
    int r;
    unsigned color;
} Boulder;

typedef struct {
    int valid;
    int bound;         /* 1 = closed ellipse, 0 = hyperbolic/parabolic escape */
    vu_i64 r_peri_q12;
    vu_i64 r_apo_q12;
    vu_i64 p_q12;      /* Semi-latus rectum in Q12 */
    vu_i64 ex14;       /* Eccentricity vector X in Q14 (1.0 = 16384) */
    vu_i64 ey14;       /* Eccentricity vector Y in Q14 */
    vu_i64 e14;        /* Eccentricity magnitude in Q14 */
    int alt_peri_km;
    int alt_apo_km;
} OrbitalElements;

typedef struct {
    int active;
    vu_i64 x, y;       /* Q20 world coords */
    vu_i64 vx, vy;     /* Q20 vel */
    int ang_q4;
    int spin_q4;
    int life;
} SpentBooster;

/* --- 5 Procedural Cratered Moon & Mars Landing Sites --- */
static const LanderSite lander_sites[NUM_SITES] = {
    {
        "TRANQUILITY BASE", "M1:TRANQUIL", "MOON", 0,
        10, 162, 34, 0,
        0x03060fu, 0x0b1224u,
        0x262d3bu, 0x3f4a5eu,
        0x8a95a6u, 0x576170u, 0x2c3340u, 0xcbd5e1u,
        { 182, 466 }, { 64, 44 }, { 2, 3 },
        0x1047a931u
    },
    {
        "TYCHO CRATER", "M2:TYCHO", "MOON", 0,
        10, 162, 34, 0,
        0x02050cu, 0x0c1528u,
        0x1e283au, 0x3a4a66u,
        0x79879eu, 0x48556bu, 0x222a38u, 0xb8c7deu,
        { 320, 526 }, { 52, 38 }, { 3, 4 },
        0x2a83c517u
    },
    {
        "PROCELLARUM RIDGE", "M3:PROCELLA", "MOON", 0,
        10, 162, 34, 0,
        0x04070fu, 0x101622u,
        0x2c303au, 0x4b5161u,
        0x99958eu, 0x625f58u, 0x33312du, 0xd9d4c9u,
        { 156, 488 }, { 46, 34 }, { 3, 5 },
        0x3f91b2d3u
    },
    {
        "JEZERO CRATER", "R1:JEZERO", "MARS", 1,
        22, 372, 52, 1,
        0x1c0d18u, 0x7c3420u,
        0x5e281cu, 0x8f422au,
        0xc46238u, 0x8a3d22u, 0x471d12u, 0xf0935bu,
        { 216, 468 }, { 54, 38 }, { 3, 4 },
        0x4c72e195u
    },
    {
        "VALLES MARINERIS", "R2:VALLES", "MARS", 1,
        22, 372, 52, -2,
        0x140814u, 0x943618u,
        0x521d18u, 0x873222u,
        0xb84a28u, 0x7a2c18u, 0x3d140cu, 0xf5844bu,
        { 280, 496 }, { 44, 32 }, { 4, 6 },
        0x5d19a47bu
    }
};

/* --- Global Simulation State --- */
static unsigned rng_state = 0x51a7c93du;
static int game_mode = MODE_LANDER;
static int want_quit = 0;
static int paused = 0;
static unsigned frame_counter = 0u;
static int shake_ticks = 0;

/* Controls (pulse timers for crisp responsiveness over discrete key events) */
static int main_burn_ticks = 0;
static int rcs_left_ticks = 0;
static int rcs_right_ticks = 0;
static int sas_auto_level = 0;

/* Toast / Mission Notification */
static char toast_text[72];
static unsigned toast_col = AG_ACCENT;
static int toast_ticks = 0;

/* Persistent Scores */
static unsigned best_lander_score = 0u;
static unsigned best_site_score[NUM_SITES];
static unsigned best_orbit_score = 0u;

/* Lunar Lander State */
static int cur_site = 0;
static int lander_state = LANDER_FLYING;
static int lx = 0, ly = 0;           /* Q12 position */
static int lvx = 0, lvy = 0;         /* Q12 velocity per frame */
static int ltilt_q4 = 0;             /* Q4 angle in degrees (-1440..+1440 = -90..+90) */
static int lang_vel_q4 = 0;          /* Q4 deg/frame */
static int lfuel = L_FUEL_MAX;
static int l_rcs_fuel_div = 0;
static int landed_pad = -1;
static int landing_ticks = 0;
static unsigned mission_score = 0u;
static unsigned last_landing_score = 0u;
static char crash_reason[48];
static int terrain_y[AG_W];
static int bg_ridge_y[AG_W];
static int pad_y[2];
static Boulder boulders[MAX_BOULDERS];
static int boulder_count = 0;

/* Orbital Insertion State */
static int orb_state = ORB_PAD;
static vu_i64 ox = 0, oy = 0;        /* Q20 position relative to planet center */
static vu_i64 ovx = 0, ovy = 0;      /* Q20 velocity per frame */
static int oang_q4 = 0;              /* Q4 degrees (0 = up / north) */
static int oang_vel_q4 = 0;
static int ostage = 1;               /* 1 or 2 */
static int ofuel1 = ORB_S1_FUEL_MAX;
static int ofuel2 = ORB_S2_FUEL_MAX;
static int orb_zoom_q8 = 256;        /* 256 = 1.0x (1 px = 4096 Q12 units) */
static int orb_warp = 1;             /* 1, 2, or 4 */
static int orb_stable_ticks = 0;
static int orb_elapsed_ticks = 0;
static unsigned orb_score = 0u;
static char orb_status_msg[48];
static OrbitalElements orb_elem;
static SpentBooster spent_s1;
static vu_i64 trail_x[MAX_TRAIL];    /* Q12 world coords */
static vu_i64 trail_y[MAX_TRAIL];
static int trail_head = 0;
static int trail_count = 0;
static int trail_div = 0;

/* Shared Visual Pools */
static Particle particles[MAX_PARTICLES];
static Star stars[MAX_STARS];

/* --- Pure Integer Math & String Helpers --- */
static unsigned next_rng(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x ? x : 0x91e10da5u;
    return rng_state;
}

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

static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_cat_uint(char *dst, int cap, unsigned v) {
    char tmp[16];
    ag_int_str(tmp, (long)v);
    str_cat(dst, cap, tmp);
}

static void str_cat_int(char *dst, int cap, int v) {
    char tmp[16];
    ag_int_str(tmp, (long)v);
    str_cat(dst, cap, tmp);
}

static void str_cat_fixed1(char *dst, int cap, int tenths, int show_plus) {
    if (tenths < 0) {
        str_cat(dst, cap, "-");
        tenths = -tenths;
    } else if (show_plus) {
        str_cat(dst, cap, "+");
    }
    str_cat_int(dst, cap, tenths / 10);
    str_cat(dst, cap, ".");
    str_cat_int(dst, cap, tenths % 10);
}

static void str_cat_fixed3(char *dst, int cap, int thousandths) {
    if (thousandths < 0) {
        str_cat(dst, cap, "-");
        thousandths = -thousandths;
    }
    str_cat_int(dst, cap, thousandths / 1000);
    str_cat(dst, cap, ".");
    int frac = thousandths % 1000;
    if (frac < 100) str_cat(dst, cap, "0");
    if (frac < 10) str_cat(dst, cap, "0");
    str_cat_int(dst, cap, frac);
}

static void set_toast(const char *msg, unsigned col, int ticks) {
    ag_scpy(toast_text, msg, (int)sizeof(toast_text));
    toast_col = col;
    toast_ticks = ticks;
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

/* --- Persistent Scores (/home/user/vibelaunch.scores) --- */
static int serialize_scores(char *buf, int cap) {
    buf[0] = 0;
    str_cat(buf, cap, "VIBELAUNCH_SCORES 1\n");
    str_cat(buf, cap, "LANDER ");
    str_cat_uint(buf, cap, best_lander_score);
    str_cat(buf, cap, "\nORBIT ");
    str_cat_uint(buf, cap, best_orbit_score);
    str_cat(buf, cap, "\n");
    for (int i = 0; i < NUM_SITES; ++i) {
        str_cat(buf, cap, "SITE ");
        str_cat_uint(buf, cap, (unsigned)i);
        str_cat(buf, cap, " ");
        str_cat_uint(buf, cap, best_site_score[i]);
        str_cat(buf, cap, "\n");
    }
    return ag_slen(buf);
}

static int parse_scores_buf(const char *buf, int len,
                            unsigned *out_lander, unsigned *out_orbit,
                            unsigned out_sites[NUM_SITES]) {
    int found = 0;
    int i = 0;
    while (i < len) {
        while (i < len && (buf[i] == ' ' || buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\t'))
            ++i;
        if (i + 7 < len && vu_strncmp(buf + i, "LANDER ", 7) == 0) {
            i += 7;
            unsigned val = 0u;
            int digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10u + (unsigned)(buf[i++] - '0');
                ++digits;
            }
            if (digits > 0 && val > *out_lander) { *out_lander = val; ++found; }
        } else if (i + 6 < len && vu_strncmp(buf + i, "ORBIT ", 6) == 0) {
            i += 6;
            unsigned val = 0u;
            int digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10u + (unsigned)(buf[i++] - '0');
                ++digits;
            }
            if (digits > 0 && val > *out_orbit) { *out_orbit = val; ++found; }
        } else if (i + 5 < len && vu_strncmp(buf + i, "SITE ", 5) == 0) {
            i += 5;
            int sid = 0;
            int sdig = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                sid = sid * 10 + (buf[i++] - '0');
                ++sdig;
            }
            while (i < len && buf[i] == ' ') ++i;
            unsigned val = 0u;
            int vdig = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10u + (unsigned)(buf[i++] - '0');
                ++vdig;
            }
            if (sdig > 0 && vdig > 0 && sid >= 0 && sid < NUM_SITES) {
                if (val > out_sites[sid]) out_sites[sid] = val;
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
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibelaunch", idx, ".scores");
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            parse_scores_buf(buf, (int)n, &best_lander_score, &best_orbit_score, best_site_score);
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
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibelaunch", idx, ".scores");
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) return 1;
        if (rc != -VIBE_EEXIST) return 0;
    }
    return 0;
}

static long save_screenshot_interactive(char *saved_path, int cap) {
    for (int idx = 1; idx <= 32; ++idx) {
        make_numbered_path(saved_path, cap, "/home/user/vibelaunch", idx, ".bmp");
        long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* --- Drawing Primitives --- */
static void px_clip(int x, int y, unsigned rgb) {
    if (x >= 0 && x < AG_W && y >= VIEW_Y0 && y < VIEW_Y1)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static void px_a_clip(int x, int y, unsigned rgb, int a) {
    if (x >= 0 && x < AG_W && y >= VIEW_Y0 && y < VIEW_Y1) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void line_clip(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        px_clip(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void line_a_clip(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        px_a_clip(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void fill_circle_a_clip(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VIEW_Y0 || y >= VIEW_Y1) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

static void circle_a_clip(int cx, int cy, int r, unsigned rgb, int a, int dashed) {
    if (r <= 0 || a <= 0) return;
    int x = r, y = 0, err = 1 - r;
    int step = 0;
    while (x >= y) {
        if (!dashed || ((step >> 2) & 1) == 0) {
            px_a_clip(cx + x, cy + y, rgb, a);
            px_a_clip(cx + y, cy + x, rgb, a);
            px_a_clip(cx - y, cy + x, rgb, a);
            px_a_clip(cx - x, cy + y, rgb, a);
            px_a_clip(cx - x, cy - y, rgb, a);
            px_a_clip(cx - y, cy - x, rgb, a);
            px_a_clip(cx + y, cy - x, rgb, a);
            px_a_clip(cx + x, cy - y, rgb, a);
        }
        ++y;
        ++step;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void tri_clip(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int min_y = ag_max(y0, VIEW_Y0);
    int max_y = ag_min(y2, VIEW_Y1 - 1);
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

static void rot_pt(int cx, int cy, int lx_p, int ly_p, int s256, int c256, int *ox_p, int *oy_p) {
    *ox_p = cx + (lx_p * c256 - ly_p * s256) / 256;
    *oy_p = cy + (lx_p * s256 + ly_p * c256) / 256;
}

static void quad_rot(int cx, int cy, int s256, int c256,
                     int x0, int y0, int x1, int y1,
                     int x2, int y2, int x3, int y3, unsigned rgb) {
    int sx0, sy0, sx1, sy1, sx2, sy2, sx3, sy3;
    rot_pt(cx, cy, x0, y0, s256, c256, &sx0, &sy0);
    rot_pt(cx, cy, x1, y1, s256, c256, &sx1, &sy1);
    rot_pt(cx, cy, x2, y2, s256, c256, &sx2, &sy2);
    rot_pt(cx, cy, x3, y3, s256, c256, &sx3, &sy3);
    tri_clip(sx0, sy0, sx1, sy1, sx2, sy2, rgb);
    tri_clip(sx0, sy0, sx2, sy2, sx3, sy3, rgb);
}

/* --- Particle System & Starfield --- */
static void init_stars(unsigned seed) {
    static const unsigned star_cols[5] = {
        0xffffffu, 0xdbeafeu, 0xfef9c3u, 0xc7d2feu, 0xfed7aau
    };
    unsigned saved = rng_state;
    rng_state = seed;
    for (int i = 0; i < MAX_STARS; ++i) {
        unsigned r = next_rng();
        stars[i].x = (int)(r % (unsigned)AG_W);
        stars[i].y = VIEW_Y0 + (int)((r >> 10) % (unsigned)(VIEW_H - 36));
        stars[i].color = star_cols[(r >> 20) % 5u];
        stars[i].phase = (int)((r >> 23) & 255u);
        stars[i].bright = ((r >> 28) & 3u) == 0u ? 1 : 0;
    }
    rng_state = saved;
}

static void clear_particles(void) {
    vu_memset(particles, 0, sizeof(particles));
}

static void spawn_particle(int sx, int sy, int vx, int vy, int grav,
                           unsigned col, int life, int size, int kind) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) {
            particles[i].x = sx << 4;
            particles[i].y = sy << 4;
            particles[i].vx = vx;
            particles[i].vy = vy;
            particles[i].grav = grav;
            particles[i].color = col;
            particles[i].life = life;
            particles[i].max_life = life > 0 ? life : 1;
            particles[i].size = size;
            particles[i].kind = kind;
            return;
        }
    }
}

static void spawn_explosion(int sx, int sy, int grav) {
    static const unsigned exp_cols[5] = {
        0xffffffu, 0xfef08au, 0xfbbf24u, 0xf97316u, 0xef4444u
    };
    /* Shockwave ring */
    spawn_particle(sx, sy, 0, 0, 0, 0xfde047u, 22, 4, 2);
    spawn_particle(sx, sy, 0, 0, 0, 0xf97316u, 30, 2, 2);
    /* Fiery burst & tumbling hull debris */
    for (int i = 0; i < 48; ++i) {
        unsigned r = next_rng();
        int deg = (int)(r % 360u);
        int spd = 14 + (int)((r >> 9) % 52u);
        int vx = (ag_cos256(deg) * spd) >> 8;
        int vy = (ag_sin256(deg) * spd) >> 8;
        int life = 22 + (int)((r >> 16) % 34u);
        int is_debris = (i < 12) ? 1 : 0;
        unsigned col = is_debris ? ((i & 1) ? 0xe2e8f0u : 0xf59e0bu) : exp_cols[(r >> 22) % 5u];
        int sz = is_debris ? 3 : (1 + (int)((r >> 25) & 3u));
        spawn_particle(sx, sy, vx, vy - (grav > 0 ? 12 : 0), grav, col, life, sz, is_debris ? 3 : 0);
    }
    shake_ticks = 22;
}

static void spawn_celebration(int sx, int sy, int grav) {
    static const unsigned cel_cols[5] = {
        0x38bdf8u, 0x22c55eu, 0xfde047u, 0xf472b6u, 0xffffffu
    };
    for (int i = 0; i < 42; ++i) {
        unsigned r = next_rng();
        int deg = (grav > 0) ? (200 + (int)(r % 140u)) : (int)(r % 360u);
        int spd = 18 + (int)((r >> 9) % 44u);
        int vx = (ag_cos256(deg) * spd) >> 8;
        int vy = (ag_sin256(deg) * spd) >> 8;
        int life = 32 + (int)((r >> 16) % 34u);
        spawn_particle(sx, sy, vx, vy, grav, cel_cols[(r >> 22) % 5u], life, 2, 0);
    }
}

static void update_particles(int bounce_terrain) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *p = &particles[i];
        if (p->life <= 0) continue;
        p->x += p->vx;
        p->y += p->vy;
        p->vy += p->grav;
        if (bounce_terrain && p->kind != 2) {
            int sx = p->x >> 4;
            int sy = p->y >> 4;
            if (sx >= 0 && sx < AG_W && sy >= terrain_y[sx]) {
                p->y = (terrain_y[sx] - 1) << 4;
                p->vy = -(p->vy >> 1);
                p->vx = (p->vx * 3) >> 2;
            }
        }
        p->life--;
    }
}

static void draw_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        const Particle *p = &particles[i];
        if (p->life <= 0) continue;
        int sx = p->x >> 4;
        int sy = p->y >> 4;
        int a = (p->life * 255) / p->max_life;
        if (p->kind == 2) {
            int rad = p->size + ((p->max_life - p->life) * 2);
            circle_a_clip(sx, sy, rad, p->color, a, 0);
        } else if (p->kind == 1) {
            fill_circle_a_clip(sx, sy, p->size, p->color, (a * 170) >> 8);
        } else {
            int sz = p->size;
            if (sz <= 1) {
                px_a_clip(sx, sy, p->color, a);
            } else {
                for (int dy = 0; dy < sz; ++dy) {
                    for (int dx = 0; dx < sz; ++dx) {
                        px_a_clip(sx + dx - sz / 2, sy + dy - sz / 2, p->color, a);
                    }
                }
            }
        }
    }
}

/* ============================================================================
 * MODE 1: LUNAR LANDER (5 Procedural Cratered Moon / Mars Terrains)
 * ============================================================================ */

static void generate_terrain(int site_idx) {
    const LanderSite *st = &lander_sites[site_idx];
    unsigned saved = rng_state;
    rng_state = st->seed;

    /* 1. Background parallax mountain/crater silhouette */
    for (int x = 0; x < AG_W; ++x) {
        int h = 236;
        if (site_idx == 1) h = 216 + (ag_abs(x - 320) * 18) / 320;      /* Tycho basin */
        else if (site_idx == 4) h = 198 + ((x > 160 && x < 480) ? 48 : 0); /* Valles gorge */
        h += (ag_sin256((x * 135) / 100 + (int)(st->seed & 255u)) * 18) >> 8;
        h += (ag_sin256((x * 310) / 100 + 70) * 9) >> 8;
        h += (ag_sin256((x * 740) / 100 + 190) * 4) >> 8;
        bg_ridge_y[x] = ag_clamp(h, 178, 296);
    }

    /* 2. Foreground base elevation profile per site */
    for (int x = 0; x < AG_W; ++x) {
        int base = 278;
        if (site_idx == 0) {
            /* Sea of Tranquility: gentle lunar mare with rimmed craters */
            base = 282 + ((ag_sin256(x + 30) * 14) >> 8)
                       + ((ag_sin256((x * 23) / 10 + 95) * 8) >> 8);
        } else if (site_idx == 1) {
            /* Tycho Crater: high outer crater rimwalls + central rebound peak */
            int dx = ag_abs(x - 320);
            int bowl = (dx * dx) / 1600;
            int peak = (dx < 84) ? ((84 - dx) * 26) / 84 : 0;
            base = 294 - ag_min(bowl, 78) - peak
                       + ((ag_sin256(x * 3 + 12) * 8) >> 8);
        } else if (site_idx == 2) {
            /* Procellarum Ridge: jagged twin highlands & deep valley */
            int ridge1 = (ag_abs(x - 310) < 110) ? ((110 - ag_abs(x - 310)) * 52) / 110 : 0;
            int ridge2 = (x < 95) ? ((95 - x) * 42) / 95 : 0;
            int ridge3 = (x > 555) ? ((x - 555) * 46) / 85 : 0;
            base = 294 - ridge1 - ridge2 - ridge3
                       + ((ag_sin256(x * 4 + 45) * 11) >> 8);
        } else if (site_idx == 3) {
            /* Jezero Crater (Mars): terraced ancient delta & layered rim */
            int d = ag_abs(x - 330);
            int terrace = (d > 190) ? 46 : ((d > 110) ? 20 : 0);
            base = 292 - terrace
                       + ((ag_sin256((x * 18) / 10 + 20) * 12) >> 8)
                       + ((ag_sin256(x * 5 + 80) * 6) >> 8);
        } else {
            /* Valles Marineris (Mars): dramatic deep canyon between sheer cliffs */
            int left_wall = (x < 175) ? ((175 - x) * 92) / 175 : 0;
            int right_wall = (x > 555) ? ((x - 555) * 76) / 85 : 0;
            int mid_butte = (ag_abs(x - 392) < 58) ? ((58 - ag_abs(x - 392)) * 42) / 58 : 0;
            base = 304 - left_wall - right_wall - mid_butte
                       + ((ag_sin256(x * 4 + 140) * 8) >> 8);
        }
        /* Fine craggy lunar/Martian micro-relief */
        base += ((ag_sin256(x * 9 + (int)(st->seed & 127u)) * 4) >> 8);
        base += ((ag_sin256(x * 17 + 33) * 2) >> 8);
        terrain_y[x] = ag_clamp(base, 198, 326);
    }

    /* 3. Carve 10 authentic parabolic impact craters with raised ejecta rims */
    for (int c = 0; c < 10; ++c) {
        unsigned r = next_rng();
        int cx = 36 + (int)(r % (unsigned)(AG_W - 72));
        int rad = 16 + (int)((r >> 10) % 28u);
        int depth = 7 + (int)((r >> 16) % 14u);
        int rim_w = ag_max(6, rad / 3);
        int rim_h = ag_max(3, depth / 3);
        for (int x = ag_max(0, cx - rad - rim_w); x < ag_min(AG_W, cx + rad + rim_w); ++x) {
            int dx = ag_abs(x - cx);
            if (dx < rad) {
                int bowl = (depth * (rad * rad - dx * dx)) / (rad * rad);
                terrain_y[x] += bowl;
            } else {
                int rd = dx - rad;
                if (rd < rim_w) {
                    int lip = (rim_h * (rim_w - rd)) / rim_w;
                    terrain_y[x] -= lip;
                }
            }
            terrain_y[x] = ag_clamp(terrain_y[x], 192, 328);
        }
    }

    /* 4. Carve 2 flat reinforced landing pads with smooth approach shoulders */
    for (int p = 0; p < 2; ++p) {
        int cx = st->pad_x[p];
        int hw = st->pad_w[p] / 2;
        int x0 = ag_clamp(cx - hw, 12, AG_W - 12);
        int x1 = ag_clamp(cx + hw, 12, AG_W - 12);
        int sum = 0;
        for (int x = x0; x <= x1; ++x) sum += terrain_y[x];
        int py = sum / (x1 - x0 + 1);
        py = ag_clamp(py, 246, 320);
        pad_y[p] = py;
        for (int x = x0; x <= x1; ++x) terrain_y[x] = py;

        /* Smooth shoulders over 14 px outside pad */
        for (int s = 1; s <= 14; ++s) {
            int xl = x0 - s;
            if (xl >= 0) terrain_y[xl] = (py * (15 - s) + terrain_y[xl] * s) / 15;
            int xr = x1 + s;
            if (xr < AG_W) terrain_y[xr] = (py * (15 - s) + terrain_y[xr] * s) / 15;
        }
    }

    /* 5. Scatter surface boulders outside the landing pads */
    boulder_count = 0;
    for (int i = 0; i < MAX_BOULDERS; ++i) {
        unsigned r = next_rng();
        int bx = 14 + (int)(r % (unsigned)(AG_W - 28));
        int on_pad = 0;
        for (int p = 0; p < 2; ++p) {
            if (ag_abs(bx - st->pad_x[p]) < st->pad_w[p] / 2 + 10) on_pad = 1;
        }
        if (on_pad) continue;
        boulders[boulder_count].x = bx;
        boulders[boulder_count].r = 2 + (int)((r >> 12) % 4u);
        boulders[boulder_count].color = ((r >> 16) & 1u) ? st->surf_top : st->crater_rim;
        boulder_count++;
    }

    init_stars(st->seed ^ 0xa53c1927u);
    rng_state = saved;
}

static void reset_lander(int site_idx) {
    cur_site = ag_clamp(site_idx, 0, NUM_SITES - 1);
    generate_terrain(cur_site);
    clear_particles();

    lander_state = LANDER_FLYING;
    lx = 232 * L_FP;
    ly = 68 * L_FP;
    lvx = (cur_site & 1) ? -540 : 620;   /* Gentle initial lateral approach drift */
    lvy = 180;                           /* Initial descent */
    ltilt_q4 = 0;
    lang_vel_q4 = 0;
    lfuel = L_FUEL_MAX;
    l_rcs_fuel_div = 0;
    landed_pad = -1;
    landing_ticks = 0;
    last_landing_score = 0u;
    crash_reason[0] = 0;

    main_burn_ticks = 0;
    rcs_left_ticks = 0;
    rcs_right_ticks = 0;
    shake_ticks = 0;
    paused = 0;
}

static int lander_ground_alt(void) {
    int sx = ag_clamp(lx >> L_SHIFT, 0, AG_W - 1);
    int feet_y = (ly >> L_SHIFT) + 10;
    int alt = terrain_y[sx] - feet_y;
    return alt < 0 ? 0 : alt;
}

static int lander_over_pad_index(void) {
    const LanderSite *st = &lander_sites[cur_site];
    int sx = lx >> L_SHIFT;
    for (int p = 0; p < 2; ++p) {
        int hw = st->pad_w[p] / 2;
        if (sx - 8 >= st->pad_x[p] - hw && sx + 8 <= st->pad_x[p] + hw)
            return p;
    }
    return -1;
}

static void step_lander(int interactive) {
    const LanderSite *st = &lander_sites[cur_site];

    if (shake_ticks > 0) shake_ticks--;
    if (toast_ticks > 0) toast_ticks--;
    update_particles(1);

    if (lander_state != LANDER_FLYING) {
        landing_ticks++;
        if (lander_state == LANDER_LANDED && landing_ticks < 90 && (landing_ticks % 18) == 0) {
            spawn_celebration(lx >> L_SHIFT, (ly >> L_SHIFT) - 10, 1);
        }
        return;
    }

    int burning = (main_burn_ticks > 0 && lfuel > 0) ? 1 : 0;
    int rcs_l = (rcs_left_ticks > 0 && lfuel > 0) ? 1 : 0;
    int rcs_r = (rcs_right_ticks > 0 && lfuel > 0) ? 1 : 0;

    if (main_burn_ticks > 0) main_burn_ticks--;
    if (rcs_left_ticks > 0) rcs_left_ticks--;
    if (rcs_right_ticks > 0) rcs_right_ticks--;

    /* 1. Attitude / RCS Rotation Physics */
    if (rcs_l) {
        lang_vel_q4 -= 5;
        if (++l_rcs_fuel_div >= 4) { l_rcs_fuel_div = 0; if (lfuel > 0) lfuel--; }
    } else if (rcs_r) {
        lang_vel_q4 += 5;
        if (++l_rcs_fuel_div >= 4) { l_rcs_fuel_div = 0; if (lfuel > 0) lfuel--; }
    } else if (sas_auto_level) {
        /* Smooth SAS auto-leveling back to upright */
        if (ltilt_q4 > 12) lang_vel_q4 -= 3;
        else if (ltilt_q4 < -12) lang_vel_q4 += 3;
        else { ltilt_q4 = 0; lang_vel_q4 = 0; }
        lang_vel_q4 = (lang_vel_q4 * 7) / 8;
    } else {
        /* Gentle gyro damping so ship stays crisp and controllable */
        if (lang_vel_q4 > 0) lang_vel_q4 = (lang_vel_q4 * 13) / 16;
        else if (lang_vel_q4 < 0) lang_vel_q4 = (lang_vel_q4 * 13) / 16;
    }
    lang_vel_q4 = ag_clamp(lang_vel_q4, -36, 36);
    ltilt_q4 = ag_clamp(ltilt_q4 + lang_vel_q4, -85 * 16, 85 * 16);

    int deg = ltilt_q4 >> 4;
    int s256 = ag_sin256(deg);
    int c256 = ag_cos256(deg);

    /* 2. Gravity, Atmospheric Drag, Mars Crosswind & Main Thruster */
    lvy += st->gravity_q12;
    if (st->is_mars) {
        lvx -= lvx / 512;
        lvy -= lvy / 512;
        if ((frame_counter & 3u) == 0u) lvx += st->wind_q12;
    }

    if (burning) {
        int tx = (st->thrust_q12 * s256) / 256;
        int ty = -(st->thrust_q12 * c256) / 256;
        lvx += tx;
        lvy += ty;
        lfuel -= 3;
        if (lfuel < 0) lfuel = 0;

        /* Spawn fiery plasma exhaust particles */
        int sx = lx >> L_SHIFT;
        int sy = ly >> L_SHIFT;
        int nx, ny;
        rot_pt(sx, sy, 0, 10, s256, c256, &nx, &ny);
        for (int k = 0; k < 2; ++k) {
            unsigned r = next_rng();
            int jitter = (int)(r % 17u) - 8;
            int ex_vx = (lvx >> 8) - ((s256 * 34) >> 8) + jitter;
            int ex_vy = (lvy >> 8) + ((c256 * 38) >> 8) + (int)((r >> 8) % 10u);
            unsigned col = ((r >> 12) & 1u) ? 0xfef08au : 0xf97316u;
            spawn_particle(nx, ny, ex_vx, ex_vy, 0, col, 10 + (int)((r >> 16) % 9u), 2, 0);
        }

        /* Engine backwash kicks up lunar/Martian regolith dust near surface */
        int alt = lander_ground_alt();
        if (alt < 52 && sx >= 8 && sx < AG_W - 8) {
            int gy = terrain_y[sx];
            for (int k = 0; k < 2; ++k) {
                unsigned r = next_rng();
                int dir = (k == 0) ? -1 : 1;
                int dvx = dir * (16 + (int)(r % 26u));
                int dvy = -(6 + (int)((r >> 8) % 14u));
                unsigned dcol = st->is_mars ? 0xd97746u : 0x94a3b8u;
                spawn_particle(sx + dir * 4, gy - 2, dvx, dvy, 1, dcol, 16 + (int)((r >> 16) % 12u), 2, 1);
            }
        }
    }

    /* RCS Cold-Gas Jet Puffs */
    if (rcs_l || rcs_r) {
        int sx = lx >> L_SHIFT;
        int sy = ly >> L_SHIFT;
        int jx, jy;
        int side = rcs_r ? -7 : 7;
        rot_pt(sx, sy, side, -4, s256, c256, &jx, &jy);
        int jvx = (lvx >> 8) + (side * c256) / 64;
        int jvy = (lvy >> 8) + (side * s256) / 64;
        spawn_particle(jx, jy, jvx, jvy, 0, 0xbae6fdu, 9, 1, 0);
    }

    /* Mars drifting high-altitude dust motes */
    if (st->is_mars && (frame_counter % 7u) == 0u) {
        unsigned r = next_rng();
        int dx = (st->wind_q12 >= 0) ? 2 : (AG_W - 3);
        int dy = VIEW_Y0 + 30 + (int)(r % 210u);
        spawn_particle(dx, dy, st->wind_q12 >= 0 ? 18 : -18, 2, 0, 0xfdba74u, 70, 1, 1);
    }

    /* 3. Integrate Position & Horizontal Wrap / Sky Ceiling */
    lx += lvx;
    ly += lvy;
    if (lx < 16 * L_FP) { lx = 16 * L_FP; if (lvx < 0) lvx = -(lvx / 3); }
    if (lx > (AG_W - 16) * L_FP) { lx = (AG_W - 16) * L_FP; if (lvx > 0) lvx = -(lvx / 3); }
    if (ly < (VIEW_Y0 + 14) * L_FP) {
        ly = (VIEW_Y0 + 14) * L_FP;
        if (lvy < 0) lvy = 0;
    }

    /* 4. Three-Point Terrain & Pad Collision Detection */
    int sx = lx >> L_SHIFT;
    int sy = ly >> L_SHIFT;
    int flx, fly, frx, fry;
    rot_pt(sx, sy, -9, 10, s256, c256, &flx, &fly);
    rot_pt(sx, sy,  9, 10, s256, c256, &frx, &fry);

    int c_cx = ag_clamp(sx, 0, AG_W - 1);
    int c_lx = ag_clamp(flx, 0, AG_W - 1);
    int c_rx = ag_clamp(frx, 0, AG_W - 1);

    int hit = (fly >= terrain_y[c_lx]) || (fry >= terrain_y[c_rx]) || (sy + 6 >= terrain_y[c_cx]);
    if (hit) {
        int pad_idx = lander_over_pad_index();
        int abs_tilt = ag_abs(deg);
        int safe_v = (lvy <= L_SAFE_VSPD);
        int safe_h = (ag_abs(lvx) <= L_SAFE_HSPD);
        int safe_t = (abs_tilt <= L_SAFE_TILT);

        if (pad_idx >= 0 && safe_v && safe_h && safe_t) {
            /* SAFE TOUCHDOWN! */
            lander_state = LANDER_LANDED;
            landed_pad = pad_idx;
            landing_ticks = 0;
            ly = (pad_y[pad_idx] - 10) * L_FP;
            ltilt_q4 = 0;
            lang_vel_q4 = 0;

            int mult = st->pad_mult[pad_idx];
            int soft_v = ag_max(0, 200 - (ag_max(0, lvy) * 200) / L_SAFE_VSPD);
            int soft_h = ag_max(0, 120 - (ag_abs(lvx) * 120) / L_SAFE_HSPD);
            int dist_c = ag_abs(sx - st->pad_x[pad_idx]);
            int center_b = ag_max(0, 200 - dist_c * 8);
            int fuel_b = lfuel;
            int site_b = cur_site * 150;
            unsigned score = (unsigned)(500 * mult + soft_v + soft_h + center_b + fuel_b + site_b);

            last_landing_score = score;
            mission_score += score;
            lvx = 0;
            lvy = 0;

            int new_best = 0;
            if (score > best_site_score[cur_site]) {
                best_site_score[cur_site] = score;
                new_best = 1;
            }
            if (mission_score > best_lander_score) {
                best_lander_score = mission_score;
                new_best = 1;
            }
            if (interactive && new_best) save_scores();

            spawn_celebration(sx, pad_y[pad_idx] - 10, 1);
            set_toast(st->is_mars ? "MARS TOUCHDOWN CONFIRMED!" : "THE EAGLE HAS LANDED!", AG_OK, 150);
        } else {
            /* CRASH! */
            lander_state = LANDER_CRASHED;
            landing_ticks = 0;
            if (pad_idx < 0) ag_scpy(crash_reason, "MISSED LANDING PAD", (int)sizeof(crash_reason));
            else if (!safe_v) ag_scpy(crash_reason, "HARD IMPACT (V-SPD > 5.0 m/s)", (int)sizeof(crash_reason));
            else if (!safe_h) ag_scpy(crash_reason, "LATERAL DRIFT (H-SPD > 3.0 m/s)", (int)sizeof(crash_reason));
            else ag_scpy(crash_reason, "EXCESSIVE TILT ANGLE (> 12 DEG)", (int)sizeof(crash_reason));

            lvx = 0;
            lvy = 0;
            spawn_explosion(sx, ag_min(sy, terrain_y[c_cx] - 3), 2);
            set_toast(crash_reason, AG_DANGER, 150);
        }
    }
}

static void draw_celestial_body_lander(const LanderSite *st) {
    if (!st->is_mars) {
        /* Earthrise hanging in lunar sky */
        int ex = (cur_site == 0) ? 430 : ((cur_site == 1) ? 196 : 368);
        int ey = (cur_site == 0) ? 94 : ((cur_site == 1) ? 88 : 108);
        int er = 26;
        fill_circle_a_clip(ex, ey, er + 6, 0x38bdf8u, 32);
        fill_circle_a_clip(ex, ey, er + 3, 0x60a5fau, 48);
        int r2 = er * er;
        for (int dy = -er; dy <= er; ++dy) {
            int y = ey + dy;
            if (y < VIEW_Y0 || y >= VIEW_Y1) continue;
            int dx_max = (int)ag_isqrt((unsigned)(r2 - dy * dy));
            for (int dx = -dx_max; dx <= dx_max; ++dx) {
                int x = ex + dx;
                if (x < 0 || x >= AG_W) continue;
                /* Crescent sunlight from upper-left */
                int lit = -dx * 5 - dy * 3 + er * 2;
                if (lit < -6) {
                    ag_fb[y * AG_W + x] = 0x0a1324u;
                    continue;
                }
                int w = ag_sin256(dx * 11 + dy * 7 + 40) + ag_cos256(dx * 7 - dy * 13);
                unsigned c = (w > 110) ? 0x34a853u : 0x1d68c4u;
                int cloud = ag_sin256(dx * 16 + dy * 22 + 120);
                if (cloud > 155) c = ag_blend(c, 0xf1f5f9u, 185);
                if (ag_abs(dy) > er - 4) c = ag_blend(c, 0xe2e8f0u, 190);
                int shade = ag_clamp((lit + 12) * 3, 40, 255);
                ag_fb[y * AG_W + x] = ag_blend(0x091120u, c, shade);
            }
        }
    } else {
        /* Martian twin moons / hazy sun glow */
        int sx = (cur_site == 3) ? 412 : 210;
        int sy = 96;
        fill_circle_a_clip(sx, sy, 28, 0xf59e0bu, 24);
        fill_circle_a_clip(sx, sy, 16, 0xfdba74u, 45);
        fill_circle_a_clip(sx, sy, 8, 0xfef3c7u, 140);
        /* Tiny cratered Phobos */
        int px = (cur_site == 3) ? 236 : 424;
        int py = 84;
        ag_fill_circle(px, py, 6, 0x8c7365u);
        ag_fill_circle(px - 2, py - 2, 2, 0xc2a899u);
        ag_fill_circle(px + 2, py + 1, 2, 0x574338u);
    }
}

static void draw_lander_ship(int cx, int cy, int deg, int burning, int rcs_l, int rcs_r) {
    int s256 = ag_sin256(deg);
    int c256 = ag_cos256(deg);

    /* 1. Glowing Main Engine Thruster Plume */
    if (burning) {
        unsigned r = next_rng();
        int flen = 18 + (int)(r % 11u);
        int nx_l, ny_l, nx_r, ny_r, tip_x, tip_y;
        int in_l, in_ly, in_r, in_ry, mid_x, mid_y;
        int core_x, core_y;

        /* Outer orange-red halo flame */
        rot_pt(cx, cy, -5, 8, s256, c256, &nx_l, &ny_l);
        rot_pt(cx, cy,  5, 8, s256, c256, &nx_r, &ny_r);
        rot_pt(cx, cy, (int)(r % 5u) - 2, 10 + flen, s256, c256, &tip_x, &tip_y);
        tri_clip(nx_l, ny_l, nx_r, ny_r, tip_x, tip_y, 0xf97316u);

        /* Inner yellow-white hot plasma cone */
        rot_pt(cx, cy, -3, 8, s256, c256, &in_l, &in_ly);
        rot_pt(cx, cy,  3, 8, s256, c256, &in_r, &in_ry);
        rot_pt(cx, cy, 0, 9 + (flen * 2) / 3, s256, c256, &mid_x, &mid_y);
        tri_clip(in_l, in_ly, in_r, in_ry, mid_x, mid_y, 0xfef08au);

        /* Blue-white Mach diamond core */
        rot_pt(cx, cy, 0, 12 + flen / 3, s256, c256, &core_x, &core_y);
        line_clip(cx + (-s256 * 8) / 256, cy + (c256 * 8) / 256, core_x, core_y, 0xe0f2feu);
        fill_circle_a_clip(cx + (-s256 * 10) / 256, cy + (c256 * 10) / 256, 7, 0xf97316u, 55);
    }

    /* 2. RCS Side Jet Plumes */
    if (rcs_r) {
        int j0x, j0y, j1x, j1y;
        rot_pt(cx, cy, -6, -4, s256, c256, &j0x, &j0y);
        rot_pt(cx, cy, -15, -4, s256, c256, &j1x, &j1y);
        line_clip(j0x, j0y, j1x, j1y, 0x7dd3fcu);
        rot_pt(cx, cy, 6, 4, s256, c256, &j0x, &j0y);
        rot_pt(cx, cy, 14, 4, s256, c256, &j1x, &j1y);
        line_clip(j0x, j0y, j1x, j1y, 0x7dd3fcu);
    }
    if (rcs_l) {
        int j0x, j0y, j1x, j1y;
        rot_pt(cx, cy, 6, -4, s256, c256, &j0x, &j0y);
        rot_pt(cx, cy, 15, -4, s256, c256, &j1x, &j1y);
        line_clip(j0x, j0y, j1x, j1y, 0x7dd3fcu);
        rot_pt(cx, cy, -6, 4, s256, c256, &j0x, &j0y);
        rot_pt(cx, cy, -14, 4, s256, c256, &j1x, &j1y);
        line_clip(j0x, j0y, j1x, j1y, 0x7dd3fcu);
    }

    /* 3. Splayed Metallic Landing Legs & Footpads */
    int lhx, lhy, lfx, lfy, rhx, rhy, rfx, rfy;
    int lsx, lsy, rsx, rsy;
    rot_pt(cx, cy, -6, 3, s256, c256, &lhx, &lhy);
    rot_pt(cx, cy, -10, 10, s256, c256, &lfx, &lfy);
    rot_pt(cx, cy, 6, 3, s256, c256, &rhx, &rhy);
    rot_pt(cx, cy, 10, 10, s256, c256, &rfx, &rfy);
    rot_pt(cx, cy, -4, 6, s256, c256, &lsx, &lsy);
    rot_pt(cx, cy, 4, 6, s256, c256, &rsx, &rsy);

    line_clip(lhx, lhy, lfx, lfy, 0xcbd5e1u);
    line_clip(lsx, lsy, lfx, lfy, 0x94a3b8u);
    line_clip(rhx, rhy, rfx, rfy, 0xcbd5e1u);
    line_clip(rsx, rsy, rfx, rfy, 0x94a3b8u);

    /* Footpads */
    int fp0x, fp0y, fp1x, fp1y;
    rot_pt(cx, cy, -12, 10, s256, c256, &fp0x, &fp0y);
    rot_pt(cx, cy, -7, 10, s256, c256, &fp1x, &fp1y);
    line_clip(fp0x, fp0y, fp1x, fp1y, 0xfbbf24u);
    rot_pt(cx, cy, 7, 10, s256, c256, &fp0x, &fp0y);
    rot_pt(cx, cy, 12, 10, s256, c256, &fp1x, &fp1y);
    line_clip(fp0x, fp0y, fp1x, fp1y, 0xfbbf24u);

    /* 4. Engine Bell Nozzle */
    quad_rot(cx, cy, s256, c256, -2, 6, 2, 6, 4, 9, -4, 9, 0x475569u);

    /* 5. Gold Foil Descent Stage */
    quad_rot(cx, cy, s256, c256, -7, 1, 7, 1, 6, 6, -6, 6, 0xd97706u);
    quad_rot(cx, cy, s256, c256, -6, 2, 1, 2, 0, 5, -5, 5, 0xfbbf24u);

    /* 6. Silver-White Faceted Ascent Cabin */
    quad_rot(cx, cy, s256, c256, -5, -7, 5, -7, 6, 1, -6, 1, 0xe2e8f0u);
    quad_rot(cx, cy, s256, c256, 1, -7, 5, -7, 6, 1, 1, 1, 0x94a3b8u);

    /* 7. Glowing Cockpit Viewport */
    quad_rot(cx, cy, s256, c256, -3, -5, 3, -5, 2, -2, -2, -2, 0x38bdf8u);

    /* 8. Communications Dish & Blinking Strobe */
    int ax0, ay0, ax1, ay1;
    rot_pt(cx, cy, 0, -7, s256, c256, &ax0, &ay0);
    rot_pt(cx, cy, 0, -11, s256, c256, &ax1, &ay1);
    line_clip(ax0, ay0, ax1, ay1, 0x94a3b8u);
    unsigned strobe = ((frame_counter / 12u) & 1u) ? 0x22c55eu : 0xef4444u;
    px_clip(ax1, ay1, strobe);
    px_clip(ax1 + 1, ay1, strobe);
}

static void render_lander(int shake_x, int shake_y) {
    const LanderSite *st = &lander_sites[cur_site];

    /* 1. Sky Gradient */
    ag_grad_v(0, VIEW_Y0, AG_W, VIEW_H, st->sky_top, st->sky_bot);

    /* 2. Twinkling Starfield */
    for (int i = 0; i < MAX_STARS; ++i) {
        int sx = stars[i].x;
        int sy = stars[i].y;
        if (st->is_mars && sy > 210) continue; /* Dusty lower Mars horizon hides faint stars */
        int tw = ag_sin256((int)(frame_counter * 3u) + stars[i].phase);
        int a = stars[i].bright ? (190 + (tw >> 2)) : (110 + (tw >> 2));
        if (st->is_mars) a = (a * ag_clamp(220 - sy, 20, 180)) / 180;
        px_a_clip(sx, sy, stars[i].color, ag_clamp(a, 30, 255));
        if (stars[i].bright && a > 210) {
            px_a_clip(sx + 1, sy, stars[i].color, 110);
            px_a_clip(sx - 1, sy, stars[i].color, 110);
        }
    }

    /* 3. Celestial Sky Body (Earthrise or Martian Sun + Phobos) */
    draw_celestial_body_lander(st);

    /* 4. Distant Parallax Mountain Ridge */
    for (int x = 0; x < AG_W; ++x) {
        int ry = bg_ridge_y[x] + shake_y / 2;
        if (ry < VIEW_Y0) ry = VIEW_Y0;
        if (ry < VIEW_Y1) {
            px_clip(x, ry, st->far_hi);
            for (int y = ry + 1; y < VIEW_Y1; ++y) {
                ag_fb[y * AG_W + x] = st->far_col;
            }
        }
    }

    /* 5. Foreground Cratered Regolith Terrain with Geological Shading */
    for (int x = 0; x < AG_W; ++x) {
        int sx = ag_clamp(x - shake_x, 0, AG_W - 1);
        int ty = terrain_y[sx] + shake_y;
        int slope = (sx > 0) ? (terrain_y[sx] - terrain_y[sx - 1]) : 0;
        unsigned rim = (slope < 0) ? st->crater_rim : ((slope > 0) ? st->surf_mid : st->surf_top);
        if (ty < VIEW_Y1) {
            px_clip(x, ty, rim);
            if (ty + 1 < VIEW_Y1) px_clip(x, ty + 1, st->surf_top);
            for (int y = ag_max(ty + 2, VIEW_Y0); y < VIEW_Y1; ++y) {
                int depth = y - ty;
                unsigned col;
                if (depth < 10) col = st->surf_top;
                else if (depth < 28) col = st->surf_mid;
                else col = st->surf_deep;
                /* Subtle horizontal strata & rocky noise */
                if (((y + (sx >> 3)) & 7) == 0 && depth > 6) {
                    col = ag_blend(col, st->surf_deep, 80);
                } else if (((sx * 7 + y * 13) & 31) == 0) {
                    col = ag_blend(col, st->crater_rim, 45);
                }
                ag_fb[y * AG_W + x] = col;
            }
        }
    }

    /* 6. Surface Boulders */
    for (int i = 0; i < boulder_count; ++i) {
        int bx = boulders[i].x + shake_x;
        int by = terrain_y[boulders[i].x] + shake_y;
        int br = boulders[i].r;
        fill_circle_a_clip(bx, by - br / 2, br, boulders[i].color, 220);
        px_clip(bx - 1, by - br / 2 - 1, st->crater_rim);
    }

    /* 7. Landing Pads, Animated Beacons & Approach Guide Cones */
    int over_pad = lander_over_pad_index();
    for (int p = 0; p < 2; ++p) {
        int hw = st->pad_w[p] / 2;
        int px0 = st->pad_x[p] - hw + shake_x;
        int px1 = st->pad_x[p] + hw + shake_x;
        int py = pad_y[p] + shake_y;
        int active = (over_pad == p && lander_state == LANDER_FLYING) || (landed_pad == p);
        unsigned beacon = active ? AG_OK : (((frame_counter / 15u + (unsigned)p) & 1u) ? AG_ACCENT : AG_WARN);

        /* Approach guidance light cone */
        if (active && lander_state == LANDER_FLYING) {
            for (int h = 1; h <= 24; ++h) {
                int a = (25 - h) * 3;
                line_a_clip(px0 + 2 + h / 3, py - h, px1 - 2 - h / 3, py - h, AG_OK, a);
            }
        }

        /* Reinforced steel pad surface + yellow/black hazard chevrons */
        ag_rect(px0, py - 2, px1 - px0 + 1, 5, 0x334155u);
        ag_rect(px0, py - 2, px1 - px0 + 1, 1, active ? AG_OK : 0x94a3b8u);
        for (int hx = px0 + 3; hx < px1 - 4; hx += 8) {
            ag_rect(hx, py, 4, 2, 0xfbbf24u);
        }

        /* Left & right glowing beacon posts */
        ag_rect(px0 - 1, py - 7, 2, 6, 0x64748bu);
        ag_rect(px1, py - 7, 2, 6, 0x64748bu);
        fill_circle_a_clip(px0, py - 8, 4, beacon, 95);
        fill_circle_a_clip(px1, py - 8, 4, beacon, 95);
        px_clip(px0, py - 8, 0xffffffu);
        px_clip(px1, py - 8, 0xffffffu);

        /* Pad multiplier label */
        char mstr[8];
        mstr[0] = 0;
        str_cat_int(mstr, (int)sizeof(mstr), st->pad_mult[p]);
        str_cat(mstr, (int)sizeof(mstr), "X PAD");
        int tw = ag_slen(mstr) * 6;
        ag_text(st->pad_x[p] - tw / 2 + shake_x, ag_min(py + 6, VIEW_Y1 - 9), mstr,
                active ? AG_OK : 0xfde047u);
    }

    /* 8. Radar Laser Altimeter Line (when flying) */
    int sx = (lx >> L_SHIFT) + shake_x;
    int sy = (ly >> L_SHIFT) + shake_y;
    if (lander_state == LANDER_FLYING) {
        int gx = ag_clamp(lx >> L_SHIFT, 0, AG_W - 1);
        int gy = terrain_y[gx] + shake_y;
        unsigned rcol = (over_pad >= 0) ? AG_OK : AG_ACCENT;
        for (int y = sy + 12; y < gy; y += 6) {
            px_a_clip(sx, y, rcol, 140);
            px_a_clip(sx, y + 1, rcol, 110);
        }
        fill_circle_a_clip(sx, gy - 1, 2, rcol, 210);
    }

    /* 9. Celebratory Flag Deployed Next to Landed Craft */
    if (lander_state == LANDER_LANDED) {
        int fx = sx + 16;
        int fy = pad_y[landed_pad >= 0 ? landed_pad : 0] + shake_y;
        line_clip(fx, fy - 2, fx, fy - 16, 0xe2e8f0u);
        ag_rect(fx + 1, fy - 16, 10, 6, st->is_mars ? 0xf97316u : 0x38bdf8u);
        ag_rect(fx + 1, fy - 13, 10, 1, 0xfef08au);
    }

    /* 10. Lander Spacecraft (hidden when destroyed) */
    if (lander_state != LANDER_CRASHED) {
        int burning = (lander_state == LANDER_FLYING && main_burn_ticks > 0 && lfuel > 0);
        int rl = (lander_state == LANDER_FLYING && rcs_left_ticks > 0 && lfuel > 0);
        int rr = (lander_state == LANDER_FLYING && rcs_right_ticks > 0 && lfuel > 0);
        draw_lander_ship(sx, sy, ltilt_q4 >> 4, burning, rl, rr);
    }

    /* 11. Exhaust, Dust, Celebration & Explosion Particles */
    draw_particles();

    /* 12. Mission Touchdown / Crash Overlay Card */
    if (lander_state == LANDER_LANDED) {
        ag_rect_a(168, 92, 304, 118, 0x09101eu, 215);
        ag_frame(168, 92, 304, 118, AG_OK);
        ag_rect(169, 93, 302, 2, AG_OK);
        ag_text_s(190, 102, "TOUCHDOWN CONFIRMED!", AG_OK, 2);

        char line[64];
        line[0] = 0;
        str_cat(line, (int)sizeof(line), "SITE: ");
        str_cat(line, (int)sizeof(line), st->name);
        ag_text(184, 126, line, AG_TEXT);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), "LANDING BONUS : +");
        str_cat_uint(line, (int)sizeof(line), last_landing_score);
        ag_text(184, 140, line, 0xfde047u);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), "MISSION SCORE : ");
        str_cat_uint(line, (int)sizeof(line), mission_score);
        str_cat(line, (int)sizeof(line), "   BEST: ");
        str_cat_uint(line, (int)sizeof(line), best_lander_score);
        ag_text(184, 154, line, AG_ACCENT);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), "FUEL SAVED    : ");
        str_cat_int(line, (int)sizeof(line), lfuel / 10);
        str_cat(line, (int)sizeof(line), "%");
        ag_text(184, 168, line, AG_MUTED);

        ag_text(184, 188, "[N/ENTER] Next Site   [R] Replay   [E] BMP", 0x38bdf8u);
    } else if (lander_state == LANDER_CRASHED) {
        ag_rect_a(174, 102, 292, 92, 0x18090cu, 220);
        ag_frame(174, 102, 292, 92, AG_DANGER);
        ag_rect(175, 103, 290, 2, AG_DANGER);
        ag_text_s(216, 112, "VEHICLE LOST!", AG_DANGER, 2);
        ag_text(192, 138, crash_reason, 0xfca5a5u);
        ag_text(192, 154, "SAFE LIMITS: V<=5.0  H<=3.0  TILT<=12 DEG", AG_MUTED);
        ag_text(192, 174, "[R] Retry Site   [N] Next Site   [2] Orbit", 0x38bdf8u);
    }
}

/* ============================================================================
 * MODE 2: ORBITAL INSERTION (2-Stage Rocket + Live Keplerian Orbit Ellipse)
 * ============================================================================ */

static void compute_kepler_orbit(vu_i64 x20, vu_i64 y20, vu_i64 vx20, vu_i64 vy20,
                                 OrbitalElements *out) {
    vu_memset(out, 0, sizeof(*out));

    vu_i64 xr = x20 >> 8;     /* Q12 position */
    vu_i64 yr = y20 >> 8;
    vu_i64 vx14 = vx20 >> 6;  /* Q14 velocity (= 4 * Q12) */
    vu_i64 vy14 = vy20 >> 6;

    vu_u64 r2 = (vu_u64)(xr * xr + yr * yr);
    if (r2 < 1024ULL) return;
    vu_i64 r = (vu_i64)isqrt64(r2);
    if (r < 64) return;

    /* Specific orbital energy scaled by 16: E16 = v14^2/2 - 16*MU/r */
    vu_i64 v2_28 = vx14 * vx14 + vy14 * vy14;
    vu_i64 E16 = (v2_28 / 2LL) - (ORB_MU_Q12 * 16LL) / r;

    /* Specific angular momentum h26 = x*vy14 - y*vx14 */
    vu_i64 h26 = xr * vy14 - yr * vx14;

    /* Eccentricity vector in Q14 (1.0 = 16384):
     * e = (v x h)/MU - r_hat
     * (vy14*h26) / (MU/1024) = 16384 * (vy*h/MU) */
    vu_i64 mu_div = ORB_MU_Q12 / 1024LL; /* 250,000,000 exact */
    vu_i64 ex14 = (vy14 * h26) / mu_div - (xr * 16384LL) / r;
    vu_i64 ey14 = (-vx14 * h26) / mu_div - (yr * 16384LL) / r;
    vu_u64 e2 = (vu_u64)(ex14 * ex14 + ey14 * ey14);
    vu_i64 e14 = (vu_i64)isqrt64(e2);

    /* Semi-latus rectum p = h^2 / MU in Q12 */
    vu_i64 hq = h26 >> 3;
    vu_i64 p_q12 = (hq * hq) / (ORB_MU_Q12 >> 2);

    vu_i64 r_peri = 0;
    vu_i64 r_apo = -1;
    int bound = (E16 < -8LL) ? 1 : 0;
    if (bound) {
        /* Exact semi-major axis from vis-viva energy: a = -MU / (2 * eps) */
        vu_i64 a_q12 = (ORB_MU_Q12 * 8LL) / (-E16);
        if (a_q12 > 2000LL * 4096LL) a_q12 = 2000LL * 4096LL;
        vu_i64 e_clamp = e14 > 16384LL ? 16384LL : e14;
        r_apo = (a_q12 * (16384LL + e_clamp)) / 16384LL;
        r_peri = (a_q12 * (16384LL - e_clamp)) / 16384LL;
    } else {
        r_peri = (p_q12 * 16384LL) / (16384LL + e14);
        r_apo = -1;
    }

    out->valid = 1;
    out->bound = bound;
    out->r_peri_q12 = r_peri;
    out->r_apo_q12 = r_apo;
    out->p_q12 = p_q12;
    out->ex14 = ex14;
    out->ey14 = ey14;
    out->e14 = e14;
    out->alt_peri_km = (int)(((r_peri - ORB_R_Q12) * ORB_KM_PER_PX) / 4096LL);
    out->alt_apo_km = bound ? (int)(((r_apo - ORB_R_Q12) * ORB_KM_PER_PX) / 4096LL) : 99999;
}

static void orb_world_to_screen(vu_i64 x_q12, vu_i64 y_q12, int *sx, int *sy) {
    *sx = ORB_CX + (int)((x_q12 * (vu_i64)orb_zoom_q8) / 1048576LL);
    *sy = ORB_CY + (int)((y_q12 * (vu_i64)orb_zoom_q8) / 1048576LL);
}

static void reset_orbit(void) {
    clear_particles();
    init_stars(0x73c918e5u);

    orb_state = ORB_PAD;
    ox = 0;
    oy = -((ORB_R_Q12 + 2 * 4096LL) * 256LL); /* Standing atop North Pole launchpad */
    ovx = 0;
    ovy = 0;
    oang_q4 = 0;
    oang_vel_q4 = 0;
    ostage = 1;
    ofuel1 = ORB_S1_FUEL_MAX;
    ofuel2 = ORB_S2_FUEL_MAX;
    orb_zoom_q8 = 256;
    orb_warp = 1;
    orb_stable_ticks = 0;
    orb_elapsed_ticks = 0;
    orb_score = 0u;
    orb_status_msg[0] = 0;

    vu_memset(&orb_elem, 0, sizeof(orb_elem));
    vu_memset(&spent_s1, 0, sizeof(spent_s1));
    trail_head = 0;
    trail_count = 0;
    trail_div = 0;

    main_burn_ticks = 0;
    rcs_left_ticks = 0;
    rcs_right_ticks = 0;
    shake_ticks = 0;
    paused = 0;
}

static void trigger_stage_sep(int interactive) {
    if (ostage != 1 || orb_state == ORB_PAD || orb_state == ORB_CRASHED) return;
    ostage = 2;

    int deg = oang_q4 >> 4;
    int s256 = ag_sin256(deg);
    int c256 = ag_cos256(deg);

    /* Spawn tumbling spent Stage 1 booster hull */
    spent_s1.active = 1;
    spent_s1.x = ox - ((vu_i64)s256 * 2048LL);
    spent_s1.y = oy + ((vu_i64)c256 * 2048LL);
    spent_s1.vx = ovx - ((vu_i64)s256 * 96LL);
    spent_s1.vy = ovy + ((vu_i64)c256 * 96LL);
    spent_s1.ang_q4 = oang_q4;
    spent_s1.spin_q4 = 24;
    spent_s1.life = 420;

    /* Separation pyrotechnic ring & puffs */
    int sx, sy;
    orb_world_to_screen(ox >> 8, oy >> 8, &sx, &sy);
    spawn_particle(sx, sy, 0, 0, 0, 0x38bdf8u, 18, 3, 2);
    for (int i = 0; i < 16; ++i) {
        unsigned r = next_rng();
        int pdeg = (int)(r % 360u);
        int spd = 8 + (int)((r >> 9) % 24u);
        spawn_particle(sx, sy, (ag_cos256(pdeg) * spd) >> 8, (ag_sin256(pdeg) * spd) >> 8,
                       0, (i & 1) ? 0xe0f2feu : 0xfde047u, 18 + (int)((r >> 16) % 14u), 2, 0);
    }

    if (interactive) {
        set_toast("STAGE 1 SEPARATION! STAGE 2 ACTIVE", AG_ACCENT, 100);
    }
}

static void orb_gravity_accel(vu_i64 x20, vu_i64 y20, vu_i64 *ax20, vu_i64 *ay20, vu_i64 *r_q12_out) {
    vu_i64 xr = x20 >> 8;
    vu_i64 yr = y20 >> 8;
    vu_u64 r2 = (vu_u64)(xr * xr + yr * yr);
    if (r2 < 10000ULL) {
        *ax20 = 0;
        *ay20 = 0;
        *r_q12_out = 100;
        return;
    }
    vu_i64 r = (vu_i64)isqrt64(r2);
    /* a_q24 = (MU_Q12 * 4096) / r^2 -> exact Q20 accel via >> 4 */
    vu_i64 a_q24 = (ORB_MU_Q12 * 4096LL) / (vu_i64)r2;
    *ax20 = -((a_q24 * xr) / r) >> 4;
    *ay20 = -((a_q24 * yr) / r) >> 4;
    *r_q12_out = r;
}

static void step_orbit_substep(int interactive, int burning, int rcs_l, int rcs_r) {
    if (orb_state == ORB_CRASHED) return;

    /* Liftoff from launchpad when main thruster engages */
    if (orb_state == ORB_PAD) {
        if (!burning) {
            oang_q4 = 0;
            oang_vel_q4 = 0;
            return;
        }
        orb_state = ORB_ASCENT;
        if (interactive) set_toast("LIFTOFF! PITCH RIGHT (D) FOR GRAVITY TURN", AG_WARN, 110);
    }

    orb_elapsed_ticks++;

    /* 1. Attitude Control (RCS) */
    if (rcs_l) oang_vel_q4 -= 6;
    else if (rcs_r) oang_vel_q4 += 6;
    else oang_vel_q4 = (oang_vel_q4 * 12) / 16;

    oang_vel_q4 = ag_clamp(oang_vel_q4, -40, 40);
    oang_q4 += oang_vel_q4;
    while (oang_q4 >= 360 * 16) oang_q4 -= 360 * 16;
    while (oang_q4 < 0) oang_q4 += 360 * 16;

    int deg = oang_q4 >> 4;
    int s256 = ag_sin256(deg);
    int c256 = ag_cos256(deg);

    /* 2. Compute Stage Thrust (Tsiolkovsky mass-depletion ramp!) */
    vu_i64 tx = 0, ty = 0;
    int active_burn = 0;
    if (burning) {
        if (ostage == 1 && ofuel1 > 0) {
            /* Stage 1 Booster: 2850 -> 3650 Q20/frame^2 (TWR 1.54 -> 1.98) */
            int used = ORB_S1_FUEL_MAX - ofuel1;
            vu_i64 thrust = 2850LL + ((vu_i64)used * 800LL) / ORB_S1_FUEL_MAX;
            tx = (thrust * s256) / 256LL;
            ty = -(thrust * c256) / 256LL;
            ofuel1 -= 3;
            if (ofuel1 <= 0) {
                ofuel1 = 0;
                trigger_stage_sep(interactive);
            }
            active_burn = 1;
        } else if (ostage == 2 && ofuel2 > 0) {
            /* Stage 2 Upper Stage: 1700 -> 2400 Q20/frame^2 vacuum engine */
            int used = ORB_S2_FUEL_MAX - ofuel2;
            vu_i64 thrust = 1700LL + ((vu_i64)used * 700LL) / ORB_S2_FUEL_MAX;
            tx = (thrust * s256) / 256LL;
            ty = -(thrust * c256) / 256LL;
            ofuel2 -= 2;
            if (ofuel2 < 0) ofuel2 = 0;
            active_burn = 2;
        }
    }

    /* 3. Velocity Verlet 2-Body Newtonian Gravity + Atmospheric Drag */
    vu_i64 gx0, gy0, r0;
    orb_gravity_accel(ox, oy, &gx0, &gy0, &r0);

    vu_i64 ax0 = gx0 + tx;
    vu_i64 ay0 = gy0 + ty;
    if (r0 < ORB_ATMO_Q12) {
        vu_i64 rho = (ORB_ATMO_Q12 - r0) / 4096LL; /* 0..16 */
        ax0 -= (ovx * rho) / 6000LL;
        ay0 -= (ovy * rho) / 6000LL;
    }

    /* Half-kick, drift, re-evaluate gravity, second half-kick */
    vu_i64 vx_half = ovx + (ax0 / 2LL);
    vu_i64 vy_half = ovy + (ay0 / 2LL);
    ox += vx_half;
    oy += vy_half;

    vu_i64 gx1, gy1, r1;
    orb_gravity_accel(ox, oy, &gx1, &gy1, &r1);
    vu_i64 ax1 = gx1 + tx;
    vu_i64 ay1 = gy1 + ty;
    if (r1 < ORB_ATMO_Q12) {
        vu_i64 rho = (ORB_ATMO_Q12 - r1) / 4096LL;
        ax1 -= (vx_half * rho) / 6000LL;
        ay1 -= (vy_half * rho) / 6000LL;
    }

    ovx = vx_half + (ax1 / 2LL);
    ovy = vy_half + (ay1 / 2LL);

    /* 4. Exhaust & RCS Particles */
    int sx, sy;
    orb_world_to_screen(ox >> 8, oy >> 8, &sx, &sy);
    if (active_burn > 0) {
        unsigned r = next_rng();
        int ex_x = sx - (s256 * 8) / 256;
        int ex_y = sy + (c256 * 8) / 256;
        int pvx = -(s256 * 26) / 256 + ((int)(r % 11u) - 5);
        int pvy = (c256 * 26) / 256 + ((int)((r >> 8) % 11u) - 5);
        unsigned pcol = (active_burn == 1)
            ? (((r >> 14) & 1u) ? 0xfef08au : 0xf97316u)
            : (((r >> 14) & 1u) ? 0x7dd3fcu : 0xc084fcu);
        spawn_particle(ex_x, ex_y, pvx, pvy, 0, pcol, 12 + (int)((r >> 18) % 8u), 2, 0);
    }
    if (rcs_l || rcs_r) {
        int side = rcs_r ? -5 : 5;
        int jx, jy;
        rot_pt(sx, sy, side, -3, s256, c256, &jx, &jy);
        spawn_particle(jx, jy, (side * c256) / 64, (side * s256) / 64, 0, 0xbae6fdu, 7, 1, 0);
    }

    /* 5. Spent Stage 1 Booster Ballistic Physics */
    if (spent_s1.active) {
        vu_i64 bgx, bgy, br;
        orb_gravity_accel(spent_s1.x, spent_s1.y, &bgx, &bgy, &br);
        spent_s1.vx += bgx;
        spent_s1.vy += bgy;
        spent_s1.x += spent_s1.vx;
        spent_s1.y += spent_s1.vy;
        spent_s1.ang_q4 = (spent_s1.ang_q4 + spent_s1.spin_q4) % (360 * 16);
        spent_s1.life--;
        if (br <= ORB_R_Q12 || spent_s1.life <= 0) spent_s1.active = 0;
    }

    /* 6. Record Flight Trail */
    if (++trail_div >= 4) {
        trail_div = 0;
        trail_x[trail_head] = ox >> 8;
        trail_y[trail_head] = oy >> 8;
        trail_head = (trail_head + 1) % MAX_TRAIL;
        if (trail_count < MAX_TRAIL) trail_count++;
    }

    /* 7. Update Live Keplerian Orbit Elements */
    compute_kepler_orbit(ox, oy, ovx, ovy, &orb_elem);

    /* 8. Planet Impact Check */
    if (r1 <= ORB_R_Q12 + 2048LL && orb_elapsed_ticks > 20) {
        orb_state = ORB_CRASHED;
        ag_scpy(orb_status_msg, "SUBORBITAL IMPACT WITH PLANET", (int)sizeof(orb_status_msg));
        spawn_explosion(sx, sy, 0);
        if (interactive) set_toast("VEHICLE IMPACTED SURFACE!", AG_DANGER, 150);
        return;
    }

    /* 9. Escape Trajectory Check (beyond 420 px radius) */
    if (r1 > 420LL * 4096LL && !orb_elem.bound) {
        orb_state = ORB_ESCAPED;
        ag_scpy(orb_status_msg, "ESCAPED PLANETARY GRAVITY WELL!", (int)sizeof(orb_status_msg));
        if (interactive) set_toast("SOLAR ESCAPE TRAJECTORY!", AG_WARN, 140);
        return;
    }

    /* 10. Stable Orbit Achievement Detection */
    if (orb_state == ORB_ASCENT && orb_elem.valid && orb_elem.bound &&
        orb_elem.alt_peri_km >= ORB_MIN_PERI_KM && orb_elem.alt_apo_km <= ORB_MAX_APO_KM) {
        orb_stable_ticks++;
        if (orb_stable_ticks >= 45 || (!active_burn && orb_stable_ticks >= 20)) {
            orb_state = ORB_ORBIT;
            /* Circularity bonus + remaining fuel + LEO sweet-spot bonus */
            int circ_b = ag_max(0, 1200 - (int)((orb_elem.e14 * 1200LL) / 4096LL));
            int fuel_b = ofuel1 + ofuel2;
            int leo_b = (orb_elem.alt_peri_km >= 120 && orb_elem.alt_apo_km <= 320) ? 500 : 200;
            orb_score = (unsigned)(1500 + circ_b + fuel_b + leo_b);
            ag_scpy(orb_status_msg, "STABLE KEPLERIAN ORBIT ACHIEVED!", (int)sizeof(orb_status_msg));

            if (orb_score > best_orbit_score) {
                best_orbit_score = orb_score;
                if (interactive) save_scores();
            }
            spawn_celebration(sx, sy, 0);
            if (interactive) set_toast("ORBIT ACHIEVED! PRESS T FOR TIME-WARP", AG_OK, 160);
        }
    } else if (orb_state == ORB_ASCENT) {
        if (orb_stable_ticks > 0) orb_stable_ticks--;
    }
}

static void step_orbit(int interactive) {
    if (shake_ticks > 0) shake_ticks--;
    if (toast_ticks > 0) toast_ticks--;
    update_particles(0);

    int burning = (main_burn_ticks > 0) ? 1 : 0;
    int rl = (rcs_left_ticks > 0) ? 1 : 0;
    int rr = (rcs_right_ticks > 0) ? 1 : 0;
    if (main_burn_ticks > 0) main_burn_ticks--;
    if (rcs_left_ticks > 0) rcs_left_ticks--;
    if (rcs_right_ticks > 0) rcs_right_ticks--;

    /* Auto-drop time warp to 1x whenever engine fires */
    int steps = (burning || rl || rr || orb_state == ORB_PAD) ? 1 : orb_warp;
    for (int s = 0; s < steps; ++s) {
        step_orbit_substep(interactive, burning, rl, rr);
    }

    /* Smooth camera auto-zoom so planet, rocket & full orbit ellipse fit nicely */
    vu_i64 xr = ox >> 8, yr = oy >> 8;
    vu_i64 r_px = (vu_i64)isqrt64((vu_u64)(xr * xr + yr * yr)) / 4096LL;
    vu_i64 span_px = r_px + 20LL;
    if (orb_elem.valid && orb_elem.bound) {
        vu_i64 apo_px = orb_elem.r_apo_q12 / 4096LL;
        if (apo_px > span_px && apo_px < 360LL) span_px = apo_px + 18LL;
    }
    int target_zoom = 256;
    if (span_px > 128LL) {
        target_zoom = (int)((128LL * 256LL) / span_px);
    }
    target_zoom = ag_clamp(target_zoom, 92, 256);
    if (orb_zoom_q8 < target_zoom) orb_zoom_q8 = ag_min(target_zoom, orb_zoom_q8 + 3);
    else if (orb_zoom_q8 > target_zoom) orb_zoom_q8 = ag_max(target_zoom, orb_zoom_q8 - 3);
}

static void draw_orbit_planet(int cx, int cy) {
    int pr = (ORB_R_PX * orb_zoom_q8) >> 8;
    int atmo_r = (ORB_ATMO_PX * orb_zoom_q8) >> 8;
    if (pr < 8) pr = 8;

    /* 1. Target LEO Optimal Zone Rings (120..280 km) & 100 km Karman Ring */
    int r_karman = ((ORB_R_PX + 20) * orb_zoom_q8) >> 8;
    int r_leo_lo = ((ORB_R_PX + 24) * orb_zoom_q8) >> 8;
    int r_leo_hi = ((ORB_R_PX + 56) * orb_zoom_q8) >> 8;
    circle_a_clip(cx, cy, r_karman, 0xef4444u, 75, 1);
    circle_a_clip(cx, cy, r_leo_lo, 0x22c55eu, 65, 1);
    circle_a_clip(cx, cy, r_leo_hi, 0x22c55eu, 50, 1);

    /* 2. Layered Atmospheric Scattering Halo */
    fill_circle_a_clip(cx, cy, atmo_r + 3, 0x1d4ed8u, 22);
    fill_circle_a_clip(cx, cy, atmo_r, 0x38bdf8u, 36);
    fill_circle_a_clip(cx, cy, pr + (atmo_r - pr) / 2, 0x60a5fau, 58);
    fill_circle_a_clip(cx, cy, pr + 2, 0x93c5fdu, 95);

    /* 3. Shaded Procedural Planet Sphere */
    int r2 = pr * pr;
    int inv_scale = (46 * 256) / pr; /* Keep continents scale-invariant under zoom! */
    for (int dy = -pr; dy <= pr; ++dy) {
        int y = cy + dy;
        if (y < VIEW_Y0 || y >= VIEW_Y1) continue;
        int dx_max = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int ny = (dy * inv_scale) >> 8;
        for (int dx = -dx_max; dx <= dx_max; ++dx) {
            int x = cx + dx;
            if (x < 0 || x >= AG_W) continue;
            int nx = (dx * inv_scale) >> 8;

            /* Continent noise + polar caps + moving cloud bands */
            int n1 = ag_sin256(nx * 6 + ny * 4 + 25) + ag_cos256(nx * 5 - ny * 7 + 80);
            int n2 = ag_sin256(nx * 12 - ny * 9 + 140) >> 1;
            int land = n1 + n2;
            unsigned col;
            if (ag_abs(ny) > 37) {
                col = 0xe2eef8u; /* Polar ice cap */
            } else if (land > 130) {
                col = (land > 240) ? 0x9c8b5au : 0x2e854eu; /* Highlands / Forest */
            } else {
                col = (land > 85) ? 0x1e6bb8u : 0x14498cu;  /* Shallow / Deep ocean */
            }

            /* Subtle drifting cloud wisps */
            int cl = ag_sin256(nx * 9 + (int)(frame_counter >> 3) + ny * 11);
            if (cl > 175 && ag_abs(ny) < 38) {
                col = ag_blend(col, 0xf8fafcu, 130);
            }

            /* Directional sunlight from top-left + smooth terminator */
            int lit = (-nx * 3 - ny * 2) + 86;
            int shade = ag_clamp(lit * 2, 34, 255);
            unsigned lit_col = ag_blend(0x070d1au, col, shade);

            /* Rim atmospheric scattering */
            int d2 = dx * dx + dy * dy;
            if (d2 > (r2 * 82) / 100 && shade > 70) {
                lit_col = ag_blend(lit_col, 0x7dd3fcu, 75);
            }
            ag_fb[y * AG_W + x] = lit_col;
        }
    }

    /* 4. North Pole Launchpad & Gantry Tower */
    int pad_top = cy - pr;
    ag_rect(cx - 6, pad_top - 1, 13, 3, 0x94a3b8u);
    line_clip(cx - 5, pad_top - 1, cx - 5, pad_top - 9, 0xef4444u);
    line_clip(cx - 4, pad_top - 1, cx - 4, pad_top - 9, 0xf8fafcu);
    line_clip(cx - 4, pad_top - 7, cx - 1, pad_top - 7, 0x94a3b8u);
}

static void draw_kepler_ellipse(int cx, int cy) {
    if (!orb_elem.valid) return;

    int safe_peri = (orb_elem.alt_peri_km >= ORB_MIN_PERI_KM);
    unsigned orbit_col = (orb_state == ORB_ORBIT) ? AG_OK :
                         (orb_elem.bound ? (safe_peri ? 0x38bdf8u : 0xf59e0bu) : 0xa855f7u);

    int prev_valid = 0;
    int prev_x = 0, prev_y = 0;
    int impact_x = 0, impact_y = 0, has_impact = 0;
    int prev_above = 0;

    if (orb_elem.p_q12 >= 1024LL) {
        /* Sweep 120 conic angles around planet using r(th) = p / (1 + e_vec . u_hat) */
        for (int i = 0; i <= 120; ++i) {
            int deg = (i * 3) % 360;
            int c256 = ag_cos256(deg);
            int s256 = ag_sin256(deg);
            vu_i64 denom = 16384LL + (orb_elem.ex14 * (vu_i64)c256 + orb_elem.ey14 * (vu_i64)s256) / 256LL;
            if (denom < 480LL) {
                prev_valid = 0;
                continue;
            }
            vu_i64 r_th = (orb_elem.p_q12 * 16384LL) / denom;
            if (r_th > 900LL * 4096LL) {
                prev_valid = 0;
                continue;
            }

            vu_i64 wx = (r_th * (vu_i64)c256) / 256LL;
            vu_i64 wy = (r_th * (vu_i64)s256) / 256LL;
            int sx, sy;
            orb_world_to_screen(wx, wy, &sx, &sy);
            int above = (r_th >= ORB_R_Q12);

            if (prev_valid) {
                if (above && prev_above) {
                    if ((i & 1) == 0 || orb_state == ORB_ORBIT) {
                        line_a_clip(prev_x, prev_y, sx, sy, orbit_col, 210);
                    } else {
                        line_a_clip(prev_x, prev_y, sx, sy, orbit_col, 110);
                    }
                } else if (above != prev_above && !has_impact) {
                    impact_x = (prev_x + sx) / 2;
                    impact_y = (prev_y + sy) / 2;
                    has_impact = 1;
                }
            }
            prev_x = sx;
            prev_y = sy;
            prev_above = above;
            prev_valid = 1;
        }
    } else if (orb_elem.bound && orb_elem.r_apo_q12 > ORB_R_Q12) {
        /* Pure vertical suborbital ascent line to Apoapsis */
        vu_i64 xr = ox >> 8, yr = oy >> 8;
        vu_i64 r = (vu_i64)isqrt64((vu_u64)(xr * xr + yr * yr));
        if (r > 64) {
            int rx0, ry0, rx1, ry1;
            orb_world_to_screen(xr, yr, &rx0, &ry0);
            orb_world_to_screen((orb_elem.r_apo_q12 * xr) / r, (orb_elem.r_apo_q12 * yr) / r, &rx1, &ry1);
            line_a_clip(rx0, ry0, rx1, ry1, orbit_col, 150);
        }
    }

    /* Draw Apoapsis (AP) & Periapsis (PE) Diamond Markers */
    vu_i64 dir_x14, dir_y14;
    if (orb_elem.e14 >= 24LL) {
        dir_x14 = (orb_elem.ex14 * 16384LL) / orb_elem.e14;
        dir_y14 = (orb_elem.ey14 * 16384LL) / orb_elem.e14;
    } else {
        /* Nearly circular: anchor PE along current radius vector */
        vu_i64 xr = ox >> 8, yr = oy >> 8;
        vu_i64 r = (vu_i64)isqrt64((vu_u64)(xr * xr + yr * yr));
        if (r < 64) r = 64;
        dir_x14 = (xr * 16384LL) / r;
        dir_y14 = (yr * 16384LL) / r;
    }

    /* Apoapsis (opposite eccentricity vector) */
    if (orb_elem.bound && orb_elem.r_apo_q12 > ORB_R_Q12 && orb_elem.r_apo_q12 < 850LL * 4096LL) {
        vu_i64 ap_wx = -(orb_elem.r_apo_q12 * dir_x14) / 16384LL;
        vu_i64 ap_wy = -(orb_elem.r_apo_q12 * dir_y14) / 16384LL;
        int apx, apy;
        orb_world_to_screen(ap_wx, ap_wy, &apx, &apy);
        if (apx >= 10 && apx < AG_W - 42 && apy >= VIEW_Y0 + 8 && apy < VIEW_Y1 - 12) {
            line_clip(apx, apy - 4, apx + 4, apy, 0x38bdf8u);
            line_clip(apx + 4, apy, apx, apy + 4, 0x38bdf8u);
            line_clip(apx, apy + 4, apx - 4, apy, 0x38bdf8u);
            line_clip(apx - 4, apy, apx, apy - 4, 0x38bdf8u);
            px_clip(apx, apy, 0xffffffu);
            char lbl[16];
            lbl[0] = 0;
            str_cat(lbl, (int)sizeof(lbl), "AP ");
            str_cat_int(lbl, (int)sizeof(lbl), orb_elem.alt_apo_km);
            ag_text(apx + 6, apy - 3, lbl, 0x7dd3fcu);
        }
    }

    /* Periapsis (along eccentricity vector) */
    if (orb_elem.r_peri_q12 > ORB_R_Q12) {
        vu_i64 pe_wx = (orb_elem.r_peri_q12 * dir_x14) / 16384LL;
        vu_i64 pe_wy = (orb_elem.r_peri_q12 * dir_y14) / 16384LL;
        int pex, pey;
        orb_world_to_screen(pe_wx, pe_wy, &pex, &pey);
        if (pex >= 10 && pex < AG_W - 42 && pey >= VIEW_Y0 + 8 && pey < VIEW_Y1 - 12) {
            unsigned pcol = safe_peri ? AG_OK : AG_WARN;
            line_clip(pex, pey - 4, pex + 4, pey, pcol);
            line_clip(pex + 4, pey, pex, pey + 4, pcol);
            line_clip(pex, pey + 4, pex - 4, pey, pcol);
            line_clip(pex - 4, pey, pex, pey - 4, pcol);
            px_clip(pex, pey, 0xffffffu);
            char lbl[16];
            lbl[0] = 0;
            str_cat(lbl, (int)sizeof(lbl), "PE ");
            str_cat_int(lbl, (int)sizeof(lbl), orb_elem.alt_peri_km);
            ag_text(pex + 6, pey - 3, lbl, pcol);
        }
    } else if (has_impact) {
        /* Mark ballistic surface impact X */
        line_clip(impact_x - 3, impact_y - 3, impact_x + 3, impact_y + 3, AG_DANGER);
        line_clip(impact_x - 3, impact_y + 3, impact_x + 3, impact_y - 3, AG_DANGER);
    }

    (void)cx;
    (void)cy;
}

static void draw_orbital_rocket(int sx, int sy, int deg, int stage, int burning, int rl, int rr) {
    int s256 = ag_sin256(deg);
    int c256 = ag_cos256(deg);

    /* 1. Thruster Plume */
    if (burning) {
        unsigned r = next_rng();
        int flen = (stage == 1) ? (14 + (int)(r % 9u)) : (10 + (int)(r % 6u));
        int base_y = (stage == 1) ? 9 : 6;
        int l0x, l0y, r0x, r0y, tx, ty;
        rot_pt(sx, sy, -3, base_y, s256, c256, &l0x, &l0y);
        rot_pt(sx, sy,  3, base_y, s256, c256, &r0x, &r0y);
        rot_pt(sx, sy, 0, base_y + flen, s256, c256, &tx, &ty);
        unsigned outer = (stage == 1) ? 0xf97316u : 0xa855f7u;
        unsigned inner = (stage == 1) ? 0xfef08au : 0x7dd3fcu;
        tri_clip(l0x, l0y, r0x, r0y, tx, ty, outer);
        rot_pt(sx, sy, 0, base_y + (flen * 2) / 3, s256, c256, &tx, &ty);
        line_clip(sx + (-s256 * base_y) / 256, sy + (c256 * base_y) / 256, tx, ty, inner);
    }

    /* 2. RCS Side Puffs */
    if (rr) {
        int a0, b0, a1, b1;
        rot_pt(sx, sy, -4, -3, s256, c256, &a0, &b0);
        rot_pt(sx, sy, -11, -3, s256, c256, &a1, &b1);
        line_clip(a0, b0, a1, b1, 0x7dd3fcu);
    }
    if (rl) {
        int a0, b0, a1, b1;
        rot_pt(sx, sy, 4, -3, s256, c256, &a0, &b0);
        rot_pt(sx, sy, 11, -3, s256, c256, &a1, &b1);
        line_clip(a0, b0, a1, b1, 0x7dd3fcu);
    }

    /* 3. Stage 1 Booster Lower Hull + Swept Fins */
    if (stage == 1) {
        int fx0, fy0, fx1, fy1, fx2, fy2;
        rot_pt(sx, sy, -3, 3, s256, c256, &fx0, &fy0);
        rot_pt(sx, sy, -7, 9, s256, c256, &fx1, &fy1);
        rot_pt(sx, sy, -3, 8, s256, c256, &fx2, &fy2);
        tri_clip(fx0, fy0, fx1, fy1, fx2, fy2, 0xef4444u);

        rot_pt(sx, sy, 3, 3, s256, c256, &fx0, &fy0);
        rot_pt(sx, sy, 7, 9, s256, c256, &fx1, &fy1);
        rot_pt(sx, sy, 3, 8, s256, c256, &fx2, &fy2);
        tri_clip(fx0, fy0, fx1, fy1, fx2, fy2, 0xef4444u);

        quad_rot(sx, sy, s256, c256, -3, 1, 3, 1, 3, 9, -3, 9, 0xe2e8f0u);
        quad_rot(sx, sy, s256, c256, -3, 4, 3, 4, 3, 6, -3, 6, 0x1e293bu);
    }

    /* 4. Stage 2 Upper Stage + Fairing / Capsule Nose */
    quad_rot(sx, sy, s256, c256, -3, -5, 3, -5, 3, (stage == 1 ? 1 : 6), -3, (stage == 1 ? 1 : 6), 0xf8fafcu);
    quad_rot(sx, sy, s256, c256, -3, -2, 3, -2, 3, 0, -3, 0, 0x38bdf8u);

    int nx0, ny0, nx1, ny1, nx2, ny2;
    rot_pt(sx, sy, 0, -11, s256, c256, &nx0, &ny0);
    rot_pt(sx, sy, -3, -5, s256, c256, &nx1, &ny1);
    rot_pt(sx, sy, 3, -5, s256, c256, &nx2, &ny2);
    tri_clip(nx0, ny0, nx1, ny1, nx2, ny2, 0xf97316u);
}

static void render_orbit(int shake_x, int shake_y) {
    /* 1. Deep Space Starfield */
    ag_grad_v(0, VIEW_Y0, AG_W, VIEW_H, 0x03060fu, 0x090f1eu);
    for (int i = 0; i < MAX_STARS; ++i) {
        int tw = ag_sin256((int)(frame_counter * 2u) + stars[i].phase);
        int a = stars[i].bright ? (190 + (tw >> 2)) : (115 + (tw >> 2));
        px_a_clip(stars[i].x, stars[i].y, stars[i].color, ag_clamp(a, 40, 255));
    }

    int cx = ORB_CX + shake_x;
    int cy = ORB_CY + shake_y;

    /* 2. Planet, Atmosphere & Target LEO Rings */
    draw_orbit_planet(cx, cy);

    /* 3. Live Predicted Keplerian Orbit Ellipse & AP/PE Markers */
    if (orb_state != ORB_PAD) {
        draw_kepler_ellipse(cx, cy);
    }

    /* 4. Historical Flight Breadcrumb Trail */
    if (trail_count > 1) {
        int start = (trail_head - trail_count + MAX_TRAIL) % MAX_TRAIL;
        int px = 0, py = 0;
        for (int i = 0; i < trail_count; ++i) {
            int idx = (start + i) % MAX_TRAIL;
            int sx, sy;
            orb_world_to_screen(trail_x[idx], trail_y[idx], &sx, &sy);
            sx += shake_x;
            sy += shake_y;
            if (i > 0) {
                int a = 45 + (i * 170) / trail_count;
                line_a_clip(px, py, sx, sy, 0xfef08au, a);
            }
            px = sx;
            py = sy;
        }
    }

    /* 5. Tumbling Spent Stage 1 Booster */
    if (spent_s1.active) {
        int bsx, bsy;
        orb_world_to_screen(spent_s1.x >> 8, spent_s1.y >> 8, &bsx, &bsy);
        int bs = ag_sin256(spent_s1.ang_q4 >> 4);
        int bc = ag_cos256(spent_s1.ang_q4 >> 4);
        quad_rot(bsx + shake_x, bsy + shake_y, bs, bc, -2, -4, 2, -4, 2, 4, -2, 4, 0x94a3b8u);
        quad_rot(bsx + shake_x, bsy + shake_y, bs, bc, -2, 0, 2, 0, 2, 2, -2, 2, 0xef4444u);
    }

    /* 6. Rocket + Prograde Velocity Vector Indicator */
    if (orb_state != ORB_CRASHED) {
        int rsx, rsy;
        orb_world_to_screen(ox >> 8, oy >> 8, &rsx, &rsy);
        rsx += shake_x;
        rsy += shake_y;

        /* Draw prograde direction pip for easy circularization aiming */
        vu_i64 vmag = (vu_i64)isqrt64((vu_u64)((ovx >> 6) * (ovx >> 6) + (ovy >> 6) * (ovy >> 6)));
        if (vmag > 180LL) {
            int pvx = rsx + (int)(((ovx >> 6) * 20LL) / vmag);
            int pvy = rsy + (int)(((ovy >> 6) * 20LL) / vmag);
            line_a_clip(rsx, rsy, pvx, pvy, AG_OK, 110);
            circle_a_clip(pvx, pvy, 3, AG_OK, 220, 0);
        }

        int has_fuel = (ostage == 1) ? (ofuel1 > 0) : (ofuel2 > 0);
        int burning = (main_burn_ticks > 0 && has_fuel);
        draw_orbital_rocket(rsx, rsy, oang_q4 >> 4, ostage, burning,
                            rcs_left_ticks > 0, rcs_right_ticks > 0);
    }

    /* 7. Particles */
    draw_particles();

    /* 8. Orbit Achievement / Crash / Escape Banner */
    if (orb_state == ORB_ORBIT) {
        ag_rect_a(168, 250, 304, 78, 0x09131fu, 210);
        ag_frame(168, 250, 304, 78, AG_OK);
        ag_rect(169, 251, 302, 2, AG_OK);
        ag_text_s(188, 258, "STABLE ORBIT LOCK!", AG_OK, 2);

        char line[64];
        line[0] = 0;
        str_cat(line, (int)sizeof(line), "APO: ");
        str_cat_int(line, (int)sizeof(line), orb_elem.alt_apo_km);
        str_cat(line, (int)sizeof(line), "km  PERI: ");
        str_cat_int(line, (int)sizeof(line), orb_elem.alt_peri_km);
        str_cat(line, (int)sizeof(line), "km  ECC: ");
        str_cat_fixed3(line, (int)sizeof(line), (int)((orb_elem.e14 * 1000LL) / 16384LL));
        ag_text(182, 282, line, AG_TEXT);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), "ORBIT SCORE: ");
        str_cat_uint(line, (int)sizeof(line), orb_score);
        str_cat(line, (int)sizeof(line), "   BEST: ");
        str_cat_uint(line, (int)sizeof(line), best_orbit_score);
        ag_text(182, 296, line, 0xfde047u);

        ag_text(182, 312, "[T] Time-Warp  [R] Relaunch  [E] BMP  [1] Lander", 0x38bdf8u);
    } else if (orb_state == ORB_CRASHED || orb_state == ORB_ESCAPED) {
        unsigned bd = (orb_state == ORB_CRASHED) ? AG_DANGER : AG_WARN;
        ag_rect_a(174, 114, 292, 74, 0x160b0fu, 215);
        ag_frame(174, 114, 292, 74, bd);
        ag_text_s(194, 124, orb_state == ORB_CRASHED ? "LAUNCH FAILED!" : "ESCAPE VELOCITY!", bd, 2);
        ag_text(188, 148, orb_status_msg, AG_TEXT);
        ag_text(188, 166, "[R] Relaunch   [1] Lunar Lander   [E] BMP", 0x38bdf8u);
    }
}

/* ============================================================================
 * COCKPIT TELEMETRY HUD & INTERACTIVE CONTROLS
 * ============================================================================ */

static void draw_fuel_bar(int x, int y, int w, int h, int val, int vmax) {
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    int pct = (vmax > 0) ? ag_clamp((val * (w - 2)) / vmax, 0, w - 2) : 0;
    unsigned col = AG_ACCENT;
    if (val * 4 < vmax) col = ((frame_counter / 8u) & 1u) ? AG_DANGER : AG_WARN;
    else if (val * 2 < vmax) col = AG_WARN;
    if (pct > 0) ag_rect(x + 1, y + 1, pct, h - 2, col);
}

static void draw_hud(void) {
    /* 1. Top Studio Toolbar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x111827u, 0x1b2438u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(5, 5, 4, 14, AG_ACCENT);
    ag_text(13, 8, "VIBELAUNCH", AG_TEXT);

    (void)ag_button(80, 3, 68, 18, "1:LANDER", game_mode == MODE_LANDER, AG_ACCENT, 0, -1, -1);
    (void)ag_button(152, 3, 62, 18, "2:ORBIT", game_mode == MODE_ORBIT, AG_ACCENT2, 0, -1, -1);

    if (game_mode == MODE_LANDER) {
        static const char *site_tags[NUM_SITES] = { "M1", "M2", "M3", "R1", "R2" };
        for (int i = 0; i < NUM_SITES; ++i) {
            unsigned acc = lander_sites[i].is_mars ? 0xf97316u : AG_ACCENT;
            (void)ag_button(222 + i * 26, 3, 24, 18, site_tags[i], cur_site == i, acc, 0, -1, -1);
        }
        ag_text_clip(356, 8, 172, lander_sites[cur_site].name,
                     lander_sites[cur_site].is_mars ? 0xfdba74u : 0xbae6fdu);
    } else {
        (void)ag_button(222, 3, 56, 18, ostage == 1 ? "S:STG1" : "STG 2",
                        ostage == 2, AG_WARN, 0, -1, -1);
        char wlbl[12];
        wlbl[0] = 0;
        str_cat(wlbl, (int)sizeof(wlbl), "T:");
        str_cat_int(wlbl, (int)sizeof(wlbl), orb_warp);
        str_cat(wlbl, (int)sizeof(wlbl), "X");
        (void)ag_button(282, 3, 44, 18, wlbl, orb_warp > 1, AG_OK, 0, -1, -1);
        ag_text_clip(334, 8, 194, "2-STAGE ORBITAL INSERTION", 0xc4b5fdu);
    }

    (void)ag_button(534, 3, 46, 18, "R:RST", 0, AG_WARN, 0, -1, -1);
    (void)ag_button(584, 3, 50, 18, "E:BMP", 0, AG_OK, 0, -1, -1);

    /* 2. Left Translucent Cockpit Telemetry Panel */
    int lh = (game_mode == MODE_LANDER) ? 104 : 116;
    ag_rect_a(6, 30, 144, lh, 0x0a101du, 188);
    ag_frame(6, 30, 144, lh, AG_BORDER2);
    ag_rect(7, 31, 142, 13, 0x162033u);
    ag_text(12, 34, "COCKPIT TELEMETRY", AG_ACCENT);

    char buf[40];
    if (game_mode == MODE_LANDER) {
        int alt = lander_ground_alt();
        int v_tenths = (lvy * 10) / L_MPS_UNIT;     /* Positive = descending (shown as -down or +desc) */
        int h_tenths = (lvx * 10) / L_MPS_UNIT;
        int tilt_deg = ltilt_q4 >> 4;
        int v_ok = (lvy <= L_SAFE_VSPD);
        int h_ok = (ag_abs(lvx) <= L_SAFE_HSPD);
        int t_ok = (ag_abs(tilt_deg) <= L_SAFE_TILT);

        unsigned v_col = v_ok ? AG_OK : ((lvy <= (L_SAFE_VSPD * 3) / 2) ? AG_WARN : AG_DANGER);
        unsigned h_col = h_ok ? AG_OK : ((ag_abs(lvx) <= (L_SAFE_HSPD * 5) / 3) ? AG_WARN : AG_DANGER);
        unsigned t_col = t_ok ? AG_OK : ((ag_abs(tilt_deg) <= 25) ? AG_WARN : AG_DANGER);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "ALT  : ");
        str_cat_int(buf, (int)sizeof(buf), alt);
        str_cat(buf, (int)sizeof(buf), " m");
        ag_text(12, 48, buf, AG_TEXT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "V-SPD: ");
        str_cat_fixed1(buf, (int)sizeof(buf), -v_tenths, 1); /* Negative = falling, intuitive! */
        str_cat(buf, (int)sizeof(buf), " m/s");
        ag_text(12, 60, buf, v_col);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "H-SPD: ");
        str_cat_fixed1(buf, (int)sizeof(buf), h_tenths, 1);
        str_cat(buf, (int)sizeof(buf), " m/s");
        ag_text(12, 72, buf, h_col);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "TILT : ");
        if (tilt_deg > 0) str_cat(buf, (int)sizeof(buf), "+");
        str_cat_int(buf, (int)sizeof(buf), tilt_deg);
        str_cat(buf, (int)sizeof(buf), " DEG");
        ag_text(12, 84, buf, t_col);

        ag_text(12, 97, "FUEL :", AG_MUTED);
        draw_fuel_bar(50, 96, 62, 9, lfuel, L_FUEL_MAX);
        buf[0] = 0;
        str_cat_int(buf, (int)sizeof(buf), lfuel / 10);
        str_cat(buf, (int)sizeof(buf), "%");
        ag_text(116, 97, buf, lfuel < 200 ? AG_DANGER : AG_TEXT);

        /* Safe Touchdown Indicator Lamps */
        int over_pad = (lander_over_pad_index() >= 0);
        ag_text(12, 112, "V", v_ok ? AG_OK : AG_DANGER);
        ag_rect(20, 113, 8, 5, v_ok ? AG_OK : AG_DANGER);
        ag_text(34, 112, "H", h_ok ? AG_OK : AG_DANGER);
        ag_rect(42, 113, 8, 5, h_ok ? AG_OK : AG_DANGER);
        ag_text(56, 112, "T", t_ok ? AG_OK : AG_DANGER);
        ag_rect(64, 113, 8, 5, t_ok ? AG_OK : AG_DANGER);
        ag_text(78, 112, over_pad ? "PAD:LOCK" : "PAD:SEEK", over_pad ? AG_OK : AG_MUTED);
    } else {
        /* Orbital Insertion Telemetry */
        vu_i64 xr = ox >> 8, yr = oy >> 8;
        vu_i64 r_q12 = (vu_i64)isqrt64((vu_u64)(xr * xr + yr * yr));
        int alt_km = (orb_state == ORB_PAD) ? 0
            : (int)(((r_q12 - ORB_R_Q12) * ORB_KM_PER_PX) / 4096LL);
        if (alt_km < 0) alt_km = 0;

        /* Radial (vertical) & Tangential (horizontal) speed relative to planet */
        vu_i64 r_safe = r_q12 > 64 ? r_q12 : 64;
        vu_i64 vx14 = ovx >> 6, vy14 = ovy >> 6;
        vu_i64 v_rad = (vx14 * xr + vy14 * yr) / r_safe;
        vu_i64 v_tan = (vx14 * (-yr) + vy14 * xr) / r_safe;
        /* Display scaled to realistic orbital m/s (v_circ ~ 7600 m/s at 3371 Q14) */
        int vspd_ms = (int)((v_rad * 225LL) / 100LL);
        int hspd_ms = (int)((v_tan * 225LL) / 100LL);

        int tilt_deg = oang_q4 >> 4;
        if (tilt_deg > 180) tilt_deg -= 360;

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "ALT  : ");
        str_cat_int(buf, (int)sizeof(buf), alt_km);
        str_cat(buf, (int)sizeof(buf), " km");
        ag_text(12, 48, buf, alt_km >= 80 ? AG_OK : AG_TEXT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "V-SPD: ");
        if (vspd_ms > 0) str_cat(buf, (int)sizeof(buf), "+");
        str_cat_int(buf, (int)sizeof(buf), vspd_ms);
        str_cat(buf, (int)sizeof(buf), " m/s");
        ag_text(12, 60, buf, AG_TEXT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "H-SPD: ");
        if (hspd_ms > 0) str_cat(buf, (int)sizeof(buf), "+");
        str_cat_int(buf, (int)sizeof(buf), hspd_ms);
        str_cat(buf, (int)sizeof(buf), " m/s");
        ag_text(12, 72, buf, AG_ACCENT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "TILT : ");
        if (tilt_deg > 0) str_cat(buf, (int)sizeof(buf), "+");
        str_cat_int(buf, (int)sizeof(buf), tilt_deg);
        str_cat(buf, (int)sizeof(buf), " DEG");
        ag_text(12, 84, buf, AG_TEXT);

        int cur_f = (ostage == 1) ? ofuel1 : ofuel2;
        int max_f = (ostage == 1) ? ORB_S1_FUEL_MAX : ORB_S2_FUEL_MAX;
        ag_text(12, 97, "FUEL :", AG_MUTED);
        draw_fuel_bar(50, 96, 62, 9, cur_f, max_f);
        buf[0] = 0;
        str_cat_int(buf, (int)sizeof(buf), (cur_f * 100) / max_f);
        str_cat(buf, (int)sizeof(buf), "%");
        ag_text(116, 97, buf, cur_f * 5 < max_f ? AG_DANGER : AG_TEXT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "STAGE: ");
        str_cat(buf, (int)sizeof(buf), ostage == 1 ? "1 BOOSTER" : "2 ORBITER");
        ag_text(12, 112, buf, ostage == 1 ? AG_WARN : AG_ACCENT2);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "S1:");
        str_cat_int(buf, (int)sizeof(buf), (ofuel1 * 100) / ORB_S1_FUEL_MAX);
        str_cat(buf, (int)sizeof(buf), "%  S2:");
        str_cat_int(buf, (int)sizeof(buf), (ofuel2 * 100) / ORB_S2_FUEL_MAX);
        str_cat(buf, (int)sizeof(buf), "%");
        ag_text(12, 126, buf, AG_MUTED);
    }

    /* 3. Right Translucent Score / Keplerian Orbit Readout Panel */
    int rh = (game_mode == MODE_LANDER) ? 88 : 112;
    ag_rect_a(490, 30, 144, rh, 0x0a101du, 188);
    ag_frame(490, 30, 144, rh, AG_BORDER2);
    ag_rect(491, 31, 142, 13, 0x162033u);

    if (game_mode == MODE_LANDER) {
        const LanderSite *st = &lander_sites[cur_site];
        ag_text(496, 34, st->is_mars ? "MARS DESCENT" : "LUNAR DESCENT",
                st->is_mars ? 0xfdba74u : 0x7dd3fcu);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "SCORE: ");
        str_cat_uint(buf, (int)sizeof(buf), mission_score);
        ag_text(496, 48, buf, 0xfde047u);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "BEST : ");
        str_cat_uint(buf, (int)sizeof(buf), best_lander_score);
        ag_text(496, 60, buf, AG_OK);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "GRAV : ");
        str_cat_int(buf, (int)sizeof(buf), st->gravity_x100 / 100);
        str_cat(buf, (int)sizeof(buf), ".");
        if ((st->gravity_x100 % 100) < 10) str_cat(buf, (int)sizeof(buf), "0");
        str_cat_int(buf, (int)sizeof(buf), st->gravity_x100 % 100);
        str_cat(buf, (int)sizeof(buf), " m/s2");
        ag_text(496, 72, buf, AG_TEXT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "SITE : ");
        str_cat_int(buf, (int)sizeof(buf), cur_site + 1);
        str_cat(buf, (int)sizeof(buf), "/5  ");
        str_cat(buf, (int)sizeof(buf), sas_auto_level ? "SAS:ON" : "SAS:OF");
        ag_text(496, 84, buf, sas_auto_level ? AG_OK : AG_MUTED);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "ZONE BEST: ");
        str_cat_uint(buf, (int)sizeof(buf), best_site_score[cur_site]);
        ag_text(496, 98, buf, AG_MUTED);
    } else {
        ag_text(496, 34, "KEPLERIAN ORBIT", AG_ACCENT2);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "APO  : ");
        if (!orb_elem.valid) str_cat(buf, (int)sizeof(buf), "---");
        else if (!orb_elem.bound) str_cat(buf, (int)sizeof(buf), "ESCAPE");
        else { str_cat_int(buf, (int)sizeof(buf), orb_elem.alt_apo_km); str_cat(buf, (int)sizeof(buf), " km"); }
        ag_text(496, 48, buf, orb_elem.bound ? 0x7dd3fcu : AG_WARN);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "PERI : ");
        if (!orb_elem.valid) str_cat(buf, (int)sizeof(buf), "---");
        else if (orb_elem.alt_peri_km < 0) str_cat(buf, (int)sizeof(buf), "IMPACT");
        else { str_cat_int(buf, (int)sizeof(buf), orb_elem.alt_peri_km); str_cat(buf, (int)sizeof(buf), " km"); }
        unsigned pcol = (orb_elem.valid && orb_elem.alt_peri_km >= ORB_MIN_PERI_KM) ? AG_OK :
                        ((orb_elem.valid && orb_elem.alt_peri_km > 0) ? AG_WARN : AG_DANGER);
        ag_text(496, 60, buf, pcol);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "ECC  : ");
        if (!orb_elem.valid) str_cat(buf, (int)sizeof(buf), "---");
        else str_cat_fixed3(buf, (int)sizeof(buf), (int)((orb_elem.e14 * 1000LL) / 16384LL));
        ag_text(496, 72, buf, AG_TEXT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "SCORE: ");
        str_cat_uint(buf, (int)sizeof(buf), orb_score);
        ag_text(496, 86, buf, 0xfde047u);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "BEST : ");
        str_cat_uint(buf, (int)sizeof(buf), best_orbit_score);
        ag_text(496, 98, buf, AG_OK);

        ag_text(496, 114, "GOAL: PE>=100km", (orb_state == ORB_ORBIT) ? AG_OK : AG_MUTED);
        ag_text(496, 126, orb_state == ORB_ORBIT ? "ORBIT STABLE!" : "X:CUTOFF S:STAGE",
                (orb_state == ORB_ORBIT) ? AG_OK : 0x94a3b8u);
    }

    /* 4. Center Flight Director / Toast Pill */
    const char *banner = (const char *)0;
    unsigned bcol = AG_ACCENT;
    if (toast_ticks > 0) {
        banner = toast_text;
        bcol = toast_col;
    } else if (paused) {
        banner = "SIMULATION PAUSED - PRESS P TO RESUME";
        bcol = AG_WARN;
    } else if (game_mode == MODE_ORBIT && orb_state == ORB_PAD) {
        banner = "HOLD W/SPACE TO LAUNCH  |  D TO GRAVITY TURN";
        bcol = 0x7dd3fcu;
    } else if (game_mode == MODE_ORBIT && orb_state == ORB_ASCENT) {
        if (orb_elem.valid && orb_elem.bound && orb_elem.alt_apo_km >= 130 && orb_elem.alt_peri_km < 100) {
            banner = "COAST TO AP, AIM PROGRADE & BURN TO CIRCULARIZE";
            bcol = AG_OK;
        } else {
            banner = "PITCH RIGHT (D) TO BUILD ORBITAL VELOCITY";
            bcol = AG_WARN;
        }
    }
    if (banner) {
        int bw = ag_slen(banner) * 6 + 14;
        int bx = (AG_W - bw) / 2;
        if (bx < 154) { bx = 154; bw = 332; }
        ag_rect_a(bx, 30, bw, 16, 0x0a101du, 210);
        ag_frame(bx, 30, bw, 16, bcol);
        ag_text_clip(bx + 7, 35, bw - 12, banner, bcol);
    }

    /* 5. Bottom Interactive Cockpit Thruster Controls (y = 338..359) */
    ag_rect(0, VIEW_Y1, AG_W, AG_H - VIEW_Y1, 0x0c111bu);
    ag_rect(0, VIEW_Y1, AG_W, 1, AG_BORDER);

    int burn_active = (main_burn_ticks > 0);
    (void)ag_button(6,   340, 68,  18, "A:RCS <",    rcs_left_ticks > 0,  AG_ACCENT, 0, -1, -1);
    (void)ag_button(78,  340, 104, 18, "W/SPC:BURN", burn_active,         0xf97316u, 0, -1, -1);
    (void)ag_button(186, 340, 68,  18, "D:RCS >",    rcs_right_ticks > 0, AG_ACCENT, 0, -1, -1);

    if (game_mode == MODE_LANDER) {
        (void)ag_button(258, 340, 66, 18, sas_auto_level ? "S:SAS*" : "S:SAS",
                        sas_auto_level, AG_OK, 0, -1, -1);
        (void)ag_button(328, 340, 66, 18, "N:SITE", 0, AG_ACCENT, 0, -1, -1);
        ag_text(404, 346, "Click Sky=Thrusters  P:Pause  Q:Quit", AG_MUTED);
    } else {
        (void)ag_button(258, 340, 70, 18, "S:STAGE", ostage == 2, AG_WARN, 0, -1, -1);
        (void)ag_button(332, 340, 64, 18, "X:MECO", 0, AG_DANGER, 0, -1, -1);
        ag_text(404, 346, "Click Sky=Thrusters  T:Warp   Q:Quit", AG_MUTED);
    }
}

/* --- Master Frame Renderer --- */
static void render_frame(void) {
    int sx = 0, sy = 0;
    if (shake_ticks > 0) {
        unsigned r = next_rng();
        int amp = ag_min(5, (shake_ticks + 2) / 3);
        sx = (int)(r % (unsigned)(amp * 2 + 1)) - amp;
        sy = (int)((r >> 8) % (unsigned)(amp * 2 + 1)) - amp;
    }

    if (game_mode == MODE_LANDER) render_lander(sx, sy);
    else render_orbit(sx, sy);

    draw_hud();
}

/* --- Input Handlers --- */
static void handle_screenshot_action(void) {
    char spath[64];
    long rc = save_screenshot_interactive(spath, (int)sizeof(spath));
    if (rc >= 0) {
        char msg[72];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "SAVED ");
        str_cat(msg, (int)sizeof(msg), spath);
        set_toast(msg, AG_OK, 110);
    } else {
        set_toast("BMP SAVE FAILED", AG_DANGER, 90);
    }
}

static void handle_key(int k) {
    switch (k) {
    case 'q': case 'Q': case 27:
        want_quit = 1;
        break;
    case '1':
        game_mode = MODE_LANDER;
        reset_lander(cur_site);
        set_toast("MODE 1: LUNAR & MARS LANDER", AG_ACCENT, 80);
        break;
    case '2':
        game_mode = MODE_ORBIT;
        reset_orbit();
        set_toast("MODE 2: 2-STAGE ORBITAL INSERTION", AG_ACCENT2, 80);
        break;
    case 'w': case 'W': case ' ':
        if (!paused) {
            if (game_mode == MODE_LANDER && lander_state == LANDER_LANDED && k == ' ') {
                reset_lander((cur_site + 1) % NUM_SITES);
            } else {
                main_burn_ticks = 14;
            }
        }
        break;
    case 'a': case 'A':
        if (!paused) {
            rcs_left_ticks = 10;
            rcs_right_ticks = 0;
        }
        break;
    case 'd': case 'D':
        if (!paused) {
            rcs_right_ticks = 10;
            rcs_left_ticks = 0;
        }
        break;
    case 's': case 'S':
        if (game_mode == MODE_LANDER) {
            sas_auto_level = !sas_auto_level;
            set_toast(sas_auto_level ? "SAS AUTO-LEVEL: ON" : "SAS AUTO-LEVEL: OFF", AG_OK, 65);
        } else {
            trigger_stage_sep(1);
        }
        break;
    case 'x': case 'X':
        main_burn_ticks = 0;
        rcs_left_ticks = 0;
        rcs_right_ticks = 0;
        set_toast("ENGINE CUTOFF (MECO)", AG_WARN, 50);
        break;
    case 'r': case 'R':
        if (game_mode == MODE_LANDER) {
            if (lander_state == LANDER_CRASHED) mission_score = 0u;
            reset_lander(cur_site);
        } else {
            reset_orbit();
        }
        break;
    case 'n': case 'N': case '\n':
        if (game_mode == MODE_LANDER) {
            reset_lander((cur_site + 1) % NUM_SITES);
            set_toast(lander_sites[cur_site].name,
                      lander_sites[cur_site].is_mars ? 0xf97316u : AG_ACCENT, 70);
        }
        break;
    case '[':
        if (game_mode == MODE_LANDER) {
            reset_lander((cur_site + NUM_SITES - 1) % NUM_SITES);
        }
        break;
    case ']':
        if (game_mode == MODE_LANDER) {
            reset_lander((cur_site + 1) % NUM_SITES);
        }
        break;
    case 't': case 'T':
        if (game_mode == MODE_ORBIT) {
            orb_warp = (orb_warp == 1) ? 2 : ((orb_warp == 2) ? 4 : 1);
            char msg[32];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "TIME WARP: ");
            str_cat_int(msg, (int)sizeof(msg), orb_warp);
            str_cat(msg, (int)sizeof(msg), "X");
            set_toast(msg, AG_OK, 60);
        }
        break;
    case 'p': case 'P':
        paused = !paused;
        break;
    case 'e': case 'E':
        handle_screenshot_action();
        break;
    default:
        break;
    }
}

static void handle_click(int mx, int my) {
    /* 1. Top Toolbar Buttons */
    if (my < VIEW_Y0) {
        if (ag_hit(mx, my, 80, 3, 68, 18))  { handle_key('1'); return; }
        if (ag_hit(mx, my, 152, 3, 62, 18)) { handle_key('2'); return; }
        if (ag_hit(mx, my, 534, 3, 46, 18)) { handle_key('r'); return; }
        if (ag_hit(mx, my, 584, 3, 50, 18)) { handle_screenshot_action(); return; }
        if (game_mode == MODE_LANDER) {
            for (int i = 0; i < NUM_SITES; ++i) {
                if (ag_hit(mx, my, 222 + i * 26, 3, 24, 18)) {
                    reset_lander(i);
                    set_toast(lander_sites[i].name,
                              lander_sites[i].is_mars ? 0xf97316u : AG_ACCENT, 70);
                    return;
                }
            }
        } else {
            if (ag_hit(mx, my, 222, 3, 56, 18)) { trigger_stage_sep(1); return; }
            if (ag_hit(mx, my, 282, 3, 44, 18)) { handle_key('t'); return; }
        }
        return;
    }

    /* 2. Bottom Cockpit Control Buttons */
    if (my >= VIEW_Y1) {
        if (ag_hit(mx, my, 6, 340, 68, 18))   { rcs_left_ticks = 14; rcs_right_ticks = 0; return; }
        if (ag_hit(mx, my, 78, 340, 104, 18)) { main_burn_ticks = 20; return; }
        if (ag_hit(mx, my, 186, 340, 68, 18)) { rcs_right_ticks = 14; rcs_left_ticks = 0; return; }
        if (game_mode == MODE_LANDER) {
            if (ag_hit(mx, my, 258, 340, 66, 18)) { handle_key('s'); return; }
            if (ag_hit(mx, my, 328, 340, 66, 18)) { handle_key('n'); return; }
        } else {
            if (ag_hit(mx, my, 258, 340, 70, 18)) { trigger_stage_sep(1); return; }
            if (ag_hit(mx, my, 332, 340, 64, 18)) { handle_key('x'); return; }
        }
        return;
    }

    /* 3. Direct Sky Click Thrusters (Left=RCS L, Center=Main Burn, Right=RCS R) */
    if (!paused) {
        if (mx < AG_W / 3) {
            rcs_left_ticks = 14;
            rcs_right_ticks = 0;
        } else if (mx > (AG_W * 2) / 3) {
            rcs_right_ticks = 14;
            rcs_left_ticks = 0;
        } else {
            main_burn_ticks = 20;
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
    vibe_print("VibeLaunch - Rocket Launch, Lunar Lander & Orbital Simulator (VibeOS)\n");
    vibe_print("Usage: vibelaunch [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 rocket & lander simulator\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Verify descent/thruster/landing & orbital physics, export test BMP\n\n");
    vibe_print("Modes:\n");
    vibe_print("  1            Lunar & Mars Lander (5 procedural cratered terrains & landing pads)\n");
    vibe_print("  2            Orbital Insertion (2-stage rocket + live Keplerian orbit ellipse)\n\n");
    vibe_print("Controls:\n");
    vibe_print("  W / Space    Fire main thruster (or click center sky / BURN button)\n");
    vibe_print("  A / D        Rotate left / right with RCS jets (or click left/right sky)\n");
    vibe_print("  S            Lander: toggle SAS auto-level | Orbit: manual stage separation\n");
    vibe_print("  X            Engine cutoff (MECO)\n");
    vibe_print("  N / [ / ]    Cycle 5 Moon/Mars landing sites\n");
    vibe_print("  T            Orbit time-warp (1X / 2X / 4X)\n");
    vibe_print("  R / P        Restart mission / Pause\n");
    vibe_print("  E            Export BMP screenshot to /home/user/vibelaunch.bmp\n");
    vibe_print("  Q / Esc      Quit\n");
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("vibelaunch: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify all 5 procedural cratered Moon/Mars terrains generate cleanly */
    for (int s = 0; s < NUM_SITES; ++s) {
        reset_lander(s);
        int min_y = 999, max_y = 0;
        for (int x = 0; x < AG_W; ++x) {
            if (terrain_y[x] < min_y) min_y = terrain_y[x];
            if (terrain_y[x] > max_y) max_y = terrain_y[x];
        }
        if (max_y - min_y < 14) {
            vibe_print("vibelaunch: FAIL (terrain relief)\n");
            return 1;
        }
    }

    /* 2. Test Lunar gravity descent & thruster braking onto Tranquility Pad 0 */
    game_mode = MODE_LANDER;
    mission_score = 0u;
    reset_lander(0);
    /* Align over Pad 0 with gentle lateral speed to test full flight envelope */
    lx = (lander_sites[0].pad_x[0] - 12) * L_FP;
    ly = 68 * L_FP;
    lvx = 240;
    lvy = 100;

    int y_before_fall = ly;
    int vy_before_fall = lvy;
    for (int f = 0; f < 40; ++f) {
        frame_counter++;
        step_lander(0);
    }
    if (ly <= y_before_fall || lvy <= vy_before_fall + 250) {
        vibe_print("vibelaunch: FAIL (gravity descent)\n");
        return 1;
    }

    /* Verify main thruster decelerates downward velocity and consumes fuel */
    int vy_pre_burn = lvy;
    int fuel_pre_burn = lfuel;
    for (int f = 0; f < 16; ++f) {
        main_burn_ticks = 4;
        frame_counter++;
        step_lander(0);
    }
    if (lvy >= vy_pre_burn || lfuel >= fuel_pre_burn) {
        vibe_print("vibelaunch: FAIL (thruster physics)\n");
        return 1;
    }

    /* Guided precision descent onto Pad 0; capture rich action frame for BMP */
    int captured_bmp = 0;
    const char *test_bmp = "/home/user/vibelaunch-test.bmp";
    for (int f = 0; f < 1200 && lander_state == LANDER_FLYING; ++f) {
        int alt = lander_ground_alt();
        int target_x = lander_sites[0].pad_x[0] * L_FP;
        int dx = target_x - lx;

        /* Horizontal guidance via gentle tilt when high, upright when close */
        int want_deg = 0;
        if (alt > 32) {
            int want_vx = ag_clamp(dx / 80, -320, 320);
            want_deg = ag_clamp((want_vx - lvx) / 36, -14, 14);
        }
        int cur_deg = ltilt_q4 >> 4;
        if (cur_deg < want_deg - 1) { rcs_right_ticks = 2; rcs_left_ticks = 0; sas_auto_level = 0; }
        else if (cur_deg > want_deg + 1) { rcs_left_ticks = 2; rcs_right_ticks = 0; sas_auto_level = 0; }
        else { sas_auto_level = (want_deg == 0); }

        /* Target safe vertical velocity profile (well under 5.0 m/s = 1920 limit) */
        int target_vy = (alt > 80) ? 1650 : ((alt > 30) ? 1200 : 860);
        if (lvy > target_vy) main_burn_ticks = 3;

        frame_counter++;
        step_lander(0);

        /* Snapshot an exciting powered-descent frame with glowing plume & dust */
        if (!captured_bmp && alt < 64 && main_burn_ticks > 0) {
            render_frame();
            long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
            if (rc < 0 && rc != -VIBE_EEXIST) {
                vibe_print("vibelaunch: FAIL (bmp save)\n");
                return 1;
            }
            captured_bmp = 1;
        }
    }

    if (lander_state != LANDER_LANDED || last_landing_score < 1000u || mission_score == 0u) {
        vibe_print("vibelaunch: FAIL (safe landing)\n");
        return 1;
    }

    if (!captured_bmp) {
        render_frame();
        long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
        if (rc < 0 && rc != -VIBE_EEXIST) {
            vibe_print("vibelaunch: FAIL (bmp fallback save)\n");
            return 1;
        }
    }

    /* Verify non-blank framebuffer & saved BMP file header integrity */
    int distinct = 0;
    unsigned prev_px = ag_fb[0];
    for (int i = 1; i < AG_W * AG_H; i += 41) {
        if (ag_fb[i] != prev_px) { ++distinct; prev_px = ag_fb[i]; }
    }
    if (distinct < 160) {
        vibe_print("vibelaunch: FAIL (render content)\n");
        return 1;
    }

    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibelaunch: FAIL (bmp verify)\n");
        return 1;
    }

    /* 3. Verify Mars crash physics & explosion particle spawn */
    reset_lander(3);
    ly = (terrain_y[lx >> L_SHIFT] - 32) * L_FP;
    lvy = 3200; /* Excess vertical velocity -> crash */
    for (int f = 0; f < 60 && lander_state == LANDER_FLYING; ++f) {
        frame_counter++;
        step_lander(0);
    }
    if (lander_state != LANDER_CRASHED) {
        vibe_print("vibelaunch: FAIL (crash detect)\n");
        return 1;
    }

    /* 4. Verify Orbital Insertion 2-stage launch, staging & Keplerian ellipse */
    game_mode = MODE_ORBIT;
    reset_orbit();
    for (int f = 0; f < 50; ++f) {
        main_burn_ticks = 4;
        if (f >= 15 && f < 30) rcs_right_ticks = 2;
        frame_counter++;
        step_orbit(0);
    }
    if (orb_state != ORB_ASCENT || ofuel1 >= ORB_S1_FUEL_MAX) {
        vibe_print("vibelaunch: FAIL (orbit liftoff)\n");
        return 1;
    }
    trigger_stage_sep(0);
    if (ostage != 2 || !spent_s1.active) {
        vibe_print("vibelaunch: FAIL (stage sep)\n");
        return 1;
    }

    /* Place Stage 2 into a real 210 km circular orbit (r = 88 px) & verify 120 frames */
    ox = 0;
    oy = -(88LL * 4096LL * 256LL);
    ovx = 215742LL; /* Exact v_circ for r = 88 px, MU = 2.56e11 */
    ovy = 0;
    main_burn_ticks = 0;
    rcs_left_ticks = 0;
    rcs_right_ticks = 0;
    orb_stable_ticks = 0;
    for (int f = 0; f < 120; ++f) {
        frame_counter++;
        step_orbit(0);
    }
    if (!orb_elem.valid || !orb_elem.bound ||
        orb_elem.alt_peri_km < 180 || orb_elem.alt_apo_km > 240 ||
        orb_elem.e14 > 1200LL || orb_state != ORB_ORBIT || orb_score == 0u) {
        vibe_print("vibelaunch: FAIL (kepler orbit)\n");
        return 1;
    }
    render_frame();

    /* 5. Verify persistent score serialization & parsing round-trip */
    best_lander_score = 4321u;
    best_orbit_score = 3210u;
    best_site_score[0] = 1980u;
    char sbuf[256];
    int slen = serialize_scores(sbuf, (int)sizeof(sbuf));
    unsigned pl = 0u, po = 0u;
    unsigned ps[NUM_SITES];
    vu_memset(ps, 0, sizeof(ps));
    parse_scores_buf(sbuf, slen, &pl, &po, ps);
    if (pl != 4321u || po != 3210u || ps[0] != 1980u) {
        vibe_print("vibelaunch: FAIL (score roundtrip)\n");
        return 1;
    }

    vibe_print("vibelaunch: OK\n");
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
        vibe_print("vibelaunch: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibelaunch: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibelaunch: failed to open 640x360 canvas\n");
        return 1;
    }

    load_scores();
    game_mode = MODE_LANDER;
    reset_lander(0);
    set_toast("W/SPC:THRUST  A/D:TILT  LAND SOFT ON PAD!", AG_ACCENT, 130);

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

        /* 2. Drain mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) return 0;
            if (clk == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            handle_click(mx, my);
        }

        /* 3. Advance simulation & render 640x360 frame */
        if (!paused) {
            frame_counter++;
            if (game_mode == MODE_LANDER) step_lander(1);
            else step_orbit(1);
        }
        render_frame();

        /* 4. Present framebuffer (exit cleanly on window close / Esc) */
        if (ag_present() < 0) return 0;

        /* 5. Pace to ~60 FPS */
        unsigned long dt = (unsigned long)vibe_clock_ms() - t0;
        if (dt < 16ul) vibe_sleep((unsigned)(16ul - dt));
        else vibe_sleep(1u);
    }

    return 0;
}
