/* VibeFlow -- Interactive Node-Based Flowchart, State-Machine & System
 * Architecture Diagram Studio for VibeOS (640x360).
 *
 * Native freestanding x86-64 ELF64 graphical application using art_gfx.h and
 * vibe_util.h with zero libc dependencies.
 *
 * Features:
 *   - Up to 24 nodes and 32 directed labeled connectors on a 554x318 dot-grid
 *     canvas with orthogonal (Manhattan elbow) and angled arrow routing plus
 *     crisp vector-aligned arrowheads.
 *   - 5 color-coded flowchart & architecture node shapes:
 *       0. Start/End Pill        (Emerald)
 *       1. Process Box           (Cyan)
 *       2. Decision Diamond      (Amber)
 *       3. Database Cylinder     (Violet)
 *       4. I/O Parallelogram     (Rose)
 *   - 3 preloaded real VibeOS architecture diagrams (keys 1..3):
 *       1. VibeOS Boot & Snapshot Rollback Flow
 *       2. SSH-2 Handshake Pipeline
 *       3. Multi-Track Audio Graph
 *   - Interactive editing: select & move (WASD or click destination), add any
 *     shape, connect A -> B, inline label editing, flip edge, cycle shape,
 *     delete node/edge, snap-to-grid toggle, routing toggle, save/load
 *     /home/user/diagram.flow (s/o), and 24-bit BMP export /home/user/vibeflow.bmp (e).
 *   - CLI modes: --help, --self-test, or <path.flow>.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Capacity & Studio Geometry (640x360)
 * ========================================================================= */

#define MAX_NODES       24
#define MAX_EDGES       32
#define NODE_LABEL_MAX  16
#define EDGE_LABEL_MAX  12
#define TITLE_MAX       44

#define TOP_H           24
#define SIDE_W          86
#define STAT_H          18

#define CANVAS_X        SIDE_W
#define CANVAS_Y        TOP_H
#define CANVAS_W        (AG_W - SIDE_W)            /* 554 */
#define CANVAS_H        (AG_H - TOP_H - STAT_H)    /* 318 */
#define CANVAS_R        (CANVAS_X + CANVAS_W)      /* 640 */
#define CANVAS_B        (CANVAS_Y + CANVAS_H)      /* 342 */

#define GRID_STEP       16
#define GRID_X0         96
#define GRID_Y0         40

/* Canvas & Connector Palette */
#define COL_CANVAS_BG   0x0a0f18u
#define COL_DOT_MIN_ON  0x1f2d46u
#define COL_DOT_MAJ_ON  0x304569u
#define COL_DOT_MIN_OFF 0x131c2cu
#define COL_DOT_MAJ_OFF 0x1c283eu
#define COL_EDGE        0x6e87aeu
#define COL_EDGE_GLOW   0x1b2d47u
#define COL_EDGE_SEL    0xfacc15u
#define COL_EDGE_OK     0x34d399u
#define COL_EDGE_FAIL   0xfb7185u
#define COL_LINK_SRC    0xfbbf24u

enum NodeShape {
    SHAPE_PILL = 0,     /* Start/End Pill (emerald) */
    SHAPE_PROCESS = 1,  /* Process Box (cyan) */
    SHAPE_DECISION = 2, /* Decision Diamond (amber) */
    SHAPE_DB = 3,       /* Database/Storage Cylinder (violet) */
    SHAPE_IO = 4,       /* I/O Parallelogram (rose) */
    SHAPE_COUNT = 5
};

enum ToolMode {
    TOOL_SELECT = 0,
    TOOL_LINK = 1,
    TOOL_DELETE = 2,
    TOOL_ADD = 3
};

enum RouteMode {
    ROUTE_ORTHO = 0,
    ROUTE_ANGLED = 1
};

enum PortDir {
    PORT_TOP = 0,
    PORT_RIGHT = 1,
    PORT_BOTTOM = 2,
    PORT_LEFT = 3
};

enum PresetId {
    PRESET_CUSTOM = 0,
    PRESET_BOOT = 1,
    PRESET_SSH = 2,
    PRESET_AUDIO = 3
};

struct ShapeStyle {
    const char *name;
    const char *short_name;
    const char *def_label;
    unsigned accent;
    unsigned hi;
    unsigned fill_top;
    unsigned fill_bot;
    unsigned text;
};

struct FlowNode {
    int shape;
    int cx, cy;
    int w, h;
    char label[NODE_LABEL_MAX];
};

struct FlowEdge {
    int src;
    int dst;
    char label[EDGE_LABEL_MAX];
};

struct Diagram {
    char title[TITLE_MAX];
    int route_mode;
    int snap_grid;
    int n_nodes;
    int n_edges;
    struct FlowNode nodes[MAX_NODES];
    struct FlowEdge edges[MAX_EDGES];
};

struct Rect {
    int x, y, w, h;
};

struct Pt {
    int x, y;
};

/* =========================================================================
 * Shape Style Metadata (5 Distinct Studio Colors)
 * ========================================================================= */

static const struct ShapeStyle g_styles[SHAPE_COUNT] = {
    { "Start/End", "Start", "Start",
      0x10b981u, 0x34d399u, 0x0d2f27u, 0x091e19u, 0xd1fae5u },
    { "Process",   "Proc",  "Process",
      0x06b6d4u, 0x38bdf8u, 0x0e2a3cu, 0x091c2au, 0xe0f2feu },
    { "Decision",  "Decis", "Check?",
      0xf59e0bu, 0xfbbf24u, 0x33240du, 0x221708u, 0xfef3c7u },
    { "Database",  "Store", "Storage",
      0x8b5cf6u, 0xa78bfau, 0x241840u, 0x171029u, 0xede9feu },
    { "I/O Data",  "I/O",   "Stream",
      0xf43f5eu, 0xfb7185u, 0x341523u, 0x220d17u, 0xffe4e6u }
};

/* =========================================================================
 * Application State (Small Bounded BSS)
 * ========================================================================= */

static struct Diagram g_diag;
static int g_preset = PRESET_BOOT;
static int g_tool = TOOL_SELECT;
static int g_add_shape = SHAPE_PROCESS;
static int g_sel_node = -1;
static int g_sel_edge = -1;
static int g_move_armed = 0;
static int g_link_src = -1;
static int g_next_num = 1;

/* Inline label editing state */
static int g_edit_mode = 0; /* 0=off, 1=editing node label, 2=editing edge label */
static char g_edit_buf[NODE_LABEL_MAX];
static char g_edit_backup[NODE_LABEL_MAX];
static int g_edit_max = NODE_LABEL_MAX - 1;

static char g_status[112];
static char g_last_flow_path[72];
static char g_flow_io[8192];

/* =========================================================================
 * UI Button Rectangles (Shared Between Renderer & Hit-Tester)
 * ========================================================================= */

static const struct Rect r_preset[3] = {
    {  72, 3, 50, 18 },
    { 125, 3, 50, 18 },
    { 178, 3, 56, 18 }
};
static const struct Rect r_snap  = { 242, 3, 46, 18 };
static const struct Rect r_route = { 291, 3, 48, 18 };
static const struct Rect r_new   = { 342, 3, 36, 18 };
static const struct Rect r_save  = { 386, 3, 42, 18 };
static const struct Rect r_load  = { 431, 3, 42, 18 };
static const struct Rect r_bmp   = { 476, 3, 36, 18 };

static const struct Rect r_tool[3] = {
    { 5, 40, 76, 19 },
    { 5, 62, 76, 19 },
    { 5, 84, 76, 19 }
};

static const struct Rect r_shape[SHAPE_COUNT] = {
    { 5, 124, 76, 23 },
    { 5, 150, 76, 23 },
    { 5, 176, 76, 23 },
    { 5, 202, 76, 23 },
    { 5, 228, 76, 23 }
};

static const struct Rect r_insp_top = {  5, 299, 76, 17 };
static const struct Rect r_insp_l   = {  5, 319, 36, 17 };
static const struct Rect r_insp_r   = { 45, 319, 36, 17 };

/* =========================================================================
 * Freestanding String & Buffer Helpers (Zero libc)
 * ========================================================================= */

static void set_status(const char *msg) {
    ag_scpy(g_status, msg, (int)sizeof(g_status));
}

static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n + 1 < cap) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void str_cat_ch(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n + 1 < cap) {
        dst[n] = c;
        dst[n + 1] = 0;
    }
}

static void str_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_cat(dst, cap, num);
}

static int hit_rect(int mx, int my, struct Rect r) {
    return ag_hit(mx, my, r.x, r.y, r.w, r.h);
}

static int snap_coord(int v, int origin) {
    int rel = v - origin;
    int q = (rel >= 0) ? ((rel + GRID_STEP / 2) / GRID_STEP)
                       : ((rel - GRID_STEP / 2) / GRID_STEP);
    return origin + q * GRID_STEP;
}

static int alloc_offscreen(void) {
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

/* =========================================================================
 * Canvas-Clipped Drawing Primitives (Strictly Inside 554x318 Workspace)
 * ========================================================================= */

static inline void cv_px(int x, int y, unsigned rgb) {
    if (x >= CANVAS_X && x < CANVAS_R && y >= CANVAS_Y && y < CANVAS_B)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline void cv_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= CANVAS_X && x < CANVAS_R && y >= CANVAS_Y && y < CANVAS_B) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void cv_hline(int x0, int x1, int y, unsigned rgb) {
    if (y < CANVAS_Y || y >= CANVAS_B) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < CANVAS_X) x0 = CANVAS_X;
    if (x1 >= CANVAS_R) x1 = CANVAS_R - 1;
    if (x0 > x1) return;
    unsigned *row = ag_fb + y * AG_W;
    unsigned c = rgb & 0xffffffu;
    for (int x = x0; x <= x1; ++x) row[x] = c;
}

static void cv_hline_a(int x0, int x1, int y, unsigned rgb, int a) {
    if (y < CANVAS_Y || y >= CANVAS_B || a <= 0) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < CANVAS_X) x0 = CANVAS_X;
    if (x1 >= CANVAS_R) x1 = CANVAS_R - 1;
    if (x0 > x1) return;
    unsigned *row = ag_fb + y * AG_W;
    for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
}

static void cv_rect(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, CANVAS_X), y0 = ag_max(y, CANVAS_Y);
    int x1 = ag_min(x + w, CANVAS_R), y1 = ag_min(y + h, CANVAS_B);
    if (x0 >= x1 || y0 >= y1) return;
    unsigned c = rgb & 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = c;
    }
}

static void cv_frame(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    cv_hline(x, x + w - 1, y, rgb);
    cv_hline(x, x + w - 1, y + h - 1, rgb);
    for (int j = y; j < y + h; ++j) {
        cv_px(x, j, rgb);
        cv_px(x + w - 1, j, rgb);
    }
}

static void cv_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        cv_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void cv_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        cv_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void cv_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int ys = ag_max(y0, CANVAS_Y);
    int ye = ag_min(y2, CANVAS_B - 1);
    for (int y = ys; y <= ye; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        cv_hline(ax, bx, y, rgb);
    }
}

static void cv_char(int x, int y, char ch, unsigned rgb) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) cv_px(x + i, y + j, rgb);
        }
    }
}

static void cv_text(int x, int y, const char *s, unsigned rgb) {
    if (!s) return;
    while (*s) {
        cv_char(x, y, *s++, rgb);
        x += 6;
    }
}

static void cv_text_centered(int cx, int cy, int max_w, const char *s, unsigned rgb) {
    if (!s) return;
    int len = ag_slen(s);
    int max_chars = max_w / 6;
    if (max_chars < 1) return;
    if (len > max_chars) len = max_chars;
    int tx = cx - (len * 6 - 1) / 2;
    int ty = cy - 3;
    for (int i = 0; i < len; ++i) {
        cv_char(tx + i * 6 + 1, ty + 1, s[i], 0x05080fu);
        cv_char(tx + i * 6, ty, s[i], rgb);
    }
}

/* =========================================================================
 * Diagram Model Operations
 * ========================================================================= */

static void node_compute_size(struct FlowNode *nd) {
    int len = ag_slen(nd->label);
    int text_w = len * 6;
    switch (nd->shape) {
    case SHAPE_PILL:
        nd->w = ag_clamp(text_w + 26, 76, 112);
        nd->h = 26;
        break;
    case SHAPE_PROCESS:
        nd->w = ag_clamp(text_w + 20, 78, 112);
        nd->h = 30;
        break;
    case SHAPE_DECISION:
        nd->w = ag_clamp(text_w + 34, 92, 122);
        nd->h = 44;
        break;
    case SHAPE_DB:
        nd->w = ag_clamp(text_w + 20, 78, 112);
        nd->h = 40;
        break;
    case SHAPE_IO:
    default:
        nd->w = ag_clamp(text_w + 30, 82, 116);
        nd->h = 28;
        break;
    }
    /* Keep even dimensions for symmetrical geometry */
    nd->w &= ~1;
    nd->h &= ~1;
}

