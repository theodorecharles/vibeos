/* FigCraft — Native UI/UX Wireframe & VibeUI Code Generator Studio for VibeOS.
 * 640x360 freestanding x86-64 ELF64 graphical application (zero host libc).
 *
 * Features:
 *  - Interactive VibeOS app window artboard with pixel rulers, 8px dot-grid,
 *    magnetic edge snapping, live alignment guidelines & spacing readouts.
 *  - 10-widget UI Component Library (up to 32 nodes): Header Bar, Card/Panel,
 *    Primary Button, Secondary Button, Checkbox/Toggle, Slider, Progress Bar,
 *    Text Label, Input Field, Badge.
 *  - Preloaded realistic VibeOS Dashboard mockup showcasing all 10 widgets.
 *  - Full inspector (X/Y/W/H, inline keyboard label edit + presets, live
 *    slider/checkbox state, 6-color accent palette, artboard alignment tools,
 *    layer z-order).
 *  - Killer feature: live preview & export of clean, ready-to-compile Vibe 0.1
 *    VibeUI code (/home/user/layout.vibe), plus .fig save/load
 *    (/home/user/design.fig) and 24-bit BMP artboard preview export
 *    (/home/user/figcraft.bmp).
 *  - CLI modes: --help and --self-test. */

#include "vibe_util.h"
#include "art_gfx.h"

#define FC_MAX_NODES   32
#define FC_LABEL_MAX   40
#define FC_GRID_SZ     8

/* Center artboard geometry (exact multiples of 8px grid) */
#define AB_X           136
#define AB_Y           44
#define AB_W           336
#define AB_H           280

#define MIN_NODE_W     32
#define MIN_NODE_H     16

enum {
    COMP_HEADER = 0,
    COMP_CARD,
    COMP_BTN_PRIMARY,
    COMP_BTN_SECONDARY,
    COMP_CHECK,
    COMP_SLIDER,
    COMP_PROGRESS,
    COMP_LABEL,
    COMP_INPUT,
    COMP_BADGE,
    COMP_COUNT
};

enum {
    TOOL_SELECT = 0,
    TOOL_MOVE,
    TOOL_RESIZE
};

typedef struct {
    int type;
    int x, y, w, h;
    int val;        /* 0..100 for slider/progress; 0/1 for check */
    unsigned color; /* 24-bit RGB accent */
    char label[FC_LABEL_MAX];
} FcNode;

typedef struct {
    FcNode nodes[FC_MAX_NODES];
    int count;
    int sel;
    int grid_snap;
} FcDoc;

typedef struct {
    const char *lib_name;
    const char *full_name;
    const char *vibe_map;
    const char *def_label;
    int def_w;
    int def_h;
    int def_val;
    unsigned def_color;
} FcCompInfo;

static const FcCompInfo fc_comp_info[COMP_COUNT] = {
    {"Header Bar",  "Header Bar",       "ui_begin(...)",   "App Window",     336, 24,  0, 0x38bdf8u},
    {"Card/Panel",  "Card / Panel",     "ui_label(-- --)", "Panel Card",     152, 88,  0, 0x38bdf8u},
    {"Primary Btn", "Primary Button",   "ui_button(...)",  "Action",          96, 24,  0, 0x38bdf8u},
    {"Second. Btn", "Secondary Button", "ui_button(...)",  "Cancel",          96, 24,  0, 0x64748bu},
    {"Checkbox",    "Checkbox/Toggle",  "ui_check(...)",   "Enable Option",  128, 20,  1, 0x22c55eu},
    {"Slider",      "Slider Control",   "ui_slider(...)",  "Level",          136, 24, 60, 0x38bdf8u},
    {"Progress",    "Progress Bar",     "ui_progress()",   "Progress",       136, 24, 72, 0x38bdf8u},
    {"Text Label",  "Text Label",       "ui_label(...)",   "Section Title",  144, 16,  0, 0xe8eef8u},
    {"Input Field", "Input Field",      "ui_label(In:)",   "Enter value...", 160, 24,  0, 0x38bdf8u},
    {"Badge",       "Status Badge",     "ui_label([...])", "READY",           64, 16,  0, 0x22c55eu}
};

static const unsigned fc_swatches[6] = {
    0x38bdf8u, /* Sky Blue */
    0xa855f7u, /* Violet */
    0x22c55eu, /* Emerald */
    0xf59e0bu, /* Amber */
    0xef4444u, /* Rose */
    0x64748bu  /* Slate */
};

static const char *const fc_presets[COMP_COUNT][5] = {
    {"VibeOS System Monitor", "Settings Studio", "Media Console", "Network Deck", "App Window"},
    {"CPU & Memory", "Power & Tuning", "Quick Command", "Diagnostics", "Status Panel"},
    {"Apply Settings", "Run", "Save Changes", "Deploy", "Confirm"},
    {"Reset Defaults", "Close", "Cancel", "Back", "Refresh"},
    {"Turbo Boost", "Auto Thermal", "Dark Theme", "Live Sync", "Enable Log"},
    {"Fan Speed", "Volume", "Brightness", "Rate Limit", "Gain"},
    {"CPU Load", "RAM Usage", "Disk Quota", "Sync Status", "Battery"},
    {"System Performance & Controls", "Overview", "Configuration", "Live Telemetry", "Details"},
    {"/bin/sysdiag --live", "/home/user/app.vibe", "192.168.1.10", "Search...", "Enter command"},
    {"ONLINE", "64-bit SMP", "READY", "ACTIVE", "VIBE 0.1"}
};

/* Static BSS state (keeps stack tiny in freestanding ELF64) */
static FcDoc fc_doc;
static int fc_tool = TOOL_SELECT;
static int fc_editing_label = 0;
static int fc_show_code = 0;
static int fc_code_scroll = 0;
static int fc_spawn_seq = 0;
static int fc_preset_seq = 0;
static int fc_running = 1;
static char fc_status[96];
static char fc_last_fig_path[64];
static char fc_fig_buf[8192];
static char fc_code_buf[16384];

/* Bounded string builder */
typedef struct {
    char *buf;
    unsigned len;
    unsigned cap;
    int overflow;
} FcStr;

static void fs_init(FcStr *s, char *buf, unsigned cap) {
    s->buf = buf;
    s->len = 0;
    s->cap = cap;
    s->overflow = 0;
    if (cap > 0) buf[0] = 0;
}

static void fs_putc(FcStr *s, char c) {
    if (s->len + 1u < s->cap) {
        s->buf[s->len++] = c;
        s->buf[s->len] = 0;
    } else {
        s->overflow = 1;
    }
}

static void fs_puts(FcStr *s, const char *txt) {
    if (!txt) return;
    while (*txt) fs_putc(s, *txt++);
}

static void fs_put_int(FcStr *s, int v) {
    char tmp[24];
    ag_int_str(tmp, (long)v);
    fs_puts(s, tmp);
}

static void fs_put_hex6(FcStr *s, unsigned rgb) {
    static const char hex[] = "0123456789abcdef";
    for (int shift = 20; shift >= 0; shift -= 4)
        fs_putc(s, hex[(rgb >> shift) & 15u]);
}

/* Emit a Vibe-safe printable ASCII string (strips quotes/backslashes, max 72 chars) */
static void fs_put_safe_lit(FcStr *s, const char *txt, const char *fallback, int max_len) {
    int written = 0;
    if (txt) {
        for (int i = 0; txt[i] && written < max_len; ++i) {
            unsigned char c = (unsigned char)txt[i];
            if (c < 32u || c > 126u) continue;
            if (c == '"') c = '\'';
            else if (c == '\\') c = '/';
            fs_putc(s, (char)c);
            ++written;
        }
    }
    if (written == 0 && fallback) fs_puts(s, fallback);
}

static void fc_set_status(const char *msg) {
    ag_scpy(fc_status, msg ? msg : "", (int)sizeof(fc_status));
}

static void fc_set_status_file(const char *verb, const char *path, long bytes) {
    FcStr s;
    fs_init(&s, fc_status, (unsigned)sizeof(fc_status));
    fs_puts(&s, verb);
    fs_putc(&s, ' ');
    fs_puts(&s, path);
    if (bytes >= 0) {
        fs_puts(&s, " (");
        fs_put_int(&s, (int)bytes);
        fs_puts(&s, "B)");
    }
}

static int fc_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    for (int i = 0; hay[i]; ++i) {
        int j = 0;
        while (needle[j] && hay[i + j] &&
               vu_tolower(hay[i + j]) == vu_tolower(needle[j]))
            ++j;
        if (!needle[j]) return 1;
    }
    return 0;
}

static int fc_snap(int v, int grid_on) {
    if (!grid_on) return v;
    if (v < 0) return 0;
    return ((v + FC_GRID_SZ / 2) / FC_GRID_SZ) * FC_GRID_SZ;
}

static void fc_clamp_node(FcNode *n) {
    n->w = ag_clamp(n->w, MIN_NODE_W, AB_W);
    n->h = ag_clamp(n->h, MIN_NODE_H, AB_H);
    n->x = ag_clamp(n->x, 0, AB_W - n->w);
    n->y = ag_clamp(n->y, 0, AB_H - n->h);
    if (n->type == COMP_CHECK) n->val = n->val ? 1 : 0;
    else n->val = ag_clamp(n->val, 0, 100);
    n->color &= 0xffffffu;
}

static void fc_copy_node(FcNode *dst, const FcNode *src) {
    vu_memcpy(dst, src, sizeof(FcNode));
}

static int fc_push_node(FcDoc *doc, int type, int x, int y, int w, int h,
                        int val, unsigned color, const char *label) {
    if (doc->count >= FC_MAX_NODES) return -1;
    if (type < 0 || type >= COMP_COUNT) type = COMP_BTN_PRIMARY;
    FcNode *n = &doc->nodes[doc->count];
    vu_memset(n, 0, sizeof(*n));
    n->type = type;
    n->x = x;
    n->y = y;
    n->w = w;
    n->h = h;
    n->val = val;
    n->color = color;
    ag_scpy(n->label, label ? label : fc_comp_info[type].def_label, FC_LABEL_MAX);
    fc_clamp_node(n);
    return doc->count++;
}

static void fc_load_dashboard(FcDoc *doc) {
    vu_memset(doc, 0, sizeof(*doc));
    doc->grid_snap = 1;

    /* Realistic VibeOS System Monitor Dashboard mockup using all 10 widgets */
    fc_push_node(doc, COMP_HEADER,        0,   0, 336,  24,  0, 0x38bdf8u, "VibeOS System Monitor");
    fc_push_node(doc, COMP_LABEL,         8,  32, 224,  16,  0, 0xe8eef8u, "System Performance & Controls");
    fc_push_node(doc, COMP_BADGE,       264,  32,  64,  16,  0, 0x22c55eu, "ONLINE");

    /* Left Card: CPU & Memory */
    fc_push_node(doc, COMP_CARD,          8,  56, 156, 104,  0, 0x38bdf8u, "CPU & Memory");
    fc_push_node(doc, COMP_PROGRESS,     16,  80, 140,  24, 64, 0x38bdf8u, "CPU Load");
    fc_push_node(doc, COMP_PROGRESS,     16, 112, 140,  24, 48, 0xa855f7u, "RAM Usage");
    fc_push_node(doc, COMP_BADGE,        16, 140,  80,  16,  0, 0xf59e0bu, "64-bit SMP");

    /* Right Card: Power & Tuning */
    fc_push_node(doc, COMP_CARD,        172,  56, 156, 104,  0, 0xa855f7u, "Power & Tuning");
    fc_push_node(doc, COMP_CHECK,       180,  80, 140,  20,  1, 0x22c55eu, "Turbo Boost");
    fc_push_node(doc, COMP_CHECK,       180, 104, 140,  20,  1, 0x38bdf8u, "Auto Thermal");
    fc_push_node(doc, COMP_SLIDER,      180, 128, 140,  24, 72, 0x38bdf8u, "Fan Speed");

    /* Bottom Card: Quick Command */
    fc_push_node(doc, COMP_CARD,          8, 168, 320,  64,  0, 0x38bdf8u, "Quick Command");
    fc_push_node(doc, COMP_INPUT,        16, 192, 216,  24,  0, 0x38bdf8u, "/bin/sysdiag --live");
    fc_push_node(doc, COMP_BTN_PRIMARY, 240, 192,  80,  24,  0, 0x38bdf8u, "Run");

    /* Footer Action Row */
    fc_push_node(doc, COMP_BTN_PRIMARY,   8, 240, 112,  24,  0, 0x22c55eu, "Apply Settings");
    fc_push_node(doc, COMP_BTN_SECONDARY,128, 240, 112,  24,  0, 0x64748bu, "Reset Defaults");
    fc_push_node(doc, COMP_BTN_SECONDARY,248, 240,  80,  24,  0, 0xef4444u, "Close");

    doc->sel = 10; /* Select Fan Speed slider by default for rich inspector showcase */
}

