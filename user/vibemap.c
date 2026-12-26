/* VibeMap - Interactive 3D Planetary Globe Explorer for VibeOS (640x360)
 * Worlds: Mars, The Moon, Exoplanet Kepler-Vibe
 * True per-pixel perspective ray-sphere shaded 240px planetary globe with
 * atmospheric Fresnel rim glow, Lambertian day/night sun terminator, bump-
 * mapped procedural topography/craters/archipelagos, swirling clouds, twin
 * moon glow, 3D lat/lon grid, 3D occluded orbiting satellite trajectory,
 * clickable landmark smooth-focus telemetry, elevation heatmap, and BMP export.
 *
 * Pure freestanding x86-64 C99/C11, pure integer math, zero host libc. */

#include "art_gfx.h"
#include "vibe_util.h"

/* ---- Layout Geometry (640 x 360 ArtCraft Studio Chrome) ---- */
#define VP_BOX_X   6
#define VP_BOX_Y   28
#define VP_BOX_W   368
#define VP_BOX_H   310

#define VP_X       (VP_BOX_X + 1)      /* 7 */
#define VP_Y       (VP_BOX_Y + 1)      /* 29 */
#define VP_W       (VP_BOX_W - 2)      /* 366 */
#define VP_H       (VP_BOX_H - 2)      /* 308 */

/* 240px Diameter Planetary Globe centered in Viewport */
#define GLOBE_R    120
#define GLOBE_D    (GLOBE_R * 2)       /* 240 */
#define GLOBE_BOX  (GLOBE_D + 1)       /* 241 (-120..+120) */
#define GLOBE_CX   190
#define GLOBE_CY   183
#define HALO_R     134

/* Right Telemetry & Controls Inspector Panel */
#define RP_X       380
#define RP_Y       28
#define RP_W       254
#define RP_H       310
#define RP_IX      (RP_X + 6)          /* 386 */
#define RP_IW      (RP_W - 12)         /* 242 */

/* ---- Fixed-Point Math & Texture Resolution ---- */
#define Q12        4096
#define DEG_SCALE  16                  /* Angles stored in 1/16 degree units */
#define DEG_FULL   (360 * DEG_SCALE)   /* 5760 */

/* Perspective Camera: eye at (0, 0, D=5.0), unit sphere R=1.0
 * Exact silhouette radius = 120px => F = 120 * sqrt(D^2 - 1) = 120 * sqrt(24)
 * F_Q8 = round(120 * sqrt(24) * 256) = 150497 */
#define CAM_D_Q12  (5 * Q12)           /* 20480 */
#define CAM_F_Q8   150497LL
#define HORIZ_VZ   820                 /* R^2 / D = 0.20 in Q12 */

/* Pre-baked Seamless Spherical Planetary Maps (512 x 256, Q4 bilinear) */
#define TEX_W      512
#define TEX_H      256
#define TEX_PIX    (TEX_W * TEX_H)

#define NUM_WORLDS 3
#define NUM_LM     6
#define NUM_STARS  145

enum {
    WORLD_MARS   = 0,
    WORLD_MOON   = 1,
    WORLD_KEPLER = 2
};

/* ---- Data Structures ---- */

typedef struct {
    const char *chip;       /* Short button label */
    const char *full_name;  /* Telemetry card title */
    int lat_d10;            /* Latitude in tenths of degree (-900..+900) */
    int lon_d10;            /* Longitude in tenths of degree (-1800..+1800) */
    int elev_m;             /* Real elevation in meters (signed) */
    const char *elev_str;   /* Formatted elevation string */
    const char *temp_str;   /* Local / site temperature */
    const char *desc1;      /* Scientific fact line 1 */
    const char *desc2;      /* Scientific fact line 2 */
} Landmark;

typedef struct {
    const char *name;
    const char *short_btn;
    const char *subtitle;
    const char *gravity_str;
    const char *temp_str;
    const char *atmo_str;
    const char *radius_str;
    const char *sat_name;
    const char *sat_spec;
    const char *elev_min_s;
    const char *elev_max_s;
    int elev_min_m;
    int elev_max_m;
    int def_lon_d10;        /* Hero framing longitude (tenths of deg) */
    int def_lat_d10;        /* Hero framing latitude (tenths of deg) */
    int def_sun_lon;        /* Default sun longitude (degrees) */
    int sun_lat_deg;        /* Solar declination (degrees) */
    int sat_incl_deg;       /* Satellite orbital inclination (degrees) */
    int sat_asc_deg;        /* Satellite ascending node (degrees) */
    int sat_alt_q12;        /* Satellite orbital radius in Q12 (e.g. 1.24*4096) */
    int sat_speed;          /* Angular step per tick (1/16 deg) */
    unsigned accent;        /* UI accent color */
    unsigned atmo_day;      /* Sunlit Fresnel rim color */
    unsigned atmo_twilight; /* Terminator twilight scatter color */
    unsigned atmo_halo;     /* Outer atmospheric corona color */
    int atmo_strength;      /* 0..255 atmosphere density */
    int has_clouds;         /* Swirling cloud layer enabled */
    int has_twin_moons;     /* Twin companion moons & nightside moonshine */
    Landmark lm[NUM_LM];
} WorldDef;

/* Precomputed exact perspective ray-sphere hit per pixel in 241x241 disk */
typedef struct {
    short vx, vy, vz;       /* View-space unit hit normal in Q12 (-4096..4096) */
    unsigned char edge_a;   /* Anti-aliased silhouette coverage (0 = miss, 1..255 = hit) */
    unsigned char fresnel;  /* Precomputed (1 - N.V)^3 grazing Fresnel factor (0..255) */
} GlobeRay;

/* Active planetary surface & relief texture buffers */
typedef struct {
    unsigned albedo[TEX_PIX];
    unsigned char elev[TEX_PIX];
    signed char bump_u[TEX_PIX];
    signed char bump_v[TEX_PIX];
    unsigned char cloud[TEX_PIX];
    unsigned char spec[TEX_PIX];
} PlanetTex;

typedef struct {
    int m[3][3];            /* Q12 rotation matrix: P_planet = M * V_view */
} Mat3;

typedef struct {
    int world;              /* 0=Mars, 1=Moon, 2=Kepler-Vibe */
    int cam_lon16;          /* Current view center longitude (1/16 deg, -2880..2880) */
    int cam_lat16;          /* Current view center latitude (1/16 deg, -1408..1408) */
    int tgt_lon16;          /* Smooth focus target longitude (1/16 deg) */
    int tgt_lat16;          /* Smooth focus target latitude (1/16 deg) */
    int focusing;           /* 1 while smoothly slewing toward target */
    int sun_lon_deg;        /* Sun longitude (-180..+180 deg) */
    int auto_rot;           /* 1 = continuous planetary rotation */
    int show_grid;          /* 1 = 3D lat/lon graticule overlay */
    int show_atmo;          /* 1 = Fresnel rim + outer atmosphere halo */
    int show_heat;          /* 1 = Hypsometric elevation heatmap mode */
    int show_sat;           /* 1 = 3D orbiting satellite trajectory */
    int selected_lm;        /* Active landmark index (0..NUM_LM-1) */
    int sat_phase16;        /* Orbiting satellite true anomaly (1/16 deg) */
    int cloud_drift_q4;     /* Cloud layer longitude drift (Q4 texels) */
    int tick;               /* Frame counter */
    int probed_valid;       /* 1 if user clicked globe surface */
    int probed_lat_d10;
    int probed_lon_d10;
    int probed_elev_m;
    int lm_sx[NUM_LM];      /* Projected screen X for visible landmarks */
    int lm_sy[NUM_LM];      /* Projected screen Y for visible landmarks */
    int lm_vis[NUM_LM];     /* 1 if landmark on visible front hemisphere */
    char toast[72];
    int toast_ticks;
    unsigned toast_col;
} AppState;

/* ---- Real Scientific World & Landmark Catalog ---- */

static const WorldDef WORLDS[NUM_WORLDS] = {
    /* 0: MARS */
    {
        "MARS", "1:Mars", "Red Planet - MOLA Topographic Globe",
        "3.72 m/s2 (0.38g)", "-63 C (-125..20C)", "95% CO2, 6.1 mbar",
        "3,390 km", "MRO", "MRO 300km 3.4km/s",
        "-8km", "+22km", -8200, 21900,
        -960, 140, -48, 18,
        74, 28, 5040, 22,
        0xe8643au, 0xf29b68u, 0xc84e24u, 0xd86f42u, 185,
        0, 0,
        {
            {
                "Olympus Mons", "OLYMPUS MONS",
                187, -1338, 21900, "+21.9 km", "-70 C (Summit)",
                "Tallest shield volcano in the Solar",
                "System; 600 km wide, 80 km caldera."
            },
            {
                "Valles Marin.", "VALLES MARINERIS",
                -139, -592, -7000, "-7.0 km", "-55 C (Floor)",
                "4,000 km equatorial tectonic canyon,",
                "up to 200 km wide and 7 km deep."
            },
            {
                "Jezero Crater", "JEZERO CRATER",
                184, 776, -2600, "-2.6 km", "-62 C (-88..-18C)",
                "45 km ancient river delta lakebed;",
                "Perseverance rover & Ingenuity site."
            },
            {
                "Gale Crater", "GALE CRATER",
                -54, 1378, -4500, "-4.5 km", "-52 C (-80..0C)",
                "154 km basin with 5.5 km Mount Sharp",
                "(Aeolis Mons); Curiosity rover site."
            },
            {
                "Hellas Basin", "HELLAS PLANITIA",
                -424, 705, -7200, "-7.2 km", "-48 C (11.6 mbar)",
                "2,300 km giant impact basin; lowest",
                "altitude & highest pressure on Mars."
            },
            {
                "Syrtis Major", "SYRTIS MAJOR PLANUM",
                84, 695, 1200, "+1.2 km", "-58 C (Basalt)",
                "Dark low-albedo basaltic volcanic",
                "shield first mapped in 1659."
            }
        }
    },
    /* 1: THE MOON */
    {
        "THE MOON", "2:Moon", "Luna - Selenographic & Maria Atlas",
        "1.62 m/s2 (0.17g)", "-23 C (-173..127C)", "Exosphere (<1e-14b)",
        "1,737 km", "LRO", "LRO 50km 1.6km/s",
        "-9km", "+10km", -9100, 10700,
        -50, 80, 48, 6,
        82, -18, 4960, 26,
        0x94b8e8u, 0xb6cce8u, 0x6f84a8u, 0x6882a8u, 48,
        0, 0,
        {
            {
                "Apollo 11", "MARE TRANQUILLITATIS",
                7, 235, -1800, "-1.8 km", "-20 C (Mare)",
                "Tranquility Base: first crewed lunar",
                "landing (July 20, 1969) on basalt."
            },
            {
                "Tycho Crater", "TYCHO CRATER",
                -433, -112, -4800, "-4.8 km", "-45 C (Highlands)",
                "85 km young (108 Myr) impact crater",
                "with 1,500 km bright ejecta rays."
            },
            {
                "Copernicus", "COPERNICUS CRATER",
                96, -201, -3800, "-3.8 km", "-28 C (Terraced)",
                "93 km terraced impact crater with",
                "central peaks & bright ejecta halo."
            },
            {
                "Shackleton SP", "SHACKLETON SOUTH POLE",
                -899, 0, -4200, "-4.2 km", "-180 C (Shadow)",
                "21 km South Pole crater; permanently",
                "shadowed ice floor & sunlit rim."
            },
            {
                "Mare Imbrium", "MARE IMBRIUM",
                328, -156, -2500, "-2.5 km", "-32 C (Basalt)",
                "1,145 km lava-flooded impact basin",
                "rimmed by Montes Apenninus peaks."
            },
            {
                "Mare Crisium", "MARE CRISIUM",
                170, 591, -3500, "-3.5 km", "-24 C (Oval Mare)",
                "Sea of Crises: isolated 555 km dark",
                "basalt basin; Luna 24 sample site."
            }
        }
    },
    /* 2: EXOPLANET KEPLER-VIBE */
    {
        "KEPLER-VIBE", "3:Kepler", "Super-Earth Archipelago & Twin Moons",
        "13.5 m/s2 (1.38g)", "+19 C (6..31C)", "74% N2 24% O2 1.6b",
        "9,240 km", "VIBE-1", "VIBE 540km 9.2km/s",
        "-6km", "+9km", -6400, 8800,
        180, 120, 68, 12,
        56, 35, 5120, 20,
        0x22d3a8u, 0x52c8ffu, 0xf28b52u, 0x38bdf8u, 245,
        1, 1,
        {
            {
                "Emerald Atoll", "EMERALD ATOLL",
                124, 285, 420, "+0.4 km", "+27 C (Tropical)",
                "Ring-shaped coral archipelago with",
                "luminous turquoise barrier lagoon."
            },
            {
                "Vibe Caldera", "VIBE SUPER-CALDERA",
                248, -1120, 8600, "+8.6 km", "-14 C (Alpine)",
                "Snow-capped stratovolcano towering",
                "above western emerald island arc."
            },
            {
                "Azure Trench", "AZURE ABYSS TRENCH",
                -182, -640, -6400, "-6.4 km", "+4 C (Abyssal)",
                "Deepest oceanic subduction trench;",
                "rich hydrothermal vent ecosystem."
            },
            {
                "Aethel Arch.", "AETHELGARD ARCHIPELAGO",
                -65, 1423, 2100, "+2.1 km", "+25 C (Monsoon)",
                "Lush equatorial emerald island chain",
                "swept by swirling trade-wind clouds."
            },
            {
                "Boreal Shelf", "BOREAL ICE SHELF",
                742, 150, 900, "+0.9 km", "-19 C (Polar)",
                "Vast northern sea-ice sheet & fjord",
                "belt gleaming under twin-moon glow."
            },
            {
                "Cyclone Eye", "SOUTHERN CYCLONE EYE",
                -290, 450, 0, "0.0 km", "+22 C (Oceanic)",
                "Persistent warm-ocean spiral gyre",
                "tracked by orbital Doppler radar."
            }
        }
    }
};

/* ---- Dynamic Heap Buffers & Precomputed Lookup Tables ---- */
static GlobeRay *g_rays = (GlobeRay *)0;
static PlanetTex *g_tex = (PlanetTex *)0;
static unsigned *g_space_bg = (unsigned *)0;
static int g_baked_world = -1;

static unsigned short g_atan_lut[513];     /* [0..512] -> Q4 texel angle [0..1024] */
static unsigned short g_asin_lut[2049];    /* py in [-4096..4096] step 4 -> v_q4 [0..4080] */
static int g_inv_rxz_lut[257];             /* |py|>>4 -> 4096*4096 / sqrt(4096^2 - py^2) */
static short g_rxz_lut[257];               /* |py|>>4 -> sqrt(4096^2 - py^2) */
static short g_tex_sin_lon[TEX_W];
static short g_tex_cos_lon[TEX_W];
static short g_tex_sin_lat[TEX_H];
static short g_tex_cos_lat[TEX_H];
static unsigned g_heat_lut[256];           /* Precomputed scientific hypsometric ramp */

static AppState g_st;

/* ---- Pure Integer Math Primitives ---- */

static unsigned long long isqrt64(unsigned long long n) {
    if (n <= 1ull) return n;
    int bit = 63 - __builtin_clzll(n);
    unsigned long long x = 1ull << ((bit >> 1) + 1);
    for (;;) {
        unsigned long long y = (x + n / x) >> 1;
        if (y >= x) return x;
        x = y;
    }
}

/* Interpolated sine in Q12 [-4096..4096] from 1/16 degree angle using ag_sin256 */
static int sin4096(int deg16) {
    int m = deg16 % DEG_FULL;
    if (m < 0) m += DEG_FULL;
    int d = m >> 4;
    int f = m & 15;
    int s0 = ag_sin256(d);
    int s1 = ag_sin256(d + 1);
    return s0 * (16 - f) + s1 * f;
}

static int cos4096(int deg16) {
    return sin4096(deg16 + 90 * DEG_SCALE);
}

static int wrap_lon16(int lon16) {
    int half = 180 * DEG_SCALE;
    int full = 360 * DEG_SCALE;
    while (lon16 > half) lon16 -= full;
    while (lon16 <= -half) lon16 += full;
    return lon16;
}

static int d10_to_deg16(int d10) {
    return (d10 * DEG_SCALE) / 10;
}

static int deg16_to_d10(int deg16) {
    return (deg16 * 10) / DEG_SCALE;
}