static void node_clamp_pos(struct FlowNode *nd) {
    int hx = nd->w / 2 + 6;
    int hy = nd->h / 2 + 6;
    nd->cx = ag_clamp(nd->cx, CANVAS_X + hx, CANVAS_R - hx);
    nd->cy = ag_clamp(nd->cy, CANVAS_Y + 20 + hy, CANVAS_B - hy);
}

static void diag_clear(struct Diagram *d, const char *title) {
    vu_memset(d, 0, sizeof(*d));
    ag_scpy(d->title, title ? title : "Untitled Diagram", (int)sizeof(d->title));
    d->route_mode = ROUTE_ORTHO;
    d->snap_grid = 1;
}

static int diag_add_node(struct Diagram *d, int shape, int cx, int cy, const char *label) {
    if (d->n_nodes >= MAX_NODES) return -1;
    if (shape < 0 || shape >= SHAPE_COUNT) shape = SHAPE_PROCESS;
    struct FlowNode *nd = &d->nodes[d->n_nodes];
    vu_memset(nd, 0, sizeof(*nd));
    nd->shape = shape;
    ag_scpy(nd->label, label ? label : g_styles[shape].def_label, NODE_LABEL_MAX);
    node_compute_size(nd);
    nd->cx = cx;
    nd->cy = cy;
    node_clamp_pos(nd);
    return d->n_nodes++;
}

static int diag_find_edge(const struct Diagram *d, int src, int dst) {
    for (int i = 0; i < d->n_edges; ++i) {
        if (d->edges[i].src == src && d->edges[i].dst == dst) return i;
    }
    return -1;
}

static int diag_add_edge(struct Diagram *d, int src, int dst, const char *label) {
    if (d->n_edges >= MAX_EDGES) return -1;
    if (src < 0 || src >= d->n_nodes || dst < 0 || dst >= d->n_nodes || src == dst)
        return -1;
    int dup = diag_find_edge(d, src, dst);
    if (dup >= 0) {
        if (label) ag_scpy(d->edges[dup].label, label, EDGE_LABEL_MAX);
        return dup;
    }
    struct FlowEdge *e = &d->edges[d->n_edges];
    e->src = src;
    e->dst = dst;
    ag_scpy(e->label, label ? label : "", EDGE_LABEL_MAX);
    return d->n_edges++;
}

static void diag_delete_edge(struct Diagram *d, int idx) {
    if (idx < 0 || idx >= d->n_edges) return;
    for (int i = idx; i + 1 < d->n_edges; ++i) {
        d->edges[i] = d->edges[i + 1];
    }
    d->n_edges--;
}

static void diag_delete_node(struct Diagram *d, int idx) {
    if (idx < 0 || idx >= d->n_nodes) return;
    /* Remove incident edges and re-index surviving endpoints */
    int out = 0;
    for (int i = 0; i < d->n_edges; ++i) {
        struct FlowEdge e = d->edges[i];
        if (e.src == idx || e.dst == idx) continue;
        if (e.src > idx) e.src--;
        if (e.dst > idx) e.dst--;
        d->edges[out++] = e;
    }
    d->n_edges = out;
    for (int i = idx; i + 1 < d->n_nodes; ++i) {
        d->nodes[i] = d->nodes[i + 1];
    }
    d->n_nodes--;
}

/* =========================================================================
 * 3 Preloaded Real VibeOS Architecture Diagrams
 * ========================================================================= */

static void build_preset_boot(struct Diagram *d) {
    diag_clear(d, "1. VibeOS Boot & Snapshot Rollback");
    int n0 = diag_add_node(d, SHAPE_PILL,     144, 104, "BIOS / MBR");
    int n1 = diag_add_node(d, SHAPE_PROCESS,  272, 104, "VibeBoot 2.0");
    int n2 = diag_add_node(d, SHAPE_DECISION, 416, 104, "Snap Valid?");
    int n3 = diag_add_node(d, SHAPE_PROCESS,  560, 104, "Load Kernel");
    int n4 = diag_add_node(d, SHAPE_DB,       272, 216, "VibeFS Snap");
    int n5 = diag_add_node(d, SHAPE_PROCESS,  416, 216, "Rollback");
    int n6 = diag_add_node(d, SHAPE_IO,       560, 208, "VGA + PCI");
    int n7 = diag_add_node(d, SHAPE_PILL,     560, 296, "Vibe Desktop");
    int n8 = diag_add_node(d, SHAPE_IO,       416, 296, "ELF64 Shell");

    diag_add_edge(d, n0, n1, "LBA1");
    diag_add_edge(d, n1, n2, "check");
    diag_add_edge(d, n1, n4, "read");
    diag_add_edge(d, n2, n3, "OK");
    diag_add_edge(d, n2, n5, "FAIL");
    diag_add_edge(d, n4, n5, "prev");
    diag_add_edge(d, n5, n3, "recover");
    diag_add_edge(d, n3, n6, "ring0");
    diag_add_edge(d, n6, n7, "ready");
    diag_add_edge(d, n7, n8, "spawn");
}

static void build_preset_ssh(struct Diagram *d) {
    diag_clear(d, "2. SSH-2 Handshake Pipeline");
    int n0 = diag_add_node(d, SHAPE_PILL,     144,  96, "TCP :22");
    int n1 = diag_add_node(d, SHAPE_PROCESS,  288,  96, "Curve25519");
    int n2 = diag_add_node(d, SHAPE_PROCESS,  432,  96, "ECDSA-P256");
    int n3 = diag_add_node(d, SHAPE_DB,       576,  96, "Host Keys");
    int n4 = diag_add_node(d, SHAPE_PROCESS,  432, 200, "AES-256-CTR");
    int n5 = diag_add_node(d, SHAPE_DECISION, 288, 200, "Auth OK?");
    int n6 = diag_add_node(d, SHAPE_PILL,     144, 200, "Drop Conn");
    int n7 = diag_add_node(d, SHAPE_IO,       288, 296, "PTY Stream");
    int n8 = diag_add_node(d, SHAPE_PILL,     432, 296, "SSH Shell");
    int n9 = diag_add_node(d, SHAPE_IO,       576, 200, "HMAC-SHA2");

    diag_add_edge(d, n0, n1, "SSH-2.0");
    diag_add_edge(d, n1, n2, "KEX");
    diag_add_edge(d, n3, n2, "pubkey");
    diag_add_edge(d, n2, n4, "rekey");
    diag_add_edge(d, n4, n9, "MAC");
    diag_add_edge(d, n4, n5, "cipher");
    diag_add_edge(d, n5, n6, "NO");
    diag_add_edge(d, n5, n7, "YES");
    diag_add_edge(d, n7, n8, "exec");
}

static void build_preset_audio(struct Diagram *d) {
    diag_clear(d, "3. Multi-Track Audio Graph");
    int n0 = diag_add_node(d, SHAPE_IO,       144,  84, "WAV Player");
    int n1 = diag_add_node(d, SHAPE_IO,       144, 148, "DOOM Audio");
    int n2 = diag_add_node(d, SHAPE_IO,       144, 212, "Synth 4-Op");
    int n3 = diag_add_node(d, SHAPE_IO,       144, 276, "Native ELF");
    int n4 = diag_add_node(d, SHAPE_PROCESS,  304, 180, "6 App Buses");
    int n5 = diag_add_node(d, SHAPE_DECISION, 444, 180, "Solo / Mute");
    int n6 = diag_add_node(d, SHAPE_PILL,     444,  84, "Mute Bus");
    int n7 = diag_add_node(d, SHAPE_PROCESS,  444, 284, "Pan + Gain");
    int n8 = diag_add_node(d, SHAPE_DB,       576, 284, "DMA Ring");
    int n9 = diag_add_node(d, SHAPE_PILL,     576, 180, "HDA 48kHz");

    diag_add_edge(d, n0, n4, "PCM");
    diag_add_edge(d, n1, n4, "SFX");
    diag_add_edge(d, n2, n4, "FM");
    diag_add_edge(d, n3, n4, "ABI");
    diag_add_edge(d, n4, n5, "mix");
    diag_add_edge(d, n5, n6, "MUTE");
    diag_add_edge(d, n5, n7, "PASS");
    diag_add_edge(d, n7, n8, "L/R");
    diag_add_edge(d, n8, n9, "48kHz");
}

static void load_preset(int preset_id) {
    g_sel_node = -1;
    g_sel_edge = -1;
    g_move_armed = 0;
    g_link_src = -1;
    g_edit_mode = 0;
    g_preset = preset_id;
    if (preset_id == PRESET_BOOT) {
        build_preset_boot(&g_diag);
        set_status("Loaded Diagram 1: VibeOS Boot & Snapshot Rollback");
    } else if (preset_id == PRESET_SSH) {
        build_preset_ssh(&g_diag);
        set_status("Loaded Diagram 2: SSH-2 Handshake Pipeline");
    } else {
        build_preset_audio(&g_diag);
        set_status("Loaded Diagram 3: Multi-Track Audio Graph");
    }
}

/* =========================================================================
 * Node Hit-Testing & Shape Geometry Rendering
 * ========================================================================= */

static int node_hit_test(const struct FlowNode *nd, int mx, int my) {
    int dx = mx - nd->cx;
    int dy = my - nd->cy;
    int hx = nd->w / 2;
    int hy = nd->h / 2;
    if (ag_abs(dx) > hx + 2 || ag_abs(dy) > hy + 2) return 0;

    if (nd->shape == SHAPE_DECISION) {
        /* Diamond interior check with 2px click forgiveness */
        return (ag_abs(dx) * (hy + 2) + ag_abs(dy) * (hx + 2)) <= (hx + 2) * (hy + 2);
    }
    if (nd->shape == SHAPE_IO) {
        int sk = 9;
        int j = ag_clamp(my - (nd->cy - hy), 0, ag_max(nd->h - 1, 1));
        int shift = sk - (sk * j) / ag_max(nd->h - 1, 1);
        int x0 = nd->cx - hx + shift;
        int x1 = nd->cx + hx - sk + shift;
        return mx >= x0 - 2 && mx <= x1 + 2;
    }
    return 1;
}

static int find_node_at(const struct Diagram *d, int mx, int my) {
    for (int i = d->n_nodes - 1; i >= 0; --i) {
        if (node_hit_test(&d->nodes[i], mx, my)) return i;
    }
    return -1;
}

static void draw_node_pill(const struct FlowNode *nd, const struct ShapeStyle *st,
                           unsigned bd_col, int sel) {
    int hx = nd->w / 2;
    int hy = nd->h / 2;
    int r = hy;
    int x_left_c = nd->cx - hx + r;
    int x_right_c = nd->cx + hx - r;
    int r2 = r * r;
    int rin = ag_max(r - 1, 0);
    int rin2 = rin * rin;

    /* Drop shadow */
    for (int dy = -r; dy <= r; ++dy) {
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        cv_hline_a(x_left_c - dx + 2, x_right_c + dx + 2, nd->cy + dy + 2, 0x020408u, 110);
    }

    /* Filled gradient body + gapless smooth border */
    for (int dy = -r; dy <= r; ++dy) {
        int y = nd->cy + dy;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int lx = x_left_c - dx;
        int rx = x_right_c + dx;
        int t = ((dy + r) * 255) / ag_max(2 * r, 1);
        unsigned fill = ag_blend(st->fill_top, st->fill_bot, t);
        if (sel) fill = ag_blend(fill, st->accent, 42);
        cv_hline(lx, rx, y, fill);

        if (dy == -r || dy == r) {
            cv_hline(lx, rx, y, bd_col);
        } else {
            int dx_in = (dy * dy <= rin2) ? (int)ag_isqrt((unsigned)(rin2 - dy * dy)) : 0;
            int lx_in = x_left_c - dx_in;
            int rx_in = x_right_c + dx_in;
            cv_hline(lx, lx_in, y, bd_col);
            cv_hline(rx_in, rx, y, bd_col);
        }
    }
    /* Top specular highlight line */
    cv_hline_a(x_left_c, x_right_c, nd->cy - r + 2, st->hi, 95);
}

static void draw_node_process(const struct FlowNode *nd, const struct ShapeStyle *st,
                              unsigned bd_col, int sel) {
    int x0 = nd->cx - nd->w / 2;
    int y0 = nd->cy - nd->h / 2;
    int w = nd->w, h = nd->h;

    /* Soft shadow */
    for (int j = 0; j < h; ++j) {
        int inset = (j == 0 || j == h - 1) ? 2 : ((j == 1 || j == h - 2) ? 1 : 0);
        cv_hline_a(x0 + inset + 2, x0 + w - 1 - inset + 2, y0 + j + 2, 0x020408u, 110);
    }

    /* Chamfered studio rectangle with gradient fill */
    for (int j = 0; j < h; ++j) {
        int inset = (j == 0 || j == h - 1) ? 2 : ((j == 1 || j == h - 2) ? 1 : 0);
        int t = (j * 255) / ag_max(h - 1, 1);
        unsigned fill = ag_blend(st->fill_top, st->fill_bot, t);
        if (sel) fill = ag_blend(fill, st->accent, 40);
        int lx = x0 + inset;
        int rx = x0 + w - 1 - inset;
        cv_hline(lx, rx, y0 + j, fill);
        if (j == 0 || j == h - 1) {
            cv_hline(lx, rx, y0 + j, bd_col);
        } else {
            cv_px(lx, y0 + j, bd_col);
            cv_px(rx, y0 + j, bd_col);
            if (j == 1 || j == h - 2) {
                cv_px(lx + 1, y0 + j, bd_col);
                cv_px(rx - 1, y0 + j, bd_col);
            }
        }
    }
    /* Crisp top studio accent stripe */
    cv_hline(x0 + 3, x0 + w - 4, y0 + 2, st->hi);
}

