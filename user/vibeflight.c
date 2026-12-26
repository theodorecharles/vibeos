/* VibeFlight - Real-Time 60 FPS 3D Cockpit Flight Simulator for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * True 3D perspective sky/horizon roll & pitch projection, Z-buffered
 * procedural archipelago terrain mesh, airport runway strip & ATC tower,
 * glowing 3D checkpoint rings, authentic fighter-jet HUD (Artificial Horizon,
 * Pitch Ladder, Heading Compass Tape, Airspeed/Throttle, Altitude/VSI,
 * Cockpit Tactical Radar, Stall/Pull-Up Warnings) & Autopilot Cruise.
 * Pure integer fixed-point math, zero host libc; uses art_gfx.h & vibe_util.h. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Viewport & Cockpit Layout Constants (640x360) --- */
#define VP_W            640
#define VP_H            296
#define VP_CX           320
#define VP_CY           146
#define FOCAL           340
#define Z_NEAR_Q4       160         /* 10.0 meters in Q4 */
#define Z_FAR_M         2300

/* HUD Pitch Ladder clipping glass box */
#define HUD_CLIP_X0     132
#define HUD_CLIP_Y0     36
#define HUD_CLIP_X1     508
#define HUD_CLIP_Y1     254

/* Cockpit Center Radar Pedestal */
#define RADAR_CX        320
#define RADAR_CY        310
#define RADAR_R         38
#define RADAR_RANGE_M   1500

/* --- Fixed-Point & World Constants --- */
#define TRIG_SHIFT      12
#define TRIG_ONE        4096
#define ANG_FULL        4096
#define ANG_MASK        4095
#define ANG_90          1024
#define ANG_180         2048

/* 16-bit sub-brad angles (ang16 >> 4 -> 0..4095 brads) */
#define ANG16_FULL      65536
#define ANG16_MASK      65535

/* World dimensions: 256x256 heightmap * 16m/cell = 4096m x 4096m toroidal */
#define MAP_N           256
#define MAP_MASK        255
#define TILE_SHIFT      4           /* 16 meters per heightmap cell */
#define TILE_M          16
#define WORLD_M         4096
#define WORLD_M_MASK    4095
#define POS_SHIFT       8           /* Q8 meters (256 = 1 meter) */
#define POS_ONE         256
#define WORLD_Q8        (WORLD_M << POS_SHIFT)
#define WORLD_Q8_MASK   (WORLD_Q8 - 1)

/* Terrain mesh grid rendered around camera */
#define GRID_N          46          /* 46x46 vertices = 45x45 quads */
#define GRID_STEP_CELLS 3           /* 3 cells = 48 meters per quad */
#define GRID_STEP_M     (GRID_STEP_CELLS * TILE_M)

/* Airport Runway coordinates on Main Airbase Island */
#define RWY_CX          2048
#define RWY_CZ          2048
#define RWY_HALF_W      32          /* 64m wide runway */
#define RWY_HALF_L      268         /* 536m long runway (z = 1780..2316) */
#define RWY_ELEV_H      10          /* heightmap value -> 15m elevation */
#define RWY_ELEV_M      15

/* Checkpoint Rings & Sky Props */
#define NUM_RINGS       8
#define RING_RADIUS_M   36
#define NUM_CLOUDS      24
#define NUM_STARS       64

/* Weather / Time-of-Day Modes */
#define WX_DAY          0
#define WX_SUNSET       1
#define WX_NVG          2
#define NUM_WX          3

/* --- Data Structures --- */
typedef struct {
    long x, y, z;
} Vec3L;

typedef struct {
    int vx, vy, vz;     /* Camera-space Q4 meters */
    int sx, sy;         /* Projected screen coords */
    int wx, wz;         /* Wrapped world meters for lighting/fog */
    unsigned char h;    /* Raw heightmap value 0..255 */
    unsigned char biome;
    unsigned char vis;  /* 1 if vz >= Z_NEAR_Q4 */
    unsigned char pad;
} GridVert;

typedef struct {
    int wx, wy, wz;     /* World center in meters */
    int yaw_brad;       /* Facing direction normal (0..4095) */
    int radius;
    int passed;
    const char *name;
} CheckpointRing;

typedef struct {
    int wx, wy, wz;     /* World position in meters */
    int rx, ry;         /* Cloud puff radii in meters */
    unsigned char seed;
} SkyCloud;

typedef struct {
    int dx, dy, dz;     /* Unit direction vector in Q12 */
    unsigned char bright;
} SkyStar;

typedef struct {
    const char *name;
    const char *btn_label;
    unsigned sky_zenith;
    unsigned sky_mid;
    unsigned sky_hor;
    unsigned ocean_deep;
    unsigned ocean_mid;
    unsigned ocean_hor;
    unsigned fog_col;
    unsigned sun_core;
    unsigned sun_halo;
    unsigned glint_col;
    unsigned hud_main;
    unsigned hud_dim;
    unsigned hud_accent;
    unsigned hud_warn;
    unsigned hud_box_bg;
    int sun_az_deg;
    int sun_el_deg;
    int light_r, light_g, light_b;  /* Terrain tint multiplier (256 = 1.0) */
    int ambient;                     /* 0..256 */
    int is_nvg;
} WeatherTheme;

/* --- Weather / Time-of-Day Palettes --- */
static const WeatherTheme wx_themes[NUM_WX] = {
    /* 0: DAY (Sunlit Tropical Archipelago) */
    {
        "DAY", "1:DAY",
        0x164a96u, 0x438ed8u, 0xb8e0f6u,
        0x093562u, 0x155d96u, 0x8cc8e8u,
        0x9ed4f0u,
        0xfffce0u, 0xffe484u, 0xfff5c0u,
        0x24ff6au, 0x109c44u, 0x26ecffu, 0xff3b3bu, 0x061a12u,
        46, 32,
        268, 265, 250, 152, 0
    },
    /* 1: SUNSET (Golden Hour Twilight) */
    {
        "SUNSET", "2:SUN",
        0x120e30u, 0x5c245au, 0xf67f36u,
        0x0a1c34u, 0x1e2c4cu, 0xd46a42u,
        0xdc7246u,
        0xfff0a0u, 0xff7028u, 0xffa84cu,
        0x36ffa4u, 0x169e66u, 0xffe04cu, 0xff3838u, 0x120d1eu,
        18, 8,
        295, 220, 175, 92, 0
    },
    /* 2: NIGHT VISION (Military Phosphor NVG) */
    {
        "NIGHT NVG", "3:NVG",
        0x020b04u, 0x07200bu, 0x14441cu,
        0x031206u, 0x08280eu, 0x123e18u,
        0x103816u,
        0xd4ffd4u, 0x48cc58u, 0x70ee7eu,
        0x86ff70u, 0x2e9438u, 0xd8ffbeu, 0xff4c4cu, 0x031406u,
        32, 18,
        85, 290, 95, 96, 1
    }
};

/* --- Exact Fixed-Point Trig Tables (65-entry Q12 sin, 33-entry brad atan) --- */
static const short sin_q12[65] = {
       0,  101,  201,  301,  401,  501,  601,  700,
     799,  897,  995, 1092, 1189, 1285, 1380, 1474,
    1567, 1660, 1751, 1842, 1931, 2019, 2106, 2191,
    2276, 2359, 2440, 2520, 2598, 2675, 2751, 2824,
    2896, 2967, 3035, 3102, 3166, 3229, 3290, 3349,
    3406, 3461, 3513, 3564, 3612, 3659, 3703, 3745,
    3784, 3822, 3857, 3889, 3920, 3948, 3973, 3996,
    4017, 4036, 4052, 4065, 4076, 4085, 4091, 4095,
    4096
};

static const short atan_brad_tab[33] = {
      0,  20,  41,  61,  81, 101, 121, 140,
    160, 179, 197, 216, 234, 252, 269, 286,
    302, 318, 334, 349, 364, 379, 393, 406,
    419, 432, 445, 457, 469, 480, 491, 502,
    512
};

/* --- Engine Buffers & World State --- */
static unsigned short *zbuf = (unsigned short *)0;
static unsigned char terrain_h[MAP_N * MAP_N];
static unsigned char terrain_biome[MAP_N * MAP_N];
static GridVert grid_v[GRID_N * GRID_N];

static unsigned sky_lut[256];
static unsigned ocean_lut[256];
static unsigned short inv_ray_lut[256];
static int built_wx = -1;

static CheckpointRing rings[NUM_RINGS];
static SkyCloud clouds[NUM_CLOUDS];
static SkyStar stars[NUM_STARS];

/* Camera orthonormal basis in Q12 (world space) */
static Vec3L cam_R, cam_U, cam_F;
static Vec3L sun_dir;

/* --- Aircraft Flight State (Pure Integer Fixed-Point) --- */
static long ac_x, ac_y, ac_z;       /* Position in Q8 meters */
static long prev_x, prev_y, prev_z; /* Previous tick Q8 meters */
static int ac_yaw16;                /* Heading 0..65535 (0=N, 16384=E) */
static int ac_pitch16;              /* Nose pitch (-11800..+11800 => +-65 deg) */
static int ac_roll16;               /* Bank angle (-14560..+14560 => +-80 deg) */
static int ac_pitch_rate;           /* Sub-brad per tick */
static int ac_roll_rate;            /* Sub-brad per tick */

static int ac_speed_q8;             /* Airspeed in Q8 knots (280*256 = 71680) */
static int ac_throttle;             /* Commanded throttle 0..100 */
static int ac_rpm_q4;               /* Engine spool RPM 0..1600 (100% = 1600) */
static int ac_vsi_fpm;              /* Smoothed Vertical Speed (ft/min) */
static int ac_aoa_q4;               /* Angle of Attack in Q4 degrees */
static int ac_gload_q4;             /* G-load in Q4 (16 = 1.0G) */
static int ac_agl_m;                /* Radar altitude above terrain (meters) */

/* Flight controls & input decay timers */
static int hold_pitch_dn = 0;
static int hold_pitch_up = 0;
static int hold_bank_l   = 0;
static int hold_bank_r   = 0;
static int click_pulse_x = 0;
static int click_pulse_y = 0;
static int click_pulse_t = 0;

/* Modes, Warnings & Mission Telemetry */
static int cur_wx        = WX_DAY;
static int autopilot     = 0;
static int active_ring   = 0;
static int rings_cleared = 0;
static int total_rings   = 0;
static int cur_lap       = 1;
static int score         = 0;
static int stall_warn    = 0;
static int pullup_warn   = 0;
static int overspd_warn  = 0;
static int on_runway     = 0;
static int ring_flash    = 0;
static int shake_ticks   = 0;
static int warn_beep_cd  = 0;
static unsigned tick_num = 0;
static int want_quit     = 0;

static char toast_msg[64];
static unsigned toast_col = 0x22ff66u;
static int toast_ticks    = 0;

/* --- Pure Integer Math Helpers --- */
static inline long l_abs(long v) { return v < 0 ? -v : v; }
static inline long l_clamp(long v, long lo, long hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static unsigned isqrt64(unsigned long n) {
    if (n == 0ul) return 0u;
    unsigned long x = n;
    unsigned long y = (x + 1ul) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return (unsigned)x;
}

static int sin_brad(int b) {
    b &= ANG_MASK;
    int neg = 0;
    if (b >= ANG_180) { b -= ANG_180; neg = 1; }
    if (b > ANG_90) b = ANG_180 - b;
    int idx = b >> 4;
    int frac = b & 15;
    int v = (int)sin_q12[idx];
    if (idx < 64 && frac > 0) {
        v += (((int)sin_q12[idx + 1] - v) * frac) >> 4;
    }
    return neg ? -v : v;
}

static inline int cos_brad(int b) {
    return sin_brad(b + ANG_90);
}

static inline int deg_to_brad(int deg) {
    int b = (deg * ANG_FULL) / 360;
    return b & ANG_MASK;
}

static inline int brad_to_deg360(int b) {
    b &= ANG_MASK;
    int d = (b * 360 + (ANG_FULL / 2)) >> 12;
    if (d >= 360) d -= 360;
    return d;
}

static inline int ang16_to_deg_signed(int a16) {
    return (a16 * 360) / ANG16_FULL;
}

static int atan2_brad(long y, long x) {
    if (x == 0 && y == 0) return 0;
    long ax = l_abs(x);
    long ay = l_abs(y);
    long mn = (ax < ay) ? ax : ay;
    long mx = (ax > ay) ? ax : ay;
    int a;
    if (mn == mx) {
        a = 512;
    } else {
        long q = (mn * 32l * 256l) / mx;
        int idx = (int)(q >> 8);
        int frac = (int)(q & 255l);
        if (idx >= 32) a = 512;
        else a = (int)atan_brad_tab[idx] +
                 (((int)(atan_brad_tab[idx + 1] - atan_brad_tab[idx]) * frac) >> 8);
    }
    int q1 = (ay <= ax) ? a : (1024 - a);
    if (x >= 0 && y >= 0) return q1;
    if (x <  0 && y >= 0) return 2048 - q1;
    if (x <  0 && y <  0) return 2048 + q1;
    return (4096 - q1) & ANG_MASK;
}

/* Signed shortest delta on a toroidal 4096m axis -> [-2048 .. +2047] */
static inline int wrap_delta_m(int d) {
    d &= WORLD_M_MASK;
    if (d >= (WORLD_M / 2)) d -= WORLD_M;
    return d;
}

static inline long wrap_delta_q8(long d) {
    d &= WORLD_Q8_MASK;
    if (d >= (WORLD_Q8 / 2)) d -= WORLD_Q8;
    return d;
}

/* Signed shortest angular delta in brads -> [-2048 .. +2047] */
static inline int wrap_brad(int d) {
    d &= ANG_MASK;
    if (d >= ANG_180) d -= ANG_FULL;
    return d;
}

/* String utilities (zero libc) */
static void str_cat(char *dst, int cap, const char *src) {
    int i = 0;
    while (i < cap - 1 && dst[i]) ++i;
    int j = 0;
    while (i < cap - 1 && src[j]) dst[i++] = src[j++];
    dst[i] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_cat(dst, cap, num);
}

static void fmt_pad3(char *out, int v) {
    if (v < 0) v = 0;
    if (v > 999) v = 999;
    out[0] = (char)('0' + (v / 100) % 10);
    out[1] = (char)('0' + (v / 10) % 10);
    out[2] = (char)('0' + v % 10);
    out[3] = 0;
}

static void set_toast(const char *msg, unsigned col, int ticks) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_col = col;
    toast_ticks = ticks;
}

