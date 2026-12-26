/* VibeFont -- Pixel Font & 8x8 Icon Designer Studio for VibeOS
 * Native x86-64 ELF64 freestanding C99 graphical application (640x360).
 * 95-glyph editable 8x8 bitmap font preloaded from ag_font5x7, zoomed 192x192
 * glyph editor with typography guides, clickable ASCII character map,
 * live 1x & 2x specimen preview, C-header (.h) and 24-bit BMP export. */

#include "art_gfx.h"
#include "vibe_util.h"

#define VF_GLYPHS       95
#define VF_FIRST_CH     32
#define VF_LAST_CH      126
#define VF_UNDO_MAX     64

/* Exported specimen BMP dimensions: 160x120x3 + 54 = 57,654 <= 65,536 (VIBE_IO_MAX) */
#define VF_BMP_W        160
#define VF_BMP_H        120
#define VF_BMP_STRIDE   (VF_BMP_W * 3u)
#define VF_BMP_BYTES    (54u + VF_BMP_STRIDE * (unsigned)VF_BMP_H)

/* Workspace layout constants (640x360) */
#define ED_PANEL_X      6
#define ED_PANEL_Y      28
#define ED_PANEL_W      220
#define ED_PANEL_H      234
#define ED_X            22
#define ED_Y            58
#define ED_CELL         24
#define ED_SIZE         (8 * ED_CELL) /* 192x192 */

#define TOOL_PANEL_X    230
#define TOOL_PANEL_Y    28
#define TOOL_PANEL_W    116
#define TOOL_PANEL_H    234

#define MAP_PANEL_X     350
#define MAP_PANEL_Y     28
#define MAP_PANEL_W     284
#define MAP_PANEL_H     234
#define MAP_X           360
#define MAP_Y           51
#define MAP_COLS        12
#define MAP_ROWS        8
#define MAP_CW          22
#define MAP_CH          24

#define SPEC_PANEL_X    6
#define SPEC_PANEL_Y    266
#define SPEC_PANEL_W    628
#define SPEC_PANEL_H    74

#define SAMPLE_COUNT    4

typedef struct {
    int glyph_idx;
    unsigned char data[8];
} UndoEntry;

typedef struct {
    int cur;            /* Selected glyph index 0..94 (ASCII 32..126) */
    int sample_idx;     /* Active specimen text preset 0..3 */
    int type_all_keys;  /* 0 = e/s export + 93 keys pick; 1 = all 95 keys pick */
    int clip_valid;
    int clip_src;
    unsigned char clip[8];
    int undo_count;
    int h_seq;          /* Next sequence number for font.h exports */
    int bmp_seq;        /* Next sequence number for font.bmp exports */
    char status[96];
} FontApp;

static unsigned char font_glyphs[VF_GLYPHS][8];
static unsigned char default_glyphs[VF_GLYPHS][8];
static UndoEntry undo_stack[VF_UNDO_MAX];

static const char *const SAMPLE_TEXTS[SAMPLE_COUNT] = {
    "VibeOS 2026: The quick brown fox 0123456789!",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz",
    "0123456789 !@#$%^&*()_+-=[]{}|;:',.<>/?~",
    "" /* Dynamic rhythm test built around selected glyph */
};

/* =========================================================================
 * String & Buffer Formatting Helpers (Freestanding, Zero Libc)
 * ========================================================================= */

