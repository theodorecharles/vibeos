/* PDFCraft — Native x86-64 ELF64 Multi-Page PDF 1.4 Studio for VibeOS.
 * Freestanding C99/C11, zero host libc. Builds genuine standards-compliant
 * %PDF-1.4 documents with Catalog, Pages tree, Type1 Helvetica/Helvetica-Bold
 * fonts, vector graphics, text streams, exact 20-byte xref entries, trailer,
 * startxref, and %%EOF. */

#include "vibe_util.h"
#include "art_gfx.h"

#define PDF_MAX_PAGES     8
#define PDF_MAX_LINES     22
#define PDF_TITLE_CAP     60
#define PDF_LINE_CAP      76
#define PDF_DOCNAME_CAP   48
#define PDF_WRAP_COLS     54
#define PDF_OUT_CAP       65536u
#define PDF_STREAM_CAP    16384u
#define PDF_MAX_OBJS      (5 + PDF_MAX_PAGES * 2)

#define EDIT_NONE         0
#define EDIT_TITLE        1
#define EDIT_NOTE         2

typedef struct {
    char title[PDF_TITLE_CAP];
    char lines[PDF_MAX_LINES][PDF_LINE_CAP];
    int  line_count;
    int  has_banner;
    int  has_footer;
    int  has_graphic;
    int  accent_idx;
} PdfPage;

typedef struct {
    char    doc_name[PDF_DOCNAME_CAP];
    char    author[PDF_DOCNAME_CAP];
    char    import_path[VIBE_PATH_MAX];
    int     page_size;   /* 0 = A4 (595x842), 1 = Letter (612x792) */
    int     page_count;
    int     cur_page;
    int     zoom_mode;   /* 0 = Fit, 1 = 100% */
    int     scroll_y;
    PdfPage pages[PDF_MAX_PAGES];
} PdfDoc;

typedef struct {
    unsigned char *data;
    unsigned       len;
    unsigned       cap;
    int            overflow;
} PdfBuf;

typedef struct {
    int x0, y0, x1, y1;
} ClipBox;

/* 6 curated studio accent themes (rendered identically in canvas & PDF RGB) */
static const unsigned pdf_accents[6] = {
    0x0284c7u, /* Sky Blue */
    0x4f46e5u, /* Indigo */
    0x059669u, /* Emerald */
    0xe11d48u, /* Rose */
    0xd97706u, /* Amber */
    0x334155u  /* Slate */
};

static const char *const pdf_accent_names[6] = {
    "Sky", "Indigo", "Emerald", "Rose", "Amber", "Slate"
};

/* Crisp 3x5 micro-font (chars 32..126) for legible Fit-mode page preview.
 * Each entry packs 5 rows of 3 bits (MSB = top-left, octal digits = rows). */
static const unsigned short pdf_font3x5[95] = {
    000000, /* ' ' */ 022202, /* '!' */ 055000, /* '"' */ 057575, /* '#' */
    027672, /* '$' */ 051245, /* '%' */ 025253, /* '&' */ 022000, /* '\'' */
    012221, /* '(' */ 042224, /* ')' */ 005250, /* '*' */ 002720, /* '+' */
    000024, /* ',' */ 000700, /* '-' */ 000002, /* '.' */ 011244, /* '/' */
    025552, /* '0' */ 026227, /* '1' */ 061247, /* '2' */ 061216, /* '3' */
    055711, /* '4' */ 074616, /* '5' */ 034757, /* '6' */ 071222, /* '7' */
    075757, /* '8' */ 075716, /* '9' */ 002020, /* ':' */ 002024, /* ';' */
    012421, /* '<' */ 007070, /* '=' */ 042124, /* '>' */ 061202, /* '?' */
    025743, /* '@' */ 025755, /* 'A' */ 065656, /* 'B' */ 034443, /* 'C' */
    065556, /* 'D' */ 074647, /* 'E' */ 074644, /* 'F' */ 034553, /* 'G' */
    055755, /* 'H' */ 072227, /* 'I' */ 011152, /* 'J' */ 055655, /* 'K' */
    044447, /* 'L' */ 057755, /* 'M' */ 057775, /* 'N' */ 025552, /* 'O' */
    065644, /* 'P' */ 025573, /* 'Q' */ 065655, /* 'R' */ 034216, /* 'S' */
    072222, /* 'T' */ 055557, /* 'U' */ 055552, /* 'V' */ 055775, /* 'W' */
    055255, /* 'X' */ 055222, /* 'Y' */ 071247, /* 'Z' */ 032223, /* '[' */
    044211, /* '\\' */ 062226, /* ']' */ 025000, /* '^' */ 000007, /* '_' */
    042000, /* '`' */ 006353, /* 'a' */ 044656, /* 'b' */ 003443, /* 'c' */
    011353, /* 'd' */ 002563, /* 'e' */ 012722, /* 'f' */ 003536, /* 'g' */
    044655, /* 'h' */ 020222, /* 'i' */ 010152, /* 'j' */ 045655, /* 'k' */
    062227, /* 'l' */ 005755, /* 'm' */ 006555, /* 'n' */ 002552, /* 'o' */
    006564, /* 'p' */ 003531, /* 'q' */ 003444, /* 'r' */ 003636, /* 's' */
    027221, /* 't' */ 005553, /* 'u' */ 005552, /* 'v' */ 005575, /* 'w' */
    005255, /* 'x' */ 005536, /* 'y' */ 007247, /* 'z' */ 012621, /* '{' */
    022222, /* '|' */ 042324, /* '}' */ 003600  /* '~' */
};

/* Static buffers (avoid large stack allocations & zero-init libc helpers) */
static PdfDoc        g_doc;
static unsigned char g_pdf_out[PDF_OUT_CAP];
static unsigned char g_pdf_stream[PDF_STREAM_CAP];
static unsigned char g_verify_buf[PDF_OUT_CAP];
static char          g_status_msg[96];
static char          g_edit_buf[PDF_LINE_CAP];
static int           g_edit_mode;
static int           g_edit_len;
static unsigned      g_cached_pdf_size;
static int           g_pdf_dirty = 1;

/* ---------------------- String & Buffer Helpers ---------------------- */

static void str_cat_n(char *dst, int cap, const char *src) {
    int i = 0;
    while (i < cap - 1 && dst[i]) ++i;
    int j = 0;
    while (src && src[j] && i < cap - 1) dst[i++] = src[j++];
    dst[i] = 0;
}

static void str_cat_u32(char *dst, int cap, unsigned v) {
    char num[16];
    ag_int_str(num, (long)v);
    str_cat_n(dst, cap, num);
}

static void set_status(const char *msg) {
    ag_scpy(g_status_msg, msg, (int)sizeof(g_status_msg));
}

static char clean_ascii_char(unsigned char c) {
    if (c >= 32 && c <= 126) return (char)c;
    return ' ';
}

static void pdf_buf_init(PdfBuf *b, unsigned char *mem, unsigned cap) {
    b->data = mem;
    b->len = 0;
    b->cap = cap;
    b->overflow = 0;
}

static void pdf_buf_putc(PdfBuf *b, char c) {
    if (b->len < b->cap) b->data[b->len++] = (unsigned char)c;
    else b->overflow = 1;
}

static void pdf_buf_write(PdfBuf *b, const void *src, unsigned n) {
    if (b->len + n > b->cap) {
        b->overflow = 1;
        return;
    }
    vu_memcpy(b->data + b->len, src, n);
    b->len += n;
}

static void pdf_buf_puts(PdfBuf *b, const char *s) {
    while (s && *s) pdf_buf_putc(b, *s++);
}

static void pdf_buf_putu(PdfBuf *b, unsigned v) {
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 16);
    while (n > 0) pdf_buf_putc(b, tmp[--n]);
}

static void pdf_buf_puti(PdfBuf *b, int v) {
    if (v < 0) {
        pdf_buf_putc(b, '-');
        pdf_buf_putu(b, (unsigned)(-v));
    } else {
        pdf_buf_putu(b, (unsigned)v);
    }
}

