/* VibeWorld — Graphical World Map, Live Day/Night Solar Terminator,
 * 12-City World Clock & Timezone Calculator for VibeOS (640x360).
 * Freestanding x86-64 C99/C11, pure integer math, zero host libc.
 * Uses user/art_gfx.h and user/vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Layout Geometry (640 x 360) --- */
#define MAP_X 6
#define MAP_Y 28
#define MAP_W 456
#define MAP_H 220
#define MAP_PIX (MAP_W * MAP_H)

#define STRIP_X 7
#define STRIP_Y 253
#define CARD_W 74
#define CARD_H 40
#define CARD_GX 2
#define CARD_GY 4

#define INSP_X 466
#define INSP_Y 27
#define INSP_W 169
#define INSP_H 311

#define NUM_CITIES 12

/* Continent IDs for biome coloring */
#define CONT_OCEAN 0
#define CONT_NA    1
#define CONT_SA    2
#define CONT_EU    3
#define CONT_AF    4
#define CONT_AS    5
#define CONT_AU    6
#define CONT_GL    7
#define CONT_AN    8

/* --- Data Types --- */

typedef struct {
    short lon; /* degrees -180..180 */
    short lat; /* degrees -90..90 */
} GeoPt;

typedef struct {
    const char *name;
    const char *short_name;
    const char *code;
    const char *tz_str;
    int lat_d10;   /* tenths of degree (-900..+900) */
    int lon_d10;   /* tenths of degree (-1800..+1800) */
    int off_min;   /* UTC offset in minutes */
    int lbl_dx;    /* map label X offset */
    int lbl_dy;    /* map label Y offset */
} City;

typedef struct {
    int hour;
    int min;
    int sec;
    int day_shift; /* -1, 0, +1 */
    int local_doy; /* 1..365 */
} LocalTime;

typedef struct {
    unsigned day_rgb[MAP_PIX];
    unsigned night_rgb[MAP_PIX];
    unsigned char land_mask[MAP_PIX];
    unsigned char city_light[MAP_PIX];
    short sin_lat[MAP_H];
    short cos_lat[MAP_H];
    short lon_d10[MAP_W];
    short cos_dlon[MAP_W];
} WorldMem;

/* --- 12 World Cities (Exact Lat/Lon & UTC Offsets) --- */

static const City g_cities[NUM_CITIES] = {
    { "New York",      "New York",   "NYC", "UTC-5",     407,  -740, -300,   9, -3 },
    { "San Francisco", "San Fran",   "SFO", "UTC-8",     378, -1224, -480, -27, -3 },
    { "London",        "London",     "LON", "UTC+0",     515,    -1,    0, -26, -10 },
    { "Paris",         "Paris",      "PAR", "UTC+1",     489,    24,   60,   8,  3 },
    { "Cairo",         "Cairo",      "CAI", "UTC+2",     300,   312,  120, -26, -3 },
    { "Dubai",         "Dubai",      "DXB", "UTC+4",     252,   553,  240,   8, -4 },
    { "Mumbai",        "Mumbai",     "BOM", "UTC+5:30",  191,   729,  330,   8,  2 },
    { "Singapore",     "Singapore",  "SIN", "UTC+8",      13,  1038,  480,   8, -3 },
    { "Tokyo",         "Tokyo",      "TYO", "UTC+9",     357,  1397,  540,   9, -3 },
    { "Sydney",        "Sydney",     "SYD", "UTC+10",   -339,  1512,  600, -27, -3 },
    { "Sao Paulo",     "Sao Paulo",  "GRU", "UTC-3",    -235,  -466, -180,   9, -3 },
    { "Anchorage",     "Anchorage",  "ANC", "UTC-9",     612, -1499, -540,   9, -3 }
};

/* Additional global metro clusters for realistic nightside city lights (lon, lat, intensity) */
typedef struct {
    short lon;
    short lat;
    unsigned char strength;
} MetroLight;

static const MetroLight g_metros[] = {
    /* North America */
    {  -74,  41, 255 }, {  -71,  42, 220 }, {  -77,  39, 230 }, {  -80,  43, 210 },
    {  -74,  45, 190 }, {  -88,  42, 235 }, {  -83,  42, 200 }, {  -84,  34, 210 },
    {  -80,  26, 225 }, {  -95,  30, 220 }, {  -97,  33, 215 }, {  -90,  30, 175 },
    { -105,  40, 180 }, { -112,  33, 195 }, { -118,  34, 255 }, { -122,  38, 240 },
    { -122,  47, 205 }, { -123,  49, 190 }, {  -99,  19, 245 }, { -103,  21, 185 },
    { -100,  26, 175 }, {  -82,  23, 160 }, { -150,  61, 165 },
    /* South America */
    {  -47, -24, 255 }, {  -43, -23, 240 }, {  -44, -20, 185 }, {  -38, -13, 180 },
    {  -35,  -8, 175 }, {  -58, -35, 240 }, {  -71, -33, 210 }, {  -77, -12, 200 },
    {  -74,   5, 205 }, {  -67,  10, 190 }, {  -51, -30, 175 },
    /* Europe */
    {    0,  52, 255 }, {   -2,  53, 225 }, {   -4,  56, 185 }, {   -6,  53, 175 },
    {    2,  49, 255 }, {    4,  51, 245 }, {    5,  52, 245 }, {    7,  51, 245 },
    {   10,  53, 215 }, {   13,  52, 235 }, {   11,  48, 215 }, {    9,  45, 240 },
    {   12,  42, 225 }, {   14,  41, 210 }, {   -4,  40, 230 }, {    2,  41, 215 },
    {   -9,  39, 195 }, {   16,  48, 210 }, {   19,  47, 200 }, {   21,  52, 215 },
    {   14,  50, 195 }, {   24,  38, 205 }, {   29,  41, 245 }, {   37,  56, 250 },
    {   30,  60, 215 }, {   31,  50, 200 }, {   18,  59, 195 }, {   11,  60, 175 },
    {   12,  56, 195 }, {   25,  60, 175 },
    /* Africa & Middle East */
    {   31,  30, 255 }, {   30,  31, 230 }, {   32,  26, 170 }, {    3,  37, 195 },
    {   -7,  34, 195 }, {   10,  37, 175 }, {   35,  32, 225 }, {   36,  34, 185 },
    {   44,  33, 210 }, {   47,  25, 220 }, {   51,  36, 235 }, {   55,  25, 250 },
    {   51,  25, 215 }, {   39,  21, 195 }, {    3,   6, 215 }, {   28, -26, 225 },
    {   18, -34, 190 }, {   37,  -1, 170 }, {   39,   9, 165 },
    /* Asia */
    {   73,  19, 255 }, {   77,  29, 255 }, {   88,  23, 240 }, {   78,  13, 235 },
    {   80,  13, 225 }, {   78,  17, 225 }, {   73,  23, 215 }, {   74,  31, 225 },
    {   67,  25, 225 }, {   90,  24, 215 }, {  101,  14, 235 }, {  107,  11, 210 },
    {  106,  21, 205 }, {  104,   1, 250 }, {  102,   3, 220 }, {  107,  -6, 235 },
    {  113,  -7, 205 }, {  121,  15, 235 }, {  114,  22, 255 }, {  113,  23, 250 },
    {  121,  31, 255 }, {  120,  30, 235 }, {  119,  32, 235 }, {  116,  40, 255 },
    {  117,  39, 240 }, {  120,  36, 220 }, {  114,  31, 225 }, {  104,  31, 225 },
    {  109,  34, 210 }, {  123,  42, 210 }, {  127,  38, 255 }, {  129,  35, 225 },
    {  121,  25, 240 }, {  140,  36, 255 }, {  136,  35, 250 }, {  137,  35, 235 },
    {  130,  34, 215 }, {  141,  43, 185 }, {   83,  55, 175 }, {   61,  57, 175 },
    /* Australia & Oceania */
    {  151, -34, 250 }, {  145, -38, 235 }, {  153, -27, 220 }, {  139, -35, 195 },
    {  116, -32, 200 }, {  175, -37, 190 }
};

/* --- Hand-Crafted Continent & Island Polygons (Degrees Lon, Lat) --- */

static const GeoPt poly_na[] = {
    {-166, 65}, {-161, 70}, {-150, 70}, {-137, 69}, {-125, 70}, {-110, 68},
    { -95, 69}, { -82, 66}, { -87, 62}, { -94, 59}, { -89, 56}, { -80, 52},
    { -77, 56}, { -78, 62}, { -68, 59}, { -64, 60}, { -56, 52}, { -64, 49},
    { -60, 46}, { -66, 44}, { -70, 42}, { -73, 41}, { -74, 39}, { -76, 35},
    { -81, 31}, { -80, 25}, { -82, 26}, { -83, 29}, { -89, 30}, { -97, 26},
    { -97, 21}, { -93, 18}, { -90, 21}, { -87, 21}, { -88, 16}, { -83, 15},
    { -83, 10}, { -78,  9}, { -80,  8}, { -85, 10}, { -92, 15}, {-100, 17},
    {-105, 20}, {-109, 25}, {-113, 31}, {-110, 23}, {-113, 26}, {-117, 32},
    {-121, 35}, {-123, 38}, {-124, 42}, {-124, 48}, {-130, 54}, {-138, 59},
    {-146, 61}, {-151, 60}, {-162, 55}, {-164, 59}, {-166, 61}, {-162, 64}
};

static const GeoPt poly_baffin[] = {
    {-85, 73}, {-75, 72}, {-62, 66}, {-65, 62}, {-74, 64}, {-78, 66}, {-82, 70}
};
static const GeoPt poly_ellesmere[] = {
    {-95, 78}, {-78, 82}, {-65, 81}, {-76, 76}, {-90, 75}
};
static const GeoPt poly_victoria[] = {
    {-118, 72}, {-106, 73}, {-102, 69}, {-115, 69}
};
static const GeoPt poly_newfoundland[] = {
    {-56, 51}, {-53, 47}, {-59, 47}, {-59, 50}
};
static const GeoPt poly_cuba[] = {
    {-85, 22}, {-80, 23}, {-74, 20}, {-77, 19}, {-83, 21}
};
static const GeoPt poly_hispaniola[] = {
    {-74, 19}, {-68, 18}, {-71, 17}, {-74, 18}
};

static const GeoPt poly_greenland[] = {
    {-44, 60}, {-52, 64}, {-55, 70}, {-68, 76}, {-60, 81}, {-38, 83},
    {-18, 81}, {-20, 74}, {-23, 70}, {-35, 66}, {-41, 62}
};
static const GeoPt poly_iceland[] = {
    {-24, 65}, {-18, 66}, {-14, 65}, {-16, 63}, {-22, 64}
};

static const GeoPt poly_sa[] = {
    {-78,   9}, {-75,  11}, {-70,  12}, {-62,  10}, {-55,   6}, {-50,   2},
    {-42,  -3}, {-35,  -6}, {-35,  -9}, {-39, -15}, {-41, -22}, {-45, -24},
    {-49, -28}, {-54, -35}, {-58, -38}, {-65, -42}, {-66, -47}, {-68, -52},
    {-67, -55}, {-73, -53}, {-75, -46}, {-73, -38}, {-71, -30}, {-70, -18},
    {-77, -12}, {-81,  -5}, {-80,   0}, {-78,   4}
};

