/* VibeIDE - Native x86-64 ELF64 Graphical Code Editor & Syntax-Highlighted
 * Project Workbench for Vibe 0.1 & C source files on VibeOS (640x360).
 * Uses user/art_gfx.h and user/vibe_util.h; freestanding C99, zero host libc. */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Constants, Layout Geometry & Color Palette
 * ========================================================================= */

#define IDE_BUF_MAX         60000
#define IDE_MAX_LINES       2048
#define IDE_LINE_COLOR_MAX  1024
#define IDE_PATH_CAP        256
#define IDE_FS_NAME_MAX     27
#define IDE_MAX_FILES       8
#define IDE_MAX_DIAGS       32
#define IDE_MAX_SYMS        64
#define IDE_TAB_W           4

/* Languages */
#define LANG_VIBE           0
#define LANG_C              1
#define LANG_TEXT           2

/* Syntax token classes */
#define TOK_DEFAULT         0
#define TOK_KEYWORD         1
#define TOK_TYPE            2
#define TOK_STRING          3
#define TOK_NUMBER          4
#define TOK_COMMENT         5
#define TOK_PREPROC         6
#define TOK_BUILTIN         7
#define TOK_FUNC            8
#define TOK_PUNCT           9

/* 640x360 Fixed Studio Layout Geometry */
#define TOP_H               24
#define MAIN_Y              24
#define MAIN_H              248
#define SIDE_X              0
#define SIDE_W              144
#define ED_X                144
#define ED_W                (AG_W - SIDE_W)    /* 496 */
#define SUBHDR_H            16
#define CODE_Y              (MAIN_Y + SUBHDR_H) /* 40 */
#define CODE_H              (MAIN_H - SUBHDR_H) /* 232 */
#define GUTTER_W            34
#define SB_W                12
#define TEXT_X              (ED_X + GUTTER_W + 1) /* 179 */
#define TEXT_W              (ED_W - GUTTER_W - 1 - SB_W) /* 449 */
#define SB_X                (AG_W - SB_W)      /* 628 */
#define ROW_H               11
#define VIS_LINES           20                 /* 20 * 11 = 220 <= 232 */
#define VIS_COLS            74                 /* 74 * 6 = 444 <= 449 */

#define DIAG_Y              (MAIN_Y + MAIN_H)  /* 272 */
#define DIAG_H              70
#define DIAG_HDR_H          16
#define DIAG_BODY_Y         (DIAG_Y + DIAG_HDR_H) /* 288 */
#define DIAG_SPLIT_X        430
#define STATUS_Y            (AG_H - 18)        /* 342 */

/* Dark Studio IDE Surface Palette */
#define IDE_BG              0x0d111au
#define IDE_SIDE_BG         0x121826u
#define IDE_ED_BG           0x0a0e17u
#define IDE_GUTTER_BG       0x0f1523u
#define IDE_HDR_BG          0x161e2fu
#define IDE_ACTIVE_LINE     0x172138u
#define IDE_ERR_LINE        0x2a141eu
#define IDE_DIAG_BG         0x101624u
#define IDE_BUILD_BG        0x0d1320u
#define IDE_SEL_BG          0x1d2942u
#define IDE_DIV             0x25324au
#define IDE_DIV_HI          0x3b4d70u

/* Lexical Syntax Highlight Palette */
#define SYN_DEFAULT         0xe2e8f0u
#define SYN_KEYWORD         0xc084fcu  /* Violet */
#define SYN_TYPE            0x22d3eeu  /* Cyan */
#define SYN_STRING          0x34d399u  /* Emerald */
#define SYN_NUMBER          0xfbbf24u  /* Amber */
#define SYN_COMMENT         0x64748bu  /* Muted Slate */
#define SYN_PREPROC         0xe879f9u  /* Magenta-Violet */
#define SYN_BUILTIN         0x7dd3fcu  /* Sky Blue */
#define SYN_FUNC            0x93c5fdu  /* Soft Periwinkle */
#define SYN_PUNCT           0x94a3b8u  /* Slate */
#define SYN_MATCH_BG        0x1d405eu
#define SYN_MATCH_BD        0x38bdf8u
#define SYN_UNMATCH_BG      0x5c1922u

/* High-range key codes (optional extended compatibility) */
#define IDE_KEY_DELETE      1004
#define IDE_KEY_UP          1005
#define IDE_KEY_DOWN        1006
#define IDE_KEY_LEFT        1007
#define IDE_KEY_RIGHT       1008
#define IDE_KEY_HOME        1009
#define IDE_KEY_END         1010
#define IDE_KEY_PGUP        1011
#define IDE_KEY_PGDOWN      1012

/* =========================================================================
 * Data Structures & Static State
 * ========================================================================= */

typedef struct {
    char path[IDE_PATH_CAP];
    char label[24];
    int lang;
    int is_template;
} ProjectFile;

typedef struct {
    int line;       /* 1-based */
    int col;        /* 1-based */
    int offset;     /* 0-based byte offset in doc */
    char msg[76];
} IdeDiag;

typedef struct {
    int line;       /* 1-based */
    int offset;     /* 0-based byte offset */
    char kind;      /* 'f', 'e', 'c', 's' */
    char name[24];
} IdeSym;

typedef struct {
    char ch;
    int line;
    int col;
    int offset;
} DelimEntry;

/* Main text buffer & undo snapshot (static zero-init BSS, clean & bounded) */
static char doc[IDE_BUF_MAX + 2];
static int doc_len = 0;
static char undo_doc[IDE_BUF_MAX + 2];
static int undo_len = 0;
static int undo_cursor = 0;
static int undo_valid = 0;
static char io_buf[IDE_BUF_MAX + 2];

/* Line index and per-line lexical metadata */
static int line_starts[IDE_MAX_LINES + 1];
static unsigned char line_blk_start[IDE_MAX_LINES];
static unsigned char line_has_err[IDE_MAX_LINES];
static int line_count = 1;

/* Active document state */
static char active_path[IDE_PATH_CAP];
static int active_lang = LANG_VIBE;
static int active_file_idx = 0;
static int doc_dirty = 0;

/* Cursor, viewport & matching brace state */
static int cursor = 0;
static int cur_line = 0;    /* 0-based */
static int cur_col = 0;     /* 0-based byte col */
static int desired_vcol = 0;
static int scroll_y = 0;
static int scroll_x = 0;

static int brace_pos1 = -1;
static int brace_pos2 = -1;
static int brace_matched = 0;

/* Project explorer files */
static ProjectFile project_files[IDE_MAX_FILES];
static int project_count = 0;

/* Diagnostics & symbol outline */
static IdeDiag diags[IDE_MAX_DIAGS];
static int diag_count = 0;
static int diag_cursor = 0;
static IdeSym syms[IDE_MAX_SYMS];
static int sym_count = 0;
static int stat_kw = 0;
static int stat_ty = 0;

/* Status toast notification */
static char toast_msg[96];
static unsigned toast_col = AG_ACCENT;
static unsigned long toast_until = 0;

/* =========================================================================
 * Built-in Starter Templates (Vibe 0.1 & VibeCC C99)
 * ========================================================================= */

static const char VIBE_STARTER_TEMPLATE[] =
    "// VibeIDE Starter - Vibe 0.1 Interactive Canvas Demo\n"
    "// Run in Terminal: vibe run /home/user/code.vibe\n"
    "\n"
    "fn wave_y(step: i32, phase: i32) -> i32 {\n"
    "    let n = (step * 12 + phase) % 120;\n"
    "    if n < 60 { return 150 + n; }\n"
    "    270 - n\n"
    "}\n"
    "\n"
    "fn draw_scene(tick: i32, paused: bool) {\n"
    "    clear(0x0d1322);\n"
    "    rect(24, 24, 592, 32, 0x18233a);\n"
    "    text(36, 34, \"VibeIDE Starter  |  SPACE Pause  Q Quit\", 0xe8eef8);\n"
    "\n"
    "    for i in 0..16 {\n"
    "        let x = 44 + i * 36;\n"
    "        let y = wave_y(i, tick);\n"
    "        let col = 0x38bdf8;\n"
    "        circle(x, y, 10, col);\n"
    "        rect(x - 2, y + 14, 4, 22, 0x334155);\n"
    "    }\n"
    "\n"
    "    if paused {\n"
    "        text(260, 324, \"PAUSED\", 0xfbbf24);\n"
    "    } else {\n"
    "        text(252, 324, \"RUNNING\", 0x34d399);\n"
    "    }\n"
    "    show();\n"
    "}\n"
    "\n"
    "fn main() {\n"
    "    let mut tick = 0;\n"
    "    let mut paused = false;\n"
    "    canvas();\n"
    "    loop {\n"
    "        let ch = key();\n"
    "        if ch == 'q' || ch == 'Q' { break; }\n"
    "        if ch == ' ' { paused = !paused; }\n"
    "        draw_scene(tick, paused);\n"
    "        if !paused { tick = (tick + 2) % 120; }\n"
    "        sleep(20);\n"
    "    }\n"
    "}\n";

static const char C_STARTER_TEMPLATE[] =
    "// VibeIDE Starter - VibeCC Native C99 Canvas Program\n"
    "// Build: cc /home/user/code.c /home/user/code\n"
    "// Run:   run /home/user/code\n"
    "\n"
    "int clamp(int v, int lo, int hi) {\n"
    "    if (v < lo) return lo;\n"
    "    if (v > hi) return hi;\n"
    "    return v;\n"
    "}\n"
    "\n"
    "int draw_bars(int tick) {\n"
    "    color(0x0e1424);\n"
    "    rect(0, 0, 640, 360);\n"
    "    color(0xe8eef8);\n"
    "    text(24, 20, \"VibeIDE C Starter  |  Press Q to Exit\");\n"
    "\n"
    "    for (int i = 0; i < 12; i++) {\n"
    "        int h = clamp(40 + ((tick + i * 21) % 180), 30, 220);\n"
    "        int x = 40 + i * 48;\n"
    "        color(0x38bdf8);\n"
    "        rect(x, 300 - h, 34, h);\n"
    "        color(0xa855f7);\n"
    "        rect(x, 296 - h, 34, 4);\n"
    "    }\n"
    "    show();\n"
    "    return 0;\n"
    "}\n"
    "\n"
    "int main(void) {\n"
    "    int tick = 0;\n"
    "    canvas();\n"
    "    while (1) {\n"
    "        int ch = key();\n"
    "        if (ch == 'q' || ch == 'Q') break;\n"
    "        draw_bars(tick);\n"
    "        tick = (tick + 3) % 180;\n"
    "        vibe_sleep(20);\n"
    "    }\n"
    "    return 0;\n"
    "}\n";

/* =========================================================================
 * String, Character & Path Helpers
 * ========================================================================= */

static int is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_digit(char c) {
    return c >= '0' && c <= '9';
}

static int is_hex(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static int is_alnum(char c) {
    return is_alpha(c) || is_digit(c);
}

static int is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static void str_append(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_append(dst, cap, num);
}

static void str_append_ch(char *dst, int cap, char c) {
    char tmp[2];
    tmp[0] = c;
    tmp[1] = 0;
    str_append(dst, cap, tmp);
}

static const char *path_basename(const char *path) {
    if (!path) return "";
    const char *last = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/') last = p + 1;
    }
    return *last ? last : path;
}

static int ends_with_ci(const char *s, const char *suffix) {
    int sl = ag_slen(s);
    int sufl = ag_slen(suffix);
    if (sufl > sl) return 0;
    for (int i = 0; i < sufl; ++i) {
        if (vu_tolower(s[sl - sufl + i]) != vu_tolower(suffix[i])) return 0;
    }
    return 1;
}

static int detect_lang(const char *path) {
    if (ends_with_ci(path, ".vibe")) return LANG_VIBE;
    if (ends_with_ci(path, ".c") || ends_with_ci(path, ".h")) return LANG_C;
    return LANG_TEXT;
}

static int is_under_home_user(const char *path) {
    return path && vu_strncmp(path, "/home/user/", 11) == 0 && path[11] != 0;
}

static void extract_stem(const char *path, char *out, int cap) {
    const char *base = path_basename(path);
    int len = ag_slen(base);
    int dot = len;
    for (int i = len - 1; i > 0; --i) {
        if (base[i] == '.') { dot = i; break; }
    }
    if (dot >= cap) dot = cap - 1;
    for (int i = 0; i < dot; ++i) out[i] = base[i];
    out[dot] = 0;
    if (!out[0]) ag_scpy(out, "app", cap);
}

static void make_versioned_path(char *out, int cap, const char *base_path, int ver) {
    const char *base = path_basename(base_path);
    int dir_len = (int)(base - base_path);
    int blen = ag_slen(base);
    int dot = blen;
    for (int i = blen - 1; i > 0; --i) {
        if (base[i] == '.') { dot = i; break; }
    }

    char stem[64];
    int slen = dot;
    if (slen >= (int)sizeof(stem)) slen = (int)sizeof(stem) - 1;
    for (int i = 0; i < slen; ++i) stem[i] = base[i];
    stem[slen] = 0;

    /* Strip existing _<digits> suffix so repeated saves stay neat */
    int u = slen - 1;
    while (u > 0 && is_digit(stem[u])) --u;
    if (u > 0 && u < slen - 1 && stem[u] == '_') {
        stem[u] = 0;
        slen = u;
    }

    char ext[16];
    ag_scpy(ext, base + dot, (int)sizeof(ext));
    int ext_len = ag_slen(ext);

    char num[16];
    ag_int_str(num, ver);
    int num_len = ag_slen(num);

    int max_stem = IDE_FS_NAME_MAX - 1 - num_len - ext_len;
    if (max_stem < 1) max_stem = 1;
    if (slen > max_stem) stem[max_stem] = 0;

    out[0] = 0;
    if (dir_len > 0 && dir_len < cap - 1) {
        for (int i = 0; i < dir_len; ++i) out[i] = base_path[i];
        out[dir_len] = 0;
    } else {
        ag_scpy(out, "/home/user/", cap);
    }
    str_append(out, cap, stem);
    str_append_ch(out, cap, '_');
    str_append(out, cap, num);
    str_append(out, cap, ext);
}

