/* VibeNotes -- Graphical Kanban Board & Color-Coded Sticky-Note Studio
 * Native x86-64 ELF64 freestanding C99 graphical application (640x360) for VibeOS.
 *
 * Features:
 *   - 3-Column Kanban Board (TO DO, IN PROGRESS, DONE) holding up to 18 sticky
 *     notes (6 per column), each with a color accent bar (Cyan, Amber, Violet,
 *     Emerald, Rose), Priority pill (HIGH, MED, LOW), title, and note subtitle.
 *   - Preloaded "VibeOS Release Sprint" workspace so Frame 1 looks crisp & full.
 *   - Interactive Mouse + Keyboard controls:
 *       * Click cards or use WASD to select
 *       * Move across columns: [ / ] or < / > buttons (and inline card arrows)
 *       * Reorder Up / Down: k / j, - / =, or Up / Dn toolbar buttons
 *       * Cycle Priority (p), Cycle Color (c) or click direct color swatches
 *       * Add Card (+ / n -> inline typing + Enter), Edit Card (Enter / Edit)
 *       * Delete Card (x / Backspace / Del), Filter by Priority (f / 1-4 / pills)
 *       * Live Completion Progress Bar (X/Y Done) in the studio top bar
 *   - Real VibeFS File I/O:
 *       * Save board to /home/user/kanban.txt (Ctrl+S or Save button)
 *       * Load board from /home/user/kanban.txt (o or Load button)
 *       * Export 24-bit BMP snapshot to /home/user/vibenotes.bmp (e or BMP)
 *   - CLI modes: --help, --self-test, or optional <board.txt> path to open.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants & Limits
 * ========================================================================= */

#define VN_COLS          3
#define VN_MAX_PER_COL   6
#define VN_MAX_CARDS     (VN_COLS * VN_MAX_PER_COL)
#define VN_PRIO_COUNT    3
#define VN_COLOR_COUNT   5
#define VN_FILTER_COUNT  4

#define VN_TITLE_MAX     28
#define VN_NOTE_MAX      40
#define VN_BOARD_MAX     32
#define VN_PATH_MAX      128
#define VN_STATUS_MAX    96
#define VN_SER_CAP       4096

/* Layout geometry (640x360) */
#define TOPBAR_H         24
#define TOOLBAR_Y        24
#define TOOLBAR_H        25
#define BOARD_Y          53
#define BOARD_H          285
#define COL_W            202
#define COL_GAP          9
#define COL_X0           8
#define COL_HDR_H        20
#define CARD_PAD_X       5
#define CARD_W           192
#define CARD_H           40
#define CARD_STEP_Y      43
#define CARD_Y0          77

/* Modal geometry */
#define MODAL_X          76
#define MODAL_Y          96
#define MODAL_W          488
#define MODAL_H          166

/* Palette accents */
#define COL_CYAN         0x38bdf8u
#define COL_AMBER        0xf59e0bu
#define COL_VIOLET       0xa855f7u
#define COL_EMERALD      0x10b981u
#define COL_ROSE         0xf43f5eu

enum VnCol {
    COL_TODO = 0,
    COL_PROG = 1,
    COL_DONE = 2
};

enum VnPrio {
    PRIO_LOW  = 0,
    PRIO_MED  = 1,
    PRIO_HIGH = 2
};

enum VnFilter {
    FLT_ALL  = 0,
    FLT_HIGH = 1,
    FLT_MED  = 2,
    FLT_LOW  = 3
};

enum VnEditMode {
    EDIT_NONE = 0,
    EDIT_ADD  = 1,
    EDIT_CARD = 2
};

enum VnEditField {
    FIELD_TITLE = 0,
    FIELD_NOTE  = 1
};

typedef struct {
    char title[VN_TITLE_MAX];
    char note[VN_NOTE_MAX];
    int prio;   /* 0=LOW, 1=MED, 2=HIGH */
    int color;  /* 0..4 */
} VnCard;

typedef struct {
    char name[VN_BOARD_MAX];
    VnCard cards[VN_COLS][VN_MAX_PER_COL];
    int count[VN_COLS];
} VnBoard;

typedef struct {
    VnBoard board;
    int sel_col;
    int sel_row;         /* -1 if selected column has no visible card */
    int filter;          /* FLT_ALL..FLT_LOW */
    int edit_mode;       /* EDIT_NONE / EDIT_ADD / EDIT_CARD */
    int edit_field;      /* FIELD_TITLE / FIELD_NOTE */
    int edit_col;        /* target column in editor */
    int edit_orig_col;   /* original column when EDIT_CARD */
    int edit_orig_row;   /* original row when EDIT_CARD */
    VnCard draft;        /* card being created or edited */
    int cursor_on;       /* blinking cursor phase */
    char last_save_path[VN_PATH_MAX];
    char status[VN_STATUS_MAX];
} VnApp;

static const char *const COL_NAMES[VN_COLS] = {
    "TO DO", "IN PROGRESS", "DONE"
};

static const char *const COL_SHORT[VN_COLS] = {
    "TO DO", "PROG", "DONE"
};

static const unsigned COL_ACCENTS[VN_COLS] = {
    COL_CYAN, COL_AMBER, 0x22c55eu
};

static const char *const PRIO_NAMES[VN_PRIO_COUNT] = {
    "LOW", "MED", "HIGH"
};

static const unsigned PRIO_COLORS[VN_PRIO_COUNT] = {
    COL_EMERALD, COL_AMBER, COL_ROSE
};

static const char *const COLOR_NAMES[VN_COLOR_COUNT] = {
    "Cyan", "Amber", "Violet", "Emerald", "Rose"
};

static const unsigned NOTE_COLORS[VN_COLOR_COUNT] = {
    COL_CYAN, COL_AMBER, COL_VIOLET, COL_EMERALD, COL_ROSE
};

static const char *const FILTER_NAMES[VN_FILTER_COUNT] = {
    "ALL", "HIGH", "MED", "LOW"
};

/* Static scratch buffers (keep BSS compact and avoid stack bloat) */
static char g_ser_buf[VN_SER_CAP];
static VnBoard g_tmp_board;

/* =========================================================================
 * Bounded String Helpers
 * ========================================================================= */

static void vn_sb_str(char *dst, int *pos, int cap, const char *s) {
    if (!dst || !pos || !s || cap <= 0) return;
    while (*s && *pos < cap - 1) {
        dst[(*pos)++] = *s++;
    }
    dst[*pos] = 0;
}

static void vn_sb_char(char *dst, int *pos, int cap, char c) {
    if (!dst || !pos || cap <= 0) return;
    if (*pos < cap - 1) {
        dst[(*pos)++] = c;
        dst[*pos] = 0;
    }
}

static void vn_sb_int(char *dst, int *pos, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    vn_sb_str(dst, pos, cap, num);
}

static void vn_set_status(VnApp *st, const char *msg) {
    ag_scpy(st->status, msg, VN_STATUS_MAX);
}

static void vn_set_status2(VnApp *st, const char *a, const char *b) {
    int p = 0;
    st->status[0] = 0;
    vn_sb_str(st->status, &p, VN_STATUS_MAX, a);
    vn_sb_str(st->status, &p, VN_STATUS_MAX, b);
}

static void vn_sanitize_copy(char *dst, const char *src, int cap) {
    if (cap <= 0) return;
    int i = 0;
    while (src && src[i] && i < cap - 1) {
        unsigned char ch = (unsigned char)src[i];
        if (ch < 32 || ch > 126) ch = ' ';
        else if (ch == '|') ch = '/';
        dst[i] = (char)ch;
        ++i;
    }
    dst[i] = 0;
}

static void vn_make_rev_path(char *out, int cap, const char *base,
                             const char *ext, int rev) {
    int p = 0;
    out[0] = 0;
    vn_sb_str(out, &p, cap, base);
    if (rev > 1) {
        vn_sb_char(out, &p, cap, '-');
        vn_sb_int(out, &p, cap, rev);
    }
    vn_sb_str(out, &p, cap, ext);
}

/* =========================================================================
 * Board Model & Operations
 * ========================================================================= */

static void vn_card_init(VnCard *c, const char *title, const char *note,
                         int prio, int color) {
    vu_memset(c, 0, sizeof(*c));
    vn_sanitize_copy(c->title, title, VN_TITLE_MAX);
    vn_sanitize_copy(c->note, note, VN_NOTE_MAX);
    c->prio = ag_clamp(prio, 0, VN_PRIO_COUNT - 1);
    c->color = ag_clamp(color, 0, VN_COLOR_COUNT - 1);
}

static int vn_board_total(const VnBoard *b) {
    return b->count[0] + b->count[1] + b->count[2];
}

static int vn_card_matches_filter(const VnCard *c, int filter) {
    if (filter == FLT_ALL) return 1;
    if (filter == FLT_HIGH) return c->prio == PRIO_HIGH;
    if (filter == FLT_MED) return c->prio == PRIO_MED;
    if (filter == FLT_LOW) return c->prio == PRIO_LOW;
    return 1;
}