static void pdf_buf_pad10(PdfBuf *b, unsigned v) {
    char tmp[10];
    for (int i = 9; i >= 0; --i) {
        tmp[i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    pdf_buf_write(b, tmp, 10u);
}

static void pdf_buf_rgb_comp(PdfBuf *b, unsigned c) {
    if (c > 255u) c = 255u;
    unsigned m = (c * 1000u + 127u) / 255u;
    if (m >= 1000u) {
        pdf_buf_puts(b, "1.000");
        return;
    }
    char tmp[5];
    tmp[0] = '0';
    tmp[1] = '.';
    tmp[2] = (char)('0' + (m / 100u) % 10u);
    tmp[3] = (char)('0' + (m / 10u) % 10u);
    tmp[4] = (char)('0' + m % 10u);
    pdf_buf_write(b, tmp, 5u);
}

static void pdf_buf_rgb(PdfBuf *b, unsigned rgb, const char *op) {
    pdf_buf_rgb_comp(b, (rgb >> 16) & 255u);
    pdf_buf_putc(b, ' ');
    pdf_buf_rgb_comp(b, (rgb >> 8) & 255u);
    pdf_buf_putc(b, ' ');
    pdf_buf_rgb_comp(b, rgb & 255u);
    pdf_buf_putc(b, ' ');
    pdf_buf_puts(b, op);
    pdf_buf_putc(b, '\n');
}

static void pdf_buf_escaped(PdfBuf *b, const char *s) {
    pdf_buf_putc(b, '(');
    while (s && *s) {
        char c = clean_ascii_char((unsigned char)*s++);
        if (c == '\\' || c == '(' || c == ')') pdf_buf_putc(b, '\\');
        pdf_buf_putc(b, c);
    }
    pdf_buf_putc(b, ')');
}

/* ---------------------- Document Model Operations ---------------------- */

static void page_clear(PdfPage *p) {
    vu_memset(p, 0, sizeof(*p));
    p->has_banner = 1;
    p->has_footer = 1;
    p->has_graphic = 0;
    p->accent_idx = 0;
}

static void page_add_line(PdfPage *p, const char *text) {
    if (!p || p->line_count >= PDF_MAX_LINES) return;
    char *dst = p->lines[p->line_count];
    int i = 0;
    while (text && text[i] && i < PDF_LINE_CAP - 1) {
        dst[i] = clean_ascii_char((unsigned char)text[i]);
        ++i;
    }
    dst[i] = 0;
    p->line_count++;
}

static void page_append_wrapped(PdfPage *p, const char *text, int max_cols) {
    if (!p || !text) return;
    if (max_cols < 16) max_cols = 16;
    if (max_cols >= PDF_LINE_CAP) max_cols = PDF_LINE_CAP - 1;

    int len = ag_slen(text);
    if (len == 0) {
        page_add_line(p, "");
        return;
    }
    int pos = 0;
    while (pos < len && p->line_count < PDF_MAX_LINES) {
        int rem = len - pos;
        if (rem <= max_cols) {
            page_add_line(p, text + pos);
            break;
        }
        int cut = max_cols;
        while (cut > 12 && text[pos + cut] != ' ') --cut;
        if (text[pos + cut] != ' ') cut = max_cols;
        char seg[PDF_LINE_CAP];
        int k = 0;
        for (int i = 0; i < cut && k < PDF_LINE_CAP - 1; ++i)
            seg[k++] = clean_ascii_char((unsigned char)text[pos + i]);
        while (k > 0 && seg[k - 1] == ' ') --k;
        seg[k] = 0;
        page_add_line(p, seg);
        pos += cut;
        while (pos < len && text[pos] == ' ') ++pos;
    }
}

static void doc_load_default(PdfDoc *doc) {
    vu_memset(doc, 0, sizeof(*doc));
    ag_scpy(doc->doc_name, "VibeOS Portable Document", PDF_DOCNAME_CAP);
    ag_scpy(doc->author, "VibeOS PDFCraft 1.4", PDF_DOCNAME_CAP);
    ag_scpy(doc->import_path, "/home/user/notes.txt", (int)sizeof(doc->import_path));
    doc->page_size = 0; /* A4 */
    doc->page_count = 3;
    doc->cur_page = 0;
    doc->zoom_mode = 0;
    doc->scroll_y = 0;

    /* Page 1: Executive Overview */
    PdfPage *p0 = &doc->pages[0];
    page_clear(p0);
    ag_scpy(p0->title, "VibeOS Portable Document", PDF_TITLE_CAP);
    p0->has_banner = 1;
    p0->has_footer = 1;
    p0->has_graphic = 1;
    p0->accent_idx = 0;
    page_add_line(p0, "# Executive Overview");
    page_add_line(p0, "PDFCraft is a native x86-64 ELF64 document studio");
    page_add_line(p0, "running in Ring-3 userland on VibeOS. It combines");
    page_add_line(p0, "live multi-page typesetting with a real PDF 1.4");
    page_add_line(p0, "generator written in freestanding C with zero libc.");
    page_add_line(p0, "");
    page_add_line(p0, "# Studio Capabilities");
    page_add_line(p0, "* Up to 8 pages with click-to-jump thumbnail strip");
    page_add_line(p0, "* Crisp A4 (595x842pt) & Letter (612x792pt) modes");
    page_add_line(p0, "* Fit Page and 100% scrollable canvas preview");
    page_add_line(p0, "* Per-page accent banners, vector boxes & footers");
    page_add_line(p0, "* Plain text / Markdown import with pagination");
    page_add_line(p0, "* Direct export to /home/user/document.pdf");
    page_add_line(p0, "---");
    page_add_line(p0, "Click Export PDF 1.4 or press S to generate a PDF.");

    /* Page 2: PDF 1.4 Technical Architecture */
    PdfPage *p1 = &doc->pages[1];
    page_clear(p1);
    ag_scpy(p1->title, "PDF 1.4 Architecture & Objects", PDF_TITLE_CAP);
    p1->has_banner = 1;
    p1->has_footer = 1;
    p1->has_graphic = 1;
    p1->accent_idx = 1;
    page_add_line(p1, "# Standards-Compliant File Layout");
    page_add_line(p1, "Each exported file follows ISO PDF 1.4 with exact");
    page_add_line(p1, "byte-offset cross-referencing and Type1 core fonts.");
    page_add_line(p1, "");
    page_add_line(p1, "# Indirect Object Table");
    page_add_line(p1, "* Obj 1 : /Type /Catalog referencing /Pages root");
    page_add_line(p1, "* Obj 2 : /Type /Pages with /Kids array & /Count");
    page_add_line(p1, "* Obj 3 : /Type /Font /Type1 /BaseFont /Helvetica");
    page_add_line(p1, "* Obj 4 : /Type /Font /Type1 /Helvetica-Bold");
    page_add_line(p1, "* Obj 5 : /Info document metadata dictionary");
    page_add_line(p1, "* Pages : /Type /Page + vector/text content stream");
    page_add_line(p1, "");
    page_add_line(p1, "# Stream & XRef Verification");
    page_add_line(p1, "Content streams emit BT/ET, Tf, Td, Tj, rg, re f,");
    page_add_line(p1, "and S operators. All xref entries are exact 20-byte");
    page_add_line(p1, "records followed by trailer, startxref, and %%EOF.");

    /* Page 3: Workflow & Shortcuts */
    PdfPage *p2 = &doc->pages[2];
    page_clear(p2);
    ag_scpy(p2->title, "Workflow, Shortcuts & Notes", PDF_TITLE_CAP);
    p2->has_banner = 1;
    p2->has_footer = 1;
    p2->has_graphic = 0;
    p2->accent_idx = 2;
    page_add_line(p2, "# Interactive Workspace");
    page_add_line(p2, "Select thumbnails on the left, inspect the page in");
    page_add_line(p2, "the center, and edit layout options on the right.");
    page_add_line(p2, "");
    page_add_line(p2, "# Keyboard Shortcuts");
    page_add_line(p2, "* [ / ] or P / N : Previous or Next page (or 1..8)");
    page_add_line(p2, "* Z : Toggle Fit / 100% zoom (J / K scroll page)");
    page_add_line(p2, "* M : Toggle A4 / Letter page dimensions");
    page_add_line(p2, "* A / D : Add new page or Delete current page");
    page_add_line(p2, "* B / F / R : Toggle Banner, Footer, Vector Box");
    page_add_line(p2, "* C : Cycle page accent color theme");
    page_add_line(p2, "* T / E : Edit page title or Append body note");
    page_add_line(p2, "* I : Import & paginate /home/user/notes.txt");
    page_add_line(p2, "* S : Export PDF 1.4 to /home/user/document.pdf");
    page_add_line(p2, "* Q or Esc : Exit PDFCraft cleanly");
    page_add_line(p2, "---");
    page_add_line(p2, "Tip: Pass any text file as argv[1] to paginate it.");

    g_pdf_dirty = 1;
}

static int doc_add_page(PdfDoc *doc) {
    if (doc->page_count >= PDF_MAX_PAGES) {
        set_status("Limit reached: max 8 pages");
        return 0;
    }
    int ins = doc->cur_page + 1;
    for (int i = doc->page_count; i > ins; --i)
        vu_memcpy(&doc->pages[i], &doc->pages[i - 1], sizeof(PdfPage));

    PdfPage *p = &doc->pages[ins];
    page_clear(p);
    p->has_banner = doc->pages[doc->cur_page].has_banner;
    p->has_footer = doc->pages[doc->cur_page].has_footer;
    p->has_graphic = 0;
    p->accent_idx = (doc->pages[doc->cur_page].accent_idx + 1) % 6;

    ag_scpy(p->title, "Page ", PDF_TITLE_CAP);
    str_cat_u32(p->title, PDF_TITLE_CAP, (unsigned)(ins + 1));
    str_cat_n(p->title, PDF_TITLE_CAP, ": New Section");

    page_add_line(p, "# New Page Ready");
    page_add_line(p, "Use Edit Title (T) or Append Note (E) to author");
    page_add_line(p, "content directly on this page.");
    page_add_line(p, "");
    page_add_line(p, "* Toggle Banner, Footer, or Vector Box on right");
    page_add_line(p, "* Export anytime to /home/user/document.pdf");

    doc->page_count++;
    doc->cur_page = ins;
    doc->scroll_y = 0;
    g_pdf_dirty = 1;
    set_status("Added new page");
    return 1;
}

static int doc_delete_page(PdfDoc *doc) {
    if (doc->page_count <= 1) {
        set_status("Cannot delete the last remaining page");
        return 0;
    }
    int idx = doc->cur_page;
    for (int i = idx; i < doc->page_count - 1; ++i)
        vu_memcpy(&doc->pages[i], &doc->pages[i + 1], sizeof(PdfPage));
    doc->page_count--;
    if (doc->cur_page >= doc->page_count) doc->cur_page = doc->page_count - 1;
    doc->scroll_y = 0;
    g_pdf_dirty = 1;
    set_status("Deleted current page");
    return 1;
}

static const char *path_basename(const char *path) {
    const char *base = path;
    while (path && *path) {
        if (*path == '/') base = path + 1;
        ++path;
    }
    return (base && *base) ? base : "Imported Document";
}

static int is_hr_line(const char *s) {
    int n = 0;
    char ch = 0;
    while (*s == ' ') ++s;
    while (*s) {
        if (*s == '-' || *s == '=' || *s == '*') {
            if (!ch) ch = *s;
            if (*s != ch) return 0;
            ++n;
        } else if (*s != ' ') {
            return 0;
        }
        ++s;
    }
    return n >= 3;
}

static int doc_import_text_file(PdfDoc *doc, const char *path) {
    unsigned long sz = 0;
    char *raw = vu_read_all(path, &sz);
    if (!raw) {
        char msg[96];
        ag_scpy(msg, "Import failed: ", (int)sizeof(msg));
        str_cat_n(msg, (int)sizeof(msg), path);
        set_status(msg);
        return 0;
    }

    int saved_size = doc->page_size;
    int saved_zoom = doc->zoom_mode;
    vu_memset(doc->pages, 0, sizeof(doc->pages));
    ag_scpy(doc->doc_name, path_basename(path), PDF_DOCNAME_CAP);
    ag_scpy(doc->import_path, path, (int)sizeof(doc->import_path));
    doc->page_size = saved_size;
    doc->zoom_mode = saved_zoom;
    doc->cur_page = 0;
    doc->scroll_y = 0;

    int cur = 0;
    page_clear(&doc->pages[0]);
    ag_scpy(doc->pages[0].title, doc->doc_name, PDF_TITLE_CAP);
    doc->pages[0].has_banner = 1;
    doc->pages[0].has_footer = 1;
    doc->pages[0].has_graphic = 1;
    doc->pages[0].accent_idx = 0;

    unsigned long pos = 0;
    int max_lines_per_page = 16;

    while (pos < sz && cur < PDF_MAX_PAGES) {
        char line[256];
        int n = 0;
        while (pos < sz && raw[pos] != '\n' && raw[pos] != '\r') {
            char c = raw[pos++];
            if (c == '\t') {
                for (int t = 0; t < 2 && n < (int)sizeof(line) - 1; ++t) line[n++] = ' ';
            } else if ((unsigned char)c >= 32 && (unsigned char)c <= 126) {
                if (n < (int)sizeof(line) - 1) line[n++] = c;
            }
        }
        if (pos < sz && raw[pos] == '\r') ++pos;
        if (pos < sz && raw[pos] == '\n') ++pos;
        while (n > 0 && line[n - 1] == ' ') --n;
        line[n] = 0;

        /* Markdown top-level heading '# Title' */
        if (line[0] == '#' && (line[1] == ' ' || line[1] == '#')) {
            int h = 0;
            while (line[h] == '#') ++h;
            while (line[h] == ' ') ++h;
            const char *heading = line + h;
            if (h == 1 && heading[0]) {
                if (doc->pages[cur].line_count > 0 && cur + 1 < PDF_MAX_PAGES) {
                    cur++;
                    page_clear(&doc->pages[cur]);
                    doc->pages[cur].has_banner = 1;
                    doc->pages[cur].has_footer = 1;
                    doc->pages[cur].has_graphic = 0;
                    doc->pages[cur].accent_idx = cur % 6;
                }
                ag_scpy(doc->pages[cur].title, heading, PDF_TITLE_CAP);
                continue;
            }
        }

        if (doc->pages[cur].line_count >= max_lines_per_page) {
            if (cur + 1 >= PDF_MAX_PAGES) break;
            cur++;
            page_clear(&doc->pages[cur]);
            ag_scpy(doc->pages[cur].title, doc->doc_name, PDF_TITLE_CAP);
            str_cat_n(doc->pages[cur].title, PDF_TITLE_CAP, " (Cont. ");
            str_cat_u32(doc->pages[cur].title, PDF_TITLE_CAP, (unsigned)(cur + 1));
            str_cat_n(doc->pages[cur].title, PDF_TITLE_CAP, ")");
            doc->pages[cur].has_banner = 1;
            doc->pages[cur].has_footer = 1;
            doc->pages[cur].has_graphic = 0;
            doc->pages[cur].accent_idx = cur % 6;
        }

        if (n == 0) {
            if (doc->pages[cur].line_count > 0 &&
                doc->pages[cur].lines[doc->pages[cur].line_count - 1][0] != 0)
                page_add_line(&doc->pages[cur], "");
        } else if (is_hr_line(line)) {
            page_add_line(&doc->pages[cur], "---");
        } else {
            /* Word-wrap across page boundaries cleanly */
            int lpos = 0;
            while (lpos < n && cur < PDF_MAX_PAGES) {
                if (doc->pages[cur].line_count >= max_lines_per_page) {
                    if (cur + 1 >= PDF_MAX_PAGES) break;
                    cur++;
                    page_clear(&doc->pages[cur]);
                    ag_scpy(doc->pages[cur].title, doc->doc_name, PDF_TITLE_CAP);
                    str_cat_n(doc->pages[cur].title, PDF_TITLE_CAP, " (Cont. ");
                    str_cat_u32(doc->pages[cur].title, PDF_TITLE_CAP, (unsigned)(cur + 1));
                    str_cat_n(doc->pages[cur].title, PDF_TITLE_CAP, ")");
                    doc->pages[cur].has_banner = 1;
                    doc->pages[cur].has_footer = 1;
                    doc->pages[cur].has_graphic = 0;
                    doc->pages[cur].accent_idx = cur % 6;
                }
                int rem = n - lpos;
                if (rem <= PDF_WRAP_COLS) {
                    page_add_line(&doc->pages[cur], line + lpos);
                    break;
                }
                int cut = PDF_WRAP_COLS;
                while (cut > 12 && line[lpos + cut] != ' ') --cut;
                if (line[lpos + cut] != ' ') cut = PDF_WRAP_COLS;
                char seg[PDF_LINE_CAP];
                int k = 0;
                for (int i = 0; i < cut && k < PDF_LINE_CAP - 1; ++i)
                    seg[k++] = line[lpos + i];
                while (k > 0 && seg[k - 1] == ' ') --k;
                seg[k] = 0;
                page_add_line(&doc->pages[cur], seg);
                lpos += cut;
                while (lpos < n && line[lpos] == ' ') ++lpos;
            }
        }
    }

    if (doc->pages[0].line_count == 0)
        page_add_line(&doc->pages[0], "(Empty file imported)");

    doc->page_count = cur + 1;
    g_pdf_dirty = 1;

    char msg[96];
    ag_scpy(msg, "Imported ", (int)sizeof(msg));
    str_cat_n(msg, (int)sizeof(msg), path);
    str_cat_n(msg, (int)sizeof(msg), " (");
    str_cat_u32(msg, (int)sizeof(msg), (unsigned)doc->page_count);
    str_cat_n(msg, (int)sizeof(msg), doc->page_count == 1 ? " pg)" : " pgs)");
    set_status(msg);
    return 1;
}

/* ---------------------- REAL PDF 1.4 GENERATOR ---------------------- */

static void pdf_get_dims(const PdfDoc *doc, int *pw, int *ph) {
    if (doc->page_size == 0) {
        *pw = 595;
        *ph = 842;
    } else {
        *pw = 612;
        *ph = 792;
    }
}

static void pdf_build_page_stream(const PdfDoc *doc, int page_idx, PdfBuf *sb) {
    const PdfPage *pg = &doc->pages[page_idx];
    int W = 595, H = 842;
    pdf_get_dims(doc, &W, &H);
    int M = 48;
    int cw = W - 2 * M;
    unsigned accent = pdf_accents[pg->accent_idx % 6];
    unsigned accent_dark = ag_blend(accent, 0x000000u, 70);
    unsigned accent_tint = ag_blend(0xffffffu, accent, 28);

    /* Crisp white page fill */
    pdf_buf_puts(sb, "1.000 1.000 1.000 rg\n0 0 ");
    pdf_buf_puti(sb, W);
    pdf_buf_putc(sb, ' ');
    pdf_buf_puti(sb, H);
    pdf_buf_puts(sb, " re f\n");

    int cur_y;
    if (pg->has_banner) {
        int bh = 86;
        int by = H - bh;
        /* Banner background */
        pdf_buf_rgb(sb, accent, "rg");
        pdf_buf_puts(sb, "0 ");
        pdf_buf_puti(sb, by);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, W);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, bh);
        pdf_buf_puts(sb, " re f\n");

        /* Darker accent bottom edge */
        pdf_buf_rgb(sb, accent_dark, "rg");
        pdf_buf_puts(sb, "0 ");
        pdf_buf_puti(sb, by - 4);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, W);
        pdf_buf_puts(sb, " 4 re f\n");

        /* Kicker line */
        char kicker[80];
        ag_scpy(kicker, "VIBEOS PDFCRAFT 1.4  |  PAGE ", (int)sizeof(kicker));
        str_cat_u32(kicker, (int)sizeof(kicker), (unsigned)(page_idx + 1));
        str_cat_n(kicker, (int)sizeof(kicker), " OF ");
        str_cat_u32(kicker, (int)sizeof(kicker), (unsigned)doc->page_count);
        pdf_buf_puts(sb, "0.860 0.940 1.000 rg\nBT /F1 9 Tf ");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, H - 28);
        pdf_buf_puts(sb, " Td ");
        pdf_buf_escaped(sb, kicker);
        pdf_buf_puts(sb, " Tj ET\n");

        /* Bold white title */
        pdf_buf_puts(sb, "1.000 1.000 1.000 rg\nBT /F2 20 Tf ");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, H - 62);
        pdf_buf_puts(sb, " Td ");
        pdf_buf_escaped(sb, pg->title[0] ? pg->title : "Untitled Page");
        pdf_buf_puts(sb, " Tj ET\n");

        cur_y = by - 34;
    } else {
        /* Clean minimalist typographic header */
        pdf_buf_rgb(sb, accent, "rg");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, H - 46);
        pdf_buf_puts(sb, " 44 4 re f\n");

        pdf_buf_puts(sb, "0.080 0.110 0.180 rg\nBT /F2 20 Tf ");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, H - 72);
        pdf_buf_puts(sb, " Td ");
        pdf_buf_escaped(sb, pg->title[0] ? pg->title : "Untitled Page");
        pdf_buf_puts(sb, " Tj ET\n");

        pdf_buf_puts(sb, "0.820 0.860 0.910 RG 1 w ");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, H - 84);
        pdf_buf_puts(sb, " m ");
        pdf_buf_puti(sb, W - M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, H - 84);
        pdf_buf_puts(sb, " l S\n");

        cur_y = H - 114;
    }

    /* Optional Vector Callout Box & Accent Rule */
    if (pg->has_graphic) {
        int box_h = 54;
        int box_y = cur_y - box_h + 10;

        /* Soft tinted callout fill */
        pdf_buf_rgb(sb, accent_tint, "rg");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_y);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, cw);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_h);
        pdf_buf_puts(sb, " re f\n");

        /* Crisp frame border */
        pdf_buf_puts(sb, "0.780 0.830 0.890 RG 0.8 w ");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_y);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, cw);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_h);
        pdf_buf_puts(sb, " re S\n");

        /* Solid left accent bar */
        pdf_buf_rgb(sb, accent, "rg");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_y);
        pdf_buf_puts(sb, " 4 ");
        pdf_buf_puti(sb, box_h);
        pdf_buf_puts(sb, " re f\n");

        /* Callout text */
        pdf_buf_rgb(sb, accent, "rg");
        pdf_buf_puts(sb, "BT /F2 10 Tf ");
        pdf_buf_puti(sb, M + 14);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_y + 34);
        pdf_buf_puts(sb, " Td (DOCUMENT OVERVIEW & VECTOR PANEL) Tj ET\n");

        char meta[96];
        ag_scpy(meta, "Doc: ", (int)sizeof(meta));
        str_cat_n(meta, (int)sizeof(meta), doc->doc_name);
        str_cat_n(meta, (int)sizeof(meta), "  |  Format: ");
        str_cat_n(meta, (int)sizeof(meta), doc->page_size == 0 ? "A4 (595x842pt)" : "Letter (612x792pt)");
        str_cat_n(meta, (int)sizeof(meta), "  |  Theme: ");
        str_cat_n(meta, (int)sizeof(meta), pdf_accent_names[pg->accent_idx % 6]);

        pdf_buf_puts(sb, "0.280 0.340 0.430 rg\nBT /F1 9 Tf ");
        pdf_buf_puti(sb, M + 14);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, box_y + 16);
        pdf_buf_puts(sb, " Td ");
        pdf_buf_escaped(sb, meta);
        pdf_buf_puts(sb, " Tj ET\n");

        cur_y = box_y - 26;
    }

    /* Body Text Lines */
    int min_y = pg->has_footer ? 72 : 48;
    for (int i = 0; i < pg->line_count && cur_y >= min_y; ++i) {
        const char *ln = pg->lines[i];
        if (ln[0] == 0) {
            cur_y -= 12;
            continue;
        }
        if (is_hr_line(ln)) {
            pdf_buf_rgb(sb, accent, "rg");
            pdf_buf_puti(sb, M);
            pdf_buf_putc(sb, ' ');
            pdf_buf_puti(sb, cur_y + 2);
            pdf_buf_puts(sb, " 24 2 re f\n");
            pdf_buf_puts(sb, "0.820 0.860 0.910 RG 0.75 w ");
            pdf_buf_puti(sb, M + 28);
            pdf_buf_putc(sb, ' ');
            pdf_buf_puti(sb, cur_y + 3);
            pdf_buf_puts(sb, " m ");
            pdf_buf_puti(sb, W - M);
            pdf_buf_putc(sb, ' ');
            pdf_buf_puti(sb, cur_y + 3);
            pdf_buf_puts(sb, " l S\n");
            cur_y -= 18;
            continue;
        }
        if (ln[0] == '#' && (ln[1] == ' ' || ln[1] == '#')) {
            int h = 0;
            while (ln[h] == '#') ++h;
            while (ln[h] == ' ') ++h;
            pdf_buf_rgb(sb, accent, "rg");
            pdf_buf_puts(sb, "BT /F2 13 Tf ");
            pdf_buf_puti(sb, M);
            pdf_buf_putc(sb, ' ');
            pdf_buf_puti(sb, cur_y);
            pdf_buf_puts(sb, " Td ");
            pdf_buf_escaped(sb, ln + h);
            pdf_buf_puts(sb, " Tj ET\n");
            cur_y -= 20;
            continue;
        }
        if ((ln[0] == '*' || ln[0] == '-') && ln[1] == ' ') {
            /* Crisp vector bullet */
            pdf_buf_rgb(sb, accent, "rg");
            pdf_buf_puti(sb, M + 4);
            pdf_buf_putc(sb, ' ');
            pdf_buf_puti(sb, cur_y + 2);
            pdf_buf_puts(sb, " 4 4 re f\n");

            pdf_buf_puts(sb, "0.140 0.170 0.230 rg\nBT /F1 11 Tf ");
            pdf_buf_puti(sb, M + 16);
            pdf_buf_putc(sb, ' ');
            pdf_buf_puti(sb, cur_y);
            pdf_buf_puts(sb, " Td ");
            pdf_buf_escaped(sb, ln + 2);
            pdf_buf_puts(sb, " Tj ET\n");
            cur_y -= 18;
            continue;
        }

        pdf_buf_puts(sb, "0.140 0.170 0.230 rg\nBT /F1 11 Tf ");
        pdf_buf_puti(sb, M);
        pdf_buf_putc(sb, ' ');
        pdf_buf_puti(sb, cur_y);
        pdf_buf_puts(sb, " Td ");
        pdf_buf_escaped(sb, ln);
        pdf_buf_puts(sb, " Tj ET\n");
        cur_y -= 18;
    }

    /* Optional Footer & Page Number */
    if (pg->has_footer) {
        pdf_buf_puts(sb, "0.820 0.860 0.910 RG 0.75 w ");
        pdf_buf_puti(sb, M);
        pdf_buf_puts(sb, " 48 m ");
        pdf_buf_puti(sb, W - M);
        pdf_buf_puts(sb, " 48 l S\n");

        pdf_buf_puts(sb, "0.420 0.480 0.570 rg\nBT /F1 9 Tf ");
        pdf_buf_puti(sb, M);
        pdf_buf_puts(sb, " 32 Td ");
        pdf_buf_escaped(sb, doc->doc_name);
        pdf_buf_puts(sb, " Tj ET\n");

        char pnum[32];
        ag_scpy(pnum, "Page ", (int)sizeof(pnum));
        str_cat_u32(pnum, (int)sizeof(pnum), (unsigned)(page_idx + 1));
        str_cat_n(pnum, (int)sizeof(pnum), " of ");
        str_cat_u32(pnum, (int)sizeof(pnum), (unsigned)doc->page_count);

        pdf_buf_rgb(sb, accent, "rg");
        pdf_buf_puts(sb, "BT /F2 9 Tf ");
        pdf_buf_puti(sb, W - M - 58);
        pdf_buf_puts(sb, " 32 Td ");
        pdf_buf_escaped(sb, pnum);
        pdf_buf_puts(sb, " Tj ET\n");
    }
}