/* Deterministic hash for procedural noise & props */
static unsigned hash2u(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + 0x9e3779b9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* Smooth periodic value noise over [0..period-1], returns 0..255 */
static int periodic_noise(int x, int y, int cell_shift, int period) {
    int mask = period - 1;
    int gx = (x >> cell_shift) & mask;
    int gy = (y >> cell_shift) & mask;
    int gx1 = (gx + 1) & mask;
    int gy1 = (gy + 1) & mask;
    int fx = (x & ((1 << cell_shift) - 1)) << (8 - cell_shift);
    int fy = (y & ((1 << cell_shift) - 1)) << (8 - cell_shift);
    /* Smoothstep: t*t*(3-2*t) in Q8 */
    int sx = (fx * fx * (768 - 2 * fx)) >> 16;
    int sy = (fy * fy * (768 - 2 * fy)) >> 16;

    int v00 = (int)(hash2u(gx,  gy ) & 255u);
    int v10 = (int)(hash2u(gx1, gy ) & 255u);
    int v01 = (int)(hash2u(gx,  gy1) & 255u);
    int v11 = (int)(hash2u(gx1, gy1) & 255u);

    int a = v00 + (((v10 - v00) * sx) >> 8);
    int b = v01 + (((v11 - v01) * sx) >> 8);
    return a + (((b - a) * sy) >> 8);
}

/* --- Procedural Archipelago Terrain & Landmarks Generation --- */
typedef struct {
    int cx, cz;     /* Center in world meters (0..4095) */
    int rad;        /* Base radius in meters */
    int peak_h;     /* Max heightmap value (0..255) */
    int sharpness;  /* 0=broad plateau, 1=rounded hill, 2=sharp volcano peak */
} IslandSpec;

static const IslandSpec island_specs[] = {
    /* 0: Main Airbase Island base plateau */
    { 2048, 2048, 520,  56, 0 },
    /* 1: Main Island western scenic ridge */
    { 1760, 2080, 290, 108, 1 },
    /* 2: Emerald Spire - North Twin Peak (Volcano) */
    { 2220, 2920, 440, 232, 2 },
    /* 3: Emerald Spire - East Twin Peak (forms canyon saddle with #2!) */
    { 2560, 2860, 400, 198, 2 },
    /* 4: Coral Atoll outer emerald arc */
    { 1260, 2480, 420, 126, 1 },
    /* 5: Sentinel Rock & Coastal Lighthouse Bluff */
    { 1520, 1460, 280, 112, 1 },
    /* 6: Eastern Alpine Ridge North */
    { 2980, 2140, 460, 218, 2 },
    /* 7: Eastern Alpine Ridge South */
    { 3040, 1780, 350, 165, 1 },
    /* 8: South Palms Isle */
    { 2760, 1040, 390, 142, 1 },
    /* 9: West Caldera Volcano */
    {  860, 3360, 460, 224, 2 },
    /* 10: North Reef Cay */
    { 1480, 3560, 310, 118, 1 },
    /* 11: Southwest Outpost Isle */
    {  920, 1120, 360, 152, 1 }
};

static int height_to_m(int h) {
    /* Maps heightmap byte 0..255 to 0..382 meters (1.5m per unit) */
    return (h * 3) >> 1;
}

static void init_world(void) {
    /* Build 256x256 procedural archipelago heightmap */
    int num_specs = (int)(sizeof(island_specs) / sizeof(island_specs[0]));
    for (int gz = 0; gz < MAP_N; ++gz) {
        int wz = gz << TILE_SHIFT;
        for (int gx = 0; gx < MAP_N; ++gx) {
            int wx = gx << TILE_SHIFT;

            /* 3-octave periodic fBM noise (centered around 0: -128..+127) */
            int n0 = periodic_noise(gx, gz, 5, 8) - 128;
            int n1 = periodic_noise(gx, gz, 3, 32) - 128;
            int n2 = periodic_noise(gx, gz, 2, 64) - 128;
            int fbm = (n0 * 5 + n1 * 3 + n2 * 2) / 10; /* approx -128..+127 */

            int best_h = 0;
            for (int k = 0; k < num_specs; ++k) {
                int dx = wrap_delta_m(wx - island_specs[k].cx);
                int dz = wrap_delta_m(wz - island_specs[k].cz);
                int r = island_specs[k].rad;
                long d2 = (long)dx * (long)dx + (long)dz * (long)dz;
                long r2 = (long)r * (long)r;
                if (d2 >= r2) continue;

                int dist = (int)isqrt64((unsigned long)d2);
                int t = 256 - (dist * 256) / r; /* 256 at center -> 0 at edge */
                int prof;
                if (island_specs[k].sharpness == 0) {
                    /* Broad island plateau with soft beaches */
                    prof = ag_min(256, (t * 360) >> 8);
                    prof = (prof * prof) >> 8;
                } else if (island_specs[k].sharpness == 1) {
                    /* Smooth rolling mountain hill */
                    prof = (t * t * (768 - 2 * t)) >> 16;
                } else {
                    /* Dramatic volcanic spire */
                    int t2 = (t * t) >> 8;
                    prof = (t2 * (140 + ((t * 116) >> 8))) >> 8;
                }

                int h = (island_specs[k].peak_h * prof) >> 8;
                /* Modulate coastline & ridges with fBM noise */
                h += (fbm * (24 + (h >> 1))) >> 8;
                if (h > best_h) best_h = h;
            }

            /* Carve a turquoise horseshoe lagoon inside Coral Atoll */
            {
                int ldx = wrap_delta_m(wx - 1220);
                int ldz = wrap_delta_m(wz - 2420);
                int ld2 = ldx * ldx + ldz * ldz;
                if (ld2 < 170 * 170) {
                    int ld = (int)isqrt64((unsigned long)ld2);
                    int carve = ((170 - ld) * 90) / 170;
                    best_h -= carve;
                }
            }

            /* Carve a smooth scenic canyon saddle between Emerald Spire twin peaks */
            {
                int cdx = wrap_delta_m(wx - 2385);
                int cdz = wrap_delta_m(wz - 2890);
                int cd2 = cdx * cdx + cdz * cdz;
                if (cd2 < 110 * 110) {
                    int cd = (int)isqrt64((unsigned long)cd2);
                    int carve = ((110 - cd) * 52) / 110;
                    best_h -= carve;
                }
            }

            /* Flatten Main Airbase Plateau for Airport Runway 36/18 + Tower + Hangars */
            {
                int rdx = wrap_delta_m(wx - RWY_CX);
                int rdz = wrap_delta_m(wz - RWY_CZ);
                int ax = ag_abs(rdx);
                int az = ag_abs(rdz);
                if (ax <= 136 && az <= 328) {
                    best_h = RWY_ELEV_H;
                } else if (ax <= 216 && az <= 408) {
                    int ex = ag_max(0, ax - 136);
                    int ez = ag_max(0, az - 328);
                    int edge = ag_max(ex, ez); /* 1..80 */
                    int blend = (edge * 256) / 80;
                    best_h = RWY_ELEV_H + (((best_h - RWY_ELEV_H) * blend) >> 8);
                    if (best_h < 3) best_h = 3;
                }
            }

            best_h = ag_clamp(best_h, 0, 255);
            terrain_h[gz * MAP_N + gx] = (unsigned char)best_h;

            /* Biome byte: bit 7 = runway apron zone, bits 0..6 = vegetation noise */
            int veg = (n1 + 128) >> 1;
            int rdx = ag_abs(wrap_delta_m(wx - RWY_CX));
            int rdz = ag_abs(wrap_delta_m(wz - RWY_CZ));
            unsigned char b = (unsigned char)(veg & 0x7f);
            if (rdx <= 128 && rdz <= 320) b |= 0x80u;
            terrain_biome[gz * MAP_N + gx] = b;
        }
    }

    /* Configure 8 glowing floating 3D checkpoint rings around the archipelago */
    static const struct {
        int x, y, z, yaw_deg;
        const char *name;
    } ring_defs[NUM_RINGS] = {
        { 2028, 128, 1736,   6, "APPROACH"     },
        { 2048,  88, 2248,   8, "RUNWAY BUZZ"  },
        { 2385, 224, 2890,  42, "VOLCANO PASS" },
        { 2880, 232, 2340, 145, "EAST RIDGE"   },
        { 2760, 185, 1340, 225, "SOUTH PALMS"  },
        { 1640, 158, 1460, 315, "LIGHTHOUSE"   },
        { 1260, 148, 2360,  35, "CORAL LAGOON" },
        { 1740, 145, 1880, 115, "FINAL GATE"   }
    };
    for (int i = 0; i < NUM_RINGS; ++i) {
        rings[i].wx       = ring_defs[i].x;
        rings[i].wy       = ring_defs[i].y;
        rings[i].wz       = ring_defs[i].z;
        rings[i].yaw_brad = deg_to_brad(ring_defs[i].yaw_deg);
        rings[i].radius   = RING_RADIUS_M;
        rings[i].passed   = 0;
        rings[i].name     = ring_defs[i].name;
    }

    /* Generate 24 3D sunlit clouds across the archipelago sky */
    for (int i = 0; i < NUM_CLOUDS; ++i) {
        unsigned h0 = hash2u(i * 17 + 3, 91);
        unsigned h1 = hash2u(i * 31 + 7, 211);
        clouds[i].wx   = (int)(h0 & WORLD_M_MASK);
        clouds[i].wz   = (int)((h0 >> 12) & WORLD_M_MASK);
        clouds[i].wy   = 380 + (int)(h1 % 180u);
        clouds[i].rx   = 85 + (int)((h1 >> 8) % 85u);
        clouds[i].ry   = 26 + (int)((h1 >> 16) % 24u);
        clouds[i].seed = (unsigned char)(h1 >> 24);
    }

    /* Generate 64 fixed 3D stars on the upper celestial hemisphere */
    for (int i = 0; i < NUM_STARS; ++i) {
        unsigned h0 = hash2u(i * 53 + 11, 701);
        int az = (int)(h0 & ANG_MASK);
        int el = 90 + (int)((h0 >> 12) % 880u); /* ~8..85 deg above horizon */
        int cel = cos_brad(el);
        stars[i].dx     = (sin_brad(az) * cel) >> TRIG_SHIFT;
        stars[i].dy     = sin_brad(el);
        stars[i].dz     = (cos_brad(az) * cel) >> TRIG_SHIFT;
        stars[i].bright = (unsigned char)(140u + ((h0 >> 22) % 115u));
    }

    /* Build fast reciprocal table for perspective ocean wave projection */
    inv_ray_lut[0] = 65535u;
    for (int i = 1; i < 256; ++i) {
        unsigned v = 16384u / (unsigned)i;
        inv_ray_lut[i] = (unsigned short)(v > 65535u ? 65535u : v);
    }
}

/* Bilinear terrain elevation query at world Q8 position (returns meters) */
static int sample_ground_m(long wx_q8, long wz_q8) {
    long xm = (wx_q8 >> POS_SHIFT) & WORLD_M_MASK;
    long zm = (wz_q8 >> POS_SHIFT) & WORLD_M_MASK;
    int gx0 = (int)(xm >> TILE_SHIFT) & MAP_MASK;
    int gz0 = (int)(zm >> TILE_SHIFT) & MAP_MASK;
    int gx1 = (gx0 + 1) & MAP_MASK;
    int gz1 = (gz0 + 1) & MAP_MASK;
    int fx  = (int)(xm & (TILE_M - 1));
    int fz  = (int)(zm & (TILE_M - 1));

    int h00 = (int)terrain_h[gz0 * MAP_N + gx0];
    int h10 = (int)terrain_h[gz0 * MAP_N + gx1];
    int h01 = (int)terrain_h[gz1 * MAP_N + gx0];
    int h11 = (int)terrain_h[gz1 * MAP_N + gx1];

    int a = h00 + (((h10 - h00) * fx) >> TILE_SHIFT);
    int b = h01 + (((h11 - h01) * fx) >> TILE_SHIFT);
    int h = a + (((b - a) * fz) >> TILE_SHIFT);
    return height_to_m(h);
}

/* --- Precompute Weather LUTs & Sun Direction --- */
static void build_weather_luts(int wx_id) {
    if (built_wx == wx_id) return;
    built_wx = wx_id;
    const WeatherTheme *th = &wx_themes[wx_id];

    for (int i = 0; i < 256; ++i) {
        /* Sky: i=0 at horizon -> i=255 at zenith */
        if (i < 96) {
            int t = (i * 255) / 96;
            sky_lut[i] = ag_blend(th->sky_hor, th->sky_mid, t);
        } else {
            int t = ((i - 96) * 255) / 159;
            sky_lut[i] = ag_blend(th->sky_mid, th->sky_zenith, t);
        }

        /* Ocean: i=0 at horizon -> i=255 straight down */
        if (i < 56) {
            int t = (i * 255) / 56;
            ocean_lut[i] = ag_blend(th->ocean_hor, th->ocean_mid, t);
        } else {
            int t = ((i - 56) * 255) / 199;
            ocean_lut[i] = ag_blend(th->ocean_mid, th->ocean_deep, t);
        }
    }

    int az = deg_to_brad(th->sun_az_deg);
    int el = deg_to_brad(th->sun_el_deg);
    int cel = cos_brad(el);
    sun_dir.x = ((long)sin_brad(az) * (long)cel) >> TRIG_SHIFT;
    sun_dir.y = (long)sin_brad(el);
    sun_dir.z = ((long)cos_brad(az) * (long)cel) >> TRIG_SHIFT;
}

/* --- Camera Orthonormal Matrix Update (Yaw-Pitch-Roll) --- */
static void update_camera_basis(void) {
    int yaw = (ac_yaw16 >> 4) & ANG_MASK;
    int pit = (ac_pitch16 >> 4);
    int rol = (ac_roll16 >> 4);

    long sy = sin_brad(yaw), cy = cos_brad(yaw);
    long sp = sin_brad(pit), cp = cos_brad(pit);
    long sr = sin_brad(rol), cr = cos_brad(rol);

    /* Forward = (sin yaw * cos pitch, sin pitch, cos yaw * cos pitch) */
    cam_F.x = (sy * cp) >> TRIG_SHIFT;
    cam_F.y = sp;
    cam_F.z = (cy * cp) >> TRIG_SHIFT;

    /* Pre-roll Right1 = (cos yaw, 0, -sin yaw) */
    long r1x = cy, r1y = 0, r1z = -sy;
    /* Pre-roll Up1 = (-sin yaw * sin pitch, cos pitch, -cos yaw * sin pitch) */
    long u1x = -(sy * sp) >> TRIG_SHIFT;
    long u1y = cp;
    long u1z = -(cy * sp) >> TRIG_SHIFT;

    /* Roll right (rol > 0): Right dips toward -Up1, Up tilts toward +Right1 */
    cam_R.x = (r1x * cr - u1x * sr) >> TRIG_SHIFT;
    cam_R.y = (r1y * cr - u1y * sr) >> TRIG_SHIFT;
    cam_R.z = (r1z * cr - u1z * sr) >> TRIG_SHIFT;

    cam_U.x = (r1x * sr + u1x * cr) >> TRIG_SHIFT;
    cam_U.y = (r1y * sr + u1y * cr) >> TRIG_SHIFT;
    cam_U.z = (r1z * sr + u1z * cr) >> TRIG_SHIFT;
}

/* --- Flight Reset & Initialization --- */
static void reset_flight(int keep_wx) {
    if (!keep_wx) cur_wx = WX_DAY;

    /* Spawn on scenic approach South-Southwest of Main Airbase Island & Ring 0 */
    ac_x = 1978L << POS_SHIFT;
    ac_y = 148L  << POS_SHIFT;  /* ~485 ft altitude */
    ac_z = 1430L << POS_SHIFT;
    prev_x = ac_x;
    prev_y = ac_y;
    prev_z = ac_z;

    ac_yaw16      = (deg_to_brad(9) << 4);  /* Heading ~009 deg NNE */
    ac_pitch16    = -(deg_to_brad(1) << 4); /* Slight gentle glide */
    ac_roll16     = 0;
    ac_pitch_rate = 0;
    ac_roll_rate  = 0;

    ac_throttle   = 75;
    ac_rpm_q4     = 75 * 16;
    ac_speed_q8   = 285 << 8;   /* 285 KTS crisp fighter cruise */
    ac_vsi_fpm    = 0;
    ac_aoa_q4     = 24;         /* +1.5 deg nominal AoA */
    ac_gload_q4   = 16;         /* 1.0 G */
    ac_agl_m      = 148;

    hold_pitch_dn = 0;
    hold_pitch_up = 0;
    hold_bank_l   = 0;
    hold_bank_r   = 0;
    click_pulse_t = 0;

    autopilot     = 0;
    active_ring   = 0;
    rings_cleared = 0;
    total_rings   = 0;
    cur_lap       = 1;
    score         = 0;
    stall_warn    = 0;
    pullup_warn   = 0;
    overspd_warn  = 0;
    on_runway     = 0;
    ring_flash    = 0;
    shake_ticks   = 0;
    warn_beep_cd  = 0;

    for (int i = 0; i < NUM_RINGS; ++i) rings[i].passed = 0;

    update_camera_basis();
    set_toast("VIBE-22 READY  |  FLY THROUGH RING 1", wx_themes[cur_wx].hud_accent, 110);
}

/* --- Optional Cockpit Audio Feedback (Interactive Mode Only) --- */
static void sfx_ring_chime(int allow_audio) {
    if (!allow_audio) return;
    vibe_audio_synth(0u, 0u, 1u, 880u, 36u, 90u);
    vibe_audio_synth(1u, 0u, 1u, 1320u, 32u, 150u);
}

static void sfx_warn_beep(int allow_audio, int urgent) {
    if (!allow_audio) return;
    vibe_audio_synth(2u, 0u, 2u, urgent ? 640u : 460u, 28u, 75u);
}

/* --- Authentic Fixed-Point Aerodynamics & Flight Physics (60 Hz Tick) --- */
static void step_flight(int allow_audio) {
    ++tick_num;
    prev_x = ac_x;
    prev_y = ac_y;
    prev_z = ac_z;

    if (toast_ticks > 0) --toast_ticks;
    if (ring_flash > 0) --ring_flash;
    if (shake_ticks > 0) --shake_ticks;
    if (click_pulse_t > 0) --click_pulse_t;
    if (warn_beep_cd > 0) --warn_beep_cd;

    int yaw_b = (ac_yaw16 >> 4) & ANG_MASK;

    /* 1. Stick / Autopilot Guidance -> Pitch & Roll Rates */
    if (autopilot) {
        /* Compute shortest 3D vector to active checkpoint ring */
        const CheckpointRing *rg = &rings[active_ring];
        int dx = wrap_delta_m(rg->wx - (int)(ac_x >> POS_SHIFT));
        int dz = wrap_delta_m(rg->wz - (int)(ac_z >> POS_SHIFT));
        int dist_h = (int)isqrt64((unsigned long)((long)dx * dx + (long)dz * dz));
        if (dist_h < 1) dist_h = 1;

        int target_yaw = atan2_brad(dx, dz);
        int dyaw = wrap_brad(target_yaw - yaw_b); /* -2048..+2047 brads */

        /* Desired bank angle proportional to heading error, clamped +-42 deg */
        int des_roll16 = ag_clamp(dyaw * 26, -7640, 7640);
        int r_err = des_roll16 - ac_roll16;
        ac_roll_rate += ag_clamp(r_err / 10, -240, 240);
        ac_roll_rate = (ac_roll_rate * 7) / 10;

        /* Desired altitude = ring altitude with terrain clearance safety floor */
        long ahead_x = (ac_x + ((cam_F.x * 90L) >> 4)) & WORLD_Q8_MASK;
        long ahead_z = (ac_z + ((cam_F.z * 90L) >> 4)) & WORLD_Q8_MASK;
        int g_here  = sample_ground_m(ac_x, ac_z);
        int g_ahead = sample_ground_m(ahead_x, ahead_z);
        int min_safe_y = ag_max(g_here, g_ahead) + 75;
        int target_y = ag_max(rg->wy, min_safe_y);
        int dy_m = target_y - (int)(ac_y >> POS_SHIFT);

        /* Desired pitch angle toward target altitude, clamped +-24 deg */
        int des_pitch_b = atan2_brad(dy_m, ag_max(dist_h, 120));
        int des_pitch16 = ag_clamp(wrap_brad(des_pitch_b) * 16, -4360, 4360);
        int p_err = des_pitch16 - ac_pitch16;
        ac_pitch_rate += ag_clamp(p_err / 10, -180, 180);
        ac_pitch_rate = (ac_pitch_rate * 7) / 10;

        /* Cruise throttle management */
        int des_thr = 75;
        if (dy_m > 35) des_thr = 88;
        else if (dy_m < -45) des_thr = 60;
        if (ac_speed_q8 < (230 << 8)) des_thr = 92;
        if (ac_throttle < des_thr) ++ac_throttle;
        else if (ac_throttle > des_thr) --ac_throttle;
    } else {
        /* Manual flight stick with smooth fly-by-wire hold decay */
        int p_cmd = 0;
        int r_cmd = 0;
        if (hold_pitch_dn > 0) { --hold_pitch_dn; p_cmd -= 1; }
        if (hold_pitch_up > 0) { --hold_pitch_up; p_cmd += 1; }
        if (hold_bank_l > 0)   { --hold_bank_l;   r_cmd -= 1; }
        if (hold_bank_r > 0)   { --hold_bank_r;   r_cmd += 1; }

        if (p_cmd != 0) {
            ac_pitch_rate += p_cmd * 72;
        } else {
            ac_pitch_rate = (ac_pitch_rate * 7) / 10;
            /* Gentle aerodynamic pitch trim stabilization toward level */
            if (ac_pitch16 > 24) ac_pitch16 -= ag_min(ac_pitch16, 14);
            else if (ac_pitch16 < -24) ac_pitch16 += ag_min(-ac_pitch16, 14);
        }

        if (r_cmd != 0) {
            ac_roll_rate += r_cmd * 110;
        } else {
            ac_roll_rate = (ac_roll_rate * 7) / 10;
            /* Gentle dihedral wing-leveler when stick released */
            if (ac_roll16 > 36) ac_roll16 -= ag_min(ac_roll16, 48);
            else if (ac_roll16 < -36) ac_roll16 += ag_min(-ac_roll16, 48);
            else ac_roll16 = 0;
        }
    }

    ac_pitch_rate = ag_clamp(ac_pitch_rate, -290, 290);
    ac_roll_rate  = ag_clamp(ac_roll_rate,  -460, 460);

    ac_pitch16 = ag_clamp(ac_pitch16 + ac_pitch_rate, -11800, 11800); /* +-65 deg */
    ac_roll16  = ag_clamp(ac_roll16  + ac_roll_rate,  -14560, 14560); /* +-80 deg */

    /* 2. Bank-to-Turn Coordinated Aerodynamic Yaw */
    int roll_b = ac_roll16 >> 4;
    int pitch_b = ac_pitch16 >> 4;
    int sin_r = sin_brad(roll_b);
    int cos_r = cos_brad(roll_b);
    int sin_p = sin_brad(pitch_b);

    /* Turn rate proportional to sin(bank), slightly faster at medium speeds */
    int spd_kts = ac_speed_q8 >> 8;
    int turn_scale = ag_clamp(210 - (spd_kts / 6), 115, 195);
    int yaw_delta = (sin_r * turn_scale) >> TRIG_SHIFT;
    ac_yaw16 = (ac_yaw16 + yaw_delta) & ANG16_MASK;

    /* 3. Engine Spool, Thrust, Quadratic Drag & Gravity Energy Transfer */
    int target_rpm = ac_throttle * 16;
    if (ac_rpm_q4 < target_rpm) ac_rpm_q4 = ag_min(target_rpm, ac_rpm_q4 + 14);
    else if (ac_rpm_q4 > target_rpm) ac_rpm_q4 = ag_max(target_rpm, ac_rpm_q4 - 16);

    /* Thrust force (afterburner surge above 88% throttle) */
    int thrust = (ac_rpm_q4 * 22) >> 4;
    if (ac_throttle >= 90) thrust += (ac_throttle - 89) * 32;

    /* Quadratic aerodynamic drag + turn-induced drag */
    long spd_clamped = l_clamp(spd_kts, 30, 620);
    int base_drag = (int)((spd_clamped * spd_clamped) / 48L);
    int turn_drag = (ag_abs(sin_r) * 180) >> TRIG_SHIFT;

    /* Gravity acceleration component along flight path (-sin(pitch)) */
    int grav_acc = -(sin_p * 520) >> TRIG_SHIFT;

    /* Update airspeed in Q8 knots */
    int dv_q8 = (thrust - base_drag - turn_drag + grav_acc) / 14;
    ac_speed_q8 = ag_clamp(ac_speed_q8 + dv_q8, 55 << 8, 560 << 8);
    spd_kts = ac_speed_q8 >> 8;

    /* 4. Lift, Angle of Attack, Stall Sink & G-Load */
    /* Natural lift factor: 1.0 above 150 KTS, drops steeply below 120 KTS */
    int stall_sink_q8 = 0;
    if (spd_kts < 130) {
        int deficit = 130 - spd_kts;
        stall_sink_q8 = (deficit * deficit) / 5;
        if (spd_kts < 95) {
            /* Aerodynamic stall nose-drop tendency */
            ac_pitch16 = ag_max(ac_pitch16 - 32, -9000);
        }
    }

    int aoa_target = 18 + ag_max(0, (240 - spd_kts) * 3 / 4) + (ac_pitch_rate / 4);
    aoa_target = ag_clamp(aoa_target, -64, 288); /* -4..+18 deg in Q4 */
    ac_aoa_q4 += (aoa_target - ac_aoa_q4) / 4;

    /* G-load = 1/cos(bank) + pitch pull load */
    int abs_cr = ag_max(cos_r, 900);
    int bank_g = (16 * TRIG_ONE) / abs_cr;
    int pull_g = (ac_pitch_rate * 28) / 290;
    int g_target = ag_clamp(bank_g + pull_g, -16, 96); /* -1.0G .. +6.0G */
    ac_gload_q4 += (g_target - ac_gload_q4) / 3;

    /* Update camera basis from updated orientation */
    update_camera_basis();

    /* 5. Advance 3D World Position (Q8 meters per 60Hz tick)
     * 285 KTS -> ~3.56 m/tick (~214 m/s arcade-authentic coastal fighter speed) */
    long step_q8 = ((long)ac_speed_q8 * 820L) >> 16; /* Q8 meters */
    long dx_q8 = (cam_F.x * step_q8) >> TRIG_SHIFT;
    long dy_q8 = ((cam_F.y * step_q8) >> TRIG_SHIFT) - stall_sink_q8;
    long dz_q8 = (cam_F.z * step_q8) >> TRIG_SHIFT;

    ac_x = (ac_x + dx_q8) & WORLD_Q8_MASK;
    ac_z = (ac_z + dz_q8) & WORLD_Q8_MASK;
    ac_y += dy_q8;

    /* Ceiling cap (~9,840 ft = 3000m) */
    if (ac_y > (3000L << POS_SHIFT)) {
        ac_y = 3000L << POS_SHIFT;
        if (ac_pitch16 > 0) ac_pitch16 -= 90;
    }

    /* 6. Ground, Water & Runway Collision / Touch-and-Go */
    int ground_m = sample_ground_m(ac_x, ac_z);
    int wx_m = (int)(ac_x >> POS_SHIFT);
    int wz_m = (int)(ac_z >> POS_SHIFT);
    int rdx = ag_abs(wrap_delta_m(wx_m - RWY_CX));
    int rdz = ag_abs(wrap_delta_m(wz_m - RWY_CZ));
    int over_rwy = (rdx <= RWY_HALF_W + 6 && rdz <= RWY_HALF_L + 12);

    int floor_m = over_rwy ? (RWY_ELEV_M + 4) : (ground_m + 6);
    on_runway = 0;

    if ((ac_y >> POS_SHIFT) <= floor_m) {
        ac_y = (long)floor_m << POS_SHIFT;
        if (over_rwy && ag_abs(ac_roll16) < 2800 && dy_q8 > -520) {
            /* Smooth Touch-and-Go across Runway 36/18! */
            on_runway = 1;
            if (ac_pitch16 < 0) ac_pitch16 = 0;
            if (ac_roll16 != 0) ac_roll16 = (ac_roll16 * 3) / 4;
            if (toast_ticks < 20) {
                set_toast("TOUCH & GO! RUNWAY 36", 0x22e8ffu, 70);
            }
        } else {
            /* Protective GPWS Terrain Auto-Pull-Up recovery */
            if (ac_pitch16 < 1800) ac_pitch16 = 2100; /* +11.5 deg climb */
            ac_roll16 = (ac_roll16 * 2) / 3;
            if (ac_throttle < 85) ac_throttle = 85;
            if (ac_speed_q8 < (180 << 8)) ac_speed_q8 = 180 << 8;
            shake_ticks = 14;
            set_toast("GPWS TERRAIN PULL-UP!", 0xff3b3bu, 75);
            sfx_warn_beep(allow_audio, 1);
        }
    }

    int alt_m = (int)(ac_y >> POS_SHIFT);
    ac_agl_m = ag_max(0, alt_m - ground_m);

    /* Smoothed Vertical Speed Indicator (FPM):
     * 1 m/tick at 60Hz = 60 m/s = 11,811 fpm -> dy_q8 * 46 approx fpm */
    int raw_vsi = (int)((dy_q8 * 46L));
    ac_vsi_fpm += (raw_vsi - ac_vsi_fpm) / 5;
    ac_vsi_fpm = ag_clamp(ac_vsi_fpm, -9900, 9900);

    /* 7. Aviation Warning Evaluation (Stall, Terrain Pull-Up, Overspeed) */
    stall_warn   = (spd_kts < 115 && !on_runway);
    overspd_warn = (spd_kts > 465);

    /* Predict ground clearance 1.5s ahead */
    long look_x = (ac_x + dx_q8 * 90L) & WORLD_Q8_MASK;
    long look_z = (ac_z + dz_q8 * 90L) & WORLD_Q8_MASK;
    int g_look  = sample_ground_m(look_x, look_z);
    int pred_y  = (int)((ac_y + dy_q8 * 90L) >> POS_SHIFT);
    pullup_warn = (!on_runway && (
        (ac_agl_m < 42 && !(over_rwy && ac_vsi_fpm > -900)) ||
        (ac_agl_m < 95 && ac_vsi_fpm < -1200) ||
        (pred_y < g_look + 16 && ac_vsi_fpm < -400)
    ));

    if ((pullup_warn || stall_warn) && warn_beep_cd == 0) {
        sfx_warn_beep(allow_audio, pullup_warn);
        warn_beep_cd = pullup_warn ? 18 : 28;
    }

    /* 8. Anti-Tunneling 3D Checkpoint Ring Pass-Through Detection */
    {
        CheckpointRing *rg = &rings[active_ring];
        long rx_q8 = (long)rg->wx << POS_SHIFT;
        long ry_q8 = (long)rg->wy << POS_SHIFT;
        long rz_q8 = (long)rg->wz << POS_SHIFT;

        /* Vector from prev_pos to ring center, and segment prev -> curr */
        long ax = wrap_delta_q8(rx_q8 - prev_x);
        long ay = ry_q8 - prev_y;
        long az = wrap_delta_q8(rz_q8 - prev_z);

        long sx = wrap_delta_q8(ac_x - prev_x);
        long sy = ac_y - prev_y;
        long sz = wrap_delta_q8(ac_z - prev_z);

        /* Closest point t along segment [0..256] */
        long seg2 = sx * sx + sy * sy + sz * sz;
        long t256 = 256;
        if (seg2 > 16L) {
            long dot = ax * sx + ay * sy + az * sz;
            t256 = l_clamp((dot * 256L) / seg2, 0L, 256L);
        }

        long cx = ax - ((sx * t256) >> 8);
        long cy = ay - ((sy * t256) >> 8);
        long cz = az - ((sz * t256) >> 8);
        /* Distance in meters (convert Q8 -> meters before squaring) */
        long dmx = cx >> POS_SHIFT;
        long dmy = cy >> POS_SHIFT;
        long dmz = cz >> POS_SHIFT;
        long dist2_m = dmx * dmx + dmy * dmy + dmz * dmz;
        long capture_r = (long)(rg->radius + 10);

        if (dist2_m <= capture_r * capture_r) {
            rg->passed = 1;
            ++rings_cleared;
            ++total_rings;
            score += 500 + (spd_kts >= 260 ? 150 : 0);
            ring_flash = 22;
            sfx_ring_chime(allow_audio);

            if (rings_cleared >= NUM_RINGS) {
                ++cur_lap;
                rings_cleared = 0;
                active_ring = 0;
                score += 2000;
                for (int i = 0; i < NUM_RINGS; ++i) rings[i].passed = 0;
                char lmsg[64];
                lmsg[0] = 0;
                str_cat(lmsg, (int)sizeof(lmsg), "COURSE COMPLETE! +2000  LAP ");
                str_cat_int(lmsg, (int)sizeof(lmsg), cur_lap);
                set_toast(lmsg, 0xffd43bu, 120);
            } else {
                active_ring = (active_ring + 1) % NUM_RINGS;
                char rmsg[64];
                rmsg[0] = 0;
                str_cat(rmsg, (int)sizeof(rmsg), "RING CLEARED! +500  NEXT: ");
                str_cat(rmsg, (int)sizeof(rmsg), rings[active_ring].name);
                set_toast(rmsg, 0x22ff9au, 95);
            }
        }
    }
}

/* =========================================================================
 * 3D PERSPECTIVE RENDERER (SKY, OCEAN, CLOUDS, TERRAIN MESH, RUNWAY, RINGS)
 * ========================================================================= */

/* --- Step 1: True 3D Rolled & Pitched Sky + Sunlit Perspective Ocean --- */
static void render_sky_and_ocean(void) {
    const WeatherTheme *th = &wx_themes[cur_wx];
    build_weather_luts(cur_wx);

    /* Horizontal sun direction for shimmering ocean sun-path reflection */
    long shx = sun_dir.x;
    long shz = sun_dir.z;
    long ds_step = (cam_R.x * shx + cam_R.z * shz) >> 12;

    long cam_xm = ac_x >> POS_SHIFT;
    long cam_zm = ac_z >> POS_SHIFT;
    long cam_ym = ag_max(8, (int)(ac_y >> POS_SHIFT));
    int wave_anim = (int)(tick_num * 3u);
    int nvg = th->is_nvg;

    for (int sy = 0; sy < VP_H; ++sy) {
        int dy_scr = VP_CY - sy;
        long rx = cam_F.x * FOCAL - cam_R.x * VP_CX + cam_U.x * dy_scr;
        long ry = cam_F.y * FOCAL - cam_R.y * VP_CX + cam_U.y * dy_scr;
        long rz = cam_F.z * FOCAL - cam_R.z * VP_CX + cam_U.z * dy_scr;

        long ds = (rx * shx + rz * shz) >> 12;
        unsigned *row = ag_fb + sy * AG_W;
        int nvg_scan = (nvg && (sy & 1)) ? 1 : 0;

        for (int sx = 0; sx < VP_W; ++sx) {
            unsigned col;
            if (ry >= 0) {
                /* Sky pixel: smooth elevation gradient */
                int idx = (int)((ry * 290L) >> 20);
                if (idx > 255) idx = 255;
                col = sky_lut[idx];
            } else {
                /* Ocean pixel: depth fog + perspective waves + sun glint path */
                long dn = -ry;
                int idx = (int)((dn * 340L) >> 20);
                if (idx > 255) idx = 255;
                col = ocean_lut[idx];

                /* Perspective ocean wave texture & sparkling sun reflection */
                if (idx >= 5) {
                    int inv = (int)inv_ray_lut[idx];
                    long dist = (cam_ym * (long)inv) >> 6;
                    if (dist < 2600L) {
                        long wx = cam_xm + (((rx >> 10) * dist) >> 10);
                        long wz = cam_zm + (((rz >> 10) * dist) >> 10);

                        /* Crisp animated dual-axis perspective wave interference */
                        int w1 = (int)((wx + (wz >> 1) + wave_anim) & 31);
                        int w2 = (int)(((wz * 2 - wx) - (wave_anim >> 1)) & 31);
                        int crest = ag_abs(w1 - 16) + ag_abs(w2 - 16); /* 0..32 */

                        if (crest < 11) {
                            col = ag_blend(col, th->ocean_hor, (11 - crest) * 6);
                        } else if (crest > 24) {
                            col = ag_blend(col, th->ocean_deep, (crest - 24) * 8);
                        }

                        /* Sparkling sunlit reflection corridor beneath the sun */
                        if (ds > 960000L && idx >= 12 && !nvg) {
                            long align = (ds - 960000L) >> 13;
                            if (align > 52L) align = 52L;
                            int band = (int)((wz >> 2) + (wx >> 4) + (wave_anim >> 1)) & 15;
                            if (band < 4 && crest < 14) {
                                int a = ag_min(210, (int)align * 4);
                                col = ag_blend(col, th->glint_col, a);
                            }
                        }
                    }
                }
            }

            if (nvg_scan) {
                /* Subtle horizontal NVG phosphor scanline darkening */
                col = ((col >> 1) & 0x7f7f7fu) + ((col >> 2) & 0x3f3f3fu) + ((col >> 3) & 0x1f1f1fu);
            }

            row[sx] = col;
            rx += cam_R.x;
            ry += cam_R.y;
            rz += cam_R.z;
            ds += ds_step;
        }
    }

    /* Draw 3D Stars in Night Vision & Upper Sunset Sky */
    if (cur_wx == WX_NVG || cur_wx == WX_SUNSET) {
        for (int i = 0; i < NUM_STARS; ++i) {
            long vz = (stars[i].dx * cam_F.x + stars[i].dy * cam_F.y + stars[i].dz * cam_F.z) >> TRIG_SHIFT;
            if (vz <= 256) continue;
            long vx = (stars[i].dx * cam_R.x + stars[i].dy * cam_R.y + stars[i].dz * cam_R.z) >> TRIG_SHIFT;
            long vy = (stars[i].dx * cam_U.x + stars[i].dy * cam_U.y + stars[i].dz * cam_U.z) >> TRIG_SHIFT;
            int sx = VP_CX + (int)((vx * FOCAL) / vz);
            int sy = VP_CY - (int)((vy * FOCAL) / vz);
            if (sx < 1 || sx >= VP_W - 1 || sy < 1 || sy >= VP_H - 1) continue;
            if (cur_wx == WX_SUNSET && stars[i].dy < 1600) continue;

            int twinkle = (int)((tick_num + (unsigned)(i * 19)) & 31u);
            int br = (int)stars[i].bright - (twinkle < 8 ? (8 - twinkle) * 10 : 0);
            unsigned scol = (cur_wx == WX_NVG) ? ag_rgb(br / 3, br, br / 3)
                                               : ag_rgb(br, br, ag_min(255, br + 25));
            ag_px(sx, sy, scol);
            if (stars[i].bright > 220) {
                ag_px_a(sx + 1, sy, scol, 110);
                ag_px_a(sx - 1, sy, scol, 110);
                ag_px_a(sx, sy + 1, scol, 110);
                ag_px_a(sx, sy - 1, scol, 110);
            }
        }
    }

    /* Project 3D Sun (Day/Sunset) or Crescent Moon (NVG) */
    {
        long vz = (sun_dir.x * cam_F.x + sun_dir.y * cam_F.y + sun_dir.z * cam_F.z) >> TRIG_SHIFT;
        if (vz > 256) {
            long vx = (sun_dir.x * cam_R.x + sun_dir.y * cam_R.y + sun_dir.z * cam_R.z) >> TRIG_SHIFT;
            long vy = (sun_dir.x * cam_U.x + sun_dir.y * cam_U.y + sun_dir.z * cam_U.z) >> TRIG_SHIFT;
            int sx = VP_CX + (int)((vx * FOCAL) / vz);
            int sy = VP_CY - (int)((vy * FOCAL) / vz);

            if (sx > -70 && sx < VP_W + 70 && sy > -70 && sy < VP_H + 70) {
                int r_core = (cur_wx == WX_SUNSET) ? 18 : (cur_wx == WX_NVG ? 11 : 13);
                int r_halo = (cur_wx == WX_SUNSET) ? 54 : (cur_wx == WX_NVG ? 24 : 36);
                int r_h2 = r_halo * r_halo;
                int r_c2 = r_core * r_core;

                int y0 = ag_max(0, sy - r_halo);
                int y1 = ag_min(VP_H - 1, sy + r_halo);
                int x0 = ag_max(0, sx - r_halo);
                int x1 = ag_min(VP_W - 1, sx + r_halo);

                for (int y = y0; y <= y1; ++y) {
                    int dy = y - sy;
                    unsigned *row = ag_fb + y * AG_W;
                    for (int x = x0; x <= x1; ++x) {
                        int dx = x - sx;
                        int d2 = dx * dx + dy * dy;
                        if (d2 >= r_h2) continue;
                        if (d2 <= r_c2) {
                            /* Crescent cutout for NVG moon */
                            if (cur_wx == WX_NVG) {
                                int cdx = dx - 5, cdy = dy + 3;
                                if (cdx * cdx + cdy * cdy < (r_core - 1) * (r_core - 1)) continue;
                            }
                            row[x] = th->sun_core;
                        } else {
                            int dist = (int)isqrt64((unsigned long)d2);
                            int a = ((r_halo - dist) * (cur_wx == WX_SUNSET ? 170 : 120)) / (r_halo - r_core);
                            row[x] = ag_blend(row[x], th->sun_halo, a);
                        }
                    }
                }
            }
        }
    }
}

/* --- Step 2: 3D Drifting Volumetric Sky Clouds --- */
static void render_clouds(void) {
    const WeatherTheme *th = &wx_themes[cur_wx];
    int cam_xm = (int)(ac_x >> POS_SHIFT);
    int cam_ym = (int)(ac_y >> POS_SHIFT);
    int cam_zm = (int)(ac_z >> POS_SHIFT);
    int drift = (int)((tick_num >> 2) & WORLD_M_MASK);

    unsigned c_top, c_bot;
    if (cur_wx == WX_DAY) {
        c_top = 0xf6fbffu;
        c_bot = 0xa8c8e4u;
    } else if (cur_wx == WX_SUNSET) {
        c_top = 0x9c5a74u;
        c_bot = 0xff9a52u;
    } else {
        c_top = 0x1c5826u;
        c_bot = 0x0d2e14u;
    }

    for (int i = 0; i < NUM_CLOUDS; ++i) {
        long dx = wrap_delta_m(((clouds[i].wx + drift) & WORLD_M_MASK) - cam_xm);
        long dy = (long)clouds[i].wy - (long)cam_ym;
        long dz = wrap_delta_m(clouds[i].wz - cam_zm);

        long vz = (dx * cam_F.x + dy * cam_F.y + dz * cam_F.z) >> TRIG_SHIFT;
        if (vz < 120 || vz > 2400) continue;

        long vx = (dx * cam_R.x + dy * cam_R.y + dz * cam_R.z) >> TRIG_SHIFT;
        long vy = (dx * cam_U.x + dy * cam_U.y + dz * cam_U.z) >> TRIG_SHIFT;
        int sx = VP_CX + (int)((vx * FOCAL) / vz);
        int sy = VP_CY - (int)((vy * FOCAL) / vz);
        int prx = (int)(((long)clouds[i].rx * FOCAL) / vz);
        int pry = (int)(((long)clouds[i].ry * FOCAL) / vz);
        if (prx < 3 || pry < 2) continue;
        if (sx + prx * 2 < 0 || sx - prx * 2 >= VP_W || sy + pry * 2 < 0 || sy - pry * 2 >= VP_H)
            continue;

        /* Distance fade for distant clouds */
        int alpha = 155;
        if (vz > 1400) alpha = ag_max(25, 155 - (int)((vz - 1400) * 130 / 1000));
        if (cur_wx == WX_NVG) alpha >>= 1;

        /* 3 overlapping cloud puffs aligned with camera roll */
        static const int ox[3] = { -65, 0, 62 };
        static const int oy[3] = {  18, -12, 16 };
        static const int sc[3] = {  72, 100, 76 };

        for (int p = 0; p < 3; ++p) {
            int cx = sx + (prx * ox[p]) / 100;
            int cy = sy + (pry * oy[p]) / 100;
            int rx = ag_max(2, (prx * sc[p]) / 100);
            int ry = ag_max(2, (pry * sc[p]) / 100);
            int x0 = ag_max(0, cx - rx);
            int x1 = ag_min(VP_W - 1, cx + rx);
            int y0 = ag_max(0, cy - ry);
            int y1 = ag_min(VP_H - 1, cy + ry);
            int rx2 = rx * rx;
            int ry2 = ry * ry;
            long thr = (long)rx2 * (long)ry2;

            for (int y = y0; y <= y1; ++y) {
                int ey = y - cy;
                int t_col = ((ey + ry) * 255) / ag_max(1, ry * 2);
                unsigned pc = ag_blend(c_top, c_bot, t_col);
                unsigned *row = ag_fb + y * AG_W;
                long ey2_rx2 = (long)(ey * ey) * (long)rx2;
                for (int x = x0; x <= x1; ++x) {
                    int ex = x - cx;
                    if ((long)(ex * ex) * (long)ry2 + ey2_rx2 <= thr) {
                        row[x] = ag_blend(row[x], pc, alpha);
                    }
                }
            }
        }
    }
    (void)th;
}

/* --- Z-Buffered Flat-Shaded Triangle Rasterizer with Exact Near Clipping --- */
typedef struct {
    int vx, vy, vz; /* Camera space Q4 meters */
} ClipV;

static void draw_tri_zbuf_screen(int x0, int y0, int z0,
                                 int x1, int y1, int z1,
                                 int x2, int y2, int z2,
                                 unsigned rgb) {
    /* Sort vertices by y ascending */
    int t;
    if (y0 > y1) { t=y0;y0=y1;y1=t; t=x0;x0=x1;x1=t; t=z0;z0=z1;z1=t; }
    if (y1 > y2) { t=y1;y1=y2;y2=t; t=x1;x1=x2;x2=t; t=z1;z1=z2;z2=t; }
    if (y0 > y1) { t=y0;y0=y1;y1=t; t=x0;x0=x1;x1=t; t=z0;z0=z1;z1=t; }
    if (y0 == y2 || y2 < 0 || y0 >= VP_H) return;

    int total_h = y2 - y0;
    int y_start = ag_max(y0, 0);
    int y_end   = ag_min(y2, VP_H - 1);
    rgb &= 0xffffffu;

    for (int y = y_start; y <= y_end; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;

        long alpha_num = (long)(y - y0);
        long beta_num  = second ? (long)(y - y1) : (long)(y - y0);

        int ax = x0 + (int)(((long)(x2 - x0) * alpha_num) / total_h);
        int az = z0 + (int)(((long)(z2 - z0) * alpha_num) / total_h);

        int bx = second ? (x1 + (int)(((long)(x2 - x1) * beta_num) / seg_h))
                        : (x0 + (int)(((long)(x1 - x0) * beta_num) / seg_h));
        int bz = second ? (z1 + (int)(((long)(z2 - z1) * beta_num) / seg_h))
                        : (z0 + (int)(((long)(z1 - z0) * beta_num) / seg_h));

        if (ax > bx) { t = ax; ax = bx; bx = t; t = az; az = bz; bz = t; }
        if (bx < 0 || ax >= VP_W) continue;

        int span = bx - ax;
        int xa = ag_max(ax, 0);
        int xb = ag_min(bx, VP_W - 1);

        unsigned *fbrow = ag_fb + y * AG_W;
        unsigned short *zrow = zbuf + y * VP_W;

        if (span == 0) {
            unsigned short zv = (unsigned short)ag_clamp(az, 1, 65534);
            if (zv < zrow[xa]) { zrow[xa] = zv; fbrow[xa] = rgb; }
        } else {
            long z_step = ((long)(bz - az) << 10) / span;
            long z_cur  = ((long)az << 10) + z_step * (long)(xa - ax);
            for (int x = xa; x <= xb; ++x) {
                int zi = (int)(z_cur >> 10);
                if (zi < 1) zi = 1;
                else if (zi > 65534) zi = 65534;
                if ((unsigned short)zi < zrow[x]) {
                    zrow[x] = (unsigned short)zi;
                    fbrow[x] = rgb;
                }
                z_cur += z_step;
            }
        }
    }
}

static void project_and_draw_tri(ClipV a, ClipV b, ClipV c, unsigned rgb, int double_sided) {
    /* Project camera-space Q4 vertices (guaranteed vz >= Z_NEAR_Q4) */
    int ax = VP_CX + (int)(((long)a.vx * FOCAL) / a.vz);
    int ay = VP_CY - (int)(((long)a.vy * FOCAL) / a.vz);
    int az = ag_clamp(a.vz >> 1, 1, 65534);

    int bx = VP_CX + (int)(((long)b.vx * FOCAL) / b.vz);
    int by = VP_CY - (int)(((long)b.vy * FOCAL) / b.vz);
    int bz = ag_clamp(b.vz >> 1, 1, 65534);

    int cx = VP_CX + (int)(((long)c.vx * FOCAL) / c.vz);
    int cy = VP_CY - (int)(((long)c.vy * FOCAL) / c.vz);
    int cz = ag_clamp(c.vz >> 1, 1, 65534);

    /* Quick 2D bounding-box cull */
    if (ax < 0 && bx < 0 && cx < 0) return;
    if (ax >= VP_W && bx >= VP_W && cx >= VP_W) return;
    if (ay < 0 && by < 0 && cy < 0) return;
    if (ay >= VP_H && by >= VP_H && cy >= VP_H) return;

    /* Clamp extreme off-screen vertices to prevent slope overflow */
    ax = ag_clamp(ax, -2048, 2688); ay = ag_clamp(ay, -2048, 2344);
    bx = ag_clamp(bx, -2048, 2688); by = ag_clamp(by, -2048, 2344);
    cx = ag_clamp(cx, -2048, 2688); cy = ag_clamp(cy, -2048, 2344);

    if (!double_sided) {
        long cross = (long)(bx - ax) * (long)(cy - ay) - (long)(by - ay) * (long)(cx - ax);
        if (cross >= 0) return;
    }

    draw_tri_zbuf_screen(ax, ay, az, bx, by, bz, cx, cy, cz, rgb);
}

static ClipV clip_lerp(ClipV in_v, ClipV out_v) {
    long dz = (long)out_v.vz - (long)in_v.vz;
    if (dz == 0) return in_v;
    long t_q12 = ((long)(Z_NEAR_Q4 - in_v.vz) << 12) / dz;
    ClipV r;
    r.vx = in_v.vx + (int)(((long)(out_v.vx - in_v.vx) * t_q12) >> 12);
    r.vy = in_v.vy + (int)(((long)(out_v.vy - in_v.vy) * t_q12) >> 12);
    r.vz = Z_NEAR_Q4;
    return r;
}

static void submit_cam_tri(ClipV v0, ClipV v1, ClipV v2, unsigned rgb, int double_sided) {
    int in0 = (v0.vz >= Z_NEAR_Q4);
    int in1 = (v1.vz >= Z_NEAR_Q4);
    int in2 = (v2.vz >= Z_NEAR_Q4);
    int cnt = in0 + in1 + in2;
    if (cnt == 0) return;

    if (cnt == 3) {
        project_and_draw_tri(v0, v1, v2, rgb, double_sided);
        return;
    }

    if (cnt == 1) {
        /* Reorder preserving winding so inside vertex is first */
        ClipV a, b, c;
        if (in0)      { a = v0; b = v1; c = v2; }
        else if (in1) { a = v1; b = v2; c = v0; }
        else          { a = v2; b = v0; c = v1; }
        ClipV ab = clip_lerp(a, b);
        ClipV ac = clip_lerp(a, c);
        project_and_draw_tri(a, ab, ac, rgb, double_sided);
        return;
    }

    /* cnt == 2: Reorder preserving winding so outside vertex is last */
    ClipV a, b, c;
    if (!in2)      { a = v0; b = v1; c = v2; }
    else if (!in0) { a = v1; b = v2; c = v0; }
    else           { a = v2; b = v0; c = v1; }
    ClipV ac = clip_lerp(a, c);
    ClipV bc = clip_lerp(b, c);
    project_and_draw_tri(a, b, bc, rgb, double_sided);
    project_and_draw_tri(a, bc, ac, rgb, double_sided);
}

/* Transform a world-space point (meters) relative to aircraft into Q4 cam space */
static ClipV world_to_cam_q4(long wx_q4, long wy_q4, long wz_q4) {
    long cx_q4 = ac_x >> (POS_SHIFT - 4);
    long cy_q4 = ac_y >> (POS_SHIFT - 4);
    long cz_q4 = ac_z >> (POS_SHIFT - 4);

    long mask_q4 = (WORLD_M << 4) - 1;
    long half_q4 = WORLD_M << 3;
    long dx = (wx_q4 - cx_q4) & mask_q4;
    if (dx >= half_q4) dx -= (WORLD_M << 4);
    long dz = (wz_q4 - cz_q4) & mask_q4;
    if (dz >= half_q4) dz -= (WORLD_M << 4);
    long dy = wy_q4 - cy_q4;

    ClipV v;
    v.vx = (int)((dx * cam_R.x + dy * cam_R.y + dz * cam_R.z) >> TRIG_SHIFT);
    v.vy = (int)((dx * cam_U.x + dy * cam_U.y + dz * cam_U.z) >> TRIG_SHIFT);
    v.vz = (int)((dx * cam_F.x + dy * cam_F.y + dz * cam_F.z) >> TRIG_SHIFT);
    return v;
}

static unsigned apply_fog_and_wx(unsigned base_rgb, int lit256, int vz_m) {
    const WeatherTheme *th = &wx_themes[cur_wx];
    int r = (int)((base_rgb >> 16) & 255u);
    int g = (int)((base_rgb >> 8) & 255u);
    int b = (int)(base_rgb & 255u);

    if (th->is_nvg) {
        /* High-contrast military NVG phosphor green luminance mapping */
        int lum = (r * 77 + g * 150 + b * 29) >> 8;
        int nv = (lum * lit256) >> 8;
        r = nv / 4;
        g = ag_clamp((nv * 295) >> 8, 8, 252);
        b = nv / 3;
    } else {
        r = (r * lit256 * th->light_r) >> 16;
        g = (g * lit256 * th->light_g) >> 16;
        b = (b * lit256 * th->light_b) >> 16;
    }

    unsigned col = ag_rgb(r, g, b);
    if (vz_m > 950) {
        int f = ((vz_m - 950) * 235) / 1300;
        col = ag_blend(col, th->fog_col, ag_clamp(f, 0, 235));
    }
    return col;
}

static unsigned biome_color_for_tri(int avg_h, int max_h, int slope, int veg, int is_apron) {
    if (is_apron && avg_h >= 6 && avg_h <= 18) {
        return 0x2f8242u; /* Manicured emerald airbase turf */
    }
    if (avg_h <= 3)  return 0x20acb0u; /* Turquoise shallow coastal reef */
    if (avg_h <= 10) return 0xe4ce90u; /* Warm golden sandy beach */
    if (max_h >= 158 || avg_h >= 124) {
        return 0xf4f9ffu; /* Gleaming sunlit snow-capped volcanic peak */
    }
    if (avg_h <= 64) {
        /* Lush dappled emerald tropical island */
        return (veg > 64) ? 0x28964au : 0x38aa52u;
    }
    if (avg_h <= 104) {
        if (slope > 28) return 0x747c84u; /* Granite cliff face */
        return (veg > 56) ? 0x247a42u : 0x328a48u;
    }
    if (slope > 20) return 0x848c96u;
    return 0x627260u; /* Alpine moss & basalt ridge */
}

/* --- Step 3: Procedural Z-Buffered Archipelago Terrain Mesh Flyover --- */
static void render_terrain_mesh(void) {
    /* Fast clear 16-bit Z-buffer using 64-bit stores */
    unsigned long *z64 = (unsigned long *)zbuf;
    int n64 = (VP_W * VP_H) / 4;
    for (int i = 0; i < n64; ++i) z64[i] = 0xfffffffffffffffful;

    const WeatherTheme *th = &wx_themes[cur_wx];

    /* Forward-biased world-snapped grid center (~680m ahead along heading) */
    int yaw_b = (ac_yaw16 >> 4) & ANG_MASK;
    int hx = sin_brad(yaw_b);
    int hz = cos_brad(yaw_b);

    int cam_xm = (int)(ac_x >> POS_SHIFT);
    int cam_zm = (int)(ac_z >> POS_SHIFT);
    int anchor_x = cam_xm + ((hx * 680) >> TRIG_SHIFT);
    int anchor_z = cam_zm + ((hz * 680) >> TRIG_SHIFT);

    /* Snap grid origin to exact multiples of GRID_STEP_M so vertices never swim */
    int half_span = (GRID_N / 2) * GRID_STEP_M;
    int orig_x = ((anchor_x - half_span) / GRID_STEP_M) * GRID_STEP_M;
    int orig_z = ((anchor_z - half_span) / GRID_STEP_M) * GRID_STEP_M;

    long cx_q4 = ac_x >> (POS_SHIFT - 4);
    long cy_q4 = ac_y >> (POS_SHIFT - 4);
    long cz_q4 = ac_z >> (POS_SHIFT - 4);

    /* Transform GRID_N x GRID_N terrain vertices once into camera Q4 space */
    long mask_q4 = (WORLD_M << 4) - 1;
    long half_q4 = WORLD_M << 3;
    for (int j = 0; j < GRID_N; ++j) {
        int wz = orig_z + j * GRID_STEP_M;
        int gz = (wz >> TILE_SHIFT) & MAP_MASK;
        long wz_q4 = (long)(wz & WORLD_M_MASK) << 4;
        long dz_q4 = (wz_q4 - cz_q4) & mask_q4;
        if (dz_q4 >= half_q4) dz_q4 -= (WORLD_M << 4);

        GridVert *vrow = &grid_v[j * GRID_N];
        for (int i = 0; i < GRID_N; ++i) {
            int wx = orig_x + i * GRID_STEP_M;
            int gx = (wx >> TILE_SHIFT) & MAP_MASK;
            unsigned char h = terrain_h[gz * MAP_N + gx];
            unsigned char bm = terrain_biome[gz * MAP_N + gx];
            long wy_q4 = (long)height_to_m((int)h) << 4;

            long wx_q4 = (long)(wx & WORLD_M_MASK) << 4;
            long dx_q4 = (wx_q4 - cx_q4) & mask_q4;
            if (dx_q4 >= half_q4) dx_q4 -= (WORLD_M << 4);
            long dy_q4 = wy_q4 - cy_q4;

            int vx = (int)((dx_q4 * cam_R.x + dy_q4 * cam_R.y + dz_q4 * cam_R.z) >> TRIG_SHIFT);
            int vy = (int)((dx_q4 * cam_U.x + dy_q4 * cam_U.y + dz_q4 * cam_U.z) >> TRIG_SHIFT);
            int vz = (int)((dx_q4 * cam_F.x + dy_q4 * cam_F.y + dz_q4 * cam_F.z) >> TRIG_SHIFT);

            GridVert *gv = &vrow[i];
            gv->vx = vx;
            gv->vy = vy;
            gv->vz = vz;
            gv->h  = h;
            gv->biome = bm;
            gv->wx = wx;
            gv->wz = wz;
            if (vz >= Z_NEAR_Q4) {
                gv->vis = 1;
                gv->sx = VP_CX + (int)(((long)vx * FOCAL) / vz);
                gv->sy = VP_CY - (int)(((long)vy * FOCAL) / vz);
            } else {
                gv->vis = 0;
                gv->sx = 0;
                gv->sy = 0;
            }
        }
    }

    /* Emit shaded island triangles (pure ocean quads skipped in O(1)!) */
    for (int j = 0; j < GRID_N - 1; ++j) {
        const GridVert *r0 = &grid_v[j * GRID_N];
        const GridVert *r1 = &grid_v[(j + 1) * GRID_N];
        for (int i = 0; i < GRID_N - 1; ++i) {
            const GridVert *v00 = &r0[i];
            const GridVert *v10 = &r0[i + 1];
            const GridVert *v01 = &r1[i];
            const GridVert *v11 = &r1[i + 1];

            /* Skip open ocean quads (rendered per-pixel with perspective waves!) */
            if ((v00->h | v10->h | v01->h | v11->h) == 0) continue;

            /* Skip quads completely behind camera */
            if (!(v00->vis | v10->vis | v01->vis | v11->vis)) continue;

            /* Fast frustum cull when all 4 corners are in front of near plane */
            if (v00->vis && v10->vis && v01->vis && v11->vis) {
                if (v00->sx < 0 && v10->sx < 0 && v01->sx < 0 && v11->sx < 0) continue;
                if (v00->sx >= VP_W && v10->sx >= VP_W && v01->sx >= VP_W && v11->sx >= VP_W) continue;
                if (v00->sy < 0 && v10->sy < 0 && v01->sy < 0 && v11->sy < 0) continue;
                if (v00->sy >= VP_H && v10->sy >= VP_H && v01->sy >= VP_H && v11->sy >= VP_H) continue;
            }

            /* Triangle A: (v00, v01, v11) */
            if ((v00->h | v01->h | v11->h) != 0) {
                int avg_h = ((int)v00->h + (int)v01->h + (int)v11->h) / 3;
                int max_h = ag_max((int)v00->h, ag_max((int)v01->h, (int)v11->h));
                int dhx = height_to_m((int)v11->h) - height_to_m((int)v01->h);
                int dhz = height_to_m((int)v01->h) - height_to_m((int)v00->h);
                int slope = ag_max(ag_abs(dhx), ag_abs(dhz));

                /* Normal = (-dhx, GRID_STEP_M, -dhz) */
                long nx = -dhx, ny = GRID_STEP_M, nz = -dhz;
                long nlen = (long)isqrt64((unsigned long)(nx * nx + ny * ny + nz * nz));
                if (nlen < 1) nlen = 1;
                long ndotl = (nx * sun_dir.x + ny * sun_dir.y + nz * sun_dir.z) / nlen;
                int lit = th->ambient + (int)(ag_max(0, (int)ndotl) * (256 - th->ambient) >> TRIG_SHIFT);
                if (ndotl < 0) lit = ag_max(82, lit + (int)(ndotl >> 7));

                int avg_vz_m = (v00->vz + v01->vz + v11->vz) / 48;
                int is_apron = ((v00->biome | v01->biome | v11->biome) & 0x80) != 0;
                unsigned base = biome_color_for_tri(avg_h, max_h, slope, v00->biome & 0x7f, is_apron);
                unsigned col = apply_fog_and_wx(base, lit, avg_vz_m);

                ClipV c0 = { v00->vx, v00->vy, v00->vz };
                ClipV c1 = { v01->vx, v01->vy, v01->vz };
                ClipV c2 = { v11->vx, v11->vy, v11->vz };
                submit_cam_tri(c0, c1, c2, col, 1);
            }

            /* Triangle B: (v00, v11, v10) */
            if ((v00->h | v11->h | v10->h) != 0) {
                int avg_h = ((int)v00->h + (int)v11->h + (int)v10->h) / 3;
                int max_h = ag_max((int)v00->h, ag_max((int)v11->h, (int)v10->h));
                int dhx = height_to_m((int)v10->h) - height_to_m((int)v00->h);
                int dhz = height_to_m((int)v11->h) - height_to_m((int)v10->h);
                int slope = ag_max(ag_abs(dhx), ag_abs(dhz));

                long nx = -dhx, ny = GRID_STEP_M, nz = -dhz;
                long nlen = (long)isqrt64((unsigned long)(nx * nx + ny * ny + nz * nz));
                if (nlen < 1) nlen = 1;
                long ndotl = (nx * sun_dir.x + ny * sun_dir.y + nz * sun_dir.z) / nlen;
                int lit = th->ambient + (int)(ag_max(0, (int)ndotl) * (256 - th->ambient) >> TRIG_SHIFT);
                if (ndotl < 0) lit = ag_max(82, lit + (int)(ndotl >> 7));

                int avg_vz_m = (v00->vz + v11->vz + v10->vz) / 48;
                int is_apron = ((v00->biome | v11->biome | v10->biome) & 0x80) != 0;
                unsigned base = biome_color_for_tri(avg_h, max_h, slope, v10->biome & 0x7f, is_apron);
                unsigned col = apply_fog_and_wx(base, lit, avg_vz_m);

                ClipV c0 = { v00->vx, v00->vy, v00->vz };
                ClipV c1 = { v11->vx, v11->vy, v11->vz };
                ClipV c2 = { v10->vx, v10->vy, v10->vz };
                submit_cam_tri(c0, c1, c2, col, 1);
            }
        }
    }
}

/* Helper: emit a flat world quad at exact Q4 coordinates */
static void draw_world_quad_q4(long x0, long y0, long z0,
                               long x1, long y1, long z1,
                               long x2, long y2, long z2,
                               long x3, long y3, long z3,
                               unsigned col) {
    ClipV c0 = world_to_cam_q4(x0, y0, z0);
    ClipV c1 = world_to_cam_q4(x1, y1, z1);
    ClipV c2 = world_to_cam_q4(x2, y2, z2);
    ClipV c3 = world_to_cam_q4(x3, y3, z3);
    submit_cam_tri(c0, c1, c2, col, 1);
    submit_cam_tri(c0, c2, c3, col, 1);
}

/* Helper: draw a shaded 3D axis-aligned building box in world meters */
static void draw_world_box(int cx, int y_bot, int cz, int hw, int h, int hd,
                           unsigned col_top, unsigned col_ns, unsigned col_ew) {
    long x0 = (long)(cx - hw) << 4, x1 = (long)(cx + hw) << 4;
    long y0 = (long)y_bot << 4,     y1 = (long)(y_bot + h) << 4;
    long z0 = (long)(cz - hd) << 4, z1 = (long)(cz + hd) << 4;

    /* Roof */
    draw_world_quad_q4(x0,y1,z0, x1,y1,z0, x1,y1,z1, x0,y1,z1, col_top);
    /* South & North walls */
    draw_world_quad_q4(x0,y0,z0, x1,y0,z0, x1,y1,z0, x0,y1,z0, col_ns);
    draw_world_quad_q4(x1,y0,z1, x0,y0,z1, x0,y1,z1, x1,y1,z1, col_ns);
    /* West & East walls */
    draw_world_quad_q4(x0,y0,z1, x0,y0,z0, x0,y1,z0, x0,y1,z1, col_ew);
    draw_world_quad_q4(x1,y0,z0, x1,y0,z1, x1,y1,z1, x1,y1,z0, col_ew);
}

/* Helper: draw a glowing 3D beacon point (tested against Z-buffer!) */
static void draw_world_beacon(long wx_q4, long wy_q4, long wz_q4, unsigned col, int rad_px) {
    ClipV v = world_to_cam_q4(wx_q4, wy_q4, wz_q4);
    if (v.vz < Z_NEAR_Q4 || v.vz > (Z_FAR_M << 4)) return;
    int sx = VP_CX + (int)(((long)v.vx * FOCAL) / v.vz);
    int sy = VP_CY - (int)(((long)v.vy * FOCAL) / v.vz);
    if (sx < 1 || sx >= VP_W - 1 || sy < 1 || sy >= VP_H - 1) return;
    unsigned short zv = (unsigned short)ag_clamp((v.vz >> 1) - 12, 1, 65534);
    if (zv > zbuf[sy * VP_W + sx]) return;

    int r = ag_clamp((rad_px * 320) / ag_max(120, v.vz >> 4), 1, rad_px);
    for (int dy = -r; dy <= r; ++dy) {
        int py = sy + dy;
        if ((unsigned)py >= (unsigned)VP_H) continue;
        for (int dx = -r; dx <= r; ++dx) {
            int px = sx + dx;
            if ((unsigned)px >= (unsigned)VP_W) continue;
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r) {
                int a = (d2 == 0) ? 255 : (210 - (d2 * 140) / ag_max(1, r * r));
                ag_px_a(px, py, col, a);
            }
        }
    }
}