/* Convert planet-space unit vector (px, py, pz) in Q12 to Q4 equirectangular (u, v) */
static inline int atan2_u_q4(int px, int pz) {
    int ax = ag_abs(px);
    int az = ag_abs(pz);
    int a;
    if (ax == 0 && az == 0) {
        a = 0;
    } else if (ax <= az) {
        a = (int)g_atan_lut[(ax * 512) / az];
    } else {
        a = 2048 - (int)g_atan_lut[(az * 512) / ax];
    }
    int lon_q4;
    if (pz >= 0) {
        lon_q4 = (px >= 0) ? a : -a;
    } else {
        lon_q4 = (px >= 0) ? (4096 - a) : -(4096 - a);
    }
    return (lon_q4 + 4096) & 8191;
}

static inline int asin_v_q4(int py) {
    int idx = ag_clamp((py + 4096) >> 2, 0, 2048);
    return (int)g_asin_lut[idx];
}

/* Convert geographic (lat16, lon16) -> unit vector (ox, oy, oz) in Q12 */
static void geo_to_vec(int lat16, int lon16, int *ox, int *oy, int *oz) {
    int cl = cos4096(lat16);
    int sl = sin4096(lat16);
    int cn = cos4096(lon16);
    int sn = sin4096(lon16);
    *ox = (cl * sn) >> 12;
    *oy = sl;
    *oz = (cl * cn) >> 12;
}

/* Build orthogonal 3x3 rotation matrix mapping view-space V -> planet-space P */
static void build_cam_mat(Mat3 *mat, int lon16, int lat16) {
    int cl = cos4096(lat16);
    int sl = sin4096(lat16);
    int cn = cos4096(lon16);
    int sn = sin4096(lon16);

    /* col 0: East */
    mat->m[0][0] = cn;
    mat->m[1][0] = 0;
    mat->m[2][0] = -sn;
    /* col 1: North-ish screen up */
    mat->m[0][1] = (-sl * sn) >> 12;
    mat->m[1][1] = cl;
    mat->m[2][1] = (-sl * cn) >> 12;
    /* col 2: Sub-observer center normal */
    mat->m[0][2] = (cl * sn) >> 12;
    mat->m[1][2] = sl;
    mat->m[2][2] = (cl * cn) >> 12;
}

/* Transform planet-space point P (Q12) to view-space V = M^T * P (Q12) */
static void planet_to_view(const Mat3 *mat, int px, int py, int pz,
                           int *vx, int *vy, int *vz) {
    *vx = (mat->m[0][0] * px + mat->m[1][0] * py + mat->m[2][0] * pz) >> 12;
    *vy = (mat->m[0][1] * px + mat->m[1][1] * py + mat->m[2][1] * pz) >> 12;
    *vz = (mat->m[0][2] * px + mat->m[1][2] * py + mat->m[2][2] * pz) >> 12;
}

/* Perspective project view-space point (vx, vy, vz) in Q12 to screen (sx, sy) */
static int project_view(int vx, int vy, int vz, int *sx, int *sy) {
    long long dz = (long long)CAM_D_Q12 - (long long)vz;
    if (dz < 1024LL) return 0;
    long long denom = dz * 256LL;
    *sx = GLOBE_CX + (int)(((long long)vx * CAM_F_Q8) / denom);
    *sy = GLOBE_CY - (int)(((long long)vy * CAM_F_Q8) / denom);
    return 1;
}

/* ---- Bounded String Helpers (Zero Libc) ---- */

static void sb_clear(char *s) { s[0] = 0; }

static void sb_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void sb_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    sb_cat(dst, cap, num);
}

static void sb_cat_coord(char *dst, int cap, int lat_d10, int lon_d10) {
    int alat = ag_abs(lat_d10);
    int alon = ag_abs(lon_d10);
    sb_cat_int(dst, cap, alat / 10);
    sb_cat(dst, cap, ".");
    sb_cat_int(dst, cap, alat % 10);
    sb_cat(dst, cap, lat_d10 >= 0 ? "N " : "S ");
    sb_cat_int(dst, cap, alon / 10);
    sb_cat(dst, cap, ".");
    sb_cat_int(dst, cap, alon % 10);
    sb_cat(dst, cap, lon_d10 >= 0 ? "E" : "W");
}

static void sb_cat_elev_km(char *dst, int cap, int elev_m) {
    int a = ag_abs(elev_m);
    int km = a / 1000;
    int tenth = (a % 1000) / 100;
    if (elev_m > 0) sb_cat(dst, cap, "+");
    else if (elev_m < 0) sb_cat(dst, cap, "-");
    sb_cat_int(dst, cap, km);
    sb_cat(dst, cap, ".");
    sb_cat_int(dst, cap, tenth);
    sb_cat(dst, cap, " km");
}

static void set_toast(AppState *st, const char *msg, unsigned col, int ticks) {
    ag_scpy(st->toast, msg, (int)sizeof(st->toast));
    st->toast_col = col;
    st->toast_ticks = ticks;
}

/* ---- Lookup Tables & Exact Perspective Ray-Sphere Table Init ---- */

static void init_tables(void) {
    /* 1. atan_lut[0..512]: tan(theta) = i/512, theta in [0..45 deg] -> Q4 [0..1024] */
    for (int i = 0; i <= 512; ++i) {
        int lo = 0, hi = 45 * DEG_SCALE;
        while (lo < hi) {
            int mid = (lo + hi + 1) >> 1;
            int lhs = sin4096(mid) * 512;
            int rhs = i * cos4096(mid);
            if (lhs <= rhs) lo = mid;
            else hi = mid - 1;
        }
        g_atan_lut[i] = (unsigned short)((lo * 1024 + 360) / 720);
    }

    /* 2. asin_lut[0..2048]: py = (i - 1024)*4 -> v_q4 [0..4080] (0=North, 4080=South) */
    for (int i = 0; i <= 2048; ++i) {
        int y = (i - 1024) * 4;
        int lo = -90 * DEG_SCALE, hi = 90 * DEG_SCALE;
        while (lo < hi) {
            int mid = lo + ((hi - lo + 1) >> 1);
            if (sin4096(mid) <= y) lo = mid;
            else hi = mid - 1;
        }
        int num = (90 * DEG_SCALE - lo) * ((TEX_H - 1) * 16);
        g_asin_lut[i] = (unsigned short)ag_clamp(num / (180 * DEG_SCALE), 0, (TEX_H - 1) * 16);
    }

    /* 3. Polar bump tangent denominator LUT */
    for (int i = 0; i <= 256; ++i) {
        int py = i * 16;
        if (py > 4096) py = 4096;
        unsigned long long rem = (unsigned long long)(4096 * 4096 - py * py);
        int rxz = (int)isqrt64(rem);
        g_rxz_lut[i] = (short)rxz;
        if (rxz > 256) g_inv_rxz_lut[i] = (4096 * 4096) / rxz;
        else g_inv_rxz_lut[i] = 0; /* smoothly disable bump right at pole */
    }

    /* 4. Equirectangular texel sin/cos LUTs for ultra-fast baking */
    for (int u = 0; u < TEX_W; ++u) {
        int lon16 = ((u * DEG_FULL) / TEX_W) - 180 * DEG_SCALE;
        g_tex_sin_lon[u] = (short)sin4096(lon16);
        g_tex_cos_lon[u] = (short)cos4096(lon16);
    }
    for (int v = 0; v < TEX_H; ++v) {
        int lat16 = 90 * DEG_SCALE - ((v * 180 * DEG_SCALE) / (TEX_H - 1));
        g_tex_sin_lat[v] = (short)sin4096(lat16);
        g_tex_cos_lat[v] = (short)cos4096(lat16);
    }

    /* 5. Scientific 8-stop Hypsometric Elevation Heatmap LUT */
    static const unsigned stops[9] = {
        0x0c1458u, /* 0:   Deep Abyss Indigo */
        0x163ca8u, /* 32:  Basin Cobalt */
        0x1482d4u, /* 64:  Lowland Azure */
        0x16c2a8u, /* 96:  Sea-level Teal */
        0x38cf58u, /* 128: Plain Emerald */
        0xe8da38u, /* 160: Upland Gold */
        0xf27d24u, /* 192: Highland Orange */
        0xd92638u, /* 224: Mountain Crimson */
        0xfcf2ffu  /* 256: Summit White */
    };
    for (int i = 0; i < 256; ++i) {
        int seg = i >> 5;
        int frac = (i & 31) * 8;
        g_heat_lut[i] = ag_blend(stops[seg], stops[seg + 1], frac);
    }
}

/* Compute exact perspective ray-sphere intersection for every pixel in 241x241 disk */
static void init_globe_rays(void) {
    /* Eye O = (0, 0, D=5), Sphere R = 1 => D^2 - R^2 = 24.
     * Work in Q16 for sub-pixel exactness on unit ray u and discriminant. */
    const long long D_Q16 = 5LL * 65536LL;
    const long long D2_M_R2 = 24LL * 65536LL * 65536LL; /* Q32 */

    for (int dy = -GLOBE_R; dy <= GLOBE_R; ++dy) {
        for (int dx = -GLOBE_R; dx <= GLOBE_R; ++dx) {
            GlobeRay *gr = &g_rays[(dy + GLOBE_R) * GLOBE_BOX + (dx + GLOBE_R)];
            int d2 = dx * dx + dy * dy;
            if (d2 > (GLOBE_R + 1) * (GLOBE_R + 1)) {
                gr->vx = gr->vy = gr->vz = 0;
                gr->edge_a = 0;
                gr->fresnel = 0;
                continue;
            }

            /* Ray direction R = (dx*256, -dy*256, -CAM_F_Q8) */
            long long rx = (long long)dx * 256LL;
            long long ry = -(long long)dy * 256LL;
            long long rz = -CAM_F_Q8;
            unsigned long long len2 = (unsigned long long)(rx * rx + ry * ry + rz * rz);
            long long len = (long long)isqrt64(len2);
            if (len < 1LL) len = 1LL;

            /* Unit ray direction in Q16 */
            long long ux = (rx * 65536LL) / len;
            long long uy = (ry * 65536LL) / len;
            long long uz = (rz * 65536LL) / len; /* negative */

            /* b = dot(O, u) = D * uz (negative), so neg_b = -D * uz > 0 (Q32) */
            long long neg_b = (D_Q16 * (-uz)) >> 16; /* Q16 */
            long long disc = neg_b * neg_b - D2_M_R2; /* Q32 */

            /* Smooth anti-aliased edge coverage around exact 120.0px radius */
            int dist_q4 = (int)isqrt64((unsigned long long)d2 * 256ull);
            int r_q4 = GLOBE_R * 16;
            if (disc < 0LL) {
                if (dist_q4 < r_q4 + 10) {
                    /* Clamp marginal AA pixel cleanly onto silhouette rim */
                    disc = 0LL;
                } else {
                    gr->vx = gr->vy = gr->vz = 0;
                    gr->edge_a = 0;
                    gr->fresnel = 0;
                    continue;
                }
            }

            long long sdisc = (long long)isqrt64((unsigned long long)disc); /* Q16 */
            long long t = neg_b - sdisc; /* Q16 distance to hit point */

            /* Hit point on unit sphere P = O + t * u (also exact view normal!) */
            long long hx = (t * ux) >> 20;            /* Q12 */
            long long hy = (t * uy) >> 20;            /* Q12 */
            long long hz = ((D_Q16 + ((t * uz) >> 16)) >> 4); /* Q12 */

            /* Normalize carefully to exact Q12 length 4096 */
            unsigned long long hl = isqrt64((unsigned long long)(hx * hx + hy * hy + hz * hz));
            if (hl > 0ull) {
                hx = (hx * 4096LL) / (long long)hl;
                hy = (hy * 4096LL) / (long long)hl;
                hz = (hz * 4096LL) / (long long)hl;
            }
            gr->vx = (short)ag_clamp((int)hx, -4096, 4096);
            gr->vy = (short)ag_clamp((int)hy, -4096, 4096);
            gr->vz = (short)ag_clamp((int)hz, -4096, 4096);

            /* Anti-aliased edge alpha across last 1.1 pixels */
            int aa;
            if (dist_q4 <= r_q4 - 14) aa = 255;
            else if (dist_q4 >= r_q4 + 8) aa = 0;
            else aa = ((r_q4 + 8 - dist_q4) * 255) / 22;
            gr->edge_a = (unsigned char)ag_clamp(aa, 0, 255);

            /* Grazing Fresnel: N . (-u) = sdisc / R_Q16 in [0..65536] */
            int ndotv = ag_clamp((int)(sdisc >> 8), 0, 256); /* 0 at limb .. 256 center */
            int inv = 256 - ndotv;
            int f2 = (inv * inv) >> 8;
            int f3 = (f2 * inv) >> 8;
            /* Mix subtle quadratic + crisp cubic rim for photoreal atmospheric glow */
            int fr = (f3 * 3 + f2) >> 2;
            gr->fresnel = (unsigned char)ag_clamp(fr, 0, 255);
        }
    }
}

/* ---- Deep-Space Starfield Backdrop Cache (366 x 308) ---- */

static unsigned lcg_step(unsigned *s) {
    *s = (*s) * 1664525u + 1013904223u;
    return *s;
}

static void init_space_bg(void) {
    /* Subtle cosmic deep-space nebula gradient */
    for (int y = 0; y < VP_H; ++y) {
        int dy = y - (GLOBE_CY - VP_Y);
        for (int x = 0; x < VP_W; ++x) {
            int dx = x - (GLOBE_CX - VP_X);
            int d2 = dx * dx + dy * dy;
            /* Faint nebula band diagonally across space */
            int neb = ag_sin256(((x * 2 + y * 3) / 5) % 360) +
                      ag_cos256(((x * 3 - y * 2) / 7) % 360);
            int n_amt = ag_clamp((neb + 512) >> 6, 0, 14);
            int r = 5 + (n_amt >> 2);
            int g = 8 + (n_amt >> 1);
            int b = 15 + n_amt;
            if (d2 < 24000) {
                int w = (24000 - d2) / 3000;
                r += w >> 1;
                g += w;
                b += w + (w >> 1);
            }
            g_space_bg[y * VP_W + x] = ag_rgb(r, g, b);
        }
    }

    /* Crisp deterministic starfield with realistic spectral tints */
    static const unsigned star_cols[6] = {
        0xffffffu, 0xdceaffu, 0xfff3d8u, 0xb8d4ffu, 0xffd8b4u, 0xc8e4ffu
    };
    unsigned seed = 0x51a7f13du;
    for (int i = 0; i < NUM_STARS; ++i) {
        int sx = (int)(lcg_step(&seed) % (unsigned)(VP_W - 4)) + 2;
        int sy = (int)(lcg_step(&seed) % (unsigned)(VP_H - 4)) + 2;
        unsigned br = lcg_step(&seed) & 255u;
        unsigned col = star_cols[lcg_step(&seed) % 6u];
        int a = 70 + (int)((br * 185u) >> 8);
        unsigned *p = &g_space_bg[sy * VP_W + sx];
        *p = ag_blend(*p, col, a);
        if (br > 224u) {
            /* Bright star subtle 4-way cross glint */
            int ga = a >> 2;
            g_space_bg[sy * VP_W + (sx - 1)] = ag_blend(g_space_bg[sy * VP_W + (sx - 1)], col, ga);
            g_space_bg[sy * VP_W + (sx + 1)] = ag_blend(g_space_bg[sy * VP_W + (sx + 1)], col, ga);
            g_space_bg[(sy - 1) * VP_W + sx] = ag_blend(g_space_bg[(sy - 1) * VP_W + sx], col, ga);
            g_space_bg[(sy + 1) * VP_W + sx] = ag_blend(g_space_bg[(sy + 1) * VP_W + sx], col, ga);
        }
    }
}

/* ---- Seamless 3D Procedural Integer Noise & Feature Stamps ---- */

static inline unsigned hash3i(int x, int y, int z, unsigned seed) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u +
                 (unsigned)z * 2147483647u + seed * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* Smooth 3D value noise: x, y, z in Q8 (256 = 1 unit cell), returns 0..1024 */
