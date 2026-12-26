/* Planetarium: Interactive Real-Time 3D Solar System & Star Atlas Explorer
 * for VibeOS (640x360, pure freestanding x86-64 C99, integer math only). */

#include "art_gfx.h"
#include "vibe_util.h"

/* ---- Layout Geometry (640 x 360) ---- */
#define VP_BOX_X  4
#define VP_BOX_Y  28
#define VP_BOX_W  424
#define VP_BOX_H  284

#define VP_X      (VP_BOX_X + 1)
#define VP_Y      (VP_BOX_Y + 1)
#define VP_W      (VP_BOX_W - 2)   /* 422 */
#define VP_H      (VP_BOX_H - 2)   /* 282 */
#define VP_CX     (VP_X + VP_W / 2)
#define VP_CY     (VP_Y + VP_H / 2)

#define PBAR_X    5
#define PBAR_Y    316
#define PBAR_BTN_W 46
#define PBAR_BTN_H 22
#define PBAR_STEP  47

#define RP_X      436
#define RP_Y      28
#define RP_W      200
#define RP_H      310
#define RP_IX     (RP_X + 6)
#define RP_IW     (RP_W - 12)      /* 188 */

/* ---- 3D Math & Simulation Constants ---- */
#define ANG_UNIT     256
#define ANG_FULL     (360 * ANG_UNIT)
#define CAM_DIST     720

#define NUM_BODIES    9   /* 0=Sun, 1..8=Mercury..Neptune */
#define NUM_ASTEROIDS 120
#define NUM_STARS     160
#define MAX_RENDER    (NUM_BODIES + 1 + NUM_ASTEROIDS) /* +1 for Earth's Moon */

enum {
    OBJ_SUN = 0,
    OBJ_PLANET = 1,
    OBJ_MOON = 2,
    OBJ_ASTEROID = 3
};

/* ---- High-Precision Pure Integer Trigonometry ----
 * Linearly interpolates ag_sin256() to 1/256 deg precision, output [-1024, 1024]. */
static int isin1024(int ang_fp) {
    ang_fp %= ANG_FULL;
    if (ang_fp < 0) ang_fp += ANG_FULL;
    int deg = ang_fp >> 8;
    int frac = ang_fp & 255;
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return (s0 * (256 - frac) + s1 * frac) >> 6;
}

static int icos1024(int ang_fp) {
    return isin1024(ang_fp + 90 * ANG_UNIT);
}

static unsigned lcg_next(unsigned *seed) {
    *seed = (*seed) * 1664525u + 1013904223u;
    return *seed;
}

/* ---- Bounded String Formatting Helpers (Zero Libc) ---- */
static void sbuf_clear(char *dst) {
    dst[0] = 0;
}

static void sbuf_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void sbuf_cat_int(char *dst, int cap, long val) {
    char num[24];
    ag_int_str(num, val);
    sbuf_cat(dst, cap, num);
}

static void sbuf_cat_angle(char *dst, int cap, int ang_fp) {
    ang_fp %= ANG_FULL;
    if (ang_fp < 0) ang_fp += ANG_FULL;
    int deg = ang_fp >> 8;
    int tenth = ((ang_fp & 255) * 10) >> 8;
    sbuf_cat_int(dst, cap, deg);
    sbuf_cat(dst, cap, ".");
    sbuf_cat_int(dst, cap, tenth);
    sbuf_cat(dst, cap, " deg");
}

/* ---- Real Astronomical Body Catalog ---- */
typedef struct {
    const char *name;
    const char *short_btn;
    const char *type_str;
    const char *diameter_str;
    const char *period_str;
    const char *dist_str;
    const char *moons_str;
    const char *temp_str;
    const char *speed_str;
    const char *fact_str;
    int orbit_r;          /* Visual ecliptic radius in world units */
    int base_r;           /* Visual sphere radius in world units */
    int period_days;      /* Real orbital period in Earth days (Sun: rot=25) */
    int init_deg;         /* Starting ecliptic longitude (deg) */
    int incl_deg;         /* Orbital inclination (deg) */
    int asc_deg;          /* Longitude of ascending node (deg) */
    int spin_rate;        /* Visual axial rotation step per tick */
    unsigned accent;      /* UI & orbit highlight color */
    unsigned base_col;    /* Primary albedo color */
    unsigned dark_col;    /* Secondary / dark albedo color */
} BodyInfo;

static const BodyInfo BODIES[NUM_BODIES] = {
    {
        "SUN", "0:Sun", "G2V Yellow Dwarf",
        "1,392,700 km", "230M yr (Gal)", "0.00 AU", "8 planets",
        "5,505 C", "220.0 km/s", "99.86% of Solar System mass",
        0, 15, 25, 0, 0, 0, 2,
        0xffc845u, 0xffdd55u, 0xff7b1au
    },
    {
        "MERCURY", "1:Mer", "Terrestrial",
        "4,879 km", "88 days", "0.39 AU", "0",
        "167 C", "47.4 km/s", "Fastest orbit, cratered crust",
        27, 3, 88, 35, 7, 48, 2,
        0xc2bcb2u, 0xb8b2a8u, 0x726d66u
    },
    {
        "VENUS", "2:Ven", "Terrestrial",
        "12,104 km", "225 days", "0.72 AU", "0",
        "464 C", "35.0 km/s", "Dense CO2 clouds, retrograde",
        40, 5, 225, 145, 3, 77, -1,
        0xf2cc78u, 0xf2d388u, 0xc78f42u
    },
    {
        "EARTH", "3:Ear", "Terrestrial",
        "12,742 km", "365.25 days", "1.00 AU", "1 (Moon)",
        "15 C", "29.8 km/s", "Liquid oceans & living biosphere",
        57, 6, 365, 225, 0, 0, 5,
        0x38bdf8u, 0x2068d8u, 0x34a853u
    },
    {
        "MARS", "4:Mar", "Terrestrial",
        "6,779 km", "687 days", "1.52 AU", "2",
        "-65 C", "24.1 km/s", "Olympus Mons & iron oxide dust",
        75, 4, 687, 315, 2, 49, 5,
        0xf07148u, 0xd95f36u, 0x8a341eu
    },
    {
        "JUPITER", "5:Jup", "Gas Giant",
        "139,820 km", "4,333 days", "5.20 AU", "95",
        "-110 C", "13.1 km/s", "Great Red Spot & banded clouds",
        119, 11, 4333, 52, 1, 100, 7,
        0xe8a86cu, 0xe8c99bu, 0xbe643bu
    },
    {
        "SATURN", "6:Sat", "Gas Giant",
        "116,460 km", "10,759 days", "9.58 AU", "146",
        "-140 C", "9.7 km/s", "Tilted icy rings & Cassini gap",
        149, 9, 10759, 198, 2, 114, 6,
        0xf0d58cu, 0xecd598u, 0xb89658u
    },
    {
        "URANUS", "7:Ura", "Ice Giant",
        "50,724 km", "30,687 days", "19.20 AU", "28",
        "-195 C", "6.8 km/s", "Rotates sideways at 98 deg tilt",
        170, 7, 30687, 302, 1, 74, -4,
        0x6ee7f0u, 0x7de0ecu, 0x45a3b8u
    },
    {
        "NEPTUNE", "8:Nep", "Ice Giant",
        "49,244 km", "60,190 days", "30.05 AU", "16",
        "-200 C", "5.4 km/s", "Supersonic 2,100 km/h winds",
        188, 7, 60190, 128, 2, 132, 4,
        0x5b8effu, 0x3569e8u, 0x1e3fa8u
    }
};

/* ---- Starfield & Star Atlas Constellations ---- */
typedef struct {
    short x, y;
    unsigned color;
    unsigned char base_bright;
    unsigned char speed;
    unsigned short phase;
    unsigned char kind; /* 0=pinpoint, 1=halo, 2=glint */
} Star;

typedef struct {
    short x, y;
    unsigned color;
} AtlasStar;

typedef struct {
    const char *code;
    short label_x, label_y;
    int num_stars;
    AtlasStar stars[8];
    int num_edges;
    unsigned char edges[8][2];
} Constellation;

static const Constellation ATLAS[4] = {
    {
        "ORI", 74, 92, 7,
        {
            {44, 48, 0xffb480u}, /* Betelgeuse */
            {82, 54, 0xc8e0ffu}, /* Bellatrix */
            {56, 80, 0xd8ecffu}, /* Alnitak */
            {65, 78, 0xd8ecffu}, /* Alnilam */
            {74, 76, 0xd8ecffu}, /* Mintaka */
            {48, 114, 0xd0e4ffu}, /* Saiph */
            {86, 108, 0xa8d4ffu}, /* Rigel */
            {0, 0, 0}
        },
        7,
        {{0,1}, {0,2}, {1,4}, {2,3}, {3,4}, {2,5}, {4,6}, {0,0}}
    },
    {
        "UMA", 328, 36, 7,
        {
            {292, 52, 0xffe4b8u}, /* Dubhe */
            {296, 72, 0xe8f2ffu}, /* Merak */
            {322, 74, 0xe4f0ffu}, /* Phecda */
            {326, 56, 0xd8e8ffu}, /* Megrez */
            {352, 52, 0xe8f4ffu}, /* Alioth */
            {374, 46, 0xeef6ffu}, /* Mizar */
            {398, 56, 0xc0dcffu}, /* Alkaid */
            {0, 0, 0}
        },
        6,
        {{0,1}, {1,2}, {2,3}, {3,0}, {3,4}, {4,5}, {5,6}, {0,0}}
    },
    {
        "CAS", 204, 24, 5,
        {
            {172, 34, 0xfff0d0u}, /* Caph */
            {190, 50, 0xffd2a0u}, /* Schedar */
            {208, 38, 0xc8e2ffu}, /* Gamma Cas */
            {226, 52, 0xdcecffu}, /* Ruchbah */
            {242, 34, 0xc4deffu}, /* Segin */
            {0, 0, 0}, {0, 0, 0}, {0, 0, 0}
        },
        4,
        {{0,1}, {1,2}, {2,3}, {3,4}, {0,0}, {0,0}, {0,0}, {0,0}}
    },
    {
        "CYG", 358, 224, 5,
        {
            {376, 196, 0xf0f6ffu}, /* Deneb */
            {364, 218, 0xffe8c0u}, /* Sadr */
            {344, 248, 0xffcc88u}, /* Albireo */
            {340, 204, 0xdceaffu}, /* Fawaris */
            {390, 232, 0xffe0b0u}, /* Gienah */
            {0, 0, 0}, {0, 0, 0}, {0, 0, 0}
        },
        4,
        {{0,1}, {1,2}, {3,1}, {1,4}, {0,0}, {0,0}, {0,0}, {0,0}}
    }
};

