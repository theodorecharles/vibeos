/* VibeRogue - Classic Graphical Turn-Based Procedural Dungeon Roguelike
 * with Real Ray-Cast Field-of-View Torch Lighting, Monsters, Loot,
 * Multi-Floor Descent & Floor-5 Dragon Boss for VibeOS (640x360).
 * Freestanding x86-64 C99; pure integer math; zero host libc.
 * Uses user/art_gfx.h and user/vibe_util.h. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Map & Screen Layout Constants (640 x 360) --- */
#define MAP_W           32
#define MAP_H           20
#define TILE_SZ         14

#define VP_FRAME_X      6
#define VP_FRAME_Y      28
#define VP_FRAME_W      (MAP_W * TILE_SZ + 4)   /* 452 */
#define VP_FRAME_H      (MAP_H * TILE_SZ + 4)   /* 284 */
#define MAP_X           8
#define MAP_Y           30
#define MAP_PX_W        (MAP_W * TILE_SZ)       /* 448 */
#define MAP_PX_H        (MAP_H * TILE_SZ)       /* 280 */

#define ACTBAR_X        6
#define ACTBAR_Y        314
#define ACTBAR_W        452
#define ACTBAR_H        24

#define SIDE_X          462
#define SIDE_W          172
#define HERO_CARD_Y     28
#define HERO_CARD_H     84
#define INV_CARD_Y      116
#define INV_CARD_H      92
#define LOG_CARD_Y      212
#define LOG_CARD_H      126

/* --- Gameplay Limits --- */
#define MAX_FLOORS      5
#define MAX_ROOMS       12
#define MAX_BSP_NODES   32
#define MAX_MONSTERS    24
#define MAX_ITEMS       32
#define MAX_INV         6
#define MAX_LOG         10
#define LOG_LINE_LEN    32
#define MAX_SCORES      5
#define MAX_SPARKS      24
#define BASE_TORCH_R    7

/* --- Tile Types --- */
enum {
    TILE_WALL   = 0,
    TILE_FLOOR  = 1,
    TILE_STAIRS = 2
};

/* --- Monster Kinds --- */
enum {
    MON_SLIME    = 0,
    MON_GOBLIN   = 1,
    MON_SKELETON = 2,
    MON_DRAGON   = 3
};

/* --- Item Kinds --- */
enum {
    ITEM_NONE      = 0,
    ITEM_CHEST     = 1,
    ITEM_GOLD      = 2,
    ITEM_POTION    = 3,
    ITEM_HI_POTION = 4,
    ITEM_SWORD     = 5,
    ITEM_SHIELD    = 6,
    ITEM_SCROLL    = 7,
    ITEM_TORCH     = 8
};

/* --- Game States --- */
enum {
    STATE_PLAYING = 0,
    STATE_DEAD    = 1,
    STATE_VICTORY = 2
};

/* --- Data Structures --- */
typedef struct {
    int x, y, w, h;
    int cx, cy;
} Room;

typedef struct {
    int x, y, w, h;
    int left, right;
    int room_idx;
} BspNode;

typedef struct {
    int alive;
    int kind;
    int tier;
    int x, y;
    int hp, max_hp;
    int atk, def;
    int xp_val, gold_val;
    int alerted;
    int last_px, last_py;
    int alert_ttl;
    int breath_cd;
    int flash_ticks;
    int facing; /* 0 = right, 1 = left */
} Monster;

typedef struct {
    int active;
    int kind;
    int power; /* heal amount, gold value, or +ATK/+DEF bonus */
    int x, y;
    char name[22];
} FloorItem;

typedef struct {
    int kind;
    int power;
    char name[22];
} InvSlot;

typedef struct {
    int x, y;
    int hp, max_hp;
    int xp, xp_next;
    int level;
    int base_atk, base_def;
    int wpn_bonus, shd_bonus;
    char wpn_name[18];
    char shd_name[18];
    int gold;
    int kills;
    int turns;
    int regen_cnt;
    int torch_buff;
    int facing;      /* 0 = right, 1 = left */
    int hurt_ticks;
    int hit_ticks;
    int hit_tx, hit_ty;
    int hit_crit;
    int last_dmg;
} Hero;

typedef struct {
    int active;
    int tx, ty;
    int ttl;
    unsigned color;
    int dmg;
    int crit;
} HitSpark;

typedef struct {
    char text[LOG_LINE_LEN];
    unsigned color;
} LogEntry;

typedef struct {
    int score;
    int gold;
    int floor;
    int level;
    int kills;
    int victory;
    char cause[24];
} Tombstone;

typedef struct {
    const char *name;
    unsigned wall_top;
    unsigned wall_face;
    unsigned wall_mortar;
    unsigned wall_hi;
    unsigned floor_a;
    unsigned floor_b;
    unsigned floor_mortar;
    unsigned accent;
} FloorTheme;

/* --- Floor Palettes (5 Distinct Dungeon Biomes) --- */
static const FloorTheme floor_themes[MAX_FLOORS] = {
    /* Floor 1: Mossy Crypt */
    { "MOSSY CRYPT",      0x525d68u, 0x3b444eu, 0x222830u, 0x6e7b88u,
                          0x323943u, 0x2b313au, 0x1e232bu, 0x4ade80u },
    /* Floor 2: Forgotten Catacombs */
    { "CATACOMBS",        0x525a76u, 0x383f58u, 0x212638u, 0x707b9eu,
                          0x2d3347u, 0x262b3du, 0x1a1e2cu, 0x60a5fau },
    /* Floor 3: Sunken Vault */
    { "SUNKEN VAULT",     0x3d5c62u, 0x294248u, 0x18292eu, 0x567d84u,
                          0x23383du, 0x1e3035u, 0x142226u, 0x2dd4bfu },
    /* Floor 4: Obsidian Halls */
    { "OBSIDIAN HALLS",   0x574854u, 0x3c303au, 0x221a21u, 0x756070u,
                          0x30262eu, 0x292027u, 0x1b141au, 0xfb923cu },
    /* Floor 5: Dragon's Sanctum */
    { "DRAGON SANCTUM",   0x683c42u, 0x49252au, 0x281216u, 0x8b5258u,
                          0x361e23u, 0x2e191du, 0x1f1013u, 0xf87171u }
};

/* --- Global Game State (Static BSS, Zero Large Stack Arrays) --- */
static unsigned char map_tiles[MAP_H][MAP_W];
static unsigned char map_var[MAP_H][MAP_W];
static unsigned char map_vis[MAP_H][MAP_W];
static unsigned char map_seen[MAP_H][MAP_W];
static unsigned char map_light[MAP_H][MAP_W];

static Room rooms[MAX_ROOMS];
static int room_count = 0;
static BspNode bsp_nodes[MAX_BSP_NODES];
static int bsp_count = 0;

static Monster monsters[MAX_MONSTERS];
static FloorItem floor_items[MAX_ITEMS];
static InvSlot inventory[MAX_INV];
static LogEntry log_buf[MAX_LOG];
static int log_count = 0;
static HitSpark sparks[MAX_SPARKS];

static Tombstone high_scores[MAX_SCORES];
static int high_score_count = 0;

static Hero hero;
static int cur_floor = 1;
static int stairs_x = 1, stairs_y = 1;
static int dragon_slain = 0;
static int game_state = STATE_PLAYING;
static char death_cause[24];
static int final_score = 0;
static int score_saved_this_run = 0;

static unsigned rng_state = 0x5a17d9c3u;
static unsigned run_seed = 1337u;
static unsigned anim_tick = 0u;
static int interactive_mode = 0;
static int sfx_enabled = 1;
static int want_quit = 0;

/* BFS scratch buffers for connectivity & stairs placement */
static short bfs_dist[MAP_H][MAP_W];
static short bfs_qx[MAP_W * MAP_H];
static short bfs_qy[MAP_W * MAP_H];

/* --- 14x14 Pixel-Art Sprites (Exact 14 rows x 14 columns each) --- */
static const char *const spr_hero[14] = {
    ".....CCCC.....",
    "....OHHHHO....",
    "....OHVVHO....",
    ".....OSSO.....",
    "..OO.GAAG.OO..",
    ".OBBOAAAGOOSS.",
    ".OBGOAAAGOSs..",
    ".OBGOAAAGO....",
    "..OO.GGGG.....",
    ".....OAAO.....",
    "....OA..AO....",
    "....OK..KO....",
    "...OOK..KOO...",
    ".............."
};

static const char *const spr_slime[14] = {
    "..............",
    "..............",
    ".....OOOO.....",
    "...OOGGGGOO...",
    "..OGWWGGGGGO..",
    ".OGWWGGGGGGGO.",
    ".OGGGGGGGGGGO.",
    ".OGGOOGGOOGGO.",
    ".OGGOOGGOOGGO.",
    ".OGGDDDDDDGGO.",
    ".ODDDDDDDDDDO.",
    "..OODDDDDDOO..",
    "....OOOOOO....",
    ".............."
};

static const char *const spr_goblin[14] = {
    "..............",
    ".OO..OOOO..OO.",
    "..OOGGGGGGOO..",
    "...OGRGGRGO...",
    "....OGGGGO....",
    "....OLLLLOO...",
    "...OLLGGLLOS..",
    "..OOLLLLLLOS..",
    "..OG.LLLL.OO..",
    ".....OLLO.....",
    "....OL..LO....",
    "....OG..GO....",
    "...OOG..GOO...",
    ".............."
};

static const char *const spr_skeleton[14] = {
    "..............",
    "....OOOOOO....",
    "...OOWWWWOO...",
    "...OWRWWROW...",
    "...OOWWWWOO...",
    "....OWOWOW....",
    "..OO.OOOO.OO..",
    ".OWWOOWWWOSS..",
    "..OO.OWWOOS...",
    ".....OOWO.....",
    "....OW..WO....",
    "....OW..WO....",
    "...OOW..WOO...",
    ".............."
};

static const char *const spr_dragon[14] = {
    "..OO......OO..",
    ".OYYO.OO.OYYO.",
    "..OORRRRRROO..",
    ".ORROAYYAORRO.",
    "ORWROARRROWRRO",
    "ORRROYYYYORRRO",
    "ORROORYYROORRO",
    ".OO.ORYYRO.OO.",
    "...OORYYROO...",
    "..ORRRYYRRRO..",
    "..OORRRRRROO..",
    "...OOR..ROO...",
    "..OOY....YOO..",
    ".............."
};

static const char *const spr_chest[14] = {
    "..............",
    "..............",
    "..OOOOOOOOOO..",
    ".OIIIIIIIIIIO.",
    ".OIBBWWWWBBIO.",
    ".OIBBBBBBBBIO.",
    ".OIIIIGGIIIIO.",
    ".OIBBGGGGGBIO.",
    ".OIBBDGGDBBIO.",
    ".OIBBDDDDBBIO.",
    ".OIIIIIIIIIIO.",
    "..OOOOOOOOOO..",
    "..............",
    ".............."
};

static const char *const spr_potion[14] = {
    "..............",
    ".....OOOO.....",
    ".....OCCO.....",
    "....OOGGOO....",
    ".....OGGO.....",
    "....OGGGGO....",
    "...OGRWWGGO...",
    "..OGRWRRRGGO..",
    "..OGRRRRRRGO..",
    "..OGRRRRRRGO..",
    "..OGDDDDDDGO..",
    "...OGDDDDGO...",
    "....OOOOOO....",
    ".............."
};

static const char *const spr_sword[14] = {
    "..............",
    "..........OO..",
    ".........OWSO.",
    "........OWSSO.",
    ".......OWSSO..",
    "......OWSSO...",
    ".....OWSSO....",
    "...OO.SSO.....",
    "..OGGOSO......",
    "...OOGGO......",
    "..OKKOOG......",
    ".OYYO.........",
    "..OO..........",
    ".............."
};

static const char *const spr_shield[14] = {
    "..............",
    "..OOOOOOOOOO..",
    ".OSSSSSSSSSSO.",
    ".OSBBBGGGBBSO.",
    ".OSBBBGGGBBSO.",
    ".OSGGGGGGGGSO.",
    ".OSGGGGGGGGSO.",
    "..OSBBGGGBSO..",
    "..OSBBGGGBSO..",
    "...OSBGGGBO...",
    "....OSGGSO....",
    ".....OSSO.....",
    "......OO......",
    ".............."
};

static const char *const spr_scroll[14] = {
    "..............",
    "....OOOOOO....",
    "...OPPPPPPO...",
    "..OPWWWWPPPO..",
    "..OPPPFFPPPO..",
    "..OPPFFFFPPO..",
    "..OPPPFFPPPO..",
    "..OPPPDDPPPO..",
    "..OPDDDDDDPO..",
    "...OYYYYYYO...",
    "....OOOOOO....",
    "..............",
    "..............",
    ".............."
};

static const char *const spr_torch[14] = {
    "..............",
    "......OO......",
    ".....OYYO.....",
    "....OYWWYO....",
    "....OYYYYO....",
    ".....OFFO.....",
    "....OOGGOO....",
    "....OGYYGO....",
    "....OOGGOO....",
    ".....OKKO.....",
    ".....OKKO.....",
    ".....OKKO.....",
    ".....OOOO.....",
    ".............."
};

static const char *const spr_gold[14] = {
    "..............",
    "..............",
    "..............",
    "..............",
    "......OO......",
    "....OOWYOO....",
    "...OYYYYYYO...",
    "..OYWYYYYDYO..",
    ".OYYYYDYYYYYO.",
    ".OYDYYYYYYDYO.",
    "..OODDDDDDOO..",
    "....OOOOOO....",
    "..............",
    ".............."
};

static const char *const spr_tombstone[14] = {
    "..............",
    "....OOOOOO....",
    "...OSSSSSSO...",
    "..OSWWWWSSSO..",
    "..OSDDDDDSSO..",
    "..OSWSSSWSSO..",
    "..OSWSSSWSSO..",
    "..OSDDDDDSSO..",
    "..OSSSSSSSSO..",
    "..OSDDDDDSSO..",
    ".OODDDDDDDDOO.",
    ".OGGGGGGGGGGO.",
    "..OOOOOOOOOO..",
    ".............."
};

static const char *const spr_crown[14] = {
    "..............",
    "..............",
    "..OO..OO..OO..",
    ".OYYOOYYOOYYO.",
    ".OYWYYWWYYWYO.",
    ".OYYYYYYYYYYO.",
    ".OYRYGYYGYRYO.",
    ".OYYYYYYYYYYO.",
    ".ODDDDDDDDDDO.",
    "..OOOOOOOOOO..",
    "..............",
    "..............",
    "..............",
    ".............."
};

/* --- Pure Integer String & PRNG Helpers --- */
static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || cap <= 0) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void rng_seed(unsigned s) {
    rng_state = s ? (s * 2654435761u ^ 0x9e3779b9u) : 0x5a17d9c3u;
    if (rng_state == 0u) rng_state = 0x5a17d9c3u;
}

