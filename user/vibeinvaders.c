/* VibeInvaders - 60 FPS Retro Space Invaders & Galaga Wave Arcade Shooter for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer fixed-point math, zero host libc; uses art_gfx.h & vibe_util.h.
 *
 * Features:
 *   - Classic 5x11 alien formation with 3 animated 2-frame pixel-art species
 *     (Squid 30 pts, Crab 20 pts, Octopus 10 pts) marching and speeding up
 *     organically as their ranks thin.
 *   - Galaga-style swooping dive-bombers with curved arc trajectories, glow
 *     trails, aimed plasma fire, and 2x bonus scoring.
 *   - Crimson Mystery UFO flying across the top lane for bonus points and
 *     power-up capsule drops (Twin Laser, Rapid Fire, Bunker Repair).
 *   - 4 pixel-destructible 24x16 bitmask shield bunkers carved by player
 *     lasers, alien plasma bolts, and descending invaders.
 *   - Responsive Laser Cannon (A/D or click-to-slide, Space fire, F auto-fire),
 *     3-layer parallax starfield, hit explosions, floating popups, screen shake,
 *     multi-wave escalation, persistent high score (/home/user/vibeinvaders.scores),
 *     optional retro audio synth SFX, and 24-bit BMP screenshot export. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Arena & Engine Constants (Pure Integer Fixed-Point) --- */
#define PLAY_X0          16
#define PLAY_X1          624
#define PLAY_Y0          26
#define PLAY_Y1          340
#define GROUND_Y         335

#define FORM_ROWS        5
#define FORM_COLS        11
#define FORM_COUNT       (FORM_ROWS * FORM_COLS)
#define COL_STEP         36
#define ROW_STEP         22
#define ALIEN_CELL_W     24
#define ALIEN_CELL_H     16

#define SPECIES_SQUID    0
#define SPECIES_CRAB     1
#define SPECIES_OCTOPUS  2

#define ALIEN_FORM       0
#define ALIEN_DIVING     1
#define ALIEN_RETURNING  2

#define NUM_BUNKERS      4
#define BUNKER_CW        24
#define BUNKER_CH        16
#define BUNKER_PX        2
#define BUNKER_W         (BUNKER_CW * BUNKER_PX) /* 48 */
#define BUNKER_H         (BUNKER_CH * BUNKER_PX) /* 32 */
#define BUNKER_Y         262

#define PLAYER_W         30
#define PLAYER_H         18
#define PLAYER_Y         310
#define PLAYER_SPEED     5
#define MAX_LIVES        5

#define UFO_W            32
#define UFO_H            14
#define UFO_Y            30

#define MAX_PLAYER_SHOTS 6
#define MAX_ALIEN_SHOTS  10
#define MAX_PARTICLES    160
#define MAX_POPUPS       16
#define MAX_RINGS        10
#define MAX_POWERUPS     4
#define NUM_STARS        84

#define SHOT_ZIGZAG      0
#define SHOT_PLUNGER     1
#define SHOT_PLASMA      2

#define PWR_TWIN         0
#define PWR_RAPID        1
#define PWR_REPAIR       2

#define AUDIO_BUS_SYNTH  4u

/* --- Custom 2-Frame Pixel-Art Sprite Bitmaps --- */

/* Squid (8x8, bits 7..0) - Top Row (30 pts) */
static const unsigned char spr_squid[2][8] = {
    { 0x18u, 0x3Cu, 0x7Eu, 0xDBu, 0xFFu, 0x24u, 0x5Au, 0xA5u },
    { 0x18u, 0x3Cu, 0x7Eu, 0xDBu, 0xFFu, 0x5Au, 0x81u, 0x42u }
};

/* Crab (11x8, bits 10..0) - Middle Rows (20 pts) */
static const unsigned short spr_crab[2][8] = {
    { 0x104u, 0x088u, 0x1FCu, 0x376u, 0x7FFu, 0x5FDu, 0x505u, 0x0D8u },
    { 0x104u, 0x489u, 0x5FDu, 0x777u, 0x7FFu, 0x3FEu, 0x104u, 0x202u }
};

/* Octopus (12x8, bits 11..0) - Bottom Rows (10 pts) */
static const unsigned short spr_octopus[2][8] = {
    { 0x0F0u, 0x7FEu, 0xFFFu, 0xE67u, 0xFFFu, 0x198u, 0x36Cu, 0xC03u },
    { 0x0F0u, 0x7FEu, 0xFFFu, 0xE67u, 0xFFFu, 0x39Cu, 0x666u, 0x30Cu }
};

/* Crimson Mystery UFO (16x7, bits 15..0) */
static const unsigned short spr_ufo[7] = {
    0x07E0u, 0x1FF8u, 0x3FFCu, 0x6DB6u, 0xFFFFu, 0x399Cu, 0x1008u
};

/* Player Laser Cannon / Starfighter (15x9, bits 14..0) */
static const unsigned short spr_player[9] = {
    0x0080u, 0x01C0u, 0x01C0u, 0x03E0u, 0x1FFCu,
    0x3FFEu, 0x7FFFu, 0x77F7u, 0x41C1u
};

/* Classic 24x16 Shield Bunker Arch Template (bits 23..0) */
static const unsigned int bunker_template[BUNKER_CH] = {
    0x0FFFF0u,
    0x1FFFF8u,
    0x3FFFFCu,
    0x7FFFFEu,
    0xFFFFFFu,
    0xFFFFFFu,
    0xFFFFFFu,
    0xFFFFFFu,
    0xFFFFFFu,
    0xFFFFFFu,
    0xFFFFFFu,
    0xFF81FFu,
    0xFF00FFu,
    0xFE007Fu,
    0xFE007Fu,
    0xFE007Fu
};

/* Classic Space Invaders Mystery UFO Shot-Counter Score Table */
static const int ufo_score_table[15] = {
    100, 50, 50, 100, 150, 100, 100, 50, 300, 100, 100, 100, 50, 150, 100
};

/* 4-note descending bass frequencies (Hz) for classic march beat */
static const unsigned march_notes[4] = { 98u, 87u, 82u, 73u };

/* --- Data Structures --- */

typedef struct {
    int alive;
    int row;
    int col;
    int species;
    int state;          /* ALIEN_FORM, ALIEN_DIVING, ALIEN_RETURNING */
    int x_q4;           /* Q4 fixed-point screen top-left X */
    int y_q4;           /* Q4 fixed-point screen top-left Y */
    int dive_t;
    int dive_dir;       /* -1 left loop, +1 right loop */
    int dive_origin_x;
    int dive_origin_y;
    int dive_target_x;
    int dive_shots;     /* Bitmask of dive shots already fired */
    int hit_flash;
} Alien;

typedef struct {
    int x;
    unsigned int rows[BUNKER_CH]; /* 24-bit mask per row (bit 23 = leftmost) */
} Bunker;

typedef struct {
    int active;
    int x;
    int y;
    int prev_y;
    int vy;
    unsigned color;
} PlayerShot;

typedef struct {
    int active;
    int x_q4;
    int y_q4;
    int vx_q4;
    int vy_q4;
    int kind;           /* SHOT_ZIGZAG, SHOT_PLUNGER, SHOT_PLASMA */
    int anim;
} AlienShot;

typedef struct {
    int active;
    int x;
    int y;
    int vx;
    int dir;
    int anim;
    int warble_cd;
} MysteryUfo;

typedef struct {
    int active;
    int x;
    int y;
    int vy;
    int kind;           /* PWR_TWIN, PWR_RAPID, PWR_REPAIR */
    int anim;
} PowerUp;

typedef struct {
    int x_q4;
    int y_q4;
    int vx_q4;
    int vy_q4;
    int life;
    int max_life;
    unsigned color;
    int size;
} Particle;

typedef struct {
    int x;
    int y;
    int r;
    int max_r;
    int life;
    int max_life;
    unsigned color;
} ShockRing;

typedef struct {
    int x;
    int y;
    int life;
    int max_life;
    unsigned color;
    char text[20];
} ScorePopup;

typedef struct {
    int x;
    int y_q4;
    int speed_q4;
    int layer;          /* 0=far, 1=mid, 2=near */
    unsigned color;
    int twinkle;
} Star;

/* --- Global Game State --- */

static Alien aliens[FORM_COUNT];
static Bunker bunkers[NUM_BUNKERS];
static PlayerShot pshots[MAX_PLAYER_SHOTS];
static AlienShot ashots[MAX_ALIEN_SHOTS];
static MysteryUfo ufo;
static PowerUp powerups[MAX_POWERUPS];
static Particle particles[MAX_PARTICLES];
static ShockRing rings[MAX_RINGS];
static ScorePopup popups[MAX_POPUPS];
static Star stars[NUM_STARS];

static int form_x = 120;
static int form_y = 56;
static int form_dir = 1;
static int form_anim = 0;
static int march_timer = 0;
static int march_steps = 0;
static int march_note_idx = 0;

static int dive_cooldown = 180;
static int alien_fire_cd = 45;
static int ufo_cooldown = 520;

static int player_x = AG_W / 2 - PLAYER_W / 2;
static int player_tilt = 0;
static int player_recoil = 0;
static int player_muzzle = 0;
static int player_fire_cd = 0;
static int player_invuln = 0;
static int player_respawn_t = 0;
static int player_alive = 1;

static int twin_ticks = 0;
static int rapid_ticks = 0;

static int move_left_ticks = 0;
static int move_right_ticks = 0;
static int fire_buffer_ticks = 0;
static int mouse_slide_active = 0;
static int mouse_target_x = AG_W / 2;
static int mouse_marker_ticks = 0;

static int auto_fire = 0;
static int sfx_enabled = 1;
static int paused = 0;
static int game_over = 0;
static int invasion_breach = 0;
static int want_quit = 0;

static unsigned score = 0u;
static unsigned high_score = 0u;
static unsigned best_wave = 1u;
static int new_high_flagged = 0;
static int next_extra_life = 1500;
static int wave = 1;
static int lives = 3;
static int wave_clear_ticks = 0;

static int shots_fired = 0;
static int shots_hit = 0;
static int streak = 0;
static int best_streak = 0;
static int aliens_destroyed = 0;
static int dive_kills = 0;

static int shake_ticks = 0;
static int shake_mag = 0;
static int damage_flash = 0;
static int frame_num = 0;

static char toast_msg[64];
static unsigned toast_col = 0x38bdf8u;
static int toast_ticks = 0;

static char banner_msg[48];
static char banner_sub[48];
static int banner_ticks = 0;

static unsigned rng_state = 0x5a17d3b9u;

/* --- Fast Integer & String Helpers (Zero Libc) --- */