static int vn_default_prio_for_filter(int filter) {
    if (filter == FLT_HIGH) return PRIO_HIGH;
    if (filter == FLT_LOW) return PRIO_LOW;
    return PRIO_MED;
}

static int vn_board_add_card(VnBoard *b, int col, const char *title,
                             const char *note, int prio, int color) {
    if (col < 0 || col >= VN_COLS) return -1;
    if (b->count[col] >= VN_MAX_PER_COL) return -1;
    int row = b->count[col];
    vn_card_init(&b->cards[col][row], title, note, prio, color);
    b->count[col] = row + 1;
    return row;
}

static int vn_board_delete_card(VnBoard *b, int col, int row) {
    if (col < 0 || col >= VN_COLS) return 0;
    if (row < 0 || row >= b->count[col]) return 0;
    for (int i = row; i < b->count[col] - 1; ++i) {
        vu_memcpy(&b->cards[col][i], &b->cards[col][i + 1], sizeof(VnCard));
    }
    b->count[col]--;
    vu_memset(&b->cards[col][b->count[col]], 0, sizeof(VnCard));
    return 1;
}

static int vn_board_move_card(VnBoard *b, int src_col, int src_row, int dst_col,
                              int *out_row) {
    if (src_col < 0 || src_col >= VN_COLS || dst_col < 0 || dst_col >= VN_COLS)
        return 0;
    if (src_col == dst_col) return 0;
    if (src_row < 0 || src_row >= b->count[src_col]) return 0;
    if (b->count[dst_col] >= VN_MAX_PER_COL) return 0;

    VnCard moved;
    vu_memcpy(&moved, &b->cards[src_col][src_row], sizeof(VnCard));
    vn_board_delete_card(b, src_col, src_row);

    int dst_row = b->count[dst_col];
    vu_memcpy(&b->cards[dst_col][dst_row], &moved, sizeof(VnCard));
    b->count[dst_col] = dst_row + 1;
    if (out_row) *out_row = dst_row;
    return 1;
}

static int vn_board_swap_rows(VnBoard *b, int col, int r0, int r1) {
    if (col < 0 || col >= VN_COLS) return 0;
    if (r0 < 0 || r0 >= b->count[col] || r1 < 0 || r1 >= b->count[col]) return 0;
    if (r0 == r1) return 0;
    VnCard tmp;
    vu_memcpy(&tmp, &b->cards[col][r0], sizeof(VnCard));
    vu_memcpy(&b->cards[col][r0], &b->cards[col][r1], sizeof(VnCard));
    vu_memcpy(&b->cards[col][r1], &tmp, sizeof(VnCard));
    return 1;
}

static void vn_load_starter_board(VnBoard *b) {
    vu_memset(b, 0, sizeof(*b));
    ag_scpy(b->name, "VibeOS Release Sprint", VN_BOARD_MAX);

    /* Column 0: TO DO (4 cards) */
    vn_board_add_card(b, COL_TODO, "AC97 Mixer EQ",
                      "3-band tone + bus meters", PRIO_MED, 2);
    vn_board_add_card(b, COL_TODO, "NVMe Read Cache",
                      "LRU block prefetch queue", PRIO_HIGH, 4);
    vn_board_add_card(b, COL_TODO, "Font Hinting",
                      "Crisp 5x7 & Retina kerning", PRIO_LOW, 0);
    vn_board_add_card(b, COL_TODO, "Release Notes",
                      "Changelog & demo captures", PRIO_LOW, 1);

    /* Column 1: IN PROGRESS (3 cards) */
    vn_board_add_card(b, COL_PROG, "ELF64 ASLR Map",
                      "Guard pages + heap bounds", PRIO_HIGH, 1);
    vn_board_add_card(b, COL_PROG, "VibeNotes App",
                      "Kanban board + BMP export", PRIO_HIGH, 0);
    vn_board_add_card(b, COL_PROG, "TCP Windowing",
                      "SACK retransmit tuning", PRIO_MED, 2);

    /* Column 2: DONE (4 cards) */
    vn_board_add_card(b, COL_DONE, "640x360 Blitter",
                      "Double-buffered AG canvas", PRIO_HIGH, 3);
    vn_board_add_card(b, COL_DONE, "VibeFS Sandbox",
                      "Safe /home/user file I/O", PRIO_MED, 0);
    vn_board_add_card(b, COL_DONE, "Nano Wallpapers",
                      "VWP1 RGB565 theme loader", PRIO_LOW, 4);
    vn_board_add_card(b, COL_DONE, "SMP Idle Yield",
                      "16ms frame pacing loop", PRIO_MED, 3);
}

/* Selection Helpers (filter-aware) */

static int vn_col_visible_rows(const VnApp *st, int col, int rows[VN_MAX_PER_COL]) {
    int n = 0;
    if (col < 0 || col >= VN_COLS) return 0;
    for (int r = 0; r < st->board.count[col]; ++r) {
        if (vn_card_matches_filter(&st->board.cards[col][r], st->filter)) {
            rows[n++] = r;
        }
    }
    return n;
}

static VnCard *vn_selected_card(VnApp *st) {
    if (st->sel_col < 0 || st->sel_col >= VN_COLS) return (VnCard *)0;
    if (st->sel_row < 0 || st->sel_row >= st->board.count[st->sel_col])
        return (VnCard *)0;
    VnCard *c = &st->board.cards[st->sel_col][st->sel_row];
    if (!vn_card_matches_filter(c, st->filter)) return (VnCard *)0;
    return c;
}

static void vn_fix_selection(VnApp *st) {
    st->sel_col = ag_clamp(st->sel_col, 0, VN_COLS - 1);
    int rows[VN_MAX_PER_COL];
    int n = vn_col_visible_rows(st, st->sel_col, rows);
    if (n == 0) {
        st->sel_row = -1;
        return;
    }
    for (int i = 0; i < n; ++i) {
        if (rows[i] == st->sel_row) return;
    }
    if (st->sel_row < 0) {
        st->sel_row = rows[0];
        return;
    }
    /* Pick nearest visible row */
    int best = rows[0];
    int best_d = ag_abs(rows[0] - st->sel_row);
    for (int i = 1; i < n; ++i) {
        int d = ag_abs(rows[i] - st->sel_row);
        if (d < best_d) { best_d = d; best = rows[i]; }
    }
    st->sel_row = best;
}

static void vn_select_any_visible(VnApp *st) {
    vn_fix_selection(st);
    if (st->sel_row >= 0) return;
    for (int c = 0; c < VN_COLS; ++c) {
        int rows[VN_MAX_PER_COL];
        int n = vn_col_visible_rows(st, c, rows);
        if (n > 0) {
            st->sel_col = c;
            st->sel_row = rows[0];
            return;
        }
    }
}

static void vn_nav_vertical(VnApp *st, int dir) {
    int rows[VN_MAX_PER_COL];
    int n = vn_col_visible_rows(st, st->sel_col, rows);
    if (n <= 0) { st->sel_row = -1; return; }
    int vis = 0;
    for (int i = 0; i < n; ++i) {
        if (rows[i] == st->sel_row) { vis = i; break; }
    }
    vis = ag_clamp(vis + dir, 0, n - 1);
    st->sel_row = rows[vis];
}

static void vn_nav_horizontal(VnApp *st, int dir) {
    int rows[VN_MAX_PER_COL];
    int old_n = vn_col_visible_rows(st, st->sel_col, rows);
    int old_vis = 0;
    for (int i = 0; i < old_n; ++i) {
        if (rows[i] == st->sel_row) { old_vis = i; break; }
    }
    int nc = ag_clamp(st->sel_col + dir, 0, VN_COLS - 1);
    st->sel_col = nc;
    int new_n = vn_col_visible_rows(st, nc, rows);
    if (new_n <= 0) {
        st->sel_row = -1;
    } else {
        if (old_vis >= new_n) old_vis = new_n - 1;
        st->sel_row = rows[old_vis];
    }
}

/* =========================================================================
 * Serialization & VibeFS File I/O (/home/user/kanban.txt)
 * ========================================================================= */

static int vn_serialize_board(const VnBoard *b, char *out, int cap) {
    int p = 0;
    if (!b || !out || cap < 64) return -1;
    out[0] = 0;

    vn_sb_str(out, &p, cap, "VIBENOTES 1\n");
    vn_sb_str(out, &p, cap, "BOARD ");
    char clean_name[VN_BOARD_MAX];
    vn_sanitize_copy(clean_name, b->name[0] ? b->name : "VibeOS Release Sprint",
                     VN_BOARD_MAX);
    vn_sb_str(out, &p, cap, clean_name);
    vn_sb_char(out, &p, cap, '\n');

    for (int c = 0; c < VN_COLS; ++c) {
        for (int r = 0; r < b->count[c]; ++r) {
            const VnCard *card = &b->cards[c][r];
            char ct[VN_TITLE_MAX], cn[VN_NOTE_MAX];
            vn_sanitize_copy(ct, card->title, VN_TITLE_MAX);
            vn_sanitize_copy(cn, card->note, VN_NOTE_MAX);
            vn_sb_str(out, &p, cap, "CARD|");
            vn_sb_int(out, &p, cap, c);
            vn_sb_char(out, &p, cap, '|');
            vn_sb_int(out, &p, cap, ag_clamp(card->prio, 0, VN_PRIO_COUNT - 1));
            vn_sb_char(out, &p, cap, '|');
            vn_sb_int(out, &p, cap, ag_clamp(card->color, 0, VN_COLOR_COUNT - 1));
            vn_sb_char(out, &p, cap, '|');
            vn_sb_str(out, &p, cap, ct);
            vn_sb_char(out, &p, cap, '|');
            vn_sb_str(out, &p, cap, cn);
            vn_sb_char(out, &p, cap, '\n');
            if (p >= cap - 1) return -1;
        }
    }
    return p;
}

