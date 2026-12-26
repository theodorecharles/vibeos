/* VibeBox - 4-in-1 Native x86-64 60 FPS Arcade Collection for VibeOS
 * Games:
 *   1. Neon Snake     - Smooth glowing grid snake, bonus gems, speed ramp, particles
 *   2. Brick Breaker  - Breakout with multi-HP bricks, ball trails, powerups, levels
 *   3. BlockDrop      - Tetris-style 7-bag tetrominoes, wall-kicks, hold, line clears
 *   4. StarBlaster    - Space shooter with parallax stars, waves, bosses, shields
 *
 * Freestanding x86-64 C99/GNU11; zero host libc, pure integer math.
 * Uses user/art_gfx.h and user/vibe_util.h over VibeOS 640x360 VIBE_CANVAS. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Modes & Constants --- */

#define MODE_MENU     0
#define MODE_SNAKE    1
#define MODE_BREAKOUT 2
#define MODE_TETRIS   3
#define MODE_BLASTER  4

#define NUM_GAMES 4

#define TOPBAR_H    26
#define STATUSBAR_H 18

#define SCORES_PATH "/home/user/vibebox.scores"

/* Arcade Neon Palette */
#define VB_BG        0x090d18u
#define VB_WELL      0x060912u
#define VB_PANEL     0x131a2bu
#define VB_PANEL2    0x1b243au
#define VB_BORDER    0x2c3b5eu
#define VB_CYAN      0x22d3eeu
#define VB_EMERALD   0x10b981u
#define VB_LIME      0x4ade80u
#define VB_AMBER     0xf59e0bu
#define VB_ORANGE    0xf97316u
#define VB_ROSE      0xf43f5eu
#define VB_PINK      0xec4899u
#define VB_VIOLET    0xa855f7u
#define VB_BLUE      0x3b82f6u
#define VB_GOLD      0xfacc15u
#define VB_WHITE     0xf8fafcu

static const unsigned vb_game_accent[NUM_GAMES] = {
    VB_EMERALD, VB_AMBER, VB_VIOLET, VB_ROSE
};

static const char *const vb_game_names[NUM_GAMES] = {
    "NEON SNAKE", "BRICK BREAKER", "BLOCKDROP", "STARBLASTER"
};

/* --- Shared RNG, Helpers, Particles, Popups & Screen Shake --- */

static unsigned vb_rng_state = 0x51a7f39bu;

static unsigned vb_rng(void) {
    unsigned x = vb_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    vb_rng_state = x ? x : 0x9e3779b9u;
    return vb_rng_state;
}

static int vb_rand_range(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(vb_rng() % (unsigned)(hi - lo + 1));
}

static char vb_lower(int ch) {
    if (ch >= 'A' && ch <= 'Z') return (char)(ch + 32);
    return (char)ch;
}

static void vb_append_str(char *dst, int *pos, int cap, const char *src) {
    while (src && *src && *pos < cap - 1) {
        dst[(*pos)++] = *src++;
    }
    if (*pos < cap) dst[*pos] = 0;
}

static void vb_append_int(char *dst, int *pos, int cap, long val) {
    char tmp[24];
    ag_int_str(tmp, val);
    vb_append_str(dst, pos, cap, tmp);
}

static void vb_text_centered(int cx, int y, const char *s, unsigned rgb, int scale) {
    int w = ag_slen(s) * 6 * scale;
    ag_text_s(cx - w / 2, y, s, rgb, scale);
}

static void vb_text_right(int rx, int y, const char *s, unsigned rgb) {
    int w = ag_slen(s) * 6;
    ag_text(rx - w, y, s, rgb);
}

static void vb_draw_bevel_block(int x, int y, int w, int h, unsigned rgb) {
    if (w < 2 || h < 2) return;
    unsigned hi = ag_blend(rgb, 0xffffffu, 110);
    unsigned lo = ag_blend(rgb, 0x000000u, 115);
    ag_rect(x, y, w, h, rgb);
    ag_rect(x, y, w, 2, hi);
    ag_rect(x, y, 2, h, hi);
    ag_rect(x, y + h - 2, w, 2, lo);
    ag_rect(x + w - 2, y, 2, h, lo);
    if (w >= 8 && h >= 8) {
        ag_rect(x + 3, y + 3, w - 6, h - 6, ag_blend(rgb, 0xffffffu, 36));
    }
}

/* Global Particles */
#define MAX_PARTICLES 96

typedef struct {
    int active;
    int x8, y8;
    int vx8, vy8;
    int life, max_life;
    int size;
    int gravity;
    unsigned color;
} Particle;

static Particle vb_parts[MAX_PARTICLES];

static void vb_particles_clear(void) {
    vu_memset(vb_parts, 0, sizeof(vb_parts));
}

static void vb_spawn_particle(int x, int y, int vx8, int vy8,
                              int life, int size, int gravity, unsigned color) {
    int slot = -1;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (!vb_parts[i].active) { slot = i; break; }
    }
    if (slot < 0) slot = (int)(vb_rng() % MAX_PARTICLES);
    Particle *p = &vb_parts[slot];
    p->active = 1;
    p->x8 = x << 8;
    p->y8 = y << 8;
    p->vx8 = vx8;
    p->vy8 = vy8;
    p->life = life;
    p->max_life = life > 0 ? life : 1;
    p->size = ag_clamp(size, 1, 4);
    p->gravity = gravity;
    p->color = color;
}

static void vb_spawn_burst(int x, int y, int count, int speed_px,
                           int life, int gravity, unsigned c1, unsigned c2) {
    for (int i = 0; i < count; ++i) {
        int deg = (int)(vb_rng() % 360u);
        int spd = vb_rand_range(speed_px * 64, speed_px * 256);
        int vx8 = (ag_cos256(deg) * spd) >> 8;
        int vy8 = (ag_sin256(deg) * spd) >> 8;
        int sz = vb_rand_range(1, 3);
        int l = vb_rand_range(life / 2 + 4, life);
        unsigned c = (i & 1) ? c2 : c1;
        vb_spawn_particle(x, y, vx8, vy8, l, sz, gravity, c);
    }
}

static void vb_particles_step(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *p = &vb_parts[i];
        if (!p->active) continue;
        p->x8 += p->vx8;
        p->y8 += p->vy8;
        p->vx8 = (p->vx8 * 246) >> 8;
        if (p->gravity) p->vy8 += 18;
        else p->vy8 = (p->vy8 * 246) >> 8;
        if (--p->life <= 0) p->active = 0;
    }
}

static void vb_particles_draw(int ox, int oy, int cx0, int cy0, int cx1, int cy1) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *p = &vb_parts[i];
        if (!p->active) continue;
        int px = (p->x8 >> 8) + ox;
        int py = (p->y8 >> 8) + oy;
        if (px < cx0 || px >= cx1 || py < cy0 || py >= cy1) continue;
        int alpha = (p->life * 255) / p->max_life;
        ag_rect_a(px, py, p->size, p->size, p->color, alpha);
    }
}

/* Floating Score Popups */
#define MAX_POPUPS 16

typedef struct {
    int active;
    int x, y;
    int life, max_life;
    unsigned color;
    char text[24];
} Popup;

static Popup vb_popups[MAX_POPUPS];

static void vb_popups_clear(void) {
    vu_memset(vb_popups, 0, sizeof(vb_popups));
}

static void vb_spawn_popup(int x, int y, const char *text, unsigned color) {
    int slot = -1;
    for (int i = 0; i < MAX_POPUPS; ++i) {
        if (!vb_popups[i].active) { slot = i; break; }
    }
    if (slot < 0) slot = 0;
    Popup *p = &vb_popups[slot];
    p->active = 1;
    p->x = x;
    p->y = y;
    p->life = 42;
    p->max_life = 42;
    p->color = color;
    ag_scpy(p->text, text, (int)sizeof(p->text));
}

static void vb_spawn_score_popup(int x, int y, int pts, unsigned color) {
    char buf[24];
    int pos = 0;
    vb_append_str(buf, &pos, (int)sizeof(buf), "+");
    vb_append_int(buf, &pos, (int)sizeof(buf), pts);
    vb_spawn_popup(x, y, buf, color);
}

static void vb_popups_step(void) {
    for (int i = 0; i < MAX_POPUPS; ++i) {
        Popup *p = &vb_popups[i];
        if (!p->active) continue;
        if ((p->life & 1) == 0) p->y -= 1;
        if (--p->life <= 0) p->active = 0;
    }
}

static void vb_popups_draw(void) {
    for (int i = 0; i < MAX_POPUPS; ++i) {
        Popup *p = &vb_popups[i];
        if (!p->active) continue;
        unsigned col = ag_blend(VB_WELL, p->color, (p->life * 255) / p->max_life);
        vb_text_centered(p->x, p->y, p->text, col, 1);
    }
}

/* Global App State */
static int vb_mode = MODE_MENU;
static int vb_menu_sel = 0;
static int vb_quit = 0;
static int vb_paused = 0;
static unsigned vb_frame_tick = 0;
static int vb_shake_frames = 0;
static int vb_shake_mag = 0;
static int vb_high_scores[NUM_GAMES];
static int vb_scores_dirty = 0;
static char vb_toast[64];
static int vb_toast_timer = 0;

static void vb_set_toast(const char *msg, int frames) {
    ag_scpy(vb_toast, msg, (int)sizeof(vb_toast));
    vb_toast_timer = frames;
}

static void vb_add_shake(int frames, int mag) {
    if (frames > vb_shake_frames) vb_shake_frames = frames;
    if (mag > vb_shake_mag) vb_shake_mag = mag;
}

static void vb_shake_offset(int *ox, int *oy) {
    if (vb_shake_frames > 0 && vb_shake_mag > 0) {
        *ox = vb_rand_range(-vb_shake_mag, vb_shake_mag);
        *oy = vb_rand_range(-vb_shake_mag, vb_shake_mag);
    } else {
        *ox = 0;
        *oy = 0;
    }
}

/* --- Persistent High Scores (/home/user/vibebox.scores) --- */

static int vb_scores_format(char *out, int cap, const int scores[NUM_GAMES]) {
    int pos = 0;
    vb_append_str(out, &pos, cap, "VIBEBOX1\n");
    vb_append_str(out, &pos, cap, "snake=");
    vb_append_int(out, &pos, cap, scores[0]);
    vb_append_str(out, &pos, cap, "\nbreakout=");
    vb_append_int(out, &pos, cap, scores[1]);
    vb_append_str(out, &pos, cap, "\nblockdrop=");
    vb_append_int(out, &pos, cap, scores[2]);
    vb_append_str(out, &pos, cap, "\nstarblaster=");
    vb_append_int(out, &pos, cap, scores[3]);
    vb_append_str(out, &pos, cap, "\n");
    return pos;
}

static int vb_scores_parse(const char *txt, int len, int out[NUM_GAMES]) {
    if (!txt || len < 10) return 0;
    int parsed[NUM_GAMES] = {0, 0, 0, 0};
    int seen_header = 0;
    int seen_mask = 0;
    int i = 0;
    while (i < len) {
        char line[64];
        int n = 0;
        while (i < len && txt[i] != '\n' && txt[i] != '\r') {
            if (n < (int)sizeof(line) - 1) line[n++] = txt[i];
            ++i;
        }
        line[n] = 0;
        while (i < len && (txt[i] == '\n' || txt[i] == '\r')) ++i;
        if (n == 0) continue;
        if (!seen_header) {
            if (!ag_streq(line, "VIBEBOX1")) return 0;
            seen_header = 1;
            continue;
        }
        int eq = -1;
        for (int k = 0; k < n; ++k) {
            if (line[k] == '=') { eq = k; break; }
        }
        if (eq <= 0) continue;
        line[eq] = 0;
        vu_i64 val = 0;
        if (!vu_parse_i64(line + eq + 1, &val) || val < 0) continue;
        int sv = val > 9999999 ? 9999999 : (int)val;
        if (ag_streq(line, "snake")) { parsed[0] = sv; seen_mask |= 1; }
        else if (ag_streq(line, "breakout")) { parsed[1] = sv; seen_mask |= 2; }
        else if (ag_streq(line, "blockdrop")) { parsed[2] = sv; seen_mask |= 4; }
        else if (ag_streq(line, "starblaster")) { parsed[3] = sv; seen_mask |= 8; }
    }
    if (!seen_header || seen_mask != 15) return 0;
    for (int g = 0; g < NUM_GAMES; ++g) out[g] = parsed[g];
    return 1;
}

static long vb_scores_save_path(const char *path, const int scores[NUM_GAMES]) {
    char buf[256];
    int len = vb_scores_format(buf, (int)sizeof(buf), scores);
    return vibe_save_file(path, buf, (unsigned)len);
}

static int vb_scores_load_path(const char *path, int out[NUM_GAMES]) {
    char buf[512];
    long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
    if (n <= 0) return 0;
    buf[n] = 0;
    return vb_scores_parse(buf, (int)n, out);
}

static void vb_score_snapshot_path(char *out, int cap, int idx) {
    int pos = 0;
    vb_append_str(out, &pos, cap, "/home/user/vibebox-");
    vb_append_int(out, &pos, cap, idx);
    vb_append_str(out, &pos, cap, ".scores");
}

static void vb_scores_load_persistent(void) {
    int tmp[NUM_GAMES];
    if (vb_scores_load_path(SCORES_PATH, tmp)) {
        for (int g = 0; g < NUM_GAMES; ++g)
            if (tmp[g] > vb_high_scores[g]) vb_high_scores[g] = tmp[g];
    }
    /* VibeOS vibe_save_file is create-only; also merge newer snapshots if present. */
    for (int idx = 1; idx <= 31; ++idx) {
        char path[64];
        vb_score_snapshot_path(path, (int)sizeof(path), idx);
        if (!vb_scores_load_path(path, tmp)) break;
        for (int g = 0; g < NUM_GAMES; ++g)
            if (tmp[g] > vb_high_scores[g]) vb_high_scores[g] = tmp[g];
    }
}

static int vb_scores_save_persistent(void) {
    long rc = vb_scores_save_path(SCORES_PATH, vb_high_scores);
    if (rc >= 0) {
        vb_scores_dirty = 0;
        vb_set_toast("SAVED vibebox.scores", 150);
        return 1;
    }
    if (rc == -VIBE_EEXIST) {
        for (int idx = 1; idx <= 31; ++idx) {
            char path[64];
            vb_score_snapshot_path(path, (int)sizeof(path), idx);
            long rc2 = vb_scores_save_path(path, vb_high_scores);
            if (rc2 >= 0) {
                vb_scores_dirty = 0;
                vb_set_toast("HIGH SCORES SAVED!", 150);
                return 1;
            }
            if (rc2 != -VIBE_EEXIST) break;
        }
    }
    return 0;
}

static int vb_record_score(int game_idx, int score) {
    if (game_idx < 0 || game_idx >= NUM_GAMES) return 0;
    if (score > vb_high_scores[game_idx]) {
        vb_high_scores[game_idx] = score;
        vb_scores_dirty = 1;
        return 1;
    }
    return 0;
}

/* ============================================================================
 * GAME 1: NEON SNAKE
 * ============================================================================ */

#define SN_COLS   30
#define SN_ROWS   20
#define SN_CELL   14
#define SN_AX     16
#define SN_AY     40
#define SN_AW     (SN_COLS * SN_CELL)
#define SN_AH     (SN_ROWS * SN_CELL)
#define SN_MAXLEN (SN_COLS * SN_ROWS)

typedef struct {
    int sx[SN_MAXLEN];
    int sy[SN_MAXLEN];
    int prev_tail_x, prev_tail_y;
    int len;
    int grow;
    int dx, dy;
    int qdx[2], qdy[2], qlen;
    int food_x, food_y;
    int gem_active, gem_x, gem_y, gem_timer, gem_max;
    int apples_eaten;
    int score;
    int speed_lvl;
    int step_accum;
    int step_ticks;
    int combo;
    int combo_timer;
    int game_over;
    int victory;
    int new_record;
    int initialized;
} SnakeState;

static SnakeState sn;

static int sn_cell_occupied(int x, int y, int check_len) {
    for (int i = 0; i < check_len; ++i) {
        if (sn.sx[i] == x && sn.sy[i] == y) return 1;
    }
    return 0;
}

static int sn_pick_free_cell(int *ox, int *oy, int avoid_food, int avoid_gem) {
    int free_cnt = 0;
    for (int y = 0; y < SN_ROWS; ++y) {
        for (int x = 0; x < SN_COLS; ++x) {
            if (sn_cell_occupied(x, y, sn.len)) continue;
            if (avoid_food && x == sn.food_x && y == sn.food_y) continue;
            if (avoid_gem && sn.gem_active && x == sn.gem_x && y == sn.gem_y) continue;
            ++free_cnt;
        }
    }
    if (free_cnt <= 0) return 0;
    int pick = (int)(vb_rng() % (unsigned)free_cnt);
    for (int y = 0; y < SN_ROWS; ++y) {
        for (int x = 0; x < SN_COLS; ++x) {
            if (sn_cell_occupied(x, y, sn.len)) continue;
            if (avoid_food && x == sn.food_x && y == sn.food_y) continue;
            if (avoid_gem && sn.gem_active && x == sn.gem_x && y == sn.gem_y) continue;
            if (pick-- == 0) {
                *ox = x;
                *oy = y;
                return 1;
            }
        }
    }
    return 0;
}

static void sn_update_speed(void) {
    sn.speed_lvl = ag_clamp(1 + sn.apples_eaten / 4, 1, 8);
    int ticks = 9 - sn.speed_lvl;
    if (ticks < 3) ticks = 3;
    sn.step_ticks = ticks;
}

static void sn_reset(void) {
    vu_memset(&sn, 0, sizeof(sn));
    sn.initialized = 1;
    sn.len = 4;
    int cx = SN_COLS / 2;
    int cy = SN_ROWS / 2;
    for (int i = 0; i < sn.len; ++i) {
        sn.sx[i] = cx - i;
        sn.sy[i] = cy;
    }
    sn.prev_tail_x = sn.sx[sn.len - 1] - 1;
    sn.prev_tail_y = cy;
    sn.dx = 1;
    sn.dy = 0;
    sn_update_speed();
    if (!sn_pick_free_cell(&sn.food_x, &sn.food_y, 0, 0)) {
        sn.food_x = cx + 4;
        sn.food_y = cy;
    }
}

static void sn_queue_dir(int ndx, int ndy) {
    if (sn.game_over || sn.victory) return;
    int ldx = sn.qlen > 0 ? sn.qdx[sn.qlen - 1] : sn.dx;
    int ldy = sn.qlen > 0 ? sn.qdy[sn.qlen - 1] : sn.dy;
    if (ndx == ldx && ndy == ldy) return;
    if (ndx == -ldx && ndy == -ldy) return;
    if (sn.qlen < 2) {
        sn.qdx[sn.qlen] = ndx;
        sn.qdy[sn.qlen] = ndy;
        sn.qlen++;
    }
}

