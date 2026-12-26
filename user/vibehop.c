/* VibeHop - 60 FPS 2D Pixel Platformer & Built-In Interactive Tile Level Editor.
 * Native freestanding x86-64 ELF64 graphical application (640x360) for VibeOS.
 * Pure integer fixed-point math, zero host libc; uses art_gfx.h & vibe_util.h. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- World, Viewport & Physics Constants (Pure Integer Q8 Fixed-Point) --- */
#define WORLD_W         32
#define WORLD_H         16
#define TILE_SZ         16
#define VP_X            8
#define VP_Y            30
#define VP_W            (WORLD_W * TILE_SZ)  /* 512 */
#define VP_H            (WORLD_H * TILE_SZ)  /* 256 */

#define FP              256                  /* 1 pixel = 256 sub-pixels */
#define HERO_W          12
#define HERO_H          14
#define BOT_W           14
#define BOT_H           14

#define GRAVITY         48                   /* 0.1875 px/frame^2 */
#define MAX_FALL_VY     1600                 /* 6.25 px/frame */
#define MAX_RUN_VX      640                  /* 2.50 px/frame */
#define ACCEL_GROUND    96
#define ACCEL_AIR       64
#define FRIC_GROUND     104
#define FRIC_AIR        24
#define JUMP_VY         (-1120)              /* ~3.18 tiles single jump */
#define DJUMP_VY        (-980)               /* ~2.44 tiles double jump */
#define JUMPPAD_VY      (-1680)              /* ~7.17 tiles super bounce */
#define STOMP_VY        (-1020)              /* ~2.64 tiles stomp bounce */

#define COYOTE_FRAMES   7
#define JUMP_BUF_FRAMES 8
#define HOLD_KEY_TICKS  14

#define BOT_SPEED       200                  /* ~0.78 px/frame */
#define PLAT_SPEED      220                  /* ~0.86 px/frame */
#define PLAT_H          8
#define PLAT_RANGE_PX   48

#define NUM_LEVELS      5
#define NUM_THEMES      3
#define MAX_BOTS        24
#define MAX_PLATS       16
#define MAX_PARTICLES   128
#define MAX_FLOATS      16

/* --- Tile IDs --- */
enum TileType {
    TILE_EMPTY   = 0,
    TILE_BRICK   = 1,
    TILE_GRASS   = 2,
    TILE_JUMPPAD = 3,
    TILE_SPIKE   = 4,
    TILE_COIN    = 5,
    TILE_BOT     = 6,
    TILE_MOVER   = 7,
    TILE_START   = 8,
    TILE_PORTAL  = 9,
    TILE_COUNT   = 10
};

enum AppMode {
    MODE_PLAY   = 0,
    MODE_EDITOR = 1
};

enum PlayState {
    PSTATE_ACTIVE  = 0,
    PSTATE_CLEARED = 1,
    PSTATE_GAMEOVER = 2,
    PSTATE_VICTORY = 3
};

enum ThemeId {
    THEME_SUNSET = 0,
    THEME_CYBER  = 1,
    THEME_DAWN   = 2
};

/* --- Data Structures --- */
typedef struct {
    char name[32];
    int theme;
    unsigned char tiles[WORLD_H][WORLD_W];
} LevelMap;

typedef struct {
    int x, y;              /* Q8 top-left of HERO_W x HERO_H hitbox */
    int vx, vy;            /* Q8 velocity */
    int facing;            /* -1 left, +1 right */
    int on_ground;
    int on_plat;           /* -1 or moving platform index */
    int coyote_ticks;
    int jump_buf_ticks;
    int djump_avail;
    int djump_flash;
    int invuln_ticks;
    int run_phase;
    int squash_ticks;
} Hero;

typedef struct {
    int alive;
    int x, y;              /* Q8 top-left of BOT_W x BOT_H */
    int vx, vy;
    int dir;               /* -1 or +1 */
    int anim;
} PatrolBot;

typedef struct {
    int active;
    int x, y;              /* Q8 top-left */
    int w;                 /* pixels */
    int vx;                /* Q8 per frame */
    int dx;                /* Q8 actual delta this frame */
    int min_x, max_x;      /* Q8 travel limits */
    int origin_tx, origin_ty;
} MovingPlat;

typedef struct {
    int active;
    int x, y;              /* Q8 world coords */
    int vx, vy;            /* Q8 velocity */
    int life, max_life;
    int size;
    int grav;
    unsigned color;
} Particle;

typedef struct {
    int active;
    int x, y;              /* pixel coords in viewport */
    int life;
    unsigned color;
    char text[12];
} FloatText;

typedef struct {
    const char *name;
    unsigned sky_top;
    unsigned sky_mid;
    unsigned sky_hor;
    unsigned sun_top;
    unsigned sun_bot;
    unsigned sun_glow;
    unsigned mtn_far;
    unsigned mtn_far_hi;
    unsigned mtn_mid;
    unsigned mtn_mid_hi;
    unsigned mtn_near;
    unsigned cloud_col;
    unsigned brick_a;
    unsigned brick_b;
    unsigned brick_hi;
    unsigned brick_mortar;
    unsigned grass_top;
    unsigned grass_mid;
    unsigned grass_dark;
    unsigned dirt_a;
    unsigned dirt_b;
} ThemePalette;

static const ThemePalette k_themes[NUM_THEMES] = {
    { /* 0: SUNSET RIDGE */
        "SUNSET",
        0x161233u, 0x622359u, 0xf27d42u,
        0xffe478u, 0xff5268u, 0xff9254u,
        0x361d4fu, 0x70346cu,
        0x25173eu, 0x562958u,
        0x16102au,
        0xffa778u,
        0x7a483fu, 0x663a33u, 0xa86c58u, 0x3b2121u,
        0x4ade80u, 0x22c55eu, 0x15803du,
        0x6b442eu, 0x543322u
    },
    { /* 1: CYBER NIGHT */
        "CYBER",
        0x060a17u, 0x101c3eu, 0x2f1850u,
        0x38bdf8u, 0xc084fcu, 0x6366f1u,
        0x121d3cu, 0x25407au,
        0x0d1730u, 0x1e3a68u,
        0x080f20u,
        0x4f46e5u,
        0x2a354eu, 0x1f283du, 0x475c82u, 0x111726u,
        0x2dd4bfu, 0x0d9488u, 0x115e59u,
        0x252f47u, 0x1a2234u
    },
    { /* 2: GOLDEN DAWN */
        "DAWN",
        0x0e193bu, 0x4a2968u, 0xf2aa44u,
        0xfff2a6u, 0xf59e0bu, 0xfbbf24u,
        0x331f52u, 0x733c6eu,
        0x231740u, 0x572d5eu,
        0x150e29u,
        0xfcd34du,
        0x6c584cu, 0x59473du, 0x9c826cu, 0x332822u,
        0x86efacu, 0x34d399u, 0x059669u,
        0x5e493eu, 0x47362du
    }
};

static const char *const k_tile_names[TILE_COUNT] = {
    "AIR", "BRK", "GRS", "PAD", "SPK", "CN", "BOT", "MOV", "STR", "EXT"
};

static const char *const k_tile_long[TILE_COUNT] = {
    "ERASE AIR", "STONE BRICK", "GRASS TOP", "JUMP PAD", "SPIKE/LAVA",
    "GOLD COIN", "PATROL BOT", "MOVING PLAT", "START FLAG", "EXIT PORTAL"
};

static const char k_tile_chars[TILE_COUNT] = {
    '.', '#', 'G', '^', 'X', 'C', 'B', 'M', 'S', 'P'
};

/* --- 5 Progressive Handcrafted 32x16 Levels --- */
static const char *const k_level_names[NUM_LEVELS] = {
    "SUNRISE MEADOW",
    "NEON ROOFTOPS",
    "SPRING CANYON",
    "CYBER FACTORY",
    "SKY CITADEL"
};

static const int k_level_themes[NUM_LEVELS] = {
    THEME_SUNSET, THEME_CYBER, THEME_SUNSET, THEME_CYBER, THEME_DAWN
};

static const char *const k_levels[NUM_LEVELS][WORLD_H] = {
    { /* Level 1: SUNRISE MEADOW */
        "................................",
        "................................",
        "................................",
        "................................",
        "................................",
        "....................C.C......P..",
        ".............C.C...GGGGG...GGGGG",
        "............GGGGG..........#####",
        "......C.C.......................",
        ".....GGGGG......................",
        "...........C....................",
        "..........GGGG..................",
        "................................",
        ".S..C.C........B......B..^......",
        "GGGGGGGG..GGGGGGGG..GGGGGGGGGGGG",
        "########XX########XX############"
    },
    { /* Level 2: NEON ROOFTOPS */
        "................................",
        "................................",
        "................................",
        "................................",
        "............C.C..............P..",
        "...........#####...........#####",
        ".....................M..........",
        "................................",
        "................................",
        "..............C.C...............",
        "...............B.^..........C...",
        ".............#####..M....^..B...",
        ".........................#######",
        ".S...C...M......................",
        "#######.........................",
        "#######XXXXXXXXXXXXXXXXXXXXXXXXX"
    },
    { /* Level 3: SPRING CANYON */
        "................................",
        "................................",
        "...........C.C.C................",
        "..........GGGGGG................",
        "................................",
        ".........................C...P..",
        ".........C..............C..GGGGG",
        "........C.C................#####",
        "..............B..^.........#####",
        "............GGGGGG..M......#####",
        ".S..C......................#####",
        "GGGGG..................^...#####",
        "#####..^..............###..#####",
        "#####.###.............###..#####",
        "#####.###.............###..#####",
        "#####X###XXXXXXXXXXXXX###XX#####"
    },
    { /* Level 4: CYBER FACTORY */
        "................................",
        "................................",
        "........C......C.......C........",
        "...........X...B...X....B....P..",
        ".....###########################",
        "................................",
        "................................",
        "...........C..C.................",
        "..^..........B..........C.......",
        "####..M...######..M...######....",
        "................................",
        "................................",
        ".....C.......C........C.........",
        ".S...........B........B......^..",
        "########XX########XX############",
        "################################"
    },
    { /* Level 5: SKY CITADEL */
        "................................",
        "................................",
        "................................",
        "..............C..C...C.C...B..P.",
        ".....C..C......B.........GGGGGGG",
        "......B......GGGGGG..M..........",
        "....GGGGGG......................",
        "................................",
        "...................C.C..........",
        "....................X.^.........",
        "............C.C...GGGGG.........",
        "...........^.B..........^.......",
        ".S.....M..GGGGG........###......",
        "GGGGG...........................",
        "#####...........................",
        "#####XXXXXXXXXXXXXXXXXXXXXXXXXXX"
    }
};

/* --- Global Application State --- */
static LevelMap cur_map;
static LevelMap edit_map;
static unsigned char play_tiles[WORLD_H][WORLD_W];
static unsigned char pad_anim[WORLD_H][WORLD_W];

static Hero hero;
static PatrolBot bots[MAX_BOTS];
static int num_bots = 0;
static MovingPlat plats[MAX_PLATS];
static int num_plats = 0;
static Particle parts[MAX_PARTICLES];
static FloatText floats[MAX_FLOATS];

static int app_mode = MODE_PLAY;
static int play_state = PSTATE_ACTIVE;
static int cur_level = 0;          /* 0..4 handcrafted, or -1 custom */
static int custom_mode = 0;        /* 1 if playing edited/loaded custom map */
static int editor_brush = TILE_BRICK;
static int editor_cursor_tx = 16;
static int editor_cursor_ty = 8;

static int level_cleared_flags[NUM_LEVELS];
static int total_coins = 0;
static int coins_got = 0;
static int bots_stomped = 0;
static int score = 0;
static int lives = 3;
static unsigned level_ms = 0u;
static unsigned frame_tick = 0u;
static int shake_ticks = 0;
static int sfx_enabled = 1;
static int want_quit = 0;

static int move_left_ticks = 0;
static int move_right_ticks = 0;
static int start_tx = 1;
static int start_ty = 13;

static char toast_msg[80];
static unsigned toast_col = AG_ACCENT;
static int toast_ticks = 0;
static char last_vmap_path[64];
static unsigned rng_state = 0x51a7c3d9u;

/* --- Small String & RNG Helpers --- */
static unsigned next_rng(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static int rng_range(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(next_rng() % (unsigned)(hi - lo + 1));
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

static void set_toast(const char *msg, unsigned col, int ticks) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_col = col;
    toast_ticks = ticks;
}

static void format_time_short(char *out, unsigned ms) {
    unsigned tenths = (ms / 100u) % 10u;
    unsigned total_s = ms / 1000u;
    unsigned sec = total_s % 60u;
    unsigned min = total_s / 60u;
    if (min > 99u) min = 99u;
    out[0] = (char)('0' + (min / 10u));
    out[1] = (char)('0' + (min % 10u));
    out[2] = ':';
    out[3] = (char)('0' + (sec / 10u));
    out[4] = (char)('0' + (sec % 10u));
    out[5] = '.';
    out[6] = (char)('0' + tenths);
    out[7] = 0;
}

/* --- Optional Retro Chiptune SFX (Silent During Self-Test or Mute) --- */
static void play_sfx(unsigned voice, unsigned wave, unsigned freq, unsigned vol, unsigned ms) {
    if (!sfx_enabled) return;
    (void)vibe_audio_synth(voice, 0u, wave, freq, vol, ms);
}

static void sfx_jump(void)     { play_sfx(0u, 1u, 370u, 55u, 75u); }
static void sfx_djump(void)    { play_sfx(0u, 3u, 620u, 62u, 90u); }
static void sfx_coin(void)     { play_sfx(1u, 3u, 988u, 65u, 95u); }
static void sfx_pad(void)      { play_sfx(0u, 2u, 520u, 70u, 140u); }
static void sfx_stomp(void)    { play_sfx(2u, 1u, 260u, 70u, 100u); }
static void sfx_hurt(void)     { play_sfx(2u, 2u, 130u, 75u, 180u); }
static void sfx_clear(void)    {
    play_sfx(0u, 3u, 523u, 65u, 160u);
    play_sfx(1u, 3u, 659u, 65u, 200u);
    play_sfx(2u, 3u, 784u, 70u, 260u);
}

/* --- Tile Helper Functions --- */
static int char_to_tile(char c) {
    for (int i = 0; i < TILE_COUNT; ++i) {
        if (k_tile_chars[i] == c) return i;
    }
    return -1;
}

static int tile_is_solid(int t) {
    return t == TILE_BRICK || t == TILE_GRASS || t == TILE_JUMPPAD;
}

static int tile_at(int tx, int ty) {
    if (tx < 0 || tx >= WORLD_W) return TILE_BRICK;
    if (ty < 0) return TILE_EMPTY;
    if (ty >= WORLD_H) return TILE_EMPTY;
    return (int)play_tiles[ty][tx];
}

/* --- Particles & Floating Text --- */
static void spawn_particle(int wx_fp, int wy_fp, int vx, int vy, int life,
                           int size, int grav, unsigned color) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (!parts[i].active) {
            parts[i].active = 1;
            parts[i].x = wx_fp;
            parts[i].y = wy_fp;
            parts[i].vx = vx;
            parts[i].vy = vy;
            parts[i].life = life;
            parts[i].max_life = life > 0 ? life : 1;
            parts[i].size = size;
            parts[i].grav = grav;
            parts[i].color = color;
            return;
        }
    }
}