/* Generates a full, valid %PDF-1.4 file into out_mem[0..out_cap).
 * Returns byte length on success, or 0 on overflow/error. */
static unsigned pdf_generate(const PdfDoc *doc, unsigned char *out_mem, unsigned out_cap) {
    if (!doc || doc->page_count < 1 || doc->page_count > PDF_MAX_PAGES) return 0;

    PdfBuf out;
    pdf_buf_init(&out, out_mem, out_cap);

    int n_pages = doc->page_count;
    int total_objs = 5 + n_pages * 2;
    unsigned obj_off[PDF_MAX_OBJS + 1];
    vu_memset(obj_off, 0, sizeof(obj_off));

    int W = 595, H = 842;
    pdf_get_dims(doc, &W, &H);

    /* PDF 1.4 Header */
    pdf_buf_puts(&out, "%PDF-1.4\n% Generated by VibeOS PDFCraft 1.4\n");

    /* Object 1: Catalog */
    obj_off[1] = out.len;
    pdf_buf_puts(&out, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");

    /* Object 2: Pages Tree */
    obj_off[2] = out.len;
    pdf_buf_puts(&out, "2 0 obj\n<< /Type /Pages /Kids [");
    for (int i = 0; i < n_pages; ++i) {
        pdf_buf_putc(&out, ' ');
        pdf_buf_puti(&out, 6 + i * 2);
        pdf_buf_puts(&out, " 0 R");
    }
    pdf_buf_puts(&out, " ] /Count ");
    pdf_buf_puti(&out, n_pages);
    pdf_buf_puts(&out, " >>\nendobj\n");

    /* Object 3: Type1 Font Regular (Helvetica) */
    obj_off[3] = out.len;
    pdf_buf_puts(&out,
        "3 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica "
        "/Encoding /WinAnsiEncoding >>\nendobj\n");

    /* Object 4: Type1 Font Bold (Helvetica-Bold) */
    obj_off[4] = out.len;
    pdf_buf_puts(&out,
        "4 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold "
        "/Encoding /WinAnsiEncoding >>\nendobj\n");

    /* Object 5: Document Info */
    obj_off[5] = out.len;
    pdf_buf_puts(&out, "5 0 obj\n<< /Title ");
    pdf_buf_escaped(&out, doc->doc_name);
    pdf_buf_puts(&out, " /Author ");
    pdf_buf_escaped(&out, doc->author);
    pdf_buf_puts(&out, " /Creator (PDFCraft 1.4) /Producer (VibeOS ELF64) >>\nendobj\n");

    /* Per-page Page & Content Stream objects */
    for (int i = 0; i < n_pages; ++i) {
        int page_obj = 6 + i * 2;
        int stream_obj = 7 + i * 2;

        /* Page object */
        obj_off[page_obj] = out.len;
        pdf_buf_puti(&out, page_obj);
        pdf_buf_puts(&out, " 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 ");
        pdf_buf_puti(&out, W);
        pdf_buf_putc(&out, ' ');
        pdf_buf_puti(&out, H);
        pdf_buf_puts(&out, " ] /Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> /Contents ");
        pdf_buf_puti(&out, stream_obj);
        pdf_buf_puts(&out, " 0 R >>\nendobj\n");

        /* Build content stream in scratch buffer so /Length is exact */
        PdfBuf sb;
        pdf_buf_init(&sb, g_pdf_stream, PDF_STREAM_CAP);
        pdf_build_page_stream(doc, i, &sb);
        if (sb.overflow) return 0;

        /* Content stream object */
        obj_off[stream_obj] = out.len;
        pdf_buf_puti(&out, stream_obj);
        pdf_buf_puts(&out, " 0 obj\n<< /Length ");
        pdf_buf_putu(&out, sb.len);
        pdf_buf_puts(&out, " >>\nstream\n");
        pdf_buf_write(&out, sb.data, sb.len);
        pdf_buf_puts(&out, "\nendstream\nendobj\n");
    }

    /* Cross-reference table (exact 20-byte entries per PDF 1.4 sec 3.4.3) */
    unsigned xref_offset = out.len;
    pdf_buf_puts(&out, "xref\n0 ");
    pdf_buf_puti(&out, total_objs + 1);
    pdf_buf_putc(&out, '\n');
    pdf_buf_puts(&out, "0000000000 65535 f \n");
    for (int id = 1; id <= total_objs; ++id) {
        pdf_buf_pad10(&out, obj_off[id]);
        pdf_buf_puts(&out, " 00000 n \n");
    }

    /* Trailer, startxref, %%EOF */
    pdf_buf_puts(&out, "trailer\n<< /Size ");
    pdf_buf_puti(&out, total_objs + 1);
    pdf_buf_puts(&out, " /Root 1 0 R /Info 5 0 R >>\nstartxref\n");
    pdf_buf_putu(&out, xref_offset);
    pdf_buf_puts(&out, "\n%%EOF\n");

    if (out.overflow) return 0;
    return out.len;
}

static unsigned refresh_pdf_size(const PdfDoc *doc) {
    if (g_pdf_dirty) {
        g_cached_pdf_size = pdf_generate(doc, g_pdf_out, PDF_OUT_CAP);
        g_pdf_dirty = 0;
    }
    return g_cached_pdf_size;
}

/* Export PDF to /home/user/document.pdf (with automatic -2..-99 suffix if
 * VibeFS refuses overwrite with -VIBE_EEXIST). */
static long export_pdf_interactive(const PdfDoc *doc, char *saved_path, int saved_cap) {
    unsigned len = pdf_generate(doc, g_pdf_out, PDF_OUT_CAP);
    if (len == 0) return -VIBE_ENOSPC;
    g_cached_pdf_size = len;
    g_pdf_dirty = 0;

    const char *base = "/home/user/document.pdf";
    long rc = vibe_save_file(base, g_pdf_out, len);
    if (rc >= 0) {
        ag_scpy(saved_path, base, saved_cap);
        return (long)len;
    }
    if (rc == -VIBE_EEXIST) {
        for (unsigned n = 2; n <= 99u; ++n) {
            char alt[64];
            ag_scpy(alt, "/home/user/document-", (int)sizeof(alt));
            str_cat_u32(alt, (int)sizeof(alt), n);
            str_cat_n(alt, (int)sizeof(alt), ".pdf");
            rc = vibe_save_file(alt, g_pdf_out, len);
            if (rc >= 0) {
                ag_scpy(saved_path, alt, saved_cap);
                return (long)len;
            }
            if (rc != -VIBE_EEXIST) return rc;
        }
    }
    return rc;
}

/* ---------------------- PDF 1.4 Self-Verification ---------------------- */

static int mem_find_str(const unsigned char *hay, unsigned hlen, const char *needle) {
    unsigned nlen = (unsigned)vu_strlen(needle);
    if (nlen == 0 || nlen > hlen) return -1;
    for (unsigned i = 0; i <= hlen - nlen; ++i) {
        if (vu_memcmp(hay + i, needle, nlen) == 0) return (int)i;
    }
    return -1;
}

static int parse_u32_at(const unsigned char *buf, unsigned len, unsigned pos, unsigned *out) {
    if (pos >= len || buf[pos] < '0' || buf[pos] > '9') return 0;
    unsigned v = 0;
    while (pos < len && buf[pos] >= '0' && buf[pos] <= '9') {
        v = v * 10u + (unsigned)(buf[pos] - '0');
        ++pos;
    }
    *out = v;
    return 1;
}

static int verify_pdf_buffer(const unsigned char *buf, unsigned len, const char **err_out) {
    if (len < 64u || vu_memcmp(buf, "%PDF-1.4\n", 9u) != 0) {
        *err_out = "missing %PDF-1.4 header";
        return 0;
    }
    if (mem_find_str(buf, len, "/Type /Catalog") < 0 ||
        mem_find_str(buf, len, "/Type /Pages") < 0 ||
        mem_find_str(buf, len, "/Type /Page") < 0) {
        *err_out = "missing catalog or page tree";
        return 0;
    }
    if (mem_find_str(buf, len, "/BaseFont /Helvetica") < 0 ||
        mem_find_str(buf, len, "/BaseFont /Helvetica-Bold") < 0) {
        *err_out = "missing Type1 Helvetica fonts";
        return 0;
    }
    if (mem_find_str(buf, len, "xref") < 0) {
        *err_out = "missing xref";
        return 0;
    }
    int sx_pos = mem_find_str(buf, len, "startxref\n");
    if (sx_pos < 0) {
        *err_out = "missing startxref";
        return 0;
    }
    if (mem_find_str(buf, len, "%%EOF") < 0) {
        *err_out = "missing %%EOF";
        return 0;
    }

    /* Validate startxref pointer & every object byte offset in xref */
    unsigned xref_off = 0;
    if (!parse_u32_at(buf, len, (unsigned)sx_pos + 10u, &xref_off) ||
        xref_off + 5u > len ||
        vu_memcmp(buf + xref_off, "xref\n", 5u) != 0) {
        *err_out = "startxref offset mismatch";
        return 0;
    }
    unsigned p = xref_off + 5u;
    unsigned first_id = 0, count = 0;
    if (!parse_u32_at(buf, len, p, &first_id)) {
        *err_out = "bad xref subsection";
        return 0;
    }
    while (p < len && buf[p] != ' ' && buf[p] != '\n') ++p;
    if (p >= len || buf[p] != ' ') { *err_out = "bad xref count"; return 0; }
    ++p;
    if (!parse_u32_at(buf, len, p, &count) || count < 6u) {
        *err_out = "invalid xref count";
        return 0;
    }
    while (p < len && buf[p] != '\n') ++p;
    if (p >= len) { *err_out = "truncated xref"; return 0; }
    ++p;

    for (unsigned idx = 0; idx < count; ++idx) {
        if (p + 20u > len || buf[p + 19u] != '\n') {
            *err_out = "xref entry not 20 bytes";
            return 0;
        }
        if (idx > 0 && buf[p + 17u] == 'n') {
            unsigned off = 0;
            if (!parse_u32_at(buf, len, p, &off) || off >= xref_off) {
                *err_out = "invalid xref object offset";
                return 0;
            }
            char hdr[24];
            ag_int_str(hdr, (long)(first_id + idx));
            str_cat_n(hdr, (int)sizeof(hdr), " 0 obj\n");
            unsigned hlen = (unsigned)vu_strlen(hdr);
            if (off + hlen > len || vu_memcmp(buf + off, hdr, hlen) != 0) {
                *err_out = "xref offset does not match obj header";
                return 0;
            }
        }
        p += 20u;
    }
    return 1;
}

static int run_self_test(void) {
    doc_load_default(&g_doc);
    unsigned len = pdf_generate(&g_doc, g_pdf_out, PDF_OUT_CAP);
    if (len == 0) {
        vibe_print("pdfcraft: FAIL: pdf_generate returned 0\n");
        return 1;
    }
    const char *err = (const char *)0;
    if (!verify_pdf_buffer(g_pdf_out, len, &err)) {
        vibe_print("pdfcraft: FAIL: generated buffer: ");
        vibe_print(err);
        vibe_print("\n");
        return 1;
    }

    const char *test_path = "/home/user/pdfcraft-test.pdf";
    long rc = vibe_save_file(test_path, g_pdf_out, len);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("pdfcraft: FAIL: save /home/user/pdfcraft-test.pdf error ");
        vu_print_i64(rc);
        vibe_print("\n");
        return 1;
    }

    long rd = vibe_read_file(test_path, g_verify_buf, PDF_OUT_CAP);
    if (rd <= 0) {
        vibe_print("pdfcraft: FAIL: readback error ");
        vu_print_i64(rd);
        vibe_print("\n");
        return 1;
    }
    if (!verify_pdf_buffer(g_verify_buf, (unsigned)rd, &err)) {
        vibe_print("pdfcraft: FAIL: saved file invalid: ");
        vibe_print(err);
        vibe_print("\n");
        return 1;
    }
    if (rc >= 0 && ((unsigned)rd != len || vu_memcmp(g_verify_buf, g_pdf_out, len) != 0)) {
        vibe_print("pdfcraft: FAIL: readback mismatch\n");
        return 1;
    }

    vibe_print("pdfcraft: OK\n");
    return 0;
}

