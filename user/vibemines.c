/* VibeMines - 3-in-1 Classic Puzzle & Arcade Trio for VibeOS.
 *   1. Minesweeper (Easy 9x9, Medium 14x11, Hard 18x12)
 *   2. 2048        (4x4 vibrant gradient tiles, D-pad + WASD, Undo)
 *   3. Lights Out  (5x5 guaranteed solvable, GF(2) optimal Hint, Levels)
 *
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Zero host libc, pure integer math; uses art_gfx.h and vibe_util.h. */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 *  Layout Geometry & Global Constants (640 x 360)
 * ========================================================================= */

#define TOP_H       24
#define BOT_H       18

#define PLAY_X       6
#define PLAY_Y      28
#define PLAY_W     446
#define PLAY_H     310

#define SIDE_X     458
#define SIDE_Y      28
#define SIDE_W     176
#define SIDE_H     310

enum {
    GAME_MINES  = 0,
    GAME_2048   = 1,
    GAME_LIGHTS = 2
};

/* =========================================================================
 *  Deterministic Integer PRNG (xorshift32) & String Helpers
 * ========================================================================= */

static unsigned rng_state = 0x51a7f3c9u;

static void rng_seed(unsigned s) {
    rng_state = s ? s : 0x51a7f3c9u;
}

static unsigned rng_next(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x ? x : 0x9e3779b9u;
    return rng_state;
}

static unsigned rng_range(unsigned n) {
    return n ? (rng_next() % n) : 0u;
}

static void str_cat(char *dst, int cap, const char *src) {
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

static void fmt_pad(char *out, int val, int width) {
    int neg = 0;
    if (val < 0) {
        neg = 1;
        val = -val;
    }
    char digits[16];
    int d = 0;
    do {
        digits[d++] = (char)('0' + (val % 10));
        val /= 10;
    } while (val > 0 && d < 15);
    int k = 0;
    if (neg) {
        out[k++] = '-';
        if (width > 1) width--;
    }
    while (d < width && k < 14) {
        out[k++] = '0';
        width--;
    }
    while (d > 0 && k < 15) {
        out[k++] = digits[--d];
    }
    out[k] = 0;
}

static void draw_centered_text(int x, int y, int w, int h, const char *s,
                               unsigned rgb, int scale) {
    int len = ag_slen(s);
    if (len <= 0) return;
    int tw = len * 6 * scale - scale;
    int th = 7 * scale;
    int tx = x + (w - tw) / 2;
    int ty = y + (h - th) / 2;
    ag_text_s(tx, ty, s, rgb, scale);
}

static void draw_bevel_rect(int x, int y, int w, int h, unsigned fill,
                            unsigned hi, unsigned lo) {
    ag_rect(x, y, w, h, fill);
    if (w >= 2 && h >= 2) {
        ag_rect(x, y, w, 1, hi);
        ag_rect(x, y, 1, h, hi);
        ag_rect(x, y + h - 1, w, 1, lo);
        ag_rect(x + w - 1, y, 1, h, lo);
    }
}

/* =========================================================================
 *  Persistent High Scores & Toast Status
 * ========================================================================= */

typedef struct {
    int ms_best[3];       /* Best clear time in seconds (0 = none) */
    int ms_wins;          /* Total Minesweeper wins */
    int g2048_best;       /* Highest 2048 score */
    int g2048_max_tile;   /* Highest tile ever achieved */
    int g2048_wins;       /* Times 2048 tile reached */
    int lo_best_level;    /* Highest Lights Out level reached */
    int lo_solved;        /* Total Lights Out levels cleared */
    int lo_perfect;       /* Levels cleared <= par */
} VibeStats;

static VibeStats stats;
static int stats_dirty = 0;

static char toast_msg[64];
static unsigned long toast_until_ms = 0;

static void set_toast(const char *msg) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_until_ms = (unsigned long)vibe_clock_ms() + 3200ul;
}

static void stats_init_defaults(VibeStats *st) {
    st->ms_best[0] = 0;
    st->ms_best[1] = 0;
    st->ms_best[2] = 0;
    st->ms_wins = 0;
    st->g2048_best = 0;
    st->g2048_max_tile = 0;
    st->g2048_wins = 0;
    st->lo_best_level = 1;
    st->lo_solved = 0;
    st->lo_perfect = 0;
}

static int stats_serialize(const VibeStats *st, char *buf, int cap) {
    buf[0] = 0;
    str_cat(buf, cap, "vibemines=1\n");
    str_cat(buf, cap, "ms_best_easy="); str_cat_int(buf, cap, st->ms_best[0]); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ms_best_med=");  str_cat_int(buf, cap, st->ms_best[1]); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ms_best_hard="); str_cat_int(buf, cap, st->ms_best[2]); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ms_wins=");      str_cat_int(buf, cap, st->ms_wins);    str_cat(buf, cap, "\n");
    str_cat(buf, cap, "g2048_best=");   str_cat_int(buf, cap, st->g2048_best); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "g2048_tile=");   str_cat_int(buf, cap, st->g2048_max_tile); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "g2048_wins=");   str_cat_int(buf, cap, st->g2048_wins); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "lo_level=");     str_cat_int(buf, cap, st->lo_best_level); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "lo_solved=");    str_cat_int(buf, cap, st->lo_solved);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "lo_perfect=");   str_cat_int(buf, cap, st->lo_perfect); str_cat(buf, cap, "\n");
    return ag_slen(buf);
}

static void stats_merge_best(VibeStats *dst, const VibeStats *src) {
    for (int i = 0; i < 3; ++i) {
        if (src->ms_best[i] > 0 &&
            (dst->ms_best[i] == 0 || src->ms_best[i] < dst->ms_best[i])) {
            dst->ms_best[i] = src->ms_best[i];
        }
    }
    if (src->ms_wins > dst->ms_wins) dst->ms_wins = src->ms_wins;
    if (src->g2048_best > dst->g2048_best) dst->g2048_best = src->g2048_best;
    if (src->g2048_max_tile > dst->g2048_max_tile) dst->g2048_max_tile = src->g2048_max_tile;
    if (src->g2048_wins > dst->g2048_wins) dst->g2048_wins = src->g2048_wins;
    if (src->lo_best_level > dst->lo_best_level) dst->lo_best_level = src->lo_best_level;
    if (src->lo_solved > dst->lo_solved) dst->lo_solved = src->lo_solved;
    if (src->lo_perfect > dst->lo_perfect) dst->lo_perfect = src->lo_perfect;
}

static int stats_parse_into(const char *txt, int len, VibeStats *out) {
    VibeStats parsed;
    stats_init_defaults(&parsed);
    int valid = 0;
    int pos = 0;
    while (pos < len) {
        char key[32];
        char val[32];
        int ki = 0, vi = 0;
        while (pos < len && (txt[pos] == '\n' || txt[pos] == '\r' || txt[pos] == ' '))
            ++pos;
        if (pos >= len) break;
        while (pos < len && txt[pos] != '=' && txt[pos] != '\n' && txt[pos] != '\r') {
            if (ki < 31) key[ki++] = txt[pos];
            ++pos;
        }
        key[ki] = 0;
        if (pos < len && txt[pos] == '=') ++pos;
        while (pos < len && txt[pos] != '\n' && txt[pos] != '\r') {
            if (vi < 31) val[vi++] = txt[pos];
            ++pos;
        }
        val[vi] = 0;
        vu_i64 num = 0;
        if (!vu_parse_i64(val, &num)) continue;
        int iv = (int)ag_clamp((int)num, 0, 9999999);
        if (ag_streq(key, "vibemines")) valid = 1;
        else if (ag_streq(key, "ms_best_easy")) parsed.ms_best[0] = iv;
        else if (ag_streq(key, "ms_best_med"))  parsed.ms_best[1] = iv;
        else if (ag_streq(key, "ms_best_hard")) parsed.ms_best[2] = iv;
        else if (ag_streq(key, "ms_wins"))      parsed.ms_wins = iv;
        else if (ag_streq(key, "g2048_best"))   parsed.g2048_best = iv;
        else if (ag_streq(key, "g2048_tile"))   parsed.g2048_max_tile = iv;
        else if (ag_streq(key, "g2048_wins"))   parsed.g2048_wins = iv;
        else if (ag_streq(key, "lo_level"))     parsed.lo_best_level = ag_max(1, iv);
        else if (ag_streq(key, "lo_solved"))    parsed.lo_solved = iv;
        else if (ag_streq(key, "lo_perfect"))   parsed.lo_perfect = iv;
    }
    if (valid) stats_merge_best(out, &parsed);
    return valid;
}

static void build_numbered_path(char *out, int cap, const char *base,
                                const char *ext, int idx) {
    out[0] = 0;
    str_cat(out, cap, base);
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_int(out, cap, idx);
    }
    str_cat(out, cap, ext);
}

static void stats_load(void) {
    stats_init_defaults(&stats);
    char buf[512];
    for (int idx = 1; idx <= 16; ++idx) {
        char path[64];
        build_numbered_path(path, (int)sizeof(path), "/home/user/vibemines", ".stats", idx);
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n > 0) {
            buf[n] = 0;
            stats_parse_into(buf, (int)n, &stats);
        } else if (idx > 1) {
            break;
        }
    }
}

static void stats_save(void) {
    char buf[512];
    int len = stats_serialize(&stats, buf, (int)sizeof(buf));
    for (int idx = 1; idx <= 16; ++idx) {
        char path[64];
        build_numbered_path(path, (int)sizeof(path), "/home/user/vibemines", ".stats", idx);
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) {
            stats_dirty = 0;
            return;
        }
        if (rc != -VIBE_EEXIST) return;
    }
    stats_dirty = 0;
}

/* =========================================================================
 *  GAME 1: MINESWEEPER
 * ========================================================================= */

#define MS_MAX_W 18
#define MS_MAX_H 12

enum {
    MS_EASY = 0,
    MS_MED  = 1,
    MS_HARD = 2
};

enum {
    MS_HIDDEN   = 0,
    MS_REVEALED = 1,
    MS_FLAGGED  = 2
};

enum {
    MS_READY   = 0,
    MS_PLAYING = 1,
    MS_WON     = 2,
    MS_LOST    = 3
};

typedef struct {
    const char *name;
    const char *tag;
    int w, h, mines, cell;
} MsPreset;

static const MsPreset ms_presets[3] = {
    { "EASY",   "9x9",   9,  9, 10, 26 },
    { "MEDIUM", "14x11", 14, 11, 24, 22 },
    { "HARD",   "18x12", 18, 12, 42, 20 }
};

static const unsigned ms_num_colors[9] = {
    0x000000u,
    0x3b82f6u, /* 1 Blue    */
    0x22c55eu, /* 2 Green   */
    0xef4444u, /* 3 Red     */
    0x818cf8u, /* 4 Indigo  */
    0xf97316u, /* 5 Orange  */
    0x06b6d4u, /* 6 Cyan    */
    0xec4899u, /* 7 Pink    */
    0xcbd5e1u  /* 8 Silver  */
};

static struct {
    int diff;
    int w, h, mines, cell;
    unsigned char mine[MS_MAX_H][MS_MAX_W];
    unsigned char adj[MS_MAX_H][MS_MAX_W];
    unsigned char st[MS_MAX_H][MS_MAX_W];
    int status;
    int flag_mode;
    int revealed;
    int flagged;
    int exploded_x, exploded_y;
    unsigned long start_ms;
    int elapsed_sec;
    int new_record;
    int game_seq;
    unsigned long pulse_until_ms;
} ms;

static void ms_new_game(int diff) {
    ms.diff = ag_clamp(diff, 0, 2);
    ms.w = ms_presets[ms.diff].w;
    ms.h = ms_presets[ms.diff].h;
    ms.mines = ms_presets[ms.diff].mines;
    ms.cell = ms_presets[ms.diff].cell;
    for (int y = 0; y < MS_MAX_H; ++y) {
        for (int x = 0; x < MS_MAX_W; ++x) {
            ms.mine[y][x] = 0;
            ms.adj[y][x] = 0;
            ms.st[y][x] = MS_HIDDEN;
        }
    }
    ms.status = MS_READY;
    ms.flag_mode = 0;
    ms.revealed = 0;
    ms.flagged = 0;
    ms.exploded_x = -1;
    ms.exploded_y = -1;
    ms.start_ms = 0;
    ms.elapsed_sec = 0;
    ms.new_record = 0;
    ms.game_seq++;
    ms.pulse_until_ms = 0;
}