/* ---- Asteroid Belt ---- */
typedef struct {
    short orbit_r;
    short y_off;
    int init_ang_fp;
    int period_days;
    unsigned color;
    unsigned char big;
} Asteroid;

/* ---- Depth-Sorted 3D Render Item ---- */
typedef struct {
    int kind;
    int id;
    int wx, wy, wz;
    int vx, vy, vz;
    int sx, sy;
    int sr;
    int scale_1024;
} RenderItem;

/* ---- Application State ---- */
typedef struct {
    long long sim_time_fp;    /* 1/256th of a simulated Earth day */
    int tick;                 /* Frame animation counter */
    int selected;             /* 0..8 */
    int time_warp;            /* 0..100 */
    int cam_tilt;             /* 0..85 deg (0=top-down, 85=near edge-on) */
    int cam_yaw;              /* 0..359 deg */
    int zoom_pct;             /* 30..220 % */
    int show_orbits;
    int show_labels;
    int show_belt;
    int show_atlas;
    int cam_follow;
    int paused;

    int cam_x, cam_y, cam_z;  /* Smoothed world focus coordinates */
    int sun_vx, sun_vy, sun_vz;

    int body_ang_fp[NUM_BODIES];
    int body_wx[NUM_BODIES];
    int body_wy[NUM_BODIES];
    int body_wz[NUM_BODIES];
    int body_sx[NUM_BODIES];
    int body_sy[NUM_BODIES];
    int body_sr[NUM_BODIES];
    int body_vz[NUM_BODIES];
    int body_vis[NUM_BODIES];

    int moon_wx, moon_wy, moon_wz;
    int moon_ang_fp;

    int snap_flash;
    int msg_timer;
    char status_msg[96];

    Star stars[NUM_STARS];
    Asteroid belt[NUM_ASTEROIDS];
    RenderItem queue[MAX_RENDER];
    int queue_len;
} PlanetariumState;

static unsigned *vp_bg_cache = (unsigned *)0;
static PlanetariumState g_state;

/* ---- Viewport-Clipped Drawing Primitives ---- */
static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (a <= 0) return;
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = (a >= 255) ? (rgb & 0xffffffu) : ag_blend(*p, rgb, a);
    }
}

static inline void vp_px_add(int x, int y, unsigned rgb, int a) {
    if (a <= 0) return;
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned dst = ag_fb[y * AG_W + x];
        int r = ((int)(dst >> 16) & 255) + ((((int)(rgb >> 16) & 255) * a) >> 8);
        int g = ((int)(dst >> 8) & 255) + ((((int)(rgb >> 8) & 255) * a) >> 8);
        int b = ((int)dst & 255) + ((((int)rgb & 255) * a) >> 8);
        ag_fb[y * AG_W + x] = ag_rgb(r, g, b);
    }
}

static int clip_code(int x, int y) {
    int c = 0;
    if (x < VP_X) c |= 1;
    else if (x >= VP_X + VP_W) c |= 2;
    if (y < VP_Y) c |= 4;
    else if (y >= VP_Y + VP_H) c |= 8;
    return c;
}

static void vp_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    if (a <= 0) return;
    int xmin = VP_X, xmax = VP_X + VP_W - 1;
    int ymin = VP_Y, ymax = VP_Y + VP_H - 1;
    int c0 = clip_code(x0, y0);
    int c1 = clip_code(x1, y1);

    for (int iter = 0; iter < 8; ++iter) {
        if ((c0 | c1) == 0) break;
        if (c0 & c1) return;
        int out = c0 ? c0 : c1;
        long long nx = 0, ny = 0;
        long long dx = (long long)x1 - (long long)x0;
        long long dy = (long long)y1 - (long long)y0;
        if (out & 8) {
            nx = (long long)x0 + (dy ? (dx * (ymax - y0)) / dy : 0);
            ny = ymax;
        } else if (out & 4) {
            nx = (long long)x0 + (dy ? (dx * (ymin - y0)) / dy : 0);
            ny = ymin;
        } else if (out & 2) {
            ny = (long long)y0 + (dx ? (dy * (xmax - x0)) / dx : 0);
            nx = xmax;
        } else {
            ny = (long long)y0 + (dx ? (dy * (xmin - x0)) / dx : 0);
            nx = xmin;
        }
        if (out == c0) {
            x0 = (int)nx; y0 = (int)ny;
            c0 = clip_code(x0, y0);
        } else {
            x1 = (int)nx; y1 = (int)ny;
            c1 = clip_code(x1, y1);
        }
    }
    if ((c0 | c1) != 0) return;

    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_char(int x, int y, char ch, unsigned rgb) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) vp_px(x + i, y + j, rgb);
        }
    }
}

static void vp_text_shadow(int x, int y, const char *s, unsigned rgb) {
    if (!s) return;
    int cx = x;
    while (*s) {
        vp_char(cx + 1, y + 1, *s, 0x050812u);
        vp_char(cx, y, *s, rgb);
        cx += 6;
        ++s;
    }
}

/* ---- Precomputed Cosmic Deep-Space & Milky Way Backdrop ---- */
static void init_space_bg(void) {
    if (!vp_bg_cache) return;
    for (int j = 0; j < VP_H; ++j) {
        /* Subtle vertical cosmic indigo gradient */
        int gy = (j * 255) / (VP_H - 1);
        int mid = 255 - ag_abs(gy - 128) * 2;
        int br0 = 4 + (mid >> 6);
        int bg0 = 7 + (mid >> 5);
        int bb0 = 15 + (mid >> 4);

        for (int i = 0; i < VP_W; ++i) {
            /* Diagonal Milky Way dust lane running lower-left to upper-right */
            int diag = (j * 422 + i * 210) / 422 - 220;
            int ad = ag_abs(diag);
            int r = br0, g = bg0, b = bb0;
            if (ad < 110) {
                int fall = (110 - ad);
                int w1 = ag_sin256((i * 2 + j) % 360) + 256;
                int w2 = ag_cos256((i - j * 3) % 360) + 256;
                int cloud = (w1 * w2) >> 10; /* 0..256 */
                int glow = (fall * fall * (110 + cloud)) / (110 * 110 * 16);
                r += glow * 3 / 5;
                g += glow * 4 / 5;
                b += glow * 7 / 5;
            }
            /* Subtle central warm-blue deep atlas vignette */
            int cx = i - VP_W / 2;
            int cy = j - VP_H / 2;
            int d2 = (cx * cx) / 140 + (cy * cy) / 70;
            if (d2 < 90) {
                int v = (90 - d2) / 18;
                r += v / 2;
                g += v;
                b += v * 3 / 2;
            }
            vp_bg_cache[j * VP_W + i] = ag_rgb(r, g, b);
        }
    }
}

static void blit_space_bg(void) {
    if (vp_bg_cache) {
        for (int j = 0; j < VP_H; ++j) {
            unsigned *dst = ag_fb + (VP_Y + j) * AG_W + VP_X;
            const unsigned *src = vp_bg_cache + j * VP_W;
            for (int i = 0; i < VP_W; ++i) dst[i] = src[i];
        }
    } else {
        ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x060a16u);
    }
}

/* ---- Procedural Initialization ---- */
static void init_stars(PlanetariumState *st) {
    static const unsigned spectral[6] = {
        0xa8ceffu, /* O/B blue-white */
        0xdceaffu, /* A crisp blue-white */
        0xf4f7ffu, /* F pure white */
        0xfff4d6u, /* G solar warm */
        0xffd29cu, /* K amber */
        0x8aa8e8u  /* faint distant blue */
    };
    unsigned seed = 0x51a2e7b3u;
    for (int i = 0; i < NUM_STARS; ++i) {
        st->stars[i].x = (short)(lcg_next(&seed) % (unsigned)VP_W);
        st->stars[i].y = (short)(lcg_next(&seed) % (unsigned)VP_H);
        st->stars[i].color = spectral[lcg_next(&seed) % 6u];
        unsigned r = lcg_next(&seed) & 255u;
        st->stars[i].base_bright = (unsigned char)(70u + (r * 170u) / 256u);
        st->stars[i].speed = (unsigned char)(1u + (lcg_next(&seed) % 5u));
        st->stars[i].phase = (unsigned short)(lcg_next(&seed) % 360u);
        unsigned k = lcg_next(&seed) % 100u;
        st->stars[i].kind = (unsigned char)(k < 76u ? 0u : (k < 94u ? 1u : 2u));
    }
}

static void init_belt(PlanetariumState *st) {
    static const unsigned rock_cols[5] = {
        0x9c9284u, 0x857d73u, 0xaba08fu, 0x736c64u, 0xb5a38au
    };
    unsigned seed = 0x9b4c1d27u;
    for (int i = 0; i < NUM_ASTEROIDS; ++i) {
        int band = (int)(lcg_next(&seed) % 17u); /* 0..16 */
        st->belt[i].orbit_r = (short)(87 + band);
        st->belt[i].y_off = (short)((int)(lcg_next(&seed) % 11u) - 5);
        int base_ang = (i * ANG_FULL) / NUM_ASTEROIDS;
        int jitter = (int)(lcg_next(&seed) % (unsigned)(ANG_UNIT * 4));
        st->belt[i].init_ang_fp = (base_ang + jitter) % ANG_FULL;
        st->belt[i].period_days = 1280 + band * 55 + (int)(lcg_next(&seed) % 160u);
        st->belt[i].color = rock_cols[lcg_next(&seed) % 5u];
        st->belt[i].big = (unsigned char)((lcg_next(&seed) % 5u) == 0u ? 1u : 0u);
    }
}