static void draw_node_decision(const struct FlowNode *nd, const struct ShapeStyle *st,
                               unsigned bd_col, int sel) {
    int hx = nd->w / 2;
    int hy = nd->h / 2;
    int cx = nd->cx, cy = nd->cy;

    /* Shadow */
    for (int dy = -hy; dy <= hy; ++dy) {
        int span = (hx * (hy - ag_abs(dy))) / ag_max(hy, 1);
        cv_hline_a(cx - span + 2, cx + span + 2, cy + dy + 2, 0x020408u, 105);
    }

    /* Gradient diamond fill */
    for (int dy = -hy; dy <= hy; ++dy) {
        int span = (hx * (hy - ag_abs(dy))) / ag_max(hy, 1);
        int t = ((dy + hy) * 255) / ag_max(2 * hy, 1);
        unsigned fill = ag_blend(st->fill_top, st->fill_bot, t);
        if (sel) fill = ag_blend(fill, st->accent, 42);
        cv_hline(cx - span, cx + span, cy + dy, fill);
    }

    /* Inner top highlight */
    cv_line_a(cx, cy - hy + 2, cx + hx - 3, cy, st->hi, 85);
    cv_line_a(cx, cy - hy + 2, cx - hx + 3, cy, st->hi, 85);

    /* Crisp 4-edge diamond border */
    cv_line(cx, cy - hy, cx + hx, cy, bd_col);
    cv_line(cx + hx, cy, cx, cy + hy, bd_col);
    cv_line(cx, cy + hy, cx - hx, cy, bd_col);
    cv_line(cx - hx, cy, cx, cy - hy, bd_col);
}

static int ellipse_half_w(int rx, int ry, int dy) {
    if (ry <= 0 || ag_abs(dy) > ry) return 0;
    /* Scale by 16 for smooth integer sqrt precision */
    int num = (ry * ry - dy * dy) * 256;
    int root = (int)ag_isqrt((unsigned)num);
    return (rx * root) / (ry * 16);
}

static void draw_node_db(const struct FlowNode *nd, const struct ShapeStyle *st,
                         unsigned bd_col, int sel) {
    int hx = nd->w / 2;
    int hy = nd->h / 2;
    int cx = nd->cx;
    int y_top = nd->cy - hy;
    int y_bot = nd->cy + hy;
    int ry = 6;
    int yc_top = y_top + ry;
    int yc_bot = y_bot - ry;

    /* Shadow */
    for (int y = yc_top; y <= yc_bot; ++y) {
        cv_hline_a(cx - hx + 2, cx + hx + 2, y + 2, 0x020408u, 105);
    }
    for (int dy = 1; dy <= ry; ++dy) {
        int ew = ellipse_half_w(hx, ry, dy);
        cv_hline_a(cx - ew + 2, cx + ew + 2, yc_bot + dy + 2, 0x020408u, 105);
    }

    /* Cylinder body with subtle cylindrical horizontal shading */
    for (int y = yc_top; y <= yc_bot; ++y) {
        int tv = ((y - yc_top) * 255) / ag_max(yc_bot - yc_top, 1);
        unsigned base = ag_blend(st->fill_top, st->fill_bot, tv);
        if (sel) base = ag_blend(base, st->accent, 40);
        for (int x = cx - hx; x <= cx + hx; ++x) {
            int rel = x - (cx - hx);
            unsigned col = base;
            if (rel < nd->w / 3) col = ag_blend(base, st->hi, 26);
            else if (rel > (nd->w * 3) / 4) col = ag_blend(base, 0x05060cu, 50);
            cv_px(x, y, col);
        }
        cv_px(cx - hx, y, bd_col);
        cv_px(cx + hx, y, bd_col);
    }

    /* Bottom curved cap */
    for (int dy = 1; dy <= ry; ++dy) {
        int ew = ellipse_half_w(hx, ry, dy);
        unsigned fill = sel ? ag_blend(st->fill_bot, st->accent, 40) : st->fill_bot;
        cv_hline(cx - ew, cx + ew, yc_bot + dy, fill);
        int ew_prev = (dy < ry) ? ellipse_half_w(hx, ry, dy + 1) : 0;
        if (dy == ry) {
            cv_hline(cx - ew, cx + ew, yc_bot + dy, bd_col);
        } else {
            cv_hline(cx - ew, cx - ew_prev, yc_bot + dy, bd_col);
            cv_hline(cx + ew_prev, cx + ew, yc_bot + dy, bd_col);
        }
    }

    /* Subtle storage platter line across upper-mid cylinder */
    for (int dy = 1; dy <= ry - 1; ++dy) {
        int ew = ellipse_half_w(hx - 2, ry - 1, dy);
        int ew_next = (dy < ry - 1) ? ellipse_half_w(hx - 2, ry - 1, dy + 1) : 0;
        if (dy == ry - 1) {
            cv_hline_a(cx - ew, cx + ew, yc_top + 6 + dy, st->hi, 75);
        } else {
            cv_hline_a(cx - ew, cx - ew_next, yc_top + 6 + dy, st->hi, 75);
            cv_hline_a(cx + ew_next, cx + ew, yc_top + 6 + dy, st->hi, 75);
        }
    }

    /* Top 3D ellipse lid */
    unsigned lid = ag_blend(st->fill_top, st->accent, sel ? 95 : 58);
    for (int dy = -ry; dy <= ry; ++dy) {
        int ew = ellipse_half_w(hx, ry, dy);
        cv_hline(cx - ew, cx + ew, yc_top + dy, lid);
        if (dy == -ry || dy == ry) {
            cv_hline(cx - ew, cx + ew, yc_top + dy, bd_col);
        } else {
            int next_dy = dy < 0 ? dy - 1 : dy + 1;
            int ew_out = ellipse_half_w(hx, ry, next_dy);
            cv_hline(cx - ew, cx - ew_out, yc_top + dy, bd_col);
            cv_hline(cx + ew_out, cx + ew, yc_top + dy, bd_col);
        }
    }
}

static void draw_node_io(const struct FlowNode *nd, const struct ShapeStyle *st,
                         unsigned bd_col, int sel) {
    int hx = nd->w / 2;
    int hy = nd->h / 2;
    int x0 = nd->cx - hx;
    int y0 = nd->cy - hy;
    int h = nd->h;
    int sk = 9;

    /* Shadow */
    for (int j = 0; j < h; ++j) {
        int shift = sk - (sk * j) / ag_max(h - 1, 1);
        cv_hline_a(x0 + shift + 2, x0 + nd->w - 1 - sk + shift + 2, y0 + j + 2, 0x020408u, 110);
    }

    /* Slanted parallelogram gradient fill */
    for (int j = 0; j < h; ++j) {
        int shift = sk - (sk * j) / ag_max(h - 1, 1);
        int t = (j * 255) / ag_max(h - 1, 1);
        unsigned fill = ag_blend(st->fill_top, st->fill_bot, t);
        if (sel) fill = ag_blend(fill, st->accent, 42);
        cv_hline(x0 + shift, x0 + nd->w - 1 - sk + shift, y0 + j, fill);
    }

    int tlx = x0 + sk,          tly = y0;
    int trx = x0 + nd->w - 1,   try_ = y0;
    int blx = x0,               bly = y0 + h - 1;
    int brx = x0 + nd->w - 1 - sk, bry = y0 + h - 1;

    cv_hline_a(tlx + 2, trx - 2, y0 + 2, st->hi, 90);
    cv_line(tlx, tly, trx, try_, bd_col);
    cv_line(trx, try_, brx, bry, bd_col);
    cv_line(brx, bry, blx, bly, bd_col);
    cv_line(blx, bly, tlx, tly, bd_col);
}

static void draw_node(const struct FlowNode *nd, int idx, int is_sel, int is_link_src) {
    const struct ShapeStyle *st = &g_styles[nd->shape];
    unsigned bd_col = is_link_src ? COL_LINK_SRC : (is_sel ? 0xffffffu : st->accent);

    /* Selection or Link-Source outer halo */
    if (is_sel || is_link_src) {
        int x0 = nd->cx - nd->w / 2 - 3;
        int y0 = nd->cy - nd->h / 2 - 3;
        int w = nd->w + 6;
        int h = nd->h + 6;
        unsigned hc = is_link_src ? COL_LINK_SRC : st->hi;
        cv_frame(x0, y0, w, h, ag_blend(COL_CANVAS_BG, hc, 170));
        /* Crisp 3x3 corner handles */
        cv_rect(x0 - 1, y0 - 1, 3, 3, hc);
        cv_rect(x0 + w - 2, y0 - 1, 3, 3, hc);
        cv_rect(x0 - 1, y0 + h - 2, 3, 3, hc);
        cv_rect(x0 + w - 2, y0 + h - 2, 3, 3, hc);
    }

    switch (nd->shape) {
    case SHAPE_PILL:     draw_node_pill(nd, st, bd_col, is_sel); break;
    case SHAPE_PROCESS:  draw_node_process(nd, st, bd_col, is_sel); break;
    case SHAPE_DECISION: draw_node_decision(nd, st, bd_col, is_sel); break;
    case SHAPE_DB:       draw_node_db(nd, st, bd_col, is_sel); break;
    case SHAPE_IO:       draw_node_io(nd, st, bd_col, is_sel); break;
    default:             draw_node_process(nd, st, bd_col, is_sel); break;
    }

    /* Centered node label (with live inline cursor when editing this node) */
    int text_cy = (nd->shape == SHAPE_DB) ? (nd->cy + 4) : nd->cy;
    int max_w = (nd->shape == SHAPE_DECISION) ? (nd->w - 18) : (nd->w - 12);
    if (g_edit_mode == 1 && idx == g_sel_node) {
        char disp[NODE_LABEL_MAX + 2];
        ag_scpy(disp, g_edit_buf, NODE_LABEL_MAX);
        str_cat_ch(disp, (int)sizeof(disp), '_');
        cv_text_centered(nd->cx, text_cy, max_w + 6, disp, 0xffffffu);
    } else {
        cv_text_centered(nd->cx, text_cy, max_w, nd->label, st->text);
    }

    if (is_link_src) {
        cv_rect(nd->cx - 11, nd->cy - nd->h / 2 - 12, 22, 9, 0x2a1f08u);
        cv_frame(nd->cx - 11, nd->cy - nd->h / 2 - 12, 22, 9, COL_LINK_SRC);
        cv_text(nd->cx - 8, nd->cy - nd->h / 2 - 11, "SRC", COL_LINK_SRC);
    }
}

/* =========================================================================
 * Smart Port Selection, Orthogonal & Angled Arrow Router + Arrowheads
 * ========================================================================= */

static void choose_edge_ports(const struct FlowNode *a, const struct FlowNode *b,
                              int *pa_out, int *pb_out) {
    int dx = b->cx - a->cx;
    int dy = b->cy - a->cy;
    int adx = ag_abs(dx);
    int ady = ag_abs(dy);
    int sep_x = (a->w + b->w) / 2 - 10;
    int sep_y = (a->h + b->h) / 2 - 6;

    /* Strongly horizontal neighbor */
    if (adx > sep_x && ady <= adx * 4 / 3) {
        if (dx > 0) { *pa_out = PORT_RIGHT; *pb_out = PORT_LEFT; }
        else        { *pa_out = PORT_LEFT;  *pb_out = PORT_RIGHT; }
        return;
    }

    /* Strongly vertical neighbor */
    if (ady > sep_y && adx <= ady) {
        if (dy > 0) { *pa_out = PORT_BOTTOM; *pb_out = PORT_TOP; }
        else        { *pa_out = PORT_TOP;    *pb_out = PORT_BOTTOM; }
        return;
    }

    /* Diagonal / Decision diamond side-branching */
    if (a->shape == SHAPE_DECISION && adx > 24) {
        *pa_out = (dx > 0) ? PORT_RIGHT : PORT_LEFT;
        *pb_out = (dy > 0) ? PORT_TOP : PORT_BOTTOM;
        return;
    }

    if (adx >= ady) {
        if (dx > 0) { *pa_out = PORT_RIGHT; *pb_out = PORT_LEFT; }
        else        { *pa_out = PORT_LEFT;  *pb_out = PORT_RIGHT; }
    } else {
        if (dy > 0) { *pa_out = PORT_BOTTOM; *pb_out = PORT_TOP; }
        else        { *pa_out = PORT_TOP;    *pb_out = PORT_BOTTOM; }
    }
}