static const GeoPt poly_europe[] = {
    { -9, 37}, { -9, 43}, { -2, 43}, { -5, 48}, {  0, 49}, {  4, 52},
    {  9, 54}, {  8, 57}, { 11, 57}, { 10, 54}, { 14, 54}, { 19, 55},
    { 21, 57}, { 25, 59}, { 30, 60}, { 22, 60}, { 21, 63}, { 25, 65},
    { 21, 64}, { 18, 60}, { 16, 56}, { 12, 56}, { 11, 59}, {  6, 59},
    {  5, 62}, { 10, 64}, { 15, 68}, { 25, 71}, { 31, 70}, { 41, 68},
    { 40, 64}, { 45, 67}, { 60, 69}, { 62, 50}, { 48, 46}, { 39, 47},
    { 34, 45}, { 30, 46}, { 28, 42}, { 24, 40}, { 23, 37}, { 20, 40},
    { 14, 45}, { 16, 41}, { 18, 40}, { 16, 38}, { 13, 41}, {  9, 44},
    {  5, 43}, {  3, 42}, { -1, 38}, { -6, 36}
};
static const GeoPt poly_britain[] = {
    {-5, 50}, {-5, 52}, {-4, 55}, {-6, 58}, {-3, 59}, {-2, 57},
    {-1, 55}, { 2, 52}, { 1, 51}
};
static const GeoPt poly_ireland[] = {
    {-10, 52}, {-10, 54}, {-7, 55}, {-6, 53}, {-8, 52}
};
static const GeoPt poly_sicily[] = {
    {12, 38}, {15, 38}, {15, 37}, {13, 37}
};
static const GeoPt poly_sardinia[] = {
    {8, 42}, {10, 42}, {10, 39}, {8, 39}
};

static const GeoPt poly_africa[] = {
    { -6,  36}, {  3,  37}, { 11,  37}, { 11,  33}, { 15,  32}, { 20,  32},
    { 25,  31}, { 31,  31}, { 34,  31}, { 34,  28}, { 35,  25}, { 38,  19},
    { 43,  12}, { 51,  11}, { 49,   6}, { 41,  -2}, { 39,  -8}, { 41, -15},
    { 35, -20}, { 33, -26}, { 28, -33}, { 20, -35}, { 18, -33}, { 15, -26},
    { 12, -16}, { 13,  -8}, {  9,  -1}, {  9,   4}, {  5,   5}, {  0,   5},
    { -7,   5}, {-13,   9}, {-17,  15}, {-16,  21}, {-13,  27}, {-10,  31}
};
static const GeoPt poly_madagascar[] = {
    {49, -12}, {50, -16}, {47, -25}, {44, -25}, {44, -20}, {47, -15}
};

static const GeoPt poly_asia[] = {
    { 27, 41}, { 35, 42}, { 41, 41}, { 40, 44}, { 48, 46}, { 59, 69},
    { 68, 73}, { 75, 72}, { 85, 74}, {104, 77}, {114, 73}, {127, 73},
    {142, 72}, {160, 70}, {178, 67}, {174, 62}, {162, 56}, {157, 51},
    {156, 58}, {143, 59}, {136, 54}, {141, 51}, {135, 44}, {130, 42},
    {129, 35}, {126, 35}, {126, 39}, {122, 40}, {118, 39}, {122, 37},
    {120, 34}, {122, 31}, {120, 26}, {114, 22}, {108, 21}, {109, 13},
    {105,  9}, {100, 13}, {103,  5}, {104,  1}, {100,  5}, { 98, 11},
    { 96, 16}, { 92, 21}, { 88, 22}, { 85, 19}, { 80, 13}, { 77,  8},
    { 75, 13}, { 72, 19}, { 69, 22}, { 67, 25}, { 60, 25}, { 56, 27},
    { 51, 29}, { 48, 30}, { 50, 26}, { 52, 24}, { 56, 26}, { 59, 22},
    { 54, 17}, { 44, 13}, { 42, 17}, { 39, 22}, { 35, 29}, { 34, 31},
    { 36, 36}, { 30, 36}, { 26, 39}
};
static const GeoPt poly_japan[] = {
    {130, 33}, {131, 31}, {136, 34}, {139, 35}, {141, 36},
    {141, 41}, {139, 41}, {137, 37}, {133, 35}
};
static const GeoPt poly_hokkaido[] = {
    {140, 42}, {145, 43}, {144, 45}, {141, 45}
};
static const GeoPt poly_sakhalin[] = {
    {142, 46}, {144, 47}, {143, 54}, {141, 53}
};
static const GeoPt poly_srilanka[] = {
    {80, 10}, {82, 7}, {80, 6}, {79, 8}
};
static const GeoPt poly_taiwan[] = {
    {121, 25}, {122, 24}, {121, 22}, {120, 23}
};
static const GeoPt poly_luzon[] = {
    {120, 18}, {122, 18}, {123, 14}, {120, 14}
};
static const GeoPt poly_mindanao[] = {
    {122, 9}, {126, 9}, {126, 6}, {122, 6}
};
static const GeoPt poly_sumatra[] = {
    {95, 5}, {99, 3}, {106, -5}, {104, -6}, {99, 0}, {95, 3}
};
static const GeoPt poly_java[] = {
    {105, -6}, {114, -7}, {114, -8}, {106, -7}
};
static const GeoPt poly_borneo[] = {
    {109, 1}, {117, 7}, {119, 1}, {116, -4}, {111, -3}
};
static const GeoPt poly_sulawesi[] = {
    {119, 1}, {125, 1}, {123, -5}, {119, -5}
};
static const GeoPt poly_newguinea[] = {
    {131, -1}, {141, -3}, {150, -10}, {147, -10}, {141, -8}, {135, -5}, {131, -3}
};
static const GeoPt poly_novaya[] = {
    {52, 71}, {68, 77}, {64, 76}, {55, 71}
};

static const GeoPt poly_australia[] = {
    {114, -22}, {122, -18}, {129, -15}, {132, -12}, {137, -12}, {136, -15},
    {140, -17}, {142, -11}, {146, -18}, {153, -27}, {153, -32}, {152, -34},
    {150, -37}, {144, -39}, {138, -35}, {131, -32}, {122, -34}, {115, -34},
    {115, -31}, {113, -25}
};
static const GeoPt poly_tasmania[] = {
    {145, -41}, {148, -41}, {147, -43}, {145, -43}
};
static const GeoPt poly_nz_n[] = {
    {173, -35}, {178, -38}, {175, -41}, {174, -39}
};
static const GeoPt poly_nz_s[] = {
    {173, -41}, {171, -44}, {167, -46}, {169, -43}
};

static const GeoPt poly_antarctica[] = {
    {-180, -90}, {-180, -73}, {-150, -76}, {-120, -73}, { -90, -72},
    { -70, -70}, { -60, -64}, { -56, -65}, { -61, -72}, { -40, -77},
    { -15, -72}, {  10, -70}, {  45, -68}, {  75, -69}, { 110, -67},
    { 145, -67}, { 170, -72}, { 180, -74}, { 180, -90}
};

/* Inland Seas carved out as ocean/water */
static const GeoPt poly_caspian[] = {
    {47, 46}, {53, 45}, {54, 38}, {50, 37}, {49, 41}, {47, 44}
};
static const GeoPt poly_blacksea[] = {
    {28, 42}, {30, 46}, {38, 45}, {41, 42}, {35, 41}
};
static const GeoPt poly_greatlakes[] = {
    {-91, 47}, {-85, 48}, {-83, 46}, {-80, 44}, {-82, 42}, {-87, 42}, {-88, 46}
};

/* --- High-Precision Q14 Trigonometry (0..16384, angle in tenths of degree) --- */

static const short sin_q14_tbl[91] = {
        0,   286,   572,   857,  1143,  1428,  1713,  1997,  2280,  2563,
     2845,  3126,  3406,  3686,  3964,  4240,  4516,  4790,  5063,  5334,
     5604,  5872,  6138,  6402,  6664,  6924,  7182,  7438,  7692,  7943,
     8192,  8438,  8682,  8923,  9162,  9397,  9630,  9860, 10087, 10311,
    10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365,
    12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044,
    14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191, 15296,
    15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083,
    16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382,
    16384
};

static int sin_q14(int deg10) {
    deg10 %= 3600;
    if (deg10 < 0) deg10 += 3600;
    int neg = 0;
    if (deg10 >= 1800) {
        deg10 -= 1800;
        neg = 1;
    }
    if (deg10 > 900) deg10 = 1800 - deg10;
    int idx = deg10 / 10;
    int frac = deg10 % 10;
    int val;
    if (idx >= 90) {
        val = 16384;
    } else {
        int v0 = sin_q14_tbl[idx];
        int v1 = sin_q14_tbl[idx + 1];
        val = v0 + ((v1 - v0) * frac) / 10;
    }
    return neg ? -val : val;
}

static int cos_q14(int deg10) {
    return sin_q14(deg10 + 900);
}

static int asin_deg10(int s) {
    if (s <= 0) return 0;
    if (s >= 16384) return 900;
    int lo = 0, hi = 900;
    while (lo < hi) {
        int mid = (lo + hi + 1) >> 1;
        if (sin_q14(mid) <= s) lo = mid;
        else hi = mid - 1;
    }
    if (lo < 900) {
        int d0 = s - sin_q14(lo);
        int d1 = sin_q14(lo + 1) - s;
        if (d1 < d0) lo += 1;
    }
    return lo;
}

static int acos_deg10(int c) {
    if (c >= 16384) return 0;
    if (c <= -16384) return 1800;
    if (c >= 0) return 900 - asin_deg10(c);
    return 900 + asin_deg10(-c);
}

static int atan2_deg10(int y, int x) {
    if (x == 0 && y == 0) return 0;
    unsigned r2 = (unsigned)((long long)x * (long long)x + (long long)y * (long long)y);
    int r = (int)ag_isqrt(r2);
    if (r <= 0) r = 1;
    int cos_q = (int)(((long long)x * 16384LL) / (long long)r);
    int ang = acos_deg10(cos_q);
    return y < 0 ? -ang : ang;
}

/* --- Application State --- */

static WorldMem *wm = (WorldMem *)0;

static int sel_city = 0;        /* Default: New York */
static int ref_city = 0;        /* Default comparison ref: New York */
static int utc_hour = 14;       /* 0..23 */
static int utc_min = 30;        /* 0..59 */
static int utc_sec = 0;         /* 0..59 */
static int day_of_year = 172;   /* 1..365 (Jun 21 Summer Solstice) */
static int anim_mode = 0;       /* 0 = live 1s tick, 1 = fast solar orbit */
static int show_arc = 1;        /* Great-circle geodesic arc */
static int show_grid = 1;       /* Lat/Lon graticule & tropics */
static int show_lights = 1;     /* Nightside city lights */

static int probe_active = 0;
static int probe_lat_d10 = 0;
static int probe_lon_d10 = 0;

static char toast_msg[64];
static unsigned toast_until = 0;

static const int month_days[12] = {
    31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
};
static const char *const month_names[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
};

/* --- String Formatting Helpers --- */

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_append(dst, cap, tmp);
}

static void str_append_2d(char *dst, int cap, int v) {
    if (v < 0) v = -v;
    v %= 100;
    char buf[3];
    buf[0] = (char)('0' + (v / 10));
    buf[1] = (char)('0' + (v % 10));
    buf[2] = 0;
    str_append(dst, cap, buf);
}

