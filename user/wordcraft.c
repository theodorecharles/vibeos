/* WordCraft — Native Rich Markdown Word Processor & Paginated Document Viewer
 * for VibeOS x86-64 ELF64 (640x360 software framebuffer via art_gfx.h).
 * Freestanding C99, zero host libc. */

#include "vibe_util.h"
#include "art_gfx.h"

/* -------------------------------------------------------------------------
 * Constants & Limits
 * ------------------------------------------------------------------------- */
#define WC_DOC_MAX          60000
#define WC_MAX_ED_ROWS      2048
#define WC_MAX_LAYOUT_ROWS  1024
#define WC_ROW_CAP          84
#define WC_LINE_PARSE_MAX   512
#define WC_PATH_CAP         256
#define WC_FS_NAME_MAX      27

/* View modes */
#define MODE_EDIT   0
#define MODE_SPLIT  1
#define MODE_VIEW   2

/* Layout row kinds */
#define ROW_BLANK    0
#define ROW_H1       1
#define ROW_H2       2
#define ROW_H3       3
#define ROW_PARA     4
#define ROW_BULLET   5
#define ROW_ORDERED  6
#define ROW_QUOTE    7
#define ROW_CODE     8
#define ROW_RULE     9

/* Layout row flags */
#define RF_FIRST     0x01u
#define RF_LAST      0x02u
#define RF_BOX_TOP   0x04u
#define RF_BOX_BOT   0x08u

/* Inline character styles */
#define STY_BOLD     0x01u
#define STY_CODE     0x02u

/* Crisp Paper & Editorial Typography Palette */
#define PAPER_BG        0xfefeffu
#define PAPER_BORDER    0xcbd5e1u
#define PAPER_SHADOW1   0x0a0f1au
#define PAPER_SHADOW2   0x0d1423u
#define PAPER_RULE_LT   0xe2e8f0u
#define PAPER_RULE_MD   0xcbd5e1u
#define INK_H1          0x0369a1u
#define INK_H1_RULE     0x0284c7u
#define INK_H1_RULE_LT  0xbae6fdu
#define INK_H2          0x1d4ed8u
#define INK_H2_BAR      0x0284c7u
#define INK_H3          0x334155u
#define INK_BODY        0x1e293bu
#define INK_BOLD        0x0f172au
#define INK_HDR         0x64748bu
#define INK_FTR         0x475569u
#define INK_MUTED       0x94a3b8u
#define QUOTE_BG        0xf0f7ffu
#define QUOTE_BORDER    0xdbeafeu
#define QUOTE_BAR       0x0284c7u
#define QUOTE_INK       0x1e3a5fu
#define CODE_BG         0xe8eef6u
#define CODE_BORDER     0xcbd5e1u
#define CODE_INK        0x9f1239u
#define CODEBLK_BG      0xf1f5f9u
#define CODEBLK_BAR     0x6366f1u
#define CODEBLK_INK     0x0f172au

/* Dark Editor Syntax Highlight Palette */
#define ED_GUTTER_BG    0x0e131eu
#define ED_GUTTER_DIV   0x202a3eu
#define ED_ACTIVE_BG    0x141d2fu
#define ED_H1_FG        0x38bdf8u
#define ED_H2_FG        0xa78bfau
#define ED_H3_FG        0xc4b5fdu
#define ED_QUOTE_FG     0x67e8f9u
#define ED_BULLET_FG    0x4ade80u
#define ED_RULE_FG      0x818cf8u
#define ED_CODE_FG      0xfbbf24u
#define ED_CODE_BG      0x1c2538u
#define ED_BOLD_FG      0xf8fafcu
#define ED_FENCE_FG     0x94a3b8u

/* Editor layout geometry constants */
#define TOPBAR_H        24
#define TOOLBAR_Y       24
#define TOOLBAR_H       24
#define WORK_Y          48
#define STATUS_H        18
#define WORK_H          (AG_H - WORK_Y - STATUS_H) /* 294 */
#define SUBHDR_H        18
#define ED_ROW_H        11

/* -------------------------------------------------------------------------
 * Data Structures
 * ------------------------------------------------------------------------- */
typedef struct {
    int start;
    int len;
    int line_no;
    int is_cont;
} EdRow;

typedef struct {
    unsigned char kind;
    unsigned char flags;
    unsigned char indent;
    unsigned char height;
    unsigned char page;
    unsigned char len;
    short y_on_page;
    char prefix[8];
    char text[WC_ROW_CAP];
    unsigned char style[WC_ROW_CAP];
} LayoutRow;

typedef struct {
    char ch;
    unsigned char style;
} StyledChar;

typedef struct {
    int words;
    int lines;
    int chars;
    int h1;
    int h2;
    int h3;
    int headings;
    int pages;
} DocStats;

typedef struct {
    int x, y, w, h;
} Rect;

/* -------------------------------------------------------------------------
 * Application State (BSS)
 * ------------------------------------------------------------------------- */
static char doc[WC_DOC_MAX + 1];
static char io_buf[WC_DOC_MAX + 1];
static int doc_len = 0;
static int cursor = 0;
static int doc_dirty = 0;

static char cur_path[WC_PATH_CAP];
static char cli_path[WC_PATH_CAP];
static char doc_title[64];

static int view_mode = MODE_SPLIT;
static int ed_scroll = 0;
static int cur_page = 0;
static int open_menu_open = 0;

static char status_msg[40];
static unsigned long status_until = 0;

static EdRow ed_rows[WC_MAX_ED_ROWS];
static int ed_row_count = 0;
static int ed_built_cols = 0;
static int ed_dirty = 1;

static LayoutRow layout_rows[WC_MAX_LAYOUT_ROWS];
static int layout_count = 0;
static int total_pages = 1;
static int layout_built_w = 0;
static int layout_built_h = 0;
static int layout_dirty = 1;

static StyledChar parse_buf[WC_LINE_PARSE_MAX];

static DocStats stats;
static int stats_dirty = 1;

/* -------------------------------------------------------------------------
 * Starter Welcome Document ("VibeOS Technical Brief")
 * ------------------------------------------------------------------------- */
static const char wc_starter_doc[] =
    "# VibeOS Technical Brief\n"
    "\n"
    "VibeOS pairs an **i386** micro-desktop kernel with native `x86-64` "
    "Ring-3 applications running in isolated virtual arenas.\n"
    "\n"
    "> WordCraft renders live Markdown into crisp paginated pages at "
    "`640x360` with zero external libraries.\n"
    "\n"
    "## Core Architecture\n"
    "- Freestanding `ELF64` userland binaries with `int $0x80` ABI\n"
    "- Double-buffered `VIBE_CANVAS` framebuffer blits via `ag_present`\n"
    "- Copy-on-write `VibeFS` storage under `/home/user`\n"
    "\n"
    "---\n"
    "\n"
    "## Native Syscall Layer\n"
    "Every user program executes in Ring-3 with strict page-table bounds "
    "enforced by the kernel. Allocations via `vibe_alloc` return zeroed "
    "4 KiB pages that are automatically reclaimed on exit.\n"
    "\n"
    "> Tip: Use `vibe_save_file` to publish new documents under "
    "`/home/user` without overwriting existing files.\n"
    "\n"
    "## WordCraft Controls\n"
    "- Click **Edit**, **Split**, or **View** to switch layouts\n"
    "- Use `# H1`, `## H2`, **Bullet**, **Quote**, and **Rule** buttons\n"
    "- Click anywhere in the source pane to position the cursor\n"
    "- Use **Open** for `/home/user/document.md` or `/home/user/notes.txt`\n"
    "- Press **Save** to write your document, or `Esc` to exit cleanly\n"
    "\n"
    "---\n"
    "\n"
    "### Sample Code Block\n"
    "```\n"
    "long n = vibe_save_file(\"/home/user/document.md\", buf, len);\n"
    "if (n >= 0) vibe_print(\"saved\\n\");\n"
    "```\n";

/* -------------------------------------------------------------------------
 * String & Path Utilities
 * ------------------------------------------------------------------------- */
static int is_space_ch(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int is_alnum_ch(char c) {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}

static int is_digit_ch(char c) {
    return c >= '0' && c <= '9';
}

static void str_append(char *dst, int cap, const char *src) {
    if (cap <= 0 || !src) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_append(dst, cap, num);
}

static const char *path_basename(const char *path) {
    if (!path) return "";
    const char *base = path;
    for (int i = 0; path[i]; ++i) {
        if (path[i] == '/') base = path + i + 1;
    }
    return base[0] ? base : path;
}

/* Build a versioned path like "/home/user/document-2.md" respecting
 * VibeFS FS_NAME_MAX (27 chars for the filename component). */
static void make_versioned_path(char *out, int cap, const char *orig, int ver) {
    int last_slash = -1;
    int len = ag_slen(orig);
    for (int i = 0; i < len; ++i) {
        if (orig[i] == '/') last_slash = i;
    }
    const char *name = (last_slash >= 0) ? (orig + last_slash + 1) : orig;
    int name_len = ag_slen(name);

    int dot = -1;
    for (int i = name_len - 1; i > 0; --i) {
        if (name[i] == '.') { dot = i; break; }
    }

    char suf[16];
    suf[0] = '-';
    suf[1] = 0;
    str_append_int(suf, (int)sizeof(suf), ver);
    if (dot >= 0 && name_len - dot <= 8) {
        str_append(suf, (int)sizeof(suf), name + dot);
    }
    int suf_len = ag_slen(suf);
    int stem_len = (dot >= 0 && name_len - dot <= 8) ? dot : name_len;

    /* Strip any existing trailing "-<digits>" version suffix from stem */
    if (stem_len >= 2) {
        int d = stem_len - 1;
        while (d > 0 && is_digit_ch(name[d])) --d;
        if (d > 0 && d < stem_len - 1 && name[d] == '-') {
            stem_len = d;
        }
    }

    if (stem_len + suf_len > WC_FS_NAME_MAX) {
        stem_len = WC_FS_NAME_MAX - suf_len;
        if (stem_len < 1) stem_len = 1;
    }

    int k = 0;
    if (last_slash >= 0) {
        for (int i = 0; i <= last_slash && k < cap - 1; ++i) out[k++] = orig[i];
    }
    for (int i = 0; i < stem_len && k < cap - 1; ++i) out[k++] = name[i];
    for (int i = 0; i < suf_len && k < cap - 1; ++i) out[k++] = suf[i];
    out[k] = 0;
}

static void set_status(const char *msg, unsigned long dur_ms) {
    ag_scpy(status_msg, msg, (int)sizeof(status_msg));
    long now = vibe_clock_ms();
    status_until = (now >= 0) ? ((unsigned long)now + dur_ms) : dur_ms;
}

static void mark_doc_changed(void) {
    doc_dirty = 1;
    ed_dirty = 1;
    layout_dirty = 1;
    stats_dirty = 1;
}

/* -------------------------------------------------------------------------
 * Document Buffer & Editing Operations
 * ------------------------------------------------------------------------- */
static void doc_load_text(const char *src, int len) {
    if (len < 0) len = 0;
    if (len > WC_DOC_MAX) len = WC_DOC_MAX;
    int out = 0;
    for (int i = 0; i < len && out < WC_DOC_MAX; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\r') {
            if (i + 1 < len && src[i + 1] == '\n') continue;
            doc[out++] = '\n';
        } else if (c == '\t') {
            if (out + 2 <= WC_DOC_MAX) {
                doc[out++] = ' ';
                doc[out++] = ' ';
            }
        } else if (c == '\n' || (c >= 32 && c <= 126)) {
            doc[out++] = (char)c;
        }
    }
    doc[out] = 0;
    doc_len = out;
    cursor = 0;
    ed_scroll = 0;
    cur_page = 0;
    doc_dirty = 0;
    ed_dirty = 1;
    layout_dirty = 1;
    stats_dirty = 1;
}