static int ensure_io_scratch(void) {
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static void sb_append_ch(char *dst, int *pos, int cap, char c) {
    if (*pos < cap - 1) {
        dst[(*pos)++] = c;
        dst[*pos] = 0;
    }
}

static void sb_append_str(char *dst, int *pos, int cap, const char *s) {
    while (s && *s && *pos < cap - 1) {
        dst[(*pos)++] = *s++;
    }
    if (cap > 0) dst[*pos] = 0;
}

static void sb_append_int(char *dst, int *pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_append_str(dst, pos, cap, tmp);
}

static void sb_append_hex2(char *dst, int *pos, int cap, unsigned char v, int upper) {
    const char *hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    sb_append_ch(dst, pos, cap, hex[(v >> 4) & 15u]);
    sb_append_ch(dst, pos, cap, hex[v & 15u]);
}

static int glyph_eq(const unsigned char a[8], const unsigned char b[8]) {
    for (int r = 0; r < 8; ++r) {
        if (a[r] != b[r]) return 0;
    }
    return 1;
}

static void glyph_copy(unsigned char dst[8], const unsigned char src[8]) {
    for (int r = 0; r < 8; ++r) dst[r] = src[r];
}

static int glyph_is_empty(const unsigned char g[8]) {
    for (int r = 0; r < 8; ++r) {
        if (g[r] != 0) return 0;
    }
    return 1;
}

static int count_modified_glyphs(void) {
    int n = 0;
    for (int i = 0; i < VF_GLYPHS; ++i) {
        if (!glyph_eq(font_glyphs[i], default_glyphs[i])) ++n;
    }
    return n;
}

/* =========================================================================
 * 8x8 Bitmap Font Initialization & Pure Bit-Manipulation Primitives
 * Row-major: g[row] (0=top..7=bottom), bit 7 (0x80) = leftmost pixel (col 0).
 * ========================================================================= */

static void preload_glyph_from_5x7(int idx, unsigned char out[8]) {
    for (int r = 0; r < 8; ++r) out[r] = 0;
    if (idx < 0 || idx >= VF_GLYPHS) return;
    const unsigned char *cols = ag_font5x7[idx];
    /* Center 5x7 glyph in 8x8 cell:
     * ox = 1 -> cols 1..5 occupied (1px left pad, 2px right pad / inter-char gap)
     * oy = 0 -> rows 0..6 occupied (cap height at row 0, baseline below row 6,
     *           row 7 reserved for custom descenders and line spacing). */
    for (int c = 0; c < 5; ++c) {
        unsigned char col_bits = cols[c];
        unsigned char bit = (unsigned char)(0x80u >> (c + 1));
        for (int r = 0; r < 7; ++r) {
            if (col_bits & (1u << r)) {
                out[r] |= bit;
            }
        }
    }
}

static void preload_all_glyphs(void) {
    for (int i = 0; i < VF_GLYPHS; ++i) {
        preload_glyph_from_5x7(i, default_glyphs[i]);
        glyph_copy(font_glyphs[i], default_glyphs[i]);
    }
}

static int glyph_get_px(const unsigned char g[8], int x, int y) {
    if ((unsigned)x >= 8u || (unsigned)y >= 8u) return 0;
    return (g[y] & (unsigned char)(0x80u >> x)) ? 1 : 0;
}

static void glyph_toggle_px(unsigned char g[8], int x, int y) {
    if ((unsigned)x >= 8u || (unsigned)y >= 8u) return;
    g[y] ^= (unsigned char)(0x80u >> x);
}

static void glyph_shift_up(unsigned char g[8]) {
    unsigned char top = g[0];
    for (int r = 0; r < 7; ++r) g[r] = g[r + 1];
    g[7] = top;
}

static void glyph_shift_down(unsigned char g[8]) {
    unsigned char bot = g[7];
    for (int r = 7; r > 0; --r) g[r] = g[r - 1];
    g[0] = bot;
}

static void glyph_shift_left(unsigned char g[8]) {
    for (int r = 0; r < 8; ++r) {
        unsigned char b = g[r];
        g[r] = (unsigned char)(((b << 1) | (b >> 7)) & 0xffu);
    }
}

static void glyph_shift_right(unsigned char g[8]) {
    for (int r = 0; r < 8; ++r) {
        unsigned char b = g[r];
        g[r] = (unsigned char)(((b >> 1) | (b << 7)) & 0xffu);
    }
}

static void glyph_flip_h(unsigned char g[8]) {
    for (int r = 0; r < 8; ++r) {
        unsigned char b = g[r];
        unsigned char rev = 0;
        for (int i = 0; i < 8; ++i) {
            if (b & (1u << i)) rev |= (unsigned char)(0x80u >> i);
        }
        g[r] = rev;
    }
}

static void glyph_flip_v(unsigned char g[8]) {
    for (int r = 0; r < 4; ++r) {
        unsigned char tmp = g[r];
        g[r] = g[7 - r];
        g[7 - r] = tmp;
    }
}

static void glyph_invert(unsigned char g[8]) {
    for (int r = 0; r < 8; ++r) {
        g[r] = (unsigned char)(~g[r]);
    }
}

static void glyph_clear(unsigned char g[8]) {
    for (int r = 0; r < 8; ++r) g[r] = 0;
}

/* =========================================================================
 * Undo History & Stateful Glyph Editing Operations
 * ========================================================================= */

static void push_undo(FontApp *st, int idx) {
    if (st->undo_count >= VF_UNDO_MAX) {
        for (int i = 0; i < VF_UNDO_MAX - 1; ++i) {
            undo_stack[i] = undo_stack[i + 1];
        }
        st->undo_count = VF_UNDO_MAX - 1;
    }
    undo_stack[st->undo_count].glyph_idx = idx;
    glyph_copy(undo_stack[st->undo_count].data, font_glyphs[idx]);
    st->undo_count++;
}

static void set_glyph_status(FontApp *st, const char *action, int idx) {
    int k = 0;
    int ch = idx + VF_FIRST_CH;
    sb_append_str(st->status, &k, (int)sizeof(st->status), action);
    sb_append_str(st->status, &k, (int)sizeof(st->status), " '");
    sb_append_ch(st->status, &k, (int)sizeof(st->status), (char)ch);
    sb_append_str(st->status, &k, (int)sizeof(st->status), "' (#");
    sb_append_int(st->status, &k, (int)sizeof(st->status), ch);
    sb_append_str(st->status, &k, (int)sizeof(st->status), " 0x");
    sb_append_hex2(st->status, &k, (int)sizeof(st->status), (unsigned char)ch, 1);
    sb_append_ch(st->status, &k, (int)sizeof(st->status), ')');
}

static void select_glyph(FontApp *st, int idx) {
    if (idx < 0) idx = 0;
    if (idx >= VF_GLYPHS) idx = VF_GLYPHS - 1;
    st->cur = idx;
    set_glyph_status(st, "Selected", idx);
}

static void do_undo(FontApp *st) {
    if (st->undo_count <= 0) {
        ag_scpy(st->status, "Nothing to undo", (int)sizeof(st->status));
        return;
    }
    st->undo_count--;
    int idx = undo_stack[st->undo_count].glyph_idx;
    if (idx >= 0 && idx < VF_GLYPHS) {
        glyph_copy(font_glyphs[idx], undo_stack[st->undo_count].data);
        st->cur = idx;
        int k = 0;
        sb_append_str(st->status, &k, (int)sizeof(st->status), "Undid edit on '");
        sb_append_ch(st->status, &k, (int)sizeof(st->status), (char)(idx + VF_FIRST_CH));
        sb_append_str(st->status, &k, (int)sizeof(st->status), "' (");
        sb_append_int(st->status, &k, (int)sizeof(st->status), st->undo_count);
        sb_append_str(st->status, &k, (int)sizeof(st->status), " left)");
    }
}

static void do_copy_glyph(FontApp *st) {
    glyph_copy(st->clip, font_glyphs[st->cur]);
    st->clip_valid = 1;
    st->clip_src = st->cur;
    set_glyph_status(st, "Copied glyph", st->cur);
}

static void do_paste_glyph(FontApp *st) {
    if (!st->clip_valid) {
        ag_scpy(st->status, "Clipboard empty -- click Copy first", (int)sizeof(st->status));
        return;
    }
    if (glyph_eq(font_glyphs[st->cur], st->clip)) {
        ag_scpy(st->status, "Glyph already matches clipboard", (int)sizeof(st->status));
        return;
    }
    push_undo(st, st->cur);
    glyph_copy(font_glyphs[st->cur], st->clip);
    int k = 0;
    sb_append_str(st->status, &k, (int)sizeof(st->status), "Pasted '");
    sb_append_ch(st->status, &k, (int)sizeof(st->status), (char)(st->clip_src + VF_FIRST_CH));
    sb_append_str(st->status, &k, (int)sizeof(st->status), "' into '");
    sb_append_ch(st->status, &k, (int)sizeof(st->status), (char)(st->cur + VF_FIRST_CH));
    sb_append_ch(st->status, &k, (int)sizeof(st->status), '\'');
}

static void do_reset_glyph(FontApp *st) {
    if (glyph_eq(font_glyphs[st->cur], default_glyphs[st->cur])) {
        set_glyph_status(st, "Already default", st->cur);
        return;
    }
    push_undo(st, st->cur);
    glyph_copy(font_glyphs[st->cur], default_glyphs[st->cur]);
    set_glyph_status(st, "Reset to default", st->cur);
}

static void do_clear_glyph(FontApp *st) {
    if (glyph_is_empty(font_glyphs[st->cur])) {
        set_glyph_status(st, "Already clear", st->cur);
        return;
    }
    push_undo(st, st->cur);
    glyph_clear(font_glyphs[st->cur]);
    set_glyph_status(st, "Cleared", st->cur);
}

/* =========================================================================
 * Custom 8x8 Font Rendering on Framebuffer
 * ========================================================================= */

static void draw_custom_glyph(int x, int y, int idx, unsigned rgb, int scale) {
    if (idx < 0 || idx >= VF_GLYPHS || scale < 1) return;
    const unsigned char *g = font_glyphs[idx];
    for (int r = 0; r < 8; ++r) {
        unsigned char row = g[r];
        if (!row) continue;
        for (int c = 0; c < 8; ++c) {
            if (row & (unsigned char)(0x80u >> c)) {
                if (scale == 1) {
                    ag_px(x + c, y + r, rgb);
                } else {
                    ag_rect(x + c * scale, y + r * scale, scale, scale, rgb);
                }
            }
        }
    }
}

static void draw_custom_text(int x, int y, int max_x, const char *s,
                             unsigned rgb, unsigned hi_rgb, int sel_idx, int scale) {
    int step = 8 * scale;
    while (s && *s && x + step <= max_x) {
        unsigned char ch = (unsigned char)*s++;
        if (ch >= VF_FIRST_CH && ch <= VF_LAST_CH) {
            int idx = (int)(ch - VF_FIRST_CH);
            int is_sel = (idx == sel_idx);
            if (is_sel) {
                ag_rect_a(x, y, step, step, AG_ACCENT, 45);
                ag_rect(x, y + step, step - 1, 1, AG_ACCENT);
            }
            draw_custom_glyph(x, y, idx, is_sel ? hi_rgb : rgb, scale);
        }
        x += step;
    }
}

/* =========================================================================
 * C-Header Export (/home/user/font.h)
 * ========================================================================= */

static int build_c_header(char *buf, int cap) {
    int k = 0;
    sb_append_str(buf, &k, cap,
        "/* Generated by VibeFont -- VibeOS 8x8 Pixel Font & Icon Studio\n"
        " * 95 printable ASCII glyphs (32..126), 8x8 monochrome bitmap.\n"
        " * Row-major: custom_font[ch - 32][row], bit 7 (0x80) = leftmost pixel. */\n"
        "\n"
        "#ifndef VIBEFONT_CUSTOM_FONT_H\n"
        "#define VIBEFONT_CUSTOM_FONT_H\n"
        "\n"
        "static const unsigned char custom_font[95][8] = {\n");

    for (int i = 0; i < VF_GLYPHS; ++i) {
        int ch = i + VF_FIRST_CH;
        sb_append_str(buf, &k, cap, "    { ");
        for (int r = 0; r < 8; ++r) {
            sb_append_str(buf, &k, cap, "0x");
            sb_append_hex2(buf, &k, cap, font_glyphs[i][r], 0);
            if (r < 7) sb_append_str(buf, &k, cap, ", ");
        }
        sb_append_str(buf, &k, cap, (i < VF_GLYPHS - 1) ? " }, /* " : " }  /* ");
        if (ch < 100) sb_append_ch(buf, &k, cap, ' ');
        sb_append_int(buf, &k, cap, ch);
        sb_append_str(buf, &k, cap, " '");
        sb_append_ch(buf, &k, cap, (char)ch);
        sb_append_str(buf, &k, cap, "' */\n");
    }

    sb_append_str(buf, &k, cap,
        "};\n"
        "\n"
        "#endif /* VIBEFONT_CUSTOM_FONT_H */\n");
    return k;
}

static long save_c_header(const char *path, int *out_len) {
    if (ensure_io_scratch() < 0) return -VIBE_ENOMEM;
    char *buf = (char *)ag_io_scratch;
    int len = build_c_header(buf, 65535);
    if (out_len) *out_len = len;
    if (len <= 0 || len >= 65536) return -VIBE_ENOSPC;
    return vibe_save_file(path, buf, (unsigned)len);
}

/* =========================================================================
 * Crisp 160x120 24-bit Specimen Sheet BMP Export (/home/user/font.bmp)
 * ========================================================================= */

static void bmp_px(unsigned char *buf, int x, int y, unsigned rgb) {
    if ((unsigned)x >= (unsigned)VF_BMP_W || (unsigned)y >= (unsigned)VF_BMP_H) return;
    unsigned char *p = buf + 54u + (unsigned)(VF_BMP_H - 1 - y) * VF_BMP_STRIDE + (unsigned)x * 3u;
    p[0] = (unsigned char)(rgb & 0xffu);
    p[1] = (unsigned char)((rgb >> 8) & 0xffu);
    p[2] = (unsigned char)((rgb >> 16) & 0xffu);
}

static void bmp_rect(unsigned char *buf, int x, int y, int w, int h, unsigned rgb) {
    int x0 = ag_max(x, 0), y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, VF_BMP_W), y1 = ag_min(y + h, VF_BMP_H);
    for (int j = y0; j < y1; ++j) {
        for (int i = x0; i < x1; ++i) {
            bmp_px(buf, i, j, rgb);
        }
    }
}