static struct Pt node_port_point(const struct FlowNode *nd, int port, int offset) {
    struct Pt p;
    int hx = nd->w / 2;
    int hy = nd->h / 2;
    int max_off = (nd->shape == SHAPE_DECISION) ? 0 : 10;
    offset = ag_clamp(offset, -max_off, max_off);

    if (port == PORT_TOP) {
        p.x = nd->cx + offset;
        p.y = nd->cy - hy;
    } else if (port == PORT_BOTTOM) {
        p.x = nd->cx + offset;
        p.y = nd->cy + hy;
    } else if (port == PORT_RIGHT) {
        int skew_adj = (nd->shape == SHAPE_IO) ? 4 : 0;
        p.x = nd->cx + hx - skew_adj;
        p.y = nd->cy + offset;
    } else {
        int skew_adj = (nd->shape == SHAPE_IO) ? 4 : 0;
        p.x = nd->cx - hx + skew_adj;
        p.y = nd->cy + offset;
    }
    return p;
}

static int compute_port_offset(const struct Diagram *d, int edge_idx,
                               int node_idx, int port, int is_src) {
    /* Spread multiple edges entering/leaving the same node port */
    int total = 0;
    int rank = 0;
    for (int i = 0; i < d->n_edges; ++i) {
        int pa, pb;
        choose_edge_ports(&d->nodes[d->edges[i].src], &d->nodes[d->edges[i].dst], &pa, &pb);
        int match_src = (d->edges[i].src == node_idx && pa == port);
        int match_dst = (d->edges[i].dst == node_idx && pb == port);
        if (match_src || match_dst) {
            if (i < edge_idx) rank++;
            total++;
        }
    }
    (void)is_src;
    if (total <= 1) return 0;
    int spacing = (total >= 4) ? 6 : 8;
    return (rank * spacing) - ((total - 1) * spacing) / 2;
}

/* Route edge into 2..6 polyline points. Returns number of points. */
static int route_edge_points(const struct Diagram *d, int edge_idx, struct Pt pts[6]) {
    const struct FlowEdge *e = &d->edges[edge_idx];
    const struct FlowNode *a = &d->nodes[e->src];
    const struct FlowNode *b = &d->nodes[e->dst];

    int pa, pb;
    choose_edge_ports(a, b, &pa, &pb);

    int off_a = compute_port_offset(d, edge_idx, e->src, pa, 1);
    int off_b = compute_port_offset(d, edge_idx, e->dst, pb, 0);

    /* Slight separation if reverse edge B -> A also exists */
    if (diag_find_edge(d, e->dst, e->src) >= 0) {
        int bump = (e->src < e->dst) ? -6 : 6;
        off_a += bump;
        off_b += bump;
    }

    struct Pt p0 = node_port_point(a, pa, off_a);
    struct Pt p1 = node_port_point(b, pb, off_b);

    if (d->route_mode == ROUTE_ANGLED) {
        pts[0] = p0;
        pts[1] = p1;
        return 2;
    }

    /* Orthogonal (Manhattan) routing */
    int a_horiz = (pa == PORT_LEFT || pa == PORT_RIGHT);
    int b_horiz = (pb == PORT_LEFT || pb == PORT_RIGHT);

    if (a_horiz && b_horiz) {
        if (ag_abs(p1.y - p0.y) <= 2) {
            pts[0] = p0;
            pts[1].x = p1.x;
            pts[1].y = p0.y;
            return 2;
        }
        int forward = (pa == PORT_RIGHT && p1.x > p0.x + 8) ||
                      (pa == PORT_LEFT  && p1.x < p0.x - 8);
        if (forward) {
            int mx = (p0.x + p1.x) / 2;
            /* Outer converging fan-in branches bend closer to target so parallel
             * bus channels never cross each other */
            if (off_b != 0) {
                int shift = ag_abs(off_b) - 5;
                mx += (pa == PORT_RIGHT) ? shift : -shift;
            }
            pts[0] = p0;
            pts[1].x = mx; pts[1].y = p0.y;
            pts[2].x = mx; pts[2].y = p1.y;
            pts[3] = p1;
            return 4;
        }
        /* Wrap-around */
        int sx = (pa == PORT_RIGHT) ? (ag_max(p0.x, p1.x) + 16)
                                    : (ag_min(p0.x, p1.x) - 16);
        int my = (p0.y + p1.y) / 2;
        pts[0] = p0;
        pts[1].x = sx; pts[1].y = p0.y;
        pts[2].x = sx; pts[2].y = my;
        pts[3].x = (pb == PORT_LEFT ? p1.x - 14 : p1.x + 14); pts[3].y = my;
        pts[4].x = pts[3].x; pts[4].y = p1.y;
        pts[5] = p1;
        return 6;
    }

    if (!a_horiz && !b_horiz) {
        if (ag_abs(p1.x - p0.x) <= 2) {
            pts[0] = p0;
            pts[1].x = p0.x;
            pts[1].y = p1.y;
            return 2;
        }
        int forward = (pa == PORT_BOTTOM && p1.y > p0.y + 8) ||
                      (pa == PORT_TOP    && p1.y < p0.y - 8);
        if (forward) {
            int my = (p0.y + p1.y) / 2;
            pts[0] = p0;
            pts[1].x = p0.x; pts[1].y = my;
            pts[2].x = p1.x; pts[2].y = my;
            pts[3] = p1;
            return 4;
        }
        int sy = (pa == PORT_BOTTOM) ? (ag_max(p0.y, p1.y) + 16)
                                     : (ag_min(p0.y, p1.y) - 16);
        int mx = (p0.x + p1.x) / 2;
        pts[0] = p0;
        pts[1].x = p0.x; pts[1].y = sy;
        pts[2].x = mx;   pts[2].y = sy;
        pts[3].x = mx;   pts[3].y = (pb == PORT_TOP ? p1.y - 14 : p1.y + 14);
        pts[4].x = p1.x; pts[4].y = pts[3].y;
        pts[5] = p1;
        return 6;
    }

    /* Mixed: Horizontal -> Vertical (clean L-elbow) */
    if (a_horiz && !b_horiz) {
        int good_x = (pa == PORT_RIGHT && p1.x > p0.x + 6) ||
                     (pa == PORT_LEFT  && p1.x < p0.x - 6);
        int good_y = (pb == PORT_TOP    && p0.y < p1.y - 6) ||
                     (pb == PORT_BOTTOM && p0.y > p1.y + 6);
        if (good_x && good_y) {
            pts[0] = p0;
            pts[1].x = p1.x; pts[1].y = p0.y;
            pts[2] = p1;
            return 3;
        }
        int sx = p0.x + (pa == PORT_RIGHT ? 14 : -14);
        int sy = p1.y + (pb == PORT_TOP ? -14 : 14);
        pts[0] = p0;
        pts[1].x = sx;   pts[1].y = p0.y;
        pts[2].x = sx;   pts[2].y = sy;
        pts[3].x = p1.x; pts[3].y = sy;
        pts[4] = p1;
        return 5;
    }

    /* Mixed: Vertical -> Horizontal (clean L-elbow) */
    {
        int good_y = (pa == PORT_BOTTOM && p1.y > p0.y + 6) ||
                     (pa == PORT_TOP    && p1.y < p0.y - 6);
        int good_x = (pb == PORT_LEFT  && p0.x < p1.x - 6) ||
                     (pb == PORT_RIGHT && p0.x > p1.x + 6);
        if (good_x && good_y) {
            pts[0] = p0;
            pts[1].x = p0.x; pts[1].y = p1.y;
            pts[2] = p1;
            return 3;
        }
        int sy = p0.y + (pa == PORT_BOTTOM ? 14 : -14);
        int sx = p1.x + (pb == PORT_LEFT ? -14 : 14);
        pts[0] = p0;
        pts[1].x = p0.x; pts[1].y = sy;
        pts[2].x = sx;   pts[2].y = sy;
        pts[3].x = sx;   pts[3].y = p1.y;
        pts[4] = p1;
        return 5;
    }
}

static unsigned edge_semantic_color(const struct FlowEdge *e, int is_sel) {
    if (is_sel) return COL_EDGE_SEL;
    if (vu_stricmp(e->label, "OK") == 0 || vu_stricmp(e->label, "YES") == 0 ||
        vu_stricmp(e->label, "PASS") == 0 || vu_stricmp(e->label, "ready") == 0)
        return COL_EDGE_OK;
    if (vu_stricmp(e->label, "FAIL") == 0 || vu_stricmp(e->label, "NO") == 0 ||
        vu_stricmp(e->label, "MUTE") == 0)
        return COL_EDGE_FAIL;
    return COL_EDGE;
}

static void draw_arrowhead(int px, int py, int tx, int ty, unsigned col) {
    int vx = tx - px;
    int vy = ty - py;
    int len = (int)ag_isqrt((unsigned)(vx * vx + vy * vy));
    if (len < 1) return;

    int ux = (vx * 256) / len;
    int uy = (vy * 256) / len;
    int nx = -uy;
    int ny = ux;

    int alen = 8;
    int aw = 4;
    int bx = tx - (ux * alen) / 256;
    int by = ty - (uy * alen) / 256;

    int lx = bx + (nx * aw) / 256;
    int ly = by + (ny * aw) / 256;
    int rx = bx - (nx * aw) / 256;
    int ry = by - (ny * aw) / 256;

    cv_tri(tx, ty, lx, ly, rx, ry, col);
    cv_line(tx, ty, lx, ly, col);
    cv_line(tx, ty, rx, ry, col);
}

static void draw_edge_connector(const struct Diagram *d, int idx, int is_sel) {
    struct Pt pts[6];
    int n = route_edge_points(d, idx, pts);
    if (n < 2) return;

    const struct FlowEdge *e = &d->edges[idx];
    unsigned col = edge_semantic_color(e, is_sel);
    unsigned glow = is_sel ? ag_blend(COL_CANVAS_BG, COL_EDGE_SEL, 75)
                           : ag_blend(COL_CANVAS_BG, col, 45);

    /* Shorten the final segment slightly so shaft terminates cleanly inside arrowhead */
    struct Pt draw_end = pts[n - 1];
    {
        int vx = pts[n - 1].x - pts[n - 2].x;
        int vy = pts[n - 1].y - pts[n - 2].y;
        int len = (int)ag_isqrt((unsigned)(vx * vx + vy * vy));
        if (len > 7) {
            draw_end.x = pts[n - 1].x - (vx * 6) / len;
            draw_end.y = pts[n - 1].y - (vy * 6) / len;
        }
    }

    /* Draw subtle halo + crisp polyline segments */
    for (int i = 0; i < n - 1; ++i) {
        int x0 = pts[i].x, y0 = pts[i].y;
        int x1 = (i == n - 2) ? draw_end.x : pts[i + 1].x;
        int y1 = (i == n - 2) ? draw_end.y : pts[i + 1].y;
        cv_line_a(x0, y0 - 1, x1, y1 - 1, glow, 140);
        cv_line_a(x0, y0 + 1, x1, y1 + 1, glow, 140);
        cv_line_a(x0 - 1, y0, x1 - 1, y1, glow, 140);
        cv_line_a(x0 + 1, y0, x1 + 1, y1, glow, 140);
        cv_line(x0, y0, x1, y1, col);
        if (is_sel) {
            /* Slightly bolder highlight when selected */
            if (ag_abs(x1 - x0) >= ag_abs(y1 - y0))
                cv_line(x0, y0 + 1, x1, y1 + 1, col);
            else
                cv_line(x0 + 1, y0, x1 + 1, y1, col);
        }
    }

    /* Crisp departure dot on source port */
    cv_rect(pts[0].x - 1, pts[0].y - 1, 3, 3, col);

    /* Crisp vector-aligned arrowhead into target boundary */
    draw_arrowhead(pts[n - 2].x, pts[n - 2].y, pts[n - 1].x, pts[n - 1].y, col);
}

