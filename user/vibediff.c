/* VibeDiff — Graphical Side-by-Side Diff Viewer & Unified Patch Studio
 * Native freestanding x86-64 ELF64 application (640x360) for VibeOS.
 * Powered by an exact LCS (Longest Common Subsequence) line-alignment engine
 * with up to 256 lines per file, inline character-level diff spans, Split &
 * Unified (-u) views, interactive diff minimap scrollbar, hunk navigation,
 * 3 built-in code/config presets or CLI file comparison, and real Unified
 * Patch (.patch) + 24-bit BMP capture export. Zero host libc. */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Constants & Studio Palette
 * ========================================================================= */

#define VD_MAX_LINES     256
#define VD_DP_STRIDE     (VD_MAX_LINES + 1)
#define VD_MAX_RAW       (VD_MAX_LINES * 2)
#define VD_MAX_ROWS      (VD_MAX_LINES * 2)
#define VD_MAX_HUNKS     VD_MAX_LINES
#define VD_MAX_UNI       1024
#define VD_CHAR_LCS_MAX  96
#define VD_LINE_HL_MAX   256
#define VD_UNI_CTX       3
#define VD_PATCH_CAP     65536u
#define VD_PRESET_COUNT  3

/* Layout geometry (640x360) */
#define VD_TOPBAR_H      24
#define VD_TOOLBAR_Y     26
#define VD_TOOLBAR_H     18
#define VD_HDR_Y         47
#define VD_HDR_H         16
#define VD_BODY_Y        64
#define VD_ROW_H         12
#define VD_VIS_ROWS      23   /* 23 * 12 = 276 px -> y = 64..339 */
#define VD_BODY_H        (VD_VIS_ROWS * VD_ROW_H)
#define VD_STATUS_Y      342

#define VD_LEFT_X        4
#define VD_PANE_W        306
#define VD_DIV_X         (VD_LEFT_X + VD_PANE_W)
#define VD_DIV_W         4
#define VD_RIGHT_X       (VD_DIV_X + VD_DIV_W)
#define VD_UNI_W         (VD_PANE_W * 2 + VD_DIV_W) /* 616 px */
#define VD_SCROLL_X      622
#define VD_SCROLL_W      14

#define VD_GUTTER_W      35   /* 3-digit line num + marker + separator */
#define VD_UNI_GUTTER_W  54   /* old num + new num + marker + separator */

/* Semantic diff palette (dark studio theme) */
#define VD_BG_EQ0        0x0d121cu
#define VD_BG_EQ1        0x101622u
#define VD_BG_HATCH      0x090c13u
#define VD_FG_HATCH      0x182233u
#define VD_FG_LINENO     0x5b6e8cu
#define VD_FG_CODE       0xd7e1f0u

/* Added (Emerald) */
#define VD_BG_ADD        0x102a20u
#define VD_BG_ADD_GUT    0x133829u
#define VD_FG_ADD        0xdcfce7u
#define VD_COL_ADD       0x4ade80u
#define VD_MAP_ADD       0x22c55eu

/* Deleted (Coral) */
#define VD_BG_DEL        0x2d141cu
#define VD_BG_DEL_GUT    0x3f1926u
#define VD_FG_DEL        0xffe4e6u
#define VD_COL_DEL       0xfb7185u
#define VD_MAP_DEL       0xf43f5eu

/* Modified (Amber + inline highlights) */
#define VD_BG_MOD        0x281e0fu
#define VD_BG_MOD_GUT    0x3a2b13u
#define VD_FG_MOD        0xfef3c7u
#define VD_COL_MOD       0xfbbf24u
#define VD_MAP_MOD       0xf59e0bu
#define VD_HL_MOD_L      0x6e2f1au
#define VD_HL_MOD_L_BAR  0xf97316u
#define VD_HL_MOD_R      0x594510u
#define VD_HL_MOD_R_BAR  0xfacc15u

/* Unified patch accents */
#define VD_BG_HUNK_HDR   0x13263du
#define VD_FG_HUNK_HDR   0x38bdf8u
#define VD_BG_FILE_HDR   0x162033u
#define VD_FG_FILE_HDR   0xe2e8f0u

enum {
    VIEW_SPLIT = 0,
    VIEW_UNIFIED = 1
};

enum {
    RAW_EQ = 0,
    RAW_DEL = 1,
    RAW_ADD = 2
};

enum {
    ROW_EQUAL = 0,
    ROW_ADDED = 1,
    ROW_DELETED = 2,
    ROW_MODIFIED = 3
};

enum {
    UNI_FILE_HDR = 0,
    UNI_HUNK_HDR = 1,
    UNI_CTX = 2,
    UNI_DEL = 3,
    UNI_ADD = 4
};

typedef struct {
    const char *text;
    int         len;
    vu_u32      hash;
} VdLine;

typedef struct {
    VdLine lines[VD_MAX_LINES];
    int    count;
    int    total_lines;
    int    truncated;
} VdDoc;

typedef struct {
    vu_u8  kind;
    vu_u16 idx_a;
    vu_u16 idx_b;
} VdRawOp;

typedef struct {
    vu_u8  kind;
    short  left_idx;    /* 0..na-1, or -1 */
    short  right_idx;   /* 0..nb-1, or -1 */
    short  hunk_id;     /* 0..hunk_count-1, or -1 for EQUAL */
    int    l_span_s;    /* inline diff span start on left */
    int    l_span_e;    /* inline diff span end on left */
    int    r_span_s;    /* inline diff span start on right */
    int    r_span_e;    /* inline diff span end on right */
} VdRow;

typedef struct {
    int row_start;
    int row_end;        /* exclusive */
    int a_start;
    int a_end;
    int b_start;
    int b_end;
} VdHunk;

typedef struct {
    vu_u8  kind;
    short  old_no;      /* 1-based, or 0 */
    short  new_no;      /* 1-based, or 0 */
    short  uhunk_id;    /* 0..uhunk_count-1, or -1 */
    int    patch_off;   /* byte offset in g_patch_buf (excluding prefix for ctx/add/del? no, full line) */
    int    patch_len;   /* byte length excluding '\n' */
} VdUniLine;

typedef struct {
    int uni_start;
    int uni_end;        /* exclusive */
} VdUniHunk;

typedef struct {
    const char *btn_label;
    const char *title;
    const char *name_a;
    const char *name_b;
    const char *text_a;
    const char *text_b;
} VdPreset;

/* =========================================================================
 * Built-In Realistic Code / Config Comparison Presets
 * ========================================================================= */

static const VdPreset VD_PRESETS[VD_PRESET_COUNT] = {
    {
        "1:Cfg",
        "Kernel Config v1 vs v2",
        "kernel-v1.cfg",
        "kernel-v2.cfg",
        "# VibeOS Kernel Configuration v1.0\n"
        "ARCH = i386_hybrid_x64\n"
        "OPT_LEVEL = -O2\n"
        "FB_WIDTH = 1024\n"
        "FB_HEIGHT = 768\n"
        "VBE_DOUBLE_BUF = 1\n"
        "\n"
        "[memory]\n"
        "KERNEL_HEAP_KB = 4096\n"
        "ELF64_ARENA_MB = 32\n"
        "STACK_CANARY = 1\n"
        "\n"
        "[scheduler]\n"
        "PIT_HZ = 100\n"
        "TASK_QUANTUM_MS = 20\n"
        "BUSY_WAIT_IDLE = 1\n"
        "RING3_PREEMPT = 1\n"
        "\n"
        "[compositor]\n"
        "GLASS_BLUR_PASSES = 1\n"
        "WINDOW_SHADOW = 0\n"
        "VSYNC_POLL_US = 800\n"
        "CURSOR_RATE_HZ = 60\n"
        "\n"
        "[audio]\n"
        "AUDIO_DRIVER = ac97\n"
        "MIXER_BUSES = 4\n"
        "SAMPLE_RATE = 44100\n"
        "DMA_RING_FRAMES = 512\n"
        "\n"
        "[storage]\n"
        "VIBEFS_CACHE_KB = 256\n"
        "APPFS_READAHEAD = 1\n"
        "\n"
        "[debug]\n"
        "SERIAL_BAUD = 115200\n"
        "VERBOSE_IRQ_LOG = 1\n"
        "PANIC_BACKTRACE = minimal\n",

        "# VibeOS Kernel Configuration v2.0\n"
        "ARCH = i386_hybrid_x64\n"
        "OPT_LEVEL = -O2\n"
        "FB_WIDTH = 1280\n"
        "FB_HEIGHT = 720\n"
        "VBE_DOUBLE_BUF = 1\n"
        "\n"
        "[memory]\n"
        "KERNEL_HEAP_KB = 8192\n"
        "ELF64_ARENA_MB = 64\n"
        "PAGE_GUARD_ENABLE = 1\n"
        "STACK_CANARY = 1\n"
        "\n"
        "[scheduler]\n"
        "PIT_HZ = 250\n"
        "TASK_QUANTUM_MS = 10\n"
        "RING3_PREEMPT = 1\n"
        "HLT_POWER_SAVE = 1\n"
        "\n"
        "[compositor]\n"
        "GLASS_BLUR_PASSES = 2\n"
        "WINDOW_SHADOW = 1\n"
        "GPU_ACCEL_VIRTIO = 1\n"
        "VSYNC_POLL_US = 400\n"
        "CURSOR_RATE_HZ = 60\n"
        "\n"
        "[audio]\n"
        "AUDIO_DRIVER = ac97\n"
        "MIXER_BUSES = 6\n"
        "SAMPLE_RATE = 48000\n"
        "DMA_RING_FRAMES = 1024\n"
        "\n"
        "[storage]\n"
        "VIBEFS_CACHE_KB = 512\n"
        "APPFS_READAHEAD = 1\n"
        "APPFS_VERIFY_CRC = 1\n"
        "\n"
        "[debug]\n"
        "SERIAL_BAUD = 115200\n"
        "PANIC_BACKTRACE = full_symbols\n"
    },
    {
        "2:Vibe",
        "Vibe 0.1 Refactor",
        "compositor_v0.c",
        "compositor_v1.c",
        "/* VibeOS 0.1 Glass Compositor */\n"
        "#include \"gfx.h\"\n"
        "\n"
        "static int g_dirty = 0;\n"
        "\n"
        "static unsigned blend_px(unsigned d, unsigned s, int a)\n"
        "{\n"
        "    int inv = 255 - a;\n"
        "    int r = (((s >> 16) & 255) * a + ((d >> 16) & 255) * inv) / 255;\n"
        "    int g = (((s >> 8) & 255) * a + ((d >> 8) & 255) * inv) / 255;\n"
        "    int b = ((s & 255) * a + (d & 255) * inv) / 255;\n"
        "    return (r << 16) | (g << 8) | b;\n"
        "}\n"
        "\n"
        "void wm_flush_legacy(void)\n"
        "{\n"
        "    k_memcpy(frontbuf, backbuf, screen_w * screen_h * 4);\n"
        "    g_dirty = 0;\n"
        "}\n"
        "\n"
        "void wm_blit_panel(int x, int y, int w, int h, unsigned rgb, int alpha)\n"
        "{\n"
        "    for (int j = 0; j < h; ++j) {\n"
        "        unsigned *row = backbuf + (y + j) * screen_w + x;\n"
        "        for (int i = 0; i < w; ++i) {\n"
        "            row[i] = blend_px(row[i], rgb, alpha);\n"
        "        }\n"
        "    }\n"
        "    g_dirty = 1;\n"
        "}\n"
        "\n"
        "void wm_present_frame(void)\n"
        "{\n"
        "    if (!g_dirty) return;\n"
        "    wm_flush_legacy();\n"
        "}\n",

        "/* VibeOS 0.1 Glass Compositor */\n"
        "#include \"gfx.h\"\n"
        "\n"
        "static int g_dirty = 0;\n"
        "static int g_dx0 = 0, g_dy0 = 0, g_dx1 = 0, g_dy1 = 0;\n"
        "\n"
        "static inline unsigned blend_px(unsigned d, unsigned s, int a)\n"
        "{\n"
        "    int inv = 255 - a;\n"
        "    int r = (((s >> 16) & 255) * a + ((d >> 16) & 255) * inv + 128) >> 8;\n"
        "    int g = (((s >> 8) & 255) * a + ((d >> 8) & 255) * inv + 128) >> 8;\n"
        "    int b = ((s & 255) * a + (d & 255) * inv + 128) >> 8;\n"
        "    return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;\n"
        "}\n"
        "\n"
        "static void wm_mark_dirty(int x0, int y0, int x1, int y1)\n"
        "{\n"
        "    if (!g_dirty) {\n"
        "        g_dx0 = x0; g_dy0 = y0; g_dx1 = x1; g_dy1 = y1;\n"
        "        g_dirty = 1;\n"
        "        return;\n"
        "    }\n"
        "    if (x0 < g_dx0) g_dx0 = x0;\n"
        "    if (y0 < g_dy0) g_dy0 = y0;\n"
        "    if (x1 > g_dx1) g_dx1 = x1;\n"
        "    if (y1 > g_dy1) g_dy1 = y1;\n"
        "}\n"
        "\n"
        "int wm_blit_clipped(int x, int y, int w, int h, unsigned rgb, int alpha)\n"
        "{\n"
        "    int x0 = x < 0 ? 0 : x;\n"
        "    int y0 = y < 0 ? 0 : y;\n"
        "    int x1 = x + w > screen_w ? screen_w : x + w;\n"
        "    int y1 = y + h > screen_h ? screen_h : y + h;\n"
        "    if (x0 >= x1 || y0 >= y1) return 0;\n"
        "    for (int j = y0; j < y1; ++j) {\n"
        "        unsigned *row = backbuf + j * screen_w;\n"
        "        for (int i = x0; i < x1; ++i) {\n"
        "            row[i] = blend_px(row[i], rgb, alpha);\n"
        "        }\n"
        "    }\n"
        "    wm_mark_dirty(x0, y0, x1, y1);\n"
        "    return 1;\n"
        "}\n"
        "\n"
        "void wm_present_frame(void)\n"
        "{\n"
        "    if (!g_dirty) return;\n"
        "    gpu_blit_rect(g_dx0, g_dy0, g_dx1 - g_dx0, g_dy1 - g_dy0);\n"
        "    g_dirty = 0;\n"
        "}\n"
    },
    {
        "3:Theme",
        "Theme Palette Diff",
        "glacier.theme",
        "synthwave.theme",
        "# VibeOS Desktop Theme Specification\n"
        "name        = \"Glacier\"\n"
        "slug        = \"glacier\"\n"
        "variant     = \"cool_dark\"\n"
        "schema_ver  = 2\n"
        "\n"
        "[surfaces]\n"
        "bg          = #0e1420\n"
        "panel       = #162032\n"
        "well        = #0a0f18\n"
        "border      = #2b3c58\n"
        "titlebar    = #142238\n"
        "frost_tint  = #1f3b5c\n"
        "\n"
        "[foreground]\n"
        "text        = #e8eef8\n"
        "muted       = #8aa0be\n"
        "accent      = #38bdf8\n"
        "accent2     = #60a5fa\n"
        "\n"
        "[semantic]\n"
        "ok          = #22c55e\n"
        "warn        = #f59e0b\n"
        "danger      = #ef4444\n"
        "selection   = #1d4ed8\n"
        "\n"
        "[terminal]\n"
        "term_bg     = #090e17\n"
        "editor_bg   = #0d1522\n"
        "keyword     = #38bdf8\n"
        "string      = #4ade80\n"
        "comment     = #64748b\n"
        "\n"
        "[chrome]\n"
        "wallpaper   = \"/share/wallpapers/glacier.vwp\"\n"
        "glass_alpha = 212\n"
        "blur_radius = 4\n"
        "ui_font     = \"Vibe Sans\"\n"
        "mono_font   = \"Vibe Mono\"\n",

        "# VibeOS Desktop Theme Specification\n"
        "name        = \"Synthwave\"\n"
        "slug        = \"synthwave\"\n"
        "variant     = \"neon_dark\"\n"
        "schema_ver  = 2\n"
        "\n"
        "[surfaces]\n"
        "bg          = #140c24\n"
        "panel       = #1f1338\n"
        "well        = #0d0818\n"
        "border      = #4c287a\n"
        "titlebar    = #241242\n"
        "neon_glow   = #a855f7\n"
        "\n"
        "[foreground]\n"
        "text        = #f8ecff\n"
        "muted       = #a88ec2\n"
        "accent      = #f472b6\n"
        "accent2     = #38bdf8\n"
        "\n"
        "[semantic]\n"
        "ok          = #34d399\n"
        "warn        = #fbbf24\n"
        "danger      = #fb7185\n"
        "selection   = #7e22ce\n"
        "\n"
        "[terminal]\n"
        "term_bg     = #10081e\n"
        "editor_bg   = #170d2b\n"
        "keyword     = #f472b6\n"
        "string      = #fde047\n"
        "comment     = #7c5ea6\n"
        "\n"
        "[chrome]\n"
        "wallpaper   = \"/share/wallpapers/synthwave.vwp\"\n"
        "glass_alpha = 224\n"
        "blur_radius = 6\n"
        "scanlines   = 1\n"
        "ui_font     = \"Vibe Retro\"\n"
        "mono_font   = \"Vibe Mono\"\n"
    }
};