static int fc_add_from_library(FcDoc *doc, int type) {
    if (doc->count >= FC_MAX_NODES) {
        fc_set_status("Max 32 components reached (delete one with X)");
        return -1;
    }
    const FcCompInfo *ci = &fc_comp_info[type];
    int x = (type == COMP_HEADER) ? 0 : (16 + (fc_spawn_seq % 5) * 16);
    int y = (type == COMP_HEADER) ? 0 : (32 + (fc_spawn_seq % 6) * 24);
    ++fc_spawn_seq;
    if (doc->grid_snap) {
        x = fc_snap(x, 1);
        y = fc_snap(y, 1);
    }
    int idx = fc_push_node(doc, type, x, y, ci->def_w, ci->def_h,
                           ci->def_val, ci->def_color, ci->def_label);
    if (idx >= 0) {
        doc->sel = idx;
        FcStr s;
        fs_init(&s, fc_status, (unsigned)sizeof(fc_status));
        fs_puts(&s, "Added ");
        fs_puts(&s, ci->full_name);
        fs_puts(&s, " (#");
        fs_put_int(&s, idx + 1);
        fs_putc(&s, ')');
    }
    return idx;
}

static int fc_duplicate_selected(FcDoc *doc) {
    if (doc->sel < 0 || doc->sel >= doc->count) return -1;
    if (doc->count >= FC_MAX_NODES) {
        fc_set_status("Cannot duplicate: max 32 components");
        return -1;
    }
    FcNode src;
    fc_copy_node(&src, &doc->nodes[doc->sel]);
    int step = doc->grid_snap ? FC_GRID_SZ : 10;
    int nx = src.x + step;
    int ny = src.y + step;
    if (nx + src.w > AB_W) nx = ag_max(0, src.x - step);
    if (ny + src.h > AB_H) ny = ag_max(0, src.y - step);
    int idx = fc_push_node(doc, src.type, nx, ny, src.w, src.h,
                           src.val, src.color, src.label);
    if (idx >= 0) {
        doc->sel = idx;
        fc_set_status("Duplicated component");
    }
    return idx;
}

static int fc_delete_selected(FcDoc *doc) {
    if (doc->sel < 0 || doc->sel >= doc->count) return 0;
    for (int i = doc->sel; i + 1 < doc->count; ++i)
        fc_copy_node(&doc->nodes[i], &doc->nodes[i + 1]);
    --doc->count;
    if (doc->count == 0) doc->sel = -1;
    else if (doc->sel >= doc->count) doc->sel = doc->count - 1;
    fc_editing_label = 0;
    fc_set_status("Deleted component");
    return 1;
}

static void fc_reorder_selected(FcDoc *doc, int dir) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    int next = doc->sel + dir;
    if (next < 0 || next >= doc->count) return;
    FcNode tmp;
    fc_copy_node(&tmp, &doc->nodes[doc->sel]);
    fc_copy_node(&doc->nodes[doc->sel], &doc->nodes[next]);
    fc_copy_node(&doc->nodes[next], &tmp);
    doc->sel = next;
    fc_set_status(dir < 0 ? "Moved layer backward" : "Moved layer forward");
}

/* Magnetic neighbor edge snap when grid snap is OFF */
static void fc_magnetic_snap(const FcDoc *doc, int idx, int *px, int *py, int w, int h) {
    int x = *px, y = *py;
    int best_dx = 4, best_dy = 4;
    int snap_x = x, snap_y = y;

    /* Artboard centerlines */
    int dcx = (AB_W / 2) - (x + w / 2);
    if (ag_abs(dcx) < best_dx) { best_dx = ag_abs(dcx); snap_x = x + dcx; }
    int dcy = (AB_H / 2) - (y + h / 2);
    if (ag_abs(dcy) < best_dy) { best_dy = ag_abs(dcy); snap_y = y + dcy; }

    for (int i = 0; i < doc->count; ++i) {
        if (i == idx) continue;
        const FcNode *o = &doc->nodes[i];
        int cand_x[5] = {
            o->x,
            o->x + o->w - w,
            o->x + (o->w - w) / 2,
            o->x + o->w,
            o->x - w
        };
        int cand_y[5] = {
            o->y,
            o->y + o->h - h,
            o->y + (o->h - h) / 2,
            o->y + o->h,
            o->y - h
        };
        for (int k = 0; k < 5; ++k) {
            int d = ag_abs(cand_x[k] - x);
            if (d < best_dx) { best_dx = d; snap_x = cand_x[k]; }
            d = ag_abs(cand_y[k] - y);
            if (d < best_dy) { best_dy = d; snap_y = cand_y[k]; }
        }
    }
    *px = snap_x;
    *py = snap_y;
}

static void fc_move_selected_delta(FcDoc *doc, int dx, int dy) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    FcNode *n = &doc->nodes[doc->sel];
    n->x += dx;
    n->y += dy;
    if (doc->grid_snap) {
        n->x = fc_snap(n->x, 1);
        n->y = fc_snap(n->y, 1);
    }
    fc_clamp_node(n);
}

static void fc_move_selected_to(FcDoc *doc, int ax, int ay) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    FcNode *n = &doc->nodes[doc->sel];
    int nx = ax - n->w / 2;
    int ny = ay - n->h / 2;
    if (doc->grid_snap) {
        nx = fc_snap(nx, 1);
        ny = fc_snap(ny, 1);
    } else {
        fc_magnetic_snap(doc, doc->sel, &nx, &ny, n->w, n->h);
    }
    n->x = nx;
    n->y = ny;
    fc_clamp_node(n);
    FcStr s;
    fs_init(&s, fc_status, (unsigned)sizeof(fc_status));
    fs_puts(&s, "Moved ");
    fs_puts(&s, fc_comp_info[n->type].lib_name);
    fs_puts(&s, " -> (");
    fs_put_int(&s, n->x);
    fs_puts(&s, ", ");
    fs_put_int(&s, n->y);
    fs_putc(&s, ')');
}

static void fc_resize_selected_delta(FcDoc *doc, int dw, int dh) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    FcNode *n = &doc->nodes[doc->sel];
    n->w += dw;
    n->h += dh;
    if (doc->grid_snap) {
        n->w = fc_snap(n->w, 1);
        n->h = fc_snap(n->h, 1);
    }
    fc_clamp_node(n);
}

static void fc_resize_selected_to(FcDoc *doc, int ax, int ay) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    FcNode *n = &doc->nodes[doc->sel];
    int nw = ax - n->x;
    int nh = ay - n->y;
    if (doc->grid_snap) {
        nw = fc_snap(nw, 1);
        nh = fc_snap(nh, 1);
    }
    n->w = ag_clamp(nw, MIN_NODE_W, AB_W - n->x);
    n->h = ag_clamp(nh, MIN_NODE_H, AB_H - n->y);
    fc_clamp_node(n);
    FcStr s;
    fs_init(&s, fc_status, (unsigned)sizeof(fc_status));
    fs_puts(&s, "Resized ");
    fs_puts(&s, fc_comp_info[n->type].lib_name);
    fs_puts(&s, " -> ");
    fs_put_int(&s, n->w);
    fs_putc(&s, 'x');
    fs_put_int(&s, n->h);
}

/* =========================================================================
 * .fig Project Serialization & Parsing
 * Format:
 *   FIGCRAFT 1
 *   GRID <0|1>
 *   NODE <type> <x> <y> <w> <h> <val> <rrggbb> <label>
 * ========================================================================= */

static unsigned fc_serialize_fig(const FcDoc *doc, char *out, unsigned cap) {
    FcStr s;
    fs_init(&s, out, cap);
    fs_puts(&s, "FIGCRAFT 1\n");
    fs_puts(&s, "GRID ");
    fs_put_int(&s, doc->grid_snap ? 1 : 0);
    fs_putc(&s, '\n');
    for (int i = 0; i < doc->count; ++i) {
        const FcNode *n = &doc->nodes[i];
        fs_puts(&s, "NODE ");
        fs_put_int(&s, n->type);
        fs_putc(&s, ' ');
        fs_put_int(&s, n->x);
        fs_putc(&s, ' ');
        fs_put_int(&s, n->y);
        fs_putc(&s, ' ');
        fs_put_int(&s, n->w);
        fs_putc(&s, ' ');
        fs_put_int(&s, n->h);
        fs_putc(&s, ' ');
        fs_put_int(&s, n->val);
        fs_putc(&s, ' ');
        fs_put_hex6(&s, n->color);
        fs_putc(&s, ' ');
        fs_put_safe_lit(&s, n->label, fc_comp_info[n->type].def_label, FC_LABEL_MAX - 1);
        fs_putc(&s, '\n');
    }
    return s.overflow ? 0u : s.len;
}

static const char *fc_skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

static int fc_parse_dec(const char **pp, int *out) {
    const char *p = fc_skip_ws(*pp);
    int neg = 0;
    if (*p == '-') { neg = 1; ++p; }
    if (*p < '0' || *p > '9') return 0;
    long v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        if (v > 100000) v = 100000;
        ++p;
    }
    *out = (int)(neg ? -v : v);
    *pp = p;
    return 1;
}

static int fc_parse_hex(const char **pp, unsigned *out) {
    const char *p = fc_skip_ws(*pp);
    unsigned v = 0;
    int digits = 0;
    while (digits < 8) {
        char c = *p;
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(10 + c - 'a');
        else if (c >= 'A' && c <= 'F') d = (unsigned)(10 + c - 'A');
        else break;
        v = (v << 4) | d;
        ++digits;
        ++p;
    }
    if (digits == 0) return 0;
    *out = v & 0xffffffu;
    *pp = p;
    return 1;
}

static int fc_parse_fig(FcDoc *out_doc, const char *data, unsigned len) {
    FcDoc tmp;
    vu_memset(&tmp, 0, sizeof(tmp));
    tmp.grid_snap = 1;
    tmp.sel = -1;

    int saw_header = 0;
    unsigned pos = 0;
    while (pos < len) {
        char line[160];
        unsigned ln = 0;
        while (pos < len && data[pos] != '\n' && data[pos] != '\r') {
            if (ln + 1u < (unsigned)sizeof(line)) line[ln++] = data[pos];
            ++pos;
        }
        line[ln] = 0;
        while (pos < len && (data[pos] == '\n' || data[pos] == '\r')) ++pos;

        const char *p = fc_skip_ws(line);
        if (!*p || *p == '#') continue;
        if (!saw_header) {
            if (vu_strncmp(p, "FIGCRAFT 1", 10) != 0) return 0;
            saw_header = 1;
            continue;
        }
        if (vu_strncmp(p, "GRID ", 5) == 0) {
            p += 5;
            int g = 1;
            if (fc_parse_dec(&p, &g)) tmp.grid_snap = g ? 1 : 0;
            continue;
        }
        if (vu_strncmp(p, "NODE ", 5) == 0) {
            p += 5;
            int type, x, y, w, h, val;
            unsigned col;
            if (!fc_parse_dec(&p, &type)) continue;
            if (!fc_parse_dec(&p, &x)) continue;
            if (!fc_parse_dec(&p, &y)) continue;
            if (!fc_parse_dec(&p, &w)) continue;
            if (!fc_parse_dec(&p, &h)) continue;
            if (!fc_parse_dec(&p, &val)) continue;
            if (!fc_parse_hex(&p, &col)) continue;
            if (*p == ' ' || *p == '\t') ++p;
            if (type < 0 || type >= COMP_COUNT) continue;
            char clean[FC_LABEL_MAX];
            int k = 0;
            while (p[k] && k < FC_LABEL_MAX - 1) {
                unsigned char c = (unsigned char)p[k];
                clean[k] = (c >= 32u && c <= 126u) ? (char)c : ' ';
                ++k;
            }
            clean[k] = 0;
            fc_push_node(&tmp, type, x, y, w, h, val, col, clean);
        }
    }
    if (!saw_header || tmp.count == 0) return 0;
    tmp.sel = 0;
    vu_memcpy(out_doc, &tmp, sizeof(FcDoc));
    return 1;
}

/* =========================================================================
 * Killer Feature: Vibe 0.1 VibeUI Code Generator
 * Produces clean, idiomatic, ready-to-compile Vibe 0.1 code using:
 *   ui_begin, ui_row, ui_label, ui_button, ui_check, ui_slider,
 *   ui_progress, ui_end, key, sleep, println!
 * ========================================================================= */

