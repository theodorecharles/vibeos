/* VibeGit — Graphical Git Repository Browser, Visual Multi-Branch Commit DAG
 * Graph, Branch/Tag Explorer & Side-by-Side / Unified Commit Diff Inspector
 * Native freestanding x86-64 ELF64 application (640x360) for VibeOS.
 * Built with user/art_gfx.h and user/vibe_util.h. Zero host libc, pure integer
 * math, real FIPS 180-4 SHA-1 hashing, exact LCS line-diff engine, and live
 * /home/user/.vgit* repository loader with realistic multi-branch fallback. */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Constants, Limits & Studio Palette
 * ========================================================================= */

#define VG_MAX_COMMITS          32
#define VG_MAX_FILES_PER_COMMIT 6
#define VG_MAX_BRANCHES         12
#define VG_MAX_TAGS             12
#define VG_MAX_WORK_FILES       16
#define VG_MAX_LANES            4

#define VG_DIFF_MAX_LINES       128
#define VG_DIFF_DP_STRIDE       (VG_DIFF_MAX_LINES + 1)
#define VG_MAX_UNI_LINES        256
#define VG_MAX_SPLIT_ROWS       256
#define VG_LINE_BUF_CAP         128
#define VG_TEXT_POOL_CAP        196608u
#define VG_EXPORT_CAP           65536u
#define VG_LIVE_IO_CAP          65536u
#define VG_VGIT_MAGIC_LEN       8u
#define VG_VGIT_HDR_SIZE        24u
#define VG_VGIT_MAX_REVS        32u

/* Tabs */
enum {
    VG_TAB_GRAPH    = 0,
    VG_TAB_STATUS   = 1,
    VG_TAB_BRANCHES = 2
};

/* Diff view modes */
enum {
    VG_DIFF_UNIFIED = 0,
    VG_DIFF_SPLIT   = 1
};

/* File change status */
enum {
    VG_ST_ADDED    = 'A',
    VG_ST_MODIFIED = 'M',
    VG_ST_DELETED  = 'D',
    VG_ST_UNTRACK  = '?'
};

/* Unified diff row kinds */
enum {
    VG_UNI_HUNK = 0,
    VG_UNI_CTX  = 1,
    VG_UNI_ADD  = 2,
    VG_UNI_DEL  = 3
};

/* Split diff row kinds */
enum {
    VG_SPL_EQ  = 0,
    VG_SPL_ADD = 1,
    VG_SPL_DEL = 2,
    VG_SPL_MOD = 3
};

/* Studio Color Palette */
#define VG_BG_DEEP      0x0b0f18u
#define VG_BG_PANEL     0x131a28u
#define VG_BG_PANEL2    0x1a2336u
#define VG_BG_HDR       0x162033u
#define VG_BG_ROW_ALT   0x0f1522u
#define VG_BG_SEL       0x1c2c48u
#define VG_BG_WELL      0x090d14u
#define VG_LINE_DIM     0x26324au
#define VG_LINE_HI      0x3d5175u

/* Branch Metro Rail Colors */
#define VG_COL_MAIN     0x38bdf8u /* Cyan    (main)          */
#define VG_COL_SSH      0x34d399u /* Emerald (feature/ssh)   */
#define VG_COL_AUDIO    0xf59e0bu /* Amber   (feature/audio) */
#define VG_COL_HOTFIX   0xf43f5eu /* Rose    (hotfix/boot)   */
#define VG_COL_TAG      0xc084fcu /* Violet  (tags/releases) */
#define VG_COL_SHA      0x7dd3fcu /* Sky     (hashes)        */

/* Diff Semantic Colors */
#define VG_DIFF_ADD_BG  0x0f2a1fu
#define VG_DIFF_ADD_FG  0xbbf7d0u
#define VG_DIFF_ADD_BAR 0x22c55eu
#define VG_DIFF_DEL_BG  0x2d131cu
#define VG_DIFF_DEL_FG  0xffccd5u
#define VG_DIFF_DEL_BAR 0xf43f5eu
#define VG_DIFF_MOD_BG  0x281e0eu
#define VG_DIFF_MOD_FG  0xfef08au
#define VG_DIFF_MOD_BAR 0xf59e0bu
#define VG_DIFF_HUNK_BG 0x13263du
#define VG_DIFF_HUNK_FG 0x38bdf8u
#define VG_DIFF_GUT_FG  0x5a6d8au
#define VG_DIFF_CODE_FG 0xd5dfeeu
#define VG_DIFF_HATCH   0x151d2du

/* Layout Geometry (640x360) */
#define VG_TOP_H        24
#define VG_STATUS_Y     342
#define VG_STATUS_H     18

/* Tab 1: Commit Graph + Inspector */
#define VG_GRAPH_X      4
#define VG_GRAPH_Y      26
#define VG_GRAPH_W      632
#define VG_GRAPH_H      158
#define VG_GRAPH_HDR_H  16
#define VG_GRAPH_BODY_Y (VG_GRAPH_Y + VG_GRAPH_HDR_H) /* 42 */
#define VG_GRAPH_BODY_H (VG_GRAPH_H - VG_GRAPH_HDR_H) /* 142 */
#define VG_GRAPH_ROW_H  15
#define VG_GRAPH_VIS    9   /* 9 * 15 = 135 px */
#define VG_LANE_X0      18
#define VG_LANE_STEP    13

#define VG_INSP_X       4
#define VG_INSP_Y       188
#define VG_INSP_W       632
#define VG_INSP_H       152
#define VG_META_H       32
#define VG_LOWER_Y      (VG_INSP_Y + VG_META_H)       /* 220 */
#define VG_LOWER_H      (VG_INSP_H - VG_META_H)       /* 120 */
#define VG_FILES_X      4
#define VG_FILES_W      182
#define VG_DIFF_X       189
#define VG_DIFF_W       447
#define VG_SUBHDR_H     15
#define VG_DIFF_BODY_Y  (VG_LOWER_Y + VG_SUBHDR_H)    /* 235 */
#define VG_DIFF_BODY_H  (VG_LOWER_H - VG_SUBHDR_H)    /* 105 */
#define VG_DIFF_ROW_H   10
#define VG_DIFF_VIS     10  /* 10 * 10 = 100 px */

/* =========================================================================
 * String & Formatting Utilities (Freestanding)
 * ========================================================================= */

typedef struct {
    char *buf;
    int   len;
    int   cap;
} VgStrBuf;

static void sb_init(VgStrBuf *sb, char *buf, int cap) {
    sb->buf = buf;
    sb->len = 0;
    sb->cap = cap;
    if (cap > 0) sb->buf[0] = 0;
}

static void sb_putc(VgStrBuf *sb, char c) {
    if (sb->len + 1 < sb->cap) {
        sb->buf[sb->len++] = c;
        sb->buf[sb->len] = 0;
    }
}

static void sb_puts(VgStrBuf *sb, const char *s) {
    if (!s) return;
    while (*s && sb->len + 1 < sb->cap) {
        sb->buf[sb->len++] = *s++;
    }
    if (sb->cap > 0) sb->buf[sb->len] = 0;
}

static void sb_putn(VgStrBuf *sb, const char *s, int n) {
    if (!s || n <= 0) return;
    for (int i = 0; i < n && sb->len + 1 < sb->cap; ++i) {
        sb->buf[sb->len++] = s[i];
    }
    if (sb->cap > 0) sb->buf[sb->len] = 0;
}

static void sb_put_int(VgStrBuf *sb, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_puts(sb, tmp);
}

static void sb_put_pad(VgStrBuf *sb, const char *s, int width) {
    int len = ag_slen(s);
    sb_puts(sb, s);
    for (int i = len; i < width; ++i) sb_putc(sb, ' ');
}

static int vg_is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static vu_u16 vg_get_u16_le(const vu_u8 *p) {
    return (vu_u16)((vu_u16)p[0] | ((vu_u16)p[1] << 8));
}

static vu_u32 vg_get_u32_le(const vu_u8 *p) {
    return (vu_u32)p[0]
         | ((vu_u32)p[1] << 8)
         | ((vu_u32)p[2] << 16)
         | ((vu_u32)p[3] << 24);
}

static void vg_put_u16_le(vu_u8 *p, vu_u16 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
}

static void vg_put_u32_le(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
    p[2] = (vu_u8)((v >> 16) & 0xffu);
    p[3] = (vu_u8)((v >> 24) & 0xffu);
}

static void vg_sha1_bytes_to_hex(const vu_u8 sha[20], char out[41]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 20; ++i) {
        out[i * 2 + 0] = hex[sha[i] >> 4];
        out[i * 2 + 1] = hex[sha[i] & 0x0fu];
    }
    out[40] = 0;
}

static int vg_sha1_bytes_eq(const vu_u8 a[20], const vu_u8 b[20]) {
    return vu_memcmp(a, b, 20u) == 0;
}

static int vg_starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s++ != *prefix++) return 0;
    }
    return 1;
}

static int vg_str_contains(const char *hay, int hlen, const char *needle) {
    int nlen = ag_slen(needle);
    if (nlen == 0) return 1;
    if (nlen > hlen) return 0;
    for (int i = 0; i <= hlen - nlen; ++i) {
        if (vu_memcmp(hay + i, needle, (unsigned long)nlen) == 0) return 1;
    }
    return 0;
}

static const char *vg_basename(const char *path) {
    const char *last = path;
    while (*path) {
        if (*path == '/') last = path + 1;
        ++path;
    }
    return last;
}

static void vg_short_author(const char *author, char *out, int cap) {
    int i = 0;
    while (author && author[i] && author[i] != ' ' && author[i] != '<' && i < cap - 1) {
        out[i] = author[i];
        ++i;
    }
    out[i] = 0;
}

static void vg_fmt_num_pad(char *out, int v, int width) {
    char tmp[16];
    int n = ag_int_str(tmp, v);
    int k = 0;
    for (int i = n; i < width; ++i) out[k++] = ' ';
    for (int i = 0; i < n; ++i) out[k++] = tmp[i];
    out[k] = 0;
}

static unsigned vg_lane_color(int lane) {
    switch (lane & 3) {
    case 0:  return VG_COL_MAIN;
    case 1:  return VG_COL_SSH;
    case 2:  return VG_COL_AUDIO;
    default: return VG_COL_HOTFIX;
    }
}

/* =========================================================================
 * Real Cryptographic SHA-1 (FIPS 180-4)
 * ========================================================================= */

typedef struct {
    vu_u32 h[5];
    vu_u64 total_bytes;
    vu_u8  block[64];
    vu_u32 block_len;
} VgSha1;

static inline vu_u32 vg_rol32(vu_u32 x, unsigned n) {
    return (x << n) | (x >> (32u - n));
}

static void vg_sha1_init(VgSha1 *ctx) {
    ctx->h[0] = 0x67452301u;
    ctx->h[1] = 0xefcdab89u;
    ctx->h[2] = 0x98badcfeu;
    ctx->h[3] = 0x10325476u;
    ctx->h[4] = 0xc3d2e1f0u;
    ctx->total_bytes = 0;
    ctx->block_len = 0;
}

static void vg_sha1_compress(VgSha1 *ctx, const vu_u8 block[64]) {
    vu_u32 w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((vu_u32)block[i * 4 + 0] << 24) |
               ((vu_u32)block[i * 4 + 1] << 16) |
               ((vu_u32)block[i * 4 + 2] << 8)  |
               ((vu_u32)block[i * 4 + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = vg_rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1u);
    }

    vu_u32 a = ctx->h[0];
    vu_u32 b = ctx->h[1];
    vu_u32 c = ctx->h[2];
    vu_u32 d = ctx->h[3];
    vu_u32 e = ctx->h[4];

    for (int i = 0; i < 80; ++i) {
        vu_u32 f, k;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6u;
        }
        vu_u32 temp = vg_rol32(a, 5u) + f + e + k + w[i];
        e = d;
        d = c;
        c = vg_rol32(b, 30u);
        b = a;
        a = temp;
    }

    ctx->h[0] += a;
    ctx->h[1] += b;
    ctx->h[2] += c;
    ctx->h[3] += d;
    ctx->h[4] += e;
}

static void vg_sha1_update(VgSha1 *ctx, const void *data, unsigned long len) {
    const vu_u8 *p = (const vu_u8 *)data;
    ctx->total_bytes += len;
    while (len > 0) {
        unsigned long take = 64u - ctx->block_len;
        if (take > len) take = len;
        vu_memcpy(ctx->block + ctx->block_len, p, take);
        ctx->block_len += (vu_u32)take;
        p += take;
        len -= take;
        if (ctx->block_len == 64u) {
            vg_sha1_compress(ctx, ctx->block);
            ctx->block_len = 0;
        }
    }
}

static void vg_sha1_final(VgSha1 *ctx, vu_u8 digest[20]) {
    vu_u64 total_bits = ctx->total_bytes * 8u;
    vu_u8 pad = 0x80u;
    vg_sha1_update(ctx, &pad, 1u);
    vu_u8 zero = 0u;
    while (ctx->block_len != 56u) {
        vg_sha1_update(ctx, &zero, 1u);
    }
    vu_u8 len_be[8];
    for (int i = 0; i < 8; ++i) {
        len_be[i] = (vu_u8)((total_bits >> (56 - i * 8)) & 0xffu);
    }
    vg_sha1_update(ctx, len_be, 8u);

    for (int i = 0; i < 5; ++i) {
        digest[i * 4 + 0] = (vu_u8)((ctx->h[i] >> 24) & 0xffu);
        digest[i * 4 + 1] = (vu_u8)((ctx->h[i] >> 16) & 0xffu);
        digest[i * 4 + 2] = (vu_u8)((ctx->h[i] >> 8)  & 0xffu);
        digest[i * 4 + 3] = (vu_u8)(ctx->h[i] & 0xffu);
    }
}

static void vg_sha1_hex(const void *data, unsigned long len, char out[41]) {
    static const char hex[] = "0123456789abcdef";
    VgSha1 ctx;
    vu_u8 digest[20];
    vg_sha1_init(&ctx);
    vg_sha1_update(&ctx, data, len);
    vg_sha1_final(&ctx, digest);
    for (int i = 0; i < 20; ++i) {
        out[i * 2 + 0] = hex[digest[i] >> 4];
        out[i * 2 + 1] = hex[digest[i] & 0x0fu];
    }
    out[40] = 0;
}

/* =========================================================================
 * Repository Data Model
 * ========================================================================= */

typedef struct {
    char        path[64];
    char        status;         /* 'A', 'M', 'D' */
    const char *old_text;       /* Before snapshot (NUL-terminated) */
    const char *new_text;       /* After snapshot (NUL-terminated) */
    const char *raw_patch;      /* Optional prebuilt unified diff (for live .vgit) */
    int         added;
    int         deleted;
} VgFileChange;

typedef struct {
    char         sha[41];
    char         tree_sha[41];
    char         subject[88];
    char         author[48];
    char         date[24];
    char         branch[28];
    int          parent1;       /* Commit index or -1 */
    int          parent2;       /* Second parent index for merge, or -1 */
    char         p1_ref[41];    /* Temp parent SHA during live parse */
    char         p2_ref[41];
    int          lane;          /* Assigned metro rail [0..VG_MAX_LANES-1] */
    int          file_count;
    VgFileChange files[VG_MAX_FILES_PER_COMMIT];
    int          total_add;
    int          total_del;
} VgCommit;

typedef struct {
    char name[28];
    int  tip;                   /* Commit index */
    int  lane;                  /* Metro rail index */
    int  is_head;
    int  ahead;                 /* Relative to primary branch (main) */
    int  behind;
    int  merged;
} VgBranch;

typedef struct {
    char name[24];
    int  commit;                /* Commit index */
    char tagger[32];
    char date[20];
    char note[80];
} VgTag;

typedef struct {
    char        path[64];
    char        status;         /* 'A', 'M', 'D', '?' */
    int         staged;         /* 1 = staged in index, 0 = working tree */
    int         from_vibefs;    /* 1 = probed live from /home/user */
    long        file_bytes;     /* Byte size if from VibeFS */
    const char *old_text;
    const char *new_text;
    const char *preview;
} VgWorkFile;

typedef struct {
    char       name[40];
    int        is_live;         /* 1 = loaded from /home/user/.vgit*, 0 = demo */
    char       source_path[96];
    int        head_commit;
    int        head_branch;
    int        commit_count;
    VgCommit   commits[VG_MAX_COMMITS];
    int        branch_count;
    VgBranch   branches[VG_MAX_BRANCHES];
    int        tag_count;
    VgTag      tags[VG_MAX_TAGS];
    int        work_count;
    VgWorkFile work[VG_MAX_WORK_FILES];
    int        live_probed_paths;
    int        live_found_files;
} VgRepo;

/* Diff Engine Structures */
typedef struct {
    const char *text;
    int         len;
    vu_u32      hash;
} VgLine;

typedef struct {
    VgLine lines[VG_DIFF_MAX_LINES];
    int    count;
} VgDoc;

typedef struct {
    int  kind;                  /* VG_UNI_* */
    int  old_ln;
    int  new_ln;
    char text[VG_LINE_BUF_CAP];
} VgUniLine;

typedef struct {
    int  kind;                  /* VG_SPL_* */
    int  left_ln;
    int  right_ln;
    char left[VG_LINE_BUF_CAP];
    char right[VG_LINE_BUF_CAP];
} VgSplitRow;

/* =========================================================================
 * Global Application State
 * ========================================================================= */

static VgRepo        g_repo;
static int           g_tab             = VG_TAB_GRAPH;
static int           g_diff_mode       = VG_DIFF_UNIFIED;
static int           g_sel_commit      = 0;
static int           g_sel_file        = 0;
static int           g_graph_scroll    = 0;
static int           g_diff_scroll     = 0;
static int           g_diff_hscroll    = 0;
static int           g_branch_filter   = -1; /* -1 = All, >=0 = branch index */
static int           g_sel_work        = 0;
static int           g_sel_branch      = 0;
static int           g_sel_tag         = 0;
static int           g_sel_cmd         = 0;
static int           g_force_demo      = 0;

/* Visible commit indices after branch filter */
static int           g_vis_commits[VG_MAX_COMMITS];
static int           g_vis_count       = 0;

/* Dynamically allocated workspaces (zero heavy BSS bloat) */
static short        *g_dp              = (short *)0;
static VgUniLine    *g_uni             = (VgUniLine *)0;
static int           g_uni_count       = 0;
static VgSplitRow   *g_split           = (VgSplitRow *)0;
static int           g_split_count     = 0;
static char         *g_text_pool       = (char *)0;
static unsigned      g_text_pool_used  = 0;
typedef struct {
    vu_u8       sha1[20];
    const char *text;
    vu_u32      size;
} VgPackBlob;

typedef struct {
    char  path[64];
    vu_u8 sha1[20];
} VgPackFileRef;

typedef struct {
    vu_u8  sha1[20];
    vu_u8  tree_sha1[20];
    vu_u8  has_parent;
    vu_u8  parent[20];
    vu_u32 ts_ms;
    char   author[48];
    char   msg[88];
    vu_u16 first_file;
    vu_u16 file_count;
} VgPackCommit;

typedef struct {
    char  name[28];
    vu_u8 has_commit;
    vu_u8 commit[20];
} VgPackBranch;

typedef struct {
    char  name[24];
    vu_u8 commit[20];
} VgPackTag;

typedef struct {
    VgPackBlob    blobs[128];
    VgPackCommit  commits[64];
    VgPackFileRef cfiles[512];
    VgPackBranch  branches[32];
    VgPackTag     tags[32];
    VgPackFileRef index[64];
} VgPackScratch;

static char         *g_export_buf      = (char *)0;
static char         *g_live_io_buf     = (char *)0;
static VgPackScratch *g_pack_scratch   = (VgPackScratch *)0;
static int           g_diff_cur_add    = 0;
static int           g_diff_cur_del    = 0;

/* Toast feedback banner */
static char          g_toast[96];
static unsigned      g_toast_color     = AG_OK;
static unsigned      g_toast_until     = 0;

/* Optional CLI repo path */
static char          g_cli_repo_path[128];

/* =========================================================================
 * Workspace Allocator & Text Pool
 * ========================================================================= */