/* =========================================================================
 * Dynamic Workspace & Application State
 * ========================================================================= */

static vu_u16    *g_dp        = (vu_u16 *)0;
static VdRawOp   *g_raw       = (VdRawOp *)0;
static VdRow     *g_rows      = (VdRow *)0;
static VdHunk    *g_hunks     = (VdHunk *)0;
static VdUniLine *g_uni       = (VdUniLine *)0;
static VdUniHunk *g_uhunks    = (VdUniHunk *)0;
static char      *g_patch_buf = (char *)0;
static vu_u8     *g_char_dp   = (vu_u8 *)0;

static VdDoc      g_doc_a;
static VdDoc      g_doc_b;

static int        g_raw_count   = 0;
static int        g_row_count   = 0;
static int        g_hunk_count  = 0;
static int        g_uni_count   = 0;
static int        g_uhunk_count = 0;
static int        g_patch_len   = 0;
static int        g_patch_trunc = 0;

static int        g_lcs_len      = 0;
static int        g_cnt_equal    = 0;
static int        g_cnt_added    = 0;
static int        g_cnt_deleted  = 0;
static int        g_cnt_modified = 0;

/* CLI comparison buffers (if user passes vibediff <fileA> <fileB>) */
static int        g_has_cli     = 0;
static char       g_cli_path_a[VIBE_PATH_MAX];
static char       g_cli_path_b[VIBE_PATH_MAX];
static char      *g_cli_buf_a   = (char *)0;
static unsigned long g_cli_len_a = 0;
static char      *g_cli_buf_b   = (char *)0;
static unsigned long g_cli_len_b = 0;

/* Active labels & UI view state */
static int        g_preset_idx  = 0; /* 0..2 presets, 3 = CLI */
static int        g_view_mode   = VIEW_SPLIT;
static int        g_scroll      = 0;
static int        g_hscroll     = 0;
static int        g_cur_hunk    = 0; /* active hunk index in Split view */
static int        g_cur_uhunk   = 0; /* active hunk index in Unified view */
static int        g_sel_row     = -1;

static char       g_title[64];
static char       g_name_a[128];
static char       g_name_b[128];
static char       g_status[128];
static char       g_toast[40];
static unsigned   g_toast_until = 0;

/* =========================================================================
 * Bounded String Builder & Hashing Helpers
 * ========================================================================= */

static void sb_ch(char *dst, int *pos, int cap, char c) {
    if (*pos + 1 < cap) {
        dst[(*pos)++] = c;
        dst[*pos] = 0;
    }
}

static void sb_str(char *dst, int *pos, int cap, const char *s) {
    if (!s) return;
    while (*s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
    if (cap > 0) dst[*pos] = 0;
}

static void sb_int(char *dst, int *pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_str(dst, pos, cap, tmp);
}

static const char *vd_basename(const char *path) {
    if (!path) return "";
    const char *last = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/') last = p + 1;
    }
    return *last ? last : path;
}

static void vd_set_status(const char *msg) {
    ag_scpy(g_status, msg, (int)sizeof(g_status));
}

static void vd_set_toast(const char *msg, unsigned now_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_until = now_ms + 2400u;
}

static vu_u32 vd_hash_line(const char *s, int len) {
    vu_u32 h = 2166136261u;
    for (int i = 0; i < len; ++i) {
        h ^= (vu_u8)s[i];
        h *= 16777619u;
    }
    return h;
}

static int vd_line_eq(const VdLine *a, const VdLine *b) {
    if (a->len != b->len || a->hash != b->hash) return 0;
    if (a->len == 0) return 1;
    return vu_memcmp(a->text, b->text, (unsigned long)a->len) == 0;
}

/* =========================================================================
 * Dynamic Memory Allocation
 * ========================================================================= */

static int vd_alloc_workspace(void) {
    if (!g_dp) {
        g_dp = (vu_u16 *)vibe_alloc((unsigned)(VD_DP_STRIDE * VD_DP_STRIDE * (int)sizeof(vu_u16)));
        if (!g_dp) return -VIBE_ENOMEM;
    }
    if (!g_raw) {
        g_raw = (VdRawOp *)vibe_alloc((unsigned)(VD_MAX_RAW * (int)sizeof(VdRawOp)));
        if (!g_raw) return -VIBE_ENOMEM;
    }
    if (!g_rows) {
        g_rows = (VdRow *)vibe_alloc((unsigned)(VD_MAX_ROWS * (int)sizeof(VdRow)));
        if (!g_rows) return -VIBE_ENOMEM;
    }
    if (!g_hunks) {
        g_hunks = (VdHunk *)vibe_alloc((unsigned)(VD_MAX_HUNKS * (int)sizeof(VdHunk)));
        if (!g_hunks) return -VIBE_ENOMEM;
    }
    if (!g_uni) {
        g_uni = (VdUniLine *)vibe_alloc((unsigned)(VD_MAX_UNI * (int)sizeof(VdUniLine)));
        if (!g_uni) return -VIBE_ENOMEM;
    }
    if (!g_uhunks) {
        g_uhunks = (VdUniHunk *)vibe_alloc((unsigned)(VD_MAX_HUNKS * (int)sizeof(VdUniHunk)));
        if (!g_uhunks) return -VIBE_ENOMEM;
    }
    if (!g_patch_buf) {
        g_patch_buf = (char *)vibe_alloc(VD_PATCH_CAP);
        if (!g_patch_buf) return -VIBE_ENOMEM;
    }
    if (!g_char_dp) {
        g_char_dp = (vu_u8 *)vibe_alloc((unsigned)((VD_CHAR_LCS_MAX + 1) * (VD_CHAR_LCS_MAX + 1)));
        if (!g_char_dp) return -VIBE_ENOMEM;
    }
    return 0;
}

/* =========================================================================
 * Line Splitter & Exact LCS Line-Alignment Engine
 * ========================================================================= */

static void vd_split_lines(const char *buf, unsigned long len, VdDoc *doc) {
    vu_memset(doc, 0, sizeof(*doc));
    if (!buf || len == 0) return;
    unsigned long p = 0;
    while (p < len) {
        unsigned long e = p;
        while (e < len && buf[e] != '\n') ++e;
        unsigned long llen = e - p;
        if (llen > 0 && buf[p + llen - 1] == '\r') --llen;
        if (doc->count < VD_MAX_LINES) {
            VdLine *ln = &doc->lines[doc->count++];
            ln->text = buf + p;
            ln->len = (int)llen;
            ln->hash = vd_hash_line(ln->text, ln->len);
        } else {
            doc->truncated = 1;
        }
        doc->total_lines++;
        p = (e < len) ? (e + 1) : len;
    }
}