/* ---------------------- Clipped Canvas Primitives ---------------------- */

static void clip_px(const ClipBox *c, int x, int y, unsigned rgb) {
    if (x >= c->x0 && x < c->x1 && y >= c->y0 && y < c->y1)
        ag_px(x, y, rgb);
}

static void clip_rect(const ClipBox *c, int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, c->x0);
    int y0 = ag_max(y, c->y0);
    int x1 = ag_min(x + w, c->x1);
    int y1 = ag_min(y + h, c->y1);
    if (x0 >= x1 || y0 >= y1) return;
    ag_rect(x0, y0, x1 - x0, y1 - y0, rgb);
}

static void clip_frame(const ClipBox *c, int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    clip_rect(c, x, y, w, 1, rgb);
    clip_rect(c, x, y + h - 1, w, 1, rgb);
    clip_rect(c, x, y, 1, h, rgb);
    clip_rect(c, x + w - 1, y, 1, h, rgb);
}

static void clip_char5x7(const ClipBox *c, int x, int y, char ch, unsigned rgb, int bold) {
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126) return;
    const unsigned char *col = ag_font5x7[uc - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                clip_px(c, x + i, y + j, rgb);
                if (bold) clip_px(c, x + i + 1, y + j, rgb);
            }
        }
    }
}