static unsigned fc_gen_vibe(const FcDoc *doc, char *out, unsigned cap) {
    FcStr s;
    fs_init(&s, out, cap);

    /* Reading-order index list (top-to-bottom, then left-to-right) */
    int order[FC_MAX_NODES];
    int n_ord = 0;
    int title_idx = -1;

    for (int i = 0; i < doc->count; ++i) order[n_ord++] = i;
    for (int i = 1; i < n_ord; ++i) {
        int key_idx = order[i];
        int j = i - 1;
        while (j >= 0) {
            const FcNode *a = &doc->nodes[order[j]];
            const FcNode *b = &doc->nodes[key_idx];
            if (a->y > b->y || (a->y == b->y && a->x > b->x)) {
                order[j + 1] = order[j];
                --j;
            } else break;
        }
        order[j + 1] = key_idx;
    }

    /* First Header Bar supplies ui_begin() window title */
    for (int i = 0; i < n_ord; ++i) {
        if (doc->nodes[order[i]].type == COMP_HEADER) {
            title_idx = order[i];
            break;
        }
    }

    /* Build body widget list excluding title header */
    int body[FC_MAX_NODES];
    int n_body = 0;
    int var_id[FC_MAX_NODES];
    int n_chk = 0, n_sld = 0, n_prg = 0;
    int has_action_btn = 0;
    int has_close_btn = 0;

    for (int i = 0; i < FC_MAX_NODES; ++i) var_id[i] = -1;

    for (int i = 0; i < n_ord; ++i) {
        int idx = order[i];
        if (idx == title_idx) continue;
        body[n_body++] = idx;
        const FcNode *nd = &doc->nodes[idx];
        if (nd->type == COMP_CHECK) var_id[idx] = n_chk++;
        else if (nd->type == COMP_SLIDER) var_id[idx] = n_sld++;
        else if (nd->type == COMP_PROGRESS) var_id[idx] = n_prg++;
        else if (nd->type == COMP_BTN_PRIMARY || nd->type == COMP_BTN_SECONDARY) {
            if (fc_contains_ci(nd->label, "close") ||
                fc_contains_ci(nd->label, "quit") ||
                fc_contains_ci(nd->label, "exit") ||
                fc_contains_ci(nd->label, "cancel")) {
                has_close_btn = 1;
            } else if (!fc_contains_ci(nd->label, "reset") &&
                       !fc_contains_ci(nd->label, "default") &&
                       !fc_contains_ci(nd->label, "clear")) {
                has_action_btn = 1;
            }
        }
    }

    fs_puts(&s, "// Generated by FigCraft UI Studio for VibeOS\n");
    fs_puts(&s, "// Check: vibe check /home/user/layout.vibe\n");
    fs_puts(&s, "// Run:   vibe run /home/user/layout.vibe\n\n");
    fs_puts(&s, "fn main() {\n");

    /* State declarations */
    for (int i = 0; i < n_body; ++i) {
        int idx = body[i];
        const FcNode *nd = &doc->nodes[idx];
        if (nd->type == COMP_CHECK) {
            fs_puts(&s, "    let mut chk_");
            fs_put_int(&s, var_id[idx]);
            fs_puts(&s, " = ");
            fs_puts(&s, nd->val ? "true;\n" : "false;\n");
        } else if (nd->type == COMP_SLIDER) {
            fs_puts(&s, "    let mut sld_");
            fs_put_int(&s, var_id[idx]);
            fs_puts(&s, " = ");
            fs_put_int(&s, ag_clamp(nd->val, 0, 100));
            fs_puts(&s, ";\n");
        } else if (nd->type == COMP_PROGRESS) {
            fs_puts(&s, "    let mut prg_");
            fs_put_int(&s, var_id[idx]);
            fs_puts(&s, " = ");
            fs_put_int(&s, ag_clamp(nd->val, 0, 100));
            fs_puts(&s, ";\n");
        }
    }
    if (has_action_btn) fs_puts(&s, "    let mut clicks = 0;\n");
    fs_puts(&s, "    let mut quit = false;\n\n");

    fs_puts(&s, "    while !quit {\n");
    fs_puts(&s, "        ui_begin(\"");
    if (title_idx >= 0)
        fs_put_safe_lit(&s, doc->nodes[title_idx].label, "FigCraft App", 72);
    else
        fs_puts(&s, "FigCraft App");
    fs_puts(&s, "\");\n");

    if (n_body == 0) {
        fs_puts(&s, "        ui_label(\"Empty layout - add widgets in FigCraft\");\n");
        fs_puts(&s, "        if ui_button(\"Close\") {\n");
        fs_puts(&s, "            quit = true;\n");
        fs_puts(&s, "        }\n");
    } else {
        int cur_cols = 1;
        int i = 0;
        while (i < n_body) {
            /* Group widgets on roughly the same horizontal band (<= 12px delta) */
            int row[4];
            int rlen = 0;
            int base_y = doc->nodes[body[i]].y;
            row[rlen++] = body[i++];
            while (i < n_body && rlen < 4 &&
                   doc->nodes[body[i]].y - base_y <= 12) {
                row[rlen++] = body[i++];
            }

            /* Sort row left-to-right by X so VibeUI column order matches artboard */
            for (int a = 1; a < rlen; ++a) {
                int tmp = row[a];
                int b = a - 1;
                while (b >= 0 && doc->nodes[row[b]].x > doc->nodes[tmp].x) {
                    row[b + 1] = row[b];
                    --b;
                }
                row[b + 1] = tmp;
            }

            fs_putc(&s, '\n');
            if (rlen != cur_cols) {
                fs_puts(&s, "        ui_row(");
                fs_put_int(&s, rlen);
                fs_puts(&s, ");\n");
                cur_cols = rlen;
            }

            for (int r = 0; r < rlen; ++r) {
                int idx = row[r];
                const FcNode *nd = &doc->nodes[idx];
                switch (nd->type) {
                case COMP_HEADER:
                    fs_puts(&s, "        ui_label(\"== ");
                    fs_put_safe_lit(&s, nd->label, "Section", 64);
                    fs_puts(&s, " ==\");\n");
                    break;
                case COMP_CARD:
                    fs_puts(&s, "        ui_label(\"-- ");
                    fs_put_safe_lit(&s, nd->label, "Panel", 64);
                    fs_puts(&s, " --\");\n");
                    break;
                case COMP_LABEL:
                    fs_puts(&s, "        ui_label(\"");
                    fs_put_safe_lit(&s, nd->label, "Label", 72);
                    fs_puts(&s, "\");\n");
                    break;
                case COMP_BADGE:
                    fs_puts(&s, "        ui_label(\"[");
                    fs_put_safe_lit(&s, nd->label, "BADGE", 68);
                    fs_puts(&s, "]\");\n");
                    break;
                case COMP_INPUT:
                    fs_puts(&s, "        ui_label(\"Input: ");
                    fs_put_safe_lit(&s, nd->label, "value", 64);
                    fs_puts(&s, "\");\n");
                    break;
                case COMP_CHECK:
                    fs_puts(&s, "        chk_");
                    fs_put_int(&s, var_id[idx]);
                    fs_puts(&s, " = ui_check(\"");
                    fs_put_safe_lit(&s, nd->label, "Option", 72);
                    fs_puts(&s, "\", chk_");
                    fs_put_int(&s, var_id[idx]);
                    fs_puts(&s, ");\n");
                    break;
                case COMP_SLIDER:
                    fs_puts(&s, "        sld_");
                    fs_put_int(&s, var_id[idx]);
                    fs_puts(&s, " = ui_slider(\"");
                    fs_put_safe_lit(&s, nd->label, "Slider", 72);
                    fs_puts(&s, "\", sld_");
                    fs_put_int(&s, var_id[idx]);
                    fs_puts(&s, ");\n");
                    break;
                case COMP_PROGRESS:
                    fs_puts(&s, "        ui_progress(prg_");
                    fs_put_int(&s, var_id[idx]);
                    fs_puts(&s, ");\n");
                    break;
                case COMP_BTN_PRIMARY:
                case COMP_BTN_SECONDARY:
                    fs_puts(&s, "        if ui_button(\"");
                    fs_put_safe_lit(&s, nd->label, "Button", 72);
                    fs_puts(&s, "\") {\n");
                    if (fc_contains_ci(nd->label, "close") ||
                        fc_contains_ci(nd->label, "quit") ||
                        fc_contains_ci(nd->label, "exit") ||
                        fc_contains_ci(nd->label, "cancel")) {
                        fs_puts(&s, "            quit = true;\n");
                    } else if (fc_contains_ci(nd->label, "reset") ||
                               fc_contains_ci(nd->label, "default") ||
                               fc_contains_ci(nd->label, "clear")) {
                        int emitted_reset = 0;
                        for (int k = 0; k < n_body; ++k) {
                            int ki = body[k];
                            const FcNode *kn = &doc->nodes[ki];
                            if (kn->type == COMP_CHECK) {
                                fs_puts(&s, "            chk_");
                                fs_put_int(&s, var_id[ki]);
                                fs_puts(&s, kn->val ? " = true;\n" : " = false;\n");
                                emitted_reset = 1;
                            } else if (kn->type == COMP_SLIDER) {
                                fs_puts(&s, "            sld_");
                                fs_put_int(&s, var_id[ki]);
                                fs_puts(&s, " = ");
                                fs_put_int(&s, ag_clamp(kn->val, 0, 100));
                                fs_puts(&s, ";\n");
                                emitted_reset = 1;
                            } else if (kn->type == COMP_PROGRESS) {
                                fs_puts(&s, "            prg_");
                                fs_put_int(&s, var_id[ki]);
                                fs_puts(&s, " = ");
                                fs_put_int(&s, ag_clamp(kn->val, 0, 100));
                                fs_puts(&s, ";\n");
                                emitted_reset = 1;
                            }
                        }
                        if (has_action_btn) {
                            fs_puts(&s, "            clicks = 0;\n");
                            emitted_reset = 1;
                        }
                        if (!emitted_reset) fs_puts(&s, "            quit = false;\n");
                    } else {
                        if (n_sld > 0 && n_prg > 0 &&
                            (fc_contains_ci(nd->label, "apply") ||
                             fc_contains_ci(nd->label, "sync") ||
                             fc_contains_ci(nd->label, "update"))) {
                            fs_puts(&s, "            prg_0 = sld_0;\n");
                        }
                        fs_puts(&s, "            clicks += 1;\n");
                    }
                    fs_puts(&s, "        }\n");
                    break;
                }
            }
        }
        if (!has_close_btn) {
            fs_putc(&s, '\n');
            if (cur_cols != 1) fs_puts(&s, "        ui_row(1);\n");
            fs_puts(&s, "        if ui_button(\"Close\") {\n");
            fs_puts(&s, "            quit = true;\n");
            fs_puts(&s, "        }\n");
        }
    }

    fs_puts(&s, "\n        ui_end();\n");
    fs_puts(&s, "        let ch = key();\n");
    fs_puts(&s, "        if ch == 'q' || ch == 'Q' {\n");
    fs_puts(&s, "            quit = true;\n");
    fs_puts(&s, "        }\n");
    fs_puts(&s, "        if !quit {\n");
    fs_puts(&s, "            sleep(16);\n");
    fs_puts(&s, "        }\n");
    fs_puts(&s, "    }\n");
    if (has_action_btn)
        fs_puts(&s, "    println!(\"figcraft: done clicks={}\", clicks);\n");
    else
        fs_puts(&s, "    println!(\"figcraft: done\");\n");
    fs_puts(&s, "}\n");

    return s.overflow ? 0u : s.len;
}

/* =========================================================================
 * File I/O Helpers (respecting VibeFS non-overwrite vibe_save_file rules)
 * ========================================================================= */

static void fc_build_numbered_path(char *out, unsigned cap,
                                   const char *base, const char *ext, int n) {
    FcStr s;
    fs_init(&s, out, cap);
    fs_puts(&s, base);
    if (n > 1) fs_put_int(&s, n);
    fs_puts(&s, ext);
}