static void draw_edge_label_pill(const struct Diagram *d, int idx, int is_sel) {
    const struct FlowEdge *e = &d->edges[idx];
    int editing_this = (g_edit_mode == 2 && idx == g_sel_edge);
    if (!editing_this && e->label[0] == 0) return;

    struct Pt pts[6];
    int n = route_edge_points(d, idx, pts);
    if (n < 2) return;

    char disp[EDGE_LABEL_MAX + 2];
    if (editing_this) {
        ag_scpy(disp, g_edit_buf, EDGE_LABEL_MAX);
        str_cat_ch(disp, (int)sizeof(disp), '_');
    } else {
        ag_scpy(disp, e->label, EDGE_LABEL_MAX);
    }

    int tw = ag_slen(disp) * 6;
    int bw = tw + 6;
    int bh = 11;

    /* Find the cleanest straight segment for the label pill */
    int best_seg = 0;
    int best_len = -1;
    for (int i = 0; i < n - 1; ++i) {
        int ddx = pts[i + 1].x - pts[i].x;
        int ddy = pts[i + 1].y - pts[i].y;
        int l2 = ddx * ddx + ddy * ddy;
        if (l2 > best_len) {
            best_len = l2;
            best_seg = i;
        }
    }
    /* For converging horizontal Z-elbows (fan-in bus), place short labels on
     * the spacious departure stem so adjacent bus labels never collide */
    if (n == 4 && pts[0].y == pts[1].y) {
        int seg0_len = ag_abs(pts[1].x - pts[0].x);
        int pa, pb;
        choose_edge_ports(&d->nodes[e->src], &d->nodes[e->dst], &pa, &pb);
        if (compute_port_offset(d, idx, e->dst, pb, 0) != 0 && seg0_len >= bw + 4) {
            best_seg = 0;
        }
    }

    int mx = (pts[best_seg].x + pts[best_seg + 1].x) / 2;
    int my = (pts[best_seg].y + pts[best_seg + 1].y) / 2;

    int bx = ag_clamp(mx - bw / 2, CANVAS_X + 2, CANVAS_R - bw - 2);
    int by = ag_clamp(my - bh / 2, CANVAS_Y + 20, CANVAS_B - bh - 2);

    unsigned col = edge_semantic_color(e, is_sel);
    unsigned bg = is_sel ? 0x26210bu : 0x0d1422u;
    unsigned bd = is_sel ? COL_EDGE_SEL : ag_blend(0x1e2c44u, col, 120);
    unsigned fg = is_sel ? 0xffffffu : ag_blend(0xdbe8f8u, col, 110);

    cv_rect(bx, by, bw, bh, bg);
    cv_frame(bx, by, bw, bh, bd);
    cv_text(bx + 3, by + 2, disp, fg);
}

static int dist_sq_pt_seg(int px, int py, int x0, int y0, int x1, int y1) {
    int vx = x1 - x0, vy = y1 - y0;
    int wx = px - x0, wy = py - y0;
    int c1 = wx * vx + wy * vy;
    if (c1 <= 0) return wx * wx + wy * wy;
    int c2 = vx * vx + vy * vy;
    if (c2 <= c1) {
        int dx = px - x1, dy = py - y1;
        return dx * dx + dy * dy;
    }
    /* Integer projection */
    int qx = x0 + (vx * c1) / c2;
    int qy = y0 + (vy * c1) / c2;
    int dx = px - qx, dy = py - qy;
    return dx * dx + dy * dy;
}

static int find_edge_at(const struct Diagram *d, int mx, int my) {
    int best = -1;
    int best_d2 = 42; /* ~6.5px click radius */
    for (int i = 0; i < d->n_edges; ++i) {
        struct Pt pts[6];
        int n = route_edge_points(d, i, pts);
        for (int s = 0; s < n - 1; ++s) {
            int d2 = dist_sq_pt_seg(mx, my, pts[s].x, pts[s].y, pts[s + 1].x, pts[s + 1].y);
            if (d2 < best_d2) {
                best_d2 = d2;
                best = i;
            }
        }
    }
    return best;
}

/* =========================================================================
 * .flow File Serialization & Parsing + Unique File / BMP Export
 * ========================================================================= */

static int serialize_flow(const struct Diagram *d, char *out, int cap) {
    if (cap < 64) return 0;
    out[0] = 0;
    str_cat(out, cap, "VIBEFLOW 1\n");
    str_cat(out, cap, "TITLE ");
    str_cat(out, cap, d->title[0] ? d->title : "VibeFlow Diagram");
    str_cat_ch(out, cap, '\n');
    str_cat(out, cap, "ROUTE ");
    str_cat_int(out, cap, d->route_mode);
    str_cat_ch(out, cap, '\n');
    str_cat(out, cap, "SNAP ");
    str_cat_int(out, cap, d->snap_grid);
    str_cat_ch(out, cap, '\n');

    for (int i = 0; i < d->n_nodes; ++i) {
        const struct FlowNode *nd = &d->nodes[i];
        str_cat(out, cap, "NODE ");
        str_cat_int(out, cap, nd->shape);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, nd->cx);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, nd->cy);
        str_cat_ch(out, cap, ' ');
        str_cat(out, cap, nd->label);
        str_cat_ch(out, cap, '\n');
    }

    for (int i = 0; i < d->n_edges; ++i) {
        const struct FlowEdge *e = &d->edges[i];
        str_cat(out, cap, "EDGE ");
        str_cat_int(out, cap, e->src);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, e->dst);
        if (e->label[0]) {
            str_cat_ch(out, cap, ' ');
            str_cat(out, cap, e->label);
        }
        str_cat_ch(out, cap, '\n');
    }

    str_cat(out, cap, "END\n");
    return ag_slen(out);
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

static int next_int_tok(const char **pp, int *out_val) {
    const char *p = skip_ws(*pp);
    if (!*p) return 0;
    int neg = 0;
    if (*p == '-') { neg = 1; ++p; }
    else if (*p == '+') ++p;
    if (*p < '0' || *p > '9') return 0;
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        ++p;
    }
    *out_val = neg ? -v : v;
    *pp = p;
    return 1;
}

static int parse_flow(const char *src, struct Diagram *out) {
    if (!src || !out) return 0;
    struct Diagram tmp;
    diag_clear(&tmp, "Loaded Diagram");

    int saw_header = 0;
    const char *p = src;
    while (*p) {
        char line[128];
        int li = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (li < (int)sizeof(line) - 1) line[li++] = *p;
            ++p;
        }
        line[li] = 0;
        while (*p == '\n' || *p == '\r') ++p;

        const char *q = skip_ws(line);
        if (*q == 0 || *q == '#') continue;

        if (vu_strncmp(q, "VIBEFLOW ", 9) == 0) {
            saw_header = 1;
            continue;
        }
        if (vu_strncmp(q, "TITLE ", 6) == 0) {
            ag_scpy(tmp.title, skip_ws(q + 6), TITLE_MAX);
            continue;
        }
        if (vu_strncmp(q, "ROUTE ", 6) == 0) {
            const char *r = q + 6;
            int v = 0;
            if (next_int_tok(&r, &v)) tmp.route_mode = (v != 0) ? ROUTE_ANGLED : ROUTE_ORTHO;
            continue;
        }
        if (vu_strncmp(q, "SNAP ", 5) == 0) {
            const char *r = q + 5;
            int v = 1;
            if (next_int_tok(&r, &v)) tmp.snap_grid = (v != 0) ? 1 : 0;
            continue;
        }
        if (vu_strncmp(q, "NODE ", 5) == 0) {
            const char *r = q + 5;
            int shape = 0, cx = 0, cy = 0;
            if (!next_int_tok(&r, &shape) || !next_int_tok(&r, &cx) || !next_int_tok(&r, &cy))
                return 0;
            if (shape < 0 || shape >= SHAPE_COUNT) return 0;
            r = skip_ws(r);
            if (diag_add_node(&tmp, shape, cx, cy, *r ? r : g_styles[shape].def_label) < 0)
                return 0;
            continue;
        }
        if (vu_strncmp(q, "EDGE ", 5) == 0) {
            const char *r = q + 5;
            int s = 0, t = 0;
            if (!next_int_tok(&r, &s) || !next_int_tok(&r, &t)) return 0;
            r = skip_ws(r);
            if (diag_add_edge(&tmp, s, t, r) < 0) return 0;
            continue;
        }
        if (vu_strcmp(q, "END") == 0) {
            break;
        }
    }

    if (!saw_header) return 0;
    vu_memcpy(out, &tmp, sizeof(*out));
    return 1;
}