static void ms_recompute_adj(void) {
    for (int y = 0; y < ms.h; ++y) {
        for (int x = 0; x < ms.w; ++x) {
            int cnt = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < ms.w && ny >= 0 && ny < ms.h) {
                        if (ms.mine[ny][nx]) ++cnt;
                    }
                }
            }
            ms.adj[y][x] = (unsigned char)cnt;
        }
    }
}

static void ms_place_mines_safe(int safe_x, int safe_y) {
    int cand_x[MS_MAX_W * MS_MAX_H];
    int cand_y[MS_MAX_W * MS_MAX_H];
    int n = 0;
    for (int y = 0; y < ms.h; ++y) {
        for (int x = 0; x < ms.w; ++x) {
            ms.mine[y][x] = 0;
            if (ag_abs(x - safe_x) <= 1 && ag_abs(y - safe_y) <= 1) continue;
            cand_x[n] = x;
            cand_y[n] = y;
            ++n;
        }
    }
    for (int i = n - 1; i > 0; --i) {
        int j = (int)rng_range((unsigned)(i + 1));
        int tx = cand_x[i]; cand_x[i] = cand_x[j]; cand_x[j] = tx;
        int ty = cand_y[i]; cand_y[i] = cand_y[j]; cand_y[j] = ty;
    }
    int to_place = ag_min(ms.mines, n);
    for (int i = 0; i < to_place; ++i) {
        ms.mine[cand_y[i]][cand_x[i]] = 1;
    }
    ms_recompute_adj();
}

static int ms_update_elapsed(void) {
    if (ms.status == MS_PLAYING) {
        unsigned long now = (unsigned long)vibe_clock_ms();
        int sec = (int)((now - ms.start_ms) / 1000ul);
        if (sec > 999) sec = 999;
        if (sec < 0) sec = 0;
        int changed = (sec != ms.elapsed_sec);
        ms.elapsed_sec = sec;
        return changed;
    }
    return 0;
}

static void ms_check_win(int allow_save) {
    if (ms.status != MS_PLAYING) return;
    int safe_total = ms.w * ms.h - ms.mines;
    if (ms.revealed >= safe_total) {
        ms_update_elapsed();
        ms.status = MS_WON;
        ms.flagged = 0;
        for (int y = 0; y < ms.h; ++y) {
            for (int x = 0; x < ms.w; ++x) {
                if (ms.mine[y][x]) {
                    ms.st[y][x] = MS_FLAGGED;
                    ms.flagged++;
                }
            }
        }
        if (allow_save) {
            int rec = ag_max(1, ms.elapsed_sec);
            stats.ms_wins++;
            if (stats.ms_best[ms.diff] == 0 || rec < stats.ms_best[ms.diff]) {
                stats.ms_best[ms.diff] = rec;
                ms.new_record = 1;
                set_toast("NEW MINESWEEPER BEST TIME!");
            } else {
                set_toast("MINESWEEPER CLEARED!");
            }
            stats_dirty = 1;
            stats_save();
        }
    }
}

/* Iterative BFS flood-fill reveal (zero recursion, strictly bounded). */
static int ms_flood_reveal(int sx, int sy) {
    if (sx < 0 || sx >= ms.w || sy < 0 || sy >= ms.h) return 0;
    if (ms.st[sy][sx] != MS_HIDDEN) return 0;
    if (ms.mine[sy][sx]) return 0;

    int qx[MS_MAX_W * MS_MAX_H];
    int qy[MS_MAX_W * MS_MAX_H];
    int head = 0, tail = 0;

    ms.st[sy][sx] = MS_REVEALED;
    ms.revealed++;
    qx[tail] = sx;
    qy[tail] = sy;
    tail++;

    int count = 1;
    while (head < tail) {
        int x = qx[head];
        int y = qy[head];
        head++;
        if (ms.adj[y][x] != 0) continue;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int nx = x + dx, ny = y + dy;
                if (nx < 0 || nx >= ms.w || ny < 0 || ny >= ms.h) continue;
                if (ms.st[ny][nx] == MS_HIDDEN && !ms.mine[ny][nx]) {
                    ms.st[ny][nx] = MS_REVEALED;
                    ms.revealed++;
                    qx[tail] = nx;
                    qy[tail] = ny;
                    tail++;
                    count++;
                }
            }
        }
    }
    return count;
}

static void ms_dig_cell(int x, int y, int allow_save) {
    if (x < 0 || x >= ms.w || y < 0 || y >= ms.h) return;
    if (ms.status == MS_WON || ms.status == MS_LOST) return;

    if (ms.status == MS_READY) {
        if (ms.st[y][x] == MS_FLAGGED) return;
        rng_seed((unsigned)vibe_clock_ms() ^ ((unsigned)ms.game_seq * 2654435761u) ^
                 ((unsigned)(x * 31 + y * 97 + 17)));
        ms_place_mines_safe(x, y);
        ms.status = MS_PLAYING;
        ms.start_ms = (unsigned long)vibe_clock_ms();
        ms.elapsed_sec = 0;
    }

    if (ms.st[y][x] == MS_FLAGGED) return;

    /* Chord click on revealed numbered cell if adjacent flags == adj */
    if (ms.st[y][x] == MS_REVEALED) {
        int need = (int)ms.adj[y][x];
        if (need <= 0) return;
        int fcnt = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int nx = x + dx, ny = y + dy;
                if (nx >= 0 && nx < ms.w && ny >= 0 && ny < ms.h) {
                    if (ms.st[ny][nx] == MS_FLAGGED) ++fcnt;
                }
            }
        }
        if (fcnt != need) return;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int nx = x + dx, ny = y + dy;
                if (nx >= 0 && nx < ms.w && ny >= 0 && ny < ms.h) {
                    if (ms.st[ny][nx] == MS_HIDDEN) {
                        if (ms.mine[ny][nx]) {
                            ms.status = MS_LOST;
                            ms.exploded_x = nx;
                            ms.exploded_y = ny;
                            ms_update_elapsed();
                            if (allow_save) set_toast("BOOM! MINE DETONATED");
                            return;
                        }
                        ms_flood_reveal(nx, ny);
                    }
                }
            }
        }
        ms_check_win(allow_save);
        return;
    }

    if (ms.mine[y][x]) {
        ms.status = MS_LOST;
        ms.exploded_x = x;
        ms.exploded_y = y;
        ms_update_elapsed();
        if (allow_save) set_toast("BOOM! MINE DETONATED");
        return;
    }

    ms_flood_reveal(x, y);
    ms.pulse_until_ms = (unsigned long)vibe_clock_ms() + 180ul;
    ms_check_win(allow_save);
}

static void ms_toggle_flag(int x, int y) {
    if (x < 0 || x >= ms.w || y < 0 || y >= ms.h) return;
    if (ms.status == MS_WON || ms.status == MS_LOST) return;
    if (ms.st[y][x] == MS_REVEALED) return;
    if (ms.st[y][x] == MS_FLAGGED) {
        ms.st[y][x] = MS_HIDDEN;
        ms.flagged--;
    } else {
        ms.st[y][x] = MS_FLAGGED;
        ms.flagged++;
    }
}

static void ms_draw_smiley(int cx, int cy, int status, int tense) {
    unsigned face_col = (status == MS_WON) ? 0xfde047u :
                        (status == MS_LOST) ? 0xfca5a5u : 0xfacc15u;
    ag_fill_circle(cx, cy, 10, face_col);
    ag_circle(cx, cy, 10, 0x92400eu);
    /* Top-left gloss */
    ag_px(cx - 5, cy - 6, 0xfef9c3u);
    ag_px(cx - 4, cy - 7, 0xfef9c3u);

    if (status == MS_WON) {
        /* Cool sunglasses */
        ag_rect(cx - 7, cy - 4, 6, 4, 0x0f172au);
        ag_rect(cx + 1, cy - 4, 6, 4, 0x0f172au);
        ag_rect(cx - 1, cy - 3, 2, 1, 0x0f172au);
        ag_px(cx - 6, cy - 3, 0x38bdf8u);
        ag_px(cx + 2, cy - 3, 0x38bdf8u);
        /* Big grin */
        ag_rect(cx - 4, cy + 4, 9, 1, 0x1e293bu);
        ag_px(cx - 5, cy + 3, 0x1e293bu);
        ag_px(cx + 5, cy + 3, 0x1e293bu);
        ag_rect(cx - 3, cy + 5, 7, 1, 0x1e293bu);
    } else if (status == MS_LOST) {
        /* X eyes */
        ag_line(cx - 5, cy - 4, cx - 2, cy - 1, 0x7f1d1du);
        ag_line(cx - 2, cy - 4, cx - 5, cy - 1, 0x7f1d1du);
        ag_line(cx + 2, cy - 4, cx + 5, cy - 1, 0x7f1d1du);
        ag_line(cx + 5, cy - 4, cx + 2, cy - 1, 0x7f1d1du);
        /* Sad frown */
        ag_rect(cx - 3, cy + 3, 7, 1, 0x7f1d1du);
        ag_px(cx - 4, cy + 4, 0x7f1d1du);
        ag_px(cx + 4, cy + 4, 0x7f1d1du);
        ag_px(cx - 5, cy + 5, 0x7f1d1du);
        ag_px(cx + 5, cy + 5, 0x7f1d1du);
    } else if (tense) {
        /* Eyes + surprised O */
        ag_rect(cx - 4, cy - 4, 2, 2, 0x1e293bu);
        ag_rect(cx + 3, cy - 4, 2, 2, 0x1e293bu);
        ag_circle(cx, cy + 4, 2, 0x1e293bu);
    } else {
        /* Classic smile */
        ag_rect(cx - 4, cy - 4, 2, 2, 0x1e293bu);
        ag_rect(cx + 3, cy - 4, 2, 2, 0x1e293bu);
        ag_rect(cx - 3, cy + 4, 7, 1, 0x1e293bu);
        ag_px(cx - 4, cy + 3, 0x1e293bu);
        ag_px(cx + 4, cy + 3, 0x1e293bu);
        ag_px(cx - 5, cy + 2, 0x1e293bu);
        ag_px(cx + 5, cy + 2, 0x1e293bu);
    }
}

static void ms_draw_flag(int x, int y, int sz, int golden) {
    int cx = x + sz / 2;
    int cy = y + sz / 2;
    unsigned flag_col = golden ? 0xfacc15u : 0xef4444u;
    unsigned flag_hi  = golden ? 0xfef08au : 0xfca5a5u;
    /* Pole (slightly right of center so left-pointing pennant sits balanced) */
    ag_rect(cx + 1, cy - 6, 2, 12, 0xe2e8f0u);
    /* Base */
    ag_rect(cx - 4, cy + 5, 10, 2, 0x94a3b8u);
    ag_rect(cx - 2, cy + 4, 6, 1, 0xcbd5e1u);
    /* Pennant triangle pointing left */
    ag_tri(cx + 1, cy - 6, cx + 1, cy + 1, cx - 6, cy - 3, flag_col);
    ag_px(cx - 2, cy - 4, flag_hi);
}

static void ms_draw_mine(int x, int y, int sz, int exploded) {
    int cx = x + sz / 2;
    int cy = y + sz / 2;
    int r = (sz >= 24) ? 6 : 5;
    unsigned body = exploded ? 0x1f0a0au : 0x0f172au;
    unsigned spike = exploded ? 0xfef08au : 0x94a3b8u;
    /* 8-way spikes */
    ag_line(cx - r - 2, cy, cx + r + 2, cy, spike);
    ag_line(cx, cy - r - 2, cx, cy + r + 2, spike);
    ag_line(cx - r, cy - r, cx + r, cy + r, spike);
    ag_line(cx - r, cy + r, cx + r, cy - r, spike);
    /* Sphere body */
    ag_fill_circle(cx, cy, r, body);
    ag_circle(cx, cy, r, exploded ? 0xf97316u : 0x475569u);
    /* Specular highlight */
    ag_rect(cx - 2, cy - 2, 2, 2, 0xf8fafcu);
}