static int vg_alloc_workspace(void) {
    if (!g_dp) {
        g_dp = (short *)vibe_alloc((unsigned)(VG_DIFF_DP_STRIDE * VG_DIFF_DP_STRIDE * (int)sizeof(short)));
        if (!g_dp) return -VIBE_ENOMEM;
    }
    if (!g_uni) {
        g_uni = (VgUniLine *)vibe_alloc((unsigned)(VG_MAX_UNI_LINES * (int)sizeof(VgUniLine)));
        if (!g_uni) return -VIBE_ENOMEM;
    }
    if (!g_split) {
        g_split = (VgSplitRow *)vibe_alloc((unsigned)(VG_MAX_SPLIT_ROWS * (int)sizeof(VgSplitRow)));
        if (!g_split) return -VIBE_ENOMEM;
    }
    if (!g_text_pool) {
        g_text_pool = (char *)vibe_alloc(VG_TEXT_POOL_CAP);
        if (!g_text_pool) return -VIBE_ENOMEM;
    }
    if (!g_export_buf) {
        g_export_buf = (char *)vibe_alloc(VG_EXPORT_CAP);
        if (!g_export_buf) return -VIBE_ENOMEM;
    }
    if (!g_live_io_buf) {
        g_live_io_buf = (char *)vibe_alloc(VG_LIVE_IO_CAP);
        if (!g_live_io_buf) return -VIBE_ENOMEM;
    }
    if (!g_pack_scratch) {
        g_pack_scratch = (VgPackScratch *)vibe_alloc((unsigned)sizeof(VgPackScratch));
        if (!g_pack_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static const char *vg_pool_dup_n(const char *s, int n) {
    if (!g_text_pool || !s || n < 0) return "";
    if (g_text_pool_used + (unsigned)n + 1u > VG_TEXT_POOL_CAP) return "";
    char *dst = g_text_pool + g_text_pool_used;
    for (int i = 0; i < n; ++i) dst[i] = s[i];
    dst[n] = 0;
    g_text_pool_used += (unsigned)n + 1u;
    return dst;
}

static void vg_set_toast(const char *msg, unsigned col, unsigned now_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_color = col;
    g_toast_until = now_ms + 3200u;
}

/* =========================================================================
 * Exact LCS Line-Diff Engine (Unified + Side-by-Side Split)
 * ========================================================================= */

static vu_u32 vg_hash_line(const char *s, int len) {
    vu_u32 h = 2166136261u;
    for (int i = 0; i < len; ++i) {
        h ^= (vu_u8)s[i];
        h *= 16777619u;
    }
    return h;
}

static void vg_split_lines(const char *text, VgDoc *doc) {
    doc->count = 0;
    if (!text || !text[0]) return;
    const char *p = text;
    while (*p && doc->count < VG_DIFF_MAX_LINES) {
        const char *start = p;
        while (*p && *p != '\n') ++p;
        int len = (int)(p - start);
        if (len > 0 && start[len - 1] == '\r') --len;
        doc->lines[doc->count].text = start;
        doc->lines[doc->count].len  = len;
        doc->lines[doc->count].hash = vg_hash_line(start, len);
        doc->count++;
        if (*p == '\n') ++p;
    }
}

static int vg_lines_equal(const VgLine *a, const VgLine *b) {
    if (a->len != b->len || a->hash != b->hash) return 0;
    return vu_memcmp(a->text, b->text, (unsigned long)a->len) == 0;
}

static void vg_copy_line_text(char *dst, int cap, const char *src, int len) {
    int k = 0;
    for (int i = 0; i < len && k < cap - 1; ++i) {
        char c = src[i];
        if (c == '\t') {
            int sp = 4 - (k & 3);
            while (sp-- > 0 && k < cap - 1) dst[k++] = ' ';
        } else if ((unsigned char)c >= 32u && (unsigned char)c <= 126u) {
            dst[k++] = c;
        } else {
            dst[k++] = ' ';
        }
    }
    dst[k] = 0;
}

/* Raw diff op sequence */
typedef struct {
    int kind;   /* 0=EQ, 1=DEL, 2=ADD */
    int a_idx;
    int b_idx;
} VgRawOp;

static VgRawOp g_raw_ops[VG_DIFF_MAX_LINES * 2];

static void vg_diff_compute_texts(const char *old_text, const char *new_text,
                                  int build_views, int *out_add, int *out_del) {
    VgDoc da, db;
    vg_split_lines(old_text, &da);
    vg_split_lines(new_text, &db);

    int na = da.count;
    int nb = db.count;
    int stride = nb + 1;

    /* Bottom-up exact LCS DP table */
    for (int j = 0; j <= nb; ++j) g_dp[na * stride + j] = 0;
    for (int i = na - 1; i >= 0; --i) {
        g_dp[i * stride + nb] = 0;
        for (int j = nb - 1; j >= 0; --j) {
            if (vg_lines_equal(&da.lines[i], &db.lines[j])) {
                g_dp[i * stride + j] = (short)(1 + g_dp[(i + 1) * stride + (j + 1)]);
            } else {
                short d1 = g_dp[(i + 1) * stride + j];
                short d2 = g_dp[i * stride + (j + 1)];
                g_dp[i * stride + j] = d1 >= d2 ? d1 : d2;
            }
        }
    }

    int raw_n = 0;
    int adds = 0, dels = 0;
    int ia = 0, ib = 0;
    while ((ia < na || ib < nb) && raw_n < VG_DIFF_MAX_LINES * 2) {
        if (ia < na && ib < nb && vg_lines_equal(&da.lines[ia], &db.lines[ib])) {
            g_raw_ops[raw_n].kind = 0;
            g_raw_ops[raw_n].a_idx = ia;
            g_raw_ops[raw_n].b_idx = ib;
            raw_n++;
            ia++; ib++;
        } else if (ia < na && (ib == nb || g_dp[(ia + 1) * stride + ib] >= g_dp[ia * stride + (ib + 1)])) {
            g_raw_ops[raw_n].kind = 1;
            g_raw_ops[raw_n].a_idx = ia;
            g_raw_ops[raw_n].b_idx = -1;
            raw_n++;
            ia++;
            dels++;
        } else {
            g_raw_ops[raw_n].kind = 2;
            g_raw_ops[raw_n].a_idx = -1;
            g_raw_ops[raw_n].b_idx = ib;
            raw_n++;
            ib++;
            adds++;
        }
    }

    if (out_add) *out_add = adds;
    if (out_del) *out_del = dels;
    if (!build_views) return;

    g_uni_count = 0;
    g_split_count = 0;
    g_diff_cur_add = adds;
    g_diff_cur_del = dels;

    /* 1. Build Side-by-Side Split Diff rows (pair adjacent DEL+ADD as MOD) */
    int r = 0;
    while (r < raw_n && g_split_count < VG_MAX_SPLIT_ROWS) {
        if (g_raw_ops[r].kind == 0) {
            VgSplitRow *sr = &g_split[g_split_count++];
            sr->kind = VG_SPL_EQ;
            sr->left_ln  = g_raw_ops[r].a_idx + 1;
            sr->right_ln = g_raw_ops[r].b_idx + 1;
            vg_copy_line_text(sr->left, VG_LINE_BUF_CAP,
                              da.lines[g_raw_ops[r].a_idx].text,
                              da.lines[g_raw_ops[r].a_idx].len);
            ag_scpy(sr->right, sr->left, VG_LINE_BUF_CAP);
            r++;
        } else {
            int del_start = r;
            while (r < raw_n && g_raw_ops[r].kind == 1) r++;
            int del_cnt = r - del_start;
            int add_start = r;
            while (r < raw_n && g_raw_ops[r].kind == 2) r++;
            int add_cnt = r - add_start;
            int pair_n = del_cnt > add_cnt ? del_cnt : add_cnt;
            for (int k = 0; k < pair_n && g_split_count < VG_MAX_SPLIT_ROWS; ++k) {
                VgSplitRow *sr = &g_split[g_split_count++];
                int has_d = k < del_cnt;
                int has_a = k < add_cnt;
                if (has_d && has_a) sr->kind = VG_SPL_MOD;
                else if (has_d)     sr->kind = VG_SPL_DEL;
                else                sr->kind = VG_SPL_ADD;
                if (has_d) {
                    int ai = g_raw_ops[del_start + k].a_idx;
                    sr->left_ln = ai + 1;
                    vg_copy_line_text(sr->left, VG_LINE_BUF_CAP, da.lines[ai].text, da.lines[ai].len);
                } else {
                    sr->left_ln = 0;
                    sr->left[0] = 0;
                }
                if (has_a) {
                    int bi = g_raw_ops[add_start + k].b_idx;
                    sr->right_ln = bi + 1;
                    vg_copy_line_text(sr->right, VG_LINE_BUF_CAP, db.lines[bi].text, db.lines[bi].len);
                } else {
                    sr->right_ln = 0;
                    sr->right[0] = 0;
                }
            }
        }
    }

    /* 2. Build Unified Diff with @@ hunk headers & 3 lines of context */
    int i = 0;
    while (i < raw_n && g_uni_count < VG_MAX_UNI_LINES) {
        while (i < raw_n && g_raw_ops[i].kind == 0) i++;
        if (i >= raw_n) break;

        int h_start = i - 3;
        if (h_start < 0) h_start = 0;

        int h_end = i;
        while (h_end < raw_n) {
            while (h_end < raw_n && g_raw_ops[h_end].kind != 0) h_end++;
            int eq_start = h_end;
            while (h_end < raw_n && g_raw_ops[h_end].kind == 0) h_end++;
            if (h_end >= raw_n || (h_end - eq_start) > 6) {
                h_end = eq_start + 3;
                if (h_end > raw_n) h_end = raw_n;
                break;
            }
        }

        /* Calculate old/new hunk start & counts */
        int old_s = 0, old_c = 0, new_s = 0, new_c = 0;
        for (int k = h_start; k < h_end; ++k) {
            if (g_raw_ops[k].kind != 2) {
                if (old_c == 0) old_s = g_raw_ops[k].a_idx + 1;
                old_c++;
            }
            if (g_raw_ops[k].kind != 1) {
                if (new_c == 0) new_s = g_raw_ops[k].b_idx + 1;
                new_c++;
            }
        }

        VgUniLine *hdr = &g_uni[g_uni_count++];
        hdr->kind = VG_UNI_HUNK;
        hdr->old_ln = 0;
        hdr->new_ln = 0;
        VgStrBuf sb;
        sb_init(&sb, hdr->text, VG_LINE_BUF_CAP);
        sb_puts(&sb, "@@ -");
        sb_put_int(&sb, old_s);
        sb_putc(&sb, ',');
        sb_put_int(&sb, old_c);
        sb_puts(&sb, " +");
        sb_put_int(&sb, new_s);
        sb_putc(&sb, ',');
        sb_put_int(&sb, new_c);
        sb_puts(&sb, " @@");

        for (int k = h_start; k < h_end && g_uni_count < VG_MAX_UNI_LINES; ++k) {
            VgUniLine *ul = &g_uni[g_uni_count++];
            if (g_raw_ops[k].kind == 0) {
                ul->kind = VG_UNI_CTX;
                ul->old_ln = g_raw_ops[k].a_idx + 1;
                ul->new_ln = g_raw_ops[k].b_idx + 1;
                vg_copy_line_text(ul->text, VG_LINE_BUF_CAP,
                                  da.lines[g_raw_ops[k].a_idx].text,
                                  da.lines[g_raw_ops[k].a_idx].len);
            } else if (g_raw_ops[k].kind == 1) {
                ul->kind = VG_UNI_DEL;
                ul->old_ln = g_raw_ops[k].a_idx + 1;
                ul->new_ln = 0;
                vg_copy_line_text(ul->text, VG_LINE_BUF_CAP,
                                  da.lines[g_raw_ops[k].a_idx].text,
                                  da.lines[g_raw_ops[k].a_idx].len);
            } else {
                ul->kind = VG_UNI_ADD;
                ul->old_ln = 0;
                ul->new_ln = g_raw_ops[k].b_idx + 1;
                vg_copy_line_text(ul->text, VG_LINE_BUF_CAP,
                                  db.lines[g_raw_ops[k].b_idx].text,
                                  db.lines[g_raw_ops[k].b_idx].len);
            }
        }

        i = h_end;
    }

    if (g_uni_count == 0 && na > 0) {
        for (int k = 0; k < na && g_uni_count < VG_MAX_UNI_LINES; ++k) {
            VgUniLine *ul = &g_uni[g_uni_count++];
            ul->kind = VG_UNI_CTX;
            ul->old_ln = k + 1;
            ul->new_ln = k + 1;
            vg_copy_line_text(ul->text, VG_LINE_BUF_CAP, da.lines[k].text, da.lines[k].len);
        }
    }
}

/* Parse a raw unified diff text (from live .vgit repos) into both views */
static void vg_diff_from_raw_patch(const char *patch, int *out_add, int *out_del) {
    g_uni_count = 0;
    g_split_count = 0;
    int adds = 0, dels = 0;
    int old_ln = 1, new_ln = 1;
    const char *p = patch;

    while (p && *p && g_uni_count < VG_MAX_UNI_LINES) {
        const char *start = p;
        while (*p && *p != '\n') ++p;
        int len = (int)(p - start);
        if (len > 0 && start[len - 1] == '\r') --len;
        if (*p == '\n') ++p;

        if (len == 0) continue;
        VgUniLine *ul = &g_uni[g_uni_count++];
        if (len >= 2 && start[0] == '@' && start[1] == '@') {
            ul->kind = VG_UNI_HUNK;
            ul->old_ln = 0;
            ul->new_ln = 0;
            vg_copy_line_text(ul->text, VG_LINE_BUF_CAP, start, len);
        } else if (start[0] == '+') {
            ul->kind = VG_UNI_ADD;
            ul->old_ln = 0;
            ul->new_ln = new_ln++;
            vg_copy_line_text(ul->text, VG_LINE_BUF_CAP, start + 1, len - 1);
            adds++;
            if (g_split_count < VG_MAX_SPLIT_ROWS) {
                VgSplitRow *sr = &g_split[g_split_count++];
                sr->kind = VG_SPL_ADD;
                sr->left_ln = 0; sr->left[0] = 0;
                sr->right_ln = ul->new_ln;
                ag_scpy(sr->right, ul->text, VG_LINE_BUF_CAP);
            }
        } else if (start[0] == '-') {
            ul->kind = VG_UNI_DEL;
            ul->old_ln = old_ln++;
            ul->new_ln = 0;
            vg_copy_line_text(ul->text, VG_LINE_BUF_CAP, start + 1, len - 1);
            dels++;
            if (g_split_count < VG_MAX_SPLIT_ROWS) {
                VgSplitRow *sr = &g_split[g_split_count++];
                sr->kind = VG_SPL_DEL;
                sr->left_ln = ul->old_ln;
                ag_scpy(sr->left, ul->text, VG_LINE_BUF_CAP);
                sr->right_ln = 0; sr->right[0] = 0;
            }
        } else {
            int skip = (start[0] == ' ') ? 1 : 0;
            ul->kind = VG_UNI_CTX;
            ul->old_ln = old_ln++;
            ul->new_ln = new_ln++;
            vg_copy_line_text(ul->text, VG_LINE_BUF_CAP, start + skip, len - skip);
            if (g_split_count < VG_MAX_SPLIT_ROWS) {
                VgSplitRow *sr = &g_split[g_split_count++];
                sr->kind = VG_SPL_EQ;
                sr->left_ln = ul->old_ln;
                sr->right_ln = ul->new_ln;
                ag_scpy(sr->left, ul->text, VG_LINE_BUF_CAP);
                ag_scpy(sr->right, ul->text, VG_LINE_BUF_CAP);
            }
        }
    }

    g_diff_cur_add = adds;
    g_diff_cur_del = dels;
    if (out_add) *out_add = adds;
    if (out_del) *out_del = dels;
}

static void vg_refresh_active_diff(void) {
    g_uni_count = 0;
    g_split_count = 0;
    g_diff_cur_add = 0;
    g_diff_cur_del = 0;

    if (g_repo.commit_count <= 0) return;
    g_sel_commit = ag_clamp(g_sel_commit, 0, g_repo.commit_count - 1);
    VgCommit *c = &g_repo.commits[g_sel_commit];
    if (c->file_count <= 0) return;
    g_sel_file = ag_clamp(g_sel_file, 0, c->file_count - 1);

    VgFileChange *fc = &c->files[g_sel_file];
    int a = 0, d = 0;
    if (fc->raw_patch && fc->raw_patch[0]) {
        vg_diff_from_raw_patch(fc->raw_patch, &a, &d);
    } else {
        vg_diff_compute_texts(fc->old_text, fc->new_text, 1, &a, &d);
    }
    fc->added = a;
    fc->deleted = d;
}

/* =========================================================================
 * Commit SHA-1 Computation & DAG Lane Layout / Ancestry Engine
 * ========================================================================= */

static void vg_compute_commit_hashes(VgRepo *repo) {
    /* Compute hashes oldest-to-newest so parent hashes exist first */
    for (int i = repo->commit_count - 1; i >= 0; --i) {
        VgCommit *c = &repo->commits[i];

        /* 1. Compute file diff counts & deterministic tree SHA-1 */
        char tree_buf[1024];
        VgStrBuf tsb;
        sb_init(&tsb, tree_buf, (int)sizeof(tree_buf));
        c->total_add = 0;
        c->total_del = 0;
        for (int f = 0; f < c->file_count; ++f) {
            VgFileChange *fc = &c->files[f];
            int fa = 0, fd = 0;
            if (fc->raw_patch && fc->raw_patch[0]) {
                const char *p = fc->raw_patch;
                while (*p) {
                    if (*p == '+' && !(p[1] == '+' && p[2] == '+')) fa++;
                    else if (*p == '-' && !(p[1] == '-' && p[2] == '-')) fd++;
                    while (*p && *p != '\n') ++p;
                    if (*p == '\n') ++p;
                }
            } else {
                vg_diff_compute_texts(fc->old_text, fc->new_text, 0, &fa, &fd);
            }
            fc->added = fa;
            fc->deleted = fd;
            c->total_add += fa;
            c->total_del += fd;

            sb_putc(&tsb, fc->status);
            sb_putc(&tsb, ' ');
            sb_puts(&tsb, fc->path);
            sb_putc(&tsb, ':');
            sb_put_int(&tsb, fa);
            sb_putc(&tsb, '/');
            sb_put_int(&tsb, fd);
            sb_putc(&tsb, '\n');
        }
        vg_sha1_hex(tree_buf, (unsigned long)tsb.len, c->tree_sha);

        /* 2. Compute Git commit object SHA-1 if not already 40-char hex */
        int valid_sha = (ag_slen(c->sha) == 40);
        for (int k = 0; valid_sha && k < 40; ++k) {
            if (!vg_is_hex(c->sha[k])) valid_sha = 0;
        }
        if (!valid_sha) {
            char body[640];
            VgStrBuf bsb;
            sb_init(&bsb, body, (int)sizeof(body));
            sb_puts(&bsb, "tree ");
            sb_puts(&bsb, c->tree_sha);
            sb_putc(&bsb, '\n');
            if (c->parent1 >= 0 && c->parent1 < repo->commit_count) {
                sb_puts(&bsb, "parent ");
                sb_puts(&bsb, repo->commits[c->parent1].sha);
                sb_putc(&bsb, '\n');
            }
            if (c->parent2 >= 0 && c->parent2 < repo->commit_count) {
                sb_puts(&bsb, "parent ");
                sb_puts(&bsb, repo->commits[c->parent2].sha);
                sb_putc(&bsb, '\n');
            }
            sb_puts(&bsb, "author ");
            sb_puts(&bsb, c->author);
            sb_putc(&bsb, ' ');
            sb_puts(&bsb, c->date);
            sb_puts(&bsb, " +0000\n\n");
            sb_puts(&bsb, c->subject);
            sb_putc(&bsb, '\n');

            char obj[704];
            char hdr_len[16];
            ag_int_str(hdr_len, bsb.len);
            int pos = 0;
            const char *pfx = "commit ";
            while (*pfx) obj[pos++] = *pfx++;
            for (int k = 0; hdr_len[k]; ++k) obj[pos++] = hdr_len[k];
            obj[pos++] = 0;
            for (int k = 0; k < bsb.len && pos < (int)sizeof(obj); ++k) obj[pos++] = body[k];
            vg_sha1_hex(obj, (unsigned long)pos, c->sha);
        }
    }
}

/* BFS reachability bitmask in commit DAG (up to 32 commits fits cleanly in vu_u32!) */
static vu_u32 vg_reachable_mask(const VgRepo *repo, int start) {
    if (start < 0 || start >= repo->commit_count) return 0u;
    vu_u32 mask = 0u;
    int queue[VG_MAX_COMMITS];
    int qh = 0, qt = 0;
    queue[qt++] = start;
    mask |= (1u << (unsigned)start);
    while (qh < qt) {
        int u = queue[qh++];
        const VgCommit *c = &repo->commits[u];
        if (c->parent1 >= 0 && c->parent1 < repo->commit_count) {
            vu_u32 b = 1u << (unsigned)c->parent1;
            if (!(mask & b)) { mask |= b; queue[qt++] = c->parent1; }
        }
        if (c->parent2 >= 0 && c->parent2 < repo->commit_count) {
            vu_u32 b = 1u << (unsigned)c->parent2;
            if (!(mask & b)) { mask |= b; queue[qt++] = c->parent2; }
        }
    }
    return mask;
}

static int vg_popcount32(vu_u32 v) {
    int n = 0;
    while (v) { n += (int)(v & 1u); v >>= 1; }
    return n;
}

/* Assign deterministic metro rail lanes [0..VG_MAX_LANES-1] & branch ahead/behind */
static void vg_compute_dag_layout(VgRepo *repo) {
    /* Map well-known branch names to consistent metro rails, or allocate sequentially */
    char lane_names[VG_MAX_LANES][28];
    int  lane_used[VG_MAX_LANES];
    for (int l = 0; l < VG_MAX_LANES; ++l) {
        lane_names[l][0] = 0;
        lane_used[l] = 0;
    }

    for (int b = 0; b < repo->branch_count; ++b) {
        const char *bn = repo->branches[b].name;
        int assigned = -1;
        if (ag_streq(bn, "main") || ag_streq(bn, "master")) assigned = 0;
        else if (vg_str_contains(bn, ag_slen(bn), "ssh")) assigned = 1;
        else if (vg_str_contains(bn, ag_slen(bn), "audio")) assigned = 2;
        else if (vg_str_contains(bn, ag_slen(bn), "hotfix") || vg_str_contains(bn, ag_slen(bn), "boot")) assigned = 3;

        if (assigned < 0 || lane_used[assigned]) {
            assigned = 0;
            for (int l = 0; l < VG_MAX_LANES; ++l) {
                if (!lane_used[l]) { assigned = l; break; }
            }
        }
        lane_used[assigned] = 1;
        ag_scpy(lane_names[assigned], bn, 28);
        repo->branches[b].lane = assigned;
    }

    /* Assign commit lanes from their owning branch name */
    for (int i = 0; i < repo->commit_count; ++i) {
        VgCommit *c = &repo->commits[i];
        int lane = -1;
        for (int b = 0; b < repo->branch_count; ++b) {
            if (ag_streq(c->branch, repo->branches[b].name)) {
                lane = repo->branches[b].lane;
                break;
            }
        }
        if (lane < 0) {
            if (ag_streq(c->branch, "main") || ag_streq(c->branch, "master") || !c->branch[0])
                lane = 0;
            else
                lane = (i % (VG_MAX_LANES - 1)) + 1;
        }
        c->lane = ag_clamp(lane, 0, VG_MAX_LANES - 1);
    }

    /* Compute branch ahead/behind/merged stats relative to primary branch (index 0) */
    vu_u32 main_mask = (repo->branch_count > 0)
        ? vg_reachable_mask(repo, repo->branches[0].tip)
        : 0u;
    for (int b = 0; b < repo->branch_count; ++b) {
        VgBranch *br = &repo->branches[b];
        if (b == 0) {
            br->ahead = 0;
            br->behind = 0;
            br->merged = 0;
        } else {
            vu_u32 bm = vg_reachable_mask(repo, br->tip);
            br->ahead  = vg_popcount32(bm & ~main_mask);
            br->behind = vg_popcount32(main_mask & ~bm);
            br->merged = (br->ahead == 0 && (main_mask & (1u << (unsigned)br->tip))) ? 1 : 0;
        }
    }
}

static void vg_rebuild_visible_commits(void) {
    g_vis_count = 0;
    if (g_branch_filter < 0 || g_branch_filter >= g_repo.branch_count) {
        for (int i = 0; i < g_repo.commit_count; ++i) {
            g_vis_commits[g_vis_count++] = i;
        }
    } else {
        vu_u32 mask = vg_reachable_mask(&g_repo, g_repo.branches[g_branch_filter].tip);
        for (int i = 0; i < g_repo.commit_count; ++i) {
            if (mask & (1u << (unsigned)i)) {
                g_vis_commits[g_vis_count++] = i;
            }
        }
    }
    if (g_vis_count == 0 && g_repo.commit_count > 0) {
        g_vis_commits[g_vis_count++] = 0;
    }

    /* Ensure selected commit is visible */
    int found = 0;
    for (int i = 0; i < g_vis_count; ++i) {
        if (g_vis_commits[i] == g_sel_commit) { found = 1; break; }
    }
    if (!found && g_vis_count > 0) {
        g_sel_commit = g_vis_commits[0];
        g_sel_file = 0;
        g_diff_scroll = 0;
        g_diff_hscroll = 0;
    }

    int max_sc = g_vis_count > VG_GRAPH_VIS ? g_vis_count - VG_GRAPH_VIS : 0;
    g_graph_scroll = ag_clamp(g_graph_scroll, 0, max_sc);
}

static void vg_select_commit(int commit_idx) {
    if (commit_idx < 0 || commit_idx >= g_repo.commit_count) return;
    g_sel_commit = commit_idx;
    g_sel_file = 0;
    g_diff_scroll = 0;
    g_diff_hscroll = 0;
    vg_refresh_active_diff();

    /* Keep selected commit scrolled into view */
    for (int i = 0; i < g_vis_count; ++i) {
        if (g_vis_commits[i] == commit_idx) {
            if (i < g_graph_scroll) g_graph_scroll = i;
            if (i >= g_graph_scroll + VG_GRAPH_VIS) g_graph_scroll = i - VG_GRAPH_VIS + 1;
            break;
        }
    }
}

/* =========================================================================
 * Realistic Multi-Branch Demo Repository ("VibeOS Kernel History")
 * ========================================================================= */

static void vg_add_file(VgCommit *c, char status, const char *path,
                        const char *old_text, const char *new_text) {
    if (c->file_count >= VG_MAX_FILES_PER_COMMIT) return;
    VgFileChange *fc = &c->files[c->file_count++];
    vu_memset(fc, 0, sizeof(*fc));
    ag_scpy(fc->path, path, (int)sizeof(fc->path));
    fc->status = status;
    fc->old_text = old_text;
    fc->new_text = new_text;
    fc->raw_patch = (const char *)0;
}

static VgCommit *vg_push_demo_commit(VgRepo *r, const char *branch, int p1, int p2,
                                     const char *author, const char *date, const char *subject) {
    if (r->commit_count >= VG_MAX_COMMITS) return (VgCommit *)0;
    VgCommit *c = &r->commits[r->commit_count++];
    vu_memset(c, 0, sizeof(*c));
    ag_scpy(c->branch, branch, (int)sizeof(c->branch));
    ag_scpy(c->author, author, (int)sizeof(c->author));
    ag_scpy(c->date, date, (int)sizeof(c->date));
    ag_scpy(c->subject, subject, (int)sizeof(c->subject));
    c->parent1 = p1;
    c->parent2 = p2;
    return c;
}

static void vg_load_demo_repo(VgRepo *r) {
    vu_memset(r, 0, sizeof(*r));
    ag_scpy(r->name, "vibeos-kernel", (int)sizeof(r->name));
    ag_scpy(r->source_path, "built-in demo (no /home/user/.vgit*)", (int)sizeof(r->source_path));
    r->is_live = 0;

    VgCommit *c;

    /* 0: HEAD -> main (v2.0) — Merge feature/ssh into main */
    c = vg_push_demo_commit(r, "main", 1, 3, "Ted <ted@vibeos.dev>", "2026-12-25",
                            "Merge branch 'feature/ssh' into main");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/kernel.c",
        "void kernel_net_init(void) {\n"
        "    net_arp_init();\n"
        "    net_tcp_init();\n"
        "    net_http_register();\n"
        "    serial_puts(\"Net: TCP/HTTP ready\\n\");\n"
        "}\n",
        "void kernel_net_init(void) {\n"
        "    net_arp_init();\n"
        "    net_tcp_init();\n"
        "    net_http_register();\n"
        "    net_ssh_register(22);\n"
        "    serial_puts(\"Net: TCP/HTTP/SSHv2 ready\\n\");\n"
        "}\n");
    vg_add_file(c, VG_ST_ADDED, "user/ssh.c",
        "",
        "/* VibeOS Ring-3 SSHv2 Client */\n"
        "#include \"vibe_util.h\"\n"
        "int main(int argc, char **argv) {\n"
        "    if (argc < 2) {\n"
        "        vibe_print(\"usage: ssh user@host\\n\");\n"
        "        return 1;\n"
        "    }\n"
        "    vibe_print(\"ssh: negotiating Curve25519 + ChaCha20...\\n\");\n"
        "    return 0;\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/net/ssh.c",
        "#define SSH_BANNER \"SSH-2.0-VibeSSH_0.9\"\n"
        "int ssh_verify_host(const u8 *pk) {\n"
        "    return pk != NULL;\n"
        "}\n",
        "#define SSH_BANNER \"SSH-2.0-VibeSSH_2.0\"\n"
        "int ssh_verify_host(const u8 *pk, const u8 *sig, u32 len) {\n"
        "    if (!pk || !sig || len == 0) return -1;\n"
        "    return ed25519_verify(pk, sig, len);\n"
        "}\n");

    /* 1: main — canvas blit throughput */
    c = vg_push_demo_commit(r, "main", 5, -1, "Ted <ted@vibeos.dev>", "2026-12-24",
                            "elf64: boost Ring-3 canvas blit throughput");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/canvas.inc",
        "static void canvas_blit_span(u32 *dst, const u32 *src, u32 w) {\n"
        "    for (u32 i = 0; i < w; ++i) {\n"
        "        dst[i] = src[i] & 0x00ffffffu;\n"
        "    }\n"
        "}\n",
        "static void canvas_blit_span(u32 *dst, const u32 *src, u32 w) {\n"
        "    u32 i = 0;\n"
        "    for (; i + 4 <= w; i += 4) {\n"
        "        dst[i+0] = src[i+0] & 0x00ffffffu;\n"
        "        dst[i+1] = src[i+1] & 0x00ffffffu;\n"
        "        dst[i+2] = src[i+2] & 0x00ffffffu;\n"
        "        dst[i+3] = src[i+3] & 0x00ffffffu;\n"
        "    }\n"
        "    for (; i < w; ++i) dst[i] = src[i] & 0x00ffffffu;\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/syscall.c",
        "    case VIBE_CANVAS_BLIT:\n"
        "        if (w > 320 || h > 240) return -VIBE_EINVAL;\n"
        "        return canvas_blit(x, y, w, h, src);\n",
        "    case VIBE_CANVAS_BLIT:\n"
        "        if (w > CANVAS_W || h > CANVAS_H) return -VIBE_EINVAL;\n"
        "        if (x + w > CANVAS_W || y + h > CANVAS_H) return -VIBE_EINVAL;\n"
        "        return canvas_blit(x, y, w, h, src);\n");

    /* 2: feature/audio (UNMERGED ACTIVE TIP — +1 ahead, -4 behind main!) */
    c = vg_push_demo_commit(r, "feature/audio", 9, -1, "Aria <aria@vibeos.dev>", "2026-12-24",
                            "audio: add resonant low-pass biquad filter");
    vg_add_file(c, VG_ST_ADDED, "kernel/audio/biquad.c",
        "",
        "/* Fixed-point Q14 biquad low-pass filter (no FPU) */\n"
        "typedef struct { i32 b0, b1, b2, a1, a2, z1, z2; } Biquad;\n"
        "i32 biquad_step(Biquad *f, i32 x) {\n"
        "    i32 y = ((x * f->b0) >> 14) + f->z1;\n"
        "    f->z1 = ((x * f->b1 - y * f->a1) >> 14) + f->z2;\n"
        "    f->z2 = (x * f->b2 - y * f->a2) >> 14;\n"
        "    return y;\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/audio/mixer.c",
        "static i32 mixer_bus_process(int bus, i32 sample) {\n"
        "    return (sample * bus_vol[bus]) / 100;\n"
        "}\n",
        "static i32 mixer_bus_process(int bus, i32 sample) {\n"
        "    if (bus_lpf_en[bus]) sample = biquad_step(&bus_lpf[bus], sample);\n"
        "    return (sample * bus_vol[bus]) / 100;\n"
        "}\n");

    /* 3: feature/ssh TIP */
    c = vg_push_demo_commit(r, "feature/ssh", 4, -1, "Maya <maya@vibeos.dev>", "2026-12-23",
                            "ssh: add Ed25519 host key verification");
    vg_add_file(c, VG_ST_ADDED, "kernel/net/ed25519.c",
        "",
        "/* Constant-time Ed25519 signature verification */\n"
        "int ed25519_verify(const u8 pk[32], const u8 sig[64], u32 mlen) {\n"
        "    u8 h[64];\n"
        "    if (!pk || !sig || mlen > 65536u) return -1;\n"
        "    sha512_hash_sig(sig, pk, mlen, h);\n"
        "    return ge_double_scalarmult_verify(h, pk, sig);\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/net/ssh.c",
        "static int ssh_kex_finish(SshConn *s) {\n"
        "    s->state = SSH_AUTH;\n"
        "    return 0;\n"
        "}\n",
        "static int ssh_kex_finish(SshConn *s) {\n"
        "    if (ed25519_verify(s->host_pk, s->kex_sig, s->h_len) != 0)\n"
        "        return -VIBE_EACCES;\n"
        "    s->state = SSH_AUTH;\n"
        "    return 0;\n"
        "}\n");

    /* 4: feature/ssh */
    c = vg_push_demo_commit(r, "feature/ssh", 5, -1, "Maya <maya@vibeos.dev>", "2026-12-22",
                            "ssh: implement ChaCha20-Poly1305 transport");
    vg_add_file(c, VG_ST_ADDED, "kernel/net/ssh.c",
        "",
        "/* SSHv2 Binary Packet Protocol */\n"
        "#define SSH_BANNER \"SSH-2.0-VibeSSH_0.9\"\n"
        "int ssh_encrypt_pkt(SshConn *s, u8 *buf, u32 len) {\n"
        "    chacha20_xor(s->tx_key, s->tx_seq, buf, len);\n"
        "    poly1305_mac(s->tx_mac_key, buf, len, buf + len);\n"
        "    s->tx_seq++;\n"
        "    return (int)(len + 16u);\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/net/tcp.c",
        "    if (dst_port == 80) http_on_rx(conn, data, len);\n"
        "    else tcp_send_rst(conn);\n",
        "    if (dst_port == 80) http_on_rx(conn, data, len);\n"
        "    else if (dst_port == 22) ssh_on_rx(conn, data, len);\n"
        "    else tcp_send_rst(conn);\n");

    /* 5: main — Merge hotfix/boot */
    c = vg_push_demo_commit(r, "main", 7, 6, "Ted <ted@vibeos.dev>", "2026-12-21",
                            "Merge branch 'hotfix/boot' into main");
    vg_add_file(c, VG_ST_MODIFIED, "boot/stage2.asm",
        "e820_store:\n"
        "    mov [es:di+20], dword 1\n"
        "    add di, 24\n"
        "    inc word [e820_count]\n"
        "    jmp e820_next\n",
        "e820_store:\n"
        "    cmp word [e820_count], 64\n"
        "    jae e820_done\n"
        "    mov [es:di+20], dword 1\n"
        "    add di, 24\n"
        "    inc word [e820_count]\n"
        "    jmp e820_next\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/paging.c",
        "void x64_map_ram(u64 base, u64 len) {\n"
        "    u64 end = base + len;\n"
        "    map_range(base, end);\n"
        "}\n",
        "void x64_map_ram(u64 base, u64 len) {\n"
        "    if (base >= 0x100000000ULL) return;\n"
        "    u64 end = base + len;\n"
        "    if (end > 0x100000000ULL) end = 0x100000000ULL;\n"
        "    map_range(base, end);\n"
        "}\n");

    /* 6: hotfix/boot TIP */
    c = vg_push_demo_commit(r, "hotfix/boot", 8, -1, "Lin <lin@vibeos.dev>", "2026-12-21",
                            "boot: guard E820 high-mem map above 4 GiB");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/paging.c",
        "    for (u32 i = 0; i < e820_entries; ++i) {\n"
        "        if (e820[i].type == 1)\n"
        "            x64_map_ram(e820[i].base, e820[i].len);\n"
        "    }\n",
        "    for (u32 i = 0; i < e820_entries && i < 64u; ++i) {\n"
        "        if (e820[i].type == 1 && e820[i].base < 0x100000000ULL)\n"
        "            x64_map_ram(e820[i].base, e820[i].len);\n"
        "    }\n");
    vg_add_file(c, VG_ST_MODIFIED, "boot/stage2.asm",
        "    mov ecx, 24\n"
        "    int 0x15\n"
        "    jc e820_done\n",
        "    mov ecx, 24\n"
        "    int 0x15\n"
        "    jc e820_done\n"
        "    cmp eax, 0x534D4150\n"
        "    jne e820_done\n");

    /* 7: main (v1.5) — Merge feature/audio */
    c = vg_push_demo_commit(r, "main", 8, 9, "Ted <ted@vibeos.dev>", "2026-12-19",
                            "Merge branch 'feature/audio' into main");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/abi.h",
        "#define VIBE_SLEEP      8\n"
        "#define VIBE_CANVAS     9\n",
        "#define VIBE_SLEEP      8\n"
        "#define VIBE_CANVAS     9\n"
        "#define VIBE_AUDIO      10 /* multi-track audio & mixer */\n"
        "#define VIBE_AUDIO_BUSES 6u\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/audio/mixer.c",
        "static int master_vol = 75;\n"
        "void audio_set_master(int v) { master_vol = v; }\n",
        "static int master_vol = 80;\n"
        "static int master_mute = 0;\n"
        "void audio_set_master(int v, int mute) {\n"
        "    master_vol = v < 0 ? 0 : (v > 100 ? 100 : v);\n"
        "    master_mute = mute ? 1 : 0;\n"
        "}\n");

    /* 8: main — glass compositor dirty-rect clipping + delete legacy_blit.c */
    c = vg_push_demo_commit(r, "main", 11, -1, "Sam <sam@vibeos.dev>", "2026-12-18",
                            "wm: glass compositor dirty-rect clipping");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/wm/glass.c",
        "void wm_composite_all(void) {\n"
        "    draw_wallpaper(0, 0, fb_w, fb_h);\n"
        "    for (int i = 0; i < win_count; ++i)\n"
        "        draw_window(&wins[i]);\n"
        "    fb_flip_full();\n"
        "}\n",
        "void wm_composite_dirty(Rect r) {\n"
        "    clip_push(r);\n"
        "    draw_wallpaper(r.x, r.y, r.w, r.h);\n"
        "    for (int i = 0; i < win_count; ++i)\n"
        "        if (rect_intersects(wins[i].box, r))\n"
        "            draw_window(&wins[i]);\n"
        "    clip_pop();\n"
        "    fb_flip_rect(r);\n"
        "}\n");
    vg_add_file(c, VG_ST_DELETED, "kernel/wm/legacy_blit.c",
        "/* Deprecated unclipped full-screen VESA copy */\n"
        "void legacy_blit_frame(const u32 *src, u32 *vram, u32 px) {\n"
        "    for (u32 i = 0; i < px; ++i) vram[i] = src[i];\n"
        "}\n",
        "");

    /* 9: feature/audio — 6-bus studio mixer */
    c = vg_push_demo_commit(r, "feature/audio", 10, -1, "Aria <aria@vibeos.dev>", "2026-12-17",
                            "audio: 6-bus studio mixer & peak meters");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/audio/mixer.c",
        "void mixer_render(i16 *out, u32 frames) {\n"
        "    for (u32 i = 0; i < frames; ++i)\n"
        "        out[i] = synth_next();\n"
        "}\n",
        "void mixer_render(i16 *out, u32 frames) {\n"
        "    for (u32 i = 0; i < frames; ++i) {\n"
        "        i32 acc_l = 0, acc_r = 0;\n"
        "        for (u32 b = 0; b < 6u; ++b) {\n"
        "            if (bus_mute[b]) continue;\n"
        "            i32 s = bus_sample(b);\n"
        "            acc_l += (s * pan_l[b]) >> 8;\n"
        "            acc_r += (s * pan_r[b]) >> 8;\n"
        "            peak_update(b, s);\n"
        "        }\n"
        "        out[i*2+0] = clamp_s16(acc_l);\n"
        "        out[i*2+1] = clamp_s16(acc_r);\n"
        "    }\n"
        "}\n");
    vg_add_file(c, VG_ST_ADDED, "user/vibemixer.c",
        "",
        "/* VibeMixer — 6-Bus Studio Audio Console */\n"
        "#include \"art_gfx.h\"\n"
        "int main(void) {\n"
        "    if (ag_init() < 0) return 1;\n"
        "    vibe_audio_set_master(80, 0);\n"
        "    return 0;\n"
        "}\n");

    /* 10: feature/audio — AC97 DMA */
    c = vg_push_demo_commit(r, "feature/audio", 11, -1, "Aria <aria@vibeos.dev>", "2026-12-15",
                            "audio: AC97 DMA ring buffer & PCM synth");
    vg_add_file(c, VG_ST_ADDED, "kernel/audio/ac97.c",
        "",
        "/* Intel ICH AC97 PCI Bus-Master DMA Driver */\n"
        "static Ac97Bdl bdl[32] __attribute__((aligned(8)));\n"
        "int ac97_init(u16 nabm, u16 nam) {\n"
        "    outw(nam + 0x00, 1); /* cold reset */\n"
        "    outl(nabm + 0x10, (u32)bdl);\n"
        "    outb(nabm + 0x1b, 0x01); /* run DMA */\n"
        "    return 1;\n"
        "}\n");
    vg_add_file(c, VG_ST_ADDED, "kernel/audio/mixer.c",
        "",
        "static int master_vol = 75;\n"
        "void audio_set_master(int v) { master_vol = v; }\n"
        "void mixer_render(i16 *out, u32 frames) {\n"
        "    for (u32 i = 0; i < frames; ++i)\n"
        "        out[i] = synth_next();\n"
        "}\n");

    /* 11: main — VFS /home/user sandbox */
    c = vg_push_demo_commit(r, "main", 12, -1, "Ted <ted@vibeos.dev>", "2026-12-12",
                            "vfs: enforce /home/user sandbox on VIBE_SAVE");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/process.inc",
        "static int save_allowed(const char *path) {\n"
        "    return path && path[0] == '/';\n"
        "}\n",
        "static int save_allowed(const char *path) {\n"
        "    if (!native_home_path(path)) return 0;\n"
        "    if (fs_resolve(path) >= 0) return -VIBE_EEXIST;\n"
        "    return 1;\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/fs/vibefs.c",
        "int fs_create_file(const char *p) {\n"
        "    return alloc_node(p, FS_FILE);\n"
        "}\n",
        "int fs_create_file(const char *p) {\n"
        "    if (fs_resolve(p) >= 0) return -1;\n"
        "    if (k_strlen(p) >= FS_PATH_MAX) return -1;\n"
        "    return alloc_node(p, FS_FILE);\n"
        "}\n");

    /* 12: main (v1.0) — Release 1.0 ELF64 loader */
    c = vg_push_demo_commit(r, "main", 13, -1, "Ted <ted@vibeos.dev>", "2026-12-08",
                            "release: VibeOS 1.0 desktop & ELF64 loader");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/x64/elf64.c",
        "int elf64_validate(const Elf64_Ehdr *h) {\n"
        "    return h->e_ident[0] == 0x7f && h->e_ident[1] == 'E';\n"
        "}\n",
        "int elf64_validate(const Elf64_Ehdr *h) {\n"
        "    if (h->e_ident[0] != 0x7f || h->e_ident[1] != 'E') return 0;\n"
        "    if (h->e_ident[2] != 'L'  || h->e_ident[3] != 'F') return 0;\n"
        "    if (h->e_machine != EM_X86_64 || h->e_type != ET_EXEC) return 0;\n"
        "    return 1;\n"
        "}\n");
    vg_add_file(c, VG_ST_ADDED, "docs/RELEASE_1_0.md",
        "",
        "# VibeOS 1.0 Release Notes\n"
        "- Independent 32-bit i386 kernel with 64-bit Ring-3 ELF64 userland\n"
        "- Glass window manager, VibeFS storage, AppFS read-only volume\n"
        "- Built-in Terminal, Files, Editor, and native C/C++23 user tools\n");

    /* 13: main — VibeFS extent table */
    c = vg_push_demo_commit(r, "main", 14, -1, "Sam <sam@vibeos.dev>", "2026-12-03",
                            "fs: implement VibeFS extent allocation table");
    vg_add_file(c, VG_ST_ADDED, "kernel/fs/vibefs.c",
        "",
        "/* VibeFS flat-table extent storage */\n"
        "int fs_create_file(const char *p) {\n"
        "    return alloc_node(p, FS_FILE);\n"
        "}\n"
        "int fs_write_extent(int node, const u8 *buf, u32 sz) {\n"
        "    if (sz > FS_FILE_MAX) return 0;\n"
        "    return ata_write_sectors(fs_dir[node].lba, buf, sz);\n"
        "}\n");
    vg_add_file(c, VG_ST_MODIFIED, "kernel/ata.c",
        "void ata_pio_read(u32 lba, u16 *dst) {\n"
        "    ata_select(lba);\n"
        "    insw(0x1f0, dst, 256);\n"
        "}\n",
        "int ata_pio_read(u32 lba, u16 *dst) {\n"
        "    if (!ata_wait_ready()) return 0;\n"
        "    ata_select(lba);\n"
        "    insw(0x1f0, dst, 256);\n"
        "    return 1;\n"
        "}\n");

    /* 14: main ROOT */
    c = vg_push_demo_commit(r, "main", -1, -1, "Ted <ted@vibeos.dev>", "2026-11-28",
                            "init: bootstrap i386 multiboot kernel & VGA");
    vg_add_file(c, VG_ST_ADDED, "boot/boot.asm",
        "",
        "[bits 16]\n"
        "[org 0x7c00]\n"
        "start:\n"
        "    cli\n"
        "    xor ax, ax\n"
        "    mov ds, ax\n"
        "    mov ss, ax\n"
        "    mov sp, 0x7c00\n"
        "    jmp 0x0000:load_stage2\n");
    vg_add_file(c, VG_ST_ADDED, "kernel/kernel.c",
        "",
        "/* VibeOS Independent x86 Kernel Entry */\n"
        "void kernel_main(u32 boot_magic) {\n"
        "    serial_init();\n"
        "    serial_puts(\"VibeOS booting...\\n\");\n"
        "    vga_init_vesa();\n"
        "    for (;;) { __asm__ volatile(\"hlt\"); }\n"
        "}\n");
    vg_add_file(c, VG_ST_ADDED, "Makefile",
        "",
        "CC := gcc\n"
        "CFLAGS := -m32 -std=gnu99 -ffreestanding -fno-builtin -Wall -Wextra -O2\n"
        "all: build/vibeos.img\n");

    /* Branches */
    r->branch_count = 4;
    ag_scpy(r->branches[0].name, "main", 28);
    r->branches[0].tip = 0; r->branches[0].is_head = 1;
    ag_scpy(r->branches[1].name, "feature/ssh", 28);
    r->branches[1].tip = 3; r->branches[1].is_head = 0;
    ag_scpy(r->branches[2].name, "feature/audio", 28);
    r->branches[2].tip = 2; r->branches[2].is_head = 0;
    ag_scpy(r->branches[3].name, "hotfix/boot", 28);
    r->branches[3].tip = 6; r->branches[3].is_head = 0;

    r->head_commit = 0;
    r->head_branch = 0;

    /* Tags */
    r->tag_count = 3;
    ag_scpy(r->tags[0].name, "v2.0", 24);
    r->tags[0].commit = 0;
    ag_scpy(r->tags[0].tagger, "Ted", 32);
    ag_scpy(r->tags[0].date, "2026-12-25", 20);
    ag_scpy(r->tags[0].note, "SSHv2 transport, ELF64 & ArtCraft Studio", 80);

    ag_scpy(r->tags[1].name, "v1.5", 24);
    r->tags[1].commit = 7;
    ag_scpy(r->tags[1].tagger, "Ted", 32);
    ag_scpy(r->tags[1].date, "2026-12-19", 20);
    ag_scpy(r->tags[1].note, "6-Bus AC97 Audio Mixer & Dirty-Rect WM", 80);

    ag_scpy(r->tags[2].name, "v1.0", 24);
    r->tags[2].commit = 12;
    ag_scpy(r->tags[2].tagger, "Ted", 32);
    ag_scpy(r->tags[2].date, "2026-12-08", 20);
    ag_scpy(r->tags[2].note, "VibeOS Desktop, VibeFS & ELF64 Loader", 80);

    /* Demo working tree items (before VibeFS probe appends live /home/user files) */
    r->work_count = 3;
    ag_scpy(r->work[0].path, "kernel/net/ssh.c", 64);
    r->work[0].status = VG_ST_MODIFIED;
    r->work[0].staged = 1;
    r->work[0].old_text =
        "#define SSH_MAX_CHAN 4\n"
        "static int ssh_timeout_ms = 5000;\n";
    r->work[0].new_text =
        "#define SSH_MAX_CHAN 8\n"
        "static int ssh_timeout_ms = 12000;\n"
        "static int ssh_keepalive = 1;\n";

    ag_scpy(r->work[1].path, "user/vibegit.c", 64);
    r->work[1].status = VG_ST_ADDED;
    r->work[1].staged = 0;
    r->work[1].old_text = "";
    r->work[1].new_text =
        "/* VibeGit Graphical Repository Browser */\n"
        "#include \"art_gfx.h\"\n"
        "/* 640x360 Multi-branch DAG + Diff Studio */\n";

    ag_scpy(r->work[2].path, "kernel/audio/biquad.c", 64);
    r->work[2].status = VG_ST_MODIFIED;
    r->work[2].staged = 0;
    r->work[2].old_text =
        "i32 biquad_clamp(i32 x) { return x; }\n";
    r->work[2].new_text =
        "i32 biquad_clamp(i32 x) {\n"
        "    return x < -32768 ? -32768 : (x > 32767 ? 32767 : x);\n"
        "}\n";

    vg_compute_commit_hashes(r);
    vg_compute_dag_layout(r);
}