static long fc_save_unique(const char *base, const char *ext,
                           const void *data, unsigned len,
                           char *saved_path, unsigned path_cap) {
    for (int n = 1; n <= 99; ++n) {
        fc_build_numbered_path(saved_path, path_cap, base, ext, n);
        long rc = vibe_save_file(saved_path, data, len);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void fc_action_export_vibe(void) {
    unsigned len = fc_gen_vibe(&fc_doc, fc_code_buf, (unsigned)sizeof(fc_code_buf));
    if (len == 0u) {
        fc_set_status("Error: VibeUI code buffer overflow");
        return;
    }
    char path[64];
    long rc = fc_save_unique("/home/user/layout", ".vibe", fc_code_buf, len,
                             path, (unsigned)sizeof(path));
    if (rc < 0) fc_set_status("Failed to save /home/user/layout.vibe");
    else fc_set_status_file("Exported", path, rc);
}

static void fc_action_save_fig(void) {
    unsigned len = fc_serialize_fig(&fc_doc, fc_fig_buf, (unsigned)sizeof(fc_fig_buf));
    if (len == 0u) {
        fc_set_status("Error: .fig serialization failed");
        return;
    }
    char path[64];
    long rc = fc_save_unique("/home/user/design", ".fig", fc_fig_buf, len,
                             path, (unsigned)sizeof(path));
    if (rc < 0) {
        fc_set_status("Failed to save /home/user/design.fig");
    } else {
        ag_scpy(fc_last_fig_path, path, (int)sizeof(fc_last_fig_path));
        fc_set_status_file("Saved", path, rc);
    }
}

static int fc_load_fig_from_path(const char *path) {
    long n = vibe_read_file(path, fc_fig_buf, (unsigned)sizeof(fc_fig_buf) - 1u);
    if (n <= 0) return 0;
    fc_fig_buf[n] = 0;
    if (!fc_parse_fig(&fc_doc, fc_fig_buf, (unsigned)n)) return 0;
    ag_scpy(fc_last_fig_path, path, (int)sizeof(fc_last_fig_path));
    fc_editing_label = 0;
    fc_set_status_file("Loaded", path, n);
    return 1;
}

static void fc_action_load_fig(void) {
    /* Prefer most recently saved file, or highest numbered designN.fig */
    char probe[64];
    char best[64];
    best[0] = 0;
    if (fc_last_fig_path[0] && vibe_file_size(fc_last_fig_path) > 0) {
        ag_scpy(best, fc_last_fig_path, (int)sizeof(best));
    } else {
        for (int n = 1; n <= 99; ++n) {
            fc_build_numbered_path(probe, (unsigned)sizeof(probe),
                                   "/home/user/design", ".fig", n);
            if (vibe_file_size(probe) > 0) ag_scpy(best, probe, (int)sizeof(best));
            else break;
        }
    }
    if (!best[0]) {
        fc_set_status("No /home/user/design.fig found (save with S first)");
        return;
    }
    if (!fc_load_fig_from_path(best))
        fc_set_status("Failed to parse .fig project file");
}

/* Forward declaration for clean artboard render during BMP export */
static void fc_draw_artboard(const FcDoc *doc, int show_overlays);

static void fc_action_export_bmp(void) {
    /* Render clean artboard without selection handles for crisp BMP export */
    fc_draw_artboard(&fc_doc, 0);
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        fc_build_numbered_path(path, (unsigned)sizeof(path),
                               "/home/user/figcraft", ".bmp", n);
        rc = ag_save_bmp_region(path, AB_X, AB_Y, AB_W, AB_H);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }
    if (rc < 0) fc_set_status("Failed to export /home/user/figcraft.bmp");
    else fc_set_status_file("Exported BMP", path, rc);
}

/* =========================================================================
 * Artboard & Widget Rendering
 * ========================================================================= */

static void fc_dashed_vline(int x, int y0, int y1, unsigned rgb) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    y0 = ag_max(y0, AB_Y);
    y1 = ag_min(y1, AB_Y + AB_H - 1);
    for (int y = y0; y <= y1; ++y) {
        if (((y - AB_Y) & 3) < 2) ag_px(x, y, rgb);
    }
}

static void fc_dashed_hline(int x0, int x1, int y, unsigned rgb) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    x0 = ag_max(x0, AB_X);
    x1 = ag_min(x1, AB_X + AB_W - 1);
    for (int x = x0; x <= x1; ++x) {
        if (((x - AB_X) & 3) < 2) ag_px(x, y, rgb);
    }
}

static int fc_is_bright_color(unsigned rgb) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    return (r * 3 + g * 6 + b) > 1350;
}

static void fc_draw_node(const FcNode *n) {
    int x = AB_X + n->x;
    int y = AB_Y + n->y;
    int w = n->w;
    int h = n->h;
    unsigned col = n->color;

    switch (n->type) {
    case COMP_HEADER: {
        ag_grad_h(x, y, w, h, 0x1b263bu, 0x24334fu);
        ag_rect(x, y + h - 1, w, 1, 0x3b4d70u);
        ag_rect(x, y, 3, h, col);
        int text_w = w - (w >= 84 ? 48 : 14);
        ag_text_clip(x + 9, y + (h - 7) / 2, text_w, n->label, AG_TEXT);
        if (w >= 84 && h >= 14) {
            int cy = y + h / 2;
            ag_fill_circle(x + w - 34, cy, 3, 0x22c55eu);
            ag_fill_circle(x + w - 23, cy, 3, 0xf59e0bu);
            ag_fill_circle(x + w - 12, cy, 3, 0xef4444u);
        }
        break;
    }
    case COMP_CARD: {
        ag_rect(x, y, w, h, 0x182133u);
        ag_frame(x, y, w, h, 0x32425fu);
        ag_rect(x + 1, y + 1, w - 2, 2, col);
        ag_text_clip(x + 7, y + 6, w - 14, n->label, ag_blend(AG_TEXT, col, 70));
        if (h >= 28)
            ag_rect(x + 5, y + 16, w - 10, 1, 0x28354du);
        break;
    }
    case COMP_BTN_PRIMARY: {
        ag_grad_v(x, y, w, h, col, ag_blend(col, 0x000000u, 65));
        ag_frame(x, y, w, h, ag_blend(col, 0xffffffu, 60));
        ag_rect(x + 1, y + 1, w - 2, 1, ag_blend(col, 0xffffffu, 110));
        unsigned fg = fc_is_bright_color(col) ? 0x09111eu : 0xffffffu;
        int lw = ag_slen(n->label) * 6;
        int tx = x + ag_max(4, (w - lw) / 2);
        ag_text_clip(tx, y + (h - 7) / 2, w - 8, n->label, fg);
        break;
    }
    case COMP_BTN_SECONDARY: {
        ag_rect(x, y, w, h, 0x202b40u);
        ag_frame(x, y, w, h, ag_blend(0x47597eu, col, 110));
        ag_rect(x + 1, y + 1, w - 2, 1, 0x2e3c57u);
        int lw = ag_slen(n->label) * 6;
        int tx = x + ag_max(4, (w - lw) / 2);
        ag_text_clip(tx, y + (h - 7) / 2, w - 8, n->label, AG_TEXT);
        break;
    }
    case COMP_CHECK: {
        int bx = x + 3;
        int by = y + (h - 12) / 2;
        if (n->val) {
            ag_rect(bx, by, 12, 12, col);
            ag_frame(bx, by, 12, 12, ag_blend(col, 0xffffffu, 70));
            unsigned ck = fc_is_bright_color(col) ? 0x08101cu : 0xffffffu;
            ag_line(bx + 2, by + 6, bx + 5, by + 9, ck);
            ag_line(bx + 5, by + 9, bx + 9, by + 3, ck);
            ag_line(bx + 2, by + 5, bx + 5, by + 8, ck);
        } else {
            ag_rect(bx, by, 12, 12, AG_WELL);
            ag_frame(bx, by, 12, 12, 0x4b5e82u);
        }
        int has_pill = (w >= 112);
        int text_w = w - 22 - (has_pill ? 26 : 2);
        ag_text_clip(x + 19, y + (h - 7) / 2, text_w, n->label, AG_TEXT);
        if (has_pill) {
            int px = x + w - 24;
            int py = y + (h - 10) / 2;
            ag_rect(px, py, 20, 10, n->val ? ag_blend(AG_WELL, col, 140) : AG_WELL);
            ag_frame(px, py, 20, 10, n->val ? col : AG_BORDER);
            ag_rect(n->val ? (px + 11) : (px + 2), py + 2, 7, 6,
                    n->val ? 0xffffffu : AG_MUTED);
        }
        break;
    }
    case COMP_SLIDER: {
        int val = ag_clamp(n->val, 0, 100);
        char pct[12];
        int pn = ag_int_str(pct, val);
        pct[pn++] = '%';
        pct[pn] = 0;
        int pw = pn * 6;
        ag_text_clip(x + 2, y + 2, w - pw - 6, n->label, AG_TEXT);
        ag_text(x + w - pw - 2, y + 2, pct, col);

        int tx = x + 4;
        int tw = ag_max(16, w - 8);
        int ty = y + h - 7;
        ag_rect(tx, ty, tw, 4, AG_WELL);
        ag_frame(tx, ty, tw, 4, AG_BORDER);
        int fill = (tw * val) / 100;
        if (fill > 0) ag_rect(tx, ty, fill, 4, col);
        int kx = tx + fill;
        ag_fill_circle(kx, ty + 2, 4, 0xffffffu);
        ag_fill_circle(kx, ty + 2, 2, col);
        break;
    }
    case COMP_PROGRESS: {
        int val = ag_clamp(n->val, 0, 100);
        char pct[12];
        int pn = ag_int_str(pct, val);
        pct[pn++] = '%';
        pct[pn] = 0;
        int pw = pn * 6;
        if (h >= 20) {
            ag_text_clip(x + 2, y + 2, w - pw - 6, n->label, AG_MUTED);
            ag_text(x + w - pw - 2, y + 2, pct, AG_TEXT);
            int by = y + h - 9;
            ag_rect(x + 1, by, w - 2, 7, AG_WELL);
            ag_frame(x + 1, by, w - 2, 7, AG_BORDER);
            int fill = ((w - 4) * val) / 100;
            if (fill > 0) {
                ag_grad_h(x + 2, by + 1, fill, 5, ag_blend(col, 0x000000u, 50), col);
                ag_rect(x + 2, by + 1, fill, 1, ag_blend(col, 0xffffffu, 90));
            }
        } else {
            ag_rect(x, y + 2, w, h - 4, AG_WELL);
            ag_frame(x, y + 2, w, h - 4, AG_BORDER);
            int fill = ((w - 2) * val) / 100;
            if (fill > 0) ag_rect(x + 1, y + 3, fill, h - 6, col);
            ag_text(x + (w - pw) / 2, y + (h - 7) / 2, pct, 0xffffffu);
        }
        break;
    }
    case COMP_LABEL: {
        unsigned fg = (col == 0x64748bu) ? AG_MUTED : col;
        ag_text_clip(x + 2, y + (h - 7) / 2, w - 4, n->label, fg);
        /* Faint wireframe corner dots */
        ag_px(x, y, 0x2d3a54u);
        ag_px(x + w - 1, y + h - 1, 0x2d3a54u);
        break;
    }
    case COMP_INPUT: {
        ag_rect(x, y, w, h, 0x0b101au);
        ag_frame(x, y, w, h, 0x364766u);
        ag_rect(x + 1, y + 1, 2, h - 2, col);
        ag_text_clip(x + 7, y + (h - 7) / 2, w - 14, n->label, AG_TEXT);
        int cx = x + 7 + ag_slen(n->label) * 6 + 1;
        if (cx < x + w - 5)
            ag_rect(cx, y + (h - 9) / 2, 1, 9, col);
        break;
    }
    case COMP_BADGE: {
        ag_rect(x, y, w, h, ag_blend(0x0f1522u, col, 65));
        ag_frame(x, y, w, h, col);
        ag_rect(x + 4, y + (h - 4) / 2, 4, 4, col);
        unsigned fg = ag_blend(col, 0xffffffu, 175);
        ag_text_clip(x + 11, y + (h - 7) / 2, w - 14, n->label, fg);
        break;
    }
    }
}

