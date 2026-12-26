/* VibeStruct - Interactive CS Data Structures Visualizer (640x360)
 * Native x86-64 ELF64 graphical application for VibeOS.
 *
 * Animates 4 real Computer Science data structures:
 *   1. AVL Self-Balancing BST (insert, delete, LL/RR/LR/RL rotations,
 *      balance factor badges -1/0/+1, rotation log, In/Pre/Post traversals)
 *   2. Binary Min-Heap Priority Queue (side-by-side binary tree & contiguous
 *      backing array, animated sift-up / sift-down / Floyd Build-Heap swaps)
 *   3. Hash Table (16-bucket Linear Probing vs Separate Chaining with live
 *      probe-length bars, load factor %, collisions, and cluster visualizer)
 *   4. Prefix Trie (preloaded with 10 VibeOS commands, branching Trie tree
 *      with live prefix highlighting as you click nodes or type)
 *
 * Freestanding C99 / GNU11, zero host libc, pure integer arithmetic.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* -------------------------------------------------------------------------
 * Palette & Layout Constants (640x360 ArtCraft Dark Studio)
 * ------------------------------------------------------------------------- */
#define VS_CYAN       0x38bdf8u
#define VS_CYAN_BRT   0x7dd3fcu
#define VS_CYAN_DIM   0x0f3b57u
#define VS_VIOLET     0xa855f7u
#define VS_VIOLET_DIM 0x3b1f5eu
#define VS_GREEN      0x22c55eu
#define VS_GREEN_BRT  0x86efacu
#define VS_GREEN_DIM  0x0f3d22u
#define VS_AMBER      0xf59e0bu
#define VS_WARN       VS_AMBER
#define VS_AMBER_BRT  0xfde68au
#define VS_AMBER_DIM  0x4a2e08u
#define VS_ROSE       0xf43f5eu
#define VS_ROSE_DIM   0x4c1422u
#define VS_TEAL       0x2dd4bfu
#define VS_TEAL_DIM   0x11403bu
#define VS_SLATE      0x2a354bu
#define VS_GRID_DOT   0x172030u
#define VS_NODE_BG    0x1b263bu

#define STAGE_X       6
#define STAGE_Y       51
#define STAGE_W       444
#define STAGE_H       288

#define PANEL_X       456
#define PANEL_Y       51
#define PANEL_W       178
#define PANEL_H       288

enum {
    TAB_AVL  = 0,
    TAB_HEAP = 1,
    TAB_HASH = 2,
    TAB_TRIE = 3
};

/* -------------------------------------------------------------------------
 * Global App State, PRNG, Toast & String Helpers
 * ------------------------------------------------------------------------- */
static int g_tab = TAB_AVL;
static unsigned g_rng = 0x51a7c391u;
static char g_toast[64];
static unsigned g_toast_col = VS_CYAN;
static unsigned g_toast_until = 0;

static unsigned vs_rand(void) {
    unsigned x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x ? x : 0x2468ace1u;
    return g_rng;
}

static int vs_rand_range(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(vs_rand() % (unsigned)(hi - lo + 1));
}

static void vs_sappend(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vs_sappend_ch(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n < cap - 1) {
        dst[n++] = c;
        dst[n] = 0;
    }
}

static void vs_sappend_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vs_sappend(dst, cap, tmp);
}

static void vs_set_toast(const char *msg, unsigned col) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_col = col;
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    g_toast_until = (unsigned)now + 2800u;
}

static int vs_toast_active(unsigned now_ms) {
    return g_toast[0] != 0 && now_ms < g_toast_until;
}

/* -------------------------------------------------------------------------
 * Shared Drawing Primitives
 * ------------------------------------------------------------------------- */
static void vs_text_center(int cx, int cy, const char *s, unsigned rgb) {
    int len = ag_slen(s);
    int w = len > 0 ? (len * 6 - 1) : 0;
    ag_text(cx - w / 2, cy - 3, s, rgb);
}

static void vs_grid_well(int x, int y, int w, int h) {
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    for (int py = y + 12; py < y + h - 4; py += 16) {
        for (int px = x + 12; px < x + w - 4; px += 16) {
            ag_px(px, py, VS_GRID_DOT);
        }
    }
}

static void vs_badge(int x, int y, const char *txt, unsigned bg, unsigned bd, unsigned fg) {
    int w = ag_slen(txt) * 6 + 5;
    if (w < 10) w = 10;
    ag_panel(x, y, w, 11, bg, bd);
    ag_text(x + 3, y + 2, txt, fg);
}

static void vs_circle_node(int cx, int cy, int r, unsigned fill, unsigned border,
                           int double_ring, const char *txt, unsigned fg) {
    if (double_ring) {
        ag_circle(cx, cy, r + 2, ag_blend(AG_WELL, border, 180));
    }
    ag_fill_circle(cx, cy, r, fill);
    ag_circle(cx, cy, r, border);
    if (txt && txt[0]) {
        vs_text_center(cx, cy, txt, fg);
    }
}