/* =========================================================================
 * Live /home/user/.vgit* Parser & VibeFS Working Tree Scanner
 * ========================================================================= */

static int vg_find_commit_by_prefix(const VgRepo *r, const char *prefix) {
    int plen = ag_slen(prefix);
    if (plen < 4) return -1;
    for (int i = 0; i < r->commit_count; ++i) {
        if (vu_strncmp(r->commits[i].sha, prefix, (unsigned long)plen) == 0)
            return i;
    }
    return -1;
}

static int vg_find_or_add_branch(VgRepo *r, const char *name, int tip) {
    for (int i = 0; i < r->branch_count; ++i) {
        if (ag_streq(r->branches[i].name, name)) {
            if (tip >= 0 && r->branches[i].tip < 0) r->branches[i].tip = tip;
            return i;
        }
    }
    if (r->branch_count >= VG_MAX_BRANCHES) return -1;
    int idx = r->branch_count++;
    vu_memset(&r->branches[idx], 0, sizeof(VgBranch));
    ag_scpy(r->branches[idx].name, name, 28);
    r->branches[idx].tip = tip;
    return idx;
}

static void vg_parse_pipe_field(const char **pp, char *dst, int cap) {
    const char *p = *pp;
    int k = 0;
    while (*p && *p != '|' && *p != '\n' && *p != '\r') {
        if (k < cap - 1) dst[k++] = *p;
        ++p;
    }
    dst[k] = 0;
    if (*p == '|') ++p;
    *pp = p;
}