static void reset_camera(PlanetariumState *st) {
    st->time_warp = 25;
    st->cam_tilt = 58;
    st->cam_yaw = 18;
    st->zoom_pct = 100;
    st->cam_follow = 0;
}

static void update_ephemeris(PlanetariumState *st) {
    /* Sun axial rotation */
    st->body_ang_fp[0] = (int)(((st->sim_time_fp * (long long)ANG_FULL) /
                                ((long long)BODIES[0].period_days * 256LL)) % (long long)ANG_FULL);
    st->body_wx[0] = 0;
    st->body_wy[0] = 0;
    st->body_wz[0] = 0;

    for (int i = 1; i < NUM_BODIES; ++i) {
        long long init_fp = (long long)BODIES[i].init_deg * (long long)ANG_UNIT;
        long long delta = (st->sim_time_fp * (long long)ANG_FULL) /
                          ((long long)BODIES[i].period_days * 256LL);
        int ang = (int)((init_fp + delta) % (long long)ANG_FULL);
        if (ang < 0) ang += ANG_FULL;
        st->body_ang_fp[i] = ang;

        int r = BODIES[i].orbit_r;
        int wx = (r * icos1024(ang)) >> 10;
        int wz = (r * isin1024(ang)) >> 10;
        int wy = 0;
        if (BODIES[i].incl_deg != 0) {
            int node_ang = ang - BODIES[i].asc_deg * ANG_UNIT;
            int sin_n = isin1024(node_ang);
            int sin_i = isin1024(BODIES[i].incl_deg * ANG_UNIT);
            wy = (int)(((long long)r * (long long)sin_n * (long long)sin_i) >> 20);
        }
        st->body_wx[i] = wx;
        st->body_wy[i] = wy;
        st->body_wz[i] = wz;
    }

    /* Earth's Moon: 27.32-day sidereal orbit (scaled cleanly for visual clarity) */
    long long m_delta = (st->sim_time_fp * (long long)ANG_FULL) / (38LL * 256LL);
    st->moon_ang_fp = (int)((40 * ANG_UNIT + m_delta) % (long long)ANG_FULL);
    int mr = 10;
    int mx = (mr * icos1024(st->moon_ang_fp)) >> 10;
    int mz = (mr * isin1024(st->moon_ang_fp)) >> 10;
    int my = (mr * isin1024(st->moon_ang_fp) * isin1024(12 * ANG_UNIT)) >> 20;
    st->moon_wx = st->body_wx[3] + mx;
    st->moon_wy = st->body_wy[3] + my;
    st->moon_wz = st->body_wz[3] + mz;

    /* Smooth camera focus tracking */
    int tx = (st->cam_follow && st->selected > 0) ? st->body_wx[st->selected] : 0;
    int ty = (st->cam_follow && st->selected > 0) ? st->body_wy[st->selected] : 0;
    int tz = (st->cam_follow && st->selected > 0) ? st->body_wz[st->selected] : 0;
    int dx = tx - st->cam_x;
    int dy = ty - st->cam_y;
    int dz = tz - st->cam_z;
    st->cam_x = (ag_abs(dx) <= 2) ? tx : st->cam_x + dx / 3;
    st->cam_y = (ag_abs(dy) <= 2) ? ty : st->cam_y + dy / 3;
    st->cam_z = (ag_abs(dz) <= 2) ? tz : st->cam_z + dz / 3;
}

static void state_init(PlanetariumState *st) {
    vu_memset(st, 0, sizeof(*st));
    st->selected = 3;      /* Start inspecting Earth while viewing entire system */
    st->show_orbits = 1;
    st->show_labels = 1;
    st->show_belt = 1;
    st->show_atlas = 1;
    st->paused = 0;
    reset_camera(st);
    init_stars(st);
    init_belt(st);
    update_ephemeris(st);
}

static void sim_step(PlanetariumState *st) {
    st->tick++;
    if (!st->paused && st->time_warp > 0) {
        /* time_warp=25 -> 400/256 ~= 1.56 Earth days per tick */
        st->sim_time_fp += (long long)st->time_warp * 16LL;
    }
    if (st->snap_flash > 0) st->snap_flash--;
    if (st->msg_timer > 0) st->msg_timer--;
    update_ephemeris(st);
}

/* ---- 3D Camera Transform & Perspective Projection ---- */
static int project_3d(const PlanetariumState *st, int wx, int wy, int wz,
                      int *vx_o, int *vy_o, int *vz_o,
                      int *sx_o, int *sy_o, int *scale_o) {
    int rx = wx - st->cam_x;
    int ry = wy - st->cam_y;
    int rz = wz - st->cam_z;

    /* Yaw around ecliptic pole Y */
    int cy = icos1024(st->cam_yaw * ANG_UNIT);
    int sy = isin1024(st->cam_yaw * ANG_UNIT);
    int x1 = (rx * cy - rz * sy) >> 10;
    int z1 = (rx * sy + rz * cy) >> 10;
    int y1 = ry;

    /* Tilt from overhead (0 deg = top-down, 85 deg = near edge-on) */
    int ct = icos1024(st->cam_tilt * ANG_UNIT);
    int stilt = isin1024(st->cam_tilt * ANG_UNIT);
    int vx = x1;
    int vy = (z1 * ct - y1 * stilt) >> 10;
    int vz = (-z1 * stilt - y1 * ct) >> 10;

    if (vx_o) *vx_o = vx;
    if (vy_o) *vy_o = vy;
    if (vz_o) *vz_o = vz;

    int denom = CAM_DIST + vz;
    if (denom < 96) return 0;

    long long num = (long long)CAM_DIST * (long long)st->zoom_pct;
    long long d100 = (long long)denom * 100LL;
    if (sx_o) *sx_o = VP_CX + (int)(((long long)vx * num) / d100);
    if (sy_o) *sy_o = VP_CY + (int)(((long long)vy * num) / d100);
    if (scale_o) *scale_o = (int)((num * 1024LL) / d100);
    return 1;
}

/* Sub-pixel 3D projection (1/16th world unit inputs) for smooth zoomed rings */
static int project_3d_fp16(const PlanetariumState *st, int wx16, int wy16, int wz16,
                           int *vz_o, int *sx_o, int *sy_o) {
    long long rx = (long long)wx16 - (long long)st->cam_x * 16LL;
    long long ry = (long long)wy16 - (long long)st->cam_y * 16LL;
    long long rz = (long long)wz16 - (long long)st->cam_z * 16LL;

    long long cy = icos1024(st->cam_yaw * ANG_UNIT);
    long long sy = isin1024(st->cam_yaw * ANG_UNIT);
    long long x1 = (rx * cy - rz * sy) >> 10;
    long long z1 = (rx * sy + rz * cy) >> 10;
    long long y1 = ry;

    long long ct = icos1024(st->cam_tilt * ANG_UNIT);
    long long stilt = isin1024(st->cam_tilt * ANG_UNIT);
    long long vx = x1;
    long long vy = (z1 * ct - y1 * stilt) >> 10;
    long long vz = (-z1 * stilt - y1 * ct) >> 10;

    if (vz_o) *vz_o = (int)(vz >> 4);

    long long denom = (long long)CAM_DIST * 16LL + vz;
    if (denom < 96LL * 16LL) return 0;

    long long num = (long long)CAM_DIST * (long long)st->zoom_pct;
    long long d100 = denom * 100LL;
    if (sx_o) *sx_o = VP_CX + (int)((vx * num) / d100);
    if (sy_o) *sy_o = VP_CY + (int)((vy * num) / d100);
    return 1;
}

/* ---- Starfield & Star Atlas Rendering ---- */
static void draw_stars_and_atlas(const PlanetariumState *st) {
    int parallax_x = (st->cam_yaw * VP_W) / 360;
    int parallax_y = (st->cam_tilt * 24) / 85;

    /* Twinkling Procedural Starfield */
    for (int i = 0; i < NUM_STARS; ++i) {
        const Star *s = &st->stars[i];
        int sx = VP_X + ((int)s->x + parallax_x) % VP_W;
        int sy = VP_Y + ((int)s->y + parallax_y) % VP_H;
        int tw = ag_sin256((st->tick * (int)s->speed + (int)s->phase) % 360);
        int bright = ag_clamp((int)s->base_bright + (tw * 58) / 256, 35, 255);

        vp_px_a(sx, sy, s->color, bright);
        if (s->kind >= 1 && bright > 130) {
            int h = bright / 3;
            vp_px_a(sx - 1, sy, s->color, h);
            vp_px_a(sx + 1, sy, s->color, h);
            vp_px_a(sx, sy - 1, s->color, h);
            vp_px_a(sx, sy + 1, s->color, h);
        }
        if (s->kind == 2 && bright > 175) {
            int g = bright / 4;
            vp_px_a(sx - 2, sy, s->color, g);
            vp_px_a(sx + 2, sy, s->color, g);
            vp_px_a(sx, sy - 2, s->color, g);
            vp_px_a(sx, sy + 2, s->color, g);
        }
    }

    /* Optional Star Atlas Constellations (Orion, Ursa Major, Cassiopeia, Cygnus) */
    if (!st->show_atlas) return;
    int ax_off = (st->cam_yaw * VP_W) / 720;
    for (int c = 0; c < 4; ++c) {
        const Constellation *con = &ATLAS[c];
        int base_shift = ax_off % VP_W;
        for (int wrap = -1; wrap <= 0; ++wrap) {
            int shift = base_shift + wrap * VP_W;
            for (int e = 0; e < con->num_edges; ++e) {
                int a = con->edges[e][0];
                int b = con->edges[e][1];
                int x0 = VP_X + con->stars[a].x + shift;
                int y0 = VP_Y + con->stars[a].y;
                int x1 = VP_X + con->stars[b].x + shift;
                int y1 = VP_Y + con->stars[b].y;
                vp_line_a(x0, y0, x1, y1, 0x3b5888u, 58);
            }
            for (int k = 0; k < con->num_stars; ++k) {
                int x = VP_X + con->stars[k].x + shift;
                int y = VP_Y + con->stars[k].y;
                unsigned col = con->stars[k].color;
                vp_px_a(x, y, col, 235);
                vp_px_a(x - 1, y, col, 90);
                vp_px_a(x + 1, y, col, 90);
                vp_px_a(x, y - 1, col, 90);
                vp_px_a(x, y + 1, col, 90);
            }
            int lx = VP_X + con->label_x + shift;
            int ly = VP_Y + con->label_y;
            if (lx >= VP_X + 2 && lx < VP_X + VP_W - 22 && ly >= VP_Y + 2 && ly < VP_Y + VP_H - 10) {
                const char *p = con->code;
                for (int k = 0; p[k]; ++k) vp_char(lx + k * 6, ly, p[k], 0x3f5b88u);
            }
        }
    }
}