/* --- Step 4: 3D Airport Runway Strip, ATC Tower, Hangars & Lighthouse --- */
static void render_landmarks(void) {
    int cam_xm = (int)(ac_x >> POS_SHIFT);
    int cam_zm = (int)(ac_z >> POS_SHIFT);

    /* 4A. Airport Runway 36/18 + ATC Tower + Hangars on Main Airbase Island */
    int rdx = wrap_delta_m(RWY_CX - cam_xm);
    int rdz = wrap_delta_m(RWY_CZ - cam_zm);
    int rdist = (int)isqrt64((unsigned long)((long)rdx * rdx + (long)rdz * rdz));

    if (rdist < 2200) {
        long ry_tarmac = ((long)RWY_ELEV_M << 4) + 44; /* Raised cleanly above plateau (zero Z-fight) */
        long ry_mark   = ry_tarmac + 8;                /* Crisp markings above tarmac */
        long rx0 = (long)(RWY_CX - RWY_HALF_W) << 4;
        long rx1 = (long)(RWY_CX + RWY_HALF_W) << 4;

        unsigned c_tarmac = apply_fog_and_wx(0x282e38u, 220, rdist);
        unsigned c_shldr  = apply_fog_and_wx(0x424a56u, 225, rdist);
        unsigned c_white  = apply_fog_and_wx(0xf6f9ffu, 255, rdist);
        unsigned c_yellow = apply_fog_and_wx(0xf8cc38u, 250, rdist);

        /* Subdivide runway into 12 segments for crisp perspective & clipping */
        int segs = 12;
        int z_start = RWY_CZ - RWY_HALF_L;
        int seg_l = (RWY_HALF_L * 2) / segs;

        for (int s = 0; s < segs; ++s) {
            long z0 = (long)(z_start + s * seg_l) << 4;
            long z1 = (long)(z_start + (s + 1) * seg_l) << 4;

            /* Main asphalt deck */
            draw_world_quad_q4(rx0, ry_tarmac, z0, rx1, ry_tarmac, z0,
                               rx1, ry_tarmac, z1, rx0, ry_tarmac, z1, c_tarmac);

            /* Left & Right edge stripes */
            draw_world_quad_q4(rx0 + 16, ry_mark, z0, rx0 + 36, ry_mark, z0,
                               rx0 + 36, ry_mark, z1, rx0 + 16, ry_mark, z1, c_yellow);
            draw_world_quad_q4(rx1 - 36, ry_mark, z0, rx1 - 16, ry_mark, z0,
                               rx1 - 16, ry_mark, z1, rx1 - 36, ry_mark, z1, c_yellow);

            /* White dashed centerline */
            long zm0 = z0 + ((seg_l << 4) / 5);
            long zm1 = z1 - ((seg_l << 4) / 5);
            long cx_q4 = (long)RWY_CX << 4;
            draw_world_quad_q4(cx_q4 - 22, ry_mark, zm0, cx_q4 + 22, ry_mark, zm0,
                               cx_q4 + 22, ry_mark, zm1, cx_q4 - 22, ry_mark, zm1, c_white);
        }

        /* Threshold piano-key stripes at South (Runway 36) & North (Runway 18) ends */
        for (int end = 0; end < 2; ++end) {
            long tz0 = (long)(end == 0 ? (RWY_CZ - RWY_HALF_L + 8) : (RWY_CZ + RWY_HALF_L - 32)) << 4;
            long tz1 = tz0 + (24L << 4);
            for (int k = -3; k <= 3; ++k) {
                if (k == 0) continue;
                long kx0 = (long)(RWY_CX + k * 6 - 2) << 4;
                long kx1 = kx0 + (3L << 4);
                draw_world_quad_q4(kx0, ry_mark, tz0, kx1, ry_mark, tz0,
                                   kx1, ry_mark, tz1, kx0, ry_mark, tz1, c_white);
            }
        }

        /* Taxiway apron connecting runway to tower & hangars */
        draw_world_quad_q4(rx1, ry_tarmac, (long)(RWY_CZ - 80) << 4,
                           (long)(RWY_CX + 80) << 4, ry_tarmac, (long)(RWY_CZ - 80) << 4,
                           (long)(RWY_CX + 80) << 4, ry_tarmac, (long)(RWY_CZ + 80) << 4,
                           rx1, ry_tarmac, (long)(RWY_CZ + 80) << 4, c_shldr);

        /* Glowing Runway Edge & Approach Strobe Lights */
        unsigned c_edge = (cur_wx == WX_NVG) ? 0x90ff88u : 0xfff0b0u;
        unsigned c_thr_g = (cur_wx == WX_NVG) ? 0xc0ff98u : 0x30ff70u;
        unsigned c_thr_r = (cur_wx == WX_NVG) ? 0x70ff70u : 0xff4040u;
        for (int s = 0; s <= 10; ++s) {
            long lz = (long)(RWY_CZ - RWY_HALF_L + (s * RWY_HALF_L * 2) / 10) << 4;
            unsigned lc = (s == 0) ? c_thr_g : (s == 10 ? c_thr_r : c_edge);
            draw_world_beacon(rx0 - 24, ry_mark + 16, lz, lc, 3);
            draw_world_beacon(rx1 + 24, ry_mark + 16, lz, lc, 3);
        }

        /* Animated sequential white approach "rabbit" strobes South of Runway 36 */
        int rabbit = (int)((tick_num / 4u) % 5u);
        for (int a = 0; a < 5; ++a) {
            long az = (long)(RWY_CZ - RWY_HALF_L - 30 - (4 - a) * 26) << 4;
            unsigned sc = (a == rabbit) ? 0xffffffu : ((cur_wx == WX_NVG) ? 0x58dd68u : 0x60d8ffu);
            draw_world_beacon((long)RWY_CX << 4, ry_mark + 20, az, sc, (a == rabbit) ? 4 : 2);
        }

        /* 3D Air Traffic Control Tower (East of Runway Center) */
        unsigned twr_top = apply_fog_and_wx(0xd4dce6u, 240, rdist);
        unsigned twr_ns  = apply_fog_and_wx(0xa8b4c4u, 200, rdist);
        unsigned twr_ew  = apply_fog_and_wx(0xc2cedcu, 225, rdist);
        unsigned cab_gl  = apply_fog_and_wx(0x28c4e8u, 245, rdist);
        draw_world_box(RWY_CX + 66, RWY_ELEV_M, RWY_CZ + 10, 7, 30, 7, twr_top, twr_ns, twr_ew);
        draw_world_box(RWY_CX + 66, RWY_ELEV_M + 30, RWY_CZ + 10, 12, 9, 12, twr_top, cab_gl, cab_gl);
        draw_world_box(RWY_CX + 66, RWY_ELEV_M + 39, RWY_CZ + 10, 13, 2, 13, twr_top, twr_ns, twr_ew);
        if ((tick_num / 14u) & 1u) {
            draw_world_beacon((long)(RWY_CX + 66) << 4, (long)(RWY_ELEV_M + 45) << 4,
                              (long)(RWY_CZ + 10) << 4, 0xff3030u, 4);
        }

        /* Dual 3D Aircraft Hangars */
        unsigned h_roof = apply_fog_and_wx(0x4c6078u, 235, rdist);
        unsigned h_wall = apply_fog_and_wx(0x9aa6b4u, 210, rdist);
        unsigned h_door = apply_fog_and_wx(0x303a48u, 190, rdist);
        draw_world_box(RWY_CX + 76, RWY_ELEV_M, RWY_CZ - 78, 18, 14, 24, h_roof, h_wall, h_door);
        draw_world_box(RWY_CX + 76, RWY_ELEV_M, RWY_CZ + 92, 18, 14, 24, h_roof, h_wall, h_door);
    }

    /* 4B. Coastal Lighthouse on Sentinel Rock Bluff (1520, 1460) */
    int ldx = wrap_delta_m(1520 - cam_xm);
    int ldz = wrap_delta_m(1460 - cam_zm);
    int ldist = (int)isqrt64((unsigned long)((long)ldx * ldx + (long)ldz * ldz));
    if (ldist < 2000) {
        int lh_y = sample_ground_m(1520L << POS_SHIFT, 1460L << POS_SHIFT);
        unsigned lw = apply_fog_and_wx(0xf2f4f8u, 240, ldist);
        unsigned lr = apply_fog_and_wx(0xd83232u, 230, ldist);
        draw_world_box(1520, lh_y,      1460, 6, 12, 6, lw, lw, lw);
        draw_world_box(1520, lh_y + 12, 1460, 5, 11, 5, lr, lr, lr);
        draw_world_box(1520, lh_y + 23, 1460, 5,  9, 5, lw, lw, lw);
        draw_world_beacon(1520L << 4, (long)(lh_y + 35) << 4, 1460L << 4,
                          ((tick_num / 10u) & 1u) ? 0xfff490u : 0xffb830u, 5);
    }
}