/* Parse a .vgit text manifest (supports structured blocks + pipe-delimited lines) */
static int vg_parse_vgit_buffer(VgRepo *r, const char *buf, int len) {
    int parsed_commits = 0;
    VgCommit *cur = (VgCommit *)0;
    int in_diff = 0;
    int diff_start_off = 0;
    int cur_file_idx = -1;
    char head_ref[48];
    head_ref[0] = 0;

    int pos = 0;
    while (pos < len) {
        int line_start = pos;
        while (pos < len && buf[pos] != '\n') ++pos;
        int line_end = pos;
        if (line_end > line_start && buf[line_end - 1] == '\r') --line_end;
        if (pos < len && buf[pos] == '\n') ++pos;

        int llen = line_end - line_start;
        char line[256];
        int copy_n = llen < 255 ? llen : 255;
        for (int i = 0; i < copy_n; ++i) line[i] = buf[line_start + i];
        line[copy_n] = 0;

        /* Trim leading spaces only for directive checks */
        const char *s = line;
        while (*s == ' ' || *s == '\t') ++s;

        /* Check if leaving a raw diff block */
        if (in_diff) {
            int is_directive =
                vg_starts_with(s, "commit ") || vg_starts_with(s, "COMMIT|") ||
                vg_starts_with(s, "file ")   || vg_starts_with(s, "FILE|")   ||
                vg_starts_with(s, "branch ") || vg_starts_with(s, "BRANCH|") ||
                vg_starts_with(s, "tag ")    || vg_starts_with(s, "TAG|")    ||
                ag_streq(s, "---")           || ag_streq(s, "ENDDIFF");
            if (is_directive) {
                if (cur && cur_file_idx >= 0 && line_start > diff_start_off) {
                    cur->files[cur_file_idx].raw_patch =
                        vg_pool_dup_n(buf + diff_start_off, line_start - diff_start_off);
                }
                in_diff = 0;
                if (ag_streq(s, "---") || ag_streq(s, "ENDDIFF")) continue;
            } else {
                continue;
            }
        }

        if (!*s || *s == '#') continue;

        /* HEAD directive */
        if (vg_starts_with(s, "HEAD ") || vg_starts_with(s, "HEAD:")) {
            const char *v = s + 5;
            while (*v == ' ') ++v;
            if (vg_starts_with(v, "ref: refs/heads/")) v += 16;
            ag_scpy(head_ref, v, (int)sizeof(head_ref));
            continue;
        }
        if (vg_starts_with(s, "ref: refs/heads/")) {
            ag_scpy(head_ref, s + 16, (int)sizeof(head_ref));
            continue;
        }

        /* Compact pipe-delimited commit: COMMIT|sha|parent|branch|author|date|subject */
        if (vg_starts_with(s, "COMMIT|")) {
            if (r->commit_count >= VG_MAX_COMMITS) continue;
            cur = &r->commits[r->commit_count++];
            vu_memset(cur, 0, sizeof(*cur));
            cur->parent1 = -1;
            cur->parent2 = -1;
            cur_file_idx = -1;
            const char *p = s + 7;
            vg_parse_pipe_field(&p, cur->sha, 41);
            vg_parse_pipe_field(&p, cur->p1_ref, 41);
            vg_parse_pipe_field(&p, cur->branch, 28);
            vg_parse_pipe_field(&p, cur->author, 48);
            vg_parse_pipe_field(&p, cur->date, 24);
            vg_parse_pipe_field(&p, cur->subject, 88);
            if (!cur->branch[0]) ag_scpy(cur->branch, "main", 28);
            if (!cur->author[0]) ag_scpy(cur->author, "user", 48);
            if (!cur->date[0])   ag_scpy(cur->date, "2026-12-25", 24);
            if (!cur->subject[0]) ag_scpy(cur->subject, "(commit)", 88);
            parsed_commits++;
            continue;
        }

        /* Pipe-delimited file: FILE|M|path */
        if (vg_starts_with(s, "FILE|") && cur && cur->file_count < VG_MAX_FILES_PER_COMMIT) {
            const char *p = s + 5;
            char st[8], fp[64];
            vg_parse_pipe_field(&p, st, 8);
            vg_parse_pipe_field(&p, fp, 64);
            cur_file_idx = cur->file_count++;
            VgFileChange *fc = &cur->files[cur_file_idx];
            vu_memset(fc, 0, sizeof(*fc));
            fc->status = st[0] ? st[0] : VG_ST_MODIFIED;
            ag_scpy(fc->path, fp, 64);
            continue;
        }

        /* Pipe-delimited stage: STAGE|A|path */
        if (vg_starts_with(s, "STAGE|") && r->work_count < VG_MAX_WORK_FILES) {
            const char *p = s + 6;
            char st[8], fp[64];
            vg_parse_pipe_field(&p, st, 8);
            vg_parse_pipe_field(&p, fp, 64);
            VgWorkFile *wf = &r->work[r->work_count++];
            vu_memset(wf, 0, sizeof(*wf));
            wf->status = st[0] ? st[0] : VG_ST_MODIFIED;
            ag_scpy(wf->path, fp, 64);
            wf->staged = 1;
            continue;
        }

        /* Pipe-delimited branch: BRANCH|name|sha */
        if (vg_starts_with(s, "BRANCH|")) {
            const char *p = s + 7;
            char bn[28], bsha[41];
            vg_parse_pipe_field(&p, bn, 28);
            vg_parse_pipe_field(&p, bsha, 41);
            int tip = vg_find_commit_by_prefix(r, bsha);
            vg_find_or_add_branch(r, bn, tip);
            continue;
        }

        /* Pipe-delimited tag: TAG|name|sha|note */
        if (vg_starts_with(s, "TAG|") && r->tag_count < VG_MAX_TAGS) {
            const char *p = s + 4;
            char tn[24], tsha[41], tnote[80];
            vg_parse_pipe_field(&p, tn, 24);
            vg_parse_pipe_field(&p, tsha, 41);
            vg_parse_pipe_field(&p, tnote, 80);
            VgTag *tg = &r->tags[r->tag_count++];
            vu_memset(tg, 0, sizeof(*tg));
            ag_scpy(tg->name, tn, 24);
            tg->commit = vg_find_commit_by_prefix(r, tsha);
            if (tg->commit < 0) tg->commit = 0;
            ag_scpy(tg->tagger, "user", 32);
            ag_scpy(tg->date, "2026-12-25", 20);
            ag_scpy(tg->note, tnote[0] ? tnote : "Annotated tag", 80);
            continue;
        }

        /* Structured key-value commit block */
        if (vg_starts_with(s, "commit ")) {
            if (r->commit_count >= VG_MAX_COMMITS) continue;
            cur = &r->commits[r->commit_count++];
            vu_memset(cur, 0, sizeof(*cur));
            cur->parent1 = -1;
            cur->parent2 = -1;
            cur_file_idx = -1;
            const char *v = s + 7;
            while (*v == ' ') ++v;
            ag_scpy(cur->sha, v, 41);
            ag_scpy(cur->branch, "main", 28);
            ag_scpy(cur->author, "user <user@vibeos>", 48);
            ag_scpy(cur->date, "2026-12-25", 24);
            ag_scpy(cur->subject, "(no message)", 88);
            parsed_commits++;
            continue;
        }
        if (cur && vg_starts_with(s, "parent2 ")) {
            ag_scpy(cur->p2_ref, s + 8, 41);
            continue;
        }
        if (cur && vg_starts_with(s, "parent ")) {
            if (!cur->p1_ref[0]) ag_scpy(cur->p1_ref, s + 7, 41);
            else if (!cur->p2_ref[0]) ag_scpy(cur->p2_ref, s + 7, 41);
            continue;
        }
        if (cur && vg_starts_with(s, "branch ")) {
            ag_scpy(cur->branch, s + 7, 28);
            continue;
        }
        if (cur && vg_starts_with(s, "author ")) {
            ag_scpy(cur->author, s + 7, 48);
            continue;
        }
        if (cur && vg_starts_with(s, "date ")) {
            ag_scpy(cur->date, s + 5, 24);
            continue;
        }
        if (cur && (vg_starts_with(s, "message ") || vg_starts_with(s, "subject "))) {
            ag_scpy(cur->subject, s + 8, 88);
            continue;
        }
        if (cur && vg_starts_with(s, "tag ") && r->tag_count < VG_MAX_TAGS) {
            VgTag *tg = &r->tags[r->tag_count++];
            vu_memset(tg, 0, sizeof(*tg));
            ag_scpy(tg->name, s + 4, 24);
            tg->commit = r->commit_count - 1;
            ag_scpy(tg->tagger, cur->author, 32);
            ag_scpy(tg->date, cur->date, 20);
            ag_scpy(tg->note, cur->subject, 80);
            continue;
        }
        if (cur && vg_starts_with(s, "file ") && cur->file_count < VG_MAX_FILES_PER_COMMIT) {
            const char *v = s + 5;
            while (*v == ' ') ++v;
            char st = VG_ST_MODIFIED;
            if ((v[0] == 'A' || v[0] == 'M' || v[0] == 'D') && v[1] == ' ') {
                st = v[0];
                v += 2;
                while (*v == ' ') ++v;
            }
            cur_file_idx = cur->file_count++;
            VgFileChange *fc = &cur->files[cur_file_idx];
            vu_memset(fc, 0, sizeof(*fc));
            fc->status = st;
            ag_scpy(fc->path, v, 64);
            continue;
        }
        if (cur && cur_file_idx >= 0 && (ag_streq(s, "diff") || vg_starts_with(s, "@@ "))) {
            in_diff = 1;
            diff_start_off = vg_starts_with(s, "@@ ") ? line_start : pos;
            continue;
        }

        /* Bare pipe-delimited fallback: sha|parent|branch|author|date|subject */
        int pipes = 0;
        for (int i = 0; s[i]; ++i) if (s[i] == '|') ++pipes;
        if (pipes >= 4 && r->commit_count < VG_MAX_COMMITS) {
            cur = &r->commits[r->commit_count++];
            vu_memset(cur, 0, sizeof(*cur));
            cur->parent1 = -1;
            cur->parent2 = -1;
            cur_file_idx = -1;
            const char *p = s;
            vg_parse_pipe_field(&p, cur->sha, 41);
            vg_parse_pipe_field(&p, cur->p1_ref, 41);
            vg_parse_pipe_field(&p, cur->branch, 28);
            vg_parse_pipe_field(&p, cur->author, 48);
            vg_parse_pipe_field(&p, cur->date, 24);
            vg_parse_pipe_field(&p, cur->subject, 88);
            if (!cur->branch[0]) ag_scpy(cur->branch, "main", 28);
            if (!cur->subject[0]) ag_scpy(cur->subject, "(commit)", 88);
            parsed_commits++;
        }
    }

    if (in_diff && cur && cur_file_idx >= 0 && len > diff_start_off) {
        cur->files[cur_file_idx].raw_patch =
            vg_pool_dup_n(buf + diff_start_off, len - diff_start_off);
    }

    /* Resolve parent hashes -> commit indices */
    for (int i = 0; i < r->commit_count; ++i) {
        VgCommit *c = &r->commits[i];
        if (c->p1_ref[0] && !ag_streq(c->p1_ref, "-") && !ag_streq(c->p1_ref, "none")) {
            int p1 = vg_find_commit_by_prefix(r, c->p1_ref);
            if (p1 > i) c->parent1 = p1;
        }
        if (c->p2_ref[0] && !ag_streq(c->p2_ref, "-") && !ag_streq(c->p2_ref, "none")) {
            int p2 = vg_find_commit_by_prefix(r, c->p2_ref);
            if (p2 > i) c->parent2 = p2;
        }
        /* Default linear fallback if no parent specified and not oldest commit */
        if (c->parent1 < 0 && !c->p1_ref[0] && i + 1 < r->commit_count) {
            c->parent1 = i + 1;
        }
        /* Ensure owning branch exists */
        if (c->branch[0]) {
            vg_find_or_add_branch(r, c->branch, i);
        }
    }

    if (r->branch_count == 0 && r->commit_count > 0) {
        vg_find_or_add_branch(r, "main", 0);
    }

    /* Resolve HEAD */
    r->head_branch = 0;
    r->head_commit = 0;
    if (head_ref[0]) {
        for (int b = 0; b < r->branch_count; ++b) {
            if (ag_streq(r->branches[b].name, head_ref)) {
                r->head_branch = b;
                r->head_commit = r->branches[b].tip >= 0 ? r->branches[b].tip : 0;
                break;
            }
        }
    }
    if (r->branch_count > 0) {
        r->branches[r->head_branch].is_head = 1;
    }

    return parsed_commits;
}

typedef struct {
    const vu_u8 *buf;
    unsigned     len;
    unsigned     pos;
    int          err;
} VgPackReader;

static void vg_pr_bytes(VgPackReader *pr, void *dst, unsigned n) {
    if (pr->err || n > pr->len - pr->pos) { pr->err = 1; return; }
    if (n > 0u && dst) vu_memcpy(dst, pr->buf + pr->pos, n);
    pr->pos += n;
}

static vu_u8 vg_pr_u8(VgPackReader *pr) {
    vu_u8 v = 0u;
    vg_pr_bytes(pr, &v, 1u);
    return v;
}

static vu_u16 vg_pr_u16(VgPackReader *pr) {
    vu_u8 t[2];
    t[0] = 0u; t[1] = 0u;
    vg_pr_bytes(pr, t, 2u);
    return vg_get_u16_le(t);
}

static vu_u32 vg_pr_u32(VgPackReader *pr) {
    vu_u8 t[4];
    t[0] = 0u; t[1] = 0u; t[2] = 0u; t[3] = 0u;
    vg_pr_bytes(pr, t, 4u);
    return vg_get_u32_le(t);
}

static void vg_pr_str8_trunc(VgPackReader *pr, char *dst, int cap) {
    unsigned n = vg_pr_u8(pr);
    if (pr->err || n > pr->len - pr->pos) { pr->err = 1; return; }
    int copy = (int)n < cap - 1 ? (int)n : cap - 1;
    for (int i = 0; i < copy; ++i) dst[i] = (char)pr->buf[pr->pos + (unsigned)i];
    if (cap > 0) dst[copy] = 0;
    pr->pos += n;
}

static void vg_pr_str16_trunc(VgPackReader *pr, char *dst, int cap) {
    unsigned n = vg_pr_u16(pr);
    if (pr->err || n > pr->len - pr->pos) { pr->err = 1; return; }
    int copy = (int)n < cap - 1 ? (int)n : cap - 1;
    for (int i = 0; i < copy; ++i) dst[i] = (char)pr->buf[pr->pos + (unsigned)i];
    if (cap > 0) dst[copy] = 0;
    pr->pos += n;
}

static const char *vg_pack_find_blob(const VgPackScratch *ps, unsigned num_blobs, const vu_u8 sha[20]) {
    for (unsigned i = 0u; i < num_blobs; ++i) {
        if (vg_sha1_bytes_eq(ps->blobs[i].sha1, sha)) return ps->blobs[i].text;
    }
    return "";
}

/* Native decoder for /bin/git's "VGIT0001" + IEEE CRC-32 binary pack format.
 * Returns number of commits decoded (>0 on live repo, 0 on valid empty repo, -1 invalid). */
static int vg_parse_vgit_binary_pack(VgRepo *r, const vu_u8 *buf, unsigned total_len) {
    if (!g_pack_scratch || total_len < VG_VGIT_HDR_SIZE) return -1;
    if (vu_memcmp(buf, "VGIT0001", VG_VGIT_MAGIC_LEN) != 0) return -1;

    vu_u32 flags       = vg_get_u32_le(buf + 8u);
    vu_u32 payload_len = vg_get_u32_le(buf + 12u);
    vu_u32 stored_crc  = vg_get_u32_le(buf + 16u);
    vu_u32 revision    = vg_get_u32_le(buf + 20u);

    if (flags != 0u || payload_len > total_len - VG_VGIT_HDR_SIZE ||
        VG_VGIT_HDR_SIZE + payload_len != total_len) {
        return -1;
    }
    if (vu_crc32_update(0u, buf + VG_VGIT_HDR_SIZE, payload_len) != stored_crc) {
        return -1;
    }

    VgPackScratch *ps = g_pack_scratch;
    vu_memset(ps, 0, sizeof(*ps));

    VgPackReader pr;
    pr.buf = buf + VG_VGIT_HDR_SIZE;
    pr.len = payload_len;
    pr.pos = 0u;
    pr.err = 0;

    vu_u8 head_detached = vg_pr_u8(&pr) ? 1u : 0u;
    vu_u8 head_commit_sha[20];
    vu_memset(head_commit_sha, 0, 20u);
    char head_branch[28];
    head_branch[0] = 0;

    if (head_detached) {
        vu_u8 hlen = vg_pr_u8(&pr);
        if (hlen != 20u) return -1;
        vg_pr_bytes(&pr, head_commit_sha, 20u);
    } else {
        vg_pr_str8_trunc(&pr, head_branch, (int)sizeof(head_branch));
    }

    vu_u16 num_blobs    = vg_pr_u16(&pr);
    vu_u16 num_commits  = vg_pr_u16(&pr);
    vu_u16 num_branches = vg_pr_u16(&pr);
    vu_u16 num_tags     = vg_pr_u16(&pr);
    vu_u16 num_index    = vg_pr_u16(&pr);

    if (pr.err || num_blobs > 128u || num_commits > 64u ||
        num_branches > 32u || num_tags > 32u || num_index > 64u) {
        return -1;
    }

    /* 1. Read Blobs into text pool */
    for (unsigned i = 0u; i < num_blobs; ++i) {
        vg_pr_bytes(&pr, ps->blobs[i].sha1, 20u);
        vu_u32 sz = vg_pr_u32(&pr);
        if (pr.err || sz > pr.len - pr.pos) return -1;
        ps->blobs[i].size = sz;
        int take = sz < 16384u ? (int)sz : 16384;
        ps->blobs[i].text = vg_pool_dup_n((const char *)(pr.buf + pr.pos), take);
        pr.pos += sz;
    }

    /* 2. Read Commits & their FileRefs */
    unsigned total_cfiles = 0u;
    for (unsigned i = 0u; i < num_commits; ++i) {
        VgPackCommit *pc = &ps->commits[i];
        vg_pr_bytes(&pr, pc->sha1, 20u);
        vg_pr_bytes(&pr, pc->tree_sha1, 20u);
        pc->has_parent = vg_pr_u8(&pr) ? 1u : 0u;
        vg_pr_bytes(&pr, pc->parent, 20u);
        pc->ts_ms = vg_pr_u32(&pr);
        vg_pr_str8_trunc(&pr, pc->author, (int)sizeof(pc->author));
        vg_pr_str16_trunc(&pr, pc->msg, (int)sizeof(pc->msg));
        pc->file_count = vg_pr_u16(&pr);
        if (pr.err || total_cfiles + pc->file_count > 512u) return -1;
        pc->first_file = (vu_u16)total_cfiles;
        for (unsigned j = 0u; j < pc->file_count; ++j) {
            VgPackFileRef *fr = &ps->cfiles[total_cfiles++];
            vg_pr_str8_trunc(&pr, fr->path, (int)sizeof(fr->path));
            vg_pr_bytes(&pr, fr->sha1, 20u);
            if (pr.err) return -1;
        }
    }

    /* 3. Read Branches */
    for (unsigned i = 0u; i < num_branches; ++i) {
        vg_pr_str8_trunc(&pr, ps->branches[i].name, (int)sizeof(ps->branches[i].name));
        ps->branches[i].has_commit = vg_pr_u8(&pr) ? 1u : 0u;
        vg_pr_bytes(&pr, ps->branches[i].commit, 20u);
        if (pr.err) return -1;
    }

    /* 4. Read Tags */
    for (unsigned i = 0u; i < num_tags; ++i) {
        vg_pr_str8_trunc(&pr, ps->tags[i].name, (int)sizeof(ps->tags[i].name));
        vg_pr_bytes(&pr, ps->tags[i].commit, 20u);
        if (pr.err) return -1;
    }

    /* 5. Read Staged Index */
    for (unsigned i = 0u; i < num_index; ++i) {
        vg_pr_str8_trunc(&pr, ps->index[i].path, (int)sizeof(ps->index[i].path));
        vg_pr_bytes(&pr, ps->index[i].sha1, 20u);
        if (pr.err) return -1;
    }

    if (pr.err || pr.pos != pr.len) return -1;
    if (num_commits == 0u) return 0;

    /* Populate VgRepo newest-first (git.c stores commits oldest-first) */
    unsigned take_n = num_commits < (unsigned)VG_MAX_COMMITS ? num_commits : (unsigned)VG_MAX_COMMITS;
    r->commit_count = (int)take_n;

    for (unsigned dst = 0u; dst < take_n; ++dst) {
        unsigned src_idx = num_commits - 1u - dst;
        const VgPackCommit *pc = &ps->commits[src_idx];
        VgCommit *c = &r->commits[dst];
        vu_memset(c, 0, sizeof(*c));
        vg_sha1_bytes_to_hex(pc->sha1, c->sha);
        vg_sha1_bytes_to_hex(pc->tree_sha1, c->tree_sha);
        ag_scpy(c->author, pc->author[0] ? pc->author : "VibeOS User", (int)sizeof(c->author));
        ag_scpy(c->subject, pc->msg[0] ? pc->msg : "(commit)", (int)sizeof(c->subject));

        /* Format rev + uptime timestamp cleanly */
        VgStrBuf dsb;
        sb_init(&dsb, c->date, (int)sizeof(c->date));
        sb_puts(&dsb, "r");
        sb_put_int(&dsb, (long)revision);
        sb_puts(&dsb, " t+");
        sb_put_int(&dsb, (long)(pc->ts_ms / 1000u));
        sb_putc(&dsb, 's');

        c->parent1 = -1;
        c->parent2 = -1;

        /* Find parent commit in pack (oldest-first index < src_idx) */
        int p_src = -1;
        if (pc->has_parent) {
            for (unsigned k = 0u; k < num_commits; ++k) {
                if (vg_sha1_bytes_eq(ps->commits[k].sha1, pc->parent)) {
                    p_src = (int)k;
                    break;
                }
            }
            if (p_src >= 0 && (unsigned)p_src < num_commits) {
                int p_dst = (int)(num_commits - 1u - (unsigned)p_src);
                if (p_dst > (int)dst && p_dst < (int)take_n) {
                    c->parent1 = p_dst;
                }
            }
        }

        /* Diff commit's FileRef tree against parent's FileRef tree */
        const VgPackCommit *ppc = (p_src >= 0) ? &ps->commits[p_src] : (const VgPackCommit *)0;

        for (unsigned j = 0u; j < pc->file_count && c->file_count < VG_MAX_FILES_PER_COMMIT; ++j) {
            const VgPackFileRef *cf = &ps->cfiles[pc->first_file + j];
            const VgPackFileRef *pf = (const VgPackFileRef *)0;
            if (ppc) {
                for (unsigned k = 0u; k < ppc->file_count; ++k) {
                    if (ag_streq(ps->cfiles[ppc->first_file + k].path, cf->path)) {
                        pf = &ps->cfiles[ppc->first_file + k];
                        break;
                    }
                }
            }
            if (!pf) {
                vg_add_file(c, VG_ST_ADDED, cf->path, "",
                            vg_pack_find_blob(ps, num_blobs, cf->sha1));
            } else if (!vg_sha1_bytes_eq(pf->sha1, cf->sha1)) {
                vg_add_file(c, VG_ST_MODIFIED, cf->path,
                            vg_pack_find_blob(ps, num_blobs, pf->sha1),
                            vg_pack_find_blob(ps, num_blobs, cf->sha1));
            }
        }
        /* Detect deleted files (present in parent, absent in child) */
        if (ppc) {
            for (unsigned k = 0u; k < ppc->file_count && c->file_count < VG_MAX_FILES_PER_COMMIT; ++k) {
                const VgPackFileRef *pf = &ps->cfiles[ppc->first_file + k];
                int still_there = 0;
                for (unsigned j = 0u; j < pc->file_count; ++j) {
                    if (ag_streq(ps->cfiles[pc->first_file + j].path, pf->path)) {
                        still_there = 1;
                        break;
                    }
                }
                if (!still_there) {
                    vg_add_file(c, VG_ST_DELETED, pf->path,
                                vg_pack_find_blob(ps, num_blobs, pf->sha1), "");
                }
            }
        }
        /* Fallback if commit had no diff (e.g. --allow-empty) */
        if (c->file_count == 0 && pc->file_count > 0) {
            const VgPackFileRef *cf = &ps->cfiles[pc->first_file];
            const char *txt = vg_pack_find_blob(ps, num_blobs, cf->sha1);
            vg_add_file(c, VG_ST_MODIFIED, cf->path, txt, txt);
        }
    }

    /* Populate Branches (put main or HEAD branch first for lane 0) */
    r->branch_count = 0;
    int primary_b = -1;
    for (unsigned i = 0u; i < num_branches; ++i) {
        if (ag_streq(ps->branches[i].name, "main") || ag_streq(ps->branches[i].name, "master")) {
            primary_b = (int)i;
            break;
        }
    }
    if (primary_b < 0 && !head_detached && head_branch[0]) {
        for (unsigned i = 0u; i < num_branches; ++i) {
            if (ag_streq(ps->branches[i].name, head_branch)) { primary_b = (int)i; break; }
        }
    }

    for (int pass = 0; pass < 2; ++pass) {
        for (unsigned i = 0u; i < num_branches && r->branch_count < VG_MAX_BRANCHES; ++i) {
            if (pass == 0 && (int)i != primary_b) continue;
            if (pass == 1 && (int)i == primary_b) continue;
            if (!ps->branches[i].has_commit) continue;

            int tip = -1;
            for (unsigned d = 0u; d < take_n; ++d) {
                unsigned s = num_commits - 1u - d;
                if (vg_sha1_bytes_eq(ps->commits[s].sha1, ps->branches[i].commit)) {
                    tip = (int)d;
                    break;
                }
            }
            if (tip < 0) continue;
            VgBranch *br = &r->branches[r->branch_count++];
            vu_memset(br, 0, sizeof(*br));
            ag_scpy(br->name, ps->branches[i].name, (int)sizeof(br->name));
            br->tip = tip;
            br->is_head = (!head_detached && ag_streq(br->name, head_branch)) ? 1 : 0;
        }
    }
    if (r->branch_count == 0) {
        vg_find_or_add_branch(r, head_branch[0] ? head_branch : "main", 0);
        r->branches[0].is_head = !head_detached;
    }

    /* Assign owning branch name to commits by walking from branch tips */
    for (int b = 0; b < r->branch_count; ++b) {
        int cur = r->branches[b].tip;
        int guard = 0;
        while (cur >= 0 && cur < r->commit_count && guard++ < VG_MAX_COMMITS) {
            if (r->commits[cur].branch[0]) break; /* Stop at fork point */
            ag_scpy(r->commits[cur].branch, r->branches[b].name, (int)sizeof(r->commits[cur].branch));
            cur = r->commits[cur].parent1;
        }
    }
    for (int i = 0; i < r->commit_count; ++i) {
        if (!r->commits[i].branch[0]) {
            ag_scpy(r->commits[i].branch, r->branches[0].name, (int)sizeof(r->commits[i].branch));
        }
    }

    /* Resolve HEAD commit & branch */
    r->head_branch = 0;
    r->head_commit = 0;
    if (head_detached) {
        for (unsigned d = 0u; d < take_n; ++d) {
            unsigned s = num_commits - 1u - d;
            if (vg_sha1_bytes_eq(ps->commits[s].sha1, head_commit_sha)) {
                r->head_commit = (int)d;
                break;
            }
        }
    } else {
        for (int b = 0; b < r->branch_count; ++b) {
            if (r->branches[b].is_head) {
                r->head_branch = b;
                r->head_commit = r->branches[b].tip;
                break;
            }
        }
    }

    /* Populate Tags */
    r->tag_count = 0;
    for (unsigned i = 0u; i < num_tags && r->tag_count < VG_MAX_TAGS; ++i) {
        int target = -1;
        for (unsigned d = 0u; d < take_n; ++d) {
            unsigned s = num_commits - 1u - d;
            if (vg_sha1_bytes_eq(ps->commits[s].sha1, ps->tags[i].commit)) {
                target = (int)d;
                break;
            }
        }
        if (target < 0) continue;
        VgTag *tg = &r->tags[r->tag_count++];
        vu_memset(tg, 0, sizeof(*tg));
        ag_scpy(tg->name, ps->tags[i].name, (int)sizeof(tg->name));
        tg->commit = target;
        ag_scpy(tg->tagger, r->commits[target].author, (int)sizeof(tg->tagger));
        ag_scpy(tg->date, r->commits[target].date, (int)sizeof(tg->date));
        ag_scpy(tg->note, r->commits[target].subject, (int)sizeof(tg->note));
    }

    /* Populate Staged Working Tree Status by comparing index against HEAD commit */
    unsigned head_src = num_commits - 1u - (unsigned)r->head_commit;
    const VgPackCommit *hc = (head_src < num_commits) ? &ps->commits[head_src] : (const VgPackCommit *)0;
    for (unsigned i = 0u; i < num_index && r->work_count < VG_MAX_WORK_FILES; ++i) {
        const VgPackFileRef *ix = &ps->index[i];
        const VgPackFileRef *hf = (const VgPackFileRef *)0;
        if (hc) {
            for (unsigned j = 0u; j < hc->file_count; ++j) {
                if (ag_streq(ps->cfiles[hc->first_file + j].path, ix->path)) {
                    hf = &ps->cfiles[hc->first_file + j];
                    break;
                }
            }
        }
        if (!hf || !vg_sha1_bytes_eq(hf->sha1, ix->sha1)) {
            VgWorkFile *wf = &r->work[r->work_count++];
            vu_memset(wf, 0, sizeof(*wf));
            ag_scpy(wf->path, ix->path, (int)sizeof(wf->path));
            wf->status = hf ? VG_ST_MODIFIED : VG_ST_ADDED;
            wf->staged = 1;
            wf->old_text = hf ? vg_pack_find_blob(ps, num_blobs, hf->sha1) : "";
            wf->new_text = vg_pack_find_blob(ps, num_blobs, ix->sha1);
        }
    }

    return (int)take_n;
}