static unsigned next_rng(void) {
    unsigned x = rng_state;
    if (x == 0u) x = 0x5a17d3b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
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

static void format_padded_uint(char *out, unsigned v, int width) {
    char tmp[16];
    int len = ag_int_str(tmp, (long)v);
    int k = 0;
    for (int i = len; i < width; ++i) out[k++] = '0';
    for (int i = 0; i < len; ++i) out[k++] = tmp[i];
    out[k] = 0;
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

static void add_shake(int ticks, int mag) {
    if (ticks > shake_ticks) shake_ticks = ticks;
    if (mag > shake_mag) shake_mag = mag;
}

/* --- Optional Retro Arcade Audio Synth --- */

static void play_sfx(int allow_audio, unsigned voice, unsigned wave_id,
                     unsigned freq_hz, unsigned vol, unsigned ms) {
    if (!allow_audio || !sfx_enabled) return;
    (void)vibe_audio_synth(voice & 3u, AUDIO_BUS_SYNTH, wave_id & 3u, freq_hz, vol, ms);
}

/* --- Persistent High Score Storage (/home/user/vibeinvaders.scores) --- */

static void make_numbered_path(char *out, int cap, const char *base, int idx, const char *ext) {
    out[0] = 0;
    str_cat(out, cap, base);
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_uint(out, cap, (unsigned)idx);
    }
    str_cat(out, cap, ext);
}

static int serialize_scores(char *buf, int cap, unsigned hi, unsigned bw) {
    buf[0] = 0;
    str_cat(buf, cap, "VIBEINVADERS_SCORES 1\n");
    str_cat(buf, cap, "HIGH ");
    str_cat_uint(buf, cap, hi);
    str_cat(buf, cap, "\n");
    str_cat(buf, cap, "WAVE ");
    str_cat_uint(buf, cap, bw);
    str_cat(buf, cap, "\n");
    return ag_slen(buf);
}

static int parse_scores_buf(const char *buf, int len, unsigned *out_hi, unsigned *out_wave) {
    int found = 0;
    int i = 0;
    while (i < len) {
        while (i < len && (buf[i] == ' ' || buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\t'))
            ++i;
        if (i + 5 < len &&
            buf[i] == 'H' && buf[i + 1] == 'I' && buf[i + 2] == 'G' &&
            buf[i + 3] == 'H' && buf[i + 4] == ' ') {
            i += 5;
            unsigned val = 0u;
            int digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10u + (unsigned)(buf[i] - '0');
                ++digits;
                ++i;
            }
            if (digits > 0 && out_hi && val > *out_hi) {
                *out_hi = val;
                ++found;
            }
        } else if (i + 5 < len &&
                   buf[i] == 'W' && buf[i + 1] == 'A' && buf[i + 2] == 'V' &&
                   buf[i + 3] == 'E' && buf[i + 4] == ' ') {
            i += 5;
            unsigned val = 0u;
            int digits = 0;
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                val = val * 10u + (unsigned)(buf[i] - '0');
                ++digits;
                ++i;
            }
            if (digits > 0 && out_wave && val > *out_wave) {
                *out_wave = val;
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
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibeinvaders", idx, ".scores");
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            parse_scores_buf(buf, (int)n, &high_score, &best_wave);
        } else if (idx > 2) {
            break;
        }
    }
}

static int save_scores(void) {
    char buf[256];
    char path[64];
    int len = serialize_scores(buf, (int)sizeof(buf), high_score, best_wave);
    for (int idx = 1; idx <= 16; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/vibeinvaders", idx, ".scores");
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) return 1;
        if (rc != -VIBE_EEXIST) return 0;
    }
    return 0;
}

static long save_screenshot_interactive(char *saved_path, int cap) {
    for (int idx = 1; idx <= 32; ++idx) {
        make_numbered_path(saved_path, cap, "/home/user/vibeinvaders", idx, ".bmp");
        long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* --- FX Spawners (Particles, Shockwave Rings, Floating Popups) --- */

static void spawn_particle(int x, int y, int vx_q4, int vy_q4, int life, unsigned col, int sz) {
    int slot = -1;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) { slot = i; break; }
    }
    if (slot < 0) slot = (int)(next_rng() % (unsigned)MAX_PARTICLES);
    particles[slot].x_q4 = x << 4;
    particles[slot].y_q4 = y << 4;
    particles[slot].vx_q4 = vx_q4;
    particles[slot].vy_q4 = vy_q4;
    particles[slot].life = life;
    particles[slot].max_life = life;
    particles[slot].color = col;
    particles[slot].size = sz;
}

static void spawn_ring(int x, int y, int max_r, int life, unsigned col) {
    int slot = 0;
    for (int i = 0; i < MAX_RINGS; ++i) {
        if (rings[i].life <= 0) { slot = i; break; }
    }
    rings[slot].x = x;
    rings[slot].y = y;
    rings[slot].r = 2;
    rings[slot].max_r = max_r;
    rings[slot].life = life;
    rings[slot].max_life = life;
    rings[slot].color = col;
}

static void spawn_popup(int x, int y, const char *text, unsigned col) {
    int slot = 0;
    int oldest = 9999;
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (popups[i].life <= 0) { slot = i; break; }
        if (popups[i].life < oldest) { oldest = popups[i].life; slot = i; }
    }
    popups[slot].x = ag_clamp(x, PLAY_X0 + 8, PLAY_X1 - 60);
    popups[slot].y = ag_clamp(y, PLAY_Y0 + 8, PLAY_Y1 - 12);
    popups[slot].life = 44;
    popups[slot].max_life = 44;
    popups[slot].color = col;
    ag_scpy(popups[slot].text, text, (int)sizeof(popups[slot].text));
}

static void spawn_explosion(int cx, int cy, unsigned col_a, unsigned col_b, int count, int speed_q4) {
    for (int i = 0; i < count; ++i) {
        int deg = (int)(next_rng() % 360u);
        int spd = (speed_q4 / 3) + (int)(next_rng() % (unsigned)ag_max(speed_q4, 8));
        int vx = (ag_cos256(deg) * spd) >> 8;
        int vy = (ag_sin256(deg) * spd) >> 8;
        int life = 14 + (int)(next_rng() % 20u);
        unsigned col = (i % 4 == 0) ? 0xffffffu : ((i & 1) ? col_a : col_b);
        int sz = (i % 3 == 0) ? 3 : 2;
        spawn_particle(cx, cy, vx, vy, life, col, sz);
    }
}

/* --- Destructible 24x16 Shield Bunkers --- */

static void init_bunkers(void) {
    static const int centers[NUM_BUNKERS] = { 128, 256, 384, 512 };
    for (int i = 0; i < NUM_BUNKERS; ++i) {
        bunkers[i].x = centers[i] - BUNKER_W / 2;
        for (int r = 0; r < BUNKER_CH; ++r) {
            bunkers[i].rows[r] = bunker_template[r];
        }
    }
}

static void repair_bunkers_partial(void) {
    for (int i = 0; i < NUM_BUNKERS; ++i) {
        for (int r = 0; r < BUNKER_CH; ++r) {
            unsigned int missing = bunker_template[r] & ~bunkers[i].rows[r];
            for (int c = 0; c < BUNKER_CW; ++c) {
                unsigned int bit = 1u << (BUNKER_CW - 1 - c);
                if ((missing & bit) && ((next_rng() % 100u) < 65u)) {
                    bunkers[i].rows[r] |= bit;
                }
            }
        }
    }
}

static inline int bunker_cell_alive(const Bunker *b, int cx, int cy) {
    if (cx < 0 || cx >= BUNKER_CW || cy < 0 || cy >= BUNKER_CH) return 0;
    return (b->rows[cy] & (1u << (BUNKER_CW - 1 - cx))) != 0u;
}

static inline void bunker_clear_cell(Bunker *b, int cx, int cy) {
    if (cx < 0 || cx >= BUNKER_CW || cy < 0 || cy >= BUNKER_CH) return;
    b->rows[cy] &= ~(1u << (BUNKER_CW - 1 - cx));
}

static int bunker_popcount(const Bunker *b) {
    int total = 0;
    for (int r = 0; r < BUNKER_CH; ++r) {
        unsigned int m = b->rows[r] & 0xFFFFFFu;
        while (m) {
            m &= (m - 1u);
            ++total;
        }
    }
    return total;
}

/* Carve an organic jagged blast crater into a bunker's 24x16 bitmask. */
static void bunker_carve_blast(Bunker *b, int cx, int cy, int radius, int dir_y) {
    int cy_off = cy + dir_y;
    for (int dy = -radius - 1; dy <= radius + 1; ++dy) {
        for (int dx = -radius - 1; dx <= radius + 1; ++dx) {
            int d2 = dx * dx + dy * dy;
            int tx = cx + dx;
            int ty = cy_off + dy;
            if (d2 <= radius * radius) {
                bunker_clear_cell(b, tx, ty);
            } else if (d2 <= (radius + 1) * (radius + 1)) {
                if ((next_rng() & 3u) != 0u) bunker_clear_cell(b, tx, ty);
            }
        }
    }
    int wx = b->x + cx * BUNKER_PX;
    int wy = BUNKER_Y + cy * BUNKER_PX;
    for (int k = 0; k < 7; ++k) {
        int vx = (int)(next_rng() % 49u) - 24;
        int vy = (dir_y * 14) + (int)(next_rng() % 33u) - 16;
        unsigned col = (k & 1) ? 0x4ade80u : 0xa3e635u;
        spawn_particle(wx, wy, vx, vy, 12 + (int)(next_rng() % 12u), col, 2);
    }
}

/* Check if a vertical projectile sweep hits any bunker cell; if so, carve crater. */
static int check_bunker_hit(int sx, int y_from, int y_to, int radius, int dir_y) {
    int step = (y_to >= y_from) ? 2 : -2;
    int y = y_from;
    for (;;) {
        if (y >= BUNKER_Y && y < BUNKER_Y + BUNKER_H) {
            int cy = (y - BUNKER_Y) / BUNKER_PX;
            for (int b = 0; b < NUM_BUNKERS; ++b) {
                if (sx >= bunkers[b].x - 2 && sx < bunkers[b].x + BUNKER_W + 2) {
                    int cx = (sx - bunkers[b].x) / BUNKER_PX;
                    if (bunker_cell_alive(&bunkers[b], cx, cy) ||
                        bunker_cell_alive(&bunkers[b], cx - 1, cy) ||
                        bunker_cell_alive(&bunkers[b], cx + 1, cy)) {
                        bunker_carve_blast(&bunkers[b], ag_clamp(cx, 0, BUNKER_CW - 1),
                                           cy, radius, dir_y);
                        return 1;
                    }
                }
            }
        }
        if (y == y_to) break;
        if (step > 0) {
            y += step;
            if (y > y_to) y = y_to;
        } else {
            y += step;
            if (y < y_to) y = y_to;
        }
    }
    return 0;
}

/* Crush bunker cells overlapping a descending alien body. */
static void alien_crush_bunkers(int ax, int ay, int aw, int ah) {
    if (ay + ah <= BUNKER_Y || ay >= BUNKER_Y + BUNKER_H) return;
    for (int b = 0; b < NUM_BUNKERS; ++b) {
        if (ax + aw <= bunkers[b].x || ax >= bunkers[b].x + BUNKER_W) continue;
        int cx0 = ag_clamp((ax - bunkers[b].x) / BUNKER_PX, 0, BUNKER_CW - 1);
        int cx1 = ag_clamp((ax + aw - 1 - bunkers[b].x) / BUNKER_PX, 0, BUNKER_CW - 1);
        int cy0 = ag_clamp((ay - BUNKER_Y) / BUNKER_PX, 0, BUNKER_CH - 1);
        int cy1 = ag_clamp((ay + ah - 1 - BUNKER_Y) / BUNKER_PX, 0, BUNKER_CH - 1);
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                bunker_clear_cell(&bunkers[b], cx, cy);
            }
        }
    }
}

/* --- Starfield Initialization & Animation --- */

static void init_starfield(void) {
    static const unsigned pal[6] = {
        0x475569u, 0x64748bu, 0x94a3b8u, 0x38bdf8u, 0xc084fcu, 0xfde68au
    };
    for (int i = 0; i < NUM_STARS; ++i) {
        int layer = i % 3;
        stars[i].x = (int)(next_rng() % (unsigned)AG_W);
        stars[i].y_q4 = (int)((PLAY_Y0 + (next_rng() % (unsigned)(PLAY_Y1 - PLAY_Y0))) << 4);
        stars[i].layer = layer;
        stars[i].speed_q4 = (layer == 0) ? 3 : ((layer == 1) ? 7 : 13);
        stars[i].color = pal[(layer * 2) + (int)(next_rng() & 1u)];
        stars[i].twinkle = (int)(next_rng() % 120u);
    }
}

static void step_starfield(void) {
    for (int i = 0; i < NUM_STARS; ++i) {
        stars[i].y_q4 += stars[i].speed_q4;
        if ((stars[i].y_q4 >> 4) >= PLAY_Y1) {
            stars[i].y_q4 = PLAY_Y0 << 4;
            stars[i].x = (int)(next_rng() % (unsigned)AG_W);
        }
        stars[i].twinkle = (stars[i].twinkle + 1) % 120;
    }
}

/* --- Scoring, Wave Setup & Entity Spawners --- */

static int alien_points(int species) {
    if (species == SPECIES_SQUID) return 30;
    if (species == SPECIES_CRAB) return 20;
    return 10;
}