/* ---- 3D Inclined Orbit Rings ---- */
static void draw_orbits(const PlanetariumState *st) {
    if (!st->show_orbits) return;
    const int segs = 72;
    const int step = ANG_FULL / segs;

    for (int i = 1; i < NUM_BODIES; ++i) {
        int r = BODIES[i].orbit_r;
        int is_sel = (st->selected == i);
        unsigned col = is_sel ? BODIES[i].accent : 0x2c4268u;
        int sin_i = isin1024(BODIES[i].incl_deg * ANG_UNIT);
        int asc_fp = BODIES[i].asc_deg * ANG_UNIT;

        int prev_vis = 0, px = 0, py = 0, pvz = 0;
        for (int s = 0; s <= segs; ++s) {
            int ang = (s == segs) ? 0 : s * step;
            int wx = (r * icos1024(ang)) >> 10;
            int wz = (r * isin1024(ang)) >> 10;
            int wy = 0;
            if (sin_i != 0) {
                int sin_n = isin1024(ang - asc_fp);
                wy = (int)(((long long)r * (long long)sin_n * (long long)sin_i) >> 20);
            }
            int sx, sy, vz;
            int vis = project_3d(st, wx, wy, wz, 0, 0, &vz, &sx, &sy, 0);
            if (vis && prev_vis) {
                int mid_vz = (pvz + vz) >> 1;
                int depth_a = ag_clamp(115 - mid_vz / 4, 42, 165);
                if (is_sel) depth_a = ag_clamp(depth_a + 65, 95, 225);
                vp_line_a(px, py, sx, sy, col, depth_a);
            }
            prev_vis = vis;
            px = sx; py = sy; pvz = vz;
        }
    }

    /* Subtle Lunar orbit ring around Earth */
    if (st->zoom_pct >= 80 || st->selected == 3) {
        int ex = st->body_wx[3], ey = st->body_wy[3], ez = st->body_wz[3];
        int mr = 10;
        int sin_mi = isin1024(12 * ANG_UNIT);
        int prev_vis = 0, px = 0, py = 0;
        for (int s = 0; s <= 24; ++s) {
            int ang = (s == 24) ? 0 : (s * ANG_FULL) / 24;
            int wx = ex + ((mr * icos1024(ang)) >> 10);
            int wz = ez + ((mr * isin1024(ang)) >> 10);
            int wy = ey + ((mr * isin1024(ang) * sin_mi) >> 20);
            int sx, sy;
            int vis = project_3d(st, wx, wy, wz, 0, 0, 0, &sx, &sy, 0);
            if (vis && prev_vis) {
                vp_line_a(px, py, sx, sy, 0x6c88b0u, st->selected == 3 ? 135 : 75);
            }
            prev_vis = vis;
            px = sx; py = sy;
        }
    }
}

/* ---- Sun Volumetric Corona & Photosphere ---- */
static void draw_sun(const PlanetariumState *st, int sx, int sy, int r) {
    if (r < 4) r = 4;
    if (r > 64) r = 64;

    /* Outer warm amber-gold atmospheric corona */
    int halo_r = (r * 23) / 10;
    if (halo_r > 90) halo_r = 90;
    int hr2 = halo_r * halo_r;
    int r2 = r * r;

    for (int dy = -halo_r; dy <= halo_r; ++dy) {
        int py = sy + dy;
        if (py < VP_Y || py >= VP_Y + VP_H) continue;
        for (int dx = -halo_r; dx <= halo_r; ++dx) {
            int px = sx + dx;
            if (px < VP_X || px >= VP_X + VP_W) continue;
            int d2 = dx * dx + dy * dy;
            if (d2 > hr2) continue;
            if (d2 > r2) {
                int dist = (int)ag_isqrt((unsigned)d2);
                int span = ag_max(halo_r - r, 1);
                int t = halo_r - dist; /* 0 at outer edge .. span at photosphere */
                int a = (t * t * 155) / (span * span);
                /* Gentle animated coronal shimmer */
                int wave = ag_sin256((dx * 7 - dy * 5 + st->tick * 3) % 360);
                a = ag_clamp(a + ((a * wave) >> 10), 0, 185);
                unsigned gcol = ag_blend(0xd9480fu, 0xffd24cu, (t * 255) / span);
                vp_px_add(px, py, gcol, a);
            } else {
                /* Photosphere limb darkening & bright granulation core */
                int norm2 = (d2 * 256) / ag_max(r2, 1); /* 0 center .. 256 limb */
                int gran = ag_sin256((dx * 19 + st->tick * 2) % 360) +
                           ag_cos256((dy * 23 - st->tick * 2) % 360);
                int heat = ag_clamp(256 - norm2 + (gran >> 4), 0, 256);
                unsigned col;
                if (heat > 175) {
                    col = ag_blend(0xffe168u, 0xfffef0u, ((heat - 175) * 255) / 81);
                } else if (heat > 75) {
                    col = ag_blend(0xff8c1au, 0xffe168u, ((heat - 75) * 255) / 100);
                } else {
                    col = ag_blend(0xe04f10u, 0xff8c1au, (heat * 255) / 75);
                }
                vp_px(px, py, col);
            }
        }
    }

    /* Animated subtle coronal flare rays */
    int ray_len = (r * 24) / 10;
    for (int k = 0; k < 8; ++k) {
        int ang = (k * 45 + (st->tick / 2)) * ANG_UNIT;
        int len = ray_len + ((ag_sin256((st->tick * 4 + k * 71) % 360) * r) >> 10);
        int rx0 = sx + ((r * icos1024(ang)) >> 10);
        int ry0 = sy + ((r * isin1024(ang)) >> 10);
        int rx1 = sx + ((len * icos1024(ang)) >> 10);
        int ry1 = sy + ((len * isin1024(ang)) >> 10);
        vp_line_a(rx0, ry0, rx1, ry1, 0xffcc55u, 42);
    }
}

/* ---- Procedural 3D Shaded Planet Sphere ---- */
static unsigned shade_planet_albedo(int id, int nx, int ny, int rot) {
    /* nx, ny in [-256, 256] */
    switch (id) {
    case 1: { /* Mercury: cratered slate-warm grey */
        int h = ag_sin256((nx * 3 + rot * 2) % 360) * ag_cos256((ny * 4 + nx) % 360);
        int crater = h >> 10; /* -64..64 */
        return ag_blend(0x8c867du, 0xd4cec4u, ag_clamp(135 + crater, 0, 255));
    }
    case 2: { /* Venus: swirling golden-cream clouds */
        int band = ag_sin256((ny * 2 + (ag_sin256((nx + rot) % 360) >> 3)) % 360);
        return ag_blend(0xcfa04eu, 0xf7e1a4u, ag_clamp(140 + (band >> 2), 0, 255));
    }
    case 3: { /* Earth: oceans, continents, clouds, polar ice */
        if (ag_abs(ny) > 208) return 0xf0f6ffu; /* polar ice cap */
        int lon = nx + rot;
        int n1 = ag_sin256((lon * 2 + ny / 2) % 360);
        int n2 = ag_cos256((ny * 2 - lon) % 360);
        int n3 = ag_sin256((lon * 3 - ny * 2) % 360);
        int land = n1 + (n2 >> 1) + (n3 >> 2);
        unsigned col;
        if (land > 75) {
            col = (land > 180) ? 0x869e5cu : 0x2f9e50u; /* highland / emerald land */
        } else {
            col = (land > 42) ? 0x2278d8u : 0x164cb5u; /* shallow / deep ocean */
        }
        /* Wispy white cloud bands */
        int cld = ag_sin256((lon * 2 + rot / 2 + ny * 3) % 360) + ag_cos256((ny * 2 + lon) % 360);
        if (cld > 265) col = ag_blend(col, 0xf2f7ffu, ag_clamp((cld - 265) * 2, 0, 175));
        return col;
    }
    case 4: { /* Mars: rusty ochre with dark basalt & polar ice */
        if (ag_abs(ny) > 218) return 0xebeef5u;
        int lon = nx + rot;
        int pat = ag_sin256((lon * 2 + ny) % 360) + ag_cos256((ny * 2 - lon) % 360);
        if (pat < -120) return 0x8a3822u;
        return ag_blend(0xbf4d28u, 0xe87b4au, ag_clamp(135 + (pat >> 2), 0, 255));
    }
    case 5: { /* Jupiter: distinctive multi-color bands + Great Red Spot */
        int lat = ny + (ag_sin256((nx * 2 + rot) % 360) >> 5);
        unsigned col;
        int al = ag_abs(lat);
        if (al < 28) col = 0xf2e3c8u;          /* Bright equatorial zone */
        else if (al < 68) col = 0xc96d44u;     /* North/South equatorial belts */
        else if (al < 112) col = 0xe8c898u;    /* Tropical cream-tan zone */
        else if (al < 154) col = 0xb57b52u;    /* Temperate ochre belt */
        else if (al < 192) col = 0xd6b58eu;    /* Sub-polar zone */
        else col = 0x8c7b6du;                  /* Polar hood */

        /* Great Red Spot rotating in southern equatorial belt */
        int spot_x = ((rot * 2) % 360) - 180;
        if (spot_x > -150 && spot_x < 150) {
            int dx = nx - spot_x;
            int dy = ny - 62;
            int e = (dx * dx) / 3 + (dy * dy);
            if (e < 1150) {
                int w = 255 - (e * 255) / 1150;
                col = ag_blend(col, 0xd8442cu, w);
            }
        }
        return col;
    }
    case 6: { /* Saturn: silky golden-butterscotch atmospheric bands */
        int al = ag_abs(ny);
        unsigned col;
        if (al < 36) col = 0xf5e2acu;
        else if (al < 88) col = 0xdcb978u;
        else if (al < 140) col = 0xebd296u;
        else if (al < 190) col = 0xc2a064u;
        else col = 0x99845au;
        return col;
    }
    case 7: { /* Uranus: luminous pale cyan-aquamarine ice giant */
        int band = ag_sin256((ny * 2 + 40) % 360);
        return ag_blend(0x52bfd0u, 0x9ef0f8u, ag_clamp(145 + (band >> 3), 0, 255));
    }
    case 8: { /* Neptune: deep azure-cobalt with high storm streaks */
        int lon = nx + rot;
        int band = ag_sin256((ny * 3) % 360);
        unsigned col = ag_blend(0x1f45b8u, 0x447cf2u, ag_clamp(128 + (band >> 2), 0, 255));
        int streak = ag_sin256((ny * 4 + lon) % 360);
        if (streak > 220 && ag_abs(ny) < 120) col = ag_blend(col, 0xa8ccffu, 110);
        /* Great Dark Spot */
        int dx = nx - (((rot * 2) % 320) - 160);
        int dy = ny - 35;
        if (dx * dx + dy * dy * 2 < 900) col = ag_blend(col, 0x102266u, 140);
        return col;
    }
    default: { /* Earth's Moon: silvery cratered regolith */
        int maria = ag_sin256((nx * 2 + rot) % 360) + ag_cos256((ny * 2) % 360);
        return (maria < -90) ? 0x8e95a4u : 0xd6dce6u;
    }
    }
}