static unsigned rng_next(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static int rng_range(int n) {
    if (n <= 1) return 0;
    return (int)(rng_next() % (unsigned)n);
}

/* Optional retro synth SFX (strictly skipped in headless --self-test) */
static void play_sfx(unsigned voice, unsigned wave, unsigned freq, unsigned vol, unsigned ms) {
    if (!interactive_mode || !sfx_enabled) return;
    (void)vibe_audio_synth(voice & 3u, 1u, wave & 3u, freq, vol, ms);
}

/* --- Combat Log --- */
static void log_clear(void) {
    log_count = 0;
    for (int i = 0; i < MAX_LOG; ++i) {
        log_buf[i].text[0] = 0;
        log_buf[i].color = AG_MUTED;
    }
}

static void log_add(const char *msg, unsigned color) {
    if (!msg) return;
    if (log_count < MAX_LOG) {
        ag_scpy(log_buf[log_count].text, msg, LOG_LINE_LEN);
        log_buf[log_count].color = color;
        ++log_count;
    } else {
        for (int i = 0; i < MAX_LOG - 1; ++i) {
            ag_scpy(log_buf[i].text, log_buf[i + 1].text, LOG_LINE_LEN);
            log_buf[i].color = log_buf[i + 1].color;
        }
        ag_scpy(log_buf[MAX_LOG - 1].text, msg, LOG_LINE_LEN);
        log_buf[MAX_LOG - 1].color = color;
    }
}

/* --- Hit Spark Animations --- */
static void spawn_spark(int tx, int ty, unsigned color, int dmg, int crit) {
    for (int i = 0; i < MAX_SPARKS; ++i) {
        if (!sparks[i].active) {
            sparks[i].active = 1;
            sparks[i].tx = tx;
            sparks[i].ty = ty;
            sparks[i].ttl = crit ? 18 : 12;
            sparks[i].color = color;
            sparks[i].dmg = dmg;
            sparks[i].crit = crit;
            return;
        }
    }
    sparks[0].active = 1;
    sparks[0].tx = tx;
    sparks[0].ty = ty;
    sparks[0].ttl = 12;
    sparks[0].color = color;
    sparks[0].dmg = dmg;
    sparks[0].crit = crit;
}

static void tick_effects(void) {
    if (hero.hurt_ticks > 0) --hero.hurt_ticks;
    if (hero.hit_ticks > 0) --hero.hit_ticks;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        if (monsters[i].alive && monsters[i].flash_ticks > 0) --monsters[i].flash_ticks;
    }
    for (int i = 0; i < MAX_SPARKS; ++i) {
        if (sparks[i].active) {
            if (--sparks[i].ttl <= 0) sparks[i].active = 0;
        }
    }
}

/* --- Score / Tombstone Persistence (/home/user/viberogue.scores) --- */
static void make_numbered_path(char *out, int cap, const char *base, int idx, const char *ext) {
    out[0] = 0;
    str_cat(out, cap, base);
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_int(out, cap, (long)idx);
    }
    str_cat(out, cap, ext);
}

static void insert_tombstone(const Tombstone *t) {
    /* Deduplicate identical records loaded across multiple files */
    for (int i = 0; i < high_score_count; ++i) {
        if (high_scores[i].score == t->score &&
            high_scores[i].gold == t->gold &&
            high_scores[i].floor == t->floor &&
            high_scores[i].kills == t->kills &&
            high_scores[i].victory == t->victory &&
            ag_streq(high_scores[i].cause, t->cause)) {
            return;
        }
    }
    int pos = high_score_count;
    for (int i = 0; i < high_score_count; ++i) {
        if (t->score > high_scores[i].score) {
            pos = i;
            break;
        }
    }
    if (pos >= MAX_SCORES) return;
    if (high_score_count < MAX_SCORES) ++high_score_count;
    for (int i = high_score_count - 1; i > pos; --i) {
        vu_memcpy(&high_scores[i], &high_scores[i - 1], sizeof(Tombstone));
    }
    vu_memcpy(&high_scores[pos], t, sizeof(Tombstone));
}

static int serialize_scores(char *out, int cap) {
    out[0] = 0;
    str_cat(out, cap, "VIBEROGUE_SCORES 1\n");
    for (int i = 0; i < high_score_count; ++i) {
        const Tombstone *t = &high_scores[i];
        str_cat(out, cap, "ENTRY ");
        str_cat_int(out, cap, (long)t->score);
        str_cat(out, cap, " ");
        str_cat_int(out, cap, (long)t->gold);
        str_cat(out, cap, " ");
        str_cat_int(out, cap, (long)t->floor);
        str_cat(out, cap, " ");
        str_cat_int(out, cap, (long)t->level);
        str_cat(out, cap, " ");
        str_cat_int(out, cap, (long)t->kills);
        str_cat(out, cap, " ");
        str_cat_int(out, cap, (long)t->victory);
        str_cat(out, cap, " ");
        str_cat(out, cap, t->cause[0] ? t->cause : "Dungeon");
        str_cat(out, cap, "\n");
    }
    return ag_slen(out);
}

static int parse_int_token(const char *buf, int len, int *idx, int *out_val) {
    int i = *idx;
    while (i < len && buf[i] == ' ') ++i;
    int neg = 0;
    if (i < len && buf[i] == '-') { neg = 1; ++i; }
    int digits = 0;
    int val = 0;
    while (i < len && buf[i] >= '0' && buf[i] <= '9') {
        val = val * 10 + (buf[i] - '0');
        ++digits;
        ++i;
    }
    if (digits == 0) return 0;
    *idx = i;
    *out_val = neg ? -val : val;
    return 1;
}

static int parse_scores_buf(const char *buf, int len) {
    int parsed = 0;
    int i = 0;
    while (i < len) {
        while (i < len && (buf[i] == ' ' || buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\t'))
            ++i;
        if (i + 6 < len &&
            buf[i] == 'E' && buf[i + 1] == 'N' && buf[i + 2] == 'T' &&
            buf[i + 3] == 'R' && buf[i + 4] == 'Y' && buf[i + 5] == ' ') {
            i += 6;
            Tombstone t;
            vu_memset(&t, 0, sizeof(t));
            if (parse_int_token(buf, len, &i, &t.score) &&
                parse_int_token(buf, len, &i, &t.gold) &&
                parse_int_token(buf, len, &i, &t.floor) &&
                parse_int_token(buf, len, &i, &t.level) &&
                parse_int_token(buf, len, &i, &t.kills) &&
                parse_int_token(buf, len, &i, &t.victory)) {
                while (i < len && buf[i] == ' ') ++i;
                int k = 0;
                while (i < len && buf[i] != '\n' && buf[i] != '\r' && k < 23) {
                    t.cause[k++] = buf[i++];
                }
                t.cause[k] = 0;
                if (t.score >= 0 && t.floor >= 1 && t.floor <= MAX_FLOORS) {
                    insert_tombstone(&t);
                    ++parsed;
                }
            }
        }
        while (i < len && buf[i] != '\n') ++i;
    }
    return parsed;
}

static void load_scores(void) {
    char buf[1024];
    char path[64];
    high_score_count = 0;
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/viberogue", idx, ".scores");
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            parse_scores_buf(buf, (int)n);
        } else if (idx > 2) {
            break;
        }
    }
}

static int save_scores(char *saved_path, int path_cap) {
    char buf[1024];
    char path[64];
    int len = serialize_scores(buf, (int)sizeof(buf));
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/viberogue", idx, ".scores");
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, path_cap);
            return 1;
        }
        if (rc != -VIBE_EEXIST) return 0;
    }
    return 0;
}

static int compute_current_score(int is_victory) {
    int s = hero.gold + hero.kills * 30 + cur_floor * 120 + (hero.level - 1) * 75;
    if (dragon_slain) s += 500;
    if (is_victory) s += 1000;
    return s;
}

static void record_run_end(int victory, const char *cause) {
    game_state = victory ? STATE_VICTORY : STATE_DEAD;
    ag_scpy(death_cause, cause ? cause : (victory ? "Dragon Slayer" : "Dungeon"), (int)sizeof(death_cause));
    final_score = compute_current_score(victory);

    Tombstone t;
    vu_memset(&t, 0, sizeof(t));
    t.score = final_score;
    t.gold = hero.gold;
    t.floor = cur_floor;
    t.level = hero.level;
    t.kills = hero.kills;
    t.victory = victory ? 1 : 0;
    ag_scpy(t.cause, death_cause, (int)sizeof(t.cause));
    insert_tombstone(&t);

    if (interactive_mode && !score_saved_this_run) {
        char spath[64];
        spath[0] = 0;
        if (save_scores(spath, (int)sizeof(spath))) {
            score_saved_this_run = 1;
            log_add("Tombstone saved!", AG_ACCENT);
        }
    }
}

/* --- Dungeon Helper Queries --- */
static inline int in_map(int x, int y) {
    return x >= 0 && x < MAP_W && y >= 0 && y < MAP_H;
}

static inline int is_walkable(int x, int y) {
    return in_map(x, y) && map_tiles[y][x] != TILE_WALL;
}

static int monster_at(int x, int y) {
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        if (monsters[i].alive && monsters[i].x == x && monsters[i].y == y) return i;
    }
    return -1;
}

static int item_at(int x, int y) {
    for (int i = 0; i < MAX_ITEMS; ++i) {
        if (floor_items[i].active && floor_items[i].x == x && floor_items[i].y == y) return i;
    }
    return -1;
}

static const char *monster_name(int kind, int tier) {
    switch (kind) {
    case MON_SLIME:
        if (tier >= 3) return "Frost Slime";
        if (tier == 2) return "Acid Slime";
        return "Slime";
    case MON_GOBLIN:
        return (tier >= 3) ? "Goblin Chief" : "Goblin";
    case MON_SKELETON:
        return (tier >= 4) ? "Dread Knight" : "Skeleton";
    case MON_DRAGON:
        return "Ancient Dragon";
    default:
        return "Beast";
    }
}

/* --- Procedural BSP + Room-and-Corridor Dungeon Generator --- */
static void carve_rect(int x, int y, int w, int h) {
    int x0 = ag_clamp(x, 1, MAP_W - 2);
    int y0 = ag_clamp(y, 1, MAP_H - 2);
    int x1 = ag_clamp(x + w - 1, 1, MAP_W - 2);
    int y1 = ag_clamp(y + h - 1, 1, MAP_H - 2);
    for (int j = y0; j <= y1; ++j) {
        for (int i = x0; i <= x1; ++i) {
            map_tiles[j][i] = TILE_FLOOR;
        }
    }
}

static void carve_corridor(int x0, int y0, int x1, int y1) {
    int x = ag_clamp(x0, 1, MAP_W - 2);
    int y = ag_clamp(y0, 1, MAP_H - 2);
    int tx = ag_clamp(x1, 1, MAP_W - 2);
    int ty = ag_clamp(y1, 1, MAP_H - 2);
    int horiz_first = rng_range(2);

    if (horiz_first) {
        while (x != tx) {
            map_tiles[y][x] = TILE_FLOOR;
            x += (tx > x) ? 1 : -1;
        }
        while (y != ty) {
            map_tiles[y][x] = TILE_FLOOR;
            y += (ty > y) ? 1 : -1;
        }
    } else {
        while (y != ty) {
            map_tiles[y][x] = TILE_FLOOR;
            y += (ty > y) ? 1 : -1;
        }
        while (x != tx) {
            map_tiles[y][x] = TILE_FLOOR;
            x += (tx > x) ? 1 : -1;
        }
    }
    map_tiles[ty][tx] = TILE_FLOOR;
}

static void bsp_split(int idx, int depth) {
    if (depth >= 3 || bsp_count + 2 > MAX_BSP_NODES) return;
    BspNode *n = &bsp_nodes[idx];
    int min_w = 8;
    int min_h = 6;
    int can_v = (n->w >= min_w * 2);
    int can_h = (n->h >= min_h * 2);
    if (!can_v && !can_h) return;

    int split_h;
    if (can_v && can_h) {
        if (n->w * 10 > n->h * 15) split_h = 0;
        else if (n->h * 10 > n->w * 15) split_h = 1;
        else split_h = rng_range(2);
    } else {
        split_h = can_h ? 1 : 0;
    }

    int li = bsp_count++;
    int ri = bsp_count++;
    n->left = li;
    n->right = ri;

    if (split_h) {
        int lo = min_h;
        int hi = n->h - min_h;
        int cut = lo + rng_range(hi - lo + 1);
        bsp_nodes[li].x = n->x;
        bsp_nodes[li].y = n->y;
        bsp_nodes[li].w = n->w;
        bsp_nodes[li].h = cut;
        bsp_nodes[li].left = -1; bsp_nodes[li].right = -1; bsp_nodes[li].room_idx = -1;

        bsp_nodes[ri].x = n->x;
        bsp_nodes[ri].y = n->y + cut;
        bsp_nodes[ri].w = n->w;
        bsp_nodes[ri].h = n->h - cut;
        bsp_nodes[ri].left = -1; bsp_nodes[ri].right = -1; bsp_nodes[ri].room_idx = -1;
    } else {
        int lo = min_w;
        int hi = n->w - min_w;
        int cut = lo + rng_range(hi - lo + 1);
        bsp_nodes[li].x = n->x;
        bsp_nodes[li].y = n->y;
        bsp_nodes[li].w = cut;
        bsp_nodes[li].h = n->h;
        bsp_nodes[li].left = -1; bsp_nodes[li].right = -1; bsp_nodes[li].room_idx = -1;

        bsp_nodes[ri].x = n->x + cut;
        bsp_nodes[ri].y = n->y;
        bsp_nodes[ri].w = n->w - cut;
        bsp_nodes[ri].h = n->h;
        bsp_nodes[ri].left = -1; bsp_nodes[ri].right = -1; bsp_nodes[ri].room_idx = -1;
    }

    bsp_split(li, depth + 1);
    bsp_split(ri, depth + 1);
}