static unsigned alien_color_primary(int species) {
    if (species == SPECIES_SQUID) return 0xf43f8eu; /* Electric Neon Pink-Magenta */
    if (species == SPECIES_CRAB)  return 0x22d3eeu; /* Vivid Arcade Cyan */
    return 0xf59e0bu;                               /* Blazing Solar Amber */
}

static unsigned alien_color_highlight(int species) {
    if (species == SPECIES_SQUID) return 0xffa3d1u;
    if (species == SPECIES_CRAB)  return 0xa5f3fcu;
    return 0xfde68au;
}

static void award_points(int pts, int allow_audio) {
    score += (unsigned)pts;
    if (score > high_score) {
        high_score = score;
        if (!new_high_flagged && score > 0u) {
            new_high_flagged = 1;
            set_toast("NEW HIGH SCORE!", 0xfacc15u, 90);
        }
    }
    if ((int)score >= next_extra_life) {
        if (lives < MAX_LIVES) {
            ++lives;
            spawn_popup(player_x, PLAYER_Y - 16, "+1 EXTRA LIFE!", 0x4ade80u);
            set_toast("1-UP! EXTRA CANNON AWARDED", 0x4ade80u, 100);
            play_sfx(allow_audio, 3u, 3u, 880u, 65u, 150u);
        }
        next_extra_life = (next_extra_life == 1500) ? 5000 : (next_extra_life + 5000);
    }
}

static int count_alive_aliens(void) {
    int n = 0;
    for (int i = 0; i < FORM_COUNT; ++i) {
        if (aliens[i].alive) ++n;
    }
    return n;
}

static int count_diving_aliens(void) {
    int n = 0;
    for (int i = 0; i < FORM_COUNT; ++i) {
        if (aliens[i].alive && aliens[i].state != ALIEN_FORM) ++n;
    }
    return n;
}

static void clear_projectiles(void) {
    for (int i = 0; i < MAX_PLAYER_SHOTS; ++i) pshots[i].active = 0;
    for (int i = 0; i < MAX_ALIEN_SHOTS; ++i) ashots[i].active = 0;
    for (int i = 0; i < MAX_POWERUPS; ++i) powerups[i].active = 0;
}

static void setup_wave(int w) {
    wave = w;
    if ((unsigned)wave > best_wave) best_wave = (unsigned)wave;

    int start_y = 54 + ag_min(38, (w - 1) * 7);
    form_x = (AG_W - ((FORM_COLS - 1) * COL_STEP + ALIEN_CELL_W)) / 2;
    form_y = start_y;
    form_dir = (w & 1) ? 1 : -1;
    form_anim = 0;
    march_timer = 18;
    march_steps = 0;
    march_note_idx = 0;

    for (int r = 0; r < FORM_ROWS; ++r) {
        int sp = (r == 0) ? SPECIES_SQUID : ((r <= 2) ? SPECIES_CRAB : SPECIES_OCTOPUS);
        for (int c = 0; c < FORM_COLS; ++c) {
            int idx = r * FORM_COLS + c;
            aliens[idx].alive = 1;
            aliens[idx].row = r;
            aliens[idx].col = c;
            aliens[idx].species = sp;
            aliens[idx].state = ALIEN_FORM;
            aliens[idx].x_q4 = (form_x + c * COL_STEP) << 4;
            aliens[idx].y_q4 = (form_y + r * ROW_STEP) << 4;
            aliens[idx].dive_t = 0;
            aliens[idx].dive_dir = 1;
            aliens[idx].dive_origin_x = 0;
            aliens[idx].dive_origin_y = 0;
            aliens[idx].dive_target_x = AG_W / 2;
            aliens[idx].dive_shots = 0;
            aliens[idx].hit_flash = 0;
        }
    }

    init_bunkers();
    clear_projectiles();
    ufo.active = 0;
    ufo_cooldown = ag_max(280, 520 - (w - 1) * 35);
    dive_cooldown = ag_max(65, 165 - (w - 1) * 18);
    alien_fire_cd = ag_max(18, 42 - (w - 1) * 3);
    wave_clear_ticks = 0;

    char title[32];
    title[0] = 0;
    str_cat(title, (int)sizeof(title), "WAVE ");
    str_cat_uint(title, (int)sizeof(title), (unsigned)w);
    const char *sub = (w == 1) ? "DEFEND EARTH - WATCH FOR DIVE-BOMBERS!"
                    : ((w == 2) ? "GALAGA SQUADRON ACCELERATING!"
                                : "GALACTIC ASSAULT - HOLD THE LINE!");
    set_banner(title, sub, 85);
}

static void reset_game(void) {
    score = 0u;
    new_high_flagged = 0;
    next_extra_life = 1500;
    lives = 3;
    paused = 0;
    game_over = 0;
    invasion_breach = 0;
    shots_fired = 0;
    shots_hit = 0;
    streak = 0;
    best_streak = 0;
    aliens_destroyed = 0;
    dive_kills = 0;

    player_x = AG_W / 2 - PLAYER_W / 2;
    player_tilt = 0;
    player_recoil = 0;
    player_muzzle = 0;
    player_fire_cd = 0;
    player_invuln = 60;
    player_respawn_t = 0;
    player_alive = 1;
    twin_ticks = 0;
    rapid_ticks = 0;

    move_left_ticks = 0;
    move_right_ticks = 0;
    fire_buffer_ticks = 0;
    mouse_slide_active = 0;
    mouse_marker_ticks = 0;

    shake_ticks = 0;
    shake_mag = 0;
    damage_flash = 0;
    toast_ticks = 0;

    for (int i = 0; i < MAX_PARTICLES; ++i) particles[i].life = 0;
    for (int i = 0; i < MAX_RINGS; ++i) rings[i].life = 0;
    for (int i = 0; i < MAX_POPUPS; ++i) popups[i].life = 0;

    init_starfield();
    setup_wave(1);
}

/* --- Weapon & Enemy Spawning --- */

static int spawn_player_laser(int x, int y, unsigned col) {
    int max_allowed = (rapid_ticks > 0) ? 4 : ((twin_ticks > 0) ? 4 : 2);
    int active_n = 0;
    int free_slot = -1;
    for (int i = 0; i < MAX_PLAYER_SHOTS; ++i) {
        if (pshots[i].active) ++active_n;
        else if (free_slot < 0) free_slot = i;
    }
    if (active_n >= max_allowed || free_slot < 0) return 0;
    pshots[free_slot].active = 1;
    pshots[free_slot].x = x;
    pshots[free_slot].y = y;
    pshots[free_slot].prev_y = y;
    pshots[free_slot].vy = (rapid_ticks > 0) ? -9 : -7;
    pshots[free_slot].color = col;
    return 1;
}

static int try_fire_player(int allow_audio) {
    if (!player_alive || paused || game_over || wave_clear_ticks > 0) return 0;
    if (player_fire_cd > 0) return 0;

    int fired = 0;
    if (twin_ticks > 0) {
        int f1 = spawn_player_laser(player_x + 5, PLAYER_Y + 2, 0x22d3eeu);
        int f2 = spawn_player_laser(player_x + PLAYER_W - 6, PLAYER_Y + 2, 0x22d3eeu);
        fired = f1 || f2;
    } else {
        unsigned col = (rapid_ticks > 0) ? 0xfacc15u : 0x38bdf8u;
        fired = spawn_player_laser(player_x + PLAYER_W / 2, PLAYER_Y - 2, col);
    }

    if (fired) {
        ++shots_fired;
        player_fire_cd = (rapid_ticks > 0) ? 6 : 11;
        player_recoil = 4;
        player_muzzle = 5;
        play_sfx(allow_audio, 0u, 1u, (rapid_ticks > 0) ? 1040u : 880u, 45u, 42u);
    }
    return fired;
}

static void spawn_alien_shot(int x, int y, int vx_q4, int vy_q4, int kind) {
    int slot = -1;
    for (int i = 0; i < MAX_ALIEN_SHOTS; ++i) {
        if (!ashots[i].active) { slot = i; break; }
    }
    if (slot < 0) return;
    ashots[slot].active = 1;
    ashots[slot].x_q4 = x << 4;
    ashots[slot].y_q4 = y << 4;
    ashots[slot].vx_q4 = vx_q4;
    ashots[slot].vy_q4 = vy_q4;
    ashots[slot].kind = kind;
    ashots[slot].anim = 0;
}

static void spawn_powerup(int x, int y) {
    int slot = -1;
    for (int i = 0; i < MAX_POWERUPS; ++i) {
        if (!powerups[i].active) { slot = i; break; }
    }
    if (slot < 0) return;
    powerups[slot].active = 1;
    powerups[slot].x = ag_clamp(x, PLAY_X0 + 16, PLAY_X1 - 16);
    powerups[slot].y = y;
    powerups[slot].vy = 2;
    powerups[slot].kind = (int)(next_rng() % 3u);
    powerups[slot].anim = 0;
}

static int launch_dive_bomber(int allow_audio) {
    /* Prefer Squids and Crabs from outer or exposed columns for classic Galaga feel */
    int cands[FORM_COUNT];
    int n_cands = 0;
    for (int i = 0; i < FORM_COUNT; ++i) {
        if (aliens[i].alive && aliens[i].state == ALIEN_FORM && aliens[i].row <= 2) {
            cands[n_cands++] = i;
        }
    }
    if (n_cands == 0) {
        for (int i = 0; i < FORM_COUNT; ++i) {
            if (aliens[i].alive && aliens[i].state == ALIEN_FORM) {
                cands[n_cands++] = i;
            }
        }
    }
    if (n_cands == 0) return 0;

    int pick = cands[next_rng() % (unsigned)n_cands];
    Alien *a = &aliens[pick];
    a->state = ALIEN_DIVING;
    a->dive_t = 0;
    a->dive_origin_x = a->x_q4 >> 4;
    a->dive_origin_y = a->y_q4 >> 4;
    a->dive_dir = (a->dive_origin_x < AG_W / 2) ? -1 : 1;
    a->dive_target_x = ag_clamp(player_x + PLAYER_W / 2 + ((int)(next_rng() % 61u) - 30),
                                PLAY_X0 + 20, PLAY_X1 - 20);
    a->dive_shots = 0;
    a->hit_flash = 16;

    play_sfx(allow_audio, 3u, 2u, 520u, 45u, 95u);
    return 1;
}

static void spawn_mystery_ufo(int allow_audio) {
    if (ufo.active) return;
    int from_left = (int)(next_rng() & 1u);
    ufo.active = 1;
    ufo.dir = from_left ? 1 : -1;
    ufo.x = from_left ? (PLAY_X0 - UFO_W) : PLAY_X1;
    ufo.y = UFO_Y;
    ufo.vx = (from_left ? 2 : -2);
    ufo.anim = 0;
    ufo.warble_cd = 0;
    play_sfx(allow_audio, 3u, 0u, 540u, 45u, 80u);
}

/* --- Player Hit Handling --- */

static void damage_player(int allow_audio) {
    if (!player_alive || player_invuln > 0 || game_over) return;

    int px = player_x + PLAYER_W / 2;
    int py = PLAYER_Y + PLAYER_H / 2;
    spawn_explosion(px, py, 0xef4444u, 0xfacc15u, 36, 72);
    spawn_ring(px, py, 38, 20, 0xef4444u);
    add_shake(22, 6);
    damage_flash = 18;
    streak = 0;
    twin_ticks = 0;
    rapid_ticks = 0;

    play_sfx(allow_audio, 2u, 2u, 72u, 75u, 240u);

    --lives;
    player_alive = 0;
    if (lives <= 0) {
        lives = 0;
        game_over = 1;
        if (allow_audio && score > 0u) save_scores();
    } else {
        player_respawn_t = 55;
        set_toast("SHIELD BREACH! CANNON LOST", 0xef4444u, 70);
    }
}

/* --- Core 60 FPS Simulation Step --- */