static void sn_handle_key(int k) {
    char c = vb_lower(k);
    if (c == 'r') { sn_reset(); vb_particles_clear(); vb_popups_clear(); return; }
    if (sn.game_over || sn.victory) {
        if (c == ' ' || c == '\n') {
            sn_reset();
            vb_particles_clear();
            vb_popups_clear();
        }
        return;
    }
    if (c == 'w' || c == 'i') sn_queue_dir(0, -1);
    else if (c == 's' || c == 'k') sn_queue_dir(0, 1);
    else if (c == 'a' || c == 'j') sn_queue_dir(-1, 0);
    else if (c == 'd' || c == 'l') sn_queue_dir(1, 0);
}

static void sn_handle_click(int mx, int my) {
    if (sn.game_over || sn.victory) {
        if (ag_hit(mx, my, SN_AX, SN_AY, SN_AW, SN_AH)) {
            sn_reset();
            vb_particles_clear();
            vb_popups_clear();
            return;
        }
    }
    /* Sidebar D-pad & action buttons */
    if (ag_hit(mx, my, 516, 196, 44, 22)) { sn_queue_dir(0, -1); return; }
    if (ag_hit(mx, my, 466, 222, 44, 22)) { sn_queue_dir(-1, 0); return; }
    if (ag_hit(mx, my, 516, 222, 44, 22)) { sn_queue_dir(0, 1); return; }
    if (ag_hit(mx, my, 566, 222, 44, 22)) { sn_queue_dir(1, 0); return; }
    if (ag_hit(mx, my, 462, 276, 152, 20)) {
        sn_reset(); vb_particles_clear(); vb_popups_clear(); return;
    }
    if (ag_hit(mx, my, 462, 302, 152, 20)) { vb_paused = !vb_paused; return; }

    /* Direct click inside arena steers perpendicular to current heading */
    if (ag_hit(mx, my, SN_AX, SN_AY, SN_AW, SN_AH)) {
        int hx = SN_AX + sn.sx[0] * SN_CELL + SN_CELL / 2;
        int hy = SN_AY + sn.sy[0] * SN_CELL + SN_CELL / 2;
        if (sn.dx != 0) {
            sn_queue_dir(0, my < hy ? -1 : 1);
        } else {
            sn_queue_dir(mx < hx ? -1 : 1, 0);
        }
    }
}

static void sn_tick(void) {
    if (!sn.initialized) sn_reset();
    if (sn.game_over || sn.victory) return;

    if (sn.combo_timer > 0) {
        if (--sn.combo_timer == 0) sn.combo = 0;
    }
    if (sn.gem_active) {
        if (--sn.gem_timer <= 0) {
            int gx = SN_AX + sn.gem_x * SN_CELL + SN_CELL / 2;
            int gy = SN_AY + sn.gem_y * SN_CELL + SN_CELL / 2;
            vb_spawn_burst(gx, gy, 10, 2, 18, 0, VB_GOLD, VB_PINK);
            sn.gem_active = 0;
        }
    }

    sn.step_accum++;
    if (sn.step_accum < sn.step_ticks) return;
    sn.step_accum = 0;

    if (sn.qlen > 0) {
        sn.dx = sn.qdx[0];
        sn.dy = sn.qdy[0];
        sn.qdx[0] = sn.qdx[1];
        sn.qdy[0] = sn.qdy[1];
        sn.qlen--;
    }

    int nx = sn.sx[0] + sn.dx;
    int ny = sn.sy[0] + sn.dy;

    /* Wall collision */
    if (nx < 0 || nx >= SN_COLS || ny < 0 || ny >= SN_ROWS) {
        sn.game_over = 1;
        int hx = SN_AX + sn.sx[0] * SN_CELL + SN_CELL / 2;
        int hy = SN_AY + sn.sy[0] * SN_CELL + SN_CELL / 2;
        vb_spawn_burst(hx, hy, 28, 3, 34, 0, VB_ROSE, VB_CYAN);
        vb_add_shake(12, 3);
        if (vb_record_score(0, sn.score)) {
            sn.new_record = 1;
            vb_scores_save_persistent();
        }
        return;
    }

    /* Self collision (tail vacates if not growing) */
    int check_len = sn.grow > 0 ? sn.len : (sn.len - 1);
    if (sn_cell_occupied(nx, ny, check_len)) {
        sn.game_over = 1;
        int hx = SN_AX + nx * SN_CELL + SN_CELL / 2;
        int hy = SN_AY + ny * SN_CELL + SN_CELL / 2;
        vb_spawn_burst(hx, hy, 28, 3, 34, 0, VB_ROSE, VB_AMBER);
        vb_add_shake(12, 3);
        if (vb_record_score(0, sn.score)) {
            sn.new_record = 1;
            vb_scores_save_persistent();
        }
        return;
    }

    sn.prev_tail_x = sn.sx[sn.len - 1];
    sn.prev_tail_y = sn.sy[sn.len - 1];

    if (sn.grow > 0 && sn.len < SN_MAXLEN) {
        sn.len++;
        sn.grow--;
    }
    for (int i = sn.len - 1; i > 0; --i) {
        sn.sx[i] = sn.sx[i - 1];
        sn.sy[i] = sn.sy[i - 1];
    }
    sn.sx[0] = nx;
    sn.sy[0] = ny;

    /* Eat glowing apple */
    if (nx == sn.food_x && ny == sn.food_y) {
        sn.apples_eaten++;
        sn.grow += 1;
        sn.combo = sn.combo_timer > 0 ? ag_min(sn.combo + 1, 9) : 1;
        sn.combo_timer = 210;
        sn_update_speed();
        int pts = (10 + sn.speed_lvl * 5) * sn.combo;
        sn.score += pts;
        if (vb_record_score(0, sn.score)) sn.new_record = 1;
        int fx = SN_AX + nx * SN_CELL + SN_CELL / 2;
        int fy = SN_AY + ny * SN_CELL + SN_CELL / 2;
        vb_spawn_burst(fx, fy, 16, 2, 26, 0, VB_LIME, VB_CYAN);
        vb_spawn_score_popup(fx, fy - 6, pts, VB_LIME);
        if (!sn_pick_free_cell(&sn.food_x, &sn.food_y, 0, 1)) {
            sn.victory = 1;
            vb_scores_save_persistent();
            return;
        }
        if ((sn.apples_eaten % 4) == 0 && !sn.gem_active) {
            if (sn_pick_free_cell(&sn.gem_x, &sn.gem_y, 1, 0)) {
                sn.gem_active = 1;
                sn.gem_max = 420;
                sn.gem_timer = 420;
            }
        }
    }

    /* Eat bonus gem */
    if (sn.gem_active && nx == sn.gem_x && ny == sn.gem_y) {
        sn.gem_active = 0;
        sn.grow += 2;
        int pts = 60 + sn.speed_lvl * 20;
        sn.score += pts;
        if (vb_record_score(0, sn.score)) sn.new_record = 1;
        int gx = SN_AX + nx * SN_CELL + SN_CELL / 2;
        int gy = SN_AY + ny * SN_CELL + SN_CELL / 2;
        vb_spawn_burst(gx, gy, 28, 3, 34, 0, VB_GOLD, VB_PINK);
        vb_spawn_score_popup(gx, gy - 8, pts, VB_GOLD);
        vb_add_shake(5, 1);
    }
}

static void sn_draw(void) {
    int ox, oy;
    vb_shake_offset(&ox, &oy);

    /* Subtle arena header strip */
    ag_text(16, 29, "NEON GRID 30x20", AG_MUTED);
    if (sn.combo > 1) {
        char cb[24];
        int p = 0;
        vb_append_str(cb, &p, (int)sizeof(cb), "COMBO x");
        vb_append_int(cb, &p, (int)sizeof(cb), sn.combo);
        ag_text(160, 29, cb, VB_GOLD);
    }
    if (sn.gem_active) {
        ag_text(308, 29, "BONUS GEM ACTIVE!", VB_PINK);
    }

    /* Arena background & neon grid */
    int ax = SN_AX + ox;
    int ay = SN_AY + oy;
    ag_panel(ax - 2, ay - 2, SN_AW + 4, SN_AH + 4, VB_WELL, VB_CYAN);
    for (int x = 1; x < SN_COLS; ++x)
        ag_rect(ax + x * SN_CELL, ay, 1, SN_AH, 0x0e1626u);
    for (int y = 1; y < SN_ROWS; ++y)
        ag_rect(ax, ay + y * SN_CELL, SN_AW, 1, 0x0e1626u);

    /* Glowing food apple */
    int pulse = (ag_sin256((int)(vb_frame_tick * 8u)) + 256) >> 1; /* 0..256 */
    int fx = ax + sn.food_x * SN_CELL + SN_CELL / 2;
    int fy = ay + sn.food_y * SN_CELL + SN_CELL / 2;
    ag_fill_circle(fx, fy, 6 + (pulse > 180 ? 1 : 0), ag_blend(VB_WELL, VB_ROSE, 80 + (pulse >> 2)));
    ag_fill_circle(fx, fy, 4, VB_ROSE);
    ag_px(fx - 1, fy - 1, VB_WHITE);
    ag_rect(fx, fy - 5, 2, 2, VB_LIME);

    /* Bonus spinning diamond gem */
    if (sn.gem_active) {
        int gx = ax + sn.gem_x * SN_CELL + SN_CELL / 2;
        int gy = ay + sn.gem_y * SN_CELL + SN_CELL / 2;
        unsigned gcol = ((vb_frame_tick >> 2) & 1u) ? VB_GOLD : VB_PINK;
        ag_fill_circle(gx, gy, 7, ag_blend(VB_WELL, gcol, 95));
        ag_tri(gx, gy - 5, gx + 5, gy, gx, gy + 5, gcol);
        ag_tri(gx, gy - 5, gx - 5, gy, gx, gy + 5, ag_blend(gcol, VB_WHITE, 70));
        ag_px(gx, gy - 1, VB_WHITE);
    }

    /* Smooth interpolation ratio (0..256) */
    int frac = sn.step_ticks > 0 ? (sn.step_accum * 256) / sn.step_ticks : 256;
    if (sn.game_over || sn.victory) frac = 256;

    /* Draw snake from tail to head with smooth 60 FPS head & tail glide */
    for (int i = sn.len - 1; i >= 0; --i) {
        int gx = sn.sx[i];
        int gy = sn.sy[i];
        int px = ax + gx * SN_CELL;
        int py = ay + gy * SN_CELL;
        if (i == sn.len - 1 && sn.grow == 0 && !sn.game_over) {
            int ptx = ax + sn.prev_tail_x * SN_CELL;
            int pty = ay + sn.prev_tail_y * SN_CELL;
            px = ptx + (((px - ptx) * frac) >> 8);
            py = pty + (((py - pty) * frac) >> 8);
        } else if (i == 0 && sn.len > 1 && !sn.game_over && !sn.victory) {
            int phx = ax + sn.sx[1] * SN_CELL;
            int phy = ay + sn.sy[1] * SN_CELL;
            px = phx + (((px - phx) * frac) >> 8);
            py = phy + (((py - phy) * frac) >> 8);
        }
        int t = sn.len > 1 ? (i * 255) / (sn.len - 1) : 0;
        unsigned seg_col = ag_blend(VB_CYAN, VB_EMERALD, t);
        if (i > 0 && (i & 1)) seg_col = ag_blend(seg_col, 0x052e2bu, 40);
        int pad = (i == sn.len - 1) ? 3 : 1;
        ag_rect(px + pad, py + pad, SN_CELL - pad * 2, SN_CELL - pad * 2, seg_col);
        if (i == 0) {
            ag_frame(px + 1, py + 1, SN_CELL - 2, SN_CELL - 2, VB_WHITE);
            /* Eyes facing movement direction */
            int ex1 = px + 4, ey1 = py + 4, ex2 = px + 9, ey2 = py + 4;
            if (sn.dx > 0) { ex1 = px + 9; ey1 = py + 4; ex2 = px + 9; ey2 = py + 9; }
            else if (sn.dx < 0) { ex1 = px + 3; ey1 = py + 4; ex2 = px + 3; ey2 = py + 9; }
            else if (sn.dy > 0) { ex1 = px + 4; ey1 = py + 9; ex2 = px + 9; ey2 = py + 9; }
            else { ex1 = px + 4; ey1 = py + 3; ex2 = px + 9; ey2 = py + 3; }
            ag_rect(ex1, ey1, 2, 2, 0x050810u);
            ag_rect(ex2, ey2, 2, 2, 0x050810u);
        } else {
            ag_rect(px + 3, py + 3, 2, 2, ag_blend(seg_col, VB_WHITE, 120));
        }
    }

    vb_particles_draw(ox, oy, SN_AX, SN_AY, SN_AX + SN_AW, SN_AY + SN_AH);
    vb_popups_draw();

    /* Right HUD Sidebar */
    ag_panel(450, 34, 176, 298, VB_PANEL, VB_BORDER);
    ag_rect(451, 35, 174, 3, VB_EMERALD);
    ag_text(462, 45, "NEON SNAKE", VB_EMERALD);

    ag_panel(460, 60, 74, 38, VB_WELL, VB_BORDER);
    ag_text(466, 65, "SCORE", AG_MUTED);
    ag_text_int(466, 80, sn.score, VB_WHITE);

    ag_panel(540, 60, 76, 38, VB_WELL, VB_BORDER);
    ag_text(546, 65, "BEST", AG_MUTED);
    ag_text_int(546, 80, vb_high_scores[0], VB_GOLD);

    ag_panel(460, 104, 156, 44, VB_WELL, VB_BORDER);
    ag_text(466, 110, "LENGTH", AG_MUTED);
    ag_text_int(514, 110, sn.len, VB_CYAN);
    ag_text(552, 110, "SPD", AG_MUTED);
    ag_text_int(576, 110, sn.speed_lvl, VB_LIME);
    /* Speed meter */
    ag_rect(466, 128, 144, 10, 0x111a2au);
    for (int s = 0; s < 8; ++s) {
        unsigned sc = s < sn.speed_lvl
            ? ag_blend(VB_EMERALD, VB_ROSE, (s * 255) / 7) : 0x1c273eu;
        ag_rect(468 + s * 18, 130, 14, 6, sc);
    }

    /* Gem status box */
    ag_panel(460, 154, 156, 32, VB_WELL, sn.gem_active ? VB_PINK : VB_BORDER);
    if (sn.gem_active) {
        ag_text(466, 159, "BONUS GEM", VB_PINK);
        int bw = (sn.gem_timer * 144) / (sn.gem_max > 0 ? sn.gem_max : 1);
        ag_rect(466, 172, 144, 7, 0x1a1426u);
        ag_rect(466, 172, bw, 7, VB_GOLD);
    } else {
        int rem = 4 - (sn.apples_eaten % 4);
        ag_text(466, 160, "NEXT GEM IN", AG_MUTED);
        char gbuf[16];
        int gp = 0;
        vb_append_int(gbuf, &gp, (int)sizeof(gbuf), rem);
        vb_append_str(gbuf, &gp, (int)sizeof(gbuf), " APPLES");
        ag_text(466, 172, gbuf, VB_CYAN);
    }

    /* Clickable D-pad */
    ag_button(516, 196, 44, 22, "W UP", sn.dy < 0, VB_EMERALD, 0, 0, 0);
    ag_button(466, 222, 44, 22, "A <",  sn.dx < 0, VB_EMERALD, 0, 0, 0);
    ag_button(516, 222, 44, 22, "S DN", sn.dy > 0, VB_EMERALD, 0, 0, 0);
    ag_button(566, 222, 44, 22, "D >",  sn.dx > 0, VB_EMERALD, 0, 0, 0);

    ag_text(468, 254, "CLICK GRID TO STEER", AG_MUTED);
    ag_button(462, 276, 152, 20, "R  RESTART", 0, VB_CYAN, 0, 0, 0);
    ag_button(462, 302, 152, 20, vb_paused ? "P  RESUME" : "P  PAUSE",
              vb_paused, VB_AMBER, 0, 0, 0);

    /* Overlay for Game Over / Victory / Pause */
    if (sn.game_over || sn.victory) {
        ag_rect_a(SN_AX, SN_AY, SN_AW, SN_AH, 0x050812u, 180);
        int bx = SN_AX + 80, by = SN_AY + 76, bw = 260, bh = 128;
        ag_panel(bx, by, bw, bh, VB_PANEL, sn.victory ? VB_GOLD : VB_ROSE);
        vb_text_centered(bx + bw / 2, by + 16,
                         sn.victory ? "PERFECT CLEAR!" : "GAME OVER",
                         sn.victory ? VB_GOLD : VB_ROSE, 2);
        char sb[32];
        int p = 0;
        vb_append_str(sb, &p, (int)sizeof(sb), "SCORE: ");
        vb_append_int(sb, &p, (int)sizeof(sb), sn.score);
        vb_text_centered(bx + bw / 2, by + 48, sb, VB_WHITE, 1);
        if (sn.new_record) {
            vb_text_centered(bx + bw / 2, by + 64, "NEW HIGH SCORE SAVED!", VB_GOLD, 1);
        } else {
            p = 0;
            vb_append_str(sb, &p, (int)sizeof(sb), "BEST: ");
            vb_append_int(sb, &p, (int)sizeof(sb), vb_high_scores[0]);
            vb_text_centered(bx + bw / 2, by + 64, sb, AG_MUTED, 1);
        }
        ag_panel(bx + 42, by + 88, bw - 84, 24, VB_PANEL2, VB_EMERALD);
        vb_text_centered(bx + bw / 2, by + 96, "SPACE / R / CLICK RETRY", VB_EMERALD, 1);
    } else if (vb_paused) {
        ag_rect_a(SN_AX, SN_AY, SN_AW, SN_AH, 0x050812u, 145);
        vb_text_centered(SN_AX + SN_AW / 2, SN_AY + SN_AH / 2 - 10, "PAUSED", VB_AMBER, 2);
        vb_text_centered(SN_AX + SN_AW / 2, SN_AY + SN_AH / 2 + 14, "PRESS P TO RESUME", VB_WHITE, 1);
    }
}

/* ============================================================================
 * GAME 2: BRICK BREAKER (BREAKOUT)
 * ============================================================================ */

#define BK_AX      16
#define BK_AY      34
#define BK_AW      440
#define BK_AH      298
#define BK_COLS    10
#define BK_ROWS    7
#define BK_BRK_W   40
#define BK_BRK_H   13
#define BK_BRK_GX  42
#define BK_BRK_GY  15
#define BK_BRK_X0  (BK_AX + 11)
#define BK_BRK_Y0  (BK_AY + 22)
#define BK_PAD_Y   (BK_AY + BK_AH - 20)
#define BK_PAD_H   10
#define BK_MAX_BALLS 3
#define BK_TRAIL   8
#define BK_MAX_PWR 6

typedef struct {
    int active;
    int stuck;
    int x8, y8;
    int vx8, vy8;
    int trail_x[BK_TRAIL];
    int trail_y[BK_TRAIL];
    int trail_head;
} BkBall;

typedef struct {
    int active;
    int x, y8;
    int type; /* 0=WIDE, 1=MULTI, 2=BONUS */
} BkPower;

