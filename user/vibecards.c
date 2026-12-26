/* VibeCards - Graphical Card Table Studio for VibeOS (640x360)
 * Features playable Klondike Solitaire and Blackjack 21 with crisp custom
 * pixel-drawn 52-card deck on rich emerald felt, persistent stats, and BMP export.
 * Freestanding x86-64 C99/C11, zero host libc, pure integer math. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Palette & Card Geometry --- */

#define C_HDR_L       0x0d1b15u
#define C_HDR_R       0x162b21u
#define C_HDR_BD      0x2c4d3eu
#define C_HUD_BG      0x102019u
#define C_RAIL_OUT    0x1e1109u
#define C_RAIL_MID    0x3b2314u
#define C_RAIL_HI     0x52321eu
#define C_BRASS       0x9b7a34u
#define C_GOLD        0xf5c84cu
#define C_GOLD_BRIGHT 0xffea7cu
#define C_GOLD_DEEP   0xb88924u
#define C_FELT_TOP    0x154d34u
#define C_FELT_MID    0x0f3b28u
#define C_FELT_EDGE   0x092619u
#define C_STITCH      0x226648u
#define C_WELL_BG     0x0a2a1cu
#define C_WELL_BD     0x1f5c41u
#define C_CRIMSON     0xc81e2bu
#define C_CRIMSON_HI  0xea3846u
#define C_OBSIDIAN    0x141821u
#define C_OBSIDIAN_HI 0x2c3447u
#define C_CARD_TOP    0xffffffu
#define C_CARD_BOT    0xf0ede4u
#define C_CARD_BD     0x98a4b3u
#define C_BACK_DARK   0x13275eu
#define C_BACK_MID    0x1d3b88u
#define C_BACK_LINE   0x315bc2u
#define C_HINT_CY     0x38e8ffu
#define C_STATUS_BG   0x09130fu

#define CARD_W        64
#define CARD_H        82
#define COL_STEP      82
#define TAB_X0        42
#define TOP_Y         62
#define TAB_Y         154
#define TAB_MAX_BOT   329

#define SUIT_HEARTS   0
#define SUIT_DIAMONDS 1
#define SUIT_CLUBS    2
#define SUIT_SPADES   3

#define TAB_SOLITAIRE 0
#define TAB_BLACKJACK 1

#define SOL_UNDO_MAX  128
#define BJ_DECKS      4
#define BJ_SHOE_MAX   (52 * BJ_DECKS)
#define BJ_HAND_MAX   12

/* --- Data Structures --- */

typedef struct {
    vu_u8 rank;    /* 1=A, 2..10, 11=J, 12=Q, 13=K */
    vu_u8 suit;    /* 0=H, 1=D, 2=C, 3=S */
    vu_u8 face_up; /* 0=down, 1=up */
    vu_u8 pad;
} Card;

enum {
    SEL_NONE  = 0,
    SEL_WASTE = 1,
    SEL_FOUND = 2,
    SEL_TAB   = 3
};

enum {
    HINT_NONE  = 0,
    HINT_STOCK = 1,
    HINT_WASTE = 2,
    HINT_TAB   = 3
};

enum {
    DST_NONE  = 0,
    DST_STOCK = 1,
    DST_FOUND = 2,
    DST_TAB   = 3
};

typedef struct {
    Card stock[52];
    int  stock_n;
    Card waste[52];
    int  waste_n;
    Card found[4][13];
    int  found_n[4];
    Card tab[7][20];
    int  tab_n[7];
    int  score;
    int  moves;
    int  draw_count; /* 1 or 3 */
    int  won;
} SolState;

typedef struct {
    int active;
    int src_type; /* HINT_* */
    int src_pile;
    int src_idx;
    int dst_type; /* DST_* */
    int dst_pile;
} HintInfo;

enum {
    BJ_BETTING     = 0,
    BJ_PLAYER_TURN = 1,
    BJ_DEALER_TURN = 2,
    BJ_ROUND_OVER  = 3
};

enum {
    BJ_RES_NONE      = 0,
    BJ_RES_WIN       = 1,
    BJ_RES_BLACKJACK = 2,
    BJ_RES_LOSE      = 3,
    BJ_RES_BUST      = 4,
    BJ_RES_PUSH      = 5
};

typedef struct {
    int total;
    int soft;
    int blackjack;
} BjEval;

typedef struct {
    Card shoe[BJ_SHOE_MAX];
    int  shoe_pos;
    Card dealer[BJ_HAND_MAX];
    int  dealer_n;
    Card player[BJ_HAND_MAX];
    int  player_n;
    int  phase;
    int  bet_choice; /* 10, 25, 50, 100 */
    int  active_bet;
    int  doubled;
    int  result;
    int  last_delta;
    char banner[48];
} BjState;

typedef struct {
    int sol_wins;
    int sol_games;
    int sol_best_score;
    int sol_best_time;
    int bj_bankroll;
    int bj_wins;
    int bj_losses;
    int bj_pushes;
    int bj_blackjacks;
    int bj_streak;
    int bj_best_streak;
} Stats;

/* --- Application State --- */

static SolState  sol;
static SolState *sol_undo_buf = (SolState *)0;
static int       sol_undo_head = 0;
static int       sol_undo_count = 0;

static int       sel_type = SEL_NONE;
static int       sel_pile = 0;
static int       sel_idx  = 0;

static HintInfo  hint_info;
static int       sol_started = 0;
static vu_u32    sol_start_ms = 0;
static int       sol_elapsed_s = 0;
static int       sol_auto_finishing = 0;
static int       sol_win_recorded = 0;

static BjState   bj;
static vu_u32    bj_dealer_ms = 0;

static Stats     stats;
static int       stats_dirty = 0;

static int       cur_tab = TAB_SOLITAIRE;
static vu_u64    rng_state = 0x5649424543415244ull;
static int       deal_counter = 1;
static int       anim_tick = 0;
static int       want_quit = 0;
static int       want_export_bmp = 0;
static char      status_msg[96];

/* --- String & Utility Helpers --- */

static void str_cat(char *dst, int cap, const char *src) {
    int len = ag_slen(dst);
    int i = 0;
    while (src && src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    if (cap > 0) dst[len] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void set_status(const char *s) {
    ag_scpy(status_msg, s, (int)sizeof(status_msg));
}

static void format_time_mmss(char *out, int cap, int sec) {
    if (sec < 0) sec = 0;
    int m = sec / 60;
    int s = sec % 60;
    out[0] = 0;
    if (m < 10) str_cat(out, cap, "0");
    str_cat_int(out, cap, m);
    str_cat(out, cap, ":");
    if (s < 10) str_cat(out, cap, "0");
    str_cat_int(out, cap, s);
}

static const char *rank_label(int rank) {
    static const char *const tbl[14] = {
        "?", "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"
    };
    if (rank < 1 || rank > 13) return "?";
    return tbl[rank];
}

static char suit_char(int suit) {
    static const char ch[4] = { 'H', 'D', 'C', 'S' };
    return (suit >= 0 && suit < 4) ? ch[suit] : '?';
}

static int card_is_red(Card c) {
    return (c.suit == SUIT_HEARTS || c.suit == SUIT_DIAMONDS) ? 1 : 0;
}

static Card make_card(int rank, int suit, int face_up) {
    Card c;
    c.rank = (vu_u8)rank;
    c.suit = (vu_u8)suit;
    c.face_up = (vu_u8)face_up;
    c.pad = 0;
    return c;
}

/* --- 64-bit PRNG & Fisher-Yates Shuffler --- */

static vu_u64 rng_next(vu_u64 *st) {
    vu_u64 x = *st;
    if (x == 0) x = 0x9e3779b97f4a7c15ull;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *st = x;
    return x * 0x2545f4914f6cdd1dull;
}

static void rng_seed_live(void) {
    vu_u64 t = (vu_u64)(unsigned long)vibe_clock_ms();
    vu_u64 mix = (t << 17) ^ (t >> 3) ^ ((vu_u64)(unsigned)deal_counter * 0x9e3779b97f4a7c15ull);
    rng_state ^= mix ^ 0xd1b54a32d192ed03ull;
    (void)rng_next(&rng_state);
    (void)rng_next(&rng_state);
    ++deal_counter;
}

static void deck_init_52(Card *deck) {
    int k = 0;
    for (int s = 0; s < 4; ++s) {
        for (int r = 1; r <= 13; ++r) {
            deck[k++] = make_card(r, s, 0);
        }
    }
}

static void deck_shuffle(Card *cards, int count, vu_u64 *rng) {
    for (int i = count - 1; i > 0; --i) {
        int j = (int)(rng_next(rng) % (vu_u64)(i + 1));
        Card tmp = cards[i];
        cards[i] = cards[j];
        cards[j] = tmp;
    }
}

/* --- Persistent Stats (/home/user/vibecards.stats) --- */

static void stats_init_defaults(Stats *st) {
    vu_memset(st, 0, sizeof(*st));
    st->bj_bankroll = 500;
}

static int stats_serialize(const Stats *st, char *buf, int cap) {
    if (cap < 64) return 0;
    buf[0] = 0;
    str_cat(buf, cap, "VIBECARDS 1\n");
    str_cat(buf, cap, "sol_wins=");       str_cat_int(buf, cap, st->sol_wins);       str_cat(buf, cap, "\n");
    str_cat(buf, cap, "sol_games=");      str_cat_int(buf, cap, st->sol_games);      str_cat(buf, cap, "\n");
    str_cat(buf, cap, "sol_best_score="); str_cat_int(buf, cap, st->sol_best_score); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "sol_best_time=");  str_cat_int(buf, cap, st->sol_best_time);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_bankroll=");    str_cat_int(buf, cap, st->bj_bankroll);    str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_wins=");        str_cat_int(buf, cap, st->bj_wins);        str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_losses=");      str_cat_int(buf, cap, st->bj_losses);      str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_pushes=");      str_cat_int(buf, cap, st->bj_pushes);      str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_blackjacks=");  str_cat_int(buf, cap, st->bj_blackjacks);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_streak=");      str_cat_int(buf, cap, st->bj_streak);      str_cat(buf, cap, "\n");
    str_cat(buf, cap, "bj_best_streak="); str_cat_int(buf, cap, st->bj_best_streak); str_cat(buf, cap, "\n");
    return ag_slen(buf);
}

static int stats_parse(const char *txt, int len, Stats *out) {
    Stats tmp;
    stats_init_defaults(&tmp);
    int pos = 0;
    int got_header = 0;
    while (pos < len) {
        char line[64];
        int n = 0;
        while (pos < len && txt[pos] != '\n' && txt[pos] != '\r') {
            if (n < (int)sizeof(line) - 1) line[n++] = txt[pos];
            ++pos;
        }
        line[n] = 0;
        while (pos < len && (txt[pos] == '\n' || txt[pos] == '\r')) ++pos;
        if (n == 0) continue;
        if (!got_header) {
            if (vu_strncmp(line, "VIBECARDS ", 10) != 0) return 0;
            got_header = 1;
            continue;
        }
        int eq = -1;
        for (int i = 0; i < n; ++i) {
            if (line[i] == '=') { eq = i; break; }
        }
        if (eq <= 0) continue;
        line[eq] = 0;
        vu_i64 val = 0;
        if (!vu_parse_i64(line + eq + 1, &val)) continue;
        int iv = (int)ag_clamp((int)val, 0, 10000000);
        if (ag_streq(line, "sol_wins"))            tmp.sol_wins = iv;
        else if (ag_streq(line, "sol_games"))      tmp.sol_games = iv;
        else if (ag_streq(line, "sol_best_score")) tmp.sol_best_score = iv;
        else if (ag_streq(line, "sol_best_time"))  tmp.sol_best_time = iv;
        else if (ag_streq(line, "bj_bankroll"))    tmp.bj_bankroll = iv;
        else if (ag_streq(line, "bj_wins"))        tmp.bj_wins = iv;
        else if (ag_streq(line, "bj_losses"))      tmp.bj_losses = iv;
        else if (ag_streq(line, "bj_pushes"))      tmp.bj_pushes = iv;
        else if (ag_streq(line, "bj_blackjacks"))  tmp.bj_blackjacks = iv;
        else if (ag_streq(line, "bj_streak"))      tmp.bj_streak = iv;
        else if (ag_streq(line, "bj_best_streak")) tmp.bj_best_streak = iv;
    }
    if (!got_header) return 0;
    vu_memcpy(out, &tmp, sizeof(tmp));
    return 1;
}

static void stats_load_disk(void) {
    stats_init_defaults(&stats);
    char buf[512];
    long n = vibe_read_file("/home/user/vibecards.stats", buf, (unsigned)(sizeof(buf) - 1));
    if (n > 0) {
        buf[n] = 0;
        stats_parse(buf, (int)n, &stats);
    }
    /* Load highest existing numbered snapshot if saved in a prior session */
    for (int idx = 2; idx <= 32; ++idx) {
        char path[64];
        path[0] = 0;
        str_cat(path, (int)sizeof(path), "/home/user/vibecards-");
        str_cat_int(path, (int)sizeof(path), idx);
        str_cat(path, (int)sizeof(path), ".stats");
        long m = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (m <= 0) break;
        buf[m] = 0;
        stats_parse(buf, (int)m, &stats);
    }
}