static void step_game(int allow_audio) {
    ++frame_num;
    step_starfield();

    if (toast_ticks > 0) --toast_ticks;
    if (banner_ticks > 0) --banner_ticks;
    if (shake_ticks > 0) {
        --shake_ticks;
        if (shake_ticks == 0) shake_mag = 0;
    }
    if (damage_flash > 0) --damage_flash;
    if (mouse_marker_ticks > 0) --mouse_marker_ticks;

    /* Update FX even during brief intermission / game over for buttery polish */
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life > 0) {
            particles[i].x_q4 += particles[i].vx_q4;
            particles[i].y_q4 += particles[i].vy_q4;
            particles[i].vx_q4 = (particles[i].vx_q4 * 15) >> 4;
            particles[i].vy_q4 = ((particles[i].vy_q4 * 15) >> 4) + 1;
            --particles[i].life;
        }
    }
    for (int i = 0; i < MAX_RINGS; ++i) {
        if (rings[i].life > 0) {
            --rings[i].life;
            int elapsed = rings[i].max_life - rings[i].life;
            rings[i].r = 2 + (rings[i].max_r * elapsed) / ag_max(rings[i].max_life, 1);
        }
    }
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (popups[i].life > 0) {
            --popups[i].life;
            if ((popups[i].life & 1) == 0) --popups[i].y;
        }
    }

    if (paused || game_over) return;

    /* Wave clear celebration countdown */
    if (wave_clear_ticks > 0) {
        --wave_clear_ticks;
        if (wave_clear_ticks == 0) {
            setup_wave(wave + 1);
        }
        return;
    }

    /* Power-up timers */
    if (twin_ticks > 0) --twin_ticks;
    if (rapid_ticks > 0) --rapid_ticks;
    if (player_fire_cd > 0) --player_fire_cd;
    if (player_recoil > 0) --player_recoil;
    if (player_muzzle > 0) --player_muzzle;
    if (player_invuln > 0) --player_invuln;

    /* Player respawn */
    if (!player_alive) {
        if (player_respawn_t > 0) {
            --player_respawn_t;
            if (player_respawn_t == 0) {
                player_alive = 1;
                player_x = AG_W / 2 - PLAYER_W / 2;
                player_invuln = 110;
                mouse_slide_active = 0;
                spawn_ring(player_x + PLAYER_W / 2, PLAYER_Y + PLAYER_H / 2, 26, 16, 0x38bdf8u);
            }
        }
    }

    /* 1. Player Movement (Keyboard + Click-to-Slide) */
    player_tilt = 0;
    if (player_alive) {
        int dx = 0;
        if (move_left_ticks > 0) {
            dx -= PLAYER_SPEED;
            --move_left_ticks;
            player_tilt = -2;
        } else if (move_right_ticks > 0) {
            dx += PLAYER_SPEED;
            --move_right_ticks;
            player_tilt = 2;
        } else if (mouse_slide_active) {
            int cx = player_x + PLAYER_W / 2;
            int diff = mouse_target_x - cx;
            if (ag_abs(diff) <= PLAYER_SPEED) {
                dx = diff;
                mouse_slide_active = 0;
            } else if (diff < 0) {
                dx = -PLAYER_SPEED;
                player_tilt = -2;
            } else {
                dx = PLAYER_SPEED;
                player_tilt = 2;
            }
        }
        player_x = ag_clamp(player_x + dx, PLAY_X0 + 4, PLAY_X1 - PLAYER_W - 4);

        /* Firing (Space buffer or Auto-Fire) */
        if (fire_buffer_ticks > 0) {
            if (try_fire_player(allow_audio)) fire_buffer_ticks = 0;
            else --fire_buffer_ticks;
        } else if (auto_fire) {
            (void)try_fire_player(allow_audio);
        }
    }

    /* 2. Classic 5x11 Formation Marching (Speeds up organically as ranks thin!) */
    int alive_total = count_alive_aliens();
    if (alive_total == 0) {
        int bonus = 100 * wave;
        award_points(bonus, allow_audio);
        char bmsg[32];
        bmsg[0] = 0;
        str_cat(bmsg, (int)sizeof(bmsg), "BONUS +");
        str_cat_uint(bmsg, (int)sizeof(bmsg), (unsigned)bonus);
        str_cat(bmsg, (int)sizeof(bmsg), " PTS!");
        set_banner("SECTOR CLEARED!", bmsg, 75);
        spawn_ring(AG_W / 2, 160, 120, 32, 0x22d3eeu);
        play_sfx(allow_audio, 3u, 3u, 784u, 65u, 220u);
        wave_clear_ticks = 80;
        return;
    }

    int base_max = ag_max(8, 28 - (wave - 1) * 2);
    int step_interval = 2 + (alive_total * base_max) / FORM_COUNT;
    if (alive_total == 1) step_interval = 2;

    if (march_timer > 0) {
        --march_timer;
    } else {
        march_timer = step_interval;
        form_anim ^= 1;
        ++march_steps;

        int step_px = (alive_total <= 6) ? 9 : ((alive_total <= 18) ? 7 : 6);
        int min_x = AG_W, max_x = 0, form_alive = 0;
        for (int i = 0; i < FORM_COUNT; ++i) {
            if (aliens[i].alive && aliens[i].state == ALIEN_FORM) {
                int ax = form_x + aliens[i].col * COL_STEP;
                if (ax < min_x) min_x = ax;
                if (ax + ALIEN_CELL_W > max_x) max_x = ax + ALIEN_CELL_W;
                ++form_alive;
            }
        }

        if (form_alive > 0) {
            int hit_edge = (form_dir > 0 && max_x + step_px >= PLAY_X1 - 6) ||
                           (form_dir < 0 && min_x - step_px <= PLAY_X0 + 6);
            if (hit_edge) {
                form_dir = -form_dir;
                form_y += (wave >= 3) ? 14 : 12;
            } else {
                form_x += form_dir * step_px;
            }
        }

        /* Sync formation aliens, crush bunkers if low, check invasion breach */
        for (int i = 0; i < FORM_COUNT; ++i) {
            if (aliens[i].alive && aliens[i].state == ALIEN_FORM) {
                int ax = form_x + aliens[i].col * COL_STEP;
                int ay = form_y + aliens[i].row * ROW_STEP;
                aliens[i].x_q4 = ax << 4;
                aliens[i].y_q4 = ay << 4;
                alien_crush_bunkers(ax, ay, ALIEN_CELL_W, ALIEN_CELL_H);
                if (ay + ALIEN_CELL_H >= PLAYER_Y - 2) {
                    invasion_breach = 1;
                    lives = 0;
                    player_alive = 0;
                    game_over = 1;
                    add_shake(28, 7);
                    damage_flash = 24;
                    set_toast("ALIENS BREACHED EARTH DEFENSE LINE!", 0xef4444u, 140);
                    play_sfx(allow_audio, 2u, 2u, 65u, 80u, 320u);
                    if (allow_audio && score > 0u) save_scores();
                    return;
                }
            }
        }

        /* Iconic 4-note Space Invaders bass thump synced to march tempo */
        play_sfx(allow_audio, 1u, 1u, march_notes[march_note_idx], 38u, 48u);
        march_note_idx = (march_note_idx + 1) & 3;
    }

    /* 3. Galaga-Style Swooping Dive-Bombers */
    int max_divers = ag_min(4, 1 + (wave / 2));
    if (alive_total <= 4) max_divers = ag_min(max_divers, 2);
    if (dive_cooldown > 0) {
        --dive_cooldown;
    } else if (count_diving_aliens() < max_divers && alive_total >= 2) {
        if (launch_dive_bomber(allow_audio)) {
            int span = ag_max(45, 130 - wave * 12);
            dive_cooldown = span + (int)(next_rng() % 70u);
        }
    }

    for (int i = 0; i < FORM_COUNT; ++i) {
        Alien *a = &aliens[i];
        if (!a->alive) continue;
        if (a->hit_flash > 0) --a->hit_flash;

        if (a->state == ALIEN_DIVING) {
            ++a->dive_t;
            if (a->dive_t < 16) {
                /* Telegraph shimmer in place before launching loop */
                int jitter = ((a->dive_t & 2) ? 1 : -1) << 4;
                a->x_q4 = (a->dive_origin_x << 4) + jitter;
                a->y_q4 = a->dive_origin_y << 4;
            } else if (a->dive_t < 46) {
                /* Phase 1: Iconic Galaga 180-deg loop-out arc */
                int deg = (a->dive_t - 16) * 6; /* 0..180 deg */
                int ox = (a->dive_dir * (256 - ag_cos256(deg)) * 32) / 256;
                int oy = -(ag_sin256(deg) * 26) / 256;
                a->x_q4 = ag_clamp(a->dive_origin_x + ox, PLAY_X0 + 4, PLAY_X1 - ALIEN_CELL_W - 4) << 4;
                a->y_q4 = ag_clamp(a->dive_origin_y + oy, PLAY_Y0 + 2, PLAY_Y1 - 20) << 4;
                if ((a->dive_t & 3) == 0) {
                    spawn_particle((a->x_q4 >> 4) + ALIEN_CELL_W / 2,
                                   (a->y_q4 >> 4) + ALIEN_CELL_H / 2,
                                   0, 0, 10, alien_color_highlight(a->species), 2);
                }
            } else {
                /* Phase 2: Curved swoop dive toward player with sine weave */
                int dy_q4 = 38 + ag_min(24, wave * 3);
                int cur_x = a->x_q4 >> 4;
                int target_x = a->dive_target_x + ((ag_sin256(a->dive_t * 7) * 34) / 256);
                int steer_q4 = ag_clamp((target_x - cur_x) * 2, -46, 46);
                a->x_q4 += steer_q4;
                a->y_q4 += dy_q4;

                int ax = a->x_q4 >> 4;
                int ay = a->y_q4 >> 4;
                if (ax < PLAY_X0 + 4) a->x_q4 = (PLAY_X0 + 4) << 4;
                if (ax > PLAY_X1 - ALIEN_CELL_W - 4) a->x_q4 = (PLAY_X1 - ALIEN_CELL_W - 4) << 4;

                /* Glowing dive trail */
                if ((a->dive_t & 2) == 0) {
                    spawn_particle(ax + ALIEN_CELL_W / 2, ay + 2, 0, -6, 11,
                                   alien_color_primary(a->species), 2);
                }

                /* Aimed Galaga plasma shots during dive */
                if ((a->dive_t == 66 && !(a->dive_shots & 1)) ||
                    (wave >= 2 && a->dive_t == 94 && !(a->dive_shots & 2))) {
                    a->dive_shots |= (a->dive_t == 66) ? 1 : 2;
                    int aim_dx = (player_x + PLAYER_W / 2) - (ax + ALIEN_CELL_W / 2);
                    int vx_q4 = ag_clamp(aim_dx / 7, -24, 24);
                    spawn_alien_shot(ax + ALIEN_CELL_W / 2, ay + ALIEN_CELL_H,
                                     vx_q4, 58 + ag_min(20, wave * 3), SHOT_PLASMA);
                }

                /* Crush bunkers if diving alien clips them */
                alien_crush_bunkers(ax, ay, ALIEN_CELL_W, ALIEN_CELL_H);

                /* Direct collision with player cannon */
                if (player_alive && player_invuln == 0 &&
                    ax + ALIEN_CELL_W - 3 > player_x + 4 && ax + 3 < player_x + PLAYER_W - 4 &&
                    ay + ALIEN_CELL_H - 2 > PLAYER_Y + 3 && ay + 2 < PLAYER_Y + PLAYER_H - 2) {
                    a->alive = 0;
                    spawn_explosion(ax + ALIEN_CELL_W / 2, ay + ALIEN_CELL_H / 2,
                                    alien_color_primary(a->species), 0xffffffu, 22, 56);
                    damage_player(allow_audio);
                    continue;
                }

                /* Wrap to top and glide back to formation slot */
                if (ay > PLAY_Y1 + 12) {
                    a->y_q4 = (PLAY_Y0 - ALIEN_CELL_H) << 4;
                    a->state = ALIEN_RETURNING;
                }
            }
        } else if (a->state == ALIEN_RETURNING) {
            int slot_x = (form_x + a->col * COL_STEP) << 4;
            int slot_y = (form_y + a->row * ROW_STEP) << 4;
            int dx = slot_x - a->x_q4;
            int dy = slot_y - a->y_q4;
            int spd = 56;
            if (ag_abs(dx) <= spd && ag_abs(dy) <= spd) {
                a->x_q4 = slot_x;
                a->y_q4 = slot_y;
                a->state = ALIEN_FORM;
            } else {
                a->x_q4 += ag_clamp(dx, -spd, spd);
                a->y_q4 += ag_clamp(dy, -spd, spd);
            }
        }
    }

    /* 4. Formation Alien Firing (bottom-most living alien in chosen column) */
    int max_ashots = ag_min(MAX_ALIEN_SHOTS - 2, 3 + (wave / 2));
    int cur_ashots = 0;
    for (int i = 0; i < MAX_ALIEN_SHOTS; ++i) {
        if (ashots[i].active) ++cur_ashots;
    }
    if (alien_fire_cd > 0) {
        --alien_fire_cd;
    } else if (cur_ashots < max_ashots) {
        /* Find bottom-most alive formation alien in each column */
        int shooters[FORM_COLS];
        int n_shooters = 0;
        int best_aim = -1;
        int best_dist = 9999;
        for (int c = 0; c < FORM_COLS; ++c) {
            for (int r = FORM_ROWS - 1; r >= 0; --r) {
                int idx = r * FORM_COLS + c;
                if (aliens[idx].alive && aliens[idx].state == ALIEN_FORM) {
                    shooters[n_shooters++] = idx;
                    int dist = ag_abs((aliens[idx].x_q4 >> 4) + ALIEN_CELL_W / 2 -
                                      (player_x + PLAYER_W / 2));
                    if (dist < best_dist) { best_dist = dist; best_aim = idx; }
                    break;
                }
            }
        }
        if (n_shooters > 0) {
            int use_aimed = ((next_rng() % 100u) < 42u) && (best_aim >= 0);
            int idx = use_aimed ? best_aim : shooters[next_rng() % (unsigned)n_shooters];
            int sx = (aliens[idx].x_q4 >> 4) + ALIEN_CELL_W / 2;
            int sy = (aliens[idx].y_q4 >> 4) + ALIEN_CELL_H;
            int kind = use_aimed ? SHOT_PLUNGER : SHOT_ZIGZAG;
            int vy_q4 = (kind == SHOT_PLUNGER ? 54 : 46) + ag_min(24, (wave - 1) * 4);
            spawn_alien_shot(sx, sy, 0, vy_q4, kind);
        }
        int base_cd = ag_max(16, 46 - (wave - 1) * 4);
        alien_fire_cd = base_cd + (int)(next_rng() % 24u);
    }

    /* 5. Crimson Mystery UFO */
    if (!ufo.active) {
        if (ufo_cooldown > 0) --ufo_cooldown;
        else if (alive_total >= 5) {
            spawn_mystery_ufo(allow_audio);
            ufo_cooldown = ag_max(420, 740 - (wave - 1) * 40) + (int)(next_rng() % 200u);
        }
    } else {
        ufo.x += ufo.vx;
        ++ufo.anim;
        if (ufo.warble_cd > 0) {
            --ufo.warble_cd;
        } else {
            ufo.warble_cd = 14;
            play_sfx(allow_audio, 3u, 0u, (ufo.anim & 16) ? 620u : 460u, 32u, 65u);
        }
        if ((ufo.dir > 0 && ufo.x > PLAY_X1 + 8) || (ufo.dir < 0 && ufo.x + UFO_W < PLAY_X0 - 8)) {
            ufo.active = 0;
        }
    }

    /* 6. Update Player Lasers & Collisions */
    for (int s = 0; s < MAX_PLAYER_SHOTS; ++s) {
        if (!pshots[s].active) continue;
        pshots[s].prev_y = pshots[s].y;
        pshots[s].y += pshots[s].vy;

        /* Off top of playfield */
        if (pshots[s].y < PLAY_Y0) {
            pshots[s].active = 0;
            streak = 0;
            spawn_explosion(pshots[s].x, PLAY_Y0 + 2, 0x38bdf8u, 0xffffffu, 5, 22);
            continue;
        }

        /* Hit Shield Bunker from underneath (pixel-accurate erosion!) */
        if (check_bunker_hit(pshots[s].x, pshots[s].prev_y, pshots[s].y, 2, -1)) {
            pshots[s].active = 0;
            play_sfx(allow_audio, 2u, 2u, 220u, 25u, 30u);
            continue;
        }

        /* Intercept incoming Alien Plasma Bolts in mid-air! */
        int intercepted = 0;
        for (int a = 0; a < MAX_ALIEN_SHOTS; ++a) {
            if (!ashots[a].active) continue;
            int ax = ashots[a].x_q4 >> 4;
            int ay = ashots[a].y_q4 >> 4;
            if (ag_abs(pshots[s].x - ax) <= 5 &&
                ay >= pshots[s].y - 6 && ay <= pshots[s].prev_y + 6) {
                ashots[a].active = 0;
                pshots[s].active = 0;
                award_points(5, allow_audio);
                spawn_explosion(ax, ay, 0xffffffu, 0xfacc15u, 10, 34);
                spawn_popup(ax - 8, ay - 6, "+5", 0xfef08au);
                play_sfx(allow_audio, 2u, 3u, 640u, 35u, 45u);
                intercepted = 1;
                break;
            }
        }
        if (intercepted) continue;

        /* Hit Crimson Mystery UFO */
        if (ufo.active &&
            pshots[s].x >= ufo.x - 2 && pshots[s].x <= ufo.x + UFO_W + 2 &&
            pshots[s].y <= ufo.y + UFO_H && pshots[s].prev_y >= ufo.y) {
            pshots[s].active = 0;
            ufo.active = 0;
            ++shots_hit;
            ++streak;
            if (streak > best_streak) best_streak = streak;

            int bonus = ufo_score_table[shots_fired % 15];
            award_points(bonus, allow_audio);
            int ux = ufo.x + UFO_W / 2;
            int uy = ufo.y + UFO_H / 2;
            spawn_explosion(ux, uy, 0xef4444u, 0xfacc15u, 34, 68);
            spawn_ring(ux, uy, 34, 18, 0xf43f5eu);
            add_shake(12, 4);

            char ptxt[20];
            ptxt[0] = '+'; ptxt[1] = 0;
            str_cat_uint(ptxt, (int)sizeof(ptxt), (unsigned)bonus);
            str_cat(ptxt, (int)sizeof(ptxt), " UFO!");
            spawn_popup(ux - 20, uy - 6, ptxt, 0xfacc15u);
            spawn_powerup(ux, uy + 4);
            play_sfx(allow_audio, 2u, 3u, 320u, 70u, 175u);
            continue;
        }

        /* Hit Aliens (Formation, Diving, or Returning) */
        for (int i = 0; i < FORM_COUNT; ++i) {
            Alien *al = &aliens[i];
            if (!al->alive) continue;
            int ax = al->x_q4 >> 4;
            int ay = al->y_q4 >> 4;
            if (pshots[s].x >= ax - 1 && pshots[s].x <= ax + ALIEN_CELL_W + 1 &&
                pshots[s].y <= ay + ALIEN_CELL_H && pshots[s].prev_y >= ay - 2) {
                al->alive = 0;
                pshots[s].active = 0;
                ++shots_hit;
                ++aliens_destroyed;
                ++streak;
                if (streak > best_streak) best_streak = streak;

                int diving = (al->state != ALIEN_FORM);
                int pts = alien_points(al->species) * (diving ? 2 : 1);
                award_points(pts, allow_audio);

                int cx = ax + ALIEN_CELL_W / 2;
                int cy = ay + ALIEN_CELL_H / 2;
                unsigned ca = alien_color_primary(al->species);
                unsigned cb = alien_color_highlight(al->species);
                spawn_explosion(cx, cy, ca, cb, diving ? 26 : 18, diving ? 58 : 44);
                spawn_ring(cx, cy, diving ? 26 : 18, 13, ca);
                if (diving) {
                    add_shake(7, 3);
                    ++dive_kills;
                    if ((dive_kills % 6) == 0) spawn_powerup(cx, cy);
                } else {
                    add_shake(3, 1);
                }

                char ptxt[20];
                ptxt[0] = '+'; ptxt[1] = 0;
                str_cat_uint(ptxt, (int)sizeof(ptxt), (unsigned)pts);
                if (diving) str_cat(ptxt, (int)sizeof(ptxt), " DIVE!");
                spawn_popup(cx - (diving ? 22 : 10), cy - 6, ptxt, diving ? 0xfacc15u : cb);
                play_sfx(allow_audio, 2u, 2u, diving ? 240u : 155u, 55u, diving ? 115u : 85u);
                break;
            }
        }
    }

    /* 7. Update Alien Plasma Bolts & Collisions */
    for (int a = 0; a < MAX_ALIEN_SHOTS; ++a) {
        if (!ashots[a].active) continue;
        int prev_y = ashots[a].y_q4 >> 4;
        ashots[a].x_q4 += ashots[a].vx_q4;
        ashots[a].y_q4 += ashots[a].vy_q4;
        ++ashots[a].anim;

        int sx = ashots[a].x_q4 >> 4;
        int sy = ashots[a].y_q4 >> 4;

        if (sx < PLAY_X0 || sx > PLAY_X1 || sy >= GROUND_Y) {
            ashots[a].active = 0;
            if (sy >= GROUND_Y) {
                spawn_explosion(sx, GROUND_Y - 2, 0x22c55eu, 0xf59e0bu, 6, 24);
            }
            continue;
        }

        /* Hit Shield Bunker from above (pixel-accurate erosion!) */
        int radius = (ashots[a].kind == SHOT_PLASMA) ? 3 : 2;
        if (check_bunker_hit(sx, prev_y, sy + 4, radius, 1)) {
            ashots[a].active = 0;
            add_shake(3, 1);
            play_sfx(allow_audio, 2u, 2u, 190u, 28u, 35u);
            continue;
        }

        /* Hit Player Cannon */
        if (player_alive && player_invuln == 0 &&
            sx >= player_x + 4 && sx <= player_x + PLAYER_W - 4 &&
            sy + 6 >= PLAYER_Y + 3 && prev_y <= PLAYER_Y + PLAYER_H - 2) {
            ashots[a].active = 0;
            damage_player(allow_audio);
        }
    }

    /* 8. Update Power-Up Capsules */
    for (int p = 0; p < MAX_POWERUPS; ++p) {
        if (!powerups[p].active) continue;
        powerups[p].y += powerups[p].vy;
        ++powerups[p].anim;
        if (powerups[p].y >= GROUND_Y - 4) {
            powerups[p].active = 0;
            continue;
        }
        if (player_alive &&
            powerups[p].x + 8 >= player_x && powerups[p].x - 8 <= player_x + PLAYER_W &&
            powerups[p].y + 6 >= PLAYER_Y && powerups[p].y - 6 <= PLAYER_Y + PLAYER_H) {
            int kind = powerups[p].kind;
            powerups[p].active = 0;
            award_points(50, allow_audio);
            spawn_ring(player_x + PLAYER_W / 2, PLAYER_Y + PLAYER_H / 2, 30, 16, 0x22d3eeu);
            play_sfx(allow_audio, 3u, 3u, 988u, 60u, 140u);
            if (kind == PWR_TWIN) {
                twin_ticks = 540;
                spawn_popup(player_x - 8, PLAYER_Y - 14, "TWIN LASER!", 0x22d3eeu);
                set_toast("POWER-UP: TWIN LASER CANNONS!", 0x22d3eeu, 90);
            } else if (kind == PWR_RAPID) {
                rapid_ticks = 540;
                spawn_popup(player_x - 8, PLAYER_Y - 14, "RAPID FIRE!", 0xfacc15u);
                set_toast("POWER-UP: TURBO RAPID FIRE!", 0xfacc15u, 90);
            } else {
                repair_bunkers_partial();
                spawn_popup(player_x - 10, PLAYER_Y - 14, "SHIELD REPAIR!", 0x4ade80u);
                set_toast("POWER-UP: SHIELD BUNKERS REPAIRED!", 0x4ade80u, 90);
            }
        }
    }
}