static void str_append_deg10(char *dst, int cap, int d10, char pos_ch, char neg_ch) {
    int neg = d10 < 0;
    int a = neg ? -d10 : d10;
    str_append_int(dst, cap, a / 10);
    str_append(dst, cap, ".");
    str_append_int(dst, cap, a % 10);
    char s[2];
    s[0] = neg ? neg_ch : pos_ch;
    s[1] = 0;
    str_append(dst, cap, s);
}

static void doy_to_md(int doy, int *m_out, int *d_out) {
    doy = ag_clamp(doy, 1, 365);
    int m = 0;
    while (m < 11 && doy > month_days[m]) {
        doy -= month_days[m];
        ++m;
    }
    *m_out = m;
    *d_out = doy;
}

static void fmt_doy(char *dst, int cap, int doy) {
    int m = 0, d = 1;
    doy_to_md(doy, &m, &d);
    dst[0] = 0;
    str_append(dst, cap, month_names[m]);
    str_append(dst, cap, " ");
    str_append_2d(dst, cap, d);
}

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    toast_until = (unsigned)now + duration_ms;
}

/* --- Astronomy, Timezone & Great-Circle Math --- */

static void compute_local_time(int uh, int um, int us, int doy, int off_min, LocalTime *out) {
    int total = uh * 60 + um + off_min;
    int shift = 0;
    while (total < 0) {
        total += 1440;
        shift -= 1;
    }
    while (total >= 1440) {
        total -= 1440;
        shift += 1;
    }
    out->hour = total / 60;
    out->min = total % 60;
    out->sec = us;
    out->day_shift = shift;
    int ldoy = doy + shift;
    if (ldoy < 1) ldoy += 365;
    if (ldoy > 365) ldoy -= 365;
    out->local_doy = ldoy;
}

/* Solar declination in tenths of a degree (-234 .. +234) using 23.44 deg axial tilt */
static int calc_solar_decl_d10(int doy) {
    int ang = ((doy - 80) * 3600) / 365;
    int s = sin_q14(ang);
    return (int)(((long long)s * 2344LL) / 163840LL);
}

/* Sub-solar longitude in tenths of a degree (-1800 .. +1800) */
static int calc_subsolar_lon_d10(int uh, int um, int us) {
    int sec_day = uh * 3600 + um * 60 + us;
    int lon = 1800 - (sec_day / 24);
    while (lon > 1800) lon -= 3600;
    while (lon < -1800) lon += 3600;
    return lon;
}

/* Returns sin(solar_altitude) in Q14 (-16384 .. +16384) */
static int calc_solar_sin_alt(int lat_d10, int lon_d10, int decl_d10, int sub_lon_d10) {
    long long s1 = sin_q14(lat_d10);
    long long s2 = sin_q14(decl_d10);
    long long c1 = cos_q14(lat_d10);
    long long c2 = cos_q14(decl_d10);
    long long cd = cos_q14(lon_d10 - sub_lon_d10);
    long long t1 = (s1 * s2) >> 14;
    long long t2 = (((c1 * c2) >> 14) * cd) >> 14;
    return ag_clamp((int)(t1 + t2), -16384, 16384);
}

/* Solar altitude in integer degrees (-90..+90) */
static int calc_solar_alt_deg(int sin_alt_q14) {
    if (sin_alt_q14 >= 0) return (asin_deg10(sin_alt_q14) + 5) / 10;
    return -((asin_deg10(-sin_alt_q14) + 5) / 10);
}

/* Solar phase: 0 = NIGHT, 1 = DAWN, 2 = DUSK, 3 = DAY */
static int calc_solar_phase(int lat_d10, int lon_d10, int decl_d10, int sub_lon_d10) {
    int sa = calc_solar_sin_alt(lat_d10, lon_d10, decl_d10, sub_lon_d10);
    if (sa > 0) return 3;
    if (sa < -1713) return 0; /* below -6 deg civil twilight */
    int s_dlon = sin_q14(lon_d10 - sub_lon_d10);
    return (s_dlon < 0) ? 1 : 2;
}

/* Spherical great-circle distance in km (Earth R = 6371 km) */
static int calc_great_circle_km(int lat1_d10, int lon1_d10, int lat2_d10, int lon2_d10) {
    if (lat1_d10 == lat2_d10 && lon1_d10 == lon2_d10) return 0;
    long long s1 = sin_q14(lat1_d10);
    long long s2 = sin_q14(lat2_d10);
    long long c1 = cos_q14(lat1_d10);
    long long c2 = cos_q14(lat2_d10);
    long long cdl = cos_q14(lon2_d10 - lon1_d10);
    long long t1 = (s1 * s2) >> 14;
    long long t2 = (((c1 * c2) >> 14) * cdl) >> 14;
    int cos_c = ag_clamp((int)(t1 + t2), -16384, 16384);
    int ang_d10 = acos_deg10(cos_c);
    return (int)(((long long)ang_d10 * 111195LL + 5000LL) / 10000LL);
}

static int lon_to_map_x(int lon_d10) {
    int x = ((lon_d10 + 1800) * MAP_W) / 3600;
    return ag_clamp(x, 0, MAP_W - 1);
}

static int lat_to_map_y(int lat_d10) {
    int y = ((900 - lat_d10) * MAP_H) / 1800;
    return ag_clamp(y, 0, MAP_H - 1);
}

/* --- Procedural Map Baking (Polygons, Biomes, Bathymetry, City Lights) --- */