static void spawn_burst(int wx_fp, int wy_fp, int count, int speed, int grav,
                        unsigned c0, unsigned c1) {
    for (int i = 0; i < count; ++i) {
        int ang = rng_range(0, 359);
        int spd = rng_range(speed / 3, speed);
        int vx = (ag_cos256(ang) * spd) >> 8;
        int vy = (ag_sin256(ang) * spd) >> 8;
        int life = rng_range(12, 26);
        int sz = rng_range(1, 3);
        unsigned col = (i & 1) ? c1 : c0;
        spawn_particle(wx_fp, wy_fp, vx, vy, life, sz, grav, col);
    }
}

static void spawn_float(int px, int py, const char *text, unsigned col) {
    for (int i = 0; i < MAX_FLOATS; ++i) {
        if (!floats[i].active) {
            floats[i].active = 1;
            floats[i].x = px;
            floats[i].y = py;
            floats[i].life = 36;
            floats[i].color = col;
            ag_scpy(floats[i].text, text, (int)sizeof(floats[i].text));
            return;
        }
    }
}

static void update_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (!parts[i].active) continue;
        parts[i].x += parts[i].vx;
        parts[i].y += parts[i].vy;
        parts[i].vy += parts[i].grav;
        parts[i].vx = (parts[i].vx * 244) >> 8;
        if (--parts[i].life <= 0) parts[i].active = 0;
    }
    for (int i = 0; i < MAX_FLOATS; ++i) {
        if (!floats[i].active) continue;
        if ((floats[i].life & 1) == 0) floats[i].y -= 1;
        if (--floats[i].life <= 0) floats[i].active = 0;
    }
}

/* --- .vmap Serialize / Parse / Save / Load --- */
static int vmap_serialize(const LevelMap *m, char *out, int cap) {
    if (!m || !out || cap < 64) return -1;
    out[0] = 0;
    str_cat(out, cap, "VIBEHOP_MAP 1\n");
    str_cat(out, cap, "NAME ");
    str_cat(out, cap, m->name[0] ? m->name : "CUSTOM LEVEL");
    str_cat(out, cap, "\nTHEME ");
    str_cat_int(out, cap, (long)ag_clamp(m->theme, 0, NUM_THEMES - 1));
    str_cat(out, cap, "\n");
    int pos = ag_slen(out);
    for (int y = 0; y < WORLD_H; ++y) {
        if (pos + WORLD_W + 2 >= cap) return -1;
        for (int x = 0; x < WORLD_W; ++x) {
            unsigned char t = m->tiles[y][x];
            if (t >= TILE_COUNT) t = TILE_EMPTY;
            out[pos++] = k_tile_chars[t];
        }
        out[pos++] = '\n';
    }
    out[pos] = 0;
    return pos;
}

static int vmap_parse(const char *buf, int len, LevelMap *out) {
    if (!buf || len < 32 || !out) return 0;
    vu_memset(out, 0, sizeof(*out));
    ag_scpy(out->name, "CUSTOM LEVEL", (int)sizeof(out->name));
    out->theme = THEME_SUNSET;

    int i = 0;
    /* Expect header "VIBEHOP_MAP" */
    if (len < 11 || vu_strncmp(buf, "VIBEHOP_MAP", 11) != 0) return 0;
    while (i < len && buf[i] != '\n') ++i;
    if (i < len && buf[i] == '\n') ++i;

    int row = 0;
    while (i < len && row < WORLD_H) {
        int line_start = i;
        while (i < len && buf[i] != '\n') ++i;
        int line_end = i;
        if (line_end > line_start && buf[line_end - 1] == '\r') --line_end;
        if (i < len && buf[i] == '\n') ++i;

        int llen = line_end - line_start;
        if (llen == 0) continue;

        if (row == 0 && llen >= 5 && vu_strncmp(buf + line_start, "NAME ", 5) == 0) {
            int nlen = llen - 5;
            if (nlen >= (int)sizeof(out->name)) nlen = (int)sizeof(out->name) - 1;
            for (int k = 0; k < nlen; ++k) {
                char c = buf[line_start + 5 + k];
                out->name[k] = (c >= 32 && c <= 126) ? c : ' ';
            }
            out->name[nlen] = 0;
            continue;
        }
        if (row == 0 && llen >= 6 && vu_strncmp(buf + line_start, "THEME ", 6) == 0) {
            int tv = buf[line_start + 6] - '0';
            if (tv >= 0 && tv < NUM_THEMES) out->theme = tv;
            continue;
        }

        if (llen < WORLD_W) return 0;
        for (int x = 0; x < WORLD_W; ++x) {
            int tid = char_to_tile(buf[line_start + x]);
            if (tid < 0) return 0;
            out->tiles[row][x] = (unsigned char)tid;
        }
        ++row;
    }
    return row == WORLD_H;
}

static void make_vmap_path(char *out, int cap, int idx) {
    out[0] = 0;
    str_cat(out, cap, "/home/user/level");
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_int(out, cap, (long)idx);
    }
    str_cat(out, cap, ".vmap");
}

static int save_vmap_file(const LevelMap *m, char *saved_path, int path_cap) {
    char buf[1024];
    int len = vmap_serialize(m, buf, (int)sizeof(buf));
    if (len <= 0) return -VIBE_EINVAL;

    char path[64];
    for (int idx = 1; idx <= 16; ++idx) {
        make_vmap_path(path, (int)sizeof(path), idx);
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) {
            ag_scpy(saved_path, path, path_cap);
            ag_scpy(last_vmap_path, path, (int)sizeof(last_vmap_path));
            return 0;
        }
        if (rc != -VIBE_EEXIST) return (int)rc;
    }
    return -VIBE_EEXIST;
}

static int load_vmap_file(LevelMap *out, char *loaded_path, int path_cap) {
    char buf[1024];
    char path[64];
    int found_idx = -1;
    LevelMap latest;
    vu_memset(&latest, 0, sizeof(latest));

    for (int idx = 1; idx <= 16; ++idx) {
        make_vmap_path(path, (int)sizeof(path), idx);
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            LevelMap tmp;
            if (vmap_parse(buf, (int)n, &tmp)) {
                vu_memcpy(&latest, &tmp, sizeof(latest));
                found_idx = idx;
                ag_scpy(loaded_path, path, path_cap);
            }
        } else if (idx > 2 && found_idx > 0) {
            break;
        }
    }
    if (found_idx < 0) return -VIBE_ENOENT;
    vu_memcpy(out, &latest, sizeof(*out));
    ag_scpy(last_vmap_path, loaded_path, (int)sizeof(last_vmap_path));
    return 0;
}

/* --- Load Handcrafted Level & Spawn Runtime Entities --- */
static void load_builtin_into_map(int lvl_idx, LevelMap *dst) {
    lvl_idx = ag_clamp(lvl_idx, 0, NUM_LEVELS - 1);
    vu_memset(dst, 0, sizeof(*dst));
    ag_scpy(dst->name, k_level_names[lvl_idx], (int)sizeof(dst->name));
    dst->theme = k_level_themes[lvl_idx];
    for (int y = 0; y < WORLD_H; ++y) {
        const char *row = k_levels[lvl_idx][y];
        for (int x = 0; x < WORLD_W; ++x) {
            int tid = char_to_tile(row[x]);
            dst->tiles[y][x] = (unsigned char)(tid >= 0 ? tid : TILE_EMPTY);
        }
    }
}

static void spawn_hero_at_start(int reset_invuln) {
    hero.x = (start_tx * TILE_SZ + (TILE_SZ - HERO_W) / 2) * FP;
    hero.y = (start_ty * TILE_SZ + (TILE_SZ - HERO_H)) * FP;
    hero.vx = 0;
    hero.vy = 0;
    hero.facing = 1;
    hero.on_ground = 0;
    hero.on_plat = -1;
    hero.coyote_ticks = 0;
    hero.jump_buf_ticks = 0;
    hero.djump_avail = 1;
    hero.djump_flash = 0;
    hero.invuln_ticks = reset_invuln ? 36 : 0;
    hero.run_phase = 0;
    hero.squash_ticks = 0;
    move_left_ticks = 0;
    move_right_ticks = 0;
}

static void init_play_from_map(const LevelMap *src, int reset_score_and_lives) {
    vu_memcpy(&cur_map, src, sizeof(cur_map));
    vu_memcpy(play_tiles, src->tiles, sizeof(play_tiles));
    vu_memset(pad_anim, 0, sizeof(pad_anim));
    vu_memset(bots, 0, sizeof(bots));
    vu_memset(plats, 0, sizeof(plats));
    vu_memset(parts, 0, sizeof(parts));
    vu_memset(floats, 0, sizeof(floats));

    num_bots = 0;
    num_plats = 0;
    total_coins = 0;
    coins_got = 0;
    bots_stomped = 0;
    level_ms = 0u;
    play_state = PSTATE_ACTIVE;
    shake_ticks = 0;
    if (reset_score_and_lives) {
        lives = 3;
    }

    start_tx = 1;
    start_ty = 13;

    /* First pass: locate Start, Coins, Bots */
    for (int y = 0; y < WORLD_H; ++y) {
        for (int x = 0; x < WORLD_W; ++x) {
            unsigned char t = play_tiles[y][x];
            if (t == TILE_START) {
                start_tx = x;
                start_ty = y;
            } else if (t == TILE_COIN) {
                ++total_coins;
            } else if (t == TILE_BOT) {
                if (num_bots < MAX_BOTS) {
                    PatrolBot *b = &bots[num_bots++];
                    b->alive = 1;
                    b->x = (x * TILE_SZ + (TILE_SZ - BOT_W) / 2) * FP;
                    b->y = (y * TILE_SZ + (TILE_SZ - BOT_H)) * FP;
                    b->dir = ((x + y) & 1) ? -1 : 1;
                    b->vx = b->dir * BOT_SPEED;
                    b->vy = 0;
                    b->anim = (x * 7 + y * 13) & 63;
                }
                play_tiles[y][x] = TILE_EMPTY;
            }
        }
    }

    /* Second pass: spawn Moving Platforms (merging contiguous horizontal M tiles) */
    for (int y = 0; y < WORLD_H; ++y) {
        int x = 0;
        while (x < WORLD_W) {
            if (play_tiles[y][x] != TILE_MOVER) {
                ++x;
                continue;
            }
            int x0 = x;
            while (x < WORLD_W && play_tiles[y][x] == TILE_MOVER) {
                play_tiles[y][x] = TILE_EMPTY;
                ++x;
            }
            int count = x - x0;
            if (num_plats < MAX_PLATS) {
                MovingPlat *p = &plats[num_plats++];
                p->active = 1;
                p->origin_tx = x0;
                p->origin_ty = y;
                p->w = (count == 1) ? 24 : (count * TILE_SZ);
                int start_px = (count == 1) ? (x0 * TILE_SZ - 4) : (x0 * TILE_SZ);
                start_px = ag_clamp(start_px, 0, VP_W - p->w);
                p->x = start_px * FP;
                p->y = (y * TILE_SZ + 2) * FP;

                /* Compute safe travel bounds avoiding solid tiles/hazards at row y */
                int min_px = ag_max(0, start_px - PLAT_RANGE_PX);
                int max_px = ag_min(VP_W - p->w, start_px + PLAT_RANGE_PX);
                for (int tx = x0 - 1; tx >= 0; --tx) {
                    int t = play_tiles[y][tx];
                    if (tile_is_solid(t) || t == TILE_SPIKE) {
                        int wall = (tx + 1) * TILE_SZ + 2;
                        if (wall > min_px) min_px = wall;
                        break;
                    }
                }
                for (int tx = x0 + count; tx < WORLD_W; ++tx) {
                    int t = play_tiles[y][tx];
                    if (tile_is_solid(t) || t == TILE_SPIKE) {
                        int wall = tx * TILE_SZ - p->w - 2;
                        if (wall < max_px) max_px = wall;
                        break;
                    }
                }
                if (max_px < min_px) {
                    min_px = start_px;
                    max_px = start_px;
                }
                p->min_x = min_px * FP;
                p->max_x = max_px * FP;
                p->vx = ((x0 + y) & 1) ? -PLAT_SPEED : PLAT_SPEED;
                p->dx = 0;
            }
        }
    }

    spawn_hero_at_start(0);
}

static void start_handcrafted_level(int idx, int reset_score) {
    idx = ag_clamp(idx, 0, NUM_LEVELS - 1);
    cur_level = idx;
    custom_mode = 0;
    if (reset_score) score = 0;
    load_builtin_into_map(idx, &edit_map);
    init_play_from_map(&edit_map, 1);
    app_mode = MODE_PLAY;
}

static void enter_editor_mode(void) {
    app_mode = MODE_EDITOR;
    move_left_ticks = 0;
    move_right_ticks = 0;
    set_toast("EDITOR: Click grid to paint | Tab=Play | S=Save | O=Load", AG_ACCENT, 140);
}

static void play_editor_map(void) {
    custom_mode = 1;
    init_play_from_map(&edit_map, 1);
    app_mode = MODE_PLAY;
    set_toast("PLAY-TESTING LEVEL (Tab or E to return to Editor)", AG_OK, 120);
}

/* --- Physics Engine (60 FPS Pure Integer Fixed-Point) --- */
static void trigger_jump_input(void) {
    hero.jump_buf_ticks = JUMP_BUF_FRAMES;
}