static void clip_text5x7(const ClipBox *c, int x, int y, int max_w,
                         const char *s, unsigned rgb, int bold) {
    if (!s || max_w < 6) return;
    int step = bold ? 7 : 6;
    int x_end = x + max_w - step;
    while (*s && x <= x_end) {
        clip_char5x7(c, x, y, *s++, rgb, bold);
        x += step;
    }
}

static void clip_char3x5(const ClipBox *c, int x, int y, char ch, unsigned rgb) {
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126) return;
    unsigned short glyph = pdf_font3x5[uc - 32];
    for (int row = 0; row < 5; ++row) {
        unsigned bits = (glyph >> ((4 - row) * 3)) & 7u;
        if (bits & 4u) clip_px(c, x + 0, y + row, rgb);
        if (bits & 2u) clip_px(c, x + 1, y + row, rgb);
        if (bits & 1u) clip_px(c, x + 2, y + row, rgb);
    }
}

static void clip_text3x5(const ClipBox *c, int x, int y, int max_w,
                         const char *s, unsigned rgb, int bold) {
    if (!s || max_w < 4) return;
    int x_end = x + max_w - 3;
    while (*s && x <= x_end) {
        clip_char3x5(c, x, y, *s, rgb);
        if (bold) clip_char3x5(c, x + 1, y, *s, rgb);
        ++s;
        x += 4;
    }
}

/* ---------------------- Studio UI Rendering ---------------------- */

static void draw_thumbnail_strip(PdfDoc *doc, int clicked, int mx, int my, int *changed) {
    /* Left Panel: x = 0..99, y = 24..341 */
    ag_panel(0, 24, 100, 318, AG_PANEL, AG_BORDER);

    char hdr[20];
    ag_scpy(hdr, "PAGES ", (int)sizeof(hdr));
    str_cat_u32(hdr, (int)sizeof(hdr), (unsigned)doc->page_count);
    str_cat_n(hdr, (int)sizeof(hdr), "/8");
    ag_text(6, 30, hdr, AG_MUTED);

    if (ag_button(78, 27, 17, 13, "+", 0, AG_ACCENT, clicked, mx, my)) {
        if (doc_add_page(doc)) *changed = 1;
    }
    ag_rect(4, 42, 92, 1, AG_BORDER);

    /* 2 columns x 4 rows fits all 8 page thumbnails cleanly */
    for (int i = 0; i < PDF_MAX_PAGES; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int cx = 5 + col * 46;
        int cy = 47 + row * 72;
        int cw = 44;
        int ch = 68;

        if (i < doc->page_count) {
            const PdfPage *pg = &doc->pages[i];
            int sel = (i == doc->cur_page);
            unsigned accent = pdf_accents[pg->accent_idx % 6];

            /* Card container */
            unsigned card_bg = sel ? ag_blend(AG_PANEL2, AG_ACCENT, 65) : AG_WELL;
            unsigned card_bd = sel ? AG_ACCENT : AG_BORDER;
            ag_panel(cx, cy, cw, ch, card_bg, card_bd);

            /* White miniature paper sheet */
            int px = cx + 4;
            int py = cy + 3;
            int pw = 36;
            int ph = (doc->page_size == 0) ? 50 : 46;
            ag_rect(px + 1, py + 1, pw, ph, 0x05070bu);
            ag_rect(px, py, pw, ph, 0xfafcffu);

            int ty = py + 3;
            if (pg->has_banner) {
                ag_rect(px, py, pw, 8, accent);
                ag_rect(px + 3, py + 4, 20, 1, 0xffffffu);
                ty = py + 11;
            } else {
                ag_rect(px + 3, py + 3, 10, 1, accent);
                ag_rect(px + 3, py + 6, 24, 2, 0x1e293bu);
                ty = py + 11;
            }
            if (pg->has_graphic) {
                ag_rect(px + 3, ty, pw - 6, 7, ag_blend(0xffffffu, accent, 38));
                ag_rect(px + 3, ty, 2, 7, accent);
                ty += 10;
            }

            /* Mini text lines proportional to real line lengths */
            int max_y = pg->has_footer ? (py + ph - 7) : (py + ph - 3);
            for (int l = 0; l < pg->line_count && ty < max_y; ++l) {
                int sl = ag_slen(pg->lines[l]);
                if (sl == 0) { ty += 2; continue; }
                int lw = (sl * (pw - 6)) / 56;
                if (lw < 4) lw = 4;
                if (lw > pw - 6) lw = pw - 6;
                unsigned lc = (pg->lines[l][0] == '#') ? accent : 0x94a3b8u;
                ag_rect(px + 3, ty, lw, 1, lc);
                ty += 2;
            }

            if (pg->has_footer) {
                ag_rect(px + 3, py + ph - 5, pw - 6, 1, 0xcbd5e1u);
                ag_rect(px + pw - 9, py + ph - 3, 6, 1, accent);
            }

            /* Page number badge */
            char ptag[8];
            ptag[0] = 'P';
            ag_int_str(ptag + 1, i + 1);
            ag_text(cx + 16, cy + ch - 10, ptag, sel ? 0xffffffu : AG_MUTED);

            if (clicked && ag_hit(mx, my, cx, cy, cw, ch)) {
                doc->cur_page = i;
                doc->scroll_y = 0;
                *changed = 1;
            }
        } else if (i == doc->page_count) {
            /* Subtle clickable "+ New" slot right after the last page */
            ag_panel(cx, cy, cw, ch, 0x121824u, AG_BORDER);
            ag_text(cx + 19, cy + 24, "+", AG_MUTED);
            ag_text(cx + 13, cy + 36, "Add", AG_MUTED);
            if (clicked && ag_hit(mx, my, cx, cy, cw, ch)) {
                if (doc_add_page(doc)) *changed = 1;
            }
        }
    }
}