static int vn_parse_small_int(const char *s, int len, int *out) {
    if (!s || len <= 0 || len > 4) return 0;
    int v = 0;
    for (int i = 0; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 1;
}

static int vn_deserialize_board(const char *buf, int len, VnBoard *out) {
    if (!buf || len <= 0 || !out) return -1;
    vu_memset(out, 0, sizeof(*out));
    ag_scpy(out->name, "VibeOS Release Sprint", VN_BOARD_MAX);

    int pos = 0;
    int saw_header = 0;

    while (pos < len) {
        int line_start = pos;
        while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') ++pos;
        int line_len = pos - line_start;
        while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) ++pos;

        if (line_len <= 0) continue;
        const char *line = buf + line_start;
        if (line[0] == '#') continue;

        if (!saw_header) {
            if (line_len >= 11 && vu_strncmp(line, "VIBENOTES 1", 11) == 0) {
                saw_header = 1;
                continue;
            }
            return -1;
        }

        if (line_len > 6 && vu_strncmp(line, "BOARD ", 6) == 0) {
            char tmp[VN_BOARD_MAX];
            int n = line_len - 6;
            if (n > VN_BOARD_MAX - 1) n = VN_BOARD_MAX - 1;
            for (int i = 0; i < n; ++i) tmp[i] = line[6 + i];
            tmp[n] = 0;
            vn_sanitize_copy(out->name, tmp, VN_BOARD_MAX);
            continue;
        }

        if (line_len > 5 && vu_strncmp(line, "CARD|", 5) == 0) {
            /* Parse CARD|<col>|<prio>|<color>|<title>|<note> */
            const char *f_start[5];
            int f_len[5];
            int cur = 5;
            int field = 0;
            while (field < 4 && cur <= line_len) {
                f_start[field] = line + cur;
                int s = cur;
                while (cur < line_len && line[cur] != '|') ++cur;
                f_len[field] = cur - s;
                if (cur < line_len && line[cur] == '|') ++cur;
                ++field;
            }
            if (field < 4) continue;
            f_start[4] = line + cur;
            f_len[4] = (cur <= line_len) ? (line_len - cur) : 0;

            int col = 0, prio = 0, color = 0;
            if (!vn_parse_small_int(f_start[0], f_len[0], &col)) continue;
            if (!vn_parse_small_int(f_start[1], f_len[1], &prio)) continue;
            if (!vn_parse_small_int(f_start[2], f_len[2], &color)) continue;
            if (col < 0 || col >= VN_COLS) continue;
            if (out->count[col] >= VN_MAX_PER_COL) continue;

            char title[VN_TITLE_MAX];
            char note[VN_NOTE_MAX];
            int tl = f_len[3] < VN_TITLE_MAX - 1 ? f_len[3] : VN_TITLE_MAX - 1;
            int nl = f_len[4] < VN_NOTE_MAX - 1 ? f_len[4] : VN_NOTE_MAX - 1;
            for (int i = 0; i < tl; ++i) title[i] = f_start[3][i];
            title[tl] = 0;
            for (int i = 0; i < nl; ++i) note[i] = f_start[4][i];
            note[nl] = 0;

            vn_board_add_card(out, col, title, note, prio, color);
        }
    }

    return saw_header ? vn_board_total(out) : -1;
}

static long vn_load_board_file(const char *path, VnBoard *out) {
    long n = vibe_read_file(path, g_ser_buf, VN_SER_CAP - 1u);
    if (n < 0) return n;
    g_ser_buf[n] = 0;
    int rc = vn_deserialize_board(g_ser_buf, (int)n, out);
    return rc < 0 ? -VIBE_EINVAL : (long)rc;
}

static void vn_action_save_board(VnApp *st) {
    int len = vn_serialize_board(&st->board, g_ser_buf, VN_SER_CAP);
    if (len <= 0) {
        vn_set_status(st, "Save failed: serialization error");
        return;
    }

    char path[VN_PATH_MAX];
    long rc = -VIBE_EEXIST;
    for (int rev = 1; rev <= 99; ++rev) {
        vn_make_rev_path(path, VN_PATH_MAX, "/home/user/kanban", ".txt", rev);
        rc = vibe_save_file(path, g_ser_buf, (unsigned)len);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }

    if (rc >= 0) {
        ag_scpy(st->last_save_path, path, VN_PATH_MAX);
        vn_set_status2(st, "Saved ", path);
    } else {
        int p = 0;
        st->status[0] = 0;
        vn_sb_str(st->status, &p, VN_STATUS_MAX, "Save failed (err ");
        vn_sb_int(st->status, &p, VN_STATUS_MAX, -rc);
        vn_sb_char(st->status, &p, VN_STATUS_MAX, ')');
    }
}

static void vn_action_load_board(VnApp *st) {
    const char *path = st->last_save_path[0] ? st->last_save_path
                                             : "/home/user/kanban.txt";
    long rc = vn_load_board_file(path, &g_tmp_board);
    if (rc < 0 && st->last_save_path[0]) {
        path = "/home/user/kanban.txt";
        rc = vn_load_board_file(path, &g_tmp_board);
    }
    if (rc >= 0) {
        vu_memcpy(&st->board, &g_tmp_board, sizeof(VnBoard));
        st->filter = FLT_ALL;
        st->edit_mode = EDIT_NONE;
        st->sel_col = 0;
        st->sel_row = 0;
        vn_select_any_visible(st);
        vn_set_status2(st, "Loaded ", path);
    } else {
        vn_set_status2(st, "Load failed: ", path);
    }
}

/* =========================================================================
 * Interactive Actions
 * ========================================================================= */

static void vn_action_move_horiz(VnApp *st, int dir) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_set_status(st, "No card selected to move");
        return;
    }
    int dst_col = st->sel_col + dir;
    if (dst_col < 0 || dst_col >= VN_COLS) {
        vn_set_status(st, dir < 0 ? "Already in TO DO column"
                                  : "Already in DONE column");
        return;
    }
    if (st->board.count[dst_col] >= VN_MAX_PER_COL) {
        vn_set_status2(st, COL_NAMES[dst_col], " is full (6/6 cards)");
        return;
    }
    char saved_title[VN_TITLE_MAX];
    ag_scpy(saved_title, c->title, VN_TITLE_MAX);
    int new_row = 0;
    if (vn_board_move_card(&st->board, st->sel_col, st->sel_row, dst_col, &new_row)) {
        st->sel_col = dst_col;
        st->sel_row = new_row;
        int p = 0;
        st->status[0] = 0;
        vn_sb_str(st->status, &p, VN_STATUS_MAX, "Moved '");
        vn_sb_str(st->status, &p, VN_STATUS_MAX, saved_title);
        vn_sb_str(st->status, &p, VN_STATUS_MAX, "' -> ");
        vn_sb_str(st->status, &p, VN_STATUS_MAX, COL_NAMES[dst_col]);
    }
}

static void vn_action_reorder_vert(VnApp *st, int dir) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_set_status(st, "No card selected to reorder");
        return;
    }
    int rows[VN_MAX_PER_COL];
    int n = vn_col_visible_rows(st, st->sel_col, rows);
    int vis = -1;
    for (int i = 0; i < n; ++i) {
        if (rows[i] == st->sel_row) { vis = i; break; }
    }
    if (vis < 0) return;
    int target_vis = vis + dir;
    if (target_vis < 0 || target_vis >= n) {
        vn_set_status(st, dir < 0 ? "Card already at top of column"
                                  : "Card already at bottom of column");
        return;
    }
    int r0 = rows[vis];
    int r1 = rows[target_vis];
    if (vn_board_swap_rows(&st->board, st->sel_col, r0, r1)) {
        st->sel_row = r1;
        vn_set_status(st, dir < 0 ? "Reordered card up" : "Reordered card down");
    }
}

static void vn_action_cycle_prio(VnApp *st) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_set_status(st, "Select a card to change priority");
        return;
    }
    c->prio = (c->prio + 1) % VN_PRIO_COUNT;
    int p = 0;
    st->status[0] = 0;
    vn_sb_str(st->status, &p, VN_STATUS_MAX, "Priority -> ");
    vn_sb_str(st->status, &p, VN_STATUS_MAX, PRIO_NAMES[c->prio]);
    vn_sb_str(st->status, &p, VN_STATUS_MAX, " (");
    vn_sb_str(st->status, &p, VN_STATUS_MAX, c->title);
    vn_sb_char(st->status, &p, VN_STATUS_MAX, ')');
    /* If active filter now hides this card, keep selection sane */
    vn_fix_selection(st);
}