static unsigned hash2d(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static int value_noise_2d(int x, int y) {
    int gx = x >> 3;
    int gy = y >> 3;
    int fx = x & 7;
    int fy = y & 7;
    int n00 = (int)(hash2d(gx, gy) & 255u);
    int n10 = (int)(hash2d(gx + 1, gy) & 255u);
    int n01 = (int)(hash2d(gx, gy + 1) & 255u);
    int n11 = (int)(hash2d(gx + 1, gy + 1) & 255u);
    int nx0 = n00 + (((n10 - n00) * fx) >> 3);
    int nx1 = n01 + (((n11 - n01) * fx) >> 3);
    return nx0 + (((nx1 - nx0) * fy) >> 3);
}

static void rasterize_poly(const GeoPt *pts, int n, unsigned char tag) {
    if (!wm || n < 3 || n > 80) return;
    int vx[80], vy[80];
    int min_y = MAP_H, max_y = -1;
    for (int i = 0; i < n; ++i) {
        vx[i] = ((pts[i].lon + 180) * MAP_W * 16) / 360;
        vy[i] = ((90 - pts[i].lat) * MAP_H * 16) / 180;
        int py = vy[i] >> 4;
        if (py < min_y) min_y = py;
        if (py > max_y) max_y = py;
    }
    min_y = ag_clamp(min_y - 1, 0, MAP_H - 1);
    max_y = ag_clamp(max_y + 1, 0, MAP_H - 1);

    int ix[48];
    for (int y = min_y; y <= max_y; ++y) {
        int sy = y * 16 + 8;
        int cnt = 0;
        for (int i = 0; i < n; ++i) {
            int j = (i + 1 == n) ? 0 : (i + 1);
            int y0 = vy[i], y1 = vy[j];
            if ((y0 <= sy && y1 > sy) || (y1 <= sy && y0 > sy)) {
                int x0 = vx[i], x1 = vx[j];
                int cx = x0 + ((sy - y0) * (x1 - x0)) / (y1 - y0);
                if (cnt < 48) ix[cnt++] = cx;
            }
        }
        /* Insertion sort intersections */
        for (int a = 1; a < cnt; ++a) {
            int key = ix[a];
            int b = a - 1;
            while (b >= 0 && ix[b] > key) {
                ix[b + 1] = ix[b];
                --b;
            }
            ix[b + 1] = key;
        }
        unsigned char *row = wm->land_mask + y * MAP_W;
        for (int k = 0; k + 1 < cnt; k += 2) {
            int xa = ag_clamp(ix[k] >> 4, 0, MAP_W - 1);
            int xb = ag_clamp(ix[k + 1] >> 4, 0, MAP_W - 1);
            for (int x = xa; x <= xb; ++x) row[x] = tag;
        }
    }
}

#define RAST(arr, tag) rasterize_poly((arr), (int)(sizeof(arr) / sizeof((arr)[0])), (tag))

static void bake_world_map(void) {
    if (!wm) return;
    vu_memset(wm->land_mask, 0, MAP_PIX);
    vu_memset(wm->city_light, 0, MAP_PIX);

    /* Precompute spherical map coordinate trig LUTs */
    for (int y = 0; y < MAP_H; ++y) {
        int lat_d10 = 900 - ((y * 1800 + (MAP_H / 2)) / MAP_H);
        wm->sin_lat[y] = (short)sin_q14(lat_d10);
        wm->cos_lat[y] = (short)cos_q14(lat_d10);
    }
    for (int x = 0; x < MAP_W; ++x) {
        wm->lon_d10[x] = (short)(-1800 + ((x * 3600 + (MAP_W / 2)) / MAP_W));
    }

    /* Rasterize continents & islands */
    RAST(poly_na, CONT_NA);
    RAST(poly_baffin, CONT_NA);
    RAST(poly_ellesmere, CONT_GL);
    RAST(poly_victoria, CONT_NA);
    RAST(poly_newfoundland, CONT_NA);
    RAST(poly_cuba, CONT_NA);
    RAST(poly_hispaniola, CONT_NA);

    RAST(poly_greenland, CONT_GL);
    RAST(poly_iceland, CONT_EU);

    RAST(poly_sa, CONT_SA);

    RAST(poly_europe, CONT_EU);
    RAST(poly_britain, CONT_EU);
    RAST(poly_ireland, CONT_EU);
    RAST(poly_sicily, CONT_EU);
    RAST(poly_sardinia, CONT_EU);

    RAST(poly_africa, CONT_AF);
    RAST(poly_madagascar, CONT_AF);

    RAST(poly_asia, CONT_AS);
    RAST(poly_japan, CONT_AS);
    RAST(poly_hokkaido, CONT_AS);
    RAST(poly_sakhalin, CONT_AS);
    RAST(poly_srilanka, CONT_AS);
    RAST(poly_taiwan, CONT_AS);
    RAST(poly_luzon, CONT_AS);
    RAST(poly_mindanao, CONT_AS);
    RAST(poly_sumatra, CONT_AS);
    RAST(poly_java, CONT_AS);
    RAST(poly_borneo, CONT_AS);
    RAST(poly_sulawesi, CONT_AS);
    RAST(poly_newguinea, CONT_AU);
    RAST(poly_novaya, CONT_GL);

    RAST(poly_australia, CONT_AU);
    RAST(poly_tasmania, CONT_AU);
    RAST(poly_nz_n, CONT_AU);
    RAST(poly_nz_s, CONT_AU);

    RAST(poly_antarctica, CONT_AN);

    /* Carve major inland seas */
    RAST(poly_caspian, CONT_OCEAN);
    RAST(poly_blacksea, CONT_OCEAN);
    RAST(poly_greatlakes, CONT_OCEAN);

    /* Bake sunlit day terrain & deep-navy night map with coastline & shelf */
    for (int y = 0; y < MAP_H; ++y) {
        int lat = 90 - ((y * 180) / MAP_H);
        int alat = ag_abs(lat);
        for (int x = 0; x < MAP_W; ++x) {
            int idx = y * MAP_W + x;
            int lon = -180 + ((x * 360) / MAP_W);
            unsigned char m = wm->land_mask[idx];
            int n1 = value_noise_2d(x, y);
            int n2 = value_noise_2d(x * 2 + 17, y * 2 + 31);
            int n = ((n1 * 2 + n2) / 3) - 128; /* -128..+127 */

            if (m == CONT_OCEAN) {
                /* Check coastal shelf proximity (1..2 px from land) */
                int near1 = 0, near2 = 0;
                for (int dy = -2; dy <= 2 && !near1; ++dy) {
                    int ny = y + dy;
                    if (ny < 0 || ny >= MAP_H) continue;
                    for (int dx = -2; dx <= 2; ++dx) {
                        int nx = x + dx;
                        if (nx < 0) nx += MAP_W;
                        else if (nx >= MAP_W) nx -= MAP_W;
                        if (wm->land_mask[ny * MAP_W + nx] != CONT_OCEAN) {
                            if (ag_abs(dx) <= 1 && ag_abs(dy) <= 1) { near1 = 1; break; }
                            near2 = 1;
                        }
                    }
                }
                /* Deep cerulean ocean brightening toward equator, shallow turquoise shelf */
                int eq_f = 90 - alat;
                int r = 14 + (eq_f * 14) / 90 + (n >> 5);
                int g = 46 + (eq_f * 44) / 90 + (n >> 4);
                int b = 88 + (eq_f * 58) / 90 + (n >> 4);
                if (near1) { r += 16; g += 40; b += 34; }
                else if (near2) { r += 8; g += 20; b += 18; }
                wm->day_rgb[idx] = ag_rgb(r, g, b);

                /* Deep midnight navy ocean */
                int nr = 5 + (near1 ? 4 : 0);
                int ng = 12 + (eq_f >> 4) + (near1 ? 7 : 0);
                int nb = 28 + (eq_f >> 3) + (near1 ? 12 : 0);
                wm->night_rgb[idx] = ag_rgb(nr, ng, nb);
            } else {
                /* Detect coastline pixel */
                int coast = 0;
                if (y > 0 && wm->land_mask[(y - 1) * MAP_W + x] == CONT_OCEAN) coast = 1;
                if (y + 1 < MAP_H && wm->land_mask[(y + 1) * MAP_W + x] == CONT_OCEAN) coast = 1;
                if (x > 0 && wm->land_mask[y * MAP_W + (x - 1)] == CONT_OCEAN) coast = 1;
                if (x + 1 < MAP_W && wm->land_mask[y * MAP_W + (x + 1)] == CONT_OCEAN) coast = 1;

                /* Biome base RGB */
                int r, g, b;
                if (m == CONT_GL || m == CONT_AN || alat > 71) {
                    /* Glacial ice & snow */
                    r = 198 + (n >> 4);
                    g = 212 + (n >> 4);
                    b = 226 + (n >> 5);
                } else {
                    /* Smooth elliptical desert biome weighting (Sahara, Arabia, Gobi, Outback, SW US, Kalahari) */
                    static const short deserts[6][5] = {
                        /* clon, clat, rx, ry, peak */
                        {   12,  23, 30, 10, 250 }, /* Sahara */
                        {   46,  23, 16, 10, 245 }, /* Arabia */
                        {   82,  41, 28,  9, 200 }, /* Central Asia / Gobi */
                        {  129, -25, 16,  9, 225 }, /* Australian Outback */
                        { -110,  31, 11,  8, 175 }, /* SW North America */
                        {   19, -24,  7,  6, 170 }  /* Kalahari */
                    };
                    int arid = 0;
                    for (int d = 0; d < 6; ++d) {
                        int dlon = lon - deserts[d][0];
                        int dlat = lat - deserts[d][1];
                        int rx = deserts[d][2], ry = deserts[d][3];
                        int q = (dlon * dlon * 256) / (rx * rx) +
                                (dlat * dlat * 256) / (ry * ry);
                        if (q < 256) {
                            int w = ((256 - q) * deserts[d][4]) >> 8;
                            if (w > arid) arid = w;
                        }
                    }
                    if (arid > 0) arid = ag_clamp(arid + (n >> 2), 0, 255);

                    /* Vegetation gradient by latitude */
                    int vr, vg, vb;
                    if (alat < 16) {
                        /* Lush equatorial rainforest */
                        vr = 34 + (n >> 4);
                        vg = 104 + (n >> 3);
                        vb = 52 + (n >> 4);
                    } else if (alat < 44) {
                        /* Temperate woodland & plains */
                        int t = ((alat - 16) * 255) / 28;
                        vr = 48 + ((t * 36) >> 8) + (n >> 3);
                        vg = 118 + ((t * 16) >> 8) + (n >> 3);
                        vb = 58 + ((t * 10) >> 8) + (n >> 4);
                    } else {
                        /* Boreal taiga to tundra */
                        int t = ((alat - 44) * 255) / 27;
                        vr = 66 + ((t * 78) >> 8) + (n >> 3);
                        vg = 112 + ((t * 48) >> 8) + (n >> 3);
                        vb = 74 + ((t * 62) >> 8) + (n >> 4);
                    }
                    /* Blend desert ochre where arid */
                    if (arid > 0) {
                        int dr = 186 + (n >> 3);
                        int dg = 160 + (n >> 3);
                        int db = 108 + (n >> 4);
                        r = vr + (((dr - vr) * arid) >> 8);
                        g = vg + (((dg - vg) * arid) >> 8);
                        b = vb + (((db - vb) * arid) >> 8);
                    } else {
                        r = vr; g = vg; b = vb;
                    }
                }
                if (coast) { r += 16; g += 18; b += 14; }
                wm->day_rgb[idx] = ag_rgb(r, g, b);

                /* Deep dark navy-slate nightside landmass with crisp faint shore */
                if (m == CONT_GL || m == CONT_AN) {
                    wm->night_rgb[idx] = coast ? ag_rgb(36, 52, 78) : ag_rgb(24, 36, 58);
                } else {
                    int nr = 14 + (n >> 5) + (coast ? 12 : 0);
                    int ng = 22 + (n >> 5) + (coast ? 18 : 0);
                    int nb = 40 + (n >> 4) + (coast ? 28 : 0);
                    wm->night_rgb[idx] = ag_rgb(nr, ng, nb);
                }
            }
        }
    }

    /* Stamp glowing nightside metropolitan light clusters */
    int n_metros = (int)(sizeof(g_metros) / sizeof(g_metros[0]));
    for (int i = 0; i < n_metros; ++i) {
        int cx = lon_to_map_x(g_metros[i].lon * 10);
        int cy = lat_to_map_y(g_metros[i].lat * 10);
        int s = g_metros[i].strength;
        for (int dy = -2; dy <= 2; ++dy) {
            int py = cy + dy;
            if (py < 0 || py >= MAP_H) continue;
            for (int dx = -2; dx <= 2; ++dx) {
                int px = cx + dx;
                if (px < 0 || px >= MAP_W) continue;
                int d2 = dx * dx + dy * dy;
                if (d2 > 5) continue;
                int v = (d2 == 0) ? s : (d2 == 1 ? (s * 145) >> 8 :
                        (d2 == 2 ? (s * 95) >> 8 : (s * 48) >> 8));
                int idx = py * MAP_W + px;
                if (v > wm->city_light[idx]) wm->city_light[idx] = (unsigned char)v;
            }
        }
    }
    /* Ensure all 12 main cities also have a crisp night glow */
    for (int i = 0; i < NUM_CITIES; ++i) {
        int cx = lon_to_map_x(g_cities[i].lon_d10);
        int cy = lat_to_map_y(g_cities[i].lat_d10);
        for (int dy = -2; dy <= 2; ++dy) {
            int py = cy + dy;
            if (py < 0 || py >= MAP_H) continue;
            for (int dx = -2; dx <= 2; ++dx) {
                int px = cx + dx;
                if (px < 0 || px >= MAP_W) continue;
                int d2 = dx * dx + dy * dy;
                if (d2 > 4) continue;
                int v = (d2 == 0) ? 255 : (d2 == 1 ? 175 : 85);
                int idx = py * MAP_W + px;
                if (v > wm->city_light[idx]) wm->city_light[idx] = (unsigned char)v;
            }
        }
    }
}

/* --- World Map & Solar Terminator Renderer --- */

static void draw_subsolar_point(int sx, int sy) {
    /* Soft radial golden corona */
    for (int dy = -12; dy <= 12; ++dy) {
        int py = sy + dy;
        if (py < MAP_Y + 1 || py >= MAP_Y + MAP_H - 1) continue;
        for (int dx = -12; dx <= 12; ++dx) {
            int px = sx + dx;
            if (px < MAP_X + 1 || px >= MAP_X + MAP_W - 1) continue;
            int d2 = dx * dx + dy * dy;
            if (d2 > 144) continue;
            int d = (int)ag_isqrt((unsigned)d2);
            int a = ((12 - d) * 145) / 12;
            ag_px_a(px, py, 0xffd24cu, a);
        }
    }
    /* 8 crisp solar rays */
    static const signed char rx[8] = { 0,  6,  8,  6,  0, -6, -8, -6 };
    static const signed char ry[8] = {-8, -6,  0,  6,  8,  6,  0, -6 };
    for (int i = 0; i < 8; ++i) {
        int ex = ag_clamp(sx + rx[i], MAP_X + 1, MAP_X + MAP_W - 2);
        int ey = ag_clamp(sy + ry[i], MAP_Y + 1, MAP_Y + MAP_H - 2);
        ag_line(sx, sy, ex, ey, 0xffe270u);
    }
    ag_fill_circle(sx, sy, 4, 0xffb82eu);
    ag_fill_circle(sx, sy, 2, 0xfffce0u);
}

static void draw_geodesic_arc(int c_from, int c_to) {
    if (c_from == c_to) return;
    int lat1 = g_cities[c_from].lat_d10, lon1 = g_cities[c_from].lon_d10;
    int lat2 = g_cities[c_to].lat_d10,   lon2 = g_cities[c_to].lon_d10;

    int ax = (int)(((long long)cos_q14(lat1) * cos_q14(lon1)) >> 14);
    int ay = (int)(((long long)cos_q14(lat1) * sin_q14(lon1)) >> 14);
    int az = sin_q14(lat1);

    int bx = (int)(((long long)cos_q14(lat2) * cos_q14(lon2)) >> 14);
    int by = (int)(((long long)cos_q14(lat2) * sin_q14(lon2)) >> 14);
    int bz = sin_q14(lat2);

    int prev_x = -1, prev_y = -1;
    const int steps = 48;
    for (int k = 0; k <= steps; ++k) {
        int px = (ax * (steps - k) + bx * k) / steps;
        int py = (ay * (steps - k) + by * k) / steps;
        int pz = (az * (steps - k) + bz * k) / steps;
        unsigned len2 = (unsigned)((long long)px * px + (long long)py * py + (long long)pz * pz);
        int len = (int)ag_isqrt(len2);
        if (len < 1) len = 1;
        int ux = (int)(((long long)px * 16384LL) / len);
        int uy = (int)(((long long)py * 16384LL) / len);
        int uz = (int)(((long long)pz * 16384LL) / len);
        int lat_d10 = 900 - acos_deg10(uz);
        int lon_d10 = atan2_deg10(uy, ux);
        int mx = MAP_X + lon_to_map_x(lon_d10);
        int my = MAP_Y + lat_to_map_y(lat_d10);
        if (prev_x >= 0 && ag_abs(mx - prev_x) < MAP_W / 2) {
            unsigned col = ag_blend(AG_WARN, AG_ACCENT, (k * 255) / steps);
            if ((k & 1) == 0) {
                ag_line(prev_x, prev_y, mx, my, col);
            } else {
                ag_px_a((prev_x + mx) >> 1, (prev_y + my) >> 1, col, 180);
            }
        }
        prev_x = mx;
        prev_y = my;
    }
}

static void draw_map_graticule(void) {
    /* Longitude lines every 30 deg */
    for (int lon = -150; lon <= 150; lon += 30) {
        int gx = MAP_X + lon_to_map_x(lon * 10);
        int prime = (lon == 0);
        int a = prime ? 90 : 42;
        unsigned col = prime ? 0x9ec5f8u : 0x7090b8u;
        for (int y = MAP_Y; y < MAP_Y + MAP_H; y += (prime ? 2 : 3)) {
            ag_px_a(gx, y, col, a);
        }
    }
    /* Latitude lines every 30 deg */
    for (int lat = -60; lat <= 60; lat += 30) {
        int gy = MAP_Y + lat_to_map_y(lat * 10);
        int eq = (lat == 0);
        int a = eq ? 105 : 42;
        unsigned col = eq ? 0xf5c868u : 0x7090b8u;
        for (int x = MAP_X; x < MAP_X + MAP_W; x += (eq ? 2 : 3)) {
            ag_px_a(x, gy, col, a);
        }
    }
    /* Tropics (+-23.4 deg) & Polar Circles (+-66.6 deg) */
    static const int specials[4] = { 666, 234, -234, -666 };
    for (int i = 0; i < 4; ++i) {
        int gy = MAP_Y + lat_to_map_y(specials[i]);
        unsigned col = (i == 0 || i == 3) ? 0x7dd3fcu : 0xfbbf24u;
        for (int x = MAP_X; x < MAP_X + MAP_W; x += 5) {
            ag_px_a(x, gy, col, 65);
            ag_px_a(x + 1, gy, col, 45);
        }
    }
    /* Crisp subtle coordinate tick labels */
    ag_text(MAP_X + 3, MAP_Y + lat_to_map_y(600) - 3, "60N", 0x7c96b8u);
    ag_text(MAP_X + 3, MAP_Y + lat_to_map_y(0) - 3, "EQ", 0xd8b868u);
    ag_text(MAP_X + 3, MAP_Y + lat_to_map_y(-600) - 3, "60S", 0x7c96b8u);
    ag_text(MAP_X + lon_to_map_x(-1200) - 9, MAP_Y + MAP_H - 9, "120W", 0x7c96b8u);
    ag_text(MAP_X + lon_to_map_x(0) - 2,     MAP_Y + MAP_H - 9, "0",    0x9ec5f8u);
    ag_text(MAP_X + lon_to_map_x(1200) - 9,  MAP_Y + MAP_H - 9, "120E", 0x7c96b8u);
}

static void render_world_map(int decl_d10, int sub_lon_d10) {
    if (!wm || !ag_fb) return;

    /* Map border frame */
    ag_panel(MAP_X - 1, MAP_Y - 1, MAP_W + 2, MAP_H + 2, AG_WELL, AG_BORDER2);

    int s_decl = sin_q14(decl_d10);
    int c_decl = cos_q14(decl_d10);
    for (int x = 0; x < MAP_W; ++x) {
        wm->cos_dlon[x] = (short)cos_q14((int)wm->lon_d10[x] - sub_lon_d10);
    }

    for (int y = 0; y < MAP_H; ++y) {
        int row_s = (int)(((long long)wm->sin_lat[y] * s_decl) >> 14);
        int row_c = (int)(((long long)wm->cos_lat[y] * c_decl) >> 14);
        int row_off = y * MAP_W;
        unsigned *dst = ag_fb + (MAP_Y + y) * AG_W + MAP_X;

        for (int x = 0; x < MAP_W; ++x) {
            int idx = row_off + x;
            int sin_alt = row_s + ((row_c * (int)wm->cos_dlon[x]) >> 14);
            unsigned col;

            if (sin_alt >= 1800) {
                col = wm->day_rgb[idx];
                if (sin_alt > 11000) {
                    int glint = (sin_alt - 11000) / 140;
                    col = ag_blend(col, 0xfff5d6u, ag_min(glint, 42));
                }
            } else if (sin_alt <= -2400) {
                col = wm->night_rgb[idx];
                if (show_lights) {
                    int cl = wm->city_light[idx];
                    if (cl > 0) {
                        unsigned lcol = (cl > 190) ? 0xffeeb0u : 0xffb838u;
                        col = ag_blend(col, lcol, cl);
                    }
                }
            } else {
                /* Real-time curved twilight transition band */
                int t = ((sin_alt + 2400) * 255) / 4200;
                col = ag_blend(wm->night_rgb[idx], wm->day_rgb[idx], t);
                int ad = ag_abs(sin_alt);
                if (ad < 1900) {
                    int glow = ((1900 - ad) * 95) / 1900;
                    unsigned tcol = (sin_alt >= -200) ? 0xe87b35u : 0x603892u;
                    col = ag_blend(col, tcol, glow);
                }
                if (ad < 170) {
                    col = ag_blend(col, 0xf8b256u, 115);
                }
                if (show_lights && sin_alt < 200) {
                    int cl = wm->city_light[idx];
                    if (cl > 0) {
                        int dark = ((200 - sin_alt) * 255) / 2600;
                        int la = (cl * ag_clamp(dark, 0, 255)) >> 8;
                        col = ag_blend(col, 0xffc048u, la);
                    }
                }
            }
            dst[x] = col;
        }
    }

    if (show_grid) draw_map_graticule();
    if (show_arc && sel_city != ref_city) draw_geodesic_arc(ref_city, sel_city);

    /* Glowing Sub-Solar Point */
    int sub_x = MAP_X + lon_to_map_x(sub_lon_d10);
    int sub_y = MAP_Y + lat_to_map_y(decl_d10);
    draw_subsolar_point(sub_x, sub_y);

    /* Optional map probe crosshair */
    if (probe_active) {
        int px = MAP_X + lon_to_map_x(probe_lon_d10);
        int py = MAP_Y + lat_to_map_y(probe_lat_d10);
        ag_line(px - 5, py, px + 5, py, 0xe879f9u);
        ag_line(px, py - 5, px, py + 5, 0xe879f9u);
        ag_circle(px, py, 3, 0xe879f9u);
    }

    /* Plot all 12 clickable cities */
    for (int i = 0; i < NUM_CITIES; ++i) {
        int cx = MAP_X + lon_to_map_x(g_cities[i].lon_d10);
        int cy = MAP_Y + lat_to_map_y(g_cities[i].lat_d10);
        int phase = calc_solar_phase(g_cities[i].lat_d10, g_cities[i].lon_d10,
                                     decl_d10, sub_lon_d10);
        int is_sel = (i == sel_city);
        int is_ref = (i == ref_city);

        unsigned dot_col = (phase == 3) ? 0x38bdf8u :
                           (phase == 0) ? 0xfbbf24u : 0xfb923cu;

        if (is_ref) {
            ag_circle(cx, cy, 5, AG_WARN);
        }
        if (is_sel) {
            ag_circle(cx, cy, 7, 0xffffffu);
            ag_circle(cx, cy, 6, AG_ACCENT);
        }
        ag_fill_circle(cx, cy, 3, 0x090d16u);
        ag_fill_circle(cx, cy, 2, is_sel ? 0xffffffu : dot_col);

        /* Crisp non-overlapping IATA code label */
        int lx = ag_clamp(cx + g_cities[i].lbl_dx, MAP_X + 2, MAP_X + MAP_W - 22);
        int ly = ag_clamp(cy + g_cities[i].lbl_dy, MAP_Y + 2, MAP_Y + MAP_H - 11);
        if (is_sel) {
            ag_rect_a(lx - 2, ly - 1, 21, 9, 0x08101eu, 225);
            ag_frame(lx - 2, ly - 1, 21, 9, AG_ACCENT);
            ag_text(lx, ly, g_cities[i].code, 0xffffffu);
        } else {
            ag_rect_a(lx - 1, ly - 1, 19, 9, 0x070c16u, 165);
            ag_text(lx, ly, g_cities[i].code, is_ref ? AG_WARN : 0xdbe6f6u);
        }
    }
}

/* --- Live Analog Clock Renderer --- */

static void draw_analog_clock(int cx, int cy, int r, int hour, int min, int sec, int phase) {
    /* Face tint follows city solar state (Day / Twilight / Night) */
    unsigned face_bg = (phase == 3) ? 0x1b2b44u :
                       (phase == 0) ? 0x0b1120u : 0x241c38u;
    unsigned rim_col = (phase == 3) ? 0x60a5fau :
                       (phase == 0) ? 0x4f46e5u : 0xf97316u;

    ag_fill_circle(cx, cy, r, face_bg);
    ag_circle(cx, cy, r, AG_BORDER2);
    ag_circle(cx, cy, r - 1, rim_col);

    /* Subtle night crescent / day sun emblem at 6-o'clock interior */
    if (phase == 0) {
        ag_fill_circle(cx, cy + 16, 3, 0xfde68au);
        ag_fill_circle(cx + 2, cy + 15, 3, face_bg);
    } else if (phase == 3) {
        ag_fill_circle(cx, cy + 16, 3, 0xfbbf24u);
    } else {
        ag_fill_circle(cx, cy + 16, 3, 0xfb923cu);
    }

    /* 12 hour dial tick marks */
    for (int i = 0; i < 12; ++i) {
        int deg10 = i * 300; /* 0 = 12 o'clock */
        int sx = sin_q14(deg10);
        int sy = -cos_q14(deg10);
        int r_out = r - 3;
        int r_in = (i % 3 == 0) ? (r - 8) : (r - 5);
        int x0 = cx + ((sx * r_in) >> 14);
        int y0 = cy + ((sy * r_in) >> 14);
        int x1 = cx + ((sx * r_out) >> 14);
        int y1 = cy + ((sy * r_out) >> 14);
        ag_line(x0, y0, x1, y1, (i % 3 == 0) ? 0xe8eef8u : 0x7a8eaau);
    }

    /* Hour hand (smoothly interpolated with minutes) */
    int h_deg10 = ((hour % 12) * 300) + (min * 5);
    int hx = cx + ((sin_q14(h_deg10) * (r - 15)) >> 14);
    int hy = cy + ((-cos_q14(h_deg10) * (r - 15)) >> 14);
    ag_thick_line(cx, cy, hx, hy, 1, 0xf8fafcu);
    ag_line(cx, cy, hx, hy, 0xffffffu);
    ag_line(cx + 1, cy, hx + 1, hy, 0xcbd5e1u);

    /* Minute hand */
    int m_deg10 = min * 60 + sec;
    int mx = cx + ((sin_q14(m_deg10) * (r - 8)) >> 14);
    int my = cy + ((-cos_q14(m_deg10) * (r - 8)) >> 14);
    ag_line(cx, cy, mx, my, AG_ACCENT);
    ag_line(cx, cy + 1, mx, my + 1, ag_blend(AG_ACCENT, 0xffffffu, 90));

    /* Live sweeping second hand with short counterweight tail */
    int s_deg10 = sec * 60;
    int ssx = sin_q14(s_deg10);
    int ssy = -cos_q14(s_deg10);
    int sx1 = cx + ((ssx * (r - 6)) >> 14);
    int sy1 = cy + ((ssy * (r - 6)) >> 14);
    int sx0 = cx - ((ssx * 4) >> 14);
    int sy0 = cy - ((ssy * 4) >> 14);
    ag_line(sx0, sy0, sx1, sy1, 0xf97316u);

    /* Center hub */
    ag_fill_circle(cx, cy, 2, 0xffffffu);
    ag_px(cx, cy, 0xf97316u);
}

/* --- Custom Studio Scrub Slider --- */

static int vw_slider(int x, int y, int w, int h, const char *label, const char *val_txt,
                     int *val, int vmin, int vmax, unsigned bar_col,
                     int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int span = ag_max(w - 6, 1);
        int rel = ag_clamp(mx - (x + 3), 0, span);
        int nv = vmin + ((rel * (vmax - vmin) + (span / 2)) / span);
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) {
            *val = nv;
            changed = 1;
        }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int pct = (vmax > vmin) ? ((v - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (pct > 0) {
        ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, bar_col, 135));
    }
    ag_rect(x + 2 + ag_clamp(pct - 1, 0, w - 6), y + 1, 3, h - 2, bar_col);
    int ty = y + (h - 7) / 2;
    if (label) {
        ag_text_clip(x + 6, ty + 1, w - 48, label, 0x060a12u);
        ag_text_clip(x + 5, ty, w - 48, label, AG_TEXT);
    }
    if (val_txt) {
        int vw = ag_slen(val_txt) * 6;
        ag_text(x + w - vw - 3, ty + 1, val_txt, 0x060a12u);
        ag_text(x + w - vw - 4, ty, val_txt, 0xffffffu);
    }
    return changed;
}