static int stats_save_disk(char *out_path, int out_cap) {
    char buf[512];
    int len = stats_serialize(&stats, buf, (int)sizeof(buf));
    if (len <= 0) return -VIBE_EINVAL;
    long rc = vibe_save_file("/home/user/vibecards.stats", buf, (unsigned)len);
    if (rc >= 0) {
        stats_dirty = 0;
        if (out_path) ag_scpy(out_path, "/home/user/vibecards.stats", out_cap);
        return 0;
    }
    if (rc == -VIBE_EEXIST) {
        for (int idx = 2; idx <= 32; ++idx) {
            char path[64];
            path[0] = 0;
            str_cat(path, (int)sizeof(path), "/home/user/vibecards-");
            str_cat_int(path, (int)sizeof(path), idx);
            str_cat(path, (int)sizeof(path), ".stats");
            rc = vibe_save_file(path, buf, (unsigned)len);
            if (rc >= 0) {
                stats_dirty = 0;
                if (out_path) ag_scpy(out_path, path, out_cap);
                return 0;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return (int)rc;
}

/* --- Custom Pixel-Art Suit Icons (7x7) & Playing Card Renderer --- */

static const vu_u8 SUIT_BITS[4][7] = {
    /* Hearts:   .XX.XX. / XXXXXXX / XXXXXXX / XXXXXXX / .XXXXX. / ..XXX.. / ...X... */
    { 0x36, 0x7f, 0x7f, 0x7f, 0x3e, 0x1c, 0x08 },
    /* Diamonds: ...X... / ..XXX.. / .XXXXX. / XXXXXXX / .XXXXX. / ..XXX.. / ...X... */
    { 0x08, 0x1c, 0x3e, 0x7f, 0x3e, 0x1c, 0x08 },
    /* Clubs:    ..XXX.. / ..XXX.. / XX.X.XX / XXXXXXX / XX.X.XX / ...X... / ..XXX.. */
    { 0x1c, 0x1c, 0x6b, 0x7f, 0x6b, 0x08, 0x1c },
    /* Spades:   ...X... / ..XXX.. / .XXXXX. / XXXXXXX / XX.X.XX / ...X... / ..XXX.. */
    { 0x08, 0x1c, 0x3e, 0x7f, 0x6b, 0x08, 0x1c }
};

static unsigned suit_color(int suit) {
    return (suit == SUIT_HEARTS || suit == SUIT_DIAMONDS) ? C_CRIMSON : C_OBSIDIAN;
}

static unsigned suit_hi_color(int suit) {
    return (suit == SUIT_HEARTS || suit == SUIT_DIAMONDS) ? C_CRIMSON_HI : C_OBSIDIAN_HI;
}

static void draw_suit_7x7(int x, int y, int suit, int scale, unsigned rgb) {
    if (suit < 0 || suit > 3 || scale < 1) return;
    for (int r = 0; r < 7; ++r) {
        vu_u8 row = SUIT_BITS[suit][r];
        for (int c = 0; c < 7; ++c) {
            if (row & (1u << (6 - c))) {
                if (scale == 1) ag_px(x + c, y + r, rgb);
                else ag_rect(x + c * scale, y + r * scale, scale, scale, rgb);
            }
        }
    }
}

/* Crisp bold rank label (10 is rendered condensed in 9px width) */
static void draw_rank_bold(int x, int y, int rank, unsigned rgb) {
    if (rank == 10) {
        /* Condensed '1' (3px) + '0' (5px) = 9px wide, bold */
        ag_rect(x + 1, y, 2, 7, rgb);
        ag_px(x, y + 1, rgb);
        ag_rect(x, y + 6, 4, 1, rgb);
        /* '0' at x + 5..9 */
        ag_rect(x + 6, y, 3, 1, rgb);
        ag_rect(x + 6, y + 6, 3, 1, rgb);
        ag_rect(x + 5, y + 1, 2, 5, rgb);
        ag_rect(x + 8, y + 1, 2, 5, rgb);
        return;
    }
    const char *s = rank_label(rank);
    ag_char(x, y, s[0], rgb, 1);
    ag_char(x + 1, y, s[0], rgb, 1);
}

static int rank_pixel_w(int rank) {
    return (rank == 10) ? 10 : 6;
}

/* Rounded rectangle fill (3px soft chamfered corners) */
static void draw_rrect_fill(int x, int y, int w, int h, unsigned top_c, unsigned bot_c) {
    if (w < 6 || h < 6) return;
    for (int j = 0; j < h; ++j) {
        int inset = 0;
        if (j == 0 || j == h - 1) inset = 2;
        else if (j == 1 || j == h - 2) inset = 1;
        unsigned col = (top_c == bot_c) ? top_c : ag_blend(top_c, bot_c, (j * 255) / (h - 1));
        ag_rect(x + inset, y + j, w - inset * 2, 1, col);
    }
}

static void draw_rrect_shadow(int x, int y, int w, int h, int alpha) {
    if (w < 6 || h < 6) return;
    for (int j = 0; j < h; ++j) {
        int inset = 0;
        if (j == 0 || j == h - 1) inset = 2;
        else if (j == 1 || j == h - 2) inset = 1;
        ag_rect_a(x + inset, y + j, w - inset * 2, 1, 0x000000u, alpha);
    }
}

static void draw_rrect_border(int x, int y, int w, int h, unsigned rgb) {
    if (w < 6 || h < 6) return;
    ag_rect(x + 2, y, w - 4, 1, rgb);
    ag_rect(x + 2, y + h - 1, w - 4, 1, rgb);
    ag_rect(x, y + 2, 1, h - 4, rgb);
    ag_rect(x + w - 1, y + 2, 1, h - 4, rgb);
    ag_px(x + 1, y + 1, rgb);
    ag_px(x + w - 2, y + 1, rgb);
    ag_px(x + 1, y + h - 2, rgb);
    ag_px(x + w - 2, y + h - 2, rgb);
}

/* Glowing gold selection frame around a card or stacked column range */
static void draw_gold_selection(int x, int y, int w, int h) {
    /* Soft outer halo */
    ag_rect_a(x - 3, y - 3, w + 6, 2, C_GOLD, 95);
    ag_rect_a(x - 3, y + h + 1, w + 6, 2, C_GOLD, 95);
    ag_rect_a(x - 3, y - 1, 2, h + 2, C_GOLD, 95);
    ag_rect_a(x + w + 1, y - 1, 2, h + 2, C_GOLD, 95);
    /* Crisp 2px bright gold frame */
    draw_rrect_border(x - 2, y - 2, w + 4, h + 4, C_GOLD_BRIGHT);
    draw_rrect_border(x - 1, y - 1, w + 2, h + 2, C_GOLD);
    /* Corner glints */
    ag_px(x - 1, y - 1, 0xffffffu);
    ag_px(x + w, y - 1, 0xffffffu);
    ag_px(x - 1, y + h, 0xffffffu);
    ag_px(x + w, y + h, 0xffffffu);
}

/* Glowing cyan-gold hint indicator frame */
static void draw_hint_frame(int x, int y, int w, int h, int is_dest) {
    unsigned col = is_dest ? C_GOLD_BRIGHT : C_HINT_CY;
    ag_rect_a(x - 3, y - 3, w + 6, 2, col, 110);
    ag_rect_a(x - 3, y + h + 1, w + 6, 2, col, 110);
    ag_rect_a(x - 3, y - 1, 2, h + 2, col, 110);
    ag_rect_a(x + w + 1, y - 1, 2, h + 2, col, 110);
    draw_rrect_border(x - 2, y - 2, w + 4, h + 4, col);
    draw_rrect_border(x - 1, y - 1, w + 2, h + 2, 0xffffffu);
    const char *tag = is_dest ? "DROP" : "MOVE";
    int tw = ag_slen(tag) * 6 + 6;
    int tx = x + (w - tw) / 2;
    int ty = y - 12;
    if (ty < 50) ty = y + 2;
    ag_panel(tx, ty, tw, 11, 0x0b1714u, col);
    ag_text(tx + 3, ty + 2, tag, col);
}

/* Rich Emerald Felt Card Table with mahogany wood rail & stitched inner rail */
static void draw_felt_table(void) {
    /* Outer dark mahogany rail (y = 46..341) */
    ag_rect(0, 46, AG_W, 296, C_RAIL_OUT);
    ag_rect(1, 47, AG_W - 2, 294, C_RAIL_MID);
    ag_frame(2, 48, AG_W - 4, 292, C_RAIL_HI);
    ag_frame(4, 50, AG_W - 8, 288, C_BRASS);

    /* Emerald felt gradient + radial vignette + organic baize weave */
    int fx0 = 5, fy0 = 51, fx1 = AG_W - 5, fy1 = 337;
    int cx = AG_W / 2;
    int cy = 178;
    for (int y = fy0; y < fy1; ++y) {
        int dy = y - cy;
        int dy2 = (dy * dy) >> 5;
        int vy = ((y - fy0) * 255) / (fy1 - fy0);
        unsigned row_base = ag_blend(C_FELT_TOP, C_FELT_MID, vy);
        unsigned *dst = ag_fb + y * AG_W;
        for (int x = fx0; x < fx1; ++x) {
            int dx = (x - cx) >> 1;
            int dist = (dx * dx + dy2 * 16) >> 9;
            int vig = ag_clamp(dist, 0, 175);
            unsigned col = ag_blend(row_base, C_FELT_EDGE, vig);
            /* Subtle felt grain */
            int h = ((x * 31) ^ (y * 17) ^ ((x + y) * 7)) & 31;
            if (h == 0) col = ag_blend(col, 0x257853u, 36);
            else if (h == 15) col = ag_blend(col, 0x04140du, 42);
            dst[x] = col;
        }
    }

    /* Subtle stitched inner rail (x = 12..627, y = 57..330) */
    int sx0 = 12, sy0 = 57, sx1 = AG_W - 13, sy1 = 330;
    for (int x = sx0 + 4; x <= sx1 - 4; ++x) {
        if ((x & 7) < 4) {
            ag_px(x, sy0, C_STITCH);
            ag_px(x, sy1, C_STITCH);
        }
    }
    for (int y = sy0 + 4; y <= sy1 - 4; ++y) {
        if ((y & 7) < 4) {
            ag_px(sx0, y, C_STITCH);
            ag_px(sx1, y, C_STITCH);
        }
    }
    /* Subtle brass corner stitches */
    ag_rect(sx0, sy0, 3, 3, C_BRASS);
    ag_rect(sx1 - 2, sy0, 3, 3, C_BRASS);
    ag_rect(sx0, sy1 - 2, 3, 3, C_BRASS);
    ag_rect(sx1 - 2, sy1 - 2, 3, 3, C_BRASS);
}

/* Empty recessed card slot on the felt */
static void draw_card_well(int x, int y, const char *emblem, int show_recycle) {
    draw_rrect_fill(x, y, CARD_W, CARD_H, C_WELL_BG, 0x082217u);
    draw_rrect_border(x, y, CARD_W, CARD_H, C_WELL_BD);
    /* Inner stitched rectangle */
    for (int i = x + 6; i < x + CARD_W - 6; i += 4) {
        ag_px(i, y + 6, C_STITCH);
        ag_px(i, y + CARD_H - 7, C_STITCH);
    }
    if (show_recycle) {
        int cx = x + CARD_W / 2;
        int cy = y + CARD_H / 2;
        ag_circle(cx, cy, 13, C_GOLD_DEEP);
        ag_circle(cx, cy, 12, C_GOLD);
        ag_rect(cx + 8, cy - 5, 7, 10, C_WELL_BG);
        /* Arrow tip */
        ag_tri(cx + 12, cy - 10, cx + 12, cy - 2, cx + 17, cy - 6, C_GOLD);
        ag_text(x + 14, y + CARD_H - 16, "DEAL", C_STITCH);
    } else if (emblem && emblem[0]) {
        int ew = ag_slen(emblem) * 12;
        ag_text_s(x + (CARD_W - ew) / 2, y + (CARD_H - 14) / 2, emblem, 0x1e5c40u, 2);
    }
}

/* Royal diamond-lattice card back */
static void draw_card_back(int x, int y) {
    draw_rrect_shadow(x + 3, y + 3, CARD_W, CARD_H, 92);
    draw_rrect_fill(x, y, CARD_W, CARD_H, C_CARD_TOP, C_CARD_BOT);
    draw_rrect_border(x, y, CARD_W, CARD_H, C_CARD_BD);

    /* Royal blue inner field */
    int ix = x + 4, iy = y + 4, iw = CARD_W - 8, ih = CARD_H - 8;
    ag_grad_v(ix, iy, iw, ih, C_BACK_MID, C_BACK_DARK);
    ag_frame(ix, iy, iw, ih, C_GOLD_DEEP);
    ag_frame(ix + 1, iy + 1, iw - 2, ih - 2, C_GOLD);

    /* Crisp diagonal diamond lattice */
    int lx0 = ix + 3, ly0 = iy + 3, lx1 = ix + iw - 3, ly1 = iy + ih - 3;
    for (int py = ly0; py < ly1; ++py) {
        int dy = py - ly0;
        for (int px = lx0; px < lx1; ++px) {
            int dx = px - lx0;
            int a = (dx + dy) & 7;
            int b = (dx - dy + 128) & 7;
            if (a == 0 && b == 0) {
                ag_px(px, py, C_GOLD);
            } else if (a == 0 || b == 0) {
                ag_px(px, py, C_BACK_LINE);
            }
        }
    }

    /* Central royal diamond medallion */
    int cx = x + CARD_W / 2;
    int cy = y + CARD_H / 2;
    for (int d = -12; d <= 12; ++d) {
        int span = 12 - ag_abs(d);
        ag_rect(cx - span, cy + d, span * 2 + 1, 1, C_BACK_DARK);
        ag_px(cx - span, cy + d, C_GOLD);
        ag_px(cx + span, cy + d, C_GOLD);
        if (span >= 3) {
            ag_px(cx - span + 2, cy + d, C_GOLD_DEEP);
            ag_px(cx + span - 2, cy + d, C_GOLD_DEEP);
        }
    }
    /* Center golden star pip */
    ag_rect(cx - 1, cy - 4, 3, 9, C_GOLD_BRIGHT);
    ag_rect(cx - 4, cy - 1, 9, 3, C_GOLD_BRIGHT);
    ag_px(cx, cy, 0xffffffu);
}

/* Ornate court card artwork for J, Q, K */
static void draw_court_art(int x, int y, Card c) {
    int bx = x + 10, by = y + 14, bw = CARD_W - 20, bh = CARD_H - 28;
    int red = card_is_red(c);
    unsigned bg_top = red ? 0x8e1928u : 0x1c2c52u;
    unsigned bg_bot = red ? 0x560d17u : 0x101933u;
    unsigned trim   = red ? 0xe5b949u : 0xd4af37u;

    ag_grad_v(bx, by, bw, bh, bg_top, bg_bot);
    ag_frame(bx, by, bw, bh, trim);
    ag_frame(bx + 2, by + 2, bw - 4, bh - 4, ag_blend(bg_top, trim, 110));

    /* Subtle diagonal royal sash */
    for (int i = 0; i < bh - 6; ++i) {
        int sx = bx + 4 + (i * (bw - 12)) / (bh - 6);
        ag_rect_a(sx, by + 3 + i, 5, 1, trim, 55);
    }

    /* Pixel-drawn Crown at top of portrait */
    int cx = x + CARD_W / 2;
    int cy = by + 6;
    if (c.rank == 13) {
        /* King: tall imperial 5-point crown + orb cross */
        ag_rect(cx - 9, cy + 7, 19, 4, C_GOLD);
        ag_rect(cx - 9, cy + 3, 2, 4, C_GOLD_BRIGHT);
        ag_rect(cx - 5, cy + 4, 2, 3, C_GOLD);
        ag_rect(cx - 1, cy + 1, 3, 6, C_GOLD_BRIGHT);
        ag_rect(cx + 4, cy + 4, 2, 3, C_GOLD);
        ag_rect(cx + 8, cy + 3, 2, 4, C_GOLD_BRIGHT);
        ag_px(cx, cy, 0xffffffu);
        ag_px(cx - 5, cy + 8, C_CRIMSON_HI);
        ag_px(cx, cy + 8, 0x38bdf8u);
        ag_px(cx + 5, cy + 8, C_CRIMSON_HI);
    } else if (c.rank == 12) {
        /* Queen: graceful jeweled tiara */
        ag_rect(cx - 8, cy + 7, 17, 3, C_GOLD);
        ag_rect(cx - 8, cy + 4, 2, 3, C_GOLD_BRIGHT);
        ag_rect(cx - 4, cy + 2, 2, 5, C_GOLD_BRIGHT);
        ag_rect(cx - 1, cy + 1, 3, 6, C_GOLD_BRIGHT);
        ag_rect(cx + 3, cy + 2, 2, 5, C_GOLD_BRIGHT);
        ag_rect(cx + 7, cy + 4, 2, 3, C_GOLD_BRIGHT);
        ag_px(cx, cy + 2, 0xffffffu);
        ag_px(cx - 4, cy + 8, 0x38bdf8u);
        ag_px(cx + 4, cy + 8, 0x38bdf8u);
    } else {
        /* Jack: plumed cavalier coronet */
        ag_rect(cx - 7, cy + 7, 15, 3, C_GOLD);
        ag_rect(cx - 7, cy + 4, 3, 3, C_GOLD_BRIGHT);
        ag_rect(cx - 1, cy + 3, 3, 4, C_GOLD_BRIGHT);
        ag_rect(cx + 5, cy + 4, 3, 3, C_GOLD_BRIGHT);
        ag_rect(cx + 3, cy + 1, 4, 2, 0xf8fafcu);
    }

    /* Bold 2x Court Letter + crisp suit emblem below */
    const char *rl = rank_label(c.rank);
    ag_text_s(cx - 5, by + 20, rl, 0x000000u, 2);
    ag_text_s(cx - 6, by + 19, rl, C_GOLD_BRIGHT, 2);
    draw_suit_7x7(cx - 3, by + 39, c.suit, 1, 0xffffffu);
}

/* Crisp face-up playing card renderer */
static void draw_card_face(int x, int y, Card c) {
    draw_rrect_shadow(x + 3, y + 3, CARD_W, CARD_H, 92);
    draw_rrect_fill(x, y, CARD_W, CARD_H, C_CARD_TOP, C_CARD_BOT);
    draw_rrect_border(x, y, CARD_W, CARD_H, C_CARD_BD);
    /* Crisp inner white highlight along top/left */
    ag_rect(x + 2, y + 1, CARD_W - 4, 1, 0xffffffu);

    unsigned fg = suit_color(c.suit);
    unsigned hi = suit_hi_color(c.suit);

    /* Top header strip: Bold Rank (top-left) + 7x7 Suit Icon (top-right)
     * Guarantees both rank & suit are legible even in compressed tableau stacks! */
    draw_rank_bold(x + 4, y + 3, c.rank, fg);
    draw_suit_7x7(x + CARD_W - 11, y + 3, c.suit, 1, fg);

    /* Bottom footer strip: 7x7 Suit Icon (bottom-left) + Bold Rank (bottom-right) */
    draw_suit_7x7(x + 4, y + CARD_H - 10, c.suit, 1, fg);
    int rw = rank_pixel_w(c.rank);
    draw_rank_bold(x + CARD_W - rw - 4, y + CARD_H - 10, c.rank, fg);

    /* Center artwork */
    if (c.rank == 1) {
        /* Ornate Ace medallion */
        int cx = x + CARD_W / 2;
        int cy = y + CARD_H / 2;
        ag_circle(cx, cy, 17, 0xe5dec9u);
        draw_suit_7x7(cx - 10, cy - 10, c.suit, 3, fg);
        draw_suit_7x7(cx - 3, cy - 3, c.suit, 1, hi);
        if (c.suit == SUIT_SPADES) {
            /* Signature Ace of Spades gold inlay */
            ag_px(cx, cy - 1, C_GOLD);
            ag_px(cx - 1, cy, C_GOLD);
            ag_px(cx + 1, cy, C_GOLD);
            ag_px(cx, cy + 1, C_GOLD);
        }
    } else if (c.rank >= 11) {
        draw_court_art(x, y, c);
    } else {
        /* Classic playing card pip layouts for 2..10 */
        int lx = x + 15, cx = x + 28, rx = x + 41;
        int y0 = y + 15, y1 = y + 29, y2 = y + 43, y3 = y + 57;
        int ym = y + 36, yu = y + 22, yd = y + 50;
        switch (c.rank) {
        case 2:
            draw_suit_7x7(cx, y0, c.suit, 1, fg);
            draw_suit_7x7(cx, y3, c.suit, 1, fg);
            break;
        case 3:
            draw_suit_7x7(cx, y0, c.suit, 1, fg);
            draw_suit_7x7(cx, ym, c.suit, 1, fg);
            draw_suit_7x7(cx, y3, c.suit, 1, fg);
            break;
        case 4:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        case 5:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(cx, ym, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        case 6:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(lx, ym, c.suit, 1, fg); draw_suit_7x7(rx, ym, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        case 7:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(cx, yu, c.suit, 1, fg);
            draw_suit_7x7(lx, ym, c.suit, 1, fg); draw_suit_7x7(rx, ym, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        case 8:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(cx, yu, c.suit, 1, fg);
            draw_suit_7x7(lx, ym, c.suit, 1, fg); draw_suit_7x7(rx, ym, c.suit, 1, fg);
            draw_suit_7x7(cx, yd, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        case 9:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(lx, y1, c.suit, 1, fg); draw_suit_7x7(rx, y1, c.suit, 1, fg);
            draw_suit_7x7(cx, ym, c.suit, 1, fg);
            draw_suit_7x7(lx, y2, c.suit, 1, fg); draw_suit_7x7(rx, y2, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        case 10:
            draw_suit_7x7(lx, y0, c.suit, 1, fg); draw_suit_7x7(rx, y0, c.suit, 1, fg);
            draw_suit_7x7(cx, yu, c.suit, 1, fg);
            draw_suit_7x7(lx, y1, c.suit, 1, fg); draw_suit_7x7(rx, y1, c.suit, 1, fg);
            draw_suit_7x7(lx, y2, c.suit, 1, fg); draw_suit_7x7(rx, y2, c.suit, 1, fg);
            draw_suit_7x7(cx, yd, c.suit, 1, fg);
            draw_suit_7x7(lx, y3, c.suit, 1, fg); draw_suit_7x7(rx, y3, c.suit, 1, fg);
            break;
        default:
            break;
        }
    }
}

static void draw_card(int x, int y, Card c) {
    if (c.face_up) draw_card_face(x, y, c);
    else draw_card_back(x, y);
}

/* Pixel-drawn casino poker chip */
static void draw_poker_chip(int cx, int cy, int r, unsigned rim_col, const char *label) {
    ag_fill_circle(cx + 2, cy + 2, r, 0x06160fu);
    ag_fill_circle(cx, cy, r, rim_col);
    ag_circle(cx, cy, r, 0xffffffu);
    /* 4 radial white chip stripes */
    ag_rect(cx - 1, cy - r, 3, 4, 0xf8fafcu);
    ag_rect(cx - 1, cy + r - 3, 3, 4, 0xf8fafcu);
    ag_rect(cx - r, cy - 1, 4, 3, 0xf8fafcu);
    ag_rect(cx + r - 3, cy - 1, 4, 3, 0xf8fafcu);
    ag_fill_circle(cx, cy, r - 4, ag_blend(rim_col, 0x0b1220u, 110));
    ag_circle(cx, cy, r - 4, C_GOLD);
    if (label && label[0]) {
        int lw = ag_slen(label) * 6;
        ag_text(cx - lw / 2, cy - 3, label, 0xffffffu);
    }
}

/* =========================================================================
 * TAB 1: KLONDIKE SOLITAIRE ENGINE
 * ========================================================================= */

static void sol_clear_selection(void) {
    sel_type = SEL_NONE;
    sel_pile = 0;
    sel_idx  = 0;
}

static void sol_clear_hint(void) {
    hint_info.active = 0;
}

static void sol_undo_clear(void) {
    sol_undo_head = 0;
    sol_undo_count = 0;
}

static void sol_undo_push(void) {
    if (!sol_undo_buf) return;
    vu_memcpy(&sol_undo_buf[sol_undo_head], &sol, sizeof(SolState));
    sol_undo_head = (sol_undo_head + 1) % SOL_UNDO_MAX;
    if (sol_undo_count < SOL_UNDO_MAX) ++sol_undo_count;
}

static int sol_undo_pop(void) {
    if (!sol_undo_buf || sol_undo_count <= 0) return 0;
    sol_undo_head = (sol_undo_head + SOL_UNDO_MAX - 1) % SOL_UNDO_MAX;
    --sol_undo_count;
    vu_memcpy(&sol, &sol_undo_buf[sol_undo_head], sizeof(SolState));
    sol_clear_selection();
    sol_clear_hint();
    sol_auto_finishing = 0;
    set_status("Undid last move");
    return 1;
}

static void sol_mark_move(void) {
    if (!sol_started) {
        sol_started = 1;
        sol_start_ms = (vu_u32)(unsigned long)vibe_clock_ms();
        sol_elapsed_s = 0;
    }
    ++sol.moves;
}

static void sol_add_score(int delta) {
    sol.score += delta;
    if (sol.score < 0) sol.score = 0;
}

static int sol_can_place_tableau(Card moving, int col) {
    if (col < 0 || col >= 7) return 0;
    int n = sol.tab_n[col];
    if (n == 0) return (moving.rank == 13) ? 1 : 0;
    Card top = sol.tab[col][n - 1];
    if (!top.face_up) return 0;
    return (card_is_red(moving) != card_is_red(top) && moving.rank + 1 == top.rank) ? 1 : 0;
}

static int sol_can_place_foundation(Card moving, int fidx) {
    if (fidx < 0 || fidx >= 4) return 0;
    int n = sol.found_n[fidx];
    if (n == 0) return (moving.rank == 1) ? 1 : 0;
    Card top = sol.found[fidx][n - 1];
    return (moving.suit == top.suit && moving.rank == top.rank + 1) ? 1 : 0;
}

static int sol_find_foundation_for(Card c) {
    for (int f = 0; f < 4; ++f) {
        if (sol.found_n[f] > 0 && sol_can_place_foundation(c, f)) return f;
    }
    for (int f = 0; f < 4; ++f) {
        if (sol.found_n[f] == 0 && sol_can_place_foundation(c, f)) return f;
    }
    return -1;
}

static void sol_check_victory(void) {
    int total = sol.found_n[0] + sol.found_n[1] + sol.found_n[2] + sol.found_n[3];
    if (total == 52) {
        sol.won = 1;
        sol_auto_finishing = 0;
        sol_clear_selection();
        sol_clear_hint();
        if (!sol_win_recorded) {
            sol_win_recorded = 1;
            ++stats.sol_wins;
            if (sol.score > stats.sol_best_score) stats.sol_best_score = sol.score;
            if (sol_elapsed_s > 0 &&
                (stats.sol_best_time == 0 || sol_elapsed_s < stats.sol_best_time)) {
                stats.sol_best_time = sol_elapsed_s;
            }
            stats_dirty = 1;
        }
        set_status("SOLITAIRE VICTORY! Press N for a New Deal or S to save BMP");
    }
}

static void sol_auto_flip_col(int col) {
    int n = sol.tab_n[col];
    if (n > 0 && !sol.tab[col][n - 1].face_up) {
        sol.tab[col][n - 1].face_up = 1;
        sol_add_score(5);
    }
}

static void sol_new_deal_with_rng(vu_u64 *rng, int count_game) {
    int prev_draw = (sol.draw_count == 3) ? 3 : 1;
    vu_memset(&sol, 0, sizeof(sol));
    sol.draw_count = prev_draw;

    Card deck[52];
    deck_init_52(deck);
    deck_shuffle(deck, 52, rng);

    int pos = 0;
    for (int c = 0; c < 7; ++c) {
        for (int r = 0; r <= c; ++r) {
            Card card = deck[pos++];
            card.face_up = (r == c) ? 1 : 0;
            sol.tab[c][sol.tab_n[c]++] = card;
        }
    }
    while (pos < 52) {
        Card card = deck[pos++];
        card.face_up = 0;
        sol.stock[sol.stock_n++] = card;
    }

    sol_undo_clear();
    sol_clear_selection();
    sol_clear_hint();
    sol_started = 0;
    sol_elapsed_s = 0;
    sol_auto_finishing = 0;
    sol_win_recorded = 0;
    if (count_game) {
        ++stats.sol_games;
        stats_dirty = 1;
    }
    set_status("New Klondike deal ready! Click Stock to draw or select a card");
}

static void sol_new_deal_live(void) {
    rng_seed_live();
    sol_new_deal_with_rng(&rng_state, 1);
}

static int sol_click_stock(void) {
    if (sol.won) return 0;
    sol_clear_selection();
    sol_clear_hint();
    if (sol.stock_n > 0) {
        sol_undo_push();
        int n = (sol.draw_count == 3) ? 3 : 1;
        int drawn = 0;
        while (drawn < n && sol.stock_n > 0) {
            Card c = sol.stock[--sol.stock_n];
            c.face_up = 1;
            sol.waste[sol.waste_n++] = c;
            ++drawn;
        }
        sol_mark_move();
        if (drawn == 1) set_status("Drew 1 card from Stock");
        else set_status("Drew 3 cards from Stock");
        return 1;
    }
    if (sol.waste_n > 0) {
        sol_undo_push();
        while (sol.waste_n > 0) {
            Card c = sol.waste[--sol.waste_n];
            c.face_up = 0;
            sol.stock[sol.stock_n++] = c;
        }
        if (sol.draw_count == 1) sol_add_score(-20);
        sol_mark_move();
        set_status("Recycled Waste pile back into Stock");
        return 1;
    }
    set_status("Stock and Waste are empty");
    return 0;
}

static int sol_move_waste_to_found(int fidx) {
    if (sol.waste_n <= 0) return 0;
    Card c = sol.waste[sol.waste_n - 1];
    if (!sol_can_place_foundation(c, fidx)) return 0;
    sol_undo_push();
    --sol.waste_n;
    sol.found[fidx][sol.found_n[fidx]++] = c;
    sol_add_score(10);
    sol_mark_move();
    sol_clear_selection();
    sol_clear_hint();
    sol_check_victory();
    return 1;
}

static int sol_move_waste_to_tab(int col) {
    if (sol.waste_n <= 0 || sol.tab_n[col] >= 20) return 0;
    Card c = sol.waste[sol.waste_n - 1];
    if (!sol_can_place_tableau(c, col)) return 0;
    sol_undo_push();
    --sol.waste_n;
    sol.tab[col][sol.tab_n[col]++] = c;
    sol_add_score(5);
    sol_mark_move();
    sol_clear_selection();
    sol_clear_hint();
    return 1;
}

static int sol_move_tab_to_found(int col, int fidx) {
    if (col < 0 || col >= 7 || sol.tab_n[col] <= 0) return 0;
    Card c = sol.tab[col][sol.tab_n[col] - 1];
    if (!c.face_up || !sol_can_place_foundation(c, fidx)) return 0;
    sol_undo_push();
    --sol.tab_n[col];
    sol.found[fidx][sol.found_n[fidx]++] = c;
    sol_add_score(10);
    sol_auto_flip_col(col);
    sol_mark_move();
    sol_clear_selection();
    sol_clear_hint();
    sol_check_victory();
    return 1;
}

static int sol_move_tab_to_tab(int src_col, int src_idx, int dst_col) {
    if (src_col < 0 || src_col >= 7 || dst_col < 0 || dst_col >= 7 || src_col == dst_col)
        return 0;
    if (src_idx < 0 || src_idx >= sol.tab_n[src_col]) return 0;
    Card lead = sol.tab[src_col][src_idx];
    if (!lead.face_up) return 0;
    int count = sol.tab_n[src_col] - src_idx;
    if (sol.tab_n[dst_col] + count > 20) return 0;
    if (!sol_can_place_tableau(lead, dst_col)) return 0;
    sol_undo_push();
    for (int i = 0; i < count; ++i) {
        sol.tab[dst_col][sol.tab_n[dst_col]++] = sol.tab[src_col][src_idx + i];
    }
    sol.tab_n[src_col] = src_idx;
    sol_auto_flip_col(src_col);
    sol_mark_move();
    sol_clear_selection();
    sol_clear_hint();
    return 1;
}

static int sol_move_found_to_tab(int fidx, int dst_col) {
    if (fidx < 0 || fidx >= 4 || sol.found_n[fidx] <= 0 || sol.tab_n[dst_col] >= 20) return 0;
    Card c = sol.found[fidx][sol.found_n[fidx] - 1];
    if (!sol_can_place_tableau(c, dst_col)) return 0;
    sol_undo_push();
    --sol.found_n[fidx];
    sol.tab[dst_col][sol.tab_n[dst_col]++] = c;
    sol_add_score(-15);
    sol_mark_move();
    sol_clear_selection();
    sol_clear_hint();
    return 1;
}

static int sol_can_auto_finish(void) {
    if (sol.won || sol.stock_n > 0 || sol.waste_n > 0) return 0;
    for (int c = 0; c < 7; ++c) {
        for (int i = 0; i < sol.tab_n[c]; ++i) {
            if (!sol.tab[c][i].face_up) return 0;
        }
    }
    return 1;
}

static int sol_auto_foundation_step(int use_selection) {
    if (sol.won) return 0;
    if (use_selection && sel_type == SEL_WASTE && sol.waste_n > 0) {
        int f = sol_find_foundation_for(sol.waste[sol.waste_n - 1]);
        if (f >= 0) {
            sol_move_waste_to_found(f);
            set_status("Moved card to Foundation (+10)");
            return 1;
        }
        return 0;
    }
    if (use_selection && sel_type == SEL_TAB &&
        sel_idx == sol.tab_n[sel_pile] - 1 && sol.tab_n[sel_pile] > 0) {
        int f = sol_find_foundation_for(sol.tab[sel_pile][sel_idx]);
        if (f >= 0) {
            sol_move_tab_to_found(sel_pile, f);
            set_status("Moved card to Foundation (+10)");
            return 1;
        }
        return 0;
    }
    /* Otherwise scan lowest playable card from Tableau or Waste */
    int best_rank = 99;
    int best_from = 0; /* 1=waste, 2=tab */
    int best_col = -1;
    int best_f = -1;
    if (sol.waste_n > 0) {
        Card c = sol.waste[sol.waste_n - 1];
        int f = sol_find_foundation_for(c);
        if (f >= 0 && c.rank < best_rank) {
            best_rank = c.rank; best_from = 1; best_f = f;
        }
    }
    for (int col = 0; col < 7; ++col) {
        if (sol.tab_n[col] <= 0) continue;
        Card c = sol.tab[col][sol.tab_n[col] - 1];
        int f = sol_find_foundation_for(c);
        if (f >= 0 && c.rank < best_rank) {
            best_rank = c.rank; best_from = 2; best_col = col; best_f = f;
        }
    }
    if (best_from == 1) {
        sol_move_waste_to_found(best_f);
        set_status("Auto-moved Waste card to Foundation (+10)");
        return 1;
    }
    if (best_from == 2) {
        sol_move_tab_to_found(best_col, best_f);
        set_status("Auto-moved Tableau card to Foundation (+10)");
        return 1;
    }
    set_status("No card can move to a Foundation right now");
    return 0;
}

static void sol_compute_hint(void) {
    sol_clear_hint();
    if (sol.won) return;

    /* 1. Any tableau top card -> Foundation */
    for (int col = 0; col < 7; ++col) {
        int n = sol.tab_n[col];
        if (n <= 0) continue;
        Card c = sol.tab[col][n - 1];
        int f = sol_find_foundation_for(c);
        if (f >= 0) {
            hint_info.active = 1;
            hint_info.src_type = HINT_TAB; hint_info.src_pile = col; hint_info.src_idx = n - 1;
            hint_info.dst_type = DST_FOUND; hint_info.dst_pile = f;
            status_msg[0] = 0;
            str_cat(status_msg, (int)sizeof(status_msg), "Hint: Move ");
            str_cat(status_msg, (int)sizeof(status_msg), rank_label(c.rank));
            char sc[2] = { suit_char(c.suit), 0 };
            str_cat(status_msg, (int)sizeof(status_msg), sc);
            str_cat(status_msg, (int)sizeof(status_msg), " from Col ");
            str_cat_int(status_msg, (int)sizeof(status_msg), col + 1);
            str_cat(status_msg, (int)sizeof(status_msg), " -> Foundation");
            return;
        }
    }

    /* 2. Waste top card -> Foundation */
    if (sol.waste_n > 0) {
        Card c = sol.waste[sol.waste_n - 1];
        int f = sol_find_foundation_for(c);
        if (f >= 0) {
            hint_info.active = 1;
            hint_info.src_type = HINT_WASTE;
            hint_info.dst_type = DST_FOUND; hint_info.dst_pile = f;
            status_msg[0] = 0;
            str_cat(status_msg, (int)sizeof(status_msg), "Hint: Move Waste ");
            str_cat(status_msg, (int)sizeof(status_msg), rank_label(c.rank));
            char sc[2] = { suit_char(c.suit), 0 };
            str_cat(status_msg, (int)sizeof(status_msg), sc);
            str_cat(status_msg, (int)sizeof(status_msg), " -> Foundation");
            return;
        }
    }

    /* 3. Tableau stack that uncovers a face-down card -> another Tableau */
    for (int col = 0; col < 7; ++col) {
        int n = sol.tab_n[col];
        int first_up = -1;
        for (int i = 0; i < n; ++i) {
            if (sol.tab[col][i].face_up) { first_up = i; break; }
        }
        if (first_up < 0) continue;
        Card c = sol.tab[col][first_up];
        /* Avoid useless King move from base of column to another empty column */
        for (int dst = 0; dst < 7; ++dst) {
            if (dst == col) continue;
            if (first_up == 0 && sol.tab_n[dst] == 0) continue;
            if (sol_can_place_tableau(c, dst)) {
                /* Prefer moves that expose a face-down card or clear a column */
                if (first_up > 0 || sol.tab_n[dst] > 0) {
                    hint_info.active = 1;
                    hint_info.src_type = HINT_TAB; hint_info.src_pile = col; hint_info.src_idx = first_up;
                    hint_info.dst_type = DST_TAB; hint_info.dst_pile = dst;
                    status_msg[0] = 0;
                    str_cat(status_msg, (int)sizeof(status_msg), "Hint: Move ");
                    str_cat(status_msg, (int)sizeof(status_msg), rank_label(c.rank));
                    char sc[2] = { suit_char(c.suit), 0 };
                    str_cat(status_msg, (int)sizeof(status_msg), sc);
                    str_cat(status_msg, (int)sizeof(status_msg), " from Col ");
                    str_cat_int(status_msg, (int)sizeof(status_msg), col + 1);
                    str_cat(status_msg, (int)sizeof(status_msg), " -> Col ");
                    str_cat_int(status_msg, (int)sizeof(status_msg), dst + 1);
                    return;
                }
            }
        }
    }

    /* 4. Waste top -> Tableau */
    if (sol.waste_n > 0) {
        Card c = sol.waste[sol.waste_n - 1];
        for (int dst = 0; dst < 7; ++dst) {
            if (sol_can_place_tableau(c, dst)) {
                hint_info.active = 1;
                hint_info.src_type = HINT_WASTE;
                hint_info.dst_type = DST_TAB; hint_info.dst_pile = dst;
                status_msg[0] = 0;
                str_cat(status_msg, (int)sizeof(status_msg), "Hint: Move Waste ");
                str_cat(status_msg, (int)sizeof(status_msg), rank_label(c.rank));
                char sc[2] = { suit_char(c.suit), 0 };
                str_cat(status_msg, (int)sizeof(status_msg), sc);
                str_cat(status_msg, (int)sizeof(status_msg), " -> Col ");
                str_cat_int(status_msg, (int)sizeof(status_msg), dst + 1);
                return;
            }
        }
    }

    /* 5. Draw from Stock / Recycle Waste */
    if (sol.stock_n > 0 || sol.waste_n > 0) {
        hint_info.active = 1;
        hint_info.src_type = HINT_STOCK;
        hint_info.dst_type = DST_STOCK;
        set_status(sol.stock_n > 0 ? "Hint: Click Stock pile to draw"
                                   : "Hint: Click Stock slot to recycle Waste");
        return;
    }

    set_status("No moves available - press Z to Undo or N for New Deal");
}

/* Shared pixel-exact vertical cascade layout for Tableau column c */
static void sol_col_layout(int col, int ys[20]) {
    int n = sol.tab_n[col];
    if (n <= 0) return;
    int down_n = 0, up_n = 0;
    for (int i = 0; i < n - 1; ++i) {
        if (sol.tab[col][i].face_up) ++up_n;
        else ++down_n;
    }
    int down_step = 7;
    int up_step   = 16;
    int max_span  = (TAB_MAX_BOT - CARD_H) - TAB_Y; /* 93px */
    int need = down_n * down_step + up_n * up_step;
    if (need > max_span && (up_n > 0 || down_n > 0)) {
        if (down_n > 0) down_step = 5;
        int rem = max_span - down_n * down_step;
        if (up_n > 0) {
            up_step = rem / up_n;
            if (up_step < 9) up_step = 9;
        }
        if (down_n * down_step + up_n * up_step > max_span && down_n > 0) {
            down_step = ag_max(3, (max_span - up_n * up_step) / down_n);
        }
    }
    int y = TAB_Y;
    for (int i = 0; i < n; ++i) {
        ys[i] = y;
        if (i < n - 1) y += sol.tab[col][i].face_up ? up_step : down_step;
    }
}

static int sol_col_x(int col) {
    return TAB_X0 + col * COL_STEP;
}

/* Interactive Solitaire Table Render + Hit-Test */
static int draw_solitaire_table(int clicked, int mx, int my) {
    int changed = 0;

    /* 1. Stock Pile (Col 0) */
    int sx = sol_col_x(0);
    if (sol.stock_n > 0) {
        if (sol.stock_n > 10) draw_rrect_fill(sx - 2, TOP_Y - 2, CARD_W, CARD_H, 0xcbd5e1u, 0x94a3b8u);
        if (sol.stock_n > 1)  draw_rrect_fill(sx - 1, TOP_Y - 1, CARD_W, CARD_H, 0xe2e8f0u, 0x94a3b8u);
        draw_card_back(sx, TOP_Y);
        /* Stock card count badge */
        char cnt[8];
        ag_int_str(cnt, sol.stock_n);
        int cw = ag_slen(cnt) * 6 + 6;
        ag_panel(sx + (CARD_W - cw) / 2, TOP_Y + CARD_H - 15, cw, 11, 0x0b1630u, C_GOLD);
        ag_text(sx + (CARD_W - cw) / 2 + 3, TOP_Y + CARD_H - 13, cnt, C_GOLD_BRIGHT);
    } else {
        draw_card_well(sx, TOP_Y, "", 1);
    }
    if (hint_info.active && hint_info.src_type == HINT_STOCK) {
        draw_hint_frame(sx, TOP_Y, CARD_W, CARD_H, 0);
    }
    if (clicked && !sol.won && ag_hit(mx, my, sx, TOP_Y, CARD_W, CARD_H)) {
        sol_auto_finishing = 0;
        changed |= sol_click_stock();
        clicked = 0;
    }

    /* 2. Waste Pile (Col 1, fanned for Draw-3) */
    int wx0 = sol_col_x(1);
    if (sol.waste_n <= 0) {
        draw_card_well(wx0, TOP_Y, "", 0);
    } else {
        int show = (sol.draw_count == 3) ? ag_min(sol.waste_n, 3) : 1;
        int start = sol.waste_n - show;
        for (int i = 0; i < show; ++i) {
            int cx = wx0 + i * 18;
            draw_card_face(cx, TOP_Y, sol.waste[start + i]);
        }
        int top_wx = wx0 + (show - 1) * 18;
        if (sel_type == SEL_WASTE) {
            draw_gold_selection(top_wx, TOP_Y, CARD_W, CARD_H);
        }
        if (hint_info.active && hint_info.src_type == HINT_WASTE) {
            draw_hint_frame(top_wx, TOP_Y, CARD_W, CARD_H, 0);
        }
        if (clicked && !sol.won && ag_hit(mx, my, top_wx, TOP_Y, CARD_W, CARD_H)) {
            sol_auto_finishing = 0;
            if (sel_type == SEL_WASTE) {
                /* Click selected waste card again -> auto-move to Foundation! */
                if (!sol_auto_foundation_step(1)) {
                    sol_clear_selection();
                    set_status("Cleared selection (cannot move to Foundation)");
                }
            } else {
                sel_type = SEL_WASTE;
                sel_pile = 0;
                sel_idx  = sol.waste_n - 1;
                sol_clear_hint();
                set_status("Selected Waste card (click destination or click again for Foundation)");
            }
            changed = 1;
            clicked = 0;
        }
    }

    /* 3. Four Foundation Piles (Cols 3..6) */
    for (int f = 0; f < 4; ++f) {
        int fx = sol_col_x(3 + f);
        if (sol.found_n[f] <= 0) {
            draw_card_well(fx, TOP_Y, "A", 0);
        } else {
            if (sol.found_n[f] > 1) {
                draw_rrect_fill(fx - 1, TOP_Y - 1, CARD_W, CARD_H, 0xdbe2eau, 0x9aa5b4u);
            }
            draw_card_face(fx, TOP_Y, sol.found[f][sol.found_n[f] - 1]);
        }
        if (sel_type == SEL_FOUND && sel_pile == f) {
            draw_gold_selection(fx, TOP_Y, CARD_W, CARD_H);
        }
        if (hint_info.active && hint_info.dst_type == DST_FOUND && hint_info.dst_pile == f) {
            draw_hint_frame(fx, TOP_Y, CARD_W, CARD_H, 1);
        }
        if (clicked && !sol.won && ag_hit(mx, my, fx, TOP_Y, CARD_W, CARD_H)) {
            sol_auto_finishing = 0;
            if (sel_type == SEL_WASTE) {
                if (sol_move_waste_to_found(f)) {
                    set_status("Moved Waste card to Foundation (+10)");
                } else {
                    sol_clear_selection();
                    set_status("Illegal Foundation move (build A->K by suit)");
                }
            } else if (sel_type == SEL_TAB) {
                if (sel_idx == sol.tab_n[sel_pile] - 1 && sol_move_tab_to_found(sel_pile, f)) {
                    set_status("Moved Tableau card to Foundation (+10)");
                } else {
                    sol_clear_selection();
                    set_status("Only a single matching card can move to Foundation");
                }
            } else if (sel_type == SEL_FOUND && sel_pile == f) {
                sol_clear_selection();
                set_status("Cleared selection");
            } else if (sol.found_n[f] > 0) {
                sel_type = SEL_FOUND;
                sel_pile = f;
                sel_idx  = sol.found_n[f] - 1;
                sol_clear_hint();
                set_status("Selected Foundation card (click a Tableau column to place)");
            }
            changed = 1;
            clicked = 0;
        }
    }

    /* 4. Seven Tableau Columns (Cols 0..6) */
    for (int col = 0; col < 7; ++col) {
        int tx = sol_col_x(col);
        int n = sol.tab_n[col];
        int ys[20];
        sol_col_layout(col, ys);

        if (n == 0) {
            draw_card_well(tx, TAB_Y, "K", 0);
        } else {
            for (int i = 0; i < n; ++i) {
                draw_card(tx, ys[i], sol.tab[col][i]);
            }
            if (sel_type == SEL_TAB && sel_pile == col && sel_idx < n) {
                int sy = ys[sel_idx];
                int sh = (ys[n - 1] + CARD_H) - sy;
                draw_gold_selection(tx, sy, CARD_W, sh);
            }
        }

        if (hint_info.active && hint_info.src_type == HINT_TAB &&
            hint_info.src_pile == col && hint_info.src_idx < n) {
            int hy = ys[hint_info.src_idx];
            int hh = (ys[n - 1] + CARD_H) - hy;
            draw_hint_frame(tx, hy, CARD_W, hh, 0);
        }
        if (hint_info.active && hint_info.dst_type == DST_TAB && hint_info.dst_pile == col) {
            int hy = (n > 0) ? ys[n - 1] : TAB_Y;
            draw_hint_frame(tx, hy, CARD_W, CARD_H, 1);
        }

        /* Hit-test column from frontmost card down */
        if (clicked && !sol.won && mx >= tx && mx < tx + CARD_W && my >= TAB_Y && my < 336) {
            sol_auto_finishing = 0;
            int hit_idx = -1;
            if (n > 0) {
                for (int i = n - 1; i >= 0; --i) {
                    int top_y = ys[i];
                    int bot_y = (i == n - 1) ? (ys[i] + CARD_H) : ys[i + 1];
                    if (my >= top_y && my < bot_y) {
                        hit_idx = i;
                        break;
                    }
                }
            } else if (my < TAB_Y + CARD_H) {
                hit_idx = -2; /* empty slot hit */
            }

            if (hit_idx != -1) {
                if (sel_type == SEL_NONE) {
                    if (hit_idx >= 0 && sol.tab[col][hit_idx].face_up) {
                        sel_type = SEL_TAB;
                        sel_pile = col;
                        sel_idx  = hit_idx;
                        sol_clear_hint();
                        set_status("Selected Tableau stack (click destination or click again for Foundation)");
                    }
                } else if (sel_type == SEL_TAB && sel_pile == col && sel_idx == hit_idx) {
                    /* Clicked same card again -> try Foundation if top card */
                    if (hit_idx == n - 1 && sol_auto_foundation_step(1)) {
                        /* moved */
                    } else {
                        sol_clear_selection();
                        set_status("Cleared selection");
                    }
                } else if (sel_type == SEL_WASTE) {
                    if (sol_move_waste_to_tab(col)) {
                        set_status("Moved Waste card to Tableau (+5)");
                    } else if (hit_idx >= 0 && sol.tab[col][hit_idx].face_up) {
                        sel_type = SEL_TAB; sel_pile = col; sel_idx = hit_idx;
                        set_status("Switched selection to Tableau stack");
                    } else {
                        sol_clear_selection();
                        set_status("Illegal move (alternate Red/Black descending; Kings on empty)");
                    }
                } else if (sel_type == SEL_FOUND) {
                    if (sol_move_found_to_tab(sel_pile, col)) {
                        set_status("Moved Foundation card back to Tableau (-15)");
                    } else if (hit_idx >= 0 && sol.tab[col][hit_idx].face_up) {
                        sel_type = SEL_TAB; sel_pile = col; sel_idx = hit_idx;
                        set_status("Switched selection to Tableau stack");
                    } else {
                        sol_clear_selection();
                        set_status("Illegal Tableau placement");
                    }
                } else if (sel_type == SEL_TAB) {
                    if (sol_move_tab_to_tab(sel_pile, sel_idx, col)) {
                        set_status("Moved Tableau stack");
                    } else if (hit_idx >= 0 && sol.tab[col][hit_idx].face_up) {
                        sel_type = SEL_TAB; sel_pile = col; sel_idx = hit_idx;
                        set_status("Switched selection to Tableau stack");
                    } else {
                        sol_clear_selection();
                        set_status("Illegal move (alternate Red/Black descending; Kings on empty)");
                    }
                }
                changed = 1;
                clicked = 0;
            }
        }
    }

    /* 5. Auto-Finish banner pill when all cards are revealed */
    if (!sol.won && !sol_auto_finishing && sol_can_auto_finish()) {
        int bx = 224, by = 112, bw = 192, bh = 26;
        if (ag_button(bx, by, bw, bh, "AUTO-COMPLETE ALL!", 1, C_GOLD, clicked, mx, my)) {
            sol_auto_finishing = 1;
            set_status("Auto-completing Foundations...");
            changed = 1;
            clicked = 0;
        }
    }

    /* 6. Victory Celebration Overlay */
    if (sol.won) {
        /* Animated festive confetti sparkles across the emerald table */
        static const unsigned confetti[6] = {
            C_GOLD_BRIGHT, 0xef4444u, 0x38bdf8u, 0x22c55eu, 0xf59e0bu, 0xffffffu
        };
        for (int i = 0; i < 42; ++i) {
            int cx = 18 + ((i * 53 + anim_tick * (2 + (i % 3))) % 604);
            int cy = 56 + ((i * 37 + anim_tick * (3 + (i % 4))) % 270);
            int sz = (i & 1) ? 4 : 3;
            ag_rect(cx, cy, sz, sz, confetti[i % 6]);
        }

        int px = 165, py = 114, pw = 310, ph = 136;
        ag_rect_a(px + 4, py + 4, pw, ph, 0x000000u, 150);
        ag_panel(px, py, pw, ph, 0x0d241bu, C_GOLD);
        ag_frame(px + 2, py + 2, pw - 4, ph - 4, C_GOLD_DEEP);
        ag_rect(px + 3, py + 3, pw - 6, 3, C_GOLD_BRIGHT);

        const char *title = "SOLITAIRE VICTORY!";
        int tw = ag_slen(title) * 12;
        ag_text_s(px + (pw - tw) / 2, py + 16, title, C_GOLD_BRIGHT, 2);

        /* Decorative 4 suits row */
        draw_suit_7x7(px + 114, py + 38, SUIT_HEARTS,   1, C_CRIMSON_HI);
        draw_suit_7x7(px + 138, py + 38, SUIT_SPADES,   1, 0xffffffu);
        draw_suit_7x7(px + 162, py + 38, SUIT_DIAMONDS, 1, C_CRIMSON_HI);
        draw_suit_7x7(px + 186, py + 38, SUIT_CLUBS,    1, 0xffffffu);

        char tbuf[16];
        format_time_mmss(tbuf, (int)sizeof(tbuf), sol_elapsed_s);
        char line1[64];
        line1[0] = 0;
        str_cat(line1, (int)sizeof(line1), "Score: ");
        str_cat_int(line1, (int)sizeof(line1), sol.score);
        str_cat(line1, (int)sizeof(line1), "   Moves: ");
        str_cat_int(line1, (int)sizeof(line1), sol.moves);
        str_cat(line1, (int)sizeof(line1), "   Time: ");
        str_cat(line1, (int)sizeof(line1), tbuf);
        int l1w = ag_slen(line1) * 6;
        ag_text(px + (pw - l1w) / 2, py + 58, line1, 0xffffffu);

        char line2[64];
        line2[0] = 0;
        str_cat(line2, (int)sizeof(line2), "Lifetime Wins: ");
        str_cat_int(line2, (int)sizeof(line2), stats.sol_wins);
        str_cat(line2, (int)sizeof(line2), "   Best Score: ");
        str_cat_int(line2, (int)sizeof(line2), stats.sol_best_score);
        int l2w = ag_slen(line2) * 6;
        ag_text(px + (pw - l2w) / 2, py + 76, line2, C_GOLD);

        if (ag_button(px + 34, py + 98, 114, 24, "New Deal [N]", 1, AG_OK, clicked, mx, my)) {
            sol_new_deal_live();
            changed = 1;
            clicked = 0;
        }
        if (ag_button(px + 162, py + 98, 114, 24, "Play Blackjack", 0, C_GOLD, clicked, mx, my)) {
            cur_tab = TAB_BLACKJACK;
            set_status("Switched to Blackjack 21");
            changed = 1;
            clicked = 0;
        }
    }

    /* Click on open felt clears selection */
    if (clicked && !sol.won && sel_type != SEL_NONE && my >= 50 && my < 342) {
        sol_clear_selection();
        set_status("Selection cleared");
        changed = 1;
    }

    return changed;
}

/* =========================================================================
 * TAB 2: BLACKJACK 21 ENGINE
 * ========================================================================= */

static BjEval bj_eval_hand(const Card *cards, int count) {
    int total = 0;
    int aces_as_11 = 0;
    for (int i = 0; i < count; ++i) {
        int r = cards[i].rank;
        if (r == 1) {
            total += 11;
            ++aces_as_11;
        } else if (r >= 10) {
            total += 10;
        } else {
            total += r;
        }
    }
    while (total > 21 && aces_as_11 > 0) {
        total -= 10;
        --aces_as_11;
    }
    BjEval ev;
    ev.total = total;
    ev.soft = (aces_as_11 > 0) ? 1 : 0;
    ev.blackjack = (count == 2 && total == 21) ? 1 : 0;
    return ev;
}

static void bj_shoe_init(vu_u64 *rng) {
    int pos = 0;
    for (int d = 0; d < BJ_DECKS; ++d) {
        for (int s = 0; s < 4; ++s) {
            for (int r = 1; r <= 13; ++r) {
                bj.shoe[pos++] = make_card(r, s, 0);
            }
        }
    }
    deck_shuffle(bj.shoe, BJ_SHOE_MAX, rng);
    bj.shoe_pos = 0;
}

static Card bj_shoe_draw(int face_up) {
    if (bj.shoe_pos >= BJ_SHOE_MAX) {
        rng_seed_live();
        bj_shoe_init(&rng_state);
    }
    Card c = bj.shoe[bj.shoe_pos++];
    c.face_up = (vu_u8)(face_up ? 1 : 0);
    return c;
}

static void bj_init(vu_u64 *rng) {
    vu_memset(&bj, 0, sizeof(bj));
    bj.bet_choice = 25;
    bj.phase = BJ_BETTING;
    bj_shoe_init(rng);
}

static void bj_clamp_bet(void) {
    static const int chips[4] = { 100, 50, 25, 10 };
    if (stats.bj_bankroll < bj.bet_choice) {
        for (int i = 0; i < 4; ++i) {
            if (stats.bj_bankroll >= chips[i]) {
                bj.bet_choice = chips[i];
                return;
            }
        }
    }
}

static void bj_record_outcome(int res, int net_delta, const char *msg) {
    bj.phase = BJ_ROUND_OVER;
    bj.result = res;
    bj.last_delta = net_delta;
    ag_scpy(bj.banner, msg, (int)sizeof(bj.banner));
    if (res == BJ_RES_WIN || res == BJ_RES_BLACKJACK) {
        ++stats.bj_wins;
        if (res == BJ_RES_BLACKJACK) ++stats.bj_blackjacks;
        ++stats.bj_streak;
        if (stats.bj_streak > stats.bj_best_streak) stats.bj_best_streak = stats.bj_streak;
    } else if (res == BJ_RES_PUSH) {
        ++stats.bj_pushes;
    } else {
        ++stats.bj_losses;
        stats.bj_streak = 0;
    }
    stats_dirty = 1;
    bj_clamp_bet();
    set_status(msg);
}

static void bj_finish_compare(void) {
    for (int i = 0; i < bj.dealer_n; ++i) bj.dealer[i].face_up = 1;
    BjEval pv = bj_eval_hand(bj.player, bj.player_n);
    BjEval dv = bj_eval_hand(bj.dealer, bj.dealer_n);
    char msg[48];
    msg[0] = 0;

    if (dv.total > 21) {
        stats.bj_bankroll += bj.active_bet * 2;
        str_cat(msg, (int)sizeof(msg), "DEALER BUSTS! YOU WIN +$");
        str_cat_int(msg, (int)sizeof(msg), bj.active_bet);
        bj_record_outcome(BJ_RES_WIN, bj.active_bet, msg);
    } else if (pv.total > dv.total) {
        stats.bj_bankroll += bj.active_bet * 2;
        str_cat(msg, (int)sizeof(msg), "YOU WIN! +$");
        str_cat_int(msg, (int)sizeof(msg), bj.active_bet);
        bj_record_outcome(BJ_RES_WIN, bj.active_bet, msg);
    } else if (pv.total == dv.total) {
        stats.bj_bankroll += bj.active_bet;
        bj_record_outcome(BJ_RES_PUSH, 0, "PUSH - BET RETURNED");
    } else {
        str_cat(msg, (int)sizeof(msg), "DEALER WINS -$");
        str_cat_int(msg, (int)sizeof(msg), bj.active_bet);
        bj_record_outcome(BJ_RES_LOSE, -bj.active_bet, msg);
    }
}

static int bj_deal_hand(void) {
    if (bj.phase != BJ_BETTING && bj.phase != BJ_ROUND_OVER) return 0;
    bj_clamp_bet();
    if (stats.bj_bankroll < 10 || stats.bj_bankroll < bj.bet_choice) {
        set_status("Insufficient chips! Click REBUY $500 to reload bankroll");
        return 0;
    }
    if (BJ_SHOE_MAX - bj.shoe_pos < 32) {
        rng_seed_live();
        bj_shoe_init(&rng_state);
    }

    bj.active_bet = bj.bet_choice;
    stats.bj_bankroll -= bj.active_bet;
    stats_dirty = 1;
    bj.doubled = 0;
    bj.result = BJ_RES_NONE;
    bj.last_delta = 0;
    bj.banner[0] = 0;
    bj.player_n = 0;
    bj.dealer_n = 0;

    bj.player[bj.player_n++] = bj_shoe_draw(1);
    bj.dealer[bj.dealer_n++] = bj_shoe_draw(1);
    bj.player[bj.player_n++] = bj_shoe_draw(1);
    bj.dealer[bj.dealer_n++] = bj_shoe_draw(0); /* hole card face-down */

    BjEval pv = bj_eval_hand(bj.player, bj.player_n);
    BjEval dv = bj_eval_hand(bj.dealer, bj.dealer_n);

    if (pv.blackjack || dv.blackjack) {
        bj.dealer[1].face_up = 1;
        if (pv.blackjack && dv.blackjack) {
            stats.bj_bankroll += bj.active_bet;
            bj_record_outcome(BJ_RES_PUSH, 0, "BOTH BLACKJACK - PUSH!");
        } else if (pv.blackjack) {
            int profit = (bj.active_bet * 3) / 2;
            stats.bj_bankroll += bj.active_bet + profit;
            char msg[48];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "BLACKJACK 3:2! +$");
            str_cat_int(msg, (int)sizeof(msg), profit);
            bj_record_outcome(BJ_RES_BLACKJACK, profit, msg);
        } else {
            char msg[48];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "DEALER BLACKJACK -$");
            str_cat_int(msg, (int)sizeof(msg), bj.active_bet);
            bj_record_outcome(BJ_RES_LOSE, -bj.active_bet, msg);
        }
        return 1;
    }

    bj.phase = BJ_PLAYER_TURN;
    set_status("Your turn: Hit [H], Stand [Space], or Double Down [D]");
    return 1;
}

static void bj_start_dealer_turn(void) {
    bj.phase = BJ_DEALER_TURN;
    bj.dealer[1].face_up = 1;
    bj_dealer_ms = (vu_u32)(unsigned long)vibe_clock_ms();
    set_status("Dealer reveals hole card...");
}

/* Single paced dealer step (returns 1 if state changed) */
static int bj_step_dealer(void) {
    if (bj.phase != BJ_DEALER_TURN) return 0;
    bj.dealer[1].face_up = 1;
    BjEval dv = bj_eval_hand(bj.dealer, bj.dealer_n);
    if (dv.total < 17 && bj.dealer_n < BJ_HAND_MAX) {
        bj.dealer[bj.dealer_n++] = bj_shoe_draw(1);
        bj_dealer_ms = (vu_u32)(unsigned long)vibe_clock_ms();
        dv = bj_eval_hand(bj.dealer, bj.dealer_n);
        if (dv.total >= 17 || bj.dealer_n >= BJ_HAND_MAX) {
            bj_finish_compare();
        }
        return 1;
    }
    bj_finish_compare();
    return 1;
}

static int bj_hit(void) {
    if (bj.phase != BJ_PLAYER_TURN || bj.player_n >= BJ_HAND_MAX) return 0;
    bj.player[bj.player_n++] = bj_shoe_draw(1);
    BjEval pv = bj_eval_hand(bj.player, bj.player_n);
    if (pv.total > 21) {
        bj.dealer[1].face_up = 1;
        char msg[48];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "BUST! -$");
        str_cat_int(msg, (int)sizeof(msg), bj.active_bet);
        bj_record_outcome(BJ_RES_BUST, -bj.active_bet, msg);
    } else if (pv.total == 21) {
        bj_start_dealer_turn();
    } else {
        set_status("Hit! Choose Hit [H] or Stand [Space]");
    }
    return 1;
}

static int bj_stand(void) {
    if (bj.phase != BJ_PLAYER_TURN) return 0;
    bj_start_dealer_turn();
    return 1;
}

static int bj_double_down(void) {
    if (bj.phase != BJ_PLAYER_TURN || bj.player_n != 2) {
        set_status("Double Down is only allowed on opening 2 cards");
        return 1;
    }
    if (stats.bj_bankroll < bj.active_bet) {
        set_status("Not enough chips to Double Down");
        return 1;
    }
    stats.bj_bankroll -= bj.active_bet;
    bj.active_bet *= 2;
    bj.doubled = 1;
    stats_dirty = 1;
    bj.player[bj.player_n++] = bj_shoe_draw(1);
    BjEval pv = bj_eval_hand(bj.player, bj.player_n);
    if (pv.total > 21) {
        bj.dealer[1].face_up = 1;
        char msg[48];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "DOUBLED & BUST! -$");
        str_cat_int(msg, (int)sizeof(msg), bj.active_bet);
        bj_record_outcome(BJ_RES_BUST, -bj.active_bet, msg);
    } else {
        bj_start_dealer_turn();
    }
    return 1;
}

static void bj_rebuy(void) {
    if (bj.phase != BJ_BETTING && bj.phase != BJ_ROUND_OVER) return;
    stats.bj_bankroll = 500;
    bj.bet_choice = 25;
    stats.bj_streak = 0;
    stats_dirty = 1;
    set_status("Rebought $500 bankroll - good luck!");
}

/* Draw a centered Blackjack hand */
static void draw_bj_hand(const Card *cards, int count, int y, int highlight_gold) {
    if (count <= 0) return;
    int step = 70;
    if (count == 4) step = 54;
    else if (count == 5) step = 44;
    else if (count >= 6) step = 32;
    int total_w = CARD_W + (count - 1) * step;
    int x0 = (AG_W - total_w) / 2;
    for (int i = 0; i < count; ++i) {
        draw_card(x0 + i * step, y, cards[i]);
    }
    if (highlight_gold) {
        draw_gold_selection(x0, y, total_w, CARD_H);
    }
}

static int draw_blackjack_table(int clicked, int mx, int my) {
    int changed = 0;

    /* Classic curved-style felt table inscription */
    const char *rule1 = "BLACKJACK PAYS 3 TO 2   *   DEALER HITS TO 17";
    int r1w = ag_slen(rule1) * 6;
    ag_text((AG_W - r1w) / 2, 166, rule1, 0x3b7a5au);
    ag_rect(120, 178, AG_W - 240, 1, 0x1d583eu);

    /* Left betting circle + rendered poker chip stack */
    int chip_cx = 76, chip_cy = 176;
    ag_circle(chip_cx, chip_cy, 28, C_GOLD_DEEP);
    ag_circle(chip_cx, chip_cy, 25, C_STITCH);
    int show_bet = (bj.phase == BJ_PLAYER_TURN || bj.phase == BJ_DEALER_TURN)
                       ? bj.active_bet
                       : bj.bet_choice;
    unsigned chip_col = 0x2563ebu;
    if (show_bet >= 100) chip_col = 0x1f2937u;
    else if (show_bet >= 50) chip_col = 0x15803du;
    else if (show_bet >= 25) chip_col = 0xb91c1cu;
    char blbl[12];
    blbl[0] = '$'; blbl[1] = 0;
    str_cat_int(blbl, (int)sizeof(blbl), show_bet);
    draw_poker_chip(chip_cx, chip_cy + 4, 18, chip_col, "");
    draw_poker_chip(chip_cx, chip_cy,     18, chip_col, blbl);
    ag_text(chip_cx - 18, chip_cy + 32, "WAGER", C_GOLD_DEEP);

    /* Right Shoe Deck graphic */
    int sh_x = AG_W - 102, sh_y = 66;
    ag_panel(sh_x - 6, sh_y - 6, CARD_W + 12, CARD_H + 12, 0x0b2217u, C_BRASS);
    draw_card_back(sh_x - 2, sh_y - 2);
    draw_card_back(sh_x, sh_y);
    char shlbl[16];
    ag_int_str(shlbl, BJ_SHOE_MAX - bj.shoe_pos);
    int slw = ag_slen(shlbl) * 6 + 8;
    ag_panel(sh_x + (CARD_W - slw) / 2, sh_y + CARD_H - 16, slw, 12, 0x0b1630u, C_GOLD);
    ag_text(sh_x + (CARD_W - slw) / 2 + 4, sh_y + CARD_H - 14, shlbl, C_GOLD_BRIGHT);
    ag_text(sh_x + 16, sh_y + CARD_H + 10, "SHOE", C_GOLD_DEEP);

    /* Dealer Label & Score Pill */
    char dscore[32];
    dscore[0] = 0;
    if (bj.dealer_n == 0) {
        ag_scpy(dscore, "DEALER", (int)sizeof(dscore));
    } else if (bj.dealer_n >= 2 && !bj.dealer[1].face_up) {
        BjEval vis = bj_eval_hand(&bj.dealer[0], 1);
        str_cat(dscore, (int)sizeof(dscore), "DEALER: ");
        str_cat_int(dscore, (int)sizeof(dscore), vis.total);
        str_cat(dscore, (int)sizeof(dscore), " + ?");
    } else {
        BjEval dv = bj_eval_hand(bj.dealer, bj.dealer_n);
        str_cat(dscore, (int)sizeof(dscore), "DEALER: ");
        str_cat_int(dscore, (int)sizeof(dscore), dv.total);
        if (dv.blackjack) str_cat(dscore, (int)sizeof(dscore), " BJ!");
        else if (dv.total > 21) str_cat(dscore, (int)sizeof(dscore), " BUST");
    }
    int dsw = ag_slen(dscore) * 6 + 14;
    ag_panel((AG_W - dsw) / 2, 56, dsw, 13, 0x0b1f16u, C_BRASS);
    ag_text((AG_W - dsw) / 2 + 7, 59, dscore, C_GOLD_BRIGHT);

    if (bj.dealer_n > 0) {
        draw_bj_hand(bj.dealer, bj.dealer_n, 72, 0);
    } else {
        draw_card_well((AG_W - CARD_W * 2 - 12) / 2, 72, "", 0);
        draw_card_well((AG_W - CARD_W * 2 - 12) / 2 + CARD_W + 12, 72, "", 0);
    }

    /* Round Outcome Banner (when round over) */
    if (bj.phase == BJ_ROUND_OVER && bj.banner[0]) {
        unsigned bcol = C_GOLD;
        unsigned bbg  = 0x162d20u;
        if (bj.result == BJ_RES_BLACKJACK) { bcol = C_GOLD_BRIGHT; bbg = 0x2c2208u; }
        else if (bj.result == BJ_RES_WIN)  { bcol = AG_OK;         bbg = 0x0c2e1bu; }
        else if (bj.result == BJ_RES_PUSH) { bcol = AG_ACCENT;     bbg = 0x0d2334u; }
        else                               { bcol = AG_DANGER;     bbg = 0x331015u; }
        int bw = ag_slen(bj.banner) * 6 + 26;
        if (bw < 190) bw = 190;
        int bx = (AG_W - bw) / 2;
        ag_panel(bx, 161, bw, 20, bbg, bcol);
        ag_rect(bx + 1, 162, bw - 2, 2, bcol);
        int tw = ag_slen(bj.banner) * 6;
        ag_text(bx + (bw - tw) / 2, 168, bj.banner, 0xffffffu);
    }

    /* Player Label & Live Hand Total Pill */
    char pscore[36];
    pscore[0] = 0;
    if (bj.player_n == 0) {
        ag_scpy(pscore, "YOUR HAND - PLACE BET & DEAL", (int)sizeof(pscore));
    } else {
        BjEval pv = bj_eval_hand(bj.player, bj.player_n);
        str_cat(pscore, (int)sizeof(pscore), "PLAYER: ");
        if (pv.soft && pv.total < 21) str_cat(pscore, (int)sizeof(pscore), "SOFT ");
        str_cat_int(pscore, (int)sizeof(pscore), pv.total);
        if (pv.blackjack) str_cat(pscore, (int)sizeof(pscore), " BLACKJACK!");
        else if (pv.total > 21) str_cat(pscore, (int)sizeof(pscore), " BUST");
        if (bj.doubled) str_cat(pscore, (int)sizeof(pscore), " (2x)");
    }
    int psw = ag_slen(pscore) * 6 + 14;
    unsigned pbd = (bj.phase == BJ_PLAYER_TURN) ? C_GOLD_BRIGHT : C_WELL_BD;
    ag_panel((AG_W - psw) / 2, 185, psw, 13, 0x0b1f16u, pbd);
    ag_text((AG_W - psw) / 2 + 7, 188, pscore, 0xffffffu);

    if (bj.player_n > 0) {
        draw_bj_hand(bj.player, bj.player_n, 201, (bj.phase == BJ_PLAYER_TURN));
    } else {
        draw_card_well((AG_W - CARD_W * 2 - 12) / 2, 201, "", 0);
        draw_card_well((AG_W - CARD_W * 2 - 12) / 2 + CARD_W + 12, 201, "", 0);
    }

    /* Bottom Action Dock (y = 290..326) */
    ag_panel(22, 290, AG_W - 44, 36, 0x0c1e16u, C_BRASS);

    /* Left: Bet Chip Selector ($10 / $25 / $50 / $100) */
    ag_text(32, 304, "BET:", C_GOLD);
    static const int chip_vals[4] = { 10, 25, 50, 100 };
    static const char *const chip_txt[4] = { "$10", "$25", "$50", "$100" };
    static const unsigned chip_acc[4] = { 0x3b82f6u, 0xef4444u, 0x22c55eu, C_GOLD };
    int can_bet = (bj.phase == BJ_BETTING || bj.phase == BJ_ROUND_OVER);

    for (int i = 0; i < 4; ++i) {
        int bx = 62 + i * 52;
        int selected = (bj.bet_choice == chip_vals[i]);
        int affordable = (stats.bj_bankroll >= chip_vals[i]);
        unsigned acc = affordable ? chip_acc[i] : AG_MUTED;
        if (ag_button(bx, 295, 46, 26, chip_txt[i], selected, acc, clicked, mx, my)) {
            if (can_bet) {
                if (affordable) {
                    bj.bet_choice = chip_vals[i];
                    status_msg[0] = 0;
                    str_cat(status_msg, (int)sizeof(status_msg), "Bet set to $");
                    str_cat_int(status_msg, (int)sizeof(status_msg), bj.bet_choice);
                } else {
                    set_status("Bankroll too low for that chip");
                }
            } else {
                set_status("Finish current hand before changing bet");
            }
            changed = 1;
            clicked = 0;
        }
    }

    /* Right: Deal / Hit / Stand / Double Down / Rebuy */
    if (bj.phase == BJ_BETTING || bj.phase == BJ_ROUND_OVER) {
        if (stats.bj_bankroll < 10) {
            if (ag_button(442, 295, 166, 26, "REBUY $500 [R]", 1, C_GOLD, clicked, mx, my)) {
                bj_rebuy();
                changed = 1;
                clicked = 0;
            }
        } else {
            const char *dlbl = (bj.phase == BJ_ROUND_OVER) ? "DEAL AGAIN [Enter]" : "DEAL HAND [Enter]";
            if (ag_button(442, 295, 166, 26, dlbl, 1, AG_OK, clicked, mx, my)) {
                changed |= bj_deal_hand();
                clicked = 0;
            }
        }
    } else if (bj.phase == BJ_PLAYER_TURN) {
        if (ag_button(294, 295, 96, 26, "HIT [H]", 1, AG_OK, clicked, mx, my)) {
            changed |= bj_hit();
            clicked = 0;
        }
        if (ag_button(398, 295, 102, 26, "STAND [Spc]", 1, AG_WARN, clicked, mx, my)) {
            changed |= bj_stand();
            clicked = 0;
        }
        int can_dbl = (bj.player_n == 2 && stats.bj_bankroll >= bj.active_bet);
        if (ag_button(508, 295, 100, 26, "DOUBLE [D]", can_dbl, AG_ACCENT2, clicked, mx, my)) {
            if (can_dbl) changed |= bj_double_down();
            else set_status("Double Down only allowed on opening 2 cards with enough chips");
            clicked = 0;
        }
    } else {
        ag_panel(398, 295, 210, 26, 0x11281eu, C_GOLD_DEEP);
        ag_text(448, 304, "DEALER DRAWING...", C_GOLD_BRIGHT);
    }

    return changed;
}

/* =========================================================================
 * BMP EXPORT & STUDIO CHROME
 * ========================================================================= */

static void export_table_bmp_interactive(void) {
    long rc = ag_save_bmp_region("/home/user/vibecards.bmp", 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        set_status("Saved table snapshot -> /home/user/vibecards.bmp");
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int idx = 2; idx <= 99; ++idx) {
            char path[64];
            path[0] = 0;
            str_cat(path, (int)sizeof(path), "/home/user/vibecards");
            str_cat_int(path, (int)sizeof(path), idx);
            str_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 0) {
                status_msg[0] = 0;
                str_cat(status_msg, (int)sizeof(status_msg), "Saved table snapshot -> ");
                str_cat(status_msg, (int)sizeof(status_msg), path);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    set_status("Failed to save BMP snapshot");
}

static void save_stats_interactive(void) {
    char saved_path[64];
    saved_path[0] = 0;
    int rc = stats_save_disk(saved_path, (int)sizeof(saved_path));
    if (rc == 0) {
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Saved stats -> ");
        str_cat(status_msg, (int)sizeof(status_msg), saved_path);
    } else {
        set_status("Could not save stats to /home/user/vibecards.stats");
    }
}

static int draw_chrome_and_table(int clicked, int mx, int my) {
    int changed = 0;

    /* 1. Top Studio Header Bar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, C_HDR_L, C_HDR_R);
    ag_rect(0, 23, AG_W, 1, C_HDR_BD);
    ag_rect(6, 5, 4, 14, C_GOLD);
    ag_text(14, 8, "VibeCards", 0xffffffu);

    /* Tab Switcher Buttons */
    if (ag_button(80, 3, 94, 18, "1: Solitaire", cur_tab == TAB_SOLITAIRE,
                  C_GOLD, clicked, mx, my)) {
        if (cur_tab != TAB_SOLITAIRE) {
            cur_tab = TAB_SOLITAIRE;
            set_status("Tab 1: Klondike Solitaire");
            changed = 1;
        }
        clicked = 0;
    }
    if (ag_button(178, 3, 94, 18, "2: Blackjack", cur_tab == TAB_BLACKJACK,
                  C_GOLD, clicked, mx, my)) {
        if (cur_tab != TAB_BLACKJACK) {
            cur_tab = TAB_BLACKJACK;
            set_status("Tab 2: Blackjack 21 (Pays 3:2)");
            changed = 1;
        }
        clicked = 0;
    }

    /* Lifetime summary badge in center-right header */
    char badge[48];
    badge[0] = 0;
    str_cat(badge, (int)sizeof(badge), "Sol W:");
    str_cat_int(badge, (int)sizeof(badge), stats.sol_wins);
    str_cat(badge, (int)sizeof(badge), " | BJ $");
    str_cat_int(badge, (int)sizeof(badge), stats.bj_bankroll);
    str_cat(badge, (int)sizeof(badge), " Stk:");
    str_cat_int(badge, (int)sizeof(badge), stats.bj_streak);
    ag_panel(282, 4, 218, 16, 0x091410u, C_HDR_BD);
    ag_text_clip(288, 8, 208, badge, C_GOLD);

    if (ag_button(506, 3, 62, 18, "BMP [S]", 0, AG_ACCENT, clicked, mx, my)) {
        want_export_bmp = 1;
        changed = 1;
        clicked = 0;
    }
    if (ag_button(572, 3, 60, 18, "Quit [Q]", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
        changed = 1;
        clicked = 0;
    }

    /* 2. Mode Action / HUD Strip (y = 24..45) */
    ag_rect(0, 24, AG_W, 22, C_HUD_BG);
    ag_rect(0, 45, AG_W, 1, C_HDR_BD);

    if (cur_tab == TAB_SOLITAIRE) {
        char buf[32];
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Score:");
        str_cat_int(buf, (int)sizeof(buf), sol.score);
        ag_text(8, 31, buf, C_GOLD_BRIGHT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Moves:");
        str_cat_int(buf, (int)sizeof(buf), sol.moves);
        ag_text(88, 31, buf, 0xffffffu);

        char tstr[16];
        format_time_mmss(tstr, (int)sizeof(tstr), sol_elapsed_s);
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Time:");
        str_cat(buf, (int)sizeof(buf), tstr);
        ag_text(162, 31, buf, AG_ACCENT);

        const char *dlbl = (sol.draw_count == 3) ? "Draw: 3" : "Draw: 1";
        if (ag_button(248, 26, 62, 18, dlbl, sol.draw_count == 3, AG_ACCENT, clicked, mx, my)) {
            sol.draw_count = (sol.draw_count == 3) ? 1 : 3;
            set_status(sol.draw_count == 3 ? "Mode: Draw 3 cards from Stock"
                                           : "Mode: Draw 1 card from Stock");
            changed = 1; clicked = 0;
        }
        if (ag_button(314, 26, 66, 18, "Hint [H]", hint_info.active, C_HINT_CY, clicked, mx, my)) {
            sol_compute_hint();
            changed = 1; clicked = 0;
        }
        if (ag_button(384, 26, 66, 18, "Undo [Z]", sol_undo_count > 0, AG_WARN, clicked, mx, my)) {
            sol_undo_pop();
            changed = 1; clicked = 0;
        }
        const char *flbl = sol_can_auto_finish() ? "Finish!" : "Found[F]";
        if (ag_button(454, 26, 66, 18, flbl, sol_can_auto_finish(), AG_OK, clicked, mx, my)) {
            if (sol_can_auto_finish()) {
                sol_auto_finishing = 1;
                set_status("Auto-completing Foundations...");
            } else {
                sol_auto_foundation_step(sel_type != SEL_NONE);
            }
            changed = 1; clicked = 0;
        }
        if (ag_button(524, 26, 58, 18, "New [N]", 0, C_GOLD, clicked, mx, my)) {
            sol_new_deal_live();
            changed = 1; clicked = 0;
        }
        if (ag_button(586, 26, 46, 18, "Save", stats_dirty, AG_OK, clicked, mx, my)) {
            save_stats_interactive();
            changed = 1; clicked = 0;
        }
    } else {
        char buf[40];
        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Bank: $");
        str_cat_int(buf, (int)sizeof(buf), stats.bj_bankroll);
        ag_text(8, 31, buf, C_GOLD_BRIGHT);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Bet: $");
        str_cat_int(buf, (int)sizeof(buf),
                    (bj.phase == BJ_PLAYER_TURN || bj.phase == BJ_DEALER_TURN)
                        ? bj.active_bet : bj.bet_choice);
        ag_text(104, 31, buf, 0xffffffu);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Streak:");
        str_cat_int(buf, (int)sizeof(buf), stats.bj_streak);
        str_cat(buf, (int)sizeof(buf), " (Best ");
        str_cat_int(buf, (int)sizeof(buf), stats.bj_best_streak);
        str_cat(buf, (int)sizeof(buf), ")");
        ag_text(182, 31, buf, AG_OK);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "W:");
        str_cat_int(buf, (int)sizeof(buf), stats.bj_wins);
        str_cat(buf, (int)sizeof(buf), " L:");
        str_cat_int(buf, (int)sizeof(buf), stats.bj_losses);
        str_cat(buf, (int)sizeof(buf), " P:");
        str_cat_int(buf, (int)sizeof(buf), stats.bj_pushes);
        ag_text(334, 31, buf, AG_MUTED);

        buf[0] = 0;
        str_cat(buf, (int)sizeof(buf), "Shoe:");
        str_cat_int(buf, (int)sizeof(buf), BJ_SHOE_MAX - bj.shoe_pos);
        ag_text(452, 31, buf, AG_ACCENT);

        int can_shuf = (bj.phase == BJ_BETTING || bj.phase == BJ_ROUND_OVER);
        if (ag_button(520, 26, 62, 18, "Shuffle", 0, C_GOLD, clicked, mx, my)) {
            if (can_shuf) {
                rng_seed_live();
                bj_shoe_init(&rng_state);
                set_status("Reshuffled fresh 4-deck shoe (208 cards)");
            } else {
                set_status("Finish active hand before reshuffling");
            }
            changed = 1; clicked = 0;
        }
        if (ag_button(586, 26, 46, 18, "Save", stats_dirty, AG_OK, clicked, mx, my)) {
            save_stats_interactive();
            changed = 1; clicked = 0;
        }
    }

    /* 3. Emerald Felt Table & Active Game */
    draw_felt_table();
    if (cur_tab == TAB_SOLITAIRE) {
        changed |= draw_solitaire_table(clicked, mx, my);
    } else {
        changed |= draw_blackjack_table(clicked, mx, my);
    }

    /* 4. Bottom Status Bar (y = 342..359) */
    const char *legend = (cur_tab == TAB_SOLITAIRE)
        ? "F:Found  H:Hint  Z:Undo  D:Draw  N:New  S:BMP  Q:Quit"
        : "Enter:Deal  H:Hit  Spc:Stand  D:Double  S:BMP  Q:Quit";
    int lw = ag_slen(legend) * 6;
    ag_rect(0, AG_H - 18, AG_W, 18, C_STATUS_BG);
    ag_rect(0, AG_H - 18, AG_W, 1, C_HDR_BD);
    ag_text_clip(8, AG_H - 12, AG_W - lw - 24, status_msg, AG_MUTED);
    ag_text(AG_W - lw - 8, AG_H - 12, legend, 0xd8e6dfu);

    return changed;
}

/* --- Keyboard Input Handler --- */

static int handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) {
        want_quit = 1;
        return 1;
    }
    if (k == '\t') {
        cur_tab = (cur_tab == TAB_SOLITAIRE) ? TAB_BLACKJACK : TAB_SOLITAIRE;
        set_status(cur_tab == TAB_SOLITAIRE ? "Tab 1: Klondike Solitaire"
                                            : "Tab 2: Blackjack 21 (Pays 3:2)");
        return 1;
    }
    if (k == '1') {
        cur_tab = TAB_SOLITAIRE;
        set_status("Tab 1: Klondike Solitaire");
        return 1;
    }
    if (k == '2') {
        cur_tab = TAB_BLACKJACK;
        set_status("Tab 2: Blackjack 21 (Pays 3:2)");
        return 1;
    }
    if (k == 's' || k == 'S') {
        want_export_bmp = 1;
        return 1;
    }

    if (cur_tab == TAB_SOLITAIRE) {
        switch (k) {
        case 'h': case 'H':
            sol_compute_hint();
            return 1;
        case 'z': case 'Z': case 'u': case 'U':
            sol_undo_pop();
            return 1;
        case 'f': case 'F':
            if (sol_can_auto_finish()) {
                sol_auto_finishing = 1;
                set_status("Auto-completing Foundations...");
            } else {
                sol_auto_foundation_step(sel_type != SEL_NONE);
            }
            return 1;
        case 'd': case 'D':
            sol.draw_count = (sol.draw_count == 3) ? 1 : 3;
            set_status(sol.draw_count == 3 ? "Mode: Draw 3 cards from Stock"
                                           : "Mode: Draw 1 card from Stock");
            return 1;
        case 'n': case 'N':
            sol_new_deal_live();
            return 1;
        case ' ':
            sol_click_stock();
            return 1;
        default:
            return 0;
        }
    } else {
        switch (k) {
        case '\n': case '\r':
            if (bj.phase == BJ_BETTING || bj.phase == BJ_ROUND_OVER) {
                if (stats.bj_bankroll < 10) bj_rebuy();
                else bj_deal_hand();
                return 1;
            }
            return 0;
        case 'h': case 'H':
            return bj_hit();
        case ' ':
            if (bj.phase == BJ_PLAYER_TURN) return bj_stand();
            if (bj.phase == BJ_BETTING || bj.phase == BJ_ROUND_OVER) return bj_deal_hand();
            return 0;
        case 'd': case 'D':
            if (bj.phase == BJ_PLAYER_TURN) return bj_double_down();
            if (bj.phase == BJ_BETTING || bj.phase == BJ_ROUND_OVER) return bj_deal_hand();
            return 0;
        case 'r': case 'R':
            if (stats.bj_bankroll < 10) { bj_rebuy(); return 1; }
            return 0;
        default:
            return 0;
        }
    }
}

/* --- Heap Buffers --- */

static int alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!sol_undo_buf) {
        sol_undo_buf = (SolState *)vibe_alloc((unsigned)(SOL_UNDO_MAX * sizeof(SolState)));
        if (!sol_undo_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

/* --- CLI Modes (--help & --self-test) --- */

static void print_help(void) {
    vibe_print("VibeCards - Graphical Card Table Studio (Klondike Solitaire & Blackjack 21)\n");
    vibe_print("Usage: vibecards [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 Card Table Studio\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Verify shuffle, Solitaire rules, Blackjack scoring & BMP render\n\n");
    vibe_print("Global Shortcuts:\n");
    vibe_print("  1 / 2 / Tab  Switch between Klondike Solitaire & Blackjack 21\n");
    vibe_print("  S            Export table snapshot BMP to /home/user/vibecards.bmp\n");
    vibe_print("  Q / Esc      Save stats (/home/user/vibecards.stats) & Quit\n\n");
    vibe_print("Klondike Solitaire:\n");
    vibe_print("  Click        Select card/stack, move to pile, or click again for Foundation\n");
    vibe_print("  Space / F    Draw from Stock / Auto-move to Foundation\n");
    vibe_print("  H / Z / D / N  Hint / Undo / Toggle Draw-1 or Draw-3 / New Deal\n\n");
    vibe_print("Blackjack 21:\n");
    vibe_print("  Enter / H / Space / D  Deal / Hit / Stand / Double Down\n");
}

static int verify_deck_52_unique(const Card *cards, int count) {
    if (count != 52) return 0;
    int seen[4][14];
    vu_memset(seen, 0, sizeof(seen));
    for (int i = 0; i < 52; ++i) {
        if (cards[i].suit > 3 || cards[i].rank < 1 || cards[i].rank > 13) return 0;
        ++seen[cards[i].suit][cards[i].rank];
    }
    for (int s = 0; s < 4; ++s) {
        for (int r = 1; r <= 13; ++r) {
            if (seen[s][r] != 1) return 0;
        }
    }
    return 1;
}

static int run_self_test(void) {
    if (alloc_buffers() < 0) {
        vibe_print("vibecards: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify 52-card shuffle integrity across multiple seeds */
    Card sorted[52];
    deck_init_52(sorted);
    for (int trial = 0; trial < 8; ++trial) {
        Card deck[52];
        deck_init_52(deck);
        vu_u64 seed = 0x123456789abcdef0ull + (vu_u64)(unsigned)trial * 0x9e3779b97f4a7c15ull;
        deck_shuffle(deck, 52, &seed);
        if (!verify_deck_52_unique(deck, 52)) {
            vibe_print("vibecards: FAIL (52-card shuffle integrity)\n");
            return 1;
        }
        if (vu_memcmp(deck, sorted, sizeof(deck)) == 0) {
            vibe_print("vibecards: FAIL (shuffle did not permute)\n");
            return 1;
        }
    }

    /* 2. Verify 4-deck Blackjack shoe integrity (each card appears exactly 4 times) */
    {
        vu_u64 seed = 0xfeedfacecafebeefull;
        bj_init(&seed);
        int counts[4][14];
        vu_memset(counts, 0, sizeof(counts));
        for (int i = 0; i < BJ_SHOE_MAX; ++i) {
            Card c = bj.shoe[i];
            if (c.suit > 3 || c.rank < 1 || c.rank > 13) {
                vibe_print("vibecards: FAIL (shoe card range)\n");
                return 1;
            }
            ++counts[c.suit][c.rank];
        }
        for (int s = 0; s < 4; ++s) {
            for (int r = 1; r <= 13; ++r) {
                if (counts[s][r] != BJ_DECKS) {
                    vibe_print("vibecards: FAIL (shoe multiplicity)\n");
                    return 1;
                }
            }
        }
    }

    /* 3. Validate Klondike Deal & Move Rules */
    {
        vu_u64 seed = 0x0badc0de11223344ull;
        sol_new_deal_with_rng(&seed, 0);

        /* Verify all 52 cards distributed across stock (24) + tableau (28) */
        Card all[52];
        int k = 0;
        for (int i = 0; i < sol.stock_n; ++i) all[k++] = sol.stock[i];
        for (int c = 0; c < 7; ++c) {
            if (sol.tab_n[c] != c + 1) {
                vibe_print("vibecards: FAIL (tableau deal count)\n");
                return 1;
            }
            for (int r = 0; r < sol.tab_n[c]; ++r) {
                int expect_up = (r == c) ? 1 : 0;
                if (sol.tab[c][r].face_up != expect_up) {
                    vibe_print("vibecards: FAIL (tableau face_up)\n");
                    return 1;
                }
                all[k++] = sol.tab[c][r];
            }
        }
        if (sol.stock_n != 24 || !verify_deck_52_unique(all, k)) {
            vibe_print("vibecards: FAIL (deal card conservation)\n");
            return 1;
        }

        /* Explicit rule checks on controlled Klondike board */
        vu_memset(&sol, 0, sizeof(sol));
        sol.draw_count = 3;
        sol.tab[0][0] = make_card(10, SUIT_HEARTS, 0); /* face-down underneath */
        sol.tab[0][1] = make_card(6,  SUIT_HEARTS, 1); /* Red 6 */
        sol.tab_n[0] = 2;
        sol.tab[1][0] = make_card(7,  SUIT_SPADES, 1); /* Black 7 */
        sol.tab_n[1] = 1;
        sol.tab[2][0] = make_card(7,  SUIT_DIAMONDS, 1); /* Red 7 */
        sol.tab_n[2] = 1;
        /* Col 3 empty */
        sol.tab_n[3] = 0;

        /* Alternating color descending */
        if (!sol_can_place_tableau(make_card(6, SUIT_HEARTS, 1), 1)) {
            vibe_print("vibecards: FAIL (red 6 on black 7)\n"); return 1;
        }
        if (sol_can_place_tableau(make_card(6, SUIT_HEARTS, 1), 2)) {
            vibe_print("vibecards: FAIL (same color allowed)\n"); return 1;
        }
        if (sol_can_place_tableau(make_card(8, SUIT_HEARTS, 1), 1)) {
            vibe_print("vibecards: FAIL (ascending allowed)\n"); return 1;
        }
        /* Empty tableau column accepts King only */
        if (!sol_can_place_tableau(make_card(13, SUIT_CLUBS, 1), 3)) {
            vibe_print("vibecards: FAIL (king on empty col)\n"); return 1;
        }
        if (sol_can_place_tableau(make_card(12, SUIT_CLUBS, 1), 3)) {
            vibe_print("vibecards: FAIL (queen on empty col)\n"); return 1;
        }
        /* Foundation A->K by suit */
        if (!sol_can_place_foundation(make_card(1, SUIT_HEARTS, 1), 0) ||
            sol_can_place_foundation(make_card(2, SUIT_HEARTS, 1), 0)) {
            vibe_print("vibecards: FAIL (empty foundation ace rule)\n"); return 1;
        }
        sol.found[0][0] = make_card(1, SUIT_HEARTS, 1);
        sol.found_n[0] = 1;
        if (!sol_can_place_foundation(make_card(2, SUIT_HEARTS, 1), 0) ||
            sol_can_place_foundation(make_card(2, SUIT_DIAMONDS, 1), 0) ||
            sol_can_place_foundation(make_card(3, SUIT_HEARTS, 1), 0)) {
            vibe_print("vibecards: FAIL (foundation suit/rank rule)\n"); return 1;
        }
        /* Execute Tableau move + auto-flip + Undo round-trip */
        if (!sol_move_tab_to_tab(0, 1, 1)) {
            vibe_print("vibecards: FAIL (tab move exec)\n"); return 1;
        }
        if (sol.tab_n[0] != 1 || !sol.tab[0][0].face_up || sol.tab_n[1] != 2) {
            vibe_print("vibecards: FAIL (auto-flip)\n"); return 1;
        }
        if (!sol_undo_pop() || sol.tab_n[0] != 2 || sol.tab[0][0].face_up != 0 || sol.tab_n[1] != 1) {
            vibe_print("vibecards: FAIL (undo)\n"); return 1;
        }

        /* Stock Draw-3 and Waste Recycle preserve card order */
        sol.stock_n = 4;
        sol.waste_n = 0;
        sol.stock[0] = make_card(4, SUIT_CLUBS, 0);
        sol.stock[1] = make_card(3, SUIT_CLUBS, 0);
        sol.stock[2] = make_card(2, SUIT_CLUBS, 0);
        sol.stock[3] = make_card(1, SUIT_CLUBS, 0); /* top */
        sol.draw_count = 3;
        sol_click_stock();
        if (sol.stock_n != 1 || sol.waste_n != 3 || sol.waste[2].rank != 3) {
            vibe_print("vibecards: FAIL (draw-3)\n"); return 1;
        }
        sol_click_stock();
        if (sol.stock_n != 0 || sol.waste_n != 4 || sol.waste[3].rank != 4) {
            vibe_print("vibecards: FAIL (draw-rem)\n"); return 1;
        }
        sol_click_stock(); /* recycle */
        if (sol.stock_n != 4 || sol.waste_n != 0 || sol.stock[3].rank != 1 || sol.stock[0].rank != 4) {
            vibe_print("vibecards: FAIL (recycle order)\n"); return 1;
        }
    }

    /* 4. Validate Blackjack Ace 11/1 scoring */
    {
        Card h1[2] = { make_card(1, SUIT_SPADES, 1), make_card(13, SUIT_HEARTS, 1) };
        BjEval e1 = bj_eval_hand(h1, 2);
        if (e1.total != 21 || !e1.soft || !e1.blackjack) {
            vibe_print("vibecards: FAIL (bj A+K)\n"); return 1;
        }

        Card h2[2] = { make_card(1, SUIT_SPADES, 1), make_card(1, SUIT_HEARTS, 1) };
        BjEval e2 = bj_eval_hand(h2, 2);
        if (e2.total != 12 || !e2.soft || e2.blackjack) {
            vibe_print("vibecards: FAIL (bj A+A)\n"); return 1;
        }

        Card h3[3] = { make_card(1, SUIT_SPADES, 1), make_card(1, SUIT_HEARTS, 1), make_card(9, SUIT_CLUBS, 1) };
        BjEval e3 = bj_eval_hand(h3, 3);
        if (e3.total != 21 || !e3.soft || e3.blackjack) {
            vibe_print("vibecards: FAIL (bj A+A+9)\n"); return 1;
        }

        Card h4[3] = { make_card(1, SUIT_SPADES, 1), make_card(1, SUIT_HEARTS, 1), make_card(10, SUIT_DIAMONDS, 1) };
        BjEval e4 = bj_eval_hand(h4, 3);
        if (e4.total != 12 || e4.soft || e4.blackjack) {
            vibe_print("vibecards: FAIL (bj A+A+10)\n"); return 1;
        }

        Card h5[3] = { make_card(1, SUIT_CLUBS, 1), make_card(6, SUIT_HEARTS, 1), make_card(8, SUIT_SPADES, 1) };
        BjEval e5 = bj_eval_hand(h5, 3);
        if (e5.total != 15 || e5.soft) {
            vibe_print("vibecards: FAIL (bj A+6+8)\n"); return 1;
        }

        Card h6[5] = {
            make_card(1, SUIT_HEARTS, 1), make_card(1, SUIT_DIAMONDS, 1),
            make_card(1, SUIT_CLUBS, 1),  make_card(1, SUIT_SPADES, 1),
            make_card(7, SUIT_HEARTS, 1)
        };
        BjEval e6 = bj_eval_hand(h6, 5);
        if (e6.total != 21 || !e6.soft || e6.blackjack) {
            vibe_print("vibecards: FAIL (bj 4xA+7)\n"); return 1;
        }

        Card h7[3] = { make_card(10, SUIT_HEARTS, 1), make_card(8, SUIT_CLUBS, 1), make_card(5, SUIT_SPADES, 1) };
        BjEval e7 = bj_eval_hand(h7, 3);
        if (e7.total != 23 || e7.soft) {
            vibe_print("vibecards: FAIL (bj bust)\n"); return 1;
        }

        /* Verify natural Blackjack 3:2 payout & dealer hits-to-17 */
        stats_init_defaults(&stats);
        vu_u64 bj_seed = 0x55aa55aa11223344ull;
        bj_init(&bj_seed);
        bj.bet_choice = 100;
        /* Rig top 4 shoe cards: P=AS, D=9C, P=KH, D=8D -> Player natural 21 pays +$150 */
        bj.shoe[0] = make_card(1,  SUIT_SPADES, 0);
        bj.shoe[1] = make_card(9,  SUIT_CLUBS, 0);
        bj.shoe[2] = make_card(13, SUIT_HEARTS, 0);
        bj.shoe[3] = make_card(8,  SUIT_DIAMONDS, 0);
        bj.shoe_pos = 0;
        bj_deal_hand();
        if (bj.result != BJ_RES_BLACKJACK || stats.bj_bankroll != 650 || stats.bj_streak != 1) {
            vibe_print("vibecards: FAIL (bj 3:2 payout)\n"); return 1;
        }

        /* Dealer hits-to-17 test: Player 19 stands vs Dealer 6+9=15 drawing 5 -> 20 */
        bj.bet_choice = 50;
        bj.shoe[4] = make_card(10, SUIT_HEARTS, 0);
        bj.shoe[5] = make_card(6,  SUIT_SPADES, 0);
        bj.shoe[6] = make_card(9,  SUIT_DIAMONDS, 0);
        bj.shoe[7] = make_card(9,  SUIT_CLUBS, 0);
        bj.shoe[8] = make_card(5,  SUIT_HEARTS, 0);
        bj.shoe_pos = 4;
        bj_deal_hand();
        bj_stand();
        while (bj.phase == BJ_DEALER_TURN) bj_step_dealer();
        if (bj_eval_hand(bj.dealer, bj.dealer_n).total != 20 ||
            bj.result != BJ_RES_LOSE || stats.bj_bankroll != 600 || stats.bj_streak != 0) {
            vibe_print("vibecards: FAIL (bj dealer hit-17)\n"); return 1;
        }
    }

    /* 5. Verify Stats serialization & parse round-trip */
    {
        Stats s1, s2;
        stats_init_defaults(&s1);
        s1.sol_wins = 7; s1.sol_games = 12; s1.sol_best_score = 485; s1.sol_best_time = 194;
        s1.bj_bankroll = 875; s1.bj_wins = 14; s1.bj_losses = 9; s1.bj_pushes = 2;
        s1.bj_blackjacks = 3; s1.bj_streak = 4; s1.bj_best_streak = 6;
        char txt[512];
        int n = stats_serialize(&s1, txt, (int)sizeof(txt));
        if (n <= 0 || !stats_parse(txt, n, &s2) || vu_memcmp(&s1, &s2, sizeof(Stats)) != 0) {
            vibe_print("vibecards: FAIL (stats roundtrip)\n");
            return 1;
        }
    }

    /* 6. Render both Blackjack & Klondike offscreen and export BMP */
    stats_init_defaults(&stats);
    vu_u64 vis_seed = 0x2026122577778888ull;
    bj_init(&vis_seed);
    bj_deal_hand();
    cur_tab = TAB_BLACKJACK;
    draw_chrome_and_table(0, 0, 0);

    sol_new_deal_with_rng(&vis_seed, 0);
    sol.draw_count = 3;
    sol_click_stock();
    sel_type = SEL_TAB;
    sel_pile = 3;
    sel_idx  = sol.tab_n[3] - 1;
    cur_tab = TAB_SOLITAIRE;
    set_status("VibeCards Self-Test Table Render");
    draw_chrome_and_table(0, 0, 0);

    const char *test_bmp = "/home/user/vibecards-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibecards: FAIL (save bmp ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u || ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibecards: FAIL (verify bmp)\n");
        return 1;
    }

    vibe_print("vibecards: OK\n");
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
        vibe_print("vibecards: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_buffers() < 0) {
        vibe_print("vibecards: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibecards: failed to open 640x360 canvas\n");
        return 1;
    }

    stats_load_disk();
    rng_seed_live();
    sol.draw_count = 1;
    sol_new_deal_with_rng(&rng_state, 0);
    bj_init(&rng_state);
    bj_clamp_bet();
    cur_tab = TAB_SOLITAIRE;
    set_status("Welcome to VibeCards! Click a card to play or switch to Blackjack [2]");

    vu_u32 last_anim_ms = (vu_u32)(unsigned long)vibe_clock_ms();
    vu_u32 last_auto_ms = last_anim_ms;
    int dirty = 1;

    while (!want_quit) {
        /* 1. Drain keyboard input */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { want_quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (want_quit) break;
        }
        if (want_quit) break;

        vu_u32 now = (vu_u32)(unsigned long)vibe_clock_ms();

        /* 2. Live Solitaire timer, Auto-Finish cascade & Victory confetti */
        if (cur_tab == TAB_SOLITAIRE) {
            if (sol_started && !sol.won) {
                int sec = (int)((now - sol_start_ms) / 1000u);
                if (sec != sol_elapsed_s) {
                    sol_elapsed_s = sec;
                    dirty = 1;
                }
            }
            if (sol_auto_finishing && !sol.won && (now - last_auto_ms >= 65u)) {
                last_auto_ms = now;
                if (!sol_auto_foundation_step(0)) sol_auto_finishing = 0;
                dirty = 1;
            }
            if (sol.won && (now - last_anim_ms >= 55u)) {
                last_anim_ms = now;
                ++anim_tick;
                dirty = 1;
            }
        } else {
            /* 3. Paced Blackjack dealer turn */
            if (bj.phase == BJ_DEALER_TURN && (now - bj_dealer_ms >= 360u)) {
                if (bj_step_dealer()) dirty = 1;
            }
        }

        /* 4. Poll discrete mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        int clicked = (clk > 0);
        int mx = 0, my = 0;
        if (clicked) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 5. Render & present */
        if (dirty) {
            int state_changed = draw_chrome_and_table(clicked, mx, my);
            if (want_quit) break;
            if (state_changed || want_export_bmp) {
                /* Re-render once cleanly so zero 1-frame lag after interaction */
                draw_chrome_and_table(0, 0, 0);
            }
            if (want_export_bmp) {
                want_export_bmp = 0;
                export_table_bmp_interactive();
                draw_chrome_and_table(0, 0, 0);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(16);
    }

    if (stats_dirty) {
        stats_save_disk((char *)0, 0);
    }
    return 0;
}