static void hurt_hero(void) {
    if (hero.invuln_ticks > 0 || play_state != PSTATE_ACTIVE) return;
    int cx = hero.x + (HERO_W * FP) / 2;
    int cy = hero.y + (HERO_H * FP) / 2;
    spawn_burst(cx, cy, 24, 920, 24, 0xef4444u, 0xf97316u);
    shake_ticks = 10;
    sfx_hurt();

    if (custom_mode) {
        /* Unlimited instant respawn during custom level test-play */
        spawn_hero_at_start(1);
        set_toast("OUCH! Respawned at Start Flag", AG_WARN, 70);
        return;
    }

    --lives;
    if (lives <= 0) {
        lives = 0;
        play_state = PSTATE_GAMEOVER;
        set_toast("OUT OF HEARTS! Press R or Space to retry", AG_DANGER, 180);
    } else {
        spawn_hero_at_start(1);
        set_toast("OUCH! Watch those hazards!", AG_DANGER, 80);
    }
}

static void resolve_hero_x(void) {
    if (hero.x < 0) {
        hero.x = 0;
        hero.vx = 0;
    }
    int max_x = (VP_W - HERO_W) * FP;
    if (hero.x > max_x) {
        hero.x = max_x;
        hero.vx = 0;
    }

    int left = hero.x / FP;
    int right = (hero.x + HERO_W * FP - 1) / FP;
    int top = hero.y / FP;
    int bot = (hero.y + HERO_H * FP - 1) / FP;

    int tx0 = ag_clamp(left / TILE_SZ, 0, WORLD_W - 1);
    int tx1 = ag_clamp(right / TILE_SZ, 0, WORLD_W - 1);
    int ty0 = ag_clamp(top / TILE_SZ, 0, WORLD_H - 1);
    int ty1 = ag_clamp(bot / TILE_SZ, 0, WORLD_H - 1);

    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            if (!tile_is_solid(tile_at(tx, ty))) continue;
            if (hero.vx > 0) {
                hero.x = (tx * TILE_SZ - HERO_W) * FP;
                hero.vx = 0;
            } else if (hero.vx < 0) {
                hero.x = ((tx + 1) * TILE_SZ) * FP;
                hero.vx = 0;
            }
        }
    }
}

static void step_moving_platforms(void) {
    for (int i = 0; i < num_plats; ++i) {
        MovingPlat *p = &plats[i];
        if (!p->active) continue;
        int prev_x = p->x;
        if (p->max_x > p->min_x) {
            p->x += p->vx;
            if (p->x <= p->min_x) {
                p->x = p->min_x;
                p->vx = PLAT_SPEED;
            } else if (p->x >= p->max_x) {
                p->x = p->max_x;
                p->vx = -PLAT_SPEED;
            }
        }
        p->dx = p->x - prev_x;
    }
}

static void step_patrol_bots(void) {
    for (int i = 0; i < num_bots; ++i) {
        PatrolBot *b = &bots[i];
        if (!b->alive) continue;
        ++b->anim;

        /* Vertical gravity for bots placed in mid-air by editor */
        b->vy += GRAVITY;
        if (b->vy > MAX_FALL_VY) b->vy = MAX_FALL_VY;
        b->y += b->vy;

        int bx0 = ag_clamp((b->x / FP) / TILE_SZ, 0, WORLD_W - 1);
        int bx1 = ag_clamp(((b->x + BOT_W * FP - 1) / FP) / TILE_SZ, 0, WORLD_W - 1);
        int by1 = ((b->y + BOT_H * FP - 1) / FP) / TILE_SZ;
        int grounded = 0;
        if (by1 >= WORLD_H) {
            b->alive = 0;
            continue;
        }
        if (by1 >= 0) {
            for (int tx = bx0; tx <= bx1; ++tx) {
                if (tile_is_solid(tile_at(tx, by1))) {
                    b->y = (by1 * TILE_SZ - BOT_H) * FP;
                    b->vy = 0;
                    grounded = 1;
                    break;
                }
            }
        }

        /* Horizontal patrol with wall, hazard, and ledge reversal */
        b->vx = b->dir * BOT_SPEED;
        int nx = b->x + b->vx;
        int reverse = 0;

        if (nx < 0 || nx + BOT_W * FP > VP_W * FP) {
            reverse = 1;
        } else {
            int lead_px = (b->dir > 0) ? ((nx + BOT_W * FP - 1) / FP) : (nx / FP);
            int lead_tx = lead_px / TILE_SZ;
            int mid_ty = ((b->y + (BOT_H * FP) / 2) / FP) / TILE_SZ;
            int foot_ty = ((b->y + BOT_H * FP + 2 * FP) / FP) / TILE_SZ;
            int ahead = tile_at(lead_tx, mid_ty);
            if (tile_is_solid(ahead) || ahead == TILE_SPIKE) {
                reverse = 1;
            } else if (grounded && foot_ty < WORLD_H) {
                int below = tile_at(lead_tx, foot_ty);
                if (!tile_is_solid(below)) reverse = 1;
            }
        }

        if (reverse) {
            b->dir = -b->dir;
            b->vx = b->dir * BOT_SPEED;
        } else {
            b->x = nx;
        }
    }
}

static void step_physics(void) {
    ++frame_tick;
    if (toast_ticks > 0) --toast_ticks;
    if (shake_ticks > 0) --shake_ticks;

    /* Decay Jump Pad bounce animations */
    for (int y = 0; y < WORLD_H; ++y) {
        for (int x = 0; x < WORLD_W; ++x) {
            if (pad_anim[y][x] > 0) --pad_anim[y][x];
        }
    }

    update_particles();

    if (app_mode != MODE_PLAY || play_state != PSTATE_ACTIVE) {
        /* Keep celebratory confetti alive on Victory/Clear */
        if (app_mode == MODE_PLAY &&
            (play_state == PSTATE_CLEARED || play_state == PSTATE_VICTORY) &&
            (frame_tick % 10u) == 0u) {
            int fx = rng_range(64, VP_W - 64) * FP;
            int fy = rng_range(32, 120) * FP;
            unsigned c0 = ag_hsv(rng_range(0, 359), 220, 255);
            unsigned c1 = 0xfffbebu;
            spawn_burst(fx, fy, 10, 620, 14, c0, c1);
        }
        return;
    }

    level_ms += 16u;
    if (hero.invuln_ticks > 0) --hero.invuln_ticks;
    if (hero.djump_flash > 0) --hero.djump_flash;
    if (hero.squash_ticks > 0) --hero.squash_ticks;

    /* 1. Move platforms first and carry hero if riding one */
    step_moving_platforms();
    if (hero.on_ground && hero.on_plat >= 0 && hero.on_plat < num_plats &&
        plats[hero.on_plat].active) {
        int carry = plats[hero.on_plat].dx;
        if (carry != 0) {
            int saved_vx = hero.vx;
            hero.vx = carry;
            hero.x += carry;
            resolve_hero_x();
            hero.vx = saved_vx;
        }
    }

    /* 2. Horizontal input (smooth press-hold decay) */
    int want_dir = 0;
    if (move_left_ticks > 0) {
        --move_left_ticks;
        want_dir -= 1;
    }
    if (move_right_ticks > 0) {
        --move_right_ticks;
        want_dir += 1;
    }

    int accel = hero.on_ground ? ACCEL_GROUND : ACCEL_AIR;
    int fric = hero.on_ground ? FRIC_GROUND : FRIC_AIR;

    if (want_dir < 0) {
        hero.vx -= accel;
        if (hero.vx < -MAX_RUN_VX) hero.vx = -MAX_RUN_VX;
        hero.facing = -1;
    } else if (want_dir > 0) {
        hero.vx += accel;
        if (hero.vx > MAX_RUN_VX) hero.vx = MAX_RUN_VX;
        hero.facing = 1;
    } else {
        if (hero.vx > fric) hero.vx -= fric;
        else if (hero.vx < -fric) hero.vx += fric;
        else hero.vx = 0;
    }

    if (hero.on_ground && ag_abs(hero.vx) > 220) {
        hero.run_phase += 1;
        if ((hero.run_phase % 10) == 0) {
            int fx = hero.x + (HERO_W * FP) / 2;
            int fy = hero.y + HERO_H * FP;
            spawn_particle(fx, fy, -hero.facing * 90, -70, 12, 2, 6, 0xcbd5e1u);
        }
    } else if (!hero.on_ground) {
        hero.run_phase = 0;
    }

    /* 3. Coyote time, Jump buffering & Double-Jump Spark */
    if (hero.on_ground) {
        hero.coyote_ticks = COYOTE_FRAMES;
        hero.djump_avail = 1;
    } else if (hero.coyote_ticks > 0) {
        --hero.coyote_ticks;
    }

    if (hero.jump_buf_ticks > 0) {
        if (hero.coyote_ticks > 0) {
            hero.vy = JUMP_VY;
            hero.on_ground = 0;
            hero.on_plat = -1;
            hero.coyote_ticks = 0;
            hero.jump_buf_ticks = 0;
            hero.squash_ticks = 6;
            int fx = hero.x + (HERO_W * FP) / 2;
            int fy = hero.y + HERO_H * FP;
            spawn_burst(fx, fy, 7, 360, 12, 0xe2e8f0u, 0x94a3b8u);
            sfx_jump();
        } else if (hero.djump_avail) {
            hero.vy = DJUMP_VY;
            hero.djump_avail = 0;
            hero.djump_flash = 14;
            hero.jump_buf_ticks = 0;
            hero.squash_ticks = 6;
            int fx = hero.x + (HERO_W * FP) / 2;
            int fy = hero.y + HERO_H * FP;
            spawn_burst(fx, fy, 14, 540, 8, 0x38bdf8u, 0xfef08au);
            spawn_float(fx / FP - 6, fy / FP - 10, "2X!", 0x38bdf8u);
            sfx_djump();
        } else {
            --hero.jump_buf_ticks;
        }
    }

    /* 4. Integrate X & resolve tile walls */
    hero.x += hero.vx;
    resolve_hero_x();

    /* 5. Integrate Y, resolve solid tiles & one-way moving platforms */
    int prev_bottom = hero.y + HERO_H * FP;
    hero.vy += GRAVITY;
    if (hero.vy > MAX_FALL_VY) hero.vy = MAX_FALL_VY;
    hero.y += hero.vy;

    int was_ground = hero.on_ground;
    hero.on_ground = 0;
    hero.on_plat = -1;

    if (hero.y < 0) {
        hero.y = 0;
        if (hero.vy < 0) hero.vy = 0;
    }

    int landed_pad_tx = -1, landed_pad_ty = -1;
    int left = hero.x / FP;
    int right = (hero.x + HERO_W * FP - 1) / FP;
    int top = hero.y / FP;
    int bot = (hero.y + HERO_H * FP - 1) / FP;

    int tx0 = ag_clamp(left / TILE_SZ, 0, WORLD_W - 1);
    int tx1 = ag_clamp(right / TILE_SZ, 0, WORLD_W - 1);
    int ty0 = ag_clamp(top / TILE_SZ, 0, WORLD_H - 1);
    int ty1 = ag_clamp(bot / TILE_SZ, 0, WORLD_H - 1);

    if (hero.vy >= 0) {
        for (int ty = ty0; ty <= ty1; ++ty) {
            int row_hit = 0;
            for (int tx = tx0; tx <= tx1; ++tx) {
                int t = tile_at(tx, ty);
                if (!tile_is_solid(t)) continue;
                int tile_top = ty * TILE_SZ * FP;
                if (prev_bottom <= tile_top + 10 * FP) {
                    if (!row_hit) {
                        hero.y = tile_top - HERO_H * FP;
                        hero.vy = 0;
                        hero.on_ground = 1;
                        row_hit = 1;
                    }
                    if (t == TILE_JUMPPAD) {
                        landed_pad_tx = tx;
                        landed_pad_ty = ty;
                    }
                }
            }
            if (row_hit) break;
        }
    } else {
        int ceil_hit = 0;
        for (int ty = ty1; ty >= ty0; --ty) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                if (!tile_is_solid(tile_at(tx, ty))) continue;
                hero.y = ((ty + 1) * TILE_SZ) * FP;
                hero.vy = 0;
                ceil_hit = 1;
                break;
            }
            if (ceil_hit) break;
        }
    }

    /* One-way moving platform landing */
    if (!hero.on_ground && hero.vy >= 0) {
        int new_bottom = hero.y + HERO_H * FP;
        int hl = hero.x + FP;
        int hr = hero.x + (HERO_W - 1) * FP;
        for (int i = 0; i < num_plats; ++i) {
            MovingPlat *p = &plats[i];
            if (!p->active) continue;
            if (hr > p->x && hl < p->x + p->w * FP &&
                prev_bottom <= p->y + 6 * FP && new_bottom >= p->y) {
                hero.y = p->y - HERO_H * FP;
                hero.vy = 0;
                hero.on_ground = 1;
                hero.on_plat = i;
                break;
            }
        }
    }

    /* Landing dust */
    if (hero.on_ground && !was_ground && landed_pad_tx < 0) {
        hero.squash_ticks = 5;
        int fx = hero.x + (HERO_W * FP) / 2;
        int fy = hero.y + HERO_H * FP;
        spawn_burst(fx, fy, 5, 260, 12, 0xcbd5e1u, 0x94a3b8u);
    }

    /* Jump Pad Super Bounce! */
    if (landed_pad_tx >= 0) {
        hero.vy = JUMPPAD_VY;
        hero.on_ground = 0;
        hero.on_plat = -1;
        hero.coyote_ticks = 0;
        hero.djump_avail = 1;
        hero.squash_ticks = 8;
        pad_anim[landed_pad_ty][landed_pad_tx] = 18;
        shake_ticks = 4;
        int fx = (landed_pad_tx * TILE_SZ + 8) * FP;
        int fy = (landed_pad_ty * TILE_SZ + 2) * FP;
        spawn_burst(fx, fy, 18, 720, 16, 0x38bdf8u, 0xfbbf24u);
        spawn_float(landed_pad_tx * TILE_SZ - 6, landed_pad_ty * TILE_SZ - 8, "BOING!", 0xfbbf24u);
        sfx_pad();
    }

    /* Fell off bottom of world */
    if (hero.y > VP_H * FP) {
        hurt_hero();
        return;
    }

    /* 6. Tile interactions: Coins, Spikes, Exit Portal */
    left = hero.x / FP;
    right = (hero.x + HERO_W * FP - 1) / FP;
    top = hero.y / FP;
    bot = (hero.y + HERO_H * FP - 1) / FP;
    tx0 = ag_clamp(left / TILE_SZ, 0, WORLD_W - 1);
    tx1 = ag_clamp(right / TILE_SZ, 0, WORLD_W - 1);
    ty0 = ag_clamp(top / TILE_SZ, 0, WORLD_H - 1);
    ty1 = ag_clamp(bot / TILE_SZ, 0, WORLD_H - 1);

    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            int t = tile_at(tx, ty);
            if (t == TILE_COIN) {
                play_tiles[ty][tx] = TILE_EMPTY;
                ++coins_got;
                score += 100;
                int cx = (tx * TILE_SZ + 8) * FP;
                int cy = (ty * TILE_SZ + 8) * FP;
                spawn_burst(cx, cy, 12, 520, 10, 0xfacc15u, 0xfef9c3u);
                spawn_float(tx * TILE_SZ - 2, ty * TILE_SZ - 4, "+100", 0xfacc15u);
                sfx_coin();
            } else if (t == TILE_SPIKE) {
                /* Forgiving hazard hitbox (inset 3px sides, 5px top) */
                int sx0 = tx * TILE_SZ + 3;
                int sx1 = tx * TILE_SZ + TILE_SZ - 3;
                int sy0 = ty * TILE_SZ + 5;
                int sy1 = ty * TILE_SZ + TILE_SZ;
                if (right >= sx0 && left <= sx1 && bot >= sy0 && top <= sy1) {
                    hurt_hero();
                    return;
                }
            } else if (t == TILE_PORTAL) {
                int px0 = tx * TILE_SZ + 2;
                int px1 = tx * TILE_SZ + TILE_SZ - 2;
                int py0 = ty * TILE_SZ + 2;
                int py1 = ty * TILE_SZ + TILE_SZ - 2;
                if (right >= px0 && left <= px1 && bot >= py0 && top <= py1) {
                    int coin_bonus = (total_coins > 0 && coins_got >= total_coins) ? 300 : 0;
                    int time_sec = (int)(level_ms / 1000u);
                    int time_bonus = ag_max(0, 60 - time_sec) * 5;
                    score += 250 + coin_bonus + time_bonus;
                    spawn_burst((tx * TILE_SZ + 8) * FP, (ty * TILE_SZ + 8) * FP,
                                36, 980, 14, 0x38bdf8u, 0xfacc15u);
                    sfx_clear();
                    if (!custom_mode && cur_level >= 0 && cur_level < NUM_LEVELS) {
                        level_cleared_flags[cur_level] = 1;
                    }
                    if (!custom_mode && cur_level == NUM_LEVELS - 1) {
                        play_state = PSTATE_VICTORY;
                        set_toast("ALL 5 LEVELS CONQUERED! Press 1-5 or E to build!", AG_OK, 240);
                    } else {
                        play_state = PSTATE_CLEARED;
                        set_toast("PORTAL REACHED! Press Space/Enter for Next Level", AG_OK, 200);
                    }
                    return;
                }
            }
        }
    }

    /* 7. Update Patrol Bots & Hero/Bot Collision (Stomp vs Hurt) */
    step_patrol_bots();

    int hl = hero.x + FP;
    int hr = hero.x + (HERO_W - 1) * FP;
    int ht = hero.y + FP;
    int hb = hero.y + (HERO_H - 1) * FP;

    for (int i = 0; i < num_bots; ++i) {
        PatrolBot *b = &bots[i];
        if (!b->alive) continue;
        int bl = b->x + FP;
        int br = b->x + (BOT_W - 1) * FP;
        int bt = b->y + FP;
        int bb = b->y + (BOT_H - 1) * FP;

        if (hr > bl && hl < br && hb > bt && ht < bb) {
            if (hero.vy > 0 && prev_bottom <= b->y + 10 * FP) {
                /* Stomp-on-bot bounce! */
                b->alive = 0;
                ++bots_stomped;
                score += 150;
                hero.vy = STOMP_VY;
                hero.on_ground = 0;
                hero.on_plat = -1;
                hero.djump_avail = 1;
                hero.squash_ticks = 7;
                shake_ticks = 6;
                int bx = b->x + (BOT_W * FP) / 2;
                int by = b->y + (BOT_H * FP) / 2;
                spawn_burst(bx, by, 22, 780, 20, 0xf87171u, 0xfbbf24u);
                spawn_float(bx / FP - 10, by / FP - 10, "+150", 0xfbbf24u);
                sfx_stomp();
            } else {
                hurt_hero();
                return;
            }
        }
    }
}