static void ms_draw_celebration(int bx, int by, int bw, int bh, unsigned long now_ms) {
    if (ms.status == MS_WON) {
        /* Festive animated confetti */
        static const unsigned conf_cols[6] = {
            0x38bdf8u, 0xfacc15u, 0x22c55eu, 0xf472b6u, 0xa855f7u, 0xfb923cu
        };
        int tick = (int)(now_ms / 80ul);
        for (int i = 0; i < 28; ++i) {
            int px = bx + 8 + ((i * 53 + tick * (1 + (i & 3))) % ag_max(1, bw - 16));
            int py = by + 8 + ((i * 37 + tick * (2 + (i % 3))) % ag_max(1, bh - 16));
            ag_rect(px, py, 3 + (i & 1), 3, conf_cols[i % 6]);
        }
        int ry = by + bh - 40;
        ag_rect_a(bx + 10, ry, bw - 20, 32, 0x06281eu, 215);
        ag_frame(bx + 10, ry, bw - 20, 32, AG_OK);
        char msg[48];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), ms.new_record ? "NEW RECORD! CLEARED IN " : "VICTORY! CLEARED IN ");
        str_cat_int(msg, (int)sizeof(msg), ag_max(1, ms.elapsed_sec));
        str_cat(msg, (int)sizeof(msg), "s");
        draw_centered_text(bx + 10, ry + 4, bw - 20, 12, msg, 0x86efacu, 1);
        draw_centered_text(bx + 10, ry + 18, bw - 20, 10, "CLICK SMILEY OR PRESS R FOR NEW GAME", AG_TEXT, 1);
    } else if (ms.status == MS_LOST) {
        int ry = by + bh - 38;
        ag_rect_a(bx + 10, ry, bw - 20, 30, 0x2c0b10u, 215);
        ag_frame(bx + 10, ry, bw - 20, 30, AG_DANGER);
        draw_centered_text(bx + 10, ry + 4, bw - 20, 10, "BOOM! MINE DETONATED", 0xfca5a5u, 1);
        draw_centered_text(bx + 10, ry + 17, bw - 20, 10, "CLICK SMILEY OR PRESS R TO RETRY", AG_TEXT, 1);
    }
}

static int render_minesweeper(int clicked, int mx, int my, unsigned long now_ms) {
    int changed = 0;
    ms_update_elapsed();

    /* Left Playfield container */
    ag_panel(PLAY_X, PLAY_Y, PLAY_W, PLAY_H, AG_PANEL, AG_BORDER);

    /* Classic LCD Header Strip */
    int hx = PLAY_X + 8;
    int hy = PLAY_Y + 6;
    int hw = PLAY_W - 16;
    int hh = 34;
    ag_panel(hx, hy, hw, hh, AG_WELL, AG_BORDER2);

    /* Left LCD: Mines Remaining (clamped to -99..999 for crisp 3-char LCD) */
    char mbuf[16];
    fmt_pad(mbuf, ag_clamp(ms.mines - ms.flagged, -99, 999), 3);
    ag_panel(hx + 6, hy + 5, 78, 24, 0x070a10u, 0x3b1c24u);
    ag_text(hx + 10, hy + 13, "MINE", 0x94a3b8u);
    ag_text_s(hx + 42, hy + 10, mbuf, 0xf87171u, 2);

    /* Mode Pill */
    unsigned mode_col = ms.flag_mode ? AG_WARN : AG_ACCENT;
    ag_panel(hx + 90, hy + 7, 92, 20, ag_blend(AG_WELL, mode_col, 45), mode_col);
    draw_centered_text(hx + 90, hy + 7, 92, 20,
                       ms.flag_mode ? "MODE: FLAG" : "MODE: DIG", 0xffffffu, 1);
    if (clicked && ag_hit(mx, my, hx + 90, hy + 7, 92, 20)) {
        ms.flag_mode ^= 1;
        changed = 1;
    }

    /* Center Smiley Button */
    int smx = hx + hw / 2 - 15;
    int smy = hy + 3;
    draw_bevel_rect(smx, smy, 30, 28, AG_PANEL2, 0x4b5c80u, 0x101624u);
    int tense = (now_ms < ms.pulse_until_ms) && (ms.status == MS_PLAYING);
    ms_draw_smiley(smx + 15, smy + 14, ms.status, tense);
    if (clicked && ag_hit(mx, my, smx, smy, 30, 28)) {
        ms_new_game(ms.diff);
        set_toast("New Minesweeper board");
        changed = 1;
    }

    /* Difficulty Tag */
    char dtag[24];
    dtag[0] = 0;
    str_cat(dtag, (int)sizeof(dtag), ms_presets[ms.diff].name);
    str_cat(dtag, (int)sizeof(dtag), " ");
    str_cat(dtag, (int)sizeof(dtag), ms_presets[ms.diff].tag);
    ag_panel(hx + hw - 184, hy + 7, 94, 20, AG_PANEL, AG_BORDER);
    draw_centered_text(hx + hw - 184, hy + 7, 94, 20, dtag, AG_MUTED, 1);

    /* Right LCD: Live Timer */
    char tbuf[16];
    fmt_pad(tbuf, ag_clamp(ms.elapsed_sec, 0, 999), 3);
    ag_panel(hx + hw - 84, hy + 5, 78, 24, 0x070a10u, 0x1a3548u);
    ag_text(hx + hw - 80, hy + 13, "TIME", 0x94a3b8u);
    ag_text_s(hx + hw - 47, hy + 10, tbuf, 0x38bdf8u, 2);

    /* Board Area */
    int area_x = PLAY_X + 8;
    int area_y = PLAY_Y + 46;
    int area_w = PLAY_W - 16;
    int area_h = PLAY_H - 52;
    ag_panel(area_x, area_y, area_w, area_h, 0x0c111bu, AG_BORDER);

    int bw = ms.w * ms.cell;
    int bh = ms.h * ms.cell;
    int bx = area_x + (area_w - bw) / 2;
    int by = area_y + (area_h - bh) / 2;
    ag_frame(bx - 2, by - 2, bw + 4, bh + 4, AG_BORDER2);

    /* Handle board click */
    if (clicked && ag_hit(mx, my, bx, by, bw, bh)) {
        if (ms.status == MS_WON || ms.status == MS_LOST) {
            /* Allow clicking banner bottom to restart */
            if (my >= area_y + area_h - 42) {
                ms_new_game(ms.diff);
                changed = 1;
            }
        } else {
            int gx = (mx - bx) / ms.cell;
            int gy = (my - by) / ms.cell;
            if (ms.flag_mode) ms_toggle_flag(gx, gy);
            else ms_dig_cell(gx, gy, 1);
            changed = 1;
        }
    }

    /* Render cells */
    int sz = ms.cell;
    for (int y = 0; y < ms.h; ++y) {
        for (int x = 0; x < ms.w; ++x) {
            int cx = bx + x * sz;
            int cy = by + y * sz;
            int st = ms.st[y][x];
            int is_mine = ms.mine[y][x];
            int show_mine = (ms.status == MS_LOST && is_mine);

            if (st == MS_REVEALED) {
                unsigned bg = ((x + y) & 1) ? 0x141c2cu : 0x172033u;
                ag_rect(cx, cy, sz, sz, bg);
                ag_frame(cx, cy, sz, sz, 0x1f2b42u);
                if (ms.adj[y][x] > 0) {
                    char ch[2];
                    ch[0] = (char)('0' + ms.adj[y][x]);
                    ch[1] = 0;
                    draw_centered_text(cx, cy, sz, sz, ch,
                                       ms_num_colors[ms.adj[y][x]], 2);
                }
            } else if (show_mine) {
                int boom = (x == ms.exploded_x && y == ms.exploded_y);
                unsigned bg = boom ? 0x991b1bu : 0x261a24u;
                ag_rect(cx, cy, sz, sz, bg);
                ag_frame(cx, cy, sz, sz, boom ? 0xf87171u : 0x4c2838u);
                ms_draw_mine(cx, cy, sz, boom);
            } else {
                /* Unrevealed beveled tile */
                unsigned base = ((x + y) & 1) ? 0x293650u : 0x2d3b57u;
                draw_bevel_rect(cx, cy, sz, sz, base, 0x45587eu, 0x151c2cu);
                if (sz >= 22) {
                    ag_rect(cx + 1, cy + 1, sz - 2, 1, 0x3b4d70u);
                    ag_rect(cx + 1, cy + 1, 1, sz - 2, 0x3b4d70u);
                }
                if (st == MS_FLAGGED) {
                    ms_draw_flag(cx, cy, sz, ms.status == MS_WON);
                    if (ms.status == MS_LOST && !is_mine) {
                        /* Wrong flag marker */
                        ag_line(cx + 3, cy + 3, cx + sz - 4, cy + sz - 4, 0xef4444u);
                        ag_line(cx + sz - 4, cy + 3, cx + 3, cy + sz - 4, 0xef4444u);
                    }
                }
            }
        }
    }

    if (ms.status == MS_WON || ms.status == MS_LOST) {
        ms_draw_celebration(area_x, area_y, area_w, area_h, now_ms);
    }

    /* Right Sidebar */
    ag_panel(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL, AG_BORDER);
    int sx = SIDE_X + 8;
    int sw = SIDE_W - 16;
    int sy = SIDE_Y + 8;

    ag_text(sx, sy, "DIFFICULTY", AG_MUTED);
    sy += 11;
    int bw3 = (sw - 6) / 3;
    if (ag_button(sx, sy, bw3, 22, "EASY", ms.diff == MS_EASY, AG_ACCENT, clicked, mx, my)) {
        ms_new_game(MS_EASY); changed = 1;
    }
    if (ag_button(sx + bw3 + 3, sy, bw3, 22, "MED", ms.diff == MS_MED, AG_ACCENT, clicked, mx, my)) {
        ms_new_game(MS_MED); changed = 1;
    }
    if (ag_button(sx + (bw3 + 3) * 2, sy, sw - (bw3 + 3) * 2, 22, "HARD",
                  ms.diff == MS_HARD, AG_ACCENT, clicked, mx, my)) {
        ms_new_game(MS_HARD); changed = 1;
    }

    sy += 30;
    ag_text(sx, sy, "CLICK TOOL [F]", AG_MUTED);
    sy += 11;
    int bw2 = (sw - 4) / 2;
    if (ag_button(sx, sy, bw2, 24, "DIG", !ms.flag_mode, AG_ACCENT, clicked, mx, my)) {
        ms.flag_mode = 0; changed = 1;
    }
    if (ag_button(sx + bw2 + 4, sy, sw - bw2 - 4, 24, "FLAG", ms.flag_mode, AG_WARN, clicked, mx, my)) {
        ms.flag_mode = 1; changed = 1;
    }

    sy += 30;
    if (ag_button(sx, sy, sw, 24, "NEW BOARD [R]", 0, AG_OK, clicked, mx, my)) {
        ms_new_game(ms.diff);
        set_toast("Fresh board ready");
        changed = 1;
    }

    /* Progress card */
    sy += 32;
    ag_panel(sx, sy, sw, 48, AG_WELL, AG_BORDER);
    int safe_tot = ms.w * ms.h - ms.mines;
    int pct = safe_tot > 0 ? (ms.revealed * 100) / safe_tot : 0;
    ag_text(sx + 6, sy + 6, "CLEARED", AG_MUTED);
    char pstr[16];
    pstr[0] = 0;
    str_cat_int(pstr, (int)sizeof(pstr), pct);
    str_cat(pstr, (int)sizeof(pstr), "%");
    ag_text(sx + sw - ag_slen(pstr) * 6 - 6, sy + 6, pstr, AG_ACCENT);
    ag_panel(sx + 6, sy + 18, sw - 12, 10, 0x0f1624u, AG_BORDER);
    int fill_w = ((sw - 14) * pct) / 100;
    if (fill_w > 0) {
        ag_grad_h(sx + 7, sy + 19, fill_w, 8, AG_ACCENT, AG_OK);
    }
    char cstr[28];
    cstr[0] = 0;
    str_cat(cstr, (int)sizeof(cstr), "FLAGS ");
    str_cat_int(cstr, (int)sizeof(cstr), ms.flagged);
    str_cat(cstr, (int)sizeof(cstr), "/");
    str_cat_int(cstr, (int)sizeof(cstr), ms.mines);
    ag_text(sx + 6, sy + 34, cstr, AG_TEXT);

    /* Best Times Card */
    sy += 54;
    ag_panel(sx, sy, sw, 72, AG_WELL, AG_BORDER);
    ag_text(sx + 6, sy + 6, "BEST TIMES", AG_ACCENT);
    const char *dnames[3] = { "EASY:", "MED :", "HARD:" };
    for (int i = 0; i < 3; ++i) {
        int ry = sy + 19 + i * 13;
        ag_text(sx + 6, ry, dnames[i], AG_MUTED);
        if (stats.ms_best[i] > 0) {
            char bs[16];
            bs[0] = 0;
            str_cat_int(bs, (int)sizeof(bs), stats.ms_best[i]);
            str_cat(bs, (int)sizeof(bs), "s");
            ag_text(sx + sw - ag_slen(bs) * 6 - 6, ry, bs, 0xfde047u);
        } else {
            ag_text(sx + sw - 24, ry, "---", AG_MUTED);
        }
    }
    ag_text(sx + 6, sy + 58, "WINS:", AG_MUTED);
    char ws[16];
    ag_int_str(ws, stats.ms_wins);
    ag_text(sx + sw - ag_slen(ws) * 6 - 6, sy + 58, ws, AG_OK);

    /* Mini Help Card */
    sy += 78;
    ag_panel(sx, sy, sw, 50, 0x121826u, AG_BORDER);
    ag_text(sx + 6, sy + 6, "TIPS", AG_ACCENT);
    ag_text(sx + 6, sy + 18, "1st click always safe", AG_MUTED);
    ag_text(sx + 6, sy + 28, "Press F for Dig/Flag", AG_MUTED);
    ag_text(sx + 6, sy + 38, "Click num to chord", AG_MUTED);

    return changed;
}