/* --- Rendering Primitives & Custom Pixel-Art Sprites --- */

static void draw_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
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

static void draw_backdrop(int sx, int sy) {
    /* Deep cosmic midnight gradient with faint violet-indigo horizon glow */
    for (int y = 0; y < AG_H; ++y) {
        unsigned col;
        if (y < 210) {
            int t = (y * 255) / 210;
            col = ag_blend(0x040712u, 0x091024u, t);
        } else {
            int t = ((y - 210) * 255) / (AG_H - 210);
            col = ag_blend(0x091024u, 0x121936u, t);
        }
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = col;
    }

    /* Subtle distant cosmic nebula clouds */
    draw_circle_a(140 + sx / 2, 130 + sy / 2, 95, 0x1e1b4bu, 34);
    draw_circle_a(510 + sx / 2, 175 + sy / 2, 110, 0x0e2a47u, 32);

    /* 3-layer twinkling parallax starfield */
    for (int i = 0; i < NUM_STARS; ++i) {
        int x = stars[i].x + (sx * (stars[i].layer + 1)) / 4;
        int y = (stars[i].y_q4 >> 4) + (sy * (stars[i].layer + 1)) / 4;
        if (y < PLAY_Y0 || y >= PLAY_Y1) continue;
        int dim = (stars[i].twinkle > 105) ? 90 : (stars[i].layer == 0 ? 130 : 255);
        if (stars[i].layer == 2) {
            ag_px_a(x, y, stars[i].color, dim);
            ag_px_a(x + 1, y, stars[i].color, dim >> 1);
            ag_px_a(x, y + 1, stars[i].color, dim >> 1);
        } else {
            ag_px_a(x, y, stars[i].color, dim);
        }
    }

    /* Classic Space Invaders glowing emerald defense horizon line */
    ag_rect_a(PLAY_X0, GROUND_Y - 1 + sy, PLAY_X1 - PLAY_X0, 3, 0x15803du, 95);
    ag_rect(PLAY_X0, GROUND_Y + sy, PLAY_X1 - PLAY_X0, 1, 0x22c55eu);

    /* Subtle click-slide target reticle chevron on ground line */
    if (mouse_marker_ticks > 0 && player_alive) {
        int mx = mouse_target_x + sx;
        ag_rect(mx - 4, GROUND_Y - 2 + sy, 9, 2, 0x38bdf8u);
        ag_rect(mx - 1, GROUND_Y - 4 + sy, 3, 2, 0xffffffu);
    }
}