static int noise3d(int x, int y, int z, unsigned seed) {
    int ix = x >> 8, iy = y >> 8, iz = z >> 8;
    int fx = x & 255, fy = y & 255, fz = z & 255;
    int ux = (fx * fx * (768 - 2 * fx)) >> 16;
    int uy = (fy * fy * (768 - 2 * fy)) >> 16;
    int uz = (fz * fz * (768 - 2 * fz)) >> 16;

    int c000 = (int)(hash3i(ix,     iy,     iz,     seed) & 1023u);
    int c100 = (int)(hash3i(ix + 1, iy,     iz,     seed) & 1023u);
    int c010 = (int)(hash3i(ix,     iy + 1, iz,     seed) & 1023u);
    int c110 = (int)(hash3i(ix + 1, iy + 1, iz,     seed) & 1023u);
    int c001 = (int)(hash3i(ix,     iy,     iz + 1, seed) & 1023u);
    int c101 = (int)(hash3i(ix + 1, iy,     iz + 1, seed) & 1023u);
    int c011 = (int)(hash3i(ix,     iy + 1, iz + 1, seed) & 1023u);
    int c111 = (int)(hash3i(ix + 1, iy + 1, iz + 1, seed) & 1023u);

    int x00 = c000 + (((c100 - c000) * ux) >> 8);
    int x10 = c010 + (((c110 - c010) * ux) >> 8);
    int x01 = c001 + (((c101 - c001) * ux) >> 8);
    int x11 = c011 + (((c111 - c011) * ux) >> 8);

    int y0 = x00 + (((x10 - x00) * uy) >> 8);
    int y1 = x01 + (((x11 - x01) * uy) >> 8);
    return y0 + (((y1 - y0) * uz) >> 8);
}

/* Multi-octave 3D fBm directly on unit sphere (ox, oy, oz) in Q12, returns 0..1024 */
static int fbm3d(int ox, int oy, int oz, int freq_q4, int octaves, unsigned seed) {
    int sum = 0, amp = 512, norm = 0;
    int f = freq_q4;
    for (int o = 0; o < octaves; ++o) {
        /* Scale Q12 * freq_q4 >> 8 => Q8 lattice coordinate */
        int nx = (ox * f) >> 8;
        int ny = (oy * f) >> 8;
        int nz = (oz * f) >> 8;
        int n = noise3d(nx, ny, nz, seed + (unsigned)o * 97u);
        sum += (n * amp) >> 10;
        norm += amp;
        amp >>= 1;
        f <<= 1;
    }
    return (norm > 0) ? (sum * 1024) / norm : 512;
}

/* Squared 3D chord distance on unit sphere (Q12 vectors), scaled >> 12 (0..16384) */
static inline int chord_d2(int ax, int ay, int az, int bx, int by, int bz) {
    int dx = ax - bx;
    int dy = ay - by;
    int dz = az - bz;
    return (dx * dx + dy * dy + dz * dz) >> 12;
}

typedef struct {
    int cx, cy, cz;   /* Unit sphere center in Q12 */
    int rad2;         /* Squared chord radius (same scale as chord_d2) */
    int depth;        /* Crater bowl depth (positive) or mountain height (negative) */
    int rim;          /* Raised rim height */
    int peak;         /* Central peak height */
} CraterStamp;

/* Evaluate realistic impact crater profile: bowl + raised rim + optional central peak */
static int eval_crater(int ox, int oy, int oz, const CraterStamp *c) {
    int d2 = chord_d2(ox, oy, oz, c->cx, c->cy, c->cz);
    int outer = (c->rad2 * 22) >> 4; /* 1.375 * r^2 for rim & ejecta apron */
    if (d2 >= outer) return 0;
    int r2 = c->rad2;
    if (r2 < 1) r2 = 1;
    if (d2 < r2) {
        /* Inside bowl: smooth parabolic basin */
        int t = 256 - (d2 * 256) / r2; /* 256 at center .. 0 at rim */
        int bowl = -(c->depth * ((t * (512 - t)) >> 8)) >> 8;
        /* Rim shoulder near r */
        int rim_d = 256 - t; /* 0 center .. 256 rim */
        int rim_h = (c->rim * ((rim_d * rim_d) >> 8)) >> 8;
        /* Optional central peak */
        int pk = 0;
        if (c->peak > 0 && d2 < (r2 >> 3)) {
            int pt = 256 - (d2 * 256) / ag_max(r2 >> 3, 1);
            pk = (c->peak * pt) >> 8;
        }
        return bowl + rim_h + pk;
    } else {
        /* Outer rim taper down to 0 */
        int span = ag_max(outer - r2, 1);
        int t = ((outer - d2) * 256) / span;
        return (c->rim * ((t * t) >> 8)) >> 8;
    }
}

/* ---- Planetary Surface Bakers (Mars, The Moon, Exoplanet Kepler-Vibe) ---- */

static void bake_bump_from_elev(PlanetTex *tex, int strength) {
    for (int v = 0; v < TEX_H; ++v) {
        int vp = (v > 0) ? v - 1 : 0;
        int vn = (v + 1 < TEX_H) ? v + 1 : TEX_H - 1;
        for (int u = 0; u < TEX_W; ++u) {
            int up = (u - 1) & (TEX_W - 1);
            int un = (u + 1) & (TEX_W - 1);
            int du = (int)tex->elev[v * TEX_W + un] - (int)tex->elev[v * TEX_W + up];
            int dv = (int)tex->elev[vn * TEX_W + u] - (int)tex->elev[vp * TEX_W + u];
            int bu = ag_clamp((du * strength) >> 4, -126, 126);
            int bv = ag_clamp((dv * strength) >> 4, -126, 126);
            tex->bump_u[v * TEX_W + u] = (signed char)bu;
            tex->bump_v[v * TEX_W + u] = (signed char)bv;
        }
    }
}