static void vd_compute_inline_span(const VdLine *la, const VdLine *lb, VdRow *row) {
    int pfx = 0;
    while (pfx < la->len && pfx < lb->len && la->text[pfx] == lb->text[pfx]) {
        ++pfx;
    }
    int sfx = 0;
    while (sfx < (la->len - pfx) && sfx < (lb->len - pfx) &&
           la->text[la->len - 1 - sfx] == lb->text[lb->len - 1 - sfx]) {
        ++sfx;
    }
    row->l_span_s = pfx;
    row->l_span_e = la->len - sfx;
    row->r_span_s = pfx;
    row->r_span_e = lb->len - sfx;
}

static int vd_patch_append_line(vu_u8 kind, int old_no, int new_no, int uhunk_id,
                                char prefix, const char *text, int len) {
    int start = g_patch_len;
    int cap = (int)VD_PATCH_CAP;
    if (prefix != 0) {
        if (g_patch_len + 1 < cap) g_patch_buf[g_patch_len++] = prefix;
        else g_patch_trunc = 1;
    }
    for (int i = 0; i < len; ++i) {
        if (g_patch_len + 1 < cap) g_patch_buf[g_patch_len++] = text[i];
        else { g_patch_trunc = 1; break; }
    }
    int line_len = g_patch_len - start;
    if (g_patch_len + 1 < cap) g_patch_buf[g_patch_len++] = '\n';
    else g_patch_trunc = 1;
    if (g_patch_len < cap) g_patch_buf[g_patch_len] = 0;
    else g_patch_buf[cap - 1] = 0;

    if (g_uni_count < VD_MAX_UNI) {
        VdUniLine *u = &g_uni[g_uni_count++];
        u->kind = kind;
        u->old_no = (short)old_no;
        u->new_no = (short)new_no;
        u->uhunk_id = (short)uhunk_id;
        u->patch_off = start;
        u->patch_len = line_len;
        return g_uni_count - 1;
    }
    return -1;
}

static void vd_build_unified_patch(void) {
    g_uni_count = 0;
    g_uhunk_count = 0;
    g_patch_len = 0;
    g_patch_trunc = 0;
    g_patch_buf[0] = 0;

    /* Standard unified diff file headers */
    char hdr[160];
    int hp = 0;
    sb_str(hdr, &hp, (int)sizeof(hdr), "--- ");
    sb_str(hdr, &hp, (int)sizeof(hdr), g_name_a[0] ? g_name_a : "a");
    vd_patch_append_line(UNI_FILE_HDR, 0, 0, -1, 0, hdr, hp);

    hp = 0;
    sb_str(hdr, &hp, (int)sizeof(hdr), "+++ ");
    sb_str(hdr, &hp, (int)sizeof(hdr), g_name_b[0] ? g_name_b : "b");
    vd_patch_append_line(UNI_FILE_HDR, 0, 0, -1, 0, hdr, hp);

    int h = 0;
    while (h < g_hunk_count) {
        /* Merge adjacent change blocks when separated by <= 2*VD_UNI_CTX equal lines */
        int first = h;
        int last = h;
        while (last + 1 < g_hunk_count) {
            int gap = g_hunks[last + 1].a_start - g_hunks[last].a_end;
            if (gap <= VD_UNI_CTX * 2) ++last;
            else break;
        }

        int ctx_a0 = ag_max(0, g_hunks[first].a_start - VD_UNI_CTX);
        int ctx_b0 = ag_max(0, g_hunks[first].b_start - VD_UNI_CTX);
        int ctx_a1 = ag_min(g_doc_a.count, g_hunks[last].a_end + VD_UNI_CTX);
        int ctx_b1 = ag_min(g_doc_b.count, g_hunks[last].b_end + VD_UNI_CTX);

        int a_cnt = ctx_a1 - ctx_a0;
        int b_cnt = ctx_b1 - ctx_b0;
        int a_hdr = (a_cnt == 0) ? ctx_a0 : (ctx_a0 + 1);
        int b_hdr = (b_cnt == 0) ? ctx_b0 : (ctx_b0 + 1);

        int uid = g_uhunk_count;
        int u_start = g_uni_count;

        /* @@ -a_hdr,a_cnt +b_hdr,b_cnt @@ */
        hp = 0;
        sb_str(hdr, &hp, (int)sizeof(hdr), "@@ -");
        sb_int(hdr, &hp, (int)sizeof(hdr), a_hdr);
        sb_ch(hdr, &hp, (int)sizeof(hdr), ',');
        sb_int(hdr, &hp, (int)sizeof(hdr), a_cnt);
        sb_str(hdr, &hp, (int)sizeof(hdr), " +");
        sb_int(hdr, &hp, (int)sizeof(hdr), b_hdr);
        sb_ch(hdr, &hp, (int)sizeof(hdr), ',');
        sb_int(hdr, &hp, (int)sizeof(hdr), b_cnt);
        sb_str(hdr, &hp, (int)sizeof(hdr), " @@");
        vd_patch_append_line(UNI_HUNK_HDR, 0, 0, uid, 0, hdr, hp);

        /* Leading context lines */
        int cur_a = ctx_a0;
        int cur_b = ctx_b0;
        while (cur_a < g_hunks[first].a_start && cur_b < g_hunks[first].b_start) {
            const VdLine *ln = &g_doc_a.lines[cur_a];
            vd_patch_append_line(UNI_CTX, cur_a + 1, cur_b + 1, uid, ' ', ln->text, ln->len);
            ++cur_a;
            ++cur_b;
        }

        /* Blocks and inter-block context */
        for (int m = first; m <= last; ++m) {
            while (cur_a < g_hunks[m].a_start && cur_b < g_hunks[m].b_start) {
                const VdLine *ln = &g_doc_a.lines[cur_a];
                vd_patch_append_line(UNI_CTX, cur_a + 1, cur_b + 1, uid, ' ', ln->text, ln->len);
                ++cur_a;
                ++cur_b;
            }
            for (int ia = g_hunks[m].a_start; ia < g_hunks[m].a_end; ++ia) {
                const VdLine *ln = &g_doc_a.lines[ia];
                vd_patch_append_line(UNI_DEL, ia + 1, 0, uid, '-', ln->text, ln->len);
            }
            for (int ib = g_hunks[m].b_start; ib < g_hunks[m].b_end; ++ib) {
                const VdLine *ln = &g_doc_b.lines[ib];
                vd_patch_append_line(UNI_ADD, 0, ib + 1, uid, '+', ln->text, ln->len);
            }
            cur_a = g_hunks[m].a_end;
            cur_b = g_hunks[m].b_end;
        }

        /* Trailing context lines */
        while (cur_a < ctx_a1 && cur_b < ctx_b1) {
            const VdLine *ln = &g_doc_a.lines[cur_a];
            vd_patch_append_line(UNI_CTX, cur_a + 1, cur_b + 1, uid, ' ', ln->text, ln->len);
            ++cur_a;
            ++cur_b;
        }

        if (g_uhunk_count < VD_MAX_HUNKS) {
            g_uhunks[g_uhunk_count].uni_start = u_start;
            g_uhunks[g_uhunk_count].uni_end = g_uni_count;
            g_uhunk_count++;
        }

        h = last + 1;
    }
}

static void vd_compute_diff(void) {
    int na = g_doc_a.count;
    int nb = g_doc_b.count;
    int stride = nb + 1;

    /* 1. Suffix LCS DP table: dp[i * stride + j] = LCS(A[i..na-1], B[j..nb-1]) */
    for (int j = 0; j <= nb; ++j) g_dp[na * stride + j] = 0;
    for (int i = 0; i <= na; ++i) g_dp[i * stride + nb] = 0;

    for (int i = na - 1; i >= 0; --i) {
        const VdLine *la = &g_doc_a.lines[i];
        vu_u16 *row_cur = g_dp + i * stride;
        const vu_u16 *row_nxt = g_dp + (i + 1) * stride;
        for (int j = nb - 1; j >= 0; --j) {
            if (vd_line_eq(la, &g_doc_b.lines[j])) {
                row_cur[j] = (vu_u16)(row_nxt[j + 1] + 1u);
            } else {
                vu_u16 down = row_nxt[j];
                vu_u16 right = row_cur[j + 1];
                row_cur[j] = down >= right ? down : right;
            }
        }
    }

    g_lcs_len = (int)g_dp[0];

    /* 2. Forward traceback into raw edit script */
    g_raw_count = 0;
    int i = 0, j = 0;
    while (i < na || j < nb) {
        if (i < na && j < nb && vd_line_eq(&g_doc_a.lines[i], &g_doc_b.lines[j])) {
            VdRawOp *op = &g_raw[g_raw_count++];
            op->kind = RAW_EQ;
            op->idx_a = (vu_u16)i;
            op->idx_b = (vu_u16)j;
            ++i;
            ++j;
        } else if (i < na &&
                   (j == nb || g_dp[(i + 1) * stride + j] >= g_dp[i * stride + (j + 1)])) {
            VdRawOp *op = &g_raw[g_raw_count++];
            op->kind = RAW_DEL;
            op->idx_a = (vu_u16)i;
            op->idx_b = 0;
            ++i;
        } else {
            VdRawOp *op = &g_raw[g_raw_count++];
            op->kind = RAW_ADD;
            op->idx_a = 0;
            op->idx_b = (vu_u16)j;
            ++j;
        }
    }

    /* 3. Pair contiguous non-equal runs into Side-by-Side rows & Hunks */
    g_row_count = 0;
    g_hunk_count = 0;
    g_cnt_equal = 0;
    g_cnt_added = 0;
    g_cnt_deleted = 0;
    g_cnt_modified = 0;

    int r = 0;
    int cur_a = 0, cur_b = 0;
    while (r < g_raw_count) {
        if (g_raw[r].kind == RAW_EQ) {
            VdRow *row = &g_rows[g_row_count++];
            vu_memset(row, 0, sizeof(*row));
            row->kind = ROW_EQUAL;
            row->left_idx = (short)g_raw[r].idx_a;
            row->right_idx = (short)g_raw[r].idx_b;
            row->hunk_id = -1;
            g_cnt_equal++;
            cur_a = (int)g_raw[r].idx_a + 1;
            cur_b = (int)g_raw[r].idx_b + 1;
            ++r;
        } else {
            int del_start = cur_a, del_cnt = 0;
            int add_start = cur_b, add_cnt = 0;
            while (r < g_raw_count && g_raw[r].kind != RAW_EQ) {
                if (g_raw[r].kind == RAW_DEL) {
                    if (del_cnt == 0) del_start = (int)g_raw[r].idx_a;
                    del_cnt++;
                    cur_a = (int)g_raw[r].idx_a + 1;
                } else {
                    if (add_cnt == 0) add_start = (int)g_raw[r].idx_b;
                    add_cnt++;
                    cur_b = (int)g_raw[r].idx_b + 1;
                }
                ++r;
            }

            int hid = (g_hunk_count < VD_MAX_HUNKS) ? g_hunk_count : -1;
            int row_start = g_row_count;
            int pairs = ag_min(del_cnt, add_cnt);

            for (int k = 0; k < pairs; ++k) {
                VdRow *row = &g_rows[g_row_count++];
                vu_memset(row, 0, sizeof(*row));
                row->kind = ROW_MODIFIED;
                row->left_idx = (short)(del_start + k);
                row->right_idx = (short)(add_start + k);
                row->hunk_id = (short)hid;
                vd_compute_inline_span(&g_doc_a.lines[row->left_idx],
                                       &g_doc_b.lines[row->right_idx], row);
                g_cnt_modified++;
            }
            for (int k = pairs; k < del_cnt; ++k) {
                VdRow *row = &g_rows[g_row_count++];
                vu_memset(row, 0, sizeof(*row));
                row->kind = ROW_DELETED;
                row->left_idx = (short)(del_start + k);
                row->right_idx = -1;
                row->hunk_id = (short)hid;
                g_cnt_deleted++;
            }
            for (int k = pairs; k < add_cnt; ++k) {
                VdRow *row = &g_rows[g_row_count++];
                vu_memset(row, 0, sizeof(*row));
                row->kind = ROW_ADDED;
                row->left_idx = -1;
                row->right_idx = (short)(add_start + k);
                row->hunk_id = (short)hid;
                g_cnt_added++;
            }

            if (g_hunk_count < VD_MAX_HUNKS) {
                VdHunk *hk = &g_hunks[g_hunk_count++];
                hk->row_start = row_start;
                hk->row_end = g_row_count;
                hk->a_start = del_start;
                hk->a_end = del_start + del_cnt;
                hk->b_start = add_start;
                hk->b_end = add_start + add_cnt;
            }
        }
    }

    /* 4. Build standard unified patch (-u) buffer & view lines */
    vd_build_unified_patch();

    g_scroll = 0;
    g_hscroll = 0;
    g_cur_hunk = 0;
    g_cur_uhunk = 0;
    g_sel_row = -1;
}