static void draw_page_canvas(PdfDoc *doc, int clicked, int mx, int my, int *changed) {
    /* Center Viewport: x = 100..475 (w=376), y = 24..341 (h=318) */
    int vx = 100, vy = 24, vw = 376, vh = 318;
    ag_rect(vx, vy, vw, vh, AG_WELL);

    /* Subtle dark studio dot grid in workspace backdrop */
    for (int gy = vy + 12; gy < vy + vh - 4; gy += 16)
        for (int gx = vx + 12; gx < vx + vw - 4; gx += 16)
            ag_px(gx, gy, 0x162032u);

    const PdfPage *pg = &doc->pages[doc->cur_page];
    unsigned accent = pdf_accents[pg->accent_idx % 6];
    unsigned accent_dark = ag_blend(accent, 0x000000u, 70);
    unsigned accent_tint = ag_blend(0xffffffu, accent, 28);

    ClipBox clip;
    clip.x0 = vx + 2;
    clip.y0 = vy + 2;
    clip.x1 = vx + vw - (doc->zoom_mode ? 16 : 2);
    clip.y1 = vy + vh - 2;

    int pw, ph, px, py;
    if (doc->zoom_mode == 0) {
        /* Fit Page mode */
        ph = 302;
        pw = (doc->page_size == 0) ? 214 : 234;
        px = vx + (vw - pw) / 2;
        py = vy + (vh - ph) / 2;
        doc->scroll_y = 0;
    } else {
        /* 100% Zoom scrollable mode */
        pw = 348;
        ph = (doc->page_size == 0) ? 492 : 450;
        int max_scroll = ph - (vh - 16);
        if (max_scroll < 0) max_scroll = 0;
        doc->scroll_y = ag_clamp(doc->scroll_y, 0, max_scroll);
        px = vx + ((vw - 14) - pw) / 2;
        py = vy + 8 - doc->scroll_y;
    }

    /* Soft paper drop shadow + crisp white sheet */
    clip_rect(&clip, px + 4, py + 4, pw, ph, 0x05070cu);
    clip_rect(&clip, px, py, pw, ph, 0xffffffu);
    clip_frame(&clip, px, py, pw, ph, 0xcbd5e1u);

    if (doc->zoom_mode == 0) {
        /* ---------- FIT MODE RENDERING (3x5 body + 5x7 title) ---------- */
        int m = 10;
        int tw = pw - 2 * m;
        int cur_y;

        if (pg->has_banner) {
            int bh = 32;
            clip_rect(&clip, px, py, pw, bh, accent);
            clip_rect(&clip, px, py + bh, pw, 2, accent_dark);

            char kick[48];
            ag_scpy(kick, "PDFCRAFT 1.4  |  PAGE ", (int)sizeof(kick));
            str_cat_u32(kick, (int)sizeof(kick), (unsigned)(doc->cur_page + 1));
            str_cat_n(kick, (int)sizeof(kick), "/");
            str_cat_u32(kick, (int)sizeof(kick), (unsigned)doc->page_count);
            clip_text3x5(&clip, px + m, py + 5, tw, kick, 0xdbeafeu, 0);
            clip_text5x7(&clip, px + m, py + 15, tw,
                         pg->title[0] ? pg->title : "Untitled Page", 0xffffffu, 0);
            cur_y = py + bh + 11;
        } else {
            clip_rect(&clip, px + m, py + 11, 20, 2, accent);
            clip_text5x7(&clip, px + m, py + 17, tw,
                         pg->title[0] ? pg->title : "Untitled Page", 0x141c2eu, 0);
            clip_rect(&clip, px + m, py + 28, tw, 1, 0xd1dae6u);
            cur_y = py + 36;
        }

        if (pg->has_graphic) {
            int bh = 24;
            clip_rect(&clip, px + m, cur_y, tw, bh, accent_tint);
            clip_frame(&clip, px + m, cur_y, tw, bh, 0xc7d2e0u);
            clip_rect(&clip, px + m, cur_y, 2, bh, accent);
            clip_text3x5(&clip, px + m + 6, cur_y + 4, tw - 10,
                         "DOCUMENT OVERVIEW & VECTOR PANEL", accent, 0);
            char meta[64];
            ag_scpy(meta, doc->doc_name, (int)sizeof(meta));
            str_cat_n(meta, (int)sizeof(meta), doc->page_size == 0 ? " | A4" : " | Letter");
            str_cat_n(meta, (int)sizeof(meta), " | PDF 1.4");
            clip_text3x5(&clip, px + m + 6, cur_y + 13, tw - 10, meta, 0x475569u, 0);
            cur_y += bh + 9;
        }

        int bot_limit = pg->has_footer ? (py + ph - 22) : (py + ph - 10);
        for (int i = 0; i < pg->line_count && cur_y + 6 <= bot_limit; ++i) {
            const char *ln = pg->lines[i];
            if (ln[0] == 0) {
                cur_y += 5;
                continue;
            }
            if (is_hr_line(ln)) {
                clip_rect(&clip, px + m, cur_y + 2, 12, 1, accent);
                clip_rect(&clip, px + m + 14, cur_y + 2, tw - 14, 1, 0xd1dae6u);
                cur_y += 7;
                continue;
            }
            if (ln[0] == '#' && (ln[1] == ' ' || ln[1] == '#')) {
                int h = 0;
                while (ln[h] == '#') ++h;
                while (ln[h] == ' ') ++h;
                clip_text3x5(&clip, px + m, cur_y, tw, ln + h, accent, 1);
                cur_y += 8;
                continue;
            }
            if ((ln[0] == '*' || ln[0] == '-') && ln[1] == ' ') {
                clip_rect(&clip, px + m + 1, cur_y + 1, 2, 2, accent);
                clip_text3x5(&clip, px + m + 6, cur_y, tw - 6, ln + 2, 0x242c3bu, 0);
                cur_y += 7;
                continue;
            }
            clip_text3x5(&clip, px + m, cur_y, tw, ln, 0x242c3bu, 0);
            cur_y += 7;
        }

        if (pg->has_footer) {
            int fy = py + ph - 16;
            clip_rect(&clip, px + m, fy, tw, 1, 0xd1dae6u);
            clip_text3x5(&clip, px + m, fy + 5, tw - 46, doc->doc_name, 0x64748bu, 0);
            char pnum[20];
            ag_scpy(pnum, "Page ", (int)sizeof(pnum));
            str_cat_u32(pnum, (int)sizeof(pnum), (unsigned)(doc->cur_page + 1));
            str_cat_n(pnum, (int)sizeof(pnum), "/");
            str_cat_u32(pnum, (int)sizeof(pnum), (unsigned)doc->page_count);
            int nw = ag_slen(pnum) * 4;
            clip_text3x5(&clip, px + pw - m - nw, fy + 5, nw + 4, pnum, accent, 0);
        }
    } else {
        /* ---------- 100% ZOOM RENDERING (Crisp 5x7 typography) ---------- */
        int m = 16;
        int tw = pw - 2 * m;
        int cur_y;

        if (pg->has_banner) {
            int bh = 52;
            clip_rect(&clip, px, py, pw, bh, accent);
            clip_rect(&clip, px, py + bh, pw, 3, accent_dark);

            char kick[64];
            ag_scpy(kick, "VIBEOS PDFCRAFT 1.4  |  PAGE ", (int)sizeof(kick));
            str_cat_u32(kick, (int)sizeof(kick), (unsigned)(doc->cur_page + 1));
            str_cat_n(kick, (int)sizeof(kick), " OF ");
            str_cat_u32(kick, (int)sizeof(kick), (unsigned)doc->page_count);
            clip_text3x5(&clip, px + m, py + 10, tw, kick, 0xdbeafeu, 0);
            clip_text5x7(&clip, px + m, py + 26, tw,
                         pg->title[0] ? pg->title : "Untitled Page", 0xffffffu, 1);
            cur_y = py + bh + 18;
        } else {
            clip_rect(&clip, px + m, py + 16, 30, 3, accent);
            clip_text5x7(&clip, px + m, py + 26, tw,
                         pg->title[0] ? pg->title : "Untitled Page", 0x141c2eu, 1);
            clip_rect(&clip, px + m, py + 41, tw, 1, 0xd1dae6u);
            cur_y = py + 54;
        }

        if (pg->has_graphic) {
            int bh = 36;
            clip_rect(&clip, px + m, cur_y, tw, bh, accent_tint);
            clip_frame(&clip, px + m, cur_y, tw, bh, 0xc7d2e0u);
            clip_rect(&clip, px + m, cur_y, 3, bh, accent);
            clip_text5x7(&clip, px + m + 10, cur_y + 7, tw - 16,
                         "DOCUMENT OVERVIEW & VECTOR PANEL", accent, 0);
            char meta[80];
            ag_scpy(meta, "Doc: ", (int)sizeof(meta));
            str_cat_n(meta, (int)sizeof(meta), doc->doc_name);
            str_cat_n(meta, (int)sizeof(meta), doc->page_size == 0 ? " | A4" : " | Letter");
            str_cat_n(meta, (int)sizeof(meta), " | PDF 1.4");
            clip_text3x5(&clip, px + m + 10, cur_y + 21, tw - 16, meta, 0x475569u, 0);
            cur_y += bh + 14;
        }

        int bot_limit = pg->has_footer ? (py + ph - 34) : (py + ph - 16);
        for (int i = 0; i < pg->line_count && cur_y + 8 <= bot_limit; ++i) {
            const char *ln = pg->lines[i];
            if (ln[0] == 0) {
                cur_y += 8;
                continue;
            }
            if (is_hr_line(ln)) {
                clip_rect(&clip, px + m, cur_y + 4, 18, 2, accent);
                clip_rect(&clip, px + m + 22, cur_y + 4, tw - 22, 1, 0xd1dae6u);
                cur_y += 12;
                continue;
            }
            if (ln[0] == '#' && (ln[1] == ' ' || ln[1] == '#')) {
                int h = 0;
                while (ln[h] == '#') ++h;
                while (ln[h] == ' ') ++h;
                clip_text5x7(&clip, px + m, cur_y, tw, ln + h, accent, 1);
                cur_y += 13;
                continue;
            }
            if ((ln[0] == '*' || ln[0] == '-') && ln[1] == ' ') {
                clip_rect(&clip, px + m + 2, cur_y + 2, 3, 3, accent);
                clip_text5x7(&clip, px + m + 10, cur_y, tw - 10, ln + 2, 0x242c3bu, 0);
                cur_y += 12;
                continue;
            }
            clip_text5x7(&clip, px + m, cur_y, tw, ln, 0x242c3bu, 0);
            cur_y += 12;
        }

        if (pg->has_footer) {
            int fy = py + ph - 26;
            clip_rect(&clip, px + m, fy, tw, 1, 0xd1dae6u);
            clip_text5x7(&clip, px + m, fy + 8, tw - 76, doc->doc_name, 0x64748bu, 0);
            char pnum[24];
            ag_scpy(pnum, "Page ", (int)sizeof(pnum));
            str_cat_u32(pnum, (int)sizeof(pnum), (unsigned)(doc->cur_page + 1));
            str_cat_n(pnum, (int)sizeof(pnum), " of ");
            str_cat_u32(pnum, (int)sizeof(pnum), (unsigned)doc->page_count);
            int nw = ag_slen(pnum) * 6;
            clip_text5x7(&clip, px + pw - m - nw, fy + 8, nw + 6, pnum, accent, 0);
        }

        /* Vertical Scrollbar on right edge of viewport */
        int sx = vx + vw - 14;
        int max_scroll = ph - (vh - 16);
        if (max_scroll < 1) max_scroll = 1;
        ag_panel(sx, vy + 2, 12, vh - 4, AG_PANEL, AG_BORDER);
        if (ag_button(sx, vy + 2, 12, 16, "^", 0, AG_ACCENT, clicked, mx, my)) {
            doc->scroll_y = ag_max(0, doc->scroll_y - 44);
            *changed = 1;
        }
        if (ag_button(sx, vy + vh - 18, 12, 16, "v", 0, AG_ACCENT, clicked, mx, my)) {
            doc->scroll_y = ag_min(max_scroll, doc->scroll_y + 44);
            *changed = 1;
        }
        int track_y = vy + 20;
        int track_h = vh - 40;
        int thumb_h = ag_max(28, (track_h * (vh - 16)) / ph);
        if (thumb_h > track_h) thumb_h = track_h;
        int thumb_y = track_y + ((track_h - thumb_h) * doc->scroll_y) / max_scroll;
        ag_rect(sx + 2, thumb_y, 8, thumb_h, AG_ACCENT);
        if (clicked && ag_hit(mx, my, sx, track_y, 12, track_h)) {
            int rel = ag_clamp(my - track_y - thumb_h / 2, 0, ag_max(1, track_h - thumb_h));
            doc->scroll_y = (rel * max_scroll) / ag_max(1, track_h - thumb_h);
            *changed = 1;
        }
    }
}