typedef struct {
    unsigned char hp[BK_ROWS][BK_COLS];
    unsigned char max_hp[BK_ROWS][BK_COLS];
    unsigned color[BK_ROWS][BK_COLS];
    int bricks_left;
    int pad_x8;
    int pad_vx8;
    int pad_target_x;
    int pad_use_target;
    int pad_w;
    int wide_timer;
    BkBall balls[BK_MAX_BALLS];
    BkPower pwrs[BK_MAX_PWR];
    int score;
    int lives;
    int level;
    int combo;
    int level_banner;
    int game_over;
    int new_record;
    int initialized;
} BreakoutState;

static BreakoutState bk;

static const unsigned bk_row_colors[BK_ROWS] = {
    VB_ROSE, VB_ORANGE, VB_AMBER, VB_LIME, VB_CYAN, VB_BLUE, VB_VIOLET
};

static void bk_spawn_ball(int x, int y, int vx8, int vy8, int stuck) {
    for (int i = 0; i < BK_MAX_BALLS; ++i) {
        if (!bk.balls[i].active) {
            BkBall *b = &bk.balls[i];
            b->active = 1;
            b->stuck = stuck;
            b->x8 = x << 8;
            b->y8 = y << 8;
            b->vx8 = vx8;
            b->vy8 = vy8;
            b->trail_head = 0;
            for (int t = 0; t < BK_TRAIL; ++t) {
                b->trail_x[t] = x;
                b->trail_y[t] = y;
            }
            return;
        }
    }
}

static void bk_load_level(int lvl) {
    bk.level = lvl;
    bk.bricks_left = 0;
    vu_memset(bk.hp, 0, sizeof(bk.hp));
    vu_memset(bk.max_hp, 0, sizeof(bk.max_hp));
    vu_memset(bk.pwrs, 0, sizeof(bk.pwrs));
    vu_memset(bk.balls, 0, sizeof(bk.balls));

    int pat = (lvl - 1) % 4;
    for (int r = 0; r < BK_ROWS; ++r) {
        for (int c = 0; c < BK_COLS; ++c) {
            int hp = 1;
            if (pat == 0) {
                /* Classic rainbow with reinforced top row */
                hp = (r == 0) ? 2 : 1;
            } else if (pat == 1) {
                /* Fortress pillars */
                if ((c == 0 || c == BK_COLS - 1) && r < 5) hp = 3;
                else if (r == 2 && (c >= 2 && c <= 7)) hp = 2;
                else if (r == 5 && (c == 4 || c == 5)) hp = 0;
                else hp = 1;
            } else if (pat == 2) {
                /* Diamond core */
                int d = ag_abs(c * 2 - 9) + ag_abs(r - 3) * 2;
                if (d > 10) hp = 0;
                else if (d <= 3) hp = 3;
                else if (d <= 6) hp = 2;
                else hp = 1;
            } else {
                /* Escalating checkerboard fortress */
                if (((r + c) & 1) == 0 && r < 4) hp = 2 + (lvl > 4 ? 1 : 0);
                else if (r == 0) hp = 3;
                else hp = 1;
            }
            if (lvl >= 5 && hp > 0 && hp < 3 && r < 2) hp++;
            bk.hp[r][c] = (unsigned char)hp;
            bk.max_hp[r][c] = (unsigned char)hp;
            if (hp == 3) bk.color[r][c] = VB_GOLD;
            else if (hp == 2) bk.color[r][c] = ag_blend(bk_row_colors[r], VB_WHITE, 60);
            else bk.color[r][c] = bk_row_colors[r];
            if (hp > 0) bk.bricks_left++;
        }
    }

    bk.pad_w = 72;
    bk.wide_timer = 0;
    bk.pad_x8 = (BK_AX + BK_AW / 2 - bk.pad_w / 2) << 8;
    bk.pad_vx8 = 0;
    bk.pad_use_target = 0;
    bk.combo = 0;
    bk.level_banner = 75;
    int spd = ag_min(640 + lvl * 55, 960);
    bk_spawn_ball(BK_AX + BK_AW / 2, BK_PAD_Y - 6, spd / 2, -spd, 1);
}

static void bk_reset(void) {
    vu_memset(&bk, 0, sizeof(bk));
    bk.initialized = 1;
    bk.lives = 3;
    bk_load_level(1);
}

static void bk_launch_balls(void) {
    for (int i = 0; i < BK_MAX_BALLS; ++i) {
        if (bk.balls[i].active && bk.balls[i].stuck) {
            bk.balls[i].stuck = 0;
            int spd = ag_min(660 + bk.level * 55, 980);
            int dir = (bk.pad_vx8 < -64) ? -1 : ((bk.pad_vx8 > 64) ? 1 : ((vb_rng() & 1u) ? 1 : -1));
            bk.balls[i].vx8 = dir * (spd * 55 / 100);
            bk.balls[i].vy8 = -spd;
        }
    }
}

static void bk_handle_key(int k) {
    char c = vb_lower(k);
    if (c == 'r') { bk_reset(); vb_particles_clear(); vb_popups_clear(); return; }
    if (bk.game_over) {
        if (c == ' ' || c == '\n') {
            bk_reset(); vb_particles_clear(); vb_popups_clear();
        }
        return;
    }
    if (c == 'a' || c == 'j') {
        bk.pad_use_target = 0;
        bk.pad_vx8 = -1650;
    } else if (c == 'd' || c == 'l') {
        bk.pad_use_target = 0;
        bk.pad_vx8 = 1650;
    } else if (c == ' ' || c == 'w' || c == '\n') {
        bk_launch_balls();
    }
}

static void bk_handle_click(int mx, int my) {
    if (bk.game_over) {
        if (ag_hit(mx, my, BK_AX, BK_AY, BK_AW, BK_AH)) {
            bk_reset(); vb_particles_clear(); vb_popups_clear();
            return;
        }
    }
    /* Sidebar buttons */
    if (ag_hit(mx, my, 478, 224, 66, 22)) { bk.pad_use_target = 0; bk.pad_vx8 = -1700; return; }
    if (ag_hit(mx, my, 550, 224, 66, 22)) { bk.pad_use_target = 0; bk.pad_vx8 = 1700; return; }
    if (ag_hit(mx, my, 478, 252, 138, 22)) { bk_launch_balls(); return; }
    if (ag_hit(mx, my, 478, 280, 138, 20)) {
        bk_reset(); vb_particles_clear(); vb_popups_clear(); return;
    }
    if (ag_hit(mx, my, 478, 304, 138, 20)) { vb_paused = !vb_paused; return; }

    /* Clicking inside arena glides paddle to mx and launches stuck ball */
    if (ag_hit(mx, my, BK_AX, BK_AY, BK_AW, BK_AH)) {
        bk.pad_target_x = ag_clamp(mx - bk.pad_w / 2, BK_AX + 2, BK_AX + BK_AW - bk.pad_w - 2);
        bk.pad_use_target = 1;
        bk_launch_balls();
    }
}

static void bk_spawn_powerup(int x, int y) {
    for (int i = 0; i < BK_MAX_PWR; ++i) {
        if (!bk.pwrs[i].active) {
            bk.pwrs[i].active = 1;
            bk.pwrs[i].x = x;
            bk.pwrs[i].y8 = y << 8;
            bk.pwrs[i].type = (int)(vb_rng() % 3u);
            return;
        }
    }
}

static void bk_tick(void) {
    if (!bk.initialized) bk_reset();
    if (bk.game_over) return;

    if (bk.level_banner > 0) bk.level_banner--;

    /* Wide paddle countdown */
    if (bk.wide_timer > 0) {
        if (--bk.wide_timer == 0) {
            int center = (bk.pad_x8 >> 8) + bk.pad_w / 2;
            bk.pad_w = 72;
            bk.pad_x8 = ag_clamp(center - bk.pad_w / 2, BK_AX + 2,
                                 BK_AX + BK_AW - bk.pad_w - 2) << 8;
        }
    }

    /* Paddle update */
    if (bk.pad_use_target) {
        int cur = bk.pad_x8 >> 8;
        int diff = bk.pad_target_x - cur;
        int step = ag_clamp(diff, -9, 9);
        bk.pad_x8 = (cur + step) << 8;
        bk.pad_vx8 = step << 7;
        if (ag_abs(diff) <= 2) {
            bk.pad_x8 = bk.pad_target_x << 8;
            bk.pad_use_target = 0;
            bk.pad_vx8 = 0;
        }
    } else {
        bk.pad_x8 += bk.pad_vx8;
        bk.pad_vx8 = (bk.pad_vx8 * 212) >> 8;
        if (ag_abs(bk.pad_vx8) < 20) bk.pad_vx8 = 0;
    }
    int min_px = (BK_AX + 2) << 8;
    int max_px = (BK_AX + BK_AW - bk.pad_w - 2) << 8;
    if (bk.pad_x8 < min_px) { bk.pad_x8 = min_px; bk.pad_vx8 = 0; }
    if (bk.pad_x8 > max_px) { bk.pad_x8 = max_px; bk.pad_vx8 = 0; }
    int pad_x = bk.pad_x8 >> 8;

    /* Update powerups */
    for (int i = 0; i < BK_MAX_PWR; ++i) {
        BkPower *pw = &bk.pwrs[i];
        if (!pw->active) continue;
        pw->y8 += 420;
        int py = pw->y8 >> 8;
        if (py >= BK_PAD_Y - 6 && py <= BK_PAD_Y + BK_PAD_H + 4 &&
            pw->x >= pad_x - 8 && pw->x <= pad_x + bk.pad_w + 8) {
            pw->active = 0;
            if (pw->type == 0) {
                /* Wide paddle */
                int center = pad_x + bk.pad_w / 2;
                bk.pad_w = 102;
                bk.wide_timer = 720;
                bk.pad_x8 = ag_clamp(center - bk.pad_w / 2, BK_AX + 2,
                                     BK_AX + BK_AW - bk.pad_w - 2) << 8;
                vb_spawn_popup(pw->x, BK_PAD_Y - 12, "WIDE PADDLE!", VB_LIME);
            } else if (pw->type == 1) {
                /* Multi-ball */
                int ref = -1;
                for (int b = 0; b < BK_MAX_BALLS; ++b)
                    if (bk.balls[b].active) { ref = b; break; }
                if (ref >= 0) {
                    BkBall *rb = &bk.balls[ref];
                    bk_spawn_ball(rb->x8 >> 8, rb->y8 >> 8,
                                  -rb->vx8 + 180, -ag_abs(rb->vy8), 0);
                }
                vb_spawn_popup(pw->x, BK_PAD_Y - 12, "MULTI-BALL!", VB_CYAN);
            } else {
                /* Bonus +150 or life */
                bk.score += 150;
                if (bk.lives < 5 && (bk.score % 600) < 150) {
                    bk.lives++;
                    vb_spawn_popup(pw->x, BK_PAD_Y - 12, "+1 LIFE!", VB_GOLD);
                } else {
                    vb_spawn_popup(pw->x, BK_PAD_Y - 12, "+150 BONUS", VB_GOLD);
                }
                if (vb_record_score(1, bk.score)) bk.new_record = 1;
            }
            vb_spawn_burst(pw->x, BK_PAD_Y, 12, 2, 22, 0, VB_CYAN, VB_GOLD);
        } else if (py > BK_AY + BK_AH) {
            pw->active = 0;
        }
    }

    /* Update balls (2 sub-steps per frame to prevent tunneling) */
    int active_balls = 0;
    for (int bi = 0; bi < BK_MAX_BALLS; ++bi) {
        BkBall *b = &bk.balls[bi];
        if (!b->active) continue;
        if (b->stuck) {
            b->x8 = (pad_x + bk.pad_w / 2) << 8;
            b->y8 = (BK_PAD_Y - 5) << 8;
            b->trail_x[b->trail_head] = b->x8 >> 8;
            b->trail_y[b->trail_head] = b->y8 >> 8;
            b->trail_head = (b->trail_head + 1) % BK_TRAIL;
            active_balls++;
            continue;
        }

        for (int sub = 0; sub < 2; ++sub) {
            b->x8 += b->vx8 >> 1;
            b->y8 += b->vy8 >> 1;
            int bx = b->x8 >> 8;
            int by = b->y8 >> 8;
            const int r = 4;

            /* Wall bounces */
            if (bx - r < BK_AX + 2) {
                b->x8 = (BK_AX + 2 + r) << 8;
                b->vx8 = ag_abs(b->vx8);
            } else if (bx + r > BK_AX + BK_AW - 2) {
                b->x8 = (BK_AX + BK_AW - 2 - r) << 8;
                b->vx8 = -ag_abs(b->vx8);
            }
            if (by - r < BK_AY + 2) {
                b->y8 = (BK_AY + 2 + r) << 8;
                b->vy8 = ag_abs(b->vy8);
            }

            /* Paddle collision */
            bx = b->x8 >> 8;
            by = b->y8 >> 8;
            if (b->vy8 > 0 &&
                by + r >= BK_PAD_Y && by - r <= BK_PAD_Y + BK_PAD_H &&
                bx + r >= pad_x && bx - r <= pad_x + bk.pad_w) {
                b->y8 = (BK_PAD_Y - r) << 8;
                int half = bk.pad_w / 2;
                int rel = ag_clamp(bx - (pad_x + half), -half, half);
                int spd = ag_min(700 + bk.level * 55 + bk.combo * 8, 1180);
                int nvx = (rel * spd) / (half > 1 ? half : 1);
                nvx = ag_clamp(nvx, -(spd * 85) / 100, (spd * 85) / 100);
                int nvx_sq = (nvx >> 4) * (nvx >> 4);
                int spd_sq = (spd >> 4) * (spd >> 4);
                int nvy = (int)ag_isqrt((unsigned)ag_max(spd_sq - nvx_sq, 64)) << 4;
                if (nvy < 320) nvy = 320;
                b->vx8 = nvx;
                b->vy8 = -nvy;
                bk.combo = 0;
                vb_spawn_burst(bx, BK_PAD_Y, 6, 2, 14, 0, VB_CYAN, VB_WHITE);
            }

            /* Brick collision (at most 1 brick per sub-step) */
            int hit_brick = 0;
            for (int row = 0; row < BK_ROWS && !hit_brick; ++row) {
                int ry0 = BK_BRK_Y0 + row * BK_BRK_GY;
                int ry1 = ry0 + BK_BRK_H;
                if (by + r < ry0 || by - r > ry1) continue;
                for (int col = 0; col < BK_COLS && !hit_brick; ++col) {
                    if (bk.hp[row][col] == 0) continue;
                    int rx0 = BK_BRK_X0 + col * BK_BRK_GX;
                    int rx1 = rx0 + BK_BRK_W;
                    if (bx + r < rx0 || bx - r > rx1) continue;

                    /* Reflect along axis of minimum penetration */
                    int ov_l = (bx + r) - rx0;
                    int ov_r = rx1 - (bx - r);
                    int ov_t = (by + r) - ry0;
                    int ov_b = ry1 - (by - r);
                    int min_x = ag_min(ov_l, ov_r);
                    int min_y = ag_min(ov_t, ov_b);
                    if (min_x < min_y) b->vx8 = -b->vx8;
                    else b->vy8 = -b->vy8;
                    if (ag_abs(b->vy8) < 280) b->vy8 = b->vy8 < 0 ? -280 : 280;

                    unsigned bcol = bk.color[row][col];
                    int cx = rx0 + BK_BRK_W / 2;
                    int cy = ry0 + BK_BRK_H / 2;
                    bk.hp[row][col]--;
                    bk.combo++;
                    int pts = (bk.hp[row][col] == 0 ? 25 : 10) + ag_min(bk.combo * 5, 50);
                    bk.score += pts;
                    if (vb_record_score(1, bk.score)) bk.new_record = 1;

                    if (bk.hp[row][col] == 0) {
                        bk.bricks_left--;
                        vb_spawn_burst(cx, cy, 12, 2, 24, 1, bcol, VB_WHITE);
                        vb_spawn_score_popup(cx, cy - 4, pts, bcol);
                        if ((vb_rng() % 100u) < 20u) bk_spawn_powerup(cx, cy);
                    } else {
                        vb_spawn_burst(cx, cy, 5, 2, 14, 0, VB_WHITE, bcol);
                    }
                    hit_brick = 1;
                }
            }

            /* Lost below bottom */
            if ((b->y8 >> 8) - r > BK_AY + BK_AH) {
                b->active = 0;
                break;
            }
        }

        if (b->active) {
            b->trail_x[b->trail_head] = b->x8 >> 8;
            b->trail_y[b->trail_head] = b->y8 >> 8;
            b->trail_head = (b->trail_head + 1) % BK_TRAIL;
            active_balls++;
        }
    }

    /* Check level clear */
    if (bk.bricks_left <= 0) {
        int bonus = 250 * bk.level;
        bk.score += bonus;
        if (vb_record_score(1, bk.score)) bk.new_record = 1;
        vb_spawn_burst(BK_AX + BK_AW / 2, BK_AY + 100, 36, 4, 42, 1, VB_GOLD, VB_CYAN);
        vb_spawn_popup(BK_AX + BK_AW / 2, BK_AY + 120, "LEVEL CLEAR!", VB_GOLD);
        vb_add_shake(8, 2);
        bk_load_level(bk.level + 1);
        return;
    }

    /* Check ball loss */
    if (active_balls == 0) {
        bk.lives--;
        bk.combo = 0;
        vb_add_shake(10, 3);
        if (bk.lives <= 0) {
            bk.game_over = 1;
            if (vb_record_score(1, bk.score)) bk.new_record = 1;
            vb_scores_save_persistent();
        } else {
            int spd = ag_min(640 + bk.level * 55, 960);
            bk_spawn_ball(pad_x + bk.pad_w / 2, BK_PAD_Y - 5, spd / 2, -spd, 1);
        }
    }
}