static void bmp_frame(unsigned char *buf, int x, int y, int w, int h, unsigned rgb) {
    bmp_rect(buf, x, y, w, 1, rgb);
    bmp_rect(buf, x, y + h - 1, w, 1, rgb);
    bmp_rect(buf, x, y, 1, h, rgb);
    bmp_rect(buf, x + w - 1, y, 1, h, rgb);
}

static void bmp_ui_text(unsigned char *buf, int x, int y, const char *s, unsigned rgb) {
    while (s && *s) {
        unsigned char c = (unsigned char)*s++;
        if (c >= VF_FIRST_CH && c <= VF_LAST_CH) {
            const unsigned char *col = ag_font5x7[c - VF_FIRST_CH];
            for (int i = 0; i < 5; ++i) {
                unsigned char bits = col[i];
                for (int j = 0; j < 7; ++j) {
                    if (bits & (1u << j)) bmp_px(buf, x + i, y + j, rgb);
                }
            }
        }
        x += 6;
    }
}

static void bmp_custom_glyph(unsigned char *buf, int x, int y, int idx, unsigned rgb) {
    if (idx < 0 || idx >= VF_GLYPHS) return;
    const unsigned char *g = font_glyphs[idx];
    for (int r = 0; r < 8; ++r) {
        unsigned char row = g[r];
        if (!row) continue;
        for (int c = 0; c < 8; ++c) {
            if (row & (unsigned char)(0x80u >> c)) {
                bmp_px(buf, x + c, y + r, rgb);
            }
        }
    }
}

static void bmp_custom_text(unsigned char *buf, int x, int y, const char *s, unsigned rgb) {
    while (s && *s) {
        unsigned char c = (unsigned char)*s++;
        if (c >= VF_FIRST_CH && c <= VF_LAST_CH) {
            bmp_custom_glyph(buf, x, y, (int)(c - VF_FIRST_CH), rgb);
        }
        x += 8;
    }
}

static long save_specimen_bmp(const char *path) {
    if (ensure_io_scratch() < 0) return -VIBE_ENOMEM;
    unsigned char *buf = ag_io_scratch;

    /* 54-byte 24-bit uncompressed BMP header */
    for (unsigned i = 0; i < 54u; ++i) buf[i] = 0;
    unsigned pix_bytes = VF_BMP_STRIDE * (unsigned)VF_BMP_H;
    buf[0] = 'B';
    buf[1] = 'M';
    ag_wr32(buf + 2, VF_BMP_BYTES);
    ag_wr32(buf + 10, 54u);
    ag_wr32(buf + 14, 40u);
    ag_wr32(buf + 18, (unsigned)VF_BMP_W);
    ag_wr32(buf + 22, (unsigned)VF_BMP_H);
    ag_wr16(buf + 26, 1u);
    ag_wr16(buf + 28, 24u);
    ag_wr32(buf + 34, pix_bytes);
    ag_wr32(buf + 38, 2835u);
    ag_wr32(buf + 42, 2835u);

    /* Studio dark sheet canvas */
    bmp_rect(buf, 0, 0, VF_BMP_W, VF_BMP_H, AG_BG);
    bmp_frame(buf, 0, 0, VF_BMP_W, VF_BMP_H, AG_BORDER);

    /* Header bar */
    bmp_rect(buf, 1, 1, VF_BMP_W - 2, 13, AG_PANEL);
    bmp_rect(buf, 1, 14, VF_BMP_W - 2, 1, AG_BORDER);
    bmp_rect(buf, 4, 3, 3, 9, AG_ACCENT);
    bmp_ui_text(buf, 10, 4, "VIBEFONT 8X8", AG_TEXT);
    bmp_ui_text(buf, 106, 4, "SPECIMEN", AG_ACCENT);

    /* Full 95-glyph character sheet: 16 cols x 6 rows at crisp 1:1 8x8 pixels */
    bmp_rect(buf, 3, 16, 154, 62, AG_WELL);
    bmp_frame(buf, 3, 16, 154, 62, AG_BORDER);
    for (int i = 0; i < VF_GLYPHS; ++i) {
        int col = i & 15;
        int row = i >> 4;
        int gx = 8 + col * 9;
        int gy = 18 + row * 10;
        if ((col ^ row) & 1) {
            bmp_rect(buf, gx, gy, 8, 8, 0x101624u);
        }
        int mod = !glyph_eq(font_glyphs[i], default_glyphs[i]);
        bmp_custom_glyph(buf, gx, gy, i, mod ? AG_ACCENT : AG_TEXT);
    }

    /* Live specimen box rendered with the edited font */
    bmp_rect(buf, 3, 80, 154, 37, AG_WELL);
    bmp_frame(buf, 3, 80, 154, 37, AG_BORDER);
    bmp_custom_text(buf, 8, 84,  "VibeOS 2026: The", 0x7dd3fcu);
    bmp_custom_text(buf, 8, 95,  "quick brown fox!", AG_TEXT);
    bmp_custom_text(buf, 8, 106, "0123456789 !?@#&", AG_WARN);

    return vibe_save_file(path, buf, VF_BMP_BYTES);
}