/* --- Viewport-Clipped Pixel Drawing Helpers --- */
static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_rect(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, VP_X), y0 = ag_max(y, VP_Y);
    int x1 = ag_min(x + w, VP_X + VP_W), y1 = ag_min(y + h, VP_Y + VP_H);
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static void vp_rect_a(int x, int y, int w, int h, unsigned rgb, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (a >= 255) { vp_rect(x, y, w, h, rgb); return; }
    int x0 = ag_max(x, VP_X), y0 = ag_max(y, VP_Y);
    int x1 = ag_min(x + w, VP_X + VP_W), y1 = ag_min(y + h, VP_Y + VP_H);
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static void vp_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VP_Y || y >= VP_Y + VP_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, VP_X);
        int x1 = ag_min(cx + dx, VP_X + VP_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        rgb &= 0xffffffu;
        for (int x = x0; x <= x1; ++x) row[x] = rgb;
    }
}

/* --- Parallax Sunset / Cyber Mountain Backdrop --- */
static void draw_parallax_bg(int theme_id, int cam_x, int cam_y) {
    const ThemePalette *th = &k_themes[ag_clamp(theme_id, 0, NUM_THEMES - 1)];

    /* 1. Multi-stop sky gradient */
    int mid_h = (VP_H * 55) / 100;
    for (int j = 0; j < VP_H; ++j) {
        unsigned col;
        if (j < mid_h) {
            int a = (j * 255) / ag_max(mid_h - 1, 1);
            col = ag_blend(th->sky_top, th->sky_mid, a);
        } else {
            int a = ((j - mid_h) * 255) / ag_max(VP_H - mid_h - 1, 1);
            col = ag_blend(th->sky_mid, th->sky_hor, a);
        }
        unsigned *row = ag_fb + (VP_Y + j) * AG_W + VP_X;
        for (int i = 0; i < VP_W; ++i) row[i] = col;
    }

    /* 2. Twinkling upper-sky stars */
    for (int s = 0; s < 36; ++s) {
        int sx = ((s * 97 + 23) - (cam_x / 16)) % VP_W;
        if (sx < 0) sx += VP_W;
        int sy = (s * 41 + 9) % 108;
        int tw = ag_sin256((int)(frame_tick * 4u + (unsigned)s * 37u));
        int alpha = 100 + ((tw + 256) >> 2);
        unsigned col = (s % 5 == 0) ? 0xbae6fdu : 0xffffffu;
        vp_px_a(VP_X + sx, VP_Y + sy, col, alpha);
        if ((s & 3) == 0 && tw > 140) {
            vp_px_a(VP_X + sx - 1, VP_Y + sy, col, 90);
            vp_px_a(VP_X + sx + 1, VP_Y + sy, col, 90);
        }
    }

    /* 3. Retro striped sun (Sunset/Dawn) or glowing cyber moon */
    int sun_x = VP_X + 356 - (cam_x / 12);
    int sun_y = VP_Y + 96 - (cam_y / 12);
    int sun_r = (theme_id == THEME_CYBER) ? 26 : 36;

    /* Soft atmospheric halo */
    for (int r = sun_r + 18; r > sun_r; r -= 3) {
        int a = ((sun_r + 18 - r) * 42) / 18;
        int r2 = r * r;
        for (int dy = -r; dy <= r; ++dy) {
            int y = sun_y + dy;
            if (y < VP_Y || y >= VP_Y + VP_H) continue;
            int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
            vp_rect_a(sun_x - dx, y, dx * 2 + 1, 1, th->sun_glow, a);
        }
    }

    /* Sun disc with synthwave horizontal scanline gaps on lower half */
    int sr2 = sun_r * sun_r;
    for (int dy = -sun_r; dy <= sun_r; ++dy) {
        int y = sun_y + dy;
        if (y < VP_Y || y >= VP_Y + VP_H) continue;
        if (theme_id != THEME_CYBER && dy > 4 && ((dy + 1) % 6 < (dy / 10 + 1)))
            continue;
        int a = ((dy + sun_r) * 255) / (sun_r * 2);
        unsigned col = ag_blend(th->sun_top, th->sun_bot, a);
        int dx = (int)ag_isqrt((unsigned)(sr2 - dy * dy));
        if (theme_id == THEME_CYBER) {
            /* Crescent moon cutout */
            int cut_x = sun_x + 11;
            int cut_y = sun_y - 6;
            int cut_r2 = 22 * 22;
            for (int px = sun_x - dx; px <= sun_x + dx; ++px) {
                int cdx = px - cut_x;
                int cdy = y - cut_y;
                if (cdx * cdx + cdy * cdy > cut_r2) vp_px(px, y, col);
            }
        } else {
            vp_rect(sun_x - dx, y, dx * 2 + 1, 1, col);
        }
    }

    /* 4. Soft drifting pixel clouds */
    for (int c = 0; c < 5; ++c) {
        int cw = 34 + (c % 3) * 14;
        int cx = ((c * 118 + (int)(frame_tick / 5u) - cam_x / 10) % (VP_W + 64)) - 32;
        if (cx < -64) cx += VP_W + 64;
        int cy = VP_Y + 26 + (c * 17) % 48;
        vp_rect_a(VP_X + cx, cy + 4, cw, 5, th->cloud_col, 70);
        vp_rect_a(VP_X + cx + 6, cy + 1, cw - 12, 4, th->cloud_col, 95);
        vp_rect_a(VP_X + cx + 12, cy - 2, cw - 24, 3, th->cloud_col, 80);
    }

    /* 5. Far mountain ridge (parallax 1/8) */
    int par1 = cam_x / 8;
    for (int i = 0; i < VP_W; ++i) {
        int wx = i + par1 + 400;
        int h = 66 + (ag_sin256(wx * 2) * 24) / 256
                   + (ag_sin256(wx * 5 + 40) * 12) / 256;
        int top_y = VP_Y + VP_H - h - (cam_y / 14);
        if (top_y < VP_Y) top_y = VP_Y;
        if (top_y < VP_Y + VP_H) {
            vp_px(VP_X + i, top_y, th->mtn_far_hi);
            vp_px(VP_X + i, top_y + 1, th->mtn_far_hi);
            vp_rect(VP_X + i, top_y + 2, 1, VP_Y + VP_H - (top_y + 2), th->mtn_far);
        }
    }

    /* 6. Cyber distant skyline towers (in Cyber theme) */
    if (theme_id == THEME_CYBER) {
        int par_city = cam_x / 6;
        for (int b = 0; b < 22; ++b) {
            int bx = (b * 28 - par_city) % (VP_W + 40);
            if (bx < -30) bx += VP_W + 40;
            int bw = 14 + (b * 7) % 12;
            int bh = 38 + (b * 29) % 58;
            int by = VP_Y + VP_H - bh;
            vp_rect(VP_X + bx, by, bw, bh, 0x0b1224u);
            vp_rect(VP_X + bx, by, bw, 1, (b & 1) ? 0x38bdf8u : 0xa855f7u);
            /* Lit neon pixel windows */
            for (int wy = by + 4; wy < VP_Y + VP_H - 12; wy += 6) {
                for (int wx = bx + 2; wx < bx + bw - 3; wx += 4) {
                    if (((wx * 13 + wy * 7 + b) & 3) != 0) {
                        unsigned wc = ((b + wy) & 4) ? 0x38bdf8u : 0xf472b6u;
                        vp_rect_a(VP_X + wx, wy, 2, 3, wc, 130);
                    }
                }
            }
        }
    }

    /* 7. Mid mountain silhouettes (parallax 1/4) */
    int par2 = cam_x / 4;
    for (int i = 0; i < VP_W; ++i) {
        int wx = i + par2 + 200;
        int tri = ag_abs(((wx % 96) + 96) % 96 - 48);
        int h = 40 + (48 - tri) * 5 / 6 + (ag_sin256(wx * 3 + 90) * 10) / 256;
        int top_y = VP_Y + VP_H - h - (cam_y / 10);
        if (top_y < VP_Y) top_y = VP_Y;
        if (top_y < VP_Y + VP_H) {
            vp_px(VP_X + i, top_y, th->mtn_mid_hi);
            vp_rect(VP_X + i, top_y + 1, 1, VP_Y + VP_H - (top_y + 1), th->mtn_mid);
        }
    }

    /* 8. Near foreground hills / pines silhouette (parallax 1/2) */
    int par3 = cam_x / 2;
    for (int i = 0; i < VP_W; ++i) {
        int wx = i + par3 + 120;
        int h = 24 + (ag_sin256(wx * 4) * 10) / 256 + (ag_cos256(wx * 9) * 5) / 256;
        int top_y = VP_Y + VP_H - h;
        if (top_y < VP_Y + VP_H) {
            vp_rect(VP_X + i, top_y, 1, VP_Y + VP_H - top_y, th->mtn_near);
        }
    }
}

/* --- Crisp 16x16 Textured Pixel-Art Tile Renderers --- */
static void draw_tile_brick(int sx, int sy, int tx, int ty, const ThemePalette *th) {
    vp_rect(sx, sy, TILE_SZ, TILE_SZ, th->brick_mortar);
    /* Two staggered brick courses */
    for (int row = 0; row < 2; ++row) {
        int by = sy + row * 8;
        int off = (row ^ (ty & 1)) ? 4 : 0;
        for (int b = -1; b <= 2; ++b) {
            int bx = sx + b * 8 + off;
            int x0 = ag_max(bx + 1, sx);
            int x1 = ag_min(bx + 8, sx + TILE_SZ);
            if (x0 >= x1) continue;
            unsigned col = ((tx + ty + row + b) & 1) ? th->brick_a : th->brick_b;
            vp_rect(x0, by + 1, x1 - x0, 6, col);
            vp_rect(x0, by + 1, x1 - x0, 1, th->brick_hi);
            /* Subtle pixel grain */
            if (x1 - x0 >= 4) {
                vp_px(x0 + 2, by + 4, th->brick_mortar);
                vp_px(x1 - 2, by + 3, th->brick_hi);
            }
        }
    }
}

static void draw_tile_grass(int sx, int sy, int tx, int ty, const ThemePalette *th) {
    /* Earthy dirt body */
    vp_rect(sx, sy + 4, TILE_SZ, TILE_SZ - 4, th->dirt_a);
    for (int py = 5; py < TILE_SZ; py += 3) {
        for (int px = 1; px < TILE_SZ - 1; px += 4) {
            int h = (tx * 13 + ty * 7 + px * 5 + py * 3) & 7;
            if (h < 3) vp_rect(sx + px, sy + py, 2, 2, th->dirt_b);
            else if (h == 5) vp_px(sx + px + 1, sy + py, th->brick_hi);
        }
    }
    /* Lush overhanging grass turf */
    vp_rect(sx, sy, TILE_SZ, 4, th->grass_mid);
    vp_rect(sx, sy, TILE_SZ, 1, th->grass_top);
    vp_rect(sx, sy + 4, TILE_SZ, 1, th->grass_dark);
    /* Jagged grass blades */
    for (int px = 0; px < TILE_SZ; px += 2) {
        int drop = ((tx * 7 + px * 3) & 3);
        if (drop > 0) {
            vp_rect(sx + px, sy + 4, 2, drop, th->grass_mid);
            vp_rect(sx + px, sy + 4 + drop, 2, 1, th->grass_dark);
        }
    }
}