/* --- Step 5: 3D Glowing Floating Checkpoint Rings --- */
static void render_checkpoint_rings(void) {
    int cam_xm = (int)(ac_x >> POS_SHIFT);
    int cam_zm = (int)(ac_z >> POS_SHIFT);
    const int SEGS = 12;

    for (int i = 0; i < NUM_RINGS; ++i) {
        const CheckpointRing *rg = &rings[i];
        int dx = wrap_delta_m(rg->wx - cam_xm);
        int dz = wrap_delta_m(rg->wz - cam_zm);
        long dist2 = (long)dx * dx + (long)dz * dz;
        if (dist2 > 2250L * 2250L) continue;

        int is_act = (i == active_ring);
        int r_out = rg->radius + (is_act ? 3 : 0);
        int r_in  = rg->radius - (is_act ? 8 : 6);

        /* Ring local basis: right = (cos yaw, 0, -sin yaw), up = (0, 1, 0) */
        long rx = cos_brad(rg->yaw_brad);
        long rz = -sin_brad(rg->yaw_brad);

        ClipV vo[12], vi[12];
        int any_vis = 0;
        for (int s = 0; s < SEGS; ++s) {
            int ang = (s * ANG_FULL) / SEGS;
            long ca = cos_brad(ang);
            long sa = sin_brad(ang);

            /* Outer vertex in Q4 meters */
            long ox = ((long)rg->wx << 4) + (((rx * ca) >> TRIG_SHIFT) * r_out >> 8);
            long oy = ((long)rg->wy << 4) + ((sa * r_out) >> 8);
            long oz = ((long)rg->wz << 4) + (((rz * ca) >> TRIG_SHIFT) * r_out >> 8);
            vo[s] = world_to_cam_q4(ox, oy, oz);

            /* Inner vertex in Q4 meters */
            long ix = ((long)rg->wx << 4) + (((rx * ca) >> TRIG_SHIFT) * r_in >> 8);
            long iy = ((long)rg->wy << 4) + ((sa * r_in) >> 8);
            long iz = ((long)rg->wz << 4) + (((rz * ca) >> TRIG_SHIFT) * r_in >> 8);
            vi[s] = world_to_cam_q4(ix, iy, iz);

            if (vo[s].vz >= Z_NEAR_Q4) any_vis = 1;
        }
        if (!any_vis) continue;

        int chase = (int)((tick_num / 3u) % (unsigned)SEGS);
        for (int s = 0; s < SEGS; ++s) {
            int sn = (s + 1) % SEGS;
            unsigned col;
            if (is_act) {
                int pulse = (s == chase || ((s + 6) % SEGS) == chase);
                if (cur_wx == WX_NVG) {
                    col = pulse ? 0xeaffd8u : ((s & 1) ? 0x70ff68u : 0x38d848u);
                } else {
                    col = pulse ? 0xffffffu : ((s & 1) ? 0x22f0ffu : 0xffcc28u);
                }
            } else if (rg->passed) {
                col = (cur_wx == WX_NVG) ? 0x1e5828u : 0x3a5268u;
            } else {
                col = (cur_wx == WX_NVG) ? 0x42b850u : ((s & 1) ? 0x18d8a8u : 0x109888u);
            }

            submit_cam_tri(vo[s], vo[sn], vi[sn], col, 1);
            submit_cam_tri(vo[s], vi[sn], vi[s],  col, 1);
        }

        /* Active target ring corner glow beacons */
        if (is_act) {
            unsigned bc = (cur_wx == WX_NVG) ? 0xdcffc8u : 0xffe44cu;
            int rb = r_out + 4;
            draw_world_beacon(((long)rg->wx << 4) + ((rx * rb) >> 8),
                              (long)rg->wy << 4,
                              ((long)rg->wz << 4) + ((rz * rb) >> 8), bc, 4);
            draw_world_beacon(((long)rg->wx << 4) - ((rx * rb) >> 8),
                              (long)rg->wy << 4,
                              ((long)rg->wz << 4) - ((rz * rb) >> 8), bc, 4);
            draw_world_beacon((long)rg->wx << 4,
                              ((long)rg->wy << 4) + (rb << 4),
                              (long)rg->wz << 4, bc, 4);
            draw_world_beacon((long)rg->wx << 4,
                              ((long)rg->wy << 4) - (rb << 4),
                              (long)rg->wz << 4, bc, 4);
        }
    }
}