static void vn_action_set_color(VnApp *st, int color) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_set_status(st, "Select a card to change color");
        return;
    }
    c->color = ag_clamp(color, 0, VN_COLOR_COUNT - 1);
    vn_set_status2(st, "Sticky color -> ", COLOR_NAMES[c->color]);
}

static void vn_action_cycle_color(VnApp *st) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_set_status(st, "Select a card to change color");
        return;
    }
    vn_action_set_color(st, (c->color + 1) % VN_COLOR_COUNT);
}

static void vn_action_delete_card(VnApp *st) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_set_status(st, "No card selected to delete");
        return;
    }
    char name[VN_TITLE_MAX];
    ag_scpy(name, c->title, VN_TITLE_MAX);
    if (vn_board_delete_card(&st->board, st->sel_col, st->sel_row)) {
        vn_fix_selection(st);
        vn_set_status2(st, "Deleted: ", name);
    }
}

static void vn_action_set_filter(VnApp *st, int flt) {
    st->filter = ag_clamp(flt, 0, VN_FILTER_COUNT - 1);
    vn_select_any_visible(st);
    vn_set_status2(st, "Priority filter: ", FILTER_NAMES[st->filter]);
}

static void vn_begin_add_card(VnApp *st, int col, int allow_fallback) {
    col = ag_clamp(col, 0, VN_COLS - 1);
    if (st->board.count[col] >= VN_MAX_PER_COL) {
        if (allow_fallback) {
            int found = -1;
            for (int c = 0; c < VN_COLS; ++c) {
                if (st->board.count[c] < VN_MAX_PER_COL) { found = c; break; }
            }
            if (found < 0) {
                vn_set_status(st, "Board is full (18/18 cards max)");
                return;
            }
            col = found;
        } else {
            vn_set_status2(st, COL_NAMES[col], " column is full (max 6)");
            return;
        }
    }
    st->sel_col = col;
    st->edit_mode = EDIT_ADD;
    st->edit_field = FIELD_TITLE;
    st->edit_col = col;
    st->edit_orig_col = col;
    st->edit_orig_row = -1;
    int next_color = (vn_board_total(&st->board) + col) % VN_COLOR_COUNT;
    vn_card_init(&st->draft, "", "", vn_default_prio_for_filter(st->filter),
                 next_color);
    st->cursor_on = 1;
    vn_set_status2(st, "New card in ", COL_NAMES[col]);
}

static void vn_begin_edit_card(VnApp *st) {
    VnCard *c = vn_selected_card(st);
    if (!c) {
        vn_begin_add_card(st, st->sel_col, 1);
        return;
    }
    st->edit_mode = EDIT_CARD;
    st->edit_field = FIELD_TITLE;
    st->edit_col = st->sel_col;
    st->edit_orig_col = st->sel_col;
    st->edit_orig_row = st->sel_row;
    vu_memcpy(&st->draft, c, sizeof(VnCard));
    st->cursor_on = 1;
    vn_set_status2(st, "Editing: ", c->title);
}

static void vn_commit_edit(VnApp *st) {
    if (st->edit_mode == EDIT_NONE) return;

    /* Provide crisp default title if user hit Enter immediately */
    if (!st->draft.title[0]) {
        ag_scpy(st->draft.title, "New Sticky Note", VN_TITLE_MAX);
    }

    if (st->edit_mode == EDIT_ADD) {
        int col = ag_clamp(st->edit_col, 0, VN_COLS - 1);
        int row = vn_board_add_card(&st->board, col, st->draft.title,
                                    st->draft.note, st->draft.prio,
                                    st->draft.color);
        if (row >= 0) {
            st->sel_col = col;
            st->sel_row = row;
            if (!vn_card_matches_filter(&st->board.cards[col][row], st->filter)) {
                st->filter = FLT_ALL;
            }
            vn_set_status2(st, "Added card: ", st->draft.title);
        } else {
            vn_set_status2(st, COL_NAMES[col], " is full (max 6)");
        }
    } else if (st->edit_mode == EDIT_CARD) {
        int oc = st->edit_orig_col;
        int orow = st->edit_orig_row;
        int nc = ag_clamp(st->edit_col, 0, VN_COLS - 1);
        if (oc >= 0 && oc < VN_COLS && orow >= 0 && orow < st->board.count[oc]) {
            vn_card_init(&st->board.cards[oc][orow], st->draft.title,
                         st->draft.note, st->draft.prio, st->draft.color);
            if (nc != oc && st->board.count[nc] < VN_MAX_PER_COL) {
                int moved_row = 0;
                vn_board_move_card(&st->board, oc, orow, nc, &moved_row);
                st->sel_col = nc;
                st->sel_row = moved_row;
            } else {
                st->sel_col = oc;
                st->sel_row = orow;
            }
            vn_fix_selection(st);
            vn_set_status2(st, "Updated: ", st->draft.title);
        }
    }
    st->edit_mode = EDIT_NONE;
}

static void vn_cancel_edit(VnApp *st) {
    st->edit_mode = EDIT_NONE;
    vn_set_status(st, "Edit cancelled");
}

static void vn_edit_type_char(VnApp *st, char ch) {
    char *buf = (st->edit_field == FIELD_TITLE) ? st->draft.title : st->draft.note;
    int cap = (st->edit_field == FIELD_TITLE) ? VN_TITLE_MAX : VN_NOTE_MAX;
    int len = ag_slen(buf);
    if (ch == '\b' || (unsigned char)ch == 127u) {
        if (len > 0) buf[len - 1] = 0;
        return;
    }
    if ((unsigned char)ch < 32u || (unsigned char)ch > 126u) return;
    if (ch == '|') ch = '/';
    if (len < cap - 1) {
        buf[len] = ch;
        buf[len + 1] = 0;
    }
}

/* =========================================================================
 * Custom Crisp Rendering Helpers
 * ========================================================================= */

static void draw_shadow_text(int x, int y, const char *s, unsigned rgb) {
    ag_text(x + 1, y + 1, s, 0x070a10u);
    ag_text(x, y, s, rgb);
}

static void draw_check_icon(int x, int y, unsigned rgb) {
    /* 7x6 crisp pixel checkmark */
    ag_px(x + 0, y + 3, rgb);
    ag_px(x + 1, y + 4, rgb);
    ag_px(x + 2, y + 5, rgb);
    ag_px(x + 2, y + 4, rgb);
    ag_px(x + 3, y + 3, rgb);
    ag_px(x + 4, y + 2, rgb);
    ag_px(x + 5, y + 1, rgb);
    ag_px(x + 6, y + 0, rgb);
}

static void draw_board_backdrop(void) {
    ag_clear(AG_BG);
    /* Subtle dark studio dot grid in workspace */
    for (int y = BOARD_Y + 6; y < BOARD_Y + BOARD_H - 4; y += 16) {
        for (int x = 14; x < AG_W - 10; x += 16) {
            ag_px(x, y, 0x1a2234u);
        }
    }
}

static void draw_progress_bar(int x, int y, int w, int h, int done, int total) {
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    int inner_w = w - 2;
    int fill_w = (total > 0) ? (done * inner_w) / total : 0;
    fill_w = ag_clamp(fill_w, 0, inner_w);
    if (fill_w > 0) {
        ag_grad_h(x + 1, y + 1, fill_w, h - 2, COL_EMERALD, COL_CYAN);
        ag_rect(x + 1, y + 1, fill_w, 2, ag_blend(COL_CYAN, 0xffffffu, 90));
    }
    int pct = (total > 0) ? (done * 100) / total : 0;
    char label[32];
    int p = 0;
    label[0] = 0;
    vn_sb_int(label, &p, (int)sizeof(label), done);
    vn_sb_char(label, &p, (int)sizeof(label), '/');
    vn_sb_int(label, &p, (int)sizeof(label), total);
    vn_sb_str(label, &p, (int)sizeof(label), " Done (");
    vn_sb_int(label, &p, (int)sizeof(label), pct);
    vn_sb_str(label, &p, (int)sizeof(label), "%)");

    int lw = ag_slen(label) * 6;
    int tx = x + (w - lw) / 2;
    int ty = y + (h - 7) / 2;
    draw_shadow_text(tx, ty, label, 0xffffffu);
}

/* Forward declaration for BMP export */
static int render_studio(VnApp *st, int clicked, int mx, int my, int *quit);

static void vn_action_export_bmp(VnApp *st) {
    int dummy_quit = 0;
    int saved_edit = st->edit_mode;
    st->edit_mode = EDIT_NONE;
    render_studio(st, 0, 0, 0, &dummy_quit);
    st->edit_mode = saved_edit;

    char path[VN_PATH_MAX];
    long rc = -VIBE_EEXIST;
    for (int rev = 1; rev <= 99; ++rev) {
        vn_make_rev_path(path, VN_PATH_MAX, "/home/user/vibenotes", ".bmp", rev);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }
    if (rc >= 54) {
        vn_set_status2(st, "Exported BMP: ", path);
    } else {
        int p = 0;
        st->status[0] = 0;
        vn_sb_str(st->status, &p, VN_STATUS_MAX, "BMP export failed (err ");
        vn_sb_int(st->status, &p, VN_STATUS_MAX, rc < 0 ? -rc : rc);
        vn_sb_char(st->status, &p, VN_STATUS_MAX, ')');
    }
}