/* =========================================================================
 *  GAME 2: 2048
 * ========================================================================= */

enum {
    DIR_LEFT  = 0,
    DIR_RIGHT = 1,
    DIR_UP    = 2,
    DIR_DOWN  = 3
};

static struct {
    int grid[4][4];
    int score;
    int moves;
    int won;
    int won_dismissed;
    int game_over;
    int undo_valid;
    int undo_grid[4][4];
    int undo_score;
    int undo_moves;
    int undo_won;
    int spawn_r, spawn_c;
    unsigned char merged[4][4];
    int seq;
} g2048;

static void g2048_clear_fx(void) {
    g2048.spawn_r = -1;
    g2048.spawn_c = -1;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            g2048.merged[r][c] = 0;
}

static int g2048_max_tile(void) {
    int m = 0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (g2048.grid[r][c] > m) m = g2048.grid[r][c];
    return m;
}

static int g2048_spawn_tile(void) {
    int er[16], ec[16], n = 0;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (g2048.grid[r][c] == 0) {
                er[n] = r;
                ec[n] = c;
                ++n;
            }
        }
    }
    if (n == 0) return 0;
    int pick = (int)rng_range((unsigned)n);
    int val = (rng_range(10u) == 0u) ? 4 : 2;
    g2048.grid[er[pick]][ec[pick]] = val;
    g2048.spawn_r = er[pick];
    g2048.spawn_c = ec[pick];
    return 1;
}

static void g2048_new_game(void) {
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            g2048.grid[r][c] = 0;
    g2048.score = 0;
    g2048.moves = 0;
    g2048.won = 0;
    g2048.won_dismissed = 0;
    g2048.game_over = 0;
    g2048.undo_valid = 0;
    g2048.seq++;
    g2048_clear_fx();
    rng_seed((unsigned)vibe_clock_ms() ^ ((unsigned)g2048.seq * 0x9e3779b9u));
    g2048_spawn_tile();
    g2048_spawn_tile();
}

/* Standard 2048 line compression + single-pass merge toward index 0.
 * Example: [2, 2, 4, 4] -> [4, 8, 0, 0] (+12 score). */
static int g2048_slide_line(const int in[4], int out[4],
                            unsigned char merged_out[4], int *gained_out) {
    int tmp[4];
    int n = 0;
    for (int i = 0; i < 4; ++i) {
        if (in[i] != 0) tmp[n++] = in[i];
    }
    while (n < 4) tmp[n++] = 0;

    int res[4];
    unsigned char mflag[4];
    for (int i = 0; i < 4; ++i) {
        res[i] = 0;
        mflag[i] = 0;
    }

    int gained = 0;
    int dst = 0;
    int i = 0;
    while (i < 4 && tmp[i] != 0) {
        if (i + 1 < 4 && tmp[i] == tmp[i + 1]) {
            int nv = tmp[i] * 2;
            res[dst] = nv;
            mflag[dst] = 1;
            gained += nv;
            dst++;
            i += 2;
        } else {
            res[dst] = tmp[i];
            dst++;
            i += 1;
        }
    }

    int changed = 0;
    for (int k = 0; k < 4; ++k) {
        out[k] = res[k];
        if (merged_out) merged_out[k] = mflag[k];
        if (out[k] != in[k]) changed = 1;
    }
    if (gained_out) *gained_out = gained;
    return changed;
}

static int g2048_can_move(void) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            int v = g2048.grid[r][c];
            if (v == 0) return 1;
            if (c + 1 < 4 && g2048.grid[r][c + 1] == v) return 1;
            if (r + 1 < 4 && g2048.grid[r + 1][c] == v) return 1;
        }
    }
    return 0;
}

static int g2048_move(int dir, int spawn_new, int allow_save) {
    if (g2048.game_over) return 0;

    int next[4][4];
    unsigned char mnext[4][4];
    int total_gain = 0;
    int any_changed = 0;

    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            mnext[r][c] = 0;

    for (int idx = 0; idx < 4; ++idx) {
        int line[4], out[4];
        unsigned char mf[4];
        int g = 0;
        for (int k = 0; k < 4; ++k) {
            if (dir == DIR_LEFT)       line[k] = g2048.grid[idx][k];
            else if (dir == DIR_RIGHT) line[k] = g2048.grid[idx][3 - k];
            else if (dir == DIR_UP)    line[k] = g2048.grid[k][idx];
            else                       line[k] = g2048.grid[3 - k][idx];
        }
        if (g2048_slide_line(line, out, mf, &g)) any_changed = 1;
        total_gain += g;
        for (int k = 0; k < 4; ++k) {
            if (dir == DIR_LEFT) {
                next[idx][k] = out[k]; mnext[idx][k] = mf[k];
            } else if (dir == DIR_RIGHT) {
                next[idx][3 - k] = out[k]; mnext[idx][3 - k] = mf[k];
            } else if (dir == DIR_UP) {
                next[k][idx] = out[k]; mnext[k][idx] = mf[k];
            } else {
                next[3 - k][idx] = out[k]; mnext[3 - k][idx] = mf[k];
            }
        }
    }

    if (!any_changed) return 0;

    /* Save single-step Undo snapshot */
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            g2048.undo_grid[r][c] = g2048.grid[r][c];
    g2048.undo_score = g2048.score;
    g2048.undo_moves = g2048.moves;
    g2048.undo_won = g2048.won;
    g2048.undo_valid = 1;

    /* Commit */
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            g2048.grid[r][c] = next[r][c];
            g2048.merged[r][c] = mnext[r][c];
        }
    }
    g2048.score += total_gain;
    g2048.moves++;
    g2048.spawn_r = -1;
    g2048.spawn_c = -1;

    if (spawn_new) g2048_spawn_tile();

    int mt = g2048_max_tile();
    int hit_2048_now = (!g2048.won && mt >= 2048);
    if (hit_2048_now) {
        g2048.won = 1;
        g2048.won_dismissed = 0;
    }

    if (!g2048_can_move()) {
        g2048.game_over = 1;
    }

    if (allow_save) {
        int record_hit = 0;
        if (g2048.score > stats.g2048_best) {
            stats.g2048_best = g2048.score;
            stats_dirty = 1;
            record_hit = 1;
        }
        if (mt > stats.g2048_max_tile) {
            stats.g2048_max_tile = mt;
            stats_dirty = 1;
        }
        if (hit_2048_now) {
            stats.g2048_wins++;
            stats_dirty = 1;
            stats_save();
            set_toast("YOU REACHED 2048!");
        } else if (g2048.game_over) {
            if (stats_dirty) stats_save();
            set_toast(record_hit ? "GAME OVER - NEW BEST!" : "GAME OVER! Z=Undo R=New");
        }
    }
    return 1;
}

static int g2048_undo(void) {
    if (!g2048.undo_valid) return 0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            g2048.grid[r][c] = g2048.undo_grid[r][c];
    g2048.score = g2048.undo_score;
    g2048.moves = g2048.undo_moves;
    g2048.won = g2048.undo_won;
    g2048.game_over = 0;
    g2048.undo_valid = 0;
    g2048_clear_fx();
    return 1;
}

static void g2048_tile_style(int val, unsigned *top_col, unsigned *bot_col,
                             unsigned *txt_col, unsigned *rim_col) {
    *rim_col = 0x334155u;
    switch (val) {
    case 0:
        *top_col = 0x1b2336u; *bot_col = 0x171e2eu; *txt_col = AG_MUTED;
        return;
    case 2:
        *top_col = 0xf1f5f9u; *bot_col = 0xcbd5e1u; *txt_col = 0x1e293bu;
        *rim_col = 0xffffffu; return;
    case 4:
        *top_col = 0xfef3c7u; *bot_col = 0xfde68au; *txt_col = 0x451a03u;
        *rim_col = 0xfffbebu; return;
    case 8:
        *top_col = 0xfdba74u; *bot_col = 0xf97316u; *txt_col = 0xffffffu;
        *rim_col = 0xfed7aau; return;
    case 16:
        *top_col = 0xfb7185u; *bot_col = 0xf43f5eu; *txt_col = 0xffffffu;
        *rim_col = 0xfecdd3u; return;
    case 32:
        *top_col = 0xf87171u; *bot_col = 0xdc2626u; *txt_col = 0xffffffu;
        *rim_col = 0xfca5a5u; return;
    case 64:
        *top_col = 0xef4444u; *bot_col = 0x991b1bu; *txt_col = 0xffffffu;
        *rim_col = 0xf87171u; return;
    case 128:
        *top_col = 0xfef08au; *bot_col = 0xeab308u; *txt_col = 0x1e293bu;
        *rim_col = 0xfef9c3u; return;
    case 256:
        *top_col = 0xfbbf24u; *bot_col = 0xd97706u; *txt_col = 0xffffffu;
        *rim_col = 0xfde68au; return;
    case 512:
        *top_col = 0x34d399u; *bot_col = 0x059669u; *txt_col = 0xffffffu;
        *rim_col = 0xa7f3d0u; return;
    case 1024:
        *top_col = 0x38bdf8u; *bot_col = 0x0284c7u; *txt_col = 0xffffffu;
        *rim_col = 0xbae6fdu; return;
    case 2048:
        *top_col = 0xc084fcu; *bot_col = 0x7e22ceu; *txt_col = 0xffffffu;
        *rim_col = 0xfde047u; return;
    default:
        /* 4096+ Royal Magenta / Gold */
        *top_col = 0xf472b6u; *bot_col = 0xbe185du; *txt_col = 0xffffffu;
        *rim_col = 0xfef08au; return;
    }
}

static int int_log2(int v) {
    int p = 0;
    while (v > 1) { v >>= 1; ++p; }
    return p;
}