/* =========================================================================
 * Inline Character-Level Diff Highlighter (for visible MODIFIED rows)
 * ========================================================================= */

static void vd_compute_char_hl(const VdLine *la, const VdLine *lb, const VdRow *row,
                               vu_u8 *hl_a, vu_u8 *hl_b,
                               int *caret_a, int *caret_b) {
    int len_a = ag_min(la->len, VD_LINE_HL_MAX);
    int len_b = ag_min(lb->len, VD_LINE_HL_MAX);
    vu_memset(hl_a, 0, (unsigned long)len_a);
    vu_memset(hl_b, 0, (unsigned long)len_b);
    *caret_a = -1;
    *caret_b = -1;

    int ls = ag_clamp((int)row->l_span_s, 0, len_a);
    int le = ag_clamp((int)row->l_span_e, ls, len_a);
    int rs = ag_clamp((int)row->r_span_s, 0, len_b);
    int re = ag_clamp((int)row->r_span_e, rs, len_b);

    int ma = le - ls;
    int mb = re - rs;

    if (ma <= 0 && mb <= 0) return;

    if (ma == 0) {
        for (int k = rs; k < re; ++k) hl_b[k] = 1;
        *caret_a = ls;
        return;
    }
    if (mb == 0) {
        for (int k = ls; k < le; ++k) hl_a[k] = 1;
        *caret_b = rs;
        return;
    }

    /* Default: mark full changed inner spans */
    for (int k = ls; k < le; ++k) hl_a[k] = 1;
    for (int k = rs; k < re; ++k) hl_b[k] = 1;

    /* Refine with exact character-level LCS when within bounded span */
    if (ma <= VD_CHAR_LCS_MAX && mb <= VD_CHAR_LCS_MAX && g_char_dp) {
        const char *sa = la->text + ls;
        const char *sb = lb->text + rs;
        int stride = mb + 1;

        for (int j = 0; j <= mb; ++j) g_char_dp[ma * stride + j] = 0;
        for (int i = 0; i <= ma; ++i) g_char_dp[i * stride + mb] = 0;

        for (int i = ma - 1; i >= 0; --i) {
            vu_u8 *rc = g_char_dp + i * stride;
            const vu_u8 *rn = g_char_dp + (i + 1) * stride;
            for (int j = mb - 1; j >= 0; --j) {
                if (sa[i] == sb[j]) {
                    rc[j] = (vu_u8)(rn[j + 1] + 1u);
                } else {
                    vu_u8 d = rn[j];
                    vu_u8 r = rc[j + 1];
                    rc[j] = d >= r ? d : r;
                }
            }
        }

        /* Unhighlight contiguous matched runs of length >= 2 to avoid 1-char noise */
        int ia = 0, ib = 0;
        int run_len = 0, run_a = 0, run_b = 0;
        while (ia < ma && ib < mb) {
            if (sa[ia] == sb[ib]) {
                if (run_len == 0) { run_a = ia; run_b = ib; }
                run_len++;
                ++ia;
                ++ib;
            } else {
                if (run_len >= 2) {
                    for (int k = 0; k < run_len; ++k) {
                        hl_a[ls + run_a + k] = 0;
                        hl_b[rs + run_b + k] = 0;
                    }
                }
                run_len = 0;
                if (g_char_dp[(ia + 1) * stride + ib] >= g_char_dp[ia * stride + (ib + 1)]) {
                    ++ia;
                } else {
                    ++ib;
                }
            }
        }
        if (run_len >= 2) {
            for (int k = 0; k < run_len; ++k) {
                hl_a[ls + run_a + k] = 0;
                hl_b[rs + run_b + k] = 0;
            }
        }
    }
}

/* =========================================================================
 * Preset & CLI Document Loading
 * ========================================================================= */

static void vd_load_comparison(int preset_idx) {
    if (preset_idx == VD_PRESET_COUNT && g_has_cli) {
        g_preset_idx = VD_PRESET_COUNT;
        int tp = 0;
        sb_str(g_title, &tp, (int)sizeof(g_title), vd_basename(g_cli_path_a));
        sb_str(g_title, &tp, (int)sizeof(g_title), " vs ");
        sb_str(g_title, &tp, (int)sizeof(g_title), vd_basename(g_cli_path_b));
        ag_scpy(g_name_a, g_cli_path_a, (int)sizeof(g_name_a));
        ag_scpy(g_name_b, g_cli_path_b, (int)sizeof(g_name_b));
        vd_split_lines(g_cli_buf_a, g_cli_len_a, &g_doc_a);
        vd_split_lines(g_cli_buf_b, g_cli_len_b, &g_doc_b);
    } else {
        if (preset_idx < 0 || preset_idx >= VD_PRESET_COUNT) preset_idx = 0;
        g_preset_idx = preset_idx;
        const VdPreset *pr = &VD_PRESETS[preset_idx];
        ag_scpy(g_title, pr->title, (int)sizeof(g_title));
        ag_scpy(g_name_a, pr->name_a, (int)sizeof(g_name_a));
        ag_scpy(g_name_b, pr->name_b, (int)sizeof(g_name_b));
        vd_split_lines(pr->text_a, vu_strlen(pr->text_a), &g_doc_a);
        vd_split_lines(pr->text_b, vu_strlen(pr->text_b), &g_doc_b);
    }

    vd_compute_diff();

    char msg[128];
    int mp = 0;
    sb_str(msg, &mp, (int)sizeof(msg), "Loaded ");
    sb_str(msg, &mp, (int)sizeof(msg), g_title);
    if (g_doc_a.truncated || g_doc_b.truncated) {
        sb_str(msg, &mp, (int)sizeof(msg), " (capped at 256 lines)");
    } else {
        sb_str(msg, &mp, (int)sizeof(msg), "  |  Tab/u:View  n/p:Hunk  e:Patch  b:BMP");
    }
    vd_set_status(msg);
}

/* =========================================================================
 * Scrolling & Hunk Navigation Helpers
 * ========================================================================= */

static int vd_active_total_rows(void) {
    return (g_view_mode == VIEW_SPLIT) ? g_row_count : g_uni_count;
}

static int vd_max_scroll(void) {
    int total = vd_active_total_rows();
    return total > VD_VIS_ROWS ? (total - VD_VIS_ROWS) : 0;
}

static void vd_clamp_scroll(void) {
    int ms = vd_max_scroll();
    g_scroll = ag_clamp(g_scroll, 0, ms);
    if (g_hscroll < 0) g_hscroll = 0;
    if (g_hscroll > 180) g_hscroll = 180;
}

static void vd_jump_hunk(int delta) {
    if (g_view_mode == VIEW_SPLIT) {
        if (g_hunk_count <= 0) {
            vd_set_status("No differences (files are identical)");
            return;
        }
        if (delta > 0) {
            if (g_sel_row < 0 && g_hunks[0].row_start >= g_scroll + VD_VIS_ROWS)
                g_cur_hunk = 0;
            else
                g_cur_hunk = (g_cur_hunk + 1) % g_hunk_count;
        } else if (delta < 0) {
            g_cur_hunk = (g_cur_hunk + g_hunk_count - 1) % g_hunk_count;
        } else {
            g_cur_hunk = ag_clamp(g_cur_hunk, 0, g_hunk_count - 1);
        }

        int target = g_hunks[g_cur_hunk].row_start;
        g_sel_row = target;
        g_scroll = ag_max(0, target - 2);
        vd_clamp_scroll();

        char msg[96];
        int mp = 0;
        sb_str(msg, &mp, (int)sizeof(msg), "Hunk ");
        sb_int(msg, &mp, (int)sizeof(msg), g_cur_hunk + 1);
        sb_ch(msg, &mp, (int)sizeof(msg), '/');
        sb_int(msg, &mp, (int)sizeof(msg), g_hunk_count);
        sb_str(msg, &mp, (int)sizeof(msg), "  (row ");
        sb_int(msg, &mp, (int)sizeof(msg), target + 1);
        sb_str(msg, &mp, (int)sizeof(msg), ", A:");
        sb_int(msg, &mp, (int)sizeof(msg), g_hunks[g_cur_hunk].a_start + 1);
        sb_str(msg, &mp, (int)sizeof(msg), " B:");
        sb_int(msg, &mp, (int)sizeof(msg), g_hunks[g_cur_hunk].b_start + 1);
        sb_ch(msg, &mp, (int)sizeof(msg), ')');
        vd_set_status(msg);
    } else {
        if (g_uhunk_count <= 0) {
            vd_set_status("No unified hunks (files are identical)");
            return;
        }
        if (delta > 0) {
            if (g_sel_row < 0 && g_uhunks[0].uni_start >= g_scroll + VD_VIS_ROWS)
                g_cur_uhunk = 0;
            else
                g_cur_uhunk = (g_cur_uhunk + 1) % g_uhunk_count;
        } else if (delta < 0) {
            g_cur_uhunk = (g_cur_uhunk + g_uhunk_count - 1) % g_uhunk_count;
        } else {
            g_cur_uhunk = ag_clamp(g_cur_uhunk, 0, g_uhunk_count - 1);
        }

        int target = g_uhunks[g_cur_uhunk].uni_start;
        g_sel_row = target;
        g_scroll = ag_max(0, target - 1);
        vd_clamp_scroll();

        char msg[96];
        int mp = 0;
        sb_str(msg, &mp, (int)sizeof(msg), "Unified hunk ");
        sb_int(msg, &mp, (int)sizeof(msg), g_cur_uhunk + 1);
        sb_ch(msg, &mp, (int)sizeof(msg), '/');
        sb_int(msg, &mp, (int)sizeof(msg), g_uhunk_count);
        sb_str(msg, &mp, (int)sizeof(msg), "  (patch line ");
        sb_int(msg, &mp, (int)sizeof(msg), target + 1);
        sb_ch(msg, &mp, (int)sizeof(msg), ')');
        vd_set_status(msg);
    }
}

static void vd_set_view_mode(int mode) {
    if (mode == g_view_mode) return;
    g_view_mode = mode;
    g_scroll = 0;
    g_hscroll = 0;
    g_sel_row = -1;
    vd_clamp_scroll();
    vd_set_status(mode == VIEW_SPLIT
        ? "View: Side-by-Side Split  (n/p:Hunk  w/s:Scroll  a/d:Pan)"
        : "View: Unified Patch (-u)  (n/p:Hunk  w/s:Scroll  e:Export)");
}

/* =========================================================================
 * Export Helpers: Unified Patch (.patch) & 24-bit BMP (.bmp)
 * ========================================================================= */

static long vd_save_patch_path(const char *path) {
    if (!g_patch_buf || g_patch_len <= 0) return -VIBE_EINVAL;
    unsigned bytes = (unsigned)g_patch_len;
    if (bytes > VIBE_IO_MAX) bytes = VIBE_IO_MAX;
    return vibe_save_file(path, g_patch_buf, bytes);
}

static void vd_export_patch_interactive(unsigned now_ms) {
    char path[64];
    ag_scpy(path, "/home/user/changes.patch", (int)sizeof(path));
    long rc = vd_save_patch_path(path);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            int pp = 0;
            sb_str(path, &pp, (int)sizeof(path), "/home/user/changes-");
            sb_int(path, &pp, (int)sizeof(path), n);
            sb_str(path, &pp, (int)sizeof(path), ".patch");
            rc = vd_save_patch_path(path);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    char msg[128];
    int mp = 0;
    if (rc >= 0) {
        sb_str(msg, &mp, (int)sizeof(msg), "Exported patch: ");
        sb_str(msg, &mp, (int)sizeof(msg), path);
        sb_str(msg, &mp, (int)sizeof(msg), " (");
        sb_int(msg, &mp, (int)sizeof(msg), rc);
        sb_str(msg, &mp, (int)sizeof(msg), " B)");
        vd_set_status(msg);
        vd_set_toast("PATCH SAVED", now_ms);
    } else {
        sb_str(msg, &mp, (int)sizeof(msg), "Patch export failed (err ");
        sb_int(msg, &mp, (int)sizeof(msg), rc);
        sb_ch(msg, &mp, (int)sizeof(msg), ')');
        vd_set_status(msg);
        vd_set_toast("PATCH ERR", now_ms);
    }
}