static int bsp_build_rooms(int idx) {
    BspNode *n = &bsp_nodes[idx];
    if (n->left == -1 && n->right == -1) {
        if (room_count >= MAX_ROOMS) return -1;
        int max_rw = ag_max(4, n->w - 2);
        int max_rh = ag_max(3, n->h - 2);
        int min_rw = ag_min(4, max_rw);
        int min_rh = ag_min(3, max_rh);
        int rw = min_rw + rng_range(max_rw - min_rw + 1);
        int rh = min_rh + rng_range(max_rh - min_rh + 1);
        int slack_x = ag_max(0, n->w - rw - 1);
        int slack_y = ag_max(0, n->h - rh - 1);
        int rx = n->x + 1 + rng_range(slack_x + 1);
        int ry = n->y + 1 + rng_range(slack_y + 1);
        if (rx + rw > MAP_W - 1) rx = MAP_W - 1 - rw;
        if (ry + rh > MAP_H - 1) ry = MAP_H - 1 - rh;
        if (rx < 1) rx = 1;
        if (ry < 1) ry = 1;

        carve_rect(rx, ry, rw, rh);
        Room *r = &rooms[room_count];
        r->x = rx; r->y = ry; r->w = rw; r->h = rh;
        r->cx = rx + rw / 2;
        r->cy = ry + rh / 2;
        n->room_idx = room_count;
        return room_count++;
    }

    int rl = (n->left >= 0) ? bsp_build_rooms(n->left) : -1;
    int rr = (n->right >= 0) ? bsp_build_rooms(n->right) : -1;
    if (rl >= 0 && rr >= 0) {
        carve_corridor(rooms[rl].cx, rooms[rl].cy, rooms[rr].cx, rooms[rr].cy);
        n->room_idx = rng_range(2) ? rl : rr;
        return n->room_idx;
    }
    n->room_idx = (rl >= 0) ? rl : rr;
    return n->room_idx;
}

/* BFS shortest-path distance table from (sx, sy) over all walkable tiles */
static void run_bfs_from(int sx, int sy) {
    for (int y = 0; y < MAP_H; ++y) {
        for (int x = 0; x < MAP_W; ++x) {
            bfs_dist[y][x] = -1;
        }
    }
    if (!is_walkable(sx, sy)) return;
    int head = 0, tail = 0;
    bfs_dist[sy][sx] = 0;
    bfs_qx[tail] = (short)sx;
    bfs_qy[tail] = (short)sy;
    ++tail;

    static const int dx4[4] = { 1, -1, 0, 0 };
    static const int dy4[4] = { 0, 0, 1, -1 };

    while (head < tail) {
        int cx = bfs_qx[head];
        int cy = bfs_qy[head];
        ++head;
        short nd = (short)(bfs_dist[cy][cx] + 1);
        for (int d = 0; d < 4; ++d) {
            int nx = cx + dx4[d];
            int ny = cy + dy4[d];
            if (is_walkable(nx, ny) && bfs_dist[ny][nx] < 0) {
                bfs_dist[ny][nx] = nd;
                bfs_qx[tail] = (short)nx;
                bfs_qy[tail] = (short)ny;
                ++tail;
            }
        }
    }
}

static int verify_hero_to_stairs_path(void) {
    if (!is_walkable(hero.x, hero.y) || !is_walkable(stairs_x, stairs_y)) return 0;
    run_bfs_from(hero.x, hero.y);
    return bfs_dist[stairs_y][stairs_x] > 0;
}

static void spawn_monster_in_room(int r_idx, int kind, int floor_num) {
    int slot = -1;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        if (!monsters[i].alive) { slot = i; break; }
    }
    if (slot < 0) return;

    Room *r = &rooms[r_idx];
    int sx = -1, sy = -1;
    for (int tries = 0; tries < 24; ++tries) {
        int tx = r->x + rng_range(r->w);
        int ty = r->y + rng_range(r->h);
        if (!is_walkable(tx, ty)) continue;
        if (tx == hero.x && ty == hero.y) continue;
        if (tx == stairs_x && ty == stairs_y) continue;
        if (monster_at(tx, ty) >= 0) continue;
        sx = tx; sy = ty;
        break;
    }
    if (sx < 0) return;

    Monster *m = &monsters[slot];
    vu_memset(m, 0, sizeof(*m));
    m->alive = 1;
    m->kind = kind;
    m->tier = floor_num;
    m->x = sx;
    m->y = sy;
    m->facing = rng_range(2);

    if (kind == MON_SLIME) {
        m->max_hp = 10 + floor_num * 3;
        m->atk = 4 + floor_num;
        m->def = 1;
        m->xp_val = 10 + floor_num * 3;
        m->gold_val = 6 + floor_num * 3;
    } else if (kind == MON_GOBLIN) {
        m->max_hp = 14 + floor_num * 4;
        m->atk = 6 + floor_num;
        m->def = 2 + (floor_num / 2);
        m->xp_val = 18 + floor_num * 4;
        m->gold_val = 12 + floor_num * 4;
    } else if (kind == MON_SKELETON) {
        m->max_hp = 20 + floor_num * 5;
        m->atk = 8 + floor_num;
        m->def = 3 + (floor_num / 2);
        m->xp_val = 28 + floor_num * 5;
        m->gold_val = 20 + floor_num * 5;
    } else {
        /* Floor-5 Ancient Dragon Boss! */
        m->max_hp = 105;
        m->atk = 15;
        m->def = 6;
        m->xp_val = 200;
        m->gold_val = 500;
        m->breath_cd = 3;
    }
    m->hp = m->max_hp;
}

static void init_item_stats(FloorItem *it, int kind, int floor_num) {
    it->kind = kind;
    it->name[0] = 0;
    if (kind == ITEM_CHEST) {
        it->power = 25 + floor_num * 15;
        ag_scpy(it->name, "Treasure Chest", (int)sizeof(it->name));
    } else if (kind == ITEM_GOLD) {
        it->power = 12 + floor_num * 8 + rng_range(12);
        ag_scpy(it->name, "Gold Coins", (int)sizeof(it->name));
    } else if (kind == ITEM_POTION) {
        it->power = 16 + floor_num * 2;
        ag_scpy(it->name, "Health Potion", (int)sizeof(it->name));
    } else if (kind == ITEM_HI_POTION) {
        it->power = 32 + floor_num * 3;
        ag_scpy(it->name, "Greater Potion", (int)sizeof(it->name));
    } else if (kind == ITEM_SWORD) {
        static const char *const wnames[5] = {
            "Iron Sword", "Steel Blade", "Silver Saber", "Runic Claymore", "Dragonbane"
        };
        int idx = ag_clamp(floor_num - 1 + rng_range(2), 0, 4);
        it->power = 2 + idx * 2;
        ag_scpy(it->name, wnames[idx], (int)sizeof(it->name));
    } else if (kind == ITEM_SHIELD) {
        static const char *const snames[5] = {
            "Oak Shield", "Iron Kite", "Knight Shield", "Tower Shield", "Runic Aegis"
        };
        int idx = ag_clamp(floor_num - 1 + rng_range(2), 0, 4);
        it->power = 2 + idx;
        ag_scpy(it->name, snames[idx], (int)sizeof(it->name));
    } else if (kind == ITEM_SCROLL) {
        it->power = 14 + floor_num * 4;
        ag_scpy(it->name, "Fire Scroll", (int)sizeof(it->name));
    } else if (kind == ITEM_TORCH) {
        it->power = 45;
        ag_scpy(it->name, "Sunstone Oil", (int)sizeof(it->name));
    }
}

static void spawn_item_in_room(int r_idx, int kind, int floor_num) {
    int slot = -1;
    for (int i = 0; i < MAX_ITEMS; ++i) {
        if (!floor_items[i].active) { slot = i; break; }
    }
    if (slot < 0) return;

    Room *r = &rooms[r_idx];
    int sx = -1, sy = -1;
    for (int tries = 0; tries < 24; ++tries) {
        int tx = r->x + rng_range(r->w);
        int ty = r->y + rng_range(r->h);
        if (!is_walkable(tx, ty)) continue;
        if (tx == hero.x && ty == hero.y) continue;
        if (tx == stairs_x && ty == stairs_y) continue;
        if (item_at(tx, ty) >= 0) continue;
        sx = tx; sy = ty;
        break;
    }
    if (sx < 0) return;

    FloorItem *it = &floor_items[slot];
    vu_memset(it, 0, sizeof(*it));
    it->active = 1;
    it->x = sx;
    it->y = sy;
    init_item_stats(it, kind, floor_num);
}

static void spawn_item_at(int tx, int ty, int kind, int floor_num) {
    if (!is_walkable(tx, ty)) return;
    if (item_at(tx, ty) >= 0) return;
    for (int i = 0; i < MAX_ITEMS; ++i) {
        if (!floor_items[i].active) {
            FloorItem *it = &floor_items[i];
            vu_memset(it, 0, sizeof(*it));
            it->active = 1;
            it->x = tx;
            it->y = ty;
            init_item_stats(it, kind, floor_num);
            return;
        }
    }
}

/* --- Real Ray-Cast Line-of-Sight Field of View (FOV) --- */
static int hero_torch_radius(void) {
    return BASE_TORCH_R + (hero.torch_buff > 0 ? 2 : 0);
}

/* Casts an integer fixed-point ray (Q8 tile coords) from hero center to (ex, ey)
 * inside target tile (tx, ty). Blocks on walls AND diagonal corner wall pinches. */
static int los_ray_clear(int hx, int hy, int tx, int ty, int ex, int ey) {
    int sx = hx * 256 + 128;
    int sy = hy * 256 + 128;
    int dx = ex - sx;
    int dy = ey - sy;
    int dist_max = ag_max(ag_abs(dx), ag_abs(dy));
    int steps = dist_max >> 5; /* sample every 1/8 tile */
    if (steps < 1) return 1;

    int prev_cx = hx;
    int prev_cy = hy;
    for (int s = 1; s < steps; ++s) {
        int px = sx + (dx * s) / steps;
        int py = sy + (dy * s) / steps;
        int cx = px >> 8;
        int cy = py >> 8;
        if (cx == hx && cy == hy) continue;
        if (cx == tx && cy == ty) return 1;
        if (!in_map(cx, cy)) return 0;

        /* Prevent peeking through diagonal corner pinches of two touching walls */
        if (cx != prev_cx && cy != prev_cy) {
            if (map_tiles[prev_cy][cx] == TILE_WALL &&
                map_tiles[cy][prev_cx] == TILE_WALL) {
                return 0;
            }
        }
        if (map_tiles[cy][cx] == TILE_WALL) return 0;
        prev_cx = cx;
        prev_cy = cy;
    }
    return 1;
}

static int tile_in_los(int hx, int hy, int tx, int ty) {
    if (tx == hx && ty == hy) return 1;
    if (map_tiles[ty][tx] == TILE_WALL) {
        /* Target the face of the wall closest to the hero so lit room borders shine */
        int ox = 128 + (hx < tx ? -88 : (hx > tx ? 88 : 0));
        int oy = 128 + (hy < ty ? -88 : (hy > ty ? 88 : 0));
        if (los_ray_clear(hx, hy, tx, ty, tx * 256 + ox, ty * 256 + oy)) return 1;
        if (los_ray_clear(hx, hy, tx, ty, tx * 256 + 128, ty * 256 + oy)) return 1;
        if (los_ray_clear(hx, hy, tx, ty, tx * 256 + ox, ty * 256 + 128)) return 1;
        return 0;
    }
    return los_ray_clear(hx, hy, tx, ty, tx * 256 + 128, ty * 256 + 128);
}

static void compute_fov(void) {
    vu_memset(map_vis, 0, sizeof(map_vis));
    vu_memset(map_light, 0, sizeof(map_light));

    int r = hero_torch_radius();
    int r2 = r * r;
    int y0 = ag_max(0, hero.y - r);
    int y1 = ag_min(MAP_H - 1, hero.y + r);
    int x0 = ag_max(0, hero.x - r);
    int x1 = ag_min(MAP_W - 1, hero.x + r);

    for (int ty = y0; ty <= y1; ++ty) {
        for (int tx = x0; tx <= x1; ++tx) {
            int dx = tx - hero.x;
            int dy = ty - hero.y;
            int d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            if (tile_in_los(hero.x, hero.y, tx, ty)) {
                map_vis[ty][tx] = 1;
                map_seen[ty][tx] = 1;
                int l = 60 + ((r2 - d2) * 195) / ag_max(r2, 1);
                map_light[ty][tx] = (unsigned char)ag_clamp(l, 60, 255);
            }
        }
    }
}