static void bake_mars(PlanetTex *tex) {
    /* Key real Martian 3D spherical feature centers */
    int oly_x, oly_y, oly_z;       /* Olympus Mons (18.7N, 133.8W) */
    int tha_x, tha_y, tha_z;       /* Tharsis Bulge (2.0N, 112.0W) */
    int syr_x, syr_y, syr_z;       /* Syrtis Major (8.4N, 69.5E) */
    int aci_x, aci_y, aci_z;       /* Acidalia Planitia (46.0N, 22.0W) */
    int sol_x, sol_y, sol_z;       /* Solis Planum (26.0S, 86.0W) */
    int uto_x, uto_y, uto_z;       /* Utopia Planitia (46.0N, 118.0E) */
    int ely_x, ely_y, ely_z;       /* Elysium Mons (25.0N, 147.0E) */
    geo_to_vec(d10_to_deg16(187),  d10_to_deg16(-1338), &oly_x, &oly_y, &oly_z);
    geo_to_vec(d10_to_deg16(20),   d10_to_deg16(-1120), &tha_x, &tha_y, &tha_z);
    geo_to_vec(d10_to_deg16(84),   d10_to_deg16(695),   &syr_x, &syr_y, &syr_z);
    geo_to_vec(d10_to_deg16(460),  d10_to_deg16(-220),  &aci_x, &aci_y, &aci_z);
    geo_to_vec(d10_to_deg16(-260), d10_to_deg16(-860),  &sol_x, &sol_y, &sol_z);
    geo_to_vec(d10_to_deg16(460),  d10_to_deg16(1180),  &uto_x, &uto_y, &uto_z);
    geo_to_vec(d10_to_deg16(250),  d10_to_deg16(1470),  &ely_x, &ely_y, &ely_z);

    /* Named + procedural Martian craters */
    CraterStamp craters[28];
    int nc = 0;
    /* Hellas Planitia (42.4S, 70.5E) - huge deep basin */
    geo_to_vec(d10_to_deg16(-424), d10_to_deg16(705),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 620; craters[nc].depth = 96; craters[nc].rim = 16; craters[nc].peak = 0; ++nc;
    /* Argyre Basin (49.7S, 43.9W) */
    geo_to_vec(d10_to_deg16(-497), d10_to_deg16(-439),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 220; craters[nc].depth = 52; craters[nc].rim = 12; craters[nc].peak = 0; ++nc;
    /* Isidis Planitia (12.9N, 87.0E) */
    geo_to_vec(d10_to_deg16(129), d10_to_deg16(870),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 210; craters[nc].depth = 44; craters[nc].rim = 10; craters[nc].peak = 0; ++nc;
    /* Jezero Crater (18.4N, 77.6E) */
    geo_to_vec(d10_to_deg16(184), d10_to_deg16(776),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 28; craters[nc].depth = 34; craters[nc].rim = 14; craters[nc].peak = 0; ++nc;
    /* Gale Crater (5.4S, 137.8E) with Mount Sharp central peak */
    geo_to_vec(d10_to_deg16(-54), d10_to_deg16(1378),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 42; craters[nc].depth = 42; craters[nc].rim = 16; craters[nc].peak = 26; ++nc;
    /* Additional southern highland craters */
    unsigned cseed = 0x4d415253u;
    while (nc < 28) {
        int lat_d10 = -680 + (int)(lcg_step(&cseed) % 950u); /* biased south */
        int lon_d10 = -1800 + (int)(lcg_step(&cseed) % 3600u);
        geo_to_vec(d10_to_deg16(lat_d10), d10_to_deg16(lon_d10),
                   &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
        int sz = 16 + (int)(lcg_step(&cseed) % 75u);
        craters[nc].rad2 = sz;
        craters[nc].depth = 16 + (sz >> 2);
        craters[nc].rim = 8 + (sz >> 4);
        craters[nc].peak = (sz > 55) ? 9 : 0;
        ++nc;
    }

    for (int v = 0; v < TEX_H; ++v) {
        int sl = (int)g_tex_sin_lat[v];
        int cl = (int)g_tex_cos_lat[v];
        int lat_d10 = 900 - (v * 1800) / (TEX_H - 1);
        for (int u = 0; u < TEX_W; ++u) {
            int ox = (cl * (int)g_tex_sin_lon[u]) >> 12;
            int oy = sl;
            int oz = (cl * (int)g_tex_cos_lon[u]) >> 12;
            int lon_d10 = ((u * 3600) / TEX_W) - 1800;

            int n_macro = fbm3d(ox, oy, oz, 36, 4, 11u);      /* 0..1024 */
            int n_detail = fbm3d(ox, oy, oz, 140, 3, 29u);    /* 0..1024 */
            int n_albedo = fbm3d(ox, oy, oz, 48, 3, 73u);     /* 0..1024 */

            /* Hemispheric dichotomy: northern lowlands lower, southern highlands higher */
            int elev = 114 - (oy >> 6) + ((n_macro - 512) >> 3) + ((n_detail - 512) >> 5);

            /* Tharsis volcanic rise */
            int d_tha = chord_d2(ox, oy, oz, tha_x, tha_y, tha_z);
            if (d_tha < 1500) {
                int t = 256 - (d_tha * 256) / 1500;
                elev += (t * 48) >> 8;
            }

            /* Olympus Mons giant shield volcano + summit caldera */
            int d_oly = chord_d2(ox, oy, oz, oly_x, oly_y, oly_z);
            if (d_oly < 210) {
                int t = 256 - (d_oly * 256) / 210;
                int cone = (t * t * 118) >> 16;
                if (d_oly < 10) cone -= (10 - d_oly) * 3; /* summit caldera */
                elev += cone;
            }

            /* Elysium Mons volcanic rise */
            int d_ely = chord_d2(ox, oy, oz, ely_x, ely_y, ely_z);
            if (d_ely < 180) {
                int t = 256 - (d_ely * 256) / 180;
                elev += (t * 46) >> 8;
            }

            /* Valles Marineris: iconic 4000 km equatorial tectonic canyon rift */
            if (lon_d10 > -1040 && lon_d10 < -280) {
                int mid_lat = -125 - ((lon_d10 + 660) / 10) + ((n_detail - 512) >> 4);
                int dlat = ag_abs(lat_d10 - mid_lat);
                int taper = 256;
                if (lon_d10 < -920) taper = ((lon_d10 + 1040) * 256) / 120;
                else if (lon_d10 > -400) taper = ((-280 - lon_d10) * 256) / 120;
                int half_w = 24 + ((taper * 26) >> 8);
                if (dlat < half_w) {
                    int ct = 256 - (dlat * 256) / ag_max(half_w, 1);
                    elev -= (ct * taper * 88) >> 16;
                } else if (dlat < half_w + 22) {
                    int rt = 256 - ((dlat - half_w) * 256) / 22;
                    elev += (rt * taper * 14) >> 16;
                }
            }

            /* Stamp impact basins & craters */
            for (int c = 0; c < nc; ++c) {
                elev += eval_crater(ox, oy, oz, &craters[c]);
            }

            elev = ag_clamp(elev, 0, 255);

            /* Martian basalt dark albedo regions (Syrtis Major, Acidalia, Solis, Utopia) */
            int dark = 0;
            int d_syr = chord_d2(ox, oy, oz, syr_x, syr_y, syr_z);
            if (d_syr < 420) {
                int w = 256 - (d_syr * 256) / 420;
                dark += (w * (180 + (n_detail >> 3))) >> 8;
            }
            int d_aci = chord_d2(ox, oy, oz, aci_x, aci_y, aci_z);
            if (d_aci < 950) {
                int w = 256 - (d_aci * 256) / 950;
                dark += (w * 175) >> 8;
            }
            int d_sol = chord_d2(ox, oy, oz, sol_x, sol_y, sol_z);
            if (d_sol < 420) {
                int w = 256 - (d_sol * 256) / 420;
                dark += (w * 145) >> 8;
            }
            int d_uto = chord_d2(ox, oy, oz, uto_x, uto_y, uto_z);
            if (d_uto < 680) {
                int w = 256 - (d_uto * 256) / 680;
                dark += (w * 115) >> 8;
            }
            /* Southern dark mare belt (Mare Erythraeum / Sirenum) */
            if (lat_d10 > -380 && lat_d10 < -100 && n_albedo < 460) {
                dark += (460 - n_albedo) >> 1;
            }
            dark = ag_clamp(dark + ((480 - n_albedo) >> 3), 0, 255);

            /* Rust ochre highlands -> bright dusty butterscotch -> dark charcoal basalt */
            unsigned col;
            if (elev > 175) {
                int t = ag_clamp((elev - 175) * 3, 0, 255);
                col = ag_blend(0xd87544u, 0xedb07cu, t); /* Dusty volcanic summit ochre */
            } else if (elev > 95) {
                int t = ((elev - 95) * 255) / 80;
                col = ag_blend(0xb84c28u, 0xd87544u, t); /* Rust highlands */
            } else {
                int t = (elev * 255) / 95;
                col = ag_blend(0x883a22u, 0xb84c28u, t); /* Deep basins & canyons */
            }

            /* Apply dark basaltic Syrtis Major / Acidalia shading */
            if (dark > 0) {
                col = ag_blend(col, 0x523126u, ag_clamp((dark * 195) >> 8, 0, 210));
            }
            /* Fine surface regolith mottling */
            int mot = (n_detail - 512) >> 3;
            if (mot > 0) col = ag_blend(col, 0xf2b586u, ag_clamp(mot, 0, 64));
            else col = ag_blend(col, 0x5c2618u, ag_clamp(-mot, 0, 64));

            /* North & South Polar CO2/Water Ice Caps with spiral trough modulation */
            int ice = 0;
            int ice_noise = (n_detail - 512) >> 3;
            if (lat_d10 > 775 + ice_noise) {
                ice = ag_clamp((lat_d10 - (775 + ice_noise)) * 6, 0, 255);
            } else if (lat_d10 < -805 + ice_noise) {
                ice = ag_clamp(((-805 + ice_noise) - lat_d10) * 6, 0, 255);
            }
            unsigned char sp = 0;
            if (ice > 0) {
                col = ag_blend(col, 0xf2f4f8u, ice);
                sp = (unsigned char)(ice >> 2);
            }

            int idx = v * TEX_W + u;
            tex->albedo[idx] = col;
            tex->elev[idx] = (unsigned char)elev;
            tex->cloud[idx] = 0;
            tex->spec[idx] = sp;
        }
    }

    bake_bump_from_elev(tex, 30);
}

static void bake_moon(PlanetTex *tex) {
    /* Real Lunar Maria flood-basalt basins (lat_d10, lon_d10, rad2, darkness) */
    typedef struct { int x, y, z, rad2, dark, drop; } MareDef;
    static const int mare_cfg[10][5] = {
        {  184,  -574, 1450, 215, 58 }, /* Oceanus Procellarum */
        {  328,  -156,  860, 225, 62 }, /* Mare Imbrium */
        {  280,   175,  380, 210, 52 }, /* Mare Serenitatis */
        {   85,   314,  490, 225, 56 }, /* Mare Tranquillitatis (Apollo 11) */
        {  -78,   513,  340, 195, 48 }, /* Mare Fecunditatis */
        {  170,   591,  155, 225, 58 }, /* Mare Crisium (isolated oval) */
        { -213,  -166,  380, 185, 44 }, /* Mare Nubium */
        { -244,  -386,  190, 190, 44 }, /* Mare Humorum */
        { -152,   355,  170, 185, 44 }, /* Mare Nectaris */
        { -530, -1690, 1650,  95, 76 }  /* South Pole-Aitken far-side basin */
    };
    MareDef maria[10];
    for (int i = 0; i < 10; ++i) {
        geo_to_vec(d10_to_deg16(mare_cfg[i][0]), d10_to_deg16(mare_cfg[i][1]),
                   &maria[i].x, &maria[i].y, &maria[i].z);
        maria[i].rad2 = mare_cfg[i][2];
        maria[i].dark = mare_cfg[i][3];
        maria[i].drop = mare_cfg[i][4];
    }

    /* Prominent named + multi-scale procedural lunar impact craters */
    CraterStamp craters[48];
    int nc = 0;
    /* 0: Tycho Crater (43.3S, 11.2W) */
    geo_to_vec(d10_to_deg16(-433), d10_to_deg16(-112),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 42; craters[nc].depth = 56; craters[nc].rim = 24; craters[nc].peak = 22; ++nc;
    /* 1: Copernicus Crater (9.6N, 20.1W) */
    geo_to_vec(d10_to_deg16(96), d10_to_deg16(-201),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 48; craters[nc].depth = 54; craters[nc].rim = 26; craters[nc].peak = 24; ++nc;
    /* 2: Shackleton South Pole Crater (89.9S, 0.0E) */
    geo_to_vec(d10_to_deg16(-899), 0,
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 34; craters[nc].depth = 62; craters[nc].rim = 28; craters[nc].peak = 0; ++nc;
    /* 3: Kepler Crater (8.1N, 38.0W) */
    geo_to_vec(d10_to_deg16(81), d10_to_deg16(-380),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 24; craters[nc].depth = 36; craters[nc].rim = 16; craters[nc].peak = 8; ++nc;
    /* 4: Clavius (58.4S, 14.4W) */
    geo_to_vec(d10_to_deg16(-584), d10_to_deg16(-144),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 120; craters[nc].depth = 48; craters[nc].rim = 18; craters[nc].peak = 0; ++nc;
    /* 5: Plato (51.6N, 9.3W) */
    geo_to_vec(d10_to_deg16(516), d10_to_deg16(-93),
               &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
    craters[nc].rad2 = 42; craters[nc].depth = 42; craters[nc].rim = 18; craters[nc].peak = 0; ++nc;

    unsigned cseed = 0x1004a110u;
    while (nc < 48) {
        int lat_d10 = -820 + (int)(lcg_step(&cseed) % 1640u);
        int lon_d10 = -1800 + (int)(lcg_step(&cseed) % 3600u);
        geo_to_vec(d10_to_deg16(lat_d10), d10_to_deg16(lon_d10),
                   &craters[nc].cx, &craters[nc].cy, &craters[nc].cz);
        int sz = 12 + (int)(lcg_step(&cseed) % 86u);
        craters[nc].rad2 = sz;
        craters[nc].depth = 16 + (sz >> 2);
        craters[nc].rim = 8 + (sz >> 4);
        craters[nc].peak = (sz > 50) ? 10 : 0;
        ++nc;
    }

    int ty_x = craters[0].cx, ty_y = craters[0].cy, ty_z = craters[0].cz;
    int co_x = craters[1].cx, co_y = craters[1].cy, co_z = craters[1].cz;
    int sh_x = craters[2].cx, sh_y = craters[2].cy, sh_z = craters[2].cz;

    for (int v = 0; v < TEX_H; ++v) {
        int sl = (int)g_tex_sin_lat[v];
        int cl = (int)g_tex_cos_lat[v];
        for (int u = 0; u < TEX_W; ++u) {
            int ox = (cl * (int)g_tex_sin_lon[u]) >> 12;
            int oy = sl;
            int oz = (cl * (int)g_tex_cos_lon[u]) >> 12;

            int n_macro = fbm3d(ox, oy, oz, 38, 4, 101u);
            int n_micro = fbm3d(ox, oy, oz, 175, 3, 211u);

            int elev = 138 + ((n_macro - 512) >> 3) + ((n_micro - 512) >> 5);
            int mare_amt = 0;

            /* Perturb mare coastlines organically using 3D noise */
            int warp = ((n_macro - 512) * 3) >> 2;
            for (int m = 0; m < 10; ++m) {
                int d2 = chord_d2(ox, oy, oz, maria[m].x, maria[m].y, maria[m].z);
                int eff_r2 = ag_max(maria[m].rad2 + ((warp * maria[m].rad2) >> 10), 40);
                if (d2 < eff_r2) {
                    int t = 256 - (d2 * 256) / eff_r2;
                    /* Crisp basalt flood fill with smooth border */
                    int s = ag_clamp(t * 2, 0, 256);
                    int dm = (s * maria[m].dark) >> 8;
                    if (dm > mare_amt) mare_amt = dm;
                    elev -= (s * maria[m].drop) >> 8;
                }
            }

            /* Stamp craters (attenuated slightly inside smooth maria except young Tycho/Copernicus) */
            int crater_rim_bright = 0;
            for (int c = 0; c < nc; ++c) {
                int ch = eval_crater(ox, oy, oz, &craters[c]);
                if (ch != 0) {
                    if (c >= 4 && mare_amt > 140) ch >>= 1;
                    elev += ch;
                    if (ch > 6) crater_rim_bright += ch * 3;
                }
            }

            /* Tycho & Copernicus iconic bright radial ejecta ray systems */
            int ray_bright = 0;
            int d_ty = chord_d2(ox, oy, oz, ty_x, ty_y, ty_z);
            if (d_ty > 24 && d_ty < 2200) {
                int ang_u = atan2_u_q4(ox - ty_x, oz - ty_z);
                int streak = ag_sin256(((ang_u * 9) >> 4) % 360) +
                             ag_cos256(((ang_u * 15) >> 4) % 360);
                if (streak > 140) {
                    int fall = ((2200 - d_ty) * 256) / 2200;
                    ray_bright += ((streak - 140) * fall) >> 9;
                }
            }
            int d_co = chord_d2(ox, oy, oz, co_x, co_y, co_z);
            if (d_co > 28 && d_co < 950) {
                int ang_u = atan2_u_q4(ox - co_x, oy - co_y);
                int streak = ag_sin256(((ang_u * 11) >> 4) % 360);
                if (streak > 90) {
                    int fall = ((950 - d_co) * 256) / 950;
                    ray_bright += ((streak - 90) * fall) >> 9;
                }
            }

            elev = ag_clamp(elev, 0, 255);

            /* Bright pale anorthosite highlands vs dark charcoal-blue basalt maria */
            int hi_val = ag_clamp(174 + ((n_micro - 512) >> 4) + ((elev - 128) >> 2), 130, 232);
            unsigned hi_col = ag_rgb(hi_val, hi_val, ag_clamp(hi_val + 4, 0, 255));
            int ma_val = ag_clamp(78 + ((n_micro - 512) >> 5), 54, 108);
            unsigned ma_col = ag_rgb(ma_val - 4, ma_val, ma_val + 10);

            unsigned col = ag_blend(hi_col, ma_col, ag_clamp(mare_amt, 0, 240));
            int bright = ag_clamp(crater_rim_bright + ray_bright, 0, 180);
            if (bright > 0) col = ag_blend(col, 0xf2f4fau, bright);

            /* Shackleton South Pole permanently shadowed dark floor / bright rim contrast */
            int d_sh = chord_d2(ox, oy, oz, sh_x, sh_y, sh_z);
            if (d_sh < 22) {
                col = ag_blend(col, 0x303642u, 180);
            } else if (d_sh < 44) {
                col = ag_blend(col, 0xf4f7ffu, 150);
            }

            int idx = v * TEX_W + u;
            tex->albedo[idx] = col;
            tex->elev[idx] = (unsigned char)elev;
            tex->cloud[idx] = 0;
            tex->spec[idx] = 0;
        }
    }

    bake_bump_from_elev(tex, 36);
}

static void bake_kepler(PlanetTex *tex) {
    /* Anchors for Kepler-Vibe landmarks so procedural terrain matches telemetry! */
    int ato_x, ato_y, ato_z; /* Emerald Atoll (12.4N, 28.5E) */
    int cal_x, cal_y, cal_z; /* Vibe Caldera (24.8N, 112.0W) */
    int trn_x, trn_y, trn_z; /* Azure Trench (18.2S, 64.0W) */
    int arc_x, arc_y, arc_z; /* Aethelgard Arch (6.5S, 142.3E) */
    int cyc_x, cyc_y, cyc_z; /* Southern Cyclone Eye (29.0S, 45.0E) */
    geo_to_vec(d10_to_deg16(124),  d10_to_deg16(285),   &ato_x, &ato_y, &ato_z);
    geo_to_vec(d10_to_deg16(248),  d10_to_deg16(-1120), &cal_x, &cal_y, &cal_z);
    geo_to_vec(d10_to_deg16(-182), d10_to_deg16(-640),  &trn_x, &trn_y, &trn_z);
    geo_to_vec(d10_to_deg16(-65),  d10_to_deg16(1423),  &arc_x, &arc_y, &arc_z);
    geo_to_vec(d10_to_deg16(-290), d10_to_deg16(450),   &cyc_x, &cyc_y, &cyc_z);

    for (int v = 0; v < TEX_H; ++v) {
        int sl = (int)g_tex_sin_lat[v];
        int cl = (int)g_tex_cos_lat[v];
        int lat_d10 = 900 - (v * 1800) / (TEX_H - 1);
        for (int u = 0; u < TEX_W; ++u) {
            int ox = (cl * (int)g_tex_sin_lon[u]) >> 12;
            int oy = sl;
            int oz = (cl * (int)g_tex_cos_lon[u]) >> 12;

            /* Archipelago continent fBm + ridged volcanic arcs */
            int cont = fbm3d(ox, oy, oz, 42, 4, 307u);      /* 0..1024 */
            int arch = fbm3d(ox, oy, oz, 105, 3, 419u);     /* 0..1024 */
            int ridge = 1024 - ag_abs(arch - 512) * 2;      /* 0..1024 */

            /* Sea level at elev = 108 */
            int elev = 94 + ((cont - 512) >> 2) + ((ridge - 512) >> 4);

            /* Landmark 0: Emerald Atoll - ring island surrounding turquoise lagoon */
            int d_ato = chord_d2(ox, oy, oz, ato_x, ato_y, ato_z);
            if (d_ato < 210) {
                int ring = ag_abs(d_ato - 68);
                if (ring < 38) elev = ag_max(elev, 128 + ((38 - ring) >> 1));
                else if (d_ato < 68) elev = ag_min(elev, 101); /* turquoise lagoon */
            }

            /* Landmark 1: Vibe Caldera - towering snow-capped volcanic island arc */
            int d_cal = chord_d2(ox, oy, oz, cal_x, cal_y, cal_z);
            if (d_cal < 560) {
                int t = 256 - (d_cal * 256) / 560;
                elev += (t * t * 138) >> 16;
                if (d_cal < 14) elev -= (14 - d_cal) * 2;
            }

            /* Landmark 2: Azure Abyss Trench - deep oceanic chasm */
            int d_trn = chord_d2(ox, oy, oz, trn_x, trn_y, trn_z);
            if (d_trn < 480) {
                int t = 256 - (d_trn * 256) / 480;
                elev -= (t * 92) >> 8;
            }

            /* Landmark 3: Aethelgard Archipelago - lush island chain */
            int d_arc = chord_d2(ox, oy, oz, arc_x, arc_y, arc_z);
            if (d_arc < 620) {
                int t = 256 - (d_arc * 256) / 620;
                elev += (t * (54 + ((arch - 512) >> 4))) >> 8;
            }

            elev = ag_clamp(elev, 0, 255);

            unsigned col;
            unsigned char sp = 0;

            if (elev < 108) {
                /* Ocean bathymetry: deep sapphire -> cobalt -> luminous turquoise shelf */
                if (elev < 64) {
                    col = ag_blend(0x061b48u, 0x0d4284u, (elev * 255) / 64);
                } else if (elev < 96) {
                    col = ag_blend(0x0d4284u, 0x107ca8u, ((elev - 64) * 255) / 32);
                } else {
                    col = ag_blend(0x107ca8u, 0x20d0c8u, ((elev - 96) * 255) / 12);
                }
                sp = 220; /* High ocean specular glint */
            } else if (elev < 114) {
                /* Warm golden coral beach */
                col = ag_blend(0xc8be7eu, 0x28b86au, ((elev - 108) * 255) / 6);
            } else if (elev < 168) {
                /* Lush emerald & jade archipelago rainforest */
                int t = ((elev - 114) * 255) / 54;
                col = ag_blend(0x1da85cu, 0x146e48u, t);
                if (arch > 620) col = ag_blend(col, 0x36c86cu, (arch - 620) >> 2);
            } else if (elev < 208) {
                /* Highland mossy ridges -> basalt cliffs */
                col = ag_blend(0x3a6e46u, 0x6e767eu, ((elev - 168) * 255) / 40);
            } else {
                /* Alpine snow-capped summits */
                col = ag_blend(0x98a4b2u, 0xf0f6ffu, ag_clamp((elev - 208) * 6, 0, 255));
                sp = 64;
            }

            /* Boreal & Austral polar sea-ice caps */
            int ice_band = 715 + ((arch - 512) >> 3);
            if (ag_abs(lat_d10) > ice_band) {
                int ice = ag_clamp((ag_abs(lat_d10) - ice_band) * 5, 0, 255);
                col = ag_blend(col, 0xe8f4ffu, ice);
                sp = (unsigned char)ag_max((int)sp, ice >> 1);
            }

            /* Swirling trade-wind + cyclonic cloud layer (domain-warped 3D fBm) */
            int shear = (sl * 3) >> 3;
            int wx = ox + ((ag_sin256(((oy * 2 + oz) >> 5) % 360) * 3) >> 1) + shear;
            int wy = oy + (ag_cos256(((ox * 2 - oz) >> 5) % 360) >> 1);
            int wz = oz + ((ag_sin256(((ox + oy * 2) >> 5) % 360) * 3) >> 1);
            int c1 = fbm3d(wx, wy, wz, 56, 3, 557u);
            int c2 = fbm3d(ox + (c1 - 512) * 2, oy, oz - (c1 - 512) * 2, 112, 2, 701u);
            int cld = ((c1 * 3 + c2) >> 2) - 548;

            /* Iconic spiral storm arms around Southern Cyclone Eye */
            int d_cyc = chord_d2(ox, oy, oz, cyc_x, cyc_y, cyc_z);
            if (d_cyc < 480) {
                int ang_u = atan2_u_q4(ox - cyc_x, oz - cyc_z);
                int r_s = (int)ag_isqrt((unsigned)d_cyc);
                int spiral = ag_sin256(((ang_u >> 2) + r_s * 22) % 360);
                if (d_cyc < 16) cld = -100; /* Clear cyclone eye! */
                else if (spiral > -20) cld += ((480 - d_cyc) * (spiral + 20)) >> 8;
            }

            int cld_a = (cld > 0) ? ag_clamp((cld * 235) / 170, 0, 225) : 0;

            int idx = v * TEX_W + u;
            tex->albedo[idx] = col;
            tex->elev[idx] = (unsigned char)elev;
            tex->cloud[idx] = (unsigned char)cld_a;
            tex->spec[idx] = sp;
        }
    }

    bake_bump_from_elev(tex, 26);
}

static void ensure_world_baked(int world) {
    if (g_baked_world == world) return;
    if (world == WORLD_MARS) bake_mars(g_tex);
    else if (world == WORLD_MOON) bake_moon(g_tex);
    else bake_kepler(g_tex);
    g_baked_world = world;
}

/* ---- Viewport Clipped Drawing Helpers ---- */

static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (a <= 0) return;
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static inline void vp_px_add(int x, int y, unsigned rgb, int a) {
    if (a <= 0) return;
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned dst = ag_fb[y * AG_W + x];
        int r = (int)((dst >> 16) & 255u) + ((((int)(rgb >> 16) & 255) * a) >> 8);
        int g = (int)((dst >> 8) & 255u) + ((((int)(rgb >> 8) & 255) * a) >> 8);
        int b = (int)(dst & 255u) + ((((int)rgb & 255) * a) >> 8);
        ag_fb[y * AG_W + x] = ag_rgb(r, g, b);
    }
}

static void vp_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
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

/* ---- Kepler-Vibe Twin Companion Moons in Backdrop ---- */

static void draw_twin_moons(const AppState *st, int lvx, int lvy, int lvz) {
    /* Moon 1 (Lyra): warm amber-gold moon at upper-left space */
    /* Moon 2 (Nyx): luminous violet-cyan moon at lower-right space */
    int bob1 = ag_sin256((st->tick * 2) % 360) >> 5;
    int bob2 = ag_cos256((st->tick * 2 + 120) % 360) >> 5;
    struct {
        int cx, cy, r, hr;
        unsigned base, glow;
    } moons[2] = {
        { VP_X + 44, VP_Y + 74 + bob1, 13, 25, 0xf2ca7cu, 0xd89b44u },
        { VP_X + VP_W - 42, VP_Y + VP_H - 64 + bob2, 9, 20, 0xb8b2ffu, 0x7c6cf2u }
    };

    for (int m = 0; m < 2; ++m) {
        int cx = moons[m].cx, cy = moons[m].cy;
        int r = moons[m].r, hr = moons[m].hr;
        int r2 = r * r, hr2 = hr * hr;
        for (int dy = -hr; dy <= hr; ++dy) {
            for (int dx = -hr; dx <= hr; ++dx) {
                int d2 = dx * dx + dy * dy;
                if (d2 > hr2) continue;
                int sx = cx + dx, sy = cy + dy;
                if (d2 > r2) {
                    int dist = (int)ag_isqrt((unsigned)d2);
                    int t = hr - dist;
                    int span = ag_max(hr - r, 1);
                    int a = (t * t * 105) / (span * span);
                    vp_px_add(sx, sy, moons[m].glow, a);
                } else {
                    int nz = (int)ag_isqrt((unsigned)(r2 - d2));
                    int nx = (dx * 4096) / r;
                    int ny = (-dy * 4096) / r;
                    int nzv = (nz * 4096) / r;
                    int ndl = (nx * lvx + ny * lvy + nzv * lvz) >> 12;
                    int lit = ag_clamp(58 + ((ag_max(ndl, 0) * 215) >> 12), 45, 255);
                    int mr = ((((int)(moons[m].base >> 16) & 255) * lit) >> 8);
                    int mg = ((((int)(moons[m].base >> 8) & 255) * lit) >> 8);
                    int mb = ((((int)moons[m].base & 255) * lit) >> 8);
                    /* Subtle rim glow */
                    int rim = 256 - ((nzv * 256) >> 12);
                    unsigned c = ag_blend(ag_rgb(mr, mg, mb), moons[m].glow, (rim * rim) >> 9);
                    vp_px(sx, sy, c);
                }
            }
        }
    }
}

/* ---- 3D Orbiting Satellite Trajectory (Back-Arc + Front-Arc + Spacecraft) ---- */

static void sat_planet_pos(const WorldDef *w, int phase16, int rad_q12,
                           int *ox, int *oy, int *oz) {
    /* Circular inclined orbit in planet frame:
     * u_orb = (cos(phase), 0, sin(phase)), tilted by inclination around X, then node around Y */
    int cp = cos4096(phase16);
    int sp = sin4096(phase16);
    int ci = cos4096(w->sat_incl_deg * DEG_SCALE);
    int si = sin4096(w->sat_incl_deg * DEG_SCALE);
    int ca = cos4096(w->sat_asc_deg * DEG_SCALE);
    int sa = sin4096(w->sat_asc_deg * DEG_SCALE);

    int x1 = cp;
    int y1 = (sp * si) >> 12;
    int z1 = (sp * ci) >> 12;

    int x2 = (x1 * ca + z1 * sa) >> 12;
    int y2 = y1;
    int z2 = (-x1 * sa + z1 * ca) >> 12;

    *ox = (x2 * rad_q12) >> 12;
    *oy = (y2 * rad_q12) >> 12;
    *oz = (z2 * rad_q12) >> 12;
}

static int sat_point_behind_globe(int sx, int sy, int vz) {
    int dx = sx - GLOBE_CX;
    int dy = sy - GLOBE_CY;
    return (vz < HORIZ_VZ) && (dx * dx + dy * dy < (GLOBE_R + 1) * (GLOBE_R + 1));
}

static void draw_satellite_layer(const AppState *st, const Mat3 *cam, int front_pass) {
    if (!st->show_sat) return;
    const WorldDef *w = &WORLDS[st->world];
    const int steps = 96;
    int prev_sx = 0, prev_sy = 0, prev_vz = 0, has_prev = 0;

    for (int i = 0; i <= steps; ++i) {
        int ph = (i * DEG_FULL) / steps;
        int ox, oy, oz, vx, vy, vz, sx, sy;
        sat_planet_pos(w, ph, w->sat_alt_q12, &ox, &oy, &oz);
        planet_to_view(cam, ox, oy, oz, &vx, &vy, &vz);
        if (!project_view(vx, vy, vz, &sx, &sy)) { has_prev = 0; continue; }

        if (has_prev) {
            int mid_sx = (prev_sx + sx) >> 1;
            int mid_sy = (prev_sy + sy) >> 1;
            int mid_vz = (prev_vz + vz) >> 1;
            int behind = sat_point_behind_globe(mid_sx, mid_sy, mid_vz);

            if (!front_pass && behind) {
                /* Subtle dashed back-side arc behind planet (will be occluded by globe) */
                if ((i & 1) == 0) vp_line_a(prev_sx, prev_sy, sx, sy, 0x38bdf8u, 52);
            } else if (front_pass && !behind) {
                /* Calculate angular distance behind spacecraft for luminous orbital trail */
                int diff = (st->sat_phase16 - ph) % DEG_FULL;
                if (diff < 0) diff += DEG_FULL;
                if (diff < 75 * DEG_SCALE) {
                    int trail = 255 - (diff * 200) / (75 * DEG_SCALE);
                    unsigned tc = ag_blend(0x38bdf8u, 0xfef08au, trail >> 1);
                    vp_line_a(prev_sx, prev_sy, sx, sy, tc, ag_clamp(trail, 70, 235));
                } else {
                    int alpha = (mid_vz > 0) ? 95 : 55;
                    vp_line_a(prev_sx, prev_sy, sx, sy, 0x38bdf8u, alpha);
                }
            }
        }
        prev_sx = sx; prev_sy = sy; prev_vz = vz; has_prev = 1;
    }

    /* Draw spacecraft & nadir ground-track ping in its proper depth pass */
    int ox, oy, oz, vx, vy, vz, sx, sy;
    sat_planet_pos(w, st->sat_phase16, w->sat_alt_q12, &ox, &oy, &oz);
    planet_to_view(cam, ox, oy, oz, &vx, &vy, &vz);
    if (!project_view(vx, vy, vz, &sx, &sy)) return;
    int sat_behind = sat_point_behind_globe(sx, sy, vz);

    if (front_pass && !sat_behind) {
        /* Nadir sub-satellite groundtrack target on globe surface (R = 1.0) */
        int gox, goy, goz, gvx, gvy, gvz, gsx, gsy;
        sat_planet_pos(w, st->sat_phase16, Q12, &gox, &goy, &goz);
        planet_to_view(cam, gox, goy, goz, &gvx, &gvy, &gvz);
        if (gvz > HORIZ_VZ + 120 && project_view(gvx, gvy, gvz, &gsx, &gsy)) {
            /* Dotted telemetry beam from satellite down to sub-satellite point */
            for (int k = 1; k < 8; ++k) {
                int bx = gsx + ((sx - gsx) * k) / 8;
                int by = gsy + ((sy - gsy) * k) / 8;
                vp_px_a(bx, by, 0x38bdf8u, 115);
            }
            /* Pulsing nadir ground-track ring */
            int pr = 2 + ((st->tick >> 3) & 1);
            ag_circle(gsx, gsy, pr, 0x38bdf8u);
            vp_px(gsx, gsy, 0xffffffu);
        }

        /* Crisp spacecraft silhouette: gold thermal bus + cyan solar wings */
        vp_px_add(sx, sy, 0x38bdf8u, 110);
        for (int dy = -3; dy <= 3; ++dy) {
            for (int dx = -3; dx <= 3; ++dx) {
                if (dx * dx + dy * dy <= 9) vp_px_add(sx + dx, sy + dy, 0x38bdf8u, 55);
            }
        }
        ag_rect(sx - 5, sy - 1, 3, 3, 0x38bdf8u); /* Left solar wing */
        ag_rect(sx + 3, sy - 1, 3, 3, 0x38bdf8u); /* Right solar wing */
        ag_rect(sx - 1, sy - 1, 3, 3, 0xfbbf24u); /* Gold bus core */
        vp_px(sx, sy, 0xffffffu);

        /* Compact live satellite callsign */
        int lx = ag_clamp(sx + 9, VP_X + 4, VP_X + VP_W - 44);
        int ly = ag_clamp(sy - 4, VP_Y + 14, VP_Y + VP_H - 14);
        ag_text(lx + 1, ly + 1, w->sat_name, 0x050810u);
        ag_text(lx, ly, w->sat_name, 0x7dd3fcu);
    }
}

/* ---- True Per-Pixel Ray-Sphere Shaded 240px Planetary Globe ---- */

static void draw_atmosphere_halo(const AppState *st, int lvx, int lvy, int lvz) {
    if (!st->show_atmo) return;
    const WorldDef *w = &WORLDS[st->world];
    int astr = w->atmo_strength;
    if (astr <= 0) return;

    int r_in2 = (GLOBE_R - 2) * (GLOBE_R - 2);
    int r_out2 = HALO_R * HALO_R;
    int span = HALO_R - (GLOBE_R - 2);

    for (int dy = -HALO_R; dy <= HALO_R; ++dy) {
        int sy = GLOBE_CY + dy;
        if (sy < VP_Y || sy >= VP_Y + VP_H) continue;
        for (int dx = -HALO_R; dx <= HALO_R; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r_in2 || d2 > r_out2) continue;
            int sx = GLOBE_CX + dx;
            if (sx < VP_X || sx >= VP_X + VP_W) continue;

            int dist = (int)ag_isqrt((unsigned)d2);
            int t = HALO_R - dist;
            if (t <= 0) continue;
            int fall = (t * t * 255) / (span * span);

            /* Modulate corona brightness by alignment with view-space sun vector */
            int rx = (dx * 4096) / ag_max(dist, 1);
            int ry = (-dy * 4096) / ag_max(dist, 1);
            int sun_align = (rx * lvx + ry * lvy + (lvz >> 2)) >> 12;
            int sun_fac = ag_clamp(70 + ((sun_align + 1024) >> 4), 24, 255);

            int a = (fall * sun_fac * astr) >> 16;
            unsigned hcol = w->atmo_halo;
            if (sun_align < 600 && sun_align > -900) {
                hcol = ag_blend(hcol, w->atmo_twilight, 80);
            }
            if (w->has_twin_moons && sun_align < -400) {
                /* Twin moon ambient violet-gold glow on night limb */
                hcol = ag_blend(hcol, 0x8070f0u, 145);
                a = ag_max(a, (fall * 62) >> 8);
            }
            vp_px_add(sx, sy, hcol, ag_clamp(a, 0, 210));
        }
    }
}

static void draw_globe_3d(const AppState *st, const Mat3 *cam,
                          int lx, int ly, int lz) {
    const WorldDef *w = &WORLDS[st->world];
    const PlanetTex *tex = g_tex;

    int m00 = cam->m[0][0], m01 = cam->m[0][1], m02 = cam->m[0][2];
    int m10 = cam->m[1][0], m11 = cam->m[1][1], m12 = cam->m[1][2];
    int m20 = cam->m[2][0], m21 = cam->m[2][1], m22 = cam->m[2][2];

    /* View center direction in planet space (for ocean Blinn-Phong specular half-vector) */
    int vpx = m02, vpy = m12, vpz = m22;
    int hx = lx + vpx, hy = ly + vpy, hz = lz + vpz;
    unsigned long long hlen = isqrt64((unsigned long long)((long long)hx * hx +
                                                           (long long)hy * hy +
                                                           (long long)hz * hz));
    if (hlen > 0ull) {
        hx = (int)(((long long)hx * 4096LL) / (long long)hlen);
        hy = (int)(((long long)hy * 4096LL) / (long long)hlen);
        hz = (int)(((long long)hz * 4096LL) / (long long)hlen);
    }

    int use_atmo = st->show_atmo;
    int astr = w->atmo_strength;
    int use_heat = st->show_heat;
    int has_clouds = w->has_clouds && !use_heat;
    int has_moons = w->has_twin_moons;
    int cloud_shift = st->cloud_drift_q4;
    int min_amb = use_heat ? 72 : (has_moons ? 22 : (use_atmo && astr > 100 ? 18 : 13));

    /* Pre-unpack atmosphere RGB for fast inner-loop shading */
    int ad_r = (int)((w->atmo_day >> 16) & 255u);
    int ad_g = (int)((w->atmo_day >> 8) & 255u);
    int ad_b = (int)(w->atmo_day & 255u);
    int at_r = (int)((w->atmo_twilight >> 16) & 255u);
    int at_g = (int)((w->atmo_twilight >> 8) & 255u);
    int at_b = (int)(w->atmo_twilight & 255u);

    for (int dy = -GLOBE_R; dy <= GLOBE_R; ++dy) {
        int sy = GLOBE_CY + dy;
        if (sy < VP_Y || sy >= VP_Y + VP_H) continue;
        unsigned *fb_row = ag_fb + sy * AG_W;
        const GlobeRay *ray_row = g_rays + (dy + GLOBE_R) * GLOBE_BOX;

        for (int dx = -GLOBE_R; dx <= GLOBE_R; ++dx) {
            const GlobeRay *gr = &ray_row[dx + GLOBE_R];
            int edge_a = (int)gr->edge_a;
            if (edge_a == 0) continue;

            int sx = GLOBE_CX + dx;
            if (sx < VP_X || sx >= VP_X + VP_W) continue;

            /* 1. Rotate view-space ray-sphere hit normal into planet object space */
            int vx = gr->vx, vy = gr->vy, vz = gr->vz;
            int px = (m00 * vx + m01 * vy + m02 * vz) >> 12;
            int py = (m10 * vx + m11 * vy + m12 * vz) >> 12;
            int pz = (m20 * vx + m21 * vy + m22 * vz) >> 12;

            /* 2. Exact seamless spherical UV lookup (Q4 fixed-point for bilinear filter) */
            int u_q4 = atan2_u_q4(px, pz);
            int v_q4 = asin_v_q4(py);
            int u0 = (u_q4 >> 4) & (TEX_W - 1);
            int u1 = (u0 + 1) & (TEX_W - 1);
            int v0 = v_q4 >> 4;
            int v1 = (v0 + 1 < TEX_H) ? (v0 + 1) : (TEX_H - 1);
            int fu = u_q4 & 15;
            int fv = v_q4 & 15;

            int w00 = (16 - fu) * (16 - fv);
            int w10 = fu * (16 - fv);
            int w01 = (16 - fu) * fv;
            int w11 = fu * fv;

            int row0 = v0 * TEX_W;
            int row1 = v1 * TEX_W;
            int i00 = row0 + u0, i10 = row0 + u1;
            int i01 = row1 + u0, i11 = row1 + u1;

            /* 3. Sample surface color (bilinear albedo OR bilinear hypsometric heatmap) */
            int sr, sg, sb;
            if (use_heat) {
                int ev = ((int)tex->elev[i00] * w00 + (int)tex->elev[i10] * w10 +
                          (int)tex->elev[i01] * w01 + (int)tex->elev[i11] * w11) >> 8;
                unsigned hc = g_heat_lut[ag_clamp(ev, 0, 255)];
                sr = (int)((hc >> 16) & 255u);
                sg = (int)((hc >> 8) & 255u);
                sb = (int)(hc & 255u);
            } else {
                unsigned c00 = tex->albedo[i00], c10 = tex->albedo[i10];
                unsigned c01 = tex->albedo[i01], c11 = tex->albedo[i11];
                sr = (((int)((c00 >> 16) & 255u) * w00) + ((int)((c10 >> 16) & 255u) * w10) +
                      ((int)((c01 >> 16) & 255u) * w01) + ((int)((c11 >> 16) & 255u) * w11)) >> 8;
                sg = (((int)((c00 >> 8) & 255u) * w00) + ((int)((c10 >> 8) & 255u) * w10) +
                      ((int)((c01 >> 8) & 255u) * w01) + ((int)((c11 >> 8) & 255u) * w11)) >> 8;
                sb = (((int)(c00 & 255u) * w00) + ((int)(c10 & 255u) * w10) +
                      ((int)(c01 & 255u) * w01) + ((int)(c11 & 255u) * w11)) >> 8;
            }

            /* 4. Perturb surface normal with tangent-space bump map for 3D crater/mountain relief */
            int bu = (int)tex->bump_u[i00];
            int bv = (int)tex->bump_v[i00];
            int py_idx = ag_min(ag_abs(py) >> 4, 256);
            int inv_r = g_inv_rxz_lut[py_idx];
            int nx = px, ny = py, nz = pz;
            if (inv_r > 0 && (bu != 0 || bv != 0)) {
                int ex = (pz * inv_r) >> 12;
                int ez = (-px * inv_r) >> 12;
                int sx_t = (-ez * py) >> 12;
                int sy_t = -(int)g_rxz_lut[py_idx];
                int sz_t = (ex * py) >> 12;
                nx = px - ((ex * bu + sx_t * bv) >> 7);
                ny = py - ((sy_t * bv) >> 7);
                nz = pz - ((ez * bu + sz_t * bv) >> 7);
            }

            /* 5. Lambertian Day/Night Terminator & Relief Lighting */
            int ndotl_base = (px * lx + py * ly + pz * lz) >> 12;
            int ndotl_bump = (nx * lx + ny * ly + nz * lz) >> 12;
            /* Clamp bump shading cleanly near geometric terminator */
            if (ndotl_base < -380) ndotl_bump = ndotl_base;

            int diff;
            if (ndotl_bump > 0) {
                /* Subtle gamma-like lift on sunlit hemisphere for rich planetary presence */
                int lin = (ndotl_bump * 255) >> 12;
                diff = min_amb + (((255 - min_amb) * (lin * 3 + (int)ag_isqrt((unsigned)(lin * 255)))) >> 10);
            } else if (use_atmo && astr > 100 && ndotl_base > -380) {
                /* Soft atmospheric twilight wrap right across the terminator */
                int tw = (ndotl_base + 380) * min_amb;
                diff = min_amb + (tw / 380) / 3;
            } else {
                diff = min_amb;
            }
            diff = ag_clamp(diff, min_amb, 255);

            int fr = (sr * diff) >> 8;
            int fg = (sg * diff) >> 8;
            int fb = (sb * diff) >> 8;

            /* 6. Ocean Blinn-Phong Specular Glint (Kepler-Vibe seas & polar ice) */
            int cld_a = 0;
            if (has_clouds) {
                int cu_q4 = (u_q4 + cloud_shift) & 8191;
                int cu0 = (cu_q4 >> 4) & (TEX_W - 1);
                int cu1 = (cu0 + 1) & (TEX_W - 1);
                int cfu = cu_q4 & 15;
                int cw00 = (16 - cfu) * (16 - fv);
                int cw10 = cfu * (16 - fv);
                int cw01 = (16 - cfu) * fv;
                int cw11 = cfu * fv;
                cld_a = ((int)tex->cloud[row0 + cu0] * cw00 + (int)tex->cloud[row0 + cu1] * cw10 +
                         (int)tex->cloud[row1 + cu0] * cw01 + (int)tex->cloud[row1 + cu1] * cw11) >> 8;

                /* Subtle cloud drop-shadow cast onto ocean/land below */
                int sh_u = (cu0 + 3) & (TEX_W - 1);
                int sh_v = (v0 + 2 < TEX_H) ? (v0 + 2) : (TEX_H - 1);
                int sh_a = (int)tex->cloud[sh_v * TEX_W + sh_u];
                if (sh_a > 35 && ndotl_base > 0) {
                    int dim = 256 - ((sh_a * 85) >> 8);
                    fr = (fr * dim) >> 8;
                    fg = (fg * dim) >> 8;
                    fb = (fb * dim) >> 8;
                }
            }

            if (!use_heat && ndotl_base > 64) {
                int sp_mask = (int)tex->spec[i00];
                if (sp_mask > 0 && cld_a < 180) {
                    int ndoth = (px * hx + py * hy + pz * hz) >> 12;
                    if (ndoth > 2800) {
                        int s1 = (ndoth - 2800) * 256 / 1296; /* 0..256 */
                        int s2 = (s1 * s1) >> 8;
                        int s4 = (s2 * s2) >> 8;
                        int glint = (s4 * sp_mask * (255 - cld_a)) >> 16;
                        fr += glint;
                        fg += glint;
                        fb += (glint * 235) >> 8;
                    }
                }
            }

            /* 7. Swirling Cloud Layer Illumination (Kepler-Vibe) */
            if (has_clouds && cld_a > 4) {
                int c_lit = (ndotl_base > 0)
                    ? ag_clamp(24 + ((ndotl_base * 236) >> 12), 24, 255)
                    : ag_clamp(24 + ((ndotl_base + 380) >> 5), 14, 24);
                int cr = (246 * c_lit) >> 8;
                int cg = (250 * c_lit) >> 8;
                int cb = (255 * c_lit) >> 8;
                /* Warm sunset blush on clouds crossing the twilight terminator */
                if (ndotl_base > -320 && ndotl_base < 520) {
                    int tb = 256 - (ag_abs(ndotl_base - 80) * 256) / 440;
                    if (tb > 0) {
                        cr = ag_min(255, cr + ((tb * 48) >> 8));
                        cg = ag_min(255, cg + ((tb * 14) >> 8));
                    }
                }
                int ia = 255 - cld_a;
                fr = (fr * ia + cr * cld_a) >> 8;
                fg = (fg * ia + cg * cld_a) >> 8;
                fb = (fb * ia + cb * cld_a) >> 8;
            }

            /* 8. Atmospheric Fresnel Rim Glow & Twilight Terminator Scattering */
            if (use_atmo && astr > 0) {
                int fres = (int)gr->fresnel;
                int sun_limb = ag_clamp((ndotl_base + 768) >> 4, 0, 255);
                int rim_a = (fres * sun_limb * astr) >> 16;
                if (rim_a > 0) {
                    int tr = ad_r, tg = ad_g, tb = ad_b;
                    /* Shift toward warm amber-salmon near terminator */
                    if (ndotl_base < 900 && ndotl_base > -500) {
                        int tw = ag_clamp(256 - (ag_abs(ndotl_base - 150) * 256) / 700, 0, 255);
                        tr = (tr * (255 - tw) + at_r * tw) >> 8;
                        tg = (tg * (255 - tw) + at_g * tw) >> 8;
                        tb = (tb * (255 - tw) + at_b * tw) >> 8;
                    }
                    fr += (tr * rim_a) >> 8;
                    fg += (tg * rim_a) >> 8;
                    fb += (tb * rim_a) >> 8;
                }
            }

            /* 9. Kepler-Vibe Twin Moon Nightside Rim Glow */
            if (has_moons && !use_heat && ndotl_base < 120) {
                int night_w = ag_clamp((120 - ndotl_base) >> 3, 0, 255);
                int fres = (int)gr->fresnel;
                /* Upper-left warm Lyra moonlight + lower-right violet Nyx moonlight */
                int lyra_w = ag_clamp(((-vx + vy) >> 4), 0, 255);
                int nyx_w  = ag_clamp(((vx - vy) >> 4), 0, 255);
                int m_a = ((fres + 45) * night_w) >> 10;
                fr += (m_a * ((lyra_w * 210 + nyx_w * 115) >> 8)) >> 8;
                fg += (m_a * ((lyra_w * 165 + nyx_w * 105) >> 8)) >> 8;
                fb += (m_a * ((lyra_w * 95  + nyx_w * 245) >> 8)) >> 8;
            }

            unsigned pix = ag_rgb(fr, fg, fb);
            if (edge_a < 255) {
                fb_row[sx] = ag_blend(fb_row[sx], pix, edge_a);
            } else {
                fb_row[sx] = pix;
            }
        }
    }
}

/* ---- 3D Projected Lat/Lon Graticule Grid Overlay ---- */

static void draw_latlon_grid(const AppState *st, const Mat3 *cam) {
    if (!st->show_grid) return;
    const unsigned col_minor = st->show_heat ? 0xe2e8f0u : 0x7dd3fcu;
    const unsigned col_major = 0xfef08au; /* Equator & Prime Meridian highlight */

    /* Parallels every 30 deg (-60, -30, 0, +30, +60) */
    for (int lat = -60; lat <= 60; lat += 30) {
        int lat16 = lat * DEG_SCALE;
        int is_eq = (lat == 0);
        unsigned col = is_eq ? col_major : col_minor;
        int alpha = is_eq ? 115 : 68;
        int prev_sx = 0, prev_sy = 0, has_prev = 0;

        for (int lon = -180; lon <= 180; lon += 5) {
            int ox, oy, oz, vx, vy, vz, sx, sy;
            geo_to_vec(lat16, lon * DEG_SCALE, &ox, &oy, &oz);
            planet_to_view(cam, ox, oy, oz, &vx, &vy, &vz);
            if (vz > HORIZ_VZ + 24 && project_view(vx, vy, vz, &sx, &sy)) {
                if (has_prev) vp_line_a(prev_sx, prev_sy, sx, sy, col, alpha);
                prev_sx = sx; prev_sy = sy; has_prev = 1;
            } else {
                has_prev = 0;
            }
        }
    }

    /* Meridians every 30 deg (-180..150) */
    for (int lon = -180; lon < 180; lon += 30) {
        int lon16 = lon * DEG_SCALE;
        int is_pm = (lon == 0);
        unsigned col = is_pm ? col_major : col_minor;
        int alpha = is_pm ? 115 : 68;
        int prev_sx = 0, prev_sy = 0, has_prev = 0;

        for (int lat = -85; lat <= 85; lat += 5) {
            int ox, oy, oz, vx, vy, vz, sx, sy;
            geo_to_vec(lat * DEG_SCALE, lon16, &ox, &oy, &oz);
            planet_to_view(cam, ox, oy, oz, &vx, &vy, &vz);
            if (vz > HORIZ_VZ + 24 && project_view(vx, vy, vz, &sx, &sy)) {
                if (has_prev) vp_line_a(prev_sx, prev_sy, sx, sy, col, alpha);
                prev_sx = sx; prev_sy = sy; has_prev = 1;
            } else {
                has_prev = 0;
            }
        }
    }
}

/* ---- 3D Projected Landmark Markers on Globe Surface ---- */

static void draw_landmarks_on_globe(AppState *st, const Mat3 *cam) {
    const WorldDef *w = &WORLDS[st->world];
    for (int i = 0; i < NUM_LM; ++i) {
        const Landmark *lm = &w->lm[i];
        int ox, oy, oz, vx, vy, vz, sx, sy;
        geo_to_vec(d10_to_deg16(lm->lat_d10), d10_to_deg16(lm->lon_d10), &ox, &oy, &oz);
        planet_to_view(cam, ox, oy, oz, &vx, &vy, &vz);

        if (vz > HORIZ_VZ + 60 && project_view(vx, vy, vz, &sx, &sy)) {
            st->lm_sx[i] = sx;
            st->lm_sy[i] = sy;
            st->lm_vis[i] = 1;

            int sel = (i == st->selected_lm);
            unsigned pin_col = sel ? 0xfef08au : w->accent;
            if (sel) {
                int pulse = 5 + ((st->tick >> 3) & 1);
                ag_circle(sx, sy, pulse, 0xfef08au);
                vp_line_a(sx - 8, sy, sx - 4, sy, 0xfef08au, 210);
                vp_line_a(sx + 4, sy, sx + 8, sy, 0xfef08au, 210);
                vp_line_a(sx, sy - 8, sx, sy - 4, 0xfef08au, 210);
                vp_line_a(sx, sy + 4, sx, sy + 8, 0xfef08au, 210);
                ag_fill_circle(sx, sy, 2, 0xffffffu);
            } else {
                ag_fill_circle(sx, sy, 2, 0x090d16u);
                ag_circle(sx, sy, 3, pin_col);
                vp_px(sx, sy, 0xffffffu);
            }

            /* Crisp dark-backed callout label for selected (or non-crowded visible) pins */
            int lw = ag_slen(lm->chip) * 6;
            int lx = sx + 7;
            if (lx + lw > VP_X + VP_W - 4) lx = sx - lw - 7;
            int ly = ag_clamp(sy - 4, VP_Y + 26, VP_Y + VP_H - 22);
            if (sel) {
                ag_rect_a(lx - 2, ly - 2, lw + 4, 11, 0x090e18u, 200);
                ag_frame(lx - 2, ly - 2, lw + 4, 11, 0xfef08au);
                ag_text(lx, ly, lm->chip, 0xffffffu);
            } else {
                ag_text(lx + 1, ly + 1, lm->chip, 0x060910u);
                ag_text(lx, ly, lm->chip, 0xd4e2f8u);
            }
        } else {
            st->lm_vis[i] = 0;
        }
    }
}

/* ---- Viewport Corner Telemetry HUD ---- */

static void draw_viewport_hud(const AppState *st) {
    const WorldDef *w = &WORLDS[st->world];

    /* Top-left: World Name & Live Camera Sub-Observer Coordinate */
    ag_rect_a(VP_X + 4, VP_Y + 4, 146, 22, 0x080c14u, 175);
    ag_rect(VP_X + 4, VP_Y + 4, 3, 22, w->accent);
    ag_text(VP_X + 10, VP_Y + 6, w->name, 0xffffffu);
    char cam_s[32];
    sb_clear(cam_s);
    sb_cat(cam_s, (int)sizeof(cam_s), "CAM ");
    sb_cat_coord(cam_s, (int)sizeof(cam_s),
                 deg16_to_d10(st->cam_lat16), deg16_to_d10(st->cam_lon16));
    ag_text(VP_X + 10, VP_Y + 16, cam_s, AG_MUTED);

    /* Top-right: Mode Badge & Orbital Satellite Status */
    ag_rect_a(VP_X + VP_W - 104, VP_Y + 4, 100, 22, 0x080c14u, 175);
    const char *mode_tag = st->show_heat ? "HEATMAP" : (st->auto_rot ? "AUTO-ROT" : "MANUAL");
    unsigned mode_col = st->show_heat ? AG_WARN : (st->auto_rot ? AG_OK : AG_ACCENT);
    ag_text(VP_X + VP_W - 100, VP_Y + 6, mode_tag, mode_col);
    ag_text(VP_X + VP_W - 100, VP_Y + 16, st->show_sat ? w->sat_name : "SAT OFF", 0x7dd3fcu);

    /* Bottom-left: Heatmap Hypsometric Scale Legend OR Sun/Atmo HUD */
    if (st->show_heat) {
        int lx = VP_X + 6, ly = VP_Y + VP_H - 22;
        ag_rect_a(lx - 2, ly - 2, 168, 20, 0x080c14u, 195);
        ag_text(lx, ly, w->elev_min_s, 0x60a5fau);
        for (int i = 0; i < 96; ++i) {
            ag_rect(lx + 32 + i, ly, 1, 7, g_heat_lut[(i * 255) / 95]);
        }
        ag_frame(lx + 31, ly - 1, 98, 9, AG_BORDER);
        ag_text(lx + 132, ly, w->elev_max_s, 0xfcf2ffu);
        ag_text(lx, ly + 9, "HYPSOMETRIC RELIEF (MOLA)", AG_MUTED);
    } else {
        char sun_s[36];
        sb_clear(sun_s);
        sb_cat(sun_s, (int)sizeof(sun_s), "SUN ");
        if (st->sun_lon_deg >= 0) {
            sb_cat_int(sun_s, (int)sizeof(sun_s), st->sun_lon_deg);
            sb_cat(sun_s, (int)sizeof(sun_s), "E");
        } else {
            sb_cat_int(sun_s, (int)sizeof(sun_s), -st->sun_lon_deg);
            sb_cat(sun_s, (int)sizeof(sun_s), "W");
        }
        sb_cat(sun_s, (int)sizeof(sun_s), st->show_atmo ? " | ATMO ON" : " | ATMO OFF");
        ag_rect_a(VP_X + 4, VP_Y + VP_H - 15, 140, 12, 0x080c14u, 165);
        ag_text(VP_X + 8, VP_Y + VP_H - 12, sun_s, AG_MUTED);
    }

    /* Bottom-right: Last Clicked Surface Probe OR Interactive Hint */
    char probe_s[36];
    sb_clear(probe_s);
    if (st->probed_valid) {
        sb_cat(probe_s, (int)sizeof(probe_s), "EL ");
        sb_cat_elev_km(probe_s, (int)sizeof(probe_s), st->probed_elev_m);
    } else {
        sb_cat(probe_s, (int)sizeof(probe_s), "CLICK GLOBE");
    }
    int pw = ag_slen(probe_s) * 6 + 8;
    ag_rect_a(VP_X + VP_W - pw - 4, VP_Y + VP_H - 15, pw, 12, 0x080c14u, 165);
    ag_text(VP_X + VP_W - pw, VP_Y + VP_H - 12, probe_s, st->probed_valid ? AG_ACCENT : AG_MUTED);
}

/* ---- Smooth Focus & World Switch Actions ---- */

static void focus_landmark(AppState *st, int idx) {
    if (idx < 0 || idx >= NUM_LM) return;
    const Landmark *lm = &WORLDS[st->world].lm[idx];
    st->selected_lm = idx;
    st->tgt_lon16 = wrap_lon16(d10_to_deg16(lm->lon_d10));
    st->tgt_lat16 = ag_clamp(d10_to_deg16(lm->lat_d10), -89 * DEG_SCALE, 89 * DEG_SCALE);
    st->focusing = 1;
    st->auto_rot = 0;

    char msg[64];
    sb_clear(msg);
    sb_cat(msg, (int)sizeof(msg), "Focusing ");
    sb_cat(msg, (int)sizeof(msg), lm->full_name);
    set_toast(st, msg, WORLDS[st->world].accent, 75);
}

static void reset_world_view(AppState *st, int world, int keep_modes) {
    st->world = ag_clamp(world, 0, NUM_WORLDS - 1);
    const WorldDef *w = &WORLDS[st->world];
    ensure_world_baked(st->world);
    st->cam_lon16 = wrap_lon16(d10_to_deg16(w->def_lon_d10));
    st->cam_lat16 = d10_to_deg16(w->def_lat_d10);
    st->tgt_lon16 = st->cam_lon16;
    st->tgt_lat16 = st->cam_lat16;
    st->focusing = 0;
    st->sun_lon_deg = w->def_sun_lon;
    st->selected_lm = 0;
    st->probed_valid = 0;
    if (!keep_modes) {
        st->auto_rot = 1;
        st->show_grid = 1;
        st->show_atmo = 1;
        st->show_heat = 0;
        st->show_sat = 1;
        st->toast[0] = 0;
        st->toast_ticks = 0;
    }
}

/* ---- Interactive BMP Export (/home/user/vibemap.bmp with auto-increment fallback) ---- */

static long export_globe_bmp(const char *fixed_path, char *out_path, int out_cap) {
    if (fixed_path) {
        long rc = ag_save_bmp_region(fixed_path, 0, 0, AG_W, AG_H);
        if (out_path) ag_scpy(out_path, fixed_path, out_cap);
        return rc;
    }
    const char *base = "/home/user/vibemap.bmp";
    long rc = ag_save_bmp_region(base, 0, 0, AG_W, AG_H);
    if (rc != -VIBE_EEXIST) {
        if (out_path) ag_scpy(out_path, base, out_cap);
        return rc;
    }
    for (int n = 2; n <= 99; ++n) {
        char cand[48];
        sb_clear(cand);
        sb_cat(cand, (int)sizeof(cand), "/home/user/vibemap-");
        sb_cat_int(cand, (int)sizeof(cand), n);
        sb_cat(cand, (int)sizeof(cand), ".bmp");
        rc = ag_save_bmp_region(cand, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) {
            if (out_path) ag_scpy(out_path, cand, out_cap);
            return rc;
        }
    }
    return -VIBE_EEXIST;
}

static void trigger_bmp_export(AppState *st) {
    char saved[48];
    saved[0] = 0;
    long rc = export_globe_bmp((const char *)0, saved, (int)sizeof(saved));
    if (rc >= 54) {
        char msg[72];
        sb_clear(msg);
        sb_cat(msg, (int)sizeof(msg), "Saved ");
        sb_cat(msg, (int)sizeof(msg), saved);
        set_toast(st, msg, AG_OK, 110);
    } else {
        set_toast(st, "BMP export failed (check /home/user)", AG_DANGER, 110);
    }
}

/* ---- Right Telemetry Inspector Panel & Click Handling ---- */

static void draw_fact_line(int y, const char *key, const char *val, unsigned val_col) {
    ag_text(RP_IX + 6, y, key, AG_MUTED);
    ag_text_clip(RP_IX + 44, y, RP_IW - 49, val, val_col);
}

static int draw_ui_and_handle_clicks(AppState *st, const Mat3 *cam,
                                     int lx, int ly, int lz,
                                     int clicked, int mx, int my) {
    const WorldDef *w = &WORLDS[st->world];
    int want_export = 0;

    /* 1. Top Studio Header Bar */
    char badge[32];
    sb_clear(badge);
    sb_cat(badge, (int)sizeof(badge), w->name);
    sb_cat(badge, (int)sizeof(badge), st->show_heat ? " | HEAT" : " | 3D");
    ag_topbar("VibeMap", "3D Planetary Globe Explorer", badge);

    /* 2. Viewport Click Handling (Landmark Pin Pick OR Click Globe to Spin & Probe) */
    if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        int picked_lm = -1;
        int best_d2 = 100; /* 10px pick radius */
        for (int i = 0; i < NUM_LM; ++i) {
            if (!st->lm_vis[i]) continue;
            int ddx = mx - st->lm_sx[i];
            int ddy = my - st->lm_sy[i];
            int d2 = ddx * ddx + ddy * ddy;
            if (d2 < best_d2) { best_d2 = d2; picked_lm = i; }
        }
        if (picked_lm >= 0) {
            focus_landmark(st, picked_lm);
        } else {
            int gx = mx - GLOBE_CX;
            int gy = my - GLOBE_CY;
            if (gx >= -GLOBE_R && gx <= GLOBE_R && gy >= -GLOBE_R && gy <= GLOBE_R) {
                const GlobeRay *gr = &g_rays[(gy + GLOBE_R) * GLOBE_BOX + (gx + GLOBE_R)];
                if (gr->edge_a > 0) {
                    /* Compute exact planet coordinate & surface elevation at clicked pixel */
                    int px = (cam->m[0][0] * gr->vx + cam->m[0][1] * gr->vy + cam->m[0][2] * gr->vz) >> 12;
                    int py = (cam->m[1][0] * gr->vx + cam->m[1][1] * gr->vy + cam->m[1][2] * gr->vz) >> 12;
                    int pz = (cam->m[2][0] * gr->vx + cam->m[2][1] * gr->vy + cam->m[2][2] * gr->vz) >> 12;

                    int u_q4 = atan2_u_q4(px, pz);
                    int v_q4 = asin_v_q4(py);
                    int lon16 = wrap_lon16(((u_q4 * DEG_FULL) / (TEX_W * 16)) - 180 * DEG_SCALE);
                    int lat16 = ag_clamp(90 * DEG_SCALE - ((v_q4 * 180 * DEG_SCALE) / ((TEX_H - 1) * 16)),
                                         -88 * DEG_SCALE, 88 * DEG_SCALE);

                    int tu = (u_q4 >> 4) & (TEX_W - 1);
                    int tv = ag_clamp(v_q4 >> 4, 0, TEX_H - 1);
                    int ev = (int)g_tex->elev[tv * TEX_W + tu];
                    int elev_m = w->elev_min_m + ((ev * (w->elev_max_m - w->elev_min_m)) / 255);

                    st->tgt_lon16 = lon16;
                    st->tgt_lat16 = lat16;
                    st->focusing = 1;
                    st->auto_rot = 0;
                    st->probed_valid = 1;
                    st->probed_lat_d10 = deg16_to_d10(lat16);
                    st->probed_lon_d10 = deg16_to_d10(lon16);
                    st->probed_elev_m = elev_m;

                    char msg[72];
                    sb_clear(msg);
                    sb_cat(msg, (int)sizeof(msg), "Spin ");
                    sb_cat_coord(msg, (int)sizeof(msg), st->probed_lat_d10, st->probed_lon_d10);
                    sb_cat(msg, (int)sizeof(msg), " | Elev ");
                    sb_cat_elev_km(msg, (int)sizeof(msg), elev_m);
                    set_toast(st, msg, AG_ACCENT, 95);
                }
            }
        }
    }

    /* 3. Right Control & Telemetry Inspector Panel */
    ag_panel(RP_X, RP_Y, RP_W, RP_H, AG_PANEL, AG_BORDER);

    /* World Selector Row (3 Worlds: Mars, Moon, Kepler-Vibe) */
    for (int i = 0; i < NUM_WORLDS; ++i) {
        int bx = RP_IX + i * 82;
        if (ag_button(bx, RP_Y + 5, 78, 21, WORLDS[i].short_btn,
                      st->world == i, WORLDS[i].accent, clicked, mx, my)) {
            if (st->world != i) {
                reset_world_view(st, i, 1);
                char msg[48];
                sb_clear(msg);
                sb_cat(msg, (int)sizeof(msg), "Switched to ");
                sb_cat(msg, (int)sizeof(msg), WORLDS[i].name);
                set_toast(st, msg, WORLDS[i].accent, 75);
                w = &WORLDS[st->world];
            }
        }
    }

    /* Sun Angle Slider (-180..+180 deg) */
    if (ag_slider(RP_IX, RP_Y + 30, RP_IW, 16, "Sun Lon",
                  &st->sun_lon_deg, -180, 180, clicked, mx, my)) {
        set_toast(st, "Updated solar terminator angle", AG_WARN, 45);
    }

    /* Feature Toggle Buttons (2 rows x 3 cols) */
    if (ag_button(RP_IX, RP_Y + 50, 78, 17, "Rot [Spc]", st->auto_rot,
                  AG_OK, clicked, mx, my)) {
        st->auto_rot = !st->auto_rot;
        if (st->auto_rot) st->focusing = 0;
    }
    if (ag_button(RP_IX + 82, RP_Y + 50, 78, 17, "Grid [G]", st->show_grid,
                  AG_ACCENT, clicked, mx, my)) {
        st->show_grid = !st->show_grid;
    }
    if (ag_button(RP_IX + 164, RP_Y + 50, 78, 17, "Atmo [F]", st->show_atmo,
                  w->atmo_day, clicked, mx, my)) {
        st->show_atmo = !st->show_atmo;
    }

    if (ag_button(RP_IX, RP_Y + 70, 78, 17, "Heat [H]", st->show_heat,
                  AG_WARN, clicked, mx, my)) {
        st->show_heat = !st->show_heat;
    }
    if (ag_button(RP_IX + 82, RP_Y + 70, 78, 17, "Sat  [O]", st->show_sat,
                  AG_ACCENT2, clicked, mx, my)) {
        st->show_sat = !st->show_sat;
    }
    if (ag_button(RP_IX + 164, RP_Y + 70, 78, 17, "BMP  [S]", 0,
                  AG_OK, clicked, mx, my)) {
        want_export = 1;
    }

    /* Landmarks Section Header + Reset Button */
    ag_rect(RP_IX, RP_Y + 91, RP_IW, 1, AG_BORDER);
    ag_text(RP_IX, RP_Y + 96, "LANDMARKS (CLICK TO FOCUS)", AG_MUTED);
    if (ag_button(RP_IX + RP_IW - 44, RP_Y + 93, 44, 13, "Reset", 0,
                  AG_ACCENT, clicked, mx, my)) {
        reset_world_view(st, st->world, 1);
        st->auto_rot = 1;
        set_toast(st, "Reset globe view & sun angle", AG_ACCENT, 65);
    }

    /* Clickable Landmark Chips (3 rows x 2 cols) */
    for (int i = 0; i < NUM_LM; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int cx = RP_IX + col * 123;
        int cy = RP_Y + 109 + row * 19;
        int active = (st->selected_lm == i);
        if (ag_button(cx, cy, 119, 17, w->lm[i].chip, active,
                      w->accent, clicked, mx, my)) {
            focus_landmark(st, i);
        }
        /* Tiny visibility indicator dot on chip */
        ag_rect(cx + 4, cy + 7, 3, 3,
                active ? 0xfef08au : (st->lm_vis[i] ? AG_OK : AG_BORDER2));
    }

    /* Scientific Telemetry & Landmark Fact Card */
    ag_rect(RP_IX, RP_Y + 168, RP_IW, 1, AG_BORDER);
    int card_y = RP_Y + 172;
    int card_h = 133;
    ag_panel(RP_IX, card_y, RP_IW, card_h, AG_WELL, AG_BORDER);
    ag_rect(RP_IX + 1, card_y + 1, RP_IW - 2, 23, AG_PANEL2);
    ag_rect(RP_IX + 1, card_y + 1, RP_IW - 2, 2, w->accent);

    const Landmark *lm = &w->lm[st->selected_lm];
    ag_text_clip(RP_IX + 6, card_y + 5, RP_IW - 54, lm->full_name, 0xffffffu);

    /* Compute real-time daylight/nightside illumination at selected landmark */
    int lox, loy, loz;
    geo_to_vec(d10_to_deg16(lm->lat_d10), d10_to_deg16(lm->lon_d10), &lox, &loy, &loz);
    int lm_ndl = (lox * lx + loy * ly + loz * lz) >> 12;
    const char *lit_tag = (lm_ndl > 200) ? "DAY" : ((lm_ndl > -200) ? "DUSK" : "NIGHT");
    unsigned lit_col = (lm_ndl > 200) ? AG_WARN : ((lm_ndl > -200) ? w->accent : AG_MUTED);
    ag_panel(RP_IX + RP_IW - 42, card_y + 5, 37, 13, AG_WELL, lit_col);
    int lit_tw = ag_slen(lit_tag) * 6;
    ag_text(RP_IX + RP_IW - 42 + (37 - lit_tw) / 2, card_y + 8, lit_tag, lit_col);

    char lcoord[32];
    sb_clear(lcoord);
    sb_cat_coord(lcoord, (int)sizeof(lcoord), lm->lat_d10, lm->lon_d10);
    ag_text(RP_IX + 6, card_y + 15, lcoord, w->accent);

    /* Real Scientific Telemetry Rows */
    char elev_line[40];
    sb_clear(elev_line);
    sb_cat(elev_line, (int)sizeof(elev_line), lm->elev_str);
    sb_cat(elev_line, (int)sizeof(elev_line), "  R=");
    sb_cat(elev_line, (int)sizeof(elev_line), w->radius_str);
    draw_fact_line(card_y + 29, "Elev:", elev_line, AG_TEXT);
    draw_fact_line(card_y + 40, "Grav:", w->gravity_str, AG_TEXT);
    draw_fact_line(card_y + 51, "Temp:", lm->temp_str, AG_TEXT);
    draw_fact_line(card_y + 62, "Atmo:", w->atmo_str, AG_TEXT);
    draw_fact_line(card_y + 73, "Sat :", w->sat_spec, 0x7dd3fcu);

    ag_rect(RP_IX + 5, card_y + 84, RP_IW - 10, 1, AG_BORDER);
    ag_text_clip(RP_IX + 6, card_y + 88, RP_IW - 12, lm->desc1, 0xb8cde8u);
    ag_text_clip(RP_IX + 6, card_y + 98, RP_IW - 12, lm->desc2, 0xb8cde8u);

    /* Mini Hypsometric Elevation Gauge Bar */
    int gy = card_y + 114;
    ag_text(RP_IX + 6, gy + 1, w->elev_min_s, AG_MUTED);
    int bar_x = RP_IX + 40, bar_w = 158;
    for (int i = 0; i < bar_w; ++i) {
        ag_rect(bar_x + i, gy, 1, 9, g_heat_lut[(i * 255) / (bar_w - 1)]);
    }
    ag_frame(bar_x - 1, gy - 1, bar_w + 2, 11, AG_BORDER);
    int span = ag_max(w->elev_max_m - w->elev_min_m, 1);
    int pos = ((lm->elev_m - w->elev_min_m) * (bar_w - 1)) / span;
    pos = ag_clamp(pos, 0, bar_w - 1);
    ag_rect(bar_x + pos - 1, gy - 2, 3, 13, 0xffffffu);
    ag_text(bar_x + bar_w + 4, gy + 1, w->elev_max_s, AG_TEXT);

    /* 4. Bottom Status Bar */
    const char *left = (st->toast_ticks > 0 && st->toast[0])
        ? st->toast
        : "1-3 World | W/X/A/D Spin | Spc Auto | G Grid | F Atmo | H Heat | S BMP | Q Quit";
    char right[28];
    sb_clear(right);
    sb_cat_coord(right, (int)sizeof(right),
                 deg16_to_d10(st->cam_lat16), deg16_to_d10(st->cam_lon16));
    ag_statusbar(left, right);
    if (st->toast_ticks > 0 && st->toast[0]) {
        /* Tint active toast subtly for clarity */
        ag_rect(0, AG_H - 17, 3, 17, st->toast_col);
    }

    return want_export;
}

/* ---- Full Frame Render Pipeline ---- */

static int render_frame(AppState *st, int clicked, int mx, int my) {
    ensure_world_baked(st->world);
    const WorldDef *w = &WORLDS[st->world];

    /* 1. Studio background & viewport deep-space starfield blit */
    ag_clear(AG_BG);
    ag_frame(VP_BOX_X, VP_BOX_Y, VP_BOX_W, VP_BOX_H, AG_BORDER);
    for (int j = 0; j < VP_H; ++j) {
        unsigned *dst = ag_fb + (VP_Y + j) * AG_W + VP_X;
        const unsigned *src = g_space_bg + j * VP_W;
        for (int i = 0; i < VP_W; ++i) dst[i] = src[i];
    }

    /* 2. Build 3D camera rotation & sun vectors */
    Mat3 cam;
    build_cam_mat(&cam, st->cam_lon16, st->cam_lat16);

    int lx, ly, lz;
    geo_to_vec(w->sun_lat_deg * DEG_SCALE, st->sun_lon_deg * DEG_SCALE, &lx, &ly, &lz);
    int lvx, lvy, lvz;
    planet_to_view(&cam, lx, ly, lz, &lvx, &lvy, &lvz);

    /* 3. Back-space elements: Kepler Twin Moons, Back Satellite Arc, Outer Atmosphere Halo */
    if (w->has_twin_moons) {
        draw_twin_moons(st, lvx, lvy, lvz);
    }
    draw_satellite_layer(st, &cam, 0);
    draw_atmosphere_halo(st, lvx, lvy, lvz);

    /* 4. Per-pixel perspective ray-sphere shaded 240px planetary globe */
    draw_globe_3d(st, &cam, lx, ly, lz);

    /* 5. Front overlays: 3D Lat/Lon Grid, 3D Landmark Pins, Front Satellite Trajectory, HUD */
    draw_latlon_grid(st, &cam);
    draw_landmarks_on_globe(st, &cam);
    draw_satellite_layer(st, &cam, 1);
    draw_viewport_hud(st);

    /* 6. Studio UI Chrome, Inspector Telemetry & Click Handling */
    return draw_ui_and_handle_clicks(st, &cam, lx, ly, lz, clicked, mx, my);
}

/* ---- Animation & Smooth Landmark Slew Step ---- */

static void step_simulation(AppState *st) {
    const WorldDef *w = &WORLDS[st->world];
    st->tick++;

    /* Advance satellite along its 3D inclined orbit */
    st->sat_phase16 = (st->sat_phase16 + w->sat_speed) % DEG_FULL;

    /* Gently drift Kepler-Vibe swirling cloud deck */
    if (w->has_clouds) {
        st->cloud_drift_q4 = (st->cloud_drift_q4 + 5) & 8191;
    }

    /* Smooth spherical ease-out slew toward focused landmark / clicked point */
    if (st->focusing) {
        int dlon = wrap_lon16(st->tgt_lon16 - st->cam_lon16);
        int dlat = st->tgt_lat16 - st->cam_lat16;
        if (ag_abs(dlon) <= 8 && ag_abs(dlat) <= 8) {
            st->cam_lon16 = st->tgt_lon16;
            st->cam_lat16 = st->tgt_lat16;
            st->focusing = 0;
        } else {
            int step_lon = dlon / 5;
            int step_lat = dlat / 5;
            if (step_lon == 0 && dlon != 0) step_lon = dlon > 0 ? 1 : -1;
            if (step_lat == 0 && dlat != 0) step_lat = dlat > 0 ? 1 : -1;
            st->cam_lon16 = wrap_lon16(st->cam_lon16 + step_lon);
            st->cam_lat16 = ag_clamp(st->cam_lat16 + step_lat,
                                     -89 * DEG_SCALE, 89 * DEG_SCALE);
        }
    } else if (st->auto_rot) {
        st->cam_lon16 = wrap_lon16(st->cam_lon16 + 10); /* ~0.625 deg/frame */
    }

    if (st->toast_ticks > 0) st->toast_ticks--;
}

/* ---- Buffer Allocation (Interactive & Headless Offscreen) ---- */

static int alloc_app_buffers(int open_canvas) {
    if (open_canvas) {
        if (ag_init() < 0) return -1;
    } else {
        if (!ag_fb) ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_io_scratch) ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_fb || !ag_io_scratch) return -1;
    }
    if (!g_rays) g_rays = (GlobeRay *)vibe_alloc((unsigned)(GLOBE_BOX * GLOBE_BOX * (int)sizeof(GlobeRay)));
    if (!g_tex) g_tex = (PlanetTex *)vibe_alloc((unsigned)sizeof(PlanetTex));
    if (!g_space_bg) g_space_bg = (unsigned *)vibe_alloc((unsigned)(VP_W * VP_H * 4));
    if (!g_rays || !g_tex || !g_space_bg) return -1;

    init_tables();
    init_globe_rays();
    init_space_bg();
    return 0;
}

/* ---- CLI Help & Offscreen Verification Self-Test ---- */

static void print_usage(void) {
    vibe_print("VibeMap - 3D Planetary Globe Explorer (Mars, Moon & Kepler-Vibe)\n");
    vibe_print("Usage: vibemap [--help | --self-test]\n");
    vibe_print("  --help       Show this usage guide\n");
    vibe_print("  --self-test  Render Mars & Moon globes offscreen, verify day/night\n");
    vibe_print("               terminator contrast, save /home/user/vibemap-test.bmp\n");
    vibe_print("Controls:\n");
    vibe_print("  1..3         Switch World: 1=Mars, 2=The Moon, 3=Exoplanet Kepler-Vibe\n");
    vibe_print("  W/X/A/D      Rotate Lat/Lon (also I/J/K/L or click globe to spin)\n");
    vibe_print("  Space        Toggle Auto-Rotate\n");
    vibe_print("  [ / ]        Rotate Sun Angle (or drag Sun Lon slider)\n");
    vibe_print("  G / F / H    Toggle Lat/Lon Grid / Atmosphere Fresnel / Elevation Heatmap\n");
    vibe_print("  O / N / R    Toggle Satellite Orbit / Next Landmark Focus / Reset View\n");
    vibe_print("  S            Export globe BMP to /home/user/vibemap.bmp\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

/* Measure quantitative sunlit day vs shadowed night contrast across rendered 240px globe */
static int verify_terminator_contrast(const AppState *st, int *day_lum_out,
                                      int *night_lum_out, int *day_rb_out) {
    const WorldDef *w = &WORLDS[st->world];
    Mat3 cam;
    build_cam_mat(&cam, st->cam_lon16, st->cam_lat16);

    int lx, ly, lz;
    geo_to_vec(w->sun_lat_deg * DEG_SCALE, st->sun_lon_deg * DEG_SCALE, &lx, &ly, &lz);

    long long day_sum = 0, night_sum = 0, day_rb_sum = 0;
    int day_cnt = 0, night_cnt = 0;

    for (int dy = -GLOBE_R + 8; dy <= GLOBE_R - 8; dy += 3) {
        for (int dx = -GLOBE_R + 8; dx <= GLOBE_R - 8; dx += 3) {
            const GlobeRay *gr = &g_rays[(dy + GLOBE_R) * GLOBE_BOX + (dx + GLOBE_R)];
            if (gr->edge_a < 255) continue;
            int px = (cam.m[0][0] * gr->vx + cam.m[0][1] * gr->vy + cam.m[0][2] * gr->vz) >> 12;
            int py = (cam.m[1][0] * gr->vx + cam.m[1][1] * gr->vy + cam.m[1][2] * gr->vz) >> 12;
            int pz = (cam.m[2][0] * gr->vx + cam.m[2][1] * gr->vy + cam.m[2][2] * gr->vz) >> 12;
            int ndl = (px * lx + py * ly + pz * lz) >> 12;

            unsigned c = ag_getpx(GLOBE_CX + dx, GLOBE_CY + dy);
            int r = (int)((c >> 16) & 255u);
            int g = (int)((c >> 8) & 255u);
            int b = (int)(c & 255u);
            int lum = (r * 77 + g * 150 + b * 29) >> 8;

            if (ndl > 1600) {
                day_sum += lum;
                day_rb_sum += (r - b);
                day_cnt++;
            } else if (ndl < -1200) {
                night_sum += lum;
                night_cnt++;
            }
        }
    }

    if (day_cnt < 120 || night_cnt < 80) return 0;
    int day_lum = (int)(day_sum / day_cnt);
    int night_lum = (int)(night_sum / night_cnt);
    if (day_lum_out) *day_lum_out = day_lum;
    if (night_lum_out) *night_lum_out = night_lum;
    if (day_rb_out) *day_rb_out = (int)(day_rb_sum / day_cnt);
    return (day_lum > night_lum + 45) ? 1 : 0;
}

static int run_self_test(void) {
    if (alloc_app_buffers(0) < 0) {
        vibe_print("vibemap: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify perspective ray-sphere geometry (240px diameter: R=120) */
    const GlobeRay *center_ray = &g_rays[GLOBE_R * GLOBE_BOX + GLOBE_R];
    const GlobeRay *corner_ray = &g_rays[0];
    if (center_ray->edge_a != 255 || center_ray->vz < 4080 || corner_ray->edge_a != 0) {
        vibe_print("vibemap: FAIL ray geometry\n");
        return 1;
    }

    /* 2. Render The Moon offscreen and check day/night terminator contrast */
    reset_world_view(&g_st, WORLD_MOON, 0);
    g_st.show_grid = 0; /* Keep grid off during pure photometric check */
    g_st.sun_lon_deg = 70; /* Crisp ~50/50 day-night terminator across visible face */
    render_frame(&g_st, 0, -1, -1);

    int moon_day = 0, moon_night = 0, moon_rb = 0;
    if (!verify_terminator_contrast(&g_st, &moon_day, &moon_night, &moon_rb)) {
        vibe_print("vibemap: FAIL moon terminator contrast\n");
        return 1;
    }

    /* 3. Verify Kepler-Vibe world bake, swirling clouds & smooth landmark slew */
    reset_world_view(&g_st, WORLD_KEPLER, 0);
    focus_landmark(&g_st, 1); /* Focus Vibe Caldera */
    for (int t = 0; t < 24; ++t) step_simulation(&g_st);
    render_frame(&g_st, 0, -1, -1);
    int kep_day = 0, kep_night = 0, kep_rb = 0;
    g_st.sun_lon_deg = wrap_lon16(g_st.cam_lon16 + 75 * DEG_SCALE) / DEG_SCALE;
    render_frame(&g_st, 0, -1, -1);
    if (!verify_terminator_contrast(&g_st, &kep_day, &kep_night, &kep_rb)) {
        vibe_print("vibemap: FAIL kepler terminator contrast\n");
        return 1;
    }

    /* 4. Render Mars offscreen, check day/night terminator contrast & red albedo vs Moon */
    reset_world_view(&g_st, WORLD_MARS, 0);
    g_st.show_grid = 0;
    g_st.sun_lon_deg = -25; /* Dramatic terminator across Tharsis / Valles Marineris */
    render_frame(&g_st, 0, -1, -1);

    int mars_day = 0, mars_night = 0, mars_rb = 0;
    if (!verify_terminator_contrast(&g_st, &mars_day, &mars_night, &mars_rb)) {
        vibe_print("vibemap: FAIL mars terminator contrast\n");
        return 1;
    }
    /* Mars sunlit crust must be noticeably warmer/redder than grey Lunar regolith */
    if (mars_rb <= moon_rb + 25) {
        vibe_print("vibemap: FAIL mars/moon spectral distinction\n");
        return 1;
    }

    /* 5. Verify Elevation Heatmap mode produces distinct topography rendering */
    unsigned surf_px = ag_getpx(GLOBE_CX + 30, GLOBE_CY);
    g_st.show_heat = 1;
    render_frame(&g_st, 0, -1, -1);
    unsigned heat_px = ag_getpx(GLOBE_CX + 30, GLOBE_CY);
    if (surf_px == heat_px) {
        vibe_print("vibemap: FAIL heatmap toggle\n");
        return 1;
    }

    /* 6. Render showcase Mars hero frame (Surface + Grid + Atmo + Satellite) & export BMP */
    reset_world_view(&g_st, WORLD_MARS, 0);
    g_st.sat_phase16 = 148 * DEG_SCALE;
    render_frame(&g_st, 0, -1, -1);

    const char *out_path = "/home/user/vibemap-test.bmp";
    long rc = export_globe_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibemap: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibemap: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibemap: OK\n");
    return 0;
}

/* ---- Interactive Main Entry ---- */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibemap: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (alloc_app_buffers(1) < 0) {
        vibe_print("vibemap: failed to initialize 640x360 canvas\n");
        return 1;
    }

    reset_world_view(&g_st, WORLD_MARS, 0);
    g_st.sat_phase16 = 148 * DEG_SCALE;

    for (;;) {
        int quit = 0;
        int want_export = 0;

        /* Drain queued keyboard input */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                quit = 1;
                break;
            } else if (k >= '1' && k <= '3') {
                int nw = (int)(k - '1');
                reset_world_view(&g_st, nw, 1);
                char msg[48];
                sb_clear(msg);
                sb_cat(msg, (int)sizeof(msg), "World: ");
                sb_cat(msg, (int)sizeof(msg), WORLDS[nw].name);
                set_toast(&g_st, msg, WORLDS[nw].accent, 75);
            } else if (k == ' ') {
                g_st.auto_rot = !g_st.auto_rot;
                if (g_st.auto_rot) g_st.focusing = 0;
                set_toast(&g_st, g_st.auto_rot ? "Auto-Rotate ON" : "Auto-Rotate PAUSED",
                          AG_ACCENT, 55);
            } else if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                g_st.auto_rot = 0;
                g_st.focusing = 0;
                g_st.cam_lat16 = ag_clamp(g_st.cam_lat16 + 10 * DEG_SCALE,
                                          -88 * DEG_SCALE, 88 * DEG_SCALE);
            } else if (k == 'x' || k == 'X' || k == 'k' || k == 'K') {
                g_st.auto_rot = 0;
                g_st.focusing = 0;
                g_st.cam_lat16 = ag_clamp(g_st.cam_lat16 - 10 * DEG_SCALE,
                                          -88 * DEG_SCALE, 88 * DEG_SCALE);
            } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                g_st.auto_rot = 0;
                g_st.focusing = 0;
                g_st.cam_lon16 = wrap_lon16(g_st.cam_lon16 - 15 * DEG_SCALE);
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                g_st.auto_rot = 0;
                g_st.focusing = 0;
                g_st.cam_lon16 = wrap_lon16(g_st.cam_lon16 + 15 * DEG_SCALE);
            } else if (k == 'g' || k == 'G') {
                g_st.show_grid = !g_st.show_grid;
                set_toast(&g_st, g_st.show_grid ? "Lat/Lon Grid ON" : "Lat/Lon Grid OFF",
                          AG_ACCENT, 55);
            } else if (k == 'f' || k == 'F' || k == 't' || k == 'T') {
                g_st.show_atmo = !g_st.show_atmo;
                set_toast(&g_st, g_st.show_atmo ? "Atmosphere Fresnel ON" : "Atmosphere OFF",
                          AG_ACCENT, 55);
            } else if (k == 'h' || k == 'H') {
                g_st.show_heat = !g_st.show_heat;
                set_toast(&g_st, g_st.show_heat ? "Elevation Heatmap ON" : "Surface Albedo Mode",
                          AG_WARN, 55);
            } else if (k == 'o' || k == 'O') {
                g_st.show_sat = !g_st.show_sat;
                set_toast(&g_st, g_st.show_sat ? "Satellite Orbit ON" : "Satellite Orbit OFF",
                          AG_ACCENT2, 55);
            } else if (k == '[') {
                g_st.sun_lon_deg -= 15;
                if (g_st.sun_lon_deg < -180) g_st.sun_lon_deg += 360;
            } else if (k == ']') {
                g_st.sun_lon_deg += 15;
                if (g_st.sun_lon_deg > 180) g_st.sun_lon_deg -= 360;
            } else if (k == 'n' || k == 'N') {
                focus_landmark(&g_st, (g_st.selected_lm + 1) % NUM_LM);
            } else if (k == 'r' || k == 'R') {
                reset_world_view(&g_st, g_st.world, 1);
                g_st.auto_rot = 1;
                set_toast(&g_st, "Camera & Sun reset", AG_ACCENT, 55);
            } else if (k == 's' || k == 'S') {
                want_export = 1;
            }
        }
        if (quit) break;

        /* Poll mouse click */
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

        step_simulation(&g_st);
        if (render_frame(&g_st, clicked, mx, my)) {
            want_export = 1;
        }
        if (want_export) {
            trigger_bmp_export(&g_st);
            render_frame(&g_st, 0, -1, -1);
        }

        if (ag_present() < 0) break;
        if (vibe_sleep(20u) < 0) break;
    }

    return 0;
}