static long save_file_unique(const char *base_no_ext, const char *ext,
                             const void *data, unsigned len,
                             char *saved_path, int path_cap) {
    char path[72];
    path[0] = 0;
    str_cat(path, (int)sizeof(path), base_no_ext);
    str_cat(path, (int)sizeof(path), ext);
    long rc = vibe_save_file(path, data, len);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_cat(path, (int)sizeof(path), base_no_ext);
        str_cat_ch(path, (int)sizeof(path), '-');
        str_cat_int(path, (int)sizeof(path), n);
        str_cat(path, (int)sizeof(path), ext);
        rc = vibe_save_file(path, data, len);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long save_bmp_unique(const char *base_no_ext, char *saved_path, int path_cap) {
    char path[72];
    path[0] = 0;
    str_cat(path, (int)sizeof(path), base_no_ext);
    str_cat(path, (int)sizeof(path), ".bmp");
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_cat(path, (int)sizeof(path), base_no_ext);
        str_cat_ch(path, (int)sizeof(path), '-');
        str_cat_int(path, (int)sizeof(path), n);
        str_cat(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static int load_flow_from_path(const char *path) {
    long n = vibe_read_file(path, g_flow_io, (unsigned)(sizeof(g_flow_io) - 1u));
    if (n <= 0) return 0;
    g_flow_io[n] = 0;
    if (!parse_flow(g_flow_io, &g_diag)) return 0;
    g_preset = PRESET_CUSTOM;
    g_sel_node = -1;
    g_sel_edge = -1;
    g_move_armed = 0;
    g_link_src = -1;
    g_edit_mode = 0;
    return 1;
}

static void action_save_flow(void) {
    int len = serialize_flow(&g_diag, g_flow_io, (int)sizeof(g_flow_io));
    char saved[72];
    long rc = save_file_unique("/home/user/diagram", ".flow",
                               g_flow_io, (unsigned)len, saved, (int)sizeof(saved));
    if (rc >= 0) {
        ag_scpy(g_last_flow_path, saved, (int)sizeof(g_last_flow_path));
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Saved ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("Save failed (VibeFS error)");
    }
}

static void action_load_flow(void) {
    const char *path = g_last_flow_path[0] ? g_last_flow_path : "/home/user/diagram.flow";
    if (load_flow_from_path(path)) {
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Loaded ");
        str_cat(msg, (int)sizeof(msg), path);
        set_status(msg);
    } else if (g_last_flow_path[0] && load_flow_from_path("/home/user/diagram.flow")) {
        set_status("Loaded /home/user/diagram.flow");
    } else {
        set_status("No diagram found at /home/user/diagram.flow");
    }
}

/* =========================================================================
 * Full 640x360 Studio Renderer
 * ========================================================================= */

static void draw_mini_shape_icon(int x, int y, int shape) {
    unsigned col = g_styles[shape].accent;
    unsigned fill = g_styles[shape].fill_top;
    if (shape == SHAPE_PILL) {
        ag_rect(x + 2, y + 2, 10, 9, fill);
        ag_fill_circle(x + 3, y + 6, 4, fill);
        ag_fill_circle(x + 11, y + 6, 4, fill);
        ag_rect(x + 3, y + 2, 9, 1, col);
        ag_rect(x + 3, y + 10, 9, 1, col);
        ag_circle(x + 3, y + 6, 4, col);
        ag_circle(x + 11, y + 6, 4, col);
        ag_rect(x + 4, y + 3, 7, 7, fill);
    } else if (shape == SHAPE_PROCESS) {
        ag_panel(x + 1, y + 2, 13, 9, fill, col);
        ag_rect(x + 2, y + 3, 11, 1, g_styles[shape].hi);
    } else if (shape == SHAPE_DECISION) {
        int cx = x + 7, cy = y + 6;
        ag_tri(cx, cy - 5, cx + 6, cy, cx - 6, cy, fill);
        ag_tri(cx, cy + 5, cx + 6, cy, cx - 6, cy, fill);
        ag_line(cx, cy - 5, cx + 6, cy, col);
        ag_line(cx + 6, cy, cx, cy + 5, col);
        ag_line(cx, cy + 5, cx - 6, cy, col);
        ag_line(cx - 6, cy, cx, cy - 5, col);
    } else if (shape == SHAPE_DB) {
        ag_rect(x + 2, y + 3, 11, 7, fill);
        ag_rect(x + 3, y + 1, 9, 3, ag_blend(fill, col, 90));
        ag_frame(x + 2, y + 1, 11, 3, col);
        ag_rect(x + 2, y + 3, 1, 8, col);
        ag_rect(x + 12, y + 3, 1, 8, col);
        ag_rect(x + 3, y + 10, 9, 1, col);
    } else {
        /* Parallelogram */
        for (int j = 0; j < 9; ++j) {
            int sh = 3 - (3 * j) / 8;
            ag_rect(x + 1 + sh, y + 2 + j, 10, 1, fill);
        }
        ag_line(x + 4, y + 2, x + 13, y + 2, col);
        ag_line(x + 13, y + 2, x + 10, y + 10, col);
        ag_line(x + 10, y + 10, x + 1, y + 10, col);
        ag_line(x + 1, y + 10, x + 4, y + 2, col);
    }
}

static void draw_topbar(void) {
    ag_grad_h(0, 0, AG_W, TOP_H, 0x131a28u, 0x1d273eu);
    ag_rect(0, TOP_H - 1, AG_W, 1, AG_BORDER);

    /* Dual emerald/cyan brand accent bar + title */
    ag_rect(5, 4, 3, 7, g_styles[SHAPE_PILL].accent);
    ag_rect(5, 12, 3, 7, g_styles[SHAPE_PROCESS].accent);
    ag_text(12, 8, "VibeFlow", AG_TEXT);

    static const char *const pnames[3] = { "1:Boot", "2:SSH2", "3:Audio" };
    for (int i = 0; i < 3; ++i) {
        ag_button(r_preset[i].x, r_preset[i].y, r_preset[i].w, r_preset[i].h,
                  pnames[i], g_preset == i + 1, AG_ACCENT, 0, 0, 0);
    }

    ag_button(r_snap.x, r_snap.y, r_snap.w, r_snap.h,
              g_diag.snap_grid ? "SNAP" : "FREE",
              g_diag.snap_grid, AG_OK, 0, 0, 0);
    ag_button(r_route.x, r_route.y, r_route.w, r_route.h,
              g_diag.route_mode == ROUTE_ORTHO ? "ORTHO" : "ANGLE",
              g_diag.route_mode == ROUTE_ANGLED, AG_ACCENT2, 0, 0, 0);
    ag_button(r_new.x, r_new.y, r_new.w, r_new.h, "NEW", 0, AG_DANGER, 0, 0, 0);

    ag_button(r_save.x, r_save.y, r_save.w, r_save.h, "SAVE", 0, AG_OK, 0, 0, 0);
    ag_button(r_load.x, r_load.y, r_load.w, r_load.h, "LOAD", 0, AG_ACCENT, 0, 0, 0);
    ag_button(r_bmp.x,  r_bmp.y,  r_bmp.w,  r_bmp.h,  "BMP",  0, AG_WARN, 0, 0, 0);

    /* Compact live Node/Edge counter badge */
    char stats[28];
    stats[0] = 0;
    str_cat_int(stats, (int)sizeof(stats), g_diag.n_nodes);
    str_cat(stats, (int)sizeof(stats), "/24N ");
    str_cat_int(stats, (int)sizeof(stats), g_diag.n_edges);
    str_cat(stats, (int)sizeof(stats), "/32E");
    ag_panel(518, 4, 117, 16, AG_WELL, AG_BORDER);
    int sw = ag_slen(stats) * 6;
    ag_text(518 + (117 - sw) / 2, 8, stats, AG_ACCENT);
}

static void draw_sidebar(void) {
    ag_rect(0, TOP_H, SIDE_W, CANVAS_H, AG_PANEL);
    ag_rect(SIDE_W - 1, TOP_H, 1, CANVAS_H, AG_BORDER);

    ag_text(7, 29, "TOOLS", AG_MUTED);
    static const char *const tnames[3] = { "SELECT", "LINK A>B", "DELETE" };
    static const unsigned tacc[3] = { AG_ACCENT, AG_WARN, AG_DANGER };
    for (int i = 0; i < 3; ++i) {
        ag_button(r_tool[i].x, r_tool[i].y, r_tool[i].w, r_tool[i].h,
                  tnames[i], g_tool == i, tacc[i], 0, 0, 0);
    }

    ag_rect(6, 108, SIDE_W - 13, 1, AG_BORDER);
    ag_text(7, 113, "ADD SHAPE", AG_MUTED);

    for (int s = 0; s < SHAPE_COUNT; ++s) {
        int active = (g_tool == TOOL_ADD && g_add_shape == s);
        unsigned acc = g_styles[s].accent;
        unsigned bg = active ? ag_blend(AG_PANEL2, acc, 78) : AG_PANEL2;
        unsigned bd = active ? acc : AG_BORDER;
        ag_panel(r_shape[s].x, r_shape[s].y, r_shape[s].w, r_shape[s].h, bg, bd);
        if (active) ag_rect(r_shape[s].x + 1, r_shape[s].y + 1, 2, r_shape[s].h - 2, acc);
        draw_mini_shape_icon(r_shape[s].x + 5, r_shape[s].y + 5, s);
        ag_text(r_shape[s].x + 24, r_shape[s].y + 8, g_styles[s].short_name,
                active ? 0xffffffu : AG_TEXT);
    }

    ag_rect(6, 256, SIDE_W - 13, 1, AG_BORDER);
    ag_text(7, 261, "INSPECTOR", AG_MUTED);

    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        const struct FlowNode *nd = &g_diag.nodes[g_sel_node];
        const struct ShapeStyle *st = &g_styles[nd->shape];
        ag_text_clip(6, 272, 74, st->name, st->hi);
        ag_text_clip(6, 281, 74, nd->label, AG_TEXT);

        char xy[24];
        xy[0] = 0;
        str_cat(xy, (int)sizeof(xy), "X:");
        str_cat_int(xy, (int)sizeof(xy), nd->cx);
        str_cat(xy, (int)sizeof(xy), " Y:");
        str_cat_int(xy, (int)sizeof(xy), nd->cy);
        ag_text_clip(6, 290, 74, xy, AG_MUTED);

        ag_button(r_insp_top.x, r_insp_top.y, r_insp_top.w, r_insp_top.h,
                  g_edit_mode == 1 ? "DONE" : "RENAME",
                  g_edit_mode == 1, st->accent, 0, 0, 0);
        ag_button(r_insp_l.x, r_insp_l.y, r_insp_l.w, r_insp_l.h,
                  "SHP", 0, st->accent, 0, 0, 0);
        ag_button(r_insp_r.x, r_insp_r.y, r_insp_r.w, r_insp_r.h,
                  "DEL", 0, AG_DANGER, 0, 0, 0);
    } else if (g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        const struct FlowEdge *e = &g_diag.edges[g_sel_edge];
        ag_text(6, 272, "Connector", COL_EDGE_SEL);
        char ep[24];
        ep[0] = 0;
        str_cat_ch(ep, (int)sizeof(ep), '#');
        str_cat_int(ep, (int)sizeof(ep), e->src);
        str_cat(ep, (int)sizeof(ep), " -> #");
        str_cat_int(ep, (int)sizeof(ep), e->dst);
        ag_text_clip(6, 281, 74, ep, AG_TEXT);
        ag_text_clip(6, 290, 74, e->label[0] ? e->label : "(unlabeled)", AG_MUTED);

        ag_button(r_insp_top.x, r_insp_top.y, r_insp_top.w, r_insp_top.h,
                  g_edit_mode == 2 ? "DONE" : "LABEL",
                  g_edit_mode == 2, COL_EDGE_SEL, 0, 0, 0);
        ag_button(r_insp_l.x, r_insp_l.y, r_insp_l.w, r_insp_l.h,
                  "FLIP", 0, AG_ACCENT, 0, 0, 0);
        ag_button(r_insp_r.x, r_insp_r.y, r_insp_r.w, r_insp_r.h,
                  "DEL", 0, AG_DANGER, 0, 0, 0);
    } else {
        ag_text(6, 274, "Click node", AG_TEXT);
        ag_text(6, 285, "WASD move", AG_MUTED);
        ag_text(6, 296, "C: link A>B", AG_MUTED);
        ag_text(6, 307, "G: snap", AG_MUTED);
        ag_text(6, 318, "S/O: .flow", AG_MUTED);
        ag_text(6, 329, "E: .bmp", AG_MUTED);
    }
}

static void draw_canvas_grid(void) {
    cv_rect(CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H, COL_CANVAS_BG);

    unsigned cmin = g_diag.snap_grid ? COL_DOT_MIN_ON : COL_DOT_MIN_OFF;
    unsigned cmaj = g_diag.snap_grid ? COL_DOT_MAJ_ON : COL_DOT_MAJ_OFF;

    for (int y = GRID_Y0; y < CANVAS_B; y += GRID_STEP) {
        int maj_y = (((y - GRID_Y0) / GRID_STEP) % 4) == 0;
        for (int x = GRID_X0; x < CANVAS_R; x += GRID_STEP) {
            int maj_x = (((x - GRID_X0) / GRID_STEP) % 4) == 0;
            if (maj_x && maj_y) {
                cv_px(x, y, cmaj);
                cv_px(x - 1, y, cmin);
                cv_px(x + 1, y, cmin);
                cv_px(x, y - 1, cmin);
                cv_px(x, y + 1, cmin);
            } else {
                cv_px(x, y, cmin);
            }
        }
    }
}

static void draw_canvas_header_pill(void) {
    if (g_edit_mode) {
        char banner[80];
        banner[0] = 0;
        str_cat(banner, (int)sizeof(banner),
                g_edit_mode == 1 ? "RENAME NODE: " : "EDGE LABEL: ");
        str_cat(banner, (int)sizeof(banner), g_edit_buf);
        str_cat(banner, (int)sizeof(banner), "_   [Enter=OK Tab=Cancel]");
        int bw = ag_min(ag_slen(banner) * 6 + 14, CANVAS_W - 16);
        cv_rect(CANVAS_X + 8, CANVAS_Y + 4, bw, 15, 0x261d09u);
        cv_frame(CANVAS_X + 8, CANVAS_Y + 4, bw, 15, AG_WARN);
        cv_text(CANVAS_X + 14, CANVAS_Y + 8, banner, 0xfef3c7u);
        return;
    }

    int tw = ag_slen(g_diag.title) * 6 + 14;
    if (tw > 340) tw = 340;
    cv_rect(CANVAS_X + 8, CANVAS_Y + 4, tw, 15, 0x101827u);
    cv_frame(CANVAS_X + 8, CANVAS_Y + 4, tw, 15, AG_BORDER);
    ag_text_clip(CANVAS_X + 14, CANVAS_Y + 8, tw - 10, g_diag.title, AG_TEXT);

    /* Right-side mode pill */
    const char *mtag = (g_tool == TOOL_SELECT) ? "MODE: SELECT/MOVE"
                     : (g_tool == TOOL_LINK)   ? "MODE: LINK A -> B"
                     : (g_tool == TOOL_DELETE) ? "MODE: DELETE"
                                               : "MODE: ADD SHAPE";
    unsigned mcol = (g_tool == TOOL_SELECT) ? AG_ACCENT
                  : (g_tool == TOOL_LINK)   ? AG_WARN
                  : (g_tool == TOOL_DELETE) ? AG_DANGER
                                            : g_styles[g_add_shape].hi;
    int mw = ag_slen(mtag) * 6 + 12;
    int mx = CANVAS_R - mw - 8;
    cv_rect(mx, CANVAS_Y + 4, mw, 15, 0x101827u);
    cv_frame(mx, CANVAS_Y + 4, mw, 15, ag_blend(AG_BORDER, mcol, 130));
    cv_text(mx + 6, CANVAS_Y + 8, mtag, mcol);
}

static void render_frame(void) {
    draw_topbar();
    draw_sidebar();
    draw_canvas_grid();

    /* Layer 1: Arrow connectors */
    for (int i = 0; i < g_diag.n_edges; ++i) {
        if (i != g_sel_edge) draw_edge_connector(&g_diag, i, 0);
    }
    if (g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        draw_edge_connector(&g_diag, g_sel_edge, 1);
    }

    /* Layer 2: Flowchart nodes */
    for (int i = 0; i < g_diag.n_nodes; ++i) {
        if (i != g_sel_node) {
            draw_node(&g_diag.nodes[i], i, 0, i == g_link_src);
        }
    }
    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        draw_node(&g_diag.nodes[g_sel_node], g_sel_node, 1, g_sel_node == g_link_src);
    }

    /* Layer 3: Edge label pills on top of connectors for crisp readability */
    for (int i = 0; i < g_diag.n_edges; ++i) {
        if (i != g_sel_edge) draw_edge_label_pill(&g_diag, i, 0);
    }
    if (g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        draw_edge_label_pill(&g_diag, g_sel_edge, 1);
    }

    /* Layer 4: Subtle diagram title & active tool pill */
    draw_canvas_header_pill();

    /* Bottom status bar */
    const char *rhint = g_edit_mode ? "Enter:Save  Tab:Cancel"
                                    : "1-3 WASD C:Link G:Snap S/O/E Q";
    ag_statusbar(g_status, rhint);
}

/* =========================================================================
 * Inline Label Editing Helpers
 * ========================================================================= */

static void start_label_edit(void) {
    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        g_edit_mode = 1;
        g_edit_max = NODE_LABEL_MAX - 1;
        ag_scpy(g_edit_buf, g_diag.nodes[g_sel_node].label, NODE_LABEL_MAX);
        ag_scpy(g_edit_backup, g_edit_buf, NODE_LABEL_MAX);
        set_status("Typing node label... press Enter to save or Tab to cancel");
    } else if (g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        g_edit_mode = 2;
        g_edit_max = EDGE_LABEL_MAX - 1;
        ag_scpy(g_edit_buf, g_diag.edges[g_sel_edge].label, EDGE_LABEL_MAX);
        ag_scpy(g_edit_backup, g_edit_buf, EDGE_LABEL_MAX);
        set_status("Typing connector label... press Enter to save or Tab to cancel");
    }
}