static void draw_alien_sprite(int x, int y, int species, int anim, int diving, int flash) {
    unsigned main_col = flash ? 0xffffffu : alien_color_primary(species);
    unsigned hi_col   = flash ? 0xfef08au : alien_color_highlight(species);
    unsigned eye_col  = (species == SPECIES_SQUID) ? 0x22d3eeu
                      : ((species == SPECIES_CRAB) ? 0xfacc15u : 0xff3b5cu);

    if (diving) {
        draw_circle_a(x + ALIEN_CELL_W / 2, y + ALIEN_CELL_H / 2, 14, main_col, 48);
    }

    if (species == SPECIES_SQUID) {
        int ox = x + 4; /* Center 16px sprite in 24px cell */
        for (int r = 0; r < 8; ++r) {
            unsigned mask = spr_squid[anim & 1][r];
            for (int c = 0; c < 8; ++c) {
                if (mask & (1u << (7 - c))) {
                    unsigned col = (r <= 1) ? hi_col : main_col;
                    ag_rect(ox + c * 2, y + r * 2, 2, 2, col);
                }
            }
        }
        /* Glowing twin eyes in row 3 gaps */
        ag_rect(ox + 2 * 2, y + 3 * 2, 2, 2, eye_col);
        ag_rect(ox + 5 * 2, y + 3 * 2, 2, 2, eye_col);
    } else if (species == SPECIES_CRAB) {
        int ox = x + 1; /* Center 22px sprite in 24px cell */
        for (int r = 0; r < 8; ++r) {
            unsigned mask = spr_crab[anim & 1][r];
            for (int c = 0; c < 11; ++c) {
                if (mask & (1u << (10 - c))) {
                    unsigned col = (r <= 2) ? hi_col : main_col;
                    ag_rect(ox + c * 2, y + r * 2, 2, 2, col);
                }
            }
        }
        ag_rect(ox + 3 * 2, y + 3 * 2, 2, 2, eye_col);
        ag_rect(ox + 7 * 2, y + 3 * 2, 2, 2, eye_col);
    } else {
        for (int r = 0; r < 8; ++r) {
            unsigned mask = spr_octopus[anim & 1][r];
            for (int c = 0; c < 12; ++c) {
                if (mask & (1u << (11 - c))) {
                    unsigned col = (r <= 1) ? hi_col : main_col;
                    ag_rect(x + c * 2, y + r * 2, 2, 2, col);
                }
            }
        }
        ag_rect(x + 3 * 2, y + 3 * 2, 4, 2, eye_col);
        ag_rect(x + 7 * 2, y + 3 * 2, 4, 2, eye_col);
    }
}

static void draw_mystery_ufo(int sx, int sy) {
    if (!ufo.active) return;
    int x = ufo.x + sx;
    int y = ufo.y + sy;

    /* Crimson saucer aura */
    draw_circle_a(x + UFO_W / 2, y + UFO_H / 2, 20, 0xdc2626u, 52);

    for (int r = 0; r < 7; ++r) {
        unsigned mask = spr_ufo[r];
        for (int c = 0; c < 16; ++c) {
            if (mask & (1u << (15 - c))) {
                unsigned col = (r == 0) ? 0xff99aau : ((r <= 2) ? 0xf43f5eu : 0xdc2626u);
                if (r == 4) col = 0xef4444u;
                ag_rect(x + c * 2, y + r * 2, 2, 2, col);
            }
        }
    }

    /* Animated chasing golden-cyan dome lights in the 4 saucer portholes */
    static const int light_cols[4] = { 3, 6, 9, 12 };
    int phase = (ufo.anim / 4) & 3;
    for (int k = 0; k < 4; ++k) {
        unsigned lcol = (k == phase) ? 0xffffffu
                      : (((k + 1) & 3) == phase ? 0xfacc15u : 0x38bdf8u);
        ag_rect(x + light_cols[k] * 2, y + 3 * 2, 2, 2, lcol);
    }
}

static void draw_bunkers(int sx, int sy) {
    for (int i = 0; i < NUM_BUNKERS; ++i) {
        const Bunker *b = &bunkers[i];
        int bx = b->x + sx;
        int by = BUNKER_Y + sy;
        for (int r = 0; r < BUNKER_CH; ++r) {
            unsigned int row_mask = b->rows[r];
            if (row_mask == 0u) continue;
            for (int c = 0; c < BUNKER_CW; ++c) {
                unsigned int bit = 1u << (BUNKER_CW - 1 - c);
                if (!(row_mask & bit)) continue;

                /* Shade intact armor vs top bevel vs battle-scarred crater rim */
                int up_alive = bunker_cell_alive(b, c, r - 1);
                int dn_alive = bunker_cell_alive(b, c, r + 1);
                int lf_alive = bunker_cell_alive(b, c - 1, r);
                int rt_alive = bunker_cell_alive(b, c + 1, r);

                int near_scar = 0;
                if (r > 0 && !up_alive && (bunker_template[r - 1] & bit)) near_scar = 1;
                if (r + 1 < BUNKER_CH && !dn_alive && (bunker_template[r + 1] & bit)) near_scar = 1;
                if (c > 0 && !lf_alive && (bunker_template[r] & (bit << 1))) near_scar = 1;
                if (c + 1 < BUNKER_CW && !rt_alive && (bunker_template[r] & (bit >> 1))) near_scar = 1;

                unsigned col;
                if (near_scar) {
                    col = 0xa3e635u; /* Singed bright lime crater rim */
                } else if (!up_alive) {
                    col = 0x86efacu; /* Crisp top highlight bevel */
                } else if (r & 1) {
                    col = 0x16a34au; /* Armored horizontal rib */
                } else {
                    col = 0x22c55eu; /* Classic neon emerald armor */
                }
                ag_rect(bx + c * BUNKER_PX, by + r * BUNKER_PX, BUNKER_PX, BUNKER_PX, col);
            }
        }
    }
}

static void draw_player_cannon(int sx, int sy) {
    if (!player_alive) return;
    if (player_invuln > 0 && ((player_invuln / 4) & 1)) return;

    int x = player_x + sx;
    int y = PLAYER_Y + sy + (player_recoil > 0 ? 2 : 0);

    /* Subtle under-hull plasma glow */
    unsigned aura = (twin_ticks > 0) ? 0x22d3eeu : ((rapid_ticks > 0) ? 0xfacc15u : 0x38bdf8u);
    draw_circle_a(x + PLAYER_W / 2, y + PLAYER_H / 2 + 2, 16, aura, 34);

    /* Main starfighter / laser cannon silhouette */
    for (int r = 0; r < 9; ++r) {
        unsigned mask = spr_player[r];
        for (int c = 0; c < 15; ++c) {
            if (mask & (1u << (14 - c))) {
                unsigned col = 0xe2e8f0u; /* Titanium hull */
                if (r <= 1) col = aura;
                else if (r == 2 || r == 3) col = 0xf8fafcu;
                else if (r >= 6 && (c <= 2 || c >= 12)) col = 0x38bdf8u;
                else if (r == 8) col = 0x94a3b8u;
                ag_rect(x + c * 2, y + r * 2, 2, 2, col);
            }
        }
    }

    /* Glowing cyan cockpit canopy */
    ag_rect(x + 6 * 2 + player_tilt / 2, y + 3 * 2, 6, 4, 0x0284c7u);
    ag_rect(x + 7 * 2 + player_tilt / 2, y + 3 * 2, 2, 2, 0xe0f2feu);

    /* Twin wingtip cannon emitters (glow cyan when Twin-Laser active) */
    unsigned pod_col = (twin_ticks > 0) ? 0x22d3eeu : ((rapid_ticks > 0) ? 0xfacc15u : 0xf43f5eu);
    ag_rect(x + 2 * 2, y + 4 * 2, 2, 4, pod_col);
    ag_rect(x + 12 * 2, y + 4 * 2, 2, 4, pod_col);

    /* Animated twin thruster exhaust flames */
    int flen = 3 + ((frame_num >> 1) & 3);
    ag_rect(x + 4 * 2, y + 18, 4, flen, 0x38bdf8u);
    ag_rect(x + 9 * 2, y + 18, 4, flen, 0x38bdf8u);
    ag_rect(x + 4 * 2 + 1, y + 18, 2, ag_max(1, flen - 2), 0xffffffu);
    ag_rect(x + 9 * 2 + 1, y + 18, 2, ag_max(1, flen - 2), 0xffffffu);

    /* Crisp muzzle flash */
    if (player_muzzle > 0) {
        if (twin_ticks > 0) {
            draw_circle_a(x + 5, y + 1, 5, 0x22d3eeu, 140);
            draw_circle_a(x + PLAYER_W - 6, y + 1, 5, 0x22d3eeu, 140);
        } else {
            draw_circle_a(x + PLAYER_W / 2, y - 2, 6, aura, 150);
            ag_rect(x + PLAYER_W / 2 - 1, y - 4, 3, 4, 0xffffffu);
        }
    }
}