static int render_2048(int clicked, int mx, int my) {
    int changed = 0;
    ag_panel(PLAY_X, PLAY_Y, PLAY_W, PLAY_H, AG_PANEL, AG_BORDER);

    /* Top Score Header inside Playfield */
    int hx = PLAY_X + 8;
    int hy = PLAY_Y + 6;
    int hw = PLAY_W - 16;

    /* Stylized 2048 Tile Logo */
    ag_grad_v(hx, hy, 86, 34, 0xfbbf24u, 0xd97706u);
    ag_frame(hx, hy, 86, 34, 0xfef08au);
    draw_centered_text(hx, hy, 86, 34, "2048", 0xffffffu, 2);

    /* Moves card */
    ag_panel(hx + 94, hy, 78, 34, AG_WELL, AG_BORDER);
    draw_centered_text(hx + 94, hy + 4, 78, 9, "MOVES", AG_MUTED, 1);
    char mstr[16];
    ag_int_str(mstr, g2048.moves);
    draw_centered_text(hx + 94, hy + 16, 78, 14, mstr, AG_TEXT, 1);

    /* Score card */
    ag_panel(hx + 178, hy, 122, 34, AG_WELL, AG_BORDER2);
    draw_centered_text(hx + 178, hy + 4, 122, 9, "SCORE", AG_ACCENT, 1);
    char sstr[16];
    ag_int_str(sstr, g2048.score);
    draw_centered_text(hx + 178, hy + 15, 122, 16, sstr, 0xffffffu, 2);

    /* Best score card */
    int shown_best = ag_max(g2048.score, stats.g2048_best);
    ag_panel(hx + hw - 124, hy, 124, 34, AG_WELL, 0x92400eu);
    draw_centered_text(hx + hw - 124, hy + 4, 124, 9, "BEST", 0xfacc15u, 1);
    char bstr[16];
    ag_int_str(bstr, shown_best);
    draw_centered_text(hx + hw - 124, hy + 15, 124, 16, bstr, 0xfef08au, 2);

    /* 4x4 Grid Board Container (256 x 256 centered) */
    int board_sz = 256;
    int bx = PLAY_X + (PLAY_W - board_sz) / 2;
    int by = PLAY_Y + 46;
    ag_panel(bx, by, board_sz, board_sz, 0x0e1420u, AG_BORDER2);
    ag_frame(bx + 1, by + 1, board_sz - 2, board_sz - 2, 0x1e293bu);

    int gap = 8;
    int tile = 54;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            int tx = bx + gap + c * (tile + gap);
            int ty = by + gap + r * (tile + gap);
            int val = g2048.grid[r][c];
            unsigned ctop, cbot, ctxt, crim;
            g2048_tile_style(val, &ctop, &cbot, &ctxt, &crim);

            if (val == 0) {
                ag_panel(tx, ty, tile, tile, ctop, 0x263147u);
            } else {
                ag_grad_v(tx, ty, tile, tile, ctop, cbot);
                ag_rect(tx + 1, ty + 1, tile - 2, 2, ag_blend(ctop, 0xffffffu, 85));
                ag_rect(tx + 1, ty + tile - 3, tile - 2, 2, ag_blend(cbot, 0x000000u, 90));
                ag_frame(tx, ty, tile, tile, crim);
                if (val >= 2048) {
                    ag_frame(tx + 1, ty + 1, tile - 2, tile - 2, 0xfde047u);
                } else if (g2048.merged[r][c]) {
                    ag_frame(tx - 1, ty - 1, tile + 2, tile + 2, 0xfef08au);
                } else if (r == g2048.spawn_r && c == g2048.spawn_c) {
                    ag_frame(tx - 1, ty - 1, tile + 2, tile + 2, AG_ACCENT);
                }

                char vbuf[16];
                ag_int_str(vbuf, val);
                int len = ag_slen(vbuf);
                int scale = (len <= 2) ? 3 : (len <= 4 ? 2 : 1);
                /* Subtle shadow for bright text */
                if (ctxt == 0xffffffu) {
                    draw_centered_text(tx + 1, ty + 1, tile, tile, vbuf, 0x0f172au, scale);
                }
                draw_centered_text(tx, ty, tile, tile, vbuf, ctxt, scale);
            }
        }
    }

    /* Win or Game Over Overlay */
    if (g2048.won && !g2048.won_dismissed) {
        ag_rect_a(bx + 12, by + 72, board_sz - 24, 112, 0x1a1033u, 228);
        ag_frame(bx + 12, by + 72, board_sz - 24, 112, 0xfde047u);
        draw_centered_text(bx + 12, by + 84, board_sz - 24, 22, "2048 REACHED!", 0xfde047u, 2);
        draw_centered_text(bx + 12, by + 114, board_sz - 24, 12, "Keep sliding for 4096+", AG_TEXT, 1);
        if (ag_button(bx + 26, by + 142, 98, 26, "CONTINUE", 1, AG_OK, clicked, mx, my)) {
            g2048.won_dismissed = 1;
            changed = 1;
        }
        if (ag_button(bx + 132, by + 142, 98, 26, "NEW GAME", 0, AG_WARN, clicked, mx, my)) {
            g2048_new_game();
            changed = 1;
        }
    } else if (g2048.game_over) {
        ag_rect_a(bx + 12, by + 72, board_sz - 24, 112, 0x260c14u, 228);
        ag_frame(bx + 12, by + 72, board_sz - 24, 112, AG_DANGER);
        draw_centered_text(bx + 12, by + 84, board_sz - 24, 22, "GAME OVER", 0xfca5a5u, 2);
        char fmsg[32];
        fmsg[0] = 0;
        str_cat(fmsg, (int)sizeof(fmsg), "FINAL SCORE: ");
        str_cat_int(fmsg, (int)sizeof(fmsg), g2048.score);
        draw_centered_text(bx + 12, by + 114, board_sz - 24, 12, fmsg, AG_TEXT, 1);
        if (g2048.undo_valid) {
            if (ag_button(bx + 26, by + 142, 98, 26, "UNDO [Z]", 1, AG_ACCENT, clicked, mx, my)) {
                g2048_undo();
                set_toast("Undid last move");
                changed = 1;
            }
            if (ag_button(bx + 132, by + 142, 98, 26, "TRY AGAIN", 0, AG_WARN, clicked, mx, my)) {
                g2048_new_game();
                changed = 1;
            }
        } else {
            if (ag_button(bx + 68, by + 142, 120, 26, "TRY AGAIN [R]", 1, AG_WARN, clicked, mx, my)) {
                g2048_new_game();
                changed = 1;
            }
        }
    }

    /* Right Sidebar: Clickable D-Pad + Undo + Progress + Stats */
    ag_panel(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL, AG_BORDER);
    int sx = SIDE_X + 8;
    int sw = SIDE_W - 16;
    int sy = SIDE_Y + 8;

    ag_text(sx, sy, "MOVE PAD (WASD)", AG_MUTED);
    sy += 12;

    /* Cross D-Pad */
    int dp_w = 50, dp_h = 26;
    int dp_cx = sx + (sw - dp_w) / 2;
    /* UP */
    if (ag_button(dp_cx, sy, dp_w, dp_h, "W", 0, AG_WARN, clicked, mx, my)) {
        if (g2048_move(DIR_UP, 1, 1)) changed = 1;
    }
    ag_tri(dp_cx + 12, sy + 9, dp_cx + 7, sy + 17, dp_cx + 17, sy + 17, AG_WARN);

    /* LEFT / RIGHT */
    int mid_y = sy + dp_h + 4;
    if (ag_button(sx, mid_y, dp_w, dp_h, "A", 0, AG_WARN, clicked, mx, my)) {
        if (g2048_move(DIR_LEFT, 1, 1)) changed = 1;
    }
    ag_tri(sx + 7, mid_y + 13, sx + 15, mid_y + 8, sx + 15, mid_y + 18, AG_WARN);

    /* Center jewel */
    ag_panel(dp_cx + 8, mid_y + 4, dp_w - 16, dp_h - 8, AG_WELL, AG_BORDER);
    ag_fill_circle(dp_cx + dp_w / 2, mid_y + dp_h / 2, 4, AG_WARN);

    int rx = sx + sw - dp_w;
    if (ag_button(rx, mid_y, dp_w, dp_h, "D", 0, AG_WARN, clicked, mx, my)) {
        if (g2048_move(DIR_RIGHT, 1, 1)) changed = 1;
    }
    ag_tri(rx + dp_w - 7, mid_y + 13, rx + dp_w - 15, mid_y + 8, rx + dp_w - 15, mid_y + 18, AG_WARN);

    /* DOWN */
    int bot_y = mid_y + dp_h + 4;
    if (ag_button(dp_cx, bot_y, dp_w, dp_h, "S", 0, AG_WARN, clicked, mx, my)) {
        if (g2048_move(DIR_DOWN, 1, 1)) changed = 1;
    }
    ag_tri(dp_cx + 12, bot_y + 17, dp_cx + 7, bot_y + 9, dp_cx + 17, bot_y + 9, AG_WARN);

    /* Undo + New Game */
    sy = bot_y + dp_h + 10;
    if (ag_button(sx, sy, sw, 24, g2048.undo_valid ? "UNDO MOVE [Z]" : "UNDO (NONE)",
                  g2048.undo_valid, AG_ACCENT, clicked, mx, my)) {
        if (g2048_undo()) {
            set_toast("Undid 1 move");
            changed = 1;
        }
    }
    sy += 28;
    if (ag_button(sx, sy, sw, 24, "NEW GAME [R]", 0, AG_OK, clicked, mx, my)) {
        if (stats_dirty) stats_save();
        g2048_new_game();
        set_toast("New 2048 game");
        changed = 1;
    }

    /* Goal Progress Card */
    sy += 32;
    int mt = g2048_max_tile();
    int pgoal = ag_clamp((int_log2(mt) * 100) / 11, 0, 100);
    ag_panel(sx, sy, sw, 42, AG_WELL, AG_BORDER);
    ag_text(sx + 6, sy + 6, "MAX TILE:", AG_MUTED);
    char mtstr[16];
    ag_int_str(mtstr, mt);
    ag_text(sx + sw - ag_slen(mtstr) * 6 - 6, sy + 6, mtstr, 0xfde047u);
    ag_panel(sx + 6, sy + 20, sw - 12, 12, 0x0f1624u, AG_BORDER);
    int fw = ((sw - 14) * pgoal) / 100;
    if (fw > 0) ag_grad_h(sx + 7, sy + 21, fw, 10, AG_WARN, AG_ACCENT2);

    /* Persistent Records Card */
    sy += 48;
    ag_panel(sx, sy, sw, 58, AG_WELL, AG_BORDER);
    ag_text(sx + 6, sy + 6, "ALL-TIME STATS", AG_WARN);
    ag_text(sx + 6, sy + 19, "BEST SCORE:", AG_MUTED);
    char bs2[16]; ag_int_str(bs2, shown_best);
    ag_text(sx + sw - ag_slen(bs2) * 6 - 6, sy + 19, bs2, 0xfef08au);
    ag_text(sx + 6, sy + 32, "TOP TILE  :", AG_MUTED);
    char bt2[16]; ag_int_str(bt2, ag_max(mt, stats.g2048_max_tile));
    ag_text(sx + sw - ag_slen(bt2) * 6 - 6, sy + 32, bt2, AG_ACCENT);
    ag_text(sx + 6, sy + 45, "2048 WINS :", AG_MUTED);
    char bw2[16]; ag_int_str(bw2, stats.g2048_wins);
    ag_text(sx + sw - ag_slen(bw2) * 6 - 6, sy + 45, bw2, AG_OK);

    sy += 64;
    ag_text(sx + 4, sy, "Slide & merge tiles", AG_MUTED);
    ag_text(sx + 4, sy + 10, "Hit 2048 and 4096+!", AG_MUTED);

    return changed;
}

/* =========================================================================
 *  GAME 3: LIGHTS OUT (5x5)
 * ========================================================================= */

#define LO_N 5

/* Exact 2D nullspace basis ("quiet patterns") of 5x5 Lights Out over GF(2).
 * Toggling all 1-bits of any quiet pattern leaves the 5x5 board unchanged.
 * Reducing the tracked solution modulo {0, Q1, Q2, Q1^Q2} guarantees optimal
 * (minimum-click) par targets and shortest possible Hint sequences! */
static const unsigned lo_quiet[4] = {
    0u,
    /* Q1 (weight 16): rows 01110, 10101, 11011, 10101, 01110 */
    (0x0eu << 0) | (0x15u << 5) | (0x1bu << 10) | (0x15u << 15) | (0x0eu << 20),
    /* Q2 (weight 12): rows 10101, 10101, 00000, 10101, 10101 */
    (0x15u << 0) | (0x15u << 5) | (0x00u << 10) | (0x15u << 15) | (0x15u << 20),
    /* Q3 = Q1 ^ Q2 (weight 12): rows 11011, 00000, 11011, 00000, 11011 */
    (0x1bu << 0) | (0x00u << 5) | (0x1bu << 10) | (0x00u << 15) | (0x1bu << 20)
};

static struct {
    unsigned grid_mask;       /* bit (r*5 + c) = light ON */
    unsigned sol_mask;        /* bit (r*5 + c) = click needed to solve */
    unsigned init_grid_mask;  /* starting pattern for Reset */
    unsigned init_sol_mask;
    int level;
    int moves;
    int par;
    int hints_used;
    int hint_r, hint_c;       /* -1 if no active hint */
    int last_r, last_c;
    int cleared;
    int seq;
} lo;

static int popcount25(unsigned m) {
    int c = 0;
    m &= 0x1ffffffu;
    while (m) {
        c += (int)(m & 1u);
        m >>= 1;
    }
    return c;
}

static unsigned lo_minimize_sol(unsigned s) {
    s &= 0x1ffffffu;
    unsigned best = s;
    int best_w = popcount25(s);
    for (int i = 1; i < 4; ++i) {
        unsigned cand = s ^ lo_quiet[i];
        int w = popcount25(cand);
        if (w < best_w) {
            best_w = w;
            best = cand;
        }
    }
    return best;
}

static unsigned lo_toggle_mask(int r, int c) {
    unsigned m = 0u;
    if (r < 0 || r >= LO_N || c < 0 || c >= LO_N) return 0u;
    m |= 1u << (r * LO_N + c);
    if (r > 0)        m |= 1u << ((r - 1) * LO_N + c);
    if (r + 1 < LO_N) m |= 1u << ((r + 1) * LO_N + c);
    if (c > 0)        m |= 1u << (r * LO_N + (c - 1));
    if (c + 1 < LO_N) m |= 1u << (r * LO_N + (c + 1));
    return m;
}