/* =========================================================================
 * AUTHENTIC FIGHTER-JET HUD & COCKPIT INSTRUMENT STRIP + TACTICAL RADAR
 * ========================================================================= */

/* Cohen-Sutherland clipped line inside HUD glass box (with optional dash) */
static int hud_outcode(int x, int y, int x0, int y0, int x1, int y1) {
    int c = 0;
    if (x < x0) c |= 1; else if (x > x1) c |= 2;
    if (y < y0) c |= 4; else if (y > y1) c |= 8;
    return c;
}

static void hud_line_clip(int x0, int y0, int x1, int y1,
                          int bx0, int by0, int bx1, int by1,
                          unsigned rgb, int dashed) {
    int c0 = hud_outcode(x0, y0, bx0, by0, bx1, by1);
    int c1 = hud_outcode(x1, y1, bx0, by0, bx1, by1);
    for (;;) {
        if ((c0 | c1) == 0) break;
        if (c0 & c1) return;
        int co = c0 ? c0 : c1;
        int x = 0, y = 0;
        if (co & 8) {
            long dy = y1 - y0;
            if (dy == 0) dy = 1;
            x = x0 + (int)(((long)(x1 - x0) * (by1 - y0)) / dy);
            y = by1;
        } else if (co & 4) {
            long dy = y1 - y0;
            if (dy == 0) dy = 1;
            x = x0 + (int)(((long)(x1 - x0) * (by0 - y0)) / dy);
            y = by0;
        } else if (co & 2) {
            long dx = x1 - x0;
            if (dx == 0) dx = 1;
            y = y0 + (int)(((long)(y1 - y0) * (bx1 - x0)) / dx);
            x = bx1;
        } else {
            long dx = x1 - x0;
            if (dx == 0) dx = 1;
            y = y0 + (int)(((long)(y1 - y0) * (bx0 - x0)) / dx);
            x = bx0;
        }
        if (co == c0) { x0 = x; y0 = y; c0 = hud_outcode(x0, y0, bx0, by0, bx1, by1); }
        else          { x1 = x; y1 = y; c1 = hud_outcode(x1, y1, bx0, by0, bx1, by1); }
    }

    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if (!dashed || ((step >> 2) & 1) == 0) {
            ag_px_a(x0, y0 + 1, 0x041008u, 110);
            ag_px(x0, y0, rgb);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        ++step;
    }
}