static void draw_lit_sphere(int sx, int sy, int r, int id, int rot,
                            int lx, int ly, int lz, int clip_vp) {
    if (r < 2) {
        unsigned col = (id >= 1 && id < NUM_BODIES) ? BODIES[id].base_col : 0xd0d8e8u;
        if (clip_vp) {
            vp_px(sx, sy, col);
            if (r == 1) {
                vp_px_a(sx + 1, sy, col, 170);
                vp_px_a(sx, sy + 1, col, 170);
            }
        } else {
            ag_px(sx, sy, col);
        }
        return;
    }
    if (r > 56) r = 56;
    int r2 = r * r;
    int inner_r2 = (r - 1) * (r - 1);

    for (int dy = -r; dy <= r; ++dy) {
        int py = sy + dy;
        if (clip_vp) {
            if (py < VP_Y || py >= VP_Y + VP_H) continue;
        } else {
            if ((unsigned)py >= (unsigned)AG_H) continue;
        }
        for (int dx = -r; dx <= r; ++dx) {
            int px = sx + dx;
            if (clip_vp) {
                if (px < VP_X || px >= VP_X + VP_W) continue;
            } else {
                if ((unsigned)px >= (unsigned)AG_W) continue;
            }
            int d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;

            int nx = (dx * 256) / r;
            int ny = (dy * 256) / r;
            int z2 = 65536 - nx * nx - ny * ny;
            int nz = -(int)ag_isqrt((unsigned)(z2 > 0 ? z2 : 0));

            int ndotl = (nx * lx + ny * ly + nz * lz) >> 8;
            int lit = ag_clamp(58 + (ndotl > 0 ? (ndotl * 210) / 256 : (ndotl * 22) / 256), 34, 255);

            unsigned albedo = shade_planet_albedo(id, nx, ny, rot);
            int cr = (((int)(albedo >> 16) & 255) * lit) >> 8;
            int cg = (((int)(albedo >> 8) & 255) * lit) >> 8;
            int cb = (((int)albedo & 255) * lit) >> 8;

            /* Subtle cyan atmospheric rim glow for Earth / Uranus / Neptune */
            if ((id == 3 || id == 7 || id == 8) && d2 > (r2 * 7) / 10 && ndotl > -40) {
                int rim = ((d2 - (r2 * 7) / 10) * 90) / ag_max(r2 - (r2 * 7) / 10, 1);
                cg += rim / 2;
                cb += rim;
            }

            unsigned final_c = ag_rgb(cr, cg, cb);
            int edge_a = 255;
            if (d2 > inner_r2 && r >= 4) {
                int span = ag_max(r2 - inner_r2, 1);
                edge_a = ag_clamp(255 - ((d2 - inner_r2) * 145) / span, 110, 255);
            }
            if (clip_vp) vp_px_a(px, py, final_c, edge_a);
            else ag_px_a(px, py, final_c, edge_a);
        }
    }
}

/* ---- Saturn's True 3D Depth-Split Tilted Rings (Back & Front Passes) ---- */
static void draw_saturn_rings_half(const PlanetariumState *st, int sat_wx, int sat_wy,
                                   int sat_wz, int sat_vz, int scale_1024, int front_pass) {
    /* Ring plane tilted 27 deg from the ecliptic around world X */
    int cos27 = icos1024(27 * ANG_UNIT);
    int sin27 = isin1024(27 * ANG_UNIT);

    /* Unit vector from Sun through Saturn for real eclipse shadow on back rings */
    int sat_len = (int)ag_isqrt((unsigned)(sat_wx * sat_wx + sat_wz * sat_wz));
    if (sat_len < 1) sat_len = 1;
    int sun_ux = (sat_wx * 256) / sat_len;
    int sun_uz = (sat_wz * 256) / sat_len;

    /* Adapt sub-ring count to zoomed screen pixel thickness for solid coverage */
    int inner_px = (13 * scale_1024) >> 10;
    int outer_px = (22 * scale_1024) >> 10;
    int bands = ag_clamp((outer_px - inner_px) * 2 + 2, 10, 32);
    const int segs = 64;
    const int step = ANG_FULL / segs;

    int sat_wx16 = sat_wx * 16;
    int sat_wy16 = sat_wy * 16;
    int sat_wz16 = sat_wz * 16;

    for (int b = 0; b < bands; ++b) {
        /* Normalized position t in [0..1000] across ring radius [12.5 .. 22.0] */
        int t = (bands > 1) ? (b * 1000) / (bands - 1) : 500;
        /* Real Cassini Division dark gap between B-ring and A-ring */
        if (t >= 635 && t <= 725) continue;

        /* Radius in 1/16th world units (200..352 -> 12.5..22.0) */
        int r16 = 200 + (t * 152) / 1000;
        unsigned rcol;
        int alpha;
        if (t < 190) {
            /* Dusky translucent C ring */
            rcol = 0x8e7c64u;
            alpha = 115;
        } else if (t < 635) {
            /* Luminous creamy-gold B ring */
            int bt = ((t - 190) * 255) / 445;
            rcol = ag_blend(0xd4ba88u, 0xf5e5bau, bt);
            alpha = 215;
        } else {
            /* Outer tan A ring */
            int at = ((t - 725) * 255) / 275;
            rcol = ag_blend(0xd2bc92u, 0xa89474u, at);
            alpha = 175;
        }

        int prev_vis = 0, px = 0, py = 0, pvz = 0;
        for (int s = 0; s <= segs; ++s) {
            int ang = (s == segs) ? 0 : s * step;
            int ca = icos1024(ang);
            int sa = isin1024(ang);
            /* Ring offset in 1/16th world units for sub-pixel smoothness */
            int ox16 = (r16 * ca) >> 10;
            int flat_z16 = (r16 * sa) >> 10;
            int oy16 = (flat_z16 * sin27) >> 10;
            int oz16 = (flat_z16 * cos27) >> 10;

            int sx, sy, vz;
            int vis = project_3d_fp16(st, sat_wx16 + ox16, sat_wy16 + oy16, sat_wz16 + oz16,
                                      &vz, &sx, &sy);
            if (vis && prev_vis) {
                int mid_vz = (pvz + vz) >> 1;
                int is_front = (mid_vz < sat_vz);
                if (is_front == front_pass) {
                    /* Cylindrical shadow cast by Saturn's globe across anti-solar ring arc */
                    int ox = ox16 >> 4;
                    int oz = oz16 >> 4;
                    int along = (ox * sun_ux + oz * sun_uz) >> 8;
                    int perp = ag_abs((ox * sun_uz - oz * sun_ux) >> 8);
                    unsigned seg_col = (along > 0 && perp < 9)
                        ? ag_blend(rcol, 0x16120eu, 155)
                        : rcol;
                    vp_line_a(px, py, sx, sy, seg_col, alpha);
                }
            }
            prev_vis = vis;
            px = sx; py = sy; pvz = vz;
        }
    }
}