static void lo_generate_level(int level, unsigned seed_extra) {
    if (level < 1) level = 1;
    lo.level = level;
    lo.seq++;
    rng_seed((unsigned)vibe_clock_ms() ^ ((unsigned)level * 0x85ebca6bu) ^
             ((unsigned)lo.seq * 0xc2b2ae35u) ^ seed_extra);

    /* Scale target complexity smoothly from 3 clicks (Lv 1) up to 11 clicks */
    int want = ag_clamp(level + 2, 3, 11);

    int idx[25];
    for (int attempt = 0; attempt < 8; ++attempt) {
        for (int i = 0; i < 25; ++i) idx[i] = i;
        for (int i = 24; i > 0; --i) {
            int j = (int)rng_range((unsigned)(i + 1));
            int t = idx[i]; idx[i] = idx[j]; idx[j] = t;
        }
        unsigned gm = 0u;
        unsigned sm = 0u;
        for (int i = 0; i < want; ++i) {
            int pos = idx[i];
            gm ^= lo_toggle_mask(pos / LO_N, pos % LO_N);
            sm ^= (1u << pos);
        }
        sm = lo_minimize_sol(sm);
        if (gm != 0u && popcount25(sm) >= ag_min(want, 3)) {
            lo.grid_mask = gm;
            lo.sol_mask = sm;
            break;
        }
        /* Fallback guarantee if a rare nullspace cancellation occurred */
        if (gm == 0u) {
            gm ^= lo_toggle_mask(2, 2);
            sm = lo_minimize_sol(sm ^ (1u << 12));
        }
        lo.grid_mask = gm;
        lo.sol_mask = sm;
    }

    lo.init_grid_mask = lo.grid_mask;
    lo.init_sol_mask = lo.sol_mask;
    lo.par = popcount25(lo.sol_mask);
    lo.moves = 0;
    lo.hints_used = 0;
    lo.hint_r = -1;
    lo.hint_c = -1;
    lo.last_r = -1;
    lo.last_c = -1;
    lo.cleared = 0;
}

static void lo_reset_level(void) {
    lo.grid_mask = lo.init_grid_mask;
    lo.sol_mask = lo.init_sol_mask;
    lo.moves = 0;
    lo.hint_r = -1;
    lo.hint_c = -1;
    lo.last_r = -1;
    lo.last_c = -1;
    lo.cleared = 0;
}

static int lo_get_hint(int *out_r, int *out_c) {
    unsigned s = lo_minimize_sol(lo.sol_mask);
    lo.sol_mask = s;
    for (int i = 0; i < 25; ++i) {
        if (s & (1u << i)) {
            if (out_r) *out_r = i / LO_N;
            if (out_c) *out_c = i % LO_N;
            return 1;
        }
    }
    return 0;
}

static void lo_click_tile(int r, int c, int allow_save) {
    if (r < 0 || r >= LO_N || c < 0 || c >= LO_N) return;
    if (lo.cleared) return;

    lo.grid_mask ^= lo_toggle_mask(r, c);
    lo.sol_mask = lo_minimize_sol(lo.sol_mask ^ (1u << (r * LO_N + c)));
    lo.moves++;
    lo.last_r = r;
    lo.last_c = c;
    lo.hint_r = -1;
    lo.hint_c = -1;

    if (lo.grid_mask == 0u) {
        lo.cleared = 1;
        lo.sol_mask = 0u;
        if (allow_save) {
            stats.lo_solved++;
            if (lo.moves <= lo.par && lo.hints_used == 0) {
                stats.lo_perfect++;
            }
            if (lo.level + 1 > stats.lo_best_level) {
                stats.lo_best_level = lo.level + 1;
            }
            stats_dirty = 1;
            stats_save();
            set_toast(lo.moves <= lo.par ? "PERFECT CLEAR! <= PAR" : "LEVEL CLEARED!");
        }
    }
}

static void lo_trigger_hint(void) {
    if (lo.cleared) return;
    int hr = -1, hc = -1;
    if (lo_get_hint(&hr, &hc)) {
        if (lo.hint_r != hr || lo.hint_c != hc) {
            lo.hints_used++;
        }
        lo.hint_r = hr;
        lo.hint_c = hc;
    }
}

static int render_lights_out(int clicked, int mx, int my, unsigned long now_ms) {
    int changed = 0;
    ag_panel(PLAY_X, PLAY_Y, PLAY_W, PLAY_H, AG_PANEL, AG_BORDER);

    /* Top HUD Strip */
    int hx = PLAY_X + 8;
    int hy = PLAY_Y + 6;
    int hw = PLAY_W - 16;
    ag_panel(hx, hy, hw, 34, AG_WELL, AG_BORDER2);

    /* Level badge */
    ag_grad_h(hx + 5, hy + 5, 92, 24, 0x6d28d9u, 0xa855f7u);
    ag_frame(hx + 5, hy + 5, 92, 24, 0xd8b4feu);
    char lstr[16];
    lstr[0] = 0;
    str_cat(lstr, (int)sizeof(lstr), "LEVEL ");
    str_cat_int(lstr, (int)sizeof(lstr), lo.level);
    draw_centered_text(hx + 5, hy + 5, 92, 24, lstr, 0xffffffu, 1);

    /* Moves */
    ag_panel(hx + 104, hy + 5, 96, 24, 0x0c111bu, AG_BORDER);
    ag_text(hx + 110, hy + 13, "MOVES:", AG_MUTED);
    char mvstr[12]; fmt_pad(mvstr, lo.moves, 2);
    ag_text(hx + 154, hy + 13, mvstr, lo.moves <= lo.par ? AG_OK : AG_WARN);

    /* Par */
    ag_panel(hx + 206, hy + 5, 86, 24, 0x0c111bu, AG_BORDER);
    ag_text(hx + 212, hy + 13, "PAR:", AG_MUTED);
    char prstr[12]; fmt_pad(prstr, lo.par, 2);
    ag_text(hx + 244, hy + 13, prstr, 0xfde047u);

    /* Lit count */
    int lit = popcount25(lo.grid_mask);
    ag_panel(hx + hw - 130, hy + 5, 124, 24, 0x0c111bu, AG_BORDER);
    ag_text(hx + hw - 122, hy + 13, "LIT:", AG_MUTED);
    char ltstr[12]; fmt_pad(ltstr, lit, 2);
    ag_text(hx + hw - 92, hy + 13, ltstr, lit ? 0xfacc15u : AG_OK);
    ag_text(hx + hw - 66, hy + 13, "REM:", AG_MUTED);
    char rmstr[12]; fmt_pad(rmstr, popcount25(lo.sol_mask), 2);
    ag_text(hx + hw - 36, hy + 13, rmstr, AG_ACCENT);

    /* 5x5 Synthesizer Pad Board (256 x 256 centered) */
    int board_sz = 256;
    int bx = PLAY_X + (PLAY_W - board_sz) / 2;
    int by = PLAY_Y + 46;
    ag_panel(bx, by, board_sz, board_sz, 0x0b0f18u, AG_BORDER2);

    int gap = 6;
    int tile = 44; /* 6*6 + 5*44 = 256 */
    int pulse = (int)((now_ms / 240ul) & 1ul);

    /* Handle grid click */
    if (clicked && !lo.cleared && ag_hit(mx, my, bx, by, board_sz, board_sz)) {
        for (int r = 0; r < LO_N; ++r) {
            for (int c = 0; c < LO_N; ++c) {
                int tx = bx + gap + c * (tile + gap);
                int ty = by + gap + r * (tile + gap);
                if (ag_hit(mx, my, tx, ty, tile, tile)) {
                    lo_click_tile(r, c, 1);
                    changed = 1;
                }
            }
        }
    }

    /* Render 5x5 lights */
    for (int r = 0; r < LO_N; ++r) {
        for (int c = 0; c < LO_N; ++c) {
            int tx = bx + gap + c * (tile + gap);
            int ty = by + gap + r * (tile + gap);
            int is_on = (lo.grid_mask >> (r * LO_N + c)) & 1u;
            int is_hint = (r == lo.hint_r && c == lo.hint_c);
            int is_last = (r == lo.last_r && c == lo.last_c);

            if (is_on) {
                /* Warm radiant glowing LED pad */
                ag_rect(tx - 1, ty - 1, tile + 2, tile + 2, 0x6b4f10u);
                ag_grad_v(tx, ty, tile, tile, 0xfde047u, 0xf59e0bu);
                ag_rect(tx + 2, ty + 2, tile - 4, 3, 0xfef9c3u);
                ag_rect(tx + 8, ty + 8, tile - 16, tile - 16, 0xfef08au);
                ag_fill_circle(tx + tile / 2, ty + tile / 2, 7, 0xfffbebu);
                ag_frame(tx, ty, tile, tile, 0xfef08au);
            } else {
                /* Dormant smoked-glass pad */
                ag_grad_v(tx, ty, tile, tile, 0x1a2335u, 0x121927u);
                ag_frame(tx, ty, tile, tile, is_last ? 0x6d28d9u : 0x2b3852u);
                ag_panel(tx + 7, ty + 7, tile - 14, tile - 14, 0x101622u, 0x222d44u);
                ag_fill_circle(tx + tile / 2, ty + tile / 2, 3, 0x29364fu);
            }

            /* Animated Hint Reticle */
            if (is_hint) {
                unsigned hcol = pulse ? 0x38bdf8u : 0xf472b6u;
                ag_frame(tx - 2, ty - 2, tile + 4, tile + 4, hcol);
                ag_frame(tx - 1, ty - 1, tile + 2, tile + 2, hcol);
                ag_rect(tx + 3, ty + 3, 9, 2, hcol);
                ag_rect(tx + 3, ty + 3, 2, 9, hcol);
                ag_rect(tx + tile - 12, ty + 3, 9, 2, hcol);
                ag_rect(tx + tile - 5, ty + 3, 2, 9, hcol);
                ag_rect(tx + 3, ty + tile - 5, 9, 2, hcol);
                ag_rect(tx + 3, ty + tile - 12, 2, 9, hcol);
                ag_rect(tx + tile - 12, ty + tile - 5, 9, 2, hcol);
                ag_rect(tx + tile - 5, ty + tile - 12, 2, 9, hcol);
                ag_panel(tx + 8, ty + tile - 14, tile - 16, 11, 0x0b1220u, hcol);
                draw_centered_text(tx + 8, ty + tile - 14, tile - 16, 11, "HINT", hcol, 1);
            }
        }
    }

    /* Level Cleared Celebration Overlay */
    if (lo.cleared) {
        ag_rect_a(bx + 10, by + 64, board_sz - 20, 128, 0x0c1a28u, 232);
        ag_frame(bx + 10, by + 64, board_sz - 20, 128, AG_OK);
        draw_centered_text(bx + 10, by + 76, board_sz - 20, 20, "ALL LIGHTS OUT!", 0x86efacu, 2);

        const char *stars = (lo.moves <= lo.par && lo.hints_used == 0) ? "*** PERFECT! ***" :
                            (lo.moves <= lo.par + 3) ? "** GREAT CLEAR **" : "* LEVEL SOLVED *";
        unsigned scol = (lo.moves <= lo.par && lo.hints_used == 0) ? 0xfde047u : AG_ACCENT;
        draw_centered_text(bx + 10, by + 104, board_sz - 20, 12, stars, scol, 1);

        char sum[40];
        sum[0] = 0;
        str_cat(sum, (int)sizeof(sum), "MOVES ");
        str_cat_int(sum, (int)sizeof(sum), lo.moves);
        str_cat(sum, (int)sizeof(sum), "  /  PAR ");
        str_cat_int(sum, (int)sizeof(sum), lo.par);
        draw_centered_text(bx + 10, by + 122, board_sz - 20, 12, sum, AG_TEXT, 1);

        if (ag_button(bx + 46, by + 146, board_sz - 92, 28, "NEXT LEVEL [N]", 1,
                      AG_ACCENT2, clicked, mx, my)) {
            lo_generate_level(lo.level + 1, 0u);
            set_toast("Advanced to next level!");
            changed = 1;
        }
    }

    /* Right Sidebar */
    ag_panel(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL, AG_BORDER);
    int sx = SIDE_X + 8;
    int sw = SIDE_W - 16;
    int sy = SIDE_Y + 8;

    ag_text(sx, sy, "PUZZLE CONTROLS", AG_MUTED);
    sy += 12;

    if (ag_button(sx, sy, sw, 26, "SHOW HINT [H]", lo.hint_r >= 0, AG_ACCENT, clicked, mx, my)) {
        lo_trigger_hint();
        if (lo.hint_r >= 0) set_toast("Hint highlighted!");
        changed = 1;
    }
    sy += 31;
    if (ag_button(sx, sy, sw, 24, "RESET LEVEL [R]", 0, AG_WARN, clicked, mx, my)) {
        lo_reset_level();
        set_toast("Level reset");
        changed = 1;
    }
    sy += 29;
    if (ag_button(sx, sy, sw, 24, lo.cleared ? "NEXT LEVEL [N]" : "NEW PUZZLE [N]",
                  lo.cleared, AG_ACCENT2, clicked, mx, my)) {
        lo_generate_level(lo.cleared ? lo.level + 1 : lo.level, 0x1357u);
        set_toast(lo.cleared ? "Next level!" : "New solvable puzzle");
        changed = 1;
    }

    /* Level stepper */
    sy += 32;
    ag_text(sx, sy, "SELECT LEVEL", AG_MUTED);
    sy += 11;
    int bprev = 36;
    if (ag_button(sx, sy, bprev, 22, "<", 0, AG_ACCENT2, clicked, mx, my)) {
        if (lo.level > 1) {
            lo_generate_level(lo.level - 1, 0u);
            changed = 1;
        }
    }
    ag_panel(sx + bprev + 4, sy, sw - bprev * 2 - 8, 22, AG_WELL, AG_BORDER);
    char lvnum[16];
    lvnum[0] = 0;
    str_cat(lvnum, (int)sizeof(lvnum), "LV ");
    str_cat_int(lvnum, (int)sizeof(lvnum), lo.level);
    draw_centered_text(sx + bprev + 4, sy, sw - bprev * 2 - 8, 22, lvnum, 0xd8b4feu, 1);
    if (ag_button(sx + sw - bprev, sy, bprev, 22, ">", 0, AG_ACCENT2, clicked, mx, my)) {
        lo_generate_level(lo.level + 1, 0u);
        changed = 1;
    }

    /* Hint Solver Info Card */
    sy += 30;
    ag_panel(sx, sy, sw, 46, AG_WELL, AG_BORDER);
    ag_text(sx + 6, sy + 6, "OPTIMAL SOLVER", AG_ACCENT);
    char rem_s[28];
    rem_s[0] = 0;
    str_cat(rem_s, (int)sizeof(rem_s), "CLICKS LEFT: ");
    str_cat_int(rem_s, (int)sizeof(rem_s), popcount25(lo.sol_mask));
    ag_text(sx + 6, sy + 19, rem_s, AG_TEXT);
    char hnt_s[28];
    hnt_s[0] = 0;
    str_cat(hnt_s, (int)sizeof(hnt_s), "HINTS USED : ");
    str_cat_int(hnt_s, (int)sizeof(hnt_s), lo.hints_used);
    ag_text(sx + 6, sy + 32, hnt_s, AG_MUTED);

    /* Persistent Stats Card */
    sy += 52;
    ag_panel(sx, sy, sw, 58, AG_WELL, AG_BORDER);
    ag_text(sx + 6, sy + 6, "LIGHTS OUT STATS", AG_ACCENT2);
    ag_text(sx + 6, sy + 19, "MAX LEVEL:", AG_MUTED);
    char b1[12]; ag_int_str(b1, ag_max(lo.level, stats.lo_best_level));
    ag_text(sx + sw - ag_slen(b1) * 6 - 6, sy + 19, b1, 0xd8b4feu);
    ag_text(sx + 6, sy + 32, "CLEARED  :", AG_MUTED);
    char b2[12]; ag_int_str(b2, stats.lo_solved);
    ag_text(sx + sw - ag_slen(b2) * 6 - 6, sy + 32, b2, AG_OK);
    ag_text(sx + 6, sy + 45, "PERFECT  :", AG_MUTED);
    char b3[12]; ag_int_str(b3, stats.lo_perfect);
    ag_text(sx + sw - ag_slen(b3) * 6 - 6, sy + 45, b3, 0xfde047u);

    sy += 63;
    ag_panel(sx, sy, sw, 34, 0x121826u, AG_BORDER);
    ag_text(sx + 6, sy + 6, "Click toggles tile +", AG_MUTED);
    ag_text(sx + 6, sy + 17, "4 orthogonal tiles.", AG_MUTED);

    return changed;
}