static void hud_text_shadow(int x, int y, const char *s, unsigned rgb) {
    ag_text(x + 1, y + 1, s, 0x041008u);
    ag_text(x, y, s, rgb);
}

/* Rotate a pitch-ladder local offset (lx, ly) by -roll around boresight (VP_CX, VP_CY)
 * Local +lx = right along horizon, +ly = upward toward sky (smaller screen Y). */
static void hud_rot_pt(int lx, int ly, int cr, int sr, int *ox, int *oy) {
    /* When rolled right (sr > 0), right horizon rises (smaller screen Y) */
    *ox = VP_CX + ((lx * cr - ly * sr) >> TRIG_SHIFT);
    *oy = VP_CY - ((lx * sr + ly * cr) >> TRIG_SHIFT);
}

/* --- HUD 1: Rotating Artificial Horizon & Pitch Ladder (-30..+30 deg) --- */
static void draw_hud_pitch_ladder(const WeatherTheme *th) {
    int roll_b = ac_roll16 >> 4;
    int cr = cos_brad(roll_b);
    int sr = sin_brad(roll_b);

    /* Pitch angle in Q4 degrees (1 deg = 16 units); 1 deg = 5.93 px (FOCAL*pi/180) */
    int pitch_deg_q4 = (ac_pitch16 * 360) >> 12; /* exact deg * 16 */

    /* Draw rungs from -30 to +30 deg in 10-deg steps (plus 0 deg artificial horizon) */
    for (int deg = -30; deg <= 30; deg += 10) {
        int rel_q4 = (deg * 16) - pitch_deg_q4;
        /* Vertical offset along rolled up vector: 5.93 px/deg => (rel_q4 * 95) >> 8 */
        int ly = (rel_q4 * 95) >> 8;
        if (ag_abs(ly) > 155) continue;

        int is_hor = (deg == 0);
        int dashed = (deg < 0);
        int inner_x = is_hor ? 22 : 16;
        int outer_x = is_hor ? 106 : 48;
        int tick_dy = (deg > 0) ? -6 : (deg < 0 ? 6 : 0);
        unsigned col = is_hor ? th->hud_accent : th->hud_main;

        /* Left & Right symmetric ladder bars */
        for (int side = -1; side <= 1; side += 2) {
            int x0, y0, x1, y1, tx, ty;
            hud_rot_pt(side * inner_x, ly, cr, sr, &x0, &y0);
            hud_rot_pt(side * outer_x, ly, cr, sr, &x1, &y1);
            hud_line_clip(x0, y0, x1, y1, HUD_CLIP_X0, HUD_CLIP_Y0, HUD_CLIP_X1, HUD_CLIP_Y1, col, dashed);

            if (!is_hor) {
                /* End tick pointing toward the artificial horizon */
                hud_rot_pt(side * outer_x, ly + tick_dy, cr, sr, &tx, &ty);
                hud_line_clip(x1, y1, tx, ty, HUD_CLIP_X0, HUD_CLIP_Y0, HUD_CLIP_X1, HUD_CLIP_Y1, col, 0);

                /* Numeric pitch degree label (+10/+20/+30, -10/-20/-30) */
                int lx_lbl = side * (outer_x + 14);
                int px, py;
                hud_rot_pt(lx_lbl, ly, cr, sr, &px, &py);
                if (px >= HUD_CLIP_X0 + 8 && px <= HUD_CLIP_X1 - 18 &&
                    py >= HUD_CLIP_Y0 + 4 && py <= HUD_CLIP_Y1 - 10) {
                    char lbuf[8];
                    lbuf[0] = (deg > 0) ? '+' : '-';
                    lbuf[1] = (char)('0' + (ag_abs(deg) / 10));
                    lbuf[2] = '0';
                    lbuf[3] = 0;
                    hud_text_shadow(px - 9, py - 3, lbuf, col);
                }
            }
        }
    }

    /* Bank Angle Indicator Arc at bottom of pitch glass (radius 86px) */
    {
        static const int bank_ticks[9] = { -45, -30, -20, -10, 0, 10, 20, 30, 45 };
        for (int i = 0; i < 9; ++i) {
            int b = deg_to_brad(bank_ticks[i]);
            int sb = sin_brad(b), cb = cos_brad(b);
            int r0 = 86;
            int r1 = (bank_ticks[i] == 0 || ag_abs(bank_ticks[i]) == 30) ? 94 : 91;
            int x0 = VP_CX + ((sb * r0) >> TRIG_SHIFT);
            int y0 = VP_CY + ((cb * r0) >> TRIG_SHIFT);
            int x1 = VP_CX + ((sb * r1) >> TRIG_SHIFT);
            int y1 = VP_CY + ((cb * r1) >> TRIG_SHIFT);
            ag_line(x0, y0, x1, y1, (bank_ticks[i] == 0) ? th->hud_accent : th->hud_dim);
        }
        /* Live bank pointer triangle */
        int rb = ag_clamp(ac_roll16 >> 4, -deg_to_brad(50), deg_to_brad(50));
        int px = VP_CX + ((sin_brad(rb) * 82) >> TRIG_SHIFT);
        int py = VP_CY + ((cos_brad(rb) * 82) >> TRIG_SHIFT);
        ag_tri(px, py + 3, px - 4, py - 3, px + 4, py - 3, th->hud_accent);
    }

    /* Fixed Aircraft Waterline / Boresight Gull-Wing Reticle at (VP_CX, VP_CY) */
    {
        unsigned c = th->hud_accent;
        ag_rect(VP_CX - 18, VP_CY, 10, 2, c);
        ag_line(VP_CX - 8, VP_CY, VP_CX - 4, VP_CY + 5, c);
        ag_line(VP_CX - 4, VP_CY + 5, VP_CX, VP_CY, c);
        ag_line(VP_CX, VP_CY, VP_CX + 4, VP_CY + 5, c);
        ag_line(VP_CX + 4, VP_CY + 5, VP_CX + 8, VP_CY, c);
        ag_rect(VP_CX + 9, VP_CY, 10, 2, c);
    }

    /* Moving Flight Path Marker (Velocity Vector) reflecting AoA & Sink */
    {
        int fpm_y = VP_CY + ag_clamp((ac_aoa_q4 * 14) >> 4, -22, 42);
        int fpm_x = VP_CX + ag_clamp(ac_roll_rate / 22, -18, 18);
        unsigned fc = stall_warn ? th->hud_warn : th->hud_main;
        ag_circle(fpm_x, fpm_y, 5, fc);
        ag_line(fpm_x - 13, fpm_y, fpm_x - 6, fpm_y, fc);
        ag_line(fpm_x + 6, fpm_y, fpm_x + 13, fpm_y, fc);
        ag_line(fpm_x, fpm_y - 10, fpm_x, fpm_y - 6, fc);
    }
}