static long vg_read_vgit_file(const char *path, char *dst, unsigned cap) {
    long sz = vibe_file_size(path);
    if (sz <= 0) return sz;
    unsigned want = (unsigned)sz;
    if (want >= cap) want = cap - 1u;
    long got = vibe_pread_file(path, dst, want, 0u);
    if (got < 0) return got;
    dst[got] = 0;
    return got;
}

/* Try loading latest VGIT0001 monotonic revision pack (<base>.31 .. <base>) */
static int vg_try_load_vgit_pack_base(VgRepo *r, const char *base,
                                      int *probed_io, int *found_io) {
    for (int rev = (int)VG_VGIT_MAX_REVS - 1; rev >= 0; --rev) {
        char path[128];
        VgStrBuf sb;
        sb_init(&sb, path, (int)sizeof(path));
        sb_puts(&sb, base);
        if (rev > 0) {
            sb_putc(&sb, '.');
            sb_put_int(&sb, rev);
        }
        (*probed_io)++;
        long sz = vibe_file_size(path);
        if (sz < (long)VG_VGIT_HDR_SIZE || sz > (long)VG_LIVE_IO_CAP) continue;
        long got = vibe_read_file(path, g_live_io_buf, (unsigned)sz);
        if (got != sz) continue;
        (*found_io)++;
        int n = vg_parse_vgit_binary_pack(r, (const vu_u8 *)g_live_io_buf, (unsigned)got);
        if (n > 0) {
            ag_scpy(r->name, vg_basename(base), (int)sizeof(r->name));
            ag_scpy(r->source_path, path, (int)sizeof(r->source_path));
            r->is_live = 1;
            return 1;
        }
    }
    return 0;
}

/* Probe real /home/user VibeFS files for Working Tree & Status visibility */
static void vg_probe_vibefs_working_tree(VgRepo *r) {
    static const char *const probe_paths[] = {
        "/home/user/notes.txt",
        "/home/user/tasks.txt",
        "/home/user/git-log.txt",
        "/home/user/diag.txt",
        "/home/user/vibegit.bmp",
        "/home/user/.vgit"
    };
    int n_paths = (int)(sizeof(probe_paths) / sizeof(probe_paths[0]));
    for (int i = 0; i < n_paths && r->work_count < VG_MAX_WORK_FILES; ++i) {
        long sz = vibe_file_size(probe_paths[i]);
        if (sz < 0) continue;
        int dup = 0;
        for (int j = 0; j < r->work_count; ++j) {
            if (ag_streq(r->work[j].path, probe_paths[i])) { dup = 1; break; }
        }
        if (dup) continue;

        VgWorkFile *wf = &r->work[r->work_count++];
        vu_memset(wf, 0, sizeof(*wf));
        ag_scpy(wf->path, probe_paths[i], 64);
        wf->status = vg_starts_with(probe_paths[i], "/home/user/.vgit") ? VG_ST_MODIFIED : VG_ST_UNTRACK;
        wf->staged = 0;
        wf->from_vibefs = 1;
        wf->file_bytes = sz;

        if (!vg_str_contains(probe_paths[i], ag_slen(probe_paths[i]), ".bmp") &&
            !vg_starts_with(probe_paths[i], "/home/user/.vgit") && sz > 0) {
            char tmp[512];
            unsigned want = sz < 511 ? (unsigned)sz : 511u;
            long got = vibe_pread_file(probe_paths[i], tmp, want, 0u);
            if (got > 0) {
                tmp[got] = 0;
                wf->preview = vg_pool_dup_n(tmp, (int)got);
            }
        }
    }
}

/* Try loading a live .vgit repository from /home/user/.vgit* (or CLI path) */
static int vg_try_load_live_repo(VgRepo *r) {
    static const char *const text_manifests[] = {
        "/home/user/.vgit-log",
        "/home/user/.vgit-commits",
        "/home/user/.vgit-repo",
        "/home/user/.vgit/log"
    };

    vu_memset(r, 0, sizeof(*r));
    g_text_pool_used = 0;
    int probed = 0, found = 0;

    /* 1. Explicit CLI path or -C repo name (try VGIT0001 binary pack first, then text manifest) */
    if (g_cli_repo_path[0]) {
        char base[128];
        if (g_cli_repo_path[0] == '/') {
            ag_scpy(base, g_cli_repo_path, (int)sizeof(base));
        } else {
            VgStrBuf sb;
            sb_init(&sb, base, (int)sizeof(base));
            sb_puts(&sb, "/home/user/");
            sb_puts(&sb, g_cli_repo_path);
            if (!vg_str_contains(g_cli_repo_path, ag_slen(g_cli_repo_path), ".vgit")) {
                sb_puts(&sb, ".vgit");
            }
        }
        if (!vg_try_load_vgit_pack_base(r, base, &probed, &found)) {
            probed++;
            long got = vg_read_vgit_file(g_cli_repo_path, g_live_io_buf, VG_LIVE_IO_CAP);
            if (got > 0) {
                found++;
                if (vg_parse_vgit_binary_pack(r, (const vu_u8 *)g_live_io_buf, (unsigned)got) > 0 ||
                    vg_parse_vgit_buffer(r, g_live_io_buf, (int)got) > 0) {
                    ag_scpy(r->name, vg_basename(g_cli_repo_path), (int)sizeof(r->name));
                    ag_scpy(r->source_path, g_cli_repo_path, (int)sizeof(r->source_path));
                    r->is_live = 1;
                }
            }
        }
    }

    /* 2. Native /bin/git binary pack revisions: /home/user/.vgit.31 .. /home/user/.vgit */
    if (!r->is_live) {
        vg_try_load_vgit_pack_base(r, "/home/user/.vgit", &probed, &found);
    }

    /* 3. Text manifest fallback (/home/user/.vgit-log, .vgit-commits, etc.) */
    int n_man = (int)(sizeof(text_manifests) / sizeof(text_manifests[0]));
    for (int i = 0; i < n_man && !r->is_live; ++i) {
        probed++;
        long got = vg_read_vgit_file(text_manifests[i], g_live_io_buf, VG_LIVE_IO_CAP);
        if (got > 0) {
            found++;
            if (vg_parse_vgit_buffer(r, g_live_io_buf, (int)got) > 0) {
                ag_scpy(r->name, "user-vgit-repo", (int)sizeof(r->name));
                ag_scpy(r->source_path, text_manifests[i], (int)sizeof(r->source_path));
                r->is_live = 1;
            }
        }
    }

    if (r->is_live) {
        vg_compute_commit_hashes(r);
        vg_compute_dag_layout(r);
        r->live_probed_paths = probed;
        r->live_found_files = found;
        vg_probe_vibefs_working_tree(r);
        return 1;
    }

    /* Graceful fallback to rich multi-branch VibeOS Kernel History demo */
    vg_load_demo_repo(r);
    r->live_probed_paths = probed;
    r->live_found_files = found;
    vg_probe_vibefs_working_tree(r);
    return 0;
}

static void vg_load_repository(int force_demo) {
    if (force_demo) {
        g_text_pool_used = 0;
        vg_load_demo_repo(&g_repo);
        vg_probe_vibefs_working_tree(&g_repo);
    } else {
        vg_try_load_live_repo(&g_repo);
    }
    g_branch_filter = -1;
    g_sel_commit = g_repo.head_commit;
    g_sel_file = 0;
    g_graph_scroll = 0;
    g_diff_scroll = 0;
    g_diff_hscroll = 0;
    g_sel_work = 0;
    g_sel_branch = g_repo.head_branch;
    g_sel_tag = 0;
    vg_rebuild_visible_commits();
    vg_refresh_active_diff();
}

/* =========================================================================
 * Custom Studio Graphics Helpers (Clipped Metro Rails, Pills, Bars)
 * ========================================================================= */

static void vg_px_clip(int x, int y, int cx0, int cy0, int cx1, int cy1, unsigned rgb) {
    if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) {
        ag_px(x, y, rgb);
    }
}

static void vg_rect_clip(int x, int y, int w, int h, int cx0, int cy0, int cx1, int cy1, unsigned rgb) {
    int x0 = ag_max(x, cx0), y0 = ag_max(y, cy0);
    int x1 = ag_min(x + w, cx1), y1 = ag_min(y + h, cy1);
    if (x0 < x1 && y0 < y1) {
        ag_rect(x0, y0, x1 - x0, y1 - y0, rgb);
    }
}