static void bk_draw(void) {
    int ox, oy;
    vb_shake_offset(&ox, &oy);
    int ax = BK_AX + ox;
    int ay = BK_AY + oy;

    /* Arena background */
    ag_panel(ax, ay, BK_AW, BK_AH, VB_WELL, VB_AMBER);
    ag_grad_v(ax + 1, ay + 1, BK_AW - 2, BK_AH - 2, 0x0b1020u, 0x060812u);

    /* Bricks */
    for (int r = 0; r < BK_ROWS; ++r) {
        for (int c = 0; c < BK_COLS; ++c) {
            int hp = bk.hp[r][c];
            if (hp == 0) continue;
            int bx = ax + (BK_BRK_X0 - BK_AX) + c * BK_BRK_GX;
            int by = ay + (BK_BRK_Y0 - BK_AY) + r * BK_BRK_GY;
            unsigned col = bk.color[r][c];
            if (hp < bk.max_hp[r][c]) {
                col = ag_blend(col, 0x1e293bu, 90);
            }
            vb_draw_bevel_block(bx, by, BK_BRK_W, BK_BRK_H, col);
            /* HP indicator pips for armored bricks */
            if (bk.max_hp[r][c] >= 2) {
                for (int p = 0; p < hp; ++p) {
                    ag_rect(bx + 5 + p * 8, by + 5, 5, 3, VB_WHITE);
                }
                if (hp < bk.max_hp[r][c]) {
                    /* Crack lines */
                    ag_line(bx + 18, by + 2, bx + 22, by + 6, 0x050810u);
                    ag_line(bx + 22, by + 6, bx + 19, by + 11, 0x050810u);
                }
            }
        }
    }

    /* Powerups */
    for (int i = 0; i < BK_MAX_PWR; ++i) {
        BkPower *pw = &bk.pwrs[i];
        if (!pw->active) continue;
        int px = pw->x + ox;
        int py = (pw->y8 >> 8) + oy;
        unsigned col = pw->type == 0 ? VB_LIME : (pw->type == 1 ? VB_CYAN : VB_GOLD);
        const char *lbl = pw->type == 0 ? "W" : (pw->type == 1 ? "M" : "+");
        ag_panel(px - 10, py - 6, 20, 12, ag_blend(VB_WELL, col, 120), col);
        ag_text(px - 2, py - 3, lbl, VB_WHITE);
    }

    /* Paddle */
    int px = (bk.pad_x8 >> 8) + ox;
    int py = BK_PAD_Y + oy;
    unsigned pcol = bk.wide_timer > 0 ? VB_LIME : VB_CYAN;
    ag_rect(px + 2, py, bk.pad_w - 4, BK_PAD_H, pcol);
    ag_rect(px, py + 2, bk.pad_w, BK_PAD_H - 4, pcol);
    ag_rect(px + 4, py + 1, bk.pad_w - 8, 2, VB_WHITE);
    ag_rect(px + 2, py + 2, 5, BK_PAD_H - 4, VB_AMBER);
    ag_rect(px + bk.pad_w - 7, py + 2, 5, BK_PAD_H - 4, VB_AMBER);

    /* Balls + fading trails */
    for (int bi = 0; bi < BK_MAX_BALLS; ++bi) {
        BkBall *b = &bk.balls[bi];
        if (!b->active) continue;
        for (int t = 0; t < BK_TRAIL; ++t) {
            int idx = (b->trail_head + t) % BK_TRAIL;
            int tx = b->trail_x[idx] + ox;
            int ty = b->trail_y[idx] + oy;
            int rad = 1 + (t * 3) / BK_TRAIL;
            int alpha = 30 + (t * 150) / BK_TRAIL;
            ag_rect_a(tx - rad, ty - rad, rad * 2, rad * 2, VB_CYAN, alpha);
        }
        int bx = (b->x8 >> 8) + ox;
        int by = (b->y8 >> 8) + oy;
        ag_fill_circle(bx, by, 4, VB_WHITE);
        ag_px(bx - 1, by - 1, VB_CYAN);
        if (b->stuck) {
            vb_text_centered(bx, py - 18, "SPACE OR CLICK TO LAUNCH", VB_AMBER, 1);
        }
    }

    vb_particles_draw(ox, oy, BK_AX, BK_AY, BK_AX + BK_AW, BK_AY + BK_AH);
    vb_popups_draw();

    if (bk.level_banner > 0 && !bk.game_over) {
        char lb[24];
        int p = 0;
        vb_append_str(lb, &p, (int)sizeof(lb), "LEVEL ");
        vb_append_int(lb, &p, (int)sizeof(lb), bk.level);
        vb_text_centered(BK_AX + BK_AW / 2, BK_AY + 186, lb, VB_GOLD, 2);
    }

    /* Right HUD Sidebar */
    ag_panel(468, 34, 158, 298, VB_PANEL, VB_BORDER);
    ag_rect(469, 35, 156, 3, VB_AMBER);
    ag_text(478, 45, "BRICK BREAKER", VB_AMBER);

    ag_panel(478, 60, 138, 34, VB_WELL, VB_BORDER);
    ag_text(484, 65, "SCORE", AG_MUTED);
    ag_text_int(484, 78, bk.score, VB_WHITE);
    ag_text(552, 65, "BEST", AG_MUTED);
    ag_text_int(552, 78, vb_high_scores[1], VB_GOLD);

    ag_panel(478, 100, 138, 36, VB_WELL, VB_BORDER);
    ag_text(484, 106, "LEVEL", AG_MUTED);
    ag_text_int(526, 106, bk.level, VB_CYAN);
    ag_text(484, 120, "BRICKS", AG_MUTED);
    ag_text_int(526, 120, bk.bricks_left, VB_ORANGE);

    /* Lives orbs */
    ag_panel(478, 142, 138, 30, VB_WELL, VB_BORDER);
    ag_text(484, 148, "LIVES", AG_MUTED);
    for (int l = 0; l < 5; ++l) {
        unsigned lc = l < bk.lives ? VB_ROSE : 0x202a3eu;
        ag_fill_circle(534 + l * 16, 157, 5, lc);
        if (l < bk.lives) ag_px(532 + l * 16, 155, VB_WHITE);
    }

    /* Wide powerup meter */
    ag_panel(478, 178, 138, 36, VB_WELL, bk.wide_timer > 0 ? VB_LIME : VB_BORDER);
    ag_text(484, 184, "POWERUPS", AG_MUTED);
    if (bk.wide_timer > 0) {
        int ww = (bk.wide_timer * 124) / 720;
        ag_rect(484, 198, 124, 8, 0x112018u);
        ag_rect(484, 198, ww, 8, VB_LIME);
    } else {
        ag_text(484, 198, "W:WIDE M:BALL +:PTS", AG_MUTED);
    }

    /* Clickable controls */
    ag_button(478, 224, 66, 22, "A LEFT", 0, VB_CYAN, 0, 0, 0);
    ag_button(550, 224, 66, 22, "D RGHT", 0, VB_CYAN, 0, 0, 0);
    ag_button(478, 252, 138, 22, "SPACE  LAUNCH", 0, VB_AMBER, 0, 0, 0);
    ag_button(478, 280, 138, 20, "R  RESTART", 0, VB_CYAN, 0, 0, 0);
    ag_button(478, 304, 138, 20, vb_paused ? "P  RESUME" : "P  PAUSE",
              vb_paused, VB_AMBER, 0, 0, 0);

    if (bk.game_over) {
        ag_rect_a(BK_AX, BK_AY, BK_AW, BK_AH, 0x050812u, 185);
        int bx = BK_AX + 90, by = BK_AY + 84, bw = 260, bh = 128;
        ag_panel(bx, by, bw, bh, VB_PANEL, VB_ROSE);
        vb_text_centered(bx + bw / 2, by + 16, "GAME OVER", VB_ROSE, 2);
        char sb[32];
        int p = 0;
        vb_append_str(sb, &p, (int)sizeof(sb), "SCORE: ");
        vb_append_int(sb, &p, (int)sizeof(sb), bk.score);
        vb_text_centered(bx + bw / 2, by + 48, sb, VB_WHITE, 1);
        if (bk.new_record) {
            vb_text_centered(bx + bw / 2, by + 64, "NEW HIGH SCORE SAVED!", VB_GOLD, 1);
        } else {
            p = 0;
            vb_append_str(sb, &p, (int)sizeof(sb), "REACHED LEVEL ");
            vb_append_int(sb, &p, (int)sizeof(sb), bk.level);
            vb_text_centered(bx + bw / 2, by + 64, sb, AG_MUTED, 1);
        }
        ag_panel(bx + 42, by + 88, bw - 84, 24, VB_PANEL2, VB_AMBER);
        vb_text_centered(bx + bw / 2, by + 96, "SPACE / R / CLICK RETRY", VB_AMBER, 1);
    } else if (vb_paused) {
        ag_rect_a(BK_AX, BK_AY, BK_AW, BK_AH, 0x050812u, 145);
        vb_text_centered(BK_AX + BK_AW / 2, BK_AY + BK_AH / 2 - 10, "PAUSED", VB_AMBER, 2);
        vb_text_centered(BK_AX + BK_AW / 2, BK_AY + BK_AH / 2 + 14, "PRESS P TO RESUME", VB_WHITE, 1);
    }
}

/* ============================================================================
 * GAME 3: BLOCKDROP (TETRIS-STYLE)
 * ============================================================================ */

#define TT_COLS  10
#define TT_ROWS  20
#define TT_CELL  15
#define TT_WX    182
#define TT_WY    34
#define TT_WW    (TT_COLS * TT_CELL)
#define TT_WH    (TT_ROWS * TT_CELL)

/* Standard 7 tetrominoes (I, O, T, S, Z, J, L), 4 clockwise rotations.
 * Bit (r * 4 + c) is set when cell (c, r) in the 4x4 box is occupied. */
static const unsigned short tt_masks[7][4] = {
    { 0x00F0u, 0x4444u, 0x0F00u, 0x2222u }, /* 0: I */
    { 0x0066u, 0x0066u, 0x0066u, 0x0066u }, /* 1: O */
    { 0x0072u, 0x0262u, 0x0270u, 0x0232u }, /* 2: T */
    { 0x0036u, 0x0462u, 0x0360u, 0x0231u }, /* 3: S */
    { 0x0063u, 0x0264u, 0x0630u, 0x0132u }, /* 4: Z */
    { 0x0071u, 0x0226u, 0x0470u, 0x0322u }, /* 5: J */
    { 0x0074u, 0x0622u, 0x0170u, 0x0223u }  /* 6: L */
};

static const unsigned tt_colors[7] = {
    VB_CYAN, VB_GOLD, VB_VIOLET, VB_LIME, VB_ROSE, VB_BLUE, VB_ORANGE
};

typedef struct {
    unsigned char board[TT_ROWS][TT_COLS]; /* 0 = empty, 1..7 = piece+1 */
    int bag[14];
    int bag_pos;
    int cur_type, cur_rot, cur_x, cur_y;
    int hold_type; /* -1 = empty */
    int hold_used;
    int drop_accum;
    int lock_timer;
    int lock_resets;
    int clear_mask; /* bitmask of rows being animated */
    int clear_timer;
    int score;
    int lines;
    int level;
    int combo;
    int line_stats[4]; /* singles, doubles, triples, tetrises */
    char event_msg[28];
    int event_timer;
    int game_over;
    int new_record;
    int initialized;
} TetrisState;

static TetrisState tt;

static void tt_fill_bag(int offset) {
    int tmp[7] = {0, 1, 2, 3, 4, 5, 6};
    for (int i = 6; i > 0; --i) {
        int j = (int)(vb_rng() % (unsigned)(i + 1));
        int t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t;
    }
    for (int i = 0; i < 7; ++i) tt.bag[offset + i] = tmp[i];
}

static int tt_pop_bag(void) {
    int p = tt.bag[tt.bag_pos++];
    if (tt.bag_pos >= 7) {
        for (int i = 0; i < 7; ++i) tt.bag[i] = tt.bag[7 + i];
        tt_fill_bag(7);
        tt.bag_pos -= 7;
    }
    return p;
}

static int tt_fits(int type, int rot, int px, int py) {
    unsigned short m = tt_masks[type][rot & 3];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (!(m & (1u << (r * 4 + c)))) continue;
            int bx = px + c;
            int by = py + r;
            if (bx < 0 || bx >= TT_COLS || by >= TT_ROWS) return 0;
            if (by >= 0 && tt.board[by][bx] != 0) return 0;
        }
    }
    return 1;
}

static int tt_gravity_ticks(void) {
    int t = 44 - (tt.level - 1) * 4;
    if (t < 4) t = 4;
    return t;
}

static void tt_spawn_next(void) {
    tt.cur_type = tt_pop_bag();
    tt.cur_rot = 0;
    tt.cur_x = 3;
    tt.cur_y = 0;
    tt.drop_accum = 0;
    tt.lock_timer = 0;
    tt.lock_resets = 0;
    tt.hold_used = 0;
    if (!tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x, tt.cur_y)) {
        if (tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x, -1)) {
            tt.cur_y = -1;
        } else {
            tt.game_over = 1;
            vb_add_shake(12, 3);
            if (vb_record_score(2, tt.score)) tt.new_record = 1;
            vb_scores_save_persistent();
        }
    }
}

static void tt_reset(void) {
    vu_memset(&tt, 0, sizeof(tt));
    tt.initialized = 1;
    tt.level = 1;
    tt.hold_type = -1;
    ag_scpy(tt.event_msg, "READY TO DROP", (int)sizeof(tt.event_msg));
    tt_fill_bag(0);
    tt_fill_bag(7);
    tt.bag_pos = 0;
    tt_spawn_next();
}

static void tt_lock_piece(void) {
    unsigned short m = tt_masks[tt.cur_type][tt.cur_rot & 3];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (!(m & (1u << (r * 4 + c)))) continue;
            int bx = tt.cur_x + c;
            int by = tt.cur_y + r;
            if (by >= 0 && by < TT_ROWS && bx >= 0 && bx < TT_COLS) {
                tt.board[by][bx] = (unsigned char)(tt.cur_type + 1);
            }
        }
    }

    /* Check completed lines */
    int mask = 0, cnt = 0;
    for (int y = 0; y < TT_ROWS; ++y) {
        int full = 1;
        for (int x = 0; x < TT_COLS; ++x) {
            if (tt.board[y][x] == 0) { full = 0; break; }
        }
        if (full) {
            mask |= (1 << y);
            cnt++;
            int wy = TT_WY + y * TT_CELL + TT_CELL / 2;
            for (int x = 0; x < TT_COLS; x += 2) {
                vb_spawn_burst(TT_WX + x * TT_CELL + 7, wy, 3, 2, 24, 0,
                               VB_CYAN, VB_GOLD);
            }
        }
    }

    if (cnt > 0) {
        tt.clear_mask = mask;
        tt.clear_timer = 16;
        tt.combo++;
        static const int base_pts[5] = {0, 100, 300, 500, 800};
        int cidx = ag_clamp(cnt, 1, 4);
        int pts = base_pts[cidx] * tt.level + (tt.combo > 1 ? 50 * tt.combo * tt.level : 0);
        tt.score += pts;
        tt.lines += cnt;
        tt.line_stats[cidx - 1]++;
        tt.level = 1 + tt.lines / 10;
        if (vb_record_score(2, tt.score)) tt.new_record = 1;

        static const char *const names[5] = {"", "SINGLE", "DOUBLE", "TRIPLE", "TETRIS!"};
        int p = 0;
        vb_append_str(tt.event_msg, &p, (int)sizeof(tt.event_msg), names[cidx]);
        vb_append_str(tt.event_msg, &p, (int)sizeof(tt.event_msg), " +");
        vb_append_int(tt.event_msg, &p, (int)sizeof(tt.event_msg), pts);
        tt.event_timer = 90;
        vb_spawn_popup(TT_WX + TT_WW / 2, TT_WY + 120, tt.event_msg,
                       cnt == 4 ? VB_GOLD : VB_CYAN);
        vb_add_shake(cnt == 4 ? 10 : 4, cnt == 4 ? 3 : 1);
    } else {
        tt.combo = 0;
        tt_spawn_next();
    }
}

static void tt_finish_clear(void) {
    int dst = TT_ROWS - 1;
    for (int src = TT_ROWS - 1; src >= 0; --src) {
        if (tt.clear_mask & (1 << src)) continue;
        if (dst != src) {
            for (int x = 0; x < TT_COLS; ++x) tt.board[dst][x] = tt.board[src][x];
        }
        dst--;
    }
    while (dst >= 0) {
        for (int x = 0; x < TT_COLS; ++x) tt.board[dst][x] = 0;
        dst--;
    }
    tt.clear_mask = 0;
    tt_spawn_next();
}

static int tt_move(int dx, int dy) {
    if (tt.game_over || tt.clear_timer > 0) return 0;
    if (tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x + dx, tt.cur_y + dy)) {
        tt.cur_x += dx;
        tt.cur_y += dy;
        if (dx != 0 && tt.lock_timer > 0 && tt.lock_resets < 8) {
            tt.lock_timer = 0;
            tt.lock_resets++;
        }
        return 1;
    }
    return 0;
}

static int tt_rotate(void) {
    if (tt.game_over || tt.clear_timer > 0) return 0;
    int nrot = (tt.cur_rot + 1) & 3;
    static const int kicks_x[6] = {0, -1, 1, -2, 2, 0};
    static const int kicks_y[6] = {0,  0, 0,  0, 0, -1};
    for (int k = 0; k < 6; ++k) {
        if (tt_fits(tt.cur_type, nrot, tt.cur_x + kicks_x[k], tt.cur_y + kicks_y[k])) {
            tt.cur_rot = nrot;
            tt.cur_x += kicks_x[k];
            tt.cur_y += kicks_y[k];
            if (tt.lock_timer > 0 && tt.lock_resets < 8) {
                tt.lock_timer = 0;
                tt.lock_resets++;
            }
            return 1;
        }
    }
    return 0;
}

static void tt_hard_drop(void) {
    if (tt.game_over || tt.clear_timer > 0) return;
    int dist = 0;
    while (tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x, tt.cur_y + 1)) {
        tt.cur_y++;
        dist++;
    }
    if (dist > 0) {
        tt.score += dist * 2;
        if (vb_record_score(2, tt.score)) tt.new_record = 1;
    }
    int px = TT_WX + (tt.cur_x + 2) * TT_CELL;
    int py = TT_WY + (tt.cur_y + 2) * TT_CELL;
    vb_spawn_burst(px, py, 8, 2, 14, 0, tt_colors[tt.cur_type], VB_WHITE);
    vb_add_shake(3, 1);
    tt_lock_piece();
}

static void tt_hold(void) {
    if (tt.game_over || tt.clear_timer > 0 || tt.hold_used) return;
    if (tt.hold_type < 0) {
        tt.hold_type = tt.cur_type;
        tt_spawn_next();
    } else {
        int tmp = tt.hold_type;
        tt.hold_type = tt.cur_type;
        tt.cur_type = tmp;
        tt.cur_rot = 0;
        tt.cur_x = 3;
        tt.cur_y = 0;
        tt.drop_accum = 0;
        tt.lock_timer = 0;
    }
    tt.hold_used = 1;
}

static void tt_handle_key(int k) {
    char c = vb_lower(k);
    if (c == 'r') { tt_reset(); vb_particles_clear(); vb_popups_clear(); return; }
    if (tt.game_over) {
        if (c == ' ' || c == '\n') {
            tt_reset(); vb_particles_clear(); vb_popups_clear();
        }
        return;
    }
    if (c == 'a' || c == 'j') {
        tt_move(-1, 0);
    } else if (c == 'd' || c == 'l') {
        tt_move(1, 0);
    } else if (c == 'w' || c == ' ' || c == 'i') {
        tt_rotate();
    } else if (c == 's' || c == 'k') {
        if (tt_move(0, 1)) {
            tt.score += 1;
            tt.drop_accum = 0;
            if (vb_record_score(2, tt.score)) tt.new_record = 1;
        }
    } else if (c == 'x' || c == '\n' || c == 'e') {
        tt_hard_drop();
    } else if (c == 'c' || c == 'h') {
        tt_hold();
    }
}