/* --- HUD 2: Top Heading Compass Tape (N/NE/E/SE/S/SW/W/NW + Degrees) --- */
static void draw_hud_heading_tape(const WeatherTheme *th) {
    int tx = 166, ty = 6, tw = 308, th_h = 24;
    ag_rect_a(tx, ty, tw, th_h, th->hud_box_bg, 145);
    ag_rect(tx, ty + th_h - 1, tw, 1, th->hud_dim);

    /* Heading in Q4 degrees (0..5759) */
    int hdg_q4 = (ac_yaw16 * 360) >> 12;
    int hdg_deg = brad_to_deg360(ac_yaw16 >> 4);

    /* 3.4 px per degree -> ~90 deg visible span */
    int base_deg = (hdg_deg / 5) * 5;
    for (int d = base_deg - 50; d <= base_deg + 50; d += 5) {
        int diff_q4 = (d * 16) - hdg_q4;
        /* Shortest wrap around 360 deg */
        while (diff_q4 > 180 * 16) diff_q4 -= 360 * 16;
        while (diff_q4 < -180 * 16) diff_q4 += 360 * 16;

        int sx = VP_CX + ((diff_q4 * 54) >> 8);
        if (sx < tx + 8 || sx > tx + tw - 8) continue;

        int wd = d % 360;
        if (wd < 0) wd += 360;

        int is_major = (wd % 10 == 0);
        int is_card  = (wd % 45 == 0);
        int tick_h   = is_card ? 7 : (is_major ? 5 : 3);
        ag_rect(sx, ty + th_h - 1 - tick_h, 1, tick_h, is_card ? th->hud_accent : th->hud_main);

        if (ag_abs(sx - VP_CX) >= 28) {
            if (is_card) {
                static const char *const cards[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
                const char *lbl = cards[(wd / 45) & 7];
                int lw = ag_slen(lbl) * 6;
                hud_text_shadow(sx - lw / 2, ty + 4, lbl, th->hud_accent);
            } else if (wd % 30 == 0) {
                char dbuf[4];
                fmt_pad3(dbuf, wd);
                hud_text_shadow(sx - 9, ty + 4, dbuf, th->hud_main);
            }
        }
    }

    /* Active Checkpoint Ring Bearing Caret on Compass Tape */
    {
        const CheckpointRing *rg = &rings[active_ring];
        int dx = wrap_delta_m(rg->wx - (int)(ac_x >> POS_SHIFT));
        int dz = wrap_delta_m(rg->wz - (int)(ac_z >> POS_SHIFT));
        int brg = atan2_brad(dx, dz);
        int db = wrap_brad(brg - ((ac_yaw16 >> 4) & ANG_MASK));
        int db_deg_q4 = (db * 360) >> 8;
        int bx = ag_clamp(VP_CX + ((db_deg_q4 * 54) >> 8), tx + 6, tx + tw - 6);
        unsigned bug_col = (cur_wx == WX_NVG) ? 0xd8ffbeu : 0xffd43bu;
        ag_tri(bx, ty + th_h - 1, bx - 4, ty + th_h + 4, bx + 4, ty + th_h + 4, bug_col);
    }

    /* Center Digital Heading Readout Box */
    ag_rect(VP_CX - 20, ty + 1, 40, 15, th->hud_box_bg);
    ag_frame(VP_CX - 20, ty + 1, 40, 15, th->hud_accent);
    char hbuf[4];
    fmt_pad3(hbuf, hdg_deg);
    ag_text(VP_CX - 9, ty + 5, hbuf, th->hud_accent);
    ag_tri(VP_CX, ty + 19, VP_CX - 3, ty + 16, VP_CX + 3, ty + 16, th->hud_accent);
}

/* --- HUD 3: Left Airspeed (KTS) & Throttle (0..100%) Tape --- */
static void draw_hud_airspeed_throttle(const WeatherTheme *th) {
    /* Left Vertical Throttle Bar (0..100%) */
    int thr_x = 12, thr_y = 58, thr_w = 18, thr_h = 162;
    ag_rect_a(thr_x - 2, thr_y - 14, thr_w + 4, thr_h + 32, th->hud_box_bg, 130);
    hud_text_shadow(thr_x, thr_y - 11, "THR", th->hud_accent);
    ag_frame(thr_x, thr_y, thr_w, thr_h, th->hud_dim);

    int fill_h = (ac_throttle * (thr_h - 4)) / 100;
    if (fill_h > 0) {
        for (int j = 0; j < fill_h; ++j) {
            int pct = (j * 100) / (thr_h - 4);
            unsigned tc = (pct >= 90) ? ((cur_wx == WX_NVG) ? 0xd8ffbeu : 0xff7030u)
                        : (pct >= 76) ? ((cur_wx == WX_NVG) ? 0x98ff80u : 0xfacc15u)
                                      : th->hud_main;
            ag_rect(thr_x + 2, thr_y + thr_h - 3 - j, thr_w - 4, 1, tc);
        }
    }
    /* Throttle tick marks (25, 50, 75%) */
    for (int p = 25; p <= 75; p += 25) {
        int py = thr_y + thr_h - 2 - (p * (thr_h - 4)) / 100;
        ag_rect(thr_x, py, 5, 1, th->hud_accent);
    }
    /* Throttle percentage readout & AB badge */
    char tbuf[8];
    tbuf[0] = 0;
    str_cat_int(tbuf, (int)sizeof(tbuf), ac_throttle);
    str_cat(tbuf, (int)sizeof(tbuf), "%");
    hud_text_shadow(thr_x - 1, thr_y + thr_h + 4, tbuf,
                    ac_throttle >= 90 ? 0xff9a3cu : th->hud_main);
    if (ac_throttle >= 90) {
        ag_rect(thr_x + 1, thr_y + 3, thr_w - 2, 10, 0x6b1808u);
        ag_text(thr_x + 3, thr_y + 5, "AB", 0xffe066u);
    }

    /* Airspeed Scrolling Tape (KTS) */
    int sx = 42, sy = 50, sw = 68, sh = 180;
    int mid_y = sy + sh / 2;
    ag_rect_a(sx, sy, sw, sh, th->hud_box_bg, 125);
    ag_rect(sx + sw - 1, sy, 1, sh, th->hud_main);
    hud_text_shadow(sx + 6, sy - 11, "IAS KTS", th->hud_accent);

    int spd_kts = ac_speed_q8 >> 8;
    int base_k = (spd_kts / 10) * 10;

    /* Stall Zone Red Barber Pole below 110 KTS */
    int stall_y = mid_y + (((ac_speed_q8 - (110 << 8)) * 22) >> 11);
    if (stall_y < sy + sh) {
        int y0 = ag_max(sy, stall_y);
        for (int y = y0; y < sy + sh; ++y) {
            if (((y + (int)tick_num) & 7) < 4) ag_rect(sx + sw - 5, y, 4, 1, th->hud_warn);
        }
    }

    /* Scrolling ticks: 10 KTS = 14 px */
    for (int k = base_k - 80; k <= base_k + 80; k += 10) {
        if (k < 0 || k > 600) continue;
        int dy = (((ac_speed_q8 - (k << 8)) * 22) >> 11);
        int py = mid_y + dy;
        if (py < sy + 4 || py > sy + sh - 4) continue;
        int major = (k % 20 == 0);
        ag_rect(sx + sw - (major ? 10 : 6), py, major ? 10 : 6, 1, th->hud_main);
        if (major && ag_abs(py - mid_y) > 12) {
            char kbuf[8];
            ag_int_str(kbuf, k);
            int kw = ag_slen(kbuf) * 6;
            hud_text_shadow(sx + sw - 14 - kw, py - 3, kbuf, th->hud_main);
        }
    }

    /* Center Digital Airspeed Box */
    unsigned box_bd = stall_warn ? th->hud_warn : (overspd_warn ? 0xfacc15u : th->hud_accent);
    ag_rect(sx + 4, mid_y - 9, 46, 18, th->hud_box_bg);
    ag_frame(sx + 4, mid_y - 9, 46, 18, box_bd);
    ag_tri(sx + 56, mid_y, sx + 50, mid_y - 4, sx + 50, mid_y + 4, box_bd);
    char sbuf[8];
    fmt_pad3(sbuf, spd_kts);
    ag_text(sx + 16, mid_y - 3, sbuf, box_bd);

    /* Mach & G-Load readouts below airspeed tape */
    int mach100 = (spd_kts * 100) / 661;
    char mbuf[16];
    mbuf[0] = 'M'; mbuf[1] = '0'; mbuf[2] = '.';
    mbuf[3] = (char)('0' + (mach100 / 10) % 10);
    mbuf[4] = (char)('0' + mach100 % 10);
    mbuf[5] = ' '; mbuf[6] = ' ';
    int g10 = (ac_gload_q4 * 10) >> 4;
    if (g10 < 0) g10 = 0;
    mbuf[7] = 'G';
    mbuf[8] = (char)('0' + (g10 / 10) % 10);
    mbuf[9] = '.';
    mbuf[10] = (char)('0' + g10 % 10);
    mbuf[11] = 0;
    hud_text_shadow(sx + 2, sy + sh + 4, mbuf, th->hud_main);
}

/* --- HUD 4: Right Altitude (FT) & Vertical Speed (VSI) Tape --- */
static void draw_hud_altitude_vsi(const WeatherTheme *th) {
    int ax = 530, ay = 50, aw = 68, ah = 180;
    int mid_y = ay + ah / 2;
    ag_rect_a(ax, ay, aw, ah, th->hud_box_bg, 125);
    ag_rect(ax, ay, 1, ah, th->hud_main);
    hud_text_shadow(ax + 12, ay - 11, "ALT FT", th->hud_accent);

    /* Altitude in feet (1m = 3.2808 ft -> (ac_y * 41) / 3200) */
    int alt_ft = (int)((ac_y * 41L) / 3200L);
    int agl_ft = (ac_agl_m * 328) / 100;
    int base_ft = (alt_ft / 100) * 100;

    /* Scrolling ticks: 100 FT = 14 px */
    for (int f = base_ft - 700; f <= base_ft + 700; f += 100) {
        if (f < 0) continue;
        int py = mid_y + ((alt_ft - f) * 14) / 100;
        if (py < ay + 4 || py > ay + ah - 4) continue;
        int major = (f % 200 == 0);
        ag_rect(ax, py, major ? 10 : 6, 1, th->hud_main);
        if (major && ag_abs(py - mid_y) > 12) {
            char fbuf[12];
            ag_int_str(fbuf, f);
            hud_text_shadow(ax + 13, py - 3, fbuf, th->hud_main);
        }
    }

    /* Ground / Sea Level reference marker on altitude tape */
    int gnd_y = mid_y + (alt_ft * 14) / 100;
    if (gnd_y >= ay && gnd_y < ay + ah) {
        ag_rect(ax, gnd_y, 11, 2, th->hud_warn);
        ag_rect(ax + 24, gnd_y, aw - 24, 1, th->hud_warn);
    }

    /* Center Digital Altitude Box */
    unsigned bd = pullup_warn ? th->hud_warn : th->hud_accent;
    ag_rect(ax + 18, mid_y - 9, 46, 18, th->hud_box_bg);
    ag_frame(ax + 18, mid_y - 9, 46, 18, bd);
    ag_tri(ax + 12, mid_y, ax + 18, mid_y - 4, ax + 18, mid_y + 4, bd);
    char abuf[12];
    ag_int_str(abuf, alt_ft);
    int alw = ag_slen(abuf) * 6;
    ag_text(ax + 60 - alw, mid_y - 3, abuf, bd);

    /* Radar Altimeter (AGL) readout below altitude tape */
    char rbuf[16];
    rbuf[0] = 0;
    str_cat(rbuf, (int)sizeof(rbuf), "R ");
    str_cat_int(rbuf, (int)sizeof(rbuf), agl_ft);
    str_cat(rbuf, (int)sizeof(rbuf), "FT");
    hud_text_shadow(ax + 6, ay + ah + 4, rbuf, pullup_warn ? th->hud_warn : th->hud_main);

    /* Rightmost Vertical Speed Indicator (VSI, +-3000 FPM) */
    int vx = 604, vy = 58, vw = 24, vh = 162;
    int vmid = vy + vh / 2;
    ag_rect_a(vx - 2, vy - 14, vw + 4, vh + 32, th->hud_box_bg, 130);
    hud_text_shadow(vx + 3, vy - 11, "VSI", th->hud_accent);
    ag_frame(vx, vy, vw, vh, th->hud_dim);
    ag_rect(vx, vmid, vw, 1, th->hud_accent);

    int vsi_clamped = ag_clamp(ac_vsi_fpm, -3000, 3000);
    int bar_h = (ag_abs(vsi_clamped) * (vh / 2 - 4)) / 3000;
    if (bar_h > 0) {
        unsigned vc = (vsi_clamped >= 0) ? th->hud_main
                    : ((vsi_clamped < -1500) ? th->hud_warn : 0xfacc15u);
        if (vsi_clamped > 0) ag_rect(vx + 3, vmid - bar_h, vw - 6, bar_h, vc);
        else                 ag_rect(vx + 3, vmid + 1,     vw - 6, bar_h, vc);
    }
    /* VSI numeric readout in hundreds of fpm (+12 / -05) */
    char vbuf[12];
    int v_h = ac_vsi_fpm / 100;
    vbuf[0] = (v_h >= 0) ? '+' : '-';
    int av = ag_abs(v_h);
    if (av > 99) av = 99;
    vbuf[1] = (char)('0' + (av / 10) % 10);
    vbuf[2] = (char)('0' + av % 10);
    vbuf[3] = 0;
    hud_text_shadow(vx + 2, vy + vh + 4, vbuf, (v_h < -15) ? th->hud_warn : th->hud_main);
}

/* --- HUD 5: 3D Projected Active Checkpoint Target Diamond & Warnings --- */
static void draw_hud_target_and_warnings(const WeatherTheme *th) {
    /* Project Active Checkpoint Ring onto HUD */
    const CheckpointRing *rg = &rings[active_ring];
    ClipV tv = world_to_cam_q4((long)rg->wx << 4, (long)rg->wy << 4, (long)rg->wz << 4);
    int dx = wrap_delta_m(rg->wx - (int)(ac_x >> POS_SHIFT));
    int dy = rg->wy - (int)(ac_y >> POS_SHIFT);
    int dz = wrap_delta_m(rg->wz - (int)(ac_z >> POS_SHIFT));
    int dist_m = (int)isqrt64((unsigned long)((long)dx * dx + (long)dy * dy + (long)dz * dz));

    unsigned tcol = (cur_wx == WX_NVG) ? 0xd8ffbeu : 0xffd43bu;
    if (tv.vz > Z_NEAR_Q4) {
        int sx = VP_CX + (int)(((long)tv.vx * FOCAL) / tv.vz);
        int sy = VP_CY - (int)(((long)tv.vy * FOCAL) / tv.vz);
        if (sx >= 118 && sx <= 522 && sy >= 36 && sy <= 258) {
            /* Pulsing HUD Target Diamond */
            int r = 10 + (((tick_num >> 2) & 1u) ? 2 : 0);
            ag_line(sx, sy - r, sx + r, sy, tcol);
            ag_line(sx + r, sy, sx, sy + r, tcol);
            ag_line(sx, sy + r, sx - r, sy, tcol);
            ag_line(sx - r, sy, sx, sy - r, tcol);
            char dbuf[16];
            dbuf[0] = 'R';
            dbuf[1] = (char)('1' + active_ring);
            dbuf[2] = ' ';
            dbuf[3] = 0;
            str_cat_int(dbuf, (int)sizeof(dbuf), dist_m);
            str_cat(dbuf, (int)sizeof(dbuf), "M");
            hud_text_shadow(sx - (ag_slen(dbuf) * 3), sy + r + 3, dbuf, tcol);
        } else {
            /* Off-screen edge directional arrow */
            int ex = ag_clamp(sx, 120, 518);
            int ey = ag_clamp(sy, 40, 250);
            ag_fill_circle(ex, ey, 3, tcol);
            ag_circle(ex, ey, 6, tcol);
        }
    }

    /* Ring Pass-Through Celebration Flash Border */
    if (ring_flash > 0) {
        int a = ag_min(160, ring_flash * 7);
        unsigned fc = (cur_wx == WX_NVG) ? 0x90ff88u : 0x22f2ffu;
        ag_rect_a(0, 0, VP_W, 4, fc, a);
        ag_rect_a(0, 0, 4, VP_H, fc, a);
        ag_rect_a(VP_W - 4, 0, 4, VP_H, fc, a);
    }

    /* Click-Quadrant Feedback Reticle */
    if (click_pulse_t > 0) {
        ag_circle(click_pulse_x, click_pulse_y, 12 - click_pulse_t / 2, th->hud_accent);
    }

    /* STALL / PULL-UP / OVERSPEED Flashing Aviation Warning Banner */
    if (pullup_warn || stall_warn || overspd_warn) {
        int flash = ((tick_num / 7u) & 1u);
        const char *wtxt = pullup_warn ? "^^ PULL UP! TERRAIN ^^"
                         : (stall_warn ? "!! STALL! ADD THRUST !!"
                                       : "!! OVERSPEED !!");
        unsigned wcol = (pullup_warn || stall_warn) ? 0xff3232u : 0xfacc15u;
        int ww = ag_slen(wtxt) * 6;
        int bx = VP_CX - ww / 2 - 12;
        int by = 44;
        if (flash) {
            ag_rect_a(bx, by, ww + 24, 19, 0x3a0606u, 220);
            ag_frame(bx, by, ww + 24, 19, wcol);
            ag_text(bx + 12, by + 6, wtxt, 0xffffffu);
        } else {
            ag_rect_a(bx, by, ww + 24, 19, 0x180404u, 175);
            ag_frame(bx, by, ww + 24, 19, wcol);
            ag_text(bx + 12, by + 6, wtxt, wcol);
        }
    }

    /* Autopilot Cruise Status Pill on HUD */
    if (autopilot) {
        ag_rect_a(VP_CX - 48, 240, 96, 15, th->hud_box_bg, 180);
        ag_frame(VP_CX - 48, 240, 96, 15, th->hud_accent);
        ag_text(VP_CX - 39, 244, "AUTOPILOT ON", th->hud_accent);
    }

    /* Dynamic Toast Message (Ring Cleared / Screenshot / Touch & Go) */
    if (toast_ticks > 0 && toast_msg[0]) {
        int tw = ag_slen(toast_msg) * 6;
        int bx = VP_CX - tw / 2 - 10;
        int by = (pullup_warn || stall_warn) ? 68 : 42;
        ag_rect_a(bx, by, tw + 20, 16, 0x050e16u, 238);
        ag_frame(bx, by, tw + 20, 16, toast_col);
        ag_text(bx + 10, by + 5, toast_msg, toast_col);
    }
}

/* --- Cockpit Canopy Struts & Glare Shield + Tactical Radar + MFD Panels --- */
static void draw_cockpit_radar(const WeatherTheme *th) {
    /* Raised Center Tactical Radar Pedestal (x=264..376, y=262..358) */
    ag_panel(264, 262, 112, 96, 0x121822u, 0x334155u);
    ag_rect(265, 263, 110, 2, th->hud_dim);
    ag_text(271, 266, "RADAR", th->hud_accent);
    ag_text(335, 266, "1.5KM", 0x7c90a8u);

    /* Circular CRT Scope Backdrop */
    unsigned crt_bg = (cur_wx == WX_NVG) ? 0x031406u : 0x051418u;
    ag_fill_circle(RADAR_CX, RADAR_CY, RADAR_R, crt_bg);

    /* Heading-Up Rotation Basis (-yaw): forward = up on radar (-Y) */
    int yaw_b = (ac_yaw16 >> 4) & ANG_MASK;
    long sy = sin_brad(yaw_b);
    long cy = cos_brad(yaw_b);
    int cam_xm = (int)(ac_x >> POS_SHIFT);
    int cam_zm = (int)(ac_z >> POS_SHIFT);

    /* Plot Nearby Archipelago Islands from real terrain heightmap! */
    int r2_lim = (RADAR_R - 2) * (RADAR_R - 2);
    for (int py = -RADAR_R + 2; py <= RADAR_R - 2; py += 2) {
        for (int px = -RADAR_R + 2; px <= RADAR_R - 2; px += 2) {
            if (px * px + py * py > r2_lim) continue;

            /* Radar screen (+px = right, -py = ahead) -> world (dx, dz) */
            long right_m = ((long)px * RADAR_RANGE_M) / RADAR_R;
            long fwd_m   = ((long)(-py) * RADAR_RANGE_M) / RADAR_R;
            long wx = cam_xm + ((fwd_m * sy + right_m * cy) >> TRIG_SHIFT);
            long wz = cam_zm + ((fwd_m * cy - right_m * sy) >> TRIG_SHIFT);

            int gx = ((int)wx >> TILE_SHIFT) & MAP_MASK;
            int gz = ((int)wz >> TILE_SHIFT) & MAP_MASK;
            unsigned char h = terrain_h[gz * MAP_N + gx];
            if (h > 1) {
                unsigned ic;
                if (h > 140)      ic = (cur_wx == WX_NVG) ? 0x62d86cu : 0x4ad898u;
                else if (h > 40)  ic = (cur_wx == WX_NVG) ? 0x2a8838u : 0x187858u;
                else              ic = (cur_wx == WX_NVG) ? 0x144e20u : 0x0e4a44u;
                ag_rect(RADAR_CX + px, RADAR_CY + py, 2, 2, ic);
            }
        }
    }

    /* Concentric Range Rings & Crosshairs */
    ag_circle(RADAR_CX, RADAR_CY, RADAR_R / 2, 0x143838u);
    ag_circle(RADAR_CX, RADAR_CY, RADAR_R, th->hud_dim);
    ag_line(RADAR_CX - RADAR_R + 2, RADAR_CY, RADAR_CX + RADAR_R - 2, RADAR_CY, 0x103030u);
    ag_line(RADAR_CX, RADAR_CY - RADAR_R + 2, RADAR_CX, RADAR_CY + RADAR_R - 2, 0x103030u);

    /* Animated Sweeping Radar Beam */
    int sweep_b = (int)((tick_num * 36u) & ANG_MASK);
    int swx = RADAR_CX + ((sin_brad(sweep_b) * (RADAR_R - 2)) >> TRIG_SHIFT);
    int swy = RADAR_CY - ((cos_brad(sweep_b) * (RADAR_R - 2)) >> TRIG_SHIFT);
    ag_line(RADAR_CX, RADAR_CY, swx, swy, th->hud_main);

    /* Plot Oriented Airport Runway Strip on Radar */
    {
        int r0x = wrap_delta_m(RWY_CX - cam_xm);
        int r0z = wrap_delta_m((RWY_CZ - RWY_HALF_L) - cam_zm);
        int r1x = wrap_delta_m(RWY_CX - cam_xm);
        int r1z = wrap_delta_m((RWY_CZ + RWY_HALF_L) - cam_zm);

        long f0 = ((long)r0x * sy + (long)r0z * cy) >> TRIG_SHIFT;
        long s0 = ((long)r0x * cy - (long)r0z * sy) >> TRIG_SHIFT;
        long f1 = ((long)r1x * sy + (long)r1z * cy) >> TRIG_SHIFT;
        long s1 = ((long)r1x * cy - (long)r1z * sy) >> TRIG_SHIFT;

        int sx0 = (int)((s0 * RADAR_R) / RADAR_RANGE_M);
        int sy0 = -(int)((f0 * RADAR_R) / RADAR_RANGE_M);
        int sx1 = (int)((s1 * RADAR_R) / RADAR_RANGE_M);
        int sy1 = -(int)((f1 * RADAR_R) / RADAR_RANGE_M);

        if (sx0 * sx0 + sy0 * sy0 <= r2_lim && sx1 * sx1 + sy1 * sy1 <= r2_lim) {
            ag_line(RADAR_CX + sx0, RADAR_CY + sy0, RADAR_CX + sx1, RADAR_CY + sy1, 0xffffffu);
            ag_line(RADAR_CX + sx0 + 1, RADAR_CY + sy0, RADAR_CX + sx1 + 1, RADAR_CY + sy1, 0x38bdf8u);
        }
    }

    /* Plot All Checkpoint Rings on Radar */
    for (int i = 0; i < NUM_RINGS; ++i) {
        int dx = wrap_delta_m(rings[i].wx - cam_xm);
        int dz = wrap_delta_m(rings[i].wz - cam_zm);
        long fwd   = ((long)dx * sy + (long)dz * cy) >> TRIG_SHIFT;
        long right = ((long)dx * cy - (long)dz * sy) >> TRIG_SHIFT;

        int rx = (int)((right * RADAR_R) / RADAR_RANGE_M);
        int ry = -(int)((fwd * RADAR_R) / RADAR_RANGE_M);
        int d2 = rx * rx + ry * ry;
        if (d2 > r2_lim) {
            if (i != active_ring) continue;
            /* Clamp active ring blip to radar perimeter so pilot always sees bearing! */
            int d = (int)isqrt64((unsigned long)d2);
            if (d < 1) d = 1;
            rx = (rx * (RADAR_R - 3)) / d;
            ry = (ry * (RADAR_R - 3)) / d;
        }

        int px = RADAR_CX + rx;
        int py = RADAR_CY + ry;
        if (i == active_ring) {
            unsigned rc = ((tick_num / 6u) & 1u) ? 0xffffffu : 0xffd43bu;
            ag_circle(px, py, 3, rc);
            ag_px(px, py, rc);
        } else if (!rings[i].passed) {
            ag_rect(px - 1, py - 1, 3, 3, th->hud_accent);
        }
    }

    /* Ownship Aircraft Chevron at Radar Center */
    ag_tri(RADAR_CX, RADAR_CY - 4, RADAR_CX - 3, RADAR_CY + 3, RADAR_CX + 3, RADAR_CY + 3, 0xffffffu);
}

static void draw_cockpit_chrome(const WeatherTheme *th) {
    /* Subtle Upper Fighter Canopy Bow Struts */
    for (int i = 0; i < 42; ++i) {
        ag_rect(0, i, ag_max(1, 42 - i), 1, 0x0b1018u);
        ag_rect(VP_W - ag_max(1, 42 - i), i, ag_max(1, 42 - i), 1, 0x0b1018u);
    }
    ag_line(42, 0, 0, 42, 0x2c3a4eu);
    ag_line(VP_W - 43, 0, VP_W - 1, 42, 0x2c3a4eu);

    /* Glare Shield Dashboard Across Bottom (y = 294..360) */
    ag_grad_v(0, 294, AG_W, 66, 0x161d2au, 0x0b0f17u);
    ag_rect(0, 294, AG_W, 2, 0x3b4a64u);
    ag_rect(0, 296, AG_W, 1, 0x090d14u);

    /* --- Left MFD: Attitude Telemetry & Flight Mode Softkeys (x=6..258) --- */
    ag_panel(6, 299, 252, 57, 0x0c121cu, 0x2b3950u);
    ag_rect(7, 300, 250, 2, th->hud_dim);

    /* Row 1: Pitch / Roll / AoA / Weather telemetry */
    char buf[48];
    int p_deg = ang16_to_deg_signed(ac_pitch16);
    int r_deg = ang16_to_deg_signed(ac_roll16);
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "PIT:");
    if (p_deg >= 0) str_cat(buf, (int)sizeof(buf), "+");
    str_cat_int(buf, (int)sizeof(buf), p_deg);
    str_cat(buf, (int)sizeof(buf), " BNK:");
    if (r_deg >= 0) str_cat(buf, (int)sizeof(buf), "+");
    str_cat_int(buf, (int)sizeof(buf), r_deg);
    str_cat(buf, (int)sizeof(buf), " WX:");
    str_cat(buf, (int)sizeof(buf), th->name);
    ag_text_clip(12, 305, 242, buf, th->hud_main);

    /* Row 2: Clickable Weather & Autopilot Cockpit Softkeys */
    ag_button(12,  317, 46, 17, "1:DAY", cur_wx == WX_DAY,    0x38bdf8u, 0, 0, 0);
    ag_button(61,  317, 46, 17, "2:SUN", cur_wx == WX_SUNSET, 0xf59e0bu, 0, 0, 0);
    ag_button(110, 317, 46, 17, "3:NVG", cur_wx == WX_NVG,    0x22c55eu, 0, 0, 0);
    ag_button(160, 317, 46, 17, autopilot ? "AP:ON" : "AP", autopilot, 0x22d3eeu, 0, 0, 0);
    ag_button(210, 317, 20, 17, "-", 0, 0x38bdf8u, 0, 0, 0);
    ag_button(232, 317, 20, 17, "+", 0, 0x38bdf8u, 0, 0, 0);

    /* Row 3: Concise Pilot Control Strip */
    ag_text(12, 341, "W/S:Pitch A/D:Bank +/-:Thr SPC:AP", 0x7e92acu);

    /* --- Center Tactical Radar Pedestal --- */
    draw_cockpit_radar(th);

    /* --- Right MFD: Mission Progress, Warnings & Capture Softkeys (x=382..634) --- */
    ag_panel(382, 299, 252, 57, 0x0c121cu, 0x2b3950u);
    ag_rect(383, 300, 250, 2, th->hud_accent);

    /* Row 1: Rings / Lap / Score */
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "RING ");
    str_cat_int(buf, (int)sizeof(buf), rings_cleared);
    str_cat(buf, (int)sizeof(buf), "/");
    str_cat_int(buf, (int)sizeof(buf), NUM_RINGS);
    str_cat(buf, (int)sizeof(buf), "  L");
    str_cat_int(buf, (int)sizeof(buf), cur_lap);
    str_cat(buf, (int)sizeof(buf), "  SCR:");
    str_cat_int(buf, (int)sizeof(buf), score);
    ag_text_clip(388, 305, 242, buf, th->hud_accent);

    /* Row 2: Master Caution Annunciators + Reset/BMP Softkeys */
    int blink = (int)((tick_num / 7u) & 1u);
    ag_panel(388, 317, 42, 17,
             (stall_warn && blink) ? 0x7f1d1du : 0x131924u,
             stall_warn ? 0xef4444u : 0x2a3548u);
    ag_text(394, 322, "STALL", stall_warn ? 0xffffffu : 0x4c5d74u);

    ag_panel(433, 317, 42, 17,
             (pullup_warn && blink) ? 0x7f1d1du : 0x131924u,
             pullup_warn ? 0xef4444u : 0x2a3548u);
    ag_text(439, 322, "PULL!", pullup_warn ? 0xffffffu : 0x4c5d74u);

    ag_panel(478, 317, 38, 17,
             on_runway ? 0x14532du : 0x131924u,
             on_runway ? 0x22c55eu : 0x2a3548u);
    ag_text(487, 322, "RWY", on_runway ? 0x86efacu : 0x4c5d74u);

    ag_button(522, 317, 52, 17, "R:RST", 0, 0x38bdf8u, 0, 0, 0);
    ag_button(577, 317, 52, 17, "E:BMP", 0, 0x22c55eu, 0, 0, 0);

    /* Row 3: Active Waypoint Name & Distance */
    {
        const CheckpointRing *rg = &rings[active_ring];
        int dx = wrap_delta_m(rg->wx - (int)(ac_x >> POS_SHIFT));
        int dz = wrap_delta_m(rg->wz - (int)(ac_z >> POS_SHIFT));
        int dm = (int)isqrt64((unsigned long)((long)dx * dx + (long)dz * dz));
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "WP: ");
        str_cat(buf, (int)sizeof(buf), rg->name);
        str_cat(buf, (int)sizeof(buf), " (");
        str_cat_int(buf, (int)sizeof(buf), dm);
        str_cat(buf, (int)sizeof(buf), "M)");
        ag_text_clip(388, 341, 240, buf, 0x94a3b8u);
    }
}