/* =========================================================================
 *  Application Shell, Top Tabs, BMP Export & Input
 * ========================================================================= */

static int active_game = GAME_MINES;
static int want_quit = 0;
static int want_export_bmp = 0;

static long export_screenshot_bmp(char *saved_path, int cap) {
    for (int idx = 1; idx <= 9; ++idx) {
        char path[64];
        build_numbered_path(path, (int)sizeof(path), "/home/user/vibemines", ".bmp", idx);
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static int render_frame(int clicked, int mx, int my, unsigned long now_ms) {
    int changed = 0;
    ag_clear(AG_BG);

    /* Top Bar with 3 Switchable Game Tabs */
    ag_grad_h(0, 0, AG_W, TOP_H, 0x141b29u, 0x1d273eu);
    ag_rect(0, TOP_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14,
            active_game == GAME_MINES ? AG_ACCENT :
            (active_game == GAME_2048 ? AG_WARN : AG_ACCENT2));
    ag_text(14, 8, "VIBEMINES", AG_TEXT);

    if (ag_button(80, 3, 114, 18, "1 MINESWEEPER", active_game == GAME_MINES,
                  AG_ACCENT, clicked, mx, my)) {
        if (active_game != GAME_MINES) {
            if (stats_dirty) stats_save();
            active_game = GAME_MINES;
            changed = 1;
        }
    }
    if (ag_button(198, 3, 80, 18, "2 2048", active_game == GAME_2048,
                  AG_WARN, clicked, mx, my)) {
        if (active_game != GAME_2048) {
            if (stats_dirty) stats_save();
            active_game = GAME_2048;
            changed = 1;
        }
    }
    if (ag_button(282, 3, 112, 18, "3 LIGHTS OUT", active_game == GAME_LIGHTS,
                  AG_ACCENT2, clicked, mx, my)) {
        if (active_game != GAME_LIGHTS) {
            if (stats_dirty) stats_save();
            active_game = GAME_LIGHTS;
            changed = 1;
        }
    }

    /* Right-side global buttons */
    const char *bmp_lbl = (active_game == GAME_2048) ? "BMP [B]" : "BMP [S]";
    if (ag_button(506, 3, 68, 18, bmp_lbl, 0, AG_OK, clicked, mx, my)) {
        want_export_bmp = 1;
        changed = 1;
    }
    if (ag_button(578, 3, 56, 18, "QUIT [Q]", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
        changed = 1;
    }

    /* Active Game Body */
    if (active_game == GAME_MINES) {
        if (render_minesweeper(clicked, mx, my, now_ms)) changed = 1;
    } else if (active_game == GAME_2048) {
        if (render_2048(clicked, mx, my)) changed = 1;
    } else {
        if (render_lights_out(clicked, mx, my, now_ms)) changed = 1;
    }

    /* Bottom Status Bar */
    const char *hint =
        (active_game == GAME_MINES)
            ? "1-3:Games  F:Dig/Flag  R:New  S:Save BMP  Q/Esc:Quit"
        : (active_game == GAME_2048)
            ? "1-3:Games  W/A/S/D:Slide  Z:Undo  R:New  B:BMP  Q/Esc:Quit"
            : "1-3:Games  Click:Toggle+4  H:Hint  R:Reset  N:Next  S:BMP";

    const char *right = (toast_msg[0] && now_ms < toast_until_ms)
                        ? toast_msg
                        : "VibeMines 3-in-1";
    ag_statusbar(hint, right);

    return changed;
}

static int handle_key(int k) {
    if (k == 27 || k == 'q' || k == 'Q') {
        want_quit = 1;
        return 1;
    }
    if (k == '1') {
        if (active_game != GAME_MINES) {
            if (stats_dirty) stats_save();
            active_game = GAME_MINES;
            return 1;
        }
        return 0;
    }
    if (k == '2') {
        if (active_game != GAME_2048) {
            if (stats_dirty) stats_save();
            active_game = GAME_2048;
            return 1;
        }
        return 0;
    }
    if (k == '3') {
        if (active_game != GAME_LIGHTS) {
            if (stats_dirty) stats_save();
            active_game = GAME_LIGHTS;
            return 1;
        }
        return 0;
    }

    if (k == 'b' || k == 'B') {
        want_export_bmp = 1;
        return 1;
    }

    if (active_game == GAME_MINES) {
        if (k == 'f' || k == 'F' || k == ' ') {
            ms.flag_mode ^= 1;
            set_toast(ms.flag_mode ? "Flag mode ON" : "Dig mode ON");
            return 1;
        }
        if (k == 'r' || k == 'R' || k == 'n' || k == 'N') {
            ms_new_game(ms.diff);
            set_toast("New Minesweeper board");
            return 1;
        }
        if (k == 's' || k == 'S') {
            want_export_bmp = 1;
            return 1;
        }
        return 0;
    }

    if (active_game == GAME_2048) {
        if (k == 'w' || k == 'W' || k == 'i' || k == 'I')
            return g2048_move(DIR_UP, 1, 1);
        if (k == 's' || k == 'S' || k == 'k' || k == 'K')
            return g2048_move(DIR_DOWN, 1, 1);
        if (k == 'a' || k == 'A' || k == 'j' || k == 'J')
            return g2048_move(DIR_LEFT, 1, 1);
        if (k == 'd' || k == 'D' || k == 'l' || k == 'L')
            return g2048_move(DIR_RIGHT, 1, 1);
        if (k == 'z' || k == 'Z' || k == 'u' || k == 'U') {
            if (g2048_undo()) {
                set_toast("Undid 1 move");
                return 1;
            }
            return 0;
        }
        if (k == 'r' || k == 'R' || k == 'n' || k == 'N') {
            if (stats_dirty) stats_save();
            g2048_new_game();
            set_toast("New 2048 game");
            return 1;
        }
        if (k == '\n' && g2048.won && !g2048.won_dismissed) {
            g2048.won_dismissed = 1;
            return 1;
        }
        return 0;
    }

    /* Lights Out */
    if (k == 'h' || k == 'H') {
        lo_trigger_hint();
        if (lo.hint_r >= 0) set_toast("Hint highlighted");
        return 1;
    }
    if (k == 'r' || k == 'R') {
        lo_reset_level();
        set_toast("Level reset");
        return 1;
    }
    if (k == 'n' || k == 'N' || (k == '\n' && lo.cleared)) {
        lo_generate_level(lo.cleared ? lo.level + 1 : lo.level, 0x2468u);
        set_toast(lo.cleared ? "Next level" : "New puzzle");
        return 1;
    }
    if (k == 's' || k == 'S') {
        want_export_bmp = 1;
        return 1;
    }
    return 0;
}

/* =========================================================================
 *  Buffer Allocation, CLI Help & Comprehensive Self-Test
 * ========================================================================= */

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
    vibe_print("VibeMines - 3-in-1 Classic Puzzle & Arcade Trio (640x360)\n\n");
    vibe_print("Usage: vibemines [--help | --self-test]\n\n");
    vibe_print("Games (switchable via top tabs or keys 1-3):\n");
    vibe_print("  1  Minesweeper  Easy 9x9 (10), Med 14x11 (24), Hard 18x12 (42)\n");
    vibe_print("                  Guaranteed safe 1st click, flood-fill, Dig/Flag [F]\n");
    vibe_print("  2  2048         4x4 vibrant gradient tiles (2..4096+), W/A/S/D or\n");
    vibe_print("                  clickable D-pad, single-step Undo [Z], Best Score\n");
    vibe_print("  3  Lights Out   5x5 solvable puzzles, Par target, GF(2) Hint [H]\n\n");
    vibe_print("Global Keys:\n");
    vibe_print("  1 / 2 / 3       Switch active game\n");
    vibe_print("  R               New game / Reset Lights Out level\n");
    vibe_print("  S (or B)        Export screenshot to /home/user/vibemines.bmp\n");
    vibe_print("  Q / Esc         Save stats and quit cleanly\n\n");
    vibe_print("Files:\n");
    vibe_print("  /home/user/vibemines.stats   Persistent high scores\n");
    vibe_print("  /home/user/vibemines.bmp     24-bit BMP screenshot export\n");
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("vibemines: FAIL (alloc)\n");
        return 1;
    }

    stats_init_defaults(&stats);

    /* ------------------------------------------------------------------
     * 1. Minesweeper tests: safe 1st click, deterministic flood-fill, win
     * ------------------------------------------------------------------ */
    for (int d = 0; d < 3; ++d) {
        ms_new_game(d);
        int fx = ms.w / 2, fy = ms.h / 2;
        ms_dig_cell(fx, fy, 0);
        if (ms.status == MS_LOST || ms.st[fy][fx] != MS_REVEALED || ms.adj[fy][fx] != 0) {
            vibe_print("vibemines: FAIL (ms safe open)\n");
            return 1;
        }
        int mcnt = 0;
        for (int y = 0; y < ms.h; ++y) {
            for (int x = 0; x < ms.w; ++x) {
                if (ms.mine[y][x]) {
                    ++mcnt;
                    if (ag_abs(x - fx) <= 1 && ag_abs(y - fy) <= 1) {
                        vibe_print("vibemines: FAIL (ms 3x3 safe zone)\n");
                        return 1;
                    }
                }
            }
        }
        if (mcnt != ms.mines || ms.revealed < 9) {
            vibe_print("vibemines: FAIL (ms mine count/cascade)\n");
            return 1;
        }
    }

    /* Deterministic 9x9 flood-fill & win detection test:
     * Place 9 mines across row 4 (cols 0..8) + 1 mine at (8,8) = 10 mines.
     * Digging (0,0) must flood-reveal all 36 cells of rows 0..3 (row 3 has adj>0,
     * stopping flood before row 4). Flagging a cell in row 0 protects it. */
    ms_new_game(MS_EASY);
    ms.status = MS_PLAYING;
    for (int x = 0; x < 9; ++x) ms.mine[4][x] = 1;
    ms.mine[8][8] = 1;
    ms_recompute_adj();
    ms_toggle_flag(0, 1); /* Protect (x=0, y=1) with flag */
    int rev = ms_flood_reveal(0, 0);
    if (rev != 35 || ms.st[1][0] != MS_FLAGGED || ms.st[4][0] != MS_HIDDEN ||
        ms.st[5][0] != MS_HIDDEN) {
        vibe_print("vibemines: FAIL (ms flood-fill)\n");
        return 1;
    }
    ms_toggle_flag(0, 1); /* Unflag and dig rest of safe cells to verify win */
    for (int y = 0; y < ms.h; ++y) {
        for (int x = 0; x < ms.w; ++x) {
            if (!ms.mine[y][x] && ms.st[y][x] == MS_HIDDEN) {
                ms_dig_cell(x, y, 0);
            }
        }
    }
    if (ms.status != MS_WON || ms.flagged != ms.mines) {
        vibe_print("vibemines: FAIL (ms win detection)\n");
        return 1;
    }

    /* ------------------------------------------------------------------
     * 2. 2048 tests: slide/merge rules, undo, win & game-over detection
     * ------------------------------------------------------------------ */
    {
        int in1[4] = { 2, 2, 4, 4 }, out1[4], g1 = 0;
        int ch1 = g2048_slide_line(in1, out1, (unsigned char *)0, &g1);
        if (!ch1 || out1[0] != 4 || out1[1] != 8 || out1[2] != 0 || out1[3] != 0 || g1 != 12) {
            vibe_print("vibemines: FAIL (2048 [2,2,4,4])\n");
            return 1;
        }
        int in2[4] = { 2, 2, 2, 2 }, out2[4], g2 = 0;
        int ch2 = g2048_slide_line(in2, out2, (unsigned char *)0, &g2);
        if (!ch2 || out2[0] != 4 || out2[1] != 4 || out2[2] != 0 || out2[3] != 0 || g2 != 8) {
            vibe_print("vibemines: FAIL (2048 [2,2,2,2])\n");
            return 1;
        }
        int in3[4] = { 2, 4, 8, 16 }, out3[4], g3 = 0;
        int ch3 = g2048_slide_line(in3, out3, (unsigned char *)0, &g3);
        if (ch3 || g3 != 0) {
            vibe_print("vibemines: FAIL (2048 no-move)\n");
            return 1;
        }
    }

    /* Full board move, 2048 win detection, and single-step Undo */
    g2048_new_game();
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            g2048.grid[r][c] = 0;
    g2048.grid[0][0] = 1024;
    g2048.grid[0][3] = 1024;
    g2048.grid[1][0] = 2;
    g2048.grid[1][1] = 2;
    g2048.grid[1][2] = 4;
    g2048.grid[1][3] = 4;
    g2048.score = 100;
    g2048.won = 0;
    if (!g2048_move(DIR_LEFT, 0, 0) || !g2048.won ||
        g2048.grid[0][0] != 2048 || g2048.grid[1][0] != 4 || g2048.grid[1][1] != 8 ||
        g2048.score != 100 + 2048 + 12) {
        vibe_print("vibemines: FAIL (2048 move/win)\n");
        return 1;
    }
    if (!g2048_undo() || g2048.score != 100 || g2048.grid[0][0] != 1024 ||
        g2048.grid[0][3] != 1024 || g2048.won != 0 || g2048.undo_valid != 0) {
        vibe_print("vibemines: FAIL (2048 undo)\n");
        return 1;
    }

    /* Game-over detection on locked alternating grid */
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            g2048.grid[r][c] = ((r + c) & 1) ? 2 : 4;
    if (g2048_can_move()) {
        vibe_print("vibemines: FAIL (2048 game-over)\n");
        return 1;
    }

    /* ------------------------------------------------------------------
     * 3. Lights Out tests: toggle involution, 5-cell pattern & solver
     * ------------------------------------------------------------------ */
    {
        /* Verify exact toggle counts (center=5, edge=4, corner=3) and involution */
        if (popcount25(lo_toggle_mask(2, 2)) != 5 ||
            popcount25(lo_toggle_mask(0, 2)) != 4 ||
            popcount25(lo_toggle_mask(0, 0)) != 3) {
            vibe_print("vibemines: FAIL (lo toggle mask)\n");
            return 1;
        }
        unsigned base = 0x12a54b3u & 0x1ffffffu;
        for (int r = 0; r < LO_N; ++r) {
            for (int c = 0; c < LO_N; ++c) {
                unsigned m = lo_toggle_mask(r, c);
                unsigned once = base ^ m;
                unsigned twice = once ^ m;
                if (once == base || twice != base) {
                    vibe_print("vibemines: FAIL (lo involution)\n");
                    return 1;
                }
            }
        }
        /* Verify nullspace quiet patterns really preserve any board */
        for (int q = 1; q < 4; ++q) {
            unsigned g = base;
            for (int i = 0; i < 25; ++i) {
                if (lo_quiet[q] & (1u << i)) g ^= lo_toggle_mask(i / LO_N, i % LO_N);
            }
            if (g != base) {
                vibe_print("vibemines: FAIL (lo quiet pattern)\n");
                return 1;
            }
        }
        /* Generate levels 1..6 and verify Hint solves every level in == par moves */
        for (int lv = 1; lv <= 6; ++lv) {
            lo_generate_level(lv, (unsigned)(lv * 101));
            if (lo.grid_mask == 0u || lo.par < 1) {
                vibe_print("vibemines: FAIL (lo generate)\n");
                return 1;
            }
            int guard = 0;
            while (!lo.cleared && guard < 25) {
                int hr = -1, hc = -1;
                if (!lo_get_hint(&hr, &hc)) break;
                lo_click_tile(hr, hc, 0);
                ++guard;
            }
            if (!lo.cleared || lo.grid_mask != 0u || lo.moves != lo.par) {
                vibe_print("vibemines: FAIL (lo hint solve)\n");
                return 1;
            }
        }
    }

    /* ------------------------------------------------------------------
     * 4. Stats round-trip serialization check
     * ------------------------------------------------------------------ */
    {
        VibeStats a, b;
        stats_init_defaults(&a);
        stats_init_defaults(&b);
        a.ms_best[0] = 27; a.ms_wins = 5;
        a.g2048_best = 12340; a.g2048_max_tile = 2048; a.g2048_wins = 2;
        a.lo_best_level = 7; a.lo_solved = 6; a.lo_perfect = 4;
        char sbuf[512];
        int slen = stats_serialize(&a, sbuf, (int)sizeof(sbuf));
        if (!stats_parse_into(sbuf, slen, &b) ||
            b.ms_best[0] != 27 || b.ms_wins != 5 || b.g2048_best != 12340 ||
            b.g2048_max_tile != 2048 || b.lo_best_level != 7 || b.lo_perfect != 4) {
            vibe_print("vibemines: FAIL (stats parse)\n");
            return 1;
        }
    }

    /* ------------------------------------------------------------------
     * 5. Render all 3 game screens offscreen & export test BMP
     * ------------------------------------------------------------------ */
    lo_generate_level(3, 77u);
    lo_trigger_hint();
    active_game = GAME_LIGHTS;
    render_frame(0, 0, 0, 1000ul);

    g2048_new_game();
    g2048.grid[0][0] = 2;    g2048.grid[0][1] = 4;    g2048.grid[0][2] = 8;    g2048.grid[0][3] = 16;
    g2048.grid[1][0] = 32;   g2048.grid[1][1] = 64;   g2048.grid[1][2] = 128;  g2048.grid[1][3] = 256;
    g2048.grid[2][0] = 512;  g2048.grid[2][1] = 1024; g2048.grid[2][2] = 2048; g2048.grid[2][3] = 4096;
    g2048.score = 32768;
    active_game = GAME_2048;
    render_frame(0, 0, 0, 1000ul);

    ms_new_game(MS_EASY);
    ms_dig_cell(4, 4, 0);
    active_game = GAME_MINES;
    render_frame(0, 0, 0, 1000ul);

    const char *test_bmp = "/home/user/vibemines-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibemines: FAIL (export bmp ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibemines: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibemines: OK\n");
    return 0;
}