static void draw_tile_jumppad(int sx, int sy, int anim) {
    /* Mechanical base */
    vp_rect(sx + 1, sy + 11, 14, 5, 0x334155u);
    vp_rect(sx + 2, sy + 12, 12, 3, 0x1e293bu);
    vp_rect(sx + 2, sy + 11, 12, 1, 0x64748bu);

    /* Spring height oscillates on bounce */
    int lift = 0;
    if (anim > 12) lift = -4;
    else if (anim > 6) lift = 3;
    else if (anim > 0) lift = -1;

    int cap_y = sy + 2 + lift;
    /* Steel spring coils */
    for (int y = cap_y + 4; y < sy + 11; ++y) {
        int sw = ((y & 1) == 0) ? 8 : 6;
        int ox = (16 - sw) / 2;
        vp_rect(sx + ox, y, sw, 1, (y & 1) ? 0x94a3b8u : 0x475569u);
    }
    /* Glowing bounce cap */
    unsigned glow = (anim > 0 || ((frame_tick >> 4) & 1u)) ? 0x38bdf8u : 0xf59e0bu;
    vp_rect(sx + 1, cap_y, 14, 4, 0xf59e0bu);
    vp_rect(sx + 2, cap_y, 12, 2, 0xfef08au);
    vp_rect(sx + 4, cap_y + 1, 8, 2, glow);
    vp_px(sx + 7, cap_y, 0xffffffu);
    vp_px(sx + 8, cap_y, 0xffffffu);
}

static void draw_tile_spike(int sx, int sy) {
    /* Glowing animated molten lava base */
    vp_rect(sx, sy + 12, TILE_SZ, 4, 0x991b1bu);
    vp_rect(sx, sy + 13, TILE_SZ, 3, 0xdc2626u);
    int shift = (int)(frame_tick >> 2) & 7;
    for (int px = 0; px < TILE_SZ; px += 4) {
        int gx = (px + shift) & 15;
        vp_rect(sx + gx, sy + 13, 2, 2, 0xf97316u);
        vp_px(sx + gx, sy + 12, 0xfef08au);
    }
    /* 3 razor-sharp gleaming spikes */
    for (int k = 0; k < 3; ++k) {
        int cx = sx + 3 + k * 5;
        for (int row = 0; row < 9; ++row) {
            int half = (row * 2) / 7;
            int y = sy + 3 + row;
            vp_rect(cx - half, y, half + 1, 1, 0xe2e8f0u);
            vp_rect(cx + 1, y, half, 1, 0x64748bu);
        }
        vp_px(cx, sy + 3, 0xffffffu);
        vp_px(cx - 1, sy + 11, 0xf97316u);
        vp_px(cx + 1, sy + 11, 0xf97316u);
    }
}

static void draw_tile_coin(int sx, int sy, int phase_off) {
    int ang = (int)(frame_tick * 5u) + phase_off * 23;
    int bob = (ag_sin256(ang) * 2) / 256;
    int spin = ag_abs(ag_cos256(ang));
    int half_w = 1 + (spin * 4) / 256;   /* 1..5 px -> width 3..11 */
    int cx = sx + 8;
    int cy = sy + 8 + bob;

    /* Outer gold rim */
    vp_rect(cx - half_w, cy - 4, half_w * 2 + 1, 9, 0xd97706u);
    vp_rect(cx - half_w + 1, cy - 5, ag_max(1, half_w * 2 - 1), 11, 0xf59e0bu);
    if (half_w >= 2) {
        vp_rect(cx - half_w + 1, cy - 4, half_w * 2 - 1, 9, 0xfacc15u);
    }
    if (half_w >= 3) {
        vp_rect(cx - 1, cy - 3, 2, 7, 0xfef08au);
        vp_px(cx - half_w + 2, cy - 3, 0xffffffu);
    }
}

static void draw_tile_start(int sx, int sy) {
    /* Metallic flagpole + base */
    vp_rect(sx + 3, sy + 13, 6, 3, 0x475569u);
    vp_rect(sx + 4, sy + 13, 4, 1, 0x94a3b8u);
    vp_rect(sx + 5, sy + 1, 2, 13, 0xcbd5e1u);
    vp_rect(sx + 5, sy + 0, 2, 2, 0xfacc15u);

    /* Fluttering emerald pennant */
    for (int px = 0; px < 9; ++px) {
        int wave = (ag_sin256((int)(frame_tick * 9u) + px * 28) * 2) / 256;
        int h = 7 - (px / 2);
        if (h < 2) h = 2;
        int fy = sy + 2 + wave + (px / 4);
        vp_rect(sx + 7 + px, fy, 1, h, (px & 2) ? 0x22c55eu : 0x4ade80u);
        vp_px(sx + 7 + px, fy, 0xbbf7d0u);
    }
}

static void draw_tile_portal(int sx, int sy, int all_coins) {
    int cx = sx + 8;
    int cy = sy + 8;
    unsigned outer = all_coins ? 0xf59e0bu : 0x7c3aedu;
    unsigned mid   = all_coins ? 0xfacc15u : 0x38bdf8u;
    unsigned core  = all_coins ? 0xfffbebu : 0xe0f2feu;

    int pulse = (ag_sin256((int)(frame_tick * 7u)) * 2) / 256;
    vp_fill_circle(cx, cy, 7, 0x1e1b4bu);
    vp_fill_circle(cx, cy, 6 + (pulse > 0 ? 1 : 0), outer);
    vp_fill_circle(cx, cy, 4, mid);
    vp_fill_circle(cx, cy, 2, core);

    /* Orbiting energy sparks */
    for (int k = 0; k < 4; ++k) {
        int ang = (int)(frame_tick * 6u) + k * 90;
        int ox = cx + (ag_cos256(ang) * 6) / 256;
        int oy = cy + (ag_sin256(ang) * 6) / 256;
        vp_px(ox, oy, 0xffffffu);
        vp_px_a(ox + 1, oy, mid, 160);
    }
}

static void draw_moving_plat(int sx, int sy, int w) {
    /* Glowing twin plasma thrusters underneath */
    int flicker = (int)(frame_tick & 3u);
    int th1 = 3 + flicker;
    int th2 = 3 + ((flicker + 2) & 3);
    vp_rect_a(sx + 4, sy + PLAT_H, 4, th1, 0x38bdf8u, 180);
    vp_rect_a(sx + 5, sy + PLAT_H, 2, th1 - 1, 0xe0f2feu, 220);
    vp_rect_a(sx + w - 8, sy + PLAT_H, 4, th2, 0x38bdf8u, 180);
    vp_rect_a(sx + w - 7, sy + PLAT_H, 2, th2 - 1, 0xe0f2feu, 220);

    /* Hover girder chassis */
    vp_rect(sx, sy, w, PLAT_H, 0x1e293bu);
    vp_rect(sx, sy, w, 2, 0x38bdf8u);
    vp_rect(sx + 1, sy, w - 2, 1, 0xbae6fdu);
    vp_rect(sx, sy + PLAT_H - 1, w, 1, 0x0f172au);
    /* Hazard chevrons */
    for (int x = 3; x < w - 4; x += 6) {
        vp_rect(sx + x, sy + 3, 3, 3, 0xf59e0bu);
    }
}

static void draw_patrol_bot(int sx, int sy, int dir, int anim) {
    /* Blinking antenna */
    vp_rect(sx + 6, sy - 2, 2, 3, 0x94a3b8u);
    unsigned led = ((anim >> 3) & 1) ? 0xf43f5eu : 0xfef08au;
    vp_rect(sx + 6, sy - 3, 2, 2, led);

    /* Chassis body */
    vp_rect(sx + 1, sy + 1, 12, 10, 0x334155u);
    vp_rect(sx + 2, sy, 10, 11, 0x475569u);
    vp_rect(sx + 2, sy + 1, 10, 2, 0x94a3b8u);

    /* Glowing crimson visor shifting in patrol direction */
    int vx = (dir > 0) ? (sx + 5) : (sx + 2);
    vp_rect(vx, sy + 4, 7, 3, 0x1e1b4bu);
    vp_rect(vx + 1, sy + 5, 5, 1, 0xef4444u);
    vp_px(vx + (dir > 0 ? 4 : 2), sy + 5, 0xfef08au);

    /* Warning chest stripe */
    vp_rect(sx + 3, sy + 8, 8, 2, 0x1e293bu);
    vp_rect(sx + 4, sy + 8, 2, 2, 0xf59e0bu);
    vp_rect(sx + 8, sy + 8, 2, 2, 0xf59e0bu);

    /* Animated caterpillar treads */
    vp_rect(sx + 1, sy + 11, 12, 3, 0x0f172au);
    int tread = (anim >> 2) & 3;
    for (int x = 2 + (tread & 1); x < 12; x += 3) {
        vp_px(sx + x, sy + 12, 0x64748bu);
    }
}

static void draw_hero(int cam_ox, int cam_oy) {
    if (hero.invuln_ticks > 0 && ((hero.invuln_ticks >> 2) & 1)) return;

    int hx = VP_X + (hero.x / FP) - 2 + cam_ox;
    int hy = VP_Y + (hero.y / FP) - 2 + cam_oy;

    /* Subtle idle breathing bob */
    int bob = 0;
    if (hero.on_ground && ag_abs(hero.vx) < 40) {
        bob = ((frame_tick / 24u) & 1u) ? 1 : 0;
    }

    /* Double-jump cyan energy halo ring */
    if (hero.djump_flash > 0) {
        int r = 10 - (hero.djump_flash / 3);
        vp_rect_a(hx + 8 - r, hy + 14, r * 2, 2, 0x38bdf8u, hero.djump_flash * 16);
    }

    /* Flowing neon magenta scarf trailing behind facing */
    int tail_dir = -hero.facing;
    int wave = (ag_sin256((int)(frame_tick * 12u)) * 2) / 256;
    int sc_x = hx + (hero.facing > 0 ? 3 : 10);
    int sc_y = hy + 8 + bob;
    int air_lift = hero.on_ground ? 0 : (hero.vy < 0 ? 2 : -2);
    vp_rect(sc_x, sc_y, 3, 2, 0xec4899u);
    vp_rect(sc_x + tail_dir * 3, sc_y + air_lift + (wave / 2), 3, 2, 0xf472b6u);
    vp_rect(sc_x + tail_dir * 5, sc_y + air_lift * 2 + wave, 2, 2, 0xf9a8d4u);

    /* Legs & Boots animation */
    int l1_y = hy + 13, l2_y = hy + 13;
    int l1_x = hx + 4,  l2_x = hx + 9;
    if (!hero.on_ground) {
        if (hero.vy < 0) { l1_y -= 1; l2_y -= 2; }
        else { l1_x -= 1; l2_x += 1; }
    } else if (ag_abs(hero.vx) > 60) {
        int ph = (hero.run_phase >> 2) & 3;
        if (ph == 0) { l1_x -= 1; l2_x += 1; l1_y -= 1; }
        else if (ph == 2) { l1_x += 1; l2_x -= 1; l2_y -= 1; }
    }
    vp_rect(l1_x, l1_y, 3, 3, 0x1e293bu);
    vp_rect(l1_x, l1_y + 2, 3, 1, 0x38bdf8u);
    vp_rect(l2_x, l2_y, 3, 3, 0x1e293bu);
    vp_rect(l2_x, l2_y + 2, 3, 1, 0x38bdf8u);

    /* Jacket / Torso */
    vp_rect(hx + 4, hy + 8 + bob, 8, 5, 0x0284c7u);
    vp_rect(hx + 5, hy + 8 + bob, 6, 4, 0x38bdf8u);
    vp_rect(hx + 6, hy + 9 + bob, 4, 2, 0xe0f2feu);
    /* Collar scarf wrap */
    vp_rect(hx + 4, hy + 7 + bob, 8, 2, 0xec4899u);

    /* Expressive Helmet & Glowing Visor */
    vp_rect(hx + 3, hy + 1 + bob, 10, 6, 0xe2e8f0u);
    vp_rect(hx + 4, hy + 0 + bob, 8, 7, 0xffffffu);
    /* Helmet crest */
    vp_rect(hx + 6, hy - 1 + bob, 4, 1, 0x38bdf8u);
    /* Visor facing direction */
    int vx = (hero.facing > 0) ? (hx + 6) : (hx + 4);
    vp_rect(vx, hy + 2 + bob, 6, 4, 0x0f172au);
    /* Blinking cyan eyes */
    int blink = ((frame_tick % 160u) > 155u);
    if (!blink) {
        vp_rect(vx + 1, hy + 3 + bob, 1, 2, 0x38bdf8u);
        vp_rect(vx + 4, hy + 3 + bob, 1, 2, 0x38bdf8u);
        vp_px(vx + 1, hy + 3 + bob, 0xffffffu);
        vp_px(vx + 4, hy + 3 + bob, 0xffffffu);
    } else {
        vp_rect(vx + 1, hy + 4 + bob, 4, 1, 0x38bdf8u);
    }
}