static void fc_draw_align_guides(const FcDoc *doc) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    const FcNode *s = &doc->nodes[doc->sel];
    int sx0 = s->x, sxc = s->x + s->w / 2, sx1 = s->x + s->w;
    int sy0 = s->y, syc = s->y + s->h / 2, sy1 = s->y + s->h;

    /* Artboard center alignment guides (cyan) */
    if (ag_abs(sxc - AB_W / 2) <= 2)
        fc_dashed_vline(AB_X + AB_W / 2, AB_Y, AB_Y + AB_H - 1, 0x22d3eeu);
    if (ag_abs(syc - AB_H / 2) <= 2)
        fc_dashed_hline(AB_X, AB_X + AB_W - 1, AB_Y + AB_H / 2, 0x22d3eeu);

    /* Neighbor edge & center alignment guides (magenta) */
    unsigned guide_col = 0xf43f5eu;
    int near_left_d = 999, near_left_x = 0;
    int near_right_d = 999;
    int near_top_d = 999, near_top_y = 0;
    int near_bot_d = 999;

    for (int i = 0; i < doc->count; ++i) {
        if (i == doc->sel) continue;
        const FcNode *o = &doc->nodes[i];
        int ox0 = o->x, oxc = o->x + o->w / 2, ox1 = o->x + o->w;
        int oy0 = o->y, oyc = o->y + o->h / 2, oy1 = o->y + o->h;

        int span_y0 = AB_Y + ag_min(sy0, oy0);
        int span_y1 = AB_Y + ag_max(sy1, oy1);
        int span_x0 = AB_X + ag_min(sx0, ox0);
        int span_x1 = AB_X + ag_max(sx1, ox1);

        int sx_arr[3] = {sx0, sxc, sx1};
        int ox_arr[3] = {ox0, oxc, ox1};
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                if (ag_abs(sx_arr[a] - ox_arr[b]) <= 1) {
                    int gx = AB_X + ox_arr[b];
                    if (gx >= AB_X && gx < AB_X + AB_W)
                        fc_dashed_vline(gx, span_y0, span_y1, guide_col);
                }
            }
        }

        int sy_arr[3] = {sy0, syc, sy1};
        int oy_arr[3] = {oy0, oyc, oy1};
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                if (ag_abs(sy_arr[a] - oy_arr[b]) <= 1) {
                    int gy = AB_Y + oy_arr[b];
                    if (gy >= AB_Y && gy < AB_Y + AB_H)
                        fc_dashed_hline(span_x0, span_x1, gy, guide_col);
                }
            }
        }

        /* Neighbor distance spacing measurement (non-overlapping bands) */
        if (sy0 < oy1 && sy1 > oy0) {
            if (ox1 <= sx0 && sx0 - ox1 < near_left_d) {
                near_left_d = sx0 - ox1;
                near_left_x = ox1;
            }
            if (ox0 >= sx1 && ox0 - sx1 < near_right_d) {
                near_right_d = ox0 - sx1;
            }
        }
        if (sx0 < ox1 && sx1 > ox0) {
            if (oy1 <= sy0 && sy0 - oy1 < near_top_d) {
                near_top_d = sy0 - oy1;
                near_top_y = oy1;
            }
            if (oy0 >= sy1 && oy0 - sy1 < near_bot_d) {
                near_bot_d = oy0 - sy1;
            }
        }
    }

    /* Draw compact Figma-style spacing callout for closest neighbor gap */
    if (near_left_d > 0 && near_left_d <= 40) {
        int my = AB_Y + syc;
        ag_rect(AB_X + near_left_x, my, near_left_d, 1, AG_WARN);
        char num[12];
        int nl = ag_int_str(num, near_left_d);
        int lx = AB_X + near_left_x + (near_left_d - nl * 6) / 2;
        ag_rect(lx - 1, my - 9, nl * 6 + 2, 9, 0x1e1b0au);
        ag_text(lx, my - 8, num, AG_WARN);
    }
    if (near_right_d > 0 && near_right_d <= 40) {
        int my = AB_Y + syc;
        ag_rect(AB_X + sx1, my, near_right_d, 1, AG_WARN);
        char num[12];
        int nl = ag_int_str(num, near_right_d);
        int lx = AB_X + sx1 + (near_right_d - nl * 6) / 2;
        ag_rect(lx - 1, my - 9, nl * 6 + 2, 9, 0x1e1b0au);
        ag_text(lx, my - 8, num, AG_WARN);
    }
    if (near_top_d > 0 && near_top_d <= 40) {
        int mx = AB_X + sxc;
        ag_rect(mx, AB_Y + near_top_y, 1, near_top_d, AG_WARN);
        char num[12];
        int nl = ag_int_str(num, near_top_d);
        int ly = AB_Y + near_top_y + (near_top_d - 7) / 2;
        ag_rect(mx + 2, ly - 1, nl * 6 + 2, 9, 0x1e1b0au);
        ag_text(mx + 3, ly, num, AG_WARN);
    }
    if (near_bot_d > 0 && near_bot_d <= 40) {
        int mx = AB_X + sxc;
        ag_rect(mx, AB_Y + sy1, 1, near_bot_d, AG_WARN);
        char num[12];
        int nl = ag_int_str(num, near_bot_d);
        int ly = AB_Y + sy1 + (near_bot_d - 7) / 2;
        ag_rect(mx + 2, ly - 1, nl * 6 + 2, 9, 0x1e1b0au);
        ag_text(mx + 3, ly, num, AG_WARN);
    }
}

static void fc_draw_handle(int cx, int cy, int sz, unsigned fill, unsigned border) {
    int half = sz / 2;
    ag_rect(cx - half, cy - half, sz, sz, fill);
    ag_frame(cx - half, cy - half, sz, sz, border);
}

static void fc_draw_selection_overlay(const FcDoc *doc) {
    if (doc->sel < 0 || doc->sel >= doc->count) return;
    const FcNode *s = &doc->nodes[doc->sel];
    int x = AB_X + s->x;
    int y = AB_Y + s->y;
    int w = s->w;
    int h = s->h;

    unsigned outline = (fc_tool == TOOL_RESIZE) ? AG_WARN : 0x38bdf8u;
    ag_frame(x - 1, y - 1, w + 2, h + 2, outline);

    /* 4 corner handles + 4 edge midpoint handles */
    fc_draw_handle(x, y, 5, 0xffffffu, 0x2563ebu);
    fc_draw_handle(x + w, y, 5, 0xffffffu, 0x2563ebu);
    fc_draw_handle(x, y + h, 5, 0xffffffu, 0x2563ebu);
    fc_draw_handle(x + w, y + h, (fc_tool == TOOL_RESIZE) ? 7 : 5,
                   (fc_tool == TOOL_RESIZE) ? AG_WARN : 0xffffffu, 0x1d4ed8u);

    fc_draw_handle(x + w / 2, y, 4, 0xe0f2feu, 0x2563ebu);
    fc_draw_handle(x + w / 2, y + h, 4, 0xe0f2feu, 0x2563ebu);
    fc_draw_handle(x, y + h / 2, 4, 0xe0f2feu, 0x2563ebu);
    fc_draw_handle(x + w, y + h / 2, 4, 0xe0f2feu, 0x2563ebu);

    /* Compact WxH dimension pill */
    char dim[20];
    FcStr ds;
    fs_init(&ds, dim, (unsigned)sizeof(dim));
    fs_put_int(&ds, w);
    fs_putc(&ds, 'x');
    fs_put_int(&ds, h);
    int dw = ag_slen(dim) * 6 + 6;
    int dx = ag_clamp(x + (w - dw) / 2, AB_X + 2, AB_X + AB_W - dw - 2);
    int dy = (y + h + 15 <= AB_Y + AB_H) ? (y + h + 4) : (y - 14);
    if (dy < AB_Y + 2) dy = y + 3;
    ag_rect(dx, dy, dw, 11, (fc_tool == TOOL_RESIZE) ? 0xb45309u : 0x1d4ed8u);
    ag_text(dx + 3, dy + 2, dim, 0xffffffu);
}

static void fc_draw_artboard(const FcDoc *doc, int show_overlays) {
    /* Artboard surface */
    ag_rect(AB_X, AB_Y, AB_W, AB_H, 0x121825u);

    /* 8px dot grid */
    unsigned dot_minor = doc->grid_snap ? 0x222d45u : 0x171f2fu;
    unsigned dot_major = doc->grid_snap ? 0x334466u : 0x1e273bu;
    for (int gy = FC_GRID_SZ; gy < AB_H; gy += FC_GRID_SZ) {
        int maj_y = (gy % 32) == 0;
        for (int gx = FC_GRID_SZ; gx < AB_W; gx += FC_GRID_SZ) {
            unsigned c = (maj_y && (gx % 32) == 0) ? dot_major : dot_minor;
            ag_px(AB_X + gx, AB_Y + gy, c);
        }
    }

    /* Render all components in z-order */
    for (int i = 0; i < doc->count; ++i)
        fc_draw_node(&doc->nodes[i]);

    /* Live alignment guides & selection handles */
    if (show_overlays) {
        fc_draw_align_guides(doc);
        fc_draw_selection_overlay(doc);
    }

    /* Crisp artboard window bezel */
    ag_frame(AB_X - 1, AB_Y - 1, AB_W + 2, AB_H + 2, 0x3b4d70u);
}

static void fc_draw_rulers(const FcDoc *doc) {
    /* Corner box */
    ag_panel(AB_X - 16, AB_Y - 14, 16, 14, 0x111724u, AG_BORDER);
    ag_text(AB_X - 14, AB_Y - 10, "px", AG_MUTED);

    /* Top ruler */
    ag_rect(AB_X, AB_Y - 14, AB_W, 13, 0x111724u);
    ag_rect(AB_X, AB_Y - 2, AB_W, 1, AG_BORDER);
    if (doc->sel >= 0 && doc->sel < doc->count) {
        const FcNode *s = &doc->nodes[doc->sel];
        ag_rect_a(AB_X + s->x, AB_Y - 14, s->w, 12, AG_ACCENT, 55);
    }
    for (int gx = 0; gx <= AB_W; gx += 16) {
        int major = (gx % 64) == 0;
        ag_rect(AB_X + gx, AB_Y - (major ? 12 : 6), 1, major ? 10 : 4,
                major ? AG_MUTED : AG_BORDER);
        if (major && gx <= AB_W - 24)
            ag_text_int(AB_X + gx + 2, AB_Y - 12, gx, AG_MUTED);
    }

    /* Left ruler */
    ag_rect(AB_X - 16, AB_Y, 15, AB_H, 0x111724u);
    ag_rect(AB_X - 2, AB_Y, 1, AB_H, AG_BORDER);
    if (doc->sel >= 0 && doc->sel < doc->count) {
        const FcNode *s = &doc->nodes[doc->sel];
        ag_rect_a(AB_X - 16, AB_Y + s->y, 14, s->h, AG_ACCENT, 55);
    }
    for (int gy = 0; gy <= AB_H; gy += 16) {
        int major = (gy % 64) == 0;
        ag_rect(AB_X - (major ? 12 : 6), AB_Y + gy, major ? 10 : 4, 1,
                major ? AG_MUTED : AG_BORDER);
    }
}

/* Mini icons for Left Component Library */
static void fc_draw_lib_icon(int type, int x, int y) {
    ag_rect(x, y, 18, 15, AG_WELL);
    ag_frame(x, y, 18, 15, AG_BORDER);
    switch (type) {
    case COMP_HEADER:
        ag_rect(x + 2, y + 3, 14, 5, 0x2b3e60u);
        ag_rect(x + 2, y + 3, 2, 5, AG_ACCENT);
        ag_px(x + 12, y + 5, AG_OK);
        ag_px(x + 14, y + 5, AG_DANGER);
        break;
    case COMP_CARD:
        ag_frame(x + 2, y + 2, 14, 11, 0x526b96u);
        ag_rect(x + 3, y + 3, 12, 2, AG_ACCENT2);
        break;
    case COMP_BTN_PRIMARY:
        ag_rect(x + 2, y + 4, 14, 7, AG_ACCENT);
        ag_rect(x + 5, y + 7, 8, 1, 0x09111eu);
        break;
    case COMP_BTN_SECONDARY:
        ag_rect(x + 2, y + 4, 14, 7, 0x26344du);
        ag_frame(x + 2, y + 4, 14, 7, 0x6c84adu);
        ag_rect(x + 5, y + 7, 8, 1, AG_TEXT);
        break;
    case COMP_CHECK:
        ag_rect(x + 4, y + 3, 9, 9, AG_OK);
        ag_line(x + 6, y + 7, x + 8, y + 9, 0x08101cu);
        ag_line(x + 8, y + 9, x + 11, y + 5, 0x08101cu);
        break;
    case COMP_SLIDER:
        ag_rect(x + 2, y + 7, 14, 2, AG_BORDER2);
        ag_rect(x + 2, y + 7, 8, 2, AG_ACCENT);
        ag_fill_circle(x + 10, y + 7, 3, 0xffffffu);
        break;
    case COMP_PROGRESS:
        ag_frame(x + 2, y + 5, 14, 5, AG_BORDER2);
        ag_rect(x + 3, y + 6, 9, 3, AG_ACCENT);
        break;
    case COMP_LABEL:
        ag_text(x + 3, y + 4, "Aa", AG_TEXT);
        break;
    case COMP_INPUT:
        ag_frame(x + 2, y + 3, 14, 9, 0x526b96u);
        ag_rect(x + 3, y + 4, 1, 7, AG_ACCENT);
        ag_rect(x + 6, y + 5, 1, 5, AG_TEXT);
        break;
    case COMP_BADGE:
        ag_rect(x + 2, y + 4, 14, 7, 0x133827u);
        ag_frame(x + 2, y + 4, 14, 7, AG_OK);
        ag_rect(x + 4, y + 6, 2, 3, AG_OK);
        ag_rect(x + 8, y + 7, 6, 1, 0xbbf7d0u);
        break;
    }
}