static void doc_load_starter(void) {
    doc_load_text(wc_starter_doc, ag_slen(wc_starter_doc));
}

static void doc_new_blank(void) {
    doc[0] = 0;
    doc_len = 0;
    cursor = 0;
    ed_scroll = 0;
    cur_page = 0;
    doc_dirty = 0;
    ed_dirty = 1;
    layout_dirty = 1;
    stats_dirty = 1;
}

static int doc_insert_at(int pos, const char *s, int n) {
    if (pos < 0) pos = 0;
    if (pos > doc_len) pos = doc_len;
    if (n <= 0) return 1;
    if (doc_len + n > WC_DOC_MAX) {
        set_status("DOC LIMIT 60KB", 2500);
        return 0;
    }
    for (int i = doc_len; i >= pos; --i) {
        doc[i + n] = doc[i];
    }
    for (int i = 0; i < n; ++i) {
        doc[pos + i] = s[i];
    }
    doc_len += n;
    if (cursor >= pos) cursor += n;
    mark_doc_changed();
    return 1;
}

static void doc_delete_range(int start, int count) {
    if (start < 0) start = 0;
    if (count <= 0 || start >= doc_len) return;
    if (start + count > doc_len) count = doc_len - start;
    for (int i = start; i <= doc_len - count; ++i) {
        doc[i] = doc[i + count];
    }
    doc_len -= count;
    if (cursor > start) {
        if (cursor <= start + count) cursor = start;
        else cursor -= count;
    }
    mark_doc_changed();
}

static void doc_insert_char(char c) {
    doc_insert_at(cursor, &c, 1);
}

static void doc_backspace(void) {
    if (cursor > 0) {
        doc_delete_range(cursor - 1, 1);
    }
}

static void doc_delete_fwd(void) {
    if (cursor < doc_len) {
        doc_delete_range(cursor, 1);
    }
}

static int doc_line_start(int pos) {
    if (pos > doc_len) pos = doc_len;
    while (pos > 0 && doc[pos - 1] != '\n') --pos;
    return pos;
}

static int doc_line_end(int pos) {
    if (pos < 0) pos = 0;
    while (pos < doc_len && doc[pos] != '\n') ++pos;
    return pos;
}

static void doc_cursor_line_col(int *line_out, int *col_out) {
    int line = 1, col = 1;
    for (int i = 0; i < cursor && i < doc_len; ++i) {
        if (doc[i] == '\n') { ++line; col = 1; }
        else ++col;
    }
    if (line_out) *line_out = line;
    if (col_out) *col_out = col;
}

/* Toggle or replace a Markdown line prefix (e.g. "# ", "## ", "- ", "> ") */
static void doc_toggle_line_prefix(const char *prefix) {
    int ls = doc_line_start(cursor);
    int plen = ag_slen(prefix);

    /* If line already starts with this exact prefix, remove it */
    if (ls + plen <= doc_len && vu_strncmp(doc + ls, prefix, (unsigned long)plen) == 0) {
        doc_delete_range(ls, plen);
        return;
    }

    /* If toggling a heading, strip any existing heading prefix first */
    if (prefix[0] == '#') {
        int h = 0;
        while (ls + h < doc_len && doc[ls + h] == '#' && h < 4) ++h;
        if (h > 0 && ls + h < doc_len && doc[ls + h] == ' ') {
            doc_delete_range(ls, h + 1);
        }
    }

    doc_insert_at(ls, prefix, plen);
}

static void doc_insert_rule(void) {
    int ls = doc_line_start(cursor);
    int le = doc_line_end(cursor);
    if (ls == le) {
        doc_insert_at(cursor, "---\n", 4);
    } else if (cursor == ls) {
        doc_insert_at(cursor, "---\n\n", 5);
    } else {
        doc_insert_at(cursor, "\n---\n", 5);
    }
}

static void doc_insert_code_span(void) {
    doc_insert_at(cursor, "`code`", 6);
}

/* -------------------------------------------------------------------------
 * File I/O (Open & Save)
 * ------------------------------------------------------------------------- */
static long doc_open_file(const char *path) {
    if (!path || !path[0]) return -VIBE_EINVAL;
    long sz = vibe_file_size(path);
    if (sz < 0) return sz;
    unsigned want = (sz > (long)WC_DOC_MAX) ? (unsigned)WC_DOC_MAX : (unsigned)sz;

    unsigned off = 0;
    while (off < want) {
        unsigned chunk = want - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        long got = vibe_pread_file(path, io_buf + off, chunk, off);
        if (got < 0) return got;
        if (got == 0) break;
        off += (unsigned)got;
    }
    io_buf[off] = 0;
    doc_load_text(io_buf, (int)off);
    ag_scpy(cur_path, path, WC_PATH_CAP);
    return (long)off;
}