static void draw_inspector(PdfDoc *doc, int clicked, int mx, int my, int *changed) {
    /* Right Inspector Panel: x = 476..639 (w=164), y = 24..341 (h=318) */
    int ix = 476, iw = 164;
    int bx = ix + 8;
    int bw = iw - 16; /* 148 px */
    int hw = (bw - 6) / 2; /* 71 px */
    PdfPage *pg = &doc->pages[doc->cur_page];

    ag_panel(ix, 24, iw, 318, AG_PANEL, AG_BORDER);

    /* Section 1: DOCUMENT & PAGES */
    ag_text(bx, 30, "DOCUMENT", AG_ACCENT);
    ag_rect(bx, 39, bw, 1, AG_BORDER);

    if (ag_button(bx, 43, hw, 19, "+ Add Pg", 0, AG_OK, clicked, mx, my)) {
        if (doc_add_page(doc)) *changed = 1;
    }
    if (ag_button(bx + hw + 6, 43, hw, 19, "- Del Pg", 0, AG_DANGER, clicked, mx, my)) {
        if (doc_delete_page(doc)) *changed = 1;
    }
    if (ag_button(bx, 66, hw, 19, "< Prev", 0, AG_ACCENT, clicked, mx, my)) {
        if (doc->cur_page > 0) {
            doc->cur_page--;
            doc->scroll_y = 0;
            *changed = 1;
        }
    }
    if (ag_button(bx + hw + 6, 66, hw, 19, "Next >", 0, AG_ACCENT, clicked, mx, my)) {
        if (doc->cur_page + 1 < doc->page_count) {
            doc->cur_page++;
            doc->scroll_y = 0;
            *changed = 1;
        }
    }
    if (ag_button(bx, 89, bw, 20, "Import notes.txt", 0, AG_ACCENT2, clicked, mx, my)) {
        doc_import_text_file(doc, "/home/user/notes.txt");
        *changed = 1;
    }

    /* Section 2: PAGE OPTIONS */
    ag_text(bx, 116, "PAGE LAYOUT", AG_ACCENT);
    ag_rect(bx, 125, bw, 1, AG_BORDER);

    if (ag_button(bx, 129, bw, 18,
                  pg->has_banner ? "[x] Accent Banner" : "[ ] Accent Banner",
                  pg->has_banner, AG_ACCENT, clicked, mx, my)) {
        pg->has_banner = !pg->has_banner;
        g_pdf_dirty = 1;
        set_status(pg->has_banner ? "Header banner enabled" : "Header banner disabled");
        *changed = 1;
    }
    if (ag_button(bx, 150, bw, 18,
                  pg->has_footer ? "[x] Footer / Pg #" : "[ ] Footer / Pg #",
                  pg->has_footer, AG_ACCENT, clicked, mx, my)) {
        pg->has_footer = !pg->has_footer;
        g_pdf_dirty = 1;
        set_status(pg->has_footer ? "Footer & page numbers ON" : "Footer & page numbers OFF");
        *changed = 1;
    }
    if (ag_button(bx, 171, bw, 18,
                  pg->has_graphic ? "[x] Vector Box/Rule" : "[ ] Vector Box/Rule",
                  pg->has_graphic, AG_ACCENT, clicked, mx, my)) {
        pg->has_graphic = !pg->has_graphic;
        g_pdf_dirty = 1;
        set_status(pg->has_graphic ? "Vector callout panel ON" : "Vector callout panel OFF");
        *changed = 1;
    }

    /* Accent color swatches */
    ag_text(bx, 196, "Color:", AG_MUTED);
    for (int s = 0; s < 6; ++s) {
        if (ag_swatch(bx + 42 + s * 18, 193, 14, pdf_accents[s],
                      pg->accent_idx == s, clicked, mx, my)) {
            pg->accent_idx = s;
            g_pdf_dirty = 1;
            char msg[48];
            ag_scpy(msg, "Accent theme: ", (int)sizeof(msg));
            str_cat_n(msg, (int)sizeof(msg), pdf_accent_names[s]);
            set_status(msg);
            *changed = 1;
        }
    }

    /* Section 3: CONTENT EDITING */
    ag_text(bx, 214, "CONTENT", AG_ACCENT);
    ag_rect(bx, 223, bw, 1, AG_BORDER);

    if (ag_button(bx, 227, bw, 20, "Edit Page Title", 0, AG_ACCENT, clicked, mx, my)) {
        g_edit_mode = EDIT_TITLE;
        ag_scpy(g_edit_buf, pg->title, PDF_TITLE_CAP);
        g_edit_len = ag_slen(g_edit_buf);
        set_status("Editing Title: Enter=Apply, Tab=Cancel");
        *changed = 1;
    }
    if (ag_button(bx, 251, 106, 20, "+ Append Note", 0, AG_ACCENT, clicked, mx, my)) {
        g_edit_mode = EDIT_NOTE;
        g_edit_buf[0] = 0;
        g_edit_len = 0;
        set_status("Append Note (# Head, * Bullet, --- Rule)");
        *changed = 1;
    }
    if (ag_button(bx + 110, 251, 38, 20, "-Ln", 0, AG_WARN, clicked, mx, my)) {
        if (pg->line_count > 0) {
            pg->line_count--;
            pg->lines[pg->line_count][0] = 0;
            g_pdf_dirty = 1;
            set_status("Removed last body line");
            *changed = 1;
        }
    }

    /* Section 4: EXPORT PDF 1.4 */
    ag_text(bx, 278, "EXPORT PDF 1.4", AG_OK);
    ag_rect(bx, 287, bw, 1, AG_BORDER);

    unsigned pdf_bytes = refresh_pdf_size(doc);
    char info[32];
    ag_int_str(info, doc->page_count);
    str_cat_n(info, (int)sizeof(info), doc->page_count == 1 ? " pg  " : " pgs  ");
    str_cat_u32(info, (int)sizeof(info), pdf_bytes);
    str_cat_n(info, (int)sizeof(info), " B");
    ag_text_clip(bx, 292, bw, info, AG_MUTED);

    if (ag_button(bx, 305, bw, 28, "EXPORT PDF 1.4", 1, AG_OK, clicked, mx, my)) {
        char saved[64];
        saved[0] = 0;
        long rc = export_pdf_interactive(doc, saved, (int)sizeof(saved));
        if (rc > 0) {
            char msg[96];
            ag_scpy(msg, "Saved ", (int)sizeof(msg));
            str_cat_n(msg, (int)sizeof(msg), saved);
            str_cat_n(msg, (int)sizeof(msg), " (");
            str_cat_u32(msg, (int)sizeof(msg), (unsigned)rc);
            str_cat_n(msg, (int)sizeof(msg), " B)");
            set_status(msg);
        } else {
            char msg[64];
            ag_scpy(msg, "Export failed (err ", (int)sizeof(msg));
            char ec[16];
            ag_int_str(ec, rc);
            str_cat_n(msg, (int)sizeof(msg), ec);
            str_cat_n(msg, (int)sizeof(msg), ")");
            set_status(msg);
        }
        *changed = 1;
    }
}

static void commit_edit(PdfDoc *doc) {
    PdfPage *pg = &doc->pages[doc->cur_page];
    if (g_edit_mode == EDIT_TITLE) {
        if (g_edit_buf[0]) {
            ag_scpy(pg->title, g_edit_buf, PDF_TITLE_CAP);
            g_pdf_dirty = 1;
            set_status("Updated page title");
        } else {
            set_status("Title unchanged (empty input)");
        }
    } else if (g_edit_mode == EDIT_NOTE) {
        if (pg->line_count >= PDF_MAX_LINES) {
            set_status("Page full (max 22 lines)");
        } else {
            page_append_wrapped(pg, g_edit_buf, PDF_WRAP_COLS);
            g_pdf_dirty = 1;
            set_status("Appended note to current page");
        }
    }
    g_edit_mode = EDIT_NONE;
}

static void draw_edit_modal(PdfDoc *doc, int clicked, int mx, int my, int *changed) {
    /* Dim workspace behind modal */
    ag_rect_a(100, 24, 376, 318, 0x050810u, 165);

    int wx = 122, wy = 126, ww = 332, wh = 108;
    ag_panel(wx, wy, ww, wh, AG_PANEL, AG_ACCENT);
    ag_rect(wx + 1, wy + 1, ww - 2, 18, ag_blend(AG_PANEL2, AG_ACCENT, 80));

    const char *heading = (g_edit_mode == EDIT_TITLE)
                          ? "EDIT PAGE TITLE" : "APPEND BODY NOTE";
    ag_text(wx + 8, wy + 6, heading, 0xffffffu);

    int cap = (g_edit_mode == EDIT_TITLE) ? (PDF_TITLE_CAP - 1) : (PDF_LINE_CAP - 1);
    char cnt[16];
    ag_int_str(cnt, g_edit_len);
    str_cat_n(cnt, (int)sizeof(cnt), "/");
    str_cat_u32(cnt, (int)sizeof(cnt), (unsigned)cap);
    int cw = ag_slen(cnt) * 6;
    ag_text(wx + ww - cw - 8, wy + 6, cnt, 0xdbeafeu);

    const char *hint = (g_edit_mode == EDIT_TITLE)
                       ? "Type title text, then press Enter to save."
                       : "Prefix: # Heading   * Bullet   --- Divider";
    ag_text(wx + 10, wy + 26, hint, AG_MUTED);

    /* Input well */
    int fx = wx + 10, fy = wy + 40, fw = ww - 20, fh = 24;
    ag_panel(fx, fy, fw, fh, AG_WELL, AG_ACCENT);

    /* Horizontal scroll if text exceeds visible 48 chars */
    int vis_chars = (fw - 16) / 6;
    int start = (g_edit_len > vis_chars) ? (g_edit_len - vis_chars) : 0;
    ag_text_clip(fx + 6, fy + 8, fw - 14, g_edit_buf + start, AG_TEXT);

    /* Blinking caret */
    long ms = vibe_clock_ms();
    if (((ms / 400) & 1) == 0) {
        int cx = fx + 6 + (g_edit_len - start) * 6;
        if (cx < fx + fw - 4) ag_rect(cx, fy + 5, 2, 13, AG_ACCENT);
    }

    /* Modal buttons */
    if (ag_button(wx + 10, wy + 74, 112, 22, "Apply (Enter)", 1, AG_OK, clicked, mx, my)) {
        commit_edit(doc);
        *changed = 1;
        return;
    }
    if (ag_button(wx + 130, wy + 74, 72, 22, "Clear", 0, AG_WARN, clicked, mx, my)) {
        g_edit_buf[0] = 0;
        g_edit_len = 0;
        *changed = 1;
        return;
    }
    if (ag_button(wx + 210, wy + 74, 112, 22, "Cancel (Tab)", 0, AG_DANGER, clicked, mx, my)) {
        g_edit_mode = EDIT_NONE;
        set_status("Edit cancelled");
        *changed = 1;
        return;
    }
}