static void finish_label_edit(int commit) {
    if (g_edit_mode == 1 && g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        const char *txt = commit ? g_edit_buf : g_edit_backup;
        if (txt[0] == 0) txt = g_styles[g_diag.nodes[g_sel_node].shape].def_label;
        ag_scpy(g_diag.nodes[g_sel_node].label, txt, NODE_LABEL_MAX);
        node_compute_size(&g_diag.nodes[g_sel_node]);
        node_clamp_pos(&g_diag.nodes[g_sel_node]);
        set_status(commit ? "Updated node label" : "Cancelled label edit");
    } else if (g_edit_mode == 2 && g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        const char *txt = commit ? g_edit_buf : g_edit_backup;
        ag_scpy(g_diag.edges[g_sel_edge].label, txt, EDGE_LABEL_MAX);
        set_status(commit ? "Updated connector label" : "Cancelled label edit");
    }
    g_edit_mode = 0;
}

/* =========================================================================
 * Interactive Mouse & Keyboard Handlers
 * ========================================================================= */

static void move_selected_node_by(int dx, int dy) {
    if (g_sel_node < 0 || g_sel_node >= g_diag.n_nodes) return;
    struct FlowNode *nd = &g_diag.nodes[g_sel_node];
    nd->cx += dx;
    nd->cy += dy;
    if (g_diag.snap_grid) {
        nd->cx = snap_coord(nd->cx, GRID_X0);
        nd->cy = snap_coord(nd->cy, GRID_Y0);
    }
    node_clamp_pos(nd);
    g_preset = PRESET_CUSTOM;
    char msg[96];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Moved '");
    str_cat(msg, (int)sizeof(msg), nd->label);
    str_cat(msg, (int)sizeof(msg), "' -> (");
    str_cat_int(msg, (int)sizeof(msg), nd->cx);
    str_cat_ch(msg, (int)sizeof(msg), ',');
    str_cat_int(msg, (int)sizeof(msg), nd->cy);
    str_cat_ch(msg, (int)sizeof(msg), ')');
    set_status(msg);
}

static void delete_selected_item(void) {
    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        char name[NODE_LABEL_MAX];
        ag_scpy(name, g_diag.nodes[g_sel_node].label, NODE_LABEL_MAX);
        diag_delete_node(&g_diag, g_sel_node);
        g_sel_node = -1;
        g_sel_edge = -1;
        g_move_armed = 0;
        g_link_src = -1;
        g_preset = PRESET_CUSTOM;
        char msg[80];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Deleted node '");
        str_cat(msg, (int)sizeof(msg), name);
        str_cat_ch(msg, (int)sizeof(msg), '\'');
        set_status(msg);
    } else if (g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        diag_delete_edge(&g_diag, g_sel_edge);
        g_sel_edge = -1;
        g_preset = PRESET_CUSTOM;
        set_status("Deleted connector");
    }
}

static void add_node_at(int shape, int mx, int my) {
    if (g_diag.n_nodes >= MAX_NODES) {
        set_status("Canvas full (max 24 nodes)");
        return;
    }
    int cx = g_diag.snap_grid ? snap_coord(mx, GRID_X0) : mx;
    int cy = g_diag.snap_grid ? snap_coord(my, GRID_Y0) : my;

    char lbl[NODE_LABEL_MAX];
    lbl[0] = 0;
    str_cat(lbl, NODE_LABEL_MAX, g_styles[shape].def_label);
    if (shape != SHAPE_DECISION) {
        str_cat_ch(lbl, NODE_LABEL_MAX, ' ');
        str_cat_int(lbl, NODE_LABEL_MAX, g_next_num++);
    }
    int ni = diag_add_node(&g_diag, shape, cx, cy, lbl);
    if (ni >= 0) {
        g_sel_node = ni;
        g_sel_edge = -1;
        g_move_armed = 0;
        g_preset = PRESET_CUSTOM;
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Added ");
        str_cat(msg, (int)sizeof(msg), g_styles[shape].name);
        str_cat(msg, (int)sizeof(msg), " '");
        str_cat(msg, (int)sizeof(msg), g_diag.nodes[ni].label);
        str_cat(msg, (int)sizeof(msg), "' (Enter to rename)");
        set_status(msg);
    }
}

static void handle_canvas_click(int mx, int my) {
    if (g_edit_mode) finish_label_edit(1);

    /* ADD SHAPE MODE */
    if (g_tool == TOOL_ADD) {
        add_node_at(g_add_shape, mx, my);
        return;
    }

    /* DELETE MODE */
    if (g_tool == TOOL_DELETE) {
        int ni = find_node_at(&g_diag, mx, my);
        if (ni >= 0) {
            g_sel_node = ni;
            g_sel_edge = -1;
            delete_selected_item();
            return;
        }
        int ei = find_edge_at(&g_diag, mx, my);
        if (ei >= 0) {
            g_sel_edge = ei;
            g_sel_node = -1;
            delete_selected_item();
            return;
        }
        set_status("Click any node or arrow to delete");
        return;
    }

    /* LINK A -> B MODE */
    if (g_tool == TOOL_LINK) {
        int ni = find_node_at(&g_diag, mx, my);
        if (ni < 0) {
            g_link_src = -1;
            set_status("Link cancelled - click source node A first");
            return;
        }
        if (g_link_src < 0) {
            g_link_src = ni;
            g_sel_node = ni;
            g_sel_edge = -1;
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Link from '");
            str_cat(msg, (int)sizeof(msg), g_diag.nodes[ni].label);
            str_cat(msg, (int)sizeof(msg), "' -> click target node B");
            set_status(msg);
            return;
        }
        if (ni == g_link_src) {
            g_link_src = -1;
            set_status("Link cancelled (select two different nodes)");
            return;
        }
        const char *def_lbl = "";
        if (g_diag.nodes[g_link_src].shape == SHAPE_DECISION) {
            /* Alternate YES / NO automatically for decision branches */
            int out_cnt = 0;
            for (int i = 0; i < g_diag.n_edges; ++i) {
                if (g_diag.edges[i].src == g_link_src) out_cnt++;
            }
            def_lbl = (out_cnt == 0) ? "YES" : "NO";
        }
        int ei = diag_add_edge(&g_diag, g_link_src, ni, def_lbl);
        if (ei >= 0) {
            g_preset = PRESET_CUSTOM;
            g_sel_edge = ei;
            g_sel_node = -1;
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Linked '");
            str_cat(msg, (int)sizeof(msg), g_diag.nodes[g_link_src].label);
            str_cat(msg, (int)sizeof(msg), "' -> '");
            str_cat(msg, (int)sizeof(msg), g_diag.nodes[ni].label);
            str_cat(msg, (int)sizeof(msg), "' (Enter to label)");
            set_status(msg);
        } else {
            set_status("Max 32 connectors reached");
        }
        g_link_src = -1;
        return;
    }

    /* SELECT / MOVE MODE */
    int ni = find_node_at(&g_diag, mx, my);
    if (ni >= 0) {
        g_sel_node = ni;
        g_sel_edge = -1;
        g_move_armed = 1;
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Selected '");
        str_cat(msg, (int)sizeof(msg), g_diag.nodes[ni].label);
        str_cat(msg, (int)sizeof(msg), "' - WASD or click destination to move");
        set_status(msg);
        return;
    }

    /* If a node was just selected, clicking empty canvas moves it there! */
    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes && g_move_armed) {
        struct FlowNode *nd = &g_diag.nodes[g_sel_node];
        nd->cx = g_diag.snap_grid ? snap_coord(mx, GRID_X0) : mx;
        nd->cy = g_diag.snap_grid ? snap_coord(my, GRID_Y0) : my;
        node_clamp_pos(nd);
        g_move_armed = 0;
        g_preset = PRESET_CUSTOM;
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Moved '");
        str_cat(msg, (int)sizeof(msg), nd->label);
        str_cat(msg, (int)sizeof(msg), "' (WASD to nudge, click canvas to deselect)");
        set_status(msg);
        return;
    }

    int ei = find_edge_at(&g_diag, mx, my);
    if (ei >= 0) {
        g_sel_edge = ei;
        g_sel_node = -1;
        g_move_armed = 0;
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Selected arrow '");
        str_cat(msg, (int)sizeof(msg), g_diag.nodes[g_diag.edges[ei].src].label);
        str_cat(msg, (int)sizeof(msg), "' -> '");
        str_cat(msg, (int)sizeof(msg), g_diag.nodes[g_diag.edges[ei].dst].label);
        str_cat(msg, (int)sizeof(msg), "' (Enter to label)");
        set_status(msg);
        return;
    }

    /* Empty click with move disarmed deselects cleanly */
    g_sel_node = -1;
    g_sel_edge = -1;
    g_move_armed = 0;
    set_status("Deselected (press S to save, 1-3 for diagrams)");
}

static void action_export_bmp(void) {
    render_frame();
    char saved[72];
    long rc = save_bmp_unique("/home/user/vibeflow", saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Exported BMP: ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("BMP export failed");
    }
}

static void handle_click(int mx, int my) {
    /* 1. Topbar Presets */
    for (int i = 0; i < 3; ++i) {
        if (hit_rect(mx, my, r_preset[i])) {
            load_preset(i + 1);
            return;
        }
    }

    /* 2. Topbar Controls */
    if (hit_rect(mx, my, r_snap)) {
        g_diag.snap_grid = !g_diag.snap_grid;
        set_status(g_diag.snap_grid ? "Snap-to-grid ON (16px)" : "Snap-to-grid OFF (free placement)");
        return;
    }
    if (hit_rect(mx, my, r_route)) {
        g_diag.route_mode = (g_diag.route_mode == ROUTE_ORTHO) ? ROUTE_ANGLED : ROUTE_ORTHO;
        set_status(g_diag.route_mode == ROUTE_ORTHO
                   ? "Arrow routing: Orthogonal (Manhattan elbows)"
                   : "Arrow routing: Direct Angled vectors");
        return;
    }
    if (hit_rect(mx, my, r_new)) {
        diag_clear(&g_diag, "Custom Flowchart");
        g_preset = PRESET_CUSTOM;
        g_sel_node = -1;
        g_sel_edge = -1;
        g_move_armed = 0;
        g_link_src = -1;
        g_edit_mode = 0;
        g_next_num = 1;
        set_status("New blank canvas - pick a shape on the left to begin");
        return;
    }
    if (hit_rect(mx, my, r_save)) {
        if (g_edit_mode) finish_label_edit(1);
        action_save_flow();
        return;
    }
    if (hit_rect(mx, my, r_load)) {
        if (g_edit_mode) finish_label_edit(0);
        action_load_flow();
        return;
    }
    if (hit_rect(mx, my, r_bmp)) {
        if (g_edit_mode) finish_label_edit(1);
        action_export_bmp();
        return;
    }

    /* 3. Left Sidebar Tools */
    for (int i = 0; i < 3; ++i) {
        if (hit_rect(mx, my, r_tool[i])) {
            if (g_edit_mode) finish_label_edit(1);
            g_tool = i;
            g_link_src = -1;
            static const char *const tmsg[3] = {
                "Select/Move: click node, then WASD or click destination",
                "Link mode: click source node A, then target node B",
                "Delete mode: click any node or connector to remove"
            };
            set_status(tmsg[i]);
            return;
        }
    }

    /* 4. Left Sidebar 5 Node Shapes */
    for (int s = 0; s < SHAPE_COUNT; ++s) {
        if (hit_rect(mx, my, r_shape[s])) {
            if (g_edit_mode) finish_label_edit(1);
            g_tool = TOOL_ADD;
            g_add_shape = s;
            g_link_src = -1;
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Click canvas to add ");
            str_cat(msg, (int)sizeof(msg), g_styles[s].name);
            set_status(msg);
            return;
        }
    }

    /* 5. Left Sidebar Context Inspector Buttons */
    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        if (hit_rect(mx, my, r_insp_top)) {
            if (g_edit_mode == 1) finish_label_edit(1);
            else start_label_edit();
            return;
        }
        if (hit_rect(mx, my, r_insp_l)) {
            if (g_edit_mode) finish_label_edit(1);
            struct FlowNode *nd = &g_diag.nodes[g_sel_node];
            nd->shape = (nd->shape + 1) % SHAPE_COUNT;
            node_compute_size(nd);
            node_clamp_pos(nd);
            g_preset = PRESET_CUSTOM;
            char msg[80];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Shape -> ");
            str_cat(msg, (int)sizeof(msg), g_styles[nd->shape].name);
            set_status(msg);
            return;
        }
        if (hit_rect(mx, my, r_insp_r)) {
            g_edit_mode = 0;
            delete_selected_item();
            return;
        }
    } else if (g_sel_edge >= 0 && g_sel_edge < g_diag.n_edges) {
        if (hit_rect(mx, my, r_insp_top)) {
            if (g_edit_mode == 2) finish_label_edit(1);
            else start_label_edit();
            return;
        }
        if (hit_rect(mx, my, r_insp_l)) {
            if (g_edit_mode) finish_label_edit(1);
            struct FlowEdge *e = &g_diag.edges[g_sel_edge];
            int t = e->src; e->src = e->dst; e->dst = t;
            g_preset = PRESET_CUSTOM;
            set_status("Reversed connector direction");
            return;
        }
        if (hit_rect(mx, my, r_insp_r)) {
            g_edit_mode = 0;
            delete_selected_item();
            return;
        }
    }

    /* 6. Canvas Workspace */
    if (mx >= CANVAS_X && mx < CANVAS_R && my >= CANVAS_Y && my < CANVAS_B) {
        handle_canvas_click(mx, my);
    }
}