/* =========================================================================
 * Sticky-Note Card Renderer
 * ========================================================================= */

static int draw_sticky_card(VnApp *st, int col, int row, int vis_idx,
                            int selected, int clicked, int mx, int my) {
    const VnCard *card = &st->board.cards[col][row];
    int col_x = COL_X0 + col * (COL_W + COL_GAP);
    int cx = col_x + CARD_PAD_X;
    int cy = CARD_Y0 + vis_idx * CARD_STEP_Y;
    unsigned accent = NOTE_COLORS[ag_clamp(card->color, 0, VN_COLOR_COUNT - 1)];
    unsigned prio_c = PRIO_COLORS[ag_clamp(card->prio, 0, VN_PRIO_COUNT - 1)];

    /* Soft drop shadow */
    ag_rect(cx + 2, cy + 2, CARD_W, CARD_H, 0x090d16u);

    /* Dark tinted sticky-note body */
    unsigned body_bg = ag_blend(0x1b2335u, accent, selected ? 54 : 24);
    unsigned border_c = selected ? accent : ag_blend(AG_BORDER, accent, 55);
    ag_panel(cx, cy, CARD_W, CARD_H, body_bg, border_c);

    /* Subtle top paper sheen */
    ag_rect(cx + 5, cy + 1, CARD_W - 6, 1, ag_blend(body_bg, 0xffffffu, selected ? 42 : 20));

    /* Left color accent bar */
    int bar_w = selected ? 5 : 4;
    ag_rect(cx + 1, cy + 1, bar_w, CARD_H - 2, accent);

    /* Bottom-right sticky-note dog-ear folded corner (6x6) */
    int fx = cx + CARD_W - 7;
    int fy = cy + CARD_H - 7;
    ag_tri(fx + 6, fy, fx + 6, fy + 6, fx, fy + 6, 0x131926u);
    ag_tri(fx, fy, fx + 6, fy, fx, fy + 6, ag_blend(accent, 0xffffffu, 75));
    ag_line(fx, fy + 6, fx + 6, fy, border_c);

    /* Priority pill (top-right) */
    int px = cx + 152;
    int py = cy + 4;
    int pw = 34;
    int ph = 11;
    unsigned pill_bg = ag_blend(0x111724u, prio_c, 105);
    ag_panel(px, py, pw, ph, pill_bg, prio_c);
    const char *plbl = PRIO_NAMES[ag_clamp(card->prio, 0, VN_PRIO_COUNT - 1)];
    int plw = ag_slen(plbl) * 6;
    ag_text(px + (pw - plw) / 2, py + 2, plbl, 0xffffffu);

    /* Card title (with completion check icon in DONE column) */
    int tx = cx + 10;
    int title_max = 138;
    if (col == COL_DONE) {
        draw_check_icon(tx, cy + 5, 0x22c55eu);
        tx += 10;
        title_max -= 10;
    }
    unsigned title_fg = selected ? 0xffffffu : 0xedf3ffu;
    ag_text_clip(tx, cy + 5, title_max, card->title, title_fg);

    /* Editable note subtitle */
    unsigned note_fg = selected ? 0xcad6ecu : 0x99aac4u;
    if (card->note[0]) {
        ag_text_clip(cx + 10, cy + 17, 176, card->note, note_fg);
    } else {
        ag_text_clip(cx + 10, cy + 17, 176, "(no note)", 0x5c6d88u);
    }

    /* Bottom meta strip: color chip + color label */
    ag_rect(cx + 10, cy + 30, 5, 5, accent);
    ag_text(cx + 18, cy + 29, COLOR_NAMES[ag_clamp(card->color, 0, VN_COLOR_COUNT - 1)],
            ag_blend(accent, 0xe8eef8u, 110));

    /* Inline mini move triggers on selected card */
    int left_btn_hit = 0;
    int right_btn_hit = 0;
    if (selected) {
        if (col > 0) {
            int bx = cx + 144, by = cy + 27, bw = 15, bh = 10;
            ag_panel(bx, by, bw, bh, AG_PANEL2, AG_BORDER2);
            ag_text(bx + 5, by + 2, "<", AG_TEXT);
            if (clicked && ag_hit(mx, my, bx, by, bw, bh)) left_btn_hit = 1;
        }
        if (col < VN_COLS - 1) {
            int bx = cx + 162, by = cy + 27, bw = 15, bh = 10;
            ag_panel(bx, by, bw, bh, AG_PANEL2, AG_BORDER2);
            ag_text(bx + 5, by + 2, ">", AG_TEXT);
            if (clicked && ag_hit(mx, my, bx, by, bw, bh)) right_btn_hit = 1;
        }
    }

    if (!clicked) return 0;

    if (left_btn_hit) {
        vn_action_move_horiz(st, -1);
        return 1;
    }
    if (right_btn_hit) {
        vn_action_move_horiz(st, 1);
        return 1;
    }
    if (ag_hit(mx, my, px, py, pw, ph)) {
        st->sel_col = col;
        st->sel_row = row;
        vn_action_cycle_prio(st);
        return 1;
    }
    if (ag_hit(mx, my, cx, cy, CARD_W, CARD_H)) {
        st->sel_col = col;
        st->sel_row = row;
        vn_set_status2(st, "Selected: ", card->title);
        return 1;
    }
    return 0;
}

/* =========================================================================
 * Inline Card Add / Edit Modal
 * ========================================================================= */

static int draw_inline_modal(VnApp *st, int clicked, int mx, int my) {
    int changed = 0;
    unsigned accent = NOTE_COLORS[ag_clamp(st->draft.color, 0, VN_COLOR_COUNT - 1)];

    /* Dim workspace behind modal */
    ag_rect_a(0, TOPBAR_H, AG_W, AG_H - TOPBAR_H - 18, 0x060910u, 155);

    /* Elevated modal card */
    ag_rect(MODAL_X + 4, MODAL_Y + 4, MODAL_W, MODAL_H, 0x05070du);
    ag_panel(MODAL_X, MODAL_Y, MODAL_W, MODAL_H, AG_PANEL, accent);
    ag_rect(MODAL_X + 1, MODAL_Y + 1, 5, MODAL_H - 2, accent);

    /* Modal header */
    ag_rect(MODAL_X + 6, MODAL_Y + 1, MODAL_W - 7, 20, 0x141b2au);
    ag_rect(MODAL_X + 6, MODAL_Y + 21, MODAL_W - 7, 1, AG_BORDER);
    const char *hdr = (st->edit_mode == EDIT_ADD) ? "ADD STICKY NOTE"
                                                  : "EDIT STICKY NOTE";
    ag_text(MODAL_X + 14, MODAL_Y + 8, hdr, 0xffffffu);

    int col_idx = ag_clamp(st->edit_col, 0, VN_COLS - 1);
    ag_panel(MODAL_X + MODAL_W - 92, MODAL_Y + 4, 82, 14, AG_WELL, COL_ACCENTS[col_idx]);
    ag_text(MODAL_X + MODAL_W - 86, MODAL_Y + 8, COL_NAMES[col_idx], COL_ACCENTS[col_idx]);

    /* Title input field */
    int tx = MODAL_X + 58, ty = MODAL_Y + 27, fw = 416, fh = 18;
    int t_act = (st->edit_field == FIELD_TITLE);
    ag_text(MODAL_X + 14, ty + 6, "TITLE", t_act ? AG_ACCENT : AG_MUTED);
    ag_panel(tx, ty, fw, fh, AG_WELL, t_act ? AG_ACCENT : AG_BORDER);
    if (st->draft.title[0]) {
        ag_text_clip(tx + 6, ty + 6, fw - 16, st->draft.title, 0xffffffu);
    } else if (!t_act) {
        ag_text(tx + 6, ty + 6, "Enter card title...", 0x556580u);
    }
    if (t_act && st->cursor_on) {
        int cx = tx + 6 + ag_slen(st->draft.title) * 6;
        if (cx < tx + fw - 6) ag_rect(cx, ty + 4, 2, 10, AG_ACCENT);
    }
    if (clicked && ag_hit(mx, my, tx, ty, fw, fh)) {
        st->edit_field = FIELD_TITLE;
        st->cursor_on = 1;
        changed = 1;
    }

    /* Note subtitle input field */
    int ny = MODAL_Y + 51;
    int n_act = (st->edit_field == FIELD_NOTE);
    ag_text(MODAL_X + 14, ny + 6, "NOTE", n_act ? AG_ACCENT : AG_MUTED);
    ag_panel(tx, ny, fw, fh, AG_WELL, n_act ? AG_ACCENT : AG_BORDER);
    if (st->draft.note[0]) {
        ag_text_clip(tx + 6, ny + 6, fw - 16, st->draft.note, 0xd4e0f5u);
    } else if (!n_act) {
        ag_text(tx + 6, ny + 6, "Optional details / subtitle...", 0x556580u);
    }
    if (n_act && st->cursor_on) {
        int cx = tx + 6 + ag_slen(st->draft.note) * 6;
        if (cx < tx + fw - 6) ag_rect(cx, ny + 4, 2, 10, AG_ACCENT);
    }
    if (clicked && ag_hit(mx, my, tx, ny, fw, fh)) {
        st->edit_field = FIELD_NOTE;
        st->cursor_on = 1;
        changed = 1;
    }

    /* Priority + Column row */
    int py = MODAL_Y + 78;
    ag_text(MODAL_X + 14, py + 5, "PRIO", AG_MUTED);
    for (int i = 0; i < VN_PRIO_COUNT; ++i) {
        int bx = tx + i * 48;
        if (ag_button(bx, py, 44, 18, PRIO_NAMES[i], st->draft.prio == i,
                      PRIO_COLORS[i], clicked, mx, my)) {
            st->draft.prio = i;
            changed = 1;
        }
    }

    ag_text(MODAL_X + 262, py + 5, "COL", AG_MUTED);
    for (int c = 0; c < VN_COLS; ++c) {
        int bx = MODAL_X + 288 + c * 64;
        int full = (st->board.count[c] >= VN_MAX_PER_COL) &&
                   !(st->edit_mode == EDIT_CARD && st->edit_orig_col == c);
        if (ag_button(bx, py, 58, 18, COL_SHORT[c], st->edit_col == c,
                      full ? AG_BORDER : COL_ACCENTS[c], clicked, mx, my)) {
            if (!full) {
                st->edit_col = c;
                changed = 1;
            }
        }
    }

    /* Color picker row */
    int cy = MODAL_Y + 104;
    ag_text(MODAL_X + 14, cy + 5, "COLOR", AG_MUTED);
    for (int i = 0; i < VN_COLOR_COUNT; ++i) {
        int bx = tx + i * 84;
        int active = (st->draft.color == i);
        unsigned bg = active ? ag_blend(AG_PANEL2, NOTE_COLORS[i], 85) : AG_PANEL2;
        ag_panel(bx, cy, 80, 18, bg, active ? NOTE_COLORS[i] : AG_BORDER);
        ag_rect(bx + 5, cy + 5, 8, 8, NOTE_COLORS[i]);
        ag_text(bx + 17, cy + 6, COLOR_NAMES[i], active ? 0xffffffu : AG_TEXT);
        if (clicked && ag_hit(mx, my, bx, cy, 80, 18)) {
            st->draft.color = i;
            changed = 1;
        }
    }

    /* Bottom modal action buttons */
    int ay = MODAL_Y + 134;
    if (ag_button(tx, ay, 146, 22, "Save Card [Enter]", 1, COL_EMERALD,
                  clicked, mx, my)) {
        vn_commit_edit(st);
        return 1;
    }
    if (ag_button(tx + 154, ay, 146, 22, "Switch Field [Tab]", 0, AG_ACCENT,
                  clicked, mx, my)) {
        st->edit_field = (st->edit_field == FIELD_TITLE) ? FIELD_NOTE : FIELD_TITLE;
        st->cursor_on = 1;
        changed = 1;
    }
    if (ag_button(tx + 308, ay, 108, 22, "Cancel", 0, COL_ROSE,
                  clicked, mx, my)) {
        vn_cancel_edit(st);
        return 1;
    }

    return changed;
}