/* --- Mini 12x12 Icon Preview for Editor Palette --- */
static void draw_palette_icon(int x, int y, int tid, const ThemePalette *th) {
    ag_panel(x, y, 14, 14, AG_WELL, AG_BORDER);
    int ix = x + 1, iy = y + 1;
    switch (tid) {
    case TILE_EMPTY:
        ag_line(ix + 2, iy + 2, ix + 9, iy + 9, AG_MUTED);
        ag_line(ix + 9, iy + 2, ix + 2, iy + 9, AG_MUTED);
        break;
    case TILE_BRICK:
        ag_rect(ix, iy, 12, 12, th->brick_mortar);
        ag_rect(ix + 1, iy + 1, 5, 4, th->brick_a);
        ag_rect(ix + 7, iy + 1, 4, 4, th->brick_b);
        ag_rect(ix + 1, iy + 7, 3, 4, th->brick_b);
        ag_rect(ix + 5, iy + 7, 6, 4, th->brick_a);
        break;
    case TILE_GRASS:
        ag_rect(ix, iy, 12, 4, th->grass_mid);
        ag_rect(ix, iy, 12, 1, th->grass_top);
        ag_rect(ix, iy + 4, 12, 8, th->dirt_a);
        ag_rect(ix + 2, iy + 6, 2, 2, th->dirt_b);
        ag_rect(ix + 7, iy + 8, 2, 2, th->dirt_b);
        break;
    case TILE_JUMPPAD:
        ag_rect(ix + 1, iy + 9, 10, 3, 0x334155u);
        ag_rect(ix + 3, iy + 5, 6, 4, 0x94a3b8u);
        ag_rect(ix + 1, iy + 2, 10, 3, 0xf59e0bu);
        ag_rect(ix + 3, iy + 2, 6, 2, 0x38bdf8u);
        break;
    case TILE_SPIKE:
        ag_rect(ix, iy + 9, 12, 3, 0xdc2626u);
        ag_tri(ix + 1, iy + 9, ix + 3, iy + 2, ix + 5, iy + 9, 0xe2e8f0u);
        ag_tri(ix + 6, iy + 9, ix + 8, iy + 2, ix + 10, iy + 9, 0xe2e8f0u);
        break;
    case TILE_COIN:
        ag_fill_circle(ix + 6, iy + 6, 4, 0xf59e0bu);
        ag_fill_circle(ix + 6, iy + 6, 3, 0xfacc15u);
        ag_rect(ix + 5, iy + 4, 2, 4, 0xfef08au);
        break;
    case TILE_BOT:
        ag_rect(ix + 5, iy + 1, 2, 2, 0xf43f5eu);
        ag_rect(ix + 2, iy + 3, 8, 6, 0x475569u);
        ag_rect(ix + 4, iy + 5, 5, 2, 0xef4444u);
        ag_rect(ix + 2, iy + 9, 8, 2, 0x0f172au);
        break;
    case TILE_MOVER:
        ag_rect(ix + 1, iy + 4, 10, 4, 0x1e293bu);
        ag_rect(ix + 1, iy + 4, 10, 1, 0x38bdf8u);
        ag_rect(ix + 3, iy + 6, 2, 1, 0xf59e0bu);
        ag_rect(ix + 7, iy + 6, 2, 1, 0xf59e0bu);
        ag_rect(ix + 2, iy + 8, 2, 2, 0x38bdf8u);
        ag_rect(ix + 8, iy + 8, 2, 2, 0x38bdf8u);
        break;
    case TILE_START:
        ag_rect(ix + 3, iy + 2, 2, 9, 0xcbd5e1u);
        ag_rect(ix + 5, iy + 2, 6, 5, 0x22c55eu);
        ag_rect(ix + 2, iy + 10, 4, 2, 0x475569u);
        break;
    case TILE_PORTAL:
        ag_fill_circle(ix + 6, iy + 6, 5, 0x7c3aedu);
        ag_fill_circle(ix + 6, iy + 6, 3, 0x38bdf8u);
        ag_fill_circle(ix + 6, iy + 6, 1, 0xffffffu);
        break;
    default:
        break;
    }
}

/* --- Draw Pixel Heart --- */
static void draw_heart(int x, int y, int filled) {
    static const unsigned char rows[7] = {
        0x36, 0x7f, 0x7f, 0x7f, 0x3e, 0x1c, 0x08
    };
    unsigned col = filled ? 0xf43f5eu : 0x2a354eu;
    for (int j = 0; j < 7; ++j) {
        for (int i = 0; i < 7; ++i) {
            if (rows[j] & (1u << (6 - i))) {
                ag_px(x + i, y + j, col);
            }
        }
    }
    if (filled) ag_px(x + 2, y + 1, 0xfda4afu);
}

/* --- Render Full 640x360 Frame --- */
static void render_viewport(void) {
    const LevelMap *m = (app_mode == MODE_EDITOR) ? &edit_map : &cur_map;
    const ThemePalette *th = &k_themes[ag_clamp(m->theme, 0, NUM_THEMES - 1)];

    int cam_ox = 0, cam_oy = 0;
    if (app_mode == MODE_PLAY && shake_ticks > 0) {
        cam_ox = rng_range(-2, 2);
        cam_oy = rng_range(-2, 2);
    }

    int par_x = (app_mode == MODE_PLAY) ? ((hero.x / FP) - VP_W / 2) : 0;
    int par_y = (app_mode == MODE_PLAY) ? ((hero.y / FP) - VP_H / 2) : 0;
    draw_parallax_bg(m->theme, par_x, par_y);

    int all_coins = (app_mode == MODE_PLAY && total_coins > 0 && coins_got >= total_coins);

    /* Render tile grid */
    for (int ty = 0; ty < WORLD_H; ++ty) {
        for (int tx = 0; tx < WORLD_W; ++tx) {
            int t = (app_mode == MODE_EDITOR) ? (int)edit_map.tiles[ty][tx]
                                              : (int)play_tiles[ty][tx];
            if (t == TILE_EMPTY) continue;
            int sx = VP_X + tx * TILE_SZ + cam_ox;
            int sy = VP_Y + ty * TILE_SZ + cam_oy;

            switch (t) {
            case TILE_BRICK:   draw_tile_brick(sx, sy, tx, ty, th); break;
            case TILE_GRASS:   draw_tile_grass(sx, sy, tx, ty, th); break;
            case TILE_JUMPPAD: draw_tile_jumppad(sx, sy, pad_anim[ty][tx]); break;
            case TILE_SPIKE:   draw_tile_spike(sx, sy); break;
            case TILE_COIN:    draw_tile_coin(sx, sy, tx + ty * 3); break;
            case TILE_START:   draw_tile_start(sx, sy); break;
            case TILE_PORTAL:  draw_tile_portal(sx, sy, all_coins); break;
            case TILE_BOT:
                if (app_mode == MODE_EDITOR) {
                    draw_patrol_bot(sx + 1, sy + 2, 1, (int)frame_tick);
                }
                break;
            case TILE_MOVER:
                if (app_mode == MODE_EDITOR) {
                    /* Preview travel guide dashes */
                    for (int gx = -28; gx <= 40; gx += 6) {
                        vp_rect_a(sx + gx, sy + 5, 3, 1, 0x38bdf8u, 110);
                    }
                    draw_moving_plat(sx - 4, sy + 2, 24);
                }
                break;
            default:
                break;
            }
        }
    }

    if (app_mode == MODE_PLAY) {
        /* Runtime Moving Platforms */
        for (int i = 0; i < num_plats; ++i) {
            if (!plats[i].active) continue;
            draw_moving_plat(VP_X + plats[i].x / FP + cam_ox,
                             VP_Y + plats[i].y / FP + cam_oy,
                             plats[i].w);
        }

        /* Runtime Patrol Bots */
        for (int i = 0; i < num_bots; ++i) {
            if (!bots[i].alive) continue;
            draw_patrol_bot(VP_X + bots[i].x / FP + cam_ox,
                            VP_Y + bots[i].y / FP + cam_oy,
                            bots[i].dir, bots[i].anim);
        }

        /* Animated Hero */
        if (play_state != PSTATE_GAMEOVER) {
            draw_hero(cam_ox, cam_oy);
        }

        /* Particles */
        for (int i = 0; i < MAX_PARTICLES; ++i) {
            if (!parts[i].active) continue;
            int px = VP_X + parts[i].x / FP + cam_ox;
            int py = VP_Y + parts[i].y / FP + cam_oy;
            int alpha = (parts[i].life * 255) / parts[i].max_life;
            vp_rect_a(px, py, parts[i].size, parts[i].size, parts[i].color, alpha);
        }

        /* Floating score/action popups */
        for (int i = 0; i < MAX_FLOATS; ++i) {
            if (!floats[i].active) continue;
            int fx = ag_clamp(VP_X + floats[i].x, VP_X + 2, VP_X + VP_W - 38);
            int fy = ag_clamp(VP_Y + floats[i].y, VP_Y + 2, VP_Y + VP_H - 10);
            ag_text(fx + 1, fy + 1, floats[i].text, 0x090d16u);
            ag_text(fx, fy, floats[i].text, floats[i].color);
        }

        /* Play State Overlays (Clear / Game Over / Victory) */
        if (play_state != PSTATE_ACTIVE) {
            int bx = VP_X + 116, by = VP_Y + 64, bw = 280, bh = 124;
            vp_rect_a(VP_X, VP_Y, VP_W, VP_H, 0x050812u, 130);
            unsigned border = (play_state == PSTATE_GAMEOVER) ? AG_DANGER
                            : (play_state == PSTATE_VICTORY ? 0xfacc15u : AG_OK);
            ag_panel(bx, by, bw, bh, 0x141c2cu, border);
            ag_rect(bx + 1, by + 1, bw - 2, 3, border);

            const char *title = (play_state == PSTATE_GAMEOVER) ? "TRY AGAIN!"
                              : (play_state == PSTATE_VICTORY ? "VICTORY! ALL 5 CLEARED!"
                                                              : "LEVEL CLEAR!");
            int tw = ag_slen(title) * 6;
            ag_text(bx + (bw - tw) / 2, by + 16, title, border);

            char line[48];
            line[0] = 0;
            str_cat(line, (int)sizeof(line), "COINS: ");
            str_cat_int(line, (int)sizeof(line), coins_got);
            str_cat(line, (int)sizeof(line), "/");
            str_cat_int(line, (int)sizeof(line), total_coins);
            str_cat(line, (int)sizeof(line), "   BOTS: ");
            str_cat_int(line, (int)sizeof(line), bots_stomped);
            ag_text(bx + 24, by + 38, line, AG_TEXT);

            char tstr[16];
            format_time_short(tstr, level_ms);
            line[0] = 0;
            str_cat(line, (int)sizeof(line), "TIME: ");
            str_cat(line, (int)sizeof(line), tstr);
            str_cat(line, (int)sizeof(line), "   SCORE: ");
            str_cat_int(line, (int)sizeof(line), score);
            ag_text(bx + 24, by + 54, line, 0xfacc15u);

            const char *btn_lbl = (play_state == PSTATE_GAMEOVER) ? "RETRY (R / SPACE)"
                                : (play_state == PSTATE_VICTORY || custom_mode
                                   ? "PLAY AGAIN (SPACE)" : "NEXT LEVEL (SPACE)");
            ag_button(bx + 40, by + 80, 200, 26, btn_lbl, 1, border, 0, 0, 0);
        }
    } else {
        /* Editor Mode: subtle 16x16 grid overlay & selected cell highlight */
        for (int tx = 1; tx < WORLD_W; ++tx) {
            int gx = VP_X + tx * TILE_SZ;
            for (int y = VP_Y; y < VP_Y + VP_H; y += 4)
                vp_px_a(gx, y, 0xffffffu, 42);
        }
        for (int ty = 1; ty < WORLD_H; ++ty) {
            int gy = VP_Y + ty * TILE_SZ;
            for (int x = VP_X; x < VP_X + VP_W; x += 4)
                vp_px_a(x, gy, 0xffffffu, 42);
        }

        /* Editor badge inside viewport top-left */
        vp_rect_a(VP_X + 4, VP_Y + 4, 108, 13, 0x0b0f17u, 195);
        ag_text(VP_X + 8, VP_Y + 7, "EDITOR GRID 32x16", AG_WARN);

        /* Last painted cursor cell outline */
        int cx = VP_X + editor_cursor_tx * TILE_SZ;
        int cy = VP_Y + editor_cursor_ty * TILE_SZ;
        ag_frame(cx, cy, TILE_SZ, TILE_SZ, 0xfacc15u);
    }

    /* Crisp viewport frame */
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2,
             (app_mode == MODE_EDITOR) ? AG_WARN : AG_BORDER2);
}