static void vg_line2_clip(int x0, int y0, int x1, int y1,
                          int cx0, int cy0, int cx1, int cy1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vg_px_clip(x0, y0, cx0, cy0, cx1, cy1, rgb);
        vg_px_clip(x0 + 1, y0, cx0, cy0, cx1, cy1, rgb);
        vg_px_clip(x0, y0 + 1, cx0, cy0, cx1, cy1, ag_blend(VG_BG_DEEP, rgb, 180));
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Draw a smooth metro-style DAG connector between two commit nodes */
static void vg_draw_metro_edge(int x_child, int y_child, int x_parent, int y_parent,
                               int cy0, int cy1, unsigned col) {
    int cx0 = VG_GRAPH_X + 1;
    int cx1 = VG_GRAPH_X + VG_GRAPH_W - 12;

    if (y_parent < cy0 - 16 || y_child > cy1 + 16) return;

    if (x_child == x_parent) {
        vg_rect_clip(x_child, y_child, 2, y_parent - y_child, cx0, cy0, cx1, cy1, col);
        return;
    }

    if (x_child < x_parent) {
        /* Merge rail: child (left/main) curves smoothly right onto branch rail, then straight down */
        int bend_y = y_child + 11;
        if (bend_y > y_parent) bend_y = y_parent;
        int mid_x = (x_child + x_parent) / 2;
        int mid_y = y_child + (bend_y - y_child) / 3;
        vg_line2_clip(x_child, y_child, mid_x, mid_y, cx0, cy0, cx1, cy1, col);
        vg_line2_clip(mid_x, mid_y, x_parent, bend_y, cx0, cy0, cx1, cy1, col);
        if (y_parent > bend_y) {
            vg_rect_clip(x_parent, bend_y, 2, y_parent - bend_y, cx0, cy0, cx1, cy1, col);
        }
    } else {
        /* Fork rail: child (branch lane) runs straight down, then curves smoothly left into parent */
        int bend_y = y_parent - 11;
        if (bend_y < y_child) bend_y = y_child;
        if (bend_y > y_child) {
            vg_rect_clip(x_child, y_child, 2, bend_y - y_child, cx0, cy0, cx1, cy1, col);
        }
        int mid_x = (x_child + x_parent) / 2;
        int mid_y = y_parent - (y_parent - bend_y) / 3;
        vg_line2_clip(x_child, bend_y, mid_x, mid_y, cx0, cy0, cx1, cy1, col);
        vg_line2_clip(mid_x, mid_y, x_parent, y_parent, cx0, cy0, cx1, cy1, col);
    }
}

/* Draw a sleek rounded-corner capsule pill; returns width consumed (incl. gap) */
static int vg_pill(int x, int y, int max_x, const char *text, unsigned col, int filled) {
    int tw = ag_slen(text) * 6;
    int pw = tw + 8;
    if (x + pw > max_x) return 0;
    unsigned bg = filled ? ag_blend(VG_BG_DEEP, col, 95) : ag_blend(VG_BG_DEEP, col, 48);
    unsigned fg = filled ? 0xffffffu : ag_blend(0xffffffu, col, 90);
    ag_rect(x + 1, y, pw - 2, 11, bg);
    ag_rect(x, y + 1, pw, 9, bg);
    ag_rect(x + 1, y, pw - 2, 1, col);
    ag_rect(x + 1, y + 10, pw - 2, 1, col);
    ag_rect(x, y + 1, 1, 9, col);
    ag_rect(x + pw - 1, y + 1, 1, 9, col);
    ag_text(x + 4, y + 2, text, fg);
    return pw + 4;
}

/* Draw compact 5-block proportional +add / -del diffstat meter */
static void vg_diffstat_bar(int x, int y, int add, int del) {
    int total = add + del;
    int g_blocks = 0, r_blocks = 0;
    if (total > 0) {
        g_blocks = (add * 5 + total / 2) / total;
        if (add > 0 && g_blocks == 0) g_blocks = 1;
        if (del > 0 && g_blocks == 5) g_blocks = 4;
        r_blocks = del > 0 ? 5 - g_blocks : 0;
        if (add == 0) g_blocks = 0;
        if (g_blocks + r_blocks > 5) r_blocks = 5 - g_blocks;
    }
    for (int i = 0; i < 5; ++i) {
        unsigned col = VG_BG_PANEL2;
        if (i < g_blocks) col = VG_DIFF_ADD_BAR;
        else if (i < g_blocks + r_blocks) col = VG_DIFF_DEL_BAR;
        ag_rect(x + i * 4, y, 3, 5, col);
    }
}

/* Draw interactive vertical scrollbar; returns new scroll offset if clicked */
static int vg_scrollbar(int x, int y, int w, int h, int scroll, int vis, int total,
                        int clicked, int mx, int my, int *changed) {
    ag_panel(x, y, w, h, VG_BG_WELL, VG_LINE_DIM);
    int max_sc = total > vis ? total - vis : 0;
    if (max_sc <= 0) {
        ag_rect(x + 2, y + 2, w - 4, h - 4, VG_BG_PANEL2);
        return 0;
    }
    int track_h = h - 4;
    int thumb_h = (vis * track_h) / total;
    if (thumb_h < 14) thumb_h = 14;
    if (thumb_h > track_h) thumb_h = track_h;
    int thumb_y = y + 2 + ((track_h - thumb_h) * scroll) / max_sc;
    ag_rect(x + 2, thumb_y, w - 4, thumb_h, VG_LINE_HI);
    ag_rect(x + 3, thumb_y + 1, w - 6, 1, AG_ACCENT);

    if (clicked && ag_hit(mx, my, x, y, w, h)) {
        int rel = ag_clamp(my - (y + 2) - thumb_h / 2, 0, ag_max(track_h - thumb_h, 1));
        int ns = (rel * max_sc + ag_max(track_h - thumb_h, 1) / 2) / ag_max(track_h - thumb_h, 1);
        ns = ag_clamp(ns, 0, max_sc);
        if (ns != scroll && changed) *changed = 1;
        return ns;
    }
    return scroll;
}

/* Draw tiny Git branch glyph in topbar */
static void vg_draw_git_logo(int x, int y) {
    ag_rect(x + 2, y + 3, 2, 10, VG_COL_MAIN);
    ag_line(x + 3, y + 9, x + 9, y + 5, VG_COL_SSH);
    ag_line(x + 4, y + 9, x + 10, y + 5, VG_COL_SSH);
    ag_fill_circle(x + 3, y + 3, 2, VG_COL_MAIN);
    ag_fill_circle(x + 3, y + 12, 2, VG_COL_MAIN);
    ag_fill_circle(x + 10, y + 4, 2, VG_COL_SSH);
}

/* =========================================================================
 * Chrome: Topbar & Status Bar
 * ========================================================================= */

static void vg_draw_topbar(int clicked, int mx, int my, int *changed,
                           int *want_reload, int *want_log, int *want_bmp) {
    ag_grad_h(0, 0, AG_W, VG_TOP_H, 0x111826u, 0x1a253du);
    ag_rect(0, VG_TOP_H - 1, AG_W, 1, VG_LINE_DIM);

    vg_draw_git_logo(6, 4);
    ag_text(22, 8, "VibeGit", AG_TEXT);
    ag_text_clip(70, 8, 146, g_repo.name, AG_MUTED);

    /* 3 Interactive Tabs */
    if (ag_button(220, 3, 68, 18, "1 Graph", g_tab == VG_TAB_GRAPH, VG_COL_MAIN, clicked, mx, my)) {
        g_tab = VG_TAB_GRAPH;
        *changed = 1;
    }
    if (ag_button(292, 3, 74, 18, "2 Status", g_tab == VG_TAB_STATUS, VG_COL_SSH, clicked, mx, my)) {
        g_tab = VG_TAB_STATUS;
        *changed = 1;
    }
    if (ag_button(370, 3, 86, 18, "3 Branches", g_tab == VG_TAB_BRANCHES, VG_COL_AUDIO, clicked, mx, my)) {
        g_tab = VG_TAB_BRANCHES;
        *changed = 1;
    }

    /* Live / Demo Repo Indicator */
    unsigned badge_col = g_repo.is_live ? AG_OK : VG_COL_MAIN;
    const char *badge_lbl = g_repo.is_live ? "LIVE" : "DEMO";
    ag_panel(462, 4, 34, 16, ag_blend(VG_BG_DEEP, badge_col, 60), badge_col);
    ag_text(467, 9, badge_lbl, 0xffffffu);

    /* Reload, Export Log, Export BMP */
    if (ag_button(500, 3, 24, 18, "R", 0, VG_COL_SSH, clicked, mx, my)) {
        *want_reload = 1;
        *changed = 1;
    }
    if (ag_button(528, 3, 50, 18, "Log", 0, VG_COL_AUDIO, clicked, mx, my)) {
        *want_log = 1;
        *changed = 1;
    }
    if (ag_button(582, 3, 54, 18, "BMP", 0, VG_COL_TAG, clicked, mx, my)) {
        *want_bmp = 1;
        *changed = 1;
    }
}

static void vg_draw_statusbar(unsigned now_ms) {
    ag_rect(0, VG_STATUS_Y, AG_W, VG_STATUS_H, 0x0b1019u);
    ag_rect(0, VG_STATUS_Y, AG_W, 1, VG_LINE_DIM);

    int show_toast = g_toast[0] && (int)(now_ms - g_toast_until) < 0;
    if (show_toast) {
        ag_rect(6, VG_STATUS_Y + 5, 4, 8, g_toast_color);
        ag_text_clip(14, VG_STATUS_Y + 6, 420, g_toast, g_toast_color);
    } else {
        const char *hint =
            g_tab == VG_TAB_GRAPH
                ? "w/s:Commit f:File v:Uni/Split [/]:Diff p:Parent e:Log S/b:BMP q:Quit"
            : g_tab == VG_TAB_STATUS
                ? "w/s:File Space:Stage r:Reload .vgit e:Log S/b:BMP q:Quit"
                : "w/s:Branch Enter:Open in Graph 1-3:Tabs e:Log S/b:BMP q:Quit";
        ag_text_clip(8, VG_STATUS_Y + 6, 504, hint, AG_MUTED);
    }

    char right[48];
    VgStrBuf sb;
    sb_init(&sb, right, (int)sizeof(right));
    if (g_repo.head_branch >= 0 && g_repo.head_branch < g_repo.branch_count) {
        sb_puts(&sb, "HEAD:");
        sb_puts(&sb, g_repo.branches[g_repo.head_branch].name);
        sb_puts(&sb, "  ");
    }
    sb_put_int(&sb, g_repo.commit_count);
    sb_puts(&sb, "c/");
    sb_put_int(&sb, g_repo.branch_count);
    sb_puts(&sb, "b");
    int rw = ag_slen(right) * 6;
    ag_text(AG_W - rw - 8, VG_STATUS_Y + 6, right, AG_TEXT);
}

/* =========================================================================
 * Tab 1: Visual Multi-Branch Commit DAG Graph & Diff Inspector
 * ========================================================================= */

static int vg_commit_vis_row(int commit_idx) {
    for (int i = 0; i < g_vis_count; ++i) {
        if (g_vis_commits[i] == commit_idx) return i;
    }
    return -1;
}

static void vg_draw_graph_pane(int clicked, int mx, int my, int *changed) {
    ag_panel(VG_GRAPH_X, VG_GRAPH_Y, VG_GRAPH_W, VG_GRAPH_H, VG_BG_DEEP, VG_LINE_DIM);
    ag_rect(VG_GRAPH_X + 1, VG_GRAPH_Y + 1, VG_GRAPH_W - 2, VG_GRAPH_HDR_H - 1, VG_BG_HDR);
    ag_rect(VG_GRAPH_X + 1, VG_GRAPH_BODY_Y - 1, VG_GRAPH_W - 2, 1, VG_LINE_DIM);

    ag_text(VG_GRAPH_X + 6, VG_GRAPH_Y + 5, "COMMIT DAG", AG_TEXT);

    /* Branch Filter Pills */
    int fx = VG_GRAPH_X + 74;
    if (ag_button(fx, VG_GRAPH_Y + 2, 28, 12, "All", g_branch_filter == -1, AG_ACCENT, clicked, mx, my)) {
        g_branch_filter = -1;
        vg_rebuild_visible_commits();
        *changed = 1;
    }
    fx += 32;
    int max_f = g_repo.branch_count < 4 ? g_repo.branch_count : 4;
    for (int b = 0; b < max_f; ++b) {
        const char *bn = g_repo.branches[b].name;
        const char *lbl = vg_basename(bn);
        int bw = ag_slen(lbl) * 6 + 10;
        if (bw > 64) bw = 64;
        if (fx + bw > 500) break;
        unsigned col = vg_lane_color(g_repo.branches[b].lane);
        if (ag_button(fx, VG_GRAPH_Y + 2, bw, 12, lbl, g_branch_filter == b, col, clicked, mx, my)) {
            g_branch_filter = (g_branch_filter == b) ? -1 : b;
            vg_rebuild_visible_commits();
            *changed = 1;
        }
        fx += bw + 4;
    }

    /* Scroll range indicator + quick step buttons */
    char range[24];
    VgStrBuf rsb;
    sb_init(&rsb, range, (int)sizeof(range));
    int first_v = g_vis_count > 0 ? g_graph_scroll + 1 : 0;
    int last_v = ag_min(g_graph_scroll + VG_GRAPH_VIS, g_vis_count);
    sb_put_int(&rsb, first_v);
    sb_putc(&rsb, '-');
    sb_put_int(&rsb, last_v);
    sb_putc(&rsb, '/');
    sb_put_int(&rsb, g_vis_count);
    int rw = ag_slen(range) * 6;
    ag_text(588 - rw, VG_GRAPH_Y + 5, range, AG_MUTED);

    if (ag_button(594, VG_GRAPH_Y + 2, 18, 12, "^", 0, AG_ACCENT, clicked, mx, my)) {
        if (g_graph_scroll > 0) { g_graph_scroll--; *changed = 1; }
    }
    if (ag_button(614, VG_GRAPH_Y + 2, 18, 12, "v", 0, AG_ACCENT, clicked, mx, my)) {
        int max_sc = g_vis_count > VG_GRAPH_VIS ? g_vis_count - VG_GRAPH_VIS : 0;
        if (g_graph_scroll < max_sc) { g_graph_scroll++; *changed = 1; }
    }

    int body_y0 = VG_GRAPH_BODY_Y;
    int body_y1 = VG_GRAPH_Y + VG_GRAPH_H - 1;
    int row_y0  = body_y0 + 2;

    /* 1. Draw Row Backgrounds & Handle Row Clicks */
    for (int vr = 0; vr < VG_GRAPH_VIS; ++vr) {
        int vi = g_graph_scroll + vr;
        if (vi >= g_vis_count) break;
        int ci = g_vis_commits[vi];
        int ry = row_y0 + vr * VG_GRAPH_ROW_H;
        int selected = (ci == g_sel_commit);
        unsigned rbg = selected ? VG_BG_SEL : ((vr & 1) ? VG_BG_ROW_ALT : VG_BG_DEEP);
        ag_rect(VG_GRAPH_X + 1, ry, VG_GRAPH_W - 14, VG_GRAPH_ROW_H, rbg);
        if (selected) {
            ag_rect(VG_GRAPH_X + 1, ry, 3, VG_GRAPH_ROW_H, vg_lane_color(g_repo.commits[ci].lane));
            ag_rect(VG_GRAPH_X + 4, ry, VG_GRAPH_W - 17, 1, ag_blend(VG_BG_SEL, VG_LINE_HI, 150));
            ag_rect(VG_GRAPH_X + 4, ry + VG_GRAPH_ROW_H - 1, VG_GRAPH_W - 17, 1,
                    ag_blend(VG_BG_SEL, VG_LINE_HI, 120));
        }
        if (clicked && ag_hit(mx, my, VG_GRAPH_X + 1, ry, VG_GRAPH_W - 14, VG_GRAPH_ROW_H)) {
            vg_select_commit(ci);
            *changed = 1;
        }
    }

    /* 2. Draw Clipped Multi-Branch Metro Rails (behind commit nodes) */
    for (int vi = 0; vi < g_vis_count; ++vi) {
        int ci = g_vis_commits[vi];
        const VgCommit *c = &g_repo.commits[ci];
        int yc = row_y0 + (vi - g_graph_scroll) * VG_GRAPH_ROW_H + VG_GRAPH_ROW_H / 2;
        int xc = VG_LANE_X0 + c->lane * VG_LANE_STEP;

        int parents[2] = { c->parent1, c->parent2 };
        for (int p = 0; p < 2; ++p) {
            int pi = parents[p];
            if (pi < 0 || pi >= g_repo.commit_count) continue;
            int p_vi = vg_commit_vis_row(pi);
            if (p_vi < 0) continue;
            const VgCommit *pc = &g_repo.commits[pi];
            int yp = row_y0 + (p_vi - g_graph_scroll) * VG_GRAPH_ROW_H + VG_GRAPH_ROW_H / 2;
            int xp = VG_LANE_X0 + pc->lane * VG_LANE_STEP;
            /* Color the rail by the branch lane when diverging/merging */
            int edge_lane = (c->lane != pc->lane)
                ? (c->lane > pc->lane ? c->lane : pc->lane)
                : c->lane;
            vg_draw_metro_edge(xc, yc, xp, yp, body_y0, body_y1, vg_lane_color(edge_lane));
        }
    }

    /* 3. Draw Commit Nodes, 7-Char SHA-1, Branch/Tag Pills, Subjects & Stats */
    for (int vr = 0; vr < VG_GRAPH_VIS; ++vr) {
        int vi = g_graph_scroll + vr;
        if (vi >= g_vis_count) break;
        int ci = g_vis_commits[vi];
        const VgCommit *c = &g_repo.commits[ci];
        int ry = row_y0 + vr * VG_GRAPH_ROW_H;
        int cy = ry + VG_GRAPH_ROW_H / 2;
        int cx = VG_LANE_X0 + c->lane * VG_LANE_STEP;
        unsigned col = vg_lane_color(c->lane);
        int selected = (ci == g_sel_commit);
        int is_head  = (ci == g_repo.head_commit);
        int is_merge = (c->parent2 >= 0);
        unsigned rbg = selected ? VG_BG_SEL : ((vr & 1) ? VG_BG_ROW_ALT : VG_BG_DEEP);

        /* Metro Commit Node */
        ag_fill_circle(cx, cy, selected ? 6 : 5, rbg);
        if (selected) {
            ag_circle(cx, cy, 5, 0xffffffu);
        } else if (is_head) {
            ag_circle(cx, cy, 5, col);
        }
        ag_fill_circle(cx, cy, 3, col);
        if (is_merge) {
            ag_fill_circle(cx, cy, 1, 0xffffffu);
        } else if (!is_head && !selected) {
            ag_px(cx, cy, rbg);
        }

        /* 7-char SHA-1 Hash */
        char sha7[8];
        for (int k = 0; k < 7; ++k) sha7[k] = c->sha[k] ? c->sha[k] : '0';
        sha7[7] = 0;
        ag_text(70, ry + 4, sha7, selected ? 0xffffffu : VG_COL_SHA);

        /* Branch & Tag Pills */
        int tx = 118;
        int max_subj_x = 514;

        for (int b = 0; b < g_repo.branch_count; ++b) {
            if (g_repo.branches[b].tip != ci) continue;
            char plbl[40];
            VgStrBuf psb;
            sb_init(&psb, plbl, (int)sizeof(plbl));
            if (g_repo.branches[b].is_head) sb_puts(&psb, "HEAD->");
            sb_puts(&psb, g_repo.branches[b].name);
            unsigned bcol = vg_lane_color(g_repo.branches[b].lane);
            tx += vg_pill(tx, ry + 2, max_subj_x - 36, plbl, bcol, g_repo.branches[b].is_head);
        }

        for (int t = 0; t < g_repo.tag_count; ++t) {
            if (g_repo.tags[t].commit != ci) continue;
            tx += vg_pill(tx, ry + 2, max_subj_x - 24, g_repo.tags[t].name, VG_COL_TAG, 0);
        }

        /* Commit Subject */
        if (tx < max_subj_x - 10) {
            ag_text_clip(tx, ry + 4, max_subj_x - tx, c->subject,
                         selected ? 0xffffffu : AG_TEXT);
        }

        /* Author Short Name + Total +Add/-Del */
        char who[10];
        vg_short_author(c->author, who, 8);
        ag_text_clip(518, ry + 4, 42, who, AG_MUTED);

        char add_s[10], del_s[10];
        VgStrBuf asb, dsb;
        sb_init(&asb, add_s, 10);
        sb_putc(&asb, '+');
        sb_put_int(&asb, c->total_add);
        sb_init(&dsb, del_s, 10);
        sb_putc(&dsb, '-');
        sb_put_int(&dsb, c->total_del);
        ag_text(562, ry + 4, add_s, VG_DIFF_ADD_BAR);
        ag_text(594, ry + 4, del_s, VG_DIFF_DEL_BAR);
    }

    /* Graph Vertical Scrollbar */
    int sb_chg = 0;
    g_graph_scroll = vg_scrollbar(VG_GRAPH_X + VG_GRAPH_W - 11, body_y0 + 1, 10,
                                  VG_GRAPH_BODY_H - 2, g_graph_scroll, VG_GRAPH_VIS,
                                  g_vis_count, clicked, mx, my, &sb_chg);
    if (sb_chg) *changed = 1;
}

static int vg_diff_total_rows(void) {
    return g_diff_mode == VG_DIFF_UNIFIED ? g_uni_count : g_split_count;
}

static void vg_clamp_diff_scroll(void) {
    int total = vg_diff_total_rows();
    int max_sc = total > VG_DIFF_VIS ? total - VG_DIFF_VIS : 0;
    g_diff_scroll = ag_clamp(g_diff_scroll, 0, max_sc);
    g_diff_hscroll = ag_clamp(g_diff_hscroll, 0, 64);
}

static void vg_draw_inspector_pane(int clicked, int mx, int my, int *changed) {
    ag_panel(VG_INSP_X, VG_INSP_Y, VG_INSP_W, VG_INSP_H, VG_BG_PANEL, VG_LINE_DIM);
    if (g_repo.commit_count <= 0) {
        ag_text(16, VG_INSP_Y + 14, "No commits loaded.", AG_MUTED);
        return;
    }

    const VgCommit *c = &g_repo.commits[g_sel_commit];
    unsigned ccol = vg_lane_color(c->lane);

    /* ---- Top Metadata Header (y = 188..219, h = 32) ---- */
    ag_rect(VG_INSP_X + 1, VG_INSP_Y + 1, VG_INSP_W - 2, VG_META_H - 1, VG_BG_HDR);
    ag_rect(VG_INSP_X + 1, VG_INSP_Y + 1, 3, VG_META_H - 1, ccol);
    ag_rect(VG_INSP_X + 1, VG_LOWER_Y - 1, VG_INSP_W - 2, 1, VG_LINE_DIM);

    /* Row 1: Full 40-char SHA-1 + Action Buttons */
    ag_text(11, VG_INSP_Y + 4, "SHA1", AG_MUTED);
    ag_text(41, VG_INSP_Y + 4, c->sha, VG_COL_SHA); /* 40*6 = 240px -> x=41..281 */

    /* Branch badge next to SHA-1 */
    vg_pill(288, VG_INSP_Y + 2, 458, c->branch, ccol, 0);

    /* Diff Mode & Jump Buttons */
    const char *mode_lbl = g_diff_mode == VG_DIFF_UNIFIED ? "Unified" : "Split";
    if (ag_button(464, VG_INSP_Y + 2, 54, 13, mode_lbl, 1, VG_COL_MAIN, clicked, mx, my)) {
        g_diff_mode = (g_diff_mode == VG_DIFF_UNIFIED) ? VG_DIFF_SPLIT : VG_DIFF_UNIFIED;
        g_diff_scroll = 0;
        g_diff_hscroll = 0;
        *changed = 1;
    }
    if (ag_button(522, VG_INSP_Y + 2, 54, 13, "Parent", 0, VG_COL_SSH, clicked, mx, my)) {
        if (c->parent1 >= 0) {
            vg_select_commit(c->parent1);
            *changed = 1;
        }
    }
    if (ag_button(580, VG_INSP_Y + 2, 50, 13, "HEAD", 0, VG_COL_AUDIO, clicked, mx, my)) {
        vg_select_commit(g_repo.head_commit);
        *changed = 1;
    }

    /* Row 2: Author + Parent SHA(s) + Date + Commit Totals */
    char meta2[96];
    VgStrBuf msb;
    sb_init(&msb, meta2, (int)sizeof(meta2));
    sb_puts(&msb, "Author: ");
    sb_puts(&msb, c->author);
    ag_text_clip(11, VG_INSP_Y + 19, 224, meta2, AG_TEXT);

    sb_init(&msb, meta2, (int)sizeof(meta2));
    sb_puts(&msb, "Parent: ");
    if (c->parent1 >= 0) {
        sb_putn(&msb, g_repo.commits[c->parent1].sha, 7);
        if (c->parent2 >= 0) {
            sb_puts(&msb, " + ");
            sb_putn(&msb, g_repo.commits[c->parent2].sha, 7);
        }
    } else {
        sb_puts(&msb, "(root)");
    }
    ag_text_clip(240, VG_INSP_Y + 19, 174, meta2, AG_MUTED);
    ag_text_clip(420, VG_INSP_Y + 19, 72, c->date, AG_MUTED);

    char tot[28];
    sb_init(&msb, tot, (int)sizeof(tot));
    sb_put_int(&msb, c->file_count);
    sb_puts(&msb, "f +");
    sb_put_int(&msb, c->total_add);
    sb_puts(&msb, " -");
    sb_put_int(&msb, c->total_del);
    int tw = ag_slen(tot) * 6;
    ag_text(630 - tw, VG_INSP_Y + 19, tot, VG_DIFF_ADD_FG);

    /* ---- Bottom-Left: Changed Files List (x=4..185, y=220..339) ---- */
    ag_panel(VG_FILES_X, VG_LOWER_Y, VG_FILES_W, VG_LOWER_H, VG_BG_DEEP, VG_LINE_DIM);
    ag_rect(VG_FILES_X + 1, VG_LOWER_Y + 1, VG_FILES_W - 2, VG_SUBHDR_H - 1, VG_BG_PANEL2);
    ag_rect(VG_FILES_X + 1, VG_DIFF_BODY_Y - 1, VG_FILES_W - 2, 1, VG_LINE_DIM);

    char fhdr[24];
    sb_init(&msb, fhdr, (int)sizeof(fhdr));
    sb_puts(&msb, "CHANGED (");
    sb_put_int(&msb, c->file_count);
    sb_putc(&msb, ')');
    ag_text(VG_FILES_X + 6, VG_LOWER_Y + 4, fhdr, AG_TEXT);

    for (int f = 0; f < c->file_count && f < 6; ++f) {
        const VgFileChange *fc = &c->files[f];
        int ry = VG_DIFF_BODY_Y + 2 + f * 17;
        int sel = (f == g_sel_file);
        unsigned bg = sel ? VG_BG_SEL : ((f & 1) ? VG_BG_ROW_ALT : VG_BG_DEEP);
        ag_rect(VG_FILES_X + 1, ry, VG_FILES_W - 2, 16, bg);
        if (sel) {
            ag_rect(VG_FILES_X + 1, ry, 2, 16, AG_ACCENT);
        }

        /* +A / ~M / -D status badge */
        unsigned scol = VG_DIFF_MOD_BAR;
        const char *slbl = "~M";
        if (fc->status == VG_ST_ADDED)   { scol = VG_DIFF_ADD_BAR; slbl = "+A"; }
        if (fc->status == VG_ST_DELETED) { scol = VG_DIFF_DEL_BAR; slbl = "-D"; }
        ag_rect(VG_FILES_X + 5, ry + 3, 17, 10, ag_blend(VG_BG_DEEP, scol, 65));
        ag_frame(VG_FILES_X + 5, ry + 3, 17, 10, scol);
        ag_text(VG_FILES_X + 8, ry + 5, slbl, 0xffffffu);

        /* Compact filename (show tail if longer than 20 chars) */
        const char *disp = fc->path;
        int plen = ag_slen(disp);
        if (plen > 21) disp = vg_basename(fc->path);
        ag_text_clip(VG_FILES_X + 25, ry + 5, 130, disp, sel ? 0xffffffu : AG_TEXT);

        /* 5-block diffstat bar */
        vg_diffstat_bar(VG_FILES_X + 158, ry + 6, fc->added, fc->deleted);

        if (clicked && ag_hit(mx, my, VG_FILES_X + 1, ry, VG_FILES_W - 2, 16)) {
            g_sel_file = f;
            g_diff_scroll = 0;
            g_diff_hscroll = 0;
            vg_refresh_active_diff();
            *changed = 1;
        }
    }

    /* ---- Bottom-Right: Live Color-Coded Diff Inspector (x=189..635) ---- */
    ag_panel(VG_DIFF_X, VG_LOWER_Y, VG_DIFF_W, VG_LOWER_H, VG_BG_WELL, VG_LINE_DIM);
    ag_rect(VG_DIFF_X + 1, VG_LOWER_Y + 1, VG_DIFF_W - 2, VG_SUBHDR_H - 1, VG_BG_PANEL2);
    ag_rect(VG_DIFF_X + 1, VG_DIFF_BODY_Y - 1, VG_DIFF_W - 2, 1, VG_LINE_DIM);

    if (c->file_count > 0 && g_sel_file < c->file_count) {
        const VgFileChange *fc = &c->files[g_sel_file];
        char dhdr[88];
        sb_init(&msb, dhdr, (int)sizeof(dhdr));
        sb_puts(&msb, fc->status == VG_ST_ADDED ? "+A " : (fc->status == VG_ST_DELETED ? "-D " : "~M "));
        sb_puts(&msb, fc->path);
        ag_text_clip(VG_DIFF_X + 6, VG_LOWER_Y + 4, 290, dhdr, AG_TEXT);

        char dstat[24];
        sb_init(&msb, dstat, (int)sizeof(dstat));
        sb_putc(&msb, '+'); sb_put_int(&msb, g_diff_cur_add);
        sb_puts(&msb, " -"); sb_put_int(&msb, g_diff_cur_del);
        ag_text(VG_DIFF_X + 306, VG_LOWER_Y + 4, dstat, VG_DIFF_ADD_FG);
    }

    /* Mini diff scroll buttons */
    if (ag_button(VG_DIFF_X + 404, VG_LOWER_Y + 1, 18, 12, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_diff_scroll -= 3;
        vg_clamp_diff_scroll();
        *changed = 1;
    }
    if (ag_button(VG_DIFF_X + 424, VG_LOWER_Y + 1, 18, 12, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_diff_scroll += 3;
        vg_clamp_diff_scroll();
        *changed = 1;
    }

    int d_total = vg_diff_total_rows();
    vg_clamp_diff_scroll();

    if (g_diff_mode == VG_DIFF_UNIFIED) {
        /* Unified Diff View */
        for (int r = 0; r < VG_DIFF_VIS; ++r) {
            int idx = g_diff_scroll + r;
            if (idx >= g_uni_count) break;
            const VgUniLine *ul = &g_uni[idx];
            int ry = VG_DIFF_BODY_Y + 2 + r * VG_DIFF_ROW_H;
            unsigned rbg = VG_BG_WELL;
            unsigned rfg = VG_DIFF_CODE_FG;
            unsigned bar = 0;
            char pfx = ' ';

            if (ul->kind == VG_UNI_HUNK) {
                rbg = VG_DIFF_HUNK_BG;
                rfg = VG_DIFF_HUNK_FG;
                bar = VG_DIFF_HUNK_FG;
            } else if (ul->kind == VG_UNI_ADD) {
                rbg = VG_DIFF_ADD_BG;
                rfg = VG_DIFF_ADD_FG;
                bar = VG_DIFF_ADD_BAR;
                pfx = '+';
            } else if (ul->kind == VG_UNI_DEL) {
                rbg = VG_DIFF_DEL_BG;
                rfg = VG_DIFF_DEL_FG;
                bar = VG_DIFF_DEL_BAR;
                pfx = '-';
            }

            ag_rect(VG_DIFF_X + 1, ry, VG_DIFF_W - 13, VG_DIFF_ROW_H, rbg);
            if (bar) ag_rect(VG_DIFF_X + 1, ry, 2, VG_DIFF_ROW_H, bar);

            if (ul->kind == VG_UNI_HUNK) {
                ag_text_clip(VG_DIFF_X + 8, ry + 2, VG_DIFF_W - 24, ul->text, rfg);
            } else {
                char lno[8], rno[8];
                if (ul->old_ln > 0) vg_fmt_num_pad(lno, ul->old_ln, 3);
                else ag_scpy(lno, "   ", 4);
                if (ul->new_ln > 0) vg_fmt_num_pad(rno, ul->new_ln, 3);
                else ag_scpy(rno, "   ", 4);

                ag_text(VG_DIFF_X + 5,  ry + 2, lno, VG_DIFF_GUT_FG);
                ag_text(VG_DIFF_X + 26, ry + 2, rno, VG_DIFF_GUT_FG);
                ag_rect(VG_DIFF_X + 46, ry, 1, VG_DIFF_ROW_H, VG_LINE_DIM);
                ag_char(VG_DIFF_X + 50, ry + 2, pfx, bar ? bar : VG_DIFF_GUT_FG, 1);

                const char *code = ul->text;
                int clen = ag_slen(code);
                if (g_diff_hscroll < clen) {
                    ag_text_clip(VG_DIFF_X + 58, ry + 2, VG_DIFF_W - 72, code + g_diff_hscroll, rfg);
                }
            }
        }
    } else {
        /* Side-by-Side Split Diff View */
        int half_w = (VG_DIFF_W - 15) / 2; /* 216 px per side */
        int lx = VG_DIFF_X + 1;
        int rx = lx + half_w + 2;
        ag_rect(lx + half_w, VG_DIFF_BODY_Y, 2, VG_DIFF_BODY_H - 1, VG_LINE_DIM);

        for (int r = 0; r < VG_DIFF_VIS; ++r) {
            int idx = g_diff_scroll + r;
            if (idx >= g_split_count) break;
            const VgSplitRow *sr = &g_split[idx];
            int ry = VG_DIFF_BODY_Y + 2 + r * VG_DIFF_ROW_H;

            unsigned lbg = VG_BG_WELL, lfg = VG_DIFF_CODE_FG, lbar = 0;
            unsigned rbg = VG_BG_WELL, rfg = VG_DIFF_CODE_FG, rbar = 0;
            if (sr->kind == VG_SPL_DEL) {
                lbg = VG_DIFF_DEL_BG; lfg = VG_DIFF_DEL_FG; lbar = VG_DIFF_DEL_BAR;
                rbg = VG_DIFF_HATCH;
            } else if (sr->kind == VG_SPL_ADD) {
                lbg = VG_DIFF_HATCH;
                rbg = VG_DIFF_ADD_BG; rfg = VG_DIFF_ADD_FG; rbar = VG_DIFF_ADD_BAR;
            } else if (sr->kind == VG_SPL_MOD) {
                lbg = VG_DIFF_MOD_BG; lfg = VG_DIFF_MOD_FG; lbar = VG_DIFF_MOD_BAR;
                rbg = VG_DIFF_ADD_BG; rfg = VG_DIFF_ADD_FG; rbar = VG_DIFF_ADD_BAR;
            }

            ag_rect(lx, ry, half_w, VG_DIFF_ROW_H, lbg);
            ag_rect(rx, ry, half_w, VG_DIFF_ROW_H, rbg);
            if (lbar) ag_rect(lx, ry, 2, VG_DIFF_ROW_H, lbar);
            if (rbar) ag_rect(rx, ry, 2, VG_DIFF_ROW_H, rbar);

            if (sr->left_ln > 0) {
                char ln[8];
                vg_fmt_num_pad(ln, sr->left_ln, 3);
                ag_text(lx + 4, ry + 2, ln, VG_DIFF_GUT_FG);
                int ll = ag_slen(sr->left);
                if (g_diff_hscroll < ll) {
                    ag_text_clip(lx + 26, ry + 2, half_w - 28, sr->left + g_diff_hscroll, lfg);
                }
            }
            if (sr->right_ln > 0) {
                char rn[8];
                vg_fmt_num_pad(rn, sr->right_ln, 3);
                ag_text(rx + 4, ry + 2, rn, VG_DIFF_GUT_FG);
                int rl = ag_slen(sr->right);
                if (g_diff_hscroll < rl) {
                    ag_text_clip(rx + 26, ry + 2, half_w - 28, sr->right + g_diff_hscroll, rfg);
                }
            }
        }
    }

    int dsb_chg = 0;
    g_diff_scroll = vg_scrollbar(VG_DIFF_X + VG_DIFF_W - 11, VG_DIFF_BODY_Y + 1, 10,
                                 VG_DIFF_BODY_H - 2, g_diff_scroll, VG_DIFF_VIS,
                                 d_total, clicked, mx, my, &dsb_chg);
    if (dsb_chg) *changed = 1;
}

/* =========================================================================
 * Tab 2: Working Tree & Status + /bin/git CLI Cheatsheet
 * ========================================================================= */

typedef struct {
    const char *cmd;
    const char *desc;
} VgCliHelp;

static const VgCliHelp g_cli_cmds[] = {
    { "git init",               "Create /home/user/.vgit VGIT0001 pack" },
    { "git status",             "Show staged & working tree changes"    },
    { "git add <file>",         "Stage file blob into .vgit index"      },
    { "git commit -m \"msg\"",  "Record SHA-1 commit on HEAD branch"    },
    { "git branch [name]",      "List or create local branch"           },
    { "git checkout <ref>",     "Switch HEAD to branch, tag, or SHA"    },
    { "git show HEAD",          "Inspect commit metadata & patch"       },
    { "git diff [--staged]",    "Show color-coded unified diff"         },
    { "git log --oneline",      "Compact commit hash & subject log"     },
    { "git tag <vX.Y>",         "Tag current HEAD commit"               }
};

static void vg_draw_status_tab(int clicked, int mx, int my, int *changed,
                               int *want_reload, int *want_log) {
    /* Left Column: Working Tree & Diff Preview (x=4..355, y=26..339) */
    int lx = 4, lw = 352;
    ag_panel(lx, 26, lw, 314, VG_BG_DEEP, VG_LINE_DIM);
    ag_rect(lx + 1, 27, lw - 2, 22, VG_BG_HDR);
    ag_rect(lx + 1, 49, lw - 2, 1, VG_LINE_DIM);

    const char *hbr = (g_repo.head_branch >= 0 && g_repo.head_branch < g_repo.branch_count)
        ? g_repo.branches[g_repo.head_branch].name : "main";
    char hdr[64];
    VgStrBuf sb;
    sb_init(&sb, hdr, (int)sizeof(hdr));
    sb_puts(&sb, "WORKING TREE  [");
    sb_puts(&sb, hbr);
    sb_putc(&sb, ']');
    ag_text(lx + 8, 34, hdr, AG_TEXT);

    int staged_n = 0, unstaged_n = 0;
    for (int i = 0; i < g_repo.work_count; ++i) {
        if (g_repo.work[i].staged) staged_n++;
        else unstaged_n++;
    }
    char cnts[32];
    sb_init(&sb, cnts, (int)sizeof(cnts));
    sb_put_int(&sb, staged_n);
    sb_puts(&sb, " staged, ");
    sb_put_int(&sb, unstaged_n);
    sb_puts(&sb, " work");
    int cw = ag_slen(cnts) * 6;
    ag_text(lx + lw - cw - 8, 34, cnts, VG_COL_SSH);

    /* File Rows (up to 10 visible rows, y = 54..224) */
    int vis_w = g_repo.work_count < 10 ? g_repo.work_count : 10;
    if (g_sel_work >= g_repo.work_count && g_repo.work_count > 0) g_sel_work = g_repo.work_count - 1;

    for (int i = 0; i < vis_w; ++i) {
        VgWorkFile *wf = &g_repo.work[i];
        int ry = 53 + i * 17;
        int sel = (i == g_sel_work);
        unsigned rbg = sel ? VG_BG_SEL : ((i & 1) ? VG_BG_ROW_ALT : VG_BG_DEEP);
        ag_rect(lx + 2, ry, lw - 4, 16, rbg);
        if (sel) ag_rect(lx + 2, ry, 2, 16, AG_ACCENT);

        /* Status badge */
        unsigned scol = VG_DIFF_MOD_BAR;
        const char *slbl = "~M";
        if (wf->status == VG_ST_ADDED)   { scol = VG_DIFF_ADD_BAR; slbl = "+A"; }
        if (wf->status == VG_ST_DELETED) { scol = VG_DIFF_DEL_BAR; slbl = "-D"; }
        if (wf->status == VG_ST_UNTRACK) { scol = AG_MUTED;        slbl = "??"; }
        ag_rect(lx + 8, ry + 3, 17, 10, ag_blend(VG_BG_DEEP, scol, 60));
        ag_frame(lx + 8, ry + 3, 17, 10, scol);
        ag_text(lx + 11, ry + 5, slbl, 0xffffffu);

        /* Path */
        ag_text_clip(lx + 30, ry + 5, 196, wf->path, sel ? 0xffffffu : AG_TEXT);

        /* VibeFS size or Staged toggle pill */
        if (wf->from_vibefs) {
            char szs[20];
            sb_init(&sb, szs, 20);
            sb_puts(&sb, "FS ");
            sb_put_int(&sb, wf->file_bytes);
            sb_putc(&sb, 'B');
            ag_text(lx + 230, ry + 5, szs, VG_COL_MAIN);
        }

        const char *st_btn = wf->staged ? "Staged" : "Stage";
        unsigned bcol = wf->staged ? VG_COL_SSH : VG_LINE_HI;
        if (ag_button(lx + lw - 54, ry + 2, 48, 12, st_btn, wf->staged, bcol, clicked, mx, my)) {
            wf->staged = !wf->staged;
            g_sel_work = i;
            *changed = 1;
        } else if (clicked && ag_hit(mx, my, lx + 2, ry, lw - 58, 16)) {
            g_sel_work = i;
            *changed = 1;
        }
    }

    /* Bottom-Left Preview Box (y = 228..336) */
    ag_panel(lx + 4, 228, lw - 8, 108, VG_BG_WELL, VG_LINE_DIM);
    ag_rect(lx + 5, 229, lw - 10, 14, VG_BG_PANEL2);
    if (g_repo.work_count > 0 && g_sel_work < g_repo.work_count) {
        const VgWorkFile *wf = &g_repo.work[g_sel_work];
        ag_text_clip(lx + 10, 233, lw - 24, wf->path, VG_COL_SHA);

        int py = 247;
        if (wf->from_vibefs && wf->preview && wf->preview[0]) {
            /* Show live VibeFS file lines */
            const char *p = wf->preview;
            for (int ln = 0; ln < 8 && *p; ++ln) {
                const char *ls = p;
                while (*p && *p != '\n') ++p;
                char tmp[64];
                vg_copy_line_text(tmp, 64, ls, (int)(p - ls));
                if (*p == '\n') ++p;
                ag_text_clip(lx + 10, py + ln * 10, lw - 22, tmp, VG_DIFF_CODE_FG);
            }
        } else if (wf->old_text || wf->new_text) {
            /* Compute & show compact working diff */
            vg_diff_compute_texts(wf->old_text, wf->new_text, 1, (int *)0, (int *)0);
            for (int ln = 0; ln < 8 && ln < g_uni_count; ++ln) {
                const VgUniLine *ul = &g_uni[ln];
                unsigned rbg = VG_BG_WELL, rfg = VG_DIFF_CODE_FG;
                char pfx = ' ';
                if (ul->kind == VG_UNI_HUNK) { rbg = VG_DIFF_HUNK_BG; rfg = VG_DIFF_HUNK_FG; pfx = '@'; }
                if (ul->kind == VG_UNI_ADD)  { rbg = VG_DIFF_ADD_BG;  rfg = VG_DIFF_ADD_FG;  pfx = '+'; }
                if (ul->kind == VG_UNI_DEL)  { rbg = VG_DIFF_DEL_BG;  rfg = VG_DIFF_DEL_FG;  pfx = '-'; }
                ag_rect(lx + 6, py + ln * 10 - 1, lw - 12, 10, rbg);
                if (ul->kind != VG_UNI_HUNK) ag_char(lx + 9, py + ln * 10 + 1, pfx, rfg, 1);
                ag_text_clip(lx + 18, py + ln * 10 + 1, lw - 30, ul->text, rfg);
            }
            vg_refresh_active_diff(); /* Restore Tab 1 diff buffer */
        } else {
            ag_text(lx + 10, py + 4, "(binary or empty file on VibeFS)", AG_MUTED);
        }
    }

    /* Right Column: /bin/git CLI Reference & Live .vgit Scanner (x=360..635) */
    int rx = 360, rw = 276;
    ag_panel(rx, 26, rw, 217, VG_BG_PANEL, VG_LINE_DIM);
    ag_rect(rx + 1, 27, rw - 2, 18, VG_BG_HDR);
    ag_rect(rx + 1, 45, rw - 2, 1, VG_LINE_DIM);
    ag_text(rx + 8, 32, "/bin/git CLI COMMANDS", VG_COL_MAIN);

    int n_cmds = (int)(sizeof(g_cli_cmds) / sizeof(g_cli_cmds[0]));
    for (int i = 0; i < n_cmds; ++i) {
        int ry = 48 + i * 19;
        int sel = (i == g_sel_cmd);
        unsigned bg = sel ? VG_BG_SEL : ((i & 1) ? VG_BG_ROW_ALT : VG_BG_DEEP);
        ag_rect(rx + 3, ry, rw - 6, 18, bg);
        if (sel) ag_rect(rx + 3, ry, 2, 18, VG_COL_SSH);
        ag_text(rx + 9, ry + 2, g_cli_cmds[i].cmd, VG_COL_SSH);
        ag_text_clip(rx + 9, ry + 10, rw - 16, g_cli_cmds[i].desc, AG_MUTED);
        if (clicked && ag_hit(mx, my, rx + 3, ry, rw - 6, 18)) {
            g_sel_cmd = i;
            *changed = 1;
        }
    }

    /* Live .vgit Repository Scanner Box (y=246..339) */
    ag_panel(rx, 246, rw, 94, VG_BG_PANEL, VG_LINE_DIM);
    ag_rect(rx + 1, 247, rw - 2, 16, VG_BG_HDR);
    ag_rect(rx + 1, 263, rw - 2, 1, VG_LINE_DIM);
    ag_text(rx + 8, 251, "LIVE .vgit STORAGE SCANNER", VG_COL_AUDIO);

    char src_line[64];
    sb_init(&sb, src_line, (int)sizeof(src_line));
    sb_puts(&sb, "Mode: ");
    sb_puts(&sb, g_repo.is_live ? "LIVE /home/user/.vgit*" : "DEMO (VibeOS Kernel)");
    ag_text_clip(rx + 8, 268, rw - 16, src_line, g_repo.is_live ? AG_OK : VG_COL_MAIN);

    sb_init(&sb, src_line, (int)sizeof(src_line));
    sb_puts(&sb, "Probed ");
    sb_put_int(&sb, g_repo.live_probed_paths);
    sb_puts(&sb, " paths, found ");
    sb_put_int(&sb, g_repo.live_found_files);
    sb_puts(&sb, " .vgit files");
    ag_text_clip(rx + 8, 281, rw - 16, src_line, AG_MUTED);
    ag_text_clip(rx + 8, 294, rw - 16, g_repo.source_path, AG_MUTED);

    if (ag_button(rx + 8, 311, 124, 22, "Reload .vgit (r)", 0, VG_COL_SSH, clicked, mx, my)) {
        *want_reload = 1;
        *changed = 1;
    }
    if (ag_button(rx + 138, 311, 130, 22, "Export git-log.txt", 0, VG_COL_AUDIO, clicked, mx, my)) {
        *want_log = 1;
        *changed = 1;
    }
}

/* =========================================================================
 * Tab 3: Branches & Tags Explorer + Branch Topology Sparkline
 * ========================================================================= */

static void vg_draw_branches_tab(int clicked, int mx, int my, int *changed) {
    /* Left Panel: Local Branches (x=4..345, y=26..234) */
    int bx = 4, bw = 342;
    ag_panel(bx, 26, bw, 208, VG_BG_DEEP, VG_LINE_DIM);
    ag_rect(bx + 1, 27, bw - 2, 18, VG_BG_HDR);
    ag_rect(bx + 1, 45, bw - 2, 1, VG_LINE_DIM);

    char bhdr[36];
    VgStrBuf sb;
    sb_init(&sb, bhdr, 36);
    sb_puts(&sb, "LOCAL BRANCHES (");
    sb_put_int(&sb, g_repo.branch_count);
    sb_putc(&sb, ')');
    ag_text(bx + 8, 32, bhdr, AG_TEXT);
    ag_text(bx + bw - 126, 32, "Click: Jump to Graph", AG_MUTED);

    int max_b = g_repo.branch_count < 4 ? g_repo.branch_count : 4;
    for (int b = 0; b < max_b; ++b) {
        const VgBranch *br = &g_repo.branches[b];
        int ry = 50 + b * 45;
        int sel = (b == g_sel_branch);
        unsigned bcol = vg_lane_color(br->lane);
        unsigned bg = sel ? VG_BG_SEL : VG_BG_PANEL;
        ag_panel(bx + 6, ry, bw - 12, 41, bg, sel ? bcol : VG_LINE_DIM);
        ag_rect(bx + 7, ry + 1, 3, 39, bcol);

        /* Branch Pill */
        char plbl[38];
        sb_init(&sb, plbl, 38);
        if (br->is_head) sb_puts(&sb, "HEAD -> ");
        sb_puts(&sb, br->name);
        vg_pill(bx + 14, ry + 4, bx + 184, plbl, bcol, br->is_head);

        /* Ahead / Behind / Merged Status */
        char rel[32];
        sb_init(&sb, rel, 32);
        if (b == 0) {
            sb_puts(&sb, "default base");
        } else if (br->merged) {
            sb_puts(&sb, "merged (-");
            sb_put_int(&sb, br->behind);
            sb_putc(&sb, ')');
        } else {
            sb_putc(&sb, '+');
            sb_put_int(&sb, br->ahead);
            sb_puts(&sb, " ahead / -");
            sb_put_int(&sb, br->behind);
        }
        int rw = ag_slen(rel) * 6;
        ag_text(bx + bw - rw - 14, ry + 6, rel, br->ahead > 0 ? VG_COL_AUDIO : VG_COL_SSH);

        /* Tip SHA-1 & Subject */
        if (br->tip >= 0 && br->tip < g_repo.commit_count) {
            const VgCommit *tc = &g_repo.commits[br->tip];
            char s7[8];
            for (int k = 0; k < 7; ++k) s7[k] = tc->sha[k];
            s7[7] = 0;
            ag_text(bx + 14, ry + 20, s7, VG_COL_SHA);
            ag_text_clip(bx + 62, ry + 20, bw - 82, tc->subject, AG_TEXT);
            ag_text_clip(bx + 14, ry + 30, 170, tc->author, AG_MUTED);
            ag_text(bx + bw - 74, ry + 30, tc->date, AG_MUTED);
        }

        if (clicked && ag_hit(mx, my, bx + 6, ry, bw - 12, 41)) {
            g_sel_branch = b;
            g_branch_filter = -1;
            vg_rebuild_visible_commits();
            if (br->tip >= 0) vg_select_commit(br->tip);
            g_tab = VG_TAB_GRAPH;
            *changed = 1;
        }
    }

    /* Right Panel: Tags & Releases (x=350..635, y=26..234) */
    int tx = 350, tw = 286;
    ag_panel(tx, 26, tw, 208, VG_BG_DEEP, VG_LINE_DIM);
    ag_rect(tx + 1, 27, tw - 2, 18, VG_BG_HDR);
    ag_rect(tx + 1, 45, tw - 2, 1, VG_LINE_DIM);

    sb_init(&sb, bhdr, 36);
    sb_puts(&sb, "TAGS & RELEASES (");
    sb_put_int(&sb, g_repo.tag_count);
    sb_putc(&sb, ')');
    ag_text(tx + 8, 32, bhdr, VG_COL_TAG);

    int max_t = g_repo.tag_count < 4 ? g_repo.tag_count : 4;
    for (int t = 0; t < max_t; ++t) {
        const VgTag *tg = &g_repo.tags[t];
        int ry = 50 + t * 45;
        int sel = (t == g_sel_tag);
        ag_panel(tx + 6, ry, tw - 12, 41, sel ? VG_BG_SEL : VG_BG_PANEL, sel ? VG_COL_TAG : VG_LINE_DIM);
        ag_rect(tx + 7, ry + 1, 3, 39, VG_COL_TAG);

        vg_pill(tx + 14, ry + 4, tx + 110, tg->name, VG_COL_TAG, 1);
        if (tg->commit >= 0 && tg->commit < g_repo.commit_count) {
            char s7[8];
            for (int k = 0; k < 7; ++k) s7[k] = g_repo.commits[tg->commit].sha[k];
            s7[7] = 0;
            ag_text(tx + 84, ry + 6, s7, VG_COL_SHA);
        }
        ag_text(tx + tw - 74, ry + 6, tg->date, AG_MUTED);
        ag_text_clip(tx + 14, ry + 20, tw - 28, tg->note, AG_TEXT);
        char tby[48];
        sb_init(&sb, tby, 48);
        sb_puts(&sb, "Tagger: ");
        sb_puts(&sb, tg->tagger);
        ag_text_clip(tx + 14, ry + 30, tw - 28, tby, AG_MUTED);

        if (clicked && ag_hit(mx, my, tx + 6, ry, tw - 12, 41)) {
            g_sel_tag = t;
            g_branch_filter = -1;
            vg_rebuild_visible_commits();
            if (tg->commit >= 0) vg_select_commit(tg->commit);
            g_tab = VG_TAB_GRAPH;
            *changed = 1;
        }
    }

    /* Bottom Panel: Horizontal Branch Topology Timeline + CLI Tips (y=238..339) */
    ag_panel(4, 238, 632, 102, VG_BG_PANEL, VG_LINE_DIM);
    ag_rect(5, 239, 630, 16, VG_BG_HDR);
    ag_rect(5, 255, 630, 1, VG_LINE_DIM);
    ag_text(12, 243, "BRANCH TOPOLOGY TIMELINE (OLDEST -> NEWEST)", AG_TEXT);
    ag_text(388, 243, "BRANCH & TAG CLI", VG_COL_AUDIO);
    ag_rect(380, 239, 1, 100, VG_LINE_DIM);

    /* Horizontal spark-DAG across commits oldest (left) -> newest (right) */
    int n = g_repo.commit_count;
    if (n > 1) {
        int gx0 = 20, gx1 = 362;
        int gy0 = 270, lstep = 16;

        /* Edges */
        for (int i = 0; i < n; ++i) {
            const VgCommit *c = &g_repo.commits[i];
            int cx = gx0 + ((n - 1 - i) * (gx1 - gx0)) / (n - 1);
            int cy = gy0 + c->lane * lstep;
            int ps[2] = { c->parent1, c->parent2 };
            for (int p = 0; p < 2; ++p) {
                int pi = ps[p];
                if (pi < 0 || pi >= n) continue;
                const VgCommit *pc = &g_repo.commits[pi];
                int px = gx0 + ((n - 1 - pi) * (gx1 - gx0)) / (n - 1);
                int py = gy0 + pc->lane * lstep;
                int el = (c->lane > pc->lane) ? c->lane : pc->lane;
                ag_line(px, py, cx, cy, vg_lane_color(el));
                ag_line(px, py + 1, cx, cy + 1, vg_lane_color(el));
            }
        }
        /* Nodes & Click-to-Inspect */
        for (int i = 0; i < n; ++i) {
            const VgCommit *c = &g_repo.commits[i];
            int cx = gx0 + ((n - 1 - i) * (gx1 - gx0)) / (n - 1);
            int cy = gy0 + c->lane * lstep;
            unsigned col = vg_lane_color(c->lane);
            ag_fill_circle(cx, cy, i == g_sel_commit ? 4 : 3, col);
            if (i == g_repo.head_commit) ag_circle(cx, cy, 5, 0xffffffu);
            if (clicked && ag_hit(mx, my, cx - 5, cy - 5, 11, 11)) {
                vg_select_commit(i);
                g_tab = VG_TAB_GRAPH;
                *changed = 1;
            }
        }
    }

    /* Quick Branch/Tag CLI reference on Bottom-Right */
    ag_text(388, 263, "git branch",                   VG_COL_SSH);
    ag_text(496, 263, "List branches",                AG_MUTED);
    ag_text(388, 277, "git branch <name>",            VG_COL_SSH);
    ag_text(496, 277, "Create branch",                AG_MUTED);
    ag_text(388, 291, "git checkout <br>",            VG_COL_SSH);
    ag_text(496, 291, "Switch HEAD",                  AG_MUTED);
    ag_text(388, 305, "git tag v2.0",                 VG_COL_TAG);
    ag_text(496, 305, "Tag commit",                   AG_MUTED);
    ag_text(388, 319, "git log --oneline",            VG_COL_MAIN);
    ag_text(496, 319, "Compact log",                  AG_MUTED);
}

/* =========================================================================
 * Full Frame Renderer
 * ========================================================================= */

static void vg_draw_frame(int clicked, int mx, int my, unsigned now_ms,
                          int *changed, int *want_reload, int *want_log, int *want_bmp) {
    ag_clear(VG_BG_DEEP);

    vg_draw_topbar(clicked, mx, my, changed, want_reload, want_log, want_bmp);

    if (g_tab == VG_TAB_GRAPH) {
        vg_draw_graph_pane(clicked, mx, my, changed);
        /* Crisp horizontal divider with subtle grip dots */
        ag_rect(4, 185, 632, 2, VG_BG_PANEL2);
        for (int i = -2; i <= 2; ++i) {
            ag_rect(320 + i * 6, 185, 2, 2, VG_LINE_HI);
        }
        vg_draw_inspector_pane(clicked, mx, my, changed);
    } else if (g_tab == VG_TAB_STATUS) {
        vg_draw_status_tab(clicked, mx, my, changed, want_reload, want_log);
    } else {
        vg_draw_branches_tab(clicked, mx, my, changed);
    }

    vg_draw_statusbar(now_ms);
}

/* =========================================================================
 * Exporters: /home/user/git-log.txt & /home/user/vibegit.bmp
 * ========================================================================= */

static int vg_build_git_log_report(char *out, int cap) {
    VgStrBuf sb;
    sb_init(&sb, out, cap);

    sb_puts(&sb, "========================================================================\n");
    sb_puts(&sb, "VibeGit Repository Summary: ");
    sb_puts(&sb, g_repo.name);
    sb_puts(&sb, "\nSource: ");
    sb_puts(&sb, g_repo.source_path);
    sb_puts(&sb, "\nCommits: ");
    sb_put_int(&sb, g_repo.commit_count);
    sb_puts(&sb, "  Branches: ");
    sb_put_int(&sb, g_repo.branch_count);
    sb_puts(&sb, "  Tags: ");
    sb_put_int(&sb, g_repo.tag_count);
    sb_puts(&sb, "\n========================================================================\n\n");

    sb_puts(&sb, "[BRANCHES]\n");
    for (int b = 0; b < g_repo.branch_count; ++b) {
        const VgBranch *br = &g_repo.branches[b];
        sb_puts(&sb, br->is_head ? "* " : "  ");
        sb_put_pad(&sb, br->name, 16);
        if (br->tip >= 0 && br->tip < g_repo.commit_count) {
            sb_putn(&sb, g_repo.commits[br->tip].sha, 7);
            sb_puts(&sb, "  ");
            sb_puts(&sb, g_repo.commits[br->tip].subject);
        }
        if (b > 0) {
            sb_puts(&sb, "  [+");
            sb_put_int(&sb, br->ahead);
            sb_puts(&sb, "/-");
            sb_put_int(&sb, br->behind);
            sb_putc(&sb, ']');
        }
        sb_putc(&sb, '\n');
    }

    sb_puts(&sb, "\n[TAGS]\n");
    for (int t = 0; t < g_repo.tag_count; ++t) {
        const VgTag *tg = &g_repo.tags[t];
        sb_puts(&sb, "  ");
        sb_put_pad(&sb, tg->name, 10);
        if (tg->commit >= 0 && tg->commit < g_repo.commit_count) {
            sb_putn(&sb, g_repo.commits[tg->commit].sha, 7);
        }
        sb_puts(&sb, "  ");
        sb_puts(&sb, tg->date);
        sb_puts(&sb, "  ");
        sb_puts(&sb, tg->note);
        sb_putc(&sb, '\n');
    }

    sb_puts(&sb, "\n[COMMIT GRAPH (--graph --oneline)]\n");
    for (int i = 0; i < g_repo.commit_count; ++i) {
        const VgCommit *c = &g_repo.commits[i];
        /* ASCII lane prefix */
        for (int l = 0; l < VG_MAX_LANES; ++l) {
            if (l == c->lane) sb_puts(&sb, "* ");
            else if (l == 0)  sb_puts(&sb, "| ");
            else              sb_puts(&sb, "  ");
        }
        sb_putn(&sb, c->sha, 7);
        sb_putc(&sb, ' ');

        /* Refs */
        int any_ref = 0;
        for (int b = 0; b < g_repo.branch_count; ++b) {
            if (g_repo.branches[b].tip == i) {
                sb_puts(&sb, any_ref ? ", " : "(");
                if (g_repo.branches[b].is_head) sb_puts(&sb, "HEAD -> ");
                sb_puts(&sb, g_repo.branches[b].name);
                any_ref = 1;
            }
        }
        for (int t = 0; t < g_repo.tag_count; ++t) {
            if (g_repo.tags[t].commit == i) {
                sb_puts(&sb, any_ref ? ", tag: " : "(tag: ");
                sb_puts(&sb, g_repo.tags[t].name);
                any_ref = 1;
            }
        }
        if (any_ref) sb_puts(&sb, ") ");
        sb_puts(&sb, c->subject);
        sb_puts(&sb, "  [+");
        sb_put_int(&sb, c->total_add);
        sb_puts(&sb, "/-");
        sb_put_int(&sb, c->total_del);
        sb_puts(&sb, "]\n");
    }

    sb_puts(&sb, "\n[FULL COMMIT LOG]\n");
    for (int i = 0; i < g_repo.commit_count; ++i) {
        const VgCommit *c = &g_repo.commits[i];
        sb_puts(&sb, "commit ");
        sb_puts(&sb, c->sha);
        sb_puts(&sb, "\nAuthor: ");
        sb_puts(&sb, c->author);
        sb_puts(&sb, "\nDate:   ");
        sb_puts(&sb, c->date);
        sb_puts(&sb, "\nBranch: ");
        sb_puts(&sb, c->branch);
        if (c->parent1 >= 0) {
            sb_puts(&sb, "\nParent: ");
            sb_puts(&sb, g_repo.commits[c->parent1].sha);
        }
        if (c->parent2 >= 0) {
            sb_puts(&sb, "\nMerge:  ");
            sb_puts(&sb, g_repo.commits[c->parent2].sha);
        }
        sb_puts(&sb, "\n\n    ");
        sb_puts(&sb, c->subject);
        sb_puts(&sb, "\n\n");
        for (int f = 0; f < c->file_count; ++f) {
            const VgFileChange *fc = &c->files[f];
            sb_puts(&sb, "    ");
            sb_putc(&sb, fc->status);
            sb_puts(&sb, "  ");
            sb_puts(&sb, fc->path);
            sb_puts(&sb, "  (+");
            sb_put_int(&sb, fc->added);
            sb_puts(&sb, " -");
            sb_put_int(&sb, fc->deleted);
            sb_puts(&sb, ")\n");
        }
        sb_putc(&sb, '\n');
    }

    return sb.len;
}

static long vg_save_unique_text(const char *base_no_ext, const char *ext,
                                const char *data, unsigned len,
                                char *saved_path, int path_cap) {
    VgStrBuf sb;
    sb_init(&sb, saved_path, path_cap);
    sb_puts(&sb, base_no_ext);
    sb_puts(&sb, ext);
    long rc = vibe_save_file(saved_path, data, len);
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        sb_init(&sb, saved_path, path_cap);
        sb_puts(&sb, base_no_ext);
        sb_putc(&sb, '-');
        sb_put_int(&sb, n);
        sb_puts(&sb, ext);
        rc = vibe_save_file(saved_path, data, len);
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long vg_save_unique_bmp(const char *base_no_ext, char *saved_path, int path_cap) {
    VgStrBuf sb;
    sb_init(&sb, saved_path, path_cap);
    sb_puts(&sb, base_no_ext);
    sb_puts(&sb, ".bmp");
    long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        sb_init(&sb, saved_path, path_cap);
        sb_puts(&sb, base_no_ext);
        sb_putc(&sb, '-');
        sb_put_int(&sb, n);
        sb_puts(&sb, ".bmp");
        rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void vg_export_log_interactive(unsigned now_ms) {
    int n = vg_build_git_log_report(g_export_buf, (int)VG_EXPORT_CAP);
    char saved[80];
    long rc = vg_save_unique_text("/home/user/git-log", ".txt", g_export_buf, (unsigned)n,
                                  saved, (int)sizeof(saved));
    char msg[96];
    VgStrBuf sb;
    sb_init(&sb, msg, (int)sizeof(msg));
    if (rc >= 0) {
        sb_puts(&sb, "Exported ");
        sb_puts(&sb, saved);
        sb_puts(&sb, " (");
        sb_put_int(&sb, n);
        sb_puts(&sb, " B)");
        vg_set_toast(msg, AG_OK, now_ms);
    } else {
        sb_puts(&sb, "Log export failed (err ");
        sb_put_int(&sb, rc);
        sb_putc(&sb, ')');
        vg_set_toast(msg, AG_DANGER, now_ms);
    }
}

static void vg_export_bmp_interactive(unsigned now_ms) {
    char saved[80];
    long rc = vg_save_unique_bmp("/home/user/vibegit", saved, (int)sizeof(saved));
    char msg[96];
    VgStrBuf sb;
    sb_init(&sb, msg, (int)sizeof(msg));
    if (rc >= 54) {
        sb_puts(&sb, "Saved BMP ");
        sb_puts(&sb, saved);
        vg_set_toast(msg, AG_OK, now_ms);
    } else {
        sb_puts(&sb, "BMP save failed (err ");
        sb_put_int(&sb, rc);
        sb_putc(&sb, ')');
        vg_set_toast(msg, AG_DANGER, now_ms);
    }
}

/* =========================================================================
 * Keyboard Input Handler
 * ========================================================================= */

/* Returns: -1 = quit, 0 = ignored, 1 = redraw */
static int vg_handle_key(int key, int *want_reload, int *want_log, int *want_bmp) {
    if (key == 27 || key == 'q' || key == 'Q') return -1;

    /* Tabs */
    if (key == '1') { g_tab = VG_TAB_GRAPH;    return 1; }
    if (key == '2') { g_tab = VG_TAB_STATUS;   return 1; }
    if (key == '3') { g_tab = VG_TAB_BRANCHES; return 1; }

    /* Global actions */
    if (key == 'e' || key == 'E') { *want_log = 1;    return 1; }
    if (key == 'S' || key == 'b' || key == 'B') { *want_bmp = 1; return 1; }
    if (key == 'r' || key == 'R') { *want_reload = 1; return 1; }

    if (g_tab == VG_TAB_GRAPH) {
        /* Commit DAG navigation (w/s or k/j) */
        if (key == 'w' || key == 'k') {
            int vr = vg_commit_vis_row(g_sel_commit);
            if (vr > 0) { vg_select_commit(g_vis_commits[vr - 1]); return 1; }
            return 0;
        }
        if (key == 's' || key == 'j') {
            int vr = vg_commit_vis_row(g_sel_commit);
            if (vr >= 0 && vr + 1 < g_vis_count) { vg_select_commit(g_vis_commits[vr + 1]); return 1; }
            return 0;
        }
        /* Cycle changed file */
        if (key == 'f' || key == 'F' || key == '\t') {
            if (g_repo.commit_count > 0) {
                int fc = g_repo.commits[g_sel_commit].file_count;
                if (fc > 0) {
                    g_sel_file = (g_sel_file + 1) % fc;
                    g_diff_scroll = 0;
                    g_diff_hscroll = 0;
                    vg_refresh_active_diff();
                    return 1;
                }
            }
        }
        /* Toggle Unified <-> Side-by-Side Split diff */
        if (key == 'v' || key == 'V' || key == 'u' || key == 'U') {
            g_diff_mode = (g_diff_mode == VG_DIFF_UNIFIED) ? VG_DIFF_SPLIT : VG_DIFF_UNIFIED;
            g_diff_scroll = 0;
            g_diff_hscroll = 0;
            return 1;
        }
        /* Scroll diff vertically / horizontally */
        if (key == '[' || key == '-') { g_diff_scroll -= 3; vg_clamp_diff_scroll(); return 1; }
        if (key == ']' || key == '=') { g_diff_scroll += 3; vg_clamp_diff_scroll(); return 1; }
        if (key == 'a') { g_diff_hscroll -= 4; vg_clamp_diff_scroll(); return 1; }
        if (key == 'd') { g_diff_hscroll += 4; vg_clamp_diff_scroll(); return 1; }
        if (key == '0') { g_diff_hscroll = 0;  vg_clamp_diff_scroll(); return 1; }

        /* Jump to parent / HEAD */
        if (key == 'p' || key == 'P') {
            if (g_repo.commit_count > 0 && g_repo.commits[g_sel_commit].parent1 >= 0) {
                vg_select_commit(g_repo.commits[g_sel_commit].parent1);
                return 1;
            }
        }
        if (key == 'h' || key == 'H') {
            vg_select_commit(g_repo.head_commit);
            return 1;
        }
    } else if (g_tab == VG_TAB_STATUS) {
        if (key == 'w' || key == 'k') {
            if (g_sel_work > 0) { g_sel_work--; return 1; }
        }
        if (key == 's' || key == 'j') {
            if (g_sel_work + 1 < g_repo.work_count) { g_sel_work++; return 1; }
        }
        if (key == ' ' || key == '\n' || key == '\r') {
            if (g_sel_work >= 0 && g_sel_work < g_repo.work_count) {
                g_repo.work[g_sel_work].staged = !g_repo.work[g_sel_work].staged;
                return 1;
            }
        }
    } else if (g_tab == VG_TAB_BRANCHES) {
        if (key == 'w' || key == 'k') {
            if (g_sel_branch > 0) { g_sel_branch--; return 1; }
        }
        if (key == 's' || key == 'j') {
            if (g_sel_branch + 1 < g_repo.branch_count) { g_sel_branch++; return 1; }
        }
        if (key == '\n' || key == '\r' || key == ' ') {
            if (g_sel_branch >= 0 && g_sel_branch < g_repo.branch_count) {
                int tip = g_repo.branches[g_sel_branch].tip;
                g_branch_filter = -1;
                vg_rebuild_visible_commits();
                if (tip >= 0) vg_select_commit(tip);
                g_tab = VG_TAB_GRAPH;
                return 1;
            }
        }
    }

    return 0;
}

/* =========================================================================
 * CLI Help & Headless Self-Test
 * ========================================================================= */

static void vg_print_help(void) {
    vibe_print(
        "VibeGit - Graphical Git Repository Browser, Commit DAG & Diff Studio\n"
        "Usage: run vibegit [-C REPO | VGIT_FILE | --self-test | --help]\n"
        "  -C REPO         Open /home/user/<REPO>.vgit* pack created by /bin/git\n"
        "  VGIT_FILE       Load explicit VGIT0001 binary pack or text manifest\n"
        "  (no args)       Auto-load /home/user/.vgit* or VibeOS Kernel History demo\n"
        "  --self-test     Verify SHA-1, DAG layout, diff & render /home/user/vibegit-test.bmp\n"
        "  --help          Show this usage message\n"
        "Controls (640x360 studio):\n"
        "  1 / 2 / 3       Switch Tabs: Commit Graph | Working Tree & Status | Branches & Tags\n"
        "  w / s (k / j)   Select previous / next commit, file, or branch\n"
        "  f / Tab         Cycle changed files in selected commit\n"
        "  v / u           Toggle Unified Diff <-> Side-by-Side Split Diff\n"
        "  [ / ]           Scroll diff up / down (a / d / 0 = horizontal pan)\n"
        "  p / h           Jump to parent commit / HEAD commit\n"
        "  r               Reload live /home/user/.vgit* repository\n"
        "  e               Export repository summary to /home/user/git-log.txt\n"
        "  S / b           Save 24-bit BMP screenshot to /home/user/vibegit.bmp\n"
        "  q / Esc         Quit cleanly\n"
    );
}

static unsigned vg_fb_hash(void) {
    unsigned h = 2166136261u;
    for (int y = 0; y < AG_H; y += 3) {
        for (int x = 0; x < AG_W; x += 3) {
            h ^= ag_fb[y * AG_W + x];
            h *= 16777619u;
        }
    }
    return h;
}

static int vg_run_self_test(void) {
    /* Headless allocation (works without opening GUI canvas) */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) { vibe_print("vibegit: FAIL (alloc fb)\n"); return 1; }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) { vibe_print("vibegit: FAIL (alloc scratch)\n"); return 1; }
    }
    if (vg_alloc_workspace() < 0) {
        vibe_print("vibegit: FAIL (alloc workspace)\n");
        return 1;
    }

    /* 1. Verify FIPS 180-4 SHA-1 cryptographic vectors */
    char sha[41];
    vg_sha1_hex("", 0u, sha);
    if (!ag_streq(sha, "da39a3ee5e6b4b0d3255bfef95601890afd80709")) {
        vibe_print("vibegit: FAIL (sha1 empty)\n");
        return 1;
    }
    vg_sha1_hex("abc", 3u, sha);
    if (!ag_streq(sha, "a9993e364706816aba3e25717850c26c9cd0d89d")) {
        vibe_print("vibegit: FAIL (sha1 abc)\n");
        return 1;
    }
    const char *v3 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    vg_sha1_hex(v3, 56u, sha);
    if (!ag_streq(sha, "84983e441c3bd26ebaae4aa1f95129e5e54670f1")) {
        vibe_print("vibegit: FAIL (sha1 vector3)\n");
        return 1;
    }

    /* 2. Build & validate multi-branch VibeOS Kernel History DAG */
    vg_load_repository(1);
    if (g_repo.commit_count != 15 || g_repo.branch_count != 4 || g_repo.tag_count != 3) {
        vibe_print("vibegit: FAIL (demo repo counts)\n");
        return 1;
    }

    /* Validate DAG topology, lane assignments, SHA-1 validity & merge edges */
    int merge_count = 0;
    for (int i = 0; i < g_repo.commit_count; ++i) {
        const VgCommit *c = &g_repo.commits[i];
        if (ag_slen(c->sha) != 40 || c->lane < 0 || c->lane >= VG_MAX_LANES) {
            vibe_print("vibegit: FAIL (commit sha/lane)\n");
            return 1;
        }
        if (c->parent1 >= 0 && (c->parent1 <= i || c->parent1 >= g_repo.commit_count)) {
            vibe_print("vibegit: FAIL (dag parent1 order)\n");
            return 1;
        }
        if (c->parent2 >= 0) {
            if (c->parent2 <= i || c->parent2 >= g_repo.commit_count) {
                vibe_print("vibegit: FAIL (dag parent2 order)\n");
                return 1;
            }
            merge_count++;
        }
        if (c->file_count < 2) {
            vibe_print("vibegit: FAIL (commit files)\n");
            return 1;
        }
    }
    if (merge_count != 3) {
        vibe_print("vibegit: FAIL (merge count)\n");
        return 1;
    }
    /* Verify distinct lanes for main (0), feature/ssh (1), feature/audio (2), hotfix/boot (3) */
    if (g_repo.branches[0].lane != 0 || g_repo.branches[1].lane != 1 ||
        g_repo.branches[2].lane != 2 || g_repo.branches[3].lane != 3 ||
        g_repo.branches[2].ahead != 1 || g_repo.branches[1].merged != 1) {
        vibe_print("vibegit: FAIL (branch lanes/ancestry)\n");
        return 1;
    }

    /* 3. Verify LCS Unified & Split Diff computation */
    vg_select_commit(8); /* has ~M glass.c and -D legacy_blit.c */
    if (g_uni_count < 4 || g_split_count < 4 || g_diff_cur_add <= 0 || g_diff_cur_del <= 0) {
        vibe_print("vibegit: FAIL (diff engine)\n");
        return 1;
    }

    /* 4. Verify live .vgit parser on structured + diff payload */
    const char *sample_vgit =
        "HEAD ref: refs/heads/main\n"
        "commit 1111111111111111111111111111111111111111\n"
        "parent 2222222222222222222222222222222222222222\n"
        "branch main\n"
        "tag v0.2\n"
        "author Tester <t@vibeos>\n"
        "date 2026-12-25\n"
        "message add live vgit support\n"
        "file M /home/user/notes.txt\n"
        "@@ -1,2 +1,3 @@\n"
        " hello\n"
        "-old line\n"
        "+new line\n"
        "+extra line\n"
        "---\n"
        "commit 2222222222222222222222222222222222222222\n"
        "branch main\n"
        "author Tester <t@vibeos>\n"
        "date 2026-12-24\n"
        "message initial commit\n"
        "file A /home/user/notes.txt\n";
    VgRepo tmp_r;
    vu_memset(&tmp_r, 0, sizeof(tmp_r));
    int parsed = vg_parse_vgit_buffer(&tmp_r, sample_vgit, ag_slen(sample_vgit));
    vg_compute_commit_hashes(&tmp_r);
    vg_compute_dag_layout(&tmp_r);
    if (parsed != 2 || tmp_r.commit_count != 2 || tmp_r.commits[0].parent1 != 1 ||
        tmp_r.tag_count != 1 || tmp_r.commits[0].total_add != 2 || tmp_r.commits[0].total_del != 1) {
        vibe_print("vibegit: FAIL (vgit parser)\n");
        return 1;
    }

    /* 4b. Verify native /bin/git "VGIT0001" binary pack decoder with CRC-32 */
    {
        vu_u8 pack[512];
        vu_u8 *p = pack + VG_VGIT_HDR_SIZE;
        const char *b0 = "line one\nline two\n";
        const char *b1 = "line one\nline two updated\nline three\n";
        vu_u8 s_b0[20], s_b1[20], s_c0[20], s_c1[20], s_t0[20];
        for (int k = 0; k < 20; ++k) {
            s_b0[k] = (vu_u8)(0x10u + k);
            s_b1[k] = (vu_u8)(0x30u + k);
            s_c0[k] = (vu_u8)(0xa0u + k);
            s_c1[k] = (vu_u8)(0xb0u + k);
            s_t0[k] = (vu_u8)(0x50u + k);
        }
        /* HEAD: attached "main" */
        *p++ = 0u;
        *p++ = 4u; vu_memcpy(p, "main", 4u); p += 4;
        /* Counts: 2 blobs, 2 commits, 2 branches, 1 tag, 1 index */
        vg_put_u16_le(p, 2u); p += 2;
        vg_put_u16_le(p, 2u); p += 2;
        vg_put_u16_le(p, 2u); p += 2;
        vg_put_u16_le(p, 1u); p += 2;
        vg_put_u16_le(p, 1u); p += 2;
        /* Blob 0 & Blob 1 */
        vu_memcpy(p, s_b0, 20u); p += 20;
        vg_put_u32_le(p, (vu_u32)ag_slen(b0)); p += 4;
        vu_memcpy(p, b0, (unsigned)ag_slen(b0)); p += ag_slen(b0);
        vu_memcpy(p, s_b1, 20u); p += 20;
        vg_put_u32_le(p, (vu_u32)ag_slen(b1)); p += 4;
        vu_memcpy(p, b1, (unsigned)ag_slen(b1)); p += ag_slen(b1);
        /* Commit 0 (oldest, root): file notes.txt -> b0 */
        vu_memcpy(p, s_c0, 20u); p += 20;
        vu_memcpy(p, s_t0, 20u); p += 20;
        *p++ = 0u; vu_memset(p, 0, 20u); p += 20;
        vg_put_u32_le(p, 1000u); p += 4;
        *p++ = 3u; vu_memcpy(p, "Ted", 3u); p += 3;
        vg_put_u16_le(p, 9u); p += 2; vu_memcpy(p, "init pack", 9u); p += 9;
        vg_put_u16_le(p, 1u); p += 2;
        *p++ = 9u; vu_memcpy(p, "notes.txt", 9u); p += 9;
        vu_memcpy(p, s_b0, 20u); p += 20;
        /* Commit 1 (newest, parent=c0): file notes.txt -> b1 */
        vu_memcpy(p, s_c1, 20u); p += 20;
        vu_memcpy(p, s_t0, 20u); p += 20;
        *p++ = 1u; vu_memcpy(p, s_c0, 20u); p += 20;
        vg_put_u32_le(p, 2500u); p += 4;
        *p++ = 4u; vu_memcpy(p, "Maya", 4u); p += 4;
        vg_put_u16_le(p, 11u); p += 2; vu_memcpy(p, "update note", 11u); p += 11;
        vg_put_u16_le(p, 1u); p += 2;
        *p++ = 9u; vu_memcpy(p, "notes.txt", 9u); p += 9;
        vu_memcpy(p, s_b1, 20u); p += 20;
        /* Branches: main->c1, feature/ssh->c0 */
        *p++ = 4u; vu_memcpy(p, "main", 4u); p += 4;
        *p++ = 1u; vu_memcpy(p, s_c1, 20u); p += 20;
        *p++ = 11u; vu_memcpy(p, "feature/ssh", 11u); p += 11;
        *p++ = 1u; vu_memcpy(p, s_c0, 20u); p += 20;
        /* Tag: v1.0->c1 */
        *p++ = 4u; vu_memcpy(p, "v1.0", 4u); p += 4;
        vu_memcpy(p, s_c1, 20u); p += 20;
        /* Index: notes.txt -> b1 */
        *p++ = 9u; vu_memcpy(p, "notes.txt", 9u); p += 9;
        vu_memcpy(p, s_b1, 20u); p += 20;

        unsigned plen = (unsigned)(p - (pack + VG_VGIT_HDR_SIZE));
        vu_u32 crc = vu_crc32_update(0u, pack + VG_VGIT_HDR_SIZE, plen);
        vu_memcpy(pack, "VGIT0001", 8u);
        vg_put_u32_le(pack + 8u, 0u);
        vg_put_u32_le(pack + 12u, plen);
        vg_put_u32_le(pack + 16u, crc);
        vg_put_u32_le(pack + 20u, 3u);

        VgRepo bin_r;
        vu_memset(&bin_r, 0, sizeof(bin_r));
        int bn = vg_parse_vgit_binary_pack(&bin_r, pack, VG_VGIT_HDR_SIZE + plen);
        vg_compute_commit_hashes(&bin_r);
        vg_compute_dag_layout(&bin_r);
        if (bn != 2 || bin_r.commit_count != 2 || bin_r.branch_count != 2 ||
            bin_r.tag_count != 1 || bin_r.commits[0].parent1 != 1 ||
            bin_r.commits[0].file_count != 1 || bin_r.commits[0].files[0].status != VG_ST_MODIFIED ||
            bin_r.commits[0].total_add != 2 || bin_r.commits[0].total_del != 1 ||
            bin_r.commits[1].files[0].status != VG_ST_ADDED) {
            vibe_print("vibegit: FAIL (VGIT0001 binary pack)\n");
            return 1;
        }
    }

    /* 5. Verify log export formatter */
    int log_len = vg_build_git_log_report(g_export_buf, (int)VG_EXPORT_CAP);
    if (log_len < 400 ||
        !vg_str_contains(g_export_buf, log_len, "HEAD -> main") ||
        !vg_str_contains(g_export_buf, log_len, "feature/ssh") ||
        !vg_str_contains(g_export_buf, log_len, "feature/audio") ||
        !vg_str_contains(g_export_buf, log_len, "hotfix/boot")) {
        vibe_print("vibegit: FAIL (log report)\n");
        return 1;
    }

    /* 6. Render all 3 tabs + Split Diff offscreen & confirm distinct non-blank frames */
    int chg = 0, wr = 0, wl = 0, wb = 0;

    g_tab = VG_TAB_STATUS;
    vg_draw_frame(0, -1, -1, 0u, &chg, &wr, &wl, &wb);
    unsigned h_status = vg_fb_hash();

    g_tab = VG_TAB_BRANCHES;
    vg_draw_frame(0, -1, -1, 0u, &chg, &wr, &wl, &wb);
    unsigned h_branches = vg_fb_hash();

    g_tab = VG_TAB_GRAPH;
    vg_select_commit(0);
    g_diff_mode = VG_DIFF_SPLIT;
    vg_draw_frame(0, -1, -1, 0u, &chg, &wr, &wl, &wb);
    unsigned h_split = vg_fb_hash();

    g_diff_mode = VG_DIFF_UNIFIED;
    vg_draw_frame(0, -1, -1, 0u, &chg, &wr, &wl, &wb);
    unsigned h_graph = vg_fb_hash();

    if (h_graph == h_status || h_graph == h_branches || h_graph == h_split || h_status == h_branches) {
        vibe_print("vibegit: FAIL (distinct renders)\n");
        return 1;
    }

    /* 7. Save & verify /home/user/vibegit-test.bmp */
    const char *bmp_path = "/home/user/vibegit-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc < 54 && brc != -VIBE_EEXIST) {
        vibe_print("vibegit: FAIL (bmp save)\n");
        return 1;
    }
    unsigned char bhdr[54];
    if (vibe_pread_file(bmp_path, bhdr, 54u, 0u) < 54 ||
        bhdr[0] != 'B' || bhdr[1] != 'M' || ag_rd16(bhdr + 28) != 24u) {
        vibe_print("vibegit: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibegit: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point & Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    g_cli_repo_path[0] = 0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vg_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vg_run_self_test();
        }
        if (ag_streq(argv[i], "-C") && i + 1 < argc) {
            ag_scpy(g_cli_repo_path, argv[++i], (int)sizeof(g_cli_repo_path));
            continue;
        }
        if (argv[i][0] == '-') {
            vibe_print("vibegit: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vg_print_help();
            return 1;
        }
        ag_scpy(g_cli_repo_path, argv[i], (int)sizeof(g_cli_repo_path));
    }

    if (ag_init() < 0) {
        vibe_print("vibegit: canvas unavailable\n");
        return 1;
    }
    if (vg_alloc_workspace() < 0) {
        vibe_print("vibegit: out of memory\n");
        return 1;
    }

    vg_load_repository(0);

    int need_redraw = 1;

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();

        if (g_toast[0] && (int)(now_ms - g_toast_until) >= 0) {
            g_toast[0] = 0;
            need_redraw = 1;
        }

        if (need_redraw) {
            int chg = 0, wr = 0, wl = 0, wb = 0;
            vg_draw_frame(0, -1, -1, now_ms, &chg, &wr, &wl, &wb);
            if (ag_present() < 0) break;
            need_redraw = 0;
        }

        int quit = 0;
        int want_reload = 0;
        int want_log = 0;
        int want_bmp = 0;

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            int res = vg_handle_key((int)k, &want_reload, &want_log, &want_bmp);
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
            vg_draw_frame(1, (int)rx, (int)ry, now_ms, &chg, &want_reload, &want_log, &want_bmp);
            if (chg) need_redraw = 1;
        }
        if (quit) break;

        if (want_reload) {
            g_force_demo = 0;
            vg_load_repository(g_force_demo);
            vg_set_toast(g_repo.is_live
                             ? "Reloaded live /home/user/.vgit* repository"
                             : "No /home/user/.vgit* found; loaded VibeOS Kernel demo",
                         g_repo.is_live ? AG_OK : VG_COL_MAIN, now_ms);
            need_redraw = 1;
        }
        if (want_log) {
            vg_export_log_interactive(now_ms);
            need_redraw = 1;
        }
        if (want_bmp) {
            int chg = 0, wr = 0, wl = 0, wb = 0;
            vg_draw_frame(0, -1, -1, now_ms, &chg, &wr, &wl, &wb);
            vg_export_bmp_interactive(now_ms);
            need_redraw = 1;
        }

        if (!need_redraw) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