/* --- Export Map to 24-bit BMP --- */

static long export_map_bmp(const char *fixed_path, char *saved_path, int saved_cap) {
    if (fixed_path) {
        long rc = ag_save_bmp_region(fixed_path, MAP_X, MAP_Y, MAP_W, MAP_H);
        if (saved_path) ag_scpy(saved_path, fixed_path, saved_cap);
        return rc;
    }
    const char *base = "/home/user/vibeworld.bmp";
    long rc = ag_save_bmp_region(base, MAP_X, MAP_Y, MAP_W, MAP_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibeworld-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, MAP_X, MAP_Y, MAP_W, MAP_H);
            if (rc >= 0) {
                if (saved_path) ag_scpy(saved_path, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void trigger_export(void) {
    char saved[48];
    saved[0] = 0;
    long rc = export_map_bmp((const char *)0, saved, (int)sizeof(saved));
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, 3400);
    } else {
        str_append(msg, (int)sizeof(msg), "BMP EXPORT ERR ");
        str_append_int(msg, (int)sizeof(msg), rc);
        set_toast(msg, 3400);
    }
}

/* --- Full Studio Frame Render & Immediate-Mode UI Handling --- */

static int render_and_handle_ui(int clicked, int mx, int my) {
    int changed = 0;

    /* Handle Map click first so UI reflects newly selected city immediately */
    if (clicked && ag_hit(mx, my, MAP_X, MAP_Y, MAP_W, MAP_H)) {
        int best_i = -1;
        int best_d2 = 22 * 22;
        for (int i = 0; i < NUM_CITIES; ++i) {
            int cx = MAP_X + lon_to_map_x(g_cities[i].lon_d10);
            int cy = MAP_Y + lat_to_map_y(g_cities[i].lat_d10);
            int dx = mx - cx, dy = my - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 <= best_d2) {
                best_d2 = d2;
                best_i = i;
            }
        }
        if (best_i >= 0) {
            sel_city = best_i;
            probe_active = 0;
            changed = 1;
        } else {
            probe_lon_d10 = -1800 + ((mx - MAP_X) * 3600) / MAP_W;
            probe_lat_d10 = 900 - ((my - MAP_Y) * 1800) / MAP_H;
            probe_active = 1;
            changed = 1;
        }
    }

    int decl_d10 = calc_solar_decl_d10(day_of_year);
    int sub_lon_d10 = calc_subsolar_lon_d10(utc_hour, utc_min, utc_sec);

    ag_clear(AG_BG);

    /* Top bar with UTC digital readout or status toast */
    long now_ms = vibe_clock_ms();
    int show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);

    char top_pill[44];
    top_pill[0] = 0;
    if (show_toast) {
        ag_scpy(top_pill, toast_msg, (int)sizeof(top_pill));
    } else {
        char d_str[12];
        fmt_doy(d_str, (int)sizeof(d_str), day_of_year);
        str_append(top_pill, (int)sizeof(top_pill), "UTC ");
        str_append_2d(top_pill, (int)sizeof(top_pill), utc_hour);
        str_append(top_pill, (int)sizeof(top_pill), ":");
        str_append_2d(top_pill, (int)sizeof(top_pill), utc_min);
        str_append(top_pill, (int)sizeof(top_pill), ":");
        str_append_2d(top_pill, (int)sizeof(top_pill), utc_sec);
        str_append(top_pill, (int)sizeof(top_pill), "  ");
        str_append(top_pill, (int)sizeof(top_pill), d_str);
    }
    ag_topbar("VIBEWORLD", "Solar Terminator & World Clock", top_pill);

    /* Render Equirectangular World Map */
    render_world_map(decl_d10, sub_lon_d10);

    /* --- Bottom 12-City World Strip (6 x 2 Clickable Cards) --- */
    for (int i = 0; i < NUM_CITIES; ++i) {
        int col = i % 6;
        int row = i / 6;
        int cx = STRIP_X + col * (CARD_W + CARD_GX);
        int cy = STRIP_Y + row * (CARD_H + CARD_GY);

        if (clicked && ag_hit(mx, my, cx, cy, CARD_W, CARD_H)) {
            sel_city = i;
            probe_active = 0;
            changed = 1;
        }

        int is_sel = (i == sel_city);
        int is_ref = (i == ref_city);
        LocalTime lt;
        compute_local_time(utc_hour, utc_min, utc_sec, day_of_year, g_cities[i].off_min, &lt);
        int phase = calc_solar_phase(g_cities[i].lat_d10, g_cities[i].lon_d10,
                                     decl_d10, sub_lon_d10);

        unsigned cbg = is_sel ? ag_blend(AG_PANEL2, AG_ACCENT, 55) : AG_PANEL;
        unsigned cbd = is_sel ? AG_ACCENT : (is_ref ? AG_WARN : AG_BORDER);
        ag_panel(cx, cy, CARD_W, CARD_H, cbg, cbd);
        if (is_sel) ag_rect(cx + 1, cy + 1, CARD_W - 2, 2, AG_ACCENT);
        else if (is_ref) ag_rect(cx + 1, cy + 1, CARD_W - 2, 2, AG_WARN);

        /* Row 1: IATA Code + Solar indicator dot + Day/Night mini tag */
        ag_text(cx + 4, cy + 5, g_cities[i].code, is_sel ? 0xffffffu : AG_ACCENT);
        unsigned pcol = (phase == 3) ? 0xfbbf24u :
                        (phase == 0) ? 0x818cf8u : 0xfb923cu;
        ag_fill_circle(cx + CARD_W - 28, cy + 8, 2, pcol);
        const char *ptag = (phase == 3) ? "DAY" : (phase == 0 ? "NGT" : "TWI");
        ag_text(cx + CARD_W - 22, cy + 5, ptag, pcol);

        /* Row 2: Local HH:MM + Day rollover indicator */
        char tbuf[12];
        tbuf[0] = 0;
        str_append_2d(tbuf, (int)sizeof(tbuf), lt.hour);
        str_append(tbuf, (int)sizeof(tbuf), ":");
        str_append_2d(tbuf, (int)sizeof(tbuf), lt.min);
        ag_text(cx + 4, cy + 16, tbuf, 0xffffffu);
        if (lt.day_shift != 0) {
            ag_text(cx + 40, cy + 16, lt.day_shift > 0 ? "+1d" : "-1d", AG_WARN);
        } else if (is_ref) {
            ag_text(cx + 40, cy + 16, "REF", AG_WARN);
        }

        /* Row 3: City short name & offset */
        ag_text_clip(cx + 4, cy + 28, CARD_W - 8, g_cities[i].short_name,
                     is_sel ? 0xe8eef8u : AG_MUTED);
    }

    /* --- Right Inspector Panel --- */
    ag_panel(INSP_X, INSP_Y, INSP_W, INSP_H, AG_PANEL, AG_BORDER);

    const City *sc = &g_cities[sel_city];
    const City *rc = &g_cities[ref_city];
    LocalTime slt;
    compute_local_time(utc_hour, utc_min, utc_sec, day_of_year, sc->off_min, &slt);
    int s_sin_alt = calc_solar_sin_alt(sc->lat_d10, sc->lon_d10, decl_d10, sub_lon_d10);
    int s_alt_deg = calc_solar_alt_deg(s_sin_alt);
    int s_phase = calc_solar_phase(sc->lat_d10, sc->lon_d10, decl_d10, sub_lon_d10);

    /* 1. Selected City Header + Day/Night Badge */
    ag_text_clip(INSP_X + 6, INSP_Y + 6, 114, sc->name, 0xffffffu);
    const char *badge_txt = (s_phase == 3) ? "DAY" :
                            (s_phase == 0) ? "NIGHT" :
                            (s_phase == 1) ? "DAWN" : "DUSK";
    unsigned badge_col = (s_phase == 3) ? 0xf59e0bu :
                         (s_phase == 0) ? 0x6366f1u : 0xf97316u;
    int bw = ag_slen(badge_txt) * 6 + 8;
    int bx = INSP_X + INSP_W - bw - 6;
    ag_panel(bx, INSP_Y + 4, bw, 12, ag_blend(AG_WELL, badge_col, 70), badge_col);
    ag_text(bx + 4, INSP_Y + 7, badge_txt, 0xffffffu);

    /* Coordinates & UTC Offset */
    char coord_line[36];
    coord_line[0] = 0;
    str_append_deg10(coord_line, (int)sizeof(coord_line), sc->lat_d10, 'N', 'S');
    str_append(coord_line, (int)sizeof(coord_line), " ");
    str_append_deg10(coord_line, (int)sizeof(coord_line), sc->lon_d10, 'E', 'W');
    str_append(coord_line, (int)sizeof(coord_line), " ");
    str_append(coord_line, (int)sizeof(coord_line), sc->tz_str);
    ag_text_clip(INSP_X + 6, INSP_Y + 18, INSP_W - 12, coord_line, AG_MUTED);

    /* 2. Live Analog Clock & Digital Readout Box */
    ag_panel(INSP_X + 6, INSP_Y + 30, INSP_W - 12, 86, AG_WELL, AG_BORDER);
    draw_analog_clock(INSP_X + 45, INSP_Y + 73, 35, slt.hour, slt.min, slt.sec, s_phase);

    /* Digital HH:MM (2x scale) */
    char dig_hm[8];
    dig_hm[0] = 0;
    str_append_2d(dig_hm, (int)sizeof(dig_hm), slt.hour);
    str_append(dig_hm, (int)sizeof(dig_hm), ":");
    str_append_2d(dig_hm, (int)sizeof(dig_hm), slt.min);
    ag_text_s(INSP_X + 87, INSP_Y + 36, dig_hm, 0xffffffu, 2);

    /* Seconds & 12h AM/PM */
    char sec_line[20];
    sec_line[0] = 0;
    str_append(sec_line, (int)sizeof(sec_line), ":");
    str_append_2d(sec_line, (int)sizeof(sec_line), slt.sec);
    str_append(sec_line, (int)sizeof(sec_line), " ");
    int h12 = slt.hour % 12;
    if (h12 == 0) h12 = 12;
    str_append_int(sec_line, (int)sizeof(sec_line), h12);
    str_append(sec_line, (int)sizeof(sec_line), slt.hour >= 12 ? "PM" : "AM");
    ag_text(INSP_X + 88, INSP_Y + 54, sec_line, AG_ACCENT);

    /* Local Date + Day Rollover */
    char ldate[16];
    fmt_doy(ldate, (int)sizeof(ldate), slt.local_doy);
    if (slt.day_shift > 0) str_append(ldate, (int)sizeof(ldate), " +1d");
    else if (slt.day_shift < 0) str_append(ldate, (int)sizeof(ldate), " -1d");
    ag_text(INSP_X + 88, INSP_Y + 66, ldate, AG_TEXT);

    /* Solar Altitude Angle */
    char alt_str[16];
    alt_str[0] = 0;
    str_append(alt_str, (int)sizeof(alt_str), "SUN ");
    if (s_alt_deg >= 0) str_append(alt_str, (int)sizeof(alt_str), "+");
    str_append_int(alt_str, (int)sizeof(alt_str), s_alt_deg);
    str_append(alt_str, (int)sizeof(alt_str), "d");
    ag_text(INSP_X + 88, INSP_Y + 78, alt_str, (s_alt_deg >= 0) ? AG_WARN : AG_MUTED);

    /* Set Reference City button */
    if (ag_button(INSP_X + 87, INSP_Y + 92, 71, 18,
                  (sel_city == ref_city) ? "* IS REF *" : "SET AS REF",
                  sel_city == ref_city, AG_WARN, clicked, mx, my)) {
        ref_city = sel_city;
        changed = 1;
    }

    /* 3. City Comparison Card (Hour Diff & Great-Circle Distance vs Reference City) */
    ag_panel(INSP_X + 6, INSP_Y + 120, INSP_W - 12, 49, AG_PANEL2, AG_BORDER);
    char vs_hdr[28];
    vs_hdr[0] = 0;
    str_append(vs_hdr, (int)sizeof(vs_hdr), "COMPARE VS ");
    str_append(vs_hdr, (int)sizeof(vs_hdr), rc->name);
    ag_text_clip(INSP_X + 11, INSP_Y + 125, INSP_W - 22, vs_hdr, AG_WARN);

    int diff_min = sc->off_min - rc->off_min;
    int dist_km = calc_great_circle_km(rc->lat_d10, rc->lon_d10, sc->lat_d10, sc->lon_d10);

    char diff_line[28];
    diff_line[0] = 0;
    str_append(diff_line, (int)sizeof(diff_line), "DIFF: ");
    if (diff_min == 0) {
        str_append(diff_line, (int)sizeof(diff_line), "0h 00m (SAME)");
    } else {
        int ad = ag_abs(diff_min);
        str_append(diff_line, (int)sizeof(diff_line), diff_min > 0 ? "+" : "-");
        str_append_int(diff_line, (int)sizeof(diff_line), ad / 60);
        str_append(diff_line, (int)sizeof(diff_line), "h ");
        str_append_2d(diff_line, (int)sizeof(diff_line), ad % 60);
        str_append(diff_line, (int)sizeof(diff_line), "m");
    }
    ag_text(INSP_X + 11, INSP_Y + 139, diff_line, AG_ACCENT);

    char dist_line[28];
    dist_line[0] = 0;
    str_append(dist_line, (int)sizeof(dist_line), "DIST: ");
    str_append_int(dist_line, (int)sizeof(dist_line), dist_km);
    str_append(dist_line, (int)sizeof(dist_line), " km");
    if (dist_km > 0) {
        int flt_h10 = (dist_km * 10 + 425) / 850; /* ~850 km/h cruise */
        str_append(dist_line, (int)sizeof(dist_line), " ~");
        str_append_int(dist_line, (int)sizeof(dist_line), flt_h10 / 10);
        str_append(dist_line, (int)sizeof(dist_line), ".");
        str_append_int(dist_line, (int)sizeof(dist_line), flt_h10 % 10);
        str_append(dist_line, (int)sizeof(dist_line), "h");
    }
    ag_text_clip(INSP_X + 11, INSP_Y + 153, INSP_W - 22, dist_line, 0xffffffu);

    /* 4. Solar & Time-Scrub Sliders */
    ag_text(INSP_X + 6, INSP_Y + 174, "SOLAR SCRUB", AG_TEXT);
    char decl_str[16];
    decl_str[0] = 0;
    str_append(decl_str, (int)sizeof(decl_str), "DEC ");
    str_append_deg10(decl_str, (int)sizeof(decl_str), decl_d10, 'N', 'S');
    ag_text(INSP_X + 99, INSP_Y + 174, decl_str, AG_WARN);

    char uh_val[12];
    uh_val[0] = 0;
    str_append_2d(uh_val, (int)sizeof(uh_val), utc_hour);
    str_append(uh_val, (int)sizeof(uh_val), ":");
    str_append_2d(uh_val, (int)sizeof(uh_val), utc_min);
    if (vw_slider(INSP_X + 6, INSP_Y + 186, INSP_W - 12, 17, "UTC HOUR", uh_val,
                  &utc_hour, 0, 23, AG_ACCENT, clicked, mx, my)) {
        anim_mode = 0;
        changed = 1;
    }

    char doy_lbl[14], doy_val[10];
    doy_lbl[0] = 0;
    str_append(doy_lbl, (int)sizeof(doy_lbl), "DAY ");
    str_append_int(doy_lbl, (int)sizeof(doy_lbl), day_of_year);
    fmt_doy(doy_val, (int)sizeof(doy_val), day_of_year);
    if (vw_slider(INSP_X + 6, INSP_Y + 207, INSP_W - 12, 17, doy_lbl, doy_val,
                  &day_of_year, 1, 365, AG_WARN, clicked, mx, my)) {
        changed = 1;
    }

    /* 4 Season Quick-Jump Presets */
    static const char *const s_names[4] = { "SPR", "SUM", "AUT", "WIN" };
    static const int s_doys[4] = { 80, 172, 265, 355 };
    for (int i = 0; i < 4; ++i) {
        int sx = INSP_X + 6 + i * 40;
        int active = ag_abs(day_of_year - s_doys[i]) <= 5;
        if (ag_button(sx, INSP_Y + 228, 37, 16, s_names[i], active, AG_ACCENT2,
                      clicked, mx, my)) {
            day_of_year = s_doys[i];
            changed = 1;
        }
    }

    /* 3 Display / Orbit Toggles */
    if (ag_button(INSP_X + 6, INSP_Y + 248, 50, 16, anim_mode ? "ORBIT" : "LIVE",
                  anim_mode, AG_OK, clicked, mx, my)) {
        anim_mode = !anim_mode;
        changed = 1;
    }
    if (ag_button(INSP_X + 59, INSP_Y + 248, 50, 16, "ARC", show_arc, AG_ACCENT,
                  clicked, mx, my)) {
        show_arc = !show_arc;
        changed = 1;
    }
    if (ag_button(INSP_X + 112, INSP_Y + 248, 51, 16, "GRID", show_grid, AG_ACCENT,
                  clicked, mx, my)) {
        show_grid = !show_grid;
        changed = 1;
    }

    /* 2 Action Buttons: RESET & SAVE BMP */
    if (ag_button(INSP_X + 6, INSP_Y + 268, 76, 18, "RESET", 0, AG_MUTED,
                  clicked, mx, my)) {
        sel_city = 0;
        ref_city = 0;
        utc_hour = 14;
        utc_min = 30;
        utc_sec = 0;
        day_of_year = 172;
        anim_mode = 0;
        show_arc = 1;
        show_grid = 1;
        show_lights = 1;
        probe_active = 0;
        set_toast("RESET TO SOLSTICE 14:30 UTC", 2400);
        changed = 1;
    }
    if (ag_button(INSP_X + 87, INSP_Y + 268, 76, 18, "SAVE BMP", 0, AG_OK,
                  clicked, mx, my)) {
        trigger_export();
        changed = 1;
    }

    /* Sub-Solar Coordinate Footer */
    char sub_line[32];
    sub_line[0] = 0;
    str_append(sub_line, (int)sizeof(sub_line), "SUBSOLAR ");
    str_append_deg10(sub_line, (int)sizeof(sub_line), decl_d10, 'N', 'S');
    str_append(sub_line, (int)sizeof(sub_line), " ");
    str_append_deg10(sub_line, (int)sizeof(sub_line), sub_lon_d10, 'E', 'W');
    ag_text_clip(INSP_X + 7, INSP_Y + 294, INSP_W - 14, sub_line, 0xfbbf24u);

    /* Status Bar */
    char left_stat[96];
    left_stat[0] = 0;
    if (show_toast) {
        ag_scpy(left_stat, toast_msg, (int)sizeof(left_stat));
    } else if (probe_active) {
        int solar_min = (utc_hour * 60 + utc_min + (probe_lon_d10 * 4) / 10 + 1440) % 1440;
        str_append(left_stat, (int)sizeof(left_stat), "PROBE ");
        str_append_deg10(left_stat, (int)sizeof(left_stat), probe_lat_d10, 'N', 'S');
        str_append(left_stat, (int)sizeof(left_stat), " ");
        str_append_deg10(left_stat, (int)sizeof(left_stat), probe_lon_d10, 'E', 'W');
        str_append(left_stat, (int)sizeof(left_stat), "  SOLAR ");
        str_append_2d(left_stat, (int)sizeof(left_stat), solar_min / 60);
        str_append(left_stat, (int)sizeof(left_stat), ":");
        str_append_2d(left_stat, (int)sizeof(left_stat), solar_min % 60);
    } else {
        ag_scpy(left_stat,
                "Click City/Sliders  -/=:Hr  [/]:Day  Space:Orbit  C:Ref  S:BMP  Q/Esc:Quit",
                (int)sizeof(left_stat));
    }

    char right_stat[24];
    right_stat[0] = 0;
    str_append(right_stat, (int)sizeof(right_stat), anim_mode ? "ORBIT " : "LIVE ");
    str_append(right_stat, (int)sizeof(right_stat), sc->code);
    str_append(right_stat, (int)sizeof(right_stat), "/");
    str_append(right_stat, (int)sizeof(right_stat), rc->code);
    ag_statusbar(left_stat, right_stat);

    return changed;
}