static void render_chrome(void) {
    /* 1. Top Studio Bar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x161d2bu, 0x1e2840u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, (app_mode == MODE_EDITOR) ? AG_WARN : AG_ACCENT);
    ag_text(14, 8, "VIBEHOP", AG_TEXT);

    const LevelMap *m = (app_mode == MODE_EDITOR) ? &edit_map : &cur_map;
    char sub[40];
    sub[0] = 0;
    if (custom_mode || app_mode == MODE_EDITOR) {
        str_cat(sub, (int)sizeof(sub), app_mode == MODE_EDITOR ? "EDIT: " : "CUSTOM: ");
        str_cat(sub, (int)sizeof(sub), m->name);
    } else {
        str_cat(sub, (int)sizeof(sub), "L");
        str_cat_int(sub, (int)sizeof(sub), cur_level + 1);
        str_cat(sub, (int)sizeof(sub), ": ");
        str_cat(sub, (int)sizeof(sub), m->name);
    }
    ag_text_clip(66, 8, 174, sub, AG_MUTED);

    /* Quick Level Buttons L1..L5 in top bar */
    for (int i = 0; i < NUM_LEVELS; ++i) {
        char lbl[4];
        lbl[0] = 'L';
        lbl[1] = (char)('1' + i);
        lbl[2] = 0;
        int active = (!custom_mode && cur_level == i && app_mode == MODE_PLAY);
        unsigned acc = level_cleared_flags[i] ? AG_OK : AG_ACCENT;
        ag_button(246 + i * 28, 3, 25, 17, lbl, active, acc, 0, 0, 0);
    }

    /* Mode, Restart, Save/Load, SFX top buttons */
    ag_button(394, 3, 62, 17, (app_mode == MODE_EDITOR) ? "PLAY(Tab)" : "EDIT (E)",
              app_mode == MODE_EDITOR,
              (app_mode == MODE_EDITOR) ? AG_OK : AG_WARN, 0, 0, 0);
    ag_button(460, 3, 48, 17, "RST(R)", 0, AG_ACCENT, 0, 0, 0);
    ag_button(512, 3, 44, 17, "SAV(S)", 0, AG_ACCENT2, 0, 0, 0);
    ag_button(560, 3, 40, 17, "LD(O)", 0, AG_ACCENT2, 0, 0, 0);
    ag_button(604, 3, 30, 17, sfx_enabled ? "SFX" : "MUT", sfx_enabled, AG_OK, 0, 0, 0);

    /* 2. Right Studio Sidebar (x = 524..633, y = 29..286) */
    int sx = 524, sy = 29, sw = 110, sh = 258;
    ag_panel(sx, sy, sw, sh, AG_PANEL, AG_BORDER);

    if (app_mode == MODE_PLAY) {
        ag_text(sx + 8, sy + 7, "HERO STATUS", AG_ACCENT);
        ag_rect(sx + 6, sy + 17, sw - 12, 1, AG_BORDER);

        /* Hearts */
        ag_text(sx + 8, sy + 24, "LIVES", AG_MUTED);
        if (custom_mode) {
            ag_text(sx + 48, sy + 24, "TEST", AG_OK);
        } else {
            for (int h = 0; h < 3; ++h) {
                draw_heart(sx + 50 + h * 11, sy + 24, h < lives);
            }
        }

        /* Score */
        ag_text(sx + 8, sy + 40, "SCORE", AG_MUTED);
        ag_text_int(sx + 48, sy + 40, score, 0xfacc15u);

        /* Coins */
        ag_text(sx + 8, sy + 54, "COINS", AG_MUTED);
        char cbuf[16];
        cbuf[0] = 0;
        str_cat_int(cbuf, (int)sizeof(cbuf), coins_got);
        str_cat(cbuf, (int)sizeof(cbuf), "/");
        str_cat_int(cbuf, (int)sizeof(cbuf), total_coins);
        ag_text(sx + 48, sy + 54, cbuf,
                (total_coins > 0 && coins_got >= total_coins) ? AG_OK : AG_TEXT);

        /* Time */
        char tbuf[16];
        format_time_short(tbuf, level_ms);
        ag_text(sx + 8, sy + 68, "TIME", AG_MUTED);
        ag_text(sx + 48, sy + 68, tbuf, AG_TEXT);

        /* Double-Jump Gauge */
        ag_text(sx + 8, sy + 84, "AIR JUMP", AG_MUTED);
        ag_panel(sx + 8, sy + 95, sw - 16, 10, AG_WELL, AG_BORDER);
        if (hero.djump_avail) {
            ag_rect(sx + 10, sy + 97, sw - 20, 6, 0x38bdf8u);
            ag_text(sx + 28, sy + 96, "READY", 0x06101eu);
        } else {
            ag_text(sx + 34, sy + 96, "USED", AG_MUTED);
        }

        /* Controls Card */
        ag_panel(sx + 6, sy + 112, sw - 12, 82, AG_WELL, AG_BORDER);
        ag_text(sx + 11, sy + 117, "CONTROLS", AG_ACCENT);
        ag_text(sx + 11, sy + 129, "A / D  Move", AG_TEXT);
        ag_text(sx + 11, sy + 140, "W/SPC  Jump", AG_TEXT);
        ag_text(sx + 11, sy + 151, "2xAir  Spark", AG_TEXT);
        ag_text(sx + 11, sy + 162, "E/Tab  Editor", AG_WARN);
        ag_text(sx + 11, sy + 173, "R      Reset", AG_MUTED);
        ag_text(sx + 11, sy + 183, "1-5    Levels", AG_MUTED);

        /* Sidebar quick action buttons */
        ag_button(sx + 6, sy + 200, sw - 12, 24, "LEVEL EDITOR", 0, AG_WARN, 0, 0, 0);
        ag_button(sx + 6, sy + 228, sw - 12, 24, "LOAD .VMAP", 0, AG_ACCENT2, 0, 0, 0);
    } else {
        /* Editor Mode Sidebar: 10-Tile Palette + Actions */
        const ThemePalette *th = &k_themes[ag_clamp(edit_map.theme, 0, NUM_THEMES - 1)];
        ag_text(sx + 8, sy + 6, "TILE PALETTE", AG_WARN);
        ag_rect(sx + 6, sy + 16, sw - 12, 1, AG_BORDER);

        for (int i = 0; i < TILE_COUNT; ++i) {
            int col = i & 1;
            int row = i >> 1;
            int bx = sx + 5 + col * 51;
            int by = sy + 20 + row * 28;
            int sel = (editor_brush == i);
            unsigned bg = sel ? ag_blend(AG_PANEL2, AG_WARN, 90) : AG_PANEL2;
            unsigned bd = sel ? AG_WARN : AG_BORDER;
            ag_panel(bx, by, 49, 25, bg, bd);
            draw_palette_icon(bx + 3, by + 5, i, th);
            ag_text(bx + 20, by + 9, k_tile_names[i], sel ? 0xffffffu : AG_TEXT);
        }

        /* Theme switcher */
        char th_lbl[20];
        th_lbl[0] = 0;
        str_cat(th_lbl, (int)sizeof(th_lbl), "SKY: ");
        str_cat(th_lbl, (int)sizeof(th_lbl), th->name);
        ag_button(sx + 6, sy + 164, sw - 12, 20, th_lbl, 0, AG_ACCENT, 0, 0, 0);

        /* Play Test button */
        ag_button(sx + 6, sy + 188, sw - 12, 22, "PLAY TEST", 1, AG_OK, 0, 0, 0);

        /* Save / Load */
        ag_button(sx + 6, sy + 214, 47, 19, "SAVE", 0, AG_ACCENT2, 0, 0, 0);
        ag_button(sx + 57, sy + 214, 47, 19, "LOAD", 0, AG_ACCENT2, 0, 0, 0);

        /* Border / Clear */
        ag_button(sx + 6, sy + 236, 47, 18, "FRAME", 0, AG_ACCENT, 0, 0, 0);
        ag_button(sx + 57, sy + 236, 47, 18, "CLEAR", 0, AG_DANGER, 0, 0, 0);
    }

    /* 3. Bottom Studio Dock (x = 7..633, y = 290..338) */
    ag_panel(7, 290, 627, 49, AG_PANEL, AG_BORDER);

    if (app_mode == MODE_PLAY) {
        ag_text(14, 295, "CAMPAIGN LEVELS", AG_MUTED);
        for (int i = 0; i < NUM_LEVELS; ++i) {
            int bx = 14 + i * 86;
            int active = (!custom_mode && cur_level == i);
            unsigned acc = level_cleared_flags[i] ? AG_OK : AG_ACCENT;
            char lbl[16];
            lbl[0] = (char)('1' + i);
            lbl[1] = ':';
            lbl[2] = ' ';
            int k = 3;
            for (int j = 0; k < 12 && k_level_names[i][j] && k_level_names[i][j] != ' '; ++j)
                lbl[k++] = k_level_names[i][j];
            if (level_cleared_flags[i] && k < 12) lbl[k++] = '*';
            lbl[k] = 0;
            ag_button(bx, 307, 82, 26, lbl, active, acc, 0, 0, 0);
        }
        /* Clickable touch/mouse play pad on bottom right */
        ag_text(452, 295, "QUICK PAD", AG_MUTED);
        ag_button(452, 307, 48, 26, "< LEFT", move_left_ticks > 0, AG_ACCENT, 0, 0, 0);
        ag_button(504, 307, 74, 26, "JUMP / 2X", !hero.on_ground, AG_OK, 0, 0, 0);
        ag_button(582, 307, 46, 26, "RGT >", move_right_ticks > 0, AG_ACCENT, 0, 0, 0);
    } else {
        /* Editor Bottom Dock: Brush info + Validation + Level Remix Templates */
        int has_start = 0, has_portal = 0, cnt_coins = 0, cnt_bots = 0;
        for (int y = 0; y < WORLD_H; ++y) {
            for (int x = 0; x < WORLD_W; ++x) {
                unsigned char t = edit_map.tiles[y][x];
                if (t == TILE_START) ++has_start;
                else if (t == TILE_PORTAL) ++has_portal;
                else if (t == TILE_COIN) ++cnt_coins;
                else if (t == TILE_BOT) ++cnt_bots;
            }
        }
        char info[80];
        info[0] = 0;
        str_cat(info, (int)sizeof(info), "BRUSH [");
        str_cat_int(info, (int)sizeof(info), editor_brush);
        str_cat(info, (int)sizeof(info), "]: ");
        str_cat(info, (int)sizeof(info), k_tile_long[editor_brush]);
        str_cat(info, (int)sizeof(info), "  CELL(");
        str_cat_int(info, (int)sizeof(info), editor_cursor_tx);
        str_cat(info, (int)sizeof(info), ",");
        str_cat_int(info, (int)sizeof(info), editor_cursor_ty);
        str_cat(info, (int)sizeof(info), ")");
        ag_text(14, 297, info, AG_TEXT);

        char stats[80];
        stats[0] = 0;
        str_cat(stats, (int)sizeof(stats), "START:");
        str_cat(stats, (int)sizeof(stats), has_start ? "OK" : "MISSING");
        str_cat(stats, (int)sizeof(stats), "  PORTAL:");
        str_cat(stats, (int)sizeof(stats), has_portal ? "OK" : "MISSING");
        str_cat(stats, (int)sizeof(stats), "  COINS:");
        str_cat_int(stats, (int)sizeof(stats), cnt_coins);
        str_cat(stats, (int)sizeof(stats), "  BOTS:");
        str_cat_int(stats, (int)sizeof(stats), cnt_bots);
        ag_text(14, 312, stats, (has_start && has_portal) ? AG_OK : AG_WARN);

        ag_text(14, 326, "Keys 0-9: Brush | Click cell: Paint/Toggle | T: Sky | S: Save | O: Load",
                AG_MUTED);

        /* Load built-in templates into editor to remix */
        ag_text(448, 296, "REMIX LEVEL:", AG_MUTED);
        for (int i = 0; i < NUM_LEVELS; ++i) {
            char lbl[4];
            lbl[0] = 'L';
            lbl[1] = (char)('1' + i);
            lbl[2] = 0;
            ag_button(448 + i * 36, 309, 32, 22, lbl, 0, AG_WARN, 0, 0, 0);
        }
    }

    /* 4. Status Bar (y = 342..359) */
    const char *left_msg = (toast_ticks > 0 && toast_msg[0])
        ? toast_msg
        : ((app_mode == MODE_EDITOR)
           ? "EDITOR: Paint tiles on 32x16 grid | Tab=Play Test | S=Save /home/user/level.vmap | Q/Esc=Quit"
           : "A/D Move | W/Space Jump+Double-Jump | Stomp Bots | E Edit Level | 1-5 Levels | Q/Esc Quit");

    ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
    ag_text_clip(8, AG_H - 12, AG_W - 120, left_msg,
                 (toast_ticks > 0) ? toast_col : AG_MUTED);
    ag_text(AG_W - 106, AG_H - 12, "640x360 60FPS", AG_TEXT);
}

static void render_frame(void) {
    ag_clear(AG_BG);
    render_viewport();
    render_chrome();
}

/* --- Editor Paint & Utility Actions --- */
static void editor_paint_cell(int tx, int ty, int brush) {
    if (tx < 0 || tx >= WORLD_W || ty < 0 || ty >= WORLD_H) return;
    editor_cursor_tx = tx;
    editor_cursor_ty = ty;

    if (brush == TILE_START || brush == TILE_PORTAL) {
        /* Keep Start Flag and Exit Portal unique */
        for (int y = 0; y < WORLD_H; ++y) {
            for (int x = 0; x < WORLD_W; ++x) {
                if (edit_map.tiles[y][x] == (unsigned char)brush)
                    edit_map.tiles[y][x] = TILE_EMPTY;
            }
        }
        edit_map.tiles[ty][tx] = (unsigned char)brush;
    } else if (brush != TILE_EMPTY && edit_map.tiles[ty][tx] == (unsigned char)brush) {
        /* Convenient toggle-erase on clicking identical tile */
        edit_map.tiles[ty][tx] = TILE_EMPTY;
    } else {
        edit_map.tiles[ty][tx] = (unsigned char)brush;
    }
    ag_scpy(edit_map.name, "CUSTOM LEVEL", (int)sizeof(edit_map.name));
}

static void editor_clear_map(void) {
    vu_memset(edit_map.tiles, TILE_EMPTY, sizeof(edit_map.tiles));
    for (int x = 0; x < WORLD_W; ++x) {
        edit_map.tiles[14][x] = TILE_GRASS;
        edit_map.tiles[15][x] = TILE_BRICK;
    }
    edit_map.tiles[13][2] = TILE_START;
    edit_map.tiles[13][29] = TILE_PORTAL;
    ag_scpy(edit_map.name, "CUSTOM LEVEL", (int)sizeof(edit_map.name));
    set_toast("Cleared canvas with starter floor, Start & Portal", AG_ACCENT, 90);
}

static void editor_frame_map(void) {
    for (int x = 0; x < WORLD_W; ++x) {
        if (edit_map.tiles[15][x] == TILE_EMPTY) edit_map.tiles[15][x] = TILE_BRICK;
        if (edit_map.tiles[14][x] == TILE_EMPTY) edit_map.tiles[14][x] = TILE_GRASS;
    }
    for (int y = 0; y < WORLD_H; ++y) {
        if (edit_map.tiles[y][0] == TILE_EMPTY) edit_map.tiles[y][0] = TILE_BRICK;
        if (edit_map.tiles[y][WORLD_W - 1] == TILE_EMPTY)
            edit_map.tiles[y][WORLD_W - 1] = TILE_BRICK;
    }
    set_toast("Added solid floor & side walls", AG_ACCENT, 80);
}

static void action_save_vmap(void) {
    char saved[64];
    const LevelMap *src = (app_mode == MODE_EDITOR) ? &edit_map : &cur_map;
    int rc = save_vmap_file(src, saved, (int)sizeof(saved));
    if (rc == 0) {
        char msg[80];
        ag_scpy(msg, "SAVED ", (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), saved);
        set_toast(msg, AG_OK, 130);
        sfx_coin();
    } else {
        set_toast("SAVE FAILED (check /home/user space)", AG_DANGER, 120);
        sfx_hurt();
    }
}

static void action_load_vmap(void) {
    char loaded[64];
    LevelMap tmp;
    int rc = load_vmap_file(&tmp, loaded, (int)sizeof(loaded));
    if (rc == 0) {
        vu_memcpy(&edit_map, &tmp, sizeof(edit_map));
        if (app_mode == MODE_PLAY) {
            custom_mode = 1;
            init_play_from_map(&edit_map, 1);
        }
        char msg[80];
        ag_scpy(msg, "LOADED ", (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), loaded);
        set_toast(msg, AG_OK, 130);
        sfx_coin();
    } else {
        set_toast("No saved /home/user/level.vmap found (press S first)", AG_WARN, 120);
    }
}

static void advance_after_overlay(void) {
    if (play_state == PSTATE_GAMEOVER) {
        init_play_from_map(&cur_map, 1);
    } else if (play_state == PSTATE_CLEARED) {
        if (custom_mode) {
            init_play_from_map(&edit_map, 1);
        } else if (cur_level + 1 < NUM_LEVELS) {
            start_handcrafted_level(cur_level + 1, 0);
        } else {
            start_handcrafted_level(0, 1);
        }
    } else if (play_state == PSTATE_VICTORY) {
        start_handcrafted_level(0, 1);
    }
}