/* ---- Uranus Faint Sideways Ring (98 deg axial tilt) ---- */
static void draw_uranus_ring(const PlanetariumState *st, int ux, int uy, int uz,
                             int uvz, int front_pass) {
    if (st->zoom_pct < 90 && st->selected != 7) return;
    const int segs = 36;
    const int step = ANG_FULL / segs;
    int r = 11;
    int prev_vis = 0, px = 0, py = 0, pvz = 0;
    for (int s = 0; s <= segs; ++s) {
        int ang = (s == segs) ? 0 : s * step;
        /* Nearly vertical ring plane */
        int oy = (r * isin1024(ang)) >> 10;
        int ox = (r * icos1024(ang) * icos1024(75 * ANG_UNIT)) >> 20;
        int oz = (r * icos1024(ang) * isin1024(75 * ANG_UNIT)) >> 20;
        int sx, sy, vz;
        int vis = project_3d(st, ux + ox, uy + oy, uz + oz, 0, 0, &vz, &sx, &sy, 0);
        if (vis && prev_vis) {
            int is_front = (((pvz + vz) >> 1) < uvz);
            if (is_front == front_pass) {
                vp_line_a(px, py, sx, sy, 0x8adce8u, 75);
            }
        }
        prev_vis = vis;
        px = sx; py = sy; pvz = vz;
    }
}

/* ---- Build & Depth-Sort 3D Scene Queue ---- */
static void draw_3d_bodies(PlanetariumState *st) {
    int n = 0;
    project_3d(st, 0, 0, 0, &st->sun_vx, &st->sun_vy, &st->sun_vz, 0, 0, 0);

    for (int i = 0; i < NUM_BODIES; ++i) {
        st->body_vis[i] = 0;
        int vx, vy, vz, sx, sy, sc;
        if (!project_3d(st, st->body_wx[i], st->body_wy[i], st->body_wz[i],
                        &vx, &vy, &vz, &sx, &sy, &sc)) {
            continue;
        }
        int sr = (BODIES[i].base_r * sc) >> 10;
        if (sr < 2) sr = 2;
        st->body_sx[i] = sx;
        st->body_sy[i] = sy;
        st->body_sr[i] = sr;
        st->body_vz[i] = vz;
        st->body_vis[i] = 1;

        RenderItem *it = &st->queue[n++];
        it->kind = (i == 0) ? OBJ_SUN : OBJ_PLANET;
        it->id = i;
        it->wx = st->body_wx[i]; it->wy = st->body_wy[i]; it->wz = st->body_wz[i];
        it->vx = vx; it->vy = vy; it->vz = vz;
        it->sx = sx; it->sy = sy; it->sr = sr;
        it->scale_1024 = sc;
    }

    /* Earth's Moon */
    {
        int vx, vy, vz, sx, sy, sc;
        if (project_3d(st, st->moon_wx, st->moon_wy, st->moon_wz,
                       &vx, &vy, &vz, &sx, &sy, &sc)) {
            int sr = (2 * sc) >> 10;
            if (sr < 1) sr = 1;
            RenderItem *it = &st->queue[n++];
            it->kind = OBJ_MOON;
            it->id = 9;
            it->wx = st->moon_wx; it->wy = st->moon_wy; it->wz = st->moon_wz;
            it->vx = vx; it->vy = vy; it->vz = vz;
            it->sx = sx; it->sy = sy; it->sr = sr;
            it->scale_1024 = sc;
        }
    }

    /* 120-Rock Asteroid Belt */
    if (st->show_belt) {
        for (int i = 0; i < NUM_ASTEROIDS; ++i) {
            const Asteroid *a = &st->belt[i];
            long long delta = (st->sim_time_fp * (long long)ANG_FULL) /
                              ((long long)a->period_days * 256LL);
            int ang = (int)(((long long)a->init_ang_fp + delta) % (long long)ANG_FULL);
            int wx = (a->orbit_r * icos1024(ang)) >> 10;
            int wz = (a->orbit_r * isin1024(ang)) >> 10;
            int wy = a->y_off;

            int vx, vy, vz, sx, sy, sc;
            if (!project_3d(st, wx, wy, wz, &vx, &vy, &vz, &sx, &sy, &sc)) continue;
            if (sx < VP_X - 3 || sx >= VP_X + VP_W + 3 || sy < VP_Y - 3 || sy >= VP_Y + VP_H + 3)
                continue;

            RenderItem *it = &st->queue[n++];
            it->kind = OBJ_ASTEROID;
            it->id = i;
            it->wx = wx; it->wy = wy; it->wz = wz;
            it->vx = vx; it->vy = vy; it->vz = vz;
            it->sx = sx; it->sy = sy; it->sr = a->big ? 2 : 1;
            it->scale_1024 = sc;
        }
    }

    st->queue_len = n;

    /* Insertion sort back-to-front (largest vz drawn first) */
    for (int i = 1; i < n; ++i) {
        RenderItem key;
        vu_memcpy(&key, &st->queue[i], sizeof(RenderItem));
        int j = i - 1;
        while (j >= 0 && st->queue[j].vz < key.vz) {
            vu_memcpy(&st->queue[j + 1], &st->queue[j], sizeof(RenderItem));
            --j;
        }
        vu_memcpy(&st->queue[j + 1], &key, sizeof(RenderItem));
    }

    /* Draw sorted 3D items */
    for (int i = 0; i < n; ++i) {
        const RenderItem *it = &st->queue[i];
        if (it->kind == OBJ_SUN) {
            draw_sun(st, it->sx, it->sy, it->sr);
        } else if (it->kind == OBJ_ASTEROID) {
            const Asteroid *a = &st->belt[it->id];
            int alpha = ag_clamp(205 - it->vz / 4, 85, 235);
            vp_px_a(it->sx, it->sy, a->color, alpha);
            if (a->big || it->scale_1024 > 1400) {
                vp_px_a(it->sx + 1, it->sy, ag_blend(a->color, 0x201c18u, 110), alpha);
                if (a->big && it->scale_1024 > 1300) {
                    vp_px_a(it->sx, it->sy + 1, ag_blend(a->color, 0x201c18u, 130), alpha);
                }
            }
        } else {
            /* Compute normalized view-space light vector toward Sun */
            int lx = st->sun_vx - it->vx;
            int ly = st->sun_vy - it->vy;
            int lz = st->sun_vz - it->vz;
            unsigned len2 = (unsigned)(lx * lx + ly * ly + lz * lz);
            int len = (int)ag_isqrt(len2);
            if (len < 1) len = 1;
            lx = (lx * 256) / len;
            ly = (ly * 256) / len;
            lz = (lz * 256) / len;

            int rot = (it->id < NUM_BODIES) ? (st->tick * BODIES[it->id].spin_rate) / 2 : st->tick;

            /* Back ring half behind planet */
            if (it->kind == OBJ_PLANET && it->id == 6) {
                draw_saturn_rings_half(st, it->wx, it->wy, it->wz, it->vz, it->scale_1024, 0);
            } else if (it->kind == OBJ_PLANET && it->id == 7) {
                draw_uranus_ring(st, it->wx, it->wy, it->wz, it->vz, 0);
            }

            /* 3D shaded sphere */
            draw_lit_sphere(it->sx, it->sy, it->sr, it->id, rot, lx, ly, lz, 1);

            /* Front ring half in front of planet */
            if (it->kind == OBJ_PLANET && it->id == 6) {
                draw_saturn_rings_half(st, it->wx, it->wy, it->wz, it->vz, it->scale_1024, 1);
            } else if (it->kind == OBJ_PLANET && it->id == 7) {
                draw_uranus_ring(st, it->wx, it->wy, it->wz, it->vz, 1);
            }
        }
    }
}

/* ---- Reticle & Planet Labels ---- */
static void draw_overlays(const PlanetariumState *st) {
    /* Selected target corner reticle */
    int sel = st->selected;
    if (sel >= 0 && sel < NUM_BODIES && st->body_vis[sel]) {
        int sx = st->body_sx[sel];
        int sy = st->body_sy[sel];
        int pulse = (ag_sin256((st->tick * 7) % 360) > 0) ? 1 : 0;
        int rr = st->body_sr[sel] + (sel == 6 ? 12 : 6) + pulse;
        if (rr < 10) rr = 10;
        int br = ag_min(6, rr / 2 + 2);
        unsigned col = BODIES[sel].accent;

        /* Top-left */
        vp_line_a(sx - rr, sy - rr, sx - rr + br, sy - rr, col, 225);
        vp_line_a(sx - rr, sy - rr, sx - rr, sy - rr + br, col, 225);
        /* Top-right */
        vp_line_a(sx + rr, sy - rr, sx + rr - br, sy - rr, col, 225);
        vp_line_a(sx + rr, sy - rr, sx + rr, sy - rr + br, col, 225);
        /* Bottom-left */
        vp_line_a(sx - rr, sy + rr, sx - rr + br, sy + rr, col, 225);
        vp_line_a(sx - rr, sy + rr, sx - rr, sy + rr - br, col, 225);
        /* Bottom-right */
        vp_line_a(sx + rr, sy + rr, sx + rr - br, sy + rr, col, 225);
        vp_line_a(sx + rr, sy + rr, sx + rr, sy + rr - br, col, 225);
    }

    /* Planet Labels */
    if (st->show_labels) {
        for (int i = 0; i < NUM_BODIES; ++i) {
            if (!st->body_vis[i]) continue;
            int sx = st->body_sx[i];
            int sy = st->body_sy[i];
            if (sx < VP_X + 6 || sx >= VP_X + VP_W - 6 || sy < VP_Y + 6 || sy >= VP_Y + VP_H - 12)
                continue;
            const char *nm = BODIES[i].name;
            int lw = ag_slen(nm) * 6;
            int lx = ag_clamp(sx - lw / 2, VP_X + 3, VP_X + VP_W - lw - 3);
            int ly = sy + st->body_sr[i] + (i == 6 ? 9 : 5);
            if (ly > VP_Y + VP_H - 10) ly = sy - st->body_sr[i] - 11;
            unsigned col = (i == sel) ? 0xffffffu : ag_blend(0xb8cae6u, BODIES[i].accent, 95);
            vp_text_shadow(lx, ly, nm, col);
        }
        /* Label Earth's Moon when close up or Earth selected */
        if (st->selected == 3 || st->zoom_pct >= 145) {
            int msx, msy;
            if (project_3d(st, st->moon_wx, st->moon_wy, st->moon_wz, 0, 0, 0, &msx, &msy, 0)) {
                if (msx >= VP_X + 8 && msx < VP_X + VP_W - 28 &&
                    msy >= VP_Y + 8 && msy < VP_Y + VP_H - 10) {
                    vp_text_shadow(msx + 5, msy - 3, "MOON", 0x9fb4d4u);
                }
            }
        }
    }

    /* Subtle top-left viewport telemetry HUD */
    char hud[64];
    sbuf_clear(hud);
    sbuf_cat(hud, sizeof(hud), "DAY ");
    sbuf_cat_int(hud, sizeof(hud), (long)(st->sim_time_fp >> 8));
    sbuf_cat(hud, sizeof(hud), "  TILT ");
    sbuf_cat_int(hud, sizeof(hud), st->cam_tilt);
    sbuf_cat(hud, sizeof(hud), "d  YAW ");
    sbuf_cat_int(hud, sizeof(hud), st->cam_yaw);
    sbuf_cat(hud, sizeof(hud), "d  ");
    sbuf_cat_int(hud, sizeof(hud), st->zoom_pct);
    sbuf_cat(hud, sizeof(hud), "%");
    ag_rect_a(VP_X + 4, VP_Y + 4, ag_slen(hud) * 6 + 8, 13, 0x090d17u, 175);
    vp_text_shadow(VP_X + 8, VP_Y + 7, hud, 0x9cb4d8u);
}