static long doc_save_file(char *saved_path_out, int saved_cap) {
    char target[WC_PATH_CAP];
    if (cur_path[0]) ag_scpy(target, cur_path, WC_PATH_CAP);
    else ag_scpy(target, "/home/user/document.md", WC_PATH_CAP);

    long rc = vibe_save_file(target, doc, (unsigned)doc_len);
    if (rc == -VIBE_EACCES) {
        ag_scpy(target, "/home/user/document.md", WC_PATH_CAP);
        rc = vibe_save_file(target, doc, (unsigned)doc_len);
    }
    if (rc == -VIBE_EEXIST) {
        char cand[WC_PATH_CAP];
        for (int v = 2; v <= 99; ++v) {
            make_versioned_path(cand, WC_PATH_CAP, target, v);
            rc = vibe_save_file(cand, doc, (unsigned)doc_len);
            if (rc >= 0) {
                ag_scpy(target, cand, WC_PATH_CAP);
                break;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    if (rc >= 0) {
        ag_scpy(cur_path, target, WC_PATH_CAP);
        doc_dirty = 0;
        if (saved_path_out) ag_scpy(saved_path_out, target, saved_cap);
    }
    return rc;
}

/* -------------------------------------------------------------------------
 * Document Statistics & Title Extraction
 * ------------------------------------------------------------------------- */
static void extract_clean_title(const char *line, int len, char *out, int cap) {
    int k = 0;
    for (int i = 0; i < len && k < cap - 1; ++i) {
        char c = line[i];
        if (c == '`' || c == '*') continue;
        if (c >= 32 && c <= 126) out[k++] = c;
    }
    while (k > 0 && out[k - 1] == ' ') --k;
    out[k] = 0;
}

static void compute_stats(void) {
    stats.words = 0;
    stats.lines = 1;
    stats.chars = doc_len;
    stats.h1 = 0;
    stats.h2 = 0;
    stats.h3 = 0;
    stats.headings = 0;
    stats.pages = total_pages;
    doc_title[0] = 0;

    int in_fence = 0;
    int in_tok = 0;
    int tok_alnum = 0;
    int ls = 0;

    for (int i = 0; i <= doc_len; ++i) {
        char c = (i < doc_len) ? doc[i] : '\n';

        /* Word count: count whitespace-separated tokens with >= 1 alnum */
        if (i < doc_len && !is_space_ch(c)) {
            if (!in_tok) { in_tok = 1; tok_alnum = 0; }
            if (is_alnum_ch(c)) tok_alnum = 1;
        } else {
            if (in_tok) {
                if (tok_alnum) stats.words++;
                in_tok = 0;
                tok_alnum = 0;
            }
        }

        if (i < doc_len && c == '\n') stats.lines++;

        if (c == '\n' || i == doc_len) {
            int llen = i - ls;
            const char *lp = doc + ls;
            int sp = 0;
            while (sp < llen && lp[sp] == ' ') ++sp;
            if (llen - sp >= 3 && lp[sp] == '`' && lp[sp + 1] == '`' && lp[sp + 2] == '`') {
                in_fence = !in_fence;
            } else if (!in_fence) {
                if (llen >= 2 && lp[0] == '#' && lp[1] == ' ') {
                    stats.h1++;
                    if (!doc_title[0]) {
                        extract_clean_title(lp + 2, llen - 2, doc_title, (int)sizeof(doc_title));
                    }
                } else if (llen >= 3 && lp[0] == '#' && lp[1] == '#' && lp[2] == ' ') {
                    stats.h2++;
                } else if (llen >= 4 && lp[0] == '#' && lp[1] == '#' &&
                           lp[2] == '#' && lp[3] == ' ') {
                    stats.h3++;
                }
            }
            ls = i + 1;
        }
    }

    stats.headings = stats.h1 + stats.h2 + stats.h3;
    if (!doc_title[0]) {
        ag_scpy(doc_title, cur_path[0] ? path_basename(cur_path) : "Untitled",
                (int)sizeof(doc_title));
    }
    stats_dirty = 0;
}

/* -------------------------------------------------------------------------
 * Editor Soft-Wrapped Visual Rows
 * ------------------------------------------------------------------------- */
static void rebuild_ed_rows(int cols) {
    if (cols < 12) cols = 12;
    ed_row_count = 0;
    ed_built_cols = cols;

    int line_no = 1;
    int i = 0;
    for (;;) {
        int ls = i;
        while (i < doc_len && doc[i] != '\n') ++i;
        int le = i;
        int llen = le - ls;

        if (llen == 0) {
            if (ed_row_count < WC_MAX_ED_ROWS) {
                EdRow *r = &ed_rows[ed_row_count++];
                r->start = ls;
                r->len = 0;
                r->line_no = line_no;
                r->is_cont = 0;
            }
        } else {
            int pos = ls;
            int cont = 0;
            while (pos < le && ed_row_count < WC_MAX_ED_ROWS) {
                int rem = le - pos;
                int take = rem;
                if (take > cols) {
                    /* Soft wrap at last space within cols if available */
                    int brk = -1;
                    for (int k = cols; k >= 1; --k) {
                        if (doc[pos + k - 1] == ' ') { brk = k; break; }
                    }
                    take = (brk > 0) ? brk : cols;
                }
                EdRow *r = &ed_rows[ed_row_count++];
                r->start = pos;
                r->len = take;
                r->line_no = line_no;
                r->is_cont = cont;
                pos += take;
                cont = 1;
            }
        }

        if (i < doc_len && doc[i] == '\n') {
            ++i;
            ++line_no;
            /* Always emit the trailing line after a final newline */
            if (i == doc_len && ed_row_count < WC_MAX_ED_ROWS) {
                EdRow *r = &ed_rows[ed_row_count++];
                r->start = doc_len;
                r->len = 0;
                r->line_no = line_no;
                r->is_cont = 0;
                break;
            }
        } else {
            break;
        }
    }

    if (ed_row_count == 0) {
        ed_rows[0].start = 0;
        ed_rows[0].len = 0;
        ed_rows[0].line_no = 1;
        ed_rows[0].is_cont = 0;
        ed_row_count = 1;
    }
    ed_dirty = 0;
}

static void ed_find_cursor_row_col(int *row_out, int *col_out) {
    int best_row = ed_row_count - 1;
    int best_col = ed_rows[best_row].len;
    for (int r = 0; r < ed_row_count; ++r) {
        int s = ed_rows[r].start;
        int e = s + ed_rows[r].len;
        int has_next_cont = (r + 1 < ed_row_count && ed_rows[r + 1].is_cont);
        if (cursor >= s && (has_next_cont ? (cursor < e) : (cursor <= e))) {
            best_row = r;
            best_col = cursor - s;
            break;
        }
    }
    if (row_out) *row_out = best_row;
    if (col_out) *col_out = best_col;
}

static void ed_ensure_visible(int vis_rows) {
    if (vis_rows < 1) vis_rows = 1;
    int crow = 0, ccol = 0;
    ed_find_cursor_row_col(&crow, &ccol);
    if (crow < ed_scroll) ed_scroll = crow;
    if (crow >= ed_scroll + vis_rows) ed_scroll = crow - vis_rows + 1;
    int max_sc = ed_row_count - vis_rows;
    if (max_sc < 0) max_sc = 0;
    ed_scroll = ag_clamp(ed_scroll, 0, max_sc);
}

static void ed_move_vertical(int delta, int vis_rows) {
    int crow = 0, ccol = 0;
    ed_find_cursor_row_col(&crow, &ccol);
    int nr = ag_clamp(crow + delta, 0, ed_row_count - 1);
    int has_next_cont = (nr + 1 < ed_row_count && ed_rows[nr + 1].is_cont);
    int max_col = ed_rows[nr].len;
    if (has_next_cont && max_col > 0) --max_col;
    if (ccol > max_col) ccol = max_col;
    cursor = ed_rows[nr].start + ccol;
    ed_ensure_visible(vis_rows);
}

/* -------------------------------------------------------------------------
 * Rich Markdown Inline Parser, Word Wrapper & Paginator
 * ------------------------------------------------------------------------- */
static int find_closing_char(const char *s, int len, int start, char ch) {
    for (int i = start; i < len; ++i) {
        if (s[i] == ch) return i;
    }
    return -1;
}

static int find_closing_bold(const char *s, int len, int start) {
    for (int i = start; i + 1 < len; ++i) {
        if (s[i] == '*' && s[i + 1] == '*') return i;
    }
    return -1;
}

static int parse_inline(const char *s, int len, StyledChar *out, int cap, int allow_inline) {
    int n = 0;
    unsigned char bold = 0;
    for (int i = 0; i < len && n < cap; ) {
        if (allow_inline && s[i] == '`') {
            int close = find_closing_char(s, len, i + 1, '`');
            if (close > i + 1) {
                for (int k = i + 1; k < close && n < cap; ++k) {
                    out[n].ch = s[k];
                    out[n].style = STY_CODE;
                    ++n;
                }
                i = close + 1;
                continue;
            }
        }
        if (allow_inline && i + 1 < len && s[i] == '*' && s[i + 1] == '*') {
            if (!bold) {
                int close = find_closing_bold(s, len, i + 2);
                if (close > i + 2) {
                    bold = STY_BOLD;
                    i += 2;
                    continue;
                }
            } else {
                bold = 0;
                i += 2;
                continue;
            }
        }
        char c = s[i++];
        if ((unsigned char)c < 32 || (unsigned char)c > 126) c = ' ';
        out[n].ch = c;
        out[n].style = bold;
        ++n;
    }
    return n;
}

static int is_hr_line(const char *s, int len) {
    int cnt = 0;
    char sym = 0;
    for (int i = 0; i < len; ++i) {
        if (s[i] == ' ' || s[i] == '\t') continue;
        if (s[i] == '-' || s[i] == '*' || s[i] == '_') {
            if (!sym) sym = s[i];
            else if (s[i] != sym) return 0;
            ++cnt;
        } else {
            return 0;
        }
    }
    return cnt >= 3;
}

static void emit_simple_row(unsigned char kind, unsigned char height, unsigned char flags) {
    if (layout_count >= WC_MAX_LAYOUT_ROWS) return;
    LayoutRow *r = &layout_rows[layout_count++];
    vu_memset(r, 0, sizeof(*r));
    r->kind = kind;
    r->height = height;
    r->flags = flags;
}

static void emit_wrapped_rows(unsigned char kind, const StyledChar *sc, int count,
                              int max_px, int char_pitch, unsigned char indent,
                              unsigned char line_h, unsigned char extra_first_h,
                              unsigned char extra_last_h, const char *prefix) {
    if (max_px < char_pitch * 4) max_px = char_pitch * 4;

    if (count == 0) {
        if (layout_count >= WC_MAX_LAYOUT_ROWS) return;
        LayoutRow *r = &layout_rows[layout_count++];
        vu_memset(r, 0, sizeof(*r));
        r->kind = kind;
        r->flags = RF_FIRST | RF_LAST;
        r->indent = indent;
        r->height = (unsigned char)(line_h + extra_first_h + extra_last_h);
        if (prefix) ag_scpy(r->prefix, prefix, (int)sizeof(r->prefix));
        return;
    }

    int start = 0;
    int first_idx = layout_count;
    while (start < count && layout_count < WC_MAX_LAYOUT_ROWS) {
        int px = 0;
        int end = start;
        int last_sp = -1;
        int in_code = 0;

        while (end < count && (end - start) < WC_ROW_CAP - 1) {
            int is_code = (sc[end].style & STY_CODE) != 0;
            int add = char_pitch;
            if (is_code && !in_code) add += 4; /* 2px left + 2px right pill pad */
            if (px + add > max_px && end > start) break;
            px += add;
            in_code = is_code;
            if (sc[end].ch == ' ' && !is_code) last_sp = end;
            ++end;
        }

        int next_start = end;
        if (end < count && last_sp > start) {
            end = last_sp;
            next_start = last_sp + 1;
            while (next_start < count && sc[next_start].ch == ' ' &&
                   !(sc[next_start].style & STY_CODE)) {
                ++next_start;
            }
        }
        if (end == start) {
            end = start + 1;
            next_start = end;
        }

        LayoutRow *r = &layout_rows[layout_count++];
        vu_memset(r, 0, sizeof(*r));
        r->kind = kind;
        r->indent = indent;
        r->height = line_h;
        if (layout_count - 1 == first_idx) {
            r->flags |= RF_FIRST;
            r->height = (unsigned char)(r->height + extra_first_h);
            if (prefix) ag_scpy(r->prefix, prefix, (int)sizeof(r->prefix));
        }
        int len = end - start;
        if (len > WC_ROW_CAP - 1) len = WC_ROW_CAP - 1;
        for (int k = 0; k < len; ++k) {
            r->text[k] = sc[start + k].ch;
            r->style[k] = sc[start + k].style;
        }
        r->text[len] = 0;
        r->len = (unsigned char)len;

        start = next_start;
    }

    if (layout_count > first_idx) {
        LayoutRow *last = &layout_rows[layout_count - 1];
        last->flags |= RF_LAST;
        last->height = (unsigned char)(last->height + extra_last_h);
    }
}

static void rebuild_layout(int content_w, int body_h) {
    if (content_w < 100) content_w = 100;
    if (body_h < 60) body_h = 60;

    layout_count = 0;
    layout_built_w = content_w;
    layout_built_h = body_h;

    int in_fence = 0;
    int ls = 0;

    for (int i = 0; i <= doc_len; ++i) {
        if (i < doc_len && doc[i] != '\n') continue;
        int llen = i - ls;
        const char *lp = doc + ls;
        ls = i + 1;

        /* Trim trailing spaces for blank/rule detection */
        int trim_len = llen;
        while (trim_len > 0 && lp[trim_len - 1] == ' ') --trim_len;

        int lead = 0;
        while (lead < trim_len && lp[lead] == ' ') ++lead;

        /* Fenced code block delimiter ``` */
        if (trim_len - lead >= 3 && lp[lead] == '`' && lp[lead + 1] == '`' &&
            lp[lead + 2] == '`') {
            in_fence = !in_fence;
            continue;
        }

        if (in_fence) {
            int n = parse_inline(lp, llen, parse_buf, WC_LINE_PARSE_MAX, 0);
            emit_wrapped_rows(ROW_CODE, parse_buf, n, content_w - 12, 6,
                              7, 10, 0, 0, (const char *)0);
            continue;
        }

        /* Blank line */
        if (trim_len == 0) {
            if (layout_count > 0 && layout_rows[layout_count - 1].kind != ROW_BLANK) {
                emit_simple_row(ROW_BLANK, 5, 0);
            }
            continue;
        }

        /* Horizontal rule --- / *** / ___ */
        if (is_hr_line(lp, trim_len)) {
            emit_simple_row(ROW_RULE, 11, RF_FIRST | RF_LAST);
            continue;
        }

        /* Headings # / ## / ### */
        if (llen >= 2 && lp[0] == '#' && lp[1] == ' ') {
            int n = parse_inline(lp + 2, trim_len - 2, parse_buf, WC_LINE_PARSE_MAX, 0);
            emit_wrapped_rows(ROW_H1, parse_buf, n, content_w, 12,
                              0, 16, 2, 7, (const char *)0);
            continue;
        }
        if (llen >= 3 && lp[0] == '#' && lp[1] == '#' && lp[2] == ' ') {
            int n = parse_inline(lp + 3, trim_len - 3, parse_buf, WC_LINE_PARSE_MAX, 0);
            emit_wrapped_rows(ROW_H2, parse_buf, n, content_w - 8, 6,
                              7, 10, 4, 5, (const char *)0);
            continue;
        }
        if (llen >= 4 && lp[0] == '#' && lp[1] == '#' && lp[2] == '#' && lp[3] == ' ') {
            int n = parse_inline(lp + 4, trim_len - 4, parse_buf, WC_LINE_PARSE_MAX, 0);
            emit_wrapped_rows(ROW_H3, parse_buf, n, content_w, 6,
                              0, 10, 3, 2, (const char *)0);
            continue;
        }

        /* Callout quote > */
        if (lp[lead] == '>' && (lead + 1 == trim_len || lp[lead + 1] == ' ')) {
            int qoff = lead + 1;
            if (qoff < trim_len && lp[qoff] == ' ') ++qoff;
            int n = parse_inline(lp + qoff, trim_len - qoff, parse_buf, WC_LINE_PARSE_MAX, 1);
            emit_wrapped_rows(ROW_QUOTE, parse_buf, n, content_w - 16, 6,
                              9, 10, 0, 0, (const char *)0);
            continue;
        }

        /* Unordered bullet list - / * / + */
        if (trim_len - lead >= 2 &&
            (lp[lead] == '-' || lp[lead] == '*' || lp[lead] == '+') &&
            lp[lead + 1] == ' ') {
            int level = lead / 2;
            if (level > 3) level = 3;
            unsigned char ind = (unsigned char)(12 + level * 10);
            int n = parse_inline(lp + lead + 2, trim_len - lead - 2,
                                 parse_buf, WC_LINE_PARSE_MAX, 1);
            emit_wrapped_rows(ROW_BULLET, parse_buf, n, content_w - (int)ind, 6,
                              ind, 10, 0, 2, (const char *)0);
            continue;
        }

        /* Ordered list 1. .. 99. */
        if (is_digit_ch(lp[lead])) {
            int d = lead;
            while (d < trim_len && is_digit_ch(lp[d]) && d - lead < 3) ++d;
            if (d + 1 < trim_len && lp[d] == '.' && lp[d + 1] == ' ') {
                char pfx[8];
                int k = 0;
                for (int p = lead; p <= d && k < 6; ++p) pfx[k++] = lp[p];
                pfx[k] = 0;
                int level = lead / 2;
                if (level > 2) level = 2;
                unsigned char ind = (unsigned char)(18 + level * 8);
                int n = parse_inline(lp + d + 2, trim_len - d - 2,
                                     parse_buf, WC_LINE_PARSE_MAX, 1);
                emit_wrapped_rows(ROW_ORDERED, parse_buf, n, content_w - (int)ind, 6,
                                  ind, 10, 0, 2, pfx);
                continue;
            }
        }

        /* Standard paragraph line */
        int n = parse_inline(lp + lead, trim_len - lead, parse_buf, WC_LINE_PARSE_MAX, 1);
        emit_wrapped_rows(ROW_PARA, parse_buf, n, content_w, 6,
                          0, 10, 0, 2, (const char *)0);
    }

    /* Pass 2: Mark seamless top/bottom box edges for merged quote & code blocks */
    for (int r = 0; r < layout_count; ++r) {
        unsigned char k = layout_rows[r].kind;
        if (k == ROW_QUOTE || k == ROW_CODE) {
            int top = (r == 0 || layout_rows[r - 1].kind != k);
            int bot = (r + 1 == layout_count || layout_rows[r + 1].kind != k);
            if (top) {
                layout_rows[r].flags |= RF_BOX_TOP;
                layout_rows[r].height = (unsigned char)(layout_rows[r].height + 3);
            }
            if (bot) {
                layout_rows[r].flags |= RF_BOX_BOT;
                layout_rows[r].height = (unsigned char)(layout_rows[r].height + 2);
            }
        }
    }

    /* Pass 3: Paginate rows into exact pages of height body_h */
    int page = 0;
    int y = 0;
    for (int r = 0; r < layout_count; ++r) {
        LayoutRow *row = &layout_rows[r];
        if (row->kind == ROW_BLANK && y == 0) {
            row->page = 255; /* suppressed blank at top of page */
            row->y_on_page = 0;
            continue;
        }
        /* Heading orphan guard: move heading to next page if little room left */
        if ((row->kind == ROW_H1 || row->kind == ROW_H2) &&
            (row->flags & RF_FIRST) && y > 0 && y + row->height + 16 > body_h) {
            ++page;
            y = 0;
        } else if (y > 0 && y + row->height > body_h) {
            ++page;
            y = 0;
            if (row->kind == ROW_BLANK) {
                row->page = 255;
                row->y_on_page = 0;
                continue;
            }
        }
        if (page > 250) page = 250;
        row->page = (unsigned char)page;
        row->y_on_page = (short)y;
        y += row->height;
    }

    /* Ensure box-top/box-bot look clean across page splits */
    for (int r = 0; r < layout_count; ++r) {
        unsigned char k = layout_rows[r].kind;
        if ((k == ROW_QUOTE || k == ROW_CODE) && layout_rows[r].page != 255) {
            if (r > 0 && layout_rows[r - 1].kind == k &&
                layout_rows[r - 1].page != layout_rows[r].page) {
                layout_rows[r].flags |= RF_BOX_TOP;
                layout_rows[r - 1].flags |= RF_BOX_BOT;
            }
        }
    }

    total_pages = page + 1;
    if (total_pages < 1) total_pages = 1;
    if (cur_page >= total_pages) cur_page = total_pages - 1;
    if (cur_page < 0) cur_page = 0;
    stats.pages = total_pages;
    layout_dirty = 0;
}

/* -------------------------------------------------------------------------
 * Geometry Helpers (Shared by Renderer and Hit-Tester)
 * ------------------------------------------------------------------------- */
typedef struct {
    /* Toolbar buttons */
    Rect b_h1, b_h2, b_bullet, b_quote, b_code, b_rule;
    Rect b_edit, b_split, b_view;
    Rect b_open, b_save, b_new, b_quit;

    /* Editor pane (valid in EDIT / SPLIT) */
    int has_ed;
    Rect ed_pane, ed_hdr, ed_up, ed_dn, ed_gutter, ed_text, ed_sb;
    int ed_cols, ed_vis_rows;

    /* Preview pane (valid in SPLIT / VIEW) */
    int has_pv;
    Rect pv_pane, pv_hdr, pv_prev, pv_pg, pv_next;
    Rect paper;
    int paper_pad_x, paper_body_y, paper_body_h, paper_content_w;

    /* Full preview thumbnail rail */
    int has_thumbs;
    Rect thumb_rail;

    /* Open popover menu */
    Rect open_menu;
} LayoutGeom;

static void compute_geom(LayoutGeom *g) {
    vu_memset(g, 0, sizeof(*g));

    int by = TOOLBAR_Y + 3;
    int bh = 18;
    g->b_h1     = (Rect){ 6,   by, 38, bh };
    g->b_h2     = (Rect){ 47,  by, 44, bh };
    g->b_bullet = (Rect){ 94,  by, 48, bh };
    g->b_quote  = (Rect){ 145, by, 44, bh };
    g->b_code   = (Rect){ 192, by, 44, bh };
    g->b_rule   = (Rect){ 239, by, 38, bh };

    g->b_edit   = (Rect){ 288, by, 40, bh };
    g->b_split  = (Rect){ 331, by, 44, bh };
    g->b_view   = (Rect){ 378, by, 40, bh };

    g->b_open   = (Rect){ 429, by, 44, bh };
    g->b_save   = (Rect){ 476, by, 44, bh };
    g->b_new    = (Rect){ 523, by, 38, bh };
    g->b_quit   = (Rect){ 586, by, 48, bh };

    g->open_menu = (Rect){ 394, WORK_Y + 1, 240, 114 };

    if (view_mode == MODE_EDIT) {
        g->has_ed = 1;
        g->ed_pane   = (Rect){ 0, WORK_Y, AG_W, WORK_H };
        g->ed_hdr    = (Rect){ 0, WORK_Y, AG_W, SUBHDR_H };
        g->ed_up     = (Rect){ AG_W - 60, WORK_Y + 2, 26, 14 };
        g->ed_dn     = (Rect){ AG_W - 31, WORK_Y + 2, 26, 14 };
        g->ed_gutter = (Rect){ 0, WORK_Y + SUBHDR_H, 32, WORK_H - SUBHDR_H };
        g->ed_sb     = (Rect){ AG_W - 12, WORK_Y + SUBHDR_H, 12, WORK_H - SUBHDR_H };
        g->ed_text   = (Rect){ 32, WORK_Y + SUBHDR_H, AG_W - 44, WORK_H - SUBHDR_H };
    } else if (view_mode == MODE_SPLIT) {
        g->has_ed = 1;
        int split_x = 312;
        g->ed_pane   = (Rect){ 0, WORK_Y, split_x, WORK_H };
        g->ed_hdr    = (Rect){ 0, WORK_Y, split_x, SUBHDR_H };
        g->ed_up     = (Rect){ split_x - 58, WORK_Y + 2, 26, 14 };
        g->ed_dn     = (Rect){ split_x - 30, WORK_Y + 2, 26, 14 };
        g->ed_gutter = (Rect){ 0, WORK_Y + SUBHDR_H, 28, WORK_H - SUBHDR_H };
        g->ed_sb     = (Rect){ split_x - 11, WORK_Y + SUBHDR_H, 11, WORK_H - SUBHDR_H };
        g->ed_text   = (Rect){ 28, WORK_Y + SUBHDR_H, split_x - 39, WORK_H - SUBHDR_H };

        g->has_pv = 1;
        int px = split_x + 2;
        int pw = AG_W - px; /* 326 */
        g->pv_pane = (Rect){ px, WORK_Y, pw, WORK_H };
        g->pv_hdr  = (Rect){ px, WORK_Y, pw, SUBHDR_H };
        g->pv_prev = (Rect){ AG_W - 102, WORK_Y + 2, 20, 14 };
        g->pv_pg   = (Rect){ AG_W - 80,  WORK_Y + 2, 54, 14 };
        g->pv_next = (Rect){ AG_W - 24,  WORK_Y + 2, 20, 14 };

        g->paper = (Rect){ px + 12, WORK_Y + SUBHDR_H + 8, pw - 24, WORK_H - SUBHDR_H - 16 };
        g->paper_pad_x = 14;
        g->paper_body_y = g->paper.y + 23;
        g->paper_body_h = g->paper.h - 44;
        g->paper_content_w = g->paper.w - g->paper_pad_x * 2;
    } else {
        g->has_pv = 1;
        g->has_thumbs = 1;
        g->pv_pane = (Rect){ 0, WORK_Y, AG_W, WORK_H };
        g->pv_hdr  = (Rect){ 0, WORK_Y, AG_W, SUBHDR_H };
        g->pv_prev = (Rect){ AG_W - 168, WORK_Y + 2, 46, 14 };
        g->pv_pg   = (Rect){ AG_W - 118, WORK_Y + 2, 64, 14 };
        g->pv_next = (Rect){ AG_W - 50,  WORK_Y + 2, 46, 14 };

        g->thumb_rail = (Rect){ 0, WORK_Y + SUBHDR_H, 74, WORK_H - SUBHDR_H };
        int pw = 460;
        int ph = WORK_H - SUBHDR_H - 12; /* 264 */
        int px = 74 + (AG_W - 74 - pw) / 2; /* 127 */
        g->paper = (Rect){ px, WORK_Y + SUBHDR_H + 6, pw, ph };
        g->paper_pad_x = 20;
        g->paper_body_y = g->paper.y + 24;
        g->paper_body_h = g->paper.h - 46;
        g->paper_content_w = g->paper.w - g->paper_pad_x * 2;
    }

    if (g->has_ed) {
        g->ed_cols = (g->ed_text.w - 8) / 6;
        if (g->ed_cols < 16) g->ed_cols = 16;
        g->ed_vis_rows = (g->ed_text.h - 6) / ED_ROW_H;
        if (g->ed_vis_rows < 4) g->ed_vis_rows = 4;
    }
}

static int rect_hit(Rect r, int mx, int my) {
    return ag_hit(mx, my, r.x, r.y, r.w, r.h);
}

static void draw_btn(Rect r, const char *label, int active, unsigned accent) {
    ag_button(r.x, r.y, r.w, r.h, label, active, accent, 0, 0, 0);
}

/* -------------------------------------------------------------------------
 * Rendering: Editor Pane
 * ------------------------------------------------------------------------- */
static void draw_editor_line_colored(int x, int y, int max_w, const char *s,
                                     int len, int line_start_off, int is_in_fence) {
    /* Determine base syntax color from the logical line's prefix */
    unsigned base_fg = AG_TEXT;
    int ls = line_start_off;
    int le = ls;
    while (le < doc_len && doc[le] != '\n') ++le;
    int llen = le - ls;
    int lead = 0;
    while (lead < llen && doc[ls + lead] == ' ') ++lead;

    if (is_in_fence || (llen - lead >= 3 && doc[ls + lead] == '`' &&
                        doc[ls + lead + 1] == '`' && doc[ls + lead + 2] == '`')) {
        base_fg = ED_FENCE_FG;
    } else if (llen >= 2 && doc[ls] == '#' && doc[ls + 1] == ' ') {
        base_fg = ED_H1_FG;
    } else if (llen >= 3 && doc[ls] == '#' && doc[ls + 1] == '#' && doc[ls + 2] == ' ') {
        base_fg = ED_H2_FG;
    } else if (llen >= 4 && doc[ls] == '#' && doc[ls + 1] == '#' &&
               doc[ls + 2] == '#' && doc[ls + 3] == ' ') {
        base_fg = ED_H3_FG;
    } else if (lead < llen && doc[ls + lead] == '>') {
        base_fg = ED_QUOTE_FG;
    } else if (is_hr_line(doc + ls, llen)) {
        base_fg = ED_RULE_FG;
    }

    int in_code = 0;
    /* Scan from line start up to s to know if we're already inside `code` */
    int rel_off = (int)(s - (doc + ls));
    for (int k = 0; k < rel_off && k < llen; ++k) {
        if (doc[ls + k] == '`') in_code = !in_code;
    }

    int px = x;
    int x_end = x + max_w - 5;
    for (int i = 0; i < len && px <= x_end; ++i) {
        char ch = s[i];
        unsigned fg = base_fg;

        if (!is_in_fence && ch == '`') {
            fg = ED_CODE_FG;
            ag_rect(px, y - 1, 6, 9, ED_CODE_BG);
            ag_char(px, y, ch, fg, 1);
            in_code = !in_code;
            px += 6;
            continue;
        }
        if (!is_in_fence && in_code) {
            ag_rect(px, y - 1, 6, 9, ED_CODE_BG);
            fg = ED_CODE_FG;
        } else if (!is_in_fence && rel_off + i == lead &&
                   (ch == '-' || ch == '*' || ch == '+') &&
                   lead + 1 < llen && doc[ls + lead + 1] == ' ') {
            fg = ED_BULLET_FG;
        } else if (!is_in_fence && ch == '*') {
            fg = ED_BOLD_FG;
        }

        ag_char(px, y, ch, fg, 1);
        px += 6;
    }
}

static void draw_editor_pane(const LayoutGeom *g, int caret_on) {
    /* Sub-header bar */
    ag_rect(g->ed_hdr.x, g->ed_hdr.y, g->ed_hdr.w, g->ed_hdr.h, 0x141b28u);
    ag_rect(g->ed_hdr.x, g->ed_hdr.y + g->ed_hdr.h - 1, g->ed_hdr.w, 1, AG_BORDER);
    ag_text(g->ed_hdr.x + 8, g->ed_hdr.y + 6,
            view_mode == MODE_EDIT ? "MARKDOWN SOURCE  (FULL EDITOR)" : "MARKDOWN SOURCE",
            AG_MUTED);
    draw_btn(g->ed_up, "Up", 0, AG_ACCENT);
    draw_btn(g->ed_dn, "Dn", 0, AG_ACCENT);

    /* Gutter & well backgrounds */
    ag_rect(g->ed_gutter.x, g->ed_gutter.y, g->ed_gutter.w, g->ed_gutter.h, ED_GUTTER_BG);
    ag_rect(g->ed_gutter.x + g->ed_gutter.w - 1, g->ed_gutter.y, 1, g->ed_gutter.h, ED_GUTTER_DIV);
    ag_rect(g->ed_text.x, g->ed_text.y, g->ed_text.w, g->ed_text.h, AG_WELL);

    int crow = 0, ccol = 0;
    ed_find_cursor_row_col(&crow, &ccol);

    /* Track fenced code state strictly before ed_scroll's logical line */
    int in_fence = 0;
    int fence_line = 0;
    if (ed_scroll > 0) {
        int stop_off = doc_line_start(ed_rows[ed_scroll].start);
        int ls = 0;
        for (int i = 0; i < stop_off && i < doc_len; ++i) {
            if (doc[i] == '\n') {
                int sp = ls;
                while (sp < i && doc[sp] == ' ') ++sp;
                if (i - sp >= 3 && doc[sp] == '`' && doc[sp + 1] == '`' && doc[sp + 2] == '`')
                    in_fence = !in_fence;
                ls = i + 1;
            }
        }
    }

    int text_x = g->ed_text.x + 4;
    int base_y = g->ed_text.y + 4;

    for (int vi = 0; vi < g->ed_vis_rows; ++vi) {
        int r = ed_scroll + vi;
        if (r >= ed_row_count) break;

        EdRow *er = &ed_rows[r];
        int ry = base_y + vi * ED_ROW_H;
        int ls = doc_line_start(er->start);

        if (!er->is_cont && er->line_no != fence_line) {
            int le = doc_line_end(ls);
            int sp = ls;
            while (sp < le && doc[sp] == ' ') ++sp;
            if (le - sp >= 3 && doc[sp] == '`' && doc[sp + 1] == '`' && doc[sp + 2] == '`')
                in_fence = !in_fence;
            fence_line = er->line_no;
        }

        /* Active line highlight */
        if (r == crow) {
            ag_rect(g->ed_text.x, ry - 2, g->ed_text.w, ED_ROW_H, ED_ACTIVE_BG);
        }

        /* Line number in gutter */
        if (!er->is_cont) {
            char lnum[12];
            ag_int_str(lnum, er->line_no);
            int lw = ag_slen(lnum) * 6;
            unsigned lcol = (r == crow) ? AG_ACCENT : 0x52627eu;
            ag_text(g->ed_gutter.x + g->ed_gutter.w - lw - 4, ry, lnum, lcol);
        } else {
            ag_px(g->ed_gutter.x + g->ed_gutter.w - 7, ry + 3, 0x334155u);
        }

        /* Syntax-highlighted text */
        draw_editor_line_colored(text_x, ry, g->ed_text.w - 6,
                                 doc + er->start, er->len, ls, in_fence);

        /* Caret */
        if (r == crow && caret_on) {
            int cx = text_x + ccol * 6;
            if (cx < g->ed_text.x + g->ed_text.w - 2) {
                ag_rect(cx, ry - 1, 2, 9, AG_ACCENT);
            }
        }
    }

    /* Vertical Scrollbar */
    ag_rect(g->ed_sb.x, g->ed_sb.y, g->ed_sb.w, g->ed_sb.h, 0x101624u);
    ag_rect(g->ed_sb.x, g->ed_sb.y, 1, g->ed_sb.h, ED_GUTTER_DIV);
    int track_h = g->ed_sb.h - 4;
    if (track_h > 8) {
        int thumb_h = track_h;
        int thumb_y = g->ed_sb.y + 2;
        if (ed_row_count > g->ed_vis_rows) {
            thumb_h = (track_h * g->ed_vis_rows) / ed_row_count;
            if (thumb_h < 18) thumb_h = 18;
            int max_sc = ed_row_count - g->ed_vis_rows;
            thumb_y = g->ed_sb.y + 2 + ((track_h - thumb_h) * ed_scroll) / max_sc;
        }
        unsigned tcol = (ed_row_count > g->ed_vis_rows) ? 0x3b4f73u : 0x222e45u;
        ag_rect(g->ed_sb.x + 2, thumb_y, g->ed_sb.w - 4, thumb_h, tcol);
    }
}

/* -------------------------------------------------------------------------
 * Rendering: Crisp White Paper Page Preview
 * ------------------------------------------------------------------------- */
static void draw_styled_text(int x, int y, int max_x, const LayoutRow *r,
                             unsigned base_ink, unsigned bold_ink) {
    int px = x;
    int i = 0;
    while (i < r->len) {
        if (r->style[i] & STY_CODE) {
            int j = i;
            while (j < r->len && (r->style[j] & STY_CODE)) ++j;
            int run_len = j - i;
            int pw = run_len * 6 + 3;
            if (px + pw > max_x) {
                int avail = (max_x - px - 3) / 6;
                if (avail <= 0) break;
                run_len = avail;
                pw = run_len * 6 + 3;
            }
            ag_rect(px, y - 1, pw, 9, CODE_BG);
            ag_frame(px, y - 1, pw, 9, CODE_BORDER);
            for (int k = 0; k < run_len; ++k) {
                ag_char(px + 2 + k * 6, y, r->text[i + k], CODE_INK, 1);
            }
            px += run_len * 6 + 4;
            i = j;
        } else {
            if (px + 6 > max_x) break;
            char ch = r->text[i];
            if (r->style[i] & STY_BOLD) {
                ag_char(px, y, ch, bold_ink, 1);
                ag_char(px + 1, y, ch, bold_ink, 1);
            } else {
                ag_char(px, y, ch, base_ink, 1);
            }
            px += 6;
            ++i;
        }
    }
}

static void draw_paper_sheet(const LayoutGeom *g, int page_idx) {
    Rect p = g->paper;

    /* Layered studio drop shadow */
    ag_rect(p.x + 4, p.y + 4, p.w, p.h, PAPER_SHADOW1);
    ag_rect(p.x + 2, p.y + 2, p.w, p.h, PAPER_SHADOW2);

    /* Crisp white paper sheet */
    ag_rect(p.x, p.y, p.w, p.h, PAPER_BG);
    ag_frame(p.x, p.y, p.w, p.h, PAPER_BORDER);
    /* Subtle editorial top accent stripe */
    ag_rect(p.x + 1, p.y + 1, p.w - 2, 2, INK_H1_RULE);

    int bx = p.x + g->paper_pad_x;
    int cw = g->paper_content_w;

    /* Page Header */
    int hdr_y = p.y + 7;
    ag_text_clip(bx, hdr_y, cw - 60, doc_title, INK_HDR);
    ag_text(bx + cw - 54, hdr_y, "WORDCRAFT", INK_MUTED);
    ag_rect(bx, p.y + 17, cw, 1, PAPER_RULE_LT);

    /* Page Body */
    int body_y = g->paper_body_y;
    int body_end = body_y + g->paper_body_h;

    if (doc_len == 0) {
        ag_text_clip(bx, body_y + 10, cw,
                     "Empty document. Type Markdown or use toolbar.", INK_MUTED);
    } else {
        for (int r = 0; r < layout_count; ++r) {
            const LayoutRow *row = &layout_rows[r];
            if ((int)row->page != page_idx) continue;
            int ry = body_y + row->y_on_page;
            if (ry + row->height > body_end + 2) continue;

            switch (row->kind) {
            case ROW_H1: {
                int ty = ry + ((row->flags & RF_FIRST) ? 2 : 0);
                int hx = bx;
                for (int k = 0; k < row->len && hx + 11 <= bx + cw; ++k) {
                    ag_char(hx, ty, row->text[k], INK_H1, 2);
                    ag_char(hx + 1, ty, row->text[k], INK_H1, 2);
                    hx += 12;
                }
                if (row->flags & RF_LAST) {
                    int uy = ty + 16;
                    ag_rect(bx, uy, cw, 1, INK_H1_RULE_LT);
                    ag_rect(bx, uy, ag_min(cw, 92), 2, INK_H1_RULE);
                }
                break;
            }
            case ROW_H2: {
                int ty = ry + ((row->flags & RF_FIRST) ? 4 : 0);
                if (row->flags & RF_FIRST) {
                    ag_rect(bx, ty - 1, 3, 9, INK_H2_BAR);
                }
                int hx = bx + row->indent;
                for (int k = 0; k < row->len && hx + 6 <= bx + cw; ++k) {
                    ag_char(hx, ty, row->text[k], INK_H2, 1);
                    ag_char(hx + 1, ty, row->text[k], INK_H2, 1);
                    hx += 6;
                }
                if (row->flags & RF_LAST) {
                    ag_rect(bx, ty + 10, cw, 1, PAPER_RULE_LT);
                }
                break;
            }
            case ROW_H3: {
                int ty = ry + ((row->flags & RF_FIRST) ? 3 : 0);
                int hx = bx;
                for (int k = 0; k < row->len && hx + 6 <= bx + cw; ++k) {
                    ag_char(hx, ty, row->text[k], INK_H3, 1);
                    ag_char(hx + 1, ty, row->text[k], INK_H3, 1);
                    hx += 6;
                }
                break;
            }
            case ROW_RULE: {
                int ly = ry + 5;
                ag_rect(bx, ly, cw, 1, PAPER_RULE_MD);
                ag_rect(bx + cw / 2 - 14, ly, 28, 2, INK_H1_RULE);
                break;
            }
            case ROW_QUOTE: {
                ag_rect(bx, ry, cw, row->height, QUOTE_BG);
                ag_rect(bx, ry, 3, row->height, QUOTE_BAR);
                ag_rect(bx + cw - 1, ry, 1, row->height, QUOTE_BORDER);
                if (row->flags & RF_BOX_TOP) {
                    ag_rect(bx + 3, ry, cw - 3, 1, QUOTE_BORDER);
                }
                if (row->flags & RF_BOX_BOT) {
                    ag_rect(bx + 3, ry + row->height - 1, cw - 3, 1, QUOTE_BORDER);
                }
                int ty = ry + ((row->flags & RF_BOX_TOP) ? 3 : 1);
                draw_styled_text(bx + row->indent, ty, bx + cw - 4, row, QUOTE_INK, INK_H1);
                break;
            }
            case ROW_CODE: {
                ag_rect(bx, ry, cw, row->height, CODEBLK_BG);
                ag_rect(bx, ry, 2, row->height, CODEBLK_BAR);
                ag_rect(bx + cw - 1, ry, 1, row->height, PAPER_RULE_MD);
                if (row->flags & RF_BOX_TOP) {
                    ag_rect(bx + 2, ry, cw - 2, 1, PAPER_RULE_MD);
                }
                if (row->flags & RF_BOX_BOT) {
                    ag_rect(bx + 2, ry + row->height - 1, cw - 2, 1, PAPER_RULE_MD);
                }
                int ty = ry + ((row->flags & RF_BOX_TOP) ? 3 : 1);
                ag_text_clip(bx + row->indent, ty, cw - row->indent - 3,
                             row->text, CODEBLK_INK);
                break;
            }
            case ROW_BULLET: {
                if (row->flags & RF_FIRST) {
                    int mx = bx + row->indent - 7;
                    int my = ry + 3;
                    if (row->indent <= 14) ag_fill_circle(mx, my, 2, INK_H1_RULE);
                    else ag_frame(mx - 2, my - 2, 4, 4, INK_H1_RULE);
                }
                draw_styled_text(bx + row->indent, ry, bx + cw, row, INK_BODY, INK_BOLD);
                break;
            }
            case ROW_ORDERED: {
                if (row->flags & RF_FIRST) {
                    ag_text(bx + row->indent - 18, ry, row->prefix, INK_H1_RULE);
                    ag_text(bx + row->indent - 17, ry, row->prefix, INK_H1_RULE);
                }
                draw_styled_text(bx + row->indent, ry, bx + cw, row, INK_BODY, INK_BOLD);
                break;
            }
            case ROW_PARA:
                draw_styled_text(bx + row->indent, ry, bx + cw, row, INK_BODY, INK_BOLD);
                break;
            default:
                break;
            }
        }
    }

    /* Page Footer */
    int ftr_line_y = p.y + p.h - 17;
    int ftr_txt_y = p.y + p.h - 12;
    ag_rect(bx, ftr_line_y, cw, 1, PAPER_RULE_LT);

    char ftr_left[48];
    ftr_left[0] = 0;
    str_append(ftr_left, (int)sizeof(ftr_left), path_basename(cur_path));
    str_append(ftr_left, (int)sizeof(ftr_left), "  |  ");
    str_append_int(ftr_left, (int)sizeof(ftr_left), stats.words);
    str_append(ftr_left, (int)sizeof(ftr_left), " words");
    ag_text_clip(bx, ftr_txt_y, cw - 72, ftr_left, INK_MUTED);

    char ftr_pg[24];
    ftr_pg[0] = 0;
    str_append(ftr_pg, (int)sizeof(ftr_pg), "Page ");
    str_append_int(ftr_pg, (int)sizeof(ftr_pg), page_idx + 1);
    str_append(ftr_pg, (int)sizeof(ftr_pg), " / ");
    str_append_int(ftr_pg, (int)sizeof(ftr_pg), total_pages);
    int pw = ag_slen(ftr_pg) * 6;
    ag_text(bx + cw - pw, ftr_txt_y, ftr_pg, INK_FTR);
}

static void draw_thumb_rail(const LayoutGeom *g) {
    Rect tr = g->thumb_rail;
    ag_rect(tr.x, tr.y, tr.w, tr.h, 0x111724u);
    ag_rect(tr.x + tr.w - 1, tr.y, 1, tr.h, AG_BORDER);
    ag_text(tr.x + 12, tr.y + 6, "PAGES", AG_MUTED);

    int max_vis = 4;
    int start_p = 0;
    if (cur_page >= max_vis) start_p = cur_page - max_vis + 1;

    for (int i = 0; i < max_vis && start_p + i < total_pages; ++i) {
        int pg = start_p + i;
        int tx = tr.x + 12;
        int ty = tr.y + 20 + i * 62;
        int tw = 48;
        int th = 50;
        int active = (pg == cur_page);

        ag_rect(tx + 2, ty + 2, tw, th, 0x080c14u);
        ag_rect(tx, ty, tw, th, PAPER_BG);
        ag_frame(tx, ty, tw, th, active ? AG_ACCENT : PAPER_BORDER);
        if (active) ag_frame(tx - 1, ty - 1, tw + 2, th + 2, AG_ACCENT);

        /* Miniature content bars */
        for (int r = 0; r < layout_count; ++r) {
            const LayoutRow *row = &layout_rows[r];
            if ((int)row->page != pg || row->kind == ROW_BLANK) continue;
            int my = ty + 5 + (row->y_on_page * (th - 12)) / ag_max(g->paper_body_h, 1);
            if (my >= ty + th - 6) continue;
            int bar_w = ag_min(tw - 10, ag_max(8, (row->len * (tw - 10)) / 52));
            unsigned col = 0x94a3b8u;
            int bh = 1;
            if (row->kind == ROW_H1) { col = INK_H1; bh = 2; bar_w = ag_min(tw - 10, bar_w + 10); }
            else if (row->kind == ROW_H2) { col = INK_H2; bh = 2; }
            else if (row->kind == ROW_QUOTE) { col = 0x93c5fdu; bh = 2; bar_w = tw - 10; }
            else if (row->kind == ROW_RULE) { col = 0xcbd5e1u; bar_w = tw - 10; }
            ag_rect(tx + 5, my, bar_w, bh, col);
        }

        char pnum[12];
        ag_int_str(pnum, pg + 1);
        int nw = ag_slen(pnum) * 6;
        ag_text(tx + (tw - nw) / 2, ty + th + 2, pnum, active ? AG_ACCENT : AG_MUTED);
    }
}

static void draw_preview_pane(const LayoutGeom *g) {
    /* Sub-header bar */
    ag_rect(g->pv_hdr.x, g->pv_hdr.y, g->pv_hdr.w, g->pv_hdr.h, 0x141b28u);
    ag_rect(g->pv_hdr.x, g->pv_hdr.y + g->pv_hdr.h - 1, g->pv_hdr.w, 1, AG_BORDER);

    if (view_mode == MODE_VIEW) {
        ag_text(g->pv_hdr.x + 8, g->pv_hdr.y + 6, "FULL PAGE PREVIEW  -", AG_MUTED);
        ag_text_clip(g->pv_hdr.x + 134, g->pv_hdr.y + 6, 280, doc_title, AG_TEXT);
        draw_btn(g->pv_prev, "< Prev", cur_page > 0, AG_ACCENT);
        draw_btn(g->pv_next, "Next >", cur_page + 1 < total_pages, AG_ACCENT);
    } else {
        ag_text(g->pv_hdr.x + 8, g->pv_hdr.y + 6, "PAGE PREVIEW", AG_MUTED);
        draw_btn(g->pv_prev, "<", cur_page > 0, AG_ACCENT);
        draw_btn(g->pv_next, ">", cur_page + 1 < total_pages, AG_ACCENT);
    }

    char pg_txt[20];
    pg_txt[0] = 0;
    str_append(pg_txt, (int)sizeof(pg_txt), "Pg ");
    str_append_int(pg_txt, (int)sizeof(pg_txt), cur_page + 1);
    str_append(pg_txt, (int)sizeof(pg_txt), "/");
    str_append_int(pg_txt, (int)sizeof(pg_txt), total_pages);
    ag_panel(g->pv_pg.x, g->pv_pg.y, g->pv_pg.w, g->pv_pg.h, AG_WELL, AG_BORDER);
    int plw = ag_slen(pg_txt) * 6;
    ag_text(g->pv_pg.x + (g->pv_pg.w - plw) / 2, g->pv_pg.y + 4, pg_txt, AG_TEXT);

    /* Studio desk backdrop */
    int desk_x = g->has_thumbs ? (g->thumb_rail.x + g->thumb_rail.w) : g->pv_pane.x;
    int desk_w = g->pv_pane.x + g->pv_pane.w - desk_x;
    int desk_y = g->pv_pane.y + SUBHDR_H;
    int desk_h = g->pv_pane.h - SUBHDR_H;
    ag_grad_v(desk_x, desk_y, desk_w, desk_h, 0x1b2436u, 0x131a29u);

    if (g->has_thumbs) {
        draw_thumb_rail(g);
    }

    draw_paper_sheet(g, cur_page);
}

/* -------------------------------------------------------------------------
 * Rendering: Open File Popover Menu
 * ------------------------------------------------------------------------- */
typedef struct {
    char label[48];
    char path[WC_PATH_CAP];
    int is_starter;
    int is_cancel;
} OpenItem;

static int build_open_items(OpenItem *items, int cap) {
    int n = 0;
    if (n < cap) {
        ag_scpy(items[n].path, "/home/user/document.md", WC_PATH_CAP);
        ag_scpy(items[n].label, "/home/user/document.md", 48);
        items[n].is_starter = 0;
        items[n].is_cancel = 0;
        ++n;
    }
    if (n < cap) {
        ag_scpy(items[n].path, "/home/user/notes.txt", WC_PATH_CAP);
        ag_scpy(items[n].label, "/home/user/notes.txt", 48);
        items[n].is_starter = 0;
        items[n].is_cancel = 0;
        ++n;
    }
    if (cli_path[0] && !ag_streq(cli_path, "/home/user/document.md") &&
        !ag_streq(cli_path, "/home/user/notes.txt") && n < cap) {
        ag_scpy(items[n].path, cli_path, WC_PATH_CAP);
        ag_scpy(items[n].label, cli_path, 48);
        items[n].is_starter = 0;
        items[n].is_cancel = 0;
        ++n;
    }
    if (n < cap) {
        items[n].path[0] = 0;
        ag_scpy(items[n].label, "VibeOS Brief (Starter Doc)", 48);
        items[n].is_starter = 1;
        items[n].is_cancel = 0;
        ++n;
    }
    if (n < cap) {
        items[n].path[0] = 0;
        ag_scpy(items[n].label, "Cancel", 48);
        items[n].is_starter = 0;
        items[n].is_cancel = 1;
        ++n;
    }
    return n;
}

static void draw_open_menu(const LayoutGeom *g) {
    OpenItem items[6];
    int count = build_open_items(items, 6);
    int mh = 20 + count * 20 + 6;
    Rect m = { g->open_menu.x, g->open_menu.y, g->open_menu.w, mh };

    ag_rect(m.x + 3, m.y + 3, m.w, m.h, 0x05080fu);
    ag_panel(m.x, m.y, m.w, m.h, AG_PANEL, AG_ACCENT);
    ag_rect(m.x + 1, m.y + 1, m.w - 2, 16, 0x1e2840u);
    ag_text(m.x + 8, m.y + 5, "OPEN DOCUMENT", AG_ACCENT);

    for (int i = 0; i < count; ++i) {
        int iy = m.y + 20 + i * 20;
        Rect br = { m.x + 6, iy, m.w - 12, 17 };
        unsigned bg = items[i].is_cancel ? 0x1a1e2au : AG_PANEL2;
        unsigned bd = items[i].is_cancel ? AG_BORDER : AG_BORDER2;
        ag_panel(br.x, br.y, br.w, br.h, bg, bd);

        if (!items[i].is_starter && !items[i].is_cancel) {
            long sz = vibe_file_size(items[i].path);
            char sz_str[16];
            if (sz >= 0) {
                sz_str[0] = 0;
                str_append_int(sz_str, (int)sizeof(sz_str), sz);
                str_append(sz_str, (int)sizeof(sz_str), "B");
            } else {
                ag_scpy(sz_str, "missing", (int)sizeof(sz_str));
            }
            int sw = ag_slen(sz_str) * 6;
            ag_text_clip(br.x + 6, br.y + 5, br.w - sw - 14, items[i].label, AG_TEXT);
            ag_text(br.x + br.w - sw - 5, br.y + 5, sz_str,
                    sz >= 0 ? AG_OK : AG_MUTED);
        } else {
            ag_text_clip(br.x + 6, br.y + 5, br.w - 12, items[i].label,
                         items[i].is_cancel ? AG_MUTED : AG_ACCENT);
        }
    }
}

/* -------------------------------------------------------------------------
 * Rendering: Full Frame
 * ------------------------------------------------------------------------- */
static void render_frame(const LayoutGeom *g, int caret_on) {
    ag_clear(AG_BG);

    /* Top Bar */
    char sub[48];
    ag_scpy(sub, cur_path[0] ? cur_path : "/home/user/document.md", 44);
    if (doc_dirty) str_append(sub, (int)sizeof(sub), " *");

    char top_st[32];
    long now = vibe_clock_ms();
    if (status_msg[0] && now >= 0 && (unsigned long)now < status_until) {
        ag_scpy(top_st, status_msg, (int)sizeof(top_st));
    } else {
        top_st[0] = 0;
        str_append_int(top_st, (int)sizeof(top_st), stats.words);
        str_append(top_st, (int)sizeof(top_st), "W | PG ");
        str_append_int(top_st, (int)sizeof(top_st), cur_page + 1);
        str_append(top_st, (int)sizeof(top_st), "/");
        str_append_int(top_st, (int)sizeof(top_st), total_pages);
    }
    ag_topbar("WORDCRAFT", sub, top_st);

    /* Toolbar */
    ag_rect(0, TOOLBAR_Y, AG_W, TOOLBAR_H, AG_PANEL);
    ag_rect(0, TOOLBAR_Y + TOOLBAR_H - 1, AG_W, 1, AG_BORDER);

    draw_btn(g->b_h1,     "# H1",   0, AG_ACCENT);
    draw_btn(g->b_h2,     "## H2",  0, AG_ACCENT2);
    draw_btn(g->b_bullet, "Bullet", 0, AG_OK);
    draw_btn(g->b_quote,  "Quote",  0, AG_ACCENT);
    draw_btn(g->b_code,   "`Code`", 0, AG_WARN);
    draw_btn(g->b_rule,   "Rule",   0, AG_ACCENT2);

    ag_rect(282, TOOLBAR_Y + 4, 1, 16, AG_BORDER);

    draw_btn(g->b_edit,   "Edit",  view_mode == MODE_EDIT,  AG_ACCENT);
    draw_btn(g->b_split,  "Split", view_mode == MODE_SPLIT, AG_ACCENT);
    draw_btn(g->b_view,   "View",  view_mode == MODE_VIEW,  AG_ACCENT);

    ag_rect(423, TOOLBAR_Y + 4, 1, 16, AG_BORDER);

    draw_btn(g->b_open,   "Open", open_menu_open, AG_ACCENT);
    draw_btn(g->b_save,   "Save", doc_dirty,      AG_OK);
    draw_btn(g->b_new,    "New",  0,              AG_ACCENT);

    ag_rect(572, TOOLBAR_Y + 4, 1, 16, AG_BORDER);
    draw_btn(g->b_quit,   "Quit", 0, AG_DANGER);

    /* Workspace Panes */
    if (g->has_ed) {
        draw_editor_pane(g, caret_on);
    }
    if (view_mode == MODE_SPLIT) {
        ag_rect(312, WORK_Y, 2, WORK_H, AG_BORDER2);
    }
    if (g->has_pv) {
        draw_preview_pane(g);
    }

    /* Bottom Status Bar */
    int ln = 1, col = 1;
    doc_cursor_line_col(&ln, &col);
    char sleft[100];
    sleft[0] = 0;
    str_append(sleft, (int)sizeof(sleft), "Ln ");
    str_append_int(sleft, (int)sizeof(sleft), ln);
    str_append(sleft, (int)sizeof(sleft), " Col ");
    str_append_int(sleft, (int)sizeof(sleft), col);
    str_append(sleft, (int)sizeof(sleft), " | ");
    str_append_int(sleft, (int)sizeof(sleft), stats.words);
    str_append(sleft, (int)sizeof(sleft), "W  ");
    str_append_int(sleft, (int)sizeof(sleft), stats.lines);
    str_append(sleft, (int)sizeof(sleft), "L  ");
    str_append_int(sleft, (int)sizeof(sleft), stats.chars);
    str_append(sleft, (int)sizeof(sleft), "C  ");
    str_append_int(sleft, (int)sizeof(sleft), stats.pages);
    str_append(sleft, (int)sizeof(sleft), stats.pages == 1 ? " Page" : " Pages");

    const char *sright = (view_mode == MODE_VIEW) ? "Space/N Next | Esc Quit"
                                                  : "Click Text | Esc Quit";
    ag_statusbar(sleft, sright);

    /* Modal Open Menu on top */
    if (open_menu_open) {
        draw_open_menu(g);
    }
}

/* -------------------------------------------------------------------------
 * Input Handling: Mouse & Keyboard
 * ------------------------------------------------------------------------- */
static void trigger_save(void) {
    char saved[WC_PATH_CAP];
    long rc = doc_save_file(saved, WC_PATH_CAP);
    if (rc >= 0) {
        char msg[40];
        ag_scpy(msg, "SAVED ", (int)sizeof(msg));
        str_append(msg, (int)sizeof(msg), path_basename(saved));
        set_status(msg, 3500);
    } else if (rc == -VIBE_ENOSPC) {
        set_status("SAVE ERR: DISK FULL", 3500);
    } else if (rc == -VIBE_EACCES) {
        set_status("SAVE ERR: READ-ONLY", 3500);
    } else {
        set_status("SAVE FAILED", 3500);
    }
}

static int handle_click(const LayoutGeom *g, int mx, int my) {
    /* 1. If Open Popover is open, intercept click */
    if (open_menu_open) {
        OpenItem items[6];
        int count = build_open_items(items, 6);
        int mh = 20 + count * 20 + 6;
        Rect m = { g->open_menu.x, g->open_menu.y, g->open_menu.w, mh };

        if (rect_hit(m, mx, my)) {
            for (int i = 0; i < count; ++i) {
                Rect br = { m.x + 6, m.y + 20 + i * 20, m.w - 12, 17 };
                if (rect_hit(br, mx, my)) {
                    open_menu_open = 0;
                    if (items[i].is_cancel) return 1;
                    if (items[i].is_starter) {
                        doc_load_starter();
                        ag_scpy(cur_path, "/home/user/document.md", WC_PATH_CAP);
                        set_status("LOADED STARTER", 2500);
                        return 1;
                    }
                    long rc = doc_open_file(items[i].path);
                    if (rc >= 0) {
                        char msg[40];
                        ag_scpy(msg, "OPENED ", (int)sizeof(msg));
                        str_append(msg, (int)sizeof(msg), path_basename(items[i].path));
                        set_status(msg, 3000);
                    } else {
                        set_status("FILE NOT FOUND", 3000);
                    }
                    return 1;
                }
            }
            return 1;
        }
        open_menu_open = 0;
        if (rect_hit(g->b_open, mx, my)) return 1;
    }

    /* 2. Toolbar actions */
    if (rect_hit(g->b_quit, mx, my)) return -1;

    if (rect_hit(g->b_h1, mx, my)) {
        if (view_mode == MODE_VIEW) view_mode = MODE_SPLIT;
        doc_toggle_line_prefix("# ");
        set_status("FORMAT: H1", 1500);
        return 2;
    }
    if (rect_hit(g->b_h2, mx, my)) {
        if (view_mode == MODE_VIEW) view_mode = MODE_SPLIT;
        doc_toggle_line_prefix("## ");
        set_status("FORMAT: H2", 1500);
        return 2;
    }
    if (rect_hit(g->b_bullet, mx, my)) {
        if (view_mode == MODE_VIEW) view_mode = MODE_SPLIT;
        doc_toggle_line_prefix("- ");
        set_status("FORMAT: BULLET", 1500);
        return 2;
    }
    if (rect_hit(g->b_quote, mx, my)) {
        if (view_mode == MODE_VIEW) view_mode = MODE_SPLIT;
        doc_toggle_line_prefix("> ");
        set_status("FORMAT: QUOTE", 1500);
        return 2;
    }
    if (rect_hit(g->b_code, mx, my)) {
        if (view_mode == MODE_VIEW) view_mode = MODE_SPLIT;
        doc_insert_code_span();
        set_status("INSERT: CODE", 1500);
        return 2;
    }
    if (rect_hit(g->b_rule, mx, my)) {
        if (view_mode == MODE_VIEW) view_mode = MODE_SPLIT;
        doc_insert_rule();
        set_status("INSERT: RULE", 1500);
        return 2;
    }

    if (rect_hit(g->b_edit, mx, my)) {
        view_mode = MODE_EDIT;
        ed_dirty = 1;
        return 1;
    }
    if (rect_hit(g->b_split, mx, my)) {
        view_mode = MODE_SPLIT;
        ed_dirty = 1;
        layout_dirty = 1;
        return 1;
    }
    if (rect_hit(g->b_view, mx, my)) {
        view_mode = MODE_VIEW;
        layout_dirty = 1;
        return 1;
    }

    if (rect_hit(g->b_open, mx, my)) {
        open_menu_open = !open_menu_open;
        return 1;
    }
    if (rect_hit(g->b_save, mx, my)) {
        trigger_save();
        return 1;
    }
    if (rect_hit(g->b_new, mx, my)) {
        doc_new_blank();
        ag_scpy(cur_path, "/home/user/document.md", WC_PATH_CAP);
        set_status("NEW DOCUMENT", 2000);
        return 1;
    }

    /* 3. Editor pane interactions */
    if (g->has_ed) {
        if (rect_hit(g->ed_up, mx, my)) {
            ed_scroll = ag_max(0, ed_scroll - 5);
            return 1;
        }
        if (rect_hit(g->ed_dn, mx, my)) {
            int max_sc = ag_max(0, ed_row_count - g->ed_vis_rows);
            ed_scroll = ag_min(max_sc, ed_scroll + 5);
            return 1;
        }
        if (rect_hit(g->ed_sb, mx, my)) {
            int max_sc = ag_max(0, ed_row_count - g->ed_vis_rows);
            int rel = ag_clamp(my - g->ed_sb.y, 0, ag_max(g->ed_sb.h - 1, 1));
            ed_scroll = (rel * max_sc) / ag_max(g->ed_sb.h - 1, 1);
            return 1;
        }
        if (rect_hit(g->ed_text, mx, my) || rect_hit(g->ed_gutter, mx, my)) {
            int vi = (my - (g->ed_text.y + 4)) / ED_ROW_H;
            if (vi < 0) vi = 0;
            int r = ed_scroll + vi;
            if (r >= ed_row_count) r = ed_row_count - 1;
            if (r < 0) r = 0;
            int col = (mx - (g->ed_text.x + 4) + 3) / 6;
            if (col < 0) col = 0;
            int has_next_cont = (r + 1 < ed_row_count && ed_rows[r + 1].is_cont);
            int max_col = ed_rows[r].len;
            if (has_next_cont && max_col > 0) --max_col;
            if (col > max_col) col = max_col;
            cursor = ed_rows[r].start + col;
            return 1;
        }
    }

    /* 4. Preview pane interactions */
    if (g->has_pv) {
        if (rect_hit(g->pv_prev, mx, my)) {
            if (cur_page > 0) --cur_page;
            return 1;
        }
        if (rect_hit(g->pv_next, mx, my)) {
            if (cur_page + 1 < total_pages) ++cur_page;
            return 1;
        }
        if (g->has_thumbs && rect_hit(g->thumb_rail, mx, my)) {
            int max_vis = 4;
            int start_p = (cur_page >= max_vis) ? (cur_page - max_vis + 1) : 0;
            for (int i = 0; i < max_vis && start_p + i < total_pages; ++i) {
                Rect tb = { g->thumb_rail.x + 8, g->thumb_rail.y + 18 + i * 62, 56, 58 };
                if (rect_hit(tb, mx, my)) {
                    cur_page = start_p + i;
                    return 1;
                }
            }
        }
    }

    return 0;
}

static int handle_key(const LayoutGeom *g, int k) {
    if (k == 27) return -1; /* ESC */

    if (open_menu_open) {
        open_menu_open = 0;
    }

    /* Full Page Preview keyboard navigation */
    if (view_mode == MODE_VIEW) {
        if (k == ' ' || k == 'n' || k == 'N' || k == '>' || k == '\n') {
            if (cur_page + 1 < total_pages) ++cur_page;
            return 1;
        }
        if (k == 'p' || k == 'P' || k == '<' || k == 'b' || k == 'B' || k == '\b') {
            if (cur_page > 0) --cur_page;
            return 1;
        }
        if (k == 'e' || k == 'E') { view_mode = MODE_EDIT; ed_dirty = 1; return 1; }
        if (k == 's' || k == 'S') { view_mode = MODE_SPLIT; ed_dirty = 1; layout_dirty = 1; return 1; }
        if (k == 19) { trigger_save(); return 1; } /* Ctrl+S */
        return 0;
    }

    /* Editor keyboard input (Edit & Split modes) */
    int vis = g->has_ed ? g->ed_vis_rows : 24;
    if (k == '\n' || k == '\r') {
        doc_insert_char('\n');
    } else if (k == '\b' || k == 127) {
        doc_backspace();
    } else if (k == '\t') {
        doc_insert_at(cursor, "  ", 2);
    } else if (k >= 32 && k <= 126) {
        doc_insert_char((char)k);
    } else if (k == 1) { /* Ctrl+A: start of line */
        cursor = doc_line_start(cursor);
    } else if (k == 2) { /* Ctrl+B: left */
        if (cursor > 0) --cursor;
    } else if (k == 4) { /* Ctrl+D: delete forward */
        doc_delete_fwd();
    } else if (k == 5) { /* Ctrl+E: end of line */
        cursor = doc_line_end(cursor);
    } else if (k == 6) { /* Ctrl+F: right */
        if (cursor < doc_len) ++cursor;
    } else if (k == 11) { /* Ctrl+K: kill to end of line */
        int le = doc_line_end(cursor);
        if (le > cursor) doc_delete_range(cursor, le - cursor);
        else if (cursor < doc_len && doc[cursor] == '\n') doc_delete_range(cursor, 1);
    } else if (k == 14) { /* Ctrl+N: down */
        if (ed_dirty) rebuild_ed_rows(g->ed_cols);
        ed_move_vertical(1, vis);
        return 1;
    } else if (k == 15) { /* Ctrl+O: open menu */
        open_menu_open = !open_menu_open;
        return 1;
    } else if (k == 16) { /* Ctrl+P: up */
        if (ed_dirty) rebuild_ed_rows(g->ed_cols);
        ed_move_vertical(-1, vis);
        return 1;
    } else if (k == 19) { /* Ctrl+S: save */
        trigger_save();
        return 1;
    } else if (k == 21) { /* Ctrl+U: scroll up */
        ed_scroll = ag_max(0, ed_scroll - 8);
        return 1;
    } else if (k == 22) { /* Ctrl+V: scroll down */
        int max_sc = ag_max(0, ed_row_count - vis);
        ed_scroll = ag_min(max_sc, ed_scroll + 8);
        return 1;
    } else {
        return 0;
    }

    if (g->has_ed) {
        rebuild_ed_rows(g->ed_cols);
        ed_ensure_visible(vis);
    }
    return 1;
}

/* -------------------------------------------------------------------------
 * CLI: --help and --self-test
 * ------------------------------------------------------------------------- */
static void print_help(void) {
    vibe_print(
        "WordCraft - Rich Markdown Word Processor & Paginated Viewer (640x360)\n"
        "Usage:\n"
        "  run wordcraft                  Launch with VibeOS Technical Brief\n"
        "  run wordcraft <path>           Open Markdown or text file\n"
        "  run wordcraft --self-test      Verify stats, layout, and VibeFS I/O\n"
        "  run wordcraft --help           Show this help message\n"
        "Modes: Edit, Split Live Preview, Full Page Preview\n"
        "Controls: Click text to place cursor, toolbar buttons to format,\n"
        "          Save to /home/user/document.md, Open document/notes, Esc Quit\n"
    );
}

static int run_self_test(void) {
    /* 1. Load starter document and verify word/heading/line counts */
    ag_scpy(cur_path, "/home/user/document.md", WC_PATH_CAP);
    doc_load_starter();
    compute_stats();
    if (stats.words < 80 || stats.h1 < 1 || stats.h2 < 2 || stats.headings < 4 ||
        stats.chars != doc_len || stats.lines < 20) {
        vibe_print("wordcraft: FAIL (starter stats invalid)\n");
        return 1;
    }

    /* 2. Verify live Markdown layout & pagination in Split and View modes */
    rebuild_layout(274, 214);
    if (layout_count < 10 || total_pages < 2) {
        vibe_print("wordcraft: FAIL (split pagination invalid)\n");
        return 1;
    }
    int split_pages = total_pages;

    rebuild_layout(420, 216);
    if (layout_count < 10 || total_pages < 1) {
        vibe_print("wordcraft: FAIL (full-page layout invalid)\n");
        return 1;
    }

    /* 3. Verify editor soft-wrap and editing primitives */
    rebuild_ed_rows(44);
    if (ed_row_count < stats.lines) {
        vibe_print("wordcraft: FAIL (editor wrap invalid)\n");
        return 1;
    }

    /* 4. Save starter document to /home/user/wordcraft-test.md & read back */
    char test_path[WC_PATH_CAP];
    ag_scpy(test_path, "/home/user/wordcraft-test.md", WC_PATH_CAP);
    long wr = vibe_save_file(test_path, doc, (unsigned)doc_len);
    if (wr == -VIBE_EEXIST) {
        for (int v = 2; v <= 99; ++v) {
            make_versioned_path(test_path, WC_PATH_CAP, "/home/user/wordcraft-test.md", v);
            wr = vibe_save_file(test_path, doc, (unsigned)doc_len);
            if (wr >= 0 || wr != -VIBE_EEXIST) break;
        }
    }
    if (wr != (long)doc_len) {
        vibe_print("wordcraft: FAIL (vibe_save_file failed)\n");
        return 1;
    }

    long rd = vibe_read_file(test_path, io_buf, WC_DOC_MAX);
    if (rd != (long)doc_len || vu_memcmp(io_buf, doc, (unsigned long)doc_len) != 0) {
        vibe_print("wordcraft: FAIL (readback mismatch)\n");
        return 1;
    }

    /* 5. Verify in-memory editing (insert, backspace, heading toggle) */
    int orig_len = doc_len;
    int orig_h2 = stats.h2;
    cursor = doc_len;
    doc_insert_at(cursor, "\n## Added\n", 10);
    compute_stats();
    if (doc_len != orig_len + 10 || stats.h2 != orig_h2 + 1) {
        vibe_print("wordcraft: FAIL (edit insert failed)\n");
        return 1;
    }
    doc_backspace();
    if (doc_len != orig_len + 9) {
        vibe_print("wordcraft: FAIL (backspace failed)\n");
        return 1;
    }

    /* Restore starter stats for summary output */
    doc_load_starter();
    compute_stats();
    vibe_print("wordcraft: words=");
    vibe_print_uint((unsigned long)stats.words);
    vibe_print(" headings=");
    vibe_print_uint((unsigned long)stats.headings);
    vibe_print(" pages=");
    vibe_print_uint((unsigned long)split_pages);
    vibe_print(" saved=");
    vibe_print(test_path);
    vibe_print("\nwordcraft: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    /* Reference ag_sin_q cleanly if unused under strict -Werror builds */
    (void)ag_sin_q;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
    }

    /* Initialize document: open argv[1] if provided, else starter brief */
    ag_scpy(cur_path, "/home/user/document.md", WC_PATH_CAP);
    cli_path[0] = 0;

    if (argc > 1 && argv[1][0] && argv[1][0] != '-') {
        ag_scpy(cli_path, argv[1], WC_PATH_CAP);
        long rc = doc_open_file(argv[1]);
        if (rc >= 0) {
            char msg[40];
            ag_scpy(msg, "OPENED ", (int)sizeof(msg));
            str_append(msg, (int)sizeof(msg), path_basename(argv[1]));
            set_status(msg, 3000);
        } else if (rc == -VIBE_ENOENT) {
            doc_new_blank();
            ag_scpy(cur_path, argv[1], WC_PATH_CAP);
            set_status("NEW FILE", 3000);
        } else {
            doc_load_starter();
            set_status("OPEN ERR: STARTER", 3000);
        }
    } else {
        doc_load_starter();
    }

    if (ag_init() < 0) {
        vibe_print("wordcraft: canvas unavailable\n");
        return 1;
    }

    /* Main interactive frame loop */
    int running = 1;
    int need_redraw = 1;
    int last_caret = 1;
    int had_toast = 0;
    LayoutGeom geom;

    while (running) {
        compute_geom(&geom);

        if (geom.has_ed && (ed_dirty || ed_built_cols != geom.ed_cols)) {
            rebuild_ed_rows(geom.ed_cols);
        }
        if (geom.has_pv && (layout_dirty || layout_built_w != geom.paper_content_w ||
                            layout_built_h != geom.paper_body_h)) {
            rebuild_layout(geom.paper_content_w, geom.paper_body_h);
        } else if (!geom.has_pv && layout_dirty) {
            /* Keep page count accurate in status bar even in Full Edit Mode */
            rebuild_layout(274, 214);
        }
        if (stats_dirty) {
            compute_stats();
        }

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            int act = handle_key(&geom, (int)k);
            if (act < 0) { running = 0; break; }
            if (act > 0) need_redraw = 1;
        }
        if (!running) break;

        /* Process mouse clicks */
        for (;;) {
            long cl = vibe_click();
            if (cl < 0) { running = 0; break; }
            if (cl == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            int act = handle_click(&geom, mx, my);
            if (act < 0) { running = 0; break; }
            if (act > 0) {
                need_redraw = 1;
                /* Recompute geometry immediately if mode toggled */
                compute_geom(&geom);
                if (geom.has_ed && (ed_dirty || ed_built_cols != geom.ed_cols)) {
                    rebuild_ed_rows(geom.ed_cols);
                }
                if (act == 2 && geom.has_ed) {
                    ed_ensure_visible(geom.ed_vis_rows);
                }
                if (geom.has_pv && (layout_dirty || layout_built_w != geom.paper_content_w ||
                                    layout_built_h != geom.paper_body_h)) {
                    rebuild_layout(geom.paper_content_w, geom.paper_body_h);
                }
                if (stats_dirty) compute_stats();
            }
        }
        if (!running) break;

        /* Caret blink & status toast expiry */
        long now = vibe_clock_ms();
        int caret_on = (now < 0) ? 1 : (((unsigned long)now / 500ul) % 2ul == 0ul);
        if (geom.has_ed && caret_on != last_caret) {
            last_caret = caret_on;
            need_redraw = 1;
        }
        int toast_active = (status_msg[0] && now >= 0 && (unsigned long)now < status_until);
        if (had_toast && !toast_active) {
            need_redraw = 1;
        }
        had_toast = toast_active;

        if (need_redraw) {
            /* Ensure everything is freshly synced before drawing */
            if (geom.has_ed && (ed_dirty || ed_built_cols != geom.ed_cols)) {
                rebuild_ed_rows(geom.ed_cols);
            }
            if (geom.has_pv && (layout_dirty || layout_built_w != geom.paper_content_w ||
                                layout_built_h != geom.paper_body_h)) {
                rebuild_layout(geom.paper_content_w, geom.paper_body_h);
            } else if (!geom.has_pv && layout_dirty) {
                rebuild_layout(274, 214);
            }
            if (stats_dirty) compute_stats();

            render_frame(&geom, caret_on);
            if (ag_present() < 0) break;
            need_redraw = 0;
        }

        vibe_sleep(16);
    }

    return 0;
}