static void tt_handle_click(int mx, int my) {
    if (tt.game_over) {
        if (ag_hit(mx, my, TT_WX, TT_WY, TT_WW, TT_WH)) {
            tt_reset(); vb_particles_clear(); vb_popups_clear();
            return;
        }
    }
    /* Right-panel interactive buttons */
    if (ag_hit(mx, my, 356, 174, 80, 24)) { tt_move(-1, 0); return; }
    if (ag_hit(mx, my, 444, 174, 82, 24)) { tt_rotate(); return; }
    if (ag_hit(mx, my, 534, 174, 80, 24)) { tt_move(1, 0); return; }
    if (ag_hit(mx, my, 356, 206, 124, 24)) {
        if (tt_move(0, 1)) { tt.score += 1; tt.drop_accum = 0; }
        return;
    }
    if (ag_hit(mx, my, 490, 206, 124, 24)) { tt_hard_drop(); return; }
    if (ag_hit(mx, my, 356, 238, 124, 24)) { tt_hold(); return; }
    if (ag_hit(mx, my, 490, 238, 124, 24)) {
        tt_reset(); vb_particles_clear(); vb_popups_clear(); return;
    }

    /* Direct click inside well: left/right moves, center rotates */
    if (ag_hit(mx, my, TT_WX, TT_WY, TT_WW, TT_WH)) {
        int col = (mx - TT_WX) / TT_CELL;
        if (col < tt.cur_x + 1) tt_move(-1, 0);
        else if (col > tt.cur_x + 2) tt_move(1, 0);
        else tt_rotate();
    }
}

static void tt_tick(void) {
    if (!tt.initialized) tt_reset();
    if (tt.game_over) return;

    if (tt.event_timer > 0) tt.event_timer--;

    if (tt.clear_timer > 0) {
        if (--tt.clear_timer == 0) tt_finish_clear();
        return;
    }

    int grav = tt_gravity_ticks();
    tt.drop_accum++;
    if (tt.drop_accum >= grav) {
        tt.drop_accum = 0;
        if (tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x, tt.cur_y + 1)) {
            tt.cur_y++;
            tt.lock_timer = 0;
        }
    }

    /* Lock delay when resting on surface */
    if (!tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x, tt.cur_y + 1)) {
        tt.lock_timer++;
        if (tt.lock_timer >= 20) {
            tt_lock_piece();
        }
    } else {
        tt.lock_timer = 0;
    }
}

static void tt_draw_mini_piece(int cx, int cy, int type, int cell) {
    if (type < 0 || type > 6) return;
    unsigned short m = tt_masks[type][0];
    int min_c = 4, max_c = 0, min_r = 4, max_r = 0;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (m & (1u << (r * 4 + c))) {
                if (c < min_c) min_c = c;
                if (c > max_c) max_c = c;
                if (r < min_r) min_r = r;
                if (r > max_r) max_r = r;
            }
        }
    }
    int pw = (max_c - min_c + 1) * cell;
    int ph = (max_r - min_r + 1) * cell;
    int x0 = cx - pw / 2;
    int y0 = cy - ph / 2;
    for (int r = min_r; r <= max_r; ++r) {
        for (int c = min_c; c <= max_c; ++c) {
            if (m & (1u << (r * 4 + c))) {
                vb_draw_bevel_block(x0 + (c - min_c) * cell,
                                    y0 + (r - min_r) * cell,
                                    cell - 1, cell - 1, tt_colors[type]);
            }
        }
    }
}

static void tt_draw(void) {
    int ox, oy;
    vb_shake_offset(&ox, &oy);

    /* Left Panel: Stats & Hold */
    ag_panel(16, 34, 154, 300, VB_PANEL, VB_BORDER);
    ag_rect(17, 35, 152, 3, VB_VIOLET);
    ag_text(26, 45, "BLOCKDROP", VB_VIOLET);

    ag_panel(26, 60, 134, 34, VB_WELL, VB_BORDER);
    ag_text(32, 65, "SCORE", AG_MUTED);
    ag_text_int(32, 78, tt.score, VB_WHITE);

    ag_panel(26, 98, 134, 34, VB_WELL, VB_BORDER);
    ag_text(32, 103, "BEST", AG_MUTED);
    ag_text_int(32, 116, vb_high_scores[2], VB_GOLD);

    ag_panel(26, 138, 134, 44, VB_WELL, VB_BORDER);
    ag_text(32, 144, "LVL", AG_MUTED);
    ag_text_int(56, 144, tt.level, VB_CYAN);
    ag_text(88, 144, "LNS", AG_MUTED);
    ag_text_int(112, 144, tt.lines, VB_LIME);
    int prog = ((tt.lines % 10) * 120) / 10;
    ag_rect(32, 164, 120, 8, 0x111a2au);
    if (prog > 0) ag_rect(32, 164, prog, 8, VB_VIOLET);

    /* Hold box */
    ag_panel(26, 188, 134, 66, VB_WELL, tt.hold_used ? VB_BORDER : VB_CYAN);
    ag_text(32, 194, "HOLD [C]", tt.hold_used ? AG_MUTED : VB_CYAN);
    if (tt.hold_type >= 0) {
        tt_draw_mini_piece(93, 228, tt.hold_type, 12);
    } else {
        vb_text_centered(93, 224, "EMPTY", 0x3b4a68u, 1);
    }

    /* Line-clear counters */
    ag_panel(26, 260, 134, 66, VB_WELL, VB_BORDER);
    ag_text(32, 266, "LINE CLEARS", AG_MUTED);
    ag_text(32, 280, "1L:", AG_MUTED); ag_text_int(54, 280, tt.line_stats[0], VB_WHITE);
    ag_text(92, 280, "2L:", AG_MUTED); ag_text_int(114, 280, tt.line_stats[1], VB_CYAN);
    ag_text(32, 296, "3L:", AG_MUTED); ag_text_int(54, 296, tt.line_stats[2], VB_LIME);
    ag_text(92, 296, "4L:", AG_MUTED); ag_text_int(114, 296, tt.line_stats[3], VB_GOLD);
    ag_text(32, 312, "COMBO:", AG_MUTED); ag_text_int(74, 312, tt.combo, VB_PINK);

    /* Center Well */
    int wx = TT_WX + ox;
    int wy = TT_WY + oy;
    ag_panel(wx - 2, wy - 2, TT_WW + 4, TT_WH + 4, VB_WELL, VB_VIOLET);
    for (int x = 1; x < TT_COLS; ++x)
        ag_rect(wx + x * TT_CELL, wy, 1, TT_WH, 0x0e1524u);
    for (int y = 1; y < TT_ROWS; ++y)
        ag_rect(wx, wy + y * TT_CELL, TT_WW, 1, 0x0e1524u);

    /* Placed blocks + line-clear flash animation */
    for (int y = 0; y < TT_ROWS; ++y) {
        int clearing = (tt.clear_timer > 0) && ((tt.clear_mask & (1 << y)) != 0);
        for (int x = 0; x < TT_COLS; ++x) {
            unsigned char cell = tt.board[y][x];
            if (!cell) continue;
            int bx = wx + x * TT_CELL;
            int by = wy + y * TT_CELL;
            if (clearing) {
                unsigned fcol = ((tt.clear_timer >> 1) & 1) ? VB_WHITE : VB_CYAN;
                int shrink = (16 - tt.clear_timer) / 3;
                ag_rect(bx + shrink, by + shrink,
                        ag_max(TT_CELL - 1 - shrink * 2, 1),
                        ag_max(TT_CELL - 1 - shrink * 2, 1), fcol);
            } else {
                vb_draw_bevel_block(bx, by, TT_CELL - 1, TT_CELL - 1, tt_colors[cell - 1]);
            }
        }
        if (clearing && tt.clear_timer > 9) {
            ag_rect(wx, wy + y * TT_CELL + TT_CELL / 2 - 1, TT_WW, 3, VB_WHITE);
        }
    }

    /* Ghost piece & active piece */
    if (!tt.game_over && tt.clear_timer == 0) {
        int gy = tt.cur_y;
        while (tt_fits(tt.cur_type, tt.cur_rot, tt.cur_x, gy + 1)) gy++;
        unsigned short m = tt_masks[tt.cur_type][tt.cur_rot & 3];
        unsigned col = tt_colors[tt.cur_type];

        /* Ghost outline */
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                if (!(m & (1u << (r * 4 + c)))) continue;
                int bx = tt.cur_x + c;
                int by = gy + r;
                if (by >= 0 && by < TT_ROWS) {
                    int px = wx + bx * TT_CELL;
                    int py = wy + by * TT_CELL;
                    ag_rect_a(px + 1, py + 1, TT_CELL - 3, TT_CELL - 3, col, 48);
                    ag_frame(px + 1, py + 1, TT_CELL - 3, TT_CELL - 3, ag_blend(VB_WELL, col, 150));
                }
            }
        }

        /* Active falling piece */
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                if (!(m & (1u << (r * 4 + c)))) continue;
                int bx = tt.cur_x + c;
                int by = tt.cur_y + r;
                if (by >= 0 && by < TT_ROWS) {
                    vb_draw_bevel_block(wx + bx * TT_CELL, wy + by * TT_CELL,
                                        TT_CELL - 1, TT_CELL - 1, col);
                }
            }
        }
    }

    vb_particles_draw(ox, oy, TT_WX, TT_WY, TT_WX + TT_WW, TT_WY + TT_WH);
    vb_popups_draw();

    /* Right Panel: Next Previews & Controls */
    ag_panel(346, 34, 278, 300, VB_PANEL, VB_BORDER);
    ag_rect(347, 35, 276, 3, VB_CYAN);

    ag_panel(356, 44, 124, 84, VB_WELL, VB_CYAN);
    ag_text(364, 50, "NEXT", VB_CYAN);
    tt_draw_mini_piece(418, 92, tt.bag[tt.bag_pos], 14);

    ag_panel(490, 44, 124, 84, VB_WELL, VB_BORDER);
    ag_text(498, 50, "UPCOMING", AG_MUTED);
    tt_draw_mini_piece(552, 92, tt.bag[tt.bag_pos + 1], 12);

    ag_panel(356, 136, 258, 28, VB_WELL, tt.event_timer > 0 ? VB_GOLD : VB_BORDER);
    vb_text_centered(485, 146, tt.event_msg,
                     tt.event_timer > 0 ? VB_GOLD : AG_MUTED, 1);

    /* Clickable controls */
    ag_button(356, 174, 80, 24, "A  LEFT", 0, VB_CYAN, 0, 0, 0);
    ag_button(444, 174, 82, 24, "W/SPC ROT", 0, VB_VIOLET, 0, 0, 0);
    ag_button(534, 174, 80, 24, "D  RIGHT", 0, VB_CYAN, 0, 0, 0);
    ag_button(356, 206, 124, 24, "S  SOFT DROP", 0, VB_EMERALD, 0, 0, 0);
    ag_button(490, 206, 124, 24, "X  HARD DROP", 0, VB_AMBER, 0, 0, 0);
    ag_button(356, 238, 124, 24, "C  HOLD PIECE", 0, VB_BLUE, 0, 0, 0);
    ag_button(490, 238, 124, 24, "R  NEW GAME", 0, VB_ROSE, 0, 0, 0);

    ag_panel(356, 272, 258, 54, VB_WELL, VB_BORDER);
    ag_text(364, 279, "CONTROLS", VB_CYAN);
    ag_text(364, 293, "A/D: MOVE   W/SPACE: ROTATE", AG_MUTED);
    ag_text(364, 306, "S: SOFT   X/ENTER: HARD DROP", AG_MUTED);

    if (tt.game_over) {
        ag_rect_a(TT_WX, TT_WY, TT_WW, TT_WH, 0x050812u, 190);
        int bx = TT_WX - 40, by = TT_WY + 82, bw = TT_WW + 80, bh = 128;
        ag_panel(bx, by, bw, bh, VB_PANEL, VB_ROSE);
        vb_text_centered(bx + bw / 2, by + 16, "TOP OUT!", VB_ROSE, 2);
        char sb[32];
        int p = 0;
        vb_append_str(sb, &p, (int)sizeof(sb), "SCORE: ");
        vb_append_int(sb, &p, (int)sizeof(sb), tt.score);
        vb_text_centered(bx + bw / 2, by + 48, sb, VB_WHITE, 1);
        if (tt.new_record) {
            vb_text_centered(bx + bw / 2, by + 64, "NEW HIGH SCORE SAVED!", VB_GOLD, 1);
        } else {
            p = 0;
            vb_append_str(sb, &p, (int)sizeof(sb), "LINES: ");
            vb_append_int(sb, &p, (int)sizeof(sb), tt.lines);
            vb_text_centered(bx + bw / 2, by + 64, sb, AG_MUTED, 1);
        }
        ag_panel(bx + 26, by + 88, bw - 52, 24, VB_PANEL2, VB_VIOLET);
        vb_text_centered(bx + bw / 2, by + 96, "SPACE / R / CLICK RETRY", VB_VIOLET, 1);
    } else if (vb_paused) {
        ag_rect_a(TT_WX, TT_WY, TT_WW, TT_WH, 0x050812u, 150);
        vb_text_centered(TT_WX + TT_WW / 2, TT_WY + TT_WH / 2 - 10, "PAUSED", VB_AMBER, 2);
        vb_text_centered(TT_WX + TT_WW / 2, TT_WY + TT_WH / 2 + 14, "PRESS P", VB_WHITE, 1);
    }
}

/* ============================================================================
 * GAME 4: STARBLASTER (SPACE SHOOTER)
 * ============================================================================ */

#define SB_AX       16
#define SB_AY       34
#define SB_AW       456
#define SB_AH       298
#define SB_STARS    64
#define SB_MAX_EN   32
#define SB_MAX_PB   32
#define SB_MAX_EB   32
#define SB_MAX_PK   8
#define SB_MAX_RING 12

typedef struct {
    int x, y8;
    int speed8;
    unsigned color;
} SbStar;

typedef struct {
    int active;
    int type; /* 0=Scout, 1=Interceptor, 2=Cruiser, 3=Boss */
    int x8, y8;
    int base_x8;
    int hp, max_hp;
    int phase;
    int fire_cd;
    int flash;
} SbEnemy;

typedef struct {
    int active;
    int x8, y8;
    int vx8, vy8;
    unsigned color;
} SbBullet;

typedef struct {
    int active;
    int x, y8;
    int type; /* 0=Shield, 1=Weapon */
} SbPickup;

typedef struct {
    int active;
    int x, y;
    int rad, max_rad;
    unsigned color;
} SbRing;

typedef struct {
    SbStar stars[SB_STARS];
    SbEnemy enemies[SB_MAX_EN];
    SbBullet pbul[SB_MAX_PB];
    SbBullet ebul[SB_MAX_EB];
    SbPickup pickups[SB_MAX_PK];
    SbRing rings[SB_MAX_RING];
    int px8, py8;
    int pvx8, pvy8;
    int ptarget_x, ptarget_active;
    int shield;      /* 0..100 */
    int lives;       /* 1..5 */
    int weapon_lvl;  /* 1=Single, 2=Twin, 3=Spread */
    int auto_fire;
    int fire_cd;
    int invuln;
    int shield_flash;
    int score;
    int kills;
    int wave;
    int wave_banner;
    int wave_dir;
    int game_over;
    int new_record;
    int initialized;
} BlasterState;

static BlasterState sb;

static void sb_spawn_ring(int x, int y, int max_rad, unsigned color) {
    for (int i = 0; i < SB_MAX_RING; ++i) {
        if (!sb.rings[i].active) {
            sb.rings[i].active = 1;
            sb.rings[i].x = x;
            sb.rings[i].y = y;
            sb.rings[i].rad = 3;
            sb.rings[i].max_rad = max_rad;
            sb.rings[i].color = color;
            return;
        }
    }
}

static void sb_init_stars(void) {
    for (int i = 0; i < SB_STARS; ++i) {
        sb.stars[i].x = vb_rand_range(SB_AX + 2, SB_AX + SB_AW - 3);
        sb.stars[i].y8 = vb_rand_range(SB_AY + 2, SB_AY + SB_AH - 3) << 8;
        int layer = i % 3;
        sb.stars[i].speed8 = layer == 0 ? 110 : (layer == 1 ? 260 : 480);
        sb.stars[i].color = layer == 0 ? 0x334155u : (layer == 1 ? 0x7dd3fcu : VB_WHITE);
    }
}

static void sb_spawn_wave(int w) {
    sb.wave = w;
    sb.wave_banner = 80;
    sb.wave_dir = 1;
    vu_memset(sb.enemies, 0, sizeof(sb.enemies));
    vu_memset(sb.ebul, 0, sizeof(sb.ebul));

    int idx = 0;
    if ((w % 3) == 0) {
        /* Boss wave + escorts */
        SbEnemy *boss = &sb.enemies[idx++];
        boss->active = 1;
        boss->type = 3;
        boss->x8 = (SB_AX + SB_AW / 2) << 8;
        boss->base_x8 = boss->x8;
        boss->y8 = (SB_AY + 52) << 8;
        boss->hp = 18 + w * 4;
        boss->max_hp = boss->hp;
        boss->fire_cd = 45;

        for (int e = 0; e < 6 && idx < SB_MAX_EN; ++e) {
            SbEnemy *en = &sb.enemies[idx++];
            en->active = 1;
            en->type = (e == 0 || e == 5) ? 2 : 1;
            en->x8 = (SB_AX + 76 + e * 60) << 8;
            en->base_x8 = en->x8;
            en->y8 = (SB_AY + 102) << 8;
            en->hp = en->type == 2 ? 4 : 2;
            en->max_hp = en->hp;
            en->phase = e * 45;
            en->fire_cd = 50 + e * 14;
        }
    } else {
        int rows = ag_min(3 + (w / 3), 4);
        int cols = ag_min(6 + (w / 2), 8);
        int spacing = 46;
        int start_x = SB_AX + (SB_AW - (cols - 1) * spacing) / 2;
        for (int r = 0; r < rows && idx < SB_MAX_EN; ++r) {
            for (int c = 0; c < cols && idx < SB_MAX_EN; ++c) {
                SbEnemy *en = &sb.enemies[idx++];
                en->active = 1;
                if (r == 0 && w >= 2) en->type = 2;
                else if (r <= 1) en->type = 1;
                else en->type = 0;
                en->x8 = (start_x + c * spacing) << 8;
                en->base_x8 = en->x8;
                en->y8 = (SB_AY + 34 + r * 32) << 8;
                en->hp = en->type == 2 ? (3 + w / 4) : (en->type == 1 ? 2 : 1);
                en->max_hp = en->hp;
                en->phase = c * 35 + r * 70;
                en->fire_cd = vb_rand_range(40, 140);
            }
        }
    }
}

static void sb_reset(void) {
    vu_memset(&sb, 0, sizeof(sb));
    sb.initialized = 1;
    sb_init_stars();
    sb.px8 = (SB_AX + SB_AW / 2) << 8;
    sb.py8 = (SB_AY + SB_AH - 28) << 8;
    sb.shield = 100;
    sb.lives = 3;
    sb.weapon_lvl = 1;
    sb.auto_fire = 1;
    sb_spawn_wave(1);
}

static void sb_add_pbullet(int x, int y, int vx8, int vy8, unsigned col) {
    for (int i = 0; i < SB_MAX_PB; ++i) {
        if (!sb.pbul[i].active) {
            sb.pbul[i].active = 1;
            sb.pbul[i].x8 = x << 8;
            sb.pbul[i].y8 = y << 8;
            sb.pbul[i].vx8 = vx8;
            sb.pbul[i].vy8 = vy8;
            sb.pbul[i].color = col;
            return;
        }
    }
}