/* =========================================================================
 * Full 640x360 Studio Renderer & Click Dispatcher
 * ========================================================================= */

static int render_studio(VnApp *st, int clicked, int mx, int my, int *quit) {
    int changed = 0;
    int board_click = (clicked && st->edit_mode == EDIT_NONE);

    draw_board_backdrop();

    /* --- 1. Top Studio Header Bar (y = 0..23) --- */
    ag_grad_h(0, 0, AG_W, TOPBAR_H, 0x141c2cu, 0x1f2a44u);
    ag_rect(0, TOPBAR_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, COL_CYAN);
    ag_text(14, 8, "VibeNotes", 0xffffffu);
    ag_text_clip(76, 8, 130, st->board.name, AG_MUTED);

    int total = vn_board_total(&st->board);
    int done = st->board.count[COL_DONE];
    draw_progress_bar(212, 4, 238, 16, done, total);

    if (ag_button(456, 3, 42, 18, "Save", 0, COL_CYAN, board_click, mx, my)) {
        vn_action_save_board(st);
        return 1;
    }
    if (ag_button(502, 3, 42, 18, "Load", 0, COL_VIOLET, board_click, mx, my)) {
        vn_action_load_board(st);
        return 1;
    }
    if (ag_button(548, 3, 38, 18, "BMP", 0, COL_AMBER, board_click, mx, my)) {
        vn_action_export_bmp(st);
        return 1;
    }
    if (ag_button(590, 3, 44, 18, "Quit", 0, COL_ROSE, clicked, mx, my)) {
        if (quit) *quit = 1;
        return 1;
    }

    /* --- 2. Filter & Card Controls Toolbar (y = 24..48) --- */
    ag_rect(0, TOOLBAR_Y, AG_W, TOOLBAR_H, 0x131926u);
    ag_rect(0, TOOLBAR_Y + TOOLBAR_H - 1, AG_W, 1, AG_BORDER);

    ag_text(8, 33, "FLT", AG_MUTED);
    static const int flt_x[VN_FILTER_COUNT] = { 30, 65, 104, 139 };
    static const int flt_w[VN_FILTER_COUNT] = { 32, 36, 32, 32 };
    static const unsigned flt_c[VN_FILTER_COUNT] = {
        COL_CYAN, COL_ROSE, COL_AMBER, COL_EMERALD
    };
    for (int f = 0; f < VN_FILTER_COUNT; ++f) {
        if (ag_button(flt_x[f], 28, flt_w[f], 17, FILTER_NAMES[f],
                      st->filter == f, flt_c[f], board_click, mx, my)) {
            vn_action_set_filter(st, f);
            return 1;
        }
    }

    ag_rect(176, 28, 1, 17, AG_BORDER);

    if (ag_button(182, 28, 40, 17, "+Add", 1, COL_EMERALD, board_click, mx, my)) {
        vn_begin_add_card(st, st->sel_col, 1);
        return 1;
    }
    if (ag_button(225, 28, 36, 17, "Edit", 0, COL_CYAN, board_click, mx, my)) {
        vn_begin_edit_card(st);
        return 1;
    }
    if (ag_button(265, 28, 20, 17, "<", 0, COL_CYAN, board_click, mx, my)) {
        vn_action_move_horiz(st, -1);
        return 1;
    }
    if (ag_button(288, 28, 20, 17, ">", 0, COL_CYAN, board_click, mx, my)) {
        vn_action_move_horiz(st, 1);
        return 1;
    }
    if (ag_button(312, 28, 24, 17, "Up", 0, COL_CYAN, board_click, mx, my)) {
        vn_action_reorder_vert(st, -1);
        return 1;
    }
    if (ag_button(339, 28, 24, 17, "Dn", 0, COL_CYAN, board_click, mx, my)) {
        vn_action_reorder_vert(st, 1);
        return 1;
    }
    if (ag_button(367, 28, 38, 17, "Prio", 0, COL_AMBER, board_click, mx, my)) {
        vn_action_cycle_prio(st);
        return 1;
    }
    if (ag_button(408, 28, 38, 17, "Colr", 0, COL_VIOLET, board_click, mx, my)) {
        vn_action_cycle_color(st);
        return 1;
    }

    ag_rect(450, 28, 1, 17, AG_BORDER);

    VnCard *sel_card = vn_selected_card(st);
    for (int i = 0; i < VN_COLOR_COUNT; ++i) {
        int sx = 456 + i * 16;
        int is_sel = (sel_card != (VnCard *)0 && sel_card->color == i);
        if (ag_swatch(sx, 30, 13, NOTE_COLORS[i], is_sel, board_click, mx, my)) {
            vn_action_set_color(st, i);
            return 1;
        }
    }

    ag_rect(539, 28, 1, 17, AG_BORDER);

    if (ag_button(545, 28, 38, 17, "Del", 0, COL_ROSE, board_click, mx, my)) {
        vn_action_delete_card(st);
        return 1;
    }
    if (ag_button(587, 28, 47, 17, "Sprint", 0, COL_CYAN, board_click, mx, my)) {
        vn_load_starter_board(&st->board);
        st->filter = FLT_ALL;
        st->sel_col = 0;
        st->sel_row = 0;
        vn_set_status(st, "Restored VibeOS Release Sprint board");
        return 1;
    }

    /* --- 3. 3-Column Kanban Board (y = 53..338) --- */
    for (int c = 0; c < VN_COLS; ++c) {
        int col_x = COL_X0 + c * (COL_W + COL_GAP);
        int is_active_col = (st->sel_col == c);
        unsigned col_bd = is_active_col
            ? ag_blend(AG_BORDER, COL_ACCENTS[c], 125)
            : AG_BORDER;

        /* Column container */
        ag_panel(col_x, BOARD_Y, COL_W, BOARD_H, 0x131926u, col_bd);

        /* Column header */
        ag_grad_v(col_x + 1, BOARD_Y + 1, COL_W - 2, COL_HDR_H,
                  0x1d263bu, 0x161d2du);
        ag_rect(col_x + 1, BOARD_Y + 1, COL_W - 2, 2, COL_ACCENTS[c]);
        ag_rect(col_x + 1, BOARD_Y + COL_HDR_H + 1, COL_W - 2, 1, AG_BORDER);

        /* Header icon + title */
        ag_rect(col_x + 7, BOARD_Y + 8, 5, 5, COL_ACCENTS[c]);
        ag_text(col_x + 16, BOARD_Y + 7, COL_NAMES[c],
                is_active_col ? 0xffffffu : AG_TEXT);

        /* Column count pill (X/6) */
        char cnt_str[8];
        int cp = 0;
        cnt_str[0] = 0;
        vn_sb_int(cnt_str, &cp, (int)sizeof(cnt_str), st->board.count[c]);
        vn_sb_char(cnt_str, &cp, (int)sizeof(cnt_str), '/');
        vn_sb_int(cnt_str, &cp, (int)sizeof(cnt_str), VN_MAX_PER_COL);
        ag_panel(col_x + 148, BOARD_Y + 4, 28, 13, AG_WELL, AG_BORDER);
        ag_text(col_x + 153, BOARD_Y + 7, cnt_str,
                st->board.count[c] >= VN_MAX_PER_COL ? COL_AMBER : AG_MUTED);

        /* Per-column quick '+' add button */
        int can_add = (st->board.count[c] < VN_MAX_PER_COL);
        if (ag_button(col_x + 180, BOARD_Y + 3, 17, 15, "+",
                      can_add && is_active_col,
                      can_add ? COL_EMERALD : AG_BORDER,
                      board_click, mx, my)) {
            vn_begin_add_card(st, c, 0);
            return 1;
        }

        /* Render visible cards in this column */
        int rows[VN_MAX_PER_COL];
        int vis_n = vn_col_visible_rows(st, c, rows);
        for (int v = 0; v < vis_n; ++v) {
            int r = rows[v];
            int sel = (st->sel_col == c && st->sel_row == r);
            if (draw_sticky_card(st, c, r, v, sel, board_click, mx, my)) {
                return 1;
            }
        }

        /* Empty column / empty filter placeholder drop zone */
        if (vis_n == 0) {
            int ex = col_x + 10, ey = CARD_Y0 + 8, ew = COL_W - 20, eh = 56;
            ag_panel(ex, ey, ew, eh, 0x101622u, AG_BORDER);
            if (st->board.count[c] == 0) {
                ag_text(ex + 32, ey + 16, "No cards yet", AG_MUTED);
                ag_text(ex + 18, ey + 30, "Press + to add note", 0x5f7190u);
            } else {
                char fmsg[32];
                int fp = 0;
                fmsg[0] = 0;
                vn_sb_str(fmsg, &fp, (int)sizeof(fmsg), "No ");
                vn_sb_str(fmsg, &fp, (int)sizeof(fmsg), FILTER_NAMES[st->filter]);
                vn_sb_str(fmsg, &fp, (int)sizeof(fmsg), " cards here");
                int fw2 = ag_slen(fmsg) * 6;
                ag_text(ex + (ew - fw2) / 2, ey + 24, fmsg, AG_MUTED);
            }
        }

        /* Clicking blank column space selects that column */
        if (board_click && ag_hit(mx, my, col_x, BOARD_Y, COL_W, BOARD_H)) {
            st->sel_col = c;
            vn_fix_selection(st);
            vn_set_status2(st, "Active column: ", COL_NAMES[c]);
            return 1;
        }
    }

    /* --- 4. Inline Editor Modal (if active) --- */
    if (st->edit_mode != EDIT_NONE) {
        if (draw_inline_modal(st, clicked, mx, my)) {
            changed = 1;
        }
    }

    /* --- 5. Bottom Status Bar (y = 342..359) --- */
    char right[40];
    int rp = 0;
    right[0] = 0;
    if (st->edit_mode != EDIT_NONE) {
        vn_sb_str(right, &rp, (int)sizeof(right), "TYPE+ENTER | TAB:FIELD");
    } else {
        vn_sb_int(right, &rp, (int)sizeof(right), total);
        vn_sb_char(right, &rp, (int)sizeof(right), '/');
        vn_sb_int(right, &rp, (int)sizeof(right), VN_MAX_CARDS);
        vn_sb_str(right, &rp, (int)sizeof(right), " | FLT:");
        vn_sb_str(right, &rp, (int)sizeof(right), FILTER_NAMES[st->filter]);
    }
    ag_statusbar(st->status, right);

    return changed;
}

