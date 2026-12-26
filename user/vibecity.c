/* VibeCity - Isometric Miniature City Builder & Economy Simulation Game
 * Native x86-64 ELF64 graphical application for VibeOS (640x360, pure integer math).
 * Freestanding C99, zero host libc; uses art_gfx.h and vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Geometry & Layout Constants (640x360) --- */
#define MAP_N      12
#define MAP_TILES  (MAP_N * MAP_N)

#define VIEW_X     6
#define VIEW_Y     28
#define VIEW_W     456
#define VIEW_H     310

#define PANEL_X    468
#define PANEL_Y    28
#define PANEL_W    166
#define PANEL_H    310

/* Isometric tile half-dimensions (exact 2:1 pixel ratio: 36x18 diamond) */
#define ISO_HW     18
#define ISO_HH     9
#define ORIGIN_X   (VIEW_X + VIEW_W / 2)   /* 234 */
#define ORIGIN_Y   (VIEW_Y + 62)           /* 90  */

#define MAX_CARS   10
#define MAX_POPUPS 8

/* --- Tile & Tool Definitions --- */
enum TileType {
    TILE_GRASS  = 0,
    TILE_WATER  = 1,
    TILE_ROAD   = 2,
    TILE_BRIDGE = 3,
    TILE_HOUSE  = 4,
    TILE_TOWER  = 5,
    TILE_SHOP   = 6,
    TILE_SOLAR  = 7,
    TILE_PARK   = 8,
    TILE_COUNT  = 9
};

enum ToolType {
    TOOL_ROAD     = 0,
    TOOL_HOUSE    = 1,
    TOOL_TOWER    = 2,
    TOOL_SHOP     = 3,
    TOOL_SOLAR    = 4,
    TOOL_PARK     = 5,
    TOOL_BULLDOZE = 6,
    TOOL_COUNT    = 7
};

enum LightMode {
    LIGHT_AUTO  = 0,
    LIGHT_DAY   = 1,
    LIGHT_NIGHT = 2
};

typedef struct {
    const char *name;
    const char *stat;
    int cost;
    int tile_type;
    unsigned swatch;
} ToolInfo;

static const ToolInfo g_tools[TOOL_COUNT] = {
    { "Road",   "Link",  10,  TILE_ROAD,  0x606b7cu },
    { "House",  "+12P",  40,  TILE_HOUSE, 0xe88b5cu },
    { "Tower",  "+45P",  120, TILE_TOWER, 0x58a8e8u },
    { "Shop",   "+$15",  80,  TILE_SHOP,  0xf59e0bu },
    { "Solar",  "+15W",  100, TILE_SOLAR, 0x2a76e0u },
    { "Park",   "+Hap",  30,  TILE_PARK,  0x36c462u },
    { "Doze",   "Clr",   5,   TILE_GRASS, 0xef4444u }
};

static const char *const g_tile_names[TILE_COUNT] = {
    "GRASS", "RIVER", "ROAD", "BRIDGE",
    "HOUSE", "TOWER", "SHOP", "SOLAR", "PARK"
};

static const char g_tile_chars[TILE_COUNT] = {
    '.', 'W', 'R', 'B', 'H', 'T', 'C', 'S', 'P'
};

/* --- Simulation State Structures --- */
typedef struct {
    unsigned char tiles[MAP_N][MAP_N];
    int funds;
    int population;
    int pop_cap;
    int power_supply;
    int power_demand;
    int happiness;
    int day;
    int last_net;
    int last_shop_rev;
    int last_tax_rev;
    int last_upkeep;
    int light_mode;
    int tod_phase; /* 0..3599 (tenths of a degree along day/night cycle) */
} CityState;

typedef struct {
    int active;
    int gx, gy;
    int nx, ny;
    int dir;    /* 0:N(gy-1), 1:E(gx+1), 2:S(gy+1), 3:W(gx-1) */
    int prog;   /* 0..255 fixed-point along segment */
    int speed;  /* prog units per 100ms */
    unsigned color;
} Car;

typedef struct {
    int active;
    int x, y;
    int ttl;    /* remaining ms */
    unsigned color;
    char text[18];
} Popup;

static CityState g_city;
static Car g_cars[MAX_CARS];
static Popup g_popups[MAX_POPUPS];

static int g_tool = TOOL_HOUSE;
static int g_cur_x = 5;
static int g_cur_y = 4;
static int g_paused = 0;
static int g_speed = 1; /* 1 or 2 */
static unsigned g_anim_ms = 0;
static unsigned g_rng_state = 0x51a7c171u;

static char g_toast[64];
static unsigned g_toast_color = AG_ACCENT;
static int g_toast_ttl = 0;
static char g_cur_save_path[64] = "/home/user/city.map";

/* --- Deterministic PRNG & Integer Helpers --- */
static unsigned vc_rand(void) {
    unsigned x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x ? x : 0x13579bdfu;
    return g_rng_state;
}

static unsigned tile_hash(int gx, int gy) {
    unsigned h = (unsigned)(gx * 73 + gy * 151 + 29);
    h ^= h >> 4;
    h *= 2654435761u;
    return h >> 16;
}

static int floor_div(int a, int b) {
    return a >= 0 ? (a / b) : -(((-a) + b - 1) / b);
}

static void vc_copy_city(CityState *dst, const CityState *src) {
    vu_memcpy(dst, src, sizeof(CityState));
}

/* --- Freestanding String Formatting --- */
static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void str_cat_signed(char *dst, int cap, long v) {
    if (v >= 0) str_cat(dst, cap, "+");
    str_cat_int(dst, cap, v);
}

static void set_toast(const char *msg, unsigned color, int ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_color = color;
    g_toast_ttl = ms;
}

/* --- Isometric Math (Exact Forward & Inverse Picking) --- */
static void iso_tile_center(int gx, int gy, int *cx, int *cy) {
    *cx = ORIGIN_X + (gx - gy) * ISO_HW;
    *cy = ORIGIN_Y + (gx + gy + 1) * ISO_HH;
}

/* Exact integer inverse isometric hit-test for 36x18 diamond tiles. */
static int iso_pick(int sx, int sy, int *gx_out, int *gy_out) {
    int dx = sx - ORIGIN_X;
    int dy = sy - ORIGIN_Y;
    int denom = 2 * ISO_HW; /* 36 */
    int num_u = 2 * dy + dx;
    int num_v = 2 * dy - dx;
    int gx = floor_div(num_u, denom);
    int gy = floor_div(num_v, denom);
    if (gx < 0 || gx >= MAP_N || gy < 0 || gy >= MAP_N) return 0;
    if (gx_out) *gx_out = gx;
    if (gy_out) *gy_out = gy;
    return 1;
}

/* --- Tile Queries --- */
static int in_bounds(int gx, int gy) {
    return gx >= 0 && gx < MAP_N && gy >= 0 && gy < MAP_N;
}

static int is_road_like(unsigned char t) {
    return t == TILE_ROAD || t == TILE_BRIDGE;
}

static int is_water_like(int t) {
    return t == TILE_WATER || t == TILE_BRIDGE;
}

static int tile_at(const CityState *c, int gx, int gy) {
    if (!in_bounds(gx, gy)) return -1;
    return (int)c->tiles[gy][gx];
}

static int has_road_neighbor(const CityState *c, int gx, int gy) {
    static const int dx[4] = { 0, 1, 0, -1 };
    static const int dy[4] = { -1, 0, 1, 0 };
    for (int d = 0; d < 4; ++d) {
        int t = tile_at(c, gx + dx[d], gy + dy[d]);
        if (t >= 0 && is_road_like((unsigned char)t)) return 1;
    }
    return 0;
}

/* --- Floating Popups --- */
static void clear_popups(void) {
    for (int i = 0; i < MAX_POPUPS; ++i) g_popups[i].active = 0;
}

static void spawn_popup(int gx, int gy, const char *text, unsigned color) {
    int slot = 0;
    int min_ttl = 100000;
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (!g_popups[i].active) { slot = i; break; }
        if (g_popups[i].ttl < min_ttl) { min_ttl = g_popups[i].ttl; slot = i; }
    }
    int cx, cy;
    iso_tile_center(gx, gy, &cx, &cy);
    g_popups[slot].active = 1;
    g_popups[slot].x = cx - (ag_slen(text) * 3);
    g_popups[slot].y = cy - 16;
    g_popups[slot].ttl = 950;
    g_popups[slot].color = color;
    ag_scpy(g_popups[slot].text, text, (int)sizeof(g_popups[slot].text));
}

static void update_popups(int dt_ms) {
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (!g_popups[i].active) continue;
        g_popups[i].ttl -= dt_ms;
        if (g_popups[i].ttl <= 0) g_popups[i].active = 0;
    }
}

/* --- Economy & Simulation Engine --- */
static void recompute_metrics(CityState *c) {
    int n_house = 0, n_tower = 0, n_shop = 0, n_solar = 0, n_park = 0;
    for (int y = 0; y < MAP_N; ++y) {
        for (int x = 0; x < MAP_N; ++x) {
            unsigned char t = c->tiles[y][x];
            if (t == TILE_HOUSE) ++n_house;
            else if (t == TILE_TOWER) ++n_tower;
            else if (t == TILE_SHOP) ++n_shop;
            else if (t == TILE_SOLAR) ++n_solar;
            else if (t == TILE_PARK) ++n_park;
        }
    }
    c->pop_cap = n_house * 12 + n_tower * 45;
    c->power_supply = n_solar * 15;
    c->power_demand = n_house * 2 + n_tower * 6 + n_shop * 3;

    int power_eff = 100;
    if (c->power_demand > 0 && c->power_supply < c->power_demand) {
        power_eff = (c->power_supply * 100) / c->power_demand;
    }

    int shop_rev = 0;
    if (n_shop > 0) {
        int need_pop = n_shop * 15;
        int cust_pct = 25 + (c->population * 75) / (need_pop > 0 ? need_pop : 1);
        if (cust_pct > 100) cust_pct = 100;
        shop_rev = (n_shop * 15 * power_eff * cust_pct) / 10000;
    }
    int tax_rev = (c->population * (50 + c->happiness / 2)) / 300;
    int upkeep = n_solar * 2 + n_park * 1;
    c->last_shop_rev = shop_rev;
    c->last_tax_rev = tax_rev;
    c->last_upkeep = upkeep;
    c->last_net = shop_rev + tax_rev - upkeep;
}

static void step_economy_tick(CityState *c) {
    int n_house = 0, n_tower = 0, n_shop = 0, n_solar = 0, n_park = 0, n_road = 0;
    int connected_bldg = 0, total_bldg = 0;

    for (int y = 0; y < MAP_N; ++y) {
        for (int x = 0; x < MAP_N; ++x) {
            unsigned char t = c->tiles[y][x];
            if (t == TILE_HOUSE) {
                ++n_house; ++total_bldg;
                if (has_road_neighbor(c, x, y)) ++connected_bldg;
            } else if (t == TILE_TOWER) {
                ++n_tower; ++total_bldg;
                if (has_road_neighbor(c, x, y)) ++connected_bldg;
            } else if (t == TILE_SHOP) {
                ++n_shop; ++total_bldg;
                if (has_road_neighbor(c, x, y)) ++connected_bldg;
            } else if (t == TILE_SOLAR) {
                ++n_solar;
            } else if (t == TILE_PARK) {
                ++n_park;
            } else if (is_road_like(t)) {
                ++n_road;
            }
        }
    }

    c->pop_cap = n_house * 12 + n_tower * 45;
    c->power_supply = n_solar * 15;
    c->power_demand = n_house * 2 + n_tower * 6 + n_shop * 3;

    int power_eff = 100;
    if (c->power_demand > 0 && c->power_supply < c->power_demand) {
        power_eff = (c->power_supply * 100) / c->power_demand;
    }

    /* Happiness model (0..100%) */
    int target_hap = 58;
    target_hap += ag_min(26, n_park * 7);
    if (n_park > 0 && n_park * 3 >= n_house + n_tower) target_hap += 4;
    if (c->power_supply >= c->power_demand && n_solar > 0) target_hap += 8;
    else if (c->power_demand > c->power_supply) target_hap -= (100 - power_eff) / 2;
    target_hap += ag_min(10, n_shop * 3);
    if (total_bldg > 0 && connected_bldg * 2 >= total_bldg && n_road >= 4) target_hap += 4;
    target_hap = ag_clamp(target_hap, 5, 100);

    int dh = ag_clamp(target_hap - c->happiness, -6, 6);
    c->happiness = ag_clamp(c->happiness + dh, 0, 100);

    /* Population growth toward housing capacity weighted by power & happiness */
    int target_pop = 0;
    if (c->pop_cap > 0) {
        int hap_mult = (c->happiness >= 75) ? 100 : (45 + (c->happiness * 55) / 75);
        target_pop = (c->pop_cap * power_eff * hap_mult) / 10000;
    }
    if (c->population < target_pop) {
        int delta = (target_pop - c->population + 4) / 5;
        if (delta < 1) delta = 1;
        if (delta > 14) delta = 14;
        c->population = ag_min(target_pop, c->population + delta);
    } else if (c->population > target_pop) {
        int delta = (c->population - target_pop + 4) / 5;
        if (delta < 1) delta = 1;
        if (delta > 14) delta = 14;
        c->population = ag_max(target_pop, c->population - delta);
    }

    /* Revenue & upkeep */
    int shop_rev = 0;
    if (n_shop > 0) {
        int need_pop = n_shop * 15;
        int cust_pct = 25 + (c->population * 75) / (need_pop > 0 ? need_pop : 1);
        if (cust_pct > 100) cust_pct = 100;
        shop_rev = (n_shop * 15 * power_eff * cust_pct) / 10000;
    }
    int tax_rev = (c->population * (50 + c->happiness / 2)) / 300;
    int upkeep = n_solar * 2 + n_park * 1;
    int net = shop_rev + tax_rev - upkeep;

    c->last_shop_rev = shop_rev;
    c->last_tax_rev = tax_rev;
    c->last_upkeep = upkeep;
    c->last_net = net;
    c->funds = ag_clamp(c->funds + net, 0, 999999);
    c->day += 1;
}