static void set_toast(const char *msg, unsigned color, unsigned long dur_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_col = color;
    long now = vibe_clock_ms();
    toast_until = (now >= 0) ? ((unsigned long)now + dur_ms) : dur_ms;
}

static void build_terminal_cmd(const char *path, int lang, char *primary, int pcap,
                               char *secondary, int scap) {
    const char *p = (path && path[0]) ? path : "/home/user/code.vibe";
    char stem[24];
    extract_stem(p, stem, (int)sizeof(stem));
    if (lang == LANG_VIBE) {
        ag_scpy(primary, "vibe run ", pcap);
        str_append(primary, pcap, p);
        if (secondary) {
            ag_scpy(secondary, "vibe check ", scap);
            str_append(secondary, scap, p);
        }
    } else if (lang == LANG_C) {
        ag_scpy(primary, "cc ", pcap);
        str_append(primary, pcap, p);
        str_append(primary, pcap, " /home/user/");
        str_append(primary, pcap, stem);
        if (secondary) {
            ag_scpy(secondary, "run /home/user/", scap);
            str_append(secondary, scap, stem);
        }
    } else {
        ag_scpy(primary, "edit ", pcap);
        str_append(primary, pcap, p);
        if (secondary) {
            ag_scpy(secondary, "wc ", scap);
            str_append(secondary, scap, p);
        }
    }
}

/* =========================================================================
 * Keyword, Type & Builtin Classification
 * ========================================================================= */

static int tok_eq(const char *s, int len, const char *lit) {
    int i = 0;
    while (i < len && lit[i]) {
        if (s[i] != lit[i]) return 0;
        ++i;
    }
    return i == len && lit[i] == 0;
}

static int in_word_list(const char *s, int len, const char *const *list, int count) {
    for (int i = 0; i < count; ++i) {
        if (tok_eq(s, len, list[i])) return 1;
    }
    return 0;
}

static int is_vibe_keyword(const char *s, int len) {
    static const char *const kws[] = {
        "fn", "let", "mut", "if", "else", "while", "for", "in",
        "loop", "break", "continue", "return", "true", "false",
        "const", "enum", "match", "struct", "pub", "as"
    };
    return in_word_list(s, len, kws, (int)(sizeof(kws) / sizeof(*kws)));
}

static int is_vibe_type(const char *s, int len) {
    static const char *const tys[] = {
        "i32", "bool", "Buffer", "u32", "i64", "u64", "u8", "i8",
        "usize", "str", "void"
    };
    return in_word_list(s, len, tys, (int)(sizeof(tys) / sizeof(*tys)));
}

static int is_vibe_builtin(const char *s, int len) {
    static const char *const bis[] = {
        "print", "println", "canvas", "show", "clear", "rect", "circle",
        "text", "sleep", "clock_ms", "key", "click", "mouse_x", "mouse_y",
        "file_size", "read_byte", "ui_begin", "ui_label", "ui_button",
        "ui_check", "ui_slider", "ui_progress", "ui_row", "ui_end",
        "new", "len", "get", "set"
    };
    return in_word_list(s, len, bis, (int)(sizeof(bis) / sizeof(*bis)));
}

static int is_c_keyword(const char *s, int len) {
    static const char *const kws[] = {
        "if", "else", "while", "for", "do", "switch", "case", "default",
        "break", "continue", "return", "struct", "union", "enum", "typedef",
        "static", "const", "extern", "sizeof", "goto", "volatile", "inline",
        "register", "auto", "true", "false"
    };
    return in_word_list(s, len, kws, (int)(sizeof(kws) / sizeof(*kws)));
}

static int is_c_type(const char *s, int len) {
    static const char *const tys[] = {
        "int", "void", "char", "short", "long", "unsigned", "signed",
        "float", "double", "bool", "size_t", "u8", "u16", "u32", "u64",
        "i8", "i16", "i32", "i64", "uint32_t", "int32_t", "FILE"
    };
    return in_word_list(s, len, tys, (int)(sizeof(tys) / sizeof(*tys)));
}

static int is_c_builtin(const char *s, int len) {
    static const char *const bis[] = {
        "canvas", "color", "rect", "circle", "text", "show", "key", "click",
        "mouse_x", "mouse_y", "vibe_sleep", "vibe_print", "vibe_print_uint",
        "vibe_write", "vibe_read_file", "vibe_save_file", "vibe_alloc",
        "vibe_clock_ms", "vibe_ui_begin", "vibe_ui_label", "vibe_ui_button",
        "vibe_ui_check", "vibe_ui_slider", "vibe_ui_progress", "vibe_ui_row",
        "vibe_ui_end", "main"
    };
    return in_word_list(s, len, bis, (int)(sizeof(bis) / sizeof(*bis)));
}

static unsigned token_color(unsigned char kind) {
    switch (kind) {
    case TOK_KEYWORD: return SYN_KEYWORD;
    case TOK_TYPE:    return SYN_TYPE;
    case TOK_STRING:  return SYN_STRING;
    case TOK_NUMBER:  return SYN_NUMBER;
    case TOK_COMMENT: return SYN_COMMENT;
    case TOK_PREPROC: return SYN_PREPROC;
    case TOK_BUILTIN: return SYN_BUILTIN;
    case TOK_FUNC:    return SYN_FUNC;
    case TOK_PUNCT:   return SYN_PUNCT;
    default:          return SYN_DEFAULT;
    }
}

/* =========================================================================
 * Line Index, Visual Columns & Cursor Math
 * ========================================================================= */

static int get_line_len(int ln) {
    if (ln < 0 || ln >= line_count) return 0;
    if (ln + 1 < line_count) {
        int len = line_starts[ln + 1] - 1 - line_starts[ln];
        return len < 0 ? 0 : len;
    }
    int len = doc_len - line_starts[ln];
    return len < 0 ? 0 : len;
}

static void offset_to_lc(int pos, int *out_line, int *out_col) {
    if (pos < 0) pos = 0;
    if (pos > doc_len) pos = doc_len;
    int lo = 0, hi = line_count - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (line_starts[mid] <= pos) lo = mid;
        else hi = mid - 1;
    }
    if (out_line) *out_line = lo;
    if (out_col) *out_col = pos - line_starts[lo];
}

static int lc_to_offset(int ln, int col) {
    ln = ag_clamp(ln, 0, ag_max(0, line_count - 1));
    int llen = get_line_len(ln);
    col = ag_clamp(col, 0, llen);
    return line_starts[ln] + col;
}

static int col_to_vcol(int ln, int col) {
    int st = line_starts[ln];
    int llen = get_line_len(ln);
    if (col > llen) col = llen;
    int vc = 0;
    for (int i = 0; i < col; ++i) {
        if (doc[st + i] == '\t') vc += IDE_TAB_W - (vc % IDE_TAB_W);
        else ++vc;
    }
    return vc;
}

static int vcol_to_col(int ln, int target_vcol) {
    int st = line_starts[ln];
    int llen = get_line_len(ln);
    int vc = 0;
    for (int i = 0; i < llen; ++i) {
        int step = (doc[st + i] == '\t') ? (IDE_TAB_W - (vc % IDE_TAB_W)) : 1;
        if (vc + (step + 1) / 2 > target_vcol) return i;
        vc += step;
    }
    return llen;
}

static void rebuild_lines(void) {
    line_count = 1;
    line_starts[0] = 0;
    for (int i = 0; i < doc_len; ++i) {
        if (doc[i] == '\n' && line_count < IDE_MAX_LINES) {
            line_starts[line_count++] = i + 1;
        }
    }
    line_starts[line_count] = doc_len + 1;
    if (cursor < 0) cursor = 0;
    if (cursor > doc_len) cursor = doc_len;
    offset_to_lc(cursor, &cur_line, &cur_col);
}

static void ensure_cursor_visible(void) {
    offset_to_lc(cursor, &cur_line, &cur_col);
    if (cur_line < scroll_y) scroll_y = cur_line;
    if (cur_line >= scroll_y + VIS_LINES) scroll_y = cur_line - VIS_LINES + 1;
    int max_sy = ag_max(0, line_count - VIS_LINES);
    scroll_y = ag_clamp(scroll_y, 0, max_sy);

    int vc = col_to_vcol(cur_line, cur_col);
    if (vc < scroll_x) scroll_x = vc;
    if (vc >= scroll_x + VIS_COLS - 1) scroll_x = vc - VIS_COLS + 2;
    if (scroll_x < 0) scroll_x = 0;
}

/* =========================================================================
 * Lexical Syntax Colorizer (Per-Line, Multi-Line Block Comment Aware)
 * ========================================================================= */

static int lex_line(const char *s, int len, int lang, int in_blk,
                    unsigned char *kinds, int max_k) {
    int n = len < max_k ? len : max_k;
    for (int i = 0; i < n; ++i) kinds[i] = TOK_DEFAULT;

    if (lang == LANG_TEXT) {
        int i = 0;
        while (i < len) {
            char c = s[i];
            if (c == '"' || c == '\'') {
                char q = c;
                int j = i + 1;
                while (j < len && s[j] != q) {
                    if (s[j] == '\\' && j + 1 < len) j += 2;
                    else ++j;
                }
                if (j < len) ++j;
                for (int k = i; k < j && k < n; ++k) kinds[k] = TOK_STRING;
                i = j;
            } else if (c == '/' && i + 1 < len && (is_alpha(s[i + 1]) || s[i + 1] == '/')) {
                int j = i;
                while (j < len && !is_space(s[j]) && s[j] != ',' && s[j] != ';' &&
                       s[j] != ')' && s[j] != '"') {
                    ++j;
                }
                /* Strip trailing period if sentence punctuation */
                if (j > i + 1 && s[j - 1] == '.') --j;
                for (int k = i; k < j && k < n; ++k) kinds[k] = TOK_TYPE;
                i = j;
            } else if (is_digit(c) && (i == 0 || !is_alnum(s[i - 1]))) {
                int j = i;
                while (j < len && (is_digit(s[j]) || s[j] == '.')) ++j;
                for (int k = i; k < j && k < n; ++k) kinds[k] = TOK_NUMBER;
                i = j;
            } else {
                ++i;
            }
        }
        return 0;
    }

    int i = 0;
    int seen_code = 0;
    int in_include = 0;

    while (i < len) {
        if (in_blk) {
            int start = i;
            while (i < len) {
                if (s[i] == '*' && i + 1 < len && s[i + 1] == '/') {
                    i += 2;
                    in_blk = 0;
                    break;
                }
                ++i;
            }
            for (int k = start; k < i && k < n; ++k) kinds[k] = TOK_COMMENT;
            continue;
        }

        char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }

        /* Line comment // */
        if (c == '/' && i + 1 < len && s[i + 1] == '/') {
            for (int k = i; k < n; ++k) kinds[k] = TOK_COMMENT;
            return 0;
        }

        /* Block comment start */
        if (c == '/' && i + 1 < len && s[i + 1] == '*') {
            int start = i;
            i += 2;
            in_blk = 1;
            while (i < len) {
                if (s[i] == '*' && i + 1 < len && s[i + 1] == '/') {
                    i += 2;
                    in_blk = 0;
                    break;
                }
                ++i;
            }
            for (int k = start; k < i && k < n; ++k) kinds[k] = TOK_COMMENT;
            continue;
        }

        /* C preprocessor directive */
        if (lang == LANG_C && !seen_code && c == '#') {
            int start = i;
            ++i;
            while (i < len && is_space(s[i])) ++i;
            int dw = i;
            while (i < len && is_alnum(s[i])) ++i;
            if (tok_eq(s + dw, i - dw, "include")) in_include = 1;
            for (int k = start; k < i && k < n; ++k) kinds[k] = TOK_PREPROC;
            seen_code = 1;
            continue;
        }

        seen_code = 1;

        /* C #include <header.h> */
        if (in_include && c == '<') {
            int start = i++;
            while (i < len && s[i] != '>') ++i;
            if (i < len) ++i;
            for (int k = start; k < i && k < n; ++k) kinds[k] = TOK_STRING;
            in_include = 0;
            continue;
        }

        /* String or char literal */
        if (c == '"' || c == '\'') {
            char q = c;
            int start = i++;
            while (i < len && s[i] != q) {
                if (s[i] == '\\' && i + 1 < len) i += 2;
                else ++i;
            }
            if (i < len) ++i;
            for (int k = start; k < i && k < n; ++k) kinds[k] = TOK_STRING;
            continue;
        }

        /* Numeric literal (hex, binary, decimal, float; stop before '..') */
        if (is_digit(c)) {
            int start = i;
            if (c == '0' && i + 1 < len && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                i += 2;
                while (i < len && (is_hex(s[i]) || s[i] == '_')) ++i;
            } else if (c == '0' && i + 1 < len && (s[i + 1] == 'b' || s[i + 1] == 'B')) {
                i += 2;
                while (i < len && (s[i] == '0' || s[i] == '1' || s[i] == '_')) ++i;
            } else {
                while (i < len && (is_digit(s[i]) || s[i] == '_')) ++i;
                if (i + 1 < len && s[i] == '.' && s[i + 1] != '.' && is_digit(s[i + 1])) {
                    ++i;
                    while (i < len && is_digit(s[i])) ++i;
                }
            }
            while (i < len && (s[i] == 'u' || s[i] == 'U' || s[i] == 'l' ||
                               s[i] == 'L' || s[i] == 'f' || s[i] == 'F')) {
                ++i;
            }
            for (int k = start; k < i && k < n; ++k) kinds[k] = TOK_NUMBER;
            continue;
        }

        /* Identifier / Keyword / Type / Builtin / Function call */
        if (is_alpha(c)) {
            int start = i;
            while (i < len && is_alnum(s[i])) ++i;
            int wlen = i - start;
            unsigned char tk = TOK_DEFAULT;

            if (lang == LANG_VIBE) {
                if (is_vibe_keyword(s + start, wlen)) tk = TOK_KEYWORD;
                else if (is_vibe_type(s + start, wlen)) tk = TOK_TYPE;
                else if (is_vibe_builtin(s + start, wlen)) {
                    tk = TOK_BUILTIN;
                    if (i < len && s[i] == '!') ++i;
                } else {
                    int p = i;
                    while (p < len && is_space(s[p])) ++p;
                    if (p < len && s[p] == '(') tk = TOK_FUNC;
                }
            } else {
                if (is_c_keyword(s + start, wlen)) tk = TOK_KEYWORD;
                else if (is_c_type(s + start, wlen)) tk = TOK_TYPE;
                else if (is_c_builtin(s + start, wlen)) tk = TOK_BUILTIN;
                else {
                    int p = i;
                    while (p < len && is_space(s[p])) ++p;
                    if (p < len && s[p] == '(') tk = TOK_FUNC;
                }
            }
            for (int k = start; k < i && k < n; ++k) kinds[k] = tk;
            continue;
        }

        /* Operators & punctuation */
        if (i < n) kinds[i] = TOK_PUNCT;
        ++i;
    }

    return in_blk;
}