/* =========================================================================
 * Self-Test & CLI Help
 * ========================================================================= */

static void vn_print_help(void) {
    vibe_print("VibeNotes -- Graphical Kanban Board & Sticky-Note Studio (640x360)\n\n");
    vibe_print("Usage:\n");
    vibe_print("  vibenotes                 Launch interactive Kanban workspace\n");
    vibe_print("  vibenotes <board.txt>     Launch and load a saved VibeNotes board\n");
    vibe_print("  vibenotes --self-test     Run automated board + file I/O + BMP self-test\n");
    vibe_print("  vibenotes --help          Show this help message\n\n");
    vibe_print("Controls:\n");
    vibe_print("  Click / W A S D           Select card or column\n");
    vibe_print("  [ / ]  or  < / >          Move selected card left/right across columns\n");
    vibe_print("  k / j  or  - / =          Reorder selected card up/down in column\n");
    vibe_print("  p / c                     Cycle Priority (HIGH/MED/LOW) / Sticky Color\n");
    vibe_print("  + / n                     Add new sticky note (inline typing + Enter)\n");
    vibe_print("  Enter                     Edit selected card title & note inline\n");
    vibe_print("  x / Backspace             Delete selected card\n");
    vibe_print("  f / 1-4                   Filter by Priority (ALL / HIGH / MED / LOW)\n");
    vibe_print("  Ctrl+S / o                Save / Load /home/user/kanban.txt\n");
    vibe_print("  e                         Export BMP to /home/user/vibenotes.bmp\n");
    vibe_print("  Esc / q / Quit            Exit cleanly\n");
}

static unsigned vn_sample_fb_hash(int x0, int y0, int w, int h) {
    unsigned hval = 2166136261u;
    for (int y = y0; y < y0 + h; y += 3) {
        for (int x = x0; x < x0 + w; x += 4) {
            hval ^= ag_getpx(x, y);
            hval *= 16777619u;
        }
    }
    return hval;
}

static int vn_boards_equal(const VnBoard *a, const VnBoard *b) {
    if (!ag_streq(a->name, b->name)) return 0;
    for (int c = 0; c < VN_COLS; ++c) {
        if (a->count[c] != b->count[c]) return 0;
        for (int r = 0; r < a->count[c]; ++r) {
            const VnCard *ca = &a->cards[c][r];
            const VnCard *cb = &b->cards[c][r];
            if (ca->prio != cb->prio || ca->color != cb->color) return 0;
            if (!ag_streq(ca->title, cb->title)) return 0;
            if (!ag_streq(ca->note, cb->note)) return 0;
        }
    }
    return 1;
}