static void generate_floor(int floor_num, unsigned seed) {
    cur_floor = ag_clamp(floor_num, 1, MAX_FLOORS);
    rng_seed(seed ^ (unsigned)(cur_floor * 7919));

    vu_memset(map_tiles, TILE_WALL, sizeof(map_tiles));
    vu_memset(map_vis, 0, sizeof(map_vis));
    vu_memset(map_seen, 0, sizeof(map_seen));
    vu_memset(map_light, 0, sizeof(map_light));
    vu_memset(monsters, 0, sizeof(monsters));
    vu_memset(floor_items, 0, sizeof(floor_items));
    vu_memset(sparks, 0, sizeof(sparks));

    for (int y = 0; y < MAP_H; ++y) {
        for (int x = 0; x < MAP_W; ++x) {
            map_var[y][x] = (unsigned char)(rng_next() & 255u);
        }
    }

    room_count = 0;
    bsp_count = 1;
    bsp_nodes[0].x = 0;
    bsp_nodes[0].y = 0;
    bsp_nodes[0].w = MAP_W;
    bsp_nodes[0].h = MAP_H;
    bsp_nodes[0].left = -1;
    bsp_nodes[0].right = -1;
    bsp_nodes[0].room_idx = -1;

    bsp_split(0, 0);
    bsp_build_rooms(0);

    /* Guarantee at least 4 rooms even on degenerate splits */
    if (room_count < 4) {
        static const int fb_rx[4] = { 2, 18, 3, 19 };
        static const int fb_ry[4] = { 2, 2, 11, 11 };
        room_count = 0;
        for (int i = 0; i < 4; ++i) {
            carve_rect(fb_rx[i], fb_ry[i], 8, 6);
            rooms[room_count].x = fb_rx[i];
            rooms[room_count].y = fb_ry[i];
            rooms[room_count].w = 8;
            rooms[room_count].h = 6;
            rooms[room_count].cx = fb_rx[i] + 4;
            rooms[room_count].cy = fb_ry[i] + 3;
            ++room_count;
        }
        for (int i = 0; i < room_count - 1; ++i) {
            carve_corridor(rooms[i].cx, rooms[i].cy, rooms[i + 1].cx, rooms[i + 1].cy);
        }
    }

    /* Add 1-2 tactical loop corridors for flanking and replayable dungeon flow */
    if (room_count >= 4) {
        int extra = 1 + rng_range(2);
        for (int e = 0; e < extra; ++e) {
            int a = rng_range(room_count);
            int b = (a + 2 + rng_range(room_count - 2)) % room_count;
            carve_corridor(rooms[a].cx, rooms[a].cy, rooms[b].cx, rooms[b].cy);
        }
    }

    /* Spawn hero in room 0 */
    hero.x = rooms[0].cx;
    hero.y = rooms[0].cy;

    /* Place stairs in the room farthest from hero by real BFS path distance */
    run_bfs_from(hero.x, hero.y);
    int far_room = room_count - 1;
    int best_d = -1;
    for (int i = 1; i < room_count; ++i) {
        int d = bfs_dist[rooms[i].cy][rooms[i].cx];
        if (d > best_d) {
            best_d = d;
            far_room = i;
        }
    }
    /* On Floor 5 expand boss sanctum slightly so the Dragon arena feels grand */
    if (cur_floor == MAX_FLOORS) {
        Room *br = &rooms[far_room];
        int ex = ag_max(1, br->x - 1);
        int ey = ag_max(1, br->y - 1);
        int ew = ag_min(MAP_W - 1 - ex, br->w + 2);
        int eh = ag_min(MAP_H - 1 - ey, br->h + 2);
        carve_rect(ex, ey, ew, eh);
        br->x = ex; br->y = ey; br->w = ew; br->h = eh;
        br->cx = ex + ew / 2; br->cy = ey + eh / 2;
    }

    stairs_x = rooms[far_room].cx;
    stairs_y = rooms[far_room].cy;

    /* Belt-and-suspenders connectivity safeguard */
    if (!verify_hero_to_stairs_path()) {
        carve_corridor(hero.x, hero.y, stairs_x, stairs_y);
    }
    map_tiles[stairs_y][stairs_x] = TILE_STAIRS;

    /* Populate monsters scaled to floor depth */
    int target_mons = 5 + cur_floor * 2;
    if (target_mons > 14) target_mons = 14;
    for (int m = 0; m < target_mons; ++m) {
        int r_idx = 1 + rng_range(ag_max(1, room_count - 1));
        if (r_idx >= room_count) r_idx = 0;
        int roll = rng_range(100);
        int kind;
        if (cur_floor == 1) {
            kind = (roll < 55) ? MON_SLIME : MON_GOBLIN;
        } else if (cur_floor == 2) {
            kind = (roll < 30) ? MON_SLIME : ((roll < 75) ? MON_GOBLIN : MON_SKELETON);
        } else if (cur_floor == 3) {
            kind = (roll < 15) ? MON_SLIME : ((roll < 55) ? MON_GOBLIN : MON_SKELETON);
        } else {
            kind = (roll < 40) ? MON_GOBLIN : MON_SKELETON;
        }
        spawn_monster_in_room(r_idx, kind, cur_floor);
    }

    /* Floor 5: Spawn the Ancient Dragon Boss guarding the Sanctum! */
    if (cur_floor == MAX_FLOORS) {
        dragon_slain = 0;
        spawn_monster_in_room(far_room, MON_DRAGON, cur_floor);
        /* Guarantee dragon spawned even if room was crowded */
        int has_dragon = 0;
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (monsters[i].alive && monsters[i].kind == MON_DRAGON) has_dragon = 1;
        }
        if (!has_dragon) {
            monsters[0].alive = 0;
            spawn_monster_in_room(far_room, MON_DRAGON, cur_floor);
        }
    }

    /* Populate treasure chests, potions, weapons, shields, scrolls & gold */
    int chests = 2 + (cur_floor >= 3 ? 1 : 0);
    for (int c = 0; c < chests; ++c) {
        int r_idx = 1 + rng_range(ag_max(1, room_count - 1));
        spawn_item_in_room(r_idx, ITEM_CHEST, cur_floor);
    }
    spawn_item_in_room(rng_range(room_count), (cur_floor >= 4) ? ITEM_HI_POTION : ITEM_POTION, cur_floor);
    spawn_item_in_room(1 + rng_range(ag_max(1, room_count - 1)), ITEM_POTION, cur_floor);
    spawn_item_in_room(1 + rng_range(ag_max(1, room_count - 1)), ITEM_SWORD, cur_floor);
    spawn_item_in_room(1 + rng_range(ag_max(1, room_count - 1)), ITEM_SHIELD, cur_floor);
    spawn_item_in_room(1 + rng_range(ag_max(1, room_count - 1)), rng_range(2) ? ITEM_SCROLL : ITEM_TORCH, cur_floor);
    for (int g = 0; g < 3; ++g) {
        spawn_item_in_room(rng_range(room_count), ITEM_GOLD, cur_floor);
    }

    compute_fov();
}

/* --- Inventory Management --- */
static int hero_atk(void) { return hero.base_atk + hero.wpn_bonus; }
static int hero_def(void) { return hero.base_def + hero.shd_bonus; }

static int inv_add(int kind, int power, const char *name) {
    for (int i = 0; i < MAX_INV; ++i) {
        if (inventory[i].kind == ITEM_NONE) {
            inventory[i].kind = kind;
            inventory[i].power = power;
            ag_scpy(inventory[i].name, name, (int)sizeof(inventory[i].name));
            return i;
        }
    }
    return -1;
}

static int inv_count_potions(void) {
    int c = 0;
    for (int i = 0; i < MAX_INV; ++i) {
        if (inventory[i].kind == ITEM_POTION || inventory[i].kind == ITEM_HI_POTION) ++c;
    }
    return c;
}

static void start_new_run(unsigned seed) {
    run_seed = seed;
    vu_memset(&hero, 0, sizeof(hero));
    vu_memset(inventory, 0, sizeof(inventory));
    hero.max_hp = 32;
    hero.hp = 32;
    hero.level = 1;
    hero.xp = 0;
    hero.xp_next = 25;
    hero.base_atk = 5;
    hero.base_def = 1;
    hero.wpn_bonus = 1;
    hero.shd_bonus = 1;
    ag_scpy(hero.wpn_name, "Shortsword", (int)sizeof(hero.wpn_name));
    ag_scpy(hero.shd_name, "Buckler", (int)sizeof(hero.shd_name));
    hero.gold = 0;
    hero.kills = 0;
    hero.turns = 0;
    hero.facing = 0;

    inv_add(ITEM_POTION, 18, "Health Potion");
    inv_add(ITEM_TORCH, 40, "Sunstone Oil");

    dragon_slain = 0;
    game_state = STATE_PLAYING;
    death_cause[0] = 0;
    final_score = 0;
    score_saved_this_run = 0;

    log_clear();
    log_add("Welcome to VibeRogue!", AG_ACCENT);
    log_add("Reach Floor 5 & slay Dragon", AG_WARN);

    generate_floor(1, run_seed);
}

/* --- Combat, XP & Turn Resolution --- */
static void grant_xp(int amount) {
    hero.xp += amount;
    while (hero.xp >= hero.xp_next) {
        hero.xp -= hero.xp_next;
        ++hero.level;
        hero.xp_next = 25 + hero.level * 22;
        hero.max_hp += 7;
        hero.hp = ag_min(hero.max_hp, hero.hp + 12);
        hero.base_atk += 2;
        hero.base_def += 1;
        char msg[LOG_LINE_LEN];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "LEVEL UP! Now Lv ");
        str_cat_int(msg, (int)sizeof(msg), (long)hero.level);
        log_add(msg, 0xc084fcu);
        play_sfx(2u, 2u, 660u, 75u, 180u);
    }
}

static void kill_monster(int idx) {
    Monster *m = &monsters[idx];
    m->alive = 0;
    ++hero.kills;
    hero.gold += m->gold_val;

    char msg[LOG_LINE_LEN];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Slain ");
    str_cat(msg, (int)sizeof(msg), monster_name(m->kind, m->tier));
    str_cat(msg, (int)sizeof(msg), " +");
    str_cat_int(msg, (int)sizeof(msg), (long)m->gold_val);
    str_cat(msg, (int)sizeof(msg), "G");
    log_add(msg, 0xfbbf24u);

    if (m->kind == MON_DRAGON) {
        dragon_slain = 1;
        log_add("DRAGON SLAIN! Portal open!", 0x22c55eu);
        play_sfx(0u, 2u, 880u, 90u, 320u);
    } else {
        play_sfx(1u, 1u, 330u, 65u, 95u);
        /* Chance to drop loot */
        int drop = rng_range(100);
        if (drop < 24) {
            spawn_item_at(m->x, m->y, (cur_floor >= 4) ? ITEM_HI_POTION : ITEM_POTION, cur_floor);
        } else if (drop < 40) {
            spawn_item_at(m->x, m->y, ITEM_GOLD, cur_floor);
        }
    }
    grant_xp(m->xp_val);
}

static void hero_attack_monster(int idx) {
    Monster *m = &monsters[idx];
    int crit = (rng_range(100) < 14) ? 1 : 0;
    int dmg = hero_atk() - (m->def / 2) + rng_range(3) - 1;
    if (dmg < 1) dmg = 1;
    if (crit) dmg = (dmg * 3) / 2 + 1;

    m->hp -= dmg;
    m->alerted = 1;
    m->last_px = hero.x;
    m->last_py = hero.y;
    m->alert_ttl = 10;
    m->flash_ticks = 8;

    hero.hit_ticks = 7;
    hero.hit_tx = m->x;
    hero.hit_ty = m->y;
    hero.hit_crit = crit;
    hero.last_dmg = dmg;

    spawn_spark(m->x, m->y, crit ? 0xfef08au : 0x38bdf8u, dmg, crit);
    play_sfx(0u, 1u, crit ? 520u : 240u, 70u, 70u);

    char msg[LOG_LINE_LEN];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), crit ? "CRIT " : "Hit ");
    str_cat(msg, (int)sizeof(msg), monster_name(m->kind, m->tier));
    str_cat(msg, (int)sizeof(msg), " -");
    str_cat_int(msg, (int)sizeof(msg), (long)dmg);
    log_add(msg, crit ? 0xfef08au : 0x7dd3fcu);

    if (m->hp <= 0) {
        kill_monster(idx);
    }
}

static void pickup_floor_item(int idx) {
    FloorItem *it = &floor_items[idx];
    char msg[LOG_LINE_LEN];
    msg[0] = 0;

    if (it->kind == ITEM_GOLD) {
        hero.gold += it->power;
        str_cat(msg, (int)sizeof(msg), "Picked up ");
        str_cat_int(msg, (int)sizeof(msg), (long)it->power);
        str_cat(msg, (int)sizeof(msg), " gold");
        log_add(msg, 0xfbbf24u);
        it->active = 0;
        play_sfx(1u, 0u, 740u, 55u, 65u);
        return;
    }

    if (it->kind == ITEM_CHEST) {
        int gold_gain = it->power + rng_range(20);
        hero.gold += gold_gain;
        str_cat(msg, (int)sizeof(msg), "Chest! +");
        str_cat_int(msg, (int)sizeof(msg), (long)gold_gain);
        str_cat(msg, (int)sizeof(msg), "G");
        log_add(msg, 0xfbbf24u);
        it->active = 0;
        play_sfx(1u, 2u, 620u, 75u, 140u);

        /* Bonus treasure inside the chest */
        int roll = rng_range(100);
        int bonus_kind = (roll < 35) ? ((cur_floor >= 3) ? ITEM_HI_POTION : ITEM_POTION)
                       : ((roll < 60) ? ITEM_SWORD
                       : ((roll < 82) ? ITEM_SHIELD : ITEM_SCROLL));
        FloorItem tmp;
        vu_memset(&tmp, 0, sizeof(tmp));
        init_item_stats(&tmp, bonus_kind, cur_floor);
        if (inv_add(tmp.kind, tmp.power, tmp.name) >= 0) {
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Found ");
            str_cat(msg, (int)sizeof(msg), tmp.name);
            log_add(msg, 0x38bdf8u);
        } else {
            spawn_item_at(hero.x, hero.y, bonus_kind, cur_floor);
            log_add("Bag full! Loot dropped", AG_WARN);
        }
        return;
    }

    if (inv_add(it->kind, it->power, it->name) >= 0) {
        str_cat(msg, (int)sizeof(msg), "Got ");
        str_cat(msg, (int)sizeof(msg), it->name);
        log_add(msg, 0x38bdf8u);
        it->active = 0;
        play_sfx(1u, 0u, 580u, 55u, 70u);
    } else {
        log_add("Bag full! Use slot 1-6", AG_WARN);
    }
}

static void monster_attack_hero(Monster *m, int is_breath) {
    int base = is_breath ? (m->atk + 3) : m->atk;
    int dmg = base - (hero_def() / 2) + rng_range(3) - 1;
    if (dmg < 1) dmg = 1;

    hero.hp -= dmg;
    hero.hurt_ticks = 10;
    spawn_spark(hero.x, hero.y, is_breath ? 0xf97316u : 0xef4444u, dmg, is_breath);
    play_sfx(3u, 3u, is_breath ? 120u : 165u, 75u, 110u);

    char msg[LOG_LINE_LEN];
    msg[0] = 0;
    if (is_breath) {
        str_cat(msg, (int)sizeof(msg), "DRAGON FIRE! -");
    } else {
        str_cat(msg, (int)sizeof(msg), monster_name(m->kind, m->tier));
        str_cat(msg, (int)sizeof(msg), " -");
    }
    str_cat_int(msg, (int)sizeof(msg), (long)dmg);
    str_cat(msg, (int)sizeof(msg), " HP");
    log_add(msg, is_breath ? 0xf97316u : 0xf87171u);

    if (hero.hp <= 0) {
        hero.hp = 0;
        log_add("YOU HAVE FALLEN...", 0xef4444u);
        record_run_end(0, monster_name(m->kind, m->tier));
    }
}

static void step_monsters_and_world(void) {
    if (game_state != STATE_PLAYING) return;
    ++hero.turns;
    if (hero.torch_buff > 0) {
        --hero.torch_buff;
        if (hero.torch_buff == 0) log_add("Sunstone oil fades.", AG_MUTED);
    }

    int any_adj = 0;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster *m = &monsters[i];
        if (!m->alive) continue;
        int dist = ag_abs(m->x - hero.x) + ag_abs(m->y - hero.y);
        if (dist == 1) any_adj = 1;

        /* Alert monster if inside visible FOV & close enough */
        if (map_vis[m->y][m->x] && dist <= 8) {
            if (!m->alerted && m->kind == MON_DRAGON) {
                log_add("ANCIENT DRAGON ROARS!", 0xf97316u);
                play_sfx(3u, 3u, 95u, 85u, 220u);
            }
            m->alerted = 1;
            m->last_px = hero.x;
            m->last_py = hero.y;
            m->alert_ttl = 10;
        } else if (m->alerted) {
            if (--m->alert_ttl <= 0) m->alerted = 0;
        }

        if (!m->alerted) continue;

        /* Slimes are slightly sluggish (skip every 4th turn when not adjacent) */
        if (m->kind == MON_SLIME && dist > 1 && ((hero.turns + i) & 3) == 0) continue;

        /* Face toward hero */
        if (hero.x < m->x) m->facing = 1;
        else if (hero.x > m->x) m->facing = 0;

        /* Adjacent melee attack */
        if (dist == 1) {
            monster_attack_hero(m, 0);
            if (game_state != STATE_PLAYING) return;
            continue;
        }

        /* Dragon Boss ranged fire breath every 4 turns when within 3 tiles in LOS */
        if (m->kind == MON_DRAGON && dist <= 3 && map_vis[m->y][m->x]) {
            if (m->breath_cd <= 0) {
                m->breath_cd = 4;
                monster_attack_hero(m, 1);
                if (game_state != STATE_PLAYING) return;
                continue;
            }
            --m->breath_cd;
        }

        /* Move one step toward target (last seen hero coords) */
        int dx = m->last_px - m->x;
        int dy = m->last_py - m->y;
        int cand_x[2], cand_y[2];
        int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
        int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);

        if (ag_abs(dx) >= ag_abs(dy)) {
            cand_x[0] = m->x + sx; cand_y[0] = m->y;
            cand_x[1] = m->x;      cand_y[1] = m->y + sy;
        } else {
            cand_x[0] = m->x;      cand_y[0] = m->y + sy;
            cand_x[1] = m->x + sx; cand_y[1] = m->y;
        }

        for (int c = 0; c < 2; ++c) {
            int nx = cand_x[c];
            int ny = cand_y[c];
            if (nx == m->x && ny == m->y) continue;
            if (!is_walkable(nx, ny)) continue;
            if (nx == hero.x && ny == hero.y) continue;
            if (monster_at(nx, ny) >= 0) continue;
            m->x = nx;
            m->y = ny;
            break;
        }
    }

    /* Gentle natural stamina recovery when safely exploring */
    if (!any_adj && hero.hp > 0 && hero.hp < hero.max_hp) {
        if (++hero.regen_cnt >= 6) {
            hero.regen_cnt = 0;
            ++hero.hp;
        }
    } else {
        hero.regen_cnt = 0;
    }

    compute_fov();
}