/* =========================================================================
 * Interactive Export Helpers (auto-number on -VIBE_EEXIST)
 * ========================================================================= */

static void build_seq_path(char *out, int cap, const char *base, const char *ext, int seq) {
    int k = 0;
    sb_append_str(out, &k, cap, base);
    if (seq > 1) sb_append_int(out, &k, cap, seq);
    sb_append_str(out, &k, cap, ext);
}

static void export_header_interactive(FontApp *st) {
    char path[64];
    int len = 0;
    long rc = -VIBE_EEXIST;
    for (int seq = st->h_seq; seq < st->h_seq + 99; ++seq) {
        build_seq_path(path, (int)sizeof(path), "/home/user/font", ".h", seq);
        rc = save_c_header(path, &len);
        if (rc == (long)len) {
            st->h_seq = seq + 1;
            int k = 0;
            sb_append_str(st->status, &k, (int)sizeof(st->status), "Exported ");
            sb_append_str(st->status, &k, (int)sizeof(st->status), path);
            sb_append_str(st->status, &k, (int)sizeof(st->status), " (");
            sb_append_int(st->status, &k, (int)sizeof(st->status), len);
            sb_append_str(st->status, &k, (int)sizeof(st->status), " B)");
            return;
        }
        if (rc != -VIBE_EEXIST) break;
    }
    int k = 0;
    sb_append_str(st->status, &k, (int)sizeof(st->status), "Export .h failed (err ");
    sb_append_int(st->status, &k, (int)sizeof(st->status), rc < 0 ? -rc : rc);
    sb_append_ch(st->status, &k, (int)sizeof(st->status), ')');
}

static void export_bmp_interactive(FontApp *st) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int seq = st->bmp_seq; seq < st->bmp_seq + 99; ++seq) {
        build_seq_path(path, (int)sizeof(path), "/home/user/font", ".bmp", seq);
        rc = save_specimen_bmp(path);
        if (rc == (long)VF_BMP_BYTES) {
            st->bmp_seq = seq + 1;
            int k = 0;
            sb_append_str(st->status, &k, (int)sizeof(st->status), "Saved ");
            sb_append_str(st->status, &k, (int)sizeof(st->status), path);
            sb_append_str(st->status, &k, (int)sizeof(st->status), " (160x120 BMP)");
            return;
        }
        if (rc != -VIBE_EEXIST) break;
    }
    int k = 0;
    sb_append_str(st->status, &k, (int)sizeof(st->status), "Save .bmp failed (err ");
    sb_append_int(st->status, &k, (int)sizeof(st->status), rc < 0 ? -rc : rc);
    sb_append_ch(st->status, &k, (int)sizeof(st->status), ')');
}

/* =========================================================================
 * 640x360 Dark Studio UI Rendering & Hit Testing
 * ========================================================================= */

static void draw_dashed_h(int x, int y, int w, int on_len, int off_len, unsigned rgb) {
    int period = on_len + off_len;
    if (period <= 0) return;
    for (int i = 0; i < w; ++i) {
        if ((i % period) < on_len) ag_px(x + i, y, rgb);
    }
}

static void build_echo_specimen(char *out, int cap, int sel_idx) {
    char c = (char)(sel_idx + VF_FIRST_CH);
    int k = 0;
    sb_append_str(out, &k, cap, "H");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "H ");
    sb_append_ch(out, &k, cap, c);
    sb_append_ch(out, &k, cap, c);
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, " o");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "o 0");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "1 [");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "] VibeOS 2026 ");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "a");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "e");
    sb_append_ch(out, &k, cap, c);
    sb_append_str(out, &k, cap, "!");
}