static void sb_add_ebullet(int x, int y, int vx8, int vy8, unsigned col) {
    for (int i = 0; i < SB_MAX_EB; ++i) {
        if (!sb.ebul[i].active) {
            sb.ebul[i].active = 1;
            sb.ebul[i].x8 = x << 8;
            sb.ebul[i].y8 = y << 8;
            sb.ebul[i].vx8 = vx8;
            sb.ebul[i].vy8 = vy8;
            sb.ebul[i].color = col;
            return;
        }
    }
}

static void sb_fire_player(int manual) {
    if (sb.game_over) return;
    if (manual && sb.fire_cd > 8) return;
    if (!manual && sb.fire_cd > 0) return;

    int px = sb.px8 >> 8;
    int py = (sb.py8 >> 8) - 10;
    if (sb.weapon_lvl == 1) {
        sb_add_pbullet(px, py, 0, -1750, VB_CYAN);
    } else if (sb.weapon_lvl == 2) {
        sb_add_pbullet(px - 7, py + 2, 0, -1800, VB_CYAN);
        sb_add_pbullet(px + 7, py + 2, 0, -1800, VB_CYAN);
    } else {
        sb_add_pbullet(px, py - 2, 0, -1850, VB_GOLD);
        sb_add_pbullet(px - 8, py + 3, -240, -1720, VB_CYAN);
        sb_add_pbullet(px + 8, py + 3,  240, -1720, VB_CYAN);
    }
    sb.fire_cd = manual ? 9 : 16;
    vb_spawn_particle(px, py, vb_rand_range(-80, 80), -200, 6, 2, 0, VB_WHITE);
}

static void sb_spawn_pickup(int x, int y) {
    for (int i = 0; i < SB_MAX_PK; ++i) {
        if (!sb.pickups[i].active) {
            sb.pickups[i].active = 1;
            sb.pickups[i].x = x;
            sb.pickups[i].y8 = y << 8;
            sb.pickups[i].type = (sb.shield < 70 || (vb_rng() & 1u)) ? 0 : 1;
            return;
        }
    }
}

static void sb_hit_player(void) {
    if (sb.invuln > 0 || sb.game_over) return;
    int px = sb.px8 >> 8;
    int py = sb.py8 >> 8;
    if (sb.shield > 0) {
        sb.shield = ag_max(sb.shield - 34, 0);
        sb.invuln = 40;
        sb.shield_flash = 18;
        sb_spawn_ring(px, py, 26, VB_CYAN);
        vb_spawn_burst(px, py, 14, 3, 22, 0, VB_CYAN, VB_WHITE);
        vb_add_shake(6, 2);
    } else {
        sb.lives--;
        sb.weapon_lvl = ag_max(sb.weapon_lvl - 1, 1);
        sb_spawn_ring(px, py, 34, VB_ROSE);
        vb_spawn_burst(px, py, 30, 4, 34, 0, VB_ROSE, VB_AMBER);
        vb_add_shake(12, 3);
        if (sb.lives <= 0) {
            sb.game_over = 1;
            if (vb_record_score(3, sb.score)) sb.new_record = 1;
            vb_scores_save_persistent();
        } else {
            sb.shield = 100;
            sb.invuln = 90;
        }
    }
}

static void sb_handle_key(int k) {
    char c = vb_lower(k);
    if (c == 'r') { sb_reset(); vb_particles_clear(); vb_popups_clear(); return; }
    if (sb.game_over) {
        if (c == ' ' || c == '\n') {
            sb_reset(); vb_particles_clear(); vb_popups_clear();
        }
        return;
    }
    if (c == 'a' || c == 'j') { sb.ptarget_active = 0; sb.pvx8 = -1550; }
    else if (c == 'd' || c == 'l') { sb.ptarget_active = 0; sb.pvx8 = 1550; }
    else if (c == 'w' || c == 'i') { sb.pvy8 = -1050; }
    else if (c == 's' || c == 'k') { sb.pvy8 = 1050; }
    else if (c == ' ' || c == '\n') { sb_fire_player(1); }
    else if (c == 'f') { sb.auto_fire = !sb.auto_fire; }
}

static void sb_handle_click(int mx, int my) {
    if (sb.game_over) {
        if (ag_hit(mx, my, SB_AX, SB_AY, SB_AW, SB_AH)) {
            sb_reset(); vb_particles_clear(); vb_popups_clear();
            return;
        }
    }
    /* Sidebar buttons */
    if (ag_hit(mx, my, 492, 224, 124, 22)) { sb.auto_fire = !sb.auto_fire; return; }
    if (ag_hit(mx, my, 492, 252, 124, 22)) { sb_fire_player(1); return; }
    if (ag_hit(mx, my, 492, 280, 124, 20)) {
        sb_reset(); vb_particles_clear(); vb_popups_clear(); return;
    }
    if (ag_hit(mx, my, 492, 304, 124, 20)) { vb_paused = !vb_paused; return; }

    /* Clicking inside arena glides ship toward mx and fires */
    if (ag_hit(mx, my, SB_AX, SB_AY, SB_AW, SB_AH)) {
        sb.ptarget_x = ag_clamp(mx, SB_AX + 18, SB_AX + SB_AW - 18);
        sb.ptarget_active = 1;
        sb_fire_player(1);
    }
}

static void sb_tick(void) {
    if (!sb.initialized) sb_reset();

    /* Starfield always animates */
    for (int i = 0; i < SB_STARS; ++i) {
        sb.stars[i].y8 += sb.stars[i].speed8;
        if ((sb.stars[i].y8 >> 8) >= SB_AY + SB_AH - 2) {
            sb.stars[i].y8 = (SB_AY + 2) << 8;
            sb.stars[i].x = vb_rand_range(SB_AX + 2, SB_AX + SB_AW - 3);
        }
    }

    /* Expanding shockwave rings */
    for (int i = 0; i < SB_MAX_RING; ++i) {
        if (!sb.rings[i].active) continue;
        sb.rings[i].rad += 2;
        if (sb.rings[i].rad >= sb.rings[i].max_rad) sb.rings[i].active = 0;
    }

    if (sb.game_over) return;

    if (sb.wave_banner > 0) sb.wave_banner--;
    if (sb.fire_cd > 0) sb.fire_cd--;
    if (sb.invuln > 0) sb.invuln--;
    if (sb.shield_flash > 0) sb.shield_flash--;

    /* Player movement */
    if (sb.ptarget_active) {
        int cur = sb.px8 >> 8;
        int diff = sb.ptarget_x - cur;
        int step = ag_clamp(diff, -7, 7);
        sb.px8 = (cur + step) << 8;
        if (ag_abs(diff) <= 2) sb.ptarget_active = 0;
    } else {
        sb.px8 += sb.pvx8;
        sb.pvx8 = (sb.pvx8 * 212) >> 8;
    }
    sb.py8 += sb.pvy8;
    sb.pvy8 = (sb.pvy8 * 212) >> 8;
    sb.px8 = ag_clamp(sb.px8, (SB_AX + 18) << 8, (SB_AX + SB_AW - 18) << 8);
    sb.py8 = ag_clamp(sb.py8, (SB_AY + 206) << 8, (SB_AY + SB_AH - 18) << 8);

    if (sb.auto_fire) sb_fire_player(0);

    int px = sb.px8 >> 8;
    int py = sb.py8 >> 8;

    /* Player bullets */
    for (int i = 0; i < SB_MAX_PB; ++i) {
        SbBullet *b = &sb.pbul[i];
        if (!b->active) continue;
        b->x8 += b->vx8;
        b->y8 += b->vy8;
        int bx = b->x8 >> 8;
        int by = b->y8 >> 8;
        if (bx < SB_AX || bx > SB_AX + SB_AW || by < SB_AY) {
            b->active = 0;
            continue;
        }
        /* Check hit against enemies */
        for (int e = 0; e < SB_MAX_EN; ++e) {
            SbEnemy *en = &sb.enemies[e];
            if (!en->active) continue;
            int ex = en->x8 >> 8;
            int ey = en->y8 >> 8;
            int hw = en->type == 3 ? 34 : (en->type == 2 ? 14 : 11);
            int hh = en->type == 3 ? 16 : 10;
            if (ag_abs(bx - ex) <= hw && ag_abs(by - ey) <= hh) {
                b->active = 0;
                en->hp--;
                en->flash = 5;
                vb_spawn_burst(bx, by, 5, 2, 12, 0, VB_CYAN, VB_WHITE);
                if (en->hp <= 0) {
                    en->active = 0;
                    sb.kills++;
                    int pts = en->type == 3 ? (500 + sb.wave * 100)
                            : (en->type == 2 ? 120 : (en->type == 1 ? 60 : 30));
                    sb.score += pts;
                    if (vb_record_score(3, sb.score)) sb.new_record = 1;
                    unsigned ec = en->type == 3 ? VB_GOLD
                                : (en->type == 2 ? VB_VIOLET
                                : (en->type == 1 ? VB_AMBER : VB_ROSE));
                    sb_spawn_ring(ex, ey, en->type == 3 ? 44 : 20, ec);
                    vb_spawn_burst(ex, ey, en->type == 3 ? 36 : 16,
                                   en->type == 3 ? 4 : 3, 28, 0, ec, VB_GOLD);
                    vb_spawn_score_popup(ex, ey - 6, pts, ec);
                    if (en->type == 3) vb_add_shake(12, 3);
                    else if (en->type == 2) vb_add_shake(4, 1);
                    if (en->type >= 2 || (vb_rng() % 100u) < 15u) {
                        sb_spawn_pickup(ex, ey);
                    }
                }
                break;
            }
        }
    }

    /* Update enemies */
    int alive = 0;
    int hit_edge = 0;
    int sweep_spd = ag_min(140 + sb.wave * 22, 340);
    for (int e = 0; e < SB_MAX_EN; ++e) {
        SbEnemy *en = &sb.enemies[e];
        if (!en->active) continue;
        alive++;
        if (en->flash > 0) en->flash--;
        en->phase += 3;

        if (en->type == 3) {
            /* Boss patrols smoothly */
            en->x8 += sb.wave_dir * 220;
            int ex = en->x8 >> 8;
            if (ex < SB_AX + 54) sb.wave_dir = 1;
            if (ex > SB_AX + SB_AW - 54) sb.wave_dir = -1;
            en->y8 = (SB_AY + 52 + (ag_sin256(en->phase) >> 4)) << 8;
        } else {
            en->base_x8 += sb.wave_dir * sweep_spd;
            int wob = en->type == 0 ? (ag_sin256(en->phase * 2) * 14) : 0;
            en->x8 = en->base_x8 + wob;
            int ex = en->x8 >> 8;
            if (ex < SB_AX + 22 || ex > SB_AX + SB_AW - 22) hit_edge = 1;
        }

        /* Enemy firing */
        if (--en->fire_cd <= 0) {
            int ex = en->x8 >> 8;
            int ey = (en->y8 >> 8) + 10;
            if (en->type == 3) {
                /* Boss twin + aimed bolt */
                sb_add_ebullet(ex - 22, ey + 4, -140, 560, VB_PINK);
                sb_add_ebullet(ex + 22, ey + 4,  140, 560, VB_PINK);
                int dx = px - ex, dy = ag_max(py - ey, 20);
                int dist = (int)ag_isqrt((unsigned)(dx * dx + dy * dy));
                if (dist < 1) dist = 1;
                sb_add_ebullet(ex, ey + 6, (dx * 620) / dist, (dy * 620) / dist, VB_GOLD);
                en->fire_cd = ag_max(32, 54 - sb.wave * 2);
            } else if (en->type == 2) {
                int dx = px - ex, dy = ag_max(py - ey, 20);
                int dist = (int)ag_isqrt((unsigned)(dx * dx + dy * dy));
                if (dist < 1) dist = 1;
                sb_add_ebullet(ex, ey, (dx * 540) / dist, (dy * 540) / dist, VB_VIOLET);
                en->fire_cd = ag_max(55, 110 - sb.wave * 5);
            } else {
                sb_add_ebullet(ex, ey, 0, ag_min(460 + sb.wave * 20, 740), VB_ORANGE);
                en->fire_cd = vb_rand_range(ag_max(70, 160 - sb.wave * 8), 210);
            }
        }

        /* Collision with player ship */
        if (ag_abs((en->x8 >> 8) - px) < 18 && ag_abs((en->y8 >> 8) - py) < 16) {
            sb_hit_player();
        }
    }

    if (hit_edge) {
        sb.wave_dir = -sb.wave_dir;
        for (int e = 0; e < SB_MAX_EN; ++e) {
            SbEnemy *en = &sb.enemies[e];
            if (en->active && en->type != 3) {
                en->y8 += 9 << 8;
                if ((en->y8 >> 8) > SB_AY + SB_AH - 54) {
                    en->y8 = (SB_AY + 46) << 8;
                }
            }
        }
    }

    /* Enemy bullets */
    for (int i = 0; i < SB_MAX_EB; ++i) {
        SbBullet *b = &sb.ebul[i];
        if (!b->active) continue;
        b->x8 += b->vx8;
        b->y8 += b->vy8;
        int bx = b->x8 >> 8;
        int by = b->y8 >> 8;
        if (bx < SB_AX || bx > SB_AX + SB_AW || by < SB_AY || by > SB_AY + SB_AH) {
            b->active = 0;
            continue;
        }
        if (ag_abs(bx - px) <= 11 && ag_abs(by - py) <= 10) {
            b->active = 0;
            sb_hit_player();
        }
    }

    /* Pickups */
    for (int i = 0; i < SB_MAX_PK; ++i) {
        SbPickup *pk = &sb.pickups[i];
        if (!pk->active) continue;
        pk->y8 += 360;
        int pky = pk->y8 >> 8;
        if (ag_abs(pk->x - px) <= 18 && ag_abs(pky - py) <= 16) {
            pk->active = 0;
            if (pk->type == 0) {
                sb.shield = ag_min(sb.shield + 35, 100);
                vb_spawn_popup(px, py - 14, "+35 SHIELD", VB_CYAN);
            } else {
                if (sb.weapon_lvl < 3) {
                    sb.weapon_lvl++;
                    vb_spawn_popup(px, py - 14,
                                   sb.weapon_lvl == 2 ? "TWIN LASERS!" : "TRIPLE SPREAD!",
                                   VB_GOLD);
                } else {
                    sb.score += 150;
                    if (vb_record_score(3, sb.score)) sb.new_record = 1;
                    vb_spawn_popup(px, py - 14, "+150 MAX PWR", VB_GOLD);
                }
            }
            vb_spawn_burst(px, py, 10, 2, 18, 0, VB_GOLD, VB_CYAN);
        } else if (pky > SB_AY + SB_AH) {
            pk->active = 0;
        }
    }

    /* Wave cleared */
    if (alive == 0) {
        int bonus = 200 * sb.wave;
        sb.score += bonus;
        sb.shield = ag_min(sb.shield + 25, 100);
        if (vb_record_score(3, sb.score)) sb.new_record = 1;
        vb_spawn_popup(SB_AX + SB_AW / 2, SB_AY + 140, "WAVE CLEARED!", VB_GOLD);
        sb_spawn_wave(sb.wave + 1);
    }
}

static void sb_draw_ship(int x, int y, int thrust) {
    /* Exhaust flame */
    int fl = 5 + (thrust & 3);
    ag_tri(x - 4, y + 8, x + 4, y + 8, x, y + 8 + fl, VB_ORANGE);
    ag_tri(x - 2, y + 8, x + 2, y + 8, x, y + 6 + fl, VB_GOLD);
    /* Wings & fuselage */
    ag_tri(x, y - 10, x - 13, y + 8, x + 13, y + 8, VB_BLUE);
    ag_tri(x, y - 10, x - 7, y + 7, x + 7, y + 7, VB_CYAN);
    ag_tri(x, y - 6, x - 3, y + 3, x + 3, y + 3, VB_WHITE);
    ag_rect(x - 11, y + 2, 2, 6, VB_ROSE);
    ag_rect(x + 9, y + 2, 2, 6, VB_ROSE);
}

static void sb_draw_enemy(const SbEnemy *en, int ox, int oy) {
    int x = (en->x8 >> 8) + ox;
    int y = (en->y8 >> 8) + oy;
    int fl = en->flash > 0;
    if (en->type == 0) {
        /* Scout diamond */
        unsigned c = fl ? VB_WHITE : VB_ROSE;
        ag_tri(x, y - 8, x - 10, y, x + 10, y, c);
        ag_tri(x, y + 8, x - 8, y, x + 8, y, ag_blend(c, 0x000000u, 80));
        ag_rect(x - 2, y - 2, 4, 3, VB_GOLD);
    } else if (en->type == 1) {
        /* Interceptor V-wing */
        unsigned c = fl ? VB_WHITE : VB_AMBER;
        ag_tri(x, y + 9, x - 12, y - 6, x + 12, y - 6, c);
        ag_tri(x, y + 4, x - 6, y - 6, x + 6, y - 6, VB_WELL);
        ag_rect(x - 3, y - 3, 6, 5, VB_ROSE);
    } else if (en->type == 2) {
        /* Heavy Cruiser */
        unsigned c = fl ? VB_WHITE : VB_VIOLET;
        ag_rect(x - 13, y - 6, 26, 12, c);
        ag_tri(x - 13, y + 6, x + 13, y + 6, x, y + 12, ag_blend(c, VB_PINK, 100));
        ag_rect(x - 8, y - 3, 16, 4, VB_CYAN);
        ag_rect(x - 11, y + 4, 4, 4, VB_GOLD);
        ag_rect(x + 7, y + 4, 4, 4, VB_GOLD);
    } else {
        /* Wave Boss Dreadnought */
        unsigned c = fl ? VB_WHITE : VB_ROSE;
        ag_rect(x - 34, y - 12, 68, 22, ag_blend(c, VB_VIOLET, 120));
        ag_tri(x - 34, y + 10, x + 34, y + 10, x, y + 20, c);
        ag_rect(x - 26, y - 6, 52, 8, 0x1e293bu);
        ag_rect(x - 22, y - 4, 44, 4, VB_GOLD);
        ag_rect(x - 26, y + 8, 6, 8, VB_PINK);
        ag_rect(x + 20, y + 8, 6, 8, VB_PINK);
        /* Boss health bar at top of arena */
        int bw = (en->hp * 220) / (en->max_hp > 0 ? en->max_hp : 1);
        ag_panel(SB_AX + 118, SB_AY + 6, 224, 12, VB_WELL, VB_ROSE);
        if (bw > 0) ag_rect(SB_AX + 120, SB_AY + 8, bw, 8, VB_ROSE);
        vb_text_centered(SB_AX + 230, SB_AY + 9, "DREADNOUGHT BOSS", VB_WHITE, 1);
    }
}