/* --- Player Actions --- */
static int player_move_or_attack(int dx, int dy) {
    if (game_state != STATE_PLAYING) return 0;
    if (dx < 0) hero.facing = 1;
    else if (dx > 0) hero.facing = 0;

    int nx = hero.x + dx;
    int ny = hero.y + dy;
    if (!in_map(nx, ny)) return 0;

    int midx = monster_at(nx, ny);
    if (midx >= 0) {
        hero_attack_monster(midx);
        step_monsters_and_world();
        return 1;
    }

    if (!is_walkable(nx, ny)) return 0;

    hero.x = nx;
    hero.y = ny;

    int iidx = item_at(hero.x, hero.y);
    if (iidx >= 0) pickup_floor_item(iidx);

    if (hero.x == stairs_x && hero.y == stairs_y) {
        if (cur_floor < MAX_FLOORS) {
            log_add("Stairs down! Press >", 0x38bdf8u);
        } else if (dragon_slain) {
            log_add("Victory Portal! Press >", 0x22c55eu);
        } else {
            log_add("Sealed! Slay the Dragon!", 0xf97316u);
        }
    }

    compute_fov();
    step_monsters_and_world();
    return 1;
}

static void player_wait_turn(void) {
    if (game_state != STATE_PLAYING) return;
    step_monsters_and_world();
}

static int player_use_inv_slot(int slot) {
    if (game_state != STATE_PLAYING) return 0;
    if (slot < 0 || slot >= MAX_INV) return 0;
    InvSlot *s = &inventory[slot];
    if (s->kind == ITEM_NONE) return 0;

    char msg[LOG_LINE_LEN];
    msg[0] = 0;

    if (s->kind == ITEM_POTION || s->kind == ITEM_HI_POTION) {
        if (hero.hp >= hero.max_hp) {
            log_add("Already at full HP!", AG_MUTED);
            return 0;
        }
        int before = hero.hp;
        hero.hp = ag_min(hero.max_hp, hero.hp + s->power);
        int healed = hero.hp - before;
        str_cat(msg, (int)sizeof(msg), "Drank potion +");
        str_cat_int(msg, (int)sizeof(msg), (long)healed);
        str_cat(msg, (int)sizeof(msg), " HP");
        log_add(msg, 0x22c55eu);
        s->kind = ITEM_NONE;
        s->name[0] = 0;
        play_sfx(2u, 0u, 520u, 65u, 130u);
        step_monsters_and_world();
        return 1;
    }

    if (s->kind == ITEM_SWORD) {
        int old_b = hero.wpn_bonus;
        char old_n[18];
        ag_scpy(old_n, hero.wpn_name, (int)sizeof(old_n));
        hero.wpn_bonus = s->power;
        ag_scpy(hero.wpn_name, s->name, (int)sizeof(hero.wpn_name));
        s->power = old_b;
        ag_scpy(s->name, old_n, (int)sizeof(s->name));
        str_cat(msg, (int)sizeof(msg), "Equipped ");
        str_cat(msg, (int)sizeof(msg), hero.wpn_name);
        log_add(msg, 0x38bdf8u);
        play_sfx(1u, 2u, 440u, 65u, 90u);
        step_monsters_and_world();
        return 1;
    }

    if (s->kind == ITEM_SHIELD) {
        int old_b = hero.shd_bonus;
        char old_n[18];
        ag_scpy(old_n, hero.shd_name, (int)sizeof(old_n));
        hero.shd_bonus = s->power;
        ag_scpy(hero.shd_name, s->name, (int)sizeof(hero.shd_name));
        s->power = old_b;
        ag_scpy(s->name, old_n, (int)sizeof(s->name));
        str_cat(msg, (int)sizeof(msg), "Equipped ");
        str_cat(msg, (int)sizeof(msg), hero.shd_name);
        log_add(msg, 0x38bdf8u);
        play_sfx(1u, 2u, 380u, 65u, 90u);
        step_monsters_and_world();
        return 1;
    }

    if (s->kind == ITEM_TORCH) {
        hero.torch_buff += s->power;
        log_add("Torch blazes brightly!", 0xfbbf24u);
        s->kind = ITEM_NONE;
        s->name[0] = 0;
        play_sfx(2u, 0u, 680u, 60u, 110u);
        compute_fov();
        step_monsters_and_world();
        return 1;
    }

    if (s->kind == ITEM_SCROLL) {
        int hits = 0;
        int dmg = s->power + hero.level * 2;
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (!monsters[i].alive) continue;
            if (!map_vis[monsters[i].y][monsters[i].x]) continue;
            monsters[i].hp -= dmg;
            monsters[i].flash_ticks = 12;
            monsters[i].alerted = 1;
            monsters[i].last_px = hero.x;
            monsters[i].last_py = hero.y;
            monsters[i].alert_ttl = 10;
            spawn_spark(monsters[i].x, monsters[i].y, 0xf97316u, dmg, 1);
            ++hits;
            if (monsters[i].hp <= 0) kill_monster(i);
        }
        str_cat(msg, (int)sizeof(msg), "Fire Scroll! ");
        str_cat_int(msg, (int)sizeof(msg), (long)hits);
        str_cat(msg, (int)sizeof(msg), " burned");
        log_add(msg, 0xf97316u);
        s->kind = ITEM_NONE;
        s->name[0] = 0;
        play_sfx(3u, 3u, 180u, 85u, 180u);
        step_monsters_and_world();
        return 1;
    }

    return 0;
}

static int player_drink_potion(void) {
    /* Prefer regular potion first, then Greater Potion */
    for (int pass = 0; pass < 2; ++pass) {
        int want = (pass == 0) ? ITEM_POTION : ITEM_HI_POTION;
        for (int i = 0; i < MAX_INV; ++i) {
            if (inventory[i].kind == want) return player_use_inv_slot(i);
        }
    }
    log_add("No potions in bag!", AG_WARN);
    return 0;
}

static int player_descend_stairs(void) {
    if (game_state != STATE_PLAYING) return 0;
    if (hero.x != stairs_x || hero.y != stairs_y) {
        log_add("Stand on glowing stairs!", AG_MUTED);
        return 0;
    }
    if (cur_floor >= MAX_FLOORS) {
        if (!dragon_slain) {
            log_add("Slay the Dragon first!", 0xf97316u);
            return 0;
        }
        log_add("VICTORY! Dungeon conquered!", 0x22c55eu);
        play_sfx(0u, 2u, 880u, 90u, 350u);
        record_run_end(1, "Dragon Slayer");
        return 1;
    }

    int next_fl = cur_floor + 1;
    hero.hp = ag_min(hero.max_hp, hero.hp + 5);
    generate_floor(next_fl, run_seed);
    play_sfx(2u, 2u, 440u, 70u, 160u);

    char msg[LOG_LINE_LEN];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Descended to F");
    str_cat_int(msg, (int)sizeof(msg), (long)cur_floor);
    str_cat(msg, (int)sizeof(msg), ": ");
    str_cat(msg, (int)sizeof(msg), floor_themes[cur_floor - 1].name);
    log_add(msg, AG_ACCENT);
    if (cur_floor == MAX_FLOORS) {
        log_add("Beware the Ancient Dragon!", 0xef4444u);
    }
    return 1;
}

/* --- Torchlight Color Shading & 14x14 Sprite Renderer --- */
static inline unsigned shade_fog(unsigned rgb) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    r = ((r * 74) >> 8) + 4;
    g = ((g * 82) >> 8) + 6;
    b = ((b * 112) >> 8) + 18;
    return ag_rgb(r, g, b);
}

static inline unsigned shade_torch(unsigned rgb, int px, int py, int hx_px, int hy_px,
                                   int max_r2, int self_glow) {
    int dx = px - hx_px;
    int dy = py - hy_px;
    int d2 = dx * dx + dy * dy;
    int t = (d2 < max_r2) ? (((max_r2 - d2) * 255) / max_r2) : 0;
    int lit = 64 + ((t * 214) >> 8);
    if (lit < self_glow) lit = self_glow;

    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);

    int wr = ((r * lit) >> 8) + ((t * 32) >> 8);
    int wg = ((g * lit) >> 8) + ((t * 16) >> 8);
    int wb = ((b * (lit - (lit >> 4))) >> 8);
    return ag_rgb(wr, wg, wb);
}

static unsigned sprite_palette(int pal_id, char ch, int tier) {
    if (ch == 'O') return 0x10141eu;
    switch (pal_id) {
    case 0: /* Hero */
        switch (ch) {
        case 'C': return 0x38bdf8u;
        case 'H': return 0xe2e8f0u;
        case 'V': return 0x1e293bu;
        case 'S': return 0xf8fafcu;
        case 's': return 0x94a3b8u;
        case 'G': return 0xfbbf24u;
        case 'A': return 0x2563ebu;
        case 'B': return 0x1d4ed8u;
        case 'K': return 0x92400eu;
        default:  return 0xffffffu;
        }
    case 1: /* Slime */
        if (ch == 'W') return 0xecfdf5u;
        if (tier >= 3) return (ch == 'G') ? 0x38bdf8u : 0x0284c7u;
        if (tier == 2) return (ch == 'G') ? 0xa3e635u : 0x4d7c0fu;
        return (ch == 'G') ? 0x22c55eu : 0x15803du;
    case 2: /* Goblin */
        switch (ch) {
        case 'G': return (tier >= 3) ? 0x84cc16u : 0x4ade80u;
        case 'R': return 0xef4444u;
        case 'L': return (tier >= 3) ? 0x991b1bu : 0x92400eu;
        case 'S': return 0xe2e8f0u;
        default:  return 0xffffffu;
        }
    case 3: /* Skeleton */
        switch (ch) {
        case 'W': return (tier >= 4) ? 0xcbd5e1u : 0xf1f5f9u;
        case 'R': return (tier >= 4) ? 0xa855f7u : 0xef4444u;
        case 'S': return 0x94a3b8u;
        default:  return 0xffffffu;
        }
    case 4: /* Dragon Boss */
        switch (ch) {
        case 'R': return 0xdc2626u;
        case 'W': return 0x991b1bu;
        case 'Y': return 0xfbbf24u;
        case 'A': return 0xfef08au;
        default:  return 0xffffffu;
        }
    case 5: /* Chest */
        switch (ch) {
        case 'I': return 0x64748bu;
        case 'B': return 0xb45309u;
        case 'D': return 0x78350fu;
        case 'W': return 0xfde68au;
        case 'G': return 0xfbbf24u;
        default:  return 0xffffffu;
        }
    case 6: /* Health Potion / Greater Potion */
        switch (ch) {
        case 'C': return 0xb45309u;
        case 'G': return 0x94a3b8u;
        case 'W': return 0xffffffu;
        case 'R': return (tier > 0) ? 0xec4899u : 0xef4444u;
        case 'D': return (tier > 0) ? 0x9d174du : 0xb91c1cu;
        default:  return 0xffffffu;
        }
    case 7: /* Sword */
        switch (ch) {
        case 'W': return 0xffffffu;
        case 'S': return (tier >= 6) ? 0x38bdf8u : 0xcbd5e1u;
        case 'G': return 0xfbbf24u;
        case 'Y': return 0xf59e0bu;
        case 'K': return 0x78350fu;
        default:  return 0xffffffu;
        }
    case 8: /* Shield */
        switch (ch) {
        case 'S': return 0xcbd5e1u;
        case 'B': return (tier >= 4) ? 0x7c3aedu : 0x2563ebu;
        case 'G': return 0xfbbf24u;
        default:  return 0xffffffu;
        }
    case 9: /* Fire Scroll */
        switch (ch) {
        case 'P': return 0xfde68au;
        case 'W': return 0xfef9c3u;
        case 'D': return 0xd97706u;
        case 'F': return 0xf97316u;
        case 'Y': return 0xb45309u;
        default:  return 0xffffffu;
        }
    case 10: /* Torch Oil */
        switch (ch) {
        case 'W': return 0xffffffu;
        case 'Y': return 0xfef08au;
        case 'F': return 0xf97316u;
        case 'G': return 0xf59e0bu;
        case 'K': return 0x92400eu;
        default:  return 0xffffffu;
        }
    case 11: /* Gold */
        switch (ch) {
        case 'W': return 0xfef9c3u;
        case 'Y': return 0xfbbf24u;
        case 'D': return 0xb45309u;
        default:  return 0xffffffu;
        }
    case 12: /* Tombstone */
        switch (ch) {
        case 'W': return 0xe2e8f0u;
        case 'S': return 0x94a3b8u;
        case 'D': return 0x475569u;
        case 'G': return 0x166534u;
        default:  return 0xffffffu;
        }
    default: /* Crown */
        switch (ch) {
        case 'W': return 0xfef9c3u;
        case 'Y': return 0xfbbf24u;
        case 'D': return 0xb45309u;
        case 'R': return 0xef4444u;
        case 'G': return 0x38bdf8u;
        default:  return 0xffffffu;
        }
    }
}