/* --- Animated Miniature Vehicles on Road Tiles --- */
static const int g_dir_dx[4] = { 0, 1, 0, -1 };
static const int g_dir_dy[4] = { -1, 0, 1, 0 };

static const unsigned g_car_palette[6] = {
    0xe84a4au, /* Ruby coupe */
    0xf5c832u, /* City taxi */
    0x3ea4f5u, /* Sky sedan */
    0xeef3fau, /* White van */
    0x38d48eu, /* Mint compact */
    0xf97316u  /* Sunset hatchback */
};

static int pick_next_road_dir(const CityState *c, int gx, int gy, int cur_dir) {
    int choices[4];
    int n_choices = 0;
    int rev = (cur_dir + 2) & 3;
    int rev_ok = 0;

    for (int d = 0; d < 4; ++d) {
        int t = tile_at(c, gx + g_dir_dx[d], gy + g_dir_dy[d]);
        if (t >= 0 && is_road_like((unsigned char)t)) {
            if (d == rev) rev_ok = 1;
            else choices[n_choices++] = d;
        }
    }
    if (n_choices > 0) {
        /* Slightly favor going straight if straight is available */
        for (int i = 0; i < n_choices; ++i) {
            if (choices[i] == cur_dir && (vc_rand() & 3u) != 0u) return cur_dir;
        }
        return choices[vc_rand() % (unsigned)n_choices];
    }
    if (rev_ok) return rev;
    return -1;
}

static int spawn_car_on_road(const CityState *c, Car *car, int idx) {
    int rx[MAP_TILES], ry[MAP_TILES];
    int n_roads = 0;
    for (int y = 0; y < MAP_N; ++y) {
        for (int x = 0; x < MAP_N; ++x) {
            if (is_road_like(c->tiles[y][x])) {
                rx[n_roads] = x;
                ry[n_roads] = y;
                ++n_roads;
            }
        }
    }
    if (n_roads == 0) {
        car->active = 0;
        return 0;
    }
    int pick = (int)((vc_rand() + (unsigned)idx * 5u) % (unsigned)n_roads);
    car->gx = rx[pick];
    car->gy = ry[pick];
    int d = pick_next_road_dir(c, car->gx, car->gy, (int)(vc_rand() & 3u));
    if (d < 0) {
        car->nx = car->gx;
        car->ny = car->gy;
        car->dir = 1;
    } else {
        car->dir = d;
        car->nx = car->gx + g_dir_dx[d];
        car->ny = car->gy + g_dir_dy[d];
    }
    car->prog = (int)((vc_rand() + (unsigned)idx * 37u) & 255u);
    car->speed = 24 + (int)(vc_rand() % 14u);
    car->color = g_car_palette[(unsigned)idx % 6u];
    car->active = 1;
    return 1;
}

static void init_vehicles(const CityState *c) {
    int n_roads = 0;
    for (int y = 0; y < MAP_N; ++y)
        for (int x = 0; x < MAP_N; ++x)
            if (is_road_like(c->tiles[y][x])) ++n_roads;

    int want = n_roads > 0 ? ag_min(MAX_CARS, ag_max(2, n_roads / 3)) : 0;
    for (int i = 0; i < MAX_CARS; ++i) {
        if (i < want) spawn_car_on_road(c, &g_cars[i], i);
        else g_cars[i].active = 0;
    }
}

static void update_vehicles(const CityState *c, int dt_ms) {
    int n_roads = 0;
    for (int y = 0; y < MAP_N; ++y)
        for (int x = 0; x < MAP_N; ++x)
            if (is_road_like(c->tiles[y][x])) ++n_roads;

    int want = n_roads > 0 ? ag_min(MAX_CARS, ag_max(2, n_roads / 3)) : 0;
    int active_cnt = 0;

    for (int i = 0; i < MAX_CARS; ++i) {
        Car *car = &g_cars[i];
        if (!car->active) continue;
        int t0 = tile_at(c, car->gx, car->gy);
        int t1 = tile_at(c, car->nx, car->ny);
        if (t0 < 0 || !is_road_like((unsigned char)t0)) {
            if (!spawn_car_on_road(c, car, i)) continue;
        } else if (t1 < 0 || !is_road_like((unsigned char)t1)) {
            int nd = pick_next_road_dir(c, car->gx, car->gy, car->dir);
            if (nd < 0) { car->nx = car->gx; car->ny = car->gy; }
            else {
                car->dir = nd;
                car->nx = car->gx + g_dir_dx[nd];
                car->ny = car->gy + g_dir_dy[nd];
                car->prog = 0;
            }
        }
        ++active_cnt;
        if (car->gx == car->nx && car->gy == car->ny) {
            int nd = pick_next_road_dir(c, car->gx, car->gy, car->dir);
            if (nd >= 0) {
                car->dir = nd;
                car->nx = car->gx + g_dir_dx[nd];
                car->ny = car->gy + g_dir_dy[nd];
                car->prog = 0;
            }
            continue;
        }
        int step = (car->speed * dt_ms) / 100;
        if (step < 1) step = 1;
        car->prog += step;
        if (car->prog >= 256) {
            car->prog -= 256;
            car->gx = car->nx;
            car->gy = car->ny;
            int nd = pick_next_road_dir(c, car->gx, car->gy, car->dir);
            if (nd < 0) {
                car->nx = car->gx;
                car->ny = car->gy;
                car->prog = 0;
            } else {
                car->dir = nd;
                car->nx = car->gx + g_dir_dx[nd];
                car->ny = car->gy + g_dir_dy[nd];
            }
        }
    }

    if (active_cnt < want) {
        for (int i = 0; i < MAX_CARS && active_cnt < want; ++i) {
            if (!g_cars[i].active) {
                if (spawn_car_on_road(c, &g_cars[i], i)) ++active_cnt;
            }
        }
    }
}

/* --- Presets: Starter Riverside Town & Fresh Sandbox --- */
static void load_starter_town(CityState *c) {
    static const char *const starter_rows[MAP_N] = {
        "........WW..",
        ".S......WW..",
        ".SRRRRR.W...",
        "..RHHPR.W...",
        "..RHCHR.W...",
        "..RPRRRRBRH.",
        "..RCRT..WR..",
        "..RRR..WW...",
        "...H...WW...",
        ".......W....",
        "......WW....",
        "......WW...."
    };

    vu_memset(c, 0, sizeof(CityState));
    for (int y = 0; y < MAP_N; ++y) {
        for (int x = 0; x < MAP_N; ++x) {
            char ch = starter_rows[y][x];
            unsigned char t = TILE_GRASS;
            for (int k = 0; k < TILE_COUNT; ++k) {
                if (g_tile_chars[k] == ch) { t = (unsigned char)k; break; }
            }
            c->tiles[y][x] = t;
        }
    }
    c->funds = 450;
    c->population = 45;
    c->happiness = 78;
    c->day = 1;
    c->light_mode = LIGHT_AUTO;
    c->tod_phase = 480; /* Crisp sunny morning */
    recompute_metrics(c);
    clear_popups();
    init_vehicles(c);
}

static void load_sandbox_map(CityState *c) {
    static const char *const river_rows[MAP_N] = {
        "........WW..",
        "........WW..",
        "........W...",
        "........W...",
        "........W...",
        "........W...",
        "........W...",
        ".......WW...",
        ".......WW...",
        ".......W....",
        "......WW....",
        "......WW...."
    };

    vu_memset(c, 0, sizeof(CityState));
    for (int y = 0; y < MAP_N; ++y) {
        for (int x = 0; x < MAP_N; ++x) {
            c->tiles[y][x] = (river_rows[y][x] == 'W') ? TILE_WATER : TILE_GRASS;
        }
    }
    c->funds = 800;
    c->population = 0;
    c->happiness = 72;
    c->day = 1;
    c->light_mode = LIGHT_AUTO;
    c->tod_phase = 480;
    recompute_metrics(c);
    clear_popups();
    init_vehicles(c);
}

/* --- Building & Bulldozing Action --- */
static int apply_tool(CityState *c, int gx, int gy, int tool, int with_fx) {
    if (!in_bounds(gx, gy) || tool < 0 || tool >= TOOL_COUNT) return 0;
    unsigned char cur = c->tiles[gy][gx];
    const ToolInfo *ti = &g_tools[tool];
    int cost = ti->cost;

    if (tool == TOOL_BULLDOZE) {
        if (cur == TILE_GRASS || cur == TILE_WATER) {
            if (with_fx) set_toast("NOTHING TO BULLDOZE", AG_MUTED, 1600);
            return 0;
        }
        if (c->funds < cost) {
            if (with_fx) set_toast("NEED $5 TO BULLDOZE", AG_DANGER, 1800);
            return 0;
        }
        c->funds -= cost;
        c->tiles[gy][gx] = (cur == TILE_BRIDGE) ? TILE_WATER : TILE_GRASS;
        recompute_metrics(c);
        if (c->population > c->pop_cap) c->population = c->pop_cap;
        if (with_fx) {
            spawn_popup(gx, gy, "-$5", AG_DANGER);
            set_toast("CLEARED TILE (-$5)", AG_WARN, 1600);
        }
        return 1;
    }

    int target_tile = ti->tile_type;
    if (cur == TILE_WATER) {
        if (tool == TOOL_ROAD) {
            target_tile = TILE_BRIDGE;
        } else {
            if (with_fx) set_toast("CANNOT BUILD ON RIVER (ROAD=BRIDGE)", AG_WARN, 2000);
            return 0;
        }
    } else if (cur == (unsigned char)target_tile) {
        if (with_fx) set_toast("ALREADY BUILT HERE", AG_MUTED, 1400);
        return 0;
    } else if (cur != TILE_GRASS) {
        if (with_fx) set_toast("BULLDOZE (7) EXISTING TILE FIRST", AG_WARN, 1800);
        return 0;
    }

    if (c->funds < cost) {
        if (with_fx) {
            char msg[40];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "NEED $");
            str_cat_int(msg, (int)sizeof(msg), cost);
            str_cat(msg, (int)sizeof(msg), " FOR ");
            str_cat(msg, (int)sizeof(msg), ti->name);
            set_toast(msg, AG_DANGER, 1800);
        }
        return 0;
    }

    c->funds -= cost;
    c->tiles[gy][gx] = (unsigned char)target_tile;
    recompute_metrics(c);

    if (with_fx) {
        char pop_txt[16];
        pop_txt[0] = 0;
        str_cat(pop_txt, (int)sizeof(pop_txt), "-$");
        str_cat_int(pop_txt, (int)sizeof(pop_txt), cost);
        spawn_popup(gx, gy, pop_txt, AG_ACCENT);

        char msg[48];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "BUILT ");
        str_cat(msg, (int)sizeof(msg), g_tile_names[target_tile]);
        str_cat(msg, (int)sizeof(msg), " (-$");
        str_cat_int(msg, (int)sizeof(msg), cost);
        str_cat(msg, (int)sizeof(msg), ")");
        set_toast(msg, AG_OK, 1800);
    }
    return 1;
}