/* ---- Mini Planet Preview in Right Inspector Header ---- */
static void draw_inspector_preview(const PlanetariumState *st, int cx, int cy) {
    ag_fill_circle(cx, cy, 11, 0x080c16u);
    ag_circle(cx, cy, 11, AG_BORDER);
    int id = st->selected;
    if (id == 0) {
        ag_fill_circle(cx, cy, 9, 0xd96b18u);
        ag_fill_circle(cx, cy, 7, 0xffc845u);
        ag_fill_circle(cx - 1, cy - 1, 4, 0xfff8d8u);
    } else {
        if (id == 6) {
            /* Back tilted ring arc */
            for (int d = -12; d <= 12; ++d) {
                int rx = cx + d;
                int ry = cy - d / 3 - 1;
                if (ag_abs(d) > 4) ag_px_a(rx, ry, 0xd8c090u, 190);
            }
        }
        draw_lit_sphere(cx, cy, 7, id, st->tick * 2, -165, -135, -145, 0);
        if (id == 6) {
            /* Front tilted ring arc */
            for (int d = -12; d <= 12; ++d) {
                int rx = cx + d;
                int ry = cy - d / 3 + 2;
                ag_px_a(rx, ry, 0xf2e2b8u, 220);
                ag_px_a(rx, ry + 1, 0xcab082u, 150);
            }
        }
    }
}

/* ---- Snapshot BMP Export (with auto-numbering fallback on EEXIST) ---- */
static long save_snapshot_interactive(PlanetariumState *st) {
    char path[64];
    sbuf_clear(path);
    sbuf_cat(path, sizeof(path), "/home/user/planetarium.bmp");
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int idx = 1; idx <= 99; ++idx) {
            sbuf_clear(path);
            sbuf_cat(path, sizeof(path), "/home/user/planetarium-");
            sbuf_cat_int(path, sizeof(path), idx);
            sbuf_cat(path, sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    sbuf_clear(st->status_msg);
    if (rc >= 0) {
        sbuf_cat(st->status_msg, sizeof(st->status_msg), "Saved ");
        sbuf_cat(st->status_msg, sizeof(st->status_msg), path);
        st->snap_flash = 55;
    } else {
        sbuf_cat(st->status_msg, sizeof(st->status_msg), "Snapshot failed (err ");
        sbuf_cat_int(st->status_msg, sizeof(st->status_msg), -rc);
        sbuf_cat(st->status_msg, sizeof(st->status_msg), ")");
    }
    st->msg_timer = 120;
    return rc;
}

/* ---- Right Inspector Panel & Controls ---- */
static void draw_fact_row(int y, const char *label, const char *val, unsigned val_col) {
    ag_text(RP_IX, y, label, AG_MUTED);
    int vw = ag_slen(val) * 6;
    int vx = RP_IX + RP_IW - vw;
    if (vx < RP_IX + 64) vx = RP_IX + 64;
    ag_text_clip(vx, y, RP_IX + RP_IW - vx + 2, val, val_col);
}

static int draw_ui_and_handle_clicks(PlanetariumState *st, int clicked, int mx, int my) {
    int want_snap = 0;

    /* 1. Top Studio Bar */
    char badge[24];
    sbuf_clear(badge);
    if (st->snap_flash > 0) {
        sbuf_cat(badge, sizeof(badge), "SAVED BMP");
    } else if (st->paused) {
        sbuf_cat(badge, sizeof(badge), "PAUSED");
    } else {
        sbuf_cat(badge, sizeof(badge), "WARP ");
        sbuf_cat_int(badge, sizeof(badge), st->time_warp);
    }
    ag_topbar("PLANETARIUM", "3D Solar System & Star Atlas", badge);

    /* 2. Planet Selector Strip (0..8) under viewport */
    for (int i = 0; i < NUM_BODIES; ++i) {
        int bx = PBAR_X + i * PBAR_STEP;
        if (ag_button(bx, PBAR_Y, PBAR_BTN_W, PBAR_BTN_H, BODIES[i].short_btn,
                      st->selected == i, BODIES[i].accent, clicked, mx, my)) {
            st->selected = i;
            sbuf_clear(st->status_msg);
            sbuf_cat(st->status_msg, sizeof(st->status_msg), "Focused ");
            sbuf_cat(st->status_msg, sizeof(st->status_msg), BODIES[i].name);
            st->msg_timer = 80;
        }
    }

    /* 3. Viewport Planet Picking */
    if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        int best = -1;
        int best_d2 = 1 << 30;
        int best_in_disk = 0;
        int best_vz = 1 << 30;
        for (int i = 0; i < NUM_BODIES; ++i) {
            if (!st->body_vis[i]) continue;
            int dx = mx - st->body_sx[i];
            int dy = my - st->body_sy[i];
            int d2 = dx * dx + dy * dy;
            int sr = st->body_sr[i];
            int hit_r = ag_max(sr + 7, 11);
            if (d2 <= hit_r * hit_r) {
                int in_disk = (d2 <= sr * sr);
                if (best < 0 ||
                    (in_disk && !best_in_disk) ||
                    (in_disk && best_in_disk && st->body_vz[i] < best_vz) ||
                    (!in_disk && !best_in_disk && d2 < best_d2)) {
                    best = i;
                    best_d2 = d2;
                    best_in_disk = in_disk;
                    best_vz = st->body_vz[i];
                }
            }
        }
        if (best >= 0) {
            st->selected = best;
            sbuf_clear(st->status_msg);
            sbuf_cat(st->status_msg, sizeof(st->status_msg), "Inspecting ");
            sbuf_cat(st->status_msg, sizeof(st->status_msg), BODIES[best].name);
            st->msg_timer = 80;
        }
    }

    /* 4. Right Inspector & Controls Panel */
    ag_panel(RP_X, RP_Y, RP_W, RP_H, AG_PANEL, AG_BORDER);

    /* Selected Body Header */
    const BodyInfo *b = &BODIES[st->selected];
    ag_rect(RP_X + 1, RP_Y + 1, RP_W - 2, 31, AG_PANEL2);
    ag_rect(RP_X + 1, RP_Y + 1, RP_W - 2, 2, b->accent);
    draw_inspector_preview(st, RP_X + 18, RP_Y + 17);
    ag_text(RP_X + 35, RP_Y + 7, b->name, 0xffffffu);
    ag_text_clip(RP_X + 35, RP_Y + 19, 130, b->type_str, b->accent);

    char key_tag[8];
    sbuf_clear(key_tag);
    sbuf_cat(key_tag, sizeof(key_tag), "[");
    sbuf_cat_int(key_tag, sizeof(key_tag), st->selected);
    sbuf_cat(key_tag, sizeof(key_tag), "]");
    ag_panel(RP_X + RP_W - 29, RP_Y + 7, 23, 15, AG_WELL, AG_BORDER);
    ag_text(RP_X + RP_W - 26, RP_Y + 11, key_tag, AG_ACCENT);

    ag_rect(RP_X + 1, RP_Y + 32, RP_W - 2, 1, AG_BORDER);

    /* Real Astronomical Facts Table */
    draw_fact_row(RP_Y + 38, "Diameter", b->diameter_str, AG_TEXT);
    draw_fact_row(RP_Y + 51, "Orbit Per.", b->period_str, AG_TEXT);
    draw_fact_row(RP_Y + 64, "Distance", b->dist_str, AG_TEXT);
    draw_fact_row(RP_Y + 77, "Moons", b->moons_str, AG_TEXT);
    draw_fact_row(RP_Y + 90, "Surf. Temp", b->temp_str, AG_TEXT);

    char ang_str[24];
    sbuf_clear(ang_str);
    sbuf_cat_angle(ang_str, sizeof(ang_str), st->body_ang_fp[st->selected]);
    draw_fact_row(RP_Y + 103, st->selected == 0 ? "Axial Rot." : "Orb. Angle", ang_str, AG_ACCENT);
    draw_fact_row(RP_Y + 116, "Orb. Speed", b->speed_str, AG_TEXT);

    ag_rect(RP_IX, RP_Y + 128, RP_IW, 1, AG_BORDER);
    ag_text_clip(RP_IX, RP_Y + 132, RP_IW, b->fact_str, 0x9ec0e8u);

    ag_rect(RP_X + 1, RP_Y + 143, RP_W - 2, 1, AG_BORDER);

    /* Sliders: Time Warp (0..100), Camera Tilt (0..85 deg), Zoom (30..220%) */
    ag_slider(RP_IX, RP_Y + 148, RP_IW, 17, "Time Warp", &st->time_warp, 0, 100, clicked, mx, my);
    ag_slider(RP_IX, RP_Y + 169, RP_IW, 17, "Tilt (deg)", &st->cam_tilt, 0, 85, clicked, mx, my);
    ag_slider(RP_IX, RP_Y + 190, RP_IW, 17, "Zoom (%)", &st->zoom_pct, 30, 220, clicked, mx, my);

    ag_rect(RP_X + 1, RP_Y + 211, RP_W - 2, 1, AG_BORDER);

    /* Toggle & Action Buttons (2 x 3 grid) */
    int bw = 91, bh = 20;
    int col0 = RP_IX;
    int col1 = RP_IX + 97;

    if (ag_button(col0, RP_Y + 216, bw, bh, "Orbits [O]", st->show_orbits,
                  AG_ACCENT, clicked, mx, my)) {
        st->show_orbits = !st->show_orbits;
    }
    if (ag_button(col1, RP_Y + 216, bw, bh, "Labels [L]", st->show_labels,
                  AG_ACCENT, clicked, mx, my)) {
        st->show_labels = !st->show_labels;
    }
    if (ag_button(col0, RP_Y + 240, bw, bh, "Belt [B]", st->show_belt,
                  AG_WARN, clicked, mx, my)) {
        st->show_belt = !st->show_belt;
    }
    if (ag_button(col1, RP_Y + 240, bw, bh, "Follow [F]", st->cam_follow,
                  AG_ACCENT2, clicked, mx, my)) {
        st->cam_follow = !st->cam_follow;
    }
    if (ag_button(col0, RP_Y + 264, bw, bh, st->paused ? "Play [Sp]" : "Pause [Sp]",
                  st->paused, AG_WARN, clicked, mx, my)) {
        st->paused = !st->paused;
    }
    if (ag_button(col1, RP_Y + 264, bw, bh, "Snap [S]", st->snap_flash > 0,
                  AG_OK, clicked, mx, my)) {
        want_snap = 1;
    }

    /* Bottom Utility Bar: Yaw Left, Reset, Yaw Right, Star Atlas Map */
    int uy = RP_Y + 288;
    if (ag_button(RP_IX, uy, 45, 17, "<Yaw", 0, AG_ACCENT, clicked, mx, my)) {
        st->cam_yaw = (st->cam_yaw + 345) % 360;
    }
    if (ag_button(RP_IX + 49, uy, 48, 17, "Reset", 0, AG_ACCENT, clicked, mx, my)) {
        reset_camera(st);
        sbuf_clear(st->status_msg);
        sbuf_cat(st->status_msg, sizeof(st->status_msg), "Camera reset");
        st->msg_timer = 70;
    }
    if (ag_button(RP_IX + 101, uy, 45, 17, "Yaw>", 0, AG_ACCENT, clicked, mx, my)) {
        st->cam_yaw = (st->cam_yaw + 15) % 360;
    }
    if (ag_button(RP_IX + 150, uy, 38, 17, "Map", st->show_atlas, AG_ACCENT2, clicked, mx, my)) {
        st->show_atlas = !st->show_atlas;
    }

    /* 5. Bottom Status Bar */
    const char *left_hint = (st->msg_timer > 0 && st->status_msg[0])
        ? st->status_msg
        : "Click planet | 0-8 Focus | Spc Pause | +/- Zoom | [/] Yaw | S Snap | Q Quit";
    char right_stat[32];
    sbuf_clear(right_stat);
    sbuf_cat(right_stat, sizeof(right_stat), b->name);
    sbuf_cat(right_stat, sizeof(right_stat), " ");
    sbuf_cat_int(right_stat, sizeof(right_stat), st->zoom_pct);
    sbuf_cat(right_stat, sizeof(right_stat), "%");
    ag_statusbar(left_hint, right_stat);

    return want_snap;
}