static void sb_draw(void) {
    int ox, oy;
    vb_shake_offset(&ox, &oy);
    int ax = SB_AX + ox;
    int ay = SB_AY + oy;

    /* Space arena */
    ag_panel(ax, ay, SB_AW, SB_AH, 0x050814u, VB_ROSE);
    ag_grad_v(ax + 1, ay + 1, SB_AW - 2, SB_AH - 2, 0x050814u, 0x0c1328u);

    /* Parallax starfield */
    for (int i = 0; i < SB_STARS; ++i) {
        int sx = sb.stars[i].x + ox;
        int sy = (sb.stars[i].y8 >> 8) + oy;
        if (sx > ax + 1 && sx < ax + SB_AW - 2 && sy > ay + 1 && sy < ay + SB_AH - 2) {
            ag_px(sx, sy, sb.stars[i].color);
            if (sb.stars[i].speed8 >= 400) ag_px(sx, sy - 1, 0x64748bu);
        }
    }

    /* Expanding explosion rings */
    for (int i = 0; i < SB_MAX_RING; ++i) {
        if (!sb.rings[i].active) continue;
        ag_circle(sb.rings[i].x + ox, sb.rings[i].y + oy,
                  sb.rings[i].rad, sb.rings[i].color);
    }

    /* Pickups */
    for (int i = 0; i < SB_MAX_PK; ++i) {
        SbPickup *pk = &sb.pickups[i];
        if (!pk->active) continue;
        int x = pk->x + ox;
        int y = (pk->y8 >> 8) + oy;
        unsigned col = pk->type == 0 ? VB_CYAN : VB_GOLD;
        ag_panel(x - 8, y - 6, 16, 12, ag_blend(VB_WELL, col, 120), col);
        ag_text(x - 2, y - 3, pk->type == 0 ? "S" : "P", VB_WHITE);
    }

    /* Enemies */
    for (int e = 0; e < SB_MAX_EN; ++e) {
        if (sb.enemies[e].active) sb_draw_enemy(&sb.enemies[e], ox, oy);
    }

    /* Bullets */
    for (int i = 0; i < SB_MAX_PB; ++i) {
        SbBullet *b = &sb.pbul[i];
        if (!b->active) continue;
        int bx = (b->x8 >> 8) + ox;
        int by = (b->y8 >> 8) + oy;
        ag_rect(bx - 1, by - 5, 3, 9, b->color);
        ag_rect(bx, by - 4, 1, 6, VB_WHITE);
    }
    for (int i = 0; i < SB_MAX_EB; ++i) {
        SbBullet *b = &sb.ebul[i];
        if (!b->active) continue;
        int bx = (b->x8 >> 8) + ox;
        int by = (b->y8 >> 8) + oy;
        ag_fill_circle(bx, by, 3, b->color);
        ag_px(bx, by, VB_WHITE);
    }

    /* Player ship + shield aura */
    if (!sb.game_over) {
        int px = (sb.px8 >> 8) + ox;
        int py = (sb.py8 >> 8) + oy;
        if (sb.invuln == 0 || ((sb.invuln >> 2) & 1)) {
            sb_draw_ship(px, py, (int)vb_frame_tick);
        }
        if (sb.shield > 0) {
            unsigned scol = sb.shield_flash > 0 ? VB_WHITE
                          : ag_blend(VB_WELL, VB_CYAN, 70 + sb.shield);
            ag_circle(px, py, 16, scol);
        }
    }

    vb_particles_draw(ox, oy, SB_AX, SB_AY, SB_AX + SB_AW, SB_AY + SB_AH);
    vb_popups_draw();

    if (sb.wave_banner > 0 && !sb.game_over) {
        char wb[28];
        int p = 0;
        vb_append_str(wb, &p, (int)sizeof(wb), (sb.wave % 3) == 0 ? "BOSS WAVE " : "WAVE ");
        vb_append_int(wb, &p, (int)sizeof(wb), sb.wave);
        vb_text_centered(SB_AX + SB_AW / 2, SB_AY + 148, wb,
                         (sb.wave % 3) == 0 ? VB_ROSE : VB_CYAN, 2);
    }

    /* Right HUD Sidebar */
    ag_panel(482, 34, 144, 298, VB_PANEL, VB_BORDER);
    ag_rect(483, 35, 142, 3, VB_ROSE);
    ag_text(492, 45, "STARBLASTER", VB_ROSE);

    ag_panel(492, 60, 124, 34, VB_WELL, VB_BORDER);
    ag_text(498, 65, "SCORE", AG_MUTED);
    ag_text_int(498, 78, sb.score, VB_WHITE);
    ag_text(560, 65, "BEST", AG_MUTED);
    ag_text_int(560, 78, vb_high_scores[3], VB_GOLD);

    ag_panel(492, 98, 124, 34, VB_WELL, VB_BORDER);
    ag_text(498, 104, "WAVE", AG_MUTED);
    ag_text_int(532, 104, sb.wave, VB_CYAN);
    ag_text(498, 118, "KILLS", AG_MUTED);
    ag_text_int(536, 118, sb.kills, VB_LIME);

    /* Shield bar */
    ag_panel(492, 138, 124, 30, VB_WELL, sb.shield > 30 ? VB_CYAN : VB_ROSE);
    ag_text(498, 143, "SHIELD", sb.shield > 30 ? VB_CYAN : VB_ROSE);
    ag_text_int(584, 143, sb.shield, VB_WHITE);
    ag_rect(498, 155, 112, 8, 0x111a2au);
    int sw = (sb.shield * 112) / 100;
    if (sw > 0) ag_rect(498, 155, sw, 8, sb.shield > 30 ? VB_CYAN : VB_ROSE);

    /* Hull & Weapon */
    ag_panel(492, 174, 124, 44, VB_WELL, VB_BORDER);
    ag_text(498, 180, "HULL", AG_MUTED);
    for (int l = 0; l < 4; ++l) {
        unsigned lc = l < sb.lives ? VB_LIME : 0x202a3eu;
        ag_tri(538 + l * 18, 180, 533 + l * 18, 189, 543 + l * 18, 189, lc);
    }
    ag_text(498, 198, "WPN:", AG_MUTED);
    const char *wstr = sb.weapon_lvl == 1 ? "SINGLE"
                     : (sb.weapon_lvl == 2 ? "TWIN" : "SPREAD");
    ag_text(528, 198, wstr, VB_GOLD);

    /* Clickable controls */
    ag_button(492, 224, 124, 22, sb.auto_fire ? "F  AUTO: ON" : "F  AUTO: OFF",
              sb.auto_fire, VB_CYAN, 0, 0, 0);
    ag_button(492, 252, 124, 22, "SPACE  FIRE", 0, VB_ROSE, 0, 0, 0);
    ag_button(492, 280, 124, 20, "R  RESTART", 0, VB_AMBER, 0, 0, 0);
    ag_button(492, 304, 124, 20, vb_paused ? "P  RESUME" : "P  PAUSE",
              vb_paused, VB_AMBER, 0, 0, 0);

    if (sb.game_over) {
        ag_rect_a(SB_AX, SB_AY, SB_AW, SB_AH, 0x050812u, 190);
        int bx = SB_AX + 98, by = SB_AY + 84, bw = 260, bh = 128;
        ag_panel(bx, by, bw, bh, VB_PANEL, VB_ROSE);
        vb_text_centered(bx + bw / 2, by + 16, "SHIP DESTROYED", VB_ROSE, 2);
        char sb_txt[32];
        int p = 0;
        vb_append_str(sb_txt, &p, (int)sizeof(sb_txt), "SCORE: ");
        vb_append_int(sb_txt, &p, (int)sizeof(sb_txt), sb.score);
        vb_text_centered(bx + bw / 2, by + 48, sb_txt, VB_WHITE, 1);
        if (sb.new_record) {
            vb_text_centered(bx + bw / 2, by + 64, "NEW HIGH SCORE SAVED!", VB_GOLD, 1);
        } else {
            p = 0;
            vb_append_str(sb_txt, &p, (int)sizeof(sb_txt), "REACHED WAVE ");
            vb_append_int(sb_txt, &p, (int)sizeof(sb_txt), sb.wave);
            vb_text_centered(bx + bw / 2, by + 64, sb_txt, AG_MUTED, 1);
        }
        ag_panel(bx + 42, by + 88, bw - 84, 24, VB_PANEL2, VB_ROSE);
        vb_text_centered(bx + bw / 2, by + 96, "SPACE / R / CLICK RETRY", VB_ROSE, 1);
    } else if (vb_paused) {
        ag_rect_a(SB_AX, SB_AY, SB_AW, SB_AH, 0x050812u, 150);
        vb_text_centered(SB_AX + SB_AW / 2, SB_AY + SB_AH / 2 - 10, "PAUSED", VB_AMBER, 2);
        vb_text_centered(SB_AX + SB_AW / 2, SB_AY + SB_AH / 2 + 14, "PRESS P TO RESUME", VB_WHITE, 1);
    }
}

/* ============================================================================
 * SLEEK ARCADE LAUNCHER MENU + LIVE MINIATURE PREVIEWS
 * ============================================================================ */

static void vb_draw_card_preview(int game_idx, int x, int y, int w, int h) {
    ag_panel(x, y, w, h, VB_WELL, ag_blend(VB_BORDER, vb_game_accent[game_idx], 110));
    unsigned t = vb_frame_tick;

    if (game_idx == 0) {
        /* Animated Neon Snake mini preview */
        for (int gx = 10; gx < w; gx += 10) ag_rect(x + gx, y + 1, 1, h - 2, 0x0e1828u);
        for (int gy = 10; gy < h; gy += 10) ag_rect(x + 1, y + gy, w - 2, 1, 0x0e1828u);
        int head_i = (int)((t >> 2) % 24u);
        for (int s = 0; s < 8; ++s) {
            int p = (head_i - s + 24) % 24;
            int sx, sy;
            if (p < 8) { sx = 12 + p * 9; sy = 20; }
            else if (p < 12) { sx = 75; sy = 20 + (p - 7) * 9; }
            else if (p < 20) { sx = 75 - (p - 11) * 9; sy = 65; }
            else { sx = 12; sy = 65 - (p - 19) * 9; }
            unsigned sc = ag_blend(VB_CYAN, VB_EMERALD, (s * 255) / 7);
            ag_rect(x + sx, y + sy, 8, 8, sc);
            if (s == 0) ag_frame(x + sx, y + sy, 8, 8, VB_WHITE);
        }
        ag_fill_circle(x + 54, y + 44, 4, VB_ROSE);
        ag_tri(x + 84, y + 36, x + 89, y + 41, x + 84, y + 46, VB_GOLD);
        ag_tri(x + 84, y + 36, x + 79, y + 41, x + 84, y + 46, VB_PINK);
    } else if (game_idx == 1) {
        /* Animated Brick Breaker mini preview */
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 6; ++c) {
                if ((r == 3 && (c == 2 || c == 3))) continue;
                ag_rect(x + 7 + c * 15, y + 8 + r * 8, 13, 6, bk_row_colors[r]);
            }
        }
        int bx = x + 16 + ag_abs((int)((t * 2u) % 144u) - 72);
        int by = y + 42 + ag_abs((int)((t * 3u) % 68u) - 34);
        ag_fill_circle(bx - 3, by - 2, 2, ag_blend(VB_WELL, VB_CYAN, 110));
        ag_fill_circle(bx, by, 3, VB_WHITE);
        int px = ag_clamp(bx - 16, x + 6, x + w - 38);
        ag_rect(px, y + h - 12, 32, 5, VB_CYAN);
        ag_rect(px + 2, y + h - 11, 28, 2, VB_WHITE);
    } else if (game_idx == 2) {
        /* Animated BlockDrop mini preview */
        int wx = x + 22, wy = y + 6, cs = 8;
        ag_panel(wx - 1, wy - 1, 60, 78, 0x050812u, VB_VIOLET);
        /* Bottom stack */
        static const unsigned char stack[3][7] = {
            {1, 1, 0, 5, 0, 7, 7},
            {2, 2, 3, 5, 6, 7, 4},
            {2, 2, 3, 3, 6, 6, 4}
        };
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 7; ++c) {
                if (stack[r][c]) {
                    ag_rect(wx + 2 + c * cs, wy + 52 + r * cs, cs - 1, cs - 1,
                            tt_colors[stack[r][c] - 1]);
                }
            }
        }
        /* Falling T-piece */
        int dy = (int)((t >> 2) % 40u);
        int fy = wy + 4 + dy;
        ag_rect(wx + 26, fy, cs - 1, cs - 1, VB_VIOLET);
        ag_rect(wx + 18, fy + cs, cs - 1, cs - 1, VB_VIOLET);
        ag_rect(wx + 26, fy + cs, cs - 1, cs - 1, VB_VIOLET);
        ag_rect(wx + 34, fy + cs, cs - 1, cs - 1, VB_VIOLET);
    } else {
        /* Animated StarBlaster mini preview */
        for (int s = 0; s < 14; ++s) {
            int sx = x + 6 + ((s * 29) % (w - 12));
            int sy = y + 4 + ((s * 17 + (int)(t * (unsigned)(1 + (s & 1)))) % (h - 8));
            ag_px(sx, sy, (s & 1) ? VB_WHITE : 0x64748bu);
        }
        int wob = ag_sin256((int)(t * 4u)) >> 4;
        for (int e = 0; e < 3; ++e) {
            int ex = x + 22 + e * 28 + wob / 2;
            int ey = y + 18 + (e == 1 ? 8 : 0);
            ag_tri(ex, ey + 6, ex - 7, ey - 4, ex + 7, ey - 4, e == 1 ? VB_AMBER : VB_ROSE);
        }
        int sx = x + w / 2 + (ag_cos256((int)(t * 3u)) >> 4);
        int sy = y + h - 14;
        int ly = y + h - 22 - (int)((t * 3u) % 48u);
        ag_rect(sx - 1, ly, 2, 7, VB_CYAN);
        ag_tri(sx, sy - 7, sx - 8, sy + 5, sx + 8, sy + 5, VB_CYAN);
        ag_tri(sx, sy - 4, sx - 3, sy + 2, sx + 3, sy + 2, VB_WHITE);
    }
}

static void vb_draw_menu(void) {
    /* Deep cosmic gradient background */
    ag_grad_v(0, TOPBAR_H, AG_W, AG_H - TOPBAR_H - STATUSBAR_H, 0x080c18u, 0x131a30u);

    /* Subtle animated background stars */
    for (int i = 0; i < 36; ++i) {
        int sx = (i * 53 + 17) % AG_W;
        int sy = TOPBAR_H + 4 + ((i * 29 + (int)(vb_frame_tick >> 2)) % 220);
        unsigned sc = (i & 3) == 0 ? VB_CYAN : ((i & 1) ? 0x475569u : 0x1e293bu);
        ag_px(sx, sy, sc);
    }

    /* Retro neon perspective horizon grid along bottom */
    int hy = 276;
    ag_rect(0, hy, AG_W, 1, 0x263458u);
    for (int r = 1; r <= 6; ++r) {
        int off = (r * r * 2 + (int)((vb_frame_tick >> 1) % 12u));
        int ly = hy + off;
        if (ly < AG_H - STATUSBAR_H) {
            ag_rect(0, ly, AG_W, 1, ag_blend(0x131a30u, VB_VIOLET, 40 + r * 12));
        }
    }
    for (int c = -8; c <= 8; ++c) {
        ag_line(AG_W / 2 + c * 28, hy, AG_W / 2 + c * 84, AG_H - STATUSBAR_H - 1, 0x1e2645u);
    }

    /* Hero Title Banner */
    ag_text_s(24, 38, "VIBEBOX", 0x1e1038u, 3);
    ag_text_s(22, 36, "VIBEBOX", VB_CYAN, 3);
    ag_panel(158, 37, 82, 20, 0x1a1430u, VB_VIOLET);
    ag_text(166, 44, "4-IN-1 HUB", VB_PINK);
    ag_text(22, 65, "NATIVE X86-64 60FPS ARCADE COLLECTION", AG_MUTED);

    /* Total Arcade Score Card (top-right) */
    int total_score = vb_high_scores[0] + vb_high_scores[1] +
                      vb_high_scores[2] + vb_high_scores[3];
    ag_panel(406, 33, 218, 48, VB_PANEL, VB_BORDER);
    ag_rect(407, 34, 3, 46, VB_GOLD);
    ag_text(416, 39, "TOTAL HIGH SCORE", AG_MUTED);
    ag_text_int(416, 52, total_score, VB_GOLD);
    ag_text(416, 67, "PERSISTENT: vibebox.scores", 0x64748bu);
    ag_button(552, 42, 64, 22, "SAVE", 0, VB_EMERALD, 0, 0, 0);

    /* 2x2 Interactive Game Cards */
    static const char *const card_sub[NUM_GAMES] = {
        "GLOWING GRID + BONUS GEMS",
        "MULTI-HP BRICKS + POWERUPS",
        "7-BAG TETROMINOES + HOLD",
        "WAVES + BOSSES + SHIELDS"
    };
    static const char *const card_ctrl[NUM_GAMES] = {
        "WASD / CLICK TO STEER",
        "A/D OR CLICK + SPACE LAUNCH",
        "A/D MOVE  W/SPC ROT  X DROP",
        "A/D OR CLICK + SPACE/F FIRE"
    };

    for (int g = 0; g < NUM_GAMES; ++g) {
        int col = g & 1;
        int row = g >> 1;
        int cx = 16 + col * 310;
        int cy = 90 + row * 122;
        int cw = 298;
        int ch = 114;
        int sel = (vb_menu_sel == g);
        unsigned acc = vb_game_accent[g];
        unsigned bg = sel ? ag_blend(VB_PANEL, acc, 28) : VB_PANEL;
        unsigned bd = sel ? acc : VB_BORDER;

        ag_panel(cx, cy, cw, ch, bg, bd);
        ag_rect(cx + 1, cy + 1, cw - 2, 3, acc);

        /* Miniature animated game preview */
        vb_draw_card_preview(g, cx + 10, cy + 12, 104, 90);

        /* Right text column */
        int ix = cx + 124;
        char hdr[28];
        int hp = 0;
        vb_append_str(hdr, &hp, (int)sizeof(hdr), "[");
        vb_append_int(hdr, &hp, (int)sizeof(hdr), g + 1);
        vb_append_str(hdr, &hp, (int)sizeof(hdr), "] ");
        vb_append_str(hdr, &hp, (int)sizeof(hdr), vb_game_names[g]);
        ag_text(ix, cy + 13, hdr, acc);
        ag_text_clip(ix, cy + 28, 166, card_sub[g], VB_WHITE);
        ag_text_clip(ix, cy + 41, 166, card_ctrl[g], AG_MUTED);

        /* High Score bar */
        ag_panel(ix, cy + 56, 164, 20, VB_WELL, VB_BORDER);
        ag_text(ix + 6, cy + 63, "BEST", AG_MUTED);
        char sbuf[16];
        ag_int_str(sbuf, vb_high_scores[g]);
        vb_text_right(ix + 158, cy + 63, sbuf, VB_GOLD);

        /* Launch button */
        ag_button(ix, cy + 82, 164, 20, sel ? "ENTER  PLAY NOW >" : "CLICK TO PLAY >",
                  sel, acc, 0, 0, 0);
    }
}

/* ============================================================================
 * GLOBAL CHROME, SWITCHING & INPUT ROUTING
 * ============================================================================ */