static void draw_sprite_tile(const char *const spr[14], int pal_id, int tier,
                             int sx, int sy, int flip_x, int mode,
                             int hx_px, int hy_px, int max_r2,
                             int self_glow, int flash) {
    /* mode: 0 = unlit HUD direct, 1 = torchlit in FOV, 2 = dim fog memory */
    for (int j = 0; j < TILE_SZ; ++j) {
        const char *row = spr[j];
        int py = sy + j;
        for (int i = 0; i < TILE_SZ; ++i) {
            char ch = row[flip_x ? (TILE_SZ - 1 - i) : i];
            if (ch == '.') continue;
            unsigned col = sprite_palette(pal_id, ch, tier);
            if (flash) col = ag_blend(col, 0xffffffu, 175);
            int px = sx + i;
            if (mode == 1) {
                col = shade_torch(col, px, py, hx_px, hy_px, max_r2, self_glow);
            } else if (mode == 2) {
                col = shade_fog(col);
            }
            ag_px(px, py, col);
        }
    }
}

/* Crisp 14x14 Dungeon Stone Wall, Flagstone Floor & Glowing Stairs Tiles */
static void draw_tile_terrain(int tx, int ty, int vis, int hx_px, int hy_px, int max_r2) {
    const FloorTheme *th = &floor_themes[cur_floor - 1];
    int sx = MAP_X + tx * TILE_SZ;
    int sy = MAP_Y + ty * TILE_SZ;
    unsigned char tile = map_tiles[ty][tx];
    unsigned char var = map_var[ty][tx];

    if (tile == TILE_WALL) {
        int south_open = (ty + 1 < MAP_H && map_tiles[ty + 1][tx] != TILE_WALL);
        for (int j = 0; j < TILE_SZ; ++j) {
            int py = sy + j;
            for (int i = 0; i < TILE_SZ; ++i) {
                int px = sx + i;
                unsigned col;
                if (south_open && j >= 9) {
                    /* 3/4 perspective front wall cliff face */
                    if (j == 9) col = th->wall_hi;
                    else if (j == 13) col = th->wall_mortar;
                    else if ((i == 4 && j < 12) || (i == 10 && j >= 11)) col = th->wall_mortar;
                    else col = th->wall_face;
                } else {
                    /* Staggered stonework top block with mortar & subtle variation */
                    int brick_row = j / 4;
                    int mortar_h = (j == 0 || j == 4 || j == 8 || j == 12);
                    int mortar_v = ((brick_row & 1) ? (i == 3 || i == 10) : (i == 0 || i == 7));
                    if (mortar_h || mortar_v) {
                        col = th->wall_mortar;
                    } else if (j == 1 || j == 5 || j == 9) {
                        col = th->wall_hi;
                    } else {
                        col = th->wall_top;
                        if (((var + i * 7 + j * 13) & 31) == 0) col = th->wall_face;
                        if (cur_floor == 1 && (var & 7) == 0 && i >= 2 && i <= 5 && j >= 2 && j <= 3) {
                            col = ag_blend(col, 0x22c55eu, 64); /* subtle crypt moss */
                        }
                    }
                }
                ag_px(px, py, vis ? shade_torch(col, px, py, hx_px, hy_px, max_r2, 0)
                                  : shade_fog(col));
            }
        }
        return;
    }

    if (tile == TILE_STAIRS) {
        int pulse = (ag_sin256((int)(anim_tick * 10u)) + 256) >> 3; /* 0..64 */
        unsigned glow_col = (cur_floor == MAX_FLOORS && dragon_slain) ? 0x22c55eu
                          : ((cur_floor == MAX_FLOORS) ? 0xf97316u : 0x38bdf8u);
        unsigned deep_col = (cur_floor == MAX_FLOORS && dragon_slain) ? 0xfef08au
                          : ((cur_floor == MAX_FLOORS) ? 0xfef08au : 0xbae6fdu);

        for (int j = 0; j < TILE_SZ; ++j) {
            int py = sy + j;
            for (int i = 0; i < TILE_SZ; ++i) {
                int px = sx + i;
                unsigned col;
                if (i == 0 || j == 0 || i == 13 || j == 13) {
                    col = th->wall_hi;
                } else if (i == 1 || j == 1 || i == 12 || j == 12) {
                    col = th->wall_mortar;
                } else {
                    /* Descending glowing stone treads */
                    int step = (j - 2) / 2; /* 0..4 */
                    int rim = ((j - 2) % 2 == 0);
                    int depth_t = ag_clamp(step * 48 + pulse, 0, 255);
                    unsigned base = ag_blend(th->floor_a, glow_col, 95 + (depth_t >> 1));
                    col = rim ? ag_blend(base, deep_col, 80 + step * 24)
                              : ag_blend(base, 0x0b1020u, 110);
                    if (i >= 5 && i <= 8 && j >= 9 && j <= 11) {
                        col = ag_blend(col, deep_col, 140 + pulse);
                    }
                }
                ag_px(px, py, vis ? shade_torch(col, px, py, hx_px, hy_px, max_r2, 165)
                                  : shade_fog(ag_blend(col, glow_col, 70)));
            }
        }
        return;
    }

    /* Flagstone floor tile with subtle bevels, mortar & ambient pebble grain */
    unsigned base_f = ((tx + ty) & 1) ? th->floor_a : th->floor_b;
    for (int j = 0; j < TILE_SZ; ++j) {
        int py = sy + j;
        for (int i = 0; i < TILE_SZ; ++i) {
            int px = sx + i;
            unsigned col = base_f;
            if (i == 0 || j == 0) {
                col = th->floor_mortar;
            } else if ((var & 15) == 1 && ((i == 5 && j == 6) || (i == 6 && j == 7))) {
                col = th->floor_mortar; /* tiny stone crack */
            } else if ((var & 15) == 2 && i == 9 && j == 4) {
                col = th->wall_top; /* tiny flagstone pebble */
            } else if (j == 1 && i > 1 && i < 12 && ((var & 3) == 0)) {
                col = ag_blend(base_f, th->wall_top, 50);
            }
            ag_px(px, py, vis ? shade_torch(col, px, py, hx_px, hy_px, max_r2, 0)
                              : shade_fog(col));
        }
    }
}

/* --- Main Dungeon & Studio UI Renderer --- */
static void draw_bar(int x, int y, int w, int h, int cur, int maxv,
                     unsigned fill_col, const char *label) {
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    int pct = (maxv > 0) ? (ag_clamp(cur, 0, maxv) * (w - 2)) / maxv : 0;
    if (pct > 0) {
        ag_rect(x + 1, y + 1, pct, h - 2, fill_col);
        ag_rect(x + 1, y + 1, pct, 2, ag_blend(fill_col, 0xffffffu, 70));
    }
    if (label) {
        int lw = ag_slen(label) * 6;
        int tx = x + (w - lw) / 2;
        int ty = y + (h - 7) / 2;
        ag_text(tx + 1, ty + 1, label, 0x05070bu);
        ag_text(tx, ty, label, 0xffffffu);
    }
}

static unsigned item_badge_color(int kind) {
    switch (kind) {
    case ITEM_POTION:    return 0xef4444u;
    case ITEM_HI_POTION: return 0xec4899u;
    case ITEM_SWORD:     return 0x38bdf8u;
    case ITEM_SHIELD:    return 0x60a5fau;
    case ITEM_SCROLL:    return 0xf97316u;
    case ITEM_TORCH:     return 0xfbbf24u;
    default:             return AG_BORDER;
    }
}