/* =========================================================================
 * Live Syntax-Highlighted Vibe 0.1 Code Preview Overlay
 * ========================================================================= */

static unsigned fc_code_line_color(const char *line) {
    const char *p = fc_skip_ws(line);
    if (p[0] == '/' && p[1] == '/') return 0x64748bu;
    if (vu_strncmp(p, "fn ", 3) == 0 || vu_strncmp(p, "while ", 6) == 0 ||
        vu_strncmp(p, "let ", 4) == 0 || vu_strncmp(p, "if ", 3) == 0 ||
        vu_strncmp(p, "}", 1) == 0)
        return 0xc084fcu;
    if (vu_strncmp(p, "ui_", 3) == 0 || vu_strncmp(p, "sleep(", 6) == 0 ||
        vu_strncmp(p, "println!", 8) == 0 ||
        fc_contains_ci(p, "= ui_"))
        return 0x38bdf8u;
    return AG_TEXT;
}

static int fc_draw_code_modal(int clicked, int mx, int my) {
    unsigned len = fc_gen_vibe(&fc_doc, fc_code_buf, (unsigned)sizeof(fc_code_buf));
    int act = 0;

    int x = 122, y = 28, w = 362, h = 308;
    ag_rect_a(116, 24, 374, 318, 0x000000u, 150);
    ag_panel(x, y, w, h, 0x0d1320u, AG_ACCENT);
    ag_grad_h(x + 1, y + 1, w - 2, 20, 0x162136u, 0x1d2b45u);
    ag_rect(x + 1, y + 21, w - 2, 1, AG_BORDER);
    ag_text_clip(x + 8, y + 7, w - 146, "Vibe 0.1 Preview (layout.vibe)", AG_TEXT);

    if (ag_button(x + w - 134, y + 3, 24, 15, "Up", 0, AG_ACCENT, clicked, mx, my)) {
        if (fc_code_scroll > 0) fc_code_scroll -= 4;
        if (fc_code_scroll < 0) fc_code_scroll = 0;
        act = 1;
    }
    if (ag_button(x + w - 108, y + 3, 24, 15, "Dn", 0, AG_ACCENT, clicked, mx, my)) {
        fc_code_scroll += 4;
        act = 1;
    }
    if (ag_button(x + w - 82, y + 3, 52, 15, "Export", 1, AG_ACCENT, clicked, mx, my)) {
        fc_action_export_vibe();
        act = 1;
    }
    if (ag_button(x + w - 27, y + 3, 22, 15, "X", 0, AG_DANGER, clicked, mx, my)) {
        fc_show_code = 0;
        act = 1;
    }

    /* Count lines and clamp scroll */
    int total_lines = 0;
    for (unsigned i = 0; i < len; ++i)
        if (fc_code_buf[i] == '\n') ++total_lines;
    int vis_lines = 28;
    int max_scroll = ag_max(0, total_lines - vis_lines);
    fc_code_scroll = ag_clamp(fc_code_scroll, 0, max_scroll);

    int cur_line = 0;
    unsigned pos = 0;
    int draw_y = y + 26;
    while (pos < len && draw_y <= y + h - 12) {
        char line[96];
        unsigned ln = 0;
        while (pos < len && fc_code_buf[pos] != '\n') {
            if (ln + 1u < (unsigned)sizeof(line)) line[ln++] = fc_code_buf[pos];
            ++pos;
        }
        line[ln] = 0;
        if (pos < len && fc_code_buf[pos] == '\n') ++pos;

        if (cur_line >= fc_code_scroll) {
            char lnum[8];
            ag_int_str(lnum, cur_line + 1);
            ag_text(x + 6, draw_y, lnum, 0x4b5e82u);
            unsigned lc = fc_code_line_color(line);
            /* Highlight string literal portions in emerald */
            int in_str = 0;
            int tx = x + 28;
            int max_tx = x + w - 10;
            for (unsigned ci = 0; line[ci] && tx <= max_tx; ++ci) {
                char ch = line[ci];
                unsigned cc = in_str ? 0x4ade80u : lc;
                if (ch == '"') {
                    cc = 0x4ade80u;
                    in_str = !in_str;
                }
                ag_char(tx, draw_y, ch, cc, 1);
                tx += 6;
            }
            draw_y += 10;
        }
        ++cur_line;
    }
    return act;
}

/* =========================================================================
 * Hit Testing on Artboard
 * ========================================================================= */

static int fc_hit_test_artboard(const FcDoc *doc, int ax, int ay) {
    /* Pass 1: prefer foreground interactive widgets over Cards/Headers */
    for (int i = doc->count - 1; i >= 0; --i) {
        const FcNode *n = &doc->nodes[i];
        if (n->type == COMP_CARD || n->type == COMP_HEADER) continue;
        if (ag_hit(ax, ay, n->x, n->y, n->w, n->h)) return i;
    }
    /* Pass 2: check Cards and Headers */
    for (int i = doc->count - 1; i >= 0; --i) {
        const FcNode *n = &doc->nodes[i];
        if (ag_hit(ax, ay, n->x, n->y, n->w, n->h)) return i;
    }
    return -1;
}

/* =========================================================================
 * Main Studio Frame Render & Immediate-Mode Interaction
 * Returns 1 if click triggered a state change (so caller re-renders cleanly).
 * ========================================================================= */