/* --- Map File Serialization & Deserialization (/home/user/city.map) --- */
static int serialize_city(const CityState *c, char *buf, int cap) {
    if (!buf || cap < 256) return -1;
    buf[0] = 0;
    str_cat(buf, cap, "VIBECITY 1\n");
    str_cat(buf, cap, "FUNDS ");   str_cat_int(buf, cap, c->funds);      str_cat(buf, cap, "\n");
    str_cat(buf, cap, "POP ");     str_cat_int(buf, cap, c->population); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "HAPPY ");   str_cat_int(buf, cap, c->happiness);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "DAY ");     str_cat_int(buf, cap, c->day);        str_cat(buf, cap, "\n");
    str_cat(buf, cap, "LIGHT ");   str_cat_int(buf, cap, c->light_mode); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "TOD ");     str_cat_int(buf, cap, c->tod_phase);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "GRID 12 12\n");
    for (int y = 0; y < MAP_N; ++y) {
        char row[MAP_N + 2];
        for (int x = 0; x < MAP_N; ++x) {
            unsigned char t = c->tiles[y][x];
            row[x] = (t < TILE_COUNT) ? g_tile_chars[t] : '.';
        }
        row[MAP_N] = '\n';
        row[MAP_N + 1] = 0;
        str_cat(buf, cap, row);
    }
    str_cat(buf, cap, "END\n");
    return ag_slen(buf);
}

static int parse_line_int(const char *s, int *out) {
    if (!s || !*s) return 0;
    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    if (*s < '0' || *s > '9') return 0;
    long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        if (v > 10000000L) v = 10000000L;
        ++s;
    }
    *out = neg ? -(int)v : (int)v;
    return 1;
}

static int deserialize_city(CityState *out_city, const char *buf, int len) {
    if (!out_city || !buf || len < 40) return 0;
    CityState tmp;
    vu_memset(&tmp, 0, sizeof(CityState));
    tmp.funds = 450;
    tmp.happiness = 75;
    tmp.day = 1;
    tmp.tod_phase = 480;

    int pos = 0;
    int got_header = 0;
    int got_grid = 0;
    int grid_rows = 0;

    while (pos < len) {
        char line[64];
        int l = 0;
        while (pos < len && buf[pos] != '\n') {
            if (buf[pos] != '\r' && l < (int)sizeof(line) - 1) line[l++] = buf[pos];
            ++pos;
        }
        if (pos < len && buf[pos] == '\n') ++pos;
        line[l] = 0;
        if (l == 0) continue;

        if (!got_header) {
            if (!ag_streq(line, "VIBECITY 1")) return 0;
            got_header = 1;
            continue;
        }
        if (got_grid && grid_rows < MAP_N) {
            if (l < MAP_N) return 0;
            for (int x = 0; x < MAP_N; ++x) {
                int found = -1;
                for (int k = 0; k < TILE_COUNT; ++k) {
                    if (g_tile_chars[k] == line[x]) { found = k; break; }
                }
                if (found < 0) return 0;
                tmp.tiles[grid_rows][x] = (unsigned char)found;
            }
            ++grid_rows;
            continue;
        }
        int val = 0;
        if (vu_strncmp(line, "FUNDS ", 6) == 0 && parse_line_int(line + 6, &val)) {
            tmp.funds = ag_clamp(val, 0, 999999);
        } else if (vu_strncmp(line, "POP ", 4) == 0 && parse_line_int(line + 4, &val)) {
            tmp.population = ag_clamp(val, 0, 100000);
        } else if (vu_strncmp(line, "HAPPY ", 6) == 0 && parse_line_int(line + 6, &val)) {
            tmp.happiness = ag_clamp(val, 0, 100);
        } else if (vu_strncmp(line, "DAY ", 4) == 0 && parse_line_int(line + 4, &val)) {
            tmp.day = ag_clamp(val, 1, 999999);
        } else if (vu_strncmp(line, "LIGHT ", 6) == 0 && parse_line_int(line + 6, &val)) {
            tmp.light_mode = ag_clamp(val, 0, 2);
        } else if (vu_strncmp(line, "TOD ", 4) == 0 && parse_line_int(line + 4, &val)) {
            tmp.tod_phase = ((val % 3600) + 3600) % 3600;
        } else if (ag_streq(line, "GRID 12 12")) {
            got_grid = 1;
            grid_rows = 0;
        } else if (ag_streq(line, "END")) {
            break;
        }
    }

    if (!got_header || !got_grid || grid_rows != MAP_N) return 0;
    recompute_metrics(&tmp);
    vc_copy_city(out_city, &tmp);
    return 1;
}