/* Returns 1 to quit application, 0 to continue. */
static int handle_key(int k) {
    /* Inline label editing intercepts typing cleanly */
    if (g_edit_mode) {
        if (k == 27) return 1;
        if (k == '\n' || k == '\r') {
            finish_label_edit(1);
            return 0;
        }
        if (k == '\t') {
            finish_label_edit(0);
            return 0;
        }
        if (k == '\b' || k == 127) {
            int n = ag_slen(g_edit_buf);
            if (n > 0) g_edit_buf[n - 1] = 0;
            return 0;
        }
        if (k >= 32 && k <= 126) {
            int n = ag_slen(g_edit_buf);
            if (n < g_edit_max) {
                g_edit_buf[n] = (char)k;
                g_edit_buf[n + 1] = 0;
            }
        }
        return 0;
    }

    /* Clean exit */
    if (k == 'q' || k == 'Q' || k == 27) return 1;

    /* 3 Preloaded Real Diagrams */
    if (k >= '1' && k <= '3') {
        load_preset(k - '0');
        return 0;
    }

    /* WASD movement when a node is selected */
    int step = g_diag.snap_grid ? GRID_STEP : 4;
    if (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        if (k == 'w' || k == 'W') { move_selected_node_by(0, -step); return 0; }
        if (k == 'a' || k == 'A') { move_selected_node_by(-step, 0); return 0; }
        if (k == 's')             { move_selected_node_by(0,  step); return 0; }
        if (k == 'd' || k == 'D') { move_selected_node_by( step, 0); return 0; }
    }

    /* File Save / Load / Export */
    if (k == 's' || k == 'S' || k == 19) { /* 's' when no node selected, Shift+S / Ctrl+S always */
        action_save_flow();
        return 0;
    }
    if (k == 'o' || k == 'O') {
        action_load_flow();
        return 0;
    }
    if (k == 'e' || k == 'E') {
        action_export_bmp();
        return 0;
    }

    /* Canvas toggles & tools */
    if (k == 'g' || k == 'G') {
        g_diag.snap_grid = !g_diag.snap_grid;
        set_status(g_diag.snap_grid ? "Snap-to-grid ON (16px)" : "Snap-to-grid OFF");
        return 0;
    }
    if (k == 'r' || k == 'R') {
        g_diag.route_mode = (g_diag.route_mode == ROUTE_ORTHO) ? ROUTE_ANGLED : ROUTE_ORTHO;
        set_status(g_diag.route_mode == ROUTE_ORTHO
                   ? "Arrow routing: Orthogonal" : "Arrow routing: Angled");
        return 0;
    }
    if (k == 'c' || k == 'C' || k == 'l' || k == 'L') {
        g_tool = TOOL_LINK;
        g_link_src = (g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) ? g_sel_node : -1;
        set_status(g_link_src >= 0
                   ? "Link mode: click target node B"
                   : "Link mode: click source node A -> target node B");
        return 0;
    }
    if (k == 'v' || k == 'V') {
        g_tool = TOOL_SELECT;
        g_link_src = -1;
        set_status("Select/Move mode");
        return 0;
    }
    if (k == 'x' || k == 'X' || k == '\b') {
        if (g_sel_node >= 0 || g_sel_edge >= 0) {
            delete_selected_item();
        } else {
            g_tool = TOOL_DELETE;
            g_link_src = -1;
            set_status("Delete mode: click node or arrow to remove");
        }
        return 0;
    }
    if (k == '\n' || k == '\r') {
        if (g_sel_node >= 0 || g_sel_edge >= 0) start_label_edit();
        return 0;
    }
    if (k == '\t') {
        if (g_link_src >= 0) {
            g_link_src = -1;
            set_status("Link cancelled");
        } else if (g_diag.n_nodes > 0) {
            g_sel_edge = -1;
            g_sel_node = (g_sel_node + 1) % g_diag.n_nodes;
            g_move_armed = 0;
            char msg[80];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Selected '");
            str_cat(msg, (int)sizeof(msg), g_diag.nodes[g_sel_node].label);
            str_cat(msg, (int)sizeof(msg), "' (WASD move, Enter rename)");
            set_status(msg);
        }
        return 0;
    }
    if ((k == '[' || k == ']') && g_sel_node >= 0 && g_sel_node < g_diag.n_nodes) {
        struct FlowNode *nd = &g_diag.nodes[g_sel_node];
        int delta = (k == ']') ? 1 : (SHAPE_COUNT - 1);
        nd->shape = (nd->shape + delta) % SHAPE_COUNT;
        node_compute_size(nd);
        node_clamp_pos(nd);
        g_preset = PRESET_CUSTOM;
        set_status(g_styles[nd->shape].name);
        return 0;
    }
    return 0;
}

/* =========================================================================
 * CLI Usage & Automated Self-Test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibeFlow -- Node-Based Flowchart & Architecture Diagram Studio\n");
    vibe_print("Usage:\n");
    vibe_print("  vibeflow               Launch interactive 640x360 studio\n");
    vibe_print("  vibeflow <file.flow>   Open a saved .flow diagram\n");
    vibe_print("  vibeflow --self-test   Verify .flow save/load & export test BMP\n");
    vibe_print("  vibeflow --help        Show this help text\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1..3     Load starter diagrams (Boot/Rollback, SSH-2, Audio Graph)\n");
    vibe_print("  Click    Select node (click destination or WASD to move)\n");
    vibe_print("  WASD     Move selected node (snapped when Snap=ON)\n");
    vibe_print("  C / L    Connect Node A -> Node B\n");
    vibe_print("  Enter    Edit selected node or connector label\n");
    vibe_print("  [ / ]    Cycle selected node shape (Pill/Box/Diamond/DB/I-O)\n");
    vibe_print("  X / BS   Delete selected node or connector\n");
    vibe_print("  G        Toggle snap-to-grid (16px)\n");
    vibe_print("  R        Toggle Orthogonal vs Angled arrow routing\n");
    vibe_print("  S / O    Save / Load /home/user/diagram.flow (Shift+S when selected)\n");
    vibe_print("  E        Export BMP to /home/user/vibeflow.bmp\n");
    vibe_print("  Q / Esc  Quit cleanly\n");
}

static unsigned sample_fb_hash(void) {
    unsigned h = 2166136261u;
    for (int y = CANVAS_Y; y < CANVAS_B; y += 3) {
        const unsigned *row = ag_fb + y * AG_W;
        for (int x = CANVAS_X; x < CANVAS_R; x += 4) {
            h ^= row[x] & 0xffffffu;
            h *= 16777619u;
        }
    }
    return h;
}

static int verify_diagram_integrity(const struct Diagram *d) {
    if (d->n_nodes <= 0 || d->n_nodes > MAX_NODES) return 0;
    if (d->n_edges <= 0 || d->n_edges > MAX_EDGES) return 0;
    for (int i = 0; i < d->n_nodes; ++i) {
        if (d->nodes[i].shape < 0 || d->nodes[i].shape >= SHAPE_COUNT) return 0;
        if (d->nodes[i].w <= 0 || d->nodes[i].h <= 0) return 0;
    }
    for (int i = 0; i < d->n_edges; ++i) {
        int s = d->edges[i].src;
        int t = d->edges[i].dst;
        if (s < 0 || s >= d->n_nodes || t < 0 || t >= d->n_nodes || s == t) return 0;
    }
    return 1;
}

static int run_self_test(void) {
    if (alloc_offscreen() < 0) {
        vibe_print("vibeflow: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify all 3 starter diagrams build cleanly and render distinctly */
    unsigned hashes[3];
    for (int p = 1; p <= 3; ++p) {
        load_preset(p);
        if (!verify_diagram_integrity(&g_diag)) {
            vibe_print("vibeflow: FAIL preset integrity\n");
            return 1;
        }
        render_frame();
        hashes[p - 1] = sample_fb_hash();
    }
    if (hashes[0] == hashes[1] || hashes[1] == hashes[2] || hashes[0] == hashes[2]) {
        vibe_print("vibeflow: FAIL preset renders identical\n");
        return 1;
    }

    /* 2. Verify Orthogonal vs Angled arrow routing produces distinct frames */
    load_preset(PRESET_BOOT);
    g_diag.route_mode = ROUTE_ORTHO;
    render_frame();
    unsigned h_ortho = sample_fb_hash();
    g_diag.route_mode = ROUTE_ANGLED;
    render_frame();
    unsigned h_angled = sample_fb_hash();
    if (h_ortho == h_angled) {
        vibe_print("vibeflow: FAIL route modes identical\n");
        return 1;
    }

    /* 3. Verify node delete + edge re-indexing on a scratch copy */
    struct Diagram scratch;
    vu_memcpy(&scratch, &g_diag, sizeof(scratch));
    int orig_nodes = scratch.n_nodes;
    diag_delete_node(&scratch, 2); /* Remove Snap Valid? */
    if (scratch.n_nodes != orig_nodes - 1 || !verify_diagram_integrity(&scratch)) {
        vibe_print("vibeflow: FAIL node delete reindex\n");
        return 1;
    }

    /* 4. Save & load starter diagram 1 (.flow) verifying node & edge counts */
    load_preset(PRESET_BOOT);
    int flen = serialize_flow(&g_diag, g_flow_io, (int)sizeof(g_flow_io));
    if (flen <= 0) {
        vibe_print("vibeflow: FAIL serialize\n");
        return 1;
    }

    const char *flow_path = "/home/user/vibeflow-test.flow";
    long frc = vibe_save_file(flow_path, g_flow_io, (unsigned)flen);
    if (frc < 0 && frc != -VIBE_EEXIST) {
        vibe_print("vibeflow: FAIL save .flow\n");
        return 1;
    }

    long rlen = vibe_read_file(flow_path, g_flow_io, (unsigned)(sizeof(g_flow_io) - 1u));
    if (rlen <= 0) {
        vibe_print("vibeflow: FAIL read .flow\n");
        return 1;
    }
    g_flow_io[rlen] = 0;

    struct Diagram loaded;
    if (!parse_flow(g_flow_io, &loaded)) {
        vibe_print("vibeflow: FAIL parse .flow\n");
        return 1;
    }
    if (loaded.n_nodes != g_diag.n_nodes || loaded.n_edges != g_diag.n_edges) {
        vibe_print("vibeflow: FAIL count mismatch\n");
        return 1;
    }
    for (int i = 0; i < loaded.n_nodes; ++i) {
        if (loaded.nodes[i].shape != g_diag.nodes[i].shape ||
            loaded.nodes[i].cx != g_diag.nodes[i].cx ||
            loaded.nodes[i].cy != g_diag.nodes[i].cy ||
            vu_strcmp(loaded.nodes[i].label, g_diag.nodes[i].label) != 0) {
            vibe_print("vibeflow: FAIL node mismatch\n");
            return 1;
        }
    }
    for (int i = 0; i < loaded.n_edges; ++i) {
        if (loaded.edges[i].src != g_diag.edges[i].src ||
            loaded.edges[i].dst != g_diag.edges[i].dst ||
            vu_strcmp(loaded.edges[i].label, g_diag.edges[i].label) != 0) {
            vibe_print("vibeflow: FAIL edge mismatch\n");
            return 1;
        }
    }

    /* 5. Render starter diagram and export /home/user/vibeflow-test.bmp */
    render_frame();
    const char *bmp_path = "/home/user/vibeflow-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long brd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (brd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibeflow: FAIL existing test bmp invalid\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibeflow: FAIL bmp export\n");
        return 1;
    }

    vibe_print("vibeflow: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *open_path = (const char *)0;
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] != '-') {
            open_path = argv[i];
        } else {
            vibe_print("vibeflow: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
    }

    if (ag_init() < 0) {
        vibe_print("vibeflow: failed to open 640x360 canvas\n");
        return 1;
    }

    if (open_path && load_flow_from_path(open_path)) {
        ag_scpy(g_last_flow_path, open_path, (int)sizeof(g_last_flow_path));
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Opened ");
        str_cat(msg, (int)sizeof(msg), open_path);
        set_status(msg);
    } else {
        load_preset(PRESET_BOOT);
    }

    int dirty = 1;
    int quit = 0;
    while (!quit) {
        if (dirty) {
            render_frame();
            if (ag_present() < 0) break;
            dirty = 0;
        }

        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k)) { quit = 1; break; }
            dirty = 1;
        }
        if (quit) break;

        for (;;) {
            long c = vibe_click();
            if (c < 0) { quit = 1; break; }
            if (c == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            handle_click(mx, my);
            dirty = 1;
        }
        if (quit) break;

        vibe_sleep(16);
    }

    return 0;
}