static int fc_frame(int clicked, int mx, int my) {
    int changed = 0;

    /* Exit inline label editing if clicking outside label well */
    if (clicked && fc_editing_label && !ag_hit(mx, my, 496, 140, 140, 38)) {
        fc_editing_label = 0;
        changed = 1;
    }

    ag_clear(AG_BG);

    /* ---------- 1. TOP TOOLBAR (y = 0..23) ---------- */
    ag_grad_h(0, 0, AG_W, 24, 0x141b29u, 0x1d273eu);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(5, 4, 3, 15, AG_ACCENT);
    ag_text(12, 8, "FigCraft", AG_TEXT);
    ag_rect(65, 4, 1, 15, AG_BORDER);

    if (ag_button(70, 3, 30, 17, "Sel", fc_tool == TOOL_SELECT, AG_ACCENT, clicked, mx, my)) {
        fc_tool = TOOL_SELECT;
        fc_show_code = 0;
        fc_set_status("Select tool [V]: click widget to inspect");
        changed = 1;
    }
    if (ag_button(102, 3, 30, 17, "Mov", fc_tool == TOOL_MOVE, AG_ACCENT, clicked, mx, my)) {
        fc_tool = TOOL_MOVE;
        fc_show_code = 0;
        fc_set_status("Move tool [M]: click artboard target or use WASD");
        changed = 1;
    }
    if (ag_button(134, 3, 30, 17, "Rsz", fc_tool == TOOL_RESIZE, AG_WARN, clicked, mx, my)) {
        fc_tool = TOOL_RESIZE;
        fc_show_code = 0;
        fc_set_status("Resize tool [R]: click new bottom-right corner or +/-");
        changed = 1;
    }

    ag_rect(169, 4, 1, 15, AG_BORDER);

    if (ag_button(174, 3, 48, 17, fc_doc.grid_snap ? "Grid:8" : "Grid:-",
                  fc_doc.grid_snap, AG_OK, clicked, mx, my)) {
        fc_doc.grid_snap = !fc_doc.grid_snap;
        fc_set_status(fc_doc.grid_snap ? "8px Grid Snap: ON" : "8px Grid Snap: OFF (magnetic edge snap)");
        changed = 1;
    }
    if (ag_button(225, 3, 30, 17, "Dup", 0, AG_ACCENT, clicked, mx, my)) {
        fc_duplicate_selected(&fc_doc);
        changed = 1;
    }
    if (ag_button(257, 3, 30, 17, "Del", 0, AG_DANGER, clicked, mx, my)) {
        fc_delete_selected(&fc_doc);
        changed = 1;
    }
    if (ag_button(289, 3, 36, 17, "Demo", 0, AG_ACCENT2, clicked, mx, my)) {
        fc_load_dashboard(&fc_doc);
        fc_show_code = 0;
        fc_set_status("Reloaded VibeOS Dashboard mockup");
        changed = 1;
    }

    ag_rect(330, 4, 1, 15, AG_BORDER);

    if (ag_button(335, 3, 42, 17, "Code", fc_show_code, AG_ACCENT2, clicked, mx, my)) {
        fc_show_code = !fc_show_code;
        fc_code_scroll = 0;
        fc_set_status(fc_show_code ? "Live Vibe 0.1 code preview (Up/Dn scroll, E export)"
                                   : "Returned to artboard");
        changed = 1;
    }
    if (ag_button(380, 3, 84, 17, "Export .vibe", 1, AG_ACCENT, clicked, mx, my)) {
        fc_action_export_vibe();
        changed = 1;
    }
    if (ag_button(467, 3, 38, 17, "Save", 0, AG_OK, clicked, mx, my)) {
        fc_action_save_fig();
        changed = 1;
    }
    if (ag_button(507, 3, 38, 17, "Load", 0, AG_ACCENT, clicked, mx, my)) {
        fc_action_load_fig();
        changed = 1;
    }
    if (ag_button(547, 3, 32, 17, "BMP", 0, AG_WARN, clicked, mx, my)) {
        fc_action_export_bmp();
        changed = 1;
    }
    if (ag_button(598, 3, 36, 17, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        fc_running = 0;
        changed = 1;
    }

    /* ---------- 2. LEFT SIDEBAR: COMPONENT LIBRARY (x = 0..115) ---------- */
    ag_rect(0, 24, 116, 318, AG_PANEL);
    ag_rect(115, 24, 1, 318, AG_BORDER);
    ag_text(6, 29, "COMPONENTS", AG_MUTED);
    {
        char cnt[12];
        FcStr cs;
        fs_init(&cs, cnt, (unsigned)sizeof(cnt));
        fs_put_int(&cs, fc_doc.count);
        fs_putc(&cs, '/');
        fs_put_int(&cs, FC_MAX_NODES);
        ag_panel(73, 27, 38, 12, AG_WELL, AG_BORDER);
        ag_text(76, 30, cnt, AG_ACCENT);
    }

    for (int i = 0; i < COMP_COUNT; ++i) {
        int bx = 5, by = 43 + i * 24, bw = 106, bh = 21;
        int is_sel_type = (fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count &&
                           fc_doc.nodes[fc_doc.sel].type == i);
        unsigned bg = is_sel_type ? ag_blend(AG_PANEL2, AG_ACCENT, 45) : AG_PANEL2;
        unsigned bd = is_sel_type ? AG_ACCENT : AG_BORDER;
        ag_panel(bx, by, bw, bh, bg, bd);
        fc_draw_lib_icon(i, bx + 3, by + 3);
        ag_text_clip(bx + 25, by + 7, bw - 28, fc_comp_info[i].lib_name, AG_TEXT);
        if (clicked && ag_hit(mx, my, bx, by, bw, bh)) {
            fc_show_code = 0;
            fc_add_from_library(&fc_doc, i);
            changed = 1;
        }
    }

    /* Layer Navigation & Z-Order */
    ag_rect(5, 285, 106, 1, AG_BORDER);
    ag_text(6, 290, "LAYERS", AG_MUTED);
    if (fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count) {
        char idb[8];
        FcStr is;
        fs_init(&is, idb, (unsigned)sizeof(idb));
        fs_putc(&is, '#');
        fs_put_int(&is, fc_doc.sel + 1);
        ag_text(88, 290, idb, AG_ACCENT);
    }
    if (ag_button(5, 301, 51, 16, "< Prev", 0, AG_ACCENT, clicked, mx, my)) {
        if (fc_doc.count > 0) {
            fc_doc.sel = (fc_doc.sel <= 0) ? (fc_doc.count - 1) : (fc_doc.sel - 1);
            fc_editing_label = 0;
            changed = 1;
        }
    }
    if (ag_button(60, 301, 51, 16, "Next >", 0, AG_ACCENT, clicked, mx, my)) {
        if (fc_doc.count > 0) {
            fc_doc.sel = (fc_doc.sel + 1) % fc_doc.count;
            fc_editing_label = 0;
            changed = 1;
        }
    }
    if (ag_button(5, 321, 51, 16, "Z-Back", 0, AG_ACCENT2, clicked, mx, my)) {
        fc_reorder_selected(&fc_doc, -1);
        changed = 1;
    }
    if (ag_button(60, 321, 51, 16, "Z-Frnt", 0, AG_ACCENT2, clicked, mx, my)) {
        fc_reorder_selected(&fc_doc, 1);
        changed = 1;
    }

    /* ---------- 3. CENTER VIEWPORT: ARTBOARD DESK (x = 116..489) ---------- */
    ag_rect(116, 24, 374, 318, AG_WELL);
    fc_draw_rulers(&fc_doc);

    /* Drop shadow behind artboard */
    ag_rect_a(AB_X + 4, AB_Y + 4, AB_W, AB_H, 0x000000u, 110);
    fc_draw_artboard(&fc_doc, 1);

    /* Footer metadata under artboard */
    ag_text(AB_X, AB_Y + AB_H + 5, "Artboard 336x280 (VibeOS Window)", AG_MUTED);
    ag_text(AB_X + AB_W - 60, AB_Y + AB_H + 5,
            fc_doc.grid_snap ? "Snap: 8px" : "Snap: Mag",
            fc_doc.grid_snap ? AG_OK : AG_WARN);

    /* Artboard click handling (only when code preview modal is closed) */
    if (!fc_show_code && clicked && ag_hit(mx, my, AB_X, AB_Y, AB_W, AB_H)) {
        int ax = mx - AB_X;
        int ay = my - AB_Y;
        if (fc_tool == TOOL_MOVE) {
            fc_move_selected_to(&fc_doc, ax, ay);
            changed = 1;
        } else if (fc_tool == TOOL_RESIZE) {
            fc_resize_selected_to(&fc_doc, ax, ay);
            changed = 1;
        } else {
            /* Check if user clicked bottom-right resize handle of selected node */
            int hit_br = 0;
            if (fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count) {
                const FcNode *sn = &fc_doc.nodes[fc_doc.sel];
                if (ag_abs(ax - (sn->x + sn->w)) <= 5 &&
                    ag_abs(ay - (sn->y + sn->h)) <= 5) {
                    hit_br = 1;
                }
            }
            if (hit_br) {
                fc_tool = TOOL_RESIZE;
                fc_set_status("Resize handle grabbed: click target size or use +/-");
                changed = 1;
            } else {
                int hit = fc_hit_test_artboard(&fc_doc, ax, ay);
                if (hit >= 0) {
                    fc_doc.sel = hit;
                    fc_editing_label = 0;
                    FcStr s;
                    fs_init(&s, fc_status, (unsigned)sizeof(fc_status));
                    fs_puts(&s, "Selected #");
                    fs_put_int(&s, hit + 1);
                    fs_putc(&s, ' ');
                    fs_puts(&s, fc_comp_info[fc_doc.nodes[hit].type].full_name);
                    fs_puts(&s, " (M=Move, R=Resize, T=Edit)");
                    changed = 1;
                } else {
                    fc_set_status("Empty canvas: press M + click target to move selected");
                    changed = 1;
                }
            }
        }
    }

    /* Optional Live VibeUI Code Preview Overlay */
    if (fc_show_code) {
        if (fc_draw_code_modal(clicked, mx, my)) changed = 1;
    }

    /* ---------- 4. RIGHT SIDEBAR: INSPECTOR (x = 490..639) ---------- */
    ag_rect(490, 24, 150, 318, AG_PANEL);
    ag_rect(490, 24, 1, 318, AG_BORDER);
    ag_text(496, 29, "INSPECTOR", AG_MUTED);

    if (fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count) {
        FcNode *n = &fc_doc.nodes[fc_doc.sel];
        int step = fc_doc.grid_snap ? FC_GRID_SZ : 2;

        /* Index badge & Type header */
        {
            char idx_s[10];
            FcStr is;
            fs_init(&is, idx_s, (unsigned)sizeof(idx_s));
            fs_putc(&is, '#');
            fs_put_int(&is, fc_doc.sel + 1);
            ag_panel(604, 27, 30, 12, AG_WELL, AG_BORDER);
            ag_text(608, 30, idx_s, AG_ACCENT);
        }
        ag_panel(496, 42, 138, 15, AG_WELL, AG_BORDER);
        ag_rect(497, 43, 3, 13, n->color);
        ag_text_clip(504, 46, 126, fc_comp_info[n->type].full_name, AG_TEXT);

        /* Transform Rows: X, Y, W, H */
        {
            const char *axis[4] = {"X", "Y", "W", "H"};
            int vals[4] = {n->x, n->y, n->w, n->h};
            for (int r = 0; r < 4; ++r) {
                int ry = 61 + r * 19;
                ag_text(497, ry + 4, axis[r], AG_MUTED);
                ag_panel(510, ry, 42, 16, AG_WELL, AG_BORDER);
                ag_text_int(515, ry + 4, vals[r], AG_TEXT);
                if (ag_button(556, ry, 36, 16, "-", 0, AG_ACCENT, clicked, mx, my)) {
                    if (r == 0) fc_move_selected_delta(&fc_doc, -step, 0);
                    else if (r == 1) fc_move_selected_delta(&fc_doc, 0, -step);
                    else if (r == 2) fc_resize_selected_delta(&fc_doc, -step, 0);
                    else fc_resize_selected_delta(&fc_doc, 0, -step);
                    changed = 1;
                }
                if (ag_button(596, ry, 38, 16, "+", 0, AG_ACCENT, clicked, mx, my)) {
                    if (r == 0) fc_move_selected_delta(&fc_doc, step, 0);
                    else if (r == 1) fc_move_selected_delta(&fc_doc, 0, step);
                    else if (r == 2) fc_resize_selected_delta(&fc_doc, step, 0);
                    else fc_resize_selected_delta(&fc_doc, 0, step);
                    changed = 1;
                }
            }
        }

        /* Label editor + Preset cycle */
        ag_rect(496, 138, 138, 1, AG_BORDER);
        ag_text(496, 143, "LABEL", AG_MUTED);
        if (ag_button(544, 140, 42, 14, fc_editing_label ? "Done" : "Edit",
                      fc_editing_label, AG_ACCENT, clicked, mx, my)) {
            fc_editing_label = !fc_editing_label;
            fc_set_status(fc_editing_label ? "Editing label: type text, Enter to finish"
                                           : "Label updated");
            changed = 1;
        }
        if (ag_button(590, 140, 44, 14, "Next", 0, AG_ACCENT2, clicked, mx, my)) {
            const char *p = fc_presets[n->type][fc_preset_seq % 5];
            ++fc_preset_seq;
            ag_scpy(n->label, p, FC_LABEL_MAX);
            fc_set_status("Applied label preset");
            changed = 1;
        }
        ag_panel(496, 157, 138, 18, AG_WELL, fc_editing_label ? AG_ACCENT : AG_BORDER);
        ag_text_clip(501, 163, 126, n->label, AG_TEXT);
        if (fc_editing_label && (((unsigned)vibe_clock_ms() / 400u) & 1u) == 0u) {
            int cx = ag_min(501 + ag_slen(n->label) * 6, 629);
            ag_rect(cx, 161, 2, 10, AG_ACCENT);
        }
        if (clicked && ag_hit(mx, my, 496, 157, 138, 18)) {
            fc_editing_label = 1;
            fc_set_status("Editing label: type text, Enter to finish");
            changed = 1;
        }

        /* Contextual Value / State / VibeUI Mapping */
        ag_rect(496, 179, 138, 1, AG_BORDER);
        if (n->type == COMP_SLIDER || n->type == COMP_PROGRESS) {
            ag_text(496, 184, "VALUE (0-100)", AG_MUTED);
            if (ag_slider(496, 196, 138, 17, "Val", &n->val, 0, 100, clicked, mx, my)) {
                changed = 1;
            }
        } else if (n->type == COMP_CHECK) {
            ag_text(496, 184, "TOGGLE STATE", AG_MUTED);
            if (ag_button(496, 196, 138, 17, n->val ? "Checked: ON" : "Checked: OFF",
                          n->val, AG_OK, clicked, mx, my)) {
                n->val = !n->val;
                changed = 1;
            }
        } else {
            ag_text(496, 184, "VIBEUI TARGET", AG_MUTED);
            ag_panel(496, 196, 138, 17, AG_WELL, AG_BORDER);
            ag_text_clip(501, 201, 128, fc_comp_info[n->type].vibe_map, AG_ACCENT);
        }

        /* Accent Swatch Palette */
        ag_text(496, 219, "ACCENT", AG_MUTED);
        for (int i = 0; i < 6; ++i) {
            if (ag_swatch(496 + i * 23, 230, 16, fc_swatches[i],
                          n->color == fc_swatches[i], clicked, mx, my)) {
                n->color = fc_swatches[i];
                changed = 1;
            }
        }

        /* Quick Artboard Alignment Buttons */
        ag_rect(496, 251, 138, 1, AG_BORDER);
        ag_text(496, 256, "ALIGN TO ARTBOARD", AG_MUTED);
        {
            const char *al[6] = {"L", "C", "R", "T", "M", "B"};
            for (int i = 0; i < 6; ++i) {
                if (ag_button(496 + i * 23, 267, 21, 16, al[i], 0, AG_ACCENT, clicked, mx, my)) {
                    if (i == 0) n->x = (n->type == COMP_HEADER) ? 0 : 8;
                    else if (i == 1) n->x = fc_snap((AB_W - n->w) / 2, fc_doc.grid_snap);
                    else if (i == 2) n->x = AB_W - n->w - ((n->type == COMP_HEADER) ? 0 : 8);
                    else if (i == 3) n->y = (n->type == COMP_HEADER) ? 0 : 32;
                    else if (i == 4) n->y = fc_snap((AB_H - n->h) / 2, fc_doc.grid_snap);
                    else n->y = AB_H - n->h - 8;
                    fc_clamp_node(n);
                    fc_set_status("Aligned component to artboard");
                    changed = 1;
                }
            }
        }

        /* Dup / Del / Export CTA */
        ag_rect(496, 288, 138, 1, AG_BORDER);
        if (ag_button(496, 293, 67, 18, "Dup (d)", 0, AG_ACCENT, clicked, mx, my)) {
            fc_duplicate_selected(&fc_doc);
            changed = 1;
        }
        if (ag_button(567, 293, 67, 18, "Del (x)", 0, AG_DANGER, clicked, mx, my)) {
            fc_delete_selected(&fc_doc);
            changed = 1;
        }
        if (ag_button(496, 315, 138, 22, "Export VibeUI", 1, AG_ACCENT, clicked, mx, my)) {
            fc_action_export_vibe();
            changed = 1;
        }
    } else {
        ag_panel(496, 48, 138, 64, AG_WELL, AG_BORDER);
        ag_text(514, 64, "No Selection", AG_TEXT);
        ag_text(504, 80, "Add a component", AG_MUTED);
        ag_text(504, 92, "from left bar", AG_MUTED);
        if (ag_button(496, 124, 138, 22, "Load Dashboard", 0, AG_ACCENT2, clicked, mx, my)) {
            fc_load_dashboard(&fc_doc);
            fc_set_status("Loaded VibeOS Dashboard mockup");
            changed = 1;
        }
        if (ag_button(496, 315, 138, 22, "Export VibeUI", 1, AG_ACCENT, clicked, mx, my)) {
            fc_action_export_vibe();
            changed = 1;
        }
    }

    /* ---------- 5. BOTTOM STATUS BAR (y = 342..359) ---------- */
    {
        char right[32];
        FcStr rs;
        fs_init(&rs, right, (unsigned)sizeof(right));
        fs_puts(&rs, fc_doc.grid_snap ? "G:8 " : "G:- ");
        fs_puts(&rs, "N:");
        fs_put_int(&rs, fc_doc.count);
        fs_puts(&rs, fc_tool == TOOL_SELECT ? " SEL" :
                     (fc_tool == TOOL_MOVE ? " MOV" : " RSZ"));
        ag_statusbar(fc_status, right);
    }

    return changed;
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static void fc_handle_key(int k) {
    if (k == 27) {
        if (fc_editing_label) { fc_editing_label = 0; return; }
        if (fc_show_code) { fc_show_code = 0; return; }
        fc_running = 0;
        return;
    }

    /* Inline label typing mode */
    if (fc_editing_label && fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count) {
        FcNode *n = &fc_doc.nodes[fc_doc.sel];
        int len = ag_slen(n->label);
        if (k == '\n' || k == '\r') {
            fc_editing_label = 0;
            fc_set_status("Label updated");
        } else if (k == '\b' || k == 127) {
            if (len > 0) n->label[len - 1] = 0;
        } else if (k >= 32 && k <= 126 && len < FC_LABEL_MAX - 1) {
            if (k != '"' && k != '\\') {
                n->label[len] = (char)k;
                n->label[len + 1] = 0;
            }
        }
        return;
    }

    /* Code preview modal shortcuts */
    if (fc_show_code) {
        if (k == 'q' || k == 'Q') { fc_running = 0; return; }
        if (k == 'p' || k == 'P' || k == 'c' || k == 'C') { fc_show_code = 0; return; }
        if (k == 'e' || k == 'E') { fc_action_export_vibe(); return; }
        if (k == 'w' || k == 'W') { fc_code_scroll = ag_max(0, fc_code_scroll - 3); return; }
        if (k == 's' || k == 'S') { fc_code_scroll += 3; return; }
        return;
    }

    int step = fc_doc.grid_snap ? FC_GRID_SZ : 2;

    if (k == 'q' || k == 'Q') { fc_running = 0; return; }
    if (k == '1' || k == 'v' || k == 'V') {
        fc_tool = TOOL_SELECT;
        fc_set_status("Select tool [V]: click widget to inspect");
        return;
    }
    if (k == '2' || k == 'm' || k == 'M') {
        fc_tool = TOOL_MOVE;
        fc_set_status("Move tool [M]: click artboard target or WASD to move");
        return;
    }
    if (k == '3' || k == 'r' || k == 'R') {
        fc_tool = TOOL_RESIZE;
        fc_set_status("Resize tool [R]: click bottom-right target or +/-");
        return;
    }

    /* Mode-aware WASD: Move tool uses all four WASD keys to move;
     * Select/Resize keeps s=Save and d=Duplicate while S/D work everywhere! */
    if (fc_tool == TOOL_MOVE) {
        if (k == 'w') { fc_move_selected_delta(&fc_doc, 0, -step); return; }
        if (k == 's') { fc_move_selected_delta(&fc_doc, 0, step); return; }
        if (k == 'a') { fc_move_selected_delta(&fc_doc, -step, 0); return; }
        if (k == 'd') { fc_move_selected_delta(&fc_doc, step, 0); return; }
        if (k == 'S') { fc_action_save_fig(); return; }
        if (k == 'D') { fc_duplicate_selected(&fc_doc); return; }
    } else {
        if (k == 's' || k == 'S') { fc_action_save_fig(); return; }
        if (k == 'd' || k == 'D') { fc_duplicate_selected(&fc_doc); return; }
        if (k == 'w' || k == 'W') { fc_move_selected_delta(&fc_doc, 0, -step); return; }
        if (k == 'a' || k == 'A') { fc_move_selected_delta(&fc_doc, -step, 0); return; }
    }

    /* Always-available IJKL directional nudge */
    if (k == 'i' || k == 'I') { fc_move_selected_delta(&fc_doc, 0, -step); return; }
    if (k == 'k' || k == 'K') { fc_move_selected_delta(&fc_doc, 0, step); return; }
    if (k == 'j' || k == 'J') { fc_move_selected_delta(&fc_doc, -step, 0); return; }
    if (k == 'l' || k == 'L') { fc_move_selected_delta(&fc_doc, step, 0); return; }

    /* Resize shortcuts */
    if (k == '+' || k == '=') {
        int dh = (fc_doc.sel >= 0 && fc_doc.nodes[fc_doc.sel].type == COMP_CARD) ? step : 0;
        fc_resize_selected_delta(&fc_doc, step, dh);
        return;
    }
    if (k == '-' || k == '_') {
        int dh = (fc_doc.sel >= 0 && fc_doc.nodes[fc_doc.sel].type == COMP_CARD) ? -step : 0;
        fc_resize_selected_delta(&fc_doc, -step, dh);
        return;
    }
    if (k == '>' || k == '.') { fc_resize_selected_delta(&fc_doc, 0, step); return; }
    if (k == '<' || k == ',') { fc_resize_selected_delta(&fc_doc, 0, -step); return; }

    /* Edit / Export / File shortcuts */
    if (k == 'g' || k == 'G') {
        fc_doc.grid_snap = !fc_doc.grid_snap;
        fc_set_status(fc_doc.grid_snap ? "8px Grid Snap: ON" : "8px Grid Snap: OFF");
        return;
    }
    if (k == 'x' || k == 'X' || k == '\b') { fc_delete_selected(&fc_doc); return; }
    if (k == 'e' || k == 'E') { fc_action_export_vibe(); return; }
    if (k == 'o' || k == 'O') { fc_action_load_fig(); return; }
    if (k == 'b' || k == 'B') { fc_action_export_bmp(); return; }
    if (k == 'p' || k == 'P') {
        fc_show_code = !fc_show_code;
        fc_code_scroll = 0;
        return;
    }
    if (k == 't' || k == 'T' || k == '\n') {
        if (fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count) {
            fc_editing_label = 1;
            fc_set_status("Editing label: type text, Enter to finish");
        }
        return;
    }
    if (k == '\t' || k == ']') {
        if (fc_doc.count > 0) fc_doc.sel = (fc_doc.sel + 1) % fc_doc.count;
        return;
    }
    if (k == '[') {
        if (fc_doc.count > 0)
            fc_doc.sel = (fc_doc.sel <= 0) ? (fc_doc.count - 1) : (fc_doc.sel - 1);
        return;
    }
    if (k == ' ' && fc_doc.sel >= 0 && fc_doc.sel < fc_doc.count) {
        FcNode *n = &fc_doc.nodes[fc_doc.sel];
        if (n->type == COMP_CHECK) n->val = !n->val;
        else if (n->type == COMP_SLIDER || n->type == COMP_PROGRESS)
            n->val = (n->val + 10) % 110;
    }
}

/* =========================================================================
 * CLI Modes: --help and --self-test
 * ========================================================================= */

static void fc_print_help(void) {
    vibe_print(
        "FigCraft - VibeOS UI/UX Wireframe & VibeUI Code Generator Studio (640x360)\n"
        "Usage:\n"
        "  figcraft                 Launch interactive UI/UX wireframe studio\n"
        "  figcraft <file.fig>      Launch studio and open a saved .fig project\n"
        "  figcraft --help          Print this usage guide\n"
        "  figcraft --self-test     Generate & verify .vibe/.fig outputs, exit 0\n\n"
        "Interactive Controls:\n"
        "  V/1 Select   M/2 Move (click target or WASD)   R/3 Resize (click or +/-)\n"
        "  G   Toggle 8px snap grid      T/Enter Edit label     Space Toggle/Step\n"
        "  D   Duplicate component       X       Delete         Tab   Next layer\n"
        "  P   Live Vibe 0.1 preview     E       Export /home/user/layout.vibe\n"
        "  S   Save /home/user/design.fig  O Load .fig   B Export /home/user/figcraft.bmp\n"
        "  Q / Esc Quit cleanly\n"
    );
}

static int fc_str_contains(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    for (int i = 0; hay[i]; ++i) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) ++j;
        if (!needle[j]) return 1;
    }
    return 0;
}