/* --- Buffer Allocation, CLI & Self-Test --- */

static int alloc_world_buffers(int open_canvas) {
    if (!wm) {
        wm = (WorldMem *)vibe_alloc((unsigned)sizeof(WorldMem));
        if (!wm) return -VIBE_ENOMEM;
    }
    if (open_canvas) {
        int rc = ag_init();
        if (rc < 0) return rc;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }
    bake_world_map();
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeWorld - World Map, Solar Terminator & 12-City World Clock (640x360)\n"
        "Usage: vibeworld [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify UTC offset math for all 12 cities, render Day/Night\n"
        "               terminator map to /home/user/vibeworld-test.bmp, exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  Click map/cards  Select one of 12 world cities (or probe lat/lon)\n"
        "  UTC / Day bars   Scrub UTC hour (0..23) & Day of Year (1..365)\n"
        "  1-9, 0 / Tab     Select city / cycle cities\n"
        "  - / =            Scrub UTC hour -1h / +1h\n"
        "  [ / ]            Scrub Day of Year -15d / +15d\n"
        "  Space            Toggle fast Solar Orbit animation vs Live clock\n"
        "  c                Set selected city as comparison Reference city\n"
        "  a / g / l        Toggle Geodesic Arc / Graticule / City Lights\n"
        "  s                Export world map BMP (/home/user/vibeworld.bmp)\n"
        "  r                Reset to Summer Solstice 14:30 UTC\n"
        "  q / Esc          Quit cleanly\n"
    );
}