/* --- Input Handling --- */
static void handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) {
        want_quit = 1;
        return;
    }

    if (k == '\t') {
        if (app_mode == MODE_EDITOR) play_editor_map();
        else enter_editor_mode();
        return;
    }
    if (k == 'e' || k == 'E') {
        if (app_mode == MODE_PLAY) enter_editor_mode();
        else play_editor_map();
        return;
    }
    if (k == 's' || k == 'S') {
        action_save_vmap();
        return;
    }
    if (k == 'o' || k == 'O') {
        action_load_vmap();
        return;
    }
    if (k == 'm' || k == 'M') {
        sfx_enabled = !sfx_enabled;
        set_toast(sfx_enabled ? "SFX: ON" : "SFX: MUTED", AG_ACCENT, 70);
        return;
    }

    if (app_mode == MODE_EDITOR) {
        if (k >= '0' && k <= '9') {
            editor_brush = k - '0';
            char msg[48];
            ag_scpy(msg, "BRUSH: ", (int)sizeof(msg));
            str_cat(msg, (int)sizeof(msg), k_tile_long[editor_brush]);
            set_toast(msg, AG_WARN, 70);
        } else if (k == 't' || k == 'T') {
            edit_map.theme = (edit_map.theme + 1) % NUM_THEMES;
            char msg[40];
            ag_scpy(msg, "SKY THEME: ", (int)sizeof(msg));
            str_cat(msg, (int)sizeof(msg), k_themes[edit_map.theme].name);
            set_toast(msg, AG_ACCENT, 70);
        } else if (k == 'c' || k == 'C') {
            editor_clear_map();
        } else if (k == 'w' || k == 'W') {
            if (editor_cursor_ty > 0) --editor_cursor_ty;
        } else if (k == 'a' || k == 'A') {
            if (editor_cursor_tx > 0) --editor_cursor_tx;
        } else if (k == 'd' || k == 'D') {
            if (editor_cursor_tx < WORLD_W - 1) ++editor_cursor_tx;
        } else if (k == ' ') {
            editor_paint_cell(editor_cursor_tx, editor_cursor_ty, editor_brush);
        }
        return;
    }

    /* MODE_PLAY keys */
    if (k >= '1' && k <= '5') {
        start_handcrafted_level(k - '1', 0);
        return;
    }
    if (k == 'r' || k == 'R') {
        init_play_from_map(&cur_map, 1);
        set_toast("Level restarted", AG_ACCENT, 60);
        return;
    }

    if (play_state != PSTATE_ACTIVE) {
        if (k == ' ' || k == '\n') advance_after_overlay();
        return;
    }

    switch (k) {
    case 'a': case 'A':
        move_left_ticks = HOLD_KEY_TICKS;
        move_right_ticks = 0;
        break;
    case 'd': case 'D':
        move_right_ticks = HOLD_KEY_TICKS;
        move_left_ticks = 0;
        break;
    case 'w': case 'W': case ' ':
        trigger_jump_input();
        break;
    default:
        break;
    }
}

static void handle_click(int mx, int my) {
    /* 1. Top Studio Bar clicks */
    if (my < 24) {
        for (int i = 0; i < NUM_LEVELS; ++i) {
            if (ag_hit(mx, my, 246 + i * 28, 3, 25, 17)) {
                if (app_mode == MODE_EDITOR) {
                    load_builtin_into_map(i, &edit_map);
                    cur_level = i;
                    set_toast("Loaded level into Editor to remix", AG_WARN, 90);
                } else {
                    start_handcrafted_level(i, 0);
                }
                return;
            }
        }
        if (ag_hit(mx, my, 394, 3, 62, 17)) {
            if (app_mode == MODE_EDITOR) play_editor_map();
            else enter_editor_mode();
            return;
        }
        if (ag_hit(mx, my, 460, 3, 48, 17)) {
            if (app_mode == MODE_PLAY) init_play_from_map(&cur_map, 1);
            else editor_clear_map();
            return;
        }
        if (ag_hit(mx, my, 512, 3, 44, 17)) { action_save_vmap(); return; }
        if (ag_hit(mx, my, 560, 3, 40, 17)) { action_load_vmap(); return; }
        if (ag_hit(mx, my, 604, 3, 30, 17)) {
            sfx_enabled = !sfx_enabled;
            set_toast(sfx_enabled ? "SFX: ON" : "SFX: MUTED", AG_ACCENT, 70);
            return;
        }
        return;
    }

    /* 2. Viewport Clicks */
    if (ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        if (app_mode == MODE_EDITOR) {
            int tx = (mx - VP_X) / TILE_SZ;
            int ty = (my - VP_Y) / TILE_SZ;
            editor_paint_cell(tx, ty, editor_brush);
            return;
        }
        if (play_state != PSTATE_ACTIVE) {
            advance_after_overlay();
            return;
        }
        /* Play mode viewport click: jump if clicking top half, nudge left/right bottom */
        if (my < VP_Y + VP_H / 2) {
            trigger_jump_input();
        } else if (mx < VP_X + VP_W / 2) {
            move_left_ticks = HOLD_KEY_TICKS + 4;
            move_right_ticks = 0;
        } else {
            move_right_ticks = HOLD_KEY_TICKS + 4;
            move_left_ticks = 0;
        }
        return;
    }

    /* 3. Right Sidebar Clicks */
    int sx = 524, sy = 29, sw = 110;
    if (ag_hit(mx, my, sx, sy, sw, 258)) {
        if (app_mode == MODE_PLAY) {
            if (ag_hit(mx, my, sx + 6, sy + 200, sw - 12, 24)) {
                enter_editor_mode();
            } else if (ag_hit(mx, my, sx + 6, sy + 228, sw - 12, 24)) {
                action_load_vmap();
            }
        } else {
            for (int i = 0; i < TILE_COUNT; ++i) {
                int col = i & 1;
                int row = i >> 1;
                int bx = sx + 5 + col * 51;
                int by = sy + 20 + row * 28;
                if (ag_hit(mx, my, bx, by, 49, 25)) {
                    editor_brush = i;
                    char msg[48];
                    ag_scpy(msg, "BRUSH: ", (int)sizeof(msg));
                    str_cat(msg, (int)sizeof(msg), k_tile_long[i]);
                    set_toast(msg, AG_WARN, 70);
                    return;
                }
            }
            if (ag_hit(mx, my, sx + 6, sy + 164, sw - 12, 20)) {
                edit_map.theme = (edit_map.theme + 1) % NUM_THEMES;
                return;
            }
            if (ag_hit(mx, my, sx + 6, sy + 188, sw - 12, 22)) {
                play_editor_map();
                return;
            }
            if (ag_hit(mx, my, sx + 6, sy + 214, 47, 19)) { action_save_vmap(); return; }
            if (ag_hit(mx, my, sx + 57, sy + 214, 47, 19)) { action_load_vmap(); return; }
            if (ag_hit(mx, my, sx + 6, sy + 236, 47, 18)) { editor_frame_map(); return; }
            if (ag_hit(mx, my, sx + 57, sy + 236, 47, 18)) { editor_clear_map(); return; }
        }
        return;
    }

    /* 4. Bottom Studio Dock Clicks */
    if (ag_hit(mx, my, 7, 290, 627, 49)) {
        if (app_mode == MODE_PLAY) {
            for (int i = 0; i < NUM_LEVELS; ++i) {
                if (ag_hit(mx, my, 14 + i * 86, 307, 82, 26)) {
                    start_handcrafted_level(i, 0);
                    return;
                }
            }
            if (ag_hit(mx, my, 452, 307, 48, 26)) {
                move_left_ticks = HOLD_KEY_TICKS + 4;
                move_right_ticks = 0;
            } else if (ag_hit(mx, my, 504, 307, 74, 26)) {
                if (play_state != PSTATE_ACTIVE) advance_after_overlay();
                else trigger_jump_input();
            } else if (ag_hit(mx, my, 582, 307, 46, 26)) {
                move_right_ticks = HOLD_KEY_TICKS + 4;
                move_left_ticks = 0;
            }
        } else {
            for (int i = 0; i < NUM_LEVELS; ++i) {
                if (ag_hit(mx, my, 448 + i * 36, 309, 32, 22)) {
                    load_builtin_into_map(i, &edit_map);
                    cur_level = i;
                    set_toast("Loaded handcrafted level into Editor", AG_WARN, 90);
                    return;
                }
            }
        }
    }
}

/* --- Offscreen Buffer Allocation & CLI Modes --- */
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
    vibe_print("VibeHop - 60 FPS 2D Pixel Platformer & Tile Level Editor (VibeOS)\n");
    vibe_print("Usage: vibehop [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 platformer & level editor\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Verify physics, coin pickup, .vmap round-trip & export BMP\n\n");
    vibe_print("Play Controls:\n");
    vibe_print("  A / D        Run left / right\n");
    vibe_print("  W / Space    Jump & Mid-Air Double-Jump Spark (with coyote time)\n");
    vibe_print("  1 - 5        Select handcrafted level 1..5\n");
    vibe_print("  R            Restart current level\n");
    vibe_print("  E / Tab      Switch to Interactive Tile Level Editor\n");
    vibe_print("  S / O        Save / Load custom level (/home/user/level.vmap)\n");
    vibe_print("  M            Toggle retro synth SFX\n");
    vibe_print("  Q / Esc      Quit\n\n");
    vibe_print("Level Editor Controls:\n");
    vibe_print("  Click Grid   Paint selected tile (click same tile to toggle erase)\n");
    vibe_print("  0 - 9        Select brush (Air, Brick, Grass, Pad, Spike, Coin, Bot, Plat, Start, Exit)\n");
    vibe_print("  Tab / E      Immediately play-test custom level\n");
    vibe_print("  T / C        Cycle sky theme / Clear to starter template\n");
}

static int run_self_test(void) {
    sfx_enabled = 0;
    if (alloc_buffers() < 0) {
        vibe_print("vibehop: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify all 5 handcrafted levels load with Start, Portal, and Coins */
    for (int i = 0; i < NUM_LEVELS; ++i) {
        LevelMap lm;
        load_builtin_into_map(i, &lm);
        int has_s = 0, has_p = 0, has_c = 0;
        for (int y = 0; y < WORLD_H; ++y) {
            for (int x = 0; x < WORLD_W; ++x) {
                if (lm.tiles[y][x] == TILE_START) ++has_s;
                else if (lm.tiles[y][x] == TILE_PORTAL) ++has_p;
                else if (lm.tiles[y][x] == TILE_COIN) ++has_c;
            }
        }
        if (has_s != 1 || has_p != 1 || has_c < 3) {
            vibe_print("vibehop: FAIL (level validation)\n");
            return 1;
        }
    }

    /* 2. Verify .vmap serialize / parse round-trip on Level 3 (contains all tile types) */
    LevelMap orig, parsed;
    load_builtin_into_map(2, &orig);
    char vbuf[1024];
    int vlen = vmap_serialize(&orig, vbuf, (int)sizeof(vbuf));
    if (vlen < 512 || !vmap_parse(vbuf, vlen, &parsed)) {
        vibe_print("vibehop: FAIL (vmap serialize/parse)\n");
        return 1;
    }
    if (parsed.theme != orig.theme || !ag_streq(parsed.name, orig.name) ||
        vu_memcmp(parsed.tiles, orig.tiles, sizeof(orig.tiles)) != 0) {
        vibe_print("vibehop: FAIL (vmap mismatch)\n");
        return 1;
    }

    /* 3. Simulate jump, double-jump, gravity, ground collision & coin pickup on Level 1 */
    start_handcrafted_level(0, 1);
    /* Settle on floor */
    for (int f = 0; f < 4; ++f) step_physics();
    if (!hero.on_ground) {
        vibe_print("vibehop: FAIL (ground settle)\n");
        return 1;
    }
    int ground_y = hero.y;
    int start_x = hero.x;

    /* Phase A: Vertical jump + mid-air double-jump spark + gravity return to solid ground */
    trigger_jump_input();
    int min_y = hero.y;
    int saw_airborne = 0;
    int saw_djump = 0;
    for (int f = 0; f < 80; ++f) {
        if (f == 14) trigger_jump_input();
        step_physics();
        if (!hero.on_ground) saw_airborne = 1;
        if (!hero.djump_avail) saw_djump = 1;
        if (hero.y < min_y) min_y = hero.y;
    }

    if (!saw_airborne || !saw_djump || min_y > ground_y - 60 * FP) {
        vibe_print("vibehop: FAIL (jump/gravity physics)\n");
        return 1;
    }
    if (!hero.on_ground || hero.y != ground_y || !hero.djump_avail) {
        vibe_print("vibehop: FAIL (ground collision)\n");
        return 1;
    }

    /* Phase B: Run right along Level 1 grass deck, picking up golden coins */
    for (int f = 0; f < 42; ++f) {
        if (f < 32) move_right_ticks = 4;
        step_physics();
    }
    if (!hero.on_ground || hero.y != ground_y ||
        hero.x <= start_x + 56 * FP || coins_got < 2 || score < 200) {
        vibe_print("vibehop: FAIL (run/coin pickup)\n");
        return 1;
    }

    /* Phase C: Kick a dynamic leap forward for an iconic action screenshot */
    trigger_jump_input();
    for (int f = 0; f < 10; ++f) {
        move_right_ticks = 4;
        step_physics();
    }

    /* 4. Render crisp 640x360 frame & verify non-blank content */
    render_frame();
    int distinct = 0;
    unsigned prev = ag_fb[0];
    for (int i = 1; i < AG_W * AG_H; i += 31) {
        if (ag_fb[i] != prev) { ++distinct; prev = ag_fb[i]; }
    }
    if (distinct < 200) {
        vibe_print("vibehop: FAIL (render)\n");
        return 1;
    }

    /* 5. Save and verify /home/user/vibehop-test.bmp */
    const char *bmp_path = "/home/user/vibehop-test.bmp";
    long rc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibehop: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }
    long got = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibehop: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibehop: OK\n");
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
        vibe_print("vibehop: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibehop: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibehop: failed to open 640x360 canvas\n");
        return 1;
    }

    start_handcrafted_level(0, 1);
    set_toast("Welcome to VibeHop! A/D Move, W/Space Jump+2x, E Edit Level", AG_ACCENT, 160);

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

        /* 3. Step 60 FPS simulation & render */
        step_physics();
        render_frame();

        /* 4. Present framebuffer (exit cleanly on Esc / close) */
        if (ag_present() < 0) return 0;

        /* 5. Pace to ~60 FPS */
        unsigned long dt = (unsigned long)vibe_clock_ms() - t0;
        if (dt < 16ul) vibe_sleep((unsigned)(16ul - dt));
        else vibe_sleep(1u);
    }

    return 0;
}