static int vn_alloc_offscreen(void) {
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

static int vn_run_self_test(void) {
    if (vn_alloc_offscreen() < 0) {
        vibe_print("vibenotes: FAIL (alloc)\n");
        return 1;
    }

    VnApp st;
    vu_memset(&st, 0, sizeof(st));
    vn_load_starter_board(&st.board);
    st.sel_col = 0;
    st.sel_row = 0;
    st.filter = FLT_ALL;
    vn_set_status(&st, "Self-Test: VibeOS Release Sprint");

    /* 1. Verify preloaded board counts */
    if (st.board.count[COL_TODO] != 4 ||
        st.board.count[COL_PROG] != 3 ||
        st.board.count[COL_DONE] != 4 ||
        vn_board_total(&st.board) != 11) {
        vibe_print("vibenotes: FAIL (starter board counts)\n");
        return 1;
    }

    /* 2. Add card */
    int added_row = vn_board_add_card(&st.board, COL_TODO,
                                      "SelfTest Task", "Round-trip verified",
                                      PRIO_LOW, 2);
    if (added_row != 4 || st.board.count[COL_TODO] != 5) {
        vibe_print("vibenotes: FAIL (add card)\n");
        return 1;
    }
    st.sel_col = COL_TODO;
    st.sel_row = added_row;

    /* 3. Cycle priority (LOW -> MED -> HIGH) and color (2 -> 3) */
    vn_action_cycle_prio(&st);
    vn_action_cycle_prio(&st);
    vn_action_cycle_color(&st);
    VnCard *sc = vn_selected_card(&st);
    if (!sc || sc->prio != PRIO_HIGH || sc->color != 3) {
        vibe_print("vibenotes: FAIL (priority/color cycle)\n");
        return 1;
    }

    /* 4. Reorder up and back down */
    vn_action_reorder_vert(&st, -1);
    if (st.sel_row != 3 || !ag_streq(st.board.cards[COL_TODO][3].title, "SelfTest Task")) {
        vibe_print("vibenotes: FAIL (reorder up)\n");
        return 1;
    }
    vn_action_reorder_vert(&st, 1);
    if (st.sel_row != 4 || !ag_streq(st.board.cards[COL_TODO][4].title, "SelfTest Task")) {
        vibe_print("vibenotes: FAIL (reorder down)\n");
        return 1;
    }

    /* 5. Move card across columns: TO DO -> IN PROGRESS -> DONE */
    vn_action_move_horiz(&st, 1);
    if (st.sel_col != COL_PROG || st.board.count[COL_TODO] != 4 ||
        st.board.count[COL_PROG] != 4) {
        vibe_print("vibenotes: FAIL (move to IN PROGRESS)\n");
        return 1;
    }
    vn_action_move_horiz(&st, 1);
    if (st.sel_col != COL_DONE || st.board.count[COL_PROG] != 3 ||
        st.board.count[COL_DONE] != 5) {
        vibe_print("vibenotes: FAIL (move to DONE)\n");
        return 1;
    }

    /* 6. Add & Delete temporary card */
    int tmp_row = vn_board_add_card(&st.board, COL_PROG, "Temp Card", "Delete me",
                                    PRIO_MED, 4);
    if (tmp_row != 3 || !vn_board_delete_card(&st.board, COL_PROG, tmp_row) ||
        st.board.count[COL_PROG] != 3) {
        vibe_print("vibenotes: FAIL (delete card)\n");
        return 1;
    }

    /* 7. Serialize & In-Memory Round-Trip */
    int ser_len = vn_serialize_board(&st.board, g_ser_buf, VN_SER_CAP);
    if (ser_len <= 0) {
        vibe_print("vibenotes: FAIL (serialize)\n");
        return 1;
    }
    if (vn_deserialize_board(g_ser_buf, ser_len, &g_tmp_board) != 12 ||
        !vn_boards_equal(&st.board, &g_tmp_board)) {
        vibe_print("vibenotes: FAIL (in-memory round-trip)\n");
        return 1;
    }

    /* 8. Real File Save & Load Round-Trip in /home/user/vibenotes-test.txt */
    const char *txt_path = "/home/user/vibenotes-test.txt";
    long wrc = vibe_save_file(txt_path, g_ser_buf, (unsigned)ser_len);
    if (wrc < 0 && wrc != -VIBE_EEXIST) {
        vibe_print("vibenotes: FAIL (save txt err ");
        vu_print_i64(-wrc);
        vibe_print(")\n");
        return 1;
    }
    long rrc = vn_load_board_file(txt_path, &g_tmp_board);
    if (rrc != 12 || !vn_boards_equal(&st.board, &g_tmp_board)) {
        vibe_print("vibenotes: FAIL (load txt round-trip)\n");
        return 1;
    }

    /* 9. Render Full 640x360 Frame & Verify Filter Visual Delta */
    int dummy_quit = 0;
    st.filter = FLT_HIGH;
    render_studio(&st, 0, 0, 0, &dummy_quit);
    unsigned high_hash = vn_sample_fb_hash(0, BOARD_Y, AG_W, BOARD_H);

    st.filter = FLT_ALL;
    render_studio(&st, 0, 0, 0, &dummy_quit);
    unsigned all_hash = vn_sample_fb_hash(0, BOARD_Y, AG_W, BOARD_H);

    if (high_hash == all_hash) {
        vibe_print("vibenotes: FAIL (render filter delta)\n");
        return 1;
    }

    /* 10. Export & Verify 24-bit BMP in /home/user/vibenotes-test.bmp */
    const char *bmp_path = "/home/user/vibenotes-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc < 54 && brc != -VIBE_EEXIST) {
        vibe_print("vibenotes: FAIL (save bmp err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }
    long brd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
    if (brd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibenotes: FAIL (bmp header invalid)\n");
        return 1;
    }

    vibe_print("vibenotes: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *load_arg = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            vn_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return vn_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibenotes: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vn_print_help();
            return 1;
        }
        load_arg = argv[i];
    }

    if (ag_init() < 0) {
        vibe_print("vibenotes: failed to open 640x360 canvas\n");
        return 1;
    }

    VnApp st;
    vu_memset(&st, 0, sizeof(st));
    vn_load_starter_board(&st.board);
    st.sel_col = 0;
    st.sel_row = 0;
    st.filter = FLT_ALL;
    st.cursor_on = 1;

    if (load_arg) {
        if (vn_load_board_file(load_arg, &g_tmp_board) >= 0) {
            vu_memcpy(&st.board, &g_tmp_board, sizeof(VnBoard));
            ag_scpy(st.last_save_path, load_arg, VN_PATH_MAX);
            vn_select_any_visible(&st);
            vn_set_status2(&st, "Loaded ", load_arg);
        } else {
            vn_set_status2(&st, "Could not load ", load_arg);
        }
    } else {
        vn_set_status(&st,
            "WASD:Sel []:Move k/j:Order P:Prio C:Color +:Add X:Del ^S:Save E:BMP");
    }

    int dirty = 1;
    int quit = 0;

    for (;;) {
        if (st.edit_mode != EDIT_NONE) {
            long ms = vibe_clock_ms();
            int phase = (ms >= 0) ? (int)(((unsigned long)ms / 450ul) & 1ul) : 1;
            if (phase != st.cursor_on) {
                st.cursor_on = phase;
                dirty = 1;
            }
        }

        if (dirty) {
            render_studio(&st, 0, 0, 0, &quit);
            if (quit || ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 27) {
                quit = 1;
                break;
            }

            if (st.edit_mode != EDIT_NONE) {
                if (k == '\n' || k == '\r') {
                    vn_commit_edit(&st);
                    dirty = 1;
                } else if (k == '\t') {
                    st.edit_field = (st.edit_field == FIELD_TITLE)
                                        ? FIELD_NOTE : FIELD_TITLE;
                    st.cursor_on = 1;
                    dirty = 1;
                } else if (k == 24 || k == 26) { /* Ctrl+X / Ctrl+Z cancel */
                    vn_cancel_edit(&st);
                    dirty = 1;
                } else if (k == 16) { /* Ctrl+P cycle priority */
                    st.draft.prio = (st.draft.prio + 1) % VN_PRIO_COUNT;
                    dirty = 1;
                } else if (k == 11) { /* Ctrl+K cycle color */
                    st.draft.color = (st.draft.color + 1) % VN_COLOR_COUNT;
                    dirty = 1;
                } else {
                    vn_edit_type_char(&st, (char)k);
                    st.cursor_on = 1;
                    dirty = 1;
                }
                continue;
            }

            /* Board navigation & productivity shortcuts */
            if (k == 'q' || k == 'Q') {
                quit = 1;
                break;
            } else if (k == 'w' || k == 'W') {
                vn_nav_vertical(&st, -1);
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                vn_nav_vertical(&st, 1);
                dirty = 1;
            } else if (k == 'a' || k == 'A') {
                vn_nav_horizontal(&st, -1);
                dirty = 1;
            } else if (k == 'd' || k == 'D') {
                vn_nav_horizontal(&st, 1);
                dirty = 1;
            } else if (k == '[' || k == '<') {
                vn_action_move_horiz(&st, -1);
                dirty = 1;
            } else if (k == ']' || k == '>') {
                vn_action_move_horiz(&st, 1);
                dirty = 1;
            } else if (k == 'k' || k == 'K' || k == '-' || k == '{') {
                vn_action_reorder_vert(&st, -1);
                dirty = 1;
            } else if (k == 'j' || k == 'J' || k == '=' || k == '}') {
                vn_action_reorder_vert(&st, 1);
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                vn_action_cycle_prio(&st);
                dirty = 1;
            } else if (k == 'c' || k == 'C') {
                vn_action_cycle_color(&st);
                dirty = 1;
            } else if (k == '+' || k == 'n' || k == 'N') {
                vn_begin_add_card(&st, st.sel_col, 1);
                dirty = 1;
            } else if (k == '\n' || k == '\r' || k == 'i' || k == 'I') {
                vn_begin_edit_card(&st);
                dirty = 1;
            } else if (k == 'x' || k == 'X' || k == '\b' || k == 127) {
                vn_action_delete_card(&st);
                dirty = 1;
            } else if (k == 'f' || k == 'F') {
                vn_action_set_filter(&st, (st.filter + 1) % VN_FILTER_COUNT);
                dirty = 1;
            } else if (k >= '1' && k <= '4') {
                vn_action_set_filter(&st, (int)(k - '1'));
                dirty = 1;
            } else if (k == 19) { /* Ctrl+S */
                vn_action_save_board(&st);
                dirty = 1;
            } else if (k == 'o' || k == 'O' || k == 15) { /* o / Ctrl+O */
                vn_action_load_board(&st);
                dirty = 1;
            } else if (k == 'e' || k == 'E') {
                vn_action_export_bmp(&st);
                dirty = 1;
            }
        }
        if (quit) break;

        /* Drain pending mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (render_studio(&st, 1, (int)mx, (int)my, &quit)) {
                dirty = 1;
            }
            if (quit) break;
        }
        if (quit) break;

        if (!dirty) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