static int verify_city_utc_math(void) {
    /* Verify exact UTC offset & rollover math across all 12 cities at 3 UTC instants */
    static const int test_h[3]   = {  0, 14, 21 };
    static const int test_m[3]   = { 15, 30, 45 };
    static const int test_doy[3] = {  1, 172, 365 };

    /* Expected (hour, min, day_shift) at 14:30 UTC (index 1) for all 12 cities */
    static const int exp_h_1430[NUM_CITIES] = {  9,  6, 14, 15, 16, 18, 20, 22, 23,  0, 11,  5 };
    static const int exp_m_1430[NUM_CITIES] = { 30, 30, 30, 30, 30, 30,  0, 30, 30, 30, 30, 30 };
    static const int exp_s_1430[NUM_CITIES] = {  0,  0,  0,  0,  0,  0,  0,  0,  0,  1,  0,  0 };

    for (int i = 0; i < NUM_CITIES; ++i) {
        LocalTime lt;
        compute_local_time(14, 30, 0, 172, g_cities[i].off_min, &lt);
        if (lt.hour != exp_h_1430[i] || lt.min != exp_m_1430[i] ||
            lt.day_shift != exp_s_1430[i]) {
            return 0;
        }
        /* General inverse consistency check across day & year boundaries */
        for (int t = 0; t < 3; ++t) {
            compute_local_time(test_h[t], test_m[t], 0, test_doy[t], g_cities[i].off_min, &lt);
            if (lt.hour < 0 || lt.hour > 23 || lt.min < 0 || lt.min > 59 ||
                lt.local_doy < 1 || lt.local_doy > 365) {
                return 0;
            }
            int local_total = lt.hour * 60 + lt.min + lt.day_shift * 1440;
            int expected_total = test_h[t] * 60 + test_m[t] + g_cities[i].off_min;
            if (local_total != expected_total) return 0;
        }
    }

    /* Verify Mumbai half-hour rollover at 21:45 UTC on DOY 365 -> 03:15 JAN 01 (+1d) */
    LocalTime mumbai_nye;
    compute_local_time(21, 45, 0, 365, g_cities[6].off_min, &mumbai_nye);
    if (mumbai_nye.hour != 3 || mumbai_nye.min != 15 ||
        mumbai_nye.day_shift != 1 || mumbai_nye.local_doy != 1) {
        return 0;
    }

    /* Verify Anchorage -9h backward year rollover at 00:15 UTC on DOY 1 -> 15:15 DEC 31 (-1d) */
    LocalTime anc_nyd;
    compute_local_time(0, 15, 0, 1, g_cities[11].off_min, &anc_nyd);
    if (anc_nyd.hour != 15 || anc_nyd.min != 15 ||
        anc_nyd.day_shift != -1 || anc_nyd.local_doy != 365) {
        return 0;
    }

    /* Verify great-circle distances (km) */
    int d_self = calc_great_circle_km(g_cities[0].lat_d10, g_cities[0].lon_d10,
                                      g_cities[0].lat_d10, g_cities[0].lon_d10);
    int d_ny_lon = calc_great_circle_km(g_cities[0].lat_d10, g_cities[0].lon_d10,
                                        g_cities[2].lat_d10, g_cities[2].lon_d10);
    int d_ny_tyo = calc_great_circle_km(g_cities[0].lat_d10, g_cities[0].lon_d10,
                                        g_cities[8].lat_d10, g_cities[8].lon_d10);
    int d_ny_syd = calc_great_circle_km(g_cities[0].lat_d10, g_cities[0].lon_d10,
                                        g_cities[9].lat_d10, g_cities[9].lon_d10);
    if (d_self != 0) return 0;
    if (d_ny_lon < 5400 || d_ny_lon > 5750) return 0;
    if (d_ny_tyo < 10650 || d_ny_tyo > 11050) return 0;
    if (d_ny_syd < 15800 || d_ny_syd > 16200) return 0;

    /* Verify seasonal axial-tilt solar declination */
    int decl_spr = calc_solar_decl_d10(80);
    int decl_sum = calc_solar_decl_d10(172);
    int decl_win = calc_solar_decl_d10(355);
    if (ag_abs(decl_spr) > 15) return 0;
    if (decl_sum < 225 || decl_sum > 240) return 0;
    if (decl_win > -225 || decl_win < -240) return 0;

    return 1;
}