static void vs_line_clip(int x0, int y0, int x1, int y1,
                         int bx, int by, int bw, int bh, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (x0 >= bx && x0 < bx + bw && y0 >= by && y0 < by + bh) {
            ag_px(x0, y0, rgb);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vs_arrow_h(int x0, int y, int x1, unsigned rgb) {
    ag_line(x0, y, x1, y, rgb);
    if (x1 > x0 + 2) {
        ag_px(x1 - 1, y - 1, rgb);
        ag_px(x1 - 1, y + 1, rgb);
        ag_px(x1 - 2, y - 2, rgb);
        ag_px(x1 - 2, y + 2, rgb);
    }
}

/* =========================================================================
 * STRUCTURE 1: AVL SELF-BALANCING BINARY SEARCH TREE
 * ========================================================================= */
#define AVL_MAX_NODES 64
#define AVL_LOG_MAX   12

enum {
    AVL_ROT_LL = 1,
    AVL_ROT_RR = 2,
    AVL_ROT_LR = 3,
    AVL_ROT_RL = 4
};

enum {
    AVL_TRAV_IN   = 0,
    AVL_TRAV_PRE  = 1,
    AVL_TRAV_POST = 2
};

typedef struct {
    int used;
    int key;
    int left;
    int right;
    int height;
    int x, y;      /* Animated display coordinates */
    int tx, ty;    /* Target layout coordinates */
    int hl;        /* 0=normal, 1=path, 2=found/ins, 3=rotated */
} AvlNode;

typedef struct {
    int seq;
    int type;      /* AVL_ROT_LL..RL */
    int pivot;
    int cause_key;
    int is_del;
} AvlRotEntry;

typedef struct {
    AvlNode nodes[AVL_MAX_NODES];
    int root;
    int count;
    int selected_key;
    int input_key;
    int trav_mode;
    int rot_total;
    int rot_counts[5]; /* 1..4 */
    AvlRotEntry log[AVL_LOG_MAX];
    int log_count;
    int last_rot_type;
    int last_rot_pivot;
    int animating;
    int demo_step;
} AvlState;

static AvlState g_avl;

static void avl_clear_hl(void) {
    for (int i = 0; i < AVL_MAX_NODES; ++i) {
        if (g_avl.nodes[i].used) g_avl.nodes[i].hl = 0;
    }
}

static void avl_clear(void) {
    vu_memset(&g_avl, 0, sizeof(g_avl));
    g_avl.root = -1;
    for (int i = 0; i < AVL_MAX_NODES; ++i) {
        g_avl.nodes[i].left = -1;
        g_avl.nodes[i].right = -1;
    }
    g_avl.selected_key = -1;
    g_avl.input_key = 42;
    g_avl.trav_mode = AVL_TRAV_IN;
}

static int avl_h(int idx) {
    return (idx < 0) ? 0 : g_avl.nodes[idx].height;
}

static int avl_bf(int idx) {
    if (idx < 0) return 0;
    return avl_h(g_avl.nodes[idx].left) - avl_h(g_avl.nodes[idx].right);
}

static void avl_update_h(int idx) {
    if (idx < 0) return;
    int hl = avl_h(g_avl.nodes[idx].left);
    int hr = avl_h(g_avl.nodes[idx].right);
    g_avl.nodes[idx].height = 1 + ag_max(hl, hr);
}

static int avl_alloc_node(int key, int sx, int sy) {
    for (int i = 0; i < AVL_MAX_NODES; ++i) {
        if (!g_avl.nodes[i].used) {
            AvlNode *n = &g_avl.nodes[i];
            n->used = 1;
            n->key = key;
            n->left = -1;
            n->right = -1;
            n->height = 1;
            n->x = sx;
            n->y = sy;
            n->tx = sx;
            n->ty = sy;
            n->hl = 2;
            g_avl.count++;
            return i;
        }
    }
    return -1;
}

static void avl_free_node(int idx) {
    if (idx < 0 || idx >= AVL_MAX_NODES || !g_avl.nodes[idx].used) return;
    g_avl.nodes[idx].used = 0;
    g_avl.nodes[idx].left = -1;
    g_avl.nodes[idx].right = -1;
    g_avl.nodes[idx].height = 0;
    g_avl.nodes[idx].hl = 0;
    if (g_avl.count > 0) g_avl.count--;
}

static void avl_log_rot(int type, int pivot, int cause_key, int is_del) {
    g_avl.rot_total++;
    if (type >= 1 && type <= 4) g_avl.rot_counts[type]++;
    g_avl.last_rot_type = type;
    g_avl.last_rot_pivot = pivot;

    int limit = g_avl.log_count < AVL_LOG_MAX ? g_avl.log_count : AVL_LOG_MAX - 1;
    for (int i = limit; i > 0; --i) {
        g_avl.log[i] = g_avl.log[i - 1];
    }
    g_avl.log[0].seq = g_avl.rot_total;
    g_avl.log[0].type = type;
    g_avl.log[0].pivot = pivot;
    g_avl.log[0].cause_key = cause_key;
    g_avl.log[0].is_del = is_del;
    if (g_avl.log_count < AVL_LOG_MAX) g_avl.log_count++;
}

static int avl_rot_right(int y) {
    int x = g_avl.nodes[y].left;
    int t2 = g_avl.nodes[x].right;
    g_avl.nodes[x].right = y;
    g_avl.nodes[y].left = t2;
    avl_update_h(y);
    avl_update_h(x);
    g_avl.nodes[x].hl = 3;
    g_avl.nodes[y].hl = 3;
    return x;
}

static int avl_rot_left(int x) {
    int y = g_avl.nodes[x].right;
    int t2 = g_avl.nodes[y].left;
    g_avl.nodes[y].left = x;
    g_avl.nodes[x].right = t2;
    avl_update_h(x);
    avl_update_h(y);
    g_avl.nodes[x].hl = 3;
    g_avl.nodes[y].hl = 3;
    return y;
}

static int avl_rebalance(int idx, int cause_key, int is_del) {
    if (idx < 0) return -1;
    avl_update_h(idx);
    int bf = avl_bf(idx);
    int pivot_key = g_avl.nodes[idx].key;

    if (bf > 1) {
        int lc = g_avl.nodes[idx].left;
        if (avl_bf(lc) < 0) {
            avl_log_rot(AVL_ROT_LR, pivot_key, cause_key, is_del);
            g_avl.nodes[idx].left = avl_rot_left(lc);
            return avl_rot_right(idx);
        }
        avl_log_rot(AVL_ROT_LL, pivot_key, cause_key, is_del);
        return avl_rot_right(idx);
    }
    if (bf < -1) {
        int rc = g_avl.nodes[idx].right;
        if (avl_bf(rc) > 0) {
            avl_log_rot(AVL_ROT_RL, pivot_key, cause_key, is_del);
            g_avl.nodes[idx].right = avl_rot_right(rc);
            return avl_rot_left(idx);
        }
        avl_log_rot(AVL_ROT_RR, pivot_key, cause_key, is_del);
        return avl_rot_left(idx);
    }
    return idx;
}

static int avl_insert_rec(int idx, int key, int px, int py, int *inserted) {
    if (idx < 0) {
        int nid = avl_alloc_node(key, px, py);
        if (nid >= 0) *inserted = 1;
        return nid;
    }
    if (key == g_avl.nodes[idx].key) {
        g_avl.nodes[idx].hl = 2;
        return idx;
    }
    g_avl.nodes[idx].hl = 1;
    if (key < g_avl.nodes[idx].key) {
        g_avl.nodes[idx].left = avl_insert_rec(
            g_avl.nodes[idx].left, key, g_avl.nodes[idx].x, g_avl.nodes[idx].y, inserted);
    } else {
        g_avl.nodes[idx].right = avl_insert_rec(
            g_avl.nodes[idx].right, key, g_avl.nodes[idx].x, g_avl.nodes[idx].y, inserted);
    }
    return avl_rebalance(idx, key, 0);
}

static int avl_min_node(int idx) {
    while (idx >= 0 && g_avl.nodes[idx].left >= 0) {
        idx = g_avl.nodes[idx].left;
    }
    return idx;
}

static int avl_delete_rec(int idx, int key, int *deleted) {
    if (idx < 0) return -1;
    if (key < g_avl.nodes[idx].key) {
        g_avl.nodes[idx].hl = 1;
        g_avl.nodes[idx].left = avl_delete_rec(g_avl.nodes[idx].left, key, deleted);
    } else if (key > g_avl.nodes[idx].key) {
        g_avl.nodes[idx].hl = 1;
        g_avl.nodes[idx].right = avl_delete_rec(g_avl.nodes[idx].right, key, deleted);
    } else {
        *deleted = 1;
        int lc = g_avl.nodes[idx].left;
        int rc = g_avl.nodes[idx].right;
        if (lc < 0 || rc < 0) {
            int child = (lc >= 0) ? lc : rc;
            avl_free_node(idx);
            return child;
        } else {
            int succ = avl_min_node(rc);
            int skey = g_avl.nodes[succ].key;
            g_avl.nodes[idx].key = skey;
            g_avl.nodes[idx].hl = 2;
            int sub_del = 0;
            g_avl.nodes[idx].right = avl_delete_rec(rc, skey, &sub_del);
        }
    }
    return avl_rebalance(idx, key, 1);
}

static void avl_layout_inorder(int idx, int depth, int level_h, int *rank, int total) {
    if (idx < 0) return;
    avl_layout_inorder(g_avl.nodes[idx].left, depth + 1, level_h, rank, total);
    int r = (*rank)++;
    int tx = 28 + ((r * 2 + 1) * 400) / (2 * ag_max(total, 1));
    int ty = 84 + depth * level_h;
    if (ty > 270) ty = 270;
    g_avl.nodes[idx].tx = tx;
    g_avl.nodes[idx].ty = ty;
    avl_layout_inorder(g_avl.nodes[idx].right, depth + 1, level_h, rank, total);
}

static void avl_layout_slots(int idx, int depth, int x, int span, int level_h) {
    if (idx < 0) return;
    g_avl.nodes[idx].tx = x;
    int ty = 86 + depth * level_h;
    if (ty > 268) ty = 268;
    g_avl.nodes[idx].ty = ty;
    int next_span = span / 2;
    if (next_span < 16) next_span = 16;
    avl_layout_slots(g_avl.nodes[idx].left, depth + 1, x - next_span, next_span, level_h);
    avl_layout_slots(g_avl.nodes[idx].right, depth + 1, x + next_span, next_span, level_h);
}

static void avl_compute_layout(int snap_now) {
    if (g_avl.root < 0) return;
    int h = avl_h(g_avl.root);
    int level_h = (h <= 1) ? 0 : (174 / (h - 1));
    level_h = ag_clamp(level_h, 28, 48);
    if (h <= 4) {
        avl_layout_slots(g_avl.root, 0, 228, 200, level_h);
    } else {
        int rank = 0;
        avl_layout_inorder(g_avl.root, 0, level_h, &rank, g_avl.count);
    }
    if (snap_now) {
        for (int i = 0; i < AVL_MAX_NODES; ++i) {
            if (g_avl.nodes[i].used) {
                g_avl.nodes[i].x = g_avl.nodes[i].tx;
                g_avl.nodes[i].y = g_avl.nodes[i].ty;
            }
        }
        g_avl.animating = 0;
    } else {
        g_avl.animating = 1;
    }
}

static int avl_step_anim(void) {
    if (!g_avl.animating) return 0;
    int moved = 0;
    for (int i = 0; i < AVL_MAX_NODES; ++i) {
        if (!g_avl.nodes[i].used) continue;
        AvlNode *n = &g_avl.nodes[i];
        int dx = n->tx - n->x;
        int dy = n->ty - n->y;
        if (dx != 0) {
            int step = dx / 3;
            if (step == 0) step = (dx > 0) ? 1 : -1;
            n->x += step;
            moved = 1;
        }
        if (dy != 0) {
            int step = dy / 3;
            if (step == 0) step = (dy > 0) ? 1 : -1;
            n->y += step;
            moved = 1;
        }
    }
    if (!moved) g_avl.animating = 0;
    return moved;
}

static int avl_contains(int key) {
    int cur = g_avl.root;
    while (cur >= 0) {
        if (key == g_avl.nodes[cur].key) return cur;
        cur = (key < g_avl.nodes[cur].key) ? g_avl.nodes[cur].left : g_avl.nodes[cur].right;
    }
    return -1;
}

static int avl_pick_fresh_key(void) {
    for (int tries = 0; tries < 64; ++tries) {
        int k = vs_rand_range(5, 99);
        if (avl_contains(k) < 0) return k;
    }
    for (int k = 1; k <= 199; ++k) {
        if (avl_contains(k) < 0) return k;
    }
    return 50;
}

static int avl_insert(int key, int snap_layout) {
    if (g_avl.count >= AVL_MAX_NODES - 1) return 0;
    avl_clear_hl();
    g_avl.last_rot_type = 0;
    int inserted = 0;
    g_avl.root = avl_insert_rec(g_avl.root, key, 228, 76, &inserted);
    g_avl.selected_key = key;
    avl_compute_layout(snap_layout);
    return inserted;
}

static int avl_delete(int key, int snap_layout) {
    if (g_avl.root < 0) return 0;
    avl_clear_hl();
    g_avl.last_rot_type = 0;
    int deleted = 0;
    g_avl.root = avl_delete_rec(g_avl.root, key, &deleted);
    if (deleted && g_avl.selected_key == key) {
        g_avl.selected_key = (g_avl.root >= 0) ? g_avl.nodes[g_avl.root].key : -1;
    }
    avl_compute_layout(snap_layout);
    return deleted;
}

static int avl_search(int key) {
    avl_clear_hl();
    g_avl.last_rot_type = 0;
    int cur = g_avl.root;
    while (cur >= 0) {
        if (key == g_avl.nodes[cur].key) {
            g_avl.nodes[cur].hl = 2;
            g_avl.selected_key = key;
            return cur;
        }
        g_avl.nodes[cur].hl = 1;
        cur = (key < g_avl.nodes[cur].key) ? g_avl.nodes[cur].left : g_avl.nodes[cur].right;
    }
    return -1;
}

static void avl_traverse_rec(int idx, int mode, int *out, int *cnt, int cap) {
    if (idx < 0 || *cnt >= cap) return;
    if (mode == AVL_TRAV_PRE) out[(*cnt)++] = g_avl.nodes[idx].key;
    avl_traverse_rec(g_avl.nodes[idx].left, mode, out, cnt, cap);
    if (mode == AVL_TRAV_IN) out[(*cnt)++] = g_avl.nodes[idx].key;
    avl_traverse_rec(g_avl.nodes[idx].right, mode, out, cnt, cap);
    if (mode == AVL_TRAV_POST) out[(*cnt)++] = g_avl.nodes[idx].key;
}

static void avl_load_preset_balanced(void) {
    static const int init_keys[11] = { 50, 25, 75, 10, 35, 60, 88, 30, 40, 28, 95 };
    avl_clear();
    for (int i = 0; i < 11; ++i) {
        avl_insert(init_keys[i], 1);
    }
    g_avl.input_key = avl_pick_fresh_key();
}

static void avl_randomize(void) {
    avl_clear();
    int target = 11;
    for (int i = 0; i < target; ++i) {
        int k = avl_pick_fresh_key();
        avl_insert(k, 1);
    }
    g_avl.input_key = avl_pick_fresh_key();
}

static void avl_run_rot_demo(void) {
    /* Cycles through curated 3-key demos showcasing LL, RR, LR, RL rotations */
    static const int demos[4][4] = {
        { 30, 20, 10, 0 }, /* LL */
        { 10, 20, 30, 0 }, /* RR */
        { 30, 10, 20, 0 }, /* LR */
        { 10, 30, 20, 0 }  /* RL */
    };
    static const char *names[4] = {
        "DEMO: LL ROTATION (30,20,10)",
        "DEMO: RR ROTATION (10,20,30)",
        "DEMO: LR ROTATION (30,10,20)",
        "DEMO: RL ROTATION (10,30,20)"
    };
    int d = g_avl.demo_step & 3;
    g_avl.demo_step = (g_avl.demo_step + 1) & 3;
    avl_clear();
    avl_insert(demos[d][0], 1);
    avl_insert(demos[d][1], 1);
    avl_insert(demos[d][2], 0);
    g_avl.input_key = avl_pick_fresh_key();
    vs_set_toast(names[d], VS_VIOLET);
}

static void avl_load_ordered_15(void) {
    avl_clear();
    for (int i = 1; i <= 15; ++i) {
        avl_insert(i * 5, (i < 15) ? 1 : 0);
    }
    g_avl.input_key = avl_pick_fresh_key();
    vs_set_toast("INSERTED 15 ORDERED KEYS (BALANCED H=4)", VS_GREEN);
}

static const char *avl_rot_name(int type) {
    switch (type) {
    case AVL_ROT_LL: return "LL";
    case AVL_ROT_RR: return "RR";
    case AVL_ROT_LR: return "LR";
    case AVL_ROT_RL: return "RL";
    default: return "--";
    }
}

static unsigned avl_rot_color(int type) {
    switch (type) {
    case AVL_ROT_LL: return VS_CYAN;
    case AVL_ROT_RR: return VS_VIOLET;
    case AVL_ROT_LR: return VS_AMBER;
    case AVL_ROT_RL: return VS_ROSE;
    default: return AG_MUTED;
    }
}

static void avl_draw_edges_rec(int idx) {
    if (idx < 0) return;
    AvlNode *n = &g_avl.nodes[idx];
    int children[2] = { n->left, n->right };
    for (int c = 0; c < 2; ++c) {
        int ch = children[c];
        if (ch < 0) continue;
        AvlNode *cn = &g_avl.nodes[ch];
        unsigned col = 0x3b4d6bu;
        int thick = 0;
        if (n->hl == 3 && cn->hl == 3) { col = VS_VIOLET; thick = 1; }
        else if (n->hl > 0 && cn->hl > 0) { col = VS_CYAN; thick = 1; }
        vs_line_clip(n->x, n->y, cn->x, cn->y, 11, 56, 434, 226, col);
        if (thick) {
            vs_line_clip(n->x + 1, n->y, cn->x + 1, cn->y, 11, 56, 434, 226, col);
        }
        avl_draw_edges_rec(ch);
    }
}

static void avl_draw_nodes_rec(int idx, int r) {
    if (idx < 0) return;
    AvlNode *n = &g_avl.nodes[idx];
    avl_draw_nodes_rec(n->left, r);
    avl_draw_nodes_rec(n->right, r);

    int is_sel = (n->key == g_avl.selected_key);
    unsigned fill = VS_NODE_BG;
    unsigned bd = VS_CYAN;
    unsigned fg = AG_TEXT;
    int ring = 0;

    if (n->hl == 3) {
        fill = VS_VIOLET_DIM; bd = VS_VIOLET; fg = 0xffffffu; ring = 1;
    } else if (n->hl == 2) {
        fill = VS_GREEN_DIM; bd = VS_GREEN; fg = 0xffffffu; ring = 1;
    } else if (n->hl == 1) {
        fill = VS_AMBER_DIM; bd = VS_AMBER; fg = VS_AMBER_BRT;
    } else if (is_sel) {
        fill = VS_CYAN_DIM; bd = VS_CYAN_BRT; fg = 0xffffffu; ring = 1;
    }

    char kbuf[12];
    ag_int_str(kbuf, n->key);
    vs_circle_node(n->x, n->y, r, fill, bd, ring, kbuf, fg);

    /* Balance factor badge (-1 / 0 / +1) */
    int bf = avl_bf(idx);
    char bbuf[6];
    if (bf > 0) { bbuf[0] = '+'; ag_int_str(bbuf + 1, bf); }
    else { ag_int_str(bbuf, bf); }

    unsigned b_bg = (bf == 0) ? VS_GREEN_DIM : (ag_abs(bf) == 1 ? VS_CYAN_DIM : VS_ROSE_DIM);
    unsigned b_bd = (bf == 0) ? VS_GREEN     : (ag_abs(bf) == 1 ? VS_CYAN     : VS_ROSE);
    unsigned b_fg = (bf == 0) ? VS_GREEN_BRT : (ag_abs(bf) == 1 ? VS_CYAN_BRT : 0xffffffu);

    int bw = ag_slen(bbuf) * 6 + 3;
    int bx = ag_clamp(n->x + r - 4, 13, 444 - bw);
    int by = ag_clamp(n->y - r - 5, 70, 271);
    ag_panel(bx, by, bw, 9, b_bg, b_bd);
    ag_text(bx + 2, by + 1, bbuf, b_fg);
}

static void avl_action_insert(void) {
    if (g_avl.count >= 31) {
        vs_set_toast("AVL DISPLAY LIMIT (31 NODES)", VS_WARN);
        return;
    }
    int k = g_avl.input_key;
    if (avl_contains(k) >= 0) k = avl_pick_fresh_key();
    int before_rot = g_avl.rot_total;
    if (avl_insert(k, 0)) {
        char msg[48];
        msg[0] = 0;
        vs_sappend(msg, (int)sizeof(msg), "AVL INS ");
        vs_sappend_int(msg, (int)sizeof(msg), k);
        if (g_avl.rot_total > before_rot && g_avl.last_rot_type) {
            vs_sappend(msg, (int)sizeof(msg), " -> ");
            vs_sappend(msg, (int)sizeof(msg), avl_rot_name(g_avl.last_rot_type));
            vs_sappend(msg, (int)sizeof(msg), " ROT @");
            vs_sappend_int(msg, (int)sizeof(msg), g_avl.last_rot_pivot);
            vs_set_toast(msg, avl_rot_color(g_avl.last_rot_type));
        } else {
            vs_set_toast(msg, VS_GREEN);
        }
    }
    g_avl.input_key = avl_pick_fresh_key();
}

static void avl_action_delete(void) {
    if (g_avl.root < 0) {
        vs_set_toast("AVL TREE EMPTY", VS_WARN);
        return;
    }
    int target = g_avl.selected_key;
    if (target < 0 || avl_contains(target) < 0) {
        target = g_avl.nodes[g_avl.root].key;
    }
    int before_rot = g_avl.rot_total;
    if (avl_delete(target, 0)) {
        char msg[48];
        msg[0] = 0;
        vs_sappend(msg, (int)sizeof(msg), "AVL DEL ");
        vs_sappend_int(msg, (int)sizeof(msg), target);
        if (g_avl.rot_total > before_rot && g_avl.last_rot_type) {
            vs_sappend(msg, (int)sizeof(msg), " -> ");
            vs_sappend(msg, (int)sizeof(msg), avl_rot_name(g_avl.last_rot_type));
            vs_set_toast(msg, avl_rot_color(g_avl.last_rot_type));
        } else {
            vs_set_toast(msg, VS_AMBER);
        }
    }
}

static void avl_action_search(void) {
    if (g_avl.root < 0) {
        vs_set_toast("AVL TREE EMPTY", VS_WARN);
        return;
    }
    int key = g_avl.selected_key >= 0 ? g_avl.selected_key : g_avl.input_key;
    int idx = avl_search(key);
    char msg[48];
    msg[0] = 0;
    if (idx >= 0) {
        vs_sappend(msg, (int)sizeof(msg), "AVL FOUND ");
        vs_sappend_int(msg, (int)sizeof(msg), key);
        vs_sappend(msg, (int)sizeof(msg), " (BF=");
        int bf = avl_bf(idx);
        if (bf > 0) vs_sappend_ch(msg, (int)sizeof(msg), '+');
        vs_sappend_int(msg, (int)sizeof(msg), bf);
        vs_sappend(msg, (int)sizeof(msg), ")");
        vs_set_toast(msg, VS_GREEN);
    } else {
        vs_sappend(msg, (int)sizeof(msg), "AVL MISS: ");
        vs_sappend_int(msg, (int)sizeof(msg), key);
        vs_set_toast(msg, VS_ROSE);
    }
}

static void render_avl_tab(int clicked, int mx, int my) {
    /* Left Main Stage */
    ag_panel(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, AG_PANEL, AG_BORDER);

    /* Tree Canvas */
    vs_grid_well(10, 55, 436, 228);
    ag_text(16, 60, "AVL SELF-BALANCING BST", VS_CYAN);
    ag_text(162, 60, "BADGE=BF(-1/0/+1)", AG_MUTED);

    if (g_avl.last_rot_type) {
        char rb[24];
        rb[0] = 0;
        vs_sappend(rb, (int)sizeof(rb), avl_rot_name(g_avl.last_rot_type));
        vs_sappend(rb, (int)sizeof(rb), " ROT @");
        vs_sappend_int(rb, (int)sizeof(rb), g_avl.last_rot_pivot);
        int rw = ag_slen(rb) * 6 + 6;
        unsigned rc = avl_rot_color(g_avl.last_rot_type);
        vs_badge(442 - rw, 58, rb, ag_blend(AG_WELL, rc, 70), rc, 0xffffffu);
    } else {
        vs_badge(384, 58, "BALANCED", VS_GREEN_DIM, VS_GREEN, VS_GREEN_BRT);
    }

    int r = (g_avl.count <= 15 && avl_h(g_avl.root) <= 4) ? 13 : 10;

    /* Click on tree node to select it */
    if (clicked && ag_hit(mx, my, 10, 55, 436, 228)) {
        for (int i = 0; i < AVL_MAX_NODES; ++i) {
            if (!g_avl.nodes[i].used) continue;
            int dx = mx - g_avl.nodes[i].x;
            int dy = my - g_avl.nodes[i].y;
            if (dx * dx + dy * dy <= (r + 3) * (r + 3)) {
                g_avl.selected_key = g_avl.nodes[i].key;
                g_avl.input_key = g_avl.nodes[i].key;
                avl_search(g_avl.nodes[i].key);
                break;
            }
        }
    }

    if (g_avl.root < 0) {
        vs_text_center(228, 168, "EMPTY AVL TREE - CLICK +INS OR PRESS SPACE", AG_MUTED);
    } else {
        /* Subtle level markers */
        int h = avl_h(g_avl.root);
        int lh = (h <= 1) ? 0 : ag_clamp(174 / (h - 1), 28, 48);
        for (int d = 0; d < h && d < 6; ++d) {
            int ly = 86 + d * lh;
            if (ly > 272) break;
            char lv[4];
            lv[0] = 'L'; lv[1] = (char)('0' + d); lv[2] = 0;
            ag_text(14, ly - 3, lv, 0x33415cu);
        }
        avl_draw_edges_rec(g_avl.root);
        avl_draw_nodes_rec(g_avl.root, r);
    }

    /* Traversal Strip */
    ag_panel(10, 287, 436, 48, AG_WELL, AG_BORDER);
    ag_text(16, 293, "TRAVERSAL", AG_MUTED);

    static const char *tlabels[3] = { "INORDER", "PREORDER", "POSTORDER" };
    int tx = 76;
    for (int t = 0; t < 3; ++t) {
        int tw = ag_slen(tlabels[t]) * 6 + 10;
        if (ag_button(tx, 290, tw, 13, tlabels[t],
                      g_avl.trav_mode == t, VS_CYAN, clicked, mx, my)) {
            g_avl.trav_mode = t;
        }
        tx += tw + 3;
    }

    char hinfo[28];
    hinfo[0] = 0;
    vs_sappend(hinfo, (int)sizeof(hinfo), "H:");
    vs_sappend_int(hinfo, (int)sizeof(hinfo), avl_h(g_avl.root));
    vs_sappend(hinfo, (int)sizeof(hinfo), "  N:");
    vs_sappend_int(hinfo, (int)sizeof(hinfo), g_avl.count);
    ag_text(440 - ag_slen(hinfo) * 6, 293, hinfo, VS_CYAN);

    int seq[AVL_MAX_NODES];
    int scnt = 0;
    avl_traverse_rec(g_avl.root, g_avl.trav_mode, seq, &scnt, AVL_MAX_NODES);
    if (scnt == 0) {
        ag_text(16, 314, "(empty)", AG_MUTED);
    } else {
        char line1[80], line2[80];
        line1[0] = 0; line2[0] = 0;
        int on_l2 = 0;
        for (int i = 0; i < scnt; ++i) {
            char tok[10];
            ag_int_str(tok, seq[i]);
            int need = ag_slen(tok) + (i > 0 ? 1 : 0);
            if (!on_l2 && ag_slen(line1) + need <= 68) {
                if (line1[0]) vs_sappend_ch(line1, (int)sizeof(line1), ' ');
                vs_sappend(line1, (int)sizeof(line1), tok);
            } else {
                on_l2 = 1;
                if (ag_slen(line2) + need <= 68) {
                    if (line2[0]) vs_sappend_ch(line2, (int)sizeof(line2), ' ');
                    vs_sappend(line2, (int)sizeof(line2), tok);
                }
            }
        }
        ag_text_clip(16, 308, 424, line1, AG_TEXT);
        if (line2[0]) ag_text_clip(16, 321, 424, line2, VS_CYAN_BRT);
    }

    /* Right Inspector Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* Metrics Card */
    ag_panel(ix, 56, iw, 44, AG_WELL, AG_BORDER);
    char m1[32], m2[32], m3[32];
    m1[0] = 0; m2[0] = 0; m3[0] = 0;
    vs_sappend(m1, (int)sizeof(m1), "NODES:");
    vs_sappend_int(m1, (int)sizeof(m1), g_avl.count);
    vs_sappend(m1, (int)sizeof(m1), "  H:");
    vs_sappend_int(m1, (int)sizeof(m1), avl_h(g_avl.root));
    ag_text(ix + 5, 61, m1, AG_TEXT);

    vs_sappend(m2, (int)sizeof(m2), "ROOT:");
    if (g_avl.root >= 0) vs_sappend_int(m2, (int)sizeof(m2), g_avl.nodes[g_avl.root].key);
    else vs_sappend(m2, (int)sizeof(m2), "--");
    vs_sappend(m2, (int)sizeof(m2), "  SEL:");
    if (g_avl.selected_key >= 0) vs_sappend_int(m2, (int)sizeof(m2), g_avl.selected_key);
    else vs_sappend(m2, (int)sizeof(m2), "--");
    ag_text(ix + 5, 73, m2, VS_CYAN);

    vs_sappend(m3, (int)sizeof(m3), "LL:");
    vs_sappend_int(m3, (int)sizeof(m3), g_avl.rot_counts[AVL_ROT_LL]);
    vs_sappend(m3, (int)sizeof(m3), " RR:");
    vs_sappend_int(m3, (int)sizeof(m3), g_avl.rot_counts[AVL_ROT_RR]);
    vs_sappend(m3, (int)sizeof(m3), " LR:");
    vs_sappend_int(m3, (int)sizeof(m3), g_avl.rot_counts[AVL_ROT_LR]);
    vs_sappend(m3, (int)sizeof(m3), " RL:");
    vs_sappend_int(m3, (int)sizeof(m3), g_avl.rot_counts[AVL_ROT_RL]);
    ag_text_clip(ix + 5, 86, iw - 8, m3, VS_AMBER);

    /* Key Selector Row */
    ag_text(ix, 108, "KEY", AG_MUTED);
    if (ag_button(ix + 24, 104, 18, 16, "-", 0, VS_CYAN, clicked, mx, my)) {
        g_avl.input_key = ag_clamp(g_avl.input_key - 1, 1, 999);
    }
    ag_panel(ix + 45, 104, 46, 16, AG_WELL, VS_CYAN);
    char kstr[12];
    ag_int_str(kstr, g_avl.input_key);
    vs_text_center(ix + 68, 112, kstr, 0xffffffu);
    if (ag_button(ix + 94, 104, 18, 16, "+", 0, VS_CYAN, clicked, mx, my)) {
        g_avl.input_key = ag_clamp(g_avl.input_key + 1, 1, 999);
    }
    if (ag_button(ix + 116, 104, 50, 16, "PICK", 0, VS_VIOLET, clicked, mx, my)) {
        g_avl.input_key = avl_pick_fresh_key();
    }

    /* Action Buttons */
    if (ag_button(ix, 125, 81, 18, "INSERT (+)", 0, VS_GREEN, clicked, mx, my)) {
        avl_action_insert();
    }
    if (ag_button(ix + 85, 125, 81, 18, "DELETE (-)", 0, VS_ROSE, clicked, mx, my)) {
        avl_action_delete();
    }
    if (ag_button(ix, 146, 81, 18, "SEARCH (F)", 0, VS_CYAN, clicked, mx, my)) {
        g_avl.selected_key = g_avl.input_key;
        avl_action_search();
    }
    if (ag_button(ix + 85, 146, 81, 18, "ROT DEMO", 0, VS_VIOLET, clicked, mx, my)) {
        avl_run_rot_demo();
    }
    if (ag_button(ix, 167, 81, 18, "1..15 SEQ", 0, VS_AMBER, clicked, mx, my)) {
        avl_load_ordered_15();
    }
    if (ag_button(ix + 85, 167, 81, 18, "RANDOM (R)", 0, VS_TEAL, clicked, mx, my)) {
        avl_randomize();
        vs_set_toast("RANDOMIZED AVL TREE", VS_TEAL);
    }

    /* Rotation Log */
    ag_panel(ix, 190, iw, 145, AG_WELL, AG_BORDER);
    ag_text(ix + 5, 195, "ROTATION LOG", VS_VIOLET);
    char rc_str[12];
    ag_int_str(rc_str, g_avl.rot_total);
    ag_text(ix + iw - ag_slen(rc_str) * 6 - 5, 195, rc_str, AG_MUTED);
    ag_rect(ix + 1, 206, iw - 2, 1, AG_BORDER);

    if (g_avl.log_count == 0) {
        ag_text(ix + 8, 222, "No rotations yet.", AG_MUTED);
        ag_text(ix + 8, 236, "Click ROT DEMO or", AG_MUTED);
        ag_text(ix + 8, 248, "1..15 SEQ to watch", AG_MUTED);
        ag_text(ix + 8, 260, "LL/RR/LR/RL live!", VS_CYAN);
    } else {
        int show = ag_min(g_avl.log_count, 8);
        for (int i = 0; i < show; ++i) {
            AvlRotEntry *e = &g_avl.log[i];
            int ry = 210 + i * 15;
            if (i == 0) ag_rect(ix + 2, ry - 1, iw - 4, 13, 0x162033u);
            unsigned col = avl_rot_color(e->type);
            vs_badge(ix + 4, ry, avl_rot_name(e->type),
                     ag_blend(AG_WELL, col, 65), col, 0xffffffu);
            char desc[28];
            desc[0] = 0;
            vs_sappend(desc, (int)sizeof(desc), "@");
            vs_sappend_int(desc, (int)sizeof(desc), e->pivot);
            vs_sappend(desc, (int)sizeof(desc), e->is_del ? " del " : " ins ");
            vs_sappend_int(desc, (int)sizeof(desc), e->cause_key);
            ag_text_clip(ix + 26, ry + 2, iw - 30, desc, i == 0 ? AG_TEXT : AG_MUTED);
        }
    }
}

/* =========================================================================
 * STRUCTURE 2: BINARY MIN-HEAP PRIORITY QUEUE
 * ========================================================================= */
#define HEAP_MAX     63
#define HEAP_LOG_MAX 8

enum {
    HEAP_ANIM_NONE  = 0,
    HEAP_ANIM_UP    = 1,
    HEAP_ANIM_DOWN  = 2,
    HEAP_ANIM_BUILD = 3
};

typedef struct {
    int dir; /* 1=UP, 2=DOWN */
    int a, b;
    int va, vb;
} HeapSwapLog;

typedef struct {
    int data[HEAP_MAX];
    int size;
    int selected_idx;
    int last_popped;
    int has_popped;
    int swap_total;
    int anim_mode;
    int anim_idx;
    int build_cursor;
    int swap_a;
    int swap_b;
    unsigned next_step_ms;
    HeapSwapLog log[HEAP_LOG_MAX];
    int log_count;
} HeapState;

static HeapState g_heap;

static void heap_clear(void) {
    vu_memset(&g_heap, 0, sizeof(g_heap));
    g_heap.selected_idx = -1;
    g_heap.swap_a = -1;
    g_heap.swap_b = -1;
}

static void heap_log_swap(int dir, int a, int b, int va, int vb) {
    g_heap.swap_total++;
    int lim = g_heap.log_count < HEAP_LOG_MAX ? g_heap.log_count : HEAP_LOG_MAX - 1;
    for (int i = lim; i > 0; --i) g_heap.log[i] = g_heap.log[i - 1];
    g_heap.log[0].dir = dir;
    g_heap.log[0].a = a;
    g_heap.log[0].b = b;
    g_heap.log[0].va = va;
    g_heap.log[0].vb = vb;
    if (g_heap.log_count < HEAP_LOG_MAX) g_heap.log_count++;
}

static int heap_anim_step(void) {
    if (g_heap.anim_mode == HEAP_ANIM_NONE) return 0;

    if (g_heap.anim_mode == HEAP_ANIM_UP) {
        int i = g_heap.anim_idx;
        if (i <= 0) {
            g_heap.anim_mode = HEAP_ANIM_NONE;
            return 1;
        }
        int p = (i - 1) / 2;
        if (g_heap.data[i] < g_heap.data[p]) {
            int vi = g_heap.data[i], vp = g_heap.data[p];
            g_heap.data[i] = vp;
            g_heap.data[p] = vi;
            g_heap.swap_a = p;
            g_heap.swap_b = i;
            g_heap.selected_idx = p;
            g_heap.anim_idx = p;
            heap_log_swap(1, i, p, vi, vp);
            return 1;
        }
        g_heap.anim_mode = HEAP_ANIM_NONE;
        return 1;
    }

    /* HEAP_ANIM_DOWN or HEAP_ANIM_BUILD */
    int i = g_heap.anim_idx;
    int l = 2 * i + 1;
    int r = 2 * i + 2;
    int smallest = i;
    if (l < g_heap.size && g_heap.data[l] < g_heap.data[smallest]) smallest = l;
    if (r < g_heap.size && g_heap.data[r] < g_heap.data[smallest]) smallest = r;

    if (smallest != i) {
        int vi = g_heap.data[i], vs = g_heap.data[smallest];
        g_heap.data[i] = vs;
        g_heap.data[smallest] = vi;
        g_heap.swap_a = i;
        g_heap.swap_b = smallest;
        g_heap.selected_idx = smallest;
        g_heap.anim_idx = smallest;
        heap_log_swap(2, i, smallest, vi, vs);
        return 1;
    }

    if (g_heap.anim_mode == HEAP_ANIM_BUILD) {
        g_heap.build_cursor--;
        if (g_heap.build_cursor >= 0) {
            g_heap.anim_idx = g_heap.build_cursor;
            g_heap.swap_a = g_heap.build_cursor;
            g_heap.swap_b = -1;
            g_heap.selected_idx = g_heap.build_cursor;
            return 1;
        }
    }

    g_heap.anim_mode = HEAP_ANIM_NONE;
    return 1;
}

static void heap_flush_anim(void) {
    int guard = 0;
    while (g_heap.anim_mode != HEAP_ANIM_NONE && guard < 1024) {
        heap_anim_step();
        guard++;
    }
}

static int heap_insert(int val, int animated, unsigned now_ms) {
    heap_flush_anim();
    if (g_heap.size >= HEAP_MAX) return 0;
    int idx = g_heap.size++;
    g_heap.data[idx] = val;
    g_heap.selected_idx = idx;
    g_heap.swap_a = idx;
    g_heap.swap_b = -1;
    g_heap.anim_mode = HEAP_ANIM_UP;
    g_heap.anim_idx = idx;
    g_heap.next_step_ms = now_ms + 240u;
    if (!animated) heap_flush_anim();
    return 1;
}

static int heap_extract_min(int *out_val, int animated, unsigned now_ms) {
    heap_flush_anim();
    if (g_heap.size <= 0) return 0;
    int min_v = g_heap.data[0];
    if (out_val) *out_val = min_v;
    g_heap.last_popped = min_v;
    g_heap.has_popped = 1;
    g_heap.size--;
    if (g_heap.size > 0) {
        g_heap.data[0] = g_heap.data[g_heap.size];
        g_heap.selected_idx = 0;
        g_heap.swap_a = 0;
        g_heap.swap_b = -1;
        g_heap.anim_mode = HEAP_ANIM_DOWN;
        g_heap.anim_idx = 0;
        g_heap.next_step_ms = now_ms + 240u;
        if (!animated) heap_flush_anim();
    } else {
        g_heap.selected_idx = -1;
        g_heap.swap_a = -1;
        g_heap.swap_b = -1;
        g_heap.anim_mode = HEAP_ANIM_NONE;
    }
    return 1;
}

static void heap_build_from_array(const int *vals, int n, int animated, unsigned now_ms) {
    heap_clear();
    if (n > HEAP_MAX) n = HEAP_MAX;
    for (int i = 0; i < n; ++i) g_heap.data[i] = vals[i];
    g_heap.size = n;
    if (n > 1) {
        g_heap.build_cursor = (n / 2) - 1;
        g_heap.anim_idx = g_heap.build_cursor;
        g_heap.anim_mode = HEAP_ANIM_BUILD;
        g_heap.swap_a = g_heap.build_cursor;
        g_heap.swap_b = -1;
        g_heap.selected_idx = g_heap.build_cursor;
        g_heap.next_step_ms = now_ms + 220u;
        if (!animated) heap_flush_anim();
    }
}

static void heap_load_default(void) {
    static const int init[11] = { 12, 24, 18, 45, 33, 52, 27, 68, 59, 41, 76 };
    heap_build_from_array(init, 11, 0, 0u);
    g_heap.swap_a = -1;
    g_heap.swap_b = -1;
    g_heap.selected_idx = 0;
}

static void heap_trigger_build_random(int animated, unsigned now_ms) {
    int arr[13];
    for (int i = 0; i < 13; ++i) arr[i] = vs_rand_range(5, 95);
    heap_build_from_array(arr, 13, animated, now_ms);
    vs_set_toast(animated ? "BUILD HEAP (FLOYD O(N) SIFT-DOWN)" : "RANDOMIZED MIN-HEAP", VS_VIOLET);
}

static void heap_action_insert_rand(unsigned now_ms) {
    if (g_heap.size >= 31) {
        vs_set_toast("HEAP DISPLAY LIMIT (31 NODES)", VS_WARN);
        return;
    }
    int v = vs_rand_range(2, 96);
    heap_insert(v, 1, now_ms);
    char msg[40];
    msg[0] = 0;
    vs_sappend(msg, (int)sizeof(msg), "HEAP INSERT ");
    vs_sappend_int(msg, (int)sizeof(msg), v);
    vs_sappend(msg, (int)sizeof(msg), " (SIFT UP)");
    vs_set_toast(msg, VS_CYAN);
}

static void heap_action_extract(unsigned now_ms) {
    int mv = 0;
    if (!heap_extract_min(&mv, 1, now_ms)) {
        vs_set_toast("MIN-HEAP IS EMPTY", VS_WARN);
        return;
    }
    char msg[40];
    msg[0] = 0;
    vs_sappend(msg, (int)sizeof(msg), "EXTRACT MIN = ");
    vs_sappend_int(msg, (int)sizeof(msg), mv);
    vs_sappend(msg, (int)sizeof(msg), " (SIFT DN)");
    vs_set_toast(msg, VS_AMBER);
}

static void heap_action_find_min(void) {
    if (g_heap.size <= 0) {
        vs_set_toast("MIN-HEAP IS EMPTY", VS_WARN);
        return;
    }
    /* Cycle highlight or spotlight root min */
    g_heap.selected_idx = (g_heap.selected_idx + 1) % g_heap.size;
    char msg[44];
    msg[0] = 0;
    vs_sappend(msg, (int)sizeof(msg), "INSPECT H[");
    vs_sappend_int(msg, (int)sizeof(msg), g_heap.selected_idx);
    vs_sappend(msg, (int)sizeof(msg), "] = ");
    vs_sappend_int(msg, (int)sizeof(msg), g_heap.data[g_heap.selected_idx]);
    vs_set_toast(msg, VS_CYAN);
}

static void heap_node_pos(int idx, int n, int *ox, int *oy) {
    int depth = 0;
    int t = idx + 1;
    while (t > 1) { t >>= 1; depth++; }
    int level_start = (1 << depth) - 1;
    int pos_in_level = idx - level_start;
    int level_cnt = 1 << depth;
    int x0 = 16, w = 270;
    *ox = x0 + ((pos_in_level * 2 + 1) * w) / (2 * level_cnt);
    int y_step = (n <= 15) ? 52 : 44;
    int y_base = (n <= 15) ? 94 : 88;
    *oy = y_base + depth * y_step;
}

static void render_heap_tab(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, AG_PANEL, AG_BORDER);

    /* Left Sub-panel: Linked Binary Tree */
    vs_grid_well(10, 55, 282, 280);
    ag_text(16, 60, "BINARY TREE", VS_CYAN);

    const char *st = "VALID MIN";
    unsigned st_col = VS_GREEN;
    if (g_heap.anim_mode == HEAP_ANIM_UP) { st = "SIFT UP"; st_col = VS_CYAN; }
    else if (g_heap.anim_mode == HEAP_ANIM_DOWN) { st = "SIFT DOWN"; st_col = VS_AMBER; }
    else if (g_heap.anim_mode == HEAP_ANIM_BUILD) { st = "BUILD HEAP"; st_col = VS_VIOLET; }
    int sw = ag_slen(st) * 6 + 6;
    vs_badge(288 - sw, 58, st, ag_blend(AG_WELL, st_col, 70), st_col, 0xffffffu);

    int r = (g_heap.size <= 15) ? 12 : 8;

    /* Check tree node clicks */
    if (clicked && ag_hit(mx, my, 10, 55, 282, 280)) {
        for (int i = 0; i < g_heap.size && i < 31; ++i) {
            int nx, ny;
            heap_node_pos(i, g_heap.size, &nx, &ny);
            int dx = mx - nx, dy = my - ny;
            if (dx * dx + dy * dy <= (r + 3) * (r + 3)) {
                g_heap.selected_idx = i;
                break;
            }
        }
    }

    if (g_heap.size == 0) {
        vs_text_center(151, 185, "EMPTY HEAP - INSERT OR BUILD", AG_MUTED);
    } else {
        int lim = ag_min(g_heap.size, 31);
        /* Draw edges */
        for (int i = 1; i < lim; ++i) {
            int p = (i - 1) / 2;
            int px, py, cx, cy;
            heap_node_pos(p, g_heap.size, &px, &py);
            heap_node_pos(i, g_heap.size, &cx, &cy);
            int is_swap = ((i == g_heap.swap_a && p == g_heap.swap_b) ||
                           (i == g_heap.swap_b && p == g_heap.swap_a));
            int is_rel = (g_heap.selected_idx == p || g_heap.selected_idx == i);
            unsigned col = is_swap ? VS_AMBER : (is_rel ? VS_CYAN : 0x3b4d6bu);
            vs_line_clip(px, py, cx, cy, 11, 56, 280, 278, col);
            if (is_swap) {
                vs_line_clip(px + 1, py, cx + 1, cy, 11, 56, 280, 278, VS_AMBER);
            }
        }
        /* Draw nodes */
        for (int i = 0; i < lim; ++i) {
            int nx, ny;
            heap_node_pos(i, g_heap.size, &nx, &ny);
            unsigned fill = VS_NODE_BG;
            unsigned bd = (i == 0) ? VS_GREEN : VS_CYAN;
            unsigned fg = AG_TEXT;
            int ring = (i == 0);

            if (i == g_heap.swap_a) {
                fill = VS_AMBER_DIM; bd = VS_AMBER; fg = 0xffffffu; ring = 1;
            } else if (i == g_heap.swap_b) {
                fill = VS_VIOLET_DIM; bd = VS_VIOLET; fg = 0xffffffu; ring = 1;
            } else if (i == g_heap.selected_idx) {
                fill = VS_CYAN_DIM; bd = VS_CYAN_BRT; fg = 0xffffffu; ring = 1;
            }

            char vbuf[10];
            ag_int_str(vbuf, g_heap.data[i]);
            vs_circle_node(nx, ny, r, fill, bd, ring, vbuf, fg);

            if (g_heap.size <= 15) {
                char ibuf[6];
                ag_int_str(ibuf, i);
                vs_text_center(nx, ny + r + 5, ibuf, AG_MUTED);
            }
        }
    }

    /* Bottom Formula Strip in Tree Box */
    ag_rect(11, 314, 280, 20, 0x0f1522u);
    ag_rect(11, 314, 280, 1, AG_BORDER);
    ag_text(16, 321, "P=(i-1)/2  L=2i+1  R=2i+2", AG_MUTED);
    if (g_heap.swap_a >= 0 && g_heap.swap_b >= 0) {
        char sp[22];
        sp[0] = 0;
        vs_sappend(sp, (int)sizeof(sp), "SWAP ");
        vs_sappend_int(sp, (int)sizeof(sp), g_heap.swap_a);
        vs_sappend(sp, (int)sizeof(sp), "<->");
        vs_sappend_int(sp, (int)sizeof(sp), g_heap.swap_b);
        ag_text(286 - ag_slen(sp) * 6, 321, sp, VS_AMBER);
    }

    /* Right Sub-panel: Contiguous Backing Array */
    ag_panel(296, 55, 150, 280, AG_WELL, AG_BORDER);
    ag_text(302, 60, "ARRAY H[0..N-1]", VS_GREEN);
    ag_rect(297, 71, 148, 1, AG_BORDER);

    if (g_heap.size <= 15) {
        int sel = g_heap.selected_idx;
        int sel_p = (sel > 0) ? (sel - 1) / 2 : -1;
        int sel_l = (sel >= 0 && 2 * sel + 1 < g_heap.size) ? 2 * sel + 1 : -1;
        int sel_r = (sel >= 0 && 2 * sel + 2 < g_heap.size) ? 2 * sel + 2 : -1;

        for (int i = 0; i < 15; ++i) {
            int ry = 75 + i * 16;
            if (clicked && i < g_heap.size && ag_hit(mx, my, 300, ry, 134, 14)) {
                g_heap.selected_idx = i;
            }
            unsigned bg = (i < g_heap.size) ? 0x131b2bu : 0x0d111au;
            unsigned bd = AG_BORDER;
            if (i == g_heap.swap_a) { bg = VS_AMBER_DIM; bd = VS_AMBER; }
            else if (i == g_heap.swap_b) { bg = VS_VIOLET_DIM; bd = VS_VIOLET; }
            else if (i == sel) { bg = VS_CYAN_DIM; bd = VS_CYAN; }
            else if (i == 0 && g_heap.size > 0) { bd = VS_GREEN; }

            ag_panel(301, ry, 132, 14, bg, bd);

            char idx_s[6];
            idx_s[0] = (char)('0' + (i / 10));
            idx_s[1] = (char)('0' + (i % 10));
            idx_s[2] = 0;
            ag_text(304, ry + 3, idx_s, AG_MUTED);

            if (i < g_heap.size) {
                char vs[8];
                ag_int_str(vs, g_heap.data[i]);
                ag_text(320, ry + 3, vs, (i == 0) ? VS_GREEN_BRT : AG_TEXT);

                int bar_w = ag_clamp((g_heap.data[i] * 54) / 100, 2, 54);
                unsigned bc = (i == g_heap.swap_a) ? VS_AMBER :
                              (i == g_heap.swap_b) ? VS_VIOLET :
                              (i == 0) ? VS_GREEN : VS_CYAN;
                ag_rect(342, ry + 4, bar_w, 6, bc);

                const char *tag = (const char *)0;
                unsigned tcol = AG_MUTED;
                if (i == g_heap.swap_a || i == g_heap.swap_b) { tag = "SWP"; tcol = VS_AMBER_BRT; }
                else if (i == 0) { tag = "MIN"; tcol = VS_GREEN_BRT; }
                else if (i == sel_p) { tag = "PAR"; tcol = VS_CYAN_BRT; }
                else if (i == sel_l) { tag = "LCH"; tcol = VS_TEAL; }
                else if (i == sel_r) { tag = "RCH"; tcol = VS_TEAL; }
                if (tag) ag_text(404, ry + 3, tag, tcol);
            } else {
                ag_text(320, ry + 3, "---", 0x33415cu);
            }
        }

        /* Swap connector bracket in right gutter */
        if (g_heap.swap_a >= 0 && g_heap.swap_b >= 0 &&
            g_heap.swap_a < 15 && g_heap.swap_b < 15) {
            int ya = 75 + g_heap.swap_a * 16 + 7;
            int yb = 75 + g_heap.swap_b * 16 + 7;
            int y0 = ag_min(ya, yb), y1 = ag_max(ya, yb);
            ag_line(433, ya, 441, ya, VS_AMBER);
            ag_line(433, yb, 441, yb, VS_VIOLET);
            ag_line(441, y0, 441, y1, VS_AMBER);
        }
    } else {
        /* Compact 2-column array grid for 16..31 elements */
        for (int i = 0; i < 31; ++i) {
            int col = i / 16;
            int row = i % 16;
            int cx = 300 + col * 72;
            int cy = 75 + row * 16;
            if (clicked && i < g_heap.size && ag_hit(mx, my, cx, cy, 69, 14)) {
                g_heap.selected_idx = i;
            }
            unsigned bg = (i < g_heap.size) ? 0x131b2bu : 0x0d111au;
            unsigned bd = AG_BORDER;
            if (i == g_heap.swap_a) { bg = VS_AMBER_DIM; bd = VS_AMBER; }
            else if (i == g_heap.swap_b) { bg = VS_VIOLET_DIM; bd = VS_VIOLET; }
            else if (i == g_heap.selected_idx) { bg = VS_CYAN_DIM; bd = VS_CYAN; }
            ag_panel(cx, cy, 69, 14, bg, bd);
            char cell[12];
            cell[0] = 0;
            vs_sappend_int(cell, (int)sizeof(cell), i);
            vs_sappend(cell, (int)sizeof(cell), ":");
            if (i < g_heap.size) vs_sappend_int(cell, (int)sizeof(cell), g_heap.data[i]);
            else vs_sappend(cell, (int)sizeof(cell), "--");
            ag_text_clip(cx + 3, cy + 3, 63, cell, (i == 0 && g_heap.size > 0) ? VS_GREEN_BRT : AG_TEXT);
        }
    }

    /* Right Inspector */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* Metrics */
    ag_panel(ix, 56, iw, 46, AG_WELL, AG_BORDER);
    char hm1[32], hm2[32], hm3[32];
    hm1[0] = 0; hm2[0] = 0; hm3[0] = 0;
    vs_sappend(hm1, (int)sizeof(hm1), "SIZE:");
    vs_sappend_int(hm1, (int)sizeof(hm1), g_heap.size);
    vs_sappend(hm1, (int)sizeof(hm1), "  SWAPS:");
    vs_sappend_int(hm1, (int)sizeof(hm1), g_heap.swap_total);
    ag_text(ix + 5, 61, hm1, AG_TEXT);

    vs_sappend(hm2, (int)sizeof(hm2), "MIN ROOT: ");
    if (g_heap.size > 0) vs_sappend_int(hm2, (int)sizeof(hm2), g_heap.data[0]);
    else vs_sappend(hm2, (int)sizeof(hm2), "--");
    ag_text(ix + 5, 74, hm2, VS_GREEN_BRT);

    vs_sappend(hm3, (int)sizeof(hm3), "LAST POP: ");
    if (g_heap.has_popped) vs_sappend_int(hm3, (int)sizeof(hm3), g_heap.last_popped);
    else vs_sappend(hm3, (int)sizeof(hm3), "--");
    ag_text(ix + 5, 87, hm3, VS_AMBER);

    /* Action Buttons */
    if (ag_button(ix, 108, iw, 19, "INSERT RAND (I)", 0, VS_CYAN, clicked, mx, my)) {
        heap_action_insert_rand(now_ms);
    }
    if (ag_button(ix, 130, iw, 19, "EXTRACT MIN (X)", 0, VS_AMBER, clicked, mx, my)) {
        heap_action_extract(now_ms);
    }
    if (ag_button(ix, 152, iw, 19, "BUILD HEAP (B)", 0, VS_VIOLET, clicked, mx, my)) {
        heap_trigger_build_random(1, now_ms);
    }
    if (ag_button(ix, 174, 81, 18, "RANDOM (R)", 0, VS_TEAL, clicked, mx, my)) {
        heap_trigger_build_random(0, now_ms);
    }
    if (ag_button(ix + 85, 174, 81, 18, "CLEAR (C)", 0, VS_ROSE, clicked, mx, my)) {
        heap_clear();
        vs_set_toast("CLEARED MIN-HEAP", VS_ROSE);
    }

    /* Selected Index Relations Card */
    ag_panel(ix, 197, iw, 38, AG_WELL, AG_BORDER);
    if (g_heap.selected_idx >= 0 && g_heap.selected_idx < g_heap.size) {
        int s = g_heap.selected_idx;
        char s1[32], s2[32];
        s1[0] = 0; s2[0] = 0;
        vs_sappend(s1, (int)sizeof(s1), "H[");
        vs_sappend_int(s1, (int)sizeof(s1), s);
        vs_sappend(s1, (int)sizeof(s1), "]=");
        vs_sappend_int(s1, (int)sizeof(s1), g_heap.data[s]);
        vs_sappend(s1, (int)sizeof(s1), "  P=");
        if (s > 0) vs_sappend_int(s1, (int)sizeof(s1), (s - 1) / 2);
        else vs_sappend(s1, (int)sizeof(s1), "-");
        ag_text(ix + 5, 203, s1, VS_CYAN_BRT);

        vs_sappend(s2, (int)sizeof(s2), "L=");
        if (2 * s + 1 < g_heap.size) vs_sappend_int(s2, (int)sizeof(s2), g_heap.data[2 * s + 1]);
        else vs_sappend(s2, (int)sizeof(s2), "-");
        vs_sappend(s2, (int)sizeof(s2), "   R=");
        if (2 * s + 2 < g_heap.size) vs_sappend_int(s2, (int)sizeof(s2), g_heap.data[2 * s + 2]);
        else vs_sappend(s2, (int)sizeof(s2), "-");
        ag_text(ix + 5, 218, s2, VS_TEAL);
    } else {
        ag_text(ix + 5, 211, "Click node/cell to inspect", AG_MUTED);
    }

    /* Swap Trace Log */
    ag_panel(ix, 240, iw, 95, AG_WELL, AG_BORDER);
    ag_text(ix + 5, 245, "SIFT SWAP LOG", VS_AMBER);
    ag_rect(ix + 1, 255, iw - 2, 1, AG_BORDER);
    if (g_heap.log_count == 0) {
        ag_text(ix + 6, 274, "Insert or Extract to", AG_MUTED);
        ag_text(ix + 6, 287, "watch sift swaps live.", AG_MUTED);
    } else {
        int show = ag_min(g_heap.log_count, 5);
        for (int i = 0; i < show; ++i) {
            HeapSwapLog *e = &g_heap.log[i];
            int ly = 260 + i * 14;
            unsigned col = (e->dir == 1) ? VS_CYAN : VS_AMBER;
            vs_badge(ix + 4, ly, e->dir == 1 ? "UP" : "DN",
                     ag_blend(AG_WELL, col, 65), col, 0xffffffu);
            char txt[28];
            txt[0] = 0;
            vs_sappend(txt, (int)sizeof(txt), "[");
            vs_sappend_int(txt, (int)sizeof(txt), e->a);
            vs_sappend(txt, (int)sizeof(txt), "<>");
            vs_sappend_int(txt, (int)sizeof(txt), e->b);
            vs_sappend(txt, (int)sizeof(txt), "] ");
            vs_sappend_int(txt, (int)sizeof(txt), e->va);
            vs_sappend(txt, (int)sizeof(txt), ",");
            vs_sappend_int(txt, (int)sizeof(txt), e->vb);
            ag_text_clip(ix + 25, ly + 2, iw - 28, txt, i == 0 ? AG_TEXT : AG_MUTED);
        }
    }
}

/* =========================================================================
 * STRUCTURE 3: HASH TABLE (16-BUCKET LINEAR PROBING VS SEPARATE CHAINING)
 * ========================================================================= */
#define HT_BUCKETS    16
#define HT_KEY_MAX    12
#define HT_CHAIN_POOL 64

enum {
    HT_EMPTY     = 0,
    HT_OCCUPIED  = 1,
    HT_TOMBSTONE = 2
};

typedef struct {
    int state;
    char key[HT_KEY_MAX];
    int home;
    int probes;
} HtLpSlot;

typedef struct {
    int used;
    char key[HT_KEY_MAX];
    int next;
} HtChainNode;

typedef struct {
    HtLpSlot lp[HT_BUCKETS];
    int lp_count;
    int lp_tombstones;
    int lp_collisions;

    int ch_head[HT_BUCKETS];
    HtChainNode ch_pool[HT_CHAIN_POOL];
    int ch_count;
    int ch_collisions;

    char sel_key[HT_KEY_MAX];
    int next_pool_idx;

    /* Last operation visualization state */
    char last_op[12];
    char last_key[HT_KEY_MAX];
    int last_hash;
    int last_lp_probes;
    int last_ch_probes;
    int last_lp_found;
    int last_ch_found;
    int lp_trace[HT_BUCKETS];
    int lp_trace_len;
    int ch_hl_bucket;
    int ch_hl_node;
} HashState;

static HashState g_ht;

static const char *const g_ht_words[] = {
    "vfs", "tcp", "elf", "irq", "dma", "ipc", "tty", "gpu",
    "pci", "usb", "arp", "dns", "udp", "ssh", "tls", "cpu",
    "mmu", "idt", "gdt", "pit", "rtc", "ata", "ext", "fat",
    "net", "mem", "sys", "dev", "proc", "task", "pipe", "sock"
};
#define HT_WORD_COUNT 32

static unsigned ht_hash(const char *s) {
    unsigned h = 2166136261u;
    while (s && *s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h & (HT_BUCKETS - 1u);
}

static void ht_clear(void) {
    vu_memset(&g_ht, 0, sizeof(g_ht));
    for (int i = 0; i < HT_BUCKETS; ++i) g_ht.ch_head[i] = -1;
    for (int i = 0; i < HT_CHAIN_POOL; ++i) g_ht.ch_pool[i].next = -1;
    g_ht.last_hash = -1;
    g_ht.ch_hl_bucket = -1;
    g_ht.ch_hl_node = -1;
    ag_scpy(g_ht.last_op, "READY", (int)sizeof(g_ht.last_op));
}

static int ht_lp_search(const char *key, int *probes_out, int *slot_out) {
    int h = (int)ht_hash(key);
    g_ht.lp_trace_len = 0;
    for (int step = 0; step < HT_BUCKETS; ++step) {
        int idx = (h + step) & (HT_BUCKETS - 1);
        g_ht.lp_trace[g_ht.lp_trace_len++] = idx;
        if (g_ht.lp[idx].state == HT_EMPTY) {
            if (probes_out) *probes_out = step + 1;
            if (slot_out) *slot_out = -1;
            return 0;
        }
        if (g_ht.lp[idx].state == HT_OCCUPIED && ag_streq(g_ht.lp[idx].key, key)) {
            if (probes_out) *probes_out = step + 1;
            if (slot_out) *slot_out = idx;
            return 1;
        }
    }
    if (probes_out) *probes_out = HT_BUCKETS;
    if (slot_out) *slot_out = -1;
    return 0;
}

static int ht_ch_search(const char *key, int *probes_out, int *node_out) {
    int h = (int)ht_hash(key);
    int cur = g_ht.ch_head[h];
    int probes = 0;
    while (cur >= 0) {
        probes++;
        if (ag_streq(g_ht.ch_pool[cur].key, key)) {
            if (probes_out) *probes_out = probes;
            if (node_out) *node_out = cur;
            return 1;
        }
        cur = g_ht.ch_pool[cur].next;
    }
    if (probes_out) *probes_out = probes > 0 ? probes : 1;
    if (node_out) *node_out = -1;
    return 0;
}

static int ht_ch_alloc(const char *key) {
    for (int i = 0; i < HT_CHAIN_POOL; ++i) {
        if (!g_ht.ch_pool[i].used) {
            g_ht.ch_pool[i].used = 1;
            ag_scpy(g_ht.ch_pool[i].key, key, HT_KEY_MAX);
            g_ht.ch_pool[i].next = -1;
            return i;
        }
    }
    return -1;
}

static int ht_insert(const char *key) {
    if (!key || !key[0]) return 0;
    int h = (int)ht_hash(key);
    ag_scpy(g_ht.last_op, "INSERT", (int)sizeof(g_ht.last_op));
    ag_scpy(g_ht.last_key, key, HT_KEY_MAX);
    ag_scpy(g_ht.sel_key, key, HT_KEY_MAX);
    g_ht.last_hash = h;

    /* 1. Linear Probing insert */
    g_ht.lp_trace_len = 0;
    int first_tomb = -1;
    int lp_slot = -1;
    int lp_dup = 0;
    int lp_probes = 0;
    for (int step = 0; step < HT_BUCKETS; ++step) {
        int idx = (h + step) & (HT_BUCKETS - 1);
        g_ht.lp_trace[g_ht.lp_trace_len++] = idx;
        lp_probes = step + 1;
        if (g_ht.lp[idx].state == HT_OCCUPIED) {
            if (ag_streq(g_ht.lp[idx].key, key)) {
                lp_dup = 1;
                lp_slot = idx;
                break;
            }
        } else if (g_ht.lp[idx].state == HT_TOMBSTONE) {
            if (first_tomb < 0) first_tomb = idx;
        } else {
            lp_slot = (first_tomb >= 0) ? first_tomb : idx;
            break;
        }
    }
    if (!lp_dup && lp_slot < 0 && first_tomb >= 0) lp_slot = first_tomb;

    int lp_ok = 0;
    if (!lp_dup && lp_slot >= 0) {
        if (g_ht.lp[lp_slot].state == HT_TOMBSTONE && g_ht.lp_tombstones > 0) {
            g_ht.lp_tombstones--;
        }
        int dist = ((lp_slot - h) & (HT_BUCKETS - 1)) + 1;
        if (lp_slot != h) g_ht.lp_collisions++;
        g_ht.lp[lp_slot].state = HT_OCCUPIED;
        ag_scpy(g_ht.lp[lp_slot].key, key, HT_KEY_MAX);
        g_ht.lp[lp_slot].home = h;
        g_ht.lp[lp_slot].probes = dist;
        g_ht.lp_count++;
        lp_probes = dist;
        lp_ok = 1;
    }
    g_ht.last_lp_probes = lp_probes;
    g_ht.last_lp_found = lp_ok || lp_dup;

    /* 2. Separate Chaining insert */
    g_ht.ch_hl_bucket = h;
    g_ht.ch_hl_node = -1;
    int cur = g_ht.ch_head[h];
    int prev = -1;
    int ch_probes = 0;
    int ch_dup = 0;
    while (cur >= 0) {
        ch_probes++;
        if (ag_streq(g_ht.ch_pool[cur].key, key)) {
            ch_dup = 1;
            g_ht.ch_hl_node = cur;
            break;
        }
        prev = cur;
        cur = g_ht.ch_pool[cur].next;
    }
    int ch_ok = 0;
    if (!ch_dup) {
        int nid = ht_ch_alloc(key);
        if (nid >= 0) {
            if (prev < 0) {
                g_ht.ch_head[h] = nid;
            } else {
                g_ht.ch_pool[prev].next = nid;
                g_ht.ch_collisions++;
            }
            g_ht.ch_count++;
            g_ht.ch_hl_node = nid;
            ch_probes++;
            ch_ok = 1;
        }
    }
    g_ht.last_ch_probes = ch_probes;
    g_ht.last_ch_found = ch_ok || ch_dup;
    return lp_ok || ch_ok;
}

static int ht_search(const char *key) {
    if (!key || !key[0]) return 0;
    ag_scpy(g_ht.last_op, "SEARCH", (int)sizeof(g_ht.last_op));
    ag_scpy(g_ht.last_key, key, HT_KEY_MAX);
    ag_scpy(g_ht.sel_key, key, HT_KEY_MAX);
    g_ht.last_hash = (int)ht_hash(key);
    g_ht.ch_hl_bucket = g_ht.last_hash;

    int lp_p = 0, lp_s = -1;
    int ch_p = 0, ch_n = -1;
    g_ht.last_lp_found = ht_lp_search(key, &lp_p, &lp_s);
    g_ht.last_ch_found = ht_ch_search(key, &ch_p, &ch_n);
    g_ht.last_lp_probes = lp_p;
    g_ht.last_ch_probes = ch_p;
    g_ht.ch_hl_node = ch_n;
    return g_ht.last_lp_found || g_ht.last_ch_found;
}

static int ht_delete(const char *key) {
    if (!key || !key[0]) return 0;
    ag_scpy(g_ht.last_op, "DELETE", (int)sizeof(g_ht.last_op));
    ag_scpy(g_ht.last_key, key, HT_KEY_MAX);
    g_ht.last_hash = (int)ht_hash(key);
    g_ht.ch_hl_bucket = g_ht.last_hash;
    g_ht.ch_hl_node = -1;

    int lp_p = 0, lp_s = -1;
    int lp_del = 0;
    if (ht_lp_search(key, &lp_p, &lp_s) && lp_s >= 0) {
        g_ht.lp[lp_s].state = HT_TOMBSTONE;
        g_ht.lp[lp_s].probes = 0;
        g_ht.lp_count--;
        g_ht.lp_tombstones++;
        lp_del = 1;
    }
    g_ht.last_lp_probes = lp_p;
    g_ht.last_lp_found = lp_del;

    int h = g_ht.last_hash;
    int cur = g_ht.ch_head[h];
    int prev = -1;
    int ch_p = 0;
    int ch_del = 0;
    while (cur >= 0) {
        ch_p++;
        if (ag_streq(g_ht.ch_pool[cur].key, key)) {
            if (prev < 0) g_ht.ch_head[h] = g_ht.ch_pool[cur].next;
            else g_ht.ch_pool[prev].next = g_ht.ch_pool[cur].next;
            g_ht.ch_pool[cur].used = 0;
            g_ht.ch_pool[cur].next = -1;
            g_ht.ch_count--;
            ch_del = 1;
            break;
        }
        prev = cur;
        cur = g_ht.ch_pool[cur].next;
    }
    g_ht.last_ch_probes = ch_p > 0 ? ch_p : 1;
    g_ht.last_ch_found = ch_del;
    return lp_del || ch_del;
}

static const char *ht_pick_unused_word(void) {
    for (int i = 0; i < HT_WORD_COUNT; ++i) {
        int idx = (g_ht.next_pool_idx + i) % HT_WORD_COUNT;
        int p = 0, n = -1;
        if (!ht_ch_search(g_ht_words[idx], &p, &n)) {
            g_ht.next_pool_idx = (idx + 1) % HT_WORD_COUNT;
            return g_ht_words[idx];
        }
    }
    return (const char *)0;
}

static void ht_load_default(void) {
    ht_clear();
    for (int i = 0; i < 10; ++i) {
        ht_insert(g_ht_words[i]);
    }
    g_ht.next_pool_idx = 10;
    ht_search(g_ht_words[9]);
}

static void ht_load_cluster_demo(void) {
    /* Deliberately insert keys sharing hash buckets to highlight LP primary clustering */
    ht_clear();
    int target_b = vs_rand_range(2, 10);
    int placed = 0;
    char keybuf[HT_KEY_MAX];
    for (int k = 1; k < 200 && placed < 6; ++k) {
        keybuf[0] = 'k';
        ag_int_str(keybuf + 1, k);
        int h = (int)ht_hash(keybuf);
        if (h == target_b || h == ((target_b + 1) & 15)) {
            ht_insert(keybuf);
            placed++;
        }
    }
    /* Add a few normal keys */
    for (int i = 0; i < 4; ++i) {
        ht_insert(g_ht_words[i]);
    }
    ht_search(g_ht.sel_key);
    vs_set_toast("CLUSTER DEMO: LP PROBES VS CHAINING", VS_AMBER);
}

static void ht_randomize(void) {
    ht_clear();
    int start = vs_rand_range(0, HT_WORD_COUNT - 1);
    for (int i = 0; i < 10; ++i) {
        ht_insert(g_ht_words[(start + i * 3) % HT_WORD_COUNT]);
    }
    g_ht.next_pool_idx = (start + 10) % HT_WORD_COUNT;
    vs_set_toast("RANDOMIZED 16-BUCKET HASH TABLE", VS_TEAL);
}

static void ht_action_insert(void) {
    if (g_ht.lp_count >= HT_BUCKETS) {
        vs_set_toast("LP TABLE 100% FULL - RESET OR DEL", VS_ROSE);
        return;
    }
    const char *w = ht_pick_unused_word();
    if (!w) {
        vs_set_toast("WORD POOL EXHAUSTED", VS_WARN);
        return;
    }
    ht_insert(w);
    char msg[52];
    msg[0] = 0;
    vs_sappend(msg, (int)sizeof(msg), "INS '");
    vs_sappend(msg, (int)sizeof(msg), w);
    vs_sappend(msg, (int)sizeof(msg), "' H=");
    vs_sappend_int(msg, (int)sizeof(msg), g_ht.last_hash);
    vs_sappend(msg, (int)sizeof(msg), " LP:");
    vs_sappend_int(msg, (int)sizeof(msg), g_ht.last_lp_probes);
    vs_sappend(msg, (int)sizeof(msg), "p CH:");
    vs_sappend_int(msg, (int)sizeof(msg), g_ht.last_ch_probes);
    vs_sappend(msg, (int)sizeof(msg), "p");
    vs_set_toast(msg, g_ht.last_lp_probes > 1 ? VS_AMBER : VS_GREEN);
}

static void ht_action_search(void) {
    if (!g_ht.sel_key[0]) {
        for (int i = 0; i < HT_BUCKETS; ++i) {
            if (g_ht.lp[i].state == HT_OCCUPIED) {
                ag_scpy(g_ht.sel_key, g_ht.lp[i].key, HT_KEY_MAX);
                break;
            }
        }
    }
    if (!g_ht.sel_key[0]) {
        vs_set_toast("HASH TABLE EMPTY", VS_WARN);
        return;
    }
    int found = ht_search(g_ht.sel_key);
    char msg[52];
    msg[0] = 0;
    vs_sappend(msg, (int)sizeof(msg), found ? "FIND '" : "MISS '");
    vs_sappend(msg, (int)sizeof(msg), g_ht.sel_key);
    vs_sappend(msg, (int)sizeof(msg), "' LP:");
    vs_sappend_int(msg, (int)sizeof(msg), g_ht.last_lp_probes);
    vs_sappend(msg, (int)sizeof(msg), "p CH:");
    vs_sappend_int(msg, (int)sizeof(msg), g_ht.last_ch_probes);
    vs_sappend(msg, (int)sizeof(msg), "p");
    vs_set_toast(msg, found ? VS_CYAN : VS_ROSE);
}

static void ht_action_delete(void) {
    if (!g_ht.sel_key[0]) {
        for (int i = 0; i < HT_BUCKETS; ++i) {
            if (g_ht.lp[i].state == HT_OCCUPIED) {
                ag_scpy(g_ht.sel_key, g_ht.lp[i].key, HT_KEY_MAX);
                break;
            }
        }
    }
    if (!g_ht.sel_key[0]) {
        vs_set_toast("HASH TABLE EMPTY", VS_WARN);
        return;
    }
    char target[HT_KEY_MAX];
    ag_scpy(target, g_ht.sel_key, HT_KEY_MAX);
    if (ht_delete(target)) {
        char msg[44];
        msg[0] = 0;
        vs_sappend(msg, (int)sizeof(msg), "DEL '");
        vs_sappend(msg, (int)sizeof(msg), target);
        vs_sappend(msg, (int)sizeof(msg), "' (LP=TOMBSTONE)");
        vs_set_toast(msg, VS_AMBER);
        g_ht.sel_key[0] = 0;
    } else {
        vs_set_toast("KEY NOT IN TABLE", VS_ROSE);
    }
}

static unsigned ht_probe_color(int p) {
    if (p <= 1) return VS_GREEN;
    if (p == 2) return VS_CYAN;
    if (p <= 4) return VS_AMBER;
    return VS_ROSE;
}

static int ht_lp_in_trace(int bucket) {
    for (int i = 0; i < g_ht.lp_trace_len; ++i) {
        if (g_ht.lp_trace[i] == bucket) return i + 1;
    }
    return 0;
}

static void render_hash_tab(int clicked, int mx, int my) {
    ag_panel(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, AG_PANEL, AG_BORDER);

    /* Compute live averages and maxes */
    int lp_probe_sum = 0, lp_max_p = 0;
    for (int b = 0; b < HT_BUCKETS; ++b) {
        if (g_ht.lp[b].state == HT_OCCUPIED) {
            lp_probe_sum += g_ht.lp[b].probes;
            if (g_ht.lp[b].probes > lp_max_p) lp_max_p = g_ht.lp[b].probes;
        }
    }
    int ch_probe_sum = 0, ch_max_len = 0;
    for (int b = 0; b < HT_BUCKETS; ++b) {
        int len = 0;
        int cur = g_ht.ch_head[b];
        while (cur >= 0) {
            len++;
            ch_probe_sum += len;
            cur = g_ht.ch_pool[cur].next;
        }
        if (len > ch_max_len) ch_max_len = len;
    }

    /* LEFT TABLE: Linear Probing (16 buckets) */
    ag_panel(10, 55, 216, 280, AG_WELL, AG_BORDER);
    ag_text(15, 60, "LINEAR PROBING", VS_CYAN);
    char lpc[16];
    lpc[0] = 0;
    vs_sappend(lpc, (int)sizeof(lpc), "COL:");
    vs_sappend_int(lpc, (int)sizeof(lpc), g_ht.lp_collisions);
    ag_text(221 - ag_slen(lpc) * 6, 60, lpc, VS_AMBER);
    ag_text(15, 70, "B  KEY      H  PROBE LEN", AG_MUTED);
    ag_rect(11, 78, 214, 1, AG_BORDER);

    for (int b = 0; b < HT_BUCKETS; ++b) {
        int ry = 81 + b * 15;
        HtLpSlot *sl = &g_ht.lp[b];
        int tr = ht_lp_in_trace(b);

        if (clicked && sl->state == HT_OCCUPIED && ag_hit(mx, my, 13, ry, 210, 13)) {
            ht_search(sl->key);
            vs_set_toast("COMPARED PROBE LENGTHS", VS_CYAN);
        }

        unsigned rbg = 0x111724u;
        unsigned rbd = 0x222c42u;
        if (tr > 0) {
            int is_hit = (sl->state == HT_OCCUPIED && ag_streq(sl->key, g_ht.last_key));
            rbg = is_hit ? VS_GREEN_DIM : VS_AMBER_DIM;
            rbd = is_hit ? VS_GREEN : VS_AMBER;
        } else if (sl->state == HT_OCCUPIED && ag_streq(sl->key, g_ht.sel_key)) {
            rbg = VS_CYAN_DIM; rbd = VS_CYAN;
        }
        ag_panel(13, ry, 210, 13, rbg, rbd);

        char bs[4];
        bs[0] = (char)('0' + b / 10);
        bs[1] = (char)('0' + b % 10);
        bs[2] = 0;
        ag_text(16, ry + 3, bs, (b == g_ht.last_hash) ? VS_CYAN_BRT : AG_MUTED);

        if (sl->state == HT_OCCUPIED) {
            ag_text_clip(33, ry + 3, 50, sl->key, AG_TEXT);
            char hs[5];
            hs[0] = 'h';
            hs[1] = (char)('0' + sl->home / 10);
            hs[2] = (char)('0' + sl->home % 10);
            hs[3] = 0;
            ag_text(86, ry + 3, hs, (sl->home != b) ? VS_AMBER : 0x4b5c7bu);

            int p = sl->probes;
            int bw = ag_clamp(p * 11, 6, 86);
            unsigned pc = ht_probe_color(p);
            ag_rect(112, ry + 3, bw, 7, pc);
            char ps[6];
            ag_int_str(ps, p);
            vs_sappend_ch(ps, (int)sizeof(ps), 'p');
            ag_text(203, ry + 3, ps, pc);
        } else if (sl->state == HT_TOMBSTONE) {
            ag_text(33, ry + 3, "<DEL>", VS_ROSE);
            ag_text(112, ry + 3, "tombstone", 0x5d3746u);
        } else {
            ag_text(33, ry + 3, "---", 0x2e3a54u);
        }
    }

    int lp_avg10 = g_ht.lp_count > 0 ? (lp_probe_sum * 10) / g_ht.lp_count : 0;
    char lpsum[36];
    lpsum[0] = 0;
    vs_sappend(lpsum, (int)sizeof(lpsum), "AVG:");
    vs_sappend_int(lpsum, (int)sizeof(lpsum), lp_avg10 / 10);
    vs_sappend(lpsum, (int)sizeof(lpsum), ".");
    vs_sappend_int(lpsum, (int)sizeof(lpsum), lp_avg10 % 10);
    vs_sappend(lpsum, (int)sizeof(lpsum), "p  MAX:");
    vs_sappend_int(lpsum, (int)sizeof(lpsum), lp_max_p);
    vs_sappend(lpsum, (int)sizeof(lpsum), "p");
    ag_text(16, 324, lpsum, VS_CYAN);

    /* RIGHT TABLE: Separate Chaining (16 buckets) */
    ag_panel(230, 55, 216, 280, AG_WELL, AG_BORDER);
    ag_text(235, 60, "SEPARATE CHAINING", VS_TEAL);
    char chc[16];
    chc[0] = 0;
    vs_sappend(chc, (int)sizeof(chc), "COL:");
    vs_sappend_int(chc, (int)sizeof(chc), g_ht.ch_collisions);
    ag_text(441 - ag_slen(chc) * 6, 60, chc, VS_AMBER);
    ag_text(235, 70, "B  LINKED CHAIN          LEN", AG_MUTED);
    ag_rect(231, 78, 214, 1, AG_BORDER);

    for (int b = 0; b < HT_BUCKETS; ++b) {
        int ry = 81 + b * 15;
        int is_hl_b = (b == g_ht.ch_hl_bucket);
        ag_panel(233, ry, 210, 13, is_hl_b ? 0x152536u : 0x111724u,
                 is_hl_b ? VS_TEAL : 0x222c42u);

        char bs[4];
        bs[0] = (char)('0' + b / 10);
        bs[1] = (char)('0' + b % 10);
        bs[2] = 0;
        ag_text(236, ry + 3, bs, is_hl_b ? VS_TEAL : AG_MUTED);

        int cur = g_ht.ch_head[b];
        int cx = 252;
        int clen = 0;
        while (cur >= 0) {
            clen++;
            int is_hit = (cur == g_ht.ch_hl_node);
            if (clen <= 3 && cx + 36 <= 394) {
                int bw = ag_clamp(ag_slen(g_ht.ch_pool[cur].key) * 6 + 6, 24, 38);
                if (clicked && ag_hit(mx, my, cx, ry + 1, bw, 11)) {
                    ht_search(g_ht.ch_pool[cur].key);
                    vs_set_toast("COMPARED PROBE LENGTHS", VS_TEAL);
                }
                ag_panel(cx, ry + 1, bw, 11,
                         is_hit ? VS_GREEN_DIM : 0x1a263cu,
                         is_hit ? VS_GREEN : VS_TEAL);
                ag_text_clip(cx + 3, ry + 3, bw - 4, g_ht.ch_pool[cur].key,
                             is_hit ? 0xffffffu : AG_TEXT);
                if (g_ht.ch_pool[cur].next >= 0 && clen < 3) {
                    vs_arrow_h(cx + bw, ry + 6, cx + bw + 6, VS_TEAL);
                }
                cx += bw + 7;
            }
            cur = g_ht.ch_pool[cur].next;
        }
        if (clen == 0) {
            ag_text(254, ry + 3, "null", 0x2e3a54u);
        } else if (clen > 3) {
            char ov[6];
            ov[0] = '+';
            ag_int_str(ov + 1, clen - 3);
            ag_text(380, ry + 3, ov, VS_AMBER);
        }

        /* Right-aligned chain probe bar */
        if (clen > 0) {
            int pbw = ag_clamp(clen * 8, 6, 30);
            unsigned pc = ht_probe_color(clen);
            ag_rect(399, ry + 3, pbw, 7, pc);
            char ls[4];
            ag_int_str(ls, clen);
            ag_text(433, ry + 3, ls, pc);
        } else {
            ag_text(433, ry + 3, "0", 0x33415cu);
        }
    }

    int ch_avg10 = g_ht.ch_count > 0 ? (ch_probe_sum * 10) / g_ht.ch_count : 0;
    char chsum[36];
    chsum[0] = 0;
    vs_sappend(chsum, (int)sizeof(chsum), "AVG:");
    vs_sappend_int(chsum, (int)sizeof(chsum), ch_avg10 / 10);
    vs_sappend(chsum, (int)sizeof(chsum), ".");
    vs_sappend_int(chsum, (int)sizeof(chsum), ch_avg10 % 10);
    vs_sappend(chsum, (int)sizeof(chsum), "p  MAX:");
    vs_sappend_int(chsum, (int)sizeof(chsum), ch_max_len);
    vs_sappend(chsum, (int)sizeof(chsum), "p");
    ag_text(236, 324, chsum, VS_TEAL);

    /* Right Inspector */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* Load Factor & Collisions Card */
    int load_pct = (g_ht.lp_count * 100) / HT_BUCKETS;
    unsigned lf_col = (load_pct < 50) ? VS_GREEN : (load_pct <= 75 ? VS_AMBER : VS_ROSE);

    ag_panel(ix, 56, iw, 72, AG_WELL, AG_BORDER);
    char lfs[32];
    lfs[0] = 0;
    vs_sappend(lfs, (int)sizeof(lfs), "LOAD: ");
    vs_sappend_int(lfs, (int)sizeof(lfs), load_pct);
    vs_sappend(lfs, (int)sizeof(lfs), "% (");
    vs_sappend_int(lfs, (int)sizeof(lfs), g_ht.lp_count);
    vs_sappend(lfs, (int)sizeof(lfs), "/16)");
    ag_text(ix + 5, 61, lfs, lf_col);

    ag_panel(ix + 5, 72, iw - 10, 10, 0x0b0f17u, AG_BORDER);
    int fill_w = ((iw - 12) * ag_clamp(load_pct, 0, 100)) / 100;
    if (fill_w > 0) ag_rect(ix + 6, 73, fill_w, 8, lf_col);

    char cs1[32], cs2[32], cs3[32];
    cs1[0] = 0; cs2[0] = 0; cs3[0] = 0;
    vs_sappend(cs1, (int)sizeof(cs1), "LP COL:");
    vs_sappend_int(cs1, (int)sizeof(cs1), g_ht.lp_collisions);
    vs_sappend(cs1, (int)sizeof(cs1), "  CH COL:");
    vs_sappend_int(cs1, (int)sizeof(cs1), g_ht.ch_collisions);
    ag_text(ix + 5, 88, cs1, VS_AMBER);

    vs_sappend(cs2, (int)sizeof(cs2), "LP TOMBSTONES: ");
    vs_sappend_int(cs2, (int)sizeof(cs2), g_ht.lp_tombstones);
    ag_text(ix + 5, 101, cs2, AG_MUTED);

    vs_sappend(cs3, (int)sizeof(cs3), "FNV1A(key) % 16");
    ag_text(ix + 5, 114, cs3, VS_CYAN);

    /* Controls */
    if (ag_button(ix, 134, iw, 19, "INSERT KEY (I)", 0, VS_GREEN, clicked, mx, my)) {
        ht_action_insert();
    }
    if (ag_button(ix, 156, 81, 18, "SEARCH (F)", 0, VS_CYAN, clicked, mx, my)) {
        ht_action_search();
    }
    if (ag_button(ix + 85, 156, 81, 18, "DELETE (X)", 0, VS_ROSE, clicked, mx, my)) {
        ht_action_delete();
    }
    if (ag_button(ix, 177, 81, 18, "CLUSTER", 0, VS_AMBER, clicked, mx, my)) {
        ht_load_cluster_demo();
    }
    if (ag_button(ix + 85, 177, 81, 18, "RESET (C)", 0, VS_ROSE, clicked, mx, my)) {
        ht_clear();
        vs_set_toast("HASH TABLES RESET TO 0%", VS_ROSE);
    }
    if (ag_button(ix, 198, iw, 18, "RANDOMIZE (R)", 0, VS_VIOLET, clicked, mx, my)) {
        ht_randomize();
    }

    /* Last Operation & Probe Comparison Card */
    ag_panel(ix, 222, iw, 113, AG_WELL, AG_BORDER);
    ag_text(ix + 5, 227, "PROBE COMPARISON", VS_CYAN);
    ag_rect(ix + 1, 237, iw - 2, 1, AG_BORDER);

    char op1[32], op2[32], op3[32], op4[32];
    op1[0] = 0; op2[0] = 0; op3[0] = 0; op4[0] = 0;
    vs_sappend(op1, (int)sizeof(op1), g_ht.last_op);
    vs_sappend(op1, (int)sizeof(op1), ": ");
    vs_sappend(op1, (int)sizeof(op1), g_ht.last_key[0] ? g_ht.last_key : "--");
    ag_text_clip(ix + 5, 243, iw - 10, op1, 0xffffffu);

    vs_sappend(op2, (int)sizeof(op2), "HOME BUCKET: ");
    if (g_ht.last_hash >= 0) vs_sappend_int(op2, (int)sizeof(op2), g_ht.last_hash);
    else vs_sappend(op2, (int)sizeof(op2), "--");
    ag_text(ix + 5, 256, op2, VS_CYAN);

    vs_sappend(op3, (int)sizeof(op3), "LINEAR PROBE: ");
    vs_sappend_int(op3, (int)sizeof(op3), g_ht.last_lp_probes);
    vs_sappend(op3, (int)sizeof(op3), "p");
    ag_text(ix + 5, 272, op3, ht_probe_color(g_ht.last_lp_probes));
    int b1 = ag_clamp(g_ht.last_lp_probes * 16, 4, iw - 12);
    ag_rect(ix + 5, 282, b1, 6, ht_probe_color(g_ht.last_lp_probes));

    vs_sappend(op4, (int)sizeof(op4), "CHAINING:     ");
    vs_sappend_int(op4, (int)sizeof(op4), g_ht.last_ch_probes);
    vs_sappend(op4, (int)sizeof(op4), "p");
    ag_text(ix + 5, 294, op4, ht_probe_color(g_ht.last_ch_probes));
    int b2 = ag_clamp(g_ht.last_ch_probes * 16, 4, iw - 12);
    ag_rect(ix + 5, 304, b2, 6, ht_probe_color(g_ht.last_ch_probes));

    ag_text(ix + 5, 319, "Click any bucket to probe", AG_MUTED);
}

/* =========================================================================
 * STRUCTURE 4: PREFIX TRIE (VIBEOS COMMAND AUTOCOMPLETE)
 * ========================================================================= */
#define TRIE_MAX_NODES   224
#define TRIE_WORD_MAX    20
#define TRIE_MATCH_MAX   32

typedef struct {
    int used;
    char ch;
    int parent;
    int child[26];
    int is_end;
    int pass_count;
    int depth;
    int row_fp;   /* fixed-point row (row * 16) */
    int x, y;
    int state;    /* 0=dim, 1=prefix path, 2=matched subtree */
} TrieNode;

typedef struct {
    TrieNode nodes[TRIE_MAX_NODES];
    int node_count;
    int word_count;
    int max_depth;
    int leaf_count;
    char query[TRIE_WORD_MAX];
    int query_len;
    int input_focus;
    int extra_idx;
    char matches[TRIE_MATCH_MAX][TRIE_WORD_MAX];
    int match_count;
} TrieState;

static TrieState g_trie;

static const char *const g_trie_preload[10] = {
    "vibe", "vpkg", "vibeos", "vibeui", "ssh",
    "sshd", "snapshot", "settings", "sysupdate", "soundcraft"
};

static const char *const g_trie_extras[10] = {
    "vpak", "sysdiag", "vibedb", "vibeide", "shell",
    "sort", "sound", "synth", "vim", "status"
};

static void trie_clear(void) {
    vu_memset(&g_trie, 0, sizeof(g_trie));
    for (int i = 0; i < TRIE_MAX_NODES; ++i) {
        g_trie.nodes[i].parent = -1;
        for (int c = 0; c < 26; ++c) g_trie.nodes[i].child[c] = -1;
    }
    g_trie.nodes[0].used = 1;
    g_trie.nodes[0].ch = '*';
    g_trie.nodes[0].parent = -1;
    g_trie.nodes[0].depth = 0;
    g_trie.node_count = 1;
}

static int trie_alloc_node(char ch, int parent, int depth) {
    for (int i = 1; i < TRIE_MAX_NODES; ++i) {
        if (!g_trie.nodes[i].used) {
            TrieNode *n = &g_trie.nodes[i];
            n->used = 1;
            n->ch = ch;
            n->parent = parent;
            n->is_end = 0;
            n->pass_count = 0;
            n->depth = depth;
            for (int c = 0; c < 26; ++c) n->child[c] = -1;
            g_trie.node_count++;
            return i;
        }
    }
    return -1;
}

static int trie_search_exact(const char *word) {
    if (!word || !word[0]) return -1;
    int cur = 0;
    for (int i = 0; word[i]; ++i) {
        char c = vu_tolower(word[i]);
        if (c < 'a' || c > 'z') return -1;
        int nxt = g_trie.nodes[cur].child[c - 'a'];
        if (nxt < 0) return -1;
        cur = nxt;
    }
    return g_trie.nodes[cur].is_end ? cur : -1;
}

static int trie_insert(const char *word) {
    if (!word || !word[0]) return 0;
    /* Validate lowercase alpha & length */
    int len = 0;
    while (word[len]) {
        char c = vu_tolower(word[len]);
        if (c < 'a' || c > 'z') return 0;
        len++;
        if (len >= TRIE_WORD_MAX - 1) return 0;
    }
    if (trie_search_exact(word) >= 0) return 0;

    int cur = 0;
    g_trie.nodes[0].pass_count++;
    for (int i = 0; i < len; ++i) {
        char c = vu_tolower(word[i]);
        int ci = c - 'a';
        int nxt = g_trie.nodes[cur].child[ci];
        if (nxt < 0) {
            nxt = trie_alloc_node(c, cur, i + 1);
            if (nxt < 0) return 0;
            g_trie.nodes[cur].child[ci] = nxt;
        }
        cur = nxt;
        g_trie.nodes[cur].pass_count++;
    }
    g_trie.nodes[cur].is_end = 1;
    g_trie.word_count++;
    return 1;
}

static int trie_delete(const char *word) {
    int end_node = trie_search_exact(word);
    if (end_node < 0) return 0;
    g_trie.nodes[end_node].is_end = 0;
    g_trie.word_count--;

    int cur = end_node;
    while (cur > 0) {
        int par = g_trie.nodes[cur].parent;
        g_trie.nodes[cur].pass_count--;
        if (g_trie.nodes[cur].pass_count <= 0) {
            int ci = g_trie.nodes[cur].ch - 'a';
            if (par >= 0 && ci >= 0 && ci < 26) {
                g_trie.nodes[par].child[ci] = -1;
            }
            g_trie.nodes[cur].used = 0;
            g_trie.nodes[cur].parent = -1;
            g_trie.node_count--;
        }
        cur = par;
    }
    if (g_trie.nodes[0].pass_count > 0) g_trie.nodes[0].pass_count--;
    return 1;
}

static int trie_layout_rec(int idx, int *next_leaf) {
    TrieNode *n = &g_trie.nodes[idx];
    if (n->depth > g_trie.max_depth) g_trie.max_depth = n->depth;
    int first_row = -1, last_row = -1;
    int has_child = 0;
    for (int c = 0; c < 26; ++c) {
        int ch = n->child[c];
        if (ch >= 0) {
            has_child = 1;
            int r = trie_layout_rec(ch, next_leaf);
            if (first_row < 0) first_row = r;
            last_row = r;
        }
    }
    if (!has_child) {
        int r = (*next_leaf) * 16;
        (*next_leaf)++;
        n->row_fp = r;
        return r;
    }
    n->row_fp = (first_row + last_row) / 2;
    return n->row_fp;
}

static void trie_mark_subtree_rec(int idx, int st) {
    if (idx < 0) return;
    if (g_trie.nodes[idx].state == 0) g_trie.nodes[idx].state = st;
    for (int c = 0; c < 26; ++c) {
        if (g_trie.nodes[idx].child[c] >= 0) {
            trie_mark_subtree_rec(g_trie.nodes[idx].child[c], st);
        }
    }
}

static void trie_collect_rec(int idx, char *buf, int len) {
    if (idx < 0 || g_trie.match_count >= TRIE_MATCH_MAX) return;
    TrieNode *n = &g_trie.nodes[idx];
    if (n->is_end) {
        buf[len] = 0;
        ag_scpy(g_trie.matches[g_trie.match_count], buf, TRIE_WORD_MAX);
        g_trie.match_count++;
    }
    if (len >= TRIE_WORD_MAX - 2) return;
    for (int c = 0; c < 26; ++c) {
        int ch = n->child[c];
        if (ch >= 0) {
            buf[len] = (char)('a' + c);
            trie_collect_rec(ch, buf, len + 1);
        }
    }
}

static void trie_recompute(void) {
    g_trie.max_depth = 0;
    g_trie.leaf_count = 0;
    g_trie.match_count = 0;
    for (int i = 0; i < TRIE_MAX_NODES; ++i) {
        g_trie.nodes[i].state = 0;
    }

    int leaves = 0;
    trie_layout_rec(0, &leaves);
    g_trie.leaf_count = leaves > 0 ? leaves : 1;

    int step_x = (g_trie.max_depth > 0) ? (396 / g_trie.max_depth) : 36;
    step_x = ag_clamp(step_x, 22, 38);

    for (int i = 0; i < TRIE_MAX_NODES; ++i) {
        if (!g_trie.nodes[i].used) continue;
        TrieNode *n = &g_trie.nodes[i];
        n->x = 26 + n->depth * step_x;
        if (n->x > 432) n->x = 432;
        n->y = 102 + ((n->row_fp + 8) * 221) / (g_trie.leaf_count * 16);
        n->y = ag_clamp(n->y, 105, 323);
    }

    /* Highlight live prefix path & collect matching words */
    int cur = 0;
    g_trie.nodes[0].state = 1;
    int valid_prefix = 1;
    char wbuf[TRIE_WORD_MAX];
    int wlen = 0;

    for (int i = 0; i < g_trie.query_len; ++i) {
        char c = vu_tolower(g_trie.query[i]);
        if (c < 'a' || c > 'z') { valid_prefix = 0; break; }
        int nxt = g_trie.nodes[cur].child[c - 'a'];
        if (nxt < 0) { valid_prefix = 0; break; }
        cur = nxt;
        g_trie.nodes[cur].state = 1;
        if (wlen < TRIE_WORD_MAX - 1) wbuf[wlen++] = c;
    }

    if (valid_prefix) {
        trie_mark_subtree_rec(cur, 2);
        trie_collect_rec(cur, wbuf, wlen);
    }
}

static void trie_set_query(const char *q) {
    g_trie.query_len = 0;
    g_trie.query[0] = 0;
    if (q) {
        for (int i = 0; q[i] && g_trie.query_len < TRIE_WORD_MAX - 2; ++i) {
            char c = vu_tolower(q[i]);
            if (c >= 'a' && c <= 'z') {
                g_trie.query[g_trie.query_len++] = c;
            }
        }
        g_trie.query[g_trie.query_len] = 0;
    }
    trie_recompute();
}

static void trie_load_preloaded(void) {
    trie_clear();
    for (int i = 0; i < 10; ++i) {
        trie_insert(g_trie_preload[i]);
    }
    trie_set_query("vib");
}

static void trie_set_prefix_from_node(int idx) {
    char rev[TRIE_WORD_MAX];
    int n = 0;
    int cur = idx;
    while (cur > 0 && n < TRIE_WORD_MAX - 1) {
        rev[n++] = g_trie.nodes[cur].ch;
        cur = g_trie.nodes[cur].parent;
    }
    char fwd[TRIE_WORD_MAX];
    for (int i = 0; i < n; ++i) fwd[i] = rev[n - 1 - i];
    fwd[n] = 0;
    trie_set_query(fwd);
}

static void trie_action_insert(void) {
    if (g_trie.query_len > 0 && trie_search_exact(g_trie.query) < 0) {
        if (trie_insert(g_trie.query)) {
            trie_recompute();
            char msg[44];
            msg[0] = 0;
            vs_sappend(msg, (int)sizeof(msg), "TRIE INSERTED '");
            vs_sappend(msg, (int)sizeof(msg), g_trie.query);
            vs_sappend(msg, (int)sizeof(msg), "'");
            vs_set_toast(msg, VS_GREEN);
            return;
        }
    }
    for (int i = 0; i < 10; ++i) {
        int idx = (g_trie.extra_idx + i) % 10;
        if (trie_search_exact(g_trie_extras[idx]) < 0) {
            g_trie.extra_idx = (idx + 1) % 10;
            trie_insert(g_trie_extras[idx]);
            trie_set_query(g_trie_extras[idx]);
            char msg[44];
            msg[0] = 0;
            vs_sappend(msg, (int)sizeof(msg), "TRIE ADDED '");
            vs_sappend(msg, (int)sizeof(msg), g_trie_extras[idx]);
            vs_sappend(msg, (int)sizeof(msg), "'");
            vs_set_toast(msg, VS_GREEN);
            return;
        }
    }
    vs_set_toast("TYPE NEW WORD IN PREFIX BOX TO ADD", VS_CYAN);
}

static void trie_action_delete(void) {
    if (g_trie.query_len > 0 && trie_search_exact(g_trie.query) >= 0) {
        char old[TRIE_WORD_MAX];
        ag_scpy(old, g_trie.query, TRIE_WORD_MAX);
        trie_delete(old);
        trie_recompute();
        char msg[44];
        msg[0] = 0;
        vs_sappend(msg, (int)sizeof(msg), "TRIE DELETED '");
        vs_sappend(msg, (int)sizeof(msg), old);
        vs_sappend(msg, (int)sizeof(msg), "'");
        vs_set_toast(msg, VS_AMBER);
        return;
    }
    if (g_trie.match_count > 0) {
        char old[TRIE_WORD_MAX];
        ag_scpy(old, g_trie.matches[g_trie.match_count - 1], TRIE_WORD_MAX);
        trie_delete(old);
        trie_recompute();
        char msg[44];
        msg[0] = 0;
        vs_sappend(msg, (int)sizeof(msg), "TRIE DELETED '");
        vs_sappend(msg, (int)sizeof(msg), old);
        vs_sappend(msg, (int)sizeof(msg), "'");
        vs_set_toast(msg, VS_AMBER);
        return;
    }
    vs_set_toast("NO MATCHING WORD TO DELETE", VS_WARN);
}

static void render_trie_tab(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, AG_PANEL, AG_BORDER);

    /* Top Live Prefix Search Bar */
    ag_panel(10, 55, 436, 24, AG_WELL, AG_BORDER);
    ag_text(16, 63, "PREFIX:", VS_CYAN);

    /* Clickable input box */
    if (clicked && ag_hit(mx, my, 62, 58, 206, 18)) {
        g_trie.input_focus = 1;
    } else if (clicked && !ag_hit(mx, my, 62, 58, 206, 18) &&
               !ag_hit(mx, my, PANEL_X + 6, 150, PANEL_W - 12, 18)) {
        g_trie.input_focus = 0;
    }

    ag_panel(62, 58, 206, 18, 0x090d14u, g_trie.input_focus ? VS_CYAN_BRT : AG_BORDER2);
    if (g_trie.query_len == 0 && !g_trie.input_focus) {
        ag_text(68, 63, "click or press F to type...", AG_MUTED);
    } else {
        ag_text_clip(68, 63, 190, g_trie.query, 0xffffffu);
        if (g_trie.input_focus && ((now_ms / 400u) & 1u) == 0u) {
            int cx = 68 + g_trie.query_len * 6;
            if (cx < 262) ag_rect(cx, 61, 2, 11, VS_CYAN);
        }
    }

    if (ag_button(272, 58, 32, 18, "ALL", g_trie.query_len == 0, VS_CYAN, clicked, mx, my)) {
        trie_set_query("");
    }

    char mpill[24];
    mpill[0] = 0;
    vs_sappend_int(mpill, (int)sizeof(mpill), g_trie.match_count);
    vs_sappend(mpill, (int)sizeof(mpill), " MATCH / ");
    vs_sappend_int(mpill, (int)sizeof(mpill), g_trie.word_count);
    unsigned mcol = g_trie.match_count > 0 ? VS_GREEN : VS_ROSE;
    ag_panel(308, 58, 134, 18, ag_blend(AG_WELL, mcol, 55), mcol);
    vs_text_center(375, 67, mpill, 0xffffffu);

    /* Branching Trie Tree Canvas */
    vs_grid_well(10, 83, 436, 252);
    ag_text(16, 87, "TRIE TREE (CLICK NODE)", VS_CYAN);
    ag_text(320, 87, "*=ROOT  RING=WORD", AG_MUTED);

    int r = (g_trie.leaf_count <= 11) ? 9 : 7;

    /* Handle clicks on Trie nodes */
    if (clicked && ag_hit(mx, my, 10, 83, 436, 252)) {
        for (int i = 0; i < TRIE_MAX_NODES; ++i) {
            if (!g_trie.nodes[i].used) continue;
            int dx = mx - g_trie.nodes[i].x;
            int dy = my - g_trie.nodes[i].y;
            if (dx * dx + dy * dy <= (r + 3) * (r + 3)) {
                trie_set_prefix_from_node(i);
                break;
            }
        }
    }

    if (g_trie.word_count == 0) {
        vs_circle_node(40, 208, 10, VS_CYAN_DIM, VS_CYAN, 1, "*", 0xffffffu);
        ag_text(64, 205, "EMPTY TRIE - PRESS R TO LOAD VIBEOS COMMANDS", AG_MUTED);
    } else {
        /* Draw edges parent -> child */
        for (int i = 1; i < TRIE_MAX_NODES; ++i) {
            if (!g_trie.nodes[i].used) continue;
            TrieNode *n = &g_trie.nodes[i];
            if (n->parent < 0) continue;
            TrieNode *p = &g_trie.nodes[n->parent];
            unsigned ecol = VS_SLATE;
            int thick = 0;
            if (n->state == 1) { ecol = VS_CYAN; thick = 1; }
            else if (n->state == 2) { ecol = VS_GREEN; }
            vs_line_clip(p->x, p->y, n->x, n->y, 11, 84, 434, 250, ecol);
            if (thick) {
                vs_line_clip(p->x, p->y + 1, n->x, n->y + 1, 11, 84, 434, 250, ecol);
            }
        }

        /* Draw nodes */
        for (int i = 0; i < TRIE_MAX_NODES; ++i) {
            if (!g_trie.nodes[i].used) continue;
            TrieNode *n = &g_trie.nodes[i];
            unsigned fill = 0x131a29u;
            unsigned bd = 0x3b4d6bu;
            unsigned fg = AG_MUTED;
            int ring = 0;

            if (n->state == 1) {
                fill = VS_CYAN_DIM;
                bd = n->is_end ? VS_GREEN_BRT : VS_CYAN_BRT;
                fg = 0xffffffu;
                ring = n->is_end ? 1 : 0;
            } else if (n->state == 2) {
                fill = n->is_end ? VS_GREEN_DIM : 0x132b24u;
                bd = n->is_end ? VS_GREEN_BRT : VS_GREEN;
                fg = 0xffffffu;
                ring = n->is_end ? 1 : 0;
            } else if (n->is_end) {
                fill = 0x14242au;
                bd = VS_TEAL_DIM;
                fg = AG_TEXT;
                ring = 1;
            }

            char chs[2];
            chs[0] = n->ch;
            chs[1] = 0;
            vs_circle_node(n->x, n->y, r, fill, bd, ring, chs, fg);
        }
    }

    /* Right Inspector */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* Stats Card */
    ag_panel(ix, 56, iw, 36, AG_WELL, AG_BORDER);
    char ts1[32], ts2[32];
    ts1[0] = 0; ts2[0] = 0;
    vs_sappend(ts1, (int)sizeof(ts1), "WORDS:");
    vs_sappend_int(ts1, (int)sizeof(ts1), g_trie.word_count);
    vs_sappend(ts1, (int)sizeof(ts1), "  NODES:");
    vs_sappend_int(ts1, (int)sizeof(ts1), g_trie.node_count);
    ag_text(ix + 5, 62, ts1, AG_TEXT);

    vs_sappend(ts2, (int)sizeof(ts2), "DEPTH:");
    vs_sappend_int(ts2, (int)sizeof(ts2), g_trie.max_depth);
    vs_sappend(ts2, (int)sizeof(ts2), "  MATCH:");
    vs_sappend_int(ts2, (int)sizeof(ts2), g_trie.match_count);
    ag_text(ix + 5, 76, ts2, VS_GREEN_BRT);

    /* Quick Prefix Chips */
    ag_text(ix, 97, "QUICK PREFIXES", AG_MUTED);
    static const char *const chips[8] = {
        "v", "vib", "s", "ss", "sn", "so", "sy", ""
    };
    static const char *const clab[8] = {
        "v", "vib", "s", "ss", "sn", "so", "sy", "ALL"
    };
    for (int i = 0; i < 8; ++i) {
        int cx = ix + (i & 3) * 42;
        int cy = 107 + (i >> 2) * 19;
        int act = ag_streq(g_trie.query, chips[i]);
        if (ag_button(cx, cy, 40, 16, clab[i], act, VS_CYAN, clicked, mx, my)) {
            trie_set_query(chips[i]);
        }
    }

    /* Controls */
    if (ag_button(ix, 150, iw, 18,
                  g_trie.input_focus ? "TYPING... (ENTER)" : "TYPE PREFIX (F)",
                  g_trie.input_focus, VS_CYAN, clicked, mx, my)) {
        g_trie.input_focus = !g_trie.input_focus;
    }
    if (ag_button(ix, 171, 81, 18, "INSERT (+)", 0, VS_GREEN, clicked, mx, my)) {
        trie_action_insert();
    }
    if (ag_button(ix + 85, 171, 81, 18, "DELETE (-)", 0, VS_ROSE, clicked, mx, my)) {
        trie_action_delete();
    }
    if (ag_button(ix, 192, 81, 18, "RELOAD (R)", 0, VS_VIOLET, clicked, mx, my)) {
        trie_load_preloaded();
        vs_set_toast("RELOADED 10 VIBEOS COMMANDS", VS_VIOLET);
    }
    if (ag_button(ix + 85, 192, 81, 18, "CLEAR (C)", 0, VS_ROSE, clicked, mx, my)) {
        trie_clear();
        trie_set_query("");
        vs_set_toast("CLEARED PREFIX TRIE", VS_ROSE);
    }

    /* Live Matched Commands List */
    ag_panel(ix, 215, iw, 120, AG_WELL, AG_BORDER);
    ag_text(ix + 5, 220, "MATCHED COMMANDS", VS_GREEN);
    ag_rect(ix + 1, 230, iw - 2, 1, AG_BORDER);

    if (g_trie.match_count == 0) {
        ag_text(ix + 8, 248, "No matching commands.", VS_ROSE);
        ag_text(ix + 8, 262, "Click INSERT (+) to", AG_MUTED);
        ag_text(ix + 8, 274, "add this word!", VS_CYAN);
    } else {
        int show = ag_min(g_trie.match_count, 8);
        for (int i = 0; i < show; ++i) {
            int my_row = 234 + i * 12;
            const char *w = g_trie.matches[i];
            int exact = ag_streq(w, g_trie.query);
            if (clicked && ag_hit(mx, my, ix + 2, my_row, iw - 4, 11)) {
                trie_set_query(w);
            }
            if (exact) ag_rect(ix + 2, my_row - 1, iw - 4, 11, VS_GREEN_DIM);
            /* Prefix chars in cyan, completion suffix in bright green/white */
            int plen = g_trie.query_len;
            int px = ix + 6;
            for (int k = 0; w[k] && px < ix + iw - 10; ++k) {
                unsigned ccol = (k < plen) ? VS_CYAN_BRT : (exact ? 0xffffffu : VS_GREEN_BRT);
                ag_char(px, my_row + 1, w[k], ccol, 1);
                px += 6;
            }
        }
        if (g_trie.match_count > 8) {
            char more[20];
            more[0] = '+';
            ag_int_str(more + 1, g_trie.match_count - 8);
            vs_sappend(more, (int)sizeof(more), " more...");
            ag_text(ix + 6, 326, more, AG_MUTED);
        }
    }
}

/* =========================================================================
 * BMP EXPORT & SHARED STUDIO CHROME
 * ========================================================================= */
static long vs_export_bmp(const char *explicit_path, char *saved_out, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, 0, 0, AG_W, AG_H);
        if (rc >= 0 && saved_out) ag_scpy(saved_out, explicit_path, saved_cap);
        return rc;
    }
    const char *base = "/home/user/vibestruct.bmp";
    long rc = ag_save_bmp_region(base, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        if (saved_out) ag_scpy(saved_out, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            vs_sappend(alt, (int)sizeof(alt), "/home/user/vibestruct-");
            vs_sappend_int(alt, (int)sizeof(alt), n);
            vs_sappend(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, 0, 0, AG_W, AG_H);
            if (rc >= 0) {
                if (saved_out) ag_scpy(saved_out, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void vs_trigger_interactive_bmp(void) {
    char saved[48];
    saved[0] = 0;
    long rc = vs_export_bmp((const char *)0, saved, (int)sizeof(saved));
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        vs_sappend(msg, (int)sizeof(msg), "SAVED ");
        vs_sappend(msg, (int)sizeof(msg), saved);
        vs_set_toast(msg, VS_GREEN);
    } else {
        vs_sappend(msg, (int)sizeof(msg), "BMP ERR (");
        vs_sappend_int(msg, (int)sizeof(msg), rc);
        vs_sappend(msg, (int)sizeof(msg), ")");
        vs_set_toast(msg, VS_ROSE);
    }
}

static void vs_dispatch_insert(unsigned now_ms) {
    if (g_tab == TAB_AVL) avl_action_insert();
    else if (g_tab == TAB_HEAP) heap_action_insert_rand(now_ms);
    else if (g_tab == TAB_HASH) ht_action_insert();
    else trie_action_insert();
}

static void vs_dispatch_delete(unsigned now_ms) {
    if (g_tab == TAB_AVL) avl_action_delete();
    else if (g_tab == TAB_HEAP) heap_action_extract(now_ms);
    else if (g_tab == TAB_HASH) ht_action_delete();
    else trie_action_delete();
}

static void vs_dispatch_search(void) {
    if (g_tab == TAB_AVL) avl_action_search();
    else if (g_tab == TAB_HEAP) heap_action_find_min();
    else if (g_tab == TAB_HASH) ht_action_search();
    else {
        g_trie.input_focus = 1;
        vs_set_toast("TYPE PREFIX (A-Z) TO FILTER TRIE", VS_CYAN);
    }
}

static void vs_dispatch_randomize(unsigned now_ms) {
    if (g_tab == TAB_AVL) {
        avl_randomize();
        vs_set_toast("RANDOMIZED AVL TREE", VS_TEAL);
    } else if (g_tab == TAB_HEAP) {
        heap_trigger_build_random(1, now_ms);
    } else if (g_tab == TAB_HASH) {
        ht_randomize();
    } else {
        trie_load_preloaded();
        vs_set_toast("RELOADED 10 VIBEOS COMMANDS", VS_VIOLET);
    }
}

static void vs_dispatch_clear(void) {
    if (g_tab == TAB_AVL) {
        avl_clear();
        vs_set_toast("CLEARED AVL TREE", VS_ROSE);
    } else if (g_tab == TAB_HEAP) {
        heap_clear();
        vs_set_toast("CLEARED MIN-HEAP", VS_ROSE);
    } else if (g_tab == TAB_HASH) {
        ht_clear();
        vs_set_toast("CLEARED HASH TABLES", VS_ROSE);
    } else {
        trie_clear();
        trie_set_query("");
        vs_set_toast("CLEARED PREFIX TRIE", VS_ROSE);
    }
}

static int render_frame(int clicked, int mx, int my, unsigned now_ms) {
    int want_export = 0;

    ag_clear(AG_BG);

    /* Structure Tabs (1..4) & Global Action Bar */
    static const char *const tab_labels[4] = {
        "1:AVL BST", "2:MIN-HEAP", "3:HASH TBL", "4:PRE TRIE"
    };
    static const unsigned tab_accents[4] = {
        VS_CYAN, VS_AMBER, VS_TEAL, VS_GREEN
    };
    int tx = 6;
    for (int t = 0; t < 4; ++t) {
        int tw = 78;
        if (ag_button(tx, 27, tw, 20, tab_labels[t],
                      g_tab == t, tab_accents[t], clicked, mx, my)) {
            g_tab = t;
            g_trie.input_focus = 0;
        }
        tx += tw + 3;
    }

    /* Global Action Buttons (Insert, Delete/Pop, Search, Randomize, Clear, BMP) */
    if (ag_button(343, 27, 48, 20, "+INS", 0, VS_GREEN, clicked, mx, my)) {
        vs_dispatch_insert(now_ms);
    }
    if (ag_button(394, 27, 48, 20, "-DEL", 0, VS_ROSE, clicked, mx, my)) {
        vs_dispatch_delete(now_ms);
    }
    if (ag_button(445, 27, 48, 20, "FIND", 0, VS_CYAN, clicked, mx, my)) {
        vs_dispatch_search();
    }
    if (ag_button(496, 27, 48, 20, "RAND", 0, VS_VIOLET, clicked, mx, my)) {
        vs_dispatch_randomize(now_ms);
    }
    if (ag_button(547, 27, 42, 20, "CLR", 0, VS_AMBER, clicked, mx, my)) {
        vs_dispatch_clear();
    }
    if (ag_button(592, 27, 42, 20, "BMP", 0, VS_TEAL, clicked, mx, my)) {
        want_export = 1;
    }

    /* Active Structure View */
    if (g_tab == TAB_AVL) render_avl_tab(clicked, mx, my);
    else if (g_tab == TAB_HEAP) render_heap_tab(clicked, mx, my, now_ms);
    else if (g_tab == TAB_HASH) render_hash_tab(clicked, mx, my);
    else render_trie_tab(clicked, mx, my, now_ms);

    /* Topbar & Statusbar */
    static const char *const tab_pills[4] = {
        "AVL TREE", "MIN-HEAP", "HASH 16B", "TRIE LAB"
    };
    const char *pill = vs_toast_active(now_ms) ? g_toast : tab_pills[g_tab];
    ag_topbar("VIBESTRUCT", "CS Data Structures Lab", pill);

    const char *left_bar = vs_toast_active(now_ms)
        ? g_toast
        : "1-4:Tab  I/Spc:+Ins  X:-Del  F:Find  R:Rand  C:Clr  S:BMP  Q:Quit";
    const char *right_bar = (g_tab == TAB_AVL) ? "O(log n) AVL" :
                            (g_tab == TAB_HEAP) ? "O(log n) HEAP" :
                            (g_tab == TAB_HASH) ? "O(1) AVG HASH" : "O(L) TRIE";

    ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
    ag_text_clip(8, AG_H - 12, AG_W - 110, left_bar,
                 vs_toast_active(now_ms) ? g_toast_col : AG_MUTED);
    ag_text(AG_W - ag_slen(right_bar) * 6 - 8, AG_H - 12, right_bar, AG_TEXT);

    return want_export;
}

/* -------------------------------------------------------------------------
 * Keyboard Input Handling
 * ------------------------------------------------------------------------- */
static int handle_key(int k, unsigned now_ms, int *want_export) {
    if (k == 27) return 1; /* Esc always exits cleanly */

    /* Trie live typing mode */
    if (g_tab == TAB_TRIE && g_trie.input_focus) {
        if (k == '\n' || k == '\r' || k == '\t') {
            g_trie.input_focus = 0;
            return 0;
        }
        if (k == '\b' || k == 127) {
            if (g_trie.query_len > 0) {
                g_trie.query[--g_trie.query_len] = 0;
                trie_recompute();
            }
            return 0;
        }
        char lo = vu_tolower((char)k);
        if (lo >= 'a' && lo <= 'z') {
            if (g_trie.query_len < TRIE_WORD_MAX - 2) {
                g_trie.query[g_trie.query_len++] = lo;
                g_trie.query[g_trie.query_len] = 0;
                trie_recompute();
            }
            return 0;
        }
        return 0;
    }

    if (k == 'q' || k == 'Q') return 1;

    if (k >= '1' && k <= '4') {
        g_tab = k - '1';
        g_trie.input_focus = 0;
    } else if (k == 'i' || k == 'I' || k == ' ') {
        vs_dispatch_insert(now_ms);
    } else if (k == 'x' || k == 'X') {
        vs_dispatch_delete(now_ms);
    } else if (k == 'f' || k == 'F' || k == '/') {
        vs_dispatch_search();
    } else if (k == 'r' || k == 'R') {
        vs_dispatch_randomize(now_ms);
    } else if (k == 'c' || k == 'C') {
        vs_dispatch_clear();
    } else if (k == 's' || k == 'S') {
        *want_export = 1;
    } else if (g_tab == TAB_AVL && (k == 't' || k == 'T')) {
        g_avl.trav_mode = (g_avl.trav_mode + 1) % 3;
    } else if (g_tab == TAB_AVL && (k == '+' || k == '=' || k == ']')) {
        g_avl.input_key = ag_clamp(g_avl.input_key + 1, 1, 999);
    } else if (g_tab == TAB_AVL && (k == '-' || k == '[')) {
        g_avl.input_key = ag_clamp(g_avl.input_key - 1, 1, 999);
    } else if (g_tab == TAB_HEAP && (k == 'b' || k == 'B')) {
        heap_trigger_build_random(1, now_ms);
    }
    return 0;
}

/* =========================================================================
 * CLI HELP & AUTOMATED SELF-TEST SUITE
 * ========================================================================= */
static void print_usage(void) {
    vibe_print(
        "VibeStruct - Interactive CS Data Structures Visualizer (640x360)\n"
        "Usage: vibestruct [--help | --self-test]\n"
        "  --help       Show this usage message\n"
        "  --self-test  Verify AVL balance & BST invariants on 15 ordered keys,\n"
        "               Min-Heap sorted extraction, Hash Table & Trie lookups,\n"
        "               export /home/user/vibestruct-test.bmp, and exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  1-4          Switch structure (1:AVL, 2:Min-Heap, 3:Hash, 4:Trie)\n"
        "  i / Space    Insert into active structure\n"
        "  x            Delete / Extract Min\n"
        "  f            Search / Focus Trie prefix input\n"
        "  r            Randomize / Reload preset\n"
        "  c            Clear active structure\n"
        "  s            Export 24-bit BMP (/home/user/vibestruct.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int avl_verify_node(int idx, int *out_height, int *out_count) {
    if (idx < 0) {
        *out_height = 0;
        return 1;
    }
    int lh = 0, rh = 0;
    if (!avl_verify_node(g_avl.nodes[idx].left, &lh, out_count)) return 0;
    if (!avl_verify_node(g_avl.nodes[idx].right, &rh, out_count)) return 0;
    int expected_h = 1 + ag_max(lh, rh);
    if (g_avl.nodes[idx].height != expected_h) return 0;
    int bf = lh - rh;
    if (bf < -1 || bf > 1) return 0;
    *out_height = expected_h;
    (*out_count)++;
    return 1;
}

static int avl_verify_all(int expected_count) {
    int h = 0, cnt = 0;
    if (!avl_verify_node(g_avl.root, &h, &cnt)) return 0;
    if (cnt != expected_count || g_avl.count != expected_count) return 0;
    int in[AVL_MAX_NODES];
    int n = 0;
    avl_traverse_rec(g_avl.root, AVL_TRAV_IN, in, &n, AVL_MAX_NODES);
    if (n != expected_count) return 0;
    for (int i = 1; i < n; ++i) {
        if (in[i - 1] >= in[i]) return 0;
    }
    return 1;
}

static int run_self_test(void) {
    /* Allocate offscreen framebuffer + scratch without opening a GUI window */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) { vibe_print("vibestruct: FAIL alloc fb\n"); return 1; }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) { vibe_print("vibestruct: FAIL alloc scratch\n"); return 1; }
    }

    /* 1. AVL Self-Balancing BST: insert 15 ordered keys, check strict BST & |bf|<=1 */
    avl_clear();
    for (int i = 1; i <= 15; ++i) {
        if (!avl_insert(i * 10, 1)) {
            vibe_print("vibestruct: FAIL avl insert\n");
            return 1;
        }
        if (!avl_verify_all(i)) {
            vibe_print("vibestruct: FAIL avl invariant\n");
            return 1;
        }
    }
    if (avl_h(g_avl.root) != 4 || g_avl.rot_counts[AVL_ROT_RR] <= 0) {
        vibe_print("vibestruct: FAIL avl height/rotations\n");
        return 1;
    }

    /* Verify LL, LR, RL rotations and AVL deletion */
    avl_clear();
    avl_insert(30, 1); avl_insert(20, 1); avl_insert(10, 1); /* LL */
    if (!avl_verify_all(3) || g_avl.rot_counts[AVL_ROT_LL] != 1) {
        vibe_print("vibestruct: FAIL avl LL\n");
        return 1;
    }
    avl_clear();
    avl_insert(30, 1); avl_insert(10, 1); avl_insert(20, 1); /* LR */
    if (!avl_verify_all(3) || g_avl.rot_counts[AVL_ROT_LR] != 1) {
        vibe_print("vibestruct: FAIL avl LR\n");
        return 1;
    }
    avl_clear();
    avl_insert(10, 1); avl_insert(30, 1); avl_insert(20, 1); /* RL */
    if (!avl_verify_all(3) || g_avl.rot_counts[AVL_ROT_RL] != 1) {
        vibe_print("vibestruct: FAIL avl RL\n");
        return 1;
    }

    /* Re-build 15 ordered keys, verify search + deletion rebalancing */
    avl_clear();
    for (int i = 1; i <= 15; ++i) avl_insert(i * 10, 1);
    if (avl_search(80) < 0 || avl_search(150) < 0 || avl_search(99) >= 0) {
        vibe_print("vibestruct: FAIL avl search\n");
        return 1;
    }
    if (!avl_delete(80, 1) || !avl_delete(10, 1) || !avl_delete(140, 1) ||
        !avl_verify_all(12) || avl_search(80) >= 0) {
        vibe_print("vibestruct: FAIL avl delete\n");
        return 1;
    }

    /* 2. Binary Min-Heap: verify extract produces strictly sorted ascending sequence */
    static const int hkeys[15] = {
        42, 17, 91, 5, 63, 28, 84, 12, 55, 3, 77, 19, 36, 8, 50
    };
    heap_clear();
    for (int i = 0; i < 15; ++i) {
        if (!heap_insert(hkeys[i], 0, 0u)) {
            vibe_print("vibestruct: FAIL heap insert\n");
            return 1;
        }
    }
    /* Verify heap-order property */
    for (int i = 1; i < g_heap.size; ++i) {
        if (g_heap.data[(i - 1) / 2] > g_heap.data[i]) {
            vibe_print("vibestruct: FAIL heap invariant\n");
            return 1;
        }
    }
    int prev = -1;
    for (int i = 0; i < 15; ++i) {
        int val = 0;
        if (!heap_extract_min(&val, 0, 0u)) {
            vibe_print("vibestruct: FAIL heap extract\n");
            return 1;
        }
        if (i > 0 && val <= prev) {
            vibe_print("vibestruct: FAIL heap sort order\n");
            return 1;
        }
        prev = val;
    }
    if (g_heap.size != 0) {
        vibe_print("vibestruct: FAIL heap empty\n");
        return 1;
    }
    /* Verify Floyd Build-Heap too */
    heap_build_from_array(hkeys, 15, 0, 0u);
    prev = -1;
    for (int i = 0; i < 15; ++i) {
        int val = 0;
        if (!heap_extract_min(&val, 0, 0u) || (i > 0 && val <= prev)) {
            vibe_print("vibestruct: FAIL build-heap sort\n");
            return 1;
        }
        prev = val;
    }

    /* 3. Hash Table: verify Linear Probing & Separate Chaining lookups + tombstones */
    ht_clear();
    for (int i = 0; i < 12; ++i) {
        if (!ht_insert(g_ht_words[i])) {
            vibe_print("vibestruct: FAIL hash insert\n");
            return 1;
        }
    }
    if (g_ht.lp_count != 12 || g_ht.ch_count != 12) {
        vibe_print("vibestruct: FAIL hash count\n");
        return 1;
    }
    for (int i = 0; i < 12; ++i) {
        int lp_p = 0, lp_s = -1, ch_p = 0, ch_n = -1;
        if (!ht_lp_search(g_ht_words[i], &lp_p, &lp_s) ||
            !ht_ch_search(g_ht_words[i], &ch_p, &ch_n) ||
            lp_p < 1 || ch_p < 1) {
            vibe_print("vibestruct: FAIL hash lookup\n");
            return 1;
        }
    }
    if (ht_search("missing")) {
        vibe_print("vibestruct: FAIL hash miss\n");
        return 1;
    }
    /* Delete an item and verify remaining 11 items still resolve past tombstone */
    if (!ht_delete(g_ht_words[0]) || ht_search(g_ht_words[0])) {
        vibe_print("vibestruct: FAIL hash delete\n");
        return 1;
    }
    for (int i = 1; i < 12; ++i) {
        int lp_p = 0, lp_s = -1, ch_p = 0, ch_n = -1;
        if (!ht_lp_search(g_ht_words[i], &lp_p, &lp_s) ||
            !ht_ch_search(g_ht_words[i], &ch_p, &ch_n)) {
            vibe_print("vibestruct: FAIL hash tombstone probe\n");
            return 1;
        }
    }

    /* 4. Prefix Trie: verify all 10 VibeOS commands, prefix counts & insert/delete */
    trie_load_preloaded();
    if (g_trie.word_count != 10) {
        vibe_print("vibestruct: FAIL trie preload count\n");
        return 1;
    }
    for (int i = 0; i < 10; ++i) {
        if (trie_search_exact(g_trie_preload[i]) < 0) {
            vibe_print("vibestruct: FAIL trie exact lookup\n");
            return 1;
        }
    }
    if (trie_search_exact("vib") >= 0 || trie_search_exact("ss") >= 0 ||
        trie_search_exact("nope") >= 0) {
        vibe_print("vibestruct: FAIL trie false positive\n");
        return 1;
    }
    trie_set_query("vib");
    if (g_trie.match_count != 3) {
        vibe_print("vibestruct: FAIL trie prefix vib\n");
        return 1;
    }
    trie_set_query("s");
    if (g_trie.match_count != 6) {
        vibe_print("vibestruct: FAIL trie prefix s\n");
        return 1;
    }
    trie_set_query("ss");
    if (g_trie.match_count != 2) {
        vibe_print("vibestruct: FAIL trie prefix ss\n");
        return 1;
    }
    trie_set_query("xyz");
    if (g_trie.match_count != 0) {
        vibe_print("vibestruct: FAIL trie prefix xyz\n");
        return 1;
    }
    if (!trie_insert("vibedb") || trie_search_exact("vibedb") < 0) {
        vibe_print("vibestruct: FAIL trie insert\n");
        return 1;
    }
    trie_set_query("vib");
    if (g_trie.match_count != 4) {
        vibe_print("vibestruct: FAIL trie post-insert count\n");
        return 1;
    }
    if (!trie_delete("vibedb") || trie_search_exact("vibedb") >= 0) {
        vibe_print("vibestruct: FAIL trie delete\n");
        return 1;
    }
    trie_set_query("vib");
    if (g_trie.match_count != 3) {
        vibe_print("vibestruct: FAIL trie post-delete count\n");
        return 1;
    }

    /* 5. Render all 4 tabs offscreen to verify rendering & save BMP snapshot */
    heap_load_default();
    ht_load_default();
    trie_load_preloaded();
    avl_clear();
    for (int i = 1; i <= 15; ++i) avl_insert(i * 5, 1);

    for (int t = 3; t >= 0; --t) {
        g_tab = t;
        render_frame(0, -1, -1, 0u);
    }

    const char *test_bmp = "/home/user/vibestruct-test.bmp";
    long rc = vs_export_bmp(test_bmp, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(test_bmp);
        unsigned char hdr[2];
        hdr[0] = 0; hdr[1] = 0;
        long rd = vibe_pread_file(test_bmp, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibestruct: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibestruct: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibestruct: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point & Main Interactive Loop
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibestruct: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibestruct: unable to open 640x360 canvas\n");
        return 1;
    }

    long t0 = vibe_clock_ms();
    if (t0 > 0) g_rng ^= (unsigned)t0 * 2654435761u;

    /* Initialize all 4 data structures with rich ready-to-explore content */
    avl_load_preset_balanced();
    heap_load_default();
    ht_load_default();
    trie_load_preloaded();
    g_tab = TAB_AVL;

    int running = 1;
    int dirty = 1;
    unsigned last_caret = 0u;
    int had_toast = 0;

    while (running) {
        long clk_ms = vibe_clock_ms();
        unsigned now_ms = clk_ms > 0 ? (unsigned)clk_ms : 0u;
        int want_export = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms, &want_export)) {
                running = 0;
                break;
            }
            dirty = 1;
        }
        if (!running) break;

        /* Poll mouse click */
        int clicked = 0, mx = -1, my = -1;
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

        /* Advance AVL smooth node position animation */
        if (g_tab == TAB_AVL && g_avl.animating) {
            if (avl_step_anim()) dirty = 1;
        }

        /* Advance Min-Heap sift-up / sift-down / build-heap swap animation */
        if (g_tab == TAB_HEAP && g_heap.anim_mode != HEAP_ANIM_NONE) {
            if (now_ms >= g_heap.next_step_ms) {
                if (heap_anim_step()) {
                    g_heap.next_step_ms = now_ms + 240u;
                    dirty = 1;
                }
            }
        }

        /* Blinking caret in Trie prefix input */
        if (g_tab == TAB_TRIE && g_trie.input_focus) {
            unsigned phase = now_ms / 400u;
            if (phase != last_caret) {
                last_caret = phase;
                dirty = 1;
            }
        }

        /* Toast expiration refresh */
        int cur_toast = vs_toast_active(now_ms);
        if (cur_toast != had_toast) {
            had_toast = cur_toast;
            if (!cur_toast) g_toast[0] = 0;
            dirty = 1;
        }

        if (dirty || clicked || want_export) {
            if (render_frame(clicked, mx, my, now_ms)) want_export = 1;
            if (clicked) {
                /* Re-render post-click updated state cleanly */
                render_frame(0, -1, -1, now_ms);
            }
            if (want_export) {
                vs_trigger_interactive_bmp();
                render_frame(0, -1, -1, now_ms);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        if ((g_tab == TAB_AVL && g_avl.animating) ||
            (g_tab == TAB_HEAP && g_heap.anim_mode != HEAP_ANIM_NONE)) {
            vibe_sleep(18u);
        } else {
            vibe_sleep(24u);
        }
    }

    return 0;
}