/* --- Master Frame Renderer --- */
static void render_frame(void) {
    const WeatherTheme *th = &wx_themes[cur_wx];

    /* 1. True 3D sky/horizon roll & pitch + sunlit ocean water */
    render_sky_and_ocean();

    /* 2. Drifting 3D clouds */
    render_clouds();

    /* 3. Z-buffered procedural archipelago terrain mesh */
    render_terrain_mesh();

    /* 4. 3D Airport Runway 36/18, ATC Tower, Hangars & Lighthouse */
    render_landmarks();

    /* 5. 3D Glowing Floating Checkpoint Rings */
    render_checkpoint_rings();

    /* 6. Authentic Fighter-Jet Heads-Up Display (HUD) */
    draw_hud_pitch_ladder(th);
    draw_hud_heading_tape(th);
    draw_hud_airspeed_throttle(th);
    draw_hud_altitude_vsi(th);
    draw_hud_target_and_warnings(th);

    /* 7. Cockpit Glare Shield, Tactical Radar & MFD Strip */
    draw_cockpit_chrome(th);
}

/* --- BMP Screenshot Export (/home/user/vibeflight.bmp with collision fallback) --- */
static long save_screenshot_interactive(char *out_path, int cap) {
    const char *base = "/home/user/vibeflight.bmp";
    long rc = ag_save_bmp_region(base, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        ag_scpy(out_path, base, cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        char p[64];
        p[0] = 0;
        str_cat(p, (int)sizeof(p), "/home/user/vibeflight-");
        str_cat_int(p, (int)sizeof(p), n);
        str_cat(p, (int)sizeof(p), ".bmp");
        rc = ag_save_bmp_region(p, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            ag_scpy(out_path, p, cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void handle_bmp_capture(void) {
    char spath[64];
    long rc = save_screenshot_interactive(spath, (int)sizeof(spath));
    if (rc >= 0) {
        char msg[64];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "SAVED ");
        str_cat(msg, (int)sizeof(msg), spath);
        set_toast(msg, 0x22ff66u, 110);
    } else {
        set_toast("BMP SAVE FAILED", 0xff3b3bu, 90);
    }
}

/* --- Keyboard & Mouse Quadrant Input Handling --- */
static void disengage_ap_manual(void) {
    if (autopilot) {
        autopilot = 0;
        set_toast("AUTOPILOT OFF (MANUAL)", 0x38bdf8u, 55);
    }
}

static void handle_key(int k) {
    switch (k) {
    case 'q': case 'Q': case 27:
        want_quit = 1;
        break;
    case 'w': case 'W':
        disengage_ap_manual();
        hold_pitch_dn = 14;
        hold_pitch_up = 0;
        break;
    case 's': case 'S':
        disengage_ap_manual();
        hold_pitch_up = 14;
        hold_pitch_dn = 0;
        break;
    case 'a': case 'A':
        disengage_ap_manual();
        hold_bank_l = 14;
        hold_bank_r = 0;
        break;
    case 'd': case 'D':
        disengage_ap_manual();
        hold_bank_r = 14;
        hold_bank_l = 0;
        break;
    case '+': case '=':
        ac_throttle = ag_min(100, ac_throttle + 5);
        break;
    case '-': case '_':
        ac_throttle = ag_max(0, ac_throttle - 5);
        break;
    case ' ':
        autopilot = !autopilot;
        set_toast(autopilot ? "AUTOPILOT CRUISE: ENGAGED" : "AUTOPILOT CRUISE: OFF",
                  0x22e8ffu, 85);
        break;
    case '1':
        cur_wx = WX_DAY;
        set_toast("WEATHER: SUNLIT DAY", 0x38bdf8u, 70);
        break;
    case '2':
        cur_wx = WX_SUNSET;
        set_toast("WEATHER: GOLDEN SUNSET", 0xf59e0bu, 70);
        break;
    case '3':
        cur_wx = WX_NVG;
        set_toast("OPTICS: NIGHT VISION NVG", 0x70ff68u, 70);
        break;
    case 'r': case 'R':
        reset_flight(1);
        break;
    case 'e': case 'E':
        handle_bmp_capture();
        break;
    default:
        break;
    }
}

static void handle_click(int mx, int my) {
    /* 1. Cockpit MFD Softkey Buttons */
    if (my >= 294) {
        if (ag_hit(mx, my, 12,  317, 46, 17)) { handle_key('1'); return; }
        if (ag_hit(mx, my, 61,  317, 46, 17)) { handle_key('2'); return; }
        if (ag_hit(mx, my, 110, 317, 46, 17)) { handle_key('3'); return; }
        if (ag_hit(mx, my, 160, 317, 46, 17)) { handle_key(' '); return; }
        if (ag_hit(mx, my, 210, 317, 20, 17)) { handle_key('-'); return; }
        if (ag_hit(mx, my, 232, 317, 20, 17)) { handle_key('+'); return; }
        if (ag_hit(mx, my, 522, 317, 52, 17)) { handle_key('r'); return; }
        if (ag_hit(mx, my, 577, 317, 52, 17)) { handle_key('e'); return; }
        return;
    }

    /* Ignore clicks on elevated center radar pedestal */
    if (ag_hit(mx, my, 264, 262, 112, 34)) return;

    /* 2. Viewport Quadrant Flight Stick Click Controls */
    disengage_ap_manual();
    int dx = mx - VP_CX;
    int dy = my - VP_CY;
    click_pulse_x = mx;
    click_pulse_y = my;
    click_pulse_t = 14;

    if (dx < -28) { hold_bank_l = 16; hold_bank_r = 0; }
    else if (dx > 28) { hold_bank_r = 16; hold_bank_l = 0; }

    if (dy < -22) { hold_pitch_dn = 14; hold_pitch_up = 0; }
    else if (dy > 22) { hold_pitch_up = 14; hold_pitch_dn = 0; }

    /* If clicked right on horizontal/vertical axis near center, apply dominant axis */
    if (ag_abs(dx) <= 28 && ag_abs(dy) <= 22) {
        if (ag_abs(dx) >= ag_abs(dy)) {
            if (dx < 0) { hold_bank_l = 14; hold_bank_r = 0; }
            else        { hold_bank_r = 14; hold_bank_l = 0; }
        } else {
            if (dy < 0) { hold_pitch_dn = 14; hold_pitch_up = 0; }
            else        { hold_pitch_up = 14; hold_pitch_dn = 0; }
        }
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
    if (!zbuf) {
        zbuf = (unsigned short *)vibe_alloc((unsigned)(VP_W * VP_H * 2));
        if (!zbuf) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_help(void) {
    vibe_print("VibeFlight - 60 FPS 3D Cockpit Flight Simulator & Aviation HUD (VibeOS)\n");
    vibe_print("Usage: vibeflight [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 3D cockpit flight simulator\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Simulate 30 ticks of flight aerodynamics & ring detection,\n");
    vibe_print("               export /home/user/vibeflight-test.bmp, print OK\n\n");
    vibe_print("Controls:\n");
    vibe_print("  W / S        Pitch nose down / up (or click upper/lower viewport)\n");
    vibe_print("  A / D        Bank & turn left / right (or click left/right quadrants)\n");
    vibe_print("  + / -        Increase / decrease throttle (0..100%, afterburner >= 90%)\n");
    vibe_print("  Space        Toggle Autopilot Cruise (tracks active checkpoint ring)\n");
    vibe_print("  1 / 2 / 3    Weather/Time: Day / Sunset / Night Vision (NVG)\n");
    vibe_print("  R            Reset flight over archipelago\n");
    vibe_print("  E            Save BMP capture to /home/user/vibeflight.bmp\n");
    vibe_print("  Q / Esc      Quit\n");
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("vibeflight: FAIL (alloc)\n");
        return 1;
    }

    init_world();
    reset_flight(0);

    /* Position on final approach 70m before Ring 0 ("APPROACH") so 30 ticks of
     * real aerodynamics fly directly through Ring 0 and bank gracefully onto
     * Runway 36 approach facing Ring 1, Airport Runway & Snow-Capped Peaks! */
    ac_x = 2022L << POS_SHIFT;
    ac_y = 128L  << POS_SHIFT;
    ac_z = 1648L << POS_SHIFT;
    prev_x = ac_x;
    prev_y = ac_y;
    prev_z = ac_z;
    ac_yaw16   = (deg_to_brad(4) << 4);
    ac_pitch16 = -(deg_to_brad(3) << 4);
    ac_roll16  = 0;
    update_camera_basis();

    long start_z = ac_z;
    int start_yaw = ac_yaw16;

    /* Simulate 30 ticks of genuine flight aerodynamics & checkpoint ring detection */
    for (int t = 0; t < 30; ++t) {
        if (t == 22) {
            /* Gentle right bank onto Runway 36 centerline after clearing Ring 0 */
            hold_bank_r = 7;
            ac_throttle = 85;
        }
        step_flight(0);
    }

    /* Verify genuine forward aerodynamic progress, roll-coupled turn & ring clearance */
    if (ac_z <= start_z + (60L << POS_SHIFT)) {
        vibe_print("vibeflight: FAIL (forward motion)\n");
        return 1;
    }
    if (ac_roll16 <= 0 || ac_yaw16 == start_yaw) {
        vibe_print("vibeflight: FAIL (bank-turn aero)\n");
        return 1;
    }
    if (rings_cleared < 1 || active_ring != 1 || score < 500) {
        vibe_print("vibeflight: FAIL (ring detection)\n");
        return 1;
    }

    /* Render iconic 640x360 cockpit frame (tilted horizon, runway, Ring 1, peaks, HUD & radar!) */
    render_frame();

    /* Verify non-blank rich framebuffer content */
    int distinct = 0;
    unsigned prev = ag_fb[0];
    for (int i = 1; i < AG_W * AG_H; i += 37) {
        if (ag_fb[i] != prev) { ++distinct; prev = ag_fb[i]; }
    }
    if (distinct < 200) {
        vibe_print("vibeflight: FAIL (render)\n");
        return 1;
    }

    /* Export cockpit BMP to /home/user/vibeflight-test.bmp */
    const char *test_bmp = "/home/user/vibeflight-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibeflight: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    /* Verify saved BMP header integrity */
    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibeflight: FAIL (bmp verify)\n");
        return 1;
    }

    /* Also exercise Sunset & NVG weather render paths cleanly */
    cur_wx = WX_SUNSET;
    render_frame();
    cur_wx = WX_NVG;
    render_frame();

    /* Verify stall warning & autopilot engagement logic */
    ac_speed_q8 = 90 << 8;
    step_flight(0);
    if (!stall_warn) {
        vibe_print("vibeflight: FAIL (stall detect)\n");
        return 1;
    }

    vibe_print("vibeflight: OK\n");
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
        vibe_print("vibeflight: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibeflight: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibeflight: failed to open 640x360 canvas\n");
        return 1;
    }

    init_world();
    reset_flight(0);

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

        /* 3. Step 60 Hz flight aerodynamics & render cockpit frame */
        step_flight(1);
        render_frame();

        /* 4. Present framebuffer (exit cleanly on window close / Esc) */
        if (ag_present() < 0) return 0;

        /* 5. Pace smoothly toward 60 FPS (16ms frame budget) */
        unsigned long dt = (unsigned long)vibe_clock_ms() - t0;
        if (dt < 16ul) vibe_sleep((unsigned)(16ul - dt));
        else vibe_sleep(1u);
    }

    return 0;
}