static void draw_projectiles(int sx, int sy) {
    /* Player neon laser bolts */
    for (int i = 0; i < MAX_PLAYER_SHOTS; ++i) {
        if (!pshots[i].active) continue;
        int x = pshots[i].x + sx;
        int y = pshots[i].y + sy;
        ag_rect_a(x - 2, y - 2, 5, 13, pshots[i].color, 85);
        ag_rect(x - 1, y, 3, 10, pshots[i].color);
        ag_rect(x, y, 1, 9, 0xffffffu);
    }

    /* Alien plasma / lightning / plunger bolts */
    for (int i = 0; i < MAX_ALIEN_SHOTS; ++i) {
        if (!ashots[i].active) continue;
        int x = (ashots[i].x_q4 >> 4) + sx;
        int y = (ashots[i].y_q4 >> 4) + sy;
        int ph = (ashots[i].anim / 3) & 3;
        if (ashots[i].kind == SHOT_ZIGZAG) {
            /* Classic zig-zag lightning bolt */
            int zig = (ph & 1) ? 2 : -2;
            ag_line(x - zig, y, x + zig, y + 3, 0xf59e0bu);
            ag_line(x + zig, y + 3, x - zig, y + 6, 0xfef08au);
            ag_line(x - zig, y + 6, x + zig, y + 9, 0xf59e0bu);
            ag_px(x, y + 4, 0xffffffu);
        } else if (ashots[i].kind == SHOT_PLUNGER) {
            /* Classic magenta T-plunger bolt */
            int bar_y = y + (ph * 2);
            ag_rect(x - 1, y, 3, 9, 0xf43f8eu);
            ag_rect(x - 3, bar_y, 7, 2, 0xffa3d1u);
            ag_rect(x, y + 1, 1, 7, 0xffffffu);
        } else {
            /* Glowing Galaga dive plasma orb */
            draw_circle_a(x, y + 3, 6, 0xef4444u, 90);
            ag_fill_circle(x, y + 3, 3, (ph & 1) ? 0xfacc15u : 0xef4444u);
            ag_rect(x - 1, y + 2, 2, 2, 0xffffffu);
        }
    }

    /* Power-up capsules */
    for (int i = 0; i < MAX_POWERUPS; ++i) {
        if (!powerups[i].active) continue;
        int x = powerups[i].x + sx;
        int y = powerups[i].y + sy;
        unsigned col = (powerups[i].kind == PWR_TWIN) ? 0x22d3eeu
                     : ((powerups[i].kind == PWR_RAPID) ? 0xfacc15u : 0x4ade80u);
        const char *tag = (powerups[i].kind == PWR_TWIN) ? "T"
                        : ((powerups[i].kind == PWR_RAPID) ? "R" : "S");
        draw_circle_a(x, y, 10, col, 65);
        ag_panel(x - 7, y - 6, 15, 12, 0x0f172au, col);
        ag_text(x - 2, y - 3, tag, 0xffffffu);
    }
}

static void draw_effects(int sx, int sy) {
    /* Expanding shockwave rings */
    for (int i = 0; i < MAX_RINGS; ++i) {
        if (rings[i].life > 0) {
            ag_circle(rings[i].x + sx, rings[i].y + sy, rings[i].r, rings[i].color);
        }
    }

    /* Explosion sparks & debris */
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (particles[i].life <= 0) continue;
        int x = (particles[i].x_q4 >> 4) + sx;
        int y = (particles[i].y_q4 >> 4) + sy;
        int a = (particles[i].life * 255) / ag_max(particles[i].max_life, 1);
        ag_rect_a(x, y, particles[i].size, particles[i].size, particles[i].color, a);
    }

    /* Floating score popups */
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (popups[i].life <= 0) continue;
        ag_text(popups[i].x + sx + 1, popups[i].y + sy + 1, popups[i].text, 0x040712u);
        ag_text(popups[i].x + sx, popups[i].y + sy, popups[i].text, popups[i].color);
    }

    /* Red hit vignette flash on player damage */
    if (damage_flash > 0) {
        int alpha = ag_min(140, damage_flash * 7);
        ag_rect_a(0, PLAY_Y0, AG_W, 8, 0xef4444u, alpha);
        ag_rect_a(0, PLAY_Y1 - 8, AG_W, 8, 0xef4444u, alpha);
        ag_rect_a(0, PLAY_Y0, 8, PLAY_Y1 - PLAY_Y0, 0xef4444u, alpha);
        ag_rect_a(AG_W - 8, PLAY_Y0, 8, PLAY_Y1 - PLAY_Y0, 0xef4444u, alpha);
    }
}

static void draw_mini_ship_icon(int x, int y) {
    ag_rect(x + 4, y, 2, 2, 0x22d3eeu);
    ag_rect(x + 3, y + 2, 4, 2, 0xe2e8f0u);
    ag_rect(x + 1, y + 4, 8, 3, 0xe2e8f0u);
    ag_rect(x, y + 6, 10, 2, 0x38bdf8u);
}

static void draw_hud_and_overlays(void) {
    /* 1. Top Arcade HUD Bar (y = 0..25) */
    ag_rect_a(0, 0, AG_W, 25, 0x070b16u, 228);
    ag_rect(0, 25, AG_W, 1, 0x22d3eeu);

    ag_rect(6, 5, 4, 15, 0x22d3eeu);
    ag_text(14, 9, "VIBEINVADERS", 0xf8fafcu);

    /* SCORE 000000 */
    char num[16];
    char buf[40];
    format_padded_uint(num, score, 6);
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "SCORE ");
    str_cat(buf, (int)sizeof(buf), num);
    ag_text(102, 9, buf, 0x38bdf8u);

    /* HI 000000 */
    format_padded_uint(num, high_score, 6);
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "HI ");
    str_cat(buf, (int)sizeof(buf), num);
    unsigned hi_col = (new_high_flagged && ((frame_num / 10) & 1)) ? 0xffffffu : 0xfacc15u;
    ag_text(186, 9, buf, hi_col);

    /* WAVE 01 */
    format_padded_uint(num, (unsigned)wave, 2);
    buf[0] = 0;
    str_cat(buf, (int)sizeof(buf), "WAVE ");
    str_cat(buf, (int)sizeof(buf), num);
    ag_text(256, 9, buf, 0xc084fcu);

    /* Lives icons */
    ag_text(314, 9, "LIVES", 0x94a3b8u);
    for (int l = 0; l < lives && l < MAX_LIVES; ++l) {
        draw_mini_ship_icon(350 + l * 14, 8);
    }

    /* Interactive HUD Buttons: [AUTO], [SFX], [E:BMP] */
    ag_panel(490, 4, 52, 17, auto_fire ? 0x14532du : 0x161f32u,
             auto_fire ? 0x22c55eu : 0x334155u);
    ag_text(auto_fire ? 495 : 498, 9, auto_fire ? "AUTO:ON" : "F:AUTO",
            auto_fire ? 0x86efacu : 0x94a3b8u);

    ag_panel(546, 4, 38, 17, sfx_enabled ? 0x0c4a6eu : 0x161f32u,
             sfx_enabled ? 0x38bdf8u : 0x334155u);
    ag_text(sfx_enabled ? 556 : 553, 9, sfx_enabled ? "SFX" : "MUTE",
            sfx_enabled ? 0x7dd3fcu : 0x64748bu);

    ag_panel(588, 4, 46, 17, 0x161f32u, 0x475569u);
    ag_text(596, 9, "E:BMP", 0xe2e8f0u);

    /* 2. Bottom Controls & Telemetry Bar (y = 342..359) */
    ag_rect(0, 342, AG_W, 18, 0x070b16u);
    ag_rect(0, 342, AG_W, 1, 0x1e293bu);
    ag_text(8, 348, "A/D or Click:Slide  Space:Fire  F:Auto  P:Pause  R:Reset  E:BMP  Q:Quit", 0x8899b4u);

    /* Right telemetry: Active Power-Up timer or Hit Streak */
    if (twin_ticks > 0 || rapid_ticks > 0) {
        int rem = (twin_ticks > rapid_ticks) ? twin_ticks : rapid_ticks;
        unsigned pcol = (twin_ticks > rapid_ticks) ? 0x22d3eeu : 0xfacc15u;
        const char *plbl = (twin_ticks > rapid_ticks) ? "TWIN" : "RAPID";
        ag_text(492, 348, plbl, pcol);
        ag_panel(528, 346, 104, 10, 0x0b0f17u, pcol);
        int fill = (rem * 100) / 540;
        if (fill > 0) ag_rect(530, 348, ag_min(fill, 100), 6, pcol);
    } else if (streak >= 3) {
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "STREAK x");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)streak);
        ag_text(558, 348, buf, 0xfacc15u);
    } else {
        int acc = (shots_fired > 0) ? (shots_hit * 100) / shots_fired : 100;
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "ACC ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)acc);
        str_cat(buf, (int)sizeof(buf), "%  LEFT ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)count_alive_aliens());
        ag_text(516, 348, buf, 0x94a3b8u);
    }

    /* 3. Toast Notification */
    if (toast_ticks > 0 && toast_msg[0]) {
        int tw = ag_slen(toast_msg) * 6;
        int tx0 = AG_W / 2 - tw / 2 - 10;
        ag_rect_a(tx0, 32, tw + 20, 17, 0x070b16u, 220);
        ag_frame(tx0, 32, tw + 20, 17, toast_col);
        ag_text(tx0 + 10, 37, toast_msg, toast_col);
    }

    /* 4. Non-Blocking Wave Banner */
    if (banner_ticks > 0 && banner_msg[0] && !paused && !game_over) {
        int bw_m = ag_slen(banner_msg) * 12;
        int bw_s = ag_slen(banner_sub) * 6;
        int box_w = ag_max(bw_m, bw_s) + 32;
        int bx0 = AG_W / 2 - box_w / 2;
        ag_rect_a(bx0, 174, box_w, 42, 0x070b16u, 205);
        ag_frame(bx0, 174, box_w, 42, 0x22d3eeu);
        ag_text_s(AG_W / 2 - bw_m / 2, 181, banner_msg, 0xffffffu, 2);
        if (banner_sub[0]) {
            ag_text(AG_W / 2 - bw_s / 2, 202, banner_sub, 0xfacc15u);
        }
    }

    /* 5. Pause Overlay (with classic Arcade Scoring Table!) */
    if (paused && !game_over) {
        ag_rect_a(158, 76, 324, 198, 0x070b16u, 236);
        ag_frame(158, 76, 324, 198, 0x22d3eeu);
        ag_text_s(284, 88, "PAUSED", 0xffffffu, 2);

        draw_alien_sprite(192, 118, SPECIES_SQUID, form_anim, 0, 0);
        ag_text(228, 123, "= 30 PTS  (60 PTS DIVING)", 0xf43f8eu);

        draw_alien_sprite(192, 140, SPECIES_CRAB, form_anim, 0, 0);
        ag_text(228, 145, "= 20 PTS  (40 PTS DIVING)", 0x22d3eeu);

        draw_alien_sprite(192, 162, SPECIES_OCTOPUS, form_anim, 0, 0);
        ag_text(228, 167, "= 10 PTS  (20 PTS DIVING)", 0xf59e0bu);

        ag_text(184, 192, "CRIMSON MYSTERY UFO = 50..300 PTS + POWER-UP", 0xef4444u);
        ag_text(184, 212, "A/D or Click : Slide Cannon   Space / F : Fire", 0xe2e8f0u);
        ag_text(184, 228, "M : Audio SFX   E : Save BMP   R : Restart", 0xe2e8f0u);
        ag_text(204, 250, "P: RESUME    R: NEW GAME    Q: QUIT", 0xfacc15u);
    }

    /* 6. Game Over Overlay */
    if (game_over) {
        ag_rect_a(152, 84, 336, 178, 0x070b16u, 238);
        ag_frame(152, 84, 336, 178, 0xef4444u);
        ag_text_s(266, 96, "GAME OVER", 0xef4444u, 2);

        if (invasion_breach) {
            ag_text(210, 118, "THE INVADERS REACHED THE SURFACE!", 0xf59e0bu);
        } else if (new_high_flagged) {
            ag_text(242, 118, "*** NEW HIGH SCORE! ***", 0xfacc15u);
        } else {
            ag_text(228, 118, "EARTH DEFENSE LINE FALLEN", 0x94a3b8u);
        }

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "FINAL SCORE : ");
        str_cat_uint(buf, (int)sizeof(buf), score);
        str_cat(buf, (int)sizeof(buf), "    HI: ");
        str_cat_uint(buf, (int)sizeof(buf), high_score);
        ag_text(182, 142, buf, 0x38bdf8u);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "WAVE REACHED: ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)wave);
        str_cat(buf, (int)sizeof(buf), "    KILLS: ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)aliens_destroyed);
        ag_text(182, 158, buf, 0xe2e8f0u);

        int acc = (shots_fired > 0) ? (shots_hit * 100) / shots_fired : 0;
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "ACCURACY    : ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)acc);
        str_cat(buf, (int)sizeof(buf), "%   BEST STREAK: ");
        str_cat_uint(buf, (int)sizeof(buf), (unsigned)best_streak);
        ag_text(182, 174, buf, 0x4ade80u);

        ag_text(170, 198, "High score saved to /home/user/vibeinvaders.scores", 0x8899b4u);
        ag_text(176, 224, "SPACE / R / CLICK: PLAY AGAIN   E: BMP   Q: QUIT", 0xfacc15u);
    }
}