static int run_self_test(void) {
    if (!verify_city_utc_math()) {
        vibe_print("vibeworld: FAIL utc/geo math\n");
        return 1;
    }
    if (alloc_world_buffers(0) < 0) {
        vibe_print("vibeworld: FAIL alloc\n");
        return 1;
    }

    /* Render iconic Summer Solstice 14:30:20 UTC frame with NY -> Tokyo geodesic arc */
    ref_city = 0; /* New York */
    sel_city = 8; /* Tokyo */
    utc_hour = 14;
    utc_min = 30;
    utc_sec = 20;
    day_of_year = 172;
    show_arc = 1;
    show_grid = 1;
    show_lights = 1;
    render_and_handle_ui(0, 0, 0);

    /* Verify real Day/Night contrast on rendered map */
    int day_px = 0, night_px = 0;
    for (int y = 0; y < MAP_H; y += 2) {
        for (int x = 0; x < MAP_W; x += 2) {
            unsigned px = ag_getpx(MAP_X + x, MAP_Y + y);
            int lum = (int)((px >> 16) & 255u) +
                      (int)((px >> 8) & 255u) +
                      (int)(px & 255u);
            if (lum >= 240) ++day_px;
            if (lum <= 95) ++night_px;
        }
    }
    if (day_px < 1000 || night_px < 1000) {
        vibe_print("vibeworld: FAIL terminator contrast\n");
        return 1;
    }

    const char *out_path = "/home/user/vibeworld-test.bmp";
    long rc = export_map_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibeworld: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibeworld: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibeworld: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibeworld: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_world_buffers(1) < 0) {
        vibe_print("vibeworld: unable to open 640x360 canvas\n");
        return 1;
    }

    /* Default showcase: New York ref, Tokyo selected, Summer Solstice 14:30:20 UTC */
    ref_city = 0;
    sel_city = 8;
    utc_hour = 14;
    utc_min = 30;
    utc_sec = 20;
    day_of_year = 172;

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;
    int sec_accum_ms = 0;

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k >= '1' && k <= '9') {
                sel_city = (int)(k - '1');
                probe_active = 0;
                dirty = 1;
            } else if (k == '0') {
                sel_city = 9;
                probe_active = 0;
                dirty = 1;
            } else if (k == '\t' || k == 'n' || k == 'N') {
                sel_city = (sel_city + 1) % NUM_CITIES;
                probe_active = 0;
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                sel_city = (sel_city + NUM_CITIES - 1) % NUM_CITIES;
                probe_active = 0;
                dirty = 1;
            } else if (k == '-' || k == '_') {
                utc_hour = (utc_hour + 23) % 24;
                anim_mode = 0;
                dirty = 1;
            } else if (k == '=' || k == '+') {
                utc_hour = (utc_hour + 1) % 24;
                anim_mode = 0;
                dirty = 1;
            } else if (k == '[') {
                day_of_year -= 15;
                if (day_of_year < 1) day_of_year += 365;
                dirty = 1;
            } else if (k == ']') {
                day_of_year += 15;
                if (day_of_year > 365) day_of_year -= 365;
                dirty = 1;
            } else if (k == ' ') {
                anim_mode = !anim_mode;
                dirty = 1;
            } else if (k == 'c' || k == 'C') {
                ref_city = sel_city;
                dirty = 1;
            } else if (k == 'a' || k == 'A') {
                show_arc = !show_arc;
                dirty = 1;
            } else if (k == 'g' || k == 'G') {
                show_grid = !show_grid;
                dirty = 1;
            } else if (k == 'l' || k == 'L') {
                show_lights = !show_lights;
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                trigger_export();
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                sel_city = 0;
                ref_city = 0;
                utc_hour = 14;
                utc_min = 30;
                utc_sec = 0;
                day_of_year = 172;
                anim_mode = 0;
                show_arc = 1;
                show_grid = 1;
                show_lights = 1;
                probe_active = 0;
                set_toast("RESET TO SOLSTICE 14:30 UTC", 2400);
                dirty = 1;
            }
        }
        if (!running) break;

        /* Poll mouse clicks */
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

        /* Advance live clock or fast solar orbit */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 33;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 0 || dt > 1000) dt = 33;

        if (anim_mode) {
            /* Smooth fast solar sweep (~15 minutes every 50 ms) */
            sec_accum_ms += dt;
            if (sec_accum_ms >= 45) {
                int step_min = (sec_accum_ms / 45) * 12;
                sec_accum_ms %= 45;
                int total = utc_hour * 60 + utc_min + step_min;
                while (total >= 1440) {
                    total -= 1440;
                    day_of_year = (day_of_year % 365) + 1;
                }
                utc_hour = total / 60;
                utc_min = total % 60;
                dirty = 1;
            }
        } else {
            sec_accum_ms += dt;
            if (sec_accum_ms >= 1000) {
                int add_s = sec_accum_ms / 1000;
                sec_accum_ms %= 1000;
                int tot_s = utc_hour * 3600 + utc_min * 60 + utc_sec + add_s;
                while (tot_s >= 86400) {
                    tot_s -= 86400;
                    day_of_year = (day_of_year % 365) + 1;
                }
                utc_hour = tot_s / 3600;
                utc_min = (tot_s % 3600) / 60;
                utc_sec = tot_s % 60;
                dirty = 1;
            }
        }

        /* Expire status toast cleanly */
        if (toast_msg[0] != 0 && (int)((unsigned)now - toast_until) >= 0) {
            toast_msg[0] = 0;
            dirty = 1;
        }

        if (dirty) {
            if (render_and_handle_ui(clicked, mx, my)) {
                /* Re-render immediately so map/clock reflect button/slider/city click */
                render_and_handle_ui(0, 0, 0);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(anim_mode ? 20u : 33u);
    }

    return 0;
}