static void vd_export_bmp_interactive(unsigned now_ms) {
    char path[64];
    ag_scpy(path, "/home/user/vibediff.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            int pp = 0;
            sb_str(path, &pp, (int)sizeof(path), "/home/user/vibediff-");
            sb_int(path, &pp, (int)sizeof(path), n);
            sb_str(path, &pp, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    char msg[128];
    int mp = 0;
    if (rc >= 54) {
        sb_str(msg, &mp, (int)sizeof(msg), "Saved BMP: ");
        sb_str(msg, &mp, (int)sizeof(msg), path);
        sb_str(msg, &mp, (int)sizeof(msg), " (");
        sb_int(msg, &mp, (int)sizeof(msg), rc);
        sb_str(msg, &mp, (int)sizeof(msg), " B)");
        vd_set_status(msg);
        vd_set_toast("BMP SAVED", now_ms);
    } else {
        sb_str(msg, &mp, (int)sizeof(msg), "BMP export failed (err ");
        sb_int(msg, &mp, (int)sizeof(msg), rc);
        sb_ch(msg, &mp, (int)sizeof(msg), ')');
        vd_set_status(msg);
        vd_set_toast("BMP ERR", now_ms);
    }
}

/* =========================================================================
 * Rendering Helpers
 * ========================================================================= */

static void vd_draw_hatch(int x, int y, int w, int h) {
    ag_rect(x, y, w, h, VD_BG_HATCH);
    for (int j = 0; j < h; ++j) {
        int py = y + j;
        if ((unsigned)py >= (unsigned)AG_H) continue;
        unsigned *row = ag_fb + py * AG_W;
        for (int i = 0; i < w; ++i) {
            if (((i + j) & 7) == 0) {
                int px = x + i;
                if ((unsigned)px < (unsigned)AG_W) row[px] = VD_FG_HATCH;
            }
        }
    }
}

static void vd_draw_lineno(int x, int y, int num, unsigned fg) {
    if (num <= 0) return;
    char buf[8];
    int n = ag_int_str(buf, num);
    int tx = x + (3 - n) * 6;
    if (tx < x) tx = x;
    ag_text(tx, y, buf, fg);
}

static void vd_draw_code_line(int x, int y, int max_w, const char *text, int len,
                              unsigned fg, const vu_u8 *hl, unsigned hl_bg,
                              unsigned hl_bar, int caret_idx) {
    if (!text || max_w < 6) return;
    int max_cols = max_w / 6;
    int col = 0;

    for (int i = 0; i < len; ++i) {
        char ch = text[i];
        int is_hl = (hl && i < VD_LINE_HL_MAX && hl[i] != 0);

        if (caret_idx == i) {
            int vis_c = col - g_hscroll;
            if (vis_c >= 0 && vis_c < max_cols) {
                ag_rect(x + vis_c * 6, y - 1, 2, 10, hl_bar);
            }
        }

        if (ch == '\t') {
            int spaces = 4 - (col & 3);
            for (int s = 0; s < spaces; ++s) {
                int vis_c = col - g_hscroll;
                if (vis_c >= 0 && vis_c < max_cols && is_hl) {
                    ag_rect(x + vis_c * 6, y - 2, 6, 11, hl_bg);
                    ag_rect(x + vis_c * 6, y + 8, 6, 1, hl_bar);
                }
                col++;
            }
            continue;
        }

        int vis_c = col - g_hscroll;
        if (vis_c >= max_cols) break;
        if (vis_c >= 0) {
            int px = x + vis_c * 6;
            unsigned draw_fg = fg;
            if (is_hl) {
                ag_rect(px, y - 2, 6, 11, hl_bg);
                ag_rect(px, y + 8, 6, 1, hl_bar);
                draw_fg = 0xffffffu;
            }
            if ((unsigned char)ch >= 32 && (unsigned char)ch <= 126) {
                ag_char(px, y, ch, draw_fg, 1);
            } else {
                ag_char(px, y, '.', AG_MUTED, 1);
            }
        }
        col++;
    }

    if (caret_idx == len) {
        int vis_c = col - g_hscroll;
        if (vis_c >= 0 && vis_c < max_cols) {
            ag_rect(x + vis_c * 6, y - 1, 2, 10, hl_bar);
        }
    }
}

/* =========================================================================
 * Studio Chrome: Top Bar with Live Summary Pill & Toolbar
 * ========================================================================= */

static void vd_draw_topbar(unsigned now_ms) {
    ag_grad_h(0, 0, AG_W, VD_TOPBAR_H, 0x151c2au, 0x1f2a44u);
    ag_rect(0, VD_TOPBAR_H - 1, AG_W, 1, AG_BORDER);

    /* App badge & title */
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "VibeDiff", AG_TEXT);

    /* Build Live Summary Pill strings: +N added | -M deleted | ~K changed */
    char s_add[20], s_del[20], s_mod[20];
    int p = 0;
    sb_ch(s_add, &p, (int)sizeof(s_add), '+');
    sb_int(s_add, &p, (int)sizeof(s_add), g_cnt_added);
    sb_str(s_add, &p, (int)sizeof(s_add), " added");

    p = 0;
    sb_ch(s_del, &p, (int)sizeof(s_del), '-');
    sb_int(s_del, &p, (int)sizeof(s_del), g_cnt_deleted);
    sb_str(s_del, &p, (int)sizeof(s_del), " deleted");

    p = 0;
    sb_ch(s_mod, &p, (int)sizeof(s_mod), '~');
    sb_int(s_mod, &p, (int)sizeof(s_mod), g_cnt_modified);
    sb_str(s_mod, &p, (int)sizeof(s_mod), " changed");

    int pill_chars = ag_slen(s_add) + 3 + ag_slen(s_del) + 3 + ag_slen(s_mod);
    int pill_w = pill_chars * 6 + 12;
    int pill_x = AG_W - pill_w - 6;

    /* Subtitle clipped cleanly before summary pill */
    int sub_x = 70;
    int sub_max_w = pill_x - sub_x - 8;
    if (g_toast[0] && (int)(now_ms - g_toast_until) < 0) {
        int tw = ag_slen(g_toast) * 6 + 10;
        ag_panel(sub_x, 4, tw, 16, 0x103324u, AG_OK);
        ag_text(sub_x + 5, 8, g_toast, VD_COL_ADD);
    } else if (sub_max_w >= 24) {
        ag_text_clip(sub_x, 8, sub_max_w, g_title, AG_MUTED);
    }

    /* Live Summary Pill */
    ag_panel(pill_x, 4, pill_w, 16, AG_WELL, AG_BORDER2);
    int tx = pill_x + 6;
    ag_text(tx, 8, s_add, VD_COL_ADD);
    tx += ag_slen(s_add) * 6;
    ag_text(tx, 8, " | ", AG_BORDER2);
    tx += 18;
    ag_text(tx, 8, s_del, VD_COL_DEL);
    tx += ag_slen(s_del) * 6;
    ag_text(tx, 8, " | ", AG_BORDER2);
    tx += 18;
    ag_text(tx, 8, s_mod, VD_COL_MOD);
}

static void vd_draw_toolbar(int clicked, int mx, int my,
                            int *changed, int *want_patch, int *want_bmp) {
    const int y = VD_TOOLBAR_Y;
    const int h = VD_TOOLBAR_H;

    /* Preset switcher buttons */
    int bx = 4;
    const int pw[VD_PRESET_COUNT] = { 46, 52, 58 };
    for (int i = 0; i < VD_PRESET_COUNT; ++i) {
        if (ag_button(bx, y, pw[i], h, VD_PRESETS[i].btn_label,
                      g_preset_idx == i, AG_ACCENT, clicked, mx, my)) {
            vd_load_comparison(i);
            *changed = 1;
        }
        bx += pw[i] + 2;
    }

    if (g_has_cli) {
        if (ag_button(bx, y, 42, h, "4:CLI",
                      g_preset_idx == VD_PRESET_COUNT, AG_ACCENT2, clicked, mx, my)) {
            vd_load_comparison(VD_PRESET_COUNT);
            *changed = 1;
        }
    } else {
        if (ag_button(bx, y, 42, h, "Top", 0, AG_ACCENT, clicked, mx, my)) {
            g_scroll = 0;
            g_hscroll = 0;
            *changed = 1;
        }
    }

    /* Separator */
    ag_rect(210, y + 2, 1, h - 4, AG_BORDER);

    /* View Mode Toggle: Split vs Unified (-u) */
    if (ag_button(215, y, 52, h, "Split",
                  g_view_mode == VIEW_SPLIT, AG_ACCENT, clicked, mx, my)) {
        vd_set_view_mode(VIEW_SPLIT);
        *changed = 1;
    }
    if (ag_button(269, y, 76, h, "Unified -u",
                  g_view_mode == VIEW_UNIFIED, AG_ACCENT2, clicked, mx, my)) {
        vd_set_view_mode(VIEW_UNIFIED);
        *changed = 1;
    }

    /* Separator */
    ag_rect(349, y + 2, 1, h - 4, AG_BORDER);

    /* Hunk navigation: Prev (p), Next (n), & live Hunk Badge */
    if (ag_button(354, y, 52, h, "<Prev", 0, AG_WARN, clicked, mx, my)) {
        vd_jump_hunk(-1);
        *changed = 1;
    }
    if (ag_button(408, y, 52, h, "Next>", 0, AG_WARN, clicked, mx, my)) {
        vd_jump_hunk(+1);
        *changed = 1;
    }

    /* Hunk counter pill */
    char hbuf[16];
    int hp = 0;
    int htot = (g_view_mode == VIEW_SPLIT) ? g_hunk_count : g_uhunk_count;
    int hcur = (g_view_mode == VIEW_SPLIT) ? g_cur_hunk : g_cur_uhunk;
    sb_ch(hbuf, &hp, (int)sizeof(hbuf), g_view_mode == VIEW_SPLIT ? 'H' : 'U');
    sb_ch(hbuf, &hp, (int)sizeof(hbuf), ' ');
    if (htot > 0) {
        sb_int(hbuf, &hp, (int)sizeof(hbuf), hcur + 1);
        sb_ch(hbuf, &hp, (int)sizeof(hbuf), '/');
        sb_int(hbuf, &hp, (int)sizeof(hbuf), htot);
    } else {
        sb_str(hbuf, &hp, (int)sizeof(hbuf), "0/0");
    }
    ag_panel(463, y, 48, h, AG_WELL, AG_BORDER);
    int htw = ag_slen(hbuf) * 6;
    ag_text(463 + (48 - htw) / 2, y + 5, hbuf, htot > 0 ? VD_COL_MOD : AG_MUTED);

    /* Export buttons (right-aligned) */
    if (ag_button(516, y, 68, h, "Patch(e)", 0, AG_OK, clicked, mx, my)) {
        *want_patch = 1;
        *changed = 1;
    }
    if (ag_button(586, y, 50, h, "BMP(b)", 0, AG_ACCENT, clicked, mx, my)) {
        *want_bmp = 1;
        *changed = 1;
    }
}

/* =========================================================================
 * Side-by-Side Split View
 * ========================================================================= */

static void vd_draw_pane_header(int x, int y, int w, const char *tag,
                                unsigned tag_col, const char *name, const VdDoc *doc) {
    ag_panel(x, y, w, VD_HDR_H, 0x151d2du, AG_BORDER);
    ag_rect(x + 2, y + 2, 14, VD_HDR_H - 4, ag_blend(AG_WELL, tag_col, 95));
    ag_frame(x + 2, y + 2, 14, VD_HDR_H - 4, tag_col);
    ag_text(x + 6, y + 5, tag, 0xffffffu);

    char cnt[24];
    int cp = 0;
    sb_int(cnt, &cp, (int)sizeof(cnt), doc->count);
    sb_ch(cnt, &cp, (int)sizeof(cnt), 'L');
    if (doc->truncated) sb_ch(cnt, &cp, (int)sizeof(cnt), '+');
    int cw = ag_slen(cnt) * 6;

    ag_text_clip(x + 20, y + 5, w - cw - 28, name, AG_TEXT);
    ag_text(x + w - cw - 5, y + 5, cnt, AG_MUTED);
}

static void vd_draw_split_view(int clicked, int mx, int my, int *changed) {
    /* Left & Right headers */
    vd_draw_pane_header(VD_LEFT_X, VD_HDR_Y, VD_PANE_W, "A", VD_COL_DEL, g_name_a, &g_doc_a);
    ag_rect(VD_DIV_X, VD_HDR_Y, VD_DIV_W, VD_HDR_H, AG_BG);
    vd_draw_pane_header(VD_RIGHT_X, VD_HDR_Y, VD_PANE_W, "B", VD_COL_ADD, g_name_b, &g_doc_b);

    /* Main pane wells */
    ag_panel(VD_LEFT_X, VD_BODY_Y - 1, VD_PANE_W, VD_BODY_H + 2, VD_BG_EQ0, AG_BORDER);
    ag_panel(VD_RIGHT_X, VD_BODY_Y - 1, VD_PANE_W, VD_BODY_H + 2, VD_BG_EQ0, AG_BORDER);
    ag_rect(VD_DIV_X, VD_BODY_Y - 1, VD_DIV_W, VD_BODY_H + 2, 0x121826u);

    if (g_row_count == 0) {
        ag_text(218, VD_BODY_Y + 126, "Both files are empty (0 lines)", AG_MUTED);
        return;
    }

    int code_w = VD_PANE_W - VD_GUTTER_W - 4;
    vu_u8 hl_a[VD_LINE_HL_MAX];
    vu_u8 hl_b[VD_LINE_HL_MAX];

    for (int vis = 0; vis < VD_VIS_ROWS; ++vis) {
        int idx = g_scroll + vis;
        if (idx >= g_row_count) break;

        int ry = VD_BODY_Y + vis * VD_ROW_H;
        const VdRow *row = &g_rows[idx];

        if (clicked && ag_hit(mx, my, VD_LEFT_X, ry, VD_UNI_W, VD_ROW_H)) {
            g_sel_row = idx;
            if (row->hunk_id >= 0 && row->hunk_id < g_hunk_count) {
                g_cur_hunk = row->hunk_id;
            }
            *changed = 1;
        }

        int in_cur_hunk = (g_hunk_count > 0 && row->hunk_id == g_cur_hunk);
        int is_sel = (idx == g_sel_row);
        unsigned eq_bg = (idx & 1) ? VD_BG_EQ1 : VD_BG_EQ0;
        unsigned eq_gut = (idx & 1) ? 0x131a29u : 0x101624u;

        /* Left pane cell */
        int lx = VD_LEFT_X + 1;
        int lw = VD_PANE_W - 2;
        int rx = VD_RIGHT_X + 1;
        int rw = VD_PANE_W - 2;

        if (row->kind == ROW_EQUAL) {
            ag_rect(lx, ry, VD_GUTTER_W - 1, VD_ROW_H, eq_gut);
            ag_rect(lx + VD_GUTTER_W, ry, lw - VD_GUTTER_W, VD_ROW_H, eq_bg);
            ag_rect(rx, ry, VD_GUTTER_W - 1, VD_ROW_H, eq_gut);
            ag_rect(rx + VD_GUTTER_W, ry, rw - VD_GUTTER_W, VD_ROW_H, eq_bg);

            vd_draw_lineno(lx + 3, ry + 3, row->left_idx + 1, VD_FG_LINENO);
            vd_draw_lineno(rx + 3, ry + 3, row->right_idx + 1, VD_FG_LINENO);

            const VdLine *la = &g_doc_a.lines[row->left_idx];
            const VdLine *lb = &g_doc_b.lines[row->right_idx];
            vd_draw_code_line(lx + VD_GUTTER_W + 2, ry + 3, code_w,
                              la->text, la->len, VD_FG_CODE, (const vu_u8 *)0, 0, 0, -1);
            vd_draw_code_line(rx + VD_GUTTER_W + 2, ry + 3, code_w,
                              lb->text, lb->len, VD_FG_CODE, (const vu_u8 *)0, 0, 0, -1);
        } else if (row->kind == ROW_DELETED) {
            ag_rect(lx, ry, VD_GUTTER_W - 1, VD_ROW_H, VD_BG_DEL_GUT);
            ag_rect(lx + VD_GUTTER_W, ry, lw - VD_GUTTER_W, VD_ROW_H, VD_BG_DEL);
            vd_draw_lineno(lx + 3, ry + 3, row->left_idx + 1, VD_COL_DEL);
            ag_char(lx + 25, ry + 3, '-', VD_COL_DEL, 1);

            const VdLine *la = &g_doc_a.lines[row->left_idx];
            vd_draw_code_line(lx + VD_GUTTER_W + 2, ry + 3, code_w,
                              la->text, la->len, VD_FG_DEL, (const vu_u8 *)0, 0, 0, -1);

            vd_draw_hatch(rx, ry, rw, VD_ROW_H);
            ag_rect(VD_DIV_X, ry, VD_DIV_W, VD_ROW_H, ag_blend(0x121826u, VD_MAP_DEL, 150));
        } else if (row->kind == ROW_ADDED) {
            vd_draw_hatch(lx, ry, lw, VD_ROW_H);

            ag_rect(rx, ry, VD_GUTTER_W - 1, VD_ROW_H, VD_BG_ADD_GUT);
            ag_rect(rx + VD_GUTTER_W, ry, rw - VD_GUTTER_W, VD_ROW_H, VD_BG_ADD);
            vd_draw_lineno(rx + 3, ry + 3, row->right_idx + 1, VD_COL_ADD);
            ag_char(rx + 25, ry + 3, '+', VD_COL_ADD, 1);

            const VdLine *lb = &g_doc_b.lines[row->right_idx];
            vd_draw_code_line(rx + VD_GUTTER_W + 2, ry + 3, code_w,
                              lb->text, lb->len, VD_FG_ADD, (const vu_u8 *)0, 0, 0, -1);

            ag_rect(VD_DIV_X, ry, VD_DIV_W, VD_ROW_H, ag_blend(0x121826u, VD_MAP_ADD, 150));
        } else {
            /* ROW_MODIFIED: amber tint + exact inline character-level diff span */
            ag_rect(lx, ry, VD_GUTTER_W - 1, VD_ROW_H, VD_BG_MOD_GUT);
            ag_rect(lx + VD_GUTTER_W, ry, lw - VD_GUTTER_W, VD_ROW_H, VD_BG_MOD);
            vd_draw_lineno(lx + 3, ry + 3, row->left_idx + 1, VD_COL_MOD);
            ag_char(lx + 25, ry + 3, '~', VD_COL_MOD, 1);

            ag_rect(rx, ry, VD_GUTTER_W - 1, VD_ROW_H, VD_BG_MOD_GUT);
            ag_rect(rx + VD_GUTTER_W, ry, rw - VD_GUTTER_W, VD_ROW_H, VD_BG_MOD);
            vd_draw_lineno(rx + 3, ry + 3, row->right_idx + 1, VD_COL_MOD);
            ag_char(rx + 25, ry + 3, '~', VD_COL_MOD, 1);

            const VdLine *la = &g_doc_a.lines[row->left_idx];
            const VdLine *lb = &g_doc_b.lines[row->right_idx];
            int caret_a = -1, caret_b = -1;
            vd_compute_char_hl(la, lb, row, hl_a, hl_b, &caret_a, &caret_b);

            vd_draw_code_line(lx + VD_GUTTER_W + 2, ry + 3, code_w,
                              la->text, la->len, VD_FG_MOD, hl_a,
                              VD_HL_MOD_L, VD_HL_MOD_L_BAR, caret_a);
            vd_draw_code_line(rx + VD_GUTTER_W + 2, ry + 3, code_w,
                              lb->text, lb->len, VD_FG_MOD, hl_b,
                              VD_HL_MOD_R, VD_HL_MOD_R_BAR, caret_b);

            ag_rect(VD_DIV_X, ry, VD_DIV_W, VD_ROW_H, ag_blend(0x121826u, VD_MAP_MOD, 160));
        }

        /* Gutter separators */
        ag_rect(lx + VD_GUTTER_W - 1, ry, 1, VD_ROW_H, 0x222d42u);
        ag_rect(rx + VD_GUTTER_W - 1, ry, 1, VD_ROW_H, 0x222d42u);

        /* Active hunk & selected row accents */
        if (in_cur_hunk) {
            ag_rect(VD_LEFT_X, ry, 2, VD_ROW_H, AG_ACCENT);
            ag_rect(VD_RIGHT_X, ry, 2, VD_ROW_H, AG_ACCENT);
        }
        if (is_sel) {
            ag_rect(lx, ry, lw, 1, AG_ACCENT);
            ag_rect(rx, ry, rw, 1, AG_ACCENT);
        }
    }
}

/* =========================================================================
 * Unified Patch (-u) View
 * ========================================================================= */

static void vd_draw_unified_view(int clicked, int mx, int my, int *changed) {
    /* Unified header bar */
    ag_panel(VD_LEFT_X, VD_HDR_Y, VD_UNI_W, VD_HDR_H, 0x151d2du, AG_BORDER);
    ag_rect(VD_LEFT_X + 2, VD_HDR_Y + 2, 54, VD_HDR_H - 4, ag_blend(AG_WELL, AG_ACCENT2, 100));
    ag_frame(VD_LEFT_X + 2, VD_HDR_Y + 2, 54, VD_HDR_H - 4, AG_ACCENT2);
    ag_text(VD_LEFT_X + 7, VD_HDR_Y + 5, "PATCH -u", 0xffffffu);

    char info[120];
    int ip = 0;
    sb_str(info, &ip, (int)sizeof(info), "--- ");
    sb_str(info, &ip, (int)sizeof(info), vd_basename(g_name_a));
    sb_str(info, &ip, (int)sizeof(info), "   +++ ");
    sb_str(info, &ip, (int)sizeof(info), vd_basename(g_name_b));

    char rmeta[36];
    int rp = 0;
    sb_int(rmeta, &rp, (int)sizeof(rmeta), g_uhunk_count);
    sb_str(rmeta, &rp, (int)sizeof(rmeta), g_uhunk_count == 1 ? " hunk | " : " hunks | ");
    sb_int(rmeta, &rp, (int)sizeof(rmeta), g_patch_len);
    sb_str(rmeta, &rp, (int)sizeof(rmeta), " B");
    int rw = ag_slen(rmeta) * 6;

    ag_text_clip(VD_LEFT_X + 62, VD_HDR_Y + 5, VD_UNI_W - rw - 72, info, AG_TEXT);
    ag_text(VD_LEFT_X + VD_UNI_W - rw - 6, VD_HDR_Y + 5, rmeta, AG_ACCENT);

    /* Main unified patch body */
    ag_panel(VD_LEFT_X, VD_BODY_Y - 1, VD_UNI_W, VD_BODY_H + 2, VD_BG_EQ0, AG_BORDER);

    int x0 = VD_LEFT_X + 1;
    int w0 = VD_UNI_W - 2;
    int code_w = w0 - VD_UNI_GUTTER_W - 4;

    for (int vis = 0; vis < VD_VIS_ROWS; ++vis) {
        int idx = g_scroll + vis;
        if (idx >= g_uni_count) break;

        int ry = VD_BODY_Y + vis * VD_ROW_H;
        const VdUniLine *u = &g_uni[idx];
        const char *line = g_patch_buf + u->patch_off;
        int llen = u->patch_len;

        if (clicked && ag_hit(mx, my, VD_LEFT_X, ry, VD_UNI_W, VD_ROW_H)) {
            g_sel_row = idx;
            if (u->uhunk_id >= 0 && u->uhunk_id < g_uhunk_count) {
                g_cur_uhunk = u->uhunk_id;
            }
            *changed = 1;
        }

        int in_cur = (g_uhunk_count > 0 && u->uhunk_id == g_cur_uhunk);
        int is_sel = (idx == g_sel_row);

        if (u->kind == UNI_FILE_HDR) {
            ag_rect(x0, ry, w0, VD_ROW_H, VD_BG_FILE_HDR);
            ag_text_clip(x0 + 8, ry + 3, w0 - 12, line, VD_FG_FILE_HDR);
        } else if (u->kind == UNI_HUNK_HDR) {
            ag_rect(x0, ry, w0, VD_ROW_H, VD_BG_HUNK_HDR);
            ag_rect(x0, ry, 3, VD_ROW_H, VD_FG_HUNK_HDR);
            ag_text_clip(x0 + 10, ry + 3, w0 - 14, line, VD_FG_HUNK_HDR);
        } else {
            unsigned bg, gut, fg, sign_col;
            char sign = llen > 0 ? line[0] : ' ';
            const char *body = llen > 0 ? (line + 1) : "";
            int blen = llen > 0 ? (llen - 1) : 0;

            if (u->kind == UNI_DEL) {
                bg = VD_BG_DEL; gut = VD_BG_DEL_GUT; fg = VD_FG_DEL; sign_col = VD_COL_DEL;
            } else if (u->kind == UNI_ADD) {
                bg = VD_BG_ADD; gut = VD_BG_ADD_GUT; fg = VD_FG_ADD; sign_col = VD_COL_ADD;
            } else {
                bg = (idx & 1) ? VD_BG_EQ1 : VD_BG_EQ0;
                gut = (idx & 1) ? 0x131a29u : 0x101624u;
                fg = VD_FG_CODE;
                sign_col = AG_MUTED;
            }

            ag_rect(x0, ry, VD_UNI_GUTTER_W - 1, VD_ROW_H, gut);
            ag_rect(x0 + VD_UNI_GUTTER_W, ry, w0 - VD_UNI_GUTTER_W, VD_ROW_H, bg);
            ag_rect(x0 + 21, ry, 1, VD_ROW_H, 0x1d273au);
            ag_rect(x0 + VD_UNI_GUTTER_W - 1, ry, 1, VD_ROW_H, 0x222d42u);

            if (u->old_no > 0) vd_draw_lineno(x0 + 2, ry + 3, u->old_no,
                                              u->kind == UNI_DEL ? VD_COL_DEL : VD_FG_LINENO);
            if (u->new_no > 0) vd_draw_lineno(x0 + 23, ry + 3, u->new_no,
                                              u->kind == UNI_ADD ? VD_COL_ADD : VD_FG_LINENO);
            ag_char(x0 + 44, ry + 3, sign, sign_col, 1);

            vd_draw_code_line(x0 + VD_UNI_GUTTER_W + 3, ry + 3, code_w,
                              body, blen, fg, (const vu_u8 *)0, 0, 0, -1);
        }

        if (in_cur) {
            ag_rect(VD_LEFT_X, ry, 2, VD_ROW_H, AG_ACCENT2);
        }
        if (is_sel) {
            ag_rect(x0, ry, w0, 1, AG_ACCENT);
        }
    }

    if (g_uhunk_count == 0) {
        ag_panel(142, VD_BODY_Y + 96, 340, 44, 0x102520u, AG_OK);
        ag_text(182, VD_BODY_Y + 108, "Files are identical (100% LCS match)", VD_COL_ADD);
        ag_text(196, VD_BODY_Y + 122, "0 hunks to emit in unified patch", AG_MUTED);
    }
}

/* =========================================================================
 * Interactive Diff Minimap & Scrollbar (x = 622..635)
 * ========================================================================= */

static void vd_draw_scrollbar_minimap(int clicked, int mx, int my, int *changed) {
    /* Header cap */
    ag_panel(VD_SCROLL_X, VD_HDR_Y, VD_SCROLL_W, VD_HDR_H, 0x151d2du, AG_BORDER);
    ag_text(VD_SCROLL_X + 4, VD_HDR_Y + 5, "=", AG_MUTED);

    /* Up / Down scroll caps + minimap track */
    const int up_y = VD_BODY_Y - 1;
    const int cap_h = 12;
    const int dn_y = VD_BODY_Y + VD_BODY_H + 1 - cap_h;
    const int trk_y = up_y + cap_h;
    const int trk_h = (VD_BODY_H + 2) - cap_h * 2;

    if (ag_button(VD_SCROLL_X, up_y, VD_SCROLL_W, cap_h, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_scroll -= 5;
        vd_clamp_scroll();
        *changed = 1;
    }
    if (ag_button(VD_SCROLL_X, dn_y, VD_SCROLL_W, cap_h, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_scroll += 5;
        vd_clamp_scroll();
        *changed = 1;
    }

    ag_panel(VD_SCROLL_X, trk_y, VD_SCROLL_W, trk_h, AG_WELL, AG_BORDER);

    int total = vd_active_total_rows();
    if (total <= 0) return;

    /* Draw color-coded diff ticks across the entire minimap track */
    int inner_h = trk_h - 2;
    for (int i = 0; i < total; ++i) {
        unsigned col = 0;
        if (g_view_mode == VIEW_SPLIT) {
            vu_u8 k = g_rows[i].kind;
            if (k == ROW_ADDED) col = VD_MAP_ADD;
            else if (k == ROW_DELETED) col = VD_MAP_DEL;
            else if (k == ROW_MODIFIED) col = VD_MAP_MOD;
        } else {
            vu_u8 k = g_uni[i].kind;
            if (k == UNI_ADD) col = VD_MAP_ADD;
            else if (k == UNI_DEL) col = VD_MAP_DEL;
            else if (k == UNI_HUNK_HDR) col = VD_FG_HUNK_HDR;
        }
        if (col != 0) {
            int my0 = trk_y + 1 + (i * inner_h) / total;
            int mh = ag_max(2, inner_h / total);
            if (my0 + mh > trk_y + trk_h - 1) mh = (trk_y + trk_h - 1) - my0;
            if (mh > 0) ag_rect(VD_SCROLL_X + 2, my0, VD_SCROLL_W - 4, mh, col);
        }
    }

    /* Handle click inside track to jump directly to scroll position */
    int max_sc = vd_max_scroll();
    if (clicked && ag_hit(mx, my, VD_SCROLL_X, trk_y, VD_SCROLL_W, trk_h) && max_sc > 0) {
        int rel = ag_clamp(my - (trk_y + 1), 0, ag_max(inner_h - 1, 1));
        int target_center = (rel * total) / ag_max(inner_h, 1);
        g_scroll = ag_clamp(target_center - VD_VIS_ROWS / 2, 0, max_sc);
        *changed = 1;
    }

    /* Viewport thumb overlay */
    int thumb_h = (total <= VD_VIS_ROWS) ? inner_h : ag_max(16, (VD_VIS_ROWS * inner_h) / total);
    int thumb_y = trk_y + 1;
    if (max_sc > 0 && inner_h > thumb_h) {
        thumb_y += (g_scroll * (inner_h - thumb_h)) / max_sc;
    }
    ag_rect_a(VD_SCROLL_X + 1, thumb_y, VD_SCROLL_W - 2, thumb_h, AG_ACCENT, 70);
    ag_frame(VD_SCROLL_X + 1, thumb_y, VD_SCROLL_W - 2, thumb_h, AG_ACCENT);
}

/* =========================================================================
 * Full Frame Render
 * ========================================================================= */

static void vd_draw_frame(int clicked, int mx, int my, unsigned now_ms,
                          int *changed, int *want_patch, int *want_bmp) {
    ag_clear(AG_BG);

    vd_draw_topbar(now_ms);
    vd_draw_toolbar(clicked, mx, my, changed, want_patch, want_bmp);

    if (g_view_mode == VIEW_SPLIT) {
        vd_draw_split_view(clicked, mx, my, changed);
    } else {
        vd_draw_unified_view(clicked, mx, my, changed);
    }

    vd_draw_scrollbar_minimap(clicked, mx, my, changed);

    /* Bottom status bar */
    char right[64];
    int rp = 0;
    int total = vd_active_total_rows();
    int denom = ag_max(g_doc_a.count, g_doc_b.count);
    int sim_pct = (denom > 0) ? ((g_lcs_len * 100) / denom) : 100;

    sb_str(right, &rp, (int)sizeof(right), g_view_mode == VIEW_SPLIT ? "ROW " : "LN ");
    sb_int(right, &rp, (int)sizeof(right), total > 0 ? (g_scroll + 1) : 0);
    sb_ch(right, &rp, (int)sizeof(right), '/');
    sb_int(right, &rp, (int)sizeof(right), total);
    if (g_hscroll > 0) {
        sb_str(right, &rp, (int)sizeof(right), " +");
        sb_int(right, &rp, (int)sizeof(right), g_hscroll);
    }
    sb_str(right, &rp, (int)sizeof(right), "  LCS:");
    sb_int(right, &rp, (int)sizeof(right), sim_pct);
    sb_ch(right, &rp, (int)sizeof(right), '%');

    ag_statusbar(g_status, right);
}

/* =========================================================================
 * Keyboard Input Handler
 * ========================================================================= */

/* Returns: -1 = quit, 0 = ignored, 1 = redraw */
static int vd_handle_key(int key, int *want_patch, int *want_bmp) {
    if (key == 27 || key == 'q' || key == 'Q') return -1;

    /* Preset selection: 1, 2, 3 (and 4 for CLI files if provided) */
    if (key == '1') { vd_load_comparison(0); return 1; }
    if (key == '2') { vd_load_comparison(1); return 1; }
    if (key == '3') { vd_load_comparison(2); return 1; }
    if (key == '4' && g_has_cli) { vd_load_comparison(VD_PRESET_COUNT); return 1; }

    /* View Mode toggle: Split <-> Unified (-u) */
    if (key == '\t' || key == 'u' || key == 'U' || key == 'v' || key == 'V') {
        vd_set_view_mode(g_view_mode == VIEW_SPLIT ? VIEW_UNIFIED : VIEW_SPLIT);
        return 1;
    }

    /* Jump Next / Prev Hunk */
    if (key == 'n' || key == 'N') { vd_jump_hunk(+1); return 1; }
    if (key == 'p' || key == 'P') { vd_jump_hunk(-1); return 1; }

    /* Vertical scrolling */
    if (key == 'w' || key == 'k') { g_scroll -= 1; vd_clamp_scroll(); return 1; }
    if (key == 's' || key == 'j') { g_scroll += 1; vd_clamp_scroll(); return 1; }
    if (key == 'W' || key == '[') { g_scroll -= 12; vd_clamp_scroll(); return 1; }
    if (key == 'S' || key == ']') { g_scroll += 12; vd_clamp_scroll(); return 1; }
    if (key == 'g') { g_scroll = 0; vd_clamp_scroll(); return 1; }
    if (key == 'G') { g_scroll = vd_max_scroll(); vd_clamp_scroll(); return 1; }

    /* Horizontal panning for long lines */
    if (key == 'a' || key == 'h') { g_hscroll -= 4; vd_clamp_scroll(); return 1; }
    if (key == 'd' || key == 'l') { g_hscroll += 4; vd_clamp_scroll(); return 1; }
    if (key == '0' || key == 'r') { g_hscroll = 0; vd_clamp_scroll(); return 1; }

    /* Exports */
    if (key == 'e' || key == 'E') { *want_patch = 1; return 1; }
    if (key == 'b' || key == 'B') { *want_bmp = 1; return 1; }

    return 0;
}

/* =========================================================================
 * CLI Help & Headless Self-Test
 * ========================================================================= */

static void vd_print_help(void) {
    vibe_print(
        "VibeDiff - Graphical Side-by-Side Diff Viewer & Unified Patch Studio\n"
        "Usage: run vibediff [FILE_A FILE_B | --self-test | --help]\n"
        "  FILE_A FILE_B   Compare two files (up to 256 lines each via exact LCS)\n"
        "  (no args)       Launch studio with 3 switchable code/config presets\n"
        "  --self-test     Verify exact LCS counts, write test .patch & .bmp\n"
        "  --help          Show this usage message\n"
        "Controls (640x360 studio):\n"
        "  1 / 2 / 3       Switch presets (Kernel Config, Vibe 0.1, Theme Palette)\n"
        "  Tab / u         Toggle Side-by-Side Split <-> Unified Patch (-u)\n"
        "  n / p           Jump to Next / Previous diff hunk\n"
        "  w / s           Scroll up / down ([ / ] = Page, g / G = Top / End)\n"
        "  a / d / 0       Pan horizontally left / right / reset\n"
        "  e               Export Unified Patch to /home/user/changes.patch\n"
        "  b               Export 24-bit BMP to /home/user/vibediff.bmp\n"
        "  q / Esc         Quit cleanly\n"
    );
}

static int vd_str_contains(const char *haystack, int hlen, const char *needle) {
    int nlen = ag_slen(needle);
    if (nlen == 0) return 1;
    if (nlen > hlen) return 0;
    for (int i = 0; i <= hlen - nlen; ++i) {
        if (vu_memcmp(haystack + i, needle, (unsigned long)nlen) == 0) return 1;
    }
    return 0;
}

static unsigned vd_fb_hash(void) {
    unsigned h = 2166136261u;
    for (int y = 0; y < AG_H; y += 4) {
        for (int x = 0; x < AG_W; x += 4) {
            h ^= ag_fb[y * AG_W + x];
            h *= 16777619u;
        }
    }
    return h;
}

static int vd_run_self_test(void) {
    /* Headless allocation (no GUI canvas needed) */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) { vibe_print("vibediff: FAIL (alloc fb)\n"); return 1; }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) { vibe_print("vibediff: FAIL (alloc scratch)\n"); return 1; }
    }
    if (vd_alloc_workspace() < 0) {
        vibe_print("vibediff: FAIL (alloc workspace)\n");
        return 1;
    }

    /* Test 1: Known mixed EQUAL / MODIFIED / DELETED / ADDED + inline span */
    const char *ka =
        "alpha\n"
        "beta\n"
        "gamma_old\n"
        "delta\n"
        "epsilon\n"
        "zeta_del1\n"
        "zeta_del2\n"
        "omega\n";
    const char *kb =
        "alpha\n"
        "beta\n"
        "gamma_new\n"
        "delta\n"
        "epsilon\n"
        "inserted_1\n"
        "omega\n"
        "tail_added\n";

    ag_scpy(g_name_a, "known_a.txt", (int)sizeof(g_name_a));
    ag_scpy(g_name_b, "known_b.txt", (int)sizeof(g_name_b));
    vd_split_lines(ka, vu_strlen(ka), &g_doc_a);
    vd_split_lines(kb, vu_strlen(kb), &g_doc_b);
    vd_compute_diff();

    if (g_lcs_len != 5 || g_cnt_equal != 5 || g_cnt_modified != 2 ||
        g_cnt_deleted != 1 || g_cnt_added != 1 || g_row_count != 9 ||
        g_hunk_count != 3) {
        vibe_print("vibediff: FAIL (test1 exact LCS counts)\n");
        return 1;
    }
    /* Verify inline char-diff span on row 2 ("gamma_old" vs "gamma_new") */
    if (g_rows[2].kind != ROW_MODIFIED ||
        g_rows[2].l_span_s != 6 || g_rows[2].l_span_e != 9 ||
        g_rows[2].r_span_s != 6 || g_rows[2].r_span_e != 9) {
        vibe_print("vibediff: FAIL (test1 inline span)\n");
        return 1;
    }
    /* Verify unified patch structure */
    if (!vd_str_contains(g_patch_buf, g_patch_len, "--- known_a.txt\n+++ known_b.txt\n") ||
        !vd_str_contains(g_patch_buf, g_patch_len, "@@ -1,8 +1,8 @@\n") ||
        !vd_str_contains(g_patch_buf, g_patch_len, "-gamma_old\n+gamma_new\n") ||
        !vd_str_contains(g_patch_buf, g_patch_len, "-zeta_del1\n-zeta_del2\n+inserted_1\n") ||
        !vd_str_contains(g_patch_buf, g_patch_len, "+tail_added\n")) {
        vibe_print("vibediff: FAIL (test1 unified patch)\n");
        return 1;
    }

    /* Test 2: Classic CLRS non-greedy LCS ("ABCBDAB" vs "BDCABA" -> LCS == 4) */
    const char *clrs_a = "A\nB\nC\nB\nD\nA\nB\n";
    const char *clrs_b = "B\nD\nC\nA\nB\nA\n";
    vd_split_lines(clrs_a, vu_strlen(clrs_a), &g_doc_a);
    vd_split_lines(clrs_b, vu_strlen(clrs_b), &g_doc_b);
    vd_compute_diff();
    if (g_lcs_len != 4 || g_cnt_equal != 4 ||
        g_cnt_equal + g_cnt_modified + g_cnt_deleted != 7 ||
        g_cnt_equal + g_cnt_modified + g_cnt_added != 6) {
        vibe_print("vibediff: FAIL (test2 CLRS LCS)\n");
        return 1;
    }

    /* Test 3: Identical files & empty edge cases */
    const char *same = "one\ntwo\nthree\nfour\n";
    vd_split_lines(same, vu_strlen(same), &g_doc_a);
    vd_split_lines(same, vu_strlen(same), &g_doc_b);
    vd_compute_diff();
    if (g_lcs_len != 4 || g_cnt_equal != 4 || g_cnt_added != 0 ||
        g_cnt_deleted != 0 || g_cnt_modified != 0 || g_hunk_count != 0) {
        vibe_print("vibediff: FAIL (test3 identical)\n");
        return 1;
    }

    vd_split_lines("", 0, &g_doc_a);
    vd_split_lines("x\ny\nz\n", 6, &g_doc_b);
    vd_compute_diff();
    if (g_lcs_len != 0 || g_cnt_added != 3 || g_cnt_deleted != 0 ||
        g_cnt_modified != 0 || g_hunk_count != 1 ||
        !vd_str_contains(g_patch_buf, g_patch_len, "@@ -0,0 +1,3 @@\n")) {
        vibe_print("vibediff: FAIL (test3 empty->3)\n");
        return 1;
    }

    vd_split_lines("p\nq\nr\n", 6, &g_doc_a);
    vd_split_lines("", 0, &g_doc_b);
    vd_compute_diff();
    if (g_lcs_len != 0 || g_cnt_added != 0 || g_cnt_deleted != 3 ||
        g_cnt_modified != 0 || g_hunk_count != 1 ||
        !vd_str_contains(g_patch_buf, g_patch_len, "@@ -1,3 +0,0 @@\n")) {
        vibe_print("vibediff: FAIL (test3 3->empty)\n");
        return 1;
    }

    /* Test 4: Verify all 3 built-in presets satisfy exact invariants */
    for (int p = 0; p < VD_PRESET_COUNT; ++p) {
        vd_load_comparison(p);
        if (g_cnt_equal != g_lcs_len ||
            g_cnt_equal + g_cnt_modified + g_cnt_deleted != g_doc_a.count ||
            g_cnt_equal + g_cnt_modified + g_cnt_added != g_doc_b.count ||
            g_hunk_count < 2 || g_uhunk_count < 1 || g_patch_len < 64) {
            vibe_print("vibediff: FAIL (preset invariants)\n");
            return 1;
        }
    }

    /* Test 5: Render Preset 1 in both Unified & Split modes headlessly */
    vd_load_comparison(0);
    int chg = 0, wp = 0, wb = 0;

    g_view_mode = VIEW_UNIFIED;
    vd_draw_frame(0, -1, -1, 0u, &chg, &wp, &wb);
    unsigned uni_hash = vd_fb_hash();

    g_view_mode = VIEW_SPLIT;
    vd_draw_frame(0, -1, -1, 0u, &chg, &wp, &wb);
    unsigned split_hash = vd_fb_hash();

    if (uni_hash == split_hash) {
        vibe_print("vibediff: FAIL (identical view renders)\n");
        return 1;
    }

    /* Test 6: Export & read-back verify /home/user/vibediff-test.patch & .bmp */
    const char *patch_path = "/home/user/vibediff-test.patch";
    long prc = vd_save_patch_path(patch_path);
    if (prc < 0 && prc != -VIBE_EEXIST) {
        vibe_print("vibediff: FAIL (patch export)\n");
        return 1;
    }
    char pchk[64];
    long prd = vibe_pread_file(patch_path, pchk, 64u, 0u);
    if (prd < 20 || vu_memcmp(pchk, "--- ", 4u) != 0) {
        vibe_print("vibediff: FAIL (patch readback)\n");
        return 1;
    }

    const char *bmp_path = "/home/user/vibediff-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc < 54 && brc != -VIBE_EEXIST) {
        vibe_print("vibediff: FAIL (bmp export)\n");
        return 1;
    }
    unsigned char bhdr[54];
    if (vibe_pread_file(bmp_path, bhdr, 54u, 0u) < 54 ||
        bhdr[0] != 'B' || bhdr[1] != 'M' || ag_rd16(bhdr + 28) != 24u) {
        vibe_print("vibediff: FAIL (bmp readback)\n");
        return 1;
    }

    vibe_print("vibediff: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point & Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *arg_a = (const char *)0;
    const char *arg_b = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vd_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vd_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibediff: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vd_print_help();
            return 1;
        }
        if (!arg_a) arg_a = argv[i];
        else if (!arg_b) arg_b = argv[i];
        else {
            vibe_print("vibediff: too many file arguments\n");
            vd_print_help();
            return 1;
        }
    }

    if (arg_a && !arg_b) {
        vibe_print("vibediff: expected two files: vibediff <fileA> <fileB>\n");
        vd_print_help();
        return 1;
    }

    if (arg_a && arg_b) {
        g_cli_buf_a = vu_read_all(arg_a, &g_cli_len_a);
        if (!g_cli_buf_a) {
            vibe_print("vibediff: cannot read file A: ");
            vibe_print(arg_a);
            vibe_print("\n");
            return 1;
        }
        g_cli_buf_b = vu_read_all(arg_b, &g_cli_len_b);
        if (!g_cli_buf_b) {
            vibe_print("vibediff: cannot read file B: ");
            vibe_print(arg_b);
            vibe_print("\n");
            return 1;
        }
        ag_scpy(g_cli_path_a, arg_a, (int)sizeof(g_cli_path_a));
        ag_scpy(g_cli_path_b, arg_b, (int)sizeof(g_cli_path_b));
        g_has_cli = 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibediff: canvas unavailable\n");
        return 1;
    }
    if (vd_alloc_workspace() < 0) {
        vibe_print("vibediff: out of memory\n");
        return 1;
    }

    vd_load_comparison(g_has_cli ? VD_PRESET_COUNT : 0);

    int need_redraw = 1;

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();

        if (g_toast[0] && (int)(now_ms - g_toast_until) >= 0) {
            g_toast[0] = 0;
            need_redraw = 1;
        }

        if (need_redraw) {
            int chg = 0, wp = 0, wb = 0;
            vd_draw_frame(0, -1, -1, now_ms, &chg, &wp, &wb);
            if (ag_present() < 0) break;
            need_redraw = 0;
        }

        int quit = 0;
        int want_patch = 0;
        int want_bmp = 0;

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            int res = vd_handle_key((int)k, &want_patch, &want_bmp);
            if (res < 0) { quit = 1; break; }
            if (res > 0) need_redraw = 1;
        }
        if (quit) break;

        /* Drain pending mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) { quit = 1; break; }
            int chg = 0;
            vd_draw_frame(1, (int)rx, (int)ry, now_ms, &chg, &want_patch, &want_bmp);
            if (chg) need_redraw = 1;
        }
        if (quit) break;

        if (want_patch) {
            vd_export_patch_interactive(now_ms);
            need_redraw = 1;
        }
        if (want_bmp) {
            int chg = 0, wp = 0, wb = 0;
            vd_draw_frame(0, -1, -1, now_ms, &chg, &wp, &wb);
            vd_export_bmp_interactive(now_ms);
            need_redraw = 1;
        }

        if (!need_redraw) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