/* =========================================================================
 *  Main Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibemines: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibemines: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibemines: failed to open 640x360 canvas\n");
        return 1;
    }

    stats_load();
    ms_new_game(MS_EASY);
    g2048_new_game();
    lo_generate_level(ag_clamp(stats.lo_best_level, 1, 99), 0u);
    active_game = GAME_MINES;
    toast_msg[0] = 0;

    unsigned long last_tick_ms = (unsigned long)vibe_clock_ms();
    int dirty = 1;

    while (!want_quit) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) {
                if (stats_dirty) stats_save();
                return 0;
            }
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (want_quit) break;
        }
        if (want_quit) break;

        /* 2. Poll discrete mouse click */
        long clk = vibe_click();
        if (clk < 0) {
            if (stats_dirty) stats_save();
            return 0;
        }
        int clicked = (clk > 0);
        int mx = 0, my = 0;
        if (clicked) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 3. Periodic timer & animation checks */
        unsigned long now = (unsigned long)vibe_clock_ms();
        if (now - last_tick_ms >= 100ul) {
            last_tick_ms = now;
            if (active_game == GAME_MINES) {
                if (ms_update_elapsed()) dirty = 1;
                if (ms.status == MS_WON) dirty = 1;
                if (ms.pulse_until_ms && now >= ms.pulse_until_ms) {
                    ms.pulse_until_ms = 0;
                    dirty = 1;
                }
            } else if (active_game == GAME_LIGHTS && lo.hint_r >= 0) {
                dirty = 1;
            }
            if (toast_msg[0] && now >= toast_until_ms) {
                toast_msg[0] = 0;
                dirty = 1;
            }
        }

        /* 4. Render, handle BMP export, and present */
        if (dirty) {
            int state_changed = render_frame(clicked, mx, my, now);
            if (want_quit) break;

            if (state_changed) {
                /* Re-render once with updated state so zero 1-frame lag */
                render_frame(0, 0, 0, now);
            }

            if (want_export_bmp) {
                want_export_bmp = 0;
                char path[64];
                long rc = export_screenshot_bmp(path, (int)sizeof(path));
                if (rc >= 0) {
                    char msg[64];
                    msg[0] = 0;
                    str_cat(msg, (int)sizeof(msg), "Saved ");
                    str_cat(msg, (int)sizeof(msg), path);
                    set_toast(msg);
                } else {
                    set_toast("BMP export failed");
                }
                render_frame(0, 0, 0, now);
            }

            if (ag_present() < 0) {
                if (stats_dirty) stats_save();
                return 0;
            }
            dirty = 0;
        }

        vibe_sleep(20);
    }

    if (stats_dirty) stats_save();
    return 0;
}