/* =========================================================================
 * Matching () / {} / [] Brace Finder (String- & Comment-Aware)
 * ========================================================================= */

static int is_open_delim(char c) {
    return c == '(' || c == '{' || c == '[';
}

static int is_close_delim(char c) {
    return c == ')' || c == '}' || c == ']';
}

static int is_delim(char c) {
    return is_open_delim(c) || is_close_delim(c);
}

static char matching_open(char close_ch) {
    if (close_ch == ')') return '(';
    if (close_ch == '}') return '{';
    if (close_ch == ']') return '[';
    return 0;
}

static void find_matching_brace(int pos, int *out_p1, int *out_p2, int *out_ok) {
    *out_p1 = -1;
    *out_p2 = -1;
    *out_ok = 0;

    if (active_lang == LANG_TEXT || doc_len <= 0) return;

    int cand[2];
    int ncand = 0;
    if (pos >= 0 && pos < doc_len && is_delim(doc[pos])) cand[ncand++] = pos;
    if (pos > 0 && pos - 1 < doc_len && is_delim(doc[pos - 1])) cand[ncand++] = pos - 1;
    if (ncand == 0) return;

    for (int ci = 0; ci < ncand; ++ci) {
        int target = cand[ci];
        int target_in_code = 0;
        int match_pos = -1;

        static int sp_pos[256];
        static char sp_ch[256];
        int sp = 0;
        int in_blk = 0;
        int i = 0;

        while (i < doc_len) {
            char c = doc[i];
            if (in_blk) {
                if (c == '*' && i + 1 < doc_len && doc[i + 1] == '/') {
                    in_blk = 0;
                    i += 2;
                } else {
                    ++i;
                }
                continue;
            }
            if (c == '/' && i + 1 < doc_len && doc[i + 1] == '/') {
                while (i < doc_len && doc[i] != '\n') ++i;
                continue;
            }
            if (c == '/' && i + 1 < doc_len && doc[i + 1] == '*') {
                in_blk = 1;
                i += 2;
                continue;
            }
            if (c == '"' || c == '\'') {
                char q = c;
                ++i;
                while (i < doc_len && doc[i] != '\n' && doc[i] != q) {
                    if (doc[i] == '\\' && i + 1 < doc_len && doc[i + 1] != '\n') i += 2;
                    else ++i;
                }
                if (i < doc_len && doc[i] == q) ++i;
                continue;
            }

            if (is_open_delim(c)) {
                if (i == target) target_in_code = 1;
                if (sp < 256) {
                    sp_pos[sp] = i;
                    sp_ch[sp] = c;
                    ++sp;
                }
            } else if (is_close_delim(c)) {
                if (i == target) target_in_code = 1;
                char want = matching_open(c);
                if (sp > 0 && sp_ch[sp - 1] == want) {
                    int op = sp_pos[--sp];
                    if (op == target) match_pos = i;
                    else if (i == target) match_pos = op;
                }
            }
            ++i;
        }

        if (target_in_code) {
            *out_p1 = target;
            *out_p2 = match_pos;
            *out_ok = (match_pos >= 0) ? 1 : 0;
            return;
        }
    }
}

static void update_brace_match(void) {
    find_matching_brace(cursor, &brace_pos1, &brace_pos2, &brace_matched);
}

/* =========================================================================
 * Live Lexical / Brace / Paren / Semicolon / String Linter & Outline
 * ========================================================================= */

static void add_diag(int ln, int col, int offset, const char *msg) {
    if (ln >= 1 && ln <= line_count && ln - 1 < IDE_MAX_LINES) {
        line_has_err[ln - 1] = 1;
    }
    if (diag_count >= IDE_MAX_DIAGS) return;
    IdeDiag *d = &diags[diag_count++];
    d->line = ln;
    d->col = col;
    d->offset = ag_clamp(offset, 0, doc_len);
    ag_scpy(d->msg, msg, (int)sizeof(d->msg));
}

static void add_sym(int ln, int offset, char kind, const char *name, int nlen) {
    if (sym_count >= IDE_MAX_SYMS || nlen <= 0) return;
    IdeSym *s = &syms[sym_count++];
    s->line = ln;
    s->offset = ag_clamp(offset, 0, doc_len);
    s->kind = kind;
    int k = nlen < (int)sizeof(s->name) - 1 ? nlen : (int)sizeof(s->name) - 1;
    for (int i = 0; i < k; ++i) s->name[i] = name[i];
    s->name[k] = 0;
}

static char peek_next_code_first_char(int start_ln, int in_blk) {
    for (int ln = start_ln; ln < line_count; ++ln) {
        int st = line_starts[ln];
        int llen = get_line_len(ln);
        int i = 0;
        while (i < llen) {
            char c = doc[st + i];
            if (in_blk) {
                if (c == '*' && i + 1 < llen && doc[st + i + 1] == '/') {
                    in_blk = 0;
                    i += 2;
                } else {
                    ++i;
                }
                continue;
            }
            if (is_space(c)) { ++i; continue; }
            if (c == '/' && i + 1 < llen && doc[st + i + 1] == '/') break;
            if (c == '/' && i + 1 < llen && doc[st + i + 1] == '*') {
                in_blk = 1;
                i += 2;
                continue;
            }
            return c;
        }
    }
    return 0;
}

static int is_line_cont_end(char c) {
    return c == ';' || c == '{' || c == '}' || c == ',' || c == ':' ||
           c == '(' || c == '[' || c == '+' || c == '-' || c == '*' ||
           c == '/' || c == '%' || c == '&' || c == '|' || c == '^' ||
           c == '=' || c == '?' || c == '<' || c == '>' || c == '!' ||
           c == '\\' || c == '.';
}

static int is_line_cont_start(char c) {
    return c == '{' || c == '.' || c == '?' || c == ':' || c == '+' ||
           c == '-' || c == '*' || c == '/' || c == '&' || c == '|' ||
           c == '=' || c == ',' || c == ')';
}