static void render_end_overlay(int clicked, int mx, int my, int *want_bmp) {
    int ox = MAP_X + 46;
    int oy = MAP_Y + 26;
    int ow = MAP_PX_W - 92; /* 356 */
    int oh = MAP_PX_H - 52; /* 228 */
    int is_vic = (game_state == STATE_VICTORY);
    unsigned accent = is_vic ? 0xfbbf24u : 0xef4444u;

    ag_rect_a(MAP_X, MAP_Y, MAP_PX_W, MAP_PX_H, 0x05070cu, 160);
    ag_panel(ox, oy, ow, oh, 0x121824u, accent);
    ag_rect(ox + 1, oy + 1, ow - 2, 3, accent);

    /* Scaled 2x pixel-art Tombstone or Victory Crown icon */
    const char *const *spr = is_vic ? spr_crown : spr_tombstone;
    int pal = is_vic ? 13 : 12;
    for (int j = 0; j < TILE_SZ; ++j) {
        for (int i = 0; i < TILE_SZ; ++i) {
            char ch = spr[j][i];
            if (ch == '.') continue;
            ag_rect(ox + 18 + i * 2, oy + 14 + j * 2, 2, 2, sprite_palette(pal, ch, 0));
        }
    }

    ag_text_s(ox + 56, oy + 16, is_vic ? "VICTORY!" : "HERE LIES HERO", accent, 2);

    char line[64];
    line[0] = 0;
    if (is_vic) {
        str_cat(line, (int)sizeof(line), "Conquered all 5 floors & the Dragon!");
    } else {
        str_cat(line, (int)sizeof(line), "Slain by ");
        str_cat(line, (int)sizeof(line), death_cause);
        str_cat(line, (int)sizeof(line), " on Floor ");
        str_cat_int(line, (int)sizeof(line), (long)cur_floor);
    }
    ag_text_clip(ox + 56, oy + 36, ow - 64, line, AG_TEXT);

    /* Run Summary Strip */
    ag_panel(ox + 12, oy + 54, ow - 24, 24, AG_WELL, AG_BORDER);
    line[0] = 0;
    str_cat(line, (int)sizeof(line), "SCORE ");
    str_cat_int(line, (int)sizeof(line), (long)final_score);
    str_cat(line, (int)sizeof(line), "   LV ");
    str_cat_int(line, (int)sizeof(line), (long)hero.level);
    str_cat(line, (int)sizeof(line), "   GOLD ");
    str_cat_int(line, (int)sizeof(line), (long)hero.gold);
    str_cat(line, (int)sizeof(line), "   KILLS ");
    str_cat_int(line, (int)sizeof(line), (long)hero.kills);
    ag_text_clip(ox + 20, oy + 63, ow - 40, line, 0xfef08au);

    /* Hall of Tombstones (/home/user/viberogue.scores) */
    ag_text(ox + 14, oy + 86, "HALL OF TOMBSTONES (/home/user/viberogue.scores)", AG_MUTED);
    ag_panel(ox + 12, oy + 98, ow - 24, 88, AG_WELL, AG_BORDER);

    if (high_score_count == 0) {
        ag_text(ox + 24, oy + 134, "No recorded runs yet.", AG_MUTED);
    } else {
        for (int i = 0; i < high_score_count && i < MAX_SCORES; ++i) {
            const Tombstone *t = &high_scores[i];
            int ry = oy + 104 + i * 16;
            line[0] = 0;
            str_cat(line, (int)sizeof(line), "#");
            str_cat_int(line, (int)sizeof(line), (long)(i + 1));
            str_cat(line, (int)sizeof(line), " ");
            str_cat_int(line, (int)sizeof(line), (long)t->score);
            str_cat(line, (int)sizeof(line), "pt  F");
            str_cat_int(line, (int)sizeof(line), (long)t->floor);
            str_cat(line, (int)sizeof(line), " L");
            str_cat_int(line, (int)sizeof(line), (long)t->level);
            str_cat(line, (int)sizeof(line), " ");
            str_cat(line, (int)sizeof(line), t->victory ? "[WIN] " : "[RIP] ");
            str_cat(line, (int)sizeof(line), t->cause);
            unsigned col = (i == 0) ? 0xfbbf24u : (t->victory ? 0x4ade80u : AG_TEXT);
            ag_text_clip(ox + 18, ry, ow - 36, line, col);
        }
    }

    /* Overlay Action Buttons */
    if (ag_button(ox + 18, oy + 194, 108, 22, "[R] NEW DESCENT", 1, AG_ACCENT, clicked, mx, my)) {
        run_seed = (run_seed * 1664525u + 1013904223u) & 0x7fffu;
        if (run_seed < 100u) run_seed += 1000u;
        start_new_run(run_seed);
    }
    if (ag_button(ox + 136, oy + 194, 102, 22, "[B] SAVE BMP", 0, AG_WARN, clicked, mx, my)) {
        if (want_bmp) *want_bmp = 1;
    }
    if (ag_button(ox + 248, oy + 194, 90, 22, "[Q] QUIT", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
    }
}

static void render_frame(int clicked, int mx, int my, int *want_bmp) {
    ag_clear(AG_BG);

    /* 1. Top Studio Header Bar */
    char sub[40];
    sub[0] = 0;
    str_cat(sub, (int)sizeof(sub), "F");
    str_cat_int(sub, (int)sizeof(sub), (long)cur_floor);
    str_cat(sub, (int)sizeof(sub), "/");
    str_cat_int(sub, (int)sizeof(sub), MAX_FLOORS);
    str_cat(sub, (int)sizeof(sub), " ");
    str_cat(sub, (int)sizeof(sub), floor_themes[cur_floor - 1].name);
    if (cur_floor == MAX_FLOORS && !dragon_slain) str_cat(sub, (int)sizeof(sub), " [BOSS]");

    ag_topbar("VIBEROGUE", sub, (const char *)0);

    if (ag_button(462, 4, 38, 16, "NEW", 0, AG_ACCENT, clicked, mx, my)) {
        run_seed = (run_seed * 1664525u + 1013904223u) & 0x7fffu;
        if (run_seed < 100u) run_seed += 1000u;
        start_new_run(run_seed);
    }
    if (ag_button(504, 4, 38, 16, "BMP", 0, AG_WARN, clicked, mx, my)) {
        if (want_bmp) *want_bmp = 1;
    }
    if (ag_button(546, 4, 38, 16, sfx_enabled ? "SFX" : "MUTE", sfx_enabled, AG_OK, clicked, mx, my)) {
        sfx_enabled = !sfx_enabled;
    }
    char turn_str[16];
    turn_str[0] = 0;
    str_cat(turn_str, (int)sizeof(turn_str), "T:");
    str_cat_int(turn_str, (int)sizeof(turn_str), (long)hero.turns);
    ag_panel(588, 4, 46, 16, AG_WELL, AG_BORDER);
    ag_text_clip(592, 8, 40, turn_str, AG_ACCENT);

    /* 2. Dungeon Viewport Frame & Ray-Cast Torchlit Map */
    unsigned vp_border = (hero.hurt_ticks > 0) ? 0xef4444u : AG_BORDER2;
    ag_panel(VP_FRAME_X, VP_FRAME_Y, VP_FRAME_W, VP_FRAME_H, 0x07090fu, vp_border);

    int hx_px = MAP_X + hero.x * TILE_SZ + TILE_SZ / 2;
    int hy_px = MAP_Y + hero.y * TILE_SZ + TILE_SZ / 2;
    int flicker = (ag_sin256((int)(anim_tick * 13u)) * 3) >> 8; /* gentle -3..+3 px */
    int max_r_px = hero_torch_radius() * TILE_SZ + 8 + flicker;
    int max_r2 = max_r_px * max_r_px;

    for (int ty = 0; ty < MAP_H; ++ty) {
        for (int tx = 0; tx < MAP_W; ++tx) {
            if (!map_seen[ty][tx]) continue;
            draw_tile_terrain(tx, ty, map_vis[ty][tx], hx_px, hy_px, max_r2);
        }
    }

    /* Draw floor items & chests (visible brightly, or chests remembered in fog) */
    for (int i = 0; i < MAX_ITEMS; ++i) {
        FloorItem *it = &floor_items[i];
        if (!it->active) continue;
        int vis = map_vis[it->y][it->x];
        if (!vis && !(map_seen[it->y][it->x] && it->kind == ITEM_CHEST)) continue;

        int sx = MAP_X + it->x * TILE_SZ;
        int sy = MAP_Y + it->y * TILE_SZ;
        int mode = vis ? 1 : 2;
        switch (it->kind) {
        case ITEM_CHEST:
            draw_sprite_tile(spr_chest, 5, 0, sx, sy, 0, mode, hx_px, hy_px, max_r2, 90, 0);
            break;
        case ITEM_GOLD:
            draw_sprite_tile(spr_gold, 11, 0, sx, sy, 0, mode, hx_px, hy_px, max_r2, 110, 0);
            break;
        case ITEM_POTION:
            draw_sprite_tile(spr_potion, 6, 0, sx, sy, 0, mode, hx_px, hy_px, max_r2, 120, 0);
            break;
        case ITEM_HI_POTION:
            draw_sprite_tile(spr_potion, 6, 1, sx, sy, 0, mode, hx_px, hy_px, max_r2, 140, 0);
            break;
        case ITEM_SWORD:
            draw_sprite_tile(spr_sword, 7, it->power, sx, sy, 0, mode, hx_px, hy_px, max_r2, 110, 0);
            break;
        case ITEM_SHIELD:
            draw_sprite_tile(spr_shield, 8, it->power, sx, sy, 0, mode, hx_px, hy_px, max_r2, 100, 0);
            break;
        case ITEM_SCROLL:
            draw_sprite_tile(spr_scroll, 9, 0, sx, sy, 0, mode, hx_px, hy_px, max_r2, 130, 0);
            break;
        case ITEM_TORCH:
            draw_sprite_tile(spr_torch, 10, 0, sx, sy, 0, mode, hx_px, hy_px, max_r2, 160, 0);
            break;
        default:
            break;
        }
    }

    /* Draw Monsters strictly inside active Ray-Cast FOV */
    int boss_visible_idx = -1;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        Monster *m = &monsters[i];
        if (!m->alive || !map_vis[m->y][m->x]) continue;
        int sx = MAP_X + m->x * TILE_SZ;
        int sy = MAP_Y + m->y * TILE_SZ;
        const char *const *spr = spr_slime;
        int pal = 1;
        int glow = 90;
        if (m->kind == MON_GOBLIN) { spr = spr_goblin; pal = 2; }
        else if (m->kind == MON_SKELETON) { spr = spr_skeleton; pal = 3; }
        else if (m->kind == MON_DRAGON) {
            spr = spr_dragon; pal = 4; glow = 185;
            boss_visible_idx = i;
            /* Fiery aura ring around Dragon Boss */
            ag_frame(sx, sy, TILE_SZ, TILE_SZ, ((anim_tick >> 2) & 1) ? 0xf97316u : 0xef4444u);
        }
        draw_sprite_tile(spr, pal, m->tier, sx, sy, m->facing, 1,
                         hx_px, hy_px, max_r2, glow, m->flash_ticks > 0);

        /* Compact HP bar under injured monster */
        if (m->hp < m->max_hp) {
            int bw = ((m->hp * 12) + m->max_hp - 1) / m->max_hp;
            ag_rect(sx + 1, sy + TILE_SZ - 2, 12, 2, 0x180a0au);
            ag_rect(sx + 1, sy + TILE_SZ - 2, ag_clamp(bw, 1, 12), 2, 0xef4444u);
        }
    }

    /* Draw Hero Sprite */
    draw_sprite_tile(spr_hero, 0, 0,
                     MAP_X + hero.x * TILE_SZ, MAP_Y + hero.y * TILE_SZ,
                     hero.facing, 1, hx_px, hy_px, max_r2, 220, hero.hurt_ticks > 4);

    /* Subtle tactical highlight on adjacent click targets (monsters in melee range) */
    static const int adx[4] = { 1, -1, 0, 0 };
    static const int ady[4] = { 0, 0, 1, -1 };
    if (game_state == STATE_PLAYING) {
        for (int d = 0; d < 4; ++d) {
            int nx = hero.x + adx[d];
            int ny = hero.y + ady[d];
            if (monster_at(nx, ny) >= 0) {
                int rx = MAP_X + nx * TILE_SZ;
                int ry = MAP_Y + ny * TILE_SZ;
                ag_px(rx, ry, 0xef4444u);
                ag_px(rx + TILE_SZ - 1, ry, 0xef4444u);
                ag_px(rx, ry + TILE_SZ - 1, 0xef4444u);
                ag_px(rx + TILE_SZ - 1, ry + TILE_SZ - 1, 0xef4444u);
            }
        }
    }

    /* Draw Combat Slash & Floating Damage Sparks */
    for (int i = 0; i < MAX_SPARKS; ++i) {
        HitSpark *sp = &sparks[i];
        if (!sp->active) continue;
        int sx = MAP_X + sp->tx * TILE_SZ;
        int sy = MAP_Y + sp->ty * TILE_SZ;
        if (sp->ttl > 6) {
            ag_line(sx + 2, sy + 2, sx + 11, sy + 11, sp->color);
            if (sp->crit) ag_line(sx + 11, sy + 2, sx + 2, sy + 11, 0xffffffu);
        }
        char dbuf[12];
        dbuf[0] = '-';
        ag_int_str(dbuf + 1, (long)sp->dmg);
        int fy = sy - (14 - sp->ttl) / 2;
        ag_text(sx + 1, fy + 1, dbuf, 0x05070bu);
        ag_text(sx, fy, dbuf, sp->color);
    }

    /* Dragon Boss Floating HP Bar when visible */
    if (boss_visible_idx >= 0 && game_state == STATE_PLAYING) {
        Monster *b = &monsters[boss_visible_idx];
        char bbuf[40];
        bbuf[0] = 0;
        str_cat(bbuf, (int)sizeof(bbuf), "ANCIENT DRAGON ");
        str_cat_int(bbuf, (int)sizeof(bbuf), (long)b->hp);
        str_cat(bbuf, (int)sizeof(bbuf), "/");
        str_cat_int(bbuf, (int)sizeof(bbuf), (long)b->max_hp);
        draw_bar(MAP_X + 104, MAP_Y + 1, 240, 13, b->hp, b->max_hp, 0xdc2626u, bbuf);
    }

    /* 3. Bottom Equipment & Quick Action Bar */
    ag_panel(ACTBAR_X, ACTBAR_Y, ACTBAR_W, ACTBAR_H, AG_PANEL, AG_BORDER);

    char wbuf[28];
    wbuf[0] = 0;
    str_cat(wbuf, (int)sizeof(wbuf), "W:");
    str_cat(wbuf, (int)sizeof(wbuf), hero.wpn_name);
    str_cat(wbuf, (int)sizeof(wbuf), "+");
    str_cat_int(wbuf, (int)sizeof(wbuf), (long)hero.wpn_bonus);
    ag_panel(ACTBAR_X + 4, ACTBAR_Y + 3, 118, 18, AG_WELL, AG_BORDER);
    ag_text_clip(ACTBAR_X + 8, ACTBAR_Y + 9, 110, wbuf, 0x7dd3fcu);

    char sbuf[28];
    sbuf[0] = 0;
    str_cat(sbuf, (int)sizeof(sbuf), "S:");
    str_cat(sbuf, (int)sizeof(sbuf), hero.shd_name);
    str_cat(sbuf, (int)sizeof(sbuf), "+");
    str_cat_int(sbuf, (int)sizeof(sbuf), (long)hero.shd_bonus);
    ag_panel(ACTBAR_X + 126, ACTBAR_Y + 3, 114, 18, AG_WELL, AG_BORDER);
    ag_text_clip(ACTBAR_X + 130, ACTBAR_Y + 9, 106, sbuf, 0x93c5fdu);

    int pots = inv_count_potions();
    char pbtn[16];
    pbtn[0] = 0;
    str_cat(pbtn, (int)sizeof(pbtn), "P:POT(");
    str_cat_int(pbtn, (int)sizeof(pbtn), (long)pots);
    str_cat(pbtn, (int)sizeof(pbtn), ")");
    int pot_hi = (pots > 0 && hero.hp < hero.max_hp);
    if (ag_button(ACTBAR_X + 244, ACTBAR_Y + 3, 72, 18, pbtn, pot_hi, AG_OK, clicked, mx, my)) {
        player_drink_potion();
    }

    if (ag_button(ACTBAR_X + 320, ACTBAR_Y + 3, 54, 18, ".:WAIT", 0, AG_ACCENT, clicked, mx, my)) {
        player_wait_turn();
    }

    int on_stairs = (hero.x == stairs_x && hero.y == stairs_y);
    const char *st_lbl = (cur_floor == MAX_FLOORS && dragon_slain) ? ">:PORTAL" : ">:STAIRS";
    unsigned st_col = (cur_floor == MAX_FLOORS && dragon_slain) ? AG_OK : AG_ACCENT;
    if (ag_button(ACTBAR_X + 378, ACTBAR_Y + 3, 70, 18, st_lbl, on_stairs, st_col, clicked, mx, my)) {
        player_descend_stairs();
    }

    /* 4. Right Sidebar: Hero Stats Card */
    ag_panel(SIDE_X, HERO_CARD_Y, SIDE_W, HERO_CARD_H, AG_PANEL, AG_BORDER);
    draw_sprite_tile(spr_hero, 0, 0, SIDE_X + 5, HERO_CARD_Y + 4, 0, 0, 0, 0, 1, 255, 0);

    static const char *const titles[6] = {
        "DELVER", "SCOUT", "KNIGHT", "WARDEN", "SLAYER", "LEGEND"
    };
    char htitle[26];
    htitle[0] = 0;
    str_cat(htitle, (int)sizeof(htitle), "LV ");
    str_cat_int(htitle, (int)sizeof(htitle), (long)hero.level);
    str_cat(htitle, (int)sizeof(htitle), " ");
    str_cat(htitle, (int)sizeof(htitle), titles[ag_clamp(hero.level - 1, 0, 5)]);
    ag_text_clip(SIDE_X + 24, HERO_CARD_Y + 7, 114, htitle, AG_TEXT);

    char fltag[8];
    fltag[0] = 0;
    str_cat(fltag, (int)sizeof(fltag), "F");
    str_cat_int(fltag, (int)sizeof(fltag), (long)cur_floor);
    ag_panel(SIDE_X + SIDE_W - 26, HERO_CARD_Y + 4, 21, 13, AG_WELL, floor_themes[cur_floor - 1].accent);
    ag_text(SIDE_X + SIDE_W - 22, HERO_CARD_Y + 7, fltag, floor_themes[cur_floor - 1].accent);

    /* HP Bar */
    char hpbuf[20];
    hpbuf[0] = 0;
    str_cat(hpbuf, (int)sizeof(hpbuf), "HP ");
    str_cat_int(hpbuf, (int)sizeof(hpbuf), (long)hero.hp);
    str_cat(hpbuf, (int)sizeof(hpbuf), "/");
    str_cat_int(hpbuf, (int)sizeof(hpbuf), (long)hero.max_hp);
    unsigned hp_col = (hero.hp * 3 <= hero.max_hp) ? 0xef4444u
                    : ((hero.hp * 3 <= hero.max_hp * 2) ? 0xf59e0bu : 0x22c55eu);
    draw_bar(SIDE_X + 6, HERO_CARD_Y + 22, SIDE_W - 12, 13, hero.hp, hero.max_hp, hp_col, hpbuf);

    /* XP Bar */
    char xpbuf[20];
    xpbuf[0] = 0;
    str_cat(xpbuf, (int)sizeof(xpbuf), "XP ");
    str_cat_int(xpbuf, (int)sizeof(xpbuf), (long)hero.xp);
    str_cat(xpbuf, (int)sizeof(xpbuf), "/");
    str_cat_int(xpbuf, (int)sizeof(xpbuf), (long)hero.xp_next);
    draw_bar(SIDE_X + 6, HERO_CARD_Y + 38, SIDE_W - 12, 11, hero.xp, hero.xp_next, 0xa855f7u, xpbuf);

    /* Stat Readouts */
    char st1[16];
    st1[0] = 0; str_cat(st1, (int)sizeof(st1), "ATK "); str_cat_int(st1, (int)sizeof(st1), (long)hero_atk());
    ag_text(SIDE_X + 8, HERO_CARD_Y + 55, st1, 0x7dd3fcu);

    st1[0] = 0; str_cat(st1, (int)sizeof(st1), "DEF "); str_cat_int(st1, (int)sizeof(st1), (long)hero_def());
    ag_text(SIDE_X + 64, HERO_CARD_Y + 55, st1, 0x93c5fdu);

    st1[0] = 0; str_cat(st1, (int)sizeof(st1), "FOV "); str_cat_int(st1, (int)sizeof(st1), (long)hero_torch_radius());
    ag_text(SIDE_X + 120, HERO_CARD_Y + 55, st1, hero.torch_buff > 0 ? 0xfef08au : AG_MUTED);

    st1[0] = 0; str_cat(st1, (int)sizeof(st1), "GOLD "); str_cat_int(st1, (int)sizeof(st1), (long)hero.gold);
    ag_text(SIDE_X + 8, HERO_CARD_Y + 69, st1, 0xfbbf24u);

    st1[0] = 0; str_cat(st1, (int)sizeof(st1), "KILLS "); str_cat_int(st1, (int)sizeof(st1), (long)hero.kills);
    ag_text(SIDE_X + 94, HERO_CARD_Y + 69, st1, 0xfca5a5u);

    /* 5. Right Sidebar: Inventory Panel (6 Interactive Slots) */
    ag_panel(SIDE_X, INV_CARD_Y, SIDE_W, INV_CARD_H, AG_PANEL, AG_BORDER);
    ag_text(SIDE_X + 6, INV_CARD_Y + 5, "INVENTORY (1-6 / CLICK)", AG_MUTED);
    ag_rect(SIDE_X + 1, INV_CARD_Y + 14, SIDE_W - 2, 1, AG_BORDER);

    for (int i = 0; i < MAX_INV; ++i) {
        int ry = INV_CARD_Y + 17 + i * 12;
        int rx = SIDE_X + 4;
        int rw = SIDE_W - 8;
        InvSlot *s = &inventory[i];
        int filled = (s->kind != ITEM_NONE);
        unsigned bg = filled ? AG_PANEL2 : AG_WELL;
        ag_rect(rx, ry, rw, 11, bg);

        char ktag[4];
        ktag[0] = (char)('1' + i);
        ktag[1] = ':';
        ktag[2] = 0;
        ag_text(rx + 2, ry + 2, ktag, filled ? AG_ACCENT : AG_BORDER2);

        if (filled) {
            ag_rect(rx + 15, ry + 3, 5, 5, item_badge_color(s->kind));
            char ilbl[24];
            ilbl[0] = 0;
            str_cat(ilbl, (int)sizeof(ilbl), s->name);
            if (s->kind == ITEM_SWORD || s->kind == ITEM_SHIELD) {
                str_cat(ilbl, (int)sizeof(ilbl), "+");
                str_cat_int(ilbl, (int)sizeof(ilbl), (long)s->power);
            }
            ag_text_clip(rx + 23, ry + 2, rw - 25, ilbl, AG_TEXT);

            if (clicked && game_state == STATE_PLAYING && ag_hit(mx, my, rx, ry, rw, 11)) {
                player_use_inv_slot(i);
            }
        } else {
            ag_text(rx + 18, ry + 2, "- empty -", 0x3b4860u);
        }
    }

    /* 6. Right Sidebar: Combat & Dungeon Log Feed */
    ag_panel(SIDE_X, LOG_CARD_Y, SIDE_W, LOG_CARD_H, AG_PANEL, AG_BORDER);
    ag_text(SIDE_X + 6, LOG_CARD_Y + 5, "COMBAT LOG", AG_MUTED);
    ag_rect(SIDE_X + 1, LOG_CARD_Y + 14, SIDE_W - 2, 1, AG_BORDER);

    for (int i = 0; i < log_count && i < MAX_LOG; ++i) {
        int ly = LOG_CARD_Y + 19 + i * 10;
        unsigned col = log_buf[i].color;
        if (i < log_count - 3) col = ag_blend(AG_PANEL, col, 165);
        ag_text_clip(SIDE_X + 6, ly, SIDE_W - 10, log_buf[i].text, col);
    }

    /* 7. Bottom Status Bar */
    char best_str[28];
    best_str[0] = 0;
    int best_val = (high_score_count > 0) ? high_scores[0].score : compute_current_score(0);
    str_cat(best_str, (int)sizeof(best_str), "BEST ");
    str_cat_int(best_str, (int)sizeof(best_str), (long)best_val);
    str_cat(best_str, (int)sizeof(best_str), "pt");
    ag_statusbar("WASD/HJKL:Move/Atk  .:Wait  P:Pot  >:Stairs  1-6:Bag  Q:Quit", best_str);

    /* 8. Game Over / Victory Tombstone Overlay */
    if (game_state != STATE_PLAYING) {
        render_end_overlay(clicked, mx, my, want_bmp);
    }
}