/* ---- Full Frame Render ---- */
static int render_frame(PlanetariumState *st, int clicked, int mx, int my) {
    ag_clear(AG_BG);

    /* Viewport outer frame and deep-space backdrop */
    ag_frame(VP_BOX_X, VP_BOX_Y, VP_BOX_W, VP_BOX_H, AG_BORDER);
    blit_space_bg();

    /* 3D Solar System & Star Atlas layers */
    draw_stars_and_atlas(st);
    draw_orbits(st);
    draw_3d_bodies(st);
    draw_overlays(st);

    /* Studio Chrome & Inspector Controls */
    return draw_ui_and_handle_clicks(st, clicked, mx, my);
}

/* ---- CLI Help & Offscreen Self-Test ---- */
static void print_usage(void) {
    vibe_print("Planetarium - Interactive 3D Solar System & Star Atlas for VibeOS\n");
    vibe_print("Usage: planetarium [--help | --self-test]\n");
    vibe_print("  --help       Show this usage guide\n");
    vibe_print("  --self-test  Step 100 ticks offscreen, save /home/user/planetarium-test.bmp\n");
    vibe_print("Controls:\n");
    vibe_print("  Click        Select planet in viewport or adjust Inspector sliders/toggles\n");
    vibe_print("  0..8         Focus Sun (0) through Neptune (8)\n");
    vibe_print("  Space        Pause / Resume orbital simulation\n");
    vibe_print("  O / L / B    Toggle Orbits / Planet Labels / Asteroid Belt\n");
    vibe_print("  F / M        Toggle Follow Camera / Star Atlas Constellations\n");
    vibe_print("  + / -        Zoom in / out    [ / ]  Rotate camera yaw\n");
    vibe_print("  , / .        Camera tilt      R      Reset camera\n");
    vibe_print("  S            Save BMP snapshot to /home/user/planetarium.bmp\n");
    vibe_print("  Q / Esc      Quit\n");
}

static int run_self_test(void) {
    ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
    ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
    vp_bg_cache = (unsigned *)vibe_alloc(VP_W * VP_H * 4u);
    if (!ag_fb || !ag_io_scratch || !vp_bg_cache) {
        vibe_print("planetarium: alloc failed\n");
        return 1;
    }

    init_space_bg();
    state_init(&g_state);
    g_state.selected = 6; /* Showcase Saturn + rings in inspector during self-test */

    int init_earth_ang = g_state.body_ang_fp[3];
    for (int t = 0; t < 100; ++t) {
        sim_step(&g_state);
    }

    /* Verify simulation advanced and offscreen render produces rich non-uniform image */
    if (g_state.body_ang_fp[3] == init_earth_ang) {
        vibe_print("planetarium: orbital tick error\n");
        return 1;
    }

    render_frame(&g_state, 0, -1, -1);

    unsigned first_px = ag_fb[VP_Y * AG_W + VP_X];
    int varied = 0;
    for (int i = 0; i < AG_W * AG_H; i += 17) {
        if (ag_fb[i] != first_px) {
            varied = 1;
            break;
        }
    }
    if (!varied) {
        vibe_print("planetarium: empty render\n");
        return 1;
    }

    long rc = ag_save_bmp_region("/home/user/planetarium-test.bmp", 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("planetarium: save failed\n");
        return 1;
    }

    vibe_print("planetarium: OK\n");
    return 0;
}

/* ---- Interactive Main Entry ---- */
int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return run_self_test();
        }
        vibe_print("planetarium: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("planetarium: failed to initialize 640x360 canvas\n");
        return 1;
    }
    vp_bg_cache = (unsigned *)vibe_alloc(VP_W * VP_H * 4u);
    init_space_bg();
    state_init(&g_state);

    for (;;) {
        int quit = 0;
        int take_snap = 0;

        /* Drain queued keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (k == 'q' || k == 'Q' || k == 27) { quit = 1; break; }
            if (k >= '0' && k <= '8') {
                g_state.selected = (int)(k - '0');
                sbuf_clear(g_state.status_msg);
                sbuf_cat(g_state.status_msg, sizeof(g_state.status_msg), "Focused ");
                sbuf_cat(g_state.status_msg, sizeof(g_state.status_msg), BODIES[g_state.selected].name);
                g_state.msg_timer = 80;
            } else if (k == ' ') {
                g_state.paused = !g_state.paused;
            } else if (k == 'o' || k == 'O') {
                g_state.show_orbits = !g_state.show_orbits;
            } else if (k == 'l' || k == 'L') {
                g_state.show_labels = !g_state.show_labels;
            } else if (k == 'b' || k == 'B') {
                g_state.show_belt = !g_state.show_belt;
            } else if (k == 'f' || k == 'F') {
                g_state.cam_follow = !g_state.cam_follow;
            } else if (k == 'm' || k == 'M') {
                g_state.show_atlas = !g_state.show_atlas;
            } else if (k == 's' || k == 'S') {
                take_snap = 1;
            } else if (k == '+' || k == '=') {
                g_state.zoom_pct = ag_clamp(g_state.zoom_pct + 15, 30, 220);
            } else if (k == '-' || k == '_') {
                g_state.zoom_pct = ag_clamp(g_state.zoom_pct - 15, 30, 220);
            } else if (k == '[') {
                g_state.cam_yaw = (g_state.cam_yaw + 350) % 360;
            } else if (k == ']') {
                g_state.cam_yaw = (g_state.cam_yaw + 10) % 360;
            } else if (k == ',') {
                g_state.cam_tilt = ag_clamp(g_state.cam_tilt - 5, 0, 85);
            } else if (k == '.') {
                g_state.cam_tilt = ag_clamp(g_state.cam_tilt + 5, 0, 85);
            } else if (k == 'r' || k == 'R') {
                reset_camera(&g_state);
            }
        }
        if (quit) break;

        /* Poll click event */
        long clk = vibe_click();
        if (clk < 0) break;
        int clicked = (clk > 0) ? 1 : 0;
        int mx = -1, my = -1;
        if (clicked) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            mx = (int)rx;
            my = (int)ry;
        }

        sim_step(&g_state);
        if (render_frame(&g_state, clicked, mx, my)) {
            take_snap = 1;
        }
        if (take_snap) {
            save_snapshot_interactive(&g_state);
            render_frame(&g_state, 0, -1, -1);
        }

        if (ag_present() < 0) break;
        if (vibe_sleep(20) < 0) break;
    }

    return 0;
}