static void run_linter(void) {
    diag_count = 0;
    diag_cursor = 0;
    sym_count = 0;
    stat_kw = 0;
    stat_ty = 0;
    vu_memset(line_has_err, 0, (unsigned long)ag_min(line_count, IDE_MAX_LINES));
    vu_memset(line_blk_start, 0, (unsigned long)ag_min(line_count, IDE_MAX_LINES));

    if (active_lang == LANG_TEXT) {
        update_brace_match();
        return;
    }

    static DelimEntry dstack[256];
    int dsp = 0;
    int paren_d = 0;
    int brace_d = 0;
    int brack_d = 0;
    int in_blk = 0;
    int blk_ln = 1, blk_col = 1, blk_off = 0;

    for (int ln0 = 0; ln0 < line_count; ++ln0) {
        int ln = ln0 + 1;
        int st = line_starts[ln0];
        int llen = get_line_len(ln0);
        line_blk_start[ln0] = (unsigned char)in_blk;

        int start_paren_d = paren_d;
        int start_brack_d = brack_d;
        int start_brace_d = brace_d;

        int is_preproc = 0;
        int code_toks = 0;
        char first_tok[24];
        first_tok[0] = 0;
        int first_tok_len = 0;
        char prev_tok[24];
        prev_tok[0] = 0;
        int prev_tok_len = 0;
        char last_code_ch = 0;
        int last_code_col = 1;
        int has_assign = 0;
        int has_stmt_kw_in_block = 0;
        char stmt_kw_name[16];
        stmt_kw_name[0] = 0;

        int i = 0;
        while (i < llen) {
            char c = doc[st + i];

            if (in_blk) {
                if (c == '*' && i + 1 < llen && doc[st + i + 1] == '/') {
                    in_blk = 0;
                    i += 2;
                } else {
                    ++i;
                }
                continue;
            }

            if (is_space(c)) {
                ++i;
                continue;
            }

            /* Line comment */
            if (c == '/' && i + 1 < llen && doc[st + i + 1] == '/') {
                break;
            }

            /* Block comment */
            if (c == '/' && i + 1 < llen && doc[st + i + 1] == '*') {
                in_blk = 1;
                blk_ln = ln;
                blk_col = i + 1;
                blk_off = st + i;
                i += 2;
                continue;
            }

            /* Preprocessor line in C */
            if (active_lang == LANG_C && code_toks == 0 && c == '#') {
                is_preproc = 1;
                break;
            }

            /* String literal */
            if (c == '"') {
                int s_col = i + 1;
                int s_off = st + i;
                ++i;
                int closed = 0;
                while (i < llen) {
                    if (doc[st + i] == '\\' && i + 1 < llen) {
                        i += 2;
                        continue;
                    }
                    if (doc[st + i] == '"') {
                        closed = 1;
                        ++i;
                        break;
                    }
                    ++i;
                }
                if (!closed) {
                    add_diag(ln, s_col, s_off, "Unterminated string literal");
                }
                ++code_toks;
                last_code_ch = '"';
                last_code_col = i;
                continue;
            }

            /* Char literal */
            if (c == '\'') {
                int c_col = i + 1;
                int c_off = st + i;
                ++i;
                int closed = 0;
                while (i < llen) {
                    if (doc[st + i] == '\\' && i + 1 < llen) {
                        i += 2;
                        continue;
                    }
                    if (doc[st + i] == '\'') {
                        closed = 1;
                        ++i;
                        break;
                    }
                    ++i;
                }
                if (!closed) {
                    add_diag(ln, c_col, c_off, "Unterminated char literal");
                }
                ++code_toks;
                last_code_ch = '\'';
                last_code_col = i;
                continue;
            }

            /* Delimiters */
            if (is_open_delim(c)) {
                if (dsp < 256) {
                    dstack[dsp].ch = c;
                    dstack[dsp].line = ln;
                    dstack[dsp].col = i + 1;
                    dstack[dsp].offset = st + i;
                    ++dsp;
                }
                if (c == '(') ++paren_d;
                else if (c == '{') {
                    ++brace_d;
                    has_stmt_kw_in_block = 0;
                } else if (c == '[') ++brack_d;

                /* C function outline: top-level `<type> <ident>(` */
                if (active_lang == LANG_C && c == '(' && start_brace_d == 0 &&
                    brace_d == 0 && paren_d == 1 && prev_tok_len > 0 &&
                    !is_c_keyword(prev_tok, prev_tok_len) &&
                    !is_c_type(prev_tok, prev_tok_len)) {
                    add_sym(ln, st, 'f', prev_tok, prev_tok_len);
                }

                ++code_toks;
                last_code_ch = c;
                last_code_col = i + 1;
                ++i;
                continue;
            }

            if (is_close_delim(c)) {
                /* Catch missing ';' before inline '}' after let/return/break/continue */
                if (c == '}' && has_stmt_kw_in_block && last_code_ch != ';' &&
                    last_code_ch != '{' && last_code_ch != '}') {
                    char msg[76];
                    ag_scpy(msg, "Missing ';' before '}' after '", (int)sizeof(msg));
                    str_append(msg, (int)sizeof(msg), stmt_kw_name);
                    str_append(msg, (int)sizeof(msg), "'");
                    add_diag(ln, i + 1, st + i, msg);
                }
                has_stmt_kw_in_block = 0;

                char want = matching_open(c);
                if (dsp == 0) {
                    char msg[76];
                    ag_scpy(msg, "Unmatched '", (int)sizeof(msg));
                    str_append_ch(msg, (int)sizeof(msg), c);
                    str_append(msg, (int)sizeof(msg), "'");
                    add_diag(ln, i + 1, st + i, msg);
                } else if (dstack[dsp - 1].ch == want) {
                    --dsp;
                    if (c == ')' && paren_d > 0) --paren_d;
                    else if (c == '}' && brace_d > 0) --brace_d;
                    else if (c == ']' && brack_d > 0) --brack_d;
                } else {
                    char expect = (dstack[dsp - 1].ch == '(') ? ')' :
                                  (dstack[dsp - 1].ch == '{') ? '}' : ']';
                    char msg[76];
                    ag_scpy(msg, "Mismatched '", (int)sizeof(msg));
                    str_append_ch(msg, (int)sizeof(msg), c);
                    str_append(msg, (int)sizeof(msg), "', expected '");
                    str_append_ch(msg, (int)sizeof(msg), expect);
                    str_append(msg, (int)sizeof(msg), "' (L");
                    str_append_int(msg, (int)sizeof(msg), dstack[dsp - 1].line);
                    str_append_ch(msg, (int)sizeof(msg), ')');
                    add_diag(ln, i + 1, st + i, msg);

                    /* Bounded stack recovery to prevent error cascade */
                    int found = -1;
                    for (int k = dsp - 2; k >= 0 && k >= dsp - 4; --k) {
                        if (dstack[k].ch == want) { found = k; break; }
                    }
                    if (found >= 0) {
                        while (dsp > found) {
                            char popped = dstack[--dsp].ch;
                            if (popped == '(' && paren_d > 0) --paren_d;
                            else if (popped == '{' && brace_d > 0) --brace_d;
                            else if (popped == '[' && brack_d > 0) --brack_d;
                        }
                    }
                }
                ++code_toks;
                last_code_ch = c;
                last_code_col = i + 1;
                ++i;
                continue;
            }

            /* Identifier / Keyword / Type */
            if (is_alpha(c)) {
                int wstart = i;
                while (i < llen && is_alnum(doc[st + i])) ++i;
                int wlen = i - wstart;

                if (code_toks == 0) {
                    int k = wlen < (int)sizeof(first_tok) - 1 ? wlen : (int)sizeof(first_tok) - 1;
                    for (int j = 0; j < k; ++j) first_tok[j] = doc[st + wstart + j];
                    first_tok[k] = 0;
                    first_tok_len = k;
                }

                /* Count keywords & types for live telemetry */
                if (active_lang == LANG_VIBE) {
                    if (is_vibe_keyword(doc + st + wstart, wlen)) ++stat_kw;
                    else if (is_vibe_type(doc + st + wstart, wlen)) ++stat_ty;

                    /* Vibe symbol outline: fn <name>, enum <name>, const <name> */
                    if (prev_tok_len > 0 && !is_vibe_keyword(doc + st + wstart, wlen)) {
                        if (tok_eq(prev_tok, prev_tok_len, "fn")) {
                            add_sym(ln, st, 'f', doc + st + wstart, wlen);
                        } else if (tok_eq(prev_tok, prev_tok_len, "enum")) {
                            add_sym(ln, st, 'e', doc + st + wstart, wlen);
                        } else if (tok_eq(prev_tok, prev_tok_len, "const") && start_brace_d == 0) {
                            add_sym(ln, st, 'c', doc + st + wstart, wlen);
                        }
                    }
                } else {
                    if (is_c_keyword(doc + st + wstart, wlen)) ++stat_kw;
                    else if (is_c_type(doc + st + wstart, wlen)) ++stat_ty;
                }

                /* Track statement keywords inside inline blocks { return x } */
                if (tok_eq(doc + st + wstart, wlen, "return") ||
                    tok_eq(doc + st + wstart, wlen, "break") ||
                    tok_eq(doc + st + wstart, wlen, "continue") ||
                    (active_lang == LANG_VIBE && tok_eq(doc + st + wstart, wlen, "let"))) {
                    has_stmt_kw_in_block = 1;
                    int k = wlen < (int)sizeof(stmt_kw_name) - 1 ? wlen : (int)sizeof(stmt_kw_name) - 1;
                    for (int j = 0; j < k; ++j) stmt_kw_name[j] = doc[st + wstart + j];
                    stmt_kw_name[k] = 0;
                }

                int pk = wlen < (int)sizeof(prev_tok) - 1 ? wlen : (int)sizeof(prev_tok) - 1;
                for (int j = 0; j < pk; ++j) prev_tok[j] = doc[st + wstart + j];
                prev_tok[pk] = 0;
                prev_tok_len = pk;

                ++code_toks;
                last_code_ch = doc[st + i - 1];
                last_code_col = i;
                continue;
            }

            /* Assignment detection (exclude ==, !=, <=, >=) */
            if (c == '=' && paren_d == 0 && brack_d == 0) {
                char prev_c = (i > 0) ? doc[st + i - 1] : 0;
                char next_c = (i + 1 < llen) ? doc[st + i + 1] : 0;
                if (next_c != '=' && prev_c != '=' && prev_c != '!' &&
                    prev_c != '<' && prev_c != '>') {
                    has_assign = 1;
                }
            }

            if (c == ';') {
                has_stmt_kw_in_block = 0;
            }

            ++code_toks;
            last_code_ch = c;
            last_code_col = i + 1;
            ++i;
        }

        /* End-of-line semicolon check (only on clean single-line balanced statements) */
        if (!in_blk && !is_preproc && code_toks > 0 &&
            start_paren_d == 0 && start_brack_d == 0 &&
            paren_d == 0 && brack_d == 0 &&
            !is_line_cont_end(last_code_ch)) {
            char next_ch = peek_next_code_first_char(ln0 + 1, in_blk);
            if (!is_line_cont_start(next_ch)) {
                if (active_lang == LANG_VIBE) {
                    if (tok_eq(first_tok, first_tok_len, "let") ||
                        tok_eq(first_tok, first_tok_len, "return") ||
                        tok_eq(first_tok, first_tok_len, "break") ||
                        tok_eq(first_tok, first_tok_len, "continue") ||
                        tok_eq(first_tok, first_tok_len, "const")) {
                        char msg[76];
                        ag_scpy(msg, "Missing ';' after '", (int)sizeof(msg));
                        str_append(msg, (int)sizeof(msg), first_tok);
                        str_append(msg, (int)sizeof(msg), "' statement");
                        add_diag(ln, last_code_col, st + ag_max(0, last_code_col - 1), msg);
                    } else if (has_assign &&
                               !tok_eq(first_tok, first_tok_len, "if") &&
                               !tok_eq(first_tok, first_tok_len, "else") &&
                               !tok_eq(first_tok, first_tok_len, "while") &&
                               !tok_eq(first_tok, first_tok_len, "for") &&
                               !tok_eq(first_tok, first_tok_len, "loop") &&
                               !tok_eq(first_tok, first_tok_len, "match") &&
                               !tok_eq(first_tok, first_tok_len, "fn") &&
                               !tok_eq(first_tok, first_tok_len, "enum")) {
                        add_diag(ln, last_code_col, st + ag_max(0, last_code_col - 1),
                                 "Missing ';' after assignment");
                    } else if (brace_d > 0 && last_code_ch == ')' && next_ch != '}' &&
                               !tok_eq(first_tok, first_tok_len, "if") &&
                               !tok_eq(first_tok, first_tok_len, "else") &&
                               !tok_eq(first_tok, first_tok_len, "while") &&
                               !tok_eq(first_tok, first_tok_len, "for") &&
                               !tok_eq(first_tok, first_tok_len, "loop") &&
                               !tok_eq(first_tok, first_tok_len, "match") &&
                               !tok_eq(first_tok, first_tok_len, "fn")) {
                        add_diag(ln, last_code_col, st + ag_max(0, last_code_col - 1),
                                 "Missing ';' after statement");
                    }
                } else if (active_lang == LANG_C && brace_d > 0) {
                    int is_ctrl =
                        tok_eq(first_tok, first_tok_len, "if") ||
                        tok_eq(first_tok, first_tok_len, "else") ||
                        tok_eq(first_tok, first_tok_len, "for") ||
                        tok_eq(first_tok, first_tok_len, "while") ||
                        tok_eq(first_tok, first_tok_len, "do") ||
                        tok_eq(first_tok, first_tok_len, "switch") ||
                        tok_eq(first_tok, first_tok_len, "case") ||
                        tok_eq(first_tok, first_tok_len, "default") ||
                        tok_eq(first_tok, first_tok_len, "struct") ||
                        tok_eq(first_tok, first_tok_len, "enum") ||
                        tok_eq(first_tok, first_tok_len, "union") ||
                        tok_eq(first_tok, first_tok_len, "typedef");
                    if (tok_eq(first_tok, first_tok_len, "return") ||
                        tok_eq(first_tok, first_tok_len, "break") ||
                        tok_eq(first_tok, first_tok_len, "continue") ||
                        tok_eq(first_tok, first_tok_len, "goto")) {
                        char msg[76];
                        ag_scpy(msg, "Missing ';' after '", (int)sizeof(msg));
                        str_append(msg, (int)sizeof(msg), first_tok);
                        str_append(msg, (int)sizeof(msg), "' statement");
                        add_diag(ln, last_code_col, st + ag_max(0, last_code_col - 1), msg);
                    } else if (!is_ctrl &&
                               (has_assign || last_code_ch == ')' ||
                                is_c_type(first_tok, first_tok_len))) {
                        add_diag(ln, last_code_col, st + ag_max(0, last_code_col - 1),
                                 "Missing ';' at end of statement");
                    }
                }
            }
        }
    }

    if (in_blk) {
        char msg[76];
        ag_scpy(msg, "Unterminated block comment (opened L", (int)sizeof(msg));
        str_append_int(msg, (int)sizeof(msg), blk_ln);
        str_append_ch(msg, (int)sizeof(msg), ')');
        add_diag(blk_ln, blk_col, blk_off, msg);
    }

    for (int k = dsp - 1; k >= 0; --k) {
        char msg[76];
        ag_scpy(msg, "Unclosed '", (int)sizeof(msg));
        str_append_ch(msg, (int)sizeof(msg), dstack[k].ch);
        str_append(msg, (int)sizeof(msg), "' opened at L");
        str_append_int(msg, (int)sizeof(msg), dstack[k].line);
        add_diag(dstack[k].line, dstack[k].col, dstack[k].offset, msg);
    }

    update_brace_match();
}

/* =========================================================================
 * Document Editing Operations
 * ========================================================================= */

static void save_undo_snapshot(void) {
    vu_memcpy(undo_doc, doc, (unsigned long)doc_len);
    undo_doc[doc_len] = 0;
    undo_len = doc_len;
    undo_cursor = cursor;
    undo_valid = 1;
}

static void perform_undo(void) {
    if (!undo_valid) {
        set_toast("Nothing to undo", AG_MUTED, 1500);
        return;
    }
    /* Swap doc and undo_doc so Ctrl+Z toggles cleanly */
    char tmp_ch;
    int max_n = ag_max(doc_len, undo_len);
    for (int i = 0; i < max_n; ++i) {
        tmp_ch = doc[i];
        doc[i] = undo_doc[i];
        undo_doc[i] = tmp_ch;
    }
    int tl = doc_len; doc_len = undo_len; undo_len = tl;
    int tc = cursor; cursor = undo_cursor; undo_cursor = tc;
    doc[doc_len] = 0;
    undo_doc[undo_len] = 0;
    doc_dirty = 1;
    rebuild_lines();
    run_linter();
    ensure_cursor_visible();
    desired_vcol = col_to_vcol(cur_line, cur_col);
    set_toast("Undid edit", AG_ACCENT, 1500);
}

static void doc_load_raw(const char *src, int len) {
    int out = 0;
    for (int i = 0; i < len && out < IDE_BUF_MAX; ++i) {
        char c = src[i];
        if (c == '\r') {
            doc[out++] = '\n';
            if (i + 1 < len && src[i + 1] == '\n') ++i;
        } else if (c == '\n' || c == '\t' || (c >= 32 && c <= 126)) {
            doc[out++] = c;
        }
    }
    doc[out] = 0;
    doc_len = out;
    cursor = 0;
    scroll_y = 0;
    scroll_x = 0;
    desired_vcol = 0;
    doc_dirty = 0;
    undo_valid = 0;
    rebuild_lines();
    run_linter();
}

static void doc_insert_str(int pos, const char *s, int n) {
    if (n <= 0 || doc_len + n > IDE_BUF_MAX) return;
    pos = ag_clamp(pos, 0, doc_len);
    save_undo_snapshot();
    for (int i = doc_len; i >= pos; --i) {
        doc[i + n] = doc[i];
    }
    for (int i = 0; i < n; ++i) {
        doc[pos + i] = s[i];
    }
    doc_len += n;
    doc[doc_len] = 0;
    cursor = pos + n;
    doc_dirty = 1;
    rebuild_lines();
    run_linter();
    ensure_cursor_visible();
    desired_vcol = col_to_vcol(cur_line, cur_col);
}