static int fc_verify_saved_file(const char *path, const void *data, unsigned len) {
    long rc = vibe_save_file(path, data, len);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("figcraft: FAIL save ");
        vibe_print(path);
        vibe_print("\n");
        return 0;
    }
    long sz = vibe_file_size(path);
    if (sz <= 0) {
        vibe_print("figcraft: FAIL size ");
        vibe_print(path);
        vibe_print("\n");
        return 0;
    }
    char probe[64];
    long rd = vibe_pread_file(path, probe, (unsigned)sizeof(probe), 0u);
    if (rd <= 0) {
        vibe_print("figcraft: FAIL read ");
        vibe_print(path);
        vibe_print("\n");
        return 0;
    }
    return 1;
}

static int fc_self_test(void) {
    fc_load_dashboard(&fc_doc);
    int orig_count = fc_doc.count;
    if (orig_count < 10) {
        vibe_print("figcraft: FAIL dashboard nodes\n");
        return 1;
    }

    /* Exercise add, move with 8px snap, resize, duplicate, delete */
    int added = fc_add_from_library(&fc_doc, COMP_BTN_PRIMARY);
    if (added < 0 || fc_doc.count != orig_count + 1) {
        vibe_print("figcraft: FAIL add\n");
        return 1;
    }
    fc_move_selected_to(&fc_doc, 100, 100);
    if ((fc_doc.nodes[fc_doc.sel].x % FC_GRID_SZ) != 0 ||
        (fc_doc.nodes[fc_doc.sel].y % FC_GRID_SZ) != 0) {
        vibe_print("figcraft: FAIL snap\n");
        return 1;
    }
    fc_resize_selected_delta(&fc_doc, 16, 8);
    if (fc_duplicate_selected(&fc_doc) < 0 || fc_doc.count != orig_count + 2) {
        vibe_print("figcraft: FAIL duplicate\n");
        return 1;
    }
    fc_delete_selected(&fc_doc);
    fc_delete_selected(&fc_doc);
    if (fc_doc.count != orig_count) {
        vibe_print("figcraft: FAIL delete\n");
        return 1;
    }

    /* Reload pristine Dashboard for deterministic serialization & export */
    fc_load_dashboard(&fc_doc);

    unsigned fig_len = fc_serialize_fig(&fc_doc, fc_fig_buf, (unsigned)sizeof(fc_fig_buf));
    if (fig_len == 0u) {
        vibe_print("figcraft: FAIL serialize .fig\n");
        return 1;
    }

    /* Verify lossless .fig round-trip parsing */
    static FcDoc parsed;
    if (!fc_parse_fig(&parsed, fc_fig_buf, fig_len) || parsed.count != fc_doc.count) {
        vibe_print("figcraft: FAIL parse .fig\n");
        return 1;
    }
    for (int i = 0; i < fc_doc.count; ++i) {
        const FcNode *a = &fc_doc.nodes[i];
        const FcNode *b = &parsed.nodes[i];
        if (a->type != b->type || a->x != b->x || a->y != b->y ||
            a->w != b->w || a->h != b->h || a->val != b->val ||
            a->color != b->color || !ag_streq(a->label, b->label)) {
            vibe_print("figcraft: FAIL roundtrip mismatch\n");
            return 1;
        }
    }

    /* Generate Vibe 0.1 VibeUI code and validate required primitives */
    unsigned vibe_len = fc_gen_vibe(&fc_doc, fc_code_buf, (unsigned)sizeof(fc_code_buf));
    if (vibe_len == 0u ||
        !fc_str_contains(fc_code_buf, "fn main()") ||
        !fc_str_contains(fc_code_buf, "ui_begin(") ||
        !fc_str_contains(fc_code_buf, "ui_label(") ||
        !fc_str_contains(fc_code_buf, "ui_button(") ||
        !fc_str_contains(fc_code_buf, "ui_check(") ||
        !fc_str_contains(fc_code_buf, "ui_slider(") ||
        !fc_str_contains(fc_code_buf, "ui_progress(") ||
        !fc_str_contains(fc_code_buf, "ui_end()")) {
        vibe_print("figcraft: FAIL vibe codegen\n");
        return 1;
    }

    /* Write and verify /home/user/figcraft-test.vibe and /home/user/figcraft-test.fig */
    if (!fc_verify_saved_file("/home/user/figcraft-test.vibe", fc_code_buf, vibe_len))
        return 1;
    if (!fc_verify_saved_file("/home/user/figcraft-test.fig", fc_fig_buf, fig_len))
        return 1;

    vibe_print("figcraft: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    const char *open_path = (const char *)0;
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            fc_print_help();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return fc_self_test();
        }
        if (argv[1][0] == '-') {
            fc_print_help();
            return 1;
        }
        open_path = argv[1];
    }

    if (ag_init() < 0) {
        vibe_print("figcraft: failed to initialize 640x360 canvas\n");
        return 1;
    }

    fc_load_dashboard(&fc_doc);
    fc_set_status("Select [V] | Move [M+WASD] | Size [+/-] | Grid [G] | Export [E]");
    if (open_path) {
        if (!fc_load_fig_from_path(open_path))
            fc_set_status("Could not open .fig file; loaded Dashboard mockup");
    }

    while (fc_running) {
        long k;
        while ((k = vibe_key()) > 0) {
            fc_handle_key((int)k);
            if (!fc_running) break;
        }
        if (!fc_running) break;

        int clicked = 0, mx = 0, my = 0;
        if (vibe_click() > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        if (fc_frame(clicked, mx, my)) {
            if (!fc_running) break;
            /* Re-render immediately so UI reflects click on this exact frame */
            fc_frame(0, 0, 0);
        }

        if (ag_present() < 0) break;
        vibe_sleep(16);
    }

    return 0;
}