/* --- Master Frame Renderer --- */

static void render_frame(void) {
    int sx = 0, sy = 0;
    if (shake_ticks > 0 && shake_mag > 0) {
        unsigned r = next_rng();
        int amp = ag_min(shake_mag, (shake_ticks + 2) / 3 + 1);
        sx = (int)(r % (unsigned)(amp * 2 + 1)) - amp;
        sy = (int)((r >> 8) % (unsigned)(amp * 2 + 1)) - amp;
    }

    draw_backdrop(sx, sy);
    draw_bunkers(sx, sy);
    draw_mystery_ufo(sx, sy);

    /* Draw formation aliens first, then swooping dive-bombers on top */
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < FORM_COUNT; ++i) {
            if (!aliens[i].alive) continue;
            int is_diver = (aliens[i].state != ALIEN_FORM);
            if ((pass == 0 && is_diver) || (pass == 1 && !is_diver)) continue;
            int ax = (aliens[i].x_q4 >> 4) + sx;
            int ay = (aliens[i].y_q4 >> 4) + sy;
            int anim = is_diver ? ((aliens[i].dive_t / 6) & 1) : form_anim;
            int flash = (aliens[i].hit_flash > 0) && ((aliens[i].hit_flash / 3) & 1);
            draw_alien_sprite(ax, ay, aliens[i].species, anim, is_diver, flash);
        }
    }

    draw_player_cannon(sx, sy);
    draw_projectiles(sx, sy);
    draw_effects(sx, sy);
    draw_hud_and_overlays();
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
        set_toast(msg, 0x22c55eu, 100);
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
        move_left_ticks = 14;
        move_right_ticks = 0;
        mouse_slide_active = 0;
        break;
    case 'd': case 'D':
        move_right_ticks = 14;
        move_left_ticks = 0;
        mouse_slide_active = 0;
        break;
    case ' ':
        if (game_over) {
            reset_game();
        } else if (!paused) {
            fire_buffer_ticks = 8;
        }
        break;
    case 'f': case 'F':
        auto_fire = !auto_fire;
        set_toast(auto_fire ? "AUTO-FIRE: ON" : "AUTO-FIRE: OFF", 0x22c55eu, 70);
        break;
    case 'm': case 'M':
        sfx_enabled = !sfx_enabled;
        set_toast(sfx_enabled ? "ARCADE SFX: ON" : "ARCADE SFX: MUTED", 0x38bdf8u, 70);
        break;
    case 'p': case 'P':
        if (!game_over) paused = !paused;
        break;
    case 'r': case 'R':
        reset_game();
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
    if (my < 26) {
        if (ag_hit(mx, my, 490, 4, 52, 17)) {
            auto_fire = !auto_fire;
            set_toast(auto_fire ? "AUTO-FIRE: ON" : "AUTO-FIRE: OFF", 0x22c55eu, 70);
            return;
        }
        if (ag_hit(mx, my, 546, 4, 38, 17)) {
            sfx_enabled = !sfx_enabled;
            set_toast(sfx_enabled ? "ARCADE SFX: ON" : "ARCADE SFX: MUTED", 0x38bdf8u, 70);
            return;
        }
        if (ag_hit(mx, my, 588, 4, 46, 17)) {
            handle_screenshot_action();
            return;
        }
        return;
    }

    if (game_over) {
        reset_game();
        return;
    }
    if (paused) return;

    /* Click anywhere in playfield to smoothly slide cannon to cursor X & fire */
    mouse_target_x = ag_clamp(mx, PLAY_X0 + PLAYER_W / 2 + 4, PLAY_X1 - PLAYER_W / 2 - 4);
    mouse_slide_active = 1;
    mouse_marker_ticks = 40;
    move_left_ticks = 0;
    move_right_ticks = 0;
    if (!auto_fire) fire_buffer_ticks = 6;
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
    vibe_print("VibeInvaders - 60 FPS Space Invaders & Galaga Arcade Shooter (VibeOS)\n");
    vibe_print("Usage: vibeinvaders [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 arcade shooter\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Simulate wave march, laser hit, shield erosion & export test BMP\n\n");
    vibe_print("Gameplay:\n");
    vibe_print("  5x11 alien formation (Squid 30, Crab 20, Octopus 10) + Galaga dive-bombers\n");
    vibe_print("  (2x bonus!) + Crimson Mystery UFO (50..300 pts + Power-Up drops) + 4 pixel-\n");
    vibe_print("  destructible 24x16 shield bunkers + persistent High Score.\n\n");
    vibe_print("Controls:\n");
    vibe_print("  A / D / Click  Slide Laser Cannon left / right\n");
    vibe_print("  Space          Fire laser bolt (F toggles Auto-Fire)\n");
    vibe_print("  P / R / M      Pause / Restart / Mute SFX\n");
    vibe_print("  E              Save 24-bit BMP screenshot to /home/user/vibeinvaders.bmp\n");
    vibe_print("  Q / Esc        Quit\n");
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("vibeinvaders: FAIL (alloc)\n");
        return 1;
    }

    reset_game();
    if (count_alive_aliens() != FORM_COUNT || bunker_popcount(&bunkers[0]) != 320) {
        vibe_print("vibeinvaders: FAIL (init)\n");
        return 1;
    }

    /* 1. Verify wave marching & organic formation movement */
    int init_fx = form_x;
    for (int f = 0; f < 55; ++f) {
        step_game(0);
    }
    if (march_steps < 1 || form_x == init_fx) {
        vibe_print("vibeinvaders: FAIL (wave march)\n");
        return 1;
    }

    /* 2. Verify shield pixel erosion from BOTH player laser & alien plasma bolt */
    int b1_before = bunker_popcount(&bunkers[1]);
    int b2_before = bunker_popcount(&bunkers[2]);
    (void)spawn_player_laser(bunkers[1].x + BUNKER_W / 2, PLAYER_Y - 2, 0x38bdf8u);
    spawn_alien_shot(bunkers[2].x + BUNKER_W / 2, BUNKER_Y - 14, 0, 52, SHOT_PLASMA);
    for (int f = 0; f < 16; ++f) {
        step_game(0);
    }
    int b1_after = bunker_popcount(&bunkers[1]);
    int b2_after = bunker_popcount(&bunkers[2]);
    if (b1_after >= b1_before || b2_after >= b2_before) {
        vibe_print("vibeinvaders: FAIL (shield erosion)\n");
        return 1;
    }

    /* 3. Verify laser-alien hit detection & scoring (aim cleanly through gap between bunkers) */
    clear_projectiles();
    alien_fire_cd = 60;
    int target_idx = -1;
    for (int r = FORM_ROWS - 1; r >= 0 && target_idx < 0; --r) {
        for (int c = 0; c < FORM_COLS; ++c) {
            int idx = r * FORM_COLS + c;
            if (!aliens[idx].alive) continue;
            int ax = (aliens[idx].x_q4 >> 4) + ALIEN_CELL_W / 2;
            int blocked = 0;
            for (int b = 0; b < NUM_BUNKERS; ++b) {
                if (ax >= bunkers[b].x - 2 && ax <= bunkers[b].x + BUNKER_W + 2) {
                    blocked = 1;
                    break;
                }
            }
            if (!blocked) { target_idx = idx; break; }
        }
    }
    if (target_idx < 0) {
        vibe_print("vibeinvaders: FAIL (target select)\n");
        return 1;
    }

    int aim_x = (aliens[target_idx].x_q4 >> 4) + ALIEN_CELL_W / 2;
    player_x = ag_clamp(aim_x - PLAYER_W / 2, PLAY_X0 + 4, PLAY_X1 - PLAYER_W - 4);
    player_fire_cd = 0;
    unsigned score_before = score;
    int alive_before = count_alive_aliens();
    if (!try_fire_player(0)) {
        vibe_print("vibeinvaders: FAIL (fire)\n");
        return 1;
    }
    for (int f = 0; f < 34; ++f) {
        step_game(0);
    }
    if (count_alive_aliens() >= alive_before || score <= score_before) {
        vibe_print("vibeinvaders: FAIL (laser hit scoring)\n");
        return 1;
    }

    /* 4. Stage an iconic arcade action frame (Galaga diver + Crimson UFO + laser volley) */
    if (!launch_dive_bomber(0)) {
        vibe_print("vibeinvaders: FAIL (dive launch)\n");
        return 1;
    }
    spawn_mystery_ufo(0);
    ufo.x = 220;
    ufo.dir = 1;
    ufo.vx = 2;
    int ufo_x0 = ufo.x;
    banner_ticks = 0;
    for (int f = 0; f < 32; ++f) {
        if (f == 24) {
            player_fire_cd = 0;
            (void)try_fire_player(0);
        }
        step_game(0);
    }
    if (!ufo.active || ufo.x <= ufo_x0 || count_diving_aliens() < 1) {
        vibe_print("vibeinvaders: FAIL (diver/ufo motion)\n");
        return 1;
    }

    render_frame();

    /* Verify non-blank rich framebuffer content */
    int distinct = 0;
    unsigned prev = ag_fb[0];
    for (int i = 1; i < AG_W * AG_H; i += 31) {
        if (ag_fb[i] != prev) { ++distinct; prev = ag_fb[i]; }
    }
    if (distinct < 150) {
        vibe_print("vibeinvaders: FAIL (render)\n");
        return 1;
    }

    /* 5. Export 24-bit BMP snapshot to /home/user/vibeinvaders-test.bmp */
    const char *test_bmp = "/home/user/vibeinvaders-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibeinvaders: FAIL (bmp save ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibeinvaders: FAIL (bmp verify)\n");
        return 1;
    }

    /* 6. Verify persistent High Score serialization & parsing round-trip */
    char sbuf[256];
    int slen = serialize_scores(sbuf, (int)sizeof(sbuf), 4250u, 4u);
    unsigned p_hi = 0u, p_wave = 0u;
    parse_scores_buf(sbuf, slen, &p_hi, &p_wave);
    if (p_hi != 4250u || p_wave != 4u) {
        vibe_print("vibeinvaders: FAIL (score roundtrip)\n");
        return 1;
    }

    vibe_print("vibeinvaders: OK\n");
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
        vibe_print("vibeinvaders: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibeinvaders: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibeinvaders: failed to open 640x360 canvas\n");
        return 1;
    }

    /* Seed PRNG lightly with uptime while keeping --self-test deterministic */
    rng_state ^= (unsigned)vibe_clock_ms() * 2654435761u;
    if (rng_state == 0u) rng_state = 0x5a17d3b9u;

    load_scores();
    reset_game();

    while (!want_quit) {
        unsigned long t0 = (unsigned long)vibe_clock_ms();

        /* 1. Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) goto done;
            if (k == 0) break;
            handle_key((int)k);
            if (want_quit) goto done;
        }

        /* 2. Drain mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) goto done;
            if (clk == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            handle_click(mx, my);
        }

        /* 3. Advance 60 FPS simulation & render framebuffer */
        step_game(1);
        render_frame();

        /* 4. Present framebuffer (exit cleanly on window close / Esc) */
        if (ag_present() < 0) goto done;

        /* 5. Pace to ~60 FPS (16 ms frame budget) */
        unsigned long dt = (unsigned long)vibe_clock_ms() - t0;
        if (dt < 16ul) vibe_sleep((unsigned)(16ul - dt));
        else vibe_sleep(1u);
    }

done:
    if (new_high_flagged && score > 0u) {
        save_scores();
    }
    return 0;
}