static void render_studio(PdfDoc *doc, int clicked, int mx, int my, int *changed) {
    ag_clear(AG_BG);

    /* Top Studio Chrome Bar */
    char badge[24];
    ag_scpy(badge, "P ", (int)sizeof(badge));
    str_cat_u32(badge, (int)sizeof(badge), (unsigned)(doc->cur_page + 1));
    str_cat_n(badge, (int)sizeof(badge), "/");
    str_cat_u32(badge, (int)sizeof(badge), (unsigned)doc->page_count);
    str_cat_n(badge, (int)sizeof(badge), doc->page_size == 0 ? " A4" : " LTR");
    ag_topbar("PDFCRAFT", "PDF 1.4 Studio", badge);

    /* Top Bar Quick Controls (disable click when modal open) */
    int bg_click = (g_edit_mode == EDIT_NONE) ? clicked : 0;
    if (ag_button(224, 4, 44, 16, "Fit", doc->zoom_mode == 0, AG_ACCENT, bg_click, mx, my)) {
        doc->zoom_mode = 0;
        doc->scroll_y = 0;
        *changed = 1;
    }
    if (ag_button(272, 4, 48, 16, "100%", doc->zoom_mode == 1, AG_ACCENT, bg_click, mx, my)) {
        doc->zoom_mode = 1;
        *changed = 1;
    }
    if (ag_button(330, 4, 34, 16, "A4", doc->page_size == 0, AG_ACCENT2, bg_click, mx, my)) {
        doc->page_size = 0;
        g_pdf_dirty = 1;
        set_status("Paper size: A4 (595x842pt)");
        *changed = 1;
    }
    if (ag_button(368, 4, 52, 16, "Letter", doc->page_size == 1, AG_ACCENT2, bg_click, mx, my)) {
        doc->page_size = 1;
        g_pdf_dirty = 1;
        set_status("Paper size: US Letter (612x792pt)");
        *changed = 1;
    }

    /* 3-Pane Workspace */
    draw_thumbnail_strip(doc, bg_click, mx, my, changed);
    draw_page_canvas(doc, bg_click, mx, my, changed);
    draw_inspector(doc, bg_click, mx, my, changed);

    if (g_edit_mode != EDIT_NONE)
        draw_edit_modal(doc, clicked, mx, my, changed);

    /* Bottom Status Bar */
    char right_stat[32];
    ag_scpy(right_stat, doc->page_size == 0 ? "595x842pt " : "612x792pt ", (int)sizeof(right_stat));
    str_cat_n(right_stat, (int)sizeof(right_stat), doc->zoom_mode == 0 ? "Fit" : "100%");
    ag_statusbar(g_status_msg, right_stat);
}

/* ---------------------- Input Handling ---------------------- */

static int handle_key(PdfDoc *doc, int ch, int *quit_flag) {
    if (g_edit_mode != EDIT_NONE) {
        int cap = (g_edit_mode == EDIT_TITLE) ? (PDF_TITLE_CAP - 1) : (PDF_LINE_CAP - 1);
        if (ch == '\n' || ch == '\r') {
            commit_edit(doc);
            return 1;
        }
        if (ch == '\t') {
            g_edit_mode = EDIT_NONE;
            set_status("Edit cancelled");
            return 1;
        }
        if (ch == '\b' || ch == 127) {
            if (g_edit_len > 0) {
                g_edit_len--;
                g_edit_buf[g_edit_len] = 0;
                return 1;
            }
            return 0;
        }
        if (ch >= 32 && ch <= 126 && g_edit_len < cap) {
            g_edit_buf[g_edit_len++] = (char)ch;
            g_edit_buf[g_edit_len] = 0;
            return 1;
        }
        return 0;
    }

    /* Normal studio keyboard shortcuts */
    PdfPage *pg = &doc->pages[doc->cur_page];
    if (ch == 'q' || ch == 'Q' || ch == 27) {
        *quit_flag = 1;
        return 0;
    }
    if (ch >= '1' && ch <= '8') {
        int idx = ch - '1';
        if (idx < doc->page_count) {
            doc->cur_page = idx;
            doc->scroll_y = 0;
            return 1;
        }
        return 0;
    }
    switch (ch) {
    case '[':
    case 'p':
    case 'P':
        if (doc->cur_page > 0) { doc->cur_page--; doc->scroll_y = 0; return 1; }
        return 0;
    case ']':
    case 'n':
    case 'N':
        if (doc->cur_page + 1 < doc->page_count) { doc->cur_page++; doc->scroll_y = 0; return 1; }
        return 0;
    case 'z':
    case 'Z':
        doc->zoom_mode = !doc->zoom_mode;
        doc->scroll_y = 0;
        set_status(doc->zoom_mode ? "Zoom: 100% (J/K or scrollbar to scroll)" : "Zoom: Fit Page");
        return 1;
    case 'j':
    case 'J':
    case '+':
    case '=':
        if (doc->zoom_mode) { doc->scroll_y += 36; return 1; }
        return 0;
    case 'k':
    case 'K':
    case '-':
        if (doc->zoom_mode) { doc->scroll_y = ag_max(0, doc->scroll_y - 36); return 1; }
        return 0;
    case 'm':
    case 'M':
        doc->page_size = !doc->page_size;
        g_pdf_dirty = 1;
        set_status(doc->page_size == 0 ? "Paper size: A4 (595x842pt)" : "Paper size: US Letter (612x792pt)");
        return 1;
    case 'a':
    case 'A':
        return doc_add_page(doc);
    case 'd':
    case 'D':
        return doc_delete_page(doc);
    case 'b':
    case 'B':
        pg->has_banner = !pg->has_banner;
        g_pdf_dirty = 1;
        set_status(pg->has_banner ? "Header banner enabled" : "Header banner disabled");
        return 1;
    case 'f':
    case 'F':
        pg->has_footer = !pg->has_footer;
        g_pdf_dirty = 1;
        set_status(pg->has_footer ? "Footer & page numbers ON" : "Footer & page numbers OFF");
        return 1;
    case 'r':
    case 'R':
        pg->has_graphic = !pg->has_graphic;
        g_pdf_dirty = 1;
        set_status(pg->has_graphic ? "Vector callout panel ON" : "Vector callout panel OFF");
        return 1;
    case 'c':
    case 'C':
        pg->accent_idx = (pg->accent_idx + 1) % 6;
        g_pdf_dirty = 1;
        {
            char msg[48];
            ag_scpy(msg, "Accent theme: ", (int)sizeof(msg));
            str_cat_n(msg, (int)sizeof(msg), pdf_accent_names[pg->accent_idx]);
            set_status(msg);
        }
        return 1;
    case 't':
    case 'T':
        g_edit_mode = EDIT_TITLE;
        ag_scpy(g_edit_buf, pg->title, PDF_TITLE_CAP);
        g_edit_len = ag_slen(g_edit_buf);
        set_status("Editing Title: Enter=Apply, Tab=Cancel");
        return 1;
    case 'e':
    case 'E':
        g_edit_mode = EDIT_NOTE;
        g_edit_buf[0] = 0;
        g_edit_len = 0;
        set_status("Append Note (# Head, * Bullet, --- Rule)");
        return 1;
    case '\b':
        if (pg->line_count > 0) {
            pg->line_count--;
            pg->lines[pg->line_count][0] = 0;
            g_pdf_dirty = 1;
            set_status("Removed last body line");
            return 1;
        }
        return 0;
    case 'i':
    case 'I':
        doc_import_text_file(doc, "/home/user/notes.txt");
        return 1;
    case 's':
    case 'S': {
        char saved[64];
        saved[0] = 0;
        long rc = export_pdf_interactive(doc, saved, (int)sizeof(saved));
        if (rc > 0) {
            char msg[96];
            ag_scpy(msg, "Saved ", (int)sizeof(msg));
            str_cat_n(msg, (int)sizeof(msg), saved);
            str_cat_n(msg, (int)sizeof(msg), " (");
            str_cat_u32(msg, (int)sizeof(msg), (unsigned)rc);
            str_cat_n(msg, (int)sizeof(msg), " B)");
            set_status(msg);
        } else {
            set_status("Export failed: check /home/user");
        }
        return 1;
    }
    default:
        return 0;
    }
}

/* ---------------------- CLI & Main Entry ---------------------- */

static void print_usage(void) {
    vibe_print(
        "PDFCraft 1.4 - Multi-page PDF Studio & Valid PDF 1.4 Writer for VibeOS\n"
        "Usage:\n"
        "  pdfcraft                Launch 640x360 studio with 3-page report\n"
        "  pdfcraft <file.txt>     Import and paginate plain text/Markdown file\n"
        "  pdfcraft --self-test    Export /home/user/pdfcraft-test.pdf & verify\n"
        "  pdfcraft --help         Show this help message\n"
        "Shortcuts:\n"
        "  [/] or P/N: Page   Z: Fit/100%   M: A4/Letter   A/D: Add/Del page\n"
        "  B/F/R: Banner/Footer/Box   C: Theme   T/E: Title/Note   I: Import\n"
        "  S: Export /home/user/document.pdf   Q/Esc: Quit\n"
    );
}

int main(int argc, char **argv) {
    const char *import_arg = (const char *)0;
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("pdfcraft: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        if (!import_arg) import_arg = argv[i];
    }

    doc_load_default(&g_doc);
    set_status("Keys: [/] Page  Z Zoom  A Add  I Import  T Title  E Note  S Export  Q Quit");
    if (import_arg) doc_import_text_file(&g_doc, import_arg);

    if (ag_init() < 0) {
        vibe_print("pdfcraft: failed to initialize 640x360 canvas\n");
        return 1;
    }

    int dirty = 1;
    int quit = 0;
    long last_blink = vibe_clock_ms();

    while (!quit) {
        int clicked = 0, mx = 0, my = 0;

        /* Poll clicks */
        long c = vibe_click();
        if (c < 0) break;
        if (c > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* Drain queued keystrokes */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key(&g_doc, (int)k, &quit)) dirty = 1;
            if (quit) break;
        }
        if (quit) break;

        /* Blink cursor when text editor modal is open */
        if (g_edit_mode != EDIT_NONE) {
            long now = vibe_clock_ms();
            if (now - last_blink >= 400) {
                last_blink = now;
                dirty = 1;
            }
        }

        if (dirty) {
            int state_changed = 0;
            render_studio(&g_doc, clicked, mx, my, &state_changed);
            /* If click modified state, re-render immediately for zero-lag UI */
            if (state_changed) {
                int dummy = 0;
                render_studio(&g_doc, 0, 0, 0, &dummy);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(20);
    }

    return 0;
}