static void vb_switch_mode(int new_mode) {
    if (new_mode < MODE_MENU || new_mode > MODE_BLASTER) return;
    if (vb_mode != new_mode) {
        vb_mode = new_mode;
        vb_paused = 0;
        vb_particles_clear();
        vb_popups_clear();
        vb_shake_frames = 0;
        vb_shake_mag = 0;
        if (new_mode == MODE_SNAKE && !sn.initialized) sn_reset();
        else if (new_mode == MODE_BREAKOUT && !bk.initialized) bk_reset();
        else if (new_mode == MODE_TETRIS && !tt.initialized) tt_reset();
        else if (new_mode == MODE_BLASTER && !sb.initialized) sb_reset();
        if (new_mode >= MODE_SNAKE) vb_menu_sel = new_mode - 1;
    }
}

static void vb_draw_chrome(void) {
    /* Top arcade switcher bar */
    ag_grad_h(0, 0, AG_W, TOPBAR_H - 1, 0x0e1526u, 0x1b2440u);
    ag_rect(0, TOPBAR_H - 1, AG_W, 1, VB_BORDER);

    /* Mini neon joystick badge */
    ag_panel(6, 5, 14, 15, VB_WELL, VB_CYAN);
    ag_rect(12, 9, 2, 7, VB_WHITE);
    ag_fill_circle(13, 8, 2, VB_ROSE);
    ag_text(24, 9, "VIBEBOX", VB_WHITE);

    /* Instant Game Switcher Tabs */
    ag_button(80,  3, 54,  20, "0 HUB",       vb_mode == MODE_MENU,     VB_CYAN,    0, 0, 0);
    ag_button(138, 3, 78,  20, "1 SNAKE",     vb_mode == MODE_SNAKE,    VB_EMERALD, 0, 0, 0);
    ag_button(220, 3, 96,  20, "2 BREAKOUT",  vb_mode == MODE_BREAKOUT, VB_AMBER,   0, 0, 0);
    ag_button(320, 3, 102, 20, "3 BLOCKDROP", vb_mode == MODE_TETRIS,   VB_VIOLET,  0, 0, 0);
    ag_button(426, 3, 90,  20, "4 BLASTER",   vb_mode == MODE_BLASTER,  VB_ROSE,    0, 0, 0);

    if (vb_mode == MODE_MENU) {
        ag_button(524, 3, 56, 20, "SAVE", 0, VB_EMERALD, 0, 0, 0);
    } else {
        ag_button(524, 3, 56, 20, vb_paused ? "PLAY" : "PAUSE",
                  vb_paused, VB_AMBER, 0, 0, 0);
    }
    ag_button(584, 3, 50, 20, "Q EXIT", 0, VB_ROSE, 0, 0, 0);

    /* Bottom status bar */
    const char *left = "";
    switch (vb_mode) {
    case MODE_MENU:
        left = "1-4: LAUNCH GAME   WASD+ENTER: SELECT   Q/ESC: QUIT";
        break;
    case MODE_SNAKE:
        left = "WASD/CLICK: STEER   1-4/0: SWITCH   R: RESTART   P: PAUSE";
        break;
    case MODE_BREAKOUT:
        left = "A/D OR CLICK: PADDLE   SPACE: LAUNCH   1-4/0: SWITCH   R: RESTART";
        break;
    case MODE_TETRIS:
        left = "A/D: MOVE  W/SPC: ROT  S: SOFT  X/ENT: DROP  C: HOLD  1-4/0: TAB";
        break;
    case MODE_BLASTER:
        left = "A/D/CLICK: SHIP  SPACE: FIRE  F: AUTO-FIRE  1-4/0: TAB  Q: QUIT";
        break;
    default:
        break;
    }

    char right[64];
    if (vb_toast_timer > 0 && vb_toast[0]) {
        ag_scpy(right, vb_toast, (int)sizeof(right));
    } else {
        ag_scpy(right, "60 FPS | ESC/Q EXIT", (int)sizeof(right));
    }
    ag_statusbar(left, right);
}

static void vb_handle_key(int k) {
    if (k == 27 || k == 'q' || k == 'Q') {
        vb_quit = 1;
        return;
    }
    if (k == '0' || k == 'm' || k == 'M') { vb_switch_mode(MODE_MENU); return; }
    if (k == '1') { vb_switch_mode(MODE_SNAKE); return; }
    if (k == '2') { vb_switch_mode(MODE_BREAKOUT); return; }
    if (k == '3') { vb_switch_mode(MODE_TETRIS); return; }
    if (k == '4') { vb_switch_mode(MODE_BLASTER); return; }
    if ((k == 'p' || k == 'P') && vb_mode != MODE_MENU) {
        vb_paused = !vb_paused;
        return;
    }

    if (vb_mode == MODE_MENU) {
        char c = vb_lower(k);
        if (c == 'a' || c == 'j') vb_menu_sel = (vb_menu_sel + 3) & 3;
        else if (c == 'd' || c == 'l' || c == '\t') vb_menu_sel = (vb_menu_sel + 1) & 3;
        else if (c == 'w' || c == 'i' || c == 's' || c == 'k') vb_menu_sel ^= 2;
        else if (c == '\n' || c == ' ') vb_switch_mode(vb_menu_sel + 1);
        return;
    }

    if (vb_paused) return;

    switch (vb_mode) {
    case MODE_SNAKE:    sn_handle_key(k); break;
    case MODE_BREAKOUT: bk_handle_key(k); break;
    case MODE_TETRIS:   tt_handle_key(k); break;
    case MODE_BLASTER:  sb_handle_key(k); break;
    default: break;
    }
}

static void vb_handle_click(int mx, int my) {
    /* Top switcher bar */
    if (my < TOPBAR_H) {
        if (ag_hit(mx, my, 80,  3, 54,  20)) { vb_switch_mode(MODE_MENU); return; }
        if (ag_hit(mx, my, 138, 3, 78,  20)) { vb_switch_mode(MODE_SNAKE); return; }
        if (ag_hit(mx, my, 220, 3, 96,  20)) { vb_switch_mode(MODE_BREAKOUT); return; }
        if (ag_hit(mx, my, 320, 3, 102, 20)) { vb_switch_mode(MODE_TETRIS); return; }
        if (ag_hit(mx, my, 426, 3, 90,  20)) { vb_switch_mode(MODE_BLASTER); return; }
        if (ag_hit(mx, my, 524, 3, 56,  20)) {
            if (vb_mode == MODE_MENU) {
                if (!vb_scores_save_persistent())
                    vb_set_toast("SCORES UP TO DATE", 120);
            } else {
                vb_paused = !vb_paused;
            }
            return;
        }
        if (ag_hit(mx, my, 584, 3, 50, 20)) { vb_quit = 1; return; }
        return;
    }

    if (vb_mode == MODE_MENU) {
        if (ag_hit(mx, my, 552, 42, 64, 22)) {
            if (!vb_scores_save_persistent())
                vb_set_toast("SCORES UP TO DATE", 120);
            return;
        }
        for (int g = 0; g < NUM_GAMES; ++g) {
            int cx = 16 + (g & 1) * 310;
            int cy = 90 + (g >> 1) * 122;
            if (ag_hit(mx, my, cx, cy, 298, 114)) {
                vb_menu_sel = g;
                vb_switch_mode(g + 1);
                return;
            }
        }
        return;
    }

    switch (vb_mode) {
    case MODE_SNAKE:    sn_handle_click(mx, my); break;
    case MODE_BREAKOUT: bk_handle_click(mx, my); break;
    case MODE_TETRIS:   tt_handle_click(mx, my); break;
    case MODE_BLASTER:  sb_handle_click(mx, my); break;
    default: break;
    }
}

static void vb_tick(void) {
    vb_frame_tick++;
    if (vb_toast_timer > 0) vb_toast_timer--;
    if (vb_shake_frames > 0) {
        if (--vb_shake_frames == 0) vb_shake_mag = 0;
    }

    if (vb_mode == MODE_MENU || vb_paused) return;

    vb_particles_step();
    vb_popups_step();

    switch (vb_mode) {
    case MODE_SNAKE:    sn_tick(); break;
    case MODE_BREAKOUT: bk_tick(); break;
    case MODE_TETRIS:   tt_tick(); break;
    case MODE_BLASTER:  sb_tick(); break;
    default: break;
    }
}

static void vb_render(void) {
    ag_clear(VB_BG);
    switch (vb_mode) {
    case MODE_MENU:     vb_draw_menu(); break;
    case MODE_SNAKE:    sn_draw(); break;
    case MODE_BREAKOUT: bk_draw(); break;
    case MODE_TETRIS:   tt_draw(); break;
    case MODE_BLASTER:  sb_draw(); break;
    default: break;
    }
    vb_draw_chrome();
}

/* ============================================================================
 * CLI MODES (--help & --self-test) & ENTRY POINT
 * ============================================================================ */

static int vb_alloc_buffers(void) {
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

static void vb_print_help(void) {
    vibe_print("VibeBox - 4-in-1 Native x86-64 60FPS Arcade Collection (VibeOS)\n");
    vibe_print("Usage: vibebox [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 arcade collection\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Simulate all 4 engines, test score persistence, render menu BMP\n\n");
    vibe_print("Games & Switcher Tabs:\n");
    vibe_print("  0 / M        Arcade Launcher Menu\n");
    vibe_print("  1            Neon Snake     (WASD / click to steer, glowing apples & gems)\n");
    vibe_print("  2            Brick Breaker  (A/D or click paddle, Space launch, multi-HP bricks)\n");
    vibe_print("  3            BlockDrop      (A/D move, W/Space rotate, S soft, X/Enter drop, C hold)\n");
    vibe_print("  4            StarBlaster    (A/D or click ship, Space fire, F auto-fire, shields)\n\n");
    vibe_print("Global Controls:\n");
    vibe_print("  P            Pause / Resume\n");
    vibe_print("  R            Restart active game\n");
    vibe_print("  Q / Esc      Save high scores and exit\n");
    vibe_print("High scores are stored in /home/user/vibebox.scores.\n");
}

static int vb_count_nonblack_fb(void) {
    int count = 0;
    for (int i = 0; i < AG_W * AG_H; i += 7) {
        if ((ag_fb[i] & 0xffffffu) != 0u) ++count;
    }
    return count;
}

static int vb_run_self_test(void) {
    if (vb_alloc_buffers() < 0) {
        vibe_print("vibebox: FAIL (alloc)\n");
        return 1;
    }

    vb_rng_state = 0x12345678u;
    vu_memset(vb_high_scores, 0, sizeof(vb_high_scores));

    /* 1. Test Neon Snake engine */
    vb_switch_mode(MODE_SNAKE);
    sn_reset();
    /* Place apple directly ahead of snake so eating, growth, and particles are verified */
    sn.food_x = sn.sx[0] + 2;
    sn.food_y = sn.sy[0];
    int start_len = sn.len;
    for (int t = 0; t < 40; ++t) {
        if (t == 22) sn_handle_key('s');
        if (t == 32) sn_handle_key('a');
        vb_tick();
    }
    if (sn.score <= 0 || sn.len <= start_len || sn.game_over) {
        vibe_print("vibebox: FAIL (snake)\n");
        return 1;
    }
    vb_render();
    if (vb_count_nonblack_fb() < 1000) {
        vibe_print("vibebox: FAIL (snake render)\n");
        return 1;
    }

    /* 2. Test Brick Breaker engine */
    vb_switch_mode(MODE_BREAKOUT);
    bk_reset();
    bk_handle_key(' ');
    int init_bricks = bk.bricks_left;
    for (int t = 0; t < 160; ++t) {
        if (t == 20) bk_handle_key('a');
        if (t == 40) bk_handle_key('d');
        if (t == 60) bk_handle_click(BK_AX + BK_AW / 2, BK_AY + 200);
        vb_tick();
    }
    if (bk.score <= 0 || bk.bricks_left >= init_bricks) {
        vibe_print("vibebox: FAIL (breakout)\n");
        return 1;
    }
    vb_render();
    if (vb_count_nonblack_fb() < 1000) {
        vibe_print("vibebox: FAIL (breakout render)\n");
        return 1;
    }

    /* 3. Test BlockDrop (Tetris) engine */
    vb_switch_mode(MODE_TETRIS);
    tt_reset();
    /* Verify 7-bag contains all 7 distinct tetrominoes */
    int bag_mask = 0;
    bag_mask |= (1 << tt.cur_type);
    for (int i = 0; i < 6; ++i) bag_mask |= (1 << tt.bag[tt.bag_pos + i]);
    if (bag_mask != 0x7f) {
        vibe_print("vibebox: FAIL (blockdrop 7-bag)\n");
        return 1;
    }
    /* Test movement, rotation (w and space), hold, and real line clear */
    tt_handle_key('a');
    tt_handle_key('d');
    tt_handle_key('w');
    tt_handle_key(' ');
    tt_handle_key('c');
    /* Fill bottom row completely except col 4..5, drop an O-piece into gap */
    for (int x = 0; x < TT_COLS; ++x) tt.board[TT_ROWS - 1][x] = 1;
    tt.board[TT_ROWS - 1][4] = 0;
    tt.board[TT_ROWS - 1][5] = 0;
    tt.cur_type = 1; /* O-piece covers cols cur_x+1, cur_x+2 */
    tt.cur_rot = 0;
    tt.cur_x = 3;
    tt.cur_y = 0;
    tt_handle_key('x'); /* hard drop triggers line clear animation */
    for (int t = 0; t < 24; ++t) vb_tick();
    if (tt.lines < 1 || tt.score <= 0) {
        vibe_print("vibebox: FAIL (blockdrop clear)\n");
        return 1;
    }
    vb_render();
    if (vb_count_nonblack_fb() < 1000) {
        vibe_print("vibebox: FAIL (blockdrop render)\n");
        return 1;
    }

    /* 4. Test StarBlaster engine */
    vb_switch_mode(MODE_BLASTER);
    sb_reset();
    for (int t = 0; t < 100; ++t) {
        if ((t % 10) == 0) {
            /* Aim at the lowest active enemy via click + fire */
            int target_x = SB_AX + SB_AW / 2;
            int max_y = -1;
            for (int e = 0; e < SB_MAX_EN; ++e) {
                if (sb.enemies[e].active && sb.enemies[e].y8 > max_y) {
                    max_y = sb.enemies[e].y8;
                    target_x = (sb.enemies[e].x8 >> 8) + sb.wave_dir * 8;
                }
            }
            sb_handle_click(ag_clamp(target_x, SB_AX + 20, SB_AX + SB_AW - 20), SB_AY + 260);
        }
        if (t == 15) sb_handle_key('d');
        if (t == 35) sb_handle_key('a');
        if ((t % 12) == 4) sb_handle_key(' ');
        vb_tick();
    }
    if (sb.score <= 0 || sb.kills <= 0) {
        vibe_print("vibebox: FAIL (starblaster)\n");
        return 1;
    }
    vb_render();
    if (vb_count_nonblack_fb() < 1000) {
        vibe_print("vibebox: FAIL (starblaster render)\n");
        return 1;
    }

    /* 5. Test score persistence write & read (/home/user/vibebox-test.scores) */
    const char *test_scores_path = "/home/user/vibebox-test.scores";
    int expected[NUM_GAMES] = {
        vb_high_scores[0] > 0 ? vb_high_scores[0] : sn.score,
        vb_high_scores[1] > 0 ? vb_high_scores[1] : bk.score,
        vb_high_scores[2] > 0 ? vb_high_scores[2] : tt.score,
        vb_high_scores[3] > 0 ? vb_high_scores[3] : sb.score
    };
    for (int g = 0; g < NUM_GAMES; ++g) vb_high_scores[g] = expected[g];

    long sw_rc = vb_scores_save_path(test_scores_path, expected);
    if (sw_rc < 0 && sw_rc != -VIBE_EEXIST) {
        vibe_print("vibebox: FAIL (save scores ");
        vu_print_i64(sw_rc);
        vibe_print(")\n");
        return 1;
    }
    int loaded[NUM_GAMES] = {0, 0, 0, 0};
    if (!vb_scores_load_path(test_scores_path, loaded)) {
        vibe_print("vibebox: FAIL (read scores)\n");
        return 1;
    }
    if (sw_rc >= 0) {
        for (int g = 0; g < NUM_GAMES; ++g) {
            if (loaded[g] != expected[g]) {
                vibe_print("vibebox: FAIL (scores mismatch)\n");
                return 1;
            }
        }
    }

    /* 6. Render Launcher Menu offscreen and export BMP (/home/user/vibebox-test.bmp) */
    vb_switch_mode(MODE_MENU);
    vb_frame_tick = 42u;
    vb_render();
    if (vb_count_nonblack_fb() < 4000) {
        vibe_print("vibebox: FAIL (menu render)\n");
        return 1;
    }

    const char *test_bmp_path = "/home/user/vibebox-test.bmp";
    long bmp_rc = ag_save_bmp_region(test_bmp_path, 0, 0, AG_W, AG_H);
    if (bmp_rc < 0 && bmp_rc != -VIBE_EEXIST) {
        vibe_print("vibebox: FAIL (save bmp ");
        vu_print_i64(bmp_rc);
        vibe_print(")\n");
        return 1;
    }
    long got = vibe_read_file(test_bmp_path, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibebox: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibebox: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            vb_print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return vb_run_self_test();
        }
        vibe_print("vibebox: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        vb_print_help();
        return 1;
    }

    if (vb_alloc_buffers() < 0) {
        vibe_print("vibebox: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibebox: failed to open 640x360 canvas\n");
        return 1;
    }

    unsigned long seed = (unsigned long)vibe_clock_ms();
    vb_rng_state = (unsigned)(seed ^ 0x51a7f39bu);
    if (!vb_rng_state) vb_rng_state = 0x9e3779b9u;

    vb_scores_load_persistent();
    sn_reset();
    bk_reset();
    tt_reset();
    sb_reset();
    vb_mode = MODE_MENU;
    vb_menu_sel = 0;

    unsigned long next_ms = (unsigned long)vibe_clock_ms();

    while (!vb_quit) {
        /* Drain all pending key events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { vb_quit = 1; break; }
            if (k == 0) break;
            vb_handle_key((int)k);
            if (vb_quit) break;
        }
        if (vb_quit) break;

        /* Drain pending mouse clicks (up to 4 per frame) */
        for (int c = 0; c < 4 && !vb_quit; ++c) {
            long clk = vibe_click();
            if (clk < 0) { vb_quit = 1; break; }
            if (clk == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            vb_handle_click(mx, my);
        }
        if (vb_quit) break;

        vb_tick();
        vb_render();
        if (ag_present() < 0) break;

        /* Pace smoothly at ~60 FPS while yielding cleanly to VibeOS */
        unsigned long now = (unsigned long)vibe_clock_ms();
        next_ms += 16ul;
        if (now < next_ms && next_ms - now <= 32ul) {
            unsigned wait_ms = (unsigned)(next_ms - now);
            vibe_sleep(wait_ms < 4u ? 4u : wait_ms);
        } else {
            next_ms = now;
            vibe_sleep(16u);
        }
    }

    if (vb_scores_dirty) vb_scores_save_persistent();
    return 0;
}