/* --- Input Handling --- */
static void handle_map_click(int mx, int my) {
    if (game_state != STATE_PLAYING) return;
    if (!ag_hit(mx, my, MAP_X, MAP_Y, MAP_PX_W, MAP_PX_H)) return;
    int tx = (mx - MAP_X) / TILE_SZ;
    int ty = (my - MAP_Y) / TILE_SZ;
    if (!in_map(tx, ty)) return;

    int dx = tx - hero.x;
    int dy = ty - hero.y;
    if (dx == 0 && dy == 0) {
        if (hero.x == stairs_x && hero.y == stairs_y) player_descend_stairs();
        else player_wait_turn();
        return;
    }

    /* Direct adjacent tile click -> move or bump-attack */
    if (ag_abs(dx) + ag_abs(dy) == 1) {
        player_move_or_attack(dx, dy);
        return;
    }

    /* Clicking farther visible tile steps 1 orthogonal tile toward click */
    if (ag_abs(dx) >= ag_abs(dy)) {
        if (!player_move_or_attack(dx > 0 ? 1 : -1, 0) && dy != 0) {
            player_move_or_attack(0, dy > 0 ? 1 : -1);
        }
    } else {
        if (!player_move_or_attack(0, dy > 0 ? 1 : -1) && dx != 0) {
            player_move_or_attack(dx > 0 ? 1 : -1, 0);
        }
    }
}

static void handle_key(int k, int *want_bmp) {
    if (k == 'q' || k == 'Q' || k == 27) {
        want_quit = 1;
        return;
    }
    if (k == 'b' || k == 'B') {
        if (want_bmp) *want_bmp = 1;
        return;
    }
    if (k == 'm' || k == 'M') {
        sfx_enabled = !sfx_enabled;
        log_add(sfx_enabled ? "SFX enabled" : "SFX muted", AG_MUTED);
        return;
    }
    if (k == 'r' || k == 'R') {
        run_seed = (run_seed * 1664525u + 1013904223u) & 0x7fffu;
        if (run_seed < 100u) run_seed += 1000u;
        start_new_run(run_seed);
        return;
    }

    if (game_state != STATE_PLAYING) return;

    switch (k) {
    case 'w': case 'W': case 'k': case 'K':
        player_move_or_attack(0, -1);
        break;
    case 's': case 'S': case 'j': case 'J':
        player_move_or_attack(0, 1);
        break;
    case 'a': case 'A': case 'h': case 'H':
        player_move_or_attack(-1, 0);
        break;
    case 'd': case 'D': case 'l': case 'L':
        player_move_or_attack(1, 0);
        break;
    case ' ': case '.':
        player_wait_turn();
        break;
    case 'p': case 'P':
        player_drink_potion();
        break;
    case '>': case '\n':
        player_descend_stairs();
        break;
    case '1': case '2': case '3': case '4': case '5': case '6':
        player_use_inv_slot(k - '1');
        break;
    default:
        break;
    }
}

static void save_screenshot_interactive(void) {
    char path[64];
    for (int idx = 1; idx <= 32; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/viberogue", idx, ".bmp");
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            char msg[LOG_LINE_LEN];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Saved BMP #");
            str_cat_int(msg, (int)sizeof(msg), (long)idx);
            log_add(msg, AG_OK);
            return;
        }
        if (rc != -VIBE_EEXIST) {
            log_add("BMP export failed!", AG_DANGER);
            return;
        }
    }
    log_add("BMP slots full!", AG_WARN);
}

/* --- Buffer Allocation, Help & Self-Test --- */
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
    vibe_print("VibeRogue - Graphical Procedural Dungeon Roguelike for VibeOS (640x360)\n");
    vibe_print("Usage: viberogue [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive graphical dungeon crawler\n");
    vibe_print("  --help       Show this help and control reference\n");
    vibe_print("  --self-test  Verify 3-floor dungeon connectivity, FOV, combat & BMP export\n\n");
    vibe_print("Controls:\n");
    vibe_print("  W/A/S/D or H/J/K/L  Move / Bump-attack adjacent monster\n");
    vibe_print("  Click tile          Step/attack adjacent tile (click hero to wait/descend)\n");
    vibe_print("  Space / .           Wait 1 turn (rests HP when safe)\n");
    vibe_print("  P                   Drink Health Potion\n");
    vibe_print("  > / Enter           Descend glowing stairs (5 floors, Dragon Boss on F5!)\n");
    vibe_print("  1 - 6 (or click)    Use potion/scroll/torch or equip weapon/shield\n");
    vibe_print("  R                   Start a fresh dungeon descent\n");
    vibe_print("  B                   Export 24-bit BMP screenshot to /home/user/viberogue.bmp\n");
    vibe_print("  M                   Toggle retro synth SFX\n");
    vibe_print("  Q / Esc             Quit cleanly\n");
}

static int run_self_test(void) {
    interactive_mode = 0;
    if (alloc_buffers() < 0) {
        vibe_print("viberogue: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Generate 3 dungeon floors & verify connected Hero->Stairs paths via BFS */
    start_new_run(2026u);
    for (int fl = 1; fl <= 3; ++fl) {
        generate_floor(fl, 2026u + (unsigned)fl * 97u);
        if (room_count < 4) {
            vibe_print("viberogue: FAIL (room count)\n");
            return 1;
        }
        if (map_tiles[stairs_y][stairs_x] != TILE_STAIRS) {
            vibe_print("viberogue: FAIL (stairs tile)\n");
            return 1;
        }
        if (!verify_hero_to_stairs_path()) {
            vibe_print("viberogue: FAIL (disconnected floor)\n");
            return 1;
        }
        int mon_cnt = 0;
        for (int i = 0; i < MAX_MONSTERS; ++i) {
            if (monsters[i].alive) ++mon_cnt;
        }
        if (mon_cnt < 3) {
            vibe_print("viberogue: FAIL (monsters)\n");
            return 1;
        }
    }

    /* Also verify Floor 5 spawns the Ancient Dragon Boss & keeps connectivity */
    generate_floor(MAX_FLOORS, 7777u);
    int found_dragon = 0;
    for (int i = 0; i < MAX_MONSTERS; ++i) {
        if (monsters[i].alive && monsters[i].kind == MON_DRAGON) found_dragon = 1;
    }
    if (!found_dragon || !verify_hero_to_stairs_path()) {
        vibe_print("viberogue: FAIL (floor 5 dragon)\n");
        return 1;
    }

    /* 2. Verify Real Ray-Cast FOV Visibility, Wall Occlusion & Fog-of-War Memory */
    vu_memset(map_tiles, TILE_WALL, sizeof(map_tiles));
    vu_memset(map_seen, 0, sizeof(map_seen));
    carve_rect(4, 4, 12, 8);
    /* Build an internal vertical wall at x = 9 blocking LOS to x = 11 */
    for (int y = 4; y < 12; ++y) map_tiles[y][9] = TILE_WALL;
    hero.x = 6;
    hero.y = 7;
    compute_fov();

    if (!map_vis[7][6] || !map_vis[7][8] || !map_vis[7][9]) {
        vibe_print("viberogue: FAIL (fov open/wall)\n");
        return 1;
    }
    if (map_vis[7][11]) {
        vibe_print("viberogue: FAIL (fov occlusion)\n");
        return 1;
    }
    /* Move hero to the other side and confirm explored memory fog persists */
    hero.x = 12;
    hero.y = 7;
    compute_fov();
    if (!map_seen[7][6] || map_vis[7][6]) {
        vibe_print("viberogue: FAIL (fov fog memory)\n");
        return 1;
    }

    /* 3. Verify Tactical Combat Resolution, Kill Rewards & Potion Healing */
    start_new_run(4242u);
    int tx = hero.x + 1;
    int ty = hero.y;
    map_tiles[ty][tx] = TILE_FLOOR;
    vu_memset(monsters, 0, sizeof(monsters));
    monsters[0].alive = 1;
    monsters[0].kind = MON_GOBLIN;
    monsters[0].tier = 1;
    monsters[0].x = tx;
    monsters[0].y = ty;
    monsters[0].hp = 12;
    monsters[0].max_hp = 12;
    monsters[0].atk = 5;
    monsters[0].def = 2;
    monsters[0].xp_val = 20;
    monsters[0].gold_val = 15;
    compute_fov();

    int prev_hp = monsters[0].hp;
    player_move_or_attack(1, 0);
    if (monsters[0].alive && monsters[0].hp >= prev_hp) {
        vibe_print("viberogue: FAIL (combat damage)\n");
        return 1;
    }
    for (int s = 0; s < 12 && monsters[0].alive; ++s) {
        player_move_or_attack(1, 0);
    }
    if (monsters[0].alive || hero.kills < 1 || hero.gold < 15) {
        vibe_print("viberogue: FAIL (combat kill)\n");
        return 1;
    }

    hero.hp = 10;
    if (!player_drink_potion() || hero.hp <= 10) {
        vibe_print("viberogue: FAIL (potion heal)\n");
        return 1;
    }

    /* Verify tombstone serialization & parser round-trip in memory */
    high_score_count = 0;
    Tombstone sample;
    vu_memset(&sample, 0, sizeof(sample));
    sample.score = 1850; sample.gold = 320; sample.floor = 5;
    sample.level = 6; sample.kills = 22; sample.victory = 1;
    ag_scpy(sample.cause, "Dragon Slayer", (int)sizeof(sample.cause));
    insert_tombstone(&sample);
    char sbuf[512];
    int slen = serialize_scores(sbuf, (int)sizeof(sbuf));
    high_score_count = 0;
    if (parse_scores_buf(sbuf, slen) < 1 || high_score_count < 1 || high_scores[0].score != 1850) {
        vibe_print("viberogue: FAIL (tombstone parse)\n");
        return 1;
    }

    /* 4. Render Rich Dungeon Scene & Export /home/user/viberogue-test.bmp */
    start_new_run(2026u);
    /* Reveal a couple extra rooms in fog memory for rich visual BMP preview */
    if (room_count >= 2) {
        int ox = hero.x, oy = hero.y;
        hero.x = rooms[1].cx; hero.y = rooms[1].cy;
        compute_fov();
        hero.x = ox; hero.y = oy;
        compute_fov();
    }
    int dummy_bmp = 0;
    render_frame(0, 0, 0, &dummy_bmp);

    /* Confirm genuine lit/shaded pixel contrast across the dungeon viewport */
    int bright = 0, dark = 0;
    for (int y = 0; y < MAP_PX_H; y += 2) {
        for (int x = 0; x < MAP_PX_W; x += 2) {
            unsigned px = ag_getpx(MAP_X + x, MAP_Y + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 180) ++bright;
            if (lum <= 45) ++dark;
        }
    }
    if (bright < 80 || dark < 200) {
        vibe_print("viberogue: FAIL (render contrast)\n");
        return 1;
    }

    const char *test_bmp = "/home/user/viberogue-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("viberogue: FAIL (bmp save)\n");
        return 1;
    }
    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("viberogue: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("viberogue: OK\n");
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
        vibe_print("viberogue: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("viberogue: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("viberogue: failed to open 640x360 canvas\n");
        return 1;
    }

    interactive_mode = 1;
    load_scores();

    long clk_seed = vibe_clock_ms();
    unsigned seed = (clk_seed > 0) ? ((unsigned)clk_seed ^ 0x4b1du) : 1337u;
    start_new_run(seed);

    while (!want_quit) {
        int clicked = 0;
        int mx = 0, my = 0;
        int want_bmp = 0;

        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            handle_key((int)k, &want_bmp);
            if (want_quit) return 0;
        }

        /* 2. Poll mouse clicks */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) return 0;
            if (clk == 0) break;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            clicked = 1;
            handle_map_click(mx, my);
            break; /* process one click per UI frame so UI buttons see mx/my cleanly */
        }

        /* 3. Advance torch flicker & hit spark animations */
        ++anim_tick;
        tick_effects();

        /* 4. Render 640x360 frame & handle UI button clicks */
        render_frame(clicked, mx, my, &want_bmp);
        if (want_quit) return 0;

        if (want_bmp) {
            save_screenshot_interactive();
            int dummy = 0;
            render_frame(0, 0, 0, &dummy);
        }

        /* 5. Present framebuffer (exit cleanly on Esc / window close) */
        if (ag_present() < 0) return 0;

        vibe_sleep(30u);
    }

    return 0;
}