static int render_and_interact(FontApp *st, int clicked, int mx, int my, int *quit_out) {
    int dirty = 0;

    ag_clear(AG_BG);

    /* ---- Top Studio Bar (0..23) ---- */
    ag_grad_h(0, 0, AG_W, 24, 0x161d2bu, 0x1e2840u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "VIBEFONT", AG_TEXT);
    ag_text(70, 8, "Pixel Font & 8x8 Icon Studio", AG_MUTED);

    if (ag_button(336, 3, 78, 18, st->type_all_keys ? "Keys: All" : "Keys: e/s",
                  st->type_all_keys, AG_ACCENT2, clicked, mx, my)) {
        st->type_all_keys ^= 1;
        ag_scpy(st->status,
                st->type_all_keys
                    ? "All 95 ASCII keys select glyphs (Ctrl+E=.h  Ctrl+S=.bmp)"
                    : "Hotkey mode: e=Export .h  s=Save .bmp  other keys select",
                (int)sizeof(st->status));
        dirty = 1;
    }
    if (ag_button(418, 3, 72, 18, "Export .h", 0, AG_OK, clicked, mx, my)) {
        export_header_interactive(st);
        dirty = 1;
    }
    if (ag_button(494, 3, 74, 18, "Save .bmp", 0, AG_ACCENT, clicked, mx, my)) {
        export_bmp_interactive(st);
        dirty = 1;
    }
    if (ag_button(572, 3, 62, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        *quit_out = 1;
        return 1;
    }

    /* ---- Left Panel: Zoomed 8x8 Glyph Editor (192x192, 24px cells) ---- */
    ag_panel(ED_PANEL_X, ED_PANEL_Y, ED_PANEL_W, ED_PANEL_H, AG_PANEL, AG_BORDER);
    {
        int ch = st->cur + VF_FIRST_CH;
        char hdr[40];
        int k = 0;
        sb_append_str(hdr, &k, (int)sizeof(hdr), "GLYPH '");
        sb_append_ch(hdr, &k, (int)sizeof(hdr), (char)ch);
        sb_append_ch(hdr, &k, (int)sizeof(hdr), '\'');
        if (ch == ' ') sb_append_str(hdr, &k, (int)sizeof(hdr), " SP");
        ag_text(ED_PANEL_X + 8, ED_PANEL_Y + 6, hdr, AG_TEXT);

        char code_txt[20];
        k = 0;
        sb_append_ch(code_txt, &k, (int)sizeof(code_txt), '#');
        sb_append_int(code_txt, &k, (int)sizeof(code_txt), ch);
        sb_append_str(code_txt, &k, (int)sizeof(code_txt), " 0x");
        sb_append_hex2(code_txt, &k, (int)sizeof(code_txt), (unsigned char)ch, 1);
        ag_text(ED_PANEL_X + 128, ED_PANEL_Y + 6, code_txt, AG_ACCENT);

        if (!glyph_eq(font_glyphs[st->cur], default_glyphs[st->cur])) {
            ag_panel(ED_PANEL_X + 188, ED_PANEL_Y + 4, 26, 11,
                     ag_blend(AG_WELL, AG_WARN, 60), AG_WARN);
            ag_text(ED_PANEL_X + 192, ED_PANEL_Y + 6, "MOD", AG_WARN);
        }
    }

    /* Column index ruler 0..7 */
    for (int c = 0; c < 8; ++c) {
        ag_char(ED_X + c * ED_CELL + 9, ED_Y - 10, (char)('0' + c), AG_MUTED, 1);
    }

    /* Row index ruler 0..7 */
    for (int r = 0; r < 8; ++r) {
        unsigned rcol = (r == 7) ? AG_WARN : AG_MUTED;
        ag_char(ED_X - 11, ED_Y + r * ED_CELL + 8, (char)('0' + r), rcol, 1);
    }

    /* Draw 8x8 pixel cells */
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int cx = ED_X + c * ED_CELL;
            int cy = ED_Y + r * ED_CELL;
            int on = glyph_get_px(font_glyphs[st->cur], c, r);
            unsigned cell_bg = (r == 7)
                ? (((c ^ r) & 1) ? 0x13131eu : 0x161623u)
                : (((c ^ r) & 1) ? 0x0c111bu : 0x0f1522u);
            ag_rect(cx, cy, ED_CELL, ED_CELL, cell_bg);
            if (on) {
                ag_rect(cx + 2, cy + 2, ED_CELL - 4, ED_CELL - 4, 0xe8f4ffu);
                ag_rect(cx + 2, cy + 2, ED_CELL - 4, 2, 0xffffffu);
                ag_rect(cx + 2, cy + 2, 2, ED_CELL - 4, 0xffffffu);
                ag_rect(cx + 2, cy + ED_CELL - 4, ED_CELL - 4, 2, 0x7dd3fcu);
                ag_rect(cx + ED_CELL - 4, cy + 2, 2, ED_CELL - 4, 0x7dd3fcu);
            } else {
                ag_rect(cx + ED_CELL / 2 - 1, cy + ED_CELL / 2 - 1, 2, 2, 0x1d2638u);
            }
            ag_frame(cx, cy, ED_CELL, ED_CELL, AG_BORDER);
        }
    }

    /* Center vertical symmetry guide */
    ag_rect(ED_X + 4 * ED_CELL, ED_Y, 1, ED_SIZE, 0x3f5275u);

    /* Outer grid border */
    ag_frame(ED_X - 1, ED_Y - 1, ED_SIZE + 2, ED_SIZE + 2, AG_BORDER2);

    /* Typography Guides: Cap-Height (row 0 top), X-Height (row 2 top), Baseline (row 7 top) */
    ag_rect(ED_X - 3, ED_Y, ED_SIZE + 6, 1, AG_ACCENT);
    draw_dashed_h(ED_X, ED_Y + 1, ED_SIZE, 4, 4, ag_blend(AG_WELL, AG_ACCENT, 140));
    ag_char(ED_X + ED_SIZE + 4, ED_Y - 2, 'C', AG_ACCENT, 1);

    draw_dashed_h(ED_X - 2, ED_Y + 2 * ED_CELL, ED_SIZE + 4, 4, 3, AG_ACCENT2);
    ag_char(ED_X + ED_SIZE + 4, ED_Y + 2 * ED_CELL - 3, 'X', AG_ACCENT2, 1);

    ag_rect(ED_X - 3, ED_Y + 7 * ED_CELL, ED_SIZE + 6, 2, AG_WARN);
    ag_char(ED_X + ED_SIZE + 4, ED_Y + 7 * ED_CELL - 3, 'B', AG_WARN, 1);

    /* Guide legend along bottom of editor panel */
    ag_rect(ED_PANEL_X + 10, ED_Y + ED_SIZE + 4, 5, 5, AG_ACCENT);
    ag_text(ED_PANEL_X + 18, ED_Y + ED_SIZE + 3, "CAP", AG_MUTED);
    ag_rect(ED_PANEL_X + 46, ED_Y + ED_SIZE + 4, 5, 5, AG_ACCENT2);
    ag_text(ED_PANEL_X + 54, ED_Y + ED_SIZE + 3, "X-HT", AG_MUTED);
    ag_rect(ED_PANEL_X + 88, ED_Y + ED_SIZE + 4, 5, 5, AG_WARN);
    ag_text(ED_PANEL_X + 96, ED_Y + ED_SIZE + 3, "BASE", AG_MUTED);
    ag_text(ED_PANEL_X + 132, ED_Y + ED_SIZE + 3, "Click=Toggle", AG_MUTED);

    /* Click inside 192x192 glyph grid toggles clicked pixel */
    if (clicked && ag_hit(mx, my, ED_X, ED_Y, ED_SIZE, ED_SIZE)) {
        int gx = (mx - ED_X) / ED_CELL;
        int gy = (my - ED_Y) / ED_CELL;
        push_undo(st, st->cur);
        glyph_toggle_px(font_glyphs[st->cur], gx, gy);
        int k = 0;
        sb_append_str(st->status, &k, (int)sizeof(st->status), "Toggled (");
        sb_append_int(st->status, &k, (int)sizeof(st->status), gx);
        sb_append_ch(st->status, &k, (int)sizeof(st->status), ',');
        sb_append_int(st->status, &k, (int)sizeof(st->status), gy);
        sb_append_str(st->status, &k, (int)sizeof(st->status), ") on '");
        sb_append_ch(st->status, &k, (int)sizeof(st->status), (char)(st->cur + VF_FIRST_CH));
        sb_append_ch(st->status, &k, (int)sizeof(st->status), '\'');
        dirty = 1;
    }

    /* ---- Middle Column: Live Glyph Preview & Transform Tools ---- */
    ag_panel(TOOL_PANEL_X, TOOL_PANEL_Y, TOOL_PANEL_W, TOOL_PANEL_H, AG_PANEL, AG_BORDER);
    ag_text(TOOL_PANEL_X + 8, TOOL_PANEL_Y + 5, "PREVIEW & TOOLS", AG_MUTED);

    /* 1x, 2x, 3x live glyph preview well */
    ag_panel(TOOL_PANEL_X + 6, TOOL_PANEL_Y + 16, 104, 38, AG_WELL, AG_BORDER);
    draw_custom_glyph(TOOL_PANEL_X + 14, TOOL_PANEL_Y + 26, st->cur, AG_TEXT, 1);
    ag_text(TOOL_PANEL_X + 12, TOOL_PANEL_Y + 45, "1x", AG_MUTED);
    draw_custom_glyph(TOOL_PANEL_X + 36, TOOL_PANEL_Y + 22, st->cur, 0x7dd3fcu, 2);
    ag_text(TOOL_PANEL_X + 38, TOOL_PANEL_Y + 45, "2x", AG_MUTED);
    draw_custom_glyph(TOOL_PANEL_X + 70, TOOL_PANEL_Y + 18, st->cur, 0xffffffu, 3);
    ag_text(TOOL_PANEL_X + 76, TOOL_PANEL_Y + 45, "3x", AG_MUTED);

    /* Transform & Edit Buttons (6 rows x 2 cols) */
    {
        int bx0 = TOOL_PANEL_X + 6;
        int bx1 = TOOL_PANEL_X + 60;
        int bw = 50, bh = 19;
        int by = TOOL_PANEL_Y + 59;

        if (ag_button(bx0, by, bw, bh, "Shift U", 0, AG_ACCENT, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_shift_up(font_glyphs[st->cur]);
            set_glyph_status(st, "Shifted Up", st->cur);
            dirty = 1;
        }
        if (ag_button(bx1, by, bw, bh, "Shift D", 0, AG_ACCENT, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_shift_down(font_glyphs[st->cur]);
            set_glyph_status(st, "Shifted Down", st->cur);
            dirty = 1;
        }

        by += 22;
        if (ag_button(bx0, by, bw, bh, "Shift L", 0, AG_ACCENT, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_shift_left(font_glyphs[st->cur]);
            set_glyph_status(st, "Shifted Left", st->cur);
            dirty = 1;
        }
        if (ag_button(bx1, by, bw, bh, "Shift R", 0, AG_ACCENT, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_shift_right(font_glyphs[st->cur]);
            set_glyph_status(st, "Shifted Right", st->cur);
            dirty = 1;
        }

        by += 22;
        if (ag_button(bx0, by, bw, bh, "Flip H", 0, AG_ACCENT2, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_flip_h(font_glyphs[st->cur]);
            set_glyph_status(st, "Flipped H", st->cur);
            dirty = 1;
        }
        if (ag_button(bx1, by, bw, bh, "Flip V", 0, AG_ACCENT2, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_flip_v(font_glyphs[st->cur]);
            set_glyph_status(st, "Flipped V", st->cur);
            dirty = 1;
        }

        by += 22;
        if (ag_button(bx0, by, bw, bh, "Invert", 0, AG_ACCENT, clicked, mx, my)) {
            push_undo(st, st->cur);
            glyph_invert(font_glyphs[st->cur]);
            set_glyph_status(st, "Inverted", st->cur);
            dirty = 1;
        }
        if (ag_button(bx1, by, bw, bh, "Clear", 0, AG_DANGER, clicked, mx, my)) {
            do_clear_glyph(st);
            dirty = 1;
        }

        by += 22;
        if (ag_button(bx0, by, bw, bh, "Copy", 0, AG_OK, clicked, mx, my)) {
            do_copy_glyph(st);
            dirty = 1;
        }
        if (ag_button(bx1, by, bw, bh, "Paste", st->clip_valid, AG_OK, clicked, mx, my)) {
            do_paste_glyph(st);
            dirty = 1;
        }

        by += 22;
        if (ag_button(bx0, by, bw, bh, "Undo", st->undo_count > 0, AG_ACCENT, clicked, mx, my)) {
            do_undo(st);
            dirty = 1;
        }
        int is_mod = !glyph_eq(font_glyphs[st->cur], default_glyphs[st->cur]);
        if (ag_button(bx1, by, bw, bh, "Reset", is_mod, AG_WARN, clicked, mx, my)) {
            do_reset_glyph(st);
            dirty = 1;
        }
    }

    /* Live Hex Byte Inspector */
    ag_panel(TOOL_PANEL_X + 6, TOOL_PANEL_Y + 193, 104, 36, AG_WELL, AG_BORDER);
    ag_text(TOOL_PANEL_X + 11, TOOL_PANEL_Y + 196, "HEX ROWS 0-7", AG_MUTED);
    {
        char row_hex[20];
        int k = 0;
        for (int r = 0; r < 4; ++r) {
            if (r > 0) sb_append_ch(row_hex, &k, (int)sizeof(row_hex), ' ');
            sb_append_hex2(row_hex, &k, (int)sizeof(row_hex), font_glyphs[st->cur][r], 1);
        }
        ag_text(TOOL_PANEL_X + 16, TOOL_PANEL_Y + 207, row_hex, AG_ACCENT);

        k = 0;
        for (int r = 4; r < 8; ++r) {
            if (r > 4) sb_append_ch(row_hex, &k, (int)sizeof(row_hex), ' ');
            sb_append_hex2(row_hex, &k, (int)sizeof(row_hex), font_glyphs[st->cur][r], 1);
        }
        ag_text(TOOL_PANEL_X + 16, TOOL_PANEL_Y + 218, row_hex, AG_ACCENT);
    }

    /* ---- Right Panel: Clickable ASCII Character Map (32..126) ---- */
    ag_panel(MAP_PANEL_X, MAP_PANEL_Y, MAP_PANEL_W, MAP_PANEL_H, AG_PANEL, AG_BORDER);
    ag_text(MAP_PANEL_X + 10, MAP_PANEL_Y + 7, "ASCII MAP", AG_TEXT);

    {
        int cur_ch = st->cur + VF_FIRST_CH;
        int is_upper = (cur_ch >= 'A' && cur_ch <= 'Z');
        int is_lower = (cur_ch >= 'a' && cur_ch <= 'z');
        int is_digit = (cur_ch >= '0' && cur_ch <= '9');
        int is_sym = (!is_upper && !is_lower && !is_digit);

        if (ag_button(438, 31, 28, 16, "A-Z", is_upper, AG_ACCENT, clicked, mx, my)) {
            select_glyph(st, 'A' - VF_FIRST_CH);
            dirty = 1;
        }
        if (ag_button(469, 31, 28, 16, "a-z", is_lower, AG_ACCENT, clicked, mx, my)) {
            select_glyph(st, 'a' - VF_FIRST_CH);
            dirty = 1;
        }
        if (ag_button(500, 31, 28, 16, "0-9", is_digit, AG_ACCENT, clicked, mx, my)) {
            select_glyph(st, '0' - VF_FIRST_CH);
            dirty = 1;
        }
        if (ag_button(531, 31, 28, 16, "Sym", is_sym, AG_ACCENT, clicked, mx, my)) {
            select_glyph(st, '!' - VF_FIRST_CH);
            dirty = 1;
        }
        if (ag_button(565, 31, 28, 16, "<", 0, AG_ACCENT2, clicked, mx, my)) {
            select_glyph(st, (st->cur + VF_GLYPHS - 1) % VF_GLYPHS);
            dirty = 1;
        }
        if (ag_button(596, 31, 28, 16, ">", 0, AG_ACCENT2, clicked, mx, my)) {
            select_glyph(st, (st->cur + 1) % VF_GLYPHS);
            dirty = 1;
        }
    }

    /* 12x8 character map grid displaying actual edited 8x8 glyphs at 2x scale */
    for (int row = 0; row < MAP_ROWS; ++row) {
        for (int col = 0; col < MAP_COLS; ++col) {
            int idx = row * MAP_COLS + col;
            int cx = MAP_X + col * MAP_CW;
            int cy = MAP_Y + row * MAP_CH;
            if (idx < VF_GLYPHS) {
                int sel = (idx == st->cur);
                int mod = !glyph_eq(font_glyphs[idx], default_glyphs[idx]);
                unsigned bg = sel ? ag_blend(AG_PANEL2, AG_ACCENT, 85) : AG_WELL;
                unsigned bd = sel ? AG_ACCENT : AG_BORDER;
                ag_panel(cx, cy, MAP_CW, MAP_CH, bg, bd);
                if (idx == 0 && glyph_is_empty(font_glyphs[0])) {
                    ag_text(cx + 5, cy + 8, "SP", sel ? 0xffffffu : AG_MUTED);
                } else {
                    unsigned fg = sel ? 0xffffffu : (mod ? 0x7dd3fcu : AG_TEXT);
                    draw_custom_glyph(cx + 3, cy + 4, idx, fg, 2);
                }
                if (mod) {
                    ag_rect(cx + MAP_CW - 5, cy + 2, 3, 3, AG_WARN);
                }
            } else {
                ag_panel(cx, cy, MAP_CW, MAP_CH, 0x121824u, AG_BORDER);
                ag_text(cx + 5, cy + 8, "95", AG_MUTED);
            }
        }
    }

    /* Click inside ASCII map selects glyph */
    if (clicked && ag_hit(mx, my, MAP_X, MAP_Y, MAP_COLS * MAP_CW, MAP_ROWS * MAP_CH)) {
        int col = (mx - MAP_X) / MAP_CW;
        int row = (my - MAP_Y) / MAP_CH;
        int idx = row * MAP_COLS + col;
        if (idx >= 0 && idx < VF_GLYPHS) {
            select_glyph(st, idx);
            dirty = 1;
        }
    }

    /* Map footer info */
    ag_text(MAP_PANEL_X + 10, MAP_PANEL_Y + 220, "Click cell or type char", AG_MUTED);
    {
        int mod_n = count_modified_glyphs();
        char mod_txt[24];
        int k = 0;
        sb_append_str(mod_txt, &k, (int)sizeof(mod_txt), "Mod: ");
        sb_append_int(mod_txt, &k, (int)sizeof(mod_txt), mod_n);
        sb_append_str(mod_txt, &k, (int)sizeof(mod_txt), "/95");
        int mw = ag_slen(mod_txt) * 6;
        ag_text(MAP_PANEL_X + MAP_PANEL_W - mw - 10, MAP_PANEL_Y + 220,
                mod_txt, mod_n > 0 ? AG_WARN : AG_MUTED);
    }

    /* ---- Bottom Panel: Live Specimen Preview Box (1x and 2x) ---- */
    ag_panel(SPEC_PANEL_X, SPEC_PANEL_Y, SPEC_PANEL_W, SPEC_PANEL_H, AG_PANEL, AG_BORDER);
    ag_text(SPEC_PANEL_X + 8, SPEC_PANEL_Y + 6, "LIVE SPECIMEN", AG_TEXT);
    ag_text(SPEC_PANEL_X + 94, SPEC_PANEL_Y + 6, "Real-time 1x & 2x Font Preview", AG_MUTED);

    if (ag_button(402, SPEC_PANEL_Y + 2, 56, 15, "Pangram", st->sample_idx == 0, AG_ACCENT, clicked, mx, my)) {
        st->sample_idx = 0;
        dirty = 1;
    }
    if (ag_button(461, SPEC_PANEL_Y + 2, 44, 15, "Alpha", st->sample_idx == 1, AG_ACCENT, clicked, mx, my)) {
        st->sample_idx = 1;
        dirty = 1;
    }
    if (ag_button(508, SPEC_PANEL_Y + 2, 38, 15, "Sym", st->sample_idx == 2, AG_ACCENT, clicked, mx, my)) {
        st->sample_idx = 2;
        dirty = 1;
    }
    if (ag_button(549, SPEC_PANEL_Y + 2, 78, 15, "Glyph Echo", st->sample_idx == 3, AG_ACCENT2, clicked, mx, my)) {
        st->sample_idx = 3;
        dirty = 1;
    }

    /* Specimen rendering well */
    {
        int wx = SPEC_PANEL_X + 6;
        int wy = SPEC_PANEL_Y + 19;
        int ww = SPEC_PANEL_W - 12;
        int wh = 51;
        ag_panel(wx, wy, ww, wh, AG_WELL, AG_BORDER);

        char echo_buf[64];
        const char *sample = SAMPLE_TEXTS[st->sample_idx];
        if (st->sample_idx == 3) {
            build_echo_specimen(echo_buf, (int)sizeof(echo_buf), st->cur);
            sample = echo_buf;
        }

        /* 1x Scale Line */
        ag_text(wx + 4, wy + 4, "1x", AG_ACCENT);
        draw_custom_text(wx + 22, wy + 3, wx + ww - 4, sample, AG_TEXT, 0x7dd3fcu, st->cur, 1);

        /* Divider between 1x and 2x */
        ag_rect(wx + 2, wy + 13, ww - 4, 1, 0x1b2436u);

        /* 2x Scale Lines (word-wrapped cleanly across two 16px lines so entire sample is visible) */
        ag_text(wx + 4, wy + 20, "2x", AG_ACCENT2);
        int text_x = wx + 22;
        int max_x = wx + ww - 4;
        int max_cols_2x = (max_x - text_x) / 16; /* 36 chars */
        int slen = ag_slen(sample);

        if (slen <= max_cols_2x) {
            draw_custom_text(text_x, wy + 15, max_x, sample, 0xf0f6ffu, 0x38bdf8u, st->cur, 2);
            /* Show live highlighted selected glyph pair on second line */
            char pair[32];
            int pk = 0;
            char sc = (char)(st->cur + VF_FIRST_CH);
            sb_append_str(pair, &pk, (int)sizeof(pair), "Active: ");
            sb_append_ch(pair, &pk, (int)sizeof(pair), sc);
            sb_append_ch(pair, &pk, (int)sizeof(pair), ' ');
            sb_append_ch(pair, &pk, (int)sizeof(pair), sc);
            sb_append_ch(pair, &pk, (int)sizeof(pair), sc);
            sb_append_ch(pair, &pk, (int)sizeof(pair), sc);
            draw_custom_text(text_x, wy + 33, max_x, pair, AG_MUTED, 0x38bdf8u, st->cur, 2);
        } else {
            /* Split cleanly at last space within max_cols_2x */
            int split = max_cols_2x;
            for (int i = max_cols_2x; i >= 10; --i) {
                if (sample[i] == ' ') {
                    split = i;
                    break;
                }
            }
            char line1[48];
            int n1 = split < 47 ? split : 47;
            for (int i = 0; i < n1; ++i) line1[i] = sample[i];
            line1[n1] = 0;
            const char *line2 = sample + split;
            while (*line2 == ' ') ++line2;

            draw_custom_text(text_x, wy + 15, max_x, line1, 0xf0f6ffu, 0x38bdf8u, st->cur, 2);
            draw_custom_text(text_x, wy + 33, max_x, line2, 0xd8e4f5u, 0x38bdf8u, st->cur, 2);
        }
    }

    /* ---- Bottom Status Bar (342..359) ---- */
    {
        char right[40];
        int k = 0;
        int ch = st->cur + VF_FIRST_CH;
        sb_append_ch(right, &k, (int)sizeof(right), '\'');
        sb_append_ch(right, &k, (int)sizeof(right), (char)ch);
        sb_append_str(right, &k, (int)sizeof(right), "' #");
        sb_append_int(right, &k, (int)sizeof(right), ch);
        sb_append_str(right, &k, (int)sizeof(right), " | Esc:Quit");
        ag_statusbar(st->status, right);
    }

    return dirty;
}

/* =========================================================================
 * CLI Usage & Self-Test Mode
 * ========================================================================= */

static void print_usage(void) {
    vibe_print(
        "VibeFont - Pixel Font & 8x8 Icon Designer Studio (640x360)\n"
        "Usage:\n"
        "  vibefont               Launch interactive font studio\n"
        "  vibefont --help        Print this usage message\n"
        "  vibefont --self-test   Verify glyph bit ops & export test .h and .bmp\n"
        "\n"
        "Studio Controls:\n"
        "  Click 8x8 grid         Toggle pixel in active glyph\n"
        "  Click ASCII map        Select any glyph (ASCII 32..126)\n"
        "  Type printable key     Select matching ASCII glyph\n"
        "  e / Ctrl+E             Export C header (/home/user/font.h)\n"
        "  s / Ctrl+S             Export 160x120 specimen BMP (/home/user/font.bmp)\n"
        "  Tab                    Toggle Keys: e/s hotkeys vs All 95 typing\n"
        "  Ctrl+Z / Ctrl+V / Ctrl+R  Undo / Paste / Reset glyph\n"
        "  Esc / Quit button      Exit cleanly\n"
    );
}

static int find_substr(const char *haystack, int hlen, const char *needle) {
    int nlen = ag_slen(needle);
    if (nlen <= 0 || nlen > hlen) return 0;
    for (int i = 0; i <= hlen - nlen; ++i) {
        int match = 1;
        for (int j = 0; j < nlen; ++j) {
            if (haystack[i + j] != needle[j]) { match = 0; break; }
        }
        if (match) return 1;
    }
    return 0;
}

static int verify_glyph_bit_ops(void) {
    /* Verify preload centering on ' ' and 'A' */
    if (!glyph_is_empty(font_glyphs[0])) return 0;
    if (font_glyphs['A' - VF_FIRST_CH][0] != 0x38u ||
        font_glyphs['A' - VF_FIRST_CH][4] != 0x7cu ||
        font_glyphs['A' - VF_FIRST_CH][7] != 0x00u) {
        return 0;
    }

    /* Test round-trips on an asymmetric 8x8 icon AND on preloaded 'R' */
    unsigned char patterns[2][8] = {
        { 0x81u, 0x42u, 0x24u, 0x18u, 0xf0u, 0x0eu, 0x55u, 0xa3u },
        { 0, 0, 0, 0, 0, 0, 0, 0 }
    };
    glyph_copy(patterns[1], font_glyphs['R' - VF_FIRST_CH]);

    for (int p = 0; p < 2; ++p) {
        unsigned char orig[8], g[8];
        glyph_copy(orig, patterns[p]);
        glyph_copy(g, orig);

        /* Flip H round-trip */
        glyph_flip_h(g);
        if (glyph_eq(g, orig)) return 0;
        if (p == 0 && (g[4] != 0x0fu || g[7] != 0xc5u)) return 0;
        glyph_flip_h(g);
        if (!glyph_eq(g, orig)) return 0;

        /* Flip V round-trip */
        glyph_flip_v(g);
        if (glyph_eq(g, orig)) return 0;
        if (g[0] != orig[7] || g[7] != orig[0]) return 0;
        glyph_flip_v(g);
        if (!glyph_eq(g, orig)) return 0;

        /* Invert round-trip */
        glyph_invert(g);
        for (int r = 0; r < 8; ++r) {
            if (g[r] != (unsigned char)(~orig[r])) return 0;
        }
        glyph_invert(g);
        if (!glyph_eq(g, orig)) return 0;

        /* Shift Up / Down round-trip + full 8-step orbit */
        glyph_shift_up(g);
        if (glyph_eq(g, orig)) return 0;
        glyph_shift_down(g);
        if (!glyph_eq(g, orig)) return 0;
        for (int s = 0; s < 8; ++s) glyph_shift_up(g);
        if (!glyph_eq(g, orig)) return 0;

        /* Shift Left / Right round-trip + full 8-step orbit */
        glyph_shift_left(g);
        if (glyph_eq(g, orig)) return 0;
        glyph_shift_right(g);
        if (!glyph_eq(g, orig)) return 0;
        for (int s = 0; s < 8; ++s) glyph_shift_right(g);
        if (!glyph_eq(g, orig)) return 0;

        /* Pixel toggle round-trip */
        int before = glyph_get_px(g, 3, 5);
        glyph_toggle_px(g, 3, 5);
        if (glyph_get_px(g, 3, 5) == before) return 0;
        glyph_toggle_px(g, 3, 5);
        if (!glyph_eq(g, orig)) return 0;
    }

    /* Verify Undo + Copy/Paste + Clear + Reset state machine */
    FontApp st;
    vu_memset(&st, 0, sizeof(st));
    st.cur = 'A' - VF_FIRST_CH;
    do_copy_glyph(&st);
    if (!st.clip_valid || !glyph_eq(st.clip, default_glyphs[st.cur])) return 0;

    do_clear_glyph(&st);
    if (!glyph_is_empty(font_glyphs[st.cur]) || st.undo_count != 1) return 0;
    do_undo(&st);
    if (!glyph_eq(font_glyphs[st.cur], default_glyphs[st.cur]) || st.undo_count != 0) return 0;

    st.cur = 'B' - VF_FIRST_CH;
    do_paste_glyph(&st);
    if (!glyph_eq(font_glyphs[st.cur], default_glyphs['A' - VF_FIRST_CH])) return 0;
    do_reset_glyph(&st);
    if (!glyph_eq(font_glyphs[st.cur], default_glyphs['B' - VF_FIRST_CH])) return 0;

    return 1;
}

static int run_self_test(void) {
    preload_all_glyphs();

    if (!verify_glyph_bit_ops()) {
        vibe_print("vibefont: FAIL (glyph bit ops)\n");
        return 1;
    }

    /* Export C Header to /home/user/vibefont-test.h */
    const char *hdr_path = "/home/user/vibefont-test.h";
    int hdr_len = 0;
    long hrc = save_c_header(hdr_path, &hdr_len);
    if (hrc == -VIBE_EEXIST) {
        long rd = vibe_read_file(hdr_path, ag_io_scratch, 65536u);
        if (rd < 4000 || !find_substr((const char *)ag_io_scratch, (int)rd,
                                      "static const unsigned char custom_font[95][8] = {")) {
            vibe_print("vibefont: FAIL (existing header invalid)\n");
            return 1;
        }
    } else if (hrc != (long)hdr_len) {
        vibe_print("vibefont: FAIL (header export err ");
        vu_print_i64(hrc < 0 ? -hrc : hrc);
        vibe_print(")\n");
        return 1;
    } else {
        if (!find_substr((const char *)ag_io_scratch, hdr_len,
                         "static const unsigned char custom_font[95][8] = {")) {
            vibe_print("vibefont: FAIL (header content)\n");
            return 1;
        }
    }

    /* Export Specimen BMP to /home/user/vibefont-test.bmp */
    const char *bmp_path = "/home/user/vibefont-test.bmp";
    long brc = save_specimen_bmp(bmp_path);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (rd != (long)VF_BMP_BYTES || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != (unsigned)VF_BMP_W ||
            ag_rd32(ag_io_scratch + 22) != (unsigned)VF_BMP_H ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibefont: FAIL (existing bmp invalid)\n");
            return 1;
        }
    } else if (brc != (long)VF_BMP_BYTES) {
        vibe_print("vibefont: FAIL (bmp export err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }

    vibe_print("vibefont: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        vibe_print("vibefont: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibefont: failed to open 640x360 canvas\n");
        return 1;
    }

    preload_all_glyphs();

    FontApp st;
    vu_memset(&st, 0, sizeof(st));
    st.cur = 'A' - VF_FIRST_CH;
    st.sample_idx = 0;
    st.type_all_keys = 0;
    st.h_seq = 1;
    st.bmp_seq = 1;
    ag_scpy(st.status, "Type char to pick | e:Export .h  s:Save .bmp | Tab:All-Keys",
            (int)sizeof(st.status));

    int dirty = 1;
    int quit = 0;

    for (;;) {
        if (dirty) {
            render_and_interact(&st, 0, 0, 0, &quit);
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
            } else if (k == 5) { /* Ctrl+E: Export C Header */
                export_header_interactive(&st);
                dirty = 1;
            } else if (k == 19) { /* Ctrl+S: Export Specimen BMP */
                export_bmp_interactive(&st);
                dirty = 1;
            } else if (k == 26) { /* Ctrl+Z: Undo */
                do_undo(&st);
                dirty = 1;
            } else if (k == 25) { /* Ctrl+Y: Copy glyph */
                do_copy_glyph(&st);
                dirty = 1;
            } else if (k == 22) { /* Ctrl+V: Paste glyph */
                do_paste_glyph(&st);
                dirty = 1;
            } else if (k == 18) { /* Ctrl+R: Reset glyph */
                do_reset_glyph(&st);
                dirty = 1;
            } else if (k == '\t') { /* Tab: toggle e/s hotkeys vs all-95 typing */
                st.type_all_keys ^= 1;
                ag_scpy(st.status,
                        st.type_all_keys
                            ? "All 95 ASCII keys select glyphs (Ctrl+E=.h  Ctrl+S=.bmp)"
                            : "Hotkey mode: e=Export .h  s=Save .bmp  other keys select",
                        (int)sizeof(st.status));
                dirty = 1;
            } else if (!st.type_all_keys && k == 'e') {
                export_header_interactive(&st);
                dirty = 1;
            } else if (!st.type_all_keys && k == 's') {
                export_bmp_interactive(&st);
                dirty = 1;
            } else if (k >= VF_FIRST_CH && k <= VF_LAST_CH) {
                select_glyph(&st, (int)(k - VF_FIRST_CH));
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
            if (render_and_interact(&st, 1, (int)mx, (int)my, &quit)) {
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