static void doc_delete_range(int pos, int n) {
    if (n <= 0 || pos < 0 || pos >= doc_len) return;
    if (pos + n > doc_len) n = doc_len - pos;
    save_undo_snapshot();
    for (int i = pos; i + n <= doc_len; ++i) {
        doc[i] = doc[i + n];
    }
    doc_len -= n;
    doc[doc_len] = 0;
    cursor = pos;
    doc_dirty = 1;
    rebuild_lines();
    run_linter();
    ensure_cursor_visible();
    desired_vcol = col_to_vcol(cur_line, cur_col);
}

static void edit_insert_enter(void) {
    int ls = line_starts[cur_line];
    int indent = 0;
    while (ls + indent < cursor && indent < 32 && doc[ls + indent] == ' ') {
        ++indent;
    }
    /* Smart auto-indent: add 4 spaces if line before cursor ends with '{' */
    int p = cursor - 1;
    while (p >= ls && is_space(doc[p])) --p;
    if (p >= ls && doc[p] == '{' && indent + 4 <= 36) {
        indent += 4;
    }
    char ins[40];
    ins[0] = '\n';
    for (int i = 0; i < indent; ++i) ins[1 + i] = ' ';
    doc_insert_str(cursor, ins, 1 + indent);
}

static void move_cursor_vertical(int delta) {
    int next_ln = ag_clamp(cur_line + delta, 0, ag_max(0, line_count - 1));
    int next_col = vcol_to_col(next_ln, desired_vcol);
    cursor = lc_to_offset(next_ln, next_col);
    offset_to_lc(cursor, &cur_line, &cur_col);
    update_brace_match();
    ensure_cursor_visible();
}

static void jump_to_line_col(int ln1, int col1) {
    int ln0 = ag_clamp(ln1 - 1, 0, ag_max(0, line_count - 1));
    int col0 = ag_clamp(col1 - 1, 0, get_line_len(ln0));
    cursor = lc_to_offset(ln0, col0);
    offset_to_lc(cursor, &cur_line, &cur_col);
    desired_vcol = col_to_vcol(cur_line, cur_col);
    /* Center the target line smoothly in viewport */
    int max_sy = ag_max(0, line_count - VIS_LINES);
    scroll_y = ag_clamp(cur_line - VIS_LINES / 3, 0, max_sy);
    update_brace_match();
    ensure_cursor_visible();
}

/* =========================================================================
 * Project Explorer & VibeFS File I/O
 * ========================================================================= */

static int find_project_file(const char *path) {
    for (int i = 0; i < project_count; ++i) {
        if (ag_streq(project_files[i].path, path)) return i;
    }
    return -1;
}

static int add_project_file(const char *path, int is_template) {
    int existing = find_project_file(path);
    if (existing >= 0) return existing;
    if (project_count >= IDE_MAX_FILES) {
        /* Replace last custom user slot if full */
        int slot = IDE_MAX_FILES - 1;
        ag_scpy(project_files[slot].path, path, IDE_PATH_CAP);
        ag_scpy(project_files[slot].label, path_basename(path),
                (int)sizeof(project_files[slot].label));
        project_files[slot].lang = detect_lang(path);
        project_files[slot].is_template = is_template;
        return slot;
    }
    int idx = project_count++;
    ag_scpy(project_files[idx].path, path, IDE_PATH_CAP);
    ag_scpy(project_files[idx].label, path_basename(path),
            (int)sizeof(project_files[idx].label));
    project_files[idx].lang = detect_lang(path);
    project_files[idx].is_template = is_template;
    return idx;
}

static void init_project_explorer(const char *cli_path) {
    project_count = 0;
    if (cli_path && cli_path[0]) {
        add_project_file(cli_path, 0);
    }
    add_project_file("/share/orbit.vibe", 0);
    add_project_file("/share/ui_demo.vibe", 0);
    add_project_file("/share/palette.c", 0);
    add_project_file("/home/user/notes.txt", 0);
}

static long read_vibefs_file(const char *path, char *dst, unsigned cap) {
    long sz = vibe_file_size(path);
    if (sz < 0) return sz;
    unsigned want = ((unsigned long)sz > (unsigned long)cap) ? cap : (unsigned)sz;
    unsigned off = 0;
    while (off < want) {
        unsigned chunk = want - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        long got = vibe_pread_file(path, dst + off, chunk, off);
        if (got < 0) return got;
        if (got == 0) break;
        off += (unsigned)got;
    }
    dst[off] = 0;
    return (long)off;
}

static void load_template(int lang) {
    if (lang == LANG_C) {
        ag_scpy(active_path, "/home/user/code.c", IDE_PATH_CAP);
        active_lang = LANG_C;
        doc_load_raw(C_STARTER_TEMPLATE, ag_slen(C_STARTER_TEMPLATE));
        active_file_idx = add_project_file(active_path, 1);
        set_toast("Loaded C99 starter template -> /home/user/code.c", SYN_TYPE, 2600);
    } else {
        ag_scpy(active_path, "/home/user/code.vibe", IDE_PATH_CAP);
        active_lang = LANG_VIBE;
        doc_load_raw(VIBE_STARTER_TEMPLATE, ag_slen(VIBE_STARTER_TEMPLATE));
        active_file_idx = add_project_file(active_path, 1);
        set_toast("Loaded Vibe 0.1 starter template -> /home/user/code.vibe", SYN_KEYWORD, 2600);
    }
}

static int open_project_path(const char *path, int silent_fallback) {
    long n = read_vibefs_file(path, io_buf, IDE_BUF_MAX);
    if (n >= 0) {
        ag_scpy(active_path, path, IDE_PATH_CAP);
        active_lang = detect_lang(path);
        active_file_idx = add_project_file(path, 0);
        doc_load_raw(io_buf, (int)n);
        if (!silent_fallback) {
            char msg[96];
            ag_scpy(msg, "Opened ", (int)sizeof(msg));
            str_append(msg, (int)sizeof(msg), path);
            str_append(msg, (int)sizeof(msg), " (");
            str_append_int(msg, (int)sizeof(msg), n);
            str_append(msg, (int)sizeof(msg), "B)");
            set_toast(msg, AG_ACCENT, 2400);
        }
        return 1;
    }

    if (n == -VIBE_ENOENT) {
        int lang = detect_lang(path);
        ag_scpy(active_path, path, IDE_PATH_CAP);
        active_lang = lang;
        active_file_idx = add_project_file(path, 1);
        if (lang == LANG_VIBE) {
            doc_load_raw(VIBE_STARTER_TEMPLATE, ag_slen(VIBE_STARTER_TEMPLATE));
        } else if (lang == LANG_C) {
            doc_load_raw(C_STARTER_TEMPLATE, ag_slen(C_STARTER_TEMPLATE));
        } else {
            doc_load_raw("", 0);
        }
        if (!silent_fallback) {
            char msg[96];
            ag_scpy(msg, "New buffer: ", (int)sizeof(msg));
            str_append(msg, (int)sizeof(msg), path);
            set_toast(msg, AG_WARN, 2600);
        }
        return 0;
    }

    if (!silent_fallback) {
        char msg[96];
        ag_scpy(msg, "Cannot open ", (int)sizeof(msg));
        str_append(msg, (int)sizeof(msg), path_basename(path));
        set_toast(msg, AG_DANGER, 2600);
    }
    return -1;
}