static long save_city_file(const CityState *c, const char *explicit_path,
                           char *saved_out, int saved_cap) {
    char buf[1024];
    int len = serialize_city(c, buf, (int)sizeof(buf));
    if (len <= 0) return -VIBE_EINVAL;

    if (explicit_path) {
        long rc = vibe_save_file(explicit_path, buf, (unsigned)len);
        if (rc >= 0 && saved_out) ag_scpy(saved_out, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/city.map";
    long rc = vibe_save_file(base, buf, (unsigned)len);
    if (rc >= 0) {
        if (saved_out) ag_scpy(saved_out, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_cat(alt, (int)sizeof(alt), "/home/user/city-");
            str_cat_int(alt, (int)sizeof(alt), n);
            str_cat(alt, (int)sizeof(alt), ".map");
            rc = vibe_save_file(alt, buf, (unsigned)len);
            if (rc >= 0) {
                if (saved_out) ag_scpy(saved_out, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static long load_city_file(CityState *c, const char *path) {
    if (!ag_io_scratch || !path) return -VIBE_EINVAL;
    long n = vibe_read_file(path, ag_io_scratch, 4095u);
    if (n < 0) return n;
    ag_io_scratch[n] = 0;
    if (!deserialize_city(c, (const char *)ag_io_scratch, (int)n)) return -VIBE_EINVAL;
    clear_popups();
    init_vehicles(c);
    return n;
}

static long export_city_bmp(const char *explicit_path, char *saved_out, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
        if (rc >= 0 && saved_out) ag_scpy(saved_out, explicit_path, saved_cap);
        return rc;
    }
    const char *base = "/home/user/vibecity.bmp";
    long rc = ag_save_bmp_region(base, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
    if (rc >= 0) {
        if (saved_out) ag_scpy(saved_out, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_cat(alt, (int)sizeof(alt), "/home/user/vibecity-");
            str_cat_int(alt, (int)sizeof(alt), n);
            str_cat(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
            if (rc >= 0) {
                if (saved_out) ag_scpy(saved_out, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

/* --- Viewport-Clipped 2D/3D Drawing Primitives --- */
static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VIEW_X && x < VIEW_X + VIEW_W && y >= VIEW_Y && y < VIEW_Y + VIEW_H) {
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
    }
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= VIEW_X && x < VIEW_X + VIEW_W && y >= VIEW_Y && y < VIEW_Y + VIEW_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_hline(int x0, int x1, int y, unsigned rgb) {
    if (y < VIEW_Y || y >= VIEW_Y + VIEW_H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < VIEW_X) x0 = VIEW_X;
    if (x1 >= VIEW_X + VIEW_W) x1 = VIEW_X + VIEW_W - 1;
    if (x0 > x1) return;
    rgb &= 0xffffffu;
    unsigned *row = ag_fb + y * AG_W;
    for (int x = x0; x <= x1; ++x) row[x] = rgb;
}

static void vp_vline(int x, int y0, int y1, unsigned rgb) {
    if (x < VIEW_X || x >= VIEW_X + VIEW_W) return;
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (y0 < VIEW_Y) y0 = VIEW_Y;
    if (y1 >= VIEW_Y + VIEW_H) y1 = VIEW_Y + VIEW_H - 1;
    if (y0 > y1) return;
    rgb &= 0xffffffu;
    for (int y = y0; y <= y1; ++y) ag_fb[y * AG_W + x] = rgb;
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VIEW_Y || y >= VIEW_Y + VIEW_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        vp_hline(cx - dx, cx + dx, y, rgb);
    }
}

static void vp_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { vp_px_a(cx, cy, rgb, a); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VIEW_Y || y >= VIEW_Y + VIEW_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, VIEW_X);
        int x1 = ag_min(cx + dx, VIEW_X + VIEW_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

static void vp_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int ya = ag_max(y0, VIEW_Y);
    int yb = ag_min(y2, VIEW_Y + VIEW_H - 1);
    for (int y = ya; y <= yb; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        vp_hline(ax, bx, y, rgb);
    }
}

/* --- Day / Dusk / Night Lighting Helpers --- */
static void compute_lighting(const CityState *c, int *night_out, int *dusk_out) {
    int night = 0;
    if (c->light_mode == LIGHT_DAY) {
        night = 0;
    } else if (c->light_mode == LIGHT_NIGHT) {
        night = 255;
    } else {
        int deg = (c->tod_phase / 10) % 360;
        if (deg < 0) deg += 360;
        if (deg < 150) {
            night = 0;
        } else if (deg < 210) {
            night = ((deg - 150) * 255) / 60;
        } else if (deg < 300) {
            night = 255;
        } else {
            night = ((360 - deg) * 255) / 60;
        }
    }
    int dusk = 255 - ag_abs(night - 128) * 2;
    if (dusk < 0) dusk = 0;
    *night_out = night;
    *dusk_out = dusk;
}

static unsigned shade_rgb(unsigned rgb, int night, int dusk) {
    if (dusk > 0) {
        rgb = ag_blend(rgb, 0xee8a52u, dusk / 6);
    }
    if (night > 0) {
        rgb = ag_blend(rgb, 0x162440u, (night * 148) / 255);
    }
    return rgb;
}

static unsigned win_rgb(int night, int powered, unsigned seed, int office_style) {
    if (night < 60) {
        return office_style ? 0x76b4e4u : 0x5c96c8u;
    }
    if (!powered) {
        return 0x1a2436u;
    }
    if ((seed % 6u) == 0u) {
        return 0x202e46u; /* Some rooms naturally dark for realism */
    }
    unsigned glow;
    if (office_style && (seed & 3u) == 1u) glow = 0x9ee8ffu;
    else if ((seed & 1u) == 0u) glow = 0xffe274u;
    else glow = 0xffc048u;

    int a = ag_clamp(((night - 60) * 255) / 90, 0, 255);
    return ag_blend(0x4b749eu, glow, a);
}

/* --- 3D Isometric Geometry Primitives --- */
static void iso_diamond(int cx, int cy, int hw, int hh, unsigned fill, int has_edge, unsigned edge) {
    for (int dy = -hh; dy <= hh; ++dy) {
        int span = (hw * (hh - ag_abs(dy))) / hh;
        vp_hline(cx - span, cx + span, cy + dy, fill);
    }
    if (has_edge) {
        vp_line(cx, cy - hh, cx + hw, cy, edge);
        vp_line(cx + hw, cy, cx, cy + hh, edge);
        vp_line(cx, cy + hh, cx - hw, cy, edge);
        vp_line(cx - hw, cy, cx, cy - hh, edge);
    }
}

static void iso_diamond_outline(int cx, int cy, int hw, int hh, unsigned rgb) {
    vp_line(cx, cy - hh, cx + hw, cy, rgb);
    vp_line(cx + hw, cy, cx, cy + hh, rgb);
    vp_line(cx, cy + hh, cx - hw, cy, rgb);
    vp_line(cx - hw, cy, cx, cy - hh, rgb);
}

/* Shaded 3D isometric box extruded upward by `h` pixels from base diamond (cx, cy). */
static void iso_box(int cx, int cy, int hw, int hh, int h,
                    unsigned c_top, unsigned c_left, unsigned c_right) {
    /* Left (SW) face: ix from -hw..0 */
    for (int ix = -hw; ix <= 0; ++ix) {
        int yb = cy + ((ix + hw) * hh) / hw;
        vp_vline(cx + ix, yb - h, yb, c_left);
    }
    /* Right (SE) face: ix from 1..hw */
    for (int ix = 1; ix <= hw; ++ix) {
        int yb = cy + ((hw - ix) * hh) / hw;
        vp_vline(cx + ix, yb - h, yb, c_right);
    }
    /* Crisp front-center corner crease */
    vp_vline(cx, cy + hh - h, cy + hh, ag_blend(c_left, c_right, 160));
    /* Top diamond roof face */
    iso_diamond(cx, cy - h, hw, hh, c_top, 0, 0);
    /* Subtle sunlit rim highlight along top front edges */
    unsigned hi = ag_blend(c_top, 0xffffffu, 45);
    vp_line(cx - hw, cy - h, cx, cy + hh - h, hi);
    vp_line(cx, cy + hh - h, cx + hw, cy - h, ag_blend(c_top, c_right, 80));
}

/* 3D hipped/pyramid roof resting on (cx, cy_base) rising to apex (cx, cy_base - ridge_h). */
static void iso_roof_pyramid(int cx, int cy_base, int hw, int hh, int ridge_h,
                             unsigned c_back, unsigned c_left, unsigned c_right) {
    int ax = cx, ay = cy_base - ridge_h;
    int tx = cx, ty = cy_base - hh;
    int lx = cx - hw, ly = cy_base;
    int rx = cx + hw, ry = cy_base;
    int bx = cx, by = cy_base + hh;

    vp_tri(ax, ay, tx, ty, lx, ly, ag_blend(c_back, c_left, 120));
    vp_tri(ax, ay, tx, ty, rx, ry, c_back);
    vp_tri(ax, ay, lx, ly, bx, by, c_left);
    vp_tri(ax, ay, bx, by, rx, ry, c_right);
    vp_line(ax, ay, bx, by, ag_blend(c_left, 0xffffffu, 55));
}

/* --- Sky, Stars, Sun/Moon, Clouds & Island Bedrock Skirt --- */
static void draw_sky_backdrop(int night, int dusk, unsigned anim_ms) {
    unsigned top_day = 0x1e4c80u, bot_day = 0x6cb2e6u;
    unsigned top_dusk = 0x261d4au, bot_dusk = 0xd66b4cu;
    unsigned top_ngt = 0x080d1eu, bot_ngt = 0x162547u;

    unsigned sky_top = ag_blend(top_day, top_ngt, night);
    unsigned sky_bot = ag_blend(bot_day, bot_ngt, night);
    if (dusk > 0) {
        sky_top = ag_blend(sky_top, top_dusk, (dusk * 170) / 255);
        sky_bot = ag_blend(sky_bot, bot_dusk, (dusk * 200) / 255);
    }

    for (int j = 0; j < VIEW_H; ++j) {
        int a = (j * 255) / (VIEW_H - 1);
        vp_hline(VIEW_X, VIEW_X + VIEW_W - 1, VIEW_Y + j, ag_blend(sky_top, sky_bot, a));
    }

    /* Twinkling stars at dusk & night */
    if (night > 75) {
        int star_a = ag_clamp(((night - 75) * 255) / 140, 0, 255);
        for (int i = 0; i < 40; ++i) {
            unsigned h = tile_hash(i * 3 + 7, i * 5 + 11);
            int sx = VIEW_X + 8 + (int)(h % (unsigned)(VIEW_W - 16));
            int sy = VIEW_Y + 6 + (int)((h >> 8) % 105u);
            int tw = ag_sin256((int)((anim_ms / 18u + (unsigned)(i * 41)) % 360u));
            int alpha = (star_a * (170 + (tw * 80) / 256)) >> 8;
            unsigned sc = (i % 5 == 0) ? 0xffe8a8u : ((i % 4 == 0) ? 0xa8dcffu : 0xffffffu);
            vp_px_a(sx, sy, sc, ag_clamp(alpha, 0, 255));
        }
    }

    /* Sun (day/dusk) or Crescent Moon (night) */
    if (night < 180) {
        int sun_a = ag_clamp(((180 - night) * 255) / 140, 0, 255);
        int sun_x = VIEW_X + 58 + (night * 22) / 180;
        int sun_y = VIEW_Y + 28 + (night * 18) / 180;
        unsigned sun_c = ag_blend(0xfff4b0u, 0xff8040u, dusk);
        vp_circle_a(sun_x, sun_y, 17, sun_c, sun_a / 5);
        vp_circle_a(sun_x, sun_y, 11, sun_c, sun_a / 2);
        vp_circle_a(sun_x, sun_y, 7, 0xfffce0u, sun_a);
    }
    if (night > 120) {
        int moon_a = ag_clamp(((night - 120) * 255) / 120, 0, 255);
        int mx = VIEW_X + VIEW_W - 54;
        int my = VIEW_Y + 32;
        vp_circle_a(mx, my, 15, 0x9ac4ffu, moon_a / 7);
        vp_circle_a(mx, my, 8, 0xeef4ffu, moon_a);
        /* Crescent shadow cutout */
        vp_circle_a(mx + 4, my - 2, 7, sky_top, (moon_a * 235) / 255);
    }

    /* Soft drifting miniature clouds */
    unsigned cloud_c = shade_rgb(0xf4f8ffu, night, dusk);
    int cloud_a = 175 - (night * 95) / 255;
    for (int i = 0; i < 4; ++i) {
        int base_x = (int)(((anim_ms / (unsigned)(70 + i * 18)) + (unsigned)(i * 127)) %
                           (unsigned)(VIEW_W + 70)) - 35;
        int cx = VIEW_X + base_x;
        int cy = VIEW_Y + 18 + (i % 3) * 18;
        vp_circle_a(cx - 10, cy + 2, 6, cloud_c, cloud_a);
        vp_circle_a(cx, cy - 1, 8, cloud_c, cloud_a);
        vp_circle_a(cx + 11, cy + 2, 6, cloud_c, cloud_a);
    }
}

static void draw_island_skirt(int gx, int gy, int cx, int cy, unsigned char t,
                              int night, int dusk, unsigned anim_ms) {
    int depth = 13;
    unsigned lip_l = shade_rgb(0x4c8f3fu, night, dusk);
    unsigned lip_r = shade_rgb(0x3a7330u, night, dusk);
    unsigned soil_l = shade_rgb(0x7c5436u, night, dusk);
    unsigned soil_r = shade_rgb(0x5b3c25u, night, dusk);
    unsigned rock_l = shade_rgb(0x4f5a6cu, night, dusk);
    unsigned rock_r = shade_rgb(0x363e4du, night, dusk);
    unsigned wf_l = shade_rgb(0x389ce0u, night, dusk);
    unsigned wf_r = shade_rgb(0x287ab8u, night, dusk);
    unsigned foam = shade_rgb(0xbce8ffu, night, dusk);

    /* SW cliff face along gy == MAP_N - 1 */
    if (gy == MAP_N - 1) {
        for (int ix = -ISO_HW; ix <= 0; ++ix) {
            int y0 = cy + ((ix + ISO_HW) * ISO_HH) / ISO_HW;
            if (t == TILE_WATER) {
                vp_vline(cx + ix, y0 + 1, y0 + depth, wf_l);
                int ripple = (int)(((anim_ms / 80u) + (unsigned)(ix * 3 + 40)) % 9u);
                if (ripple < 2) vp_px(cx + ix, y0 + 2 + ((ix + 40 + (int)(anim_ms / 90u)) % 10), foam);
            } else {
                vp_vline(cx + ix, y0, y0 + 2, lip_l);
                vp_vline(cx + ix, y0 + 2, y0 + 6, soil_l);
                vp_vline(cx + ix, y0 + 6, y0 + depth, rock_l);
            }
        }
    }
    /* SE cliff face along gx == MAP_N - 1 */
    if (gx == MAP_N - 1) {
        for (int ix = 0; ix <= ISO_HW; ++ix) {
            int y0 = cy + ((ISO_HW - ix) * ISO_HH) / ISO_HW;
            if (t == TILE_WATER) {
                vp_vline(cx + ix, y0 + 1, y0 + depth, wf_r);
                int ripple = (int)(((anim_ms / 80u) + (unsigned)(ix * 3 + 17)) % 9u);
                if (ripple < 2) vp_px(cx + ix, y0 + 2 + ((ix + 17 + (int)(anim_ms / 90u)) % 10), foam);
            } else {
                vp_vline(cx + ix, y0, y0 + 2, lip_r);
                vp_vline(cx + ix, y0 + 2, y0 + 6, soil_r);
                vp_vline(cx + ix, y0 + 6, y0 + depth, rock_r);
            }
        }
    }
}

/* --- Individual 3D Isometric Tile & Building Renderers --- */
static void draw_tile_grass(int gx, int gy, int cx, int cy, int night, int dusk) {
    unsigned base = ((gx + gy) & 1) ? 0x5ca94cu : 0x539d45u;
    unsigned fill = shade_rgb(base, night, dusk);
    unsigned edge = shade_rgb(0x488c3cu, night, dusk);
    iso_diamond(cx, cy, ISO_HW, ISO_HH, fill, 1, edge);

    /* Subtle meadow tufts & tiny wildflowers */
    unsigned h = tile_hash(gx, gy);
    if ((h & 3u) == 0u) {
        int tx = cx + (int)((h >> 3) % 13u) - 6;
        int ty = cy + (int)((h >> 7) % 5u) - 2;
        vp_px(tx, ty, shade_rgb(0x74c45eu, night, dusk));
        vp_px(tx + 1, ty - 1, shade_rgb(0x74c45eu, night, dusk));
    }
    if ((h & 15u) == 5u) {
        int fx = cx + (int)((h >> 4) % 11u) - 5;
        int fy = cy + (int)((h >> 9) % 5u) - 2;
        unsigned fc = (h & 16u) ? 0xf7df60u : 0xf28db4u;
        vp_px(fx, fy, shade_rgb(fc, night, dusk));
    }
}

static void draw_tile_water(const CityState *c, int gx, int gy, int cx, int cy,
                            int night, int dusk, unsigned anim_ms) {
    unsigned bank_l = shade_rgb(0x7d6546u, night, dusk);
    unsigned bank_r = shade_rgb(0x5e4a33u, night, dusk);
    unsigned w_base = ((gx + gy) & 1) ? 0x267cbcu : 0x2c86c8u;
    unsigned water = shade_rgb(w_base, night, dusk);
    unsigned edge = shade_rgb(0x1f6ba3u, night, dusk);

    /* Fill recessed bank rim first where river meets adjacent land */
    iso_diamond(cx, cy, ISO_HW, ISO_HH, water, 0, 0);
    {
        int tn = tile_at(c, gx, gy - 1);
        if (tn >= 0 && !is_water_like(tn)) {
            /* Upper-right riverbank drop */
            for (int ix = 0; ix <= ISO_HW; ++ix) {
                int y0 = cy - ISO_HH + (ix * ISO_HH) / ISO_HW;
                vp_vline(cx + ix, y0, y0 + 2, bank_r);
            }
        }
        int tw = tile_at(c, gx - 1, gy);
        if (tw >= 0 && !is_water_like(tw)) {
            /* Upper-left riverbank drop */
            for (int ix = -ISO_HW; ix <= 0; ++ix) {
                int y0 = cy - ISO_HH + ((-ix) * ISO_HH) / ISO_HW;
                vp_vline(cx + ix, y0, y0 + 2, bank_l);
            }
        }
    }

    /* Recessed shimmering water surface */
    iso_diamond(cx, cy + 2, ISO_HW, ISO_HH - 1, water, 1, edge);

    /* Animated wave sparkles */
    int phase = (int)((anim_ms / 110u + (unsigned)(gx * 5 + gy * 7)) % 16u);
    unsigned glint = ag_blend(shade_rgb(0x78ccf8u, night, dusk), 0xd8f2ffu, night / 4);
    int wx = cx - 7 + (phase % 12);
    int wy = cy + 1 + ((phase / 4) % 3) - 1;
    vp_hline(wx, wx + 3, wy, glint);
    int wx2 = cx + 4 - ((phase + 5) % 10);
    vp_hline(wx2, wx2 + 2, cy + 3, glint);
}

static void draw_road_arm(int cx, int cy, int dir, unsigned asphalt, unsigned dash) {
    /* Draw thick asphalt arm from tile center to mid-edge in direction dir */
    int tx = 0, ty = 0;
    if (dir == 0) { tx = cx + ISO_HW / 2; ty = cy - ISO_HH / 2; }      /* N: gy-1 (up-right) */
    else if (dir == 1) { tx = cx + ISO_HW / 2; ty = cy + ISO_HH / 2; } /* E: gx+1 (down-right) */
    else if (dir == 2) { tx = cx - ISO_HW / 2; ty = cy + ISO_HH / 2; } /* S: gy+1 (down-left) */
    else { tx = cx - ISO_HW / 2; ty = cy - ISO_HH / 2; }               /* W: gx-1 (up-left) */

    for (int step = 0; step <= 8; ++step) {
        int px = cx + ((tx - cx) * step) / 8;
        int py = cy + ((ty - cy) * step) / 8;
        iso_diamond(px, py, 6, 3, asphalt, 0, 0);
    }
    /* Dashed lane centerline */
    int mx1 = cx + ((tx - cx) * 3) / 8;
    int my1 = cy + ((ty - cy) * 3) / 8;
    int mx2 = cx + ((tx - cx) * 6) / 8;
    int my2 = cy + ((ty - cy) * 6) / 8;
    vp_line(mx1, my1, mx2, my2, dash);
}

static void draw_tile_road(const CityState *c, int gx, int gy, int cx, int cy,
                           int night, int dusk, int powered) {
    unsigned curb = shade_rgb(0x98a2b2u, night, dusk);
    unsigned edge = shade_rgb(0x747e8eu, night, dusk);
    unsigned asph = shade_rgb(0x3c4352u, night, dusk);
    unsigned dash = shade_rgb(0xf0c950u, night, dusk);

    iso_diamond(cx, cy, ISO_HW, ISO_HH, curb, 1, edge);
    iso_diamond(cx, cy, 8, 4, asph, 0, 0);

    int conn = 0;
    for (int d = 0; d < 4; ++d) {
        int nt = tile_at(c, gx + g_dir_dx[d], gy + g_dir_dy[d]);
        if (nt >= 0 && is_road_like((unsigned char)nt)) {
            draw_road_arm(cx, cy, d, asph, dash);
            ++conn;
        }
    }
    if (conn == 0) {
        iso_diamond(cx, cy, 10, 5, asph, 0, 0);
        vp_hline(cx - 2, cx + 2, cy, dash);
    }

    /* Cozy glowing streetlamp on intersections & corners at dusk/night */
    if (conn >= 2 && ((gx + gy) & 1) == 0) {
        int lx = cx;
        int ly = cy - ISO_HH + 3;
        vp_vline(lx, ly - 5, ly, shade_rgb(0x4b5566u, night, dusk));
        if (night > 70 && powered) {
            int ga = ag_clamp(((night - 70) * 160) / 185, 0, 160);
            vp_circle_a(lx, ly - 5, 4, 0xffdf70u, ga / 2);
            vp_px(lx, ly - 5, 0xfff8c8u);
        } else {
            vp_px(lx, ly - 5, shade_rgb(0xd4dce8u, night, dusk));
        }
    }
}

static void draw_tile_bridge(const CityState *c, int gx, int gy, int cx, int cy,
                             int night, int dusk, unsigned anim_ms) {
    /* River water underneath */
    draw_tile_water(c, gx, gy, cx, cy, night, dusk, anim_ms);

    /* Stone support piers dipping into the water */
    unsigned pier_l = shade_rgb(0x7c8696u, night, dusk);
    unsigned pier_r = shade_rgb(0x5b6474u, night, dusk);
    vp_vline(cx - 6, cy + 1, cy + 6, pier_l);
    vp_vline(cx - 5, cy + 1, cy + 6, pier_r);
    vp_vline(cx + 5, cy + 1, cy + 6, pier_l);
    vp_vline(cx + 6, cy + 1, cy + 6, pier_r);

    /* Raised concrete/timber bridge deck */
    unsigned deck_top = shade_rgb(0x464e5eu, night, dusk);
    unsigned deck_l = shade_rgb(0x9ea8b8u, night, dusk);
    unsigned deck_r = shade_rgb(0x747e8eu, night, dusk);
    unsigned rail = shade_rgb(0xd4cab8u, night, dusk);
    unsigned dash = shade_rgb(0xf0c950u, night, dusk);

    iso_box(cx, cy, 13, 6, 3, deck_top, deck_l, deck_r);

    int conn_d[4] = { 0, 0, 0, 0 };
    for (int d = 0; d < 4; ++d) {
        int nt = tile_at(c, gx + g_dir_dx[d], gy + g_dir_dy[d]);
        if (nt >= 0 && is_road_like((unsigned char)nt)) {
            draw_road_arm(cx, cy - 3, d, deck_top, dash);
            conn_d[d] = 1;
        }
    }
    /* Raised bridge guardrails along non-connected edges */
    unsigned post = shade_rgb(0x8c8478u, night, dusk);
    if (!conn_d[0]) { /* N (upper-right edge) */
        vp_line(cx, cy - 11, cx + 12, cy - 5, rail);
        vp_vline(cx + 2, cy - 10, cy - 8, post);
        vp_vline(cx + 10, cy - 6, cy - 4, post);
    }
    if (!conn_d[2]) { /* S (lower-left edge) */
        vp_line(cx - 12, cy - 5, cx, cy + 1, rail);
        vp_vline(cx - 10, cy - 4, cy - 2, post);
        vp_vline(cx - 2, cy, cy + 2, post);
    }
    if (!conn_d[3]) { /* W (upper-left edge) */
        vp_line(cx - 12, cy - 5, cx, cy - 11, rail);
        vp_vline(cx - 10, cy - 6, cy - 4, post);
        vp_vline(cx - 2, cy - 10, cy - 8, post);
    }
    if (!conn_d[1]) { /* E (lower-right edge) */
        vp_line(cx, cy + 1, cx + 12, cy - 5, rail);
        vp_vline(cx + 2, cy, cy + 2, post);
        vp_vline(cx + 10, cy - 4, cy - 2, post);
    }
}

static void draw_tile_house(int gx, int gy, int cx, int cy,
                            int night, int dusk, int powered) {
    /* Lawn base */
    unsigned lawn = shade_rgb(0x56a84au, night, dusk);
    unsigned edge = shade_rgb(0x468a3cu, night, dusk);
    iso_diamond(cx, cy, ISO_HW, ISO_HH, lawn, 1, edge);

    /* Deterministic pastel cottage theme */
    static const unsigned wall_l_pal[4] = { 0xebdcca, 0xc8deef, 0xf2dfa6, 0xcce4cf };
    static const unsigned wall_r_pal[4] = { 0xcfbca6, 0xa2bdd4, 0xd4bd82, 0xa4c2a8 };
    static const unsigned roof_l_pal[4] = { 0xc85a3e, 0x4b6282, 0x9c5c38, 0x735272 };
    static const unsigned roof_r_pal[4] = { 0x993d26, 0x344660, 0x754124, 0x523952 };

    unsigned h = tile_hash(gx, gy);
    int theme = (int)(h & 3u);
    unsigned wl = shade_rgb(wall_l_pal[theme], night, dusk);
    unsigned wr = shade_rgb(wall_r_pal[theme], night, dusk);
    unsigned wt = shade_rgb(wall_l_pal[theme], night, dusk);
    unsigned rl = shade_rgb(roof_l_pal[theme], night, dusk);
    unsigned rr = shade_rgb(roof_r_pal[theme], night, dusk);
    unsigned rb = shade_rgb(roof_r_pal[theme], night, dusk);

    /* Cottage walls */
    int hw = 10, hh = 5, bh = 10;
    iso_box(cx, cy + 1, hw, hh, bh, wt, wl, wr);

    /* Warm front door & glowing windows on SW & SE faces */
    unsigned door = shade_rgb(0x6e442au, night, dusk);
    vp_vline(cx - 3, cy + 1, cy + 4, door);
    vp_vline(cx - 2, cy + 1, cy + 4, door);

    unsigned w1 = win_rgb(night, powered, h + 1u, 0);
    unsigned w2 = win_rgb(night, powered, h + 3u, 0);
    unsigned w3 = win_rgb(night, powered, h + 5u, 0);

    /* SW face window */
    vp_vline(cx - 7, cy - 4, cy - 2, w1);
    vp_vline(cx - 6, cy - 3, cy - 1, w1);
    /* SE face windows */
    vp_vline(cx + 3, cy - 2, cy, w2);
    vp_vline(cx + 4, cy - 3, cy - 1, w2);
    vp_vline(cx + 7, cy - 4, cy - 2, w3);
    vp_vline(cx + 8, cy - 5, cy - 3, w3);

    if (night > 90 && powered) {
        vp_px_a(cx - 7, cy - 1, 0xffd460u, 70);
        vp_px_a(cx + 4, cy + 1, 0xffd460u, 70);
    }

    /* 3D pitched pyramid roof + tiny chimney */
    iso_roof_pyramid(cx, cy + 1 - bh, hw + 1, hh + 1, 8, rb, rl, rr);
    unsigned chim_l = shade_rgb(0x8e4a38u, night, dusk);
    unsigned chim_r = shade_rgb(0x6c3426u, night, dusk);
    vp_vline(cx + 3, cy - bh - 8, cy - bh - 4, chim_l);
    vp_vline(cx + 4, cy - bh - 8, cy - bh - 4, chim_r);

    /* Tiny corner garden bush */
    vp_circle(cx - 12, cy, 2, shade_rgb(0x2f8a42u, night, dusk));
    vp_px(cx - 12, cy - 1, shade_rgb(0x54b85au, night, dusk));
}

static void draw_tile_tower(int gx, int gy, int cx, int cy,
                            int night, int dusk, int powered, unsigned anim_ms) {
    /* Urban concrete plaza */
    unsigned plaza = shade_rgb(0x8894a6u, night, dusk);
    unsigned edge = shade_rgb(0x667284u, night, dusk);
    iso_diamond(cx, cy, ISO_HW, ISO_HH, plaza, 1, edge);

    unsigned h = tile_hash(gx, gy);
    int style = (int)(h & 1u);

    /* Ground podium */
    iso_box(cx, cy + 1, 13, 6, 5,
            shade_rgb(0x9ca8bau, night, dusk),
            shade_rgb(0x828ea0u, night, dusk),
            shade_rgb(0x646e80u, night, dusk));

    /* Main glass skyscraper shaft */
    unsigned c_top = shade_rgb(style ? 0x8ea8c6u : 0x9aa4c2u, night, dusk);
    unsigned c_left = shade_rgb(style ? 0x5c7ea4u : 0x677498u, night, dusk);
    unsigned c_right = shade_rgb(style ? 0x3f5b7cu : 0x495374u, night, dusk);
    int hw = 10, hh = 5, sh = 27;
    int base_y = cy - 4;
    iso_box(cx, base_y, hw, hh, sh, c_top, c_left, c_right);

    /* 5 crisp floors of lit isometric windows on SW & SE facades */
    for (int fl = 0; fl < 5; ++fl) {
        int fy = base_y - 4 - fl * 5;
        /* SW facade: 3 window bays */
        for (int b = 0; b < 3; ++b) {
            int ix = -8 + b * 3;
            int wy = fy + ((ix + hw) * hh) / hw;
            unsigned wc = win_rgb(night, powered, h + (unsigned)(fl * 7 + b * 3), 1);
            vp_vline(cx + ix, wy - 2, wy, wc);
            vp_vline(cx + ix + 1, wy - 2, wy, wc);
        }
        /* SE facade: 3 window bays */
        for (int b = 0; b < 3; ++b) {
            int ix = 2 + b * 3;
            int wy = fy + ((hw - ix) * hh) / hw;
            unsigned wc = win_rgb(night, powered, h + (unsigned)(fl * 11 + b * 5 + 1), 1);
            vp_vline(cx + ix, wy - 2, wy, wc);
            vp_vline(cx + ix + 1, wy - 2, wy, wc);
        }
    }

    /* Stepped penthouse tier */
    iso_box(cx, base_y - sh, 6, 3, 5,
            shade_rgb(0xa4b8d0u, night, dusk),
            shade_rgb(0x748eaau, night, dusk),
            shade_rgb(0x526882u, night, dusk));

    /* Rooftop spire with blinking red aviation beacon */
    int spire_base = base_y - sh - 5;
    vp_vline(cx, spire_base - 7, spire_base, shade_rgb(0xc8d4e4u, night, dusk));
    int blink = (((anim_ms / 450u) + (unsigned)(gx + gy)) & 1u) == 0u;
    if (blink && powered) {
        vp_px(cx, spire_base - 8, 0xff3b4au);
        if (night > 60) vp_circle_a(cx, spire_base - 8, 2, 0xff3b4au, 120);
    } else {
        vp_px(cx, spire_base - 8, shade_rgb(0x882830u, night, dusk));
    }
}

static void draw_tile_shop(int gx, int gy, int cx, int cy,
                           int night, int dusk, int powered) {
    unsigned plaza = shade_rgb(0xa89f92u, night, dusk);
    unsigned edge = shade_rgb(0x857c70u, night, dusk);
    iso_diamond(cx, cy, ISO_HW, ISO_HH, plaza, 1, edge);

    unsigned h = tile_hash(gx, gy);
    int variant = (int)(h & 1u);

    /* Boutique commercial building */
    unsigned top = shade_rgb(0xb8a898u, night, dusk);
    unsigned left = shade_rgb(variant ? 0xd99e5au : 0x5ca8b4u, night, dusk);
    unsigned right = shade_rgb(variant ? 0xb47d40u : 0x42828eu, night, dusk);
    int hw = 12, hh = 6, sh = 14;
    iso_box(cx, cy + 1, hw, hh, sh, top, left, right);

    /* Bright ground-floor display showcase windows */
    unsigned disp = powered
        ? ag_blend(0x8ce0ffu, 0xffe678u, ag_max(night, 90))
        : 0x202b3cu;
    for (int ix = -9; ix <= -2; ++ix) {
        int yb = cy + 1 + ((ix + hw) * hh) / hw;
        vp_vline(cx + ix, yb - 4, yb - 1, disp);
    }
    for (int ix = 2; ix <= 9; ++ix) {
        int yb = cy + 1 + ((hw - ix) * hh) / hw;
        vp_vline(cx + ix, yb - 4, yb - 1, disp);
    }

    /* Striped shop awning over the showcase */
    unsigned stripe_a = shade_rgb(variant ? 0xd93c3cu : 0x2a88e0u, night, dusk);
    unsigned stripe_b = shade_rgb(0xf4f6fau, night, dusk);
    for (int ix = -11; ix <= -1; ++ix) {
        int yb = cy + 1 + ((ix + hw) * hh) / hw - 5;
        unsigned sc = (((ix + 20) >> 1) & 1) ? stripe_a : stripe_b;
        vp_vline(cx + ix, yb - 2, yb, sc);
    }
    for (int ix = 1; ix <= 11; ++ix) {
        int yb = cy + 1 + ((hw - ix) * hh) / hw - 5;
        unsigned sc = (((ix + 20) >> 1) & 1) ? stripe_a : stripe_b;
        vp_vline(cx + ix, yb - 2, yb, sc);
    }

    /* Upper-story windows */
    unsigned uw = win_rgb(night, powered, h + 2u, 0);
    vp_vline(cx - 7, cy - 8, cy - 6, uw);
    vp_vline(cx - 6, cy - 8, cy - 6, uw);
    vp_vline(cx + 5, cy - 8, cy - 6, uw);
    vp_vline(cx + 6, cy - 8, cy - 6, uw);

    /* Rooftop neon billboard sign (glows brightly at night!) */
    int ry = cy + 1 - sh;
    unsigned sign_c = powered
        ? (variant ? 0xffc83du : 0x4cf0ffu)
        : shade_rgb(0x4b5566u, night, dusk);
    if (night > 60 && powered) {
        vp_circle_a(cx, ry - 4, 5, sign_c, 90);
    }
    vp_hline(cx - 4, cx + 4, ry - 5, sign_c);
    vp_hline(cx - 4, cx + 4, ry - 4, sign_c);
    vp_hline(cx - 4, cx + 4, ry - 3, sign_c);
    vp_vline(cx - 3, ry - 2, ry, shade_rgb(0x566070u, night, dusk));
    vp_vline(cx + 3, ry - 2, ry, shade_rgb(0x566070u, night, dusk));
}

static void draw_tile_solar(int gx, int gy, int cx, int cy,
                            int night, int dusk, unsigned anim_ms) {
    /* Concrete power utility pad */
    unsigned pad = shade_rgb(0x7c8796u, night, dusk);
    unsigned edge = shade_rgb(0x5d6776u, night, dusk);
    iso_diamond(cx, cy, ISO_HW, ISO_HH, pad, 1, edge);

    /* Inverter control shed at back corner */
    iso_box(cx, cy - 4, 4, 2, 5,
            shade_rgb(0xdbe3eeu, night, dusk),
            shade_rgb(0xb8c4d4u, night, dusk),
            shade_rgb(0x8d99aau, night, dusk));
    /* Green active status LED */
    vp_px(cx + 2, cy - 6, 0x22ef6eu);

    /* Two angled photovoltaic panel racks */
    unsigned frame = shade_rgb(0xc8d6e8u, night, dusk);
    unsigned cell = shade_rgb(0x1b52a4u, night, dusk);
    unsigned cell_hi = shade_rgb(0x347be0u, night, dusk);
    unsigned grid = shade_rgb(0x7fb4f4u, night, dusk);

    int glint_pos = (int)(((anim_ms / 140u) + (unsigned)(gx * 3 + gy * 5)) % 14u);

    /* Draw back rack (row 1) first, then front rack (row 0) for proper painter's order */
    for (int row = 1; row >= 0; --row) {
        int rx = cx - 4 + row * 7;
        int ry = cy + 2 - row * 2;
        /* Support struts */
        vp_vline(rx - 3, ry - 3, ry + 1, shade_rgb(0x465060u, night, dusk));
        vp_vline(rx + 3, ry - 2, ry + 2, shade_rgb(0x465060u, night, dusk));

        /* Slanted blue solar panel surface with smooth 2:1 isometric slope */
        for (int i = -5; i <= 5; ++i) {
            int y_bot = ry - 1 + ((i + 6) / 2) - 3;
            int is_glint = (night < 130) && (ag_abs((i + 6) - glint_pos) <= 1);
            unsigned pc = is_glint ? cell_hi : cell;
            vp_vline(rx + i, y_bot - 4, y_bot, pc);
            if ((i & 3) == 0) vp_vline(rx + i, y_bot - 4, y_bot, grid);
            vp_px(rx + i, y_bot - 5, frame);
            vp_px(rx + i, y_bot + 1, frame);
        }
        vp_vline(rx - 6, ry - 8, ry - 3, frame);
        vp_vline(rx + 6, ry - 3, ry + 2, frame);
    }
}

static void draw_mini_tree(int x, int y, int night, int dusk) {
    unsigned trunk = shade_rgb(0x6e472au, night, dusk);
    unsigned dark = shade_rgb(0x267538u, night, dusk);
    unsigned mid = shade_rgb(0x3aa34cu, night, dusk);
    unsigned hi = shade_rgb(0x68cc62u, night, dusk);

    vp_vline(x, y - 3, y, trunk);
    vp_circle(x, y - 6, 4, dark);
    vp_circle(x - 1, y - 7, 3, mid);
    vp_px(x - 2, y - 8, hi);
    vp_px(x - 1, y - 9, hi);
}

static void draw_tile_park(int gx, int gy, int cx, int cy,
                           int night, int dusk, unsigned anim_ms) {
    (void)gx;
    (void)gy;
    unsigned grass = shade_rgb(0x46b856u, night, dusk);
    unsigned edge = shade_rgb(0x379444u, night, dusk);
    unsigned stone = shade_rgb(0xc8c2b2u, night, dusk);
    iso_diamond(cx, cy, ISO_HW, ISO_HH, grass, 1, edge);

    /* Central stone plaza & animated fountain */
    iso_diamond(cx, cy, 8, 4, stone, 0, 0);
    iso_diamond(cx, cy, 5, 2, shade_rgb(0x3298dcu, night, dusk), 0, 0);

    int jet = 2 + (int)((anim_ms / 180u) % 3u);
    unsigned water_hi = ag_blend(0x88e4ffu, 0xffffffu, 110);
    vp_vline(cx, cy - jet - 1, cy, shade_rgb(0x52bef0u, night, dusk));
    vp_px(cx, cy - jet - 2, water_hi);
    vp_px(cx - 1, cy - jet, water_hi);
    vp_px(cx + 1, cy - jet, water_hi);

    /* Three lush 3D miniature trees around the park */
    draw_mini_tree(cx, cy - 5, night, dusk);
    draw_mini_tree(cx - 9, cy + 1, night, dusk);
    draw_mini_tree(cx + 9, cy + 1, night, dusk);

    /* Tiny colorful flowerbeds */
    vp_px(cx - 4, cy + 4, shade_rgb(0xf45d7au, night, dusk));
    vp_px(cx - 2, cy + 5, shade_rgb(0xf8de52u, night, dusk));
    vp_px(cx + 3, cy + 4, shade_rgb(0xf45d7au, night, dusk));
    vp_px(cx + 5, cy + 3, shade_rgb(0xa878f8u, night, dusk));
}

/* --- Tiny Animated Vehicle Sprite --- */
static void draw_car_sprite(const CityState *c, const Car *car, int night, int dusk) {
    int ax, ay, bx, by;
    iso_tile_center(car->gx, car->gy, &ax, &ay);
    iso_tile_center(car->nx, car->ny, &bx, &by);

    int vx = ax + ((bx - ax) * car->prog) / 256;
    int vy = ay + ((by - ay) * car->prog) / 256 - 1;
    int dg_x = (car->prog < 128) ? car->gx : car->nx;
    int dg_y = (car->prog < 128) ? car->gy : car->ny;
    if (tile_at(c, dg_x, dg_y) == TILE_BRIDGE) vy -= 2;

    /* Subtle right-hand lane offset so oncoming cars pass smoothly */
    static const int lane_ox[4] = { 2, -2, -2, 2 };
    static const int lane_oy[4] = { 1, 1, -1, -1 };
    vx += lane_ox[car->dir];
    vy += lane_oy[car->dir];

    unsigned body = shade_rgb(car->color, night, dusk);
    unsigned roof = shade_rgb(ag_blend(car->color, 0xffffffu, 90), night, dusk);
    unsigned shad = 0x121824u;

    /* Shadow */
    vp_hline(vx - 2, vx + 2, vy + 1, shad);
    /* Chassis */
    vp_hline(vx - 2, vx + 2, vy, body);
    vp_hline(vx - 2, vx + 2, vy - 1, body);
    /* Cabin roof */
    vp_hline(vx - 1, vx + 1, vy - 2, roof);

    /* Headlights & taillights at dusk/night */
    if (night > 75) {
        int fx = (car->dir == 0 || car->dir == 1) ? 2 : -2;
        int fy = (car->dir == 1 || car->dir == 2) ? 0 : -1;
        vp_px(vx + fx, vy + fy, 0xfff49eu);
        vp_px_a(vx + fx + (fx > 0 ? 1 : -1), vy + fy, 0xffe87cu, 120);
        vp_px(vx - fx, vy - fy, 0xff3840u);
    }
}

/* --- Isometric Cursor Highlight & Floating Popups --- */
static void draw_cursor_highlight(int gx, int gy, int tool, int funds, unsigned anim_ms) {
    if (!in_bounds(gx, gy)) return;
    int cx, cy;
    iso_tile_center(gx, gy, &cx, &cy);
    int affordable = (funds >= g_tools[tool].cost);
    unsigned col;
    if (tool == TOOL_BULLDOZE) col = 0xff5252u;
    else if (!affordable) col = 0xf59e0bu;
    else col = 0x38e8ffu;

    int pulse = (ag_sin256((int)((anim_ms / 4u) % 360u)) + 256) >> 1; /* 0..256 */
    unsigned hi = ag_blend(col, 0xffffffu, pulse / 2);

    iso_diamond_outline(cx, cy, ISO_HW, ISO_HH, hi);
    iso_diamond_outline(cx, cy - 1, ISO_HW - 1, ISO_HH - 1, col);
}

static void draw_popups(void) {
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (!g_popups[i].active) continue;
        int rise = ((950 - g_popups[i].ttl) * 18) / 950;
        int px = ag_clamp(g_popups[i].x, VIEW_X + 4, VIEW_X + VIEW_W - 48);
        int py = ag_clamp(g_popups[i].y - rise, VIEW_Y + 4, VIEW_Y + VIEW_H - 12);
        ag_text(px + 1, py + 1, g_popups[i].text, 0x0a0e18u);
        ag_text(px, py, g_popups[i].text, g_popups[i].color);
    }
}

/* --- Complete Isometric World Render Pass (Back-to-Front Painter's Order) --- */
static void render_iso_world(const CityState *c) {
    int night = 0, dusk = 0;
    compute_lighting(c, &night, &dusk);
    int powered = (c->power_demand == 0 || c->power_supply >= c->power_demand);

    draw_sky_backdrop(night, dusk, g_anim_ms);

    /* Strict back-to-front painter's order: sum = gx + gy from 0 to 2*(MAP_N-1) */
    for (int sum = 0; sum <= 2 * (MAP_N - 1); ++sum) {
        for (int gx = 0; gx < MAP_N; ++gx) {
            int gy = sum - gx;
            if (gy < 0 || gy >= MAP_N) continue;

            int cx, cy;
            iso_tile_center(gx, gy, &cx, &cy);
            unsigned char t = c->tiles[gy][gx];

            /* Draw island bedrock skirt on the two front-most borders */
            if (gy == MAP_N - 1 || gx == MAP_N - 1) {
                draw_island_skirt(gx, gy, cx, cy, t, night, dusk, g_anim_ms);
            }

            switch (t) {
            case TILE_GRASS:
                draw_tile_grass(gx, gy, cx, cy, night, dusk);
                break;
            case TILE_WATER:
                draw_tile_water(c, gx, gy, cx, cy, night, dusk, g_anim_ms);
                break;
            case TILE_ROAD:
                draw_tile_road(c, gx, gy, cx, cy, night, dusk, powered);
                break;
            case TILE_BRIDGE:
                draw_tile_bridge(c, gx, gy, cx, cy, night, dusk, g_anim_ms);
                break;
            case TILE_HOUSE:
                draw_tile_house(gx, gy, cx, cy, night, dusk, powered);
                break;
            case TILE_TOWER:
                draw_tile_tower(gx, gy, cx, cy, night, dusk, powered, g_anim_ms);
                break;
            case TILE_SHOP:
                draw_tile_shop(gx, gy, cx, cy, night, dusk, powered);
                break;
            case TILE_SOLAR:
                draw_tile_solar(gx, gy, cx, cy, night, dusk, g_anim_ms);
                break;
            case TILE_PARK:
                draw_tile_park(gx, gy, cx, cy, night, dusk, g_anim_ms);
                break;
            default:
                draw_tile_grass(gx, gy, cx, cy, night, dusk);
                break;
            }

            /* Draw moving vehicles currently belonging to this tile for proper depth */
            for (int ci = 0; ci < MAX_CARS; ++ci) {
                const Car *car = &g_cars[ci];
                if (!car->active) continue;
                int dg_x = (car->prog < 128) ? car->gx : car->nx;
                int dg_y = (car->prog < 128) ? car->gy : car->ny;
                if (dg_x == gx && dg_y == gy) {
                    draw_car_sprite(c, car, night, dusk);
                }
            }
        }
    }

    /* Power blackout warning banner in upper viewport if power demand > supply */
    if (!powered) {
        ag_panel(VIEW_X + 8, VIEW_Y + 6, 174, 15, 0x3b1218u, AG_DANGER);
        ag_text(VIEW_X + 13, VIEW_Y + 10, "LOW POWER! BUILD SOLAR (5)", 0xffb4b4u);
    }

    draw_cursor_highlight(g_cur_x, g_cur_y, g_tool, c->funds, g_anim_ms);
    draw_popups();

    ag_frame(VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2, VIEW_H + 2, AG_BORDER2);
}

/* --- Right HUD Panel, Telemetry & Interactive Buttons --- */
static void draw_mini_bar(int x, int y, int w, int h, int pct, unsigned fill) {
    pct = ag_clamp(pct, 0, 100);
    ag_rect(x, y, w, h, AG_WELL);
    int fw = (w * pct) / 100;
    if (fw > 0) ag_rect(x, y, fw, h, fill);
    ag_frame(x, y, w, h, AG_BORDER);
}

static void render_and_handle_ui(int clicked, int mx, int my) {
    ag_clear(AG_BG);

    /* Top Studio Bar */
    int night = 0, dusk = 0;
    compute_lighting(&g_city, &night, &dusk);
    const char *tod_lbl = (night >= 180) ? "NIGHT" : (dusk >= 90 ? "DUSK" : "DAY");

    char sub[40];
    sub[0] = 0;
    str_cat(sub, (int)sizeof(sub), "Isometric Builder  Day ");
    str_cat_int(sub, (int)sizeof(sub), g_city.day);
    str_cat(sub, (int)sizeof(sub), " ");
    str_cat(sub, (int)sizeof(sub), tod_lbl);

    char pill[40];
    pill[0] = 0;
    if (g_toast_ttl > 0 && g_toast[0]) {
        ag_scpy(pill, g_toast, (int)sizeof(pill));
    } else if (g_paused) {
        ag_scpy(pill, "PAUSED", (int)sizeof(pill));
    } else {
        str_cat(pill, (int)sizeof(pill), g_speed == 2 ? "SIM 2x" : "SIM 1x");
    }
    ag_topbar("VIBECITY", sub, pill);

    /* Viewport Isometric Click -> Exact Inverse Tile Picking */
    if (clicked && ag_hit(mx, my, VIEW_X, VIEW_Y, VIEW_W, VIEW_H)) {
        int gx = 0, gy = 0;
        if (iso_pick(mx, my, &gx, &gy)) {
            g_cur_x = gx;
            g_cur_y = gy;
            apply_tool(&g_city, gx, gy, g_tool, 1);
        }
    }

    /* Render 3D Isometric World */
    render_iso_world(&g_city);

    /* Right HUD & Tool Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 154 */

    /* Section 1: Live Economy Telemetry Card */
    ag_panel(ix, 33, iw, 80, AG_WELL, AG_BORDER);

    /* Funds + net income/tick */
    ag_text(ix + 5, 38, "FUNDS", AG_MUTED);
    char fbuf[24];
    fbuf[0] = 0;
    str_cat(fbuf, (int)sizeof(fbuf), "$");
    str_cat_int(fbuf, (int)sizeof(fbuf), g_city.funds);
    ag_text(ix + 40, 38, fbuf, 0xffe066u);

    char nbuf[16];
    nbuf[0] = 0;
    str_cat_signed(nbuf, (int)sizeof(nbuf), g_city.last_net);
    str_cat(nbuf, (int)sizeof(nbuf), "/d");
    int nw = ag_slen(nbuf) * 6;
    ag_text(ix + iw - nw - 4, 38, nbuf, g_city.last_net >= 0 ? AG_OK : AG_DANGER);

    /* Population / Capacity */
    ag_text(ix + 5, 51, "POP", AG_MUTED);
    char pbuf[24];
    pbuf[0] = 0;
    str_cat_int(pbuf, (int)sizeof(pbuf), g_city.population);
    str_cat(pbuf, (int)sizeof(pbuf), "/");
    str_cat_int(pbuf, (int)sizeof(pbuf), g_city.pop_cap);
    ag_text(ix + 40, 51, pbuf, AG_TEXT);

    /* Power Supply vs Demand (MW) + bar */
    ag_text(ix + 5, 64, "POWER", AG_MUTED);
    char mwbuf[24];
    mwbuf[0] = 0;
    str_cat_int(mwbuf, (int)sizeof(mwbuf), g_city.power_supply);
    str_cat(mwbuf, (int)sizeof(mwbuf), "/");
    str_cat_int(mwbuf, (int)sizeof(mwbuf), g_city.power_demand);
    str_cat(mwbuf, (int)sizeof(mwbuf), "MW");
    int pw_ok = (g_city.power_supply >= g_city.power_demand);
    unsigned pw_col = !pw_ok ? AG_DANGER : (g_city.power_supply <= g_city.power_demand + 4 ? AG_WARN : AG_OK);
    ag_text(ix + 40, 64, mwbuf, pw_col);
    int pw_pct = 100;
    if (g_city.power_supply > 0) pw_pct = ag_min(100, (g_city.power_demand * 100) / g_city.power_supply);
    else if (g_city.power_demand > 0) pw_pct = 100;
    else pw_pct = 0;
    draw_mini_bar(ix + 5, 74, iw - 10, 5, pw_pct, pw_col);

    /* Happiness % + bar */
    ag_text(ix + 5, 84, "HAPPY", AG_MUTED);
    char hbuf[16];
    hbuf[0] = 0;
    str_cat_int(hbuf, (int)sizeof(hbuf), g_city.happiness);
    str_cat(hbuf, (int)sizeof(hbuf), "%");
    unsigned hap_col = g_city.happiness >= 75 ? AG_OK : (g_city.happiness >= 45 ? AG_WARN : AG_DANGER);
    ag_text(ix + 40, 84, hbuf, hap_col);
    draw_mini_bar(ix + 5, 94, iw - 10, 5, g_city.happiness, hap_col);

    /* Day & Time indicator */
    char dbuf[26];
    dbuf[0] = 0;
    str_cat(dbuf, (int)sizeof(dbuf), "DAY ");
    str_cat_int(dbuf, (int)sizeof(dbuf), g_city.day);
    ag_text(ix + 5, 103, dbuf, AG_ACCENT);
    int tw = ag_slen(tod_lbl) * 6;
    ag_text(ix + iw - tw - 5, 103, tod_lbl, night >= 180 ? 0xa8c6ffu : 0xffe066u);

    /* Section 2: Build Tools Palette (1..7) */
    ag_text(ix, 117, "BUILD TOOLS (1-7)", AG_MUTED);
    for (int t = 0; t < TOOL_COUNT; ++t) {
        int ty = 127 + t * 17;
        int active = (g_tool == t);
        const ToolInfo *ti = &g_tools[t];
        unsigned bg = active ? ag_blend(AG_PANEL2, ti->swatch, 85) : AG_PANEL2;
        unsigned bd = active ? ti->swatch : AG_BORDER;
        ag_panel(ix, ty, iw, 15, bg, bd);
        if (active) ag_rect(ix + 1, ty + 1, 3, 13, ti->swatch);

        /* Swatch icon + key number */
        ag_rect(ix + 6, ty + 3, 9, 9, ti->swatch);
        ag_frame(ix + 6, ty + 3, 9, 9, 0x0b0f17u);
        char kch[2];
        kch[0] = (char)('1' + t);
        kch[1] = 0;
        ag_text(ix + 18, ty + 4, kch, active ? 0xffffffu : AG_ACCENT);

        /* Tool name, cost & stat */
        ag_text(ix + 28, ty + 4, ti->name, active ? 0xffffffu : AG_TEXT);

        char cstr[12];
        cstr[0] = 0;
        str_cat(cstr, (int)sizeof(cstr), "$");
        str_cat_int(cstr, (int)sizeof(cstr), ti->cost);
        ag_text(ix + 70, ty + 4, cstr, g_city.funds >= ti->cost ? 0xffe066u : AG_DANGER);

        int sw = ag_slen(ti->stat) * 6;
        ag_text(ix + iw - sw - 4, ty + 4, ti->stat, AG_MUTED);

        if (clicked && ag_hit(mx, my, ix, ty, iw, 15)) {
            g_tool = t;
        }
    }

    /* Section 3: Sim Controls (Pause, Speed 1x/2x, Lighting Cycle) */
    if (ag_button(ix, 250, 50, 17, g_paused ? "PLAY" : "PAUSE",
                  !g_paused, AG_OK, clicked, mx, my)) {
        g_paused = !g_paused;
        set_toast(g_paused ? "SIM PAUSED" : "SIM RUNNING", AG_ACCENT, 1400);
    }
    if (ag_button(ix + 53, 250, 44, 17, g_speed == 2 ? "2x" : "1x",
                  g_speed == 2, AG_WARN, clicked, mx, my)) {
        g_speed = (g_speed == 1) ? 2 : 1;
        set_toast(g_speed == 2 ? "SPEED 2x" : "SPEED 1x", AG_ACCENT, 1400);
    }
    const char *lmode_lbl = (g_city.light_mode == LIGHT_AUTO) ? "CYCLE"
                          : (g_city.light_mode == LIGHT_DAY ? "DAY" : "NIGHT");
    if (ag_button(ix + 100, 250, 54, 17, lmode_lbl,
                  g_city.light_mode == LIGHT_NIGHT, AG_ACCENT2, clicked, mx, my)) {
        g_city.light_mode = (g_city.light_mode + 1) % 3;
        set_toast(g_city.light_mode == LIGHT_AUTO ? "LIGHT: AUTO CYCLE"
                  : (g_city.light_mode == LIGHT_DAY ? "LIGHT: DAY" : "LIGHT: NIGHT"),
                  AG_ACCENT, 1600);
    }

    /* Section 4: File I/O (Save, Load, Export BMP) */
    if (ag_button(ix, 271, 49, 17, "SAVE", 0, AG_OK, clicked, mx, my)) {
        char saved[64];
        saved[0] = 0;
        long rc = save_city_file(&g_city, (const char *)0, saved, (int)sizeof(saved));
        if (rc >= 0) {
            ag_scpy(g_cur_save_path, saved, (int)sizeof(g_cur_save_path));
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "SAVED ");
            str_cat(msg, (int)sizeof(msg), saved);
            set_toast(msg, AG_OK, 2800);
        } else {
            set_toast("SAVE FAILED (VIBEFS)", AG_DANGER, 2400);
        }
    }
    if (ag_button(ix + 52, 271, 49, 17, "LOAD", 0, AG_ACCENT, clicked, mx, my)) {
        long rc = load_city_file(&g_city, g_cur_save_path);
        if (rc >= 0) {
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "LOADED ");
            str_cat(msg, (int)sizeof(msg), g_cur_save_path);
            set_toast(msg, AG_OK, 2600);
        } else {
            set_toast("NO SAVED CITY FOUND", AG_WARN, 2200);
        }
    }
    if (ag_button(ix + 104, 271, 50, 17, "BMP", 0, AG_ACCENT2, clicked, mx, my)) {
        char saved[64];
        saved[0] = 0;
        long rc = export_city_bmp((const char *)0, saved, (int)sizeof(saved));
        if (rc >= 0) {
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "BMP ");
            str_cat(msg, (int)sizeof(msg), saved);
            set_toast(msg, AG_OK, 2800);
        } else {
            set_toast("BMP EXPORT FAILED", AG_DANGER, 2400);
        }
    }

    /* Section 5: Town Presets */
    if (ag_button(ix, 292, 75, 17, "STARTER", 0, AG_ACCENT, clicked, mx, my)) {
        load_starter_town(&g_city);
        set_toast("STARTER TOWN LOADED", AG_ACCENT, 2000);
    }
    if (ag_button(ix + 79, 292, 75, 17, "SANDBOX", 0, AG_WARN, clicked, mx, my)) {
        load_sandbox_map(&g_city);
        set_toast("NEW RIVERSIDE SANDBOX ($800)", AG_ACCENT, 2000);
    }

    /* Section 6: Cursor Tile Inspector */
    ag_panel(ix, 314, iw, 19, AG_WELL, AG_BORDER);
    unsigned char cur_t = g_city.tiles[g_cur_y][g_cur_x];
    char insp[32];
    insp[0] = 0;
    str_cat(insp, (int)sizeof(insp), "(");
    str_cat_int(insp, (int)sizeof(insp), g_cur_x);
    str_cat(insp, (int)sizeof(insp), ",");
    str_cat_int(insp, (int)sizeof(insp), g_cur_y);
    str_cat(insp, (int)sizeof(insp), ") ");
    str_cat(insp, (int)sizeof(insp), cur_t < TILE_COUNT ? g_tile_names[cur_t] : "?");
    ag_text_clip(ix + 5, 320, iw - 10, insp, AG_TEXT);

    /* Bottom Status Bar (tints toast messages using g_toast_color) */
    char rstat[32];
    rstat[0] = 0;
    str_cat(rstat, (int)sizeof(rstat), "Tool:");
    str_cat(rstat, (int)sizeof(rstat), g_tools[g_tool].name);
    str_cat(rstat, (int)sizeof(rstat), " $");
    str_cat_int(rstat, (int)sizeof(rstat), g_tools[g_tool].cost);

    if (g_toast_ttl > 0 && g_toast[0]) {
        ag_statusbar((const char *)0, rstat);
        ag_rect(4, AG_H - 13, 3, 9, g_toast_color);
        ag_text_clip(11, AG_H - 12, AG_W - 145, g_toast, g_toast_color);
    } else {
        ag_statusbar(
            "1-7:Tool Click/WASD+Ent:Build Spc:Pause X:1x/2x N:Light Shift+S:Save O:Load E:BMP Q:Quit",
            rstat);
    }
}

/* --- Allocation, CLI Help & Self-Test --- */
static int alloc_buffers(int open_canvas) {
    if (open_canvas) {
        return ag_init();
    }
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

static void print_usage(void) {
    vibe_print(
        "VibeCity - Isometric Miniature City Builder & Economy Simulation (640x360)\n"
        "Usage: vibecity [--help | --self-test]\n"
        "  (no args)    Launch interactive 640x360 isometric city builder\n"
        "  --help       Print this usage guide\n"
        "  --self-test  Build starter town, step 20 economy ticks, test map save/load\n"
        "               (/home/user/vibecity-test.map) and BMP (/home/user/vibecity-test.bmp)\n"
        "\n"
        "Interactive Controls:\n"
        "  Click tile   Build selected tool on exact isometric tile\n"
        "  w/a/s/d      Move isometric cursor (or i/j/k/l) + Enter to build\n"
        "  1-7 / Tab    Select tool (Road, House, Tower, Shop, Solar, Park, Bulldoze)\n"
        "  Space        Pause / Resume economy & traffic simulation\n"
        "  x            Toggle 1x / 2x simulation speed\n"
        "  n            Cycle Day/Night lighting (Auto / Day / Night)\n"
        "  Shift+S      Save city map (/home/user/city.map)\n"
        "  o            Load saved city map (/home/user/city.map)\n"
        "  e            Export viewport screenshot (/home/user/vibecity.bmp)\n"
        "  r / c        Reload Starter Town / New Riverside Sandbox\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_buffers(0) < 0) {
        vibe_print("vibecity: FAIL alloc\n");
        return 1;
    }

    /* 1. Build starter riverside town */
    load_starter_town(&g_city);
    int init_pop = g_city.population;
    int init_funds = g_city.funds;
    int init_day = g_city.day;

    /* 2. Verify exact inverse isometric picking across all 144 tiles */
    for (int gy = 0; gy < MAP_N; ++gy) {
        for (int gx = 0; gx < MAP_N; ++gx) {
            int cx, cy, px = -1, py = -1;
            iso_tile_center(gx, gy, &cx, &cy);
            if (!iso_pick(cx, cy, &px, &py) || px != gx || py != gy) {
                vibe_print("vibecity: FAIL iso pick\n");
                return 1;
            }
        }
    }

    /* 3. Step 20 economy ticks and verify population & treasury growth */
    for (int i = 0; i < 20; ++i) {
        step_economy_tick(&g_city);
        g_city.tod_phase = (g_city.tod_phase + 90) % 3600;
        g_anim_ms += 150u;
        update_vehicles(&g_city, 150);
    }
    if (g_city.day != init_day + 20 ||
        g_city.population <= init_pop ||
        g_city.funds <= init_funds ||
        g_city.power_supply < g_city.power_demand ||
        g_city.happiness < 60) {
        vibe_print("vibecity: FAIL economy growth\n");
        return 1;
    }

    /* 4. Save & load roundtrip on /home/user/vibecity-test.map */
    CityState expected;
    vc_copy_city(&expected, &g_city);

    const char *map_path = "/home/user/vibecity-test.map";
    long s_rc = save_city_file(&g_city, map_path, (char *)0, 0);
    if (s_rc >= 0) {
        load_sandbox_map(&g_city);
        long l_rc = load_city_file(&g_city, map_path);
        if (l_rc <= 0 ||
            g_city.funds != expected.funds ||
            g_city.population != expected.population ||
            g_city.happiness != expected.happiness ||
            g_city.day != expected.day ||
            vu_memcmp(g_city.tiles, expected.tiles, sizeof(g_city.tiles)) != 0) {
            vibe_print("vibecity: FAIL map roundtrip\n");
            return 1;
        }
    } else if (s_rc == -VIBE_EEXIST) {
        /* Idempotent re-run: verify existing file loads & memory roundtrip matches */
        CityState disk_city;
        if (load_city_file(&disk_city, map_path) <= 0) {
            vibe_print("vibecity: FAIL existing map load\n");
            return 1;
        }
        char mbuf[1024];
        int mlen = serialize_city(&expected, mbuf, (int)sizeof(mbuf));
        CityState mem_city;
        if (mlen <= 0 || !deserialize_city(&mem_city, mbuf, mlen) ||
            mem_city.funds != expected.funds ||
            mem_city.population != expected.population ||
            vu_memcmp(mem_city.tiles, expected.tiles, sizeof(mem_city.tiles)) != 0) {
            vibe_print("vibecity: FAIL map serialize\n");
            return 1;
        }
        vc_copy_city(&g_city, &expected);
        init_vehicles(&g_city);
    } else {
        vibe_print("vibecity: FAIL save map\n");
        return 1;
    }

    /* 5. Render both night lighting and sunny day frames & verify visual output */
    g_city.light_mode = LIGHT_NIGHT;
    render_and_handle_ui(0, 0, 0);
    int warm_glow_px = 0;
    for (int y = VIEW_Y; y < VIEW_Y + VIEW_H; ++y) {
        for (int x = VIEW_X; x < VIEW_X + VIEW_W; ++x) {
            unsigned px = ag_getpx(x, y);
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8) & 255u);
            int b = (int)(px & 255u);
            if (r >= 210 && g >= 160 && b <= 160) ++warm_glow_px;
        }
    }
    if (warm_glow_px < 20) {
        vibe_print("vibecity: FAIL night windows\n");
        return 1;
    }

    g_city.light_mode = LIGHT_DAY;
    render_and_handle_ui(0, 0, 0);
    int green_px = 0, blue_px = 0;
    for (int y = VIEW_Y; y < VIEW_Y + VIEW_H; y += 2) {
        for (int x = VIEW_X; x < VIEW_X + VIEW_W; x += 2) {
            unsigned px = ag_getpx(x, y);
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8) & 255u);
            int b = (int)(px & 255u);
            if (g > r + 20 && g > b + 15) ++green_px;
            if (b > r + 30 && b > 120) ++blue_px;
        }
    }
    if (green_px < 200 || blue_px < 200) {
        vibe_print("vibecity: FAIL day render\n");
        return 1;
    }

    /* 6. Export 24-bit BMP screenshot to /home/user/vibecity-test.bmp */
    const char *bmp_path = "/home/user/vibecity-test.bmp";
    long b_rc = export_city_bmp(bmp_path, (char *)0, 0);
    if (b_rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(bmp_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(bmp_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibecity: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (b_rc < 54) {
        vibe_print("vibecity: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibecity: OK\n");
    return 0;
}

/* --- Interactive Entrypoint --- */
int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibecity: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_buffers(1) < 0) {
        vibe_print("vibecity: unable to open 640x360 canvas\n");
        return 1;
    }

    load_starter_town(&g_city);
    set_toast("WELCOME TO VIBECITY! CLICK OR WASD+ENT", AG_ACCENT, 3000);

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;
    int sim_accum_ms = 0;
    int running = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k >= '1' && k <= '7') {
                g_tool = (int)(k - '1');
            } else if (k == '\t') {
                g_tool = (g_tool + 1) % TOOL_COUNT;
            } else if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                if (g_cur_y > 0) --g_cur_y;
            } else if (k == 's' || k == 'k' || k == 'K') {
                if (g_cur_y + 1 < MAP_N) ++g_cur_y;
            } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                if (g_cur_x > 0) --g_cur_x;
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                if (g_cur_x + 1 < MAP_N) ++g_cur_x;
            } else if (k == '\n' || k == '\r') {
                apply_tool(&g_city, g_cur_x, g_cur_y, g_tool, 1);
            } else if (k == ' ') {
                g_paused = !g_paused;
                set_toast(g_paused ? "SIM PAUSED" : "SIM RUNNING", AG_ACCENT, 1400);
            } else if (k == 'x' || k == 'X' || k == '+' || k == '=' || k == '-') {
                g_speed = (g_speed == 1) ? 2 : 1;
                set_toast(g_speed == 2 ? "SPEED 2x" : "SPEED 1x", AG_ACCENT, 1400);
            } else if (k == 'n' || k == 'N') {
                g_city.light_mode = (g_city.light_mode + 1) % 3;
                set_toast(g_city.light_mode == LIGHT_AUTO ? "LIGHT: AUTO CYCLE"
                          : (g_city.light_mode == LIGHT_DAY ? "LIGHT: DAY" : "LIGHT: NIGHT"),
                          AG_ACCENT, 1600);
            } else if (k == 'S' || k == 19) {
                char saved[64];
                saved[0] = 0;
                long rc = save_city_file(&g_city, (const char *)0, saved, (int)sizeof(saved));
                if (rc >= 0) {
                    ag_scpy(g_cur_save_path, saved, (int)sizeof(g_cur_save_path));
                    char msg[64];
                    msg[0] = 0;
                    str_cat(msg, (int)sizeof(msg), "SAVED ");
                    str_cat(msg, (int)sizeof(msg), saved);
                    set_toast(msg, AG_OK, 2800);
                } else {
                    set_toast("SAVE FAILED (VIBEFS)", AG_DANGER, 2400);
                }
            } else if (k == 'o' || k == 'O') {
                long rc = load_city_file(&g_city, g_cur_save_path);
                if (rc >= 0) {
                    char msg[64];
                    msg[0] = 0;
                    str_cat(msg, (int)sizeof(msg), "LOADED ");
                    str_cat(msg, (int)sizeof(msg), g_cur_save_path);
                    set_toast(msg, AG_OK, 2600);
                } else {
                    set_toast("NO SAVED CITY FOUND", AG_WARN, 2200);
                }
            } else if (k == 'e' || k == 'E') {
                char saved[64];
                saved[0] = 0;
                long rc = export_city_bmp((const char *)0, saved, (int)sizeof(saved));
                if (rc >= 0) {
                    char msg[64];
                    msg[0] = 0;
                    str_cat(msg, (int)sizeof(msg), "BMP ");
                    str_cat(msg, (int)sizeof(msg), saved);
                    set_toast(msg, AG_OK, 2800);
                } else {
                    set_toast("BMP EXPORT FAILED", AG_DANGER, 2400);
                }
            } else if (k == 'r' || k == 'R') {
                load_starter_town(&g_city);
                set_toast("STARTER TOWN LOADED", AG_ACCENT, 2000);
            } else if (k == 'c' || k == 'C') {
                load_sandbox_map(&g_city);
                set_toast("NEW RIVERSIDE SANDBOX ($800)", AG_ACCENT, 2000);
            }
        }
        if (!running) break;

        /* 2. Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long x = vibe_mouse_x();
            long y = vibe_mouse_y();
            if (x < 0 || y < 0) break;
            mx = (int)x;
            my = (int)y;
            clicked = 1;
        }

        /* 3. Advance simulation clock, economy, day/night cycle & moving traffic */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 25;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 0 || dt > 100) dt = 25;

        g_anim_ms += (unsigned)dt;
        if (g_toast_ttl > 0) {
            g_toast_ttl -= dt;
            if (g_toast_ttl < 0) g_toast_ttl = 0;
        }
        update_popups(dt);

        if (!g_paused) {
            int sim_dt = dt * g_speed;
            update_vehicles(&g_city, sim_dt);

            if (g_city.light_mode == LIGHT_AUTO) {
                /* Full 3600-unit day/night cycle in ~24 seconds at 1x */
                int phase_step = (sim_dt * 15) / 100;
                if (phase_step < 1) phase_step = 1;
                g_city.tod_phase = (g_city.tod_phase + phase_step) % 3600;
            }

            sim_accum_ms += sim_dt;
            if (sim_accum_ms >= 1800) {
                sim_accum_ms -= 1800;
                step_economy_tick(&g_city);
            }
        }

        /* 4. Render frame & present to 640x360 canvas */
        render_and_handle_ui(clicked, mx, my);
        if (ag_present() < 0) break;

        vibe_sleep(20u);
    }

    return 0;
}