static long save_active_file(char *saved_out, int out_cap) {
    char target[IDE_PATH_CAP];
    if (is_under_home_user(active_path)) {
        ag_scpy(target, active_path, IDE_PATH_CAP);
    } else if (active_lang == LANG_C) {
        ag_scpy(target, "/home/user/code.c", IDE_PATH_CAP);
    } else if (active_lang == LANG_TEXT) {
        ag_scpy(target, "/home/user/notes_edit.txt", IDE_PATH_CAP);
    } else {
        ag_scpy(target, "/home/user/code.vibe", IDE_PATH_CAP);
    }

    long rc = vibe_save_file(target, doc, (unsigned)doc_len);
    if (rc == -VIBE_EACCES) {
        ag_scpy(target, "/home/user/code.vibe", IDE_PATH_CAP);
        rc = vibe_save_file(target, doc, (unsigned)doc_len);
    }
    if (rc == -VIBE_EEXIST) {
        char cand[IDE_PATH_CAP];
        for (int v = 2; v <= 99; ++v) {
            make_versioned_path(cand, IDE_PATH_CAP, target, v);
            rc = vibe_save_file(cand, doc, (unsigned)doc_len);
            if (rc >= 0) {
                ag_scpy(target, cand, IDE_PATH_CAP);
                break;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 0) {
        ag_scpy(active_path, target, IDE_PATH_CAP);
        active_lang = detect_lang(target);
        active_file_idx = add_project_file(target, 0);
        doc_dirty = 0;
        if (saved_out) ag_scpy(saved_out, target, out_cap);
        char msg[96];
        ag_scpy(msg, "Saved ", (int)sizeof(msg));
        str_append(msg, (int)sizeof(msg), target);
        str_append(msg, (int)sizeof(msg), " (");
        str_append_int(msg, (int)sizeof(msg), doc_len);
        str_append(msg, (int)sizeof(msg), "B)");
        set_toast(msg, AG_OK, 3200);
    } else {
        char msg[96];
        ag_scpy(msg, "Save failed (err ", (int)sizeof(msg));
        str_append_int(msg, (int)sizeof(msg), -rc);
        str_append_ch(msg, (int)sizeof(msg), ')');
        set_toast(msg, AG_DANGER, 3200);
    }
    return rc;
}

static long export_bmp_interactive(void) {
    char target[IDE_PATH_CAP];
    ag_scpy(target, "/home/user/vibeide.bmp", IDE_PATH_CAP);
    long rc = ag_save_bmp_region(target, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        char cand[IDE_PATH_CAP];
        for (int v = 2; v <= 99; ++v) {
            make_versioned_path(cand, IDE_PATH_CAP, target, v);
            rc = ag_save_bmp_region(cand, 0, 0, AG_W, AG_H);
            if (rc >= 0) {
                ag_scpy(target, cand, IDE_PATH_CAP);
                break;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    if (rc >= 54) {
        char msg[96];
        ag_scpy(msg, "Exported BMP -> ", (int)sizeof(msg));
        str_append(msg, (int)sizeof(msg), target);
        set_toast(msg, AG_ACCENT, 3200);
    } else {
        char msg[96];
        ag_scpy(msg, "BMP export failed (err ", (int)sizeof(msg));
        str_append_int(msg, (int)sizeof(msg), rc < 0 ? -rc : rc);
        str_append_ch(msg, (int)sizeof(msg), ')');
        set_toast(msg, AG_DANGER, 3200);
    }
    return rc;
}

/* =========================================================================
 * UI Rendering (640x360 Studio Workbench)
 * ========================================================================= */

static const IdeSym *find_enclosing_sym(int line1) {
    const IdeSym *best = (const IdeSym *)0;
    for (int i = 0; i < sym_count; ++i) {
        if (syms[i].line <= line1) best = &syms[i];
        else break;
    }
    return best;
}

static void draw_topbar(int clicked, int mx, int my, int *out_action) {
    ag_grad_h(0, 0, AG_W, TOP_H, 0x151c2bu, 0x1e2942u);
    ag_rect(0, TOP_H - 1, AG_W, 1, IDE_DIV);

    /* Dual-tone studio accent bar + logo */
    ag_rect(6, 5, 4, 7, SYN_KEYWORD);
    ag_rect(6, 12, 4, 7, AG_ACCENT);
    ag_text(14, 8, "VibeIDE", AG_TEXT);

    /* Language badge pill */
    const char *ltag = (active_lang == LANG_VIBE) ? "VIBE 0.1" :
                       (active_lang == LANG_C)    ? "C99" : "TEXT";
    unsigned lcol = (active_lang == LANG_VIBE) ? SYN_KEYWORD :
                    (active_lang == LANG_C)    ? SYN_TYPE : AG_MUTED;
    ag_panel(62, 4, 56, 16, ag_blend(AG_WELL, lcol, 35), lcol);
    int ltw = ag_slen(ltag) * 6;
    ag_text(62 + (56 - ltw) / 2, 8, ltag, lcol);

    /* Active path tab pill */
    ag_panel(124, 4, 268, 16, AG_WELL, doc_dirty ? AG_WARN : IDE_DIV);
    if (doc_dirty) {
        ag_fill_circle(131, 12, 2, AG_WARN);
    } else {
        ag_fill_circle(131, 12, 2, diag_count == 0 ? AG_OK : AG_DANGER);
    }
    char path_disp[64];
    ag_scpy(path_disp, active_path, (int)sizeof(path_disp));
    if (doc_dirty) str_append(path_disp, (int)sizeof(path_disp), " *");
    ag_text_clip(138, 8, 250, path_disp, AG_TEXT);

    /* Top Action Buttons: Save, BMP, Lint, Err>/Top, Quit */
    if (ag_button(398, 3, 48, 18, "Save", doc_dirty, AG_OK, clicked, mx, my)) {
        *out_action = 1;
    }
    if (ag_button(450, 3, 42, 18, "BMP", 0, AG_ACCENT, clicked, mx, my)) {
        *out_action = 2;
    }
    if (ag_button(496, 3, 44, 18, "Lint", diag_count > 0,
                  diag_count > 0 ? AG_DANGER : SYN_KEYWORD, clicked, mx, my)) {
        *out_action = 3;
    }
    if (ag_button(544, 3, 42, 18, diag_count > 0 ? "Err>" : "Top", 0,
                  diag_count > 0 ? AG_WARN : AG_ACCENT, clicked, mx, my)) {
        *out_action = 4;
    }
    if (ag_button(590, 3, 44, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        *out_action = 5;
    }
}

static void draw_sidebar(int clicked, int mx, int my, int *out_open_idx,
                         int *out_new_lang, int *out_sym_line) {
    ag_rect(SIDE_X, MAIN_Y, SIDE_W, MAIN_H, IDE_SIDE_BG);
    ag_rect(SIDE_W - 1, MAIN_Y, 1, MAIN_H, IDE_DIV);

    /* Explorer subheader */
    ag_rect(SIDE_X, MAIN_Y, SIDE_W - 1, SUBHDR_H, IDE_HDR_BG);
    ag_rect(SIDE_X, MAIN_Y + SUBHDR_H - 1, SIDE_W - 1, 1, IDE_DIV);
    ag_text(8, MAIN_Y + 5, "EXPLORER", AG_MUTED);
    char cnt[8];
    ag_int_str(cnt, project_count);
    ag_text(SIDE_W - 16, MAIN_Y + 5, cnt, AG_ACCENT);

    /* Project files list (up to 6 visible rows, 18px each: y=42..149) */
    int max_vis_files = 6;
    int start_f = 0;
    if (active_file_idx >= max_vis_files) start_f = active_file_idx - max_vis_files + 1;

    for (int i = 0; i < max_vis_files && start_f + i < project_count; ++i) {
        int fi = start_f + i;
        const ProjectFile *pf = &project_files[fi];
        int ry = CODE_Y + 2 + i * 18;
        int is_act = (fi == active_file_idx);

        if (is_act) {
            ag_rect(1, ry, SIDE_W - 3, 17, IDE_SEL_BG);
            ag_rect(1, ry, 3, 17, pf->lang == LANG_VIBE ? SYN_KEYWORD :
                                  pf->lang == LANG_C ? SYN_TYPE : AG_ACCENT);
        }

        /* Language glyph badge */
        unsigned bcol = (pf->lang == LANG_VIBE) ? SYN_KEYWORD :
                        (pf->lang == LANG_C)    ? SYN_TYPE : AG_MUTED;
        const char *bch = (pf->lang == LANG_VIBE) ? "V" :
                          (pf->lang == LANG_C)    ? "C" : "T";
        ag_panel(7, ry + 2, 13, 13, AG_WELL, bcol);
        ag_text(11, ry + 5, bch, bcol);

        ag_text_clip(24, ry + 5, SIDE_W - 30, pf->label, is_act ? 0xffffffu : AG_TEXT);

        if (clicked && ag_hit(mx, my, 0, ry, SIDE_W - 1, 18)) {
            *out_open_idx = fi;
        }
    }

    /* Templates section (y=152..193) */
    int ty = 152;
    ag_rect(SIDE_X, ty, SIDE_W - 1, 1, IDE_DIV);
    ag_text(8, ty + 4, "TEMPLATES", AG_MUTED);
    if (ag_button(6, ty + 15, 64, 20, "New .vibe", 0, SYN_KEYWORD, clicked, mx, my)) {
        *out_new_lang = LANG_VIBE;
    }
    if (ag_button(74, ty + 15, 64, 20, "New .c", 0, SYN_TYPE, clicked, mx, my)) {
        *out_new_lang = LANG_C;
    }

    /* Outline / Symbols section (y=192..271) */
    int oy = 192;
    ag_rect(SIDE_X, oy, SIDE_W - 1, 15, IDE_HDR_BG);
    ag_rect(SIDE_X, oy, SIDE_W - 1, 1, IDE_DIV);
    ag_rect(SIDE_X, oy + 14, SIDE_W - 1, 1, IDE_DIV);
    ag_text(8, oy + 4, "OUTLINE", AG_MUTED);
    char scnt[8];
    ag_int_str(scnt, sym_count);
    ag_text(SIDE_W - 18, oy + 4, scnt, SYN_TYPE);

    if (sym_count == 0) {
        ag_text(8, oy + 22, "(no symbols)", AG_MUTED);
    } else {
        int max_syms = 5;
        int cur_ln1 = cur_line + 1;
        int cur_si = 0;
        for (int i = 0; i < sym_count; ++i) {
            if (syms[i].line <= cur_ln1) cur_si = i;
            else break;
        }
        int start_s = 0;
        if (cur_si >= max_syms) start_s = cur_si - max_syms + 1;
        if (start_s + max_syms > sym_count) start_s = ag_max(0, sym_count - max_syms);

        for (int row = 0; row < max_syms && start_s + row < sym_count; ++row) {
            int i = start_s + row;
            int sy = oy + 18 + row * 12;
            const IdeSym *s = &syms[i];
            int is_cur = (s->line <= cur_ln1 &&
                          (i + 1 >= sym_count || syms[i + 1].line > cur_ln1));
            if (is_cur) ag_rect(2, sy - 1, SIDE_W - 4, 11, IDE_SEL_BG);
            unsigned dcol = (s->kind == 'f') ? SYN_FUNC :
                            (s->kind == 'e') ? SYN_TYPE : SYN_NUMBER;
            ag_rect(7, sy + 2, 4, 4, dcol);
            ag_text_clip(14, sy + 1, SIDE_W - 44, s->name, is_cur ? 0xffffffu : AG_TEXT);
            char lbuf[10];
            lbuf[0] = 'L';
            ag_int_str(lbuf + 1, s->line);
            int lw = ag_slen(lbuf) * 6;
            ag_text(SIDE_W - 4 - lw, sy + 1, lbuf, AG_MUTED);

            if (clicked && ag_hit(mx, my, 0, sy - 1, SIDE_W - 1, 12)) {
                *out_sym_line = s->line;
            }
        }
    }
}

static void draw_editor(int caret_on, int clicked, int mx, int my, int *out_scroll_act) {
    /* Editor breadcrumb & scroll micro-controls (y=24..39) */
    ag_rect(ED_X, MAIN_Y, ED_W, SUBHDR_H, IDE_HDR_BG);
    ag_rect(ED_X, MAIN_Y + SUBHDR_H - 1, ED_W, 1, IDE_DIV);

    char crumb[72];
    ag_scpy(crumb, path_basename(active_path), (int)sizeof(crumb));
    const IdeSym *enc = find_enclosing_sym(cur_line + 1);
    if (enc) {
        str_append(crumb, (int)sizeof(crumb), " > ");
        if (active_lang == LANG_VIBE && enc->kind == 'f') {
            str_append(crumb, (int)sizeof(crumb), "fn ");
        }
        str_append(crumb, (int)sizeof(crumb), enc->name);
        if (enc->kind == 'f') str_append(crumb, (int)sizeof(crumb), "()");
    }
    if (brace_pos1 >= 0) {
        if (brace_matched && brace_pos2 >= 0) {
            int mln = 0, mcol = 0;
            offset_to_lc(brace_pos2, &mln, &mcol);
            str_append(crumb, (int)sizeof(crumb), "  [match L");
            str_append_int(crumb, (int)sizeof(crumb), mln + 1);
            str_append_ch(crumb, (int)sizeof(crumb), ']');
        } else {
            str_append(crumb, (int)sizeof(crumb), "  [UNMATCHED!]");
        }
    }
    ag_text_clip(ED_X + 6, MAIN_Y + 5, 368, crumb,
                 (brace_pos1 >= 0 && !brace_matched) ? AG_DANGER : AG_TEXT);

    /* Scroll micro-buttons on right of editor subheader */
    if (ag_button(530, MAIN_Y + 1, 20, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        *out_scroll_act = 1;
    }
    if (ag_button(552, MAIN_Y + 1, 20, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        *out_scroll_act = 2;
    }
    if (ag_button(576, MAIN_Y + 1, 28, 14, "PgU", 0, AG_ACCENT, clicked, mx, my)) {
        *out_scroll_act = 3;
    }
    if (ag_button(606, MAIN_Y + 1, 28, 14, "PgD", 0, AG_ACCENT, clicked, mx, my)) {
        *out_scroll_act = 4;
    }

    /* Code viewport backgrounds */
    ag_rect(ED_X, CODE_Y, GUTTER_W, CODE_H, IDE_GUTTER_BG);
    ag_rect(ED_X + GUTTER_W, CODE_Y, 1, CODE_H, IDE_DIV);
    ag_rect(TEXT_X, CODE_Y, TEXT_W, CODE_H, IDE_ED_BG);

    static unsigned char tok_kinds[IDE_LINE_COLOR_MAX];

    for (int vi = 0; vi < VIS_LINES; ++vi) {
        int ln = scroll_y + vi;
        int ry = CODE_Y + 4 + vi * ROW_H;
        if (ln >= line_count) break;

        int is_active = (ln == cur_line);
        int has_err = (ln < IDE_MAX_LINES) ? line_has_err[ln] : 0;

        /* Row highlight band */
        if (has_err) {
            ag_rect(ED_X, ry - 1, GUTTER_W, ROW_H, ag_blend(IDE_GUTTER_BG, AG_DANGER, 45));
            ag_rect(TEXT_X, ry - 1, TEXT_W, ROW_H,
                    is_active ? ag_blend(IDE_ACTIVE_LINE, AG_DANGER, 40) : IDE_ERR_LINE);
            ag_rect(ED_X, ry - 1, 2, ROW_H, AG_DANGER);
        } else if (is_active) {
            ag_rect(ED_X, ry - 1, GUTTER_W, ROW_H, 0x162036u);
            ag_rect(TEXT_X, ry - 1, TEXT_W, ROW_H, IDE_ACTIVE_LINE);
            ag_rect(ED_X, ry - 1, 2, ROW_H, AG_ACCENT);
        }

        /* Line number (right-aligned in gutter) */
        char lnum[12];
        ag_int_str(lnum, ln + 1);
        int lnw = ag_slen(lnum) * 6;
        unsigned gcol = has_err ? AG_DANGER : (is_active ? AG_ACCENT : 0x52637eu);
        ag_text(ED_X + GUTTER_W - 4 - lnw, ry + 1, lnum, gcol);

        /* Syntax-color line characters */
        int st = line_starts[ln];
        int llen = get_line_len(ln);
        int blk = (ln < IDE_MAX_LINES) ? (int)line_blk_start[ln] : 0;
        lex_line(doc + st, llen, active_lang, blk, tok_kinds, IDE_LINE_COLOR_MAX);

        int vcol = 0;
        for (int ci = 0; ci < llen; ++ci) {
            char ch = doc[st + ci];
            int abs_off = st + ci;
            if (ch == '\t') {
                int step = IDE_TAB_W - (vcol % IDE_TAB_W);
                vcol += step;
                continue;
            }
            if (vcol >= scroll_x && vcol < scroll_x + VIS_COLS) {
                int px = TEXT_X + 3 + (vcol - scroll_x) * 6;
                int is_bm = (abs_off == brace_pos1 || abs_off == brace_pos2);
                unsigned col = (ci < IDE_LINE_COLOR_MAX)
                               ? token_color(tok_kinds[ci])
                               : SYN_DEFAULT;
                if (is_bm) {
                    unsigned bbg = brace_matched ? SYN_MATCH_BG : SYN_UNMATCH_BG;
                    unsigned bbd = brace_matched ? SYN_MATCH_BD : AG_DANGER;
                    ag_rect(px - 1, ry, 7, 9, bbg);
                    ag_frame(px - 1, ry, 7, 9, bbd);
                    col = 0xffffffu;
                }
                ag_char(px, ry + 1, ch, col, 1);
            }
            ++vcol;
        }

        /* Subtle right overflow indicator if line extends past viewport */
        if (vcol > scroll_x + VIS_COLS) {
            ag_rect(TEXT_X + TEXT_W - 4, ry, 3, 8, ag_blend(IDE_ED_BG, AG_ACCENT, 130));
        }

        /* Active cursor caret */
        if (is_active && caret_on) {
            int cvc = col_to_vcol(cur_line, cur_col);
            if (cvc >= scroll_x && cvc <= scroll_x + VIS_COLS) {
                int cx = TEXT_X + 2 + (cvc - scroll_x) * 6;
                if (cx < TEXT_X + 1) cx = TEXT_X + 1;
                if (cx > TEXT_X + TEXT_W - 2) cx = TEXT_X + TEXT_W - 2;
                ag_rect(cx, ry - 1, 2, 10, 0x38bdf8u);
                ag_rect(cx, ry - 1, 1, 10, 0xffffffu);
            }
        }
    }

    /* Vertical scrollbar with error minimap ticks */
    ag_rect(SB_X, CODE_Y, SB_W, CODE_H, AG_WELL);
    ag_rect(SB_X, CODE_Y, 1, CODE_H, IDE_DIV);

    int track_y = CODE_Y + 2;
    int track_h = CODE_H - 4;
    int thumb_h = track_h;
    int thumb_y = track_y;
    if (line_count > VIS_LINES) {
        thumb_h = ag_max(16, (track_h * VIS_LINES) / line_count);
        int max_sy = line_count - VIS_LINES;
        thumb_y = track_y + ((track_h - thumb_h) * scroll_y) / ag_max(1, max_sy);
    }
    ag_panel(SB_X + 2, thumb_y, SB_W - 4, thumb_h, 0x2a3954u, 0x455c82u);

    /* Error tick marks on scrollbar */
    for (int d = 0; d < diag_count; ++d) {
        int dy = track_y + ((diags[d].line - 1) * (track_h - 3)) / ag_max(1, line_count - 1);
        ag_rect(SB_X + 2, dy, SB_W - 4, 2, AG_DANGER);
    }
}

static void draw_diagnostics_panel(int clicked, int mx, int my, int *out_jump_diag) {
    ag_rect(0, DIAG_Y, AG_W, DIAG_H, IDE_DIAG_BG);
    ag_rect(0, DIAG_Y, AG_W, 1, IDE_DIV_HI);

    /* Diagnostics Header Bar (y=273..287) */
    ag_rect(0, DIAG_Y + 1, AG_W, DIAG_HDR_H - 1, IDE_HDR_BG);
    ag_rect(0, DIAG_BODY_Y, AG_W, 1, IDE_DIV);

    if (diag_count == 0) {
        ag_fill_circle(10, DIAG_Y + 8, 3, AG_OK);
        if (active_lang == LANG_TEXT) {
            ag_text(18, DIAG_Y + 5, "[OK] 0 syntax issues (text)", AG_OK);
        } else {
            ag_text(18, DIAG_Y + 5, "[OK] 0 syntax issues", AG_OK);
        }
    } else {
        ag_fill_circle(10, DIAG_Y + 8, 3, AG_DANGER);
        char ebuf[40];
        ag_scpy(ebuf, "[ERR] ", (int)sizeof(ebuf));
        str_append_int(ebuf, (int)sizeof(ebuf), diag_count);
        str_append(ebuf, (int)sizeof(ebuf), diag_count == 1 ? " syntax issue" : " syntax issues");
        ag_text(18, DIAG_Y + 5, ebuf, AG_DANGER);
    }

    /* Quick-build terminal command right in the header bar */
    char cmd_pri[96], cmd_sec[96];
    build_terminal_cmd(active_path, active_lang, cmd_pri, (int)sizeof(cmd_pri),
                       cmd_sec, (int)sizeof(cmd_sec));
    ag_text(218, DIAG_Y + 5, "CMD:", AG_MUTED);
    ag_panel(244, DIAG_Y + 2, 390, 13, AG_WELL, IDE_DIV);
    ag_text_clip(249, DIAG_Y + 5, 380, cmd_pri, SYN_NUMBER);

    /* Left body: Diagnostics rows (x=0..429, y=289..341) */
    if (diag_count == 0) {
        ag_text_clip(10, DIAG_BODY_Y + 5, DIAG_SPLIT_X - 16,
                     "[OK] 0 syntax issues  |  () {} [] balanced, strings & ';' clean",
                     AG_OK);
        char tinfo[84];
        ag_scpy(tinfo, "Lex: ", (int)sizeof(tinfo));
        str_append_int(tinfo, (int)sizeof(tinfo), stat_kw);
        str_append(tinfo, (int)sizeof(tinfo), " keywords, ");
        str_append_int(tinfo, (int)sizeof(tinfo), stat_ty);
        str_append(tinfo, (int)sizeof(tinfo), " types, ");
        str_append_int(tinfo, (int)sizeof(tinfo), sym_count);
        str_append(tinfo, (int)sizeof(tinfo), " symbols, ");
        str_append_int(tinfo, (int)sizeof(tinfo), line_count);
        str_append(tinfo, (int)sizeof(tinfo), " lines");
        ag_text_clip(10, DIAG_BODY_Y + 18, DIAG_SPLIT_X - 16, tinfo, AG_TEXT);
        ag_text_clip(10, DIAG_BODY_Y + 31, DIAG_SPLIT_X - 16,
                     "Nav: Click code | Ctrl+P/N Up/Dn | Ctrl+L/F Lt/Rt | Ctrl+A/E Home/End",
                     AG_MUTED);
        ag_text_clip(10, DIAG_BODY_Y + 43, DIAG_SPLIT_X - 16,
                     "Edit: Enter auto-indent | Tab 4sp | Ctrl+Z Undo | Ctrl+S Save | Ctrl+B BMP",
                     AG_MUTED);
    } else {
        int show_n = diag_count < 4 ? diag_count : 4;
        for (int i = 0; i < show_n; ++i) {
            int dy = DIAG_BODY_Y + 4 + i * 12;
            const IdeDiag *d = &diags[i];
            if (i == diag_cursor % diag_count) {
                ag_rect(2, dy - 1, DIAG_SPLIT_X - 5, 11, 0x221622u);
            }
            ag_panel(6, dy - 1, 22, 10, 0x45141eu, AG_DANGER);
            ag_text(8, dy + 1, "ERR", AG_DANGER);

            char loc[18];
            loc[0] = 'L';
            ag_int_str(loc + 1, d->line);
            str_append_ch(loc, (int)sizeof(loc), ':');
            str_append_int(loc, (int)sizeof(loc), d->col);
            ag_text(32, dy + 1, loc, SYN_NUMBER);
            ag_text_clip(78, dy + 1, DIAG_SPLIT_X - 82, d->msg, AG_TEXT);

            if (clicked && ag_hit(mx, my, 0, dy - 1, DIAG_SPLIT_X - 2, 12)) {
                *out_jump_diag = i;
            }
        }
    }

    /* Right body: Quick-Build & Run Card (x=430..639) */
    ag_rect(DIAG_SPLIT_X, DIAG_BODY_Y + 1, AG_W - DIAG_SPLIT_X,
            DIAG_H - DIAG_HDR_H - 1, IDE_BUILD_BG);
    ag_rect(DIAG_SPLIT_X, DIAG_BODY_Y + 1, 1, DIAG_H - DIAG_HDR_H - 1, IDE_DIV);

    ag_text(DIAG_SPLIT_X + 8, DIAG_BODY_Y + 5, "TERMINAL QUICK-BUILD",
            active_lang == LANG_VIBE ? SYN_KEYWORD : SYN_TYPE);
    ag_text_clip(DIAG_SPLIT_X + 8, DIAG_BODY_Y + 18, AG_W - DIAG_SPLIT_X - 12,
                 cmd_pri, AG_TEXT);
    ag_text_clip(DIAG_SPLIT_X + 8, DIAG_BODY_Y + 30, AG_W - DIAG_SPLIT_X - 12,
                 cmd_sec, AG_MUTED);

    char save_hint[64];
    ag_scpy(save_hint, "Save: ", (int)sizeof(save_hint));
    if (is_under_home_user(active_path)) {
        str_append(save_hint, (int)sizeof(save_hint), active_path);
    } else if (active_lang == LANG_C) {
        str_append(save_hint, (int)sizeof(save_hint), "/home/user/code.c");
    } else {
        str_append(save_hint, (int)sizeof(save_hint), "/home/user/code.vibe");
    }
    ag_text_clip(DIAG_SPLIT_X + 8, DIAG_BODY_Y + 42, AG_W - DIAG_SPLIT_X - 12,
                 save_hint, AG_OK);
}

static void draw_statusbar(void) {
    ag_rect(0, STATUS_Y, AG_W, 18, 0x0b0f18u);
    ag_rect(0, STATUS_Y, AG_W, 1, IDE_DIV);

    long now = vibe_clock_ms();
    int show_toast = (toast_msg[0] && now >= 0 && (unsigned long)now < toast_until);
    if (show_toast) {
        ag_rect(6, STATUS_Y + 4, 4, 10, toast_col);
        ag_text_clip(14, STATUS_Y + 6, 372, toast_msg, toast_col);
    } else {
        ag_text_clip(8, STATUS_Y + 6, 378,
                     "Ctrl+S Save | Ctrl+B BMP | Ctrl+G NextErr | Ctrl+O File | Esc Quit",
                     AG_MUTED);
    }

    /* Live Ln/Col/Lines/Bytes telemetry */
    char tel[64];
    ag_scpy(tel, "Ln ", (int)sizeof(tel));
    str_append_int(tel, (int)sizeof(tel), cur_line + 1);
    str_append(tel, (int)sizeof(tel), " Col ");
    str_append_int(tel, (int)sizeof(tel), cur_col + 1);
    str_append(tel, (int)sizeof(tel), " | ");
    str_append_int(tel, (int)sizeof(tel), line_count);
    str_append(tel, (int)sizeof(tel), "L ");
    str_append_int(tel, (int)sizeof(tel), doc_len);
    str_append_ch(tel, (int)sizeof(tel), 'B');

    int tw = ag_slen(tel) * 6;
    ag_text(AG_W - tw - 8, STATUS_Y + 6, tel, AG_TEXT);
}

static void render_workbench(int caret_on, int clicked, int mx, int my,
                             int *top_act, int *open_idx, int *new_lang,
                             int *sym_line, int *scroll_act, int *jump_diag) {
    *top_act = 0;
    *open_idx = -1;
    *new_lang = -1;
    *sym_line = -1;
    *scroll_act = 0;
    *jump_diag = -1;

    ag_clear(IDE_BG);
    draw_topbar(clicked, mx, my, top_act);
    draw_sidebar(clicked, mx, my, open_idx, new_lang, sym_line);
    draw_editor(caret_on, clicked, mx, my, scroll_act);
    draw_diagnostics_panel(clicked, mx, my, jump_diag);
    draw_statusbar();
}

/* =========================================================================
 * Input Dispatch (Mouse & Keyboard)
 * ========================================================================= */

static void trigger_next_diag(void) {
    if (diag_count <= 0) {
        jump_to_line_col(1, 1);
        set_toast("[OK] 0 syntax issues - jumped to line 1", AG_OK, 2200);
        return;
    }
    int idx = diag_cursor % diag_count;
    diag_cursor = (idx + 1) % diag_count;
    jump_to_line_col(diags[idx].line, diags[idx].col);
    char msg[96];
    ag_scpy(msg, "L", (int)sizeof(msg));
    str_append_int(msg, (int)sizeof(msg), diags[idx].line);
    str_append(msg, (int)sizeof(msg), ": ");
    str_append(msg, (int)sizeof(msg), diags[idx].msg);
    set_toast(msg, AG_DANGER, 2600);
}

static void trigger_bmp_export(void) {
    /* Render a fresh clean frame before capturing ag_fb to BMP */
    int a, b, c, d, e, f;
    render_workbench(1, 0, 0, 0, &a, &b, &c, &d, &e, &f);
    export_bmp_interactive();
}

static int handle_click(int mx, int my) {
    int top_act = 0, open_idx = -1, new_lang = -1;
    int sym_line = -1, scroll_act = 0, jump_diag = -1;

    render_workbench(1, 1, mx, my, &top_act, &open_idx, &new_lang,
                     &sym_line, &scroll_act, &jump_diag);

    if (top_act == 5) return -1; /* Quit */
    if (top_act == 1) {
        save_active_file((char *)0, 0);
        return 1;
    }
    if (top_act == 2) {
        trigger_bmp_export();
        return 1;
    }
    if (top_act == 3) {
        run_linter();
        if (diag_count == 0) {
            set_toast("Lint: [OK] 0 syntax issues", AG_OK, 2400);
        } else {
            diag_cursor = 0;
            trigger_next_diag();
        }
        return 1;
    }
    if (top_act == 4) {
        trigger_next_diag();
        return 1;
    }

    if (open_idx >= 0 && open_idx < project_count) {
        open_project_path(project_files[open_idx].path, 0);
        return 1;
    }
    if (new_lang >= 0) {
        load_template(new_lang);
        return 1;
    }
    if (sym_line > 0) {
        jump_to_line_col(sym_line, 1);
        return 1;
    }
    if (jump_diag >= 0 && jump_diag < diag_count) {
        diag_cursor = (jump_diag + 1) % diag_count;
        jump_to_line_col(diags[jump_diag].line, diags[jump_diag].col);
        return 1;
    }

    int max_sy = ag_max(0, line_count - VIS_LINES);
    if (scroll_act == 1) {
        scroll_y = ag_max(0, scroll_y - 5);
        return 1;
    }
    if (scroll_act == 2) {
        scroll_y = ag_min(max_sy, scroll_y + 5);
        return 1;
    }
    if (scroll_act == 3) {
        scroll_y = ag_max(0, scroll_y - 18);
        return 1;
    }
    if (scroll_act == 4) {
        scroll_y = ag_min(max_sy, scroll_y + 18);
        return 1;
    }

    /* Vertical scrollbar click */
    if (ag_hit(mx, my, SB_X, CODE_Y, SB_W, CODE_H)) {
        int rel = ag_clamp(my - (CODE_Y + 2), 0, ag_max(1, CODE_H - 5));
        scroll_y = (rel * max_sy) / ag_max(1, CODE_H - 5);
        return 1;
    }

    /* Code viewport or gutter click -> place cursor accurately */
    if (ag_hit(mx, my, ED_X, CODE_Y, GUTTER_W + 1 + TEXT_W, CODE_H)) {
        int vi = (my - (CODE_Y + 4)) / ROW_H;
        vi = ag_clamp(vi, 0, VIS_LINES - 1);
        int ln = ag_clamp(scroll_y + vi, 0, ag_max(0, line_count - 1));
        int vcol = scroll_x;
        if (mx >= TEXT_X + 3) {
            vcol = scroll_x + (mx - (TEXT_X + 3) + 3) / 6;
        }
        if (vcol < 0) vcol = 0;
        int col = vcol_to_col(ln, vcol);
        cursor = lc_to_offset(ln, col);
        offset_to_lc(cursor, &cur_line, &cur_col);
        desired_vcol = col_to_vcol(cur_line, cur_col);
        update_brace_match();
        return 1;
    }

    return 0;
}

static int handle_key(int k) {
    if (k == 27 || k == 3) return -1; /* Esc or Ctrl+C -> Quit */

    if (k == '\n' || k == '\r') {
        edit_insert_enter();
        return 1;
    }
    if (k == '\b' || k == 127) {
        if (cursor > 0) doc_delete_range(cursor - 1, 1);
        return 1;
    }
    if (k == '\t') {
        doc_insert_str(cursor, "    ", 4);
        return 1;
    }
    if (k >= 32 && k <= 126) {
        char ch = (char)k;
        doc_insert_str(cursor, &ch, 1);
        return 1;
    }

    /* Ctrl shortcuts & extended arrow keys */
    switch (k) {
    case 1: /* Ctrl+A: smart Home */
    case IDE_KEY_HOME: {
        int ls = line_starts[cur_line];
        int llen = get_line_len(cur_line);
        int ind = 0;
        while (ind < llen && (doc[ls + ind] == ' ' || doc[ls + ind] == '\t')) ++ind;
        cursor = (cursor == ls + ind) ? ls : (ls + ind);
        offset_to_lc(cursor, &cur_line, &cur_col);
        desired_vcol = col_to_vcol(cur_line, cur_col);
        update_brace_match();
        ensure_cursor_visible();
        return 1;
    }
    case 2: /* Ctrl+B: Export BMP */
        trigger_bmp_export();
        return 1;
    case 4: /* Ctrl+D: Delete forward */
    case IDE_KEY_DELETE:
        if (cursor < doc_len) doc_delete_range(cursor, 1);
        return 1;
    case 5: /* Ctrl+E: End of line */
    case IDE_KEY_END:
        cursor = lc_to_offset(cur_line, get_line_len(cur_line));
        offset_to_lc(cursor, &cur_line, &cur_col);
        desired_vcol = col_to_vcol(cur_line, cur_col);
        update_brace_match();
        ensure_cursor_visible();
        return 1;
    case 6: /* Ctrl+F: Right */
    case IDE_KEY_RIGHT:
        if (cursor < doc_len) ++cursor;
        offset_to_lc(cursor, &cur_line, &cur_col);
        desired_vcol = col_to_vcol(cur_line, cur_col);
        update_brace_match();
        ensure_cursor_visible();
        return 1;
    case 7: /* Ctrl+G: Jump to next diagnostic */
        trigger_next_diag();
        return 1;
    case 11: { /* Ctrl+K: Kill to end of line */
        int le = line_starts[cur_line] + get_line_len(cur_line);
        if (le > cursor) doc_delete_range(cursor, le - cursor);
        else if (cursor < doc_len && doc[cursor] == '\n') doc_delete_range(cursor, 1);
        return 1;
    }
    case 12: /* Ctrl+L: Left */
    case IDE_KEY_LEFT:
        if (cursor > 0) --cursor;
        offset_to_lc(cursor, &cur_line, &cur_col);
        desired_vcol = col_to_vcol(cur_line, cur_col);
        update_brace_match();
        ensure_cursor_visible();
        return 1;
    case 14: /* Ctrl+N: Down */
    case IDE_KEY_DOWN:
        move_cursor_vertical(1);
        return 1;
    case 15: /* Ctrl+O: Switch next Explorer file */
        if (project_count > 0) {
            int next_idx = (active_file_idx + 1) % project_count;
            open_project_path(project_files[next_idx].path, 0);
        }
        return 1;
    case 16: /* Ctrl+P: Up */
    case IDE_KEY_UP:
        move_cursor_vertical(-1);
        return 1;
    case 18: /* Ctrl+R: Re-lint */
        run_linter();
        if (diag_count == 0) set_toast("Lint: [OK] 0 syntax issues", AG_OK, 2000);
        else trigger_next_diag();
        return 1;
    case 19: /* Ctrl+S: Save */
        save_active_file((char *)0, 0);
        return 1;
    case 21: /* Ctrl+U: Page Up */
    case IDE_KEY_PGUP:
        move_cursor_vertical(-16);
        return 1;
    case 22: /* Ctrl+V: Page Down */
    case IDE_KEY_PGDOWN:
        move_cursor_vertical(16);
        return 1;
    case 26: /* Ctrl+Z: Undo */
        perform_undo();
        return 1;
    default:
        return 0;
    }
}

/* =========================================================================
 * CLI: --help and --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print(
        "VibeIDE - Native Syntax-Highlighted Code Workbench (640x360)\n"
        "Usage:\n"
        "  run vibeide                  Launch workbench (opens /share/orbit.vibe)\n"
        "  run vibeide <path>           Open Vibe 0.1, C, or text file\n"
        "  run vibeide --self-test      Verify linter, templates, BMP & VibeFS I/O\n"
        "  run vibeide --help           Show this help message\n"
        "Features:\n"
        "  Explorer sidebar (/share/orbit.vibe, ui_demo.vibe, palette.c, notes.txt)\n"
        "  New .vibe / New .c templates, live Outline, lexical syntax colors,\n"
        "  matching ()/{}/[] highlight, live diagnostics & Terminal build command.\n"
        "Shortcuts:\n"
        "  Click code: place cursor    Enter: auto-indent    Tab: 4 spaces\n"
        "  Ctrl+P/N Up/Dn  Ctrl+L/F Lt/Rt  Ctrl+A/E Home/End  Ctrl+U/V PgU/PgD\n"
        "  Ctrl+S Save  Ctrl+B Export BMP  Ctrl+G NextErr  Ctrl+Z Undo  Esc Quit\n"
    );
}

static int alloc_headless_buffers(void) {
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

static unsigned fb_checksum(void) {
    unsigned h = 2166136261u;
    for (int i = 0; i < AG_W * AG_H; i += 17) {
        h ^= ag_fb[i];
        h *= 16777619u;
    }
    return h;
}

static int run_self_test(void) {
    if (alloc_headless_buffers() < 0) {
        vibe_print("vibeide: FAIL (alloc)\n");
        return 1;
    }

    init_project_explorer((const char *)0);

    /* 1. Verify built-in Vibe 0.1 template lints cleanly with symbols & brace match */
    load_template(LANG_VIBE);
    if (active_lang != LANG_VIBE || diag_count != 0 || sym_count < 3) {
        vibe_print("vibeide: FAIL (vibe template lint/outline)\n");
        return 1;
    }

    /* Verify matching brace detection on first '{' and '(' */
    int first_brace = -1;
    for (int i = 0; i < doc_len; ++i) {
        if (doc[i] == '{') { first_brace = i; break; }
    }
    if (first_brace < 0) {
        vibe_print("vibeide: FAIL (no brace in vibe template)\n");
        return 1;
    }
    int p1 = -1, p2 = -1, ok = 0;
    find_matching_brace(first_brace, &p1, &p2, &ok);
    if (!ok || p1 != first_brace || p2 <= p1 || doc[p2] != '}') {
        vibe_print("vibeide: FAIL (brace matcher)\n");
        return 1;
    }

    /* 2. Verify built-in C template lints cleanly */
    load_template(LANG_C);
    if (active_lang != LANG_C || diag_count != 0 || sym_count < 3) {
        vibe_print("vibeide: FAIL (c template lint/outline)\n");
        return 1;
    }

    /* 3. Verify unmatched brace, mismatch, unterminated string & missing ';' detection */
    static const char broken_brace[] =
        "fn broken(x: i32) -> i32 {\n"
        "    if x > 0 {\n"
        "        return x;\n"
        "}\n";
    ag_scpy(active_path, "/home/user/bad1.vibe", IDE_PATH_CAP);
    active_lang = LANG_VIBE;
    doc_load_raw(broken_brace, ag_slen(broken_brace));
    if (diag_count < 1 || diags[0].line != 1) {
        vibe_print("vibeide: FAIL (unmatched brace detection)\n");
        return 1;
    }

    static const char broken_mix[] =
        "fn bad() {\n"
        "    let v = (1 + 2];\n"
        "    text(0, 0, \"unterminated, 0xffffff);\n"
        "}\n";
    doc_load_raw(broken_mix, ag_slen(broken_mix));
    if (diag_count < 2) {
        vibe_print("vibeide: FAIL (mismatch/string detection)\n");
        return 1;
    }

    static const char broken_semi[] =
        "fn bad_semi() {\n"
        "    let x = 42\n"
        "    show();\n"
        "}\n";
    doc_load_raw(broken_semi, ag_slen(broken_semi));
    if (diag_count < 1 || diags[0].line != 2) {
        vibe_print("vibeide: FAIL (missing semicolon detection)\n");
        return 1;
    }

    static const char broken_c[] =
        "int f(void) {\n"
        "    int a = 7\n"
        "    return a;\n";
    ag_scpy(active_path, "/home/user/bad.c", IDE_PATH_CAP);
    active_lang = LANG_C;
    doc_load_raw(broken_c, ag_slen(broken_c));
    if (diag_count < 2) {
        vibe_print("vibeide: FAIL (c linter detection)\n");
        return 1;
    }

    /* 4. Verify interactive editing operations & undo */
    load_template(LANG_VIBE);
    int orig_len = doc_len;
    int orig_lines = line_count;
    cursor = doc_len;
    offset_to_lc(cursor, &cur_line, &cur_col);
    doc_insert_str(cursor, "\n// edited\n", 11);
    if (doc_len != orig_len + 11 || line_count != orig_lines + 2 || diag_count != 0) {
        vibe_print("vibeide: FAIL (edit insert)\n");
        return 1;
    }
    perform_undo();
    if (doc_len != orig_len || line_count != orig_lines) {
        vibe_print("vibeide: FAIL (undo)\n");
        return 1;
    }

    /* 5. Position cursor on first '{' and render full 640x360 workbench */
    toast_msg[0] = 0;
    doc_dirty = 0;
    cursor = first_brace;
    offset_to_lc(cursor, &cur_line, &cur_col);
    update_brace_match();
    int a, b, c, d, e, f;
    render_workbench(1, 0, 0, 0, &a, &b, &c, &d, &e, &f);
    unsigned csum = fb_checksum();
    if (csum == 0u) {
        vibe_print("vibeide: FAIL (render checksum)\n");
        return 1;
    }

    /* 6. Save /home/user/vibeide-test.vibe and verify readback */
    const char *vibe_test_path = "/home/user/vibeide-test.vibe";
    long vrc = vibe_save_file(vibe_test_path, doc, (unsigned)doc_len);
    if (vrc == -VIBE_EEXIST) {
        long rd = read_vibefs_file(vibe_test_path, io_buf, IDE_BUF_MAX);
        if (rd <= 0) {
            vibe_print("vibeide: FAIL (existing test vibe unreadable)\n");
            return 1;
        }
    } else if (vrc != (long)doc_len) {
        vibe_print("vibeide: FAIL (save vibeide-test.vibe)\n");
        return 1;
    } else {
        long rd = read_vibefs_file(vibe_test_path, io_buf, IDE_BUF_MAX);
        if (rd != (long)doc_len || vu_memcmp(io_buf, doc, (unsigned long)doc_len) != 0) {
            vibe_print("vibeide: FAIL (readback vibeide-test.vibe)\n");
            return 1;
        }
    }

    /* 7. Save /home/user/vibeide-test.bmp and verify valid 24-bit BMP header */
    const char *bmp_test_path = "/home/user/vibeide-test.bmp";
    long brc = ag_save_bmp_region(bmp_test_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_test_path, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibeide: FAIL (existing test bmp invalid)\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibeide: FAIL (save vibeide-test.bmp)\n");
        return 1;
    } else {
        long rd = vibe_read_file(bmp_test_path, ag_io_scratch, 65536u);
        if (rd != brc || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibeide: FAIL (readback vibeide-test.bmp)\n");
            return 1;
        }
    }

    vibe_print("vibeide: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Workbench Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    (void)ag_sin_q;

    const char *cli_file = (const char *)0;
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibeide: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
        if (!cli_file) cli_file = argv[i];
    }

    init_project_explorer(cli_file);

    if (cli_file) {
        open_project_path(cli_file, 0);
    } else {
        /* Default launch: open /share/orbit.vibe, else fall back to Vibe starter */
        if (open_project_path("/share/orbit.vibe", 1) <= 0) {
            load_template(LANG_VIBE);
        }
    }

    if (ag_init() < 0) {
        vibe_print("vibeide: canvas unavailable\n");
        return 1;
    }

    int running = 1;
    int dirty = 1;
    int last_caret = 1;
    int had_toast = 0;

    while (running) {
        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            int act = handle_key((int)k);
            if (act < 0) { running = 0; break; }
            if (act > 0) dirty = 1;
        }
        if (!running) break;

        /* Drain pending mouse clicks */
        for (;;) {
            long cl = vibe_click();
            if (cl < 0) { running = 0; break; }
            if (cl == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            int act = handle_click(mx, my);
            if (act < 0) { running = 0; break; }
            if (act > 0) dirty = 1;
        }
        if (!running) break;

        /* Caret blink & toast expiration */
        long now = vibe_clock_ms();
        int caret_on = (now < 0) ? 1 : (((unsigned long)now / 500ul) % 2ul == 0ul);
        if (caret_on != last_caret) {
            last_caret = caret_on;
            dirty = 1;
        }
        int toast_active = (toast_msg[0] && now >= 0 && (unsigned long)now < toast_until);
        if (had_toast && !toast_active) dirty = 1;
        had_toast = toast_active;

        if (dirty) {
            int a, b, c, d, e, f;
            render_workbench(caret_on, 0, 0, 0, &a, &b, &c, &d, &e, &f);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(16);
    }

    return 0;
}
