/* VibeBooks -- Graphical e-Book, Technical Manual & Markdown Document Reader
 * Native x86-64 ELF64 freestanding C99 graphical studio (640x360) for VibeOS.
 *
 * Features:
 *   - Preloaded 5-chapter "VibeOS Systems Handbook" (Bare-Metal Boot &
 *     VibeBoot 2.0, Kernel/VibeUI & Dynamic Themes, Vibe 0.1 & ELF64 Userland,
 *     ArtCraft Creative Suite & Multi-Track Audio, SSH-2/Packages/Snapshots).
 *   - Opens any .txt, .md, .vibe, or .c file from argv[1] or /home/user/notes.txt,
 *     with automatic Markdown typography or syntax-highlighted source code view.
 *   - Toggleable Left Table of Contents & Persistent Bookmarks Sidebar ('t')
 *     for distraction-free full-screen reading with reflow-safe position anchor.
 *   - Clean Paginated Book Page: H1/H2/H3 headers, inline bold/italic/code,
 *     syntax-tinted fenced code blocks, callout quote bars, bullet & numbered
 *     lists, ornamental rules, reading progress gauge, and Page X / Y counter.
 *   - 3 Eye-Comfort Reading Themes: (1) Warm Sepia, (2) Crisp Paper,
 *     (3) OLED Night (plus 'c' to cycle).
 *   - Live Search ('/' or 'f') with real-time match highlighting and jump nav.
 *   - Persistent Bookmarks ('b' -> saved to /home/user/bookmarks.txt with
 *     revision-safe updates) and 24-bit BMP export ('s' -> /home/user/vibebooks.bmp).
 *   - CLI modes: --help, --self-test, or optional <file> argument.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants & Limits
 * ========================================================================= */

#define VB_MAX_LINES      4096
#define VB_MAX_PAGES      512
#define VB_MAX_TOC        96
#define VB_MAX_BOOKMARKS  32
#define VB_MAX_MATCHES    256
#define VB_MAX_FILE_BYTES (256u * 1024u)

#define VB_LINE_TEXT_MAX  120
#define VB_TOC_TITLE_MAX  56
#define VB_BM_DOC_MAX     40
#define VB_BM_LABEL_MAX   36
#define VB_QUERY_MAX      36
#define VB_TITLE_MAX      48
#define VB_PATH_MAX       128
#define VB_STATUS_MAX     96
#define VB_BM_SER_CAP     4096

/* Layout geometry (640x360) */
#define VB_TOPBAR_H       24
#define VB_FOOTER_H       20
#define VB_FOOTER_Y       (AG_H - VB_FOOTER_H)
#define VB_SIDEBAR_W      176
#define VB_SIDEBAR_Y      VB_TOPBAR_H
#define VB_SIDEBAR_H      (VB_FOOTER_Y - VB_TOPBAR_H)

#define VB_SEARCH_H       20
#define VB_TOC_VIS_ROWS   10
#define VB_BM_VIS_ROWS    4

#define VB_THEME_COUNT    3

enum VbThemeId {
    THEME_SEPIA = 0,
    THEME_PAPER = 1,
    THEME_NIGHT = 2
};

enum VbLineKind {
    VBL_BLANK = 0,
    VBL_H1,
    VBL_H2,
    VBL_H3,
    VBL_BODY,
    VBL_BULLET,
    VBL_QUOTE,
    VBL_CODE_TOP,
    VBL_CODE,
    VBL_CODE_BOT,
    VBL_RULE
};

enum VbDocMode {
    DOC_MARKDOWN = 0,
    DOC_CODE     = 1
};

/* =========================================================================
 * Reading Theme Palette Definitions
 * ========================================================================= */

typedef struct {
    const char *name;
    const char *short_name;
    unsigned desk;
    unsigned chrome_a;
    unsigned chrome_b;
    unsigned chrome_border;
    unsigned chrome_text;
    unsigned chrome_muted;
    unsigned btn_bg;
    unsigned btn_border;
    unsigned btn_text;
    unsigned side_bg;
    unsigned side_panel;
    unsigned side_active;
    unsigned side_border;
    unsigned paper;
    unsigned paper_edge;
    unsigned spine;
    unsigned shadow;
    unsigned ink;
    unsigned muted;
    unsigned h1;
    unsigned h2;
    unsigned h3;
    unsigned accent;
    unsigned italic;
    unsigned code_bg;
    unsigned code_border;
    unsigned code_text;
    unsigned code_kw;
    unsigned code_str;
    unsigned code_cmt;
    unsigned code_num;
    unsigned quote_bg;
    unsigned quote_bar;
    unsigned quote_text;
    unsigned hl_bg;
    unsigned hl_fg;
    unsigned ribbon;
    unsigned ribbon_hi;
    unsigned rule;
    unsigned prog_bg;
    unsigned prog_fill;
} VbTheme;

static const VbTheme VB_THEMES[VB_THEME_COUNT] = {
    /* 0: Warm Sepia -- cozy archival parchment & espresso ink */
    {
        "Warm Sepia", "Sep",
        0x2a2119u, /* desk */
        0x35291fu, 0x413226u, 0x5c4736u, 0xf5e9d3u, 0xcab698u, /* chrome */
        0x4a392bu, 0x6b5340u, 0xf2e4ccu, /* buttons */
        0xebe0cau, 0xe1d2b6u, 0xd8c39eu, 0xc2ab85u, /* sidebar */
        0xf6eedbu, 0xcab693u, 0xdeceaau, 0x1b140fu, /* paper */
        0x342619u, 0x7a644bu, /* ink, muted */
        0x7a2e14u, 0x8f3d16u, 0x6b4423u, 0xb85814u, 0x6b4628u, /* headings */
        0xeadcc2u, 0xd0ba94u, 0x2d3a2cu, 0x8d2b18u, 0x235c8au, 0x837258u, 0x9c4d10u, /* code */
        0xefe4ccu, 0xb85814u, 0x574029u, /* quote */
        0xf5c044u, 0x211509u, /* highlight */
        0xb92222u, 0xe86b6bu, /* ribbon */
        0xd2be9au, 0x443528u, 0xd9822bu /* rule, progress */
    },
    /* 1: Crisp Paper -- clean daytime editorial white & charcoal */
    {
        "Crisp Paper", "Pap",
        0xd5dee8u, /* desk */
        0xeaf0f6u, 0xdfe7f0u, 0xbcc8d8u, 0x142030u, 0x52637au, /* chrome */
        0xf7fafdu, 0xb8c5d6u, 0x1e293bu, /* buttons */
        0xf1f5f9u, 0xe5ecf4u, 0xd8e8f8u, 0xc2cfe0u, /* sidebar */
        0xfdfefeu, 0xc3d0dfu, 0xdce6f2u, 0xaab7c7u, /* paper */
        0x182230u, 0x62738au, /* ink, muted */
        0x0d4375u, 0x0f5c99u, 0x2b4d6fu, 0x0284c7u, 0x3b5573u, /* headings */
        0xf1f5f9u, 0xcbd5e1u, 0x1e293bu, 0x6d28d9u, 0x047857u, 0x64748bu, 0xb45309u, /* code */
        0xeef6ffu, 0x0284c7u, 0x334860u, /* quote */
        0xfde047u, 0x0f172au, /* highlight */
        0xdc2626u, 0xf87171u, /* ribbon */
        0xd4dfecu, 0xcfdbe8u, 0x0284c7u /* rule, progress */
    },
    /* 2: OLED Night -- ultra-low-glare midnight obsidian & moonlit silver */
    {
        "OLED Night", "Ngt",
        0x04060au, /* desk */
        0x0b1019u, 0x121a28u, 0x243147u, 0xe2eaf6u, 0x7e90adu, /* chrome */
        0x162030u, 0x2c3b55u, 0xd5e0f0u, /* buttons */
        0x0b1018u, 0x121926u, 0x1a2940u, 0x212f46u, /* sidebar */
        0x0a0e16u, 0x1e2c42u, 0x030508u, 0x010204u, /* paper */
        0xd3ddecu, 0x7284a0u, /* ink, muted */
        0x7dd3fcu, 0x38bdf8u, 0x93c5fdu, 0x38bdf8u, 0xa5b4fcu, /* headings */
        0x101826u, 0x24344eu, 0xc7d7efu, 0xc084fcu, 0x4ade80u, 0x64748bu, 0xfbbf24u, /* code */
        0x0f1928u, 0x38bdf8u, 0x9fb5d0u, /* quote */
        0xc28608u, 0xffffffu, /* highlight */
        0xea8b10u, 0xfcd34du, /* ribbon */
        0x1e2c42u, 0x131b29u, 0x38bdf8u /* rule, progress */
    }
};

/* =========================================================================
 * Built-in 5-Chapter "VibeOS Systems Handbook" (Markdown)
 * ========================================================================= */

static const char VB_HANDBOOK_MD[] =
"# Ch 1: Bare-Metal Boot & VibeBoot 2.0\n"
"\n"
"Welcome to the **VibeOS Systems Handbook**. VibeOS is an independent x86\n"
"operating system engineered from scratch with zero host libc dependencies.\n"
"Every stage from sector zero to the 64-bit creative desktop is compact,\n"
"deterministic, and completely inspectable.\n"
"\n"
"## 1.1 Real Mode to Protected Mode\n"
"\n"
"At power-on, the x86 CPU starts in 16-bit Real Mode at `0x7C00`. The\n"
"stage-1 boot sector loads the **VibeBoot 2.0** stage-2 payload from disk,\n"
"enables the **A20 address line**, queries BIOS `INT 15h / E820` to build a\n"
"safe physical RAM map, and installs a flat 32-bit Global Descriptor Table.\n"
"\n"
"- Probing `E820` ensures MMIO holes and ACPI regions are never clobbered.\n"
"- VESA / Bochs LFB modes configure a linear 32-bit RGB framebuffer.\n"
"- Control transfers to the freestanding 32-bit kernel at `0x00100000`.\n"
"\n"
"## 1.2 Physical Memory & Boot Layout\n"
"\n"
"VibeBoot 2.0 stages both the kernel binary and the read-only AppFS image\n"
"before presenting the graphical boot selector.\n"
"\n"
"```mem\n"
"0x00007C00  Stage-1 MBR Boot Sector (512 bytes)\n"
"0x00100000  VibeOS 32-bit Freestanding Kernel (.text/.bss)\n"
"0x07C00000  Native 640x360 Double-Buffered Canvas Pages\n"
"0x08200000  Ring-3 ELF64 Userland Entry (_start)\n"
"```\n"
"\n"
"## 1.3 VibeFS Mount & Serial Telemetry\n"
"\n"
"Once in protected mode, the kernel mounts the persistent **VibeFS** volume\n"
"(storing `/home/user` documents) alongside the immutable **AppFS** tree\n"
"holding `/bin` executables. Early diagnostics mirror to `COM1` serial so\n"
"automated QEMU verification runs stay fast and reproducible.\n"
"\n"
"> *Design Principle:* Every boot invariant is checked before drawing pixel\n"
"> one. If storage or memory geometry is inconsistent, VibeOS reports an\n"
"> exact diagnostic instead of failing silently.\n"
"\n"
"# Ch 2: Kernel, VibeUI & Dynamic Themes\n"
"\n"
"The VibeOS kernel compiles as freestanding 32-bit i386 C99 (`-nostdlib`,\n"
"`-mno-sse`, no `libgcc`). Keeping the core tiny makes interrupt handling,\n"
"window compositing, and storage I/O predictable on modest hardware.\n"
"\n"
"## 2.1 Double-Buffered Glass Compositor\n"
"\n"
"All desktop rendering targets an offscreen 32-bit backbuffer before a single\n"
"tear-free flip to the linear framebuffer. Windows draw frosted glass panels\n"
"with clipped rectangles, translucent tints, and a crisp `8x12` bitmap font.\n"
"\n"
"- Bounded static buffers eliminate heap fragmentation inside the kernel.\n"
"- Strict 27-character `FS_NAME_MAX` keeps directory entries cache-friendly.\n"
"- Shift-subtract helpers replace 64-bit libgcc division on 32-bit targets.\n"
"\n"
"## 2.2 VibeUI & Native 640x360 Canvas\n"
"\n"
"Applications choose between immediate-mode **VibeUI** widgets (`vibe_ui_*`)\n"
"for lightweight forms or the full **640x360 RGB Canvas** (`VIBE_CANVAS_BLIT`)\n"
"for custom studios, games, visualizers, and e-book readers.\n"
"\n"
"```c\n"
"if (ag_init() < 0) return 1;\n"
"for (;;) {\n"
"    ag_clear(0xf6eedbu);\n"
"    ag_text(24, 24, \"Hello VibeOS\", 0x342619u);\n"
"    if (ag_present() < 0) break;\n"
"    vibe_sleep(16);\n"
"}\n"
"```\n"
"\n"
"## 2.3 Dynamic Themes & Reading Comfort\n"
"\n"
"VibeOS embraces live palette switching. Desktop windows adapt to active\n"
"accent themes, while **VibeBooks** offers three calibrated reading surfaces:\n"
"**Warm Sepia** (`1`), **Crisp Paper** (`2`), and **OLED Night** (`3`).\n"
"\n"
"> *Tip:* Press `1`, `2`, `3`, or `C` anytime to switch reading themes, and\n"
"> press `T` to toggle the sidebar for full-screen distraction-free reading!\n"
"\n"
"# Ch 3: Vibe 0.1 & ELF64 Userland\n"
"\n"
"While the host kernel runs in 32-bit protected mode, native applications are\n"
"true **64-bit x86-64 ELF64** binaries executing in isolated **Ring-3** long\n"
"mode! A dedicated architecture bridge switches paging tables and restores\n"
"state seamlessly across every system call.\n"
"\n"
"## 3.1 SVR4 Entry & int $0x80 ABI\n"
"\n"
"User binaries link with `user/start.S` and `user/user.ld` at `0x08200000`.\n"
"System calls pass the operation number in `RAX` and arguments in `RDI`,\n"
"`RSI`, `RDX`, and `RCX`, returning nonnegative values or `-VIBE_E*` codes.\n"
"\n"
"```c\n"
"/* Core VibeOS ELF64 Syscalls (kernel/x64/abi.h) */\n"
"#define VIBE_WRITE      1   /* terminal stdout/stderr */\n"
"#define VIBE_READ_FILE  2   /* full file <= 64 KiB */\n"
"#define VIBE_SAVE_FILE  4   /* create under /home/user */\n"
"#define VIBE_ALLOC      5   /* zeroed RW heap pages */\n"
"#define VIBE_PREAD_FILE 6   /* offset chunked read */\n"
"#define VIBE_CANVAS     9   /* 640x360 graphics + input */\n"
"#define VIBE_AUDIO     10   /* 6-bus synth & PCM mixer */\n"
"```\n"
"\n"
"## 3.2 Vibe 0.1 & Freestanding Utilities\n"
"\n"
"Alongside C99/C++23 native apps, **Vibe 0.1** provides a clean, expressive\n"
"language integrated directly into VibeOS. Shared helpers in `vibe_util.h`\n"
"supply zero-libc string tools, CRC32 checksums, integer parsing, and\n"
"`vu_read_all()` for streaming multi-megabyte files via `vibe_pread_file()`.\n"
"\n"
"- Zero external runtime: every ELF64 binary is self-contained and tiny.\n"
"- Memory allocated with `vibe_alloc()` is reclaimed automatically on exit.\n"
"- Faulting user programs are isolated without bringing down the desktop.\n"
"\n"
"> *Note:* You can open any `.c`, `.vibe`, `.md`, or `.txt` source file from\n"
"> the command line (`vibebooks /home/user/notes.txt`) to browse it here!\n"
"\n"
"# Ch 4: ArtCraft Creative Suite & Multi-Track Audio\n"
"\n"
"VibeOS ships a complete creative workstation built on `user/art_gfx.h` -- a\n"
"header-only 640x360 integer graphics engine with alpha blending, HSV color\n"
"conversion, quarter-wave trigonometry, a crisp `5x7` font, and native BMP\n"
"plus PCM WAV exporters.\n"
"\n"
"## 4.1 The Creative App Ecosystem\n"
"\n"
"Every studio shares consistent pixel ergonomics and deterministic rendering:\n"
"\n"
"- **ArtCraft & PhotoCraft:** Layered pixel painting, brushes, and filters.\n"
"- **VectorCraft & DesignCraft:** Paths, typography, and vector layouts.\n"
"- **SoundCraft & VibeMixer:** Live 6-bus mixing, meters, and synthesis.\n"
"- **VibeNotes & VibeBooks:** Kanban boards, markdown manuals, and notes.\n"
"\n"
"## 4.2 Six-Bus Multi-Track Audio Engine\n"
"\n"
"Through `VIBE_AUDIO` (syscall 10), apps control master gain, six independent\n"
"stereo buses (volume, pan `-100..+100`, mute, solo, peak meters), polyphonic\n"
"synthesizer voices, and raw 16-bit PCM audio streams.\n"
"\n"
"```c\n"
"/* Configure Bus 0 and trigger a warm triangle chord */\n"
"vibe_audio_bus_set(0, 82, 0, 0, -15);\n"
"vibe_audio_synth(0, 0, 2, 262, 70, 400);  /* C4 */\n"
"vibe_audio_synth(1, 0, 2, 330, 65, 400);  /* E4 */\n"
"vibe_audio_synth(2, 0, 2, 392, 65, 400);  /* G4 */\n"
"```\n"
"\n"
"## 4.3 Exportable Snapshots\n"
"\n"
"Every graphical studio can save a clean 24-bit uncompressed BMP snapshot to\n"
"`/home/user`. In VibeBooks, press `S` or click `BMP` to export the current\n"
"book page to `/home/user/vibebooks.bmp`.\n"
"\n"
"> *Craftsmanship:* Pure integer DSP and software rasterization ensure every\n"
"> frame and waveform renders identically across every x86 machine.\n"
"\n"
"# Ch 5: SSH-2, Packages & Snapshots\n"
"\n"
"A modern standalone operating system needs secure remote connectivity,\n"
"reliable package distribution, and safe persistent user storage.\n"
"\n"
"## 5.1 SSH-2 Remote Sessions\n"
"\n"
"VibeOS includes an integrated networking stack and **SSH-2** session layer.\n"
"Bounded packet framing, clean cryptographic primitives, and interactive\n"
"terminal forwarding let engineers inspect logs and run tools remotely.\n"
"\n"
"## 5.2 vpak Packages & Integrity\n"
"\n"
"Software bundles and assets distribute as **vpak** archives verified with\n"
"CRC32 checksums (`hash`, `vpak`, `compress`). Combined with `sysdiag` and\n"
"`bench64`, administrators can audit system health in seconds.\n"
"\n"
"## 5.3 Safe Immutable Saves & Bookmarks\n"
"\n"
"The `vibe_save_file()` syscall restricts writes to `/home/user` and rejects\n"
"accidental overwrites with `-VIBE_EEXIST`. Applications preserve history by\n"
"writing clean revisioned snapshots -- including VibeBooks bookmarks!\n"
"\n"
"```sh\n"
"# Verify VibeBooks pagination, bookmarks & BMP export\n"
"vibebooks --self-test\n"
"# Read your personal notes or source files directly\n"
"vibebooks /home/user/notes.txt\n"
"```\n"
"\n"
"## 5.4 Reproducible Self-Test Culture\n"
"\n"
"Every VibeOS native utility implements `--help` and `--self-test` so boot\n"
"images can validate parsers, renderers, bookmarks, and BMP outputs offline\n"
"with a single deterministic command.\n"
"\n"
"---\n"
"\n"
"> *Happy Reading!* Press `B` to bookmark your favorite page, `/` to search\n"
"> live across all five chapters, or `O` to open `/home/user/notes.txt`.\n";

/* =========================================================================
 * Core Data Structures
 * ========================================================================= */

typedef struct {
    unsigned char kind;
    unsigned char chapter;
    unsigned char indent;
    unsigned char height;
    unsigned int  src_off;
    unsigned short line_no;
    char text[VB_LINE_TEXT_MAX];
} VbLine;

typedef struct {
    int first_line;
    int line_count;
    int chapter_idx;
} VbPage;

typedef struct {
    int level;                     /* 1 = chapter, 2 = section */
    int line_idx;                  /* index into lines[] */
    int page_idx;                  /* resolved page index */
    unsigned int src_off;
    char title[VB_TOC_TITLE_MAX];
} VbTocEntry;

typedef struct {
    char doc_id[VB_BM_DOC_MAX];
    unsigned int src_off;
    int page_hint;                 /* 1-based page number at save time */
    char label[VB_BM_LABEL_MAX];
} VbBookmark;

typedef struct {
    int page;
    int line_idx;                  /* global line index */
    int vis_col;                   /* visible char start column */
    int vis_len;                   /* visible char length */
} VbMatch;

typedef struct {
    /* Allocated buffers (vibe_alloc) */
    VbLine *lines;
    VbPage *pages;
    VbMatch *matches;

    /* Active document source */
    const char *src;
    unsigned long src_len;
    char *ext_buf;
    unsigned long ext_len;
    int doc_mode;                  /* DOC_MARKDOWN or DOC_CODE */
    int is_handbook;               /* 1 = built-in handbook, 0 = external file */
    char doc_id[VB_BM_DOC_MAX];
    char doc_title[VB_TITLE_MAX];
    char ext_path[VB_PATH_MAX];    /* remembered argv[1] or /home/user/notes.txt */
    char cli_path[VB_PATH_MAX];    /* original argv[1] if provided */

    /* Paginated layout */
    int line_count;
    int page_count;
    int cur_page;
    int chars_per_line;
    int h1_chars_per_line;
    int body_px_h;

    /* Table of Contents */
    VbTocEntry toc[VB_MAX_TOC];
    int toc_count;
    int toc_scroll;

    /* Persistent Bookmarks */
    VbBookmark bms[VB_MAX_BOOKMARKS];
    int bm_count;
    int bm_scroll;
    char last_bm_path[VB_PATH_MAX];

    /* Live Search */
    int search_open;
    char query[VB_QUERY_MAX];
    int match_count;
    int cur_match;
    int cursor_on;

    /* UI State */
    int theme;                     /* 0=Sepia, 1=Paper, 2=Night */
    int sidebar_vis;               /* 1=TOC+BM sidebar, 0=fullscreen */
    char status[VB_STATUS_MAX];
} VbApp;

static char g_bm_ser[VB_BM_SER_CAP];
static VbBookmark g_bm_tmp[VB_MAX_BOOKMARKS];

/* =========================================================================
 * Bounded String & Formatting Helpers (Zero Libc)
 * ========================================================================= */

static void vb_sb_char(char *buf, int *pos, int cap, char c) {
    if (*pos < cap - 1) {
        buf[*pos] = c;
        (*pos)++;
        buf[*pos] = 0;
    }
}

static void vb_sb_str(char *buf, int *pos, int cap, const char *s) {
    if (!s) return;
    while (*s && *pos < cap - 1) {
        buf[*pos] = *s++;
        (*pos)++;
    }
    if (cap > 0) buf[*pos] = 0;
}

static void vb_sb_int(char *buf, int *pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vb_sb_str(buf, pos, cap, tmp);
}

static void vb_set_status(VbApp *st, const char *msg) {
    ag_scpy(st->status, msg, VB_STATUS_MAX);
}

static void vb_set_status2(VbApp *st, const char *a, const char *b) {
    int p = 0;
    st->status[0] = 0;
    vb_sb_str(st->status, &p, VB_STATUS_MAX, a);
    vb_sb_str(st->status, &p, VB_STATUS_MAX, b);
}

static void vb_sanitize_copy(char *dst, const char *src, int cap) {
    if (cap <= 0) return;
    int k = 0;
    for (int i = 0; src && src[i] && k < cap - 1; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '|') c = '/';
        if (c >= 32u && c <= 126u) dst[k++] = (char)c;
    }
    dst[k] = 0;
}

static const char *vb_basename(const char *path) {
    if (!path) return "";
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/') base = p + 1;
    }
    return *base ? base : path;
}

static int vb_ends_with_ci(const char *s, const char *suf) {
    unsigned long sl = vu_strlen(s);
    unsigned long fl = vu_strlen(suf);
    if (fl > sl) return 0;
    const char *p = s + (sl - fl);
    for (unsigned long i = 0; i < fl; ++i) {
        if (vu_tolower(p[i]) != vu_tolower(suf[i])) return 0;
    }
    return 1;
}

static int vb_is_code_path(const char *path) {
    return vb_ends_with_ci(path, ".c") ||
           vb_ends_with_ci(path, ".h") ||
           vb_ends_with_ci(path, ".cpp") ||
           vb_ends_with_ci(path, ".vibe") ||
           vb_ends_with_ci(path, ".s") ||
           vb_ends_with_ci(path, ".asm") ||
           vb_ends_with_ci(path, ".mk");
}

static void vb_make_rev_path(char *out, int cap, const char *base,
                             const char *ext, int rev) {
    int p = 0;
    out[0] = 0;
    vb_sb_str(out, &p, cap, base);
    if (rev > 1) {
        vb_sb_char(out, &p, cap, '-');
        vb_sb_int(out, &p, cap, rev);
    }
    vb_sb_str(out, &p, cap, ext);
}

static int vb_parse_uint_span(const char *s, int len, unsigned int *out) {
    if (len <= 0) return 0;
    unsigned int v = 0;
    for (int i = 0; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10u + (unsigned int)(s[i] - '0');
    }
    *out = v;
    return 1;
}

static int vb_is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static int vb_is_italic_star(const char *s, int i, int end) {
    if (s[i] != '*') return 0;
    if (i + 1 < end && s[i + 1] == '*') return 0;
    if (i > 0 && s[i - 1] == '*') return 0;
    int prev_sp = (i == 0 || s[i - 1] == ' ');
    int next_sp = (i + 1 >= end || s[i + 1] == ' ');
    return !(prev_sp && next_sp);
}

/* Strip inline markdown markers (**bold**, `code`, *italic*) to plain visible
 * text so column lengths and live search positions match rendered glyphs 1:1. */
static int vb_strip_inline(const char *in, char *out, int cap) {
    int len = ag_slen(in);
    int k = 0;
    int in_code = 0;
    for (int i = 0; i < len && k < cap - 1; ) {
        if (in[i] == '`') {
            in_code = !in_code;
            ++i;
            continue;
        }
        if (!in_code && i + 1 < len && in[i] == '*' && in[i + 1] == '*') {
            i += 2;
            continue;
        }
        if (!in_code && vb_is_italic_star(in, i, len)) {
            ++i;
            continue;
        }
        out[k++] = in[i++];
    }
    out[k] = 0;
    return k;
}

static int vb_line_has_inline_md(unsigned char kind) {
    return kind == VBL_BODY || kind == VBL_BULLET || kind == VBL_QUOTE;
}

static int vb_line_plain_text(const VbLine *ln, char *out, int cap) {
    if (vb_line_has_inline_md(ln->kind)) {
        return vb_strip_inline(ln->text, out, cap);
    }
    ag_scpy(out, ln->text, cap);
    return ag_slen(out);
}

/* =========================================================================
 * Allocation & Geometry Helpers
 * ========================================================================= */

static int vb_alloc_buffers(VbApp *st, int open_canvas) {
    if (open_canvas) {
        if (ag_init() < 0) return -VIBE_ENOMEM;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }
    if (!st->lines) {
        st->lines = (VbLine *)vibe_alloc((unsigned)(VB_MAX_LINES * sizeof(VbLine)));
        if (!st->lines) return -VIBE_ENOMEM;
    }
    if (!st->pages) {
        st->pages = (VbPage *)vibe_alloc((unsigned)(VB_MAX_PAGES * sizeof(VbPage)));
        if (!st->pages) return -VIBE_ENOMEM;
    }
    if (!st->matches) {
        st->matches = (VbMatch *)vibe_alloc((unsigned)(VB_MAX_MATCHES * sizeof(VbMatch)));
        if (!st->matches) return -VIBE_ENOMEM;
    }
    return 0;
}

static void vb_page_rect(const VbApp *st, int *px, int *py, int *pw, int *ph) {
    if (st->sidebar_vis) {
        *px = VB_SIDEBAR_W + 10;
        *pw = AG_W - *px - 10;
    } else {
        *px = 32;
        *pw = AG_W - 64;
    }
    *py = st->search_open ? (VB_TOPBAR_H + VB_SEARCH_H + 6) : (VB_TOPBAR_H + 6);
    *ph = VB_FOOTER_Y - *py - 6;
}

static void vb_compute_metrics(VbApp *st) {
    int px, py, pw, ph;
    vb_page_rect(st, &px, &py, &pw, &ph);
    int pad_l = st->sidebar_vis ? 22 : 26;
    int pad_r = st->sidebar_vis ? 20 : 24;
    int inner_w = pw - pad_l - pad_r;
    st->chars_per_line = ag_clamp(inner_w / 6, 36, 94);
    st->h1_chars_per_line = ag_clamp(inner_w / 12, 20, 46);
    st->body_px_h = ag_max(ph - 44, 120);
}

/* =========================================================================
 * Markdown & Source Code Parser + Pagination Engine
 * ========================================================================= */

static unsigned char vb_kind_height(unsigned char kind) {
    switch (kind) {
    case VBL_H1:       return 20;
    case VBL_H2:       return 16;
    case VBL_H3:       return 13;
    case VBL_BODY:     return 11;
    case VBL_BULLET:   return 11;
    case VBL_QUOTE:    return 11;
    case VBL_CODE_TOP: return 11;
    case VBL_CODE:     return 10;
    case VBL_CODE_BOT: return 6;
    case VBL_RULE:     return 10;
    default:           return 6;
    }
}

static int vb_push_line(VbApp *st, unsigned char kind, unsigned char chapter,
                        unsigned char indent, unsigned int src_off,
                        unsigned short line_no, const char *text) {
    if (st->line_count >= VB_MAX_LINES) return -1;
    int idx = st->line_count++;
    VbLine *ln = &st->lines[idx];
    ln->kind = kind;
    ln->chapter = chapter;
    ln->indent = indent;
    ln->height = vb_kind_height(kind);
    ln->src_off = src_off;
    ln->line_no = line_no;
    ag_scpy(ln->text, text ? text : "", VB_LINE_TEXT_MAX);
    return idx;
}

static void vb_add_toc(VbApp *st, int level, int line_idx,
                       unsigned int src_off, const char *title) {
    if (st->toc_count >= VB_MAX_TOC) return;
    VbTocEntry *e = &st->toc[st->toc_count++];
    e->level = level;
    e->line_idx = line_idx;
    e->page_idx = 0;
    e->src_off = src_off;
    char plain[VB_LINE_TEXT_MAX];
    vb_strip_inline(title, plain, VB_LINE_TEXT_MAX);
    ag_scpy(e->title, plain, VB_TOC_TITLE_MAX);
}

/* Count visible characters in a raw markdown span [start, end). */
static int vb_visible_span_len(const char *s, int start, int end, int md_inline) {
    if (!md_inline) return end - start;
    int vis = 0;
    int in_code = 0;
    for (int i = start; i < end; ) {
        if (s[i] == '`') { in_code = !in_code; ++i; continue; }
        if (!in_code && i + 1 < end && s[i] == '*' && s[i + 1] == '*') {
            i += 2;
            continue;
        }
        if (!in_code && vb_is_italic_star(s, i, end)) { ++i; continue; }
        ++vis;
        ++i;
    }
    return vis;
}

/* Word-wrap a paragraph/heading/quote/bullet cleanly into VbLine rows.
 * Balances 2-line H1 chapter headings for book-quality typography, and carries
 * inline **bold** / `code` / *italic* state cleanly across wrapped lines. */
static void vb_wrap_and_push(VbApp *st, const char *text, unsigned char kind,
                             unsigned char chapter, unsigned char first_indent,
                             unsigned char cont_indent, int max_cols,
                             unsigned int src_off) {
    int md_inline = vb_line_has_inline_md(kind);
    int len = ag_slen(text);
    int pos = 0;
    int first = 1;
    int bold = 0, code = 0, ital = 0;

    if (len == 0) return;

    /* Balance 2-line H1 chapter titles so no tiny trailing word dangles alone */
    if (kind == VBL_H1 && len > max_cols && len <= max_cols * 2) {
        int best_sp = -1;
        int best_diff = 9999;
        for (int i = 1; i < len - 1; ++i) {
            if (text[i] == ' ') {
                int l1 = i;
                int l2 = len - i - 1;
                if (l1 <= max_cols && l2 <= max_cols) {
                    int diff = ag_abs(l1 - l2);
                    if (diff < best_diff) {
                        best_diff = diff;
                        best_sp = i;
                    }
                }
            }
        }
        if (best_sp > 0) {
            char half[VB_LINE_TEXT_MAX];
            int n1 = ag_min(best_sp, VB_LINE_TEXT_MAX - 1);
            for (int i = 0; i < n1; ++i) half[i] = text[i];
            half[n1] = 0;
            vb_push_line(st, VBL_H1, chapter, first_indent, src_off, 0, half);

            int rem = len - best_sp - 1;
            int n2 = ag_min(rem, VB_LINE_TEXT_MAX - 1);
            for (int i = 0; i < n2; ++i) half[i] = text[best_sp + 1 + i];
            half[n2] = 0;
            vb_push_line(st, VBL_H1, chapter, cont_indent, src_off, 0, half);
            return;
        }
    }

    while (pos < len && st->line_count < VB_MAX_LINES) {
        while (pos < len && text[pos] == ' ') ++pos;
        if (pos >= len) break;

        unsigned char ind = first ? first_indent : cont_indent;
        int col_budget = max_cols - (int)(ind / 6);
        if (col_budget < 14) col_budget = 14;

        /* Reserve space for any re-opened inline prefix markers */
        char line[VB_LINE_TEXT_MAX];
        int lp = 0;
        line[0] = 0;
        if (md_inline) {
            if (bold) vb_sb_str(line, &lp, VB_LINE_TEXT_MAX, "**");
            if (ital) vb_sb_char(line, &lp, VB_LINE_TEXT_MAX, '*');
            if (code) vb_sb_char(line, &lp, VB_LINE_TEXT_MAX, '`');
        }

        int seg_start = pos;
        int best_end = pos;
        int scan = pos;
        int vis = 0;
        int s_bold = bold, s_code = code, s_ital = ital;
        int best_bold = bold, best_code = code, best_ital = ital;

        while (scan < len) {
            /* Advance one word (or single chunk if very long) */
            int w_start = scan;
            while (scan < len && text[scan] == ' ') ++scan;
            int word_begin = scan;
            while (scan < len && text[scan] != ' ') ++scan;
            int w_end = scan;

            /* Simulate markers across [w_start, w_end) */
            int add_vis = vb_visible_span_len(text, w_start, w_end, md_inline);
            int raw_needed = lp + (w_end - seg_start) + 6;
            if (vis + add_vis <= col_budget && raw_needed < VB_LINE_TEXT_MAX) {
                /* Accept this word */
                if (md_inline) {
                    for (int k = w_start; k < w_end; ) {
                        if (text[k] == '`') { s_code = !s_code; ++k; }
                        else if (!s_code && k + 1 < w_end && text[k] == '*' && text[k + 1] == '*') {
                            s_bold = !s_bold;
                            k += 2;
                        } else if (!s_code && vb_is_italic_star(text, k, w_end)) {
                            s_ital = !s_ital;
                            ++k;
                        } else {
                            ++k;
                        }
                    }
                }
                vis += add_vis;
                best_end = w_end;
                best_bold = s_bold;
                best_code = s_code;
                best_ital = s_ital;
            } else {
                if (best_end == seg_start) {
                    /* Single token wider than col_budget: hard-break cleanly */
                    int k = word_begin;
                    int cvis = 0;
                    s_bold = bold; s_code = code; s_ital = ital;
                    while (k < w_end && cvis < col_budget &&
                           lp + (k - seg_start) < VB_LINE_TEXT_MAX - 6) {
                        if (md_inline && text[k] == '`') {
                            s_code = !s_code; ++k; continue;
                        }
                        if (md_inline && !s_code && k + 1 < w_end &&
                            text[k] == '*' && text[k + 1] == '*') {
                            s_bold = !s_bold; k += 2; continue;
                        }
                        if (md_inline && !s_code && vb_is_italic_star(text, k, w_end)) {
                            s_ital = !s_ital; ++k; continue;
                        }
                        ++cvis;
                        ++k;
                    }
                    if (k == seg_start && k < len) ++k;
                    best_end = k;
                    best_bold = s_bold;
                    best_code = s_code;
                    best_ital = s_ital;
                }
                break;
            }
        }

        for (int i = seg_start; i < best_end && lp < VB_LINE_TEXT_MAX - 5; ++i) {
            line[lp++] = text[i];
        }
        line[lp] = 0;

        /* Close any open inline markers cleanly at end of line */
        if (md_inline) {
            if (best_code) vb_sb_char(line, &lp, VB_LINE_TEXT_MAX, '`');
            if (best_ital) vb_sb_char(line, &lp, VB_LINE_TEXT_MAX, '*');
            if (best_bold) vb_sb_str(line, &lp, VB_LINE_TEXT_MAX, "**");
        }

        unsigned char row_kind = kind;
        if (!first && kind == VBL_BULLET) {
            row_kind = VBL_BODY;
        }
        vb_push_line(st, row_kind, chapter, ind, src_off, 0, line);

        bold = best_bold;
        code = best_code;
        ital = best_ital;
        pos = best_end;
        first = 0;
    }
}

static int vb_is_rule_line(const char *s, int len) {
    int n = 0;
    char ch = 0;
    for (int i = 0; i < len; ++i) {
        if (s[i] == ' ' || s[i] == '\t') continue;
        if (s[i] != '-' && s[i] != '*' && s[i] != '=') return 0;
        if (!ch) ch = s[i];
        if (s[i] != ch) return 0;
        ++n;
    }
    return n >= 3;
}

static void vb_parse_markdown(VbApp *st) {
    static char para[2048];
    static char raw[512];
    int para_len = 0;
    unsigned int para_off = 0;
    int in_code = 0;
    unsigned char cur_chapter = 0;
    int seen_chapter = 0;

    unsigned long p = 0;
    unsigned long n = st->src_len;

    while (p < n && st->line_count < VB_MAX_LINES - 4) {
        unsigned int line_off = (unsigned int)p;
        unsigned long ls = p;
        while (p < n && st->src[p] != '\n') ++p;
        unsigned long le = p;
        if (p < n && st->src[p] == '\n') ++p;
        if (le > ls && st->src[le - 1] == '\r') --le;

        int rlen = (int)(le - ls);
        if (rlen > (int)sizeof(raw) - 1) rlen = (int)sizeof(raw) - 1;
        for (int i = 0; i < rlen; ++i) {
            char c = st->src[ls + (unsigned long)i];
            raw[i] = ((unsigned char)c >= 32u || c == '\t') ? c : ' ';
        }
        raw[rlen] = 0;

        /* Trim trailing spaces */
        while (rlen > 0 && (raw[rlen - 1] == ' ' || raw[rlen - 1] == '\t')) {
            raw[--rlen] = 0;
        }

        /* Handle fenced code blocks ``` */
        if (rlen >= 3 && raw[0] == '`' && raw[1] == '`' && raw[2] == '`') {
            if (para_len > 0) {
                para[para_len] = 0;
                vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                                 st->chars_per_line, para_off);
                para_len = 0;
            }
            if (!in_code) {
                in_code = 1;
                const char *lang = raw + 3;
                while (*lang == ' ') ++lang;
                vb_push_line(st, VBL_CODE_TOP, cur_chapter, 0, line_off, 0, lang);
            } else {
                in_code = 0;
                vb_push_line(st, VBL_CODE_BOT, cur_chapter, 0, line_off, 0, "");
            }
            continue;
        }

        if (in_code) {
            /* Expand tabs and wrap long code lines */
            char exp[256];
            int ep = 0;
            for (int i = 0; i < rlen && ep < (int)sizeof(exp) - 5; ++i) {
                if (raw[i] == '\t') {
                    int spaces = 4 - (ep & 3);
                    while (spaces-- > 0 && ep < (int)sizeof(exp) - 1) exp[ep++] = ' ';
                } else {
                    exp[ep++] = raw[i];
                }
            }
            exp[ep] = 0;
            int code_cols = st->chars_per_line - 3;
            if (code_cols < 24) code_cols = 24;
            if (ep == 0) {
                vb_push_line(st, VBL_CODE, cur_chapter, 0, line_off, 0, "");
            } else {
                int off = 0;
                while (off < ep && st->line_count < VB_MAX_LINES - 2) {
                    char chunk[VB_LINE_TEXT_MAX];
                    int take = ep - off;
                    if (take > code_cols) take = code_cols;
                    if (take > VB_LINE_TEXT_MAX - 1) take = VB_LINE_TEXT_MAX - 1;
                    for (int k = 0; k < take; ++k) chunk[k] = exp[off + k];
                    chunk[take] = 0;
                    vb_push_line(st, VBL_CODE, cur_chapter, 0, line_off, 0, chunk);
                    off += take;
                }
            }
            continue;
        }

        /* Skip leading spaces for block detection */
        int sp = 0;
        while (sp < rlen && raw[sp] == ' ') ++sp;
        const char *s = raw + sp;
        int slen = rlen - sp;

        /* Blank line flushes paragraph */
        if (slen == 0) {
            if (para_len > 0) {
                para[para_len] = 0;
                vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                                 st->chars_per_line, para_off);
                para_len = 0;
            }
            if (st->line_count > 0 && st->lines[st->line_count - 1].kind != VBL_BLANK &&
                st->lines[st->line_count - 1].kind != VBL_H1) {
                vb_push_line(st, VBL_BLANK, cur_chapter, 0, line_off, 0, "");
            }
            continue;
        }

        /* Headings (#, ##, ###) */
        if (s[0] == '#') {
            int h = 0;
            while (h < slen && s[h] == '#' && h < 4) ++h;
            if (h >= 1 && h <= 3 && (h == slen || s[h] == ' ')) {
                if (para_len > 0) {
                    para[para_len] = 0;
                    vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                                     st->chars_per_line, para_off);
                    para_len = 0;
                }
                const char *htxt = s + h;
                while (*htxt == ' ') ++htxt;

                if (h == 1) {
                    if (seen_chapter) {
                        if (cur_chapter < 250) cur_chapter++;
                    }
                    seen_chapter = 1;
                    int first_l = st->line_count;
                    char plain[VB_LINE_TEXT_MAX];
                    vb_strip_inline(htxt, plain, VB_LINE_TEXT_MAX);
                    vb_wrap_and_push(st, plain, VBL_H1, cur_chapter, 0, 0,
                                     st->h1_chars_per_line, line_off);
                    vb_add_toc(st, 1, first_l, line_off, plain);
                    vb_push_line(st, VBL_BLANK, cur_chapter, 0, line_off, 0, "");
                } else if (h == 2) {
                    if (st->line_count > 0 &&
                        st->lines[st->line_count - 1].kind != VBL_BLANK &&
                        st->lines[st->line_count - 1].kind != VBL_H1) {
                        vb_push_line(st, VBL_BLANK, cur_chapter, 0, line_off, 0, "");
                    }
                    int first_l = st->line_count;
                    char plain[VB_LINE_TEXT_MAX];
                    vb_strip_inline(htxt, plain, VB_LINE_TEXT_MAX);
                    vb_wrap_and_push(st, plain, VBL_H2, cur_chapter, 0, 0,
                                     st->chars_per_line - 2, line_off);
                    vb_add_toc(st, 2, first_l, line_off, plain);
                } else {
                    char plain[VB_LINE_TEXT_MAX];
                    vb_strip_inline(htxt, plain, VB_LINE_TEXT_MAX);
                    vb_wrap_and_push(st, plain, VBL_H3, cur_chapter, 0, 0,
                                     st->chars_per_line, line_off);
                }
                continue;
            }
        }

        /* Horizontal rule */
        if (vb_is_rule_line(s, slen)) {
            if (para_len > 0) {
                para[para_len] = 0;
                vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                                 st->chars_per_line, para_off);
                para_len = 0;
            }
            vb_push_line(st, VBL_RULE, cur_chapter, 0, line_off, 0, "");
            continue;
        }

        /* Blockquote (> ...) */
        if (s[0] == '>' && (slen == 1 || s[1] == ' ')) {
            if (para_len > 0) {
                para[para_len] = 0;
                vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                                 st->chars_per_line, para_off);
                para_len = 0;
            }
            const char *qt = s + 1;
            while (*qt == ' ') ++qt;
            vb_wrap_and_push(st, qt, VBL_QUOTE, cur_chapter, 12, 12,
                             st->chars_per_line - 2, line_off);
            continue;
        }

        /* Bullet list (- item or * item) */
        if ((s[0] == '-' || s[0] == '*') && slen >= 2 && s[1] == ' ') {
            if (para_len > 0) {
                para[para_len] = 0;
                vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                                 st->chars_per_line, para_off);
                para_len = 0;
            }
            const char *bt = s + 2;
            while (*bt == ' ') ++bt;
            vb_wrap_and_push(st, bt, VBL_BULLET, cur_chapter, 12, 12,
                             st->chars_per_line, line_off);
            continue;
        }

        /* Regular paragraph line: merge smoothly with previous paragraph lines */
        if (para_len == 0) {
            para_off = line_off;
        } else if (para_len < (int)sizeof(para) - 2) {
            para[para_len++] = ' ';
        }
        for (int i = 0; i < slen && para_len < (int)sizeof(para) - 1; ++i) {
            para[para_len++] = s[i];
        }
        para[para_len] = 0;

        /* Flush overly long paragraphs so para[] never truncates */
        if (para_len > (int)sizeof(para) - 260) {
            vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                             st->chars_per_line, para_off);
            para_len = 0;
        }
    }

    if (para_len > 0) {
        para[para_len] = 0;
        vb_wrap_and_push(st, para, VBL_BODY, cur_chapter, 0, 0,
                         st->chars_per_line, para_off);
    }
    if (in_code) {
        vb_push_line(st, VBL_CODE_BOT, cur_chapter, 0, (unsigned int)n, 0, "");
    }
}

static void vb_parse_source_code(VbApp *st) {
    /* Header banner for source files (.c, .vibe, .h, .asm, etc.) */
    int hdr_line = vb_push_line(st, VBL_H1, 0, 0, 0, 0, st->doc_title);
    vb_add_toc(st, 1, hdr_line, 0, st->doc_title);
    vb_push_line(st, VBL_CODE_TOP, 0, 0, 0, 0, vb_basename(st->ext_path));

    int code_cols = st->chars_per_line - 7; /* room for 4-digit line numbers */
    if (code_cols < 24) code_cols = 24;

    unsigned long p = 0;
    unsigned long n = st->src_len;
    unsigned short line_no = 1;

    while (p < n && st->line_count < VB_MAX_LINES - 2) {
        unsigned int line_off = (unsigned int)p;
        unsigned long ls = p;
        while (p < n && st->src[p] != '\n') ++p;
        unsigned long le = p;
        if (p < n && st->src[p] == '\n') ++p;
        if (le > ls && st->src[le - 1] == '\r') --le;

        char exp[256];
        int ep = 0;
        for (unsigned long i = ls; i < le && ep < (int)sizeof(exp) - 5; ++i) {
            char c = st->src[i];
            if (c == '\t') {
                int sp = 4 - (ep & 3);
                while (sp-- > 0 && ep < (int)sizeof(exp) - 1) exp[ep++] = ' ';
            } else if ((unsigned char)c >= 32u && (unsigned char)c <= 126u) {
                exp[ep++] = c;
            }
        }
        exp[ep] = 0;

        /* Auto-detect top-level C / Vibe functions for TOC navigation */
        if (ep > 4 && exp[0] != ' ' && exp[0] != '/' && exp[0] != '*' &&
            exp[0] != '#' && exp[0] != '{' && exp[0] != '}') {
            int has_paren = 0;
            for (int i = 0; i < ep; ++i) {
                if (exp[i] == '(') { has_paren = 1; break; }
                if (exp[i] == ';' || exp[i] == '=') break;
            }
            if (has_paren && st->toc_count < VB_MAX_TOC) {
                vb_add_toc(st, 2, st->line_count, line_off, exp);
            }
        }

        if (ep == 0) {
            vb_push_line(st, VBL_CODE, 0, 0, line_off, line_no, "");
        } else {
            int off = 0;
            while (off < ep && st->line_count < VB_MAX_LINES - 2) {
                char chunk[VB_LINE_TEXT_MAX];
                int take = ep - off;
                if (take > code_cols) take = code_cols;
                if (take > VB_LINE_TEXT_MAX - 1) take = VB_LINE_TEXT_MAX - 1;
                for (int k = 0; k < take; ++k) chunk[k] = exp[off + k];
                chunk[take] = 0;
                vb_push_line(st, VBL_CODE, 0, 0, line_off,
                             off == 0 ? line_no : 0, chunk);
                off += take;
            }
        }
        if (line_no < 65000u) ++line_no;
    }

    vb_push_line(st, VBL_CODE_BOT, 0, 0, (unsigned int)n, 0, "");
}

static void vb_build_pages(VbApp *st) {
    st->page_count = 0;
    if (st->line_count == 0) {
        vb_push_line(st, VBL_BODY, 0, 0, 0, 0, "(Empty document)");
    }

    int i = 0;
    while (i < st->line_count && st->page_count < VB_MAX_PAGES) {
        /* Skip leading blank lines on a new page */
        while (i < st->line_count && st->lines[i].kind == VBL_BLANK) ++i;
        if (i >= st->line_count) break;

        VbPage *pg = &st->pages[st->page_count++];
        pg->first_line = i;
        pg->line_count = 0;
        pg->chapter_idx = (int)st->lines[i].chapter;

        int y = 0;
        while (i < st->line_count) {
            VbLine *ln = &st->lines[i];

            /* Start a fresh page on every new Chapter H1 (after page's first line) */
            if (ln->kind == VBL_H1 && pg->line_count > 0 &&
                st->lines[i - 1].kind != VBL_H1) {
                break;
            }

            int h = (int)ln->height;
            /* Avoid orphaned H2/H3 at the very bottom of a page */
            if ((ln->kind == VBL_H2 || ln->kind == VBL_H3) &&
                pg->line_count > 0 && y + h + 22 > st->body_px_h) {
                break;
            }
            if (pg->line_count > 0 && y + h > st->body_px_h) {
                break;
            }

            y += h;
            pg->line_count++;
            ++i;
        }
    }

    if (st->page_count == 0) {
        st->pages[0].first_line = 0;
        st->pages[0].line_count = st->line_count;
        st->pages[0].chapter_idx = 0;
        st->page_count = 1;
    }

    /* Resolve every TOC entry's exact page index */
    for (int t = 0; t < st->toc_count; ++t) {
        int target_line = st->toc[t].line_idx;
        int found = 0;
        for (int p = 0; p < st->page_count; ++p) {
            int fl = st->pages[p].first_line;
            int ll = fl + st->pages[p].line_count;
            if (target_line >= fl && target_line < ll) {
                found = p;
                break;
            }
            if (target_line >= fl) found = p;
        }
        st->toc[t].page_idx = found;
    }

    /* Synthesize fallback TOC for plain files that had no headings */
    if (st->toc_count == 0) {
        vb_add_toc(st, 1, 0, 0, st->doc_title);
        st->toc[0].page_idx = 0;
        int step = (st->page_count > 12) ? (st->page_count / 6) : 3;
        if (step < 2) step = 2;
        for (int p = step; p < st->page_count && st->toc_count < VB_MAX_TOC; p += step) {
            char lbl[VB_TOC_TITLE_MAX];
            int pos = 0;
            lbl[0] = 0;
            vb_sb_str(lbl, &pos, VB_TOC_TITLE_MAX, "Page ");
            vb_sb_int(lbl, &pos, VB_TOC_TITLE_MAX, p + 1);
            int fl = st->pages[p].first_line;
            vb_add_toc(st, 2, fl, st->lines[fl].src_off, lbl);
            st->toc[st->toc_count - 1].page_idx = p;
        }
    }
}

static unsigned int vb_current_src_off(const VbApp *st) {
    if (st->page_count <= 0 || st->line_count <= 0) return 0u;
    int p = ag_clamp(st->cur_page, 0, st->page_count - 1);
    int fl = st->pages[p].first_line;
    if (fl < 0 || fl >= st->line_count) return 0u;
    return st->lines[fl].src_off;
}

static int vb_page_for_src_off(const VbApp *st, unsigned int off, int page_hint) {
    if (st->page_count <= 0) return 0;
    int best = 0;
    for (int p = 0; p < st->page_count; ++p) {
        int fl = st->pages[p].first_line;
        if (fl >= 0 && fl < st->line_count) {
            if (st->lines[fl].src_off <= off) best = p;
            else break;
        }
    }
    if (off == 0u && page_hint > 1) {
        best = ag_clamp(page_hint - 1, 0, st->page_count - 1);
    }
    return ag_clamp(best, 0, st->page_count - 1);
}

/* Forward declaration for search refresh on reflow */
static void vb_run_search(VbApp *st, int jump_to_match);

static void vb_reflow(VbApp *st, int preserve_pos) {
    unsigned int anchor_off = preserve_pos ? vb_current_src_off(st) : 0u;
    vb_compute_metrics(st);
    st->line_count = 0;
    st->toc_count = 0;
    st->toc_scroll = 0;

    if (st->doc_mode == DOC_CODE) {
        vb_parse_source_code(st);
    } else {
        vb_parse_markdown(st);
    }
    vb_build_pages(st);

    if (preserve_pos) {
        st->cur_page = vb_page_for_src_off(st, anchor_off, 1);
    } else {
        st->cur_page = 0;
    }

    if (st->query[0]) {
        vb_run_search(st, 0);
    } else {
        st->match_count = 0;
        st->cur_match = -1;
    }
}

/* =========================================================================
 * Document Loaders (Built-in Handbook & External Files)
 * ========================================================================= */

static void vb_load_handbook(VbApp *st) {
    st->src = VB_HANDBOOK_MD;
    st->src_len = vu_strlen(VB_HANDBOOK_MD);
    st->doc_mode = DOC_MARKDOWN;
    st->is_handbook = 1;
    ag_scpy(st->doc_id, "handbook", VB_BM_DOC_MAX);
    ag_scpy(st->doc_title, "VibeOS Systems Handbook", VB_TITLE_MAX);
    vb_reflow(st, 0);
}

static int vb_load_external_file(VbApp *st, const char *path) {
    unsigned long sz = 0;
    char *buf = vu_read_all(path, &sz);
    if (!buf) return -1;
    if (sz > VB_MAX_FILE_BYTES) sz = VB_MAX_FILE_BYTES;
    buf[sz] = 0;

    st->ext_buf = buf;
    st->ext_len = sz;
    st->src = buf;
    st->src_len = sz;
    st->doc_mode = vb_is_code_path(path) ? DOC_CODE : DOC_MARKDOWN;
    st->is_handbook = 0;
    ag_scpy(st->ext_path, path, VB_PATH_MAX);
    vb_sanitize_copy(st->doc_id, vb_basename(path), VB_BM_DOC_MAX);
    if (!st->doc_id[0]) ag_scpy(st->doc_id, "file", VB_BM_DOC_MAX);
    ag_scpy(st->doc_title, vb_basename(path), VB_TITLE_MAX);
    vb_reflow(st, 0);
    return 0;
}

/* =========================================================================
 * Live Search Engine (Case-Insensitive Substring Across All Pages)
 * ========================================================================= */

static void vb_run_search(VbApp *st, int jump_to_match) {
    st->match_count = 0;
    st->cur_match = -1;
    int qlen = ag_slen(st->query);
    if (qlen <= 0 || st->page_count <= 0) return;

    char plain[VB_LINE_TEXT_MAX];
    for (int p = 0; p < st->page_count && st->match_count < VB_MAX_MATCHES; ++p) {
        int fl = st->pages[p].first_line;
        int lc = st->pages[p].line_count;
        for (int k = 0; k < lc && st->match_count < VB_MAX_MATCHES; ++k) {
            int li = fl + k;
            const VbLine *ln = &st->lines[li];
            if (ln->kind == VBL_BLANK || ln->kind == VBL_RULE ||
                ln->kind == VBL_CODE_TOP || ln->kind == VBL_CODE_BOT) {
                continue;
            }
            int plen = vb_line_plain_text(ln, plain, VB_LINE_TEXT_MAX);
            for (int c = 0; c + qlen <= plen && st->match_count < VB_MAX_MATCHES; ++c) {
                int ok = 1;
                for (int j = 0; j < qlen; ++j) {
                    if (vu_tolower(plain[c + j]) != vu_tolower(st->query[j])) {
                        ok = 0;
                        break;
                    }
                }
                if (ok) {
                    VbMatch *m = &st->matches[st->match_count++];
                    m->page = p;
                    m->line_idx = li;
                    m->vis_col = c;
                    m->vis_len = qlen;
                    c += qlen - 1;
                }
            }
        }
    }

    if (st->match_count > 0) {
        int pick = 0;
        for (int i = 0; i < st->match_count; ++i) {
            if (st->matches[i].page >= st->cur_page) {
                pick = i;
                break;
            }
        }
        st->cur_match = pick;
        if (jump_to_match) {
            st->cur_page = st->matches[pick].page;
        }
    }
}

static void vb_step_match(VbApp *st, int delta) {
    if (st->match_count <= 0) return;
    if (st->cur_match < 0) st->cur_match = 0;
    else {
        st->cur_match = (st->cur_match + delta) % st->match_count;
        if (st->cur_match < 0) st->cur_match += st->match_count;
    }
    st->cur_page = st->matches[st->cur_match].page;
}

/* =========================================================================
 * Persistent Bookmarks Serialization & VibeFS I/O
 * ========================================================================= */

static int vb_serialize_bookmarks(const VbBookmark *bms, int count,
                                  char *out, int cap) {
    int p = 0;
    out[0] = 0;
    vb_sb_str(out, &p, cap, "VIBEBOOKS_BM 1\n");
    for (int i = 0; i < count && i < VB_MAX_BOOKMARKS; ++i) {
        char sdoc[VB_BM_DOC_MAX];
        char slbl[VB_BM_LABEL_MAX];
        vb_sanitize_copy(sdoc, bms[i].doc_id, VB_BM_DOC_MAX);
        vb_sanitize_copy(slbl, bms[i].label, VB_BM_LABEL_MAX);
        if (!sdoc[0]) ag_scpy(sdoc, "handbook", VB_BM_DOC_MAX);
        if (!slbl[0]) ag_scpy(slbl, "Bookmark", VB_BM_LABEL_MAX);

        vb_sb_str(out, &p, cap, "BM|");
        vb_sb_str(out, &p, cap, sdoc);
        vb_sb_char(out, &p, cap, '|');
        vb_sb_int(out, &p, cap, bms[i].page_hint);
        vb_sb_char(out, &p, cap, '|');
        vb_sb_int(out, &p, cap, (long)bms[i].src_off);
        vb_sb_char(out, &p, cap, '|');
        vb_sb_str(out, &p, cap, slbl);
        vb_sb_char(out, &p, cap, '\n');
    }
    return p;
}

static int vb_deserialize_bookmarks(const char *src, int len,
                                    VbBookmark *out, int max_out) {
    int pos = 0;
    int saw_hdr = 0;
    int count = 0;

    while (pos < len) {
        int ls = pos;
        while (pos < len && src[pos] != '\n') ++pos;
        int le = pos;
        if (pos < len && src[pos] == '\n') ++pos;
        if (le > ls && src[le - 1] == '\r') --le;

        const char *line = src + ls;
        int llen = le - ls;
        if (llen <= 0) continue;

        if (!saw_hdr) {
            if (llen >= 14 && vu_strncmp(line, "VIBEBOOKS_BM 1", 14) == 0) {
                saw_hdr = 1;
                continue;
            }
            return -1;
        }

        if (llen > 3 && vu_strncmp(line, "BM|", 3) == 0 && count < max_out) {
            const char *fs[4];
            int fl[4];
            int cur = 3;
            int f = 0;
            while (f < 3 && cur <= llen) {
                fs[f] = line + cur;
                int st0 = cur;
                while (cur < llen && line[cur] != '|') ++cur;
                fl[f] = cur - st0;
                if (cur < llen && line[cur] == '|') ++cur;
                ++f;
            }
            if (f < 3) continue;
            fs[3] = line + cur;
            fl[3] = (cur <= llen) ? (llen - cur) : 0;

            unsigned int pg = 1u, off = 0u;
            if (!vb_parse_uint_span(fs[1], fl[1], &pg)) continue;
            if (!vb_parse_uint_span(fs[2], fl[2], &off)) continue;

            VbBookmark *bm = &out[count++];
            int dl = ag_min(fl[0], VB_BM_DOC_MAX - 1);
            for (int i = 0; i < dl; ++i) bm->doc_id[i] = fs[0][i];
            bm->doc_id[dl] = 0;

            int ll = ag_min(fl[3], VB_BM_LABEL_MAX - 1);
            for (int i = 0; i < ll; ++i) bm->label[i] = fs[3][i];
            bm->label[ll] = 0;

            bm->page_hint = (int)pg;
            bm->src_off = off;
        }
    }
    return saw_hdr ? count : -1;
}

static long vb_save_bookmarks_file(const VbBookmark *bms, int count,
                                   const char *base, const char *ext,
                                   char *saved_path, int saved_cap) {
    int len = vb_serialize_bookmarks(bms, count, g_bm_ser, VB_BM_SER_CAP);
    if (len <= 0) return -VIBE_EINVAL;

    char path[VB_PATH_MAX];
    long rc = -VIBE_EEXIST;
    for (int rev = 1; rev <= 99; ++rev) {
        vb_make_rev_path(path, VB_PATH_MAX, base, ext, rev);
        rc = vibe_save_file(path, g_bm_ser, (unsigned)len);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }
    if (rc >= 0 && saved_path && saved_cap > 0) {
        ag_scpy(saved_path, path, saved_cap);
    }
    return rc;
}

static int vb_load_bookmarks_file(const char *path, VbBookmark *out, int max_out) {
    long n = vibe_read_file(path, g_bm_ser, VB_BM_SER_CAP - 1u);
    if (n < 0) return -1;
    g_bm_ser[n] = 0;
    return vb_deserialize_bookmarks(g_bm_ser, (int)n, out, max_out);
}

static int vb_load_latest_bookmarks(VbApp *st) {
    char path[VB_PATH_MAX];
    char latest[VB_PATH_MAX];
    latest[0] = 0;

    for (int rev = 1; rev <= 99; ++rev) {
        vb_make_rev_path(path, VB_PATH_MAX, "/home/user/bookmarks", ".txt", rev);
        long sz = vibe_file_size(path);
        if (sz > 0) {
            ag_scpy(latest, path, VB_PATH_MAX);
        } else {
            break;
        }
    }
    if (!latest[0]) return 0;

    int n = vb_load_bookmarks_file(latest, g_bm_tmp, VB_MAX_BOOKMARKS);
    if (n >= 0) {
        st->bm_count = n;
        for (int i = 0; i < n; ++i) {
            vu_memcpy(&st->bms[i], &g_bm_tmp[i], sizeof(VbBookmark));
        }
        ag_scpy(st->last_bm_path, latest, VB_PATH_MAX);
        return n;
    }
    return 0;
}

static int vb_find_bookmark_on_page(const VbApp *st, int page_idx) {
    for (int i = 0; i < st->bm_count; ++i) {
        if (!ag_streq(st->bms[i].doc_id, st->doc_id)) continue;
        int bp = vb_page_for_src_off(st, st->bms[i].src_off, st->bms[i].page_hint);
        if (bp == page_idx) return i;
    }
    return -1;
}

static void vb_chapter_title_for_page(const VbApp *st, int page_idx,
                                      char *out, int cap) {
    int best = -1;
    for (int t = 0; t < st->toc_count; ++t) {
        if (st->toc[t].level == 1 && st->toc[t].page_idx <= page_idx) {
            best = t;
        }
    }
    if (best >= 0) {
        ag_scpy(out, st->toc[best].title, cap);
    } else {
        ag_scpy(out, st->doc_title, cap);
    }
}

static void vb_toggle_bookmark_current(VbApp *st) {
    int existing = vb_find_bookmark_on_page(st, st->cur_page);
    if (existing >= 0) {
        for (int i = existing; i + 1 < st->bm_count; ++i) {
            vu_memcpy(&st->bms[i], &st->bms[i + 1], sizeof(VbBookmark));
        }
        st->bm_count--;
        char saved[VB_PATH_MAX];
        saved[0] = 0;
        long rc = vb_save_bookmarks_file(st->bms, st->bm_count,
                                         "/home/user/bookmarks", ".txt",
                                         saved, VB_PATH_MAX);
        if (rc >= 0) {
            ag_scpy(st->last_bm_path, saved, VB_PATH_MAX);
            vb_set_status2(st, "Bookmark removed -> ", saved);
        } else {
            vb_set_status(st, "Bookmark removed (memory)");
        }
        return;
    }

    if (st->bm_count >= VB_MAX_BOOKMARKS) {
        vb_set_status(st, "Bookmark list full (max 32)");
        return;
    }

    VbBookmark *bm = &st->bms[st->bm_count++];
    ag_scpy(bm->doc_id, st->doc_id, VB_BM_DOC_MAX);
    bm->src_off = vb_current_src_off(st);
    bm->page_hint = st->cur_page + 1;

    /* Build a concise meaningful label from nearest heading or current line */
    char lbl[VB_BM_LABEL_MAX];
    lbl[0] = 0;
    int best_toc = -1;
    for (int t = 0; t < st->toc_count; ++t) {
        if (st->toc[t].page_idx <= st->cur_page) best_toc = t;
    }
    if (best_toc >= 0) {
        vb_sanitize_copy(lbl, st->toc[best_toc].title, VB_BM_LABEL_MAX);
    } else if (st->page_count > 0) {
        int fl = st->pages[st->cur_page].first_line;
        char plain[VB_LINE_TEXT_MAX];
        vb_line_plain_text(&st->lines[fl], plain, VB_LINE_TEXT_MAX);
        vb_sanitize_copy(lbl, plain, VB_BM_LABEL_MAX);
    }
    if (!lbl[0]) ag_scpy(lbl, st->doc_title, VB_BM_LABEL_MAX);
    ag_scpy(bm->label, lbl, VB_BM_LABEL_MAX);

    char saved[VB_PATH_MAX];
    saved[0] = 0;
    long rc = vb_save_bookmarks_file(st->bms, st->bm_count,
                                     "/home/user/bookmarks", ".txt",
                                     saved, VB_PATH_MAX);
    if (rc >= 0) {
        ag_scpy(st->last_bm_path, saved, VB_PATH_MAX);
        vb_set_status2(st, "Bookmarked -> ", saved);
    } else {
        vb_set_status(st, "Bookmarked page (save err)");
    }
}

static void vb_delete_bookmark_idx(VbApp *st, int idx) {
    if (idx < 0 || idx >= st->bm_count) return;
    for (int i = idx; i + 1 < st->bm_count; ++i) {
        vu_memcpy(&st->bms[i], &st->bms[i + 1], sizeof(VbBookmark));
    }
    st->bm_count--;
    if (st->bm_scroll > 0 && st->bm_scroll >= st->bm_count) {
        st->bm_scroll = ag_max(0, st->bm_count - 1);
    }
    char saved[VB_PATH_MAX];
    saved[0] = 0;
    long rc = vb_save_bookmarks_file(st->bms, st->bm_count,
                                     "/home/user/bookmarks", ".txt",
                                     saved, VB_PATH_MAX);
    if (rc >= 0) {
        ag_scpy(st->last_bm_path, saved, VB_PATH_MAX);
        vb_set_status2(st, "Deleted bookmark -> ", saved);
    } else {
        vb_set_status(st, "Deleted bookmark");
    }
}

/* =========================================================================
 * Custom Crisp Drawing Helpers & Syntax Highlighting
 * ========================================================================= */

static void vb_text_bold(int x, int y, const char *s, unsigned rgb) {
    ag_text(x, y, s, rgb);
    ag_text(x + 1, y, s, rgb);
}

static void vb_text_bold_clip(int x, int y, int max_w, const char *s, unsigned rgb) {
    ag_text_clip(x, y, max_w, s, rgb);
    ag_text_clip(x + 1, y, max_w - 1, s, rgb);
}

/* Miniature open-book icon (12x10) for the top studio bar */
static void vb_draw_book_icon(int x, int y, const VbTheme *th) {
    /* Left & right page leaves */
    ag_rect(x, y + 1, 5, 8, th->paper);
    ag_rect(x + 7, y + 1, 5, 8, th->paper);
    ag_rect(x + 5, y + 2, 2, 7, th->accent);
    /* Page text lines */
    ag_rect(x + 1, y + 3, 3, 1, th->muted);
    ag_rect(x + 1, y + 5, 3, 1, th->muted);
    ag_rect(x + 8, y + 3, 3, 1, th->muted);
    ag_rect(x + 8, y + 5, 3, 1, th->muted);
    /* Book cover edges */
    ag_rect(x, y + 9, 5, 1, th->accent);
    ag_rect(x + 7, y + 9, 5, 1, th->accent);
}

/* Classic notched silk bookmark ribbon */
static void vb_draw_ribbon(int x, int y, int w, int h, int active, const VbTheme *th) {
    if (!active) {
        /* Faint clickable stub outline when unbookmarked */
        unsigned c = ag_blend(th->paper, th->muted, 90);
        ag_rect(x, y, w, 1, c);
        ag_rect(x, y, 1, h - 5, c);
        ag_rect(x + w - 1, y, 1, h - 5, c);
        ag_line(x, y + h - 5, x + w / 2, y + h - 8, c);
        ag_line(x + w - 1, y + h - 5, x + w / 2, y + h - 8, c);
        return;
    }
    int mid = w / 2;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            int notch_dist = ag_abs(col - mid);
            if (row > h - 1 - (mid - notch_dist)) continue;
            unsigned c = th->ribbon;
            if (col == 1 || col == w - 2) c = th->ribbon_hi;
            else if (col == 0 || col == w - 1) c = ag_blend(th->ribbon, 0x000000u, 70);
            ag_px(x + col, y + row, c);
        }
    }
}

/* Tiny 5x7 bookmark pip for sidebar items */
static void vb_draw_mini_ribbon(int x, int y, unsigned rgb) {
    ag_rect(x, y, 5, 5, rgb);
    ag_px(x, y + 5, rgb);
    ag_px(x + 1, y + 5, rgb);
    ag_px(x + 3, y + 5, rgb);
    ag_px(x + 4, y + 5, rgb);
    ag_px(x, y + 6, rgb);
    ag_px(x + 4, y + 6, rgb);
}

/* Theme-aware compact topbar/sidebar button */
static int vb_btn(int x, int y, int w, int h, const char *label,
                  int active, unsigned accent_c, const VbTheme *th,
                  int clicked, int mx, int my) {
    unsigned bg = active ? ag_blend(th->btn_bg, accent_c, 110) : th->btn_bg;
    unsigned bd = active ? accent_c : th->btn_border;
    unsigned fg = active ? 0xffffffu : th->btn_text;
    if (active && th == &VB_THEMES[THEME_PAPER]) {
        bg = ag_blend(0xffffffu, accent_c, 185);
    }
    ag_panel(x, y, w, h, bg, bd);
    if (active) ag_rect(x + 1, y + 1, w - 2, 1, ag_blend(accent_c, 0xffffffu, 75));
    int lw = ag_slen(label) * 6;
    int tx = x + (w - lw) / 2;
    if (tx < x + 2) tx = x + 2;
    int ty = y + (h - 7) / 2;
    ag_text_clip(tx, ty, w - 4, label, fg);
    return clicked && ag_hit(mx, my, x, y, w, h);
}

/* Check if visible char (line_idx, vis_col) falls inside any search match.
 * Returns: 0 = no match, 1 = match, 2 = active focused match. */
static int vb_search_hit_at(const VbApp *st, int line_idx, int vis_col) {
    if (st->match_count <= 0) return 0;
    for (int i = 0; i < st->match_count; ++i) {
        const VbMatch *m = &st->matches[i];
        if (m->line_idx == line_idx &&
            vis_col >= m->vis_col && vis_col < m->vis_col + m->vis_len) {
            return (i == st->cur_match) ? 2 : 1;
        }
    }
    return 0;
}

static int vb_is_code_keyword(const char *w, int len) {
    static const char *const KWS[] = {
        "if", "else", "for", "while", "return", "break", "continue",
        "int", "unsigned", "char", "void", "long", "short", "const",
        "static", "struct", "enum", "typedef", "sizeof", "switch", "case",
        "fn", "let", "pub", "mut", "match", "import", "true", "false"
    };
    int n = (int)(sizeof(KWS) / sizeof(KWS[0]));
    for (int i = 0; i < n; ++i) {
        const char *kw = KWS[i];
        int k = 0;
        while (k < len && kw[k] && kw[k] == w[k]) ++k;
        if (k == len && kw[k] == 0) return 1;
    }
    return 0;
}

/* Render a single syntax-tinted code line with optional live search highlight */
static void vb_draw_code_line(const VbApp *st, const VbTheme *th,
                              int line_idx, int x, int y, int max_w,
                              const char *s) {
    int cx = x;
    int x_end = x + max_w - 5;
    int len = ag_slen(s);
    int i = 0;

    while (i < len && cx <= x_end) {
        /* Line comment // or # comment (if # at start of sh/mem or #define) */
        if ((s[i] == '/' && s[i + 1] == '/') ||
            (s[i] == '/' && s[i + 1] == '*')) {
            int in_block = (s[i + 1] == '*');
            while (i < len && cx <= x_end) {
                int hit = vb_search_hit_at(st, line_idx, i);
                unsigned fg = hit ? th->hl_fg : th->code_cmt;
                if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
                ag_char(cx, y, s[i], fg, 1);
                cx += 6;
                if (in_block && i > 1 && s[i - 1] == '*' && s[i] == '/') {
                    ++i;
                    break;
                }
                ++i;
            }
            continue;
        }
        if (s[i] == '#') {
            int is_preproc = (i + 1 < len && s[i + 1] >= 'a' && s[i + 1] <= 'z');
            unsigned col = is_preproc ? th->code_kw : th->code_cmt;
            if (is_preproc) {
                int j = i + 1;
                while (j < len && vb_is_ident_char(s[j])) ++j;
                while (i < j && cx <= x_end) {
                    int hit = vb_search_hit_at(st, line_idx, i);
                    if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
                    ag_char(cx, y, s[i], hit ? th->hl_fg : col, 1);
                    cx += 6; ++i;
                }
            } else {
                while (i < len && cx <= x_end) {
                    int hit = vb_search_hit_at(st, line_idx, i);
                    if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
                    ag_char(cx, y, s[i], hit ? th->hl_fg : col, 1);
                    cx += 6; ++i;
                }
            }
            continue;
        }
        /* String literal "..." or '...' */
        if (s[i] == '"' || s[i] == '\'') {
            char q = s[i];
            int start = i;
            while (i < len && cx <= x_end) {
                int hit = vb_search_hit_at(st, line_idx, i);
                if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
                ag_char(cx, y, s[i], hit ? th->hl_fg : th->code_str, 1);
                cx += 6;
                int done = (i > start && s[i] == q && s[i - 1] != '\\');
                ++i;
                if (done) break;
            }
            continue;
        }
        /* Number literal (decimal or 0x hex) */
        if (s[i] >= '0' && s[i] <= '9') {
            while (i < len && cx <= x_end &&
                   (vb_is_ident_char(s[i]) || s[i] == '.')) {
                int hit = vb_search_hit_at(st, line_idx, i);
                if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
                ag_char(cx, y, s[i], hit ? th->hl_fg : th->code_num, 1);
                cx += 6; ++i;
            }
            continue;
        }
        /* Identifier / Keyword */
        if ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
            s[i] == '_') {
            int j = i;
            while (j < len && vb_is_ident_char(s[j])) ++j;
            unsigned col = vb_is_code_keyword(s + i, j - i) ? th->code_kw : th->code_text;
            while (i < j && cx <= x_end) {
                int hit = vb_search_hit_at(st, line_idx, i);
                if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
                ag_char(cx, y, s[i], hit ? th->hl_fg : col, 1);
                cx += 6; ++i;
            }
            continue;
        }
        /* Punctuation / whitespace */
        int hit = vb_search_hit_at(st, line_idx, i);
        if (hit) ag_rect(cx, y - 1, 6, 9, th->hl_bg);
        ag_char(cx, y, s[i], hit ? th->hl_fg : th->code_text, 1);
        cx += 6;
        ++i;
    }
}

/* Render inline-formatted Markdown line (**bold**, `code`, *italic*) + search hl */
static void vb_draw_rich_line(const VbApp *st, const VbTheme *th,
                              int line_idx, int x, int y, int max_w,
                              const char *s, unsigned base_fg) {
    int len = ag_slen(s);
    int cx = x;
    int x_end = x + max_w - 5;
    int bold = 0, code = 0, ital = 0;
    int vis_col = 0;

    for (int i = 0; i < len && cx <= x_end; ) {
        if (s[i] == '`') {
            code = !code;
            ++i;
            continue;
        }
        if (!code && i + 1 < len && s[i] == '*' && s[i + 1] == '*') {
            bold = !bold;
            i += 2;
            continue;
        }
        if (!code && vb_is_italic_star(s, i, len)) {
            ital = !ital;
            ++i;
            continue;
        }

        int hit = vb_search_hit_at(st, line_idx, vis_col);
        unsigned fg = base_fg;
        if (hit) {
            ag_rect(cx, y - 1, 6, 9, th->hl_bg);
            if (hit == 2) {
                ag_rect(cx, y - 2, 6, 1, th->accent);
                ag_rect(cx, y + 8, 6, 1, th->accent);
            }
            fg = th->hl_fg;
        } else if (code) {
            ag_rect(cx - 1, y - 1, 7, 9, th->code_bg);
            fg = th->code_kw;
        } else if (ital) {
            fg = th->italic;
        } else if (bold) {
            fg = th->h1;
        }

        ag_char(cx, y, s[i], fg, 1);
        if (bold && !code) {
            ag_char(cx + 1, y, s[i], fg, 1);
        }

        cx += 6;
        ++vis_col;
        ++i;
    }
}

/* Render heading text with search highlight support */
static void vb_draw_heading_line(const VbApp *st, const VbTheme *th,
                                 int line_idx, int x, int y, int max_w,
                                 const char *s, unsigned fg, int scale, int bold) {
    int step = 6 * scale;
    int x_end = x + max_w - (5 * scale);
    int cx = x;
    for (int i = 0; s[i] && cx <= x_end; ++i) {
        int hit = vb_search_hit_at(st, line_idx, i);
        unsigned c = hit ? th->hl_fg : fg;
        if (hit) {
            ag_rect(cx, y - 1, step, 7 * scale + 2, th->hl_bg);
        }
        ag_char(cx, y, s[i], c, scale);
        if (bold && scale == 1) {
            ag_char(cx + 1, y, s[i], c, 1);
        }
        cx += step;
    }
}

/* =========================================================================
 * Main Studio Renderer (Immediate-Mode UI + Interactive Hit Testing)
 * ========================================================================= */

static int vb_render(VbApp *st, int clicked, int mx, int my,
                     int *out_quit, int *out_export_bmp) {
    const VbTheme *th = &VB_THEMES[ag_clamp(st->theme, 0, VB_THEME_COUNT - 1)];
    int changed = 0;
    int cur_bookmarked = (vb_find_bookmark_on_page(st, st->cur_page) >= 0);

    /* 1. Cozy desk backdrop */
    ag_clear(th->desk);
    for (int y = VB_TOPBAR_H + 8; y < VB_FOOTER_Y - 4; y += 14) {
        unsigned grain = ag_blend(th->desk, th->paper_edge, 10);
        ag_rect(0, y, AG_W, 1, grain);
    }

    /* 2. Top Studio Header Bar */
    ag_grad_h(0, 0, AG_W, VB_TOPBAR_H, th->chrome_a, th->chrome_b);
    ag_rect(0, VB_TOPBAR_H - 1, AG_W, 1, th->chrome_border);
    vb_draw_book_icon(6, 7, th);
    vb_text_bold(22, 8, "VibeBooks", th->chrome_text);
    ag_rect(82, 6, 1, 12, th->chrome_border);
    ag_text_clip(89, 8, 250, st->doc_title, th->chrome_muted);

    /* Topbar action buttons (right-aligned, carefully spaced) */
    if (vb_btn(346, 4, 30, 16, "TOC", st->sidebar_vis, th->accent, th,
               clicked, mx, my)) {
        st->sidebar_vis = !st->sidebar_vis;
        vb_reflow(st, 1);
        vb_set_status(st, st->sidebar_vis ? "Sidebar shown"
                                          : "Distraction-free fullscreen");
        changed = 1;
    }
    if (vb_btn(379, 4, 34, 16, "Find", st->search_open, th->accent, th,
               clicked, mx, my)) {
        st->search_open = !st->search_open;
        st->cursor_on = 1;
        vb_reflow(st, 1);
        vb_set_status(st, st->search_open ? "Live Search: type query, Enter:Next"
                                          : "Search closed");
        changed = 1;
    }
    if (vb_btn(416, 4, 30, 16, "Sep", st->theme == THEME_SEPIA, 0xb85814u, th,
               clicked, mx, my)) {
        st->theme = THEME_SEPIA;
        vb_set_status(st, "Theme: Warm Sepia");
        changed = 1;
    }
    if (vb_btn(449, 4, 30, 16, "Pap", st->theme == THEME_PAPER, 0x0284c7u, th,
               clicked, mx, my)) {
        st->theme = THEME_PAPER;
        vb_set_status(st, "Theme: Crisp Paper");
        changed = 1;
    }
    if (vb_btn(482, 4, 30, 16, "Ngt", st->theme == THEME_NIGHT, 0x38bdf8u, th,
               clicked, mx, my)) {
        st->theme = THEME_NIGHT;
        vb_set_status(st, "Theme: OLED Night");
        changed = 1;
    }
    if (vb_btn(515, 4, 26, 16, "BM", cur_bookmarked, th->ribbon, th,
               clicked, mx, my)) {
        vb_toggle_bookmark_current(st);
        changed = 1;
    }
    {
        const char *src_lbl = st->is_handbook ? "Notes" : "Book";
        if (vb_btn(544, 4, 38, 16, src_lbl, !st->is_handbook, th->accent, th,
                   clicked, mx, my)) {
            if (st->is_handbook) {
                const char *target = st->cli_path[0] ? st->cli_path
                                                     : "/home/user/notes.txt";
                if (vb_load_external_file(st, target) == 0) {
                    vb_set_status2(st, "Opened ", target);
                } else {
                    vb_set_status2(st, "Not found: ", target);
                }
            } else {
                vb_load_handbook(st);
                vb_set_status(st, "Loaded VibeOS Systems Handbook");
            }
            changed = 1;
        }
    }
    if (vb_btn(585, 4, 28, 16, "BMP", 0, th->accent, th, clicked, mx, my)) {
        if (out_export_bmp) *out_export_bmp = 1;
        changed = 1;
    }
    if (vb_btn(616, 4, 18, 16, "X", 0, AG_DANGER, th, clicked, mx, my)) {
        if (out_quit) *out_quit = 1;
        changed = 1;
    }

    /* Refresh theme pointer in case user just clicked a theme pill */
    th = &VB_THEMES[ag_clamp(st->theme, 0, VB_THEME_COUNT - 1)];
    cur_bookmarked = (vb_find_bookmark_on_page(st, st->cur_page) >= 0);

    /* 3. Left Sidebar: Table of Contents & Persistent Bookmarks */
    if (st->sidebar_vis) {
        ag_rect(0, VB_SIDEBAR_Y, VB_SIDEBAR_W, VB_SIDEBAR_H, th->side_bg);
        ag_rect(VB_SIDEBAR_W - 1, VB_SIDEBAR_Y, 1, VB_SIDEBAR_H, th->side_border);

        /* Build accordion TOC list: show all Level-1 chapters + expanded
         * Level-2 sections belonging to the currently active chapter! */
        int active_toc = 0;
        int active_ch_toc = -1;
        for (int t = 0; t < st->toc_count; ++t) {
            if (st->toc[t].page_idx <= st->cur_page) {
                active_toc = t;
                if (st->toc[t].level == 1) active_ch_toc = t;
            }
        }
        int vis_toc[VB_MAX_TOC];
        int vis_toc_count = 0;
        int cur_l1 = -1;
        for (int t = 0; t < st->toc_count; ++t) {
            if (st->toc[t].level == 1) {
                cur_l1 = t;
                vis_toc[vis_toc_count++] = t;
            } else if (cur_l1 == active_ch_toc || active_ch_toc < 0) {
                vis_toc[vis_toc_count++] = t;
            }
        }
        if (st->toc_scroll > ag_max(0, vis_toc_count - VB_TOC_VIS_ROWS)) {
            st->toc_scroll = ag_max(0, vis_toc_count - VB_TOC_VIS_ROWS);
        }

        /* --- TOC Header --- */
        int ty = VB_SIDEBAR_Y + 4;
        ag_rect(6, ty, VB_SIDEBAR_W - 13, 15, th->side_panel);
        ag_rect(6, ty, 3, 15, th->accent);
        vb_text_bold(13, ty + 4, "CONTENTS", th->h1);

        if (vis_toc_count > VB_TOC_VIS_ROWS) {
            if (vb_btn(VB_SIDEBAR_W - 38, ty + 1, 14, 13, "^", 0, th->accent,
                       th, clicked, mx, my)) {
                if (st->toc_scroll > 0) st->toc_scroll--;
                changed = 1;
            }
            if (vb_btn(VB_SIDEBAR_W - 22, ty + 1, 14, 13, "v", 0, th->accent,
                       th, clicked, mx, my)) {
                if (st->toc_scroll + VB_TOC_VIS_ROWS < vis_toc_count) st->toc_scroll++;
                changed = 1;
            }
        }

        /* --- TOC Rows --- */
        int row_y = ty + 19;
        for (int r = 0; r < VB_TOC_VIS_ROWS; ++r) {
            int vi = st->toc_scroll + r;
            if (vi >= vis_toc_count) break;
            int ti = vis_toc[vi];
            const VbTocEntry *te = &st->toc[ti];
            int is_act = (ti == active_toc) ||
                         (te->level == 1 && ti == active_ch_toc &&
                          active_toc == active_ch_toc);
            int is_act_ch = (te->level == 1 && ti == active_ch_toc);
            int rx = 6, rw = VB_SIDEBAR_W - 13, rh = 15;

            if (is_act) {
                ag_rect(rx, row_y, rw, rh, th->side_active);
                ag_rect(rx, row_y, 2, rh, th->accent);
            } else if (is_act_ch) {
                ag_rect(rx, row_y, 2, rh, th->accent);
            }

            char pnum[10];
            ag_int_str(pnum, te->page_idx + 1);
            int pnw = ag_slen(pnum) * 6;
            ag_text(rx + rw - pnw - 3, row_y + 4, pnum,
                    (is_act || is_act_ch) ? th->accent : th->muted);

            int tx = rx + (te->level == 1 ? 5 : 12);
            int max_tw = rw - (tx - rx) - pnw - 7;
            if (te->level == 1) {
                vb_text_bold_clip(tx, row_y + 4, max_tw, te->title,
                                  (is_act || is_act_ch) ? th->h1 : th->ink);
            } else {
                ag_rect(rx + 6, row_y + 7, 2, 2, is_act ? th->accent : th->muted);
                ag_text_clip(tx, row_y + 4, max_tw, te->title,
                             is_act ? th->ink : th->muted);
            }

            if (clicked && ag_hit(mx, my, rx, row_y, rw, rh)) {
                st->cur_page = ag_clamp(te->page_idx, 0, st->page_count - 1);
                vb_set_status2(st, "Jumped to ", te->title);
                changed = 1;
            }
            row_y += 16;
        }

        /* --- Bookmarks Section --- */
        int by = VB_SIDEBAR_Y + 186;
        ag_rect(6, by - 3, VB_SIDEBAR_W - 13, 1, th->side_border);
        ag_rect(6, by, VB_SIDEBAR_W - 13, 15, th->side_panel);
        ag_rect(6, by, 3, 15, th->ribbon);
        {
            char bhdr[24];
            int bp = 0;
            bhdr[0] = 0;
            vb_sb_str(bhdr, &bp, (int)sizeof(bhdr), "BOOKMARKS (");
            vb_sb_int(bhdr, &bp, (int)sizeof(bhdr), st->bm_count);
            vb_sb_char(bhdr, &bp, (int)sizeof(bhdr), ')');
            vb_text_bold(13, by + 4, bhdr, th->h1);
        }

        if (st->bm_count > VB_BM_VIS_ROWS) {
            if (vb_btn(VB_SIDEBAR_W - 38, by + 1, 14, 13, "^", 0, th->ribbon,
                       th, clicked, mx, my)) {
                if (st->bm_scroll > 0) st->bm_scroll--;
                changed = 1;
            }
            if (vb_btn(VB_SIDEBAR_W - 22, by + 1, 14, 13, "v", 0, th->ribbon,
                       th, clicked, mx, my)) {
                if (st->bm_scroll + VB_BM_VIS_ROWS < st->bm_count) st->bm_scroll++;
                changed = 1;
            }
        } else {
            if (vb_btn(VB_SIDEBAR_W - 24, by + 1, 16, 13, "+", cur_bookmarked,
                       th->ribbon, th, clicked, mx, my)) {
                vb_toggle_bookmark_current(st);
                changed = 1;
            }
        }

        int bm_y = by + 19;
        if (st->bm_count == 0) {
            ag_text_clip(10, bm_y + 10, VB_SIDEBAR_W - 20,
                         "No bookmarks yet.", th->muted);
            ag_text_clip(10, bm_y + 23, VB_SIDEBAR_W - 20,
                         "Press B or click BM", th->muted);
            ag_text_clip(10, bm_y + 35, VB_SIDEBAR_W - 20,
                         "to save current page.", th->muted);
        } else {
            for (int r = 0; r < VB_BM_VIS_ROWS; ++r) {
                int bi = st->bm_scroll + r;
                if (bi >= st->bm_count) break;
                const VbBookmark *bm = &st->bms[bi];
                int rx = 6, rw = VB_SIDEBAR_W - 13, rh = 16;
                int same_doc = ag_streq(bm->doc_id, st->doc_id);
                int bp = same_doc
                             ? vb_page_for_src_off(st, bm->src_off, bm->page_hint)
                             : ag_max(0, bm->page_hint - 1);
                int is_here = (same_doc && bp == st->cur_page);

                if (is_here) {
                    ag_rect(rx, bm_y, rw, rh, th->side_active);
                }
                vb_draw_mini_ribbon(rx + 4, bm_y + 4,
                                    same_doc ? th->ribbon : th->muted);

                /* Delete hotspot [x] */
                int dx = rx + rw - 13;
                ag_text(dx + 3, bm_y + 4, "x", th->muted);

                char pg_s[10];
                int pp = 0;
                pg_s[0] = 0;
                vb_sb_char(pg_s, &pp, (int)sizeof(pg_s), 'p');
                vb_sb_int(pg_s, &pp, (int)sizeof(pg_s), bp + 1);
                int pw_s = ag_slen(pg_s) * 6;
                ag_text(dx - pw_s - 2, bm_y + 4, pg_s,
                        same_doc ? th->accent : th->muted);

                int lbl_w = (dx - pw_s - 5) - (rx + 12);
                ag_text_clip(rx + 12, bm_y + 4, lbl_w, bm->label,
                             same_doc ? th->ink : th->muted);

                if (clicked && ag_hit(mx, my, dx, bm_y, 13, rh)) {
                    vb_delete_bookmark_idx(st, bi);
                    changed = 1;
                    break;
                } else if (clicked && ag_hit(mx, my, rx, bm_y, rw - 13, rh)) {
                    if (same_doc) {
                        st->cur_page = ag_clamp(bp, 0, st->page_count - 1);
                        vb_set_status2(st, "Bookmark: ", bm->label);
                    } else if (ag_streq(bm->doc_id, "handbook")) {
                        vb_load_handbook(st);
                        st->cur_page = vb_page_for_src_off(st, bm->src_off, bm->page_hint);
                        vb_set_status2(st, "Handbook: ", bm->label);
                    } else {
                        vb_set_status2(st, "Bookmark from ", bm->doc_id);
                    }
                    changed = 1;
                }
                bm_y += 17;
            }
        }

        /* --- Bottom Library Switcher --- */
        int ly = VB_FOOTER_Y - 24;
        ag_rect(6, ly - 3, VB_SIDEBAR_W - 13, 1, th->side_border);
        if (vb_btn(6, ly, 78, 18, "Handbook", st->is_handbook, th->accent, th,
                   clicked, mx, my)) {
            if (!st->is_handbook) {
                vb_load_handbook(st);
                vb_set_status(st, "VibeOS Systems Handbook");
                changed = 1;
            }
        }
        {
            const char *f_lbl = st->cli_path[0] ? "CLI File" : "notes.txt";
            if (vb_btn(88, ly, 80, 18, f_lbl, !st->is_handbook, th->accent, th,
                       clicked, mx, my)) {
                const char *target = st->cli_path[0] ? st->cli_path
                                                     : "/home/user/notes.txt";
                if (vb_load_external_file(st, target) == 0) {
                    vb_set_status2(st, "Opened ", target);
                } else {
                    vb_set_status2(st, "Missing: ", target);
                }
                changed = 1;
            }
        }
    }

    /* 4. Live Search Bar (when active) */
    int px, py, pw, ph;
    vb_page_rect(st, &px, &py, &pw, &ph);
    if (st->search_open) {
        int sy = VB_TOPBAR_H + 3;
        ag_panel(px, sy, pw, VB_SEARCH_H, th->side_panel, th->accent);
        vb_text_bold(px + 6, sy + 6, "Find:", th->h1);

        int box_x = px + 40;
        int box_w = pw - 166;
        ag_panel(box_x, sy + 2, box_w, 16, th->paper, th->paper_edge);
        if (st->query[0]) {
            ag_text_clip(box_x + 4, sy + 6, box_w - 10, st->query, th->ink);
        } else {
            ag_text_clip(box_x + 4, sy + 6, box_w - 10, "Type to search live...",
                         th->muted);
        }
        if (st->cursor_on) {
            int cx = box_x + 4 + ag_slen(st->query) * 6;
            if (cx < box_x + box_w - 4) {
                ag_rect(cx, sy + 4, 2, 11, th->accent);
            }
        }

        /* Match badge */
        char mbuf[20];
        int mp = 0;
        mbuf[0] = 0;
        if (!st->query[0]) {
            vb_sb_str(mbuf, &mp, (int)sizeof(mbuf), "0 hits");
        } else if (st->match_count == 0) {
            vb_sb_str(mbuf, &mp, (int)sizeof(mbuf), "No hits");
        } else {
            vb_sb_int(mbuf, &mp, (int)sizeof(mbuf), st->cur_match + 1);
            vb_sb_char(mbuf, &mp, (int)sizeof(mbuf), '/');
            vb_sb_int(mbuf, &mp, (int)sizeof(mbuf), st->match_count);
        }
        int mx_pos = box_x + box_w + 6;
        ag_text_clip(mx_pos, sy + 6, 48, mbuf,
                     (st->query[0] && st->match_count == 0) ? th->ribbon : th->h1);

        if (vb_btn(px + pw - 66, sy + 2, 18, 16, "<", 0, th->accent, th,
                   clicked, mx, my)) {
            vb_step_match(st, -1);
            changed = 1;
        }
        if (vb_btn(px + pw - 45, sy + 2, 18, 16, ">", 0, th->accent, th,
                   clicked, mx, my)) {
            vb_step_match(st, 1);
            changed = 1;
        }
        if (vb_btn(px + pw - 22, sy + 2, 18, 16, "x", 0, th->ribbon, th,
                   clicked, mx, my)) {
            st->search_open = 0;
            vb_reflow(st, 1);
            changed = 1;
        }
    }

    /* 5. Center Paginated Book Page Sheet */
    /* Soft two-tier drop shadow + stacked book-leaf edges */
    ag_rect(px + 4, py + 4, pw, ph, th->shadow);
    ag_rect(px + 2, py + 2, pw, ph, ag_blend(th->shadow, th->paper_edge, 60));
    /* Stacked paper leaves on the right edge */
    if (st->cur_page + 1 < st->page_count) {
        ag_rect(px + pw, py + 3, 2, ph - 5, ag_blend(th->paper, th->paper_edge, 130));
        ag_rect(px + pw + 2, py + 5, 1, ph - 9, th->paper_edge);
    }

    /* Main paper surface */
    ag_panel(px, py, pw, ph, th->paper, th->paper_edge);

    /* Subtle open-book left spine gutter gradient (6px) */
    for (int i = 0; i < 6; ++i) {
        int alpha = (6 - i) * 30;
        ag_rect_a(px + 1 + i, py + 1, 1, ph - 2, th->spine, alpha);
    }

    /* Bookmark ribbon hanging from top-right of page (clickable!) */
    int rib_x = px + pw - 24;
    int rib_y = py + 1;
    vb_draw_ribbon(rib_x, rib_y, 11, 19, cur_bookmarked, th);
    int hit_ribbon = clicked && ag_hit(mx, my, rib_x - 3, rib_y, 17, 22);
    if (hit_ribbon) {
        vb_toggle_bookmark_current(st);
        changed = 1;
    }

    /* Subtle clickable page-turn margin chevrons */
    int mid_y = py + ph / 2;
    if (st->cur_page > 0) {
        ag_char(px + 6, mid_y - 3, '<', ag_blend(th->paper, th->muted, 110), 1);
    }
    if (st->cur_page + 1 < st->page_count) {
        ag_char(px + pw - 11, mid_y - 3, '>', ag_blend(th->paper, th->muted, 110), 1);
    }

    /* Click left/right page edges to turn pages */
    if (clicked && !hit_ribbon && ag_hit(mx, my, px, py, pw, ph)) {
        if (mx < px + 52) {
            if (st->cur_page > 0) {
                st->cur_page--;
                changed = 1;
            }
        } else if (mx >= px + pw - 52) {
            if (st->cur_page + 1 < st->page_count) {
                st->cur_page++;
                changed = 1;
            }
        }
    }

    /* Running Page Header */
    int pad_l = st->sidebar_vis ? 22 : 26;
    int pad_r = st->sidebar_vis ? 20 : 24;
    int text_x = px + pad_l;
    int text_w = pw - pad_l - pad_r;
    {
        char ch_hdr[VB_TOC_TITLE_MAX];
        vb_chapter_title_for_page(st, st->cur_page, ch_hdr, VB_TOC_TITLE_MAX);
        ag_text_clip(text_x, py + 8, text_w - 60, ch_hdr, th->muted);

        char pg_top[20];
        int ptp = 0;
        pg_top[0] = 0;
        vb_sb_int(pg_top, &ptp, (int)sizeof(pg_top), st->cur_page + 1);
        vb_sb_str(pg_top, &ptp, (int)sizeof(pg_top), " / ");
        vb_sb_int(pg_top, &ptp, (int)sizeof(pg_top), st->page_count);
        int ptw = ag_slen(pg_top) * 6;
        ag_text(px + pw - 30 - ptw, py + 8, pg_top, th->muted);

        ag_rect(text_x, py + 19, text_w, 1, th->rule);
    }

    /* 6. Render Paginated Book Content Lines */
    if (st->page_count > 0) {
        const VbPage *pg = &st->pages[ag_clamp(st->cur_page, 0, st->page_count - 1)];
        int cy = py + 25;
        int cy_limit = py + ph - 16;

        for (int k = 0; k < pg->line_count && cy < cy_limit; ++k) {
            int li = pg->first_line + k;
            const VbLine *ln = &st->lines[li];
            int lx = text_x + (int)ln->indent;
            int lw = text_w - (int)ln->indent;

            switch (ln->kind) {
            case VBL_H1:
                vb_draw_heading_line(st, th, li, lx, cy, lw, ln->text,
                                     th->h1, 2, 0);
                /* Accent underline after last line of H1 */
                if (k + 1 >= pg->line_count ||
                    st->lines[li + 1].kind != VBL_H1) {
                    ag_rect(lx, cy + 16, ag_min(lw, 140), 2, th->accent);
                    ag_rect(lx + ag_min(lw, 140), cy + 16,
                            ag_max(0, lw - 140), 1, th->rule);
                }
                break;

            case VBL_H2:
                ag_rect(lx, cy + 3, 3, 9, th->accent);
                vb_draw_heading_line(st, th, li, lx + 7, cy + 4, lw - 7,
                                     ln->text, th->h2, 1, 1);
                ag_rect(lx, cy + 14, lw, 1, th->rule);
                break;

            case VBL_H3:
                vb_draw_heading_line(st, th, li, lx, cy + 2, lw, ln->text,
                                     th->h3, 1, 1);
                break;

            case VBL_BODY:
                vb_draw_rich_line(st, th, li, lx, cy + 2, lw, ln->text, th->ink);
                break;

            case VBL_BULLET:
                /* Crisp diamond/square bullet pip */
                ag_rect(text_x + 4, cy + 4, 3, 3, th->accent);
                vb_draw_rich_line(st, th, li, lx, cy + 2, lw, ln->text, th->ink);
                break;

            case VBL_QUOTE:
                ag_rect(text_x + 2, cy, text_w - 4, (int)ln->height, th->quote_bg);
                ag_rect(text_x + 2, cy, 3, (int)ln->height, th->quote_bar);
                vb_draw_rich_line(st, th, li, lx, cy + 2, lw - 4,
                                  ln->text, th->quote_text);
                break;

            case VBL_CODE_TOP:
                ag_rect(text_x, cy + 2, text_w, (int)ln->height - 2, th->code_bg);
                ag_rect(text_x, cy + 2, text_w, 1, th->code_border);
                ag_rect(text_x, cy + 2, 3, (int)ln->height - 2, th->accent);
                ag_rect(text_x + text_w - 1, cy + 2, 1, (int)ln->height - 2,
                        th->code_border);
                if (ln->text[0]) {
                    int tw = ag_slen(ln->text) * 6;
                    ag_rect(text_x + text_w - tw - 10, cy + 2, tw + 8, 9,
                            th->code_border);
                    ag_text(text_x + text_w - tw - 6, cy + 3, ln->text,
                            th->code_text);
                }
                break;

            case VBL_CODE:
                ag_rect(text_x, cy, text_w, (int)ln->height, th->code_bg);
                if (k == 0) {
                    ag_rect(text_x, cy, text_w, 1, th->code_border);
                }
                if (k + 1 >= pg->line_count) {
                    ag_rect(text_x, cy + (int)ln->height - 1, text_w, 1, th->code_border);
                }
                ag_rect(text_x, cy, 3, (int)ln->height, th->accent);
                ag_rect(text_x + text_w - 1, cy, 1, (int)ln->height,
                        th->code_border);
                if (st->doc_mode == DOC_CODE) {
                    if (ln->line_no > 0) {
                        char nb[8];
                        ag_int_str(nb, ln->line_no);
                        int nw = ag_slen(nb) * 6;
                        ag_text(text_x + 30 - nw, cy + 1, nb, th->code_cmt);
                    }
                    ag_rect(text_x + 34, cy, 1, (int)ln->height, th->code_border);
                    vb_draw_code_line(st, th, li, text_x + 39, cy + 1,
                                      text_w - 43, ln->text);
                } else {
                    vb_draw_code_line(st, th, li, text_x + 8, cy + 1,
                                      text_w - 12, ln->text);
                }
                break;

            case VBL_CODE_BOT:
                ag_rect(text_x, cy, text_w, 3, th->code_bg);
                ag_rect(text_x, cy, 3, 3, th->accent);
                ag_rect(text_x, cy + 3, text_w, 1, th->code_border);
                ag_rect(text_x + text_w - 1, cy, 1, 3, th->code_border);
                break;

            case VBL_RULE: {
                int mid_x = text_x + text_w / 2;
                ag_rect(text_x + 24, cy + 4, text_w - 48, 1, th->rule);
                ag_rect(mid_x - 3, cy + 3, 7, 3, th->paper);
                ag_px(mid_x, cy + 2, th->accent);
                ag_rect(mid_x - 1, cy + 3, 3, 3, th->accent);
                ag_px(mid_x, cy + 6, th->accent);
                break;
            }

            default:
                break;
            }

            cy += (int)ln->height;
        }
    }

    /* Page bottom folio ornament */
    {
        char folio[20];
        int fp = 0;
        folio[0] = 0;
        vb_sb_str(folio, &fp, (int)sizeof(folio), "- ");
        vb_sb_int(folio, &fp, (int)sizeof(folio), st->cur_page + 1);
        vb_sb_str(folio, &fp, (int)sizeof(folio), " -");
        int fw = ag_slen(folio) * 6;
        ag_text(px + (pw - fw) / 2, py + ph - 12, folio, th->muted);
    }

    /* 7. Bottom Footer with Reading Progress Gauge & Page X / Y Counter */
    ag_rect(0, VB_FOOTER_Y, AG_W, VB_FOOTER_H, th->chrome_a);
    ag_rect(0, VB_FOOTER_Y, AG_W, 1, th->chrome_border);
    ag_text_clip(8, VB_FOOTER_Y + 6, 384, st->status, th->chrome_muted);

    /* Clickable Reading Progress Gauge */
    int gx = 398, gy = VB_FOOTER_Y + 6, gw = 114, gh = 8;
    ag_panel(gx, gy, gw, gh, th->prog_bg, th->chrome_border);
    int pct = (st->page_count > 1)
                  ? ((st->cur_page * 100) / (st->page_count - 1))
                  : 100;
    int fill_w = (st->page_count > 0)
                     ? (((st->cur_page + 1) * (gw - 2)) / st->page_count)
                     : (gw - 2);
    fill_w = ag_clamp(fill_w, 2, gw - 2);
    ag_rect(gx + 1, gy + 1, fill_w, gh - 2, th->prog_fill);
    ag_rect(gx + 1, gy + 1, fill_w, 2, ag_blend(th->prog_fill, 0xffffffu, 75));

    /* Chapter tick marks on progress gauge */
    for (int t = 0; t < st->toc_count; ++t) {
        if (st->toc[t].level == 1 && st->page_count > 1) {
            int tx = gx + 1 + (st->toc[t].page_idx * (gw - 3)) / (st->page_count - 1);
            ag_rect(tx, gy + 1, 1, gh - 2, th->chrome_text);
        }
    }
    /* Search match pips on progress gauge */
    if (st->match_count > 0 && st->page_count > 1) {
        for (int i = 0; i < st->match_count; ++i) {
            int mxp = gx + 1 + (st->matches[i].page * (gw - 3)) / (st->page_count - 1);
            ag_rect(mxp, gy + 2, 2, gh - 4, th->hl_bg);
        }
    }
    if (clicked && ag_hit(mx, my, gx, gy - 3, gw, gh + 6) && st->page_count > 1) {
        int rel = ag_clamp(mx - gx, 0, gw - 1);
        st->cur_page = (rel * (st->page_count - 1)) / (gw - 1);
        changed = 1;
    }

    {
        char pct_s[8];
        int pp = 0;
        pct_s[0] = 0;
        vb_sb_int(pct_s, &pp, (int)sizeof(pct_s), pct);
        vb_sb_char(pct_s, &pp, (int)sizeof(pct_s), '%');
        ag_text(gx + gw + 5, VB_FOOTER_Y + 6, pct_s, th->chrome_muted);
    }

    /* Far-right Page X / Y Counter */
    {
        char pcnt[24];
        int cp = 0;
        pcnt[0] = 0;
        vb_sb_str(pcnt, &cp, (int)sizeof(pcnt), "Page ");
        vb_sb_int(pcnt, &cp, (int)sizeof(pcnt), st->cur_page + 1);
        vb_sb_str(pcnt, &cp, (int)sizeof(pcnt), " / ");
        vb_sb_int(pcnt, &cp, (int)sizeof(pcnt), st->page_count);
        int pw_c = ag_slen(pcnt) * 6;
        vb_text_bold(AG_W - pw_c - 8, VB_FOOTER_Y + 6, pcnt, th->chrome_text);
    }

    return changed;
}

/* =========================================================================
 * BMP Page Export
 * ========================================================================= */

static void vb_export_bmp(VbApp *st) {
    /* Render crisp frame before exporting */
    vb_render(st, 0, 0, 0, (int *)0, (int *)0);

    char path[VB_PATH_MAX];
    long rc = -VIBE_EEXIST;
    for (int rev = 1; rev <= 99; ++rev) {
        vb_make_rev_path(path, VB_PATH_MAX, "/home/user/vibebooks", ".bmp", rev);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0 || rc != -VIBE_EEXIST) break;
    }
    if (rc >= 54) {
        vb_set_status2(st, "Exported BMP: ", path);
    } else {
        int p = 0;
        st->status[0] = 0;
        vb_sb_str(st->status, &p, VB_STATUS_MAX, "BMP export failed (err ");
        vb_sb_int(st->status, &p, VB_STATUS_MAX, rc < 0 ? -rc : rc);
        vb_sb_char(st->status, &p, VB_STATUS_MAX, ')');
    }
}

/* =========================================================================
 * CLI Help & Automated Self-Test
 * ========================================================================= */

static void vb_print_help(void) {
    vibe_print("VibeBooks -- Graphical e-Book, Manual & Markdown Reader (640x360)\n\n");
    vibe_print("Usage:\n");
    vibe_print("  vibebooks                 Read the 5-chapter VibeOS Systems Handbook\n");
    vibe_print("  vibebooks <file>          Open any .md, .txt, .vibe, or .c file\n");
    vibe_print("  vibebooks --self-test     Run pagination, bookmark & BMP self-test\n");
    vibe_print("  vibebooks --help          Show this help message\n\n");
    vibe_print("Controls:\n");
    vibe_print("  a / d / Space / Click     Previous / Next page (or click page edges)\n");
    vibe_print("  t                         Toggle Table of Contents & Bookmarks sidebar\n");
    vibe_print("  1 / 2 / 3  or  c          Reading Themes: Sepia / Paper / OLED Night\n");
    vibe_print("  b                         Bookmark current page (/home/user/bookmarks.txt)\n");
    vibe_print("  / or f                    Live Search with instant page highlighting\n");
    vibe_print("  n / p                     Next / Previous search match\n");
    vibe_print("  o                         Open /home/user/notes.txt or switch Handbook\n");
    vibe_print("  s                         Export page snapshot (/home/user/vibebooks.bmp)\n");
    vibe_print("  q / Esc / X               Exit cleanly\n");
}

static unsigned vb_fb_hash(int x0, int y0, int w, int h) {
    unsigned hval = 2166136261u;
    for (int y = y0; y < y0 + h; y += 2) {
        for (int x = x0; x < x0 + w; x += 3) {
            hval ^= ag_getpx(x, y);
            hval *= 16777619u;
        }
    }
    return hval;
}

static int vb_run_self_test(void) {
    VbApp st;
    vu_memset(&st, 0, sizeof(st));
    if (vb_alloc_buffers(&st, 0) < 0) {
        vibe_print("vibebooks: FAIL (alloc)\n");
        return 1;
    }

    st.theme = THEME_SEPIA;
    st.sidebar_vis = 1;
    vb_load_handbook(&st);
    vb_set_status(&st, "Self-Test: VibeOS Systems Handbook");

    /* 1. Verify all 5 chapters paginated cleanly with strictly increasing pages */
    int ch_pages[5] = { -1, -1, -1, -1, -1 };
    int ch_found = 0;
    for (int t = 0; t < st.toc_count; ++t) {
        if (st.toc[t].level == 1 && ch_found < 5) {
            ch_pages[ch_found++] = st.toc[t].page_idx;
        }
    }
    if (ch_found != 5 || st.page_count < 8) {
        vibe_print("vibebooks: FAIL (5 chapters pagination)\n");
        return 1;
    }
    for (int i = 1; i < 5; ++i) {
        if (ch_pages[i] <= ch_pages[i - 1]) {
            vibe_print("vibebooks: FAIL (chapter page ordering)\n");
            return 1;
        }
    }

    /* 2. Verify distraction-free sidebar toggle reflow preserves reading position */
    int pages_sidebar = st.page_count;
    st.cur_page = ch_pages[2]; /* Jump to Ch 3 */
    unsigned int ch3_off = vb_current_src_off(&st);
    st.sidebar_vis = 0;
    vb_reflow(&st, 1);
    if (st.page_count < 5 || vb_current_src_off(&st) != ch3_off) {
        vibe_print("vibebooks: FAIL (fullscreen reflow)\n");
        return 1;
    }
    st.sidebar_vis = 1;
    vb_reflow(&st, 1);
    if (st.page_count != pages_sidebar || st.cur_page != ch_pages[2]) {
        vibe_print("vibebooks: FAIL (sidebar restore reflow)\n");
        return 1;
    }

    /* 3. Verify Live Search across chapters */
    ag_scpy(st.query, "VibeBoot", VB_QUERY_MAX);
    vb_run_search(&st, 1);
    if (st.match_count < 2 || st.cur_page >= ch_pages[1]) {
        vibe_print("vibebooks: FAIL (search VibeBoot)\n");
        return 1;
    }
    ag_scpy(st.query, "vibe_audio_synth", VB_QUERY_MAX);
    vb_run_search(&st, 1);
    if (st.match_count < 3 || st.cur_page < ch_pages[3] ||
        st.cur_page >= ch_pages[4]) {
        vibe_print("vibebooks: FAIL (search vibe_audio_synth)\n");
        return 1;
    }
    ag_scpy(st.query, "SSH-2", VB_QUERY_MAX);
    vb_run_search(&st, 1);
    if (st.match_count < 2 || st.cur_page < ch_pages[4]) {
        vibe_print("vibebooks: FAIL (search SSH-2)\n");
        return 1;
    }
    ag_scpy(st.query, "xyznonexistent999", VB_QUERY_MAX);
    vb_run_search(&st, 1);
    if (st.match_count != 0) {
        vibe_print("vibebooks: FAIL (search negative)\n");
        return 1;
    }
    st.query[0] = 0;
    vb_run_search(&st, 0);

    /* 4. Verify Bookmark Save / Load Round-Trip (in-memory + real VibeFS file) */
    st.bm_count = 2;
    ag_scpy(st.bms[0].doc_id, "handbook", VB_BM_DOC_MAX);
    st.bms[0].page_hint = ch_pages[0] + 1;
    st.bms[0].src_off = st.lines[st.pages[ch_pages[0]].first_line].src_off;
    ag_scpy(st.bms[0].label, "Ch 1: Bare-Metal Boot", VB_BM_LABEL_MAX);

    ag_scpy(st.bms[1].doc_id, "handbook", VB_BM_DOC_MAX);
    st.bms[1].page_hint = ch_pages[2] + 1;
    st.bms[1].src_off = st.lines[st.pages[ch_pages[2]].first_line].src_off;
    ag_scpy(st.bms[1].label, "Ch 3: Vibe 0.1 & ELF64", VB_BM_LABEL_MAX);

    int ser_len = vb_serialize_bookmarks(st.bms, st.bm_count,
                                         g_bm_ser, VB_BM_SER_CAP);
    if (ser_len <= 0) {
        vibe_print("vibebooks: FAIL (bookmark serialize)\n");
        return 1;
    }
    int mem_cnt = vb_deserialize_bookmarks(g_bm_ser, ser_len,
                                           g_bm_tmp, VB_MAX_BOOKMARKS);
    if (mem_cnt != 2 ||
        !ag_streq(g_bm_tmp[0].doc_id, st.bms[0].doc_id) ||
        !ag_streq(g_bm_tmp[1].label, st.bms[1].label) ||
        g_bm_tmp[1].src_off != st.bms[1].src_off ||
        g_bm_tmp[1].page_hint != st.bms[1].page_hint) {
        vibe_print("vibebooks: FAIL (bookmark memory round-trip)\n");
        return 1;
    }

    char bm_path[VB_PATH_MAX];
    bm_path[0] = 0;
    long bm_wrc = vb_save_bookmarks_file(st.bms, st.bm_count,
                                         "/home/user/vibebooks-test-bm", ".txt",
                                         bm_path, VB_PATH_MAX);
    if (bm_wrc < 0) {
        vibe_print("vibebooks: FAIL (bookmark save err ");
        vu_print_i64(-bm_wrc);
        vibe_print(")\n");
        return 1;
    }
    int file_cnt = vb_load_bookmarks_file(bm_path, g_bm_tmp, VB_MAX_BOOKMARKS);
    if (file_cnt != 2 ||
        !ag_streq(g_bm_tmp[0].label, st.bms[0].label) ||
        !ag_streq(g_bm_tmp[1].label, st.bms[1].label) ||
        g_bm_tmp[0].src_off != st.bms[0].src_off ||
        g_bm_tmp[1].src_off != st.bms[1].src_off) {
        vibe_print("vibebooks: FAIL (bookmark file round-trip)\n");
        return 1;
    }

    /* 5. Render Warm Sepia, Crisp Paper & OLED Night offscreen and verify deltas */
    st.cur_page = 0;
    st.theme = THEME_NIGHT;
    vb_render(&st, 0, 0, 0, (int *)0, (int *)0);
    unsigned h_night = vb_fb_hash(0, 0, AG_W, AG_H);

    st.theme = THEME_PAPER;
    vb_render(&st, 0, 0, 0, (int *)0, (int *)0);
    unsigned h_paper = vb_fb_hash(0, 0, AG_W, AG_H);

    st.theme = THEME_SEPIA;
    st.cur_page = 1;
    vb_render(&st, 0, 0, 0, (int *)0, (int *)0);
    unsigned h_sepia_p1 = vb_fb_hash(0, 0, AG_W, AG_H);

    st.cur_page = 0;
    vb_render(&st, 0, 0, 0, (int *)0, (int *)0);
    unsigned h_sepia_p0 = vb_fb_hash(0, 0, AG_W, AG_H);

    if (h_sepia_p0 == h_night || h_sepia_p0 == h_paper ||
        h_paper == h_night || h_sepia_p0 == h_sepia_p1) {
        vibe_print("vibebooks: FAIL (offscreen theme/page render delta)\n");
        return 1;
    }

    /* 6. Export & verify /home/user/vibebooks-test.bmp (Warm Sepia Page 1) */
    const char *bmp_path = "/home/user/vibebooks-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc < 54 && brc != -VIBE_EEXIST) {
        vibe_print("vibebooks: FAIL (save bmp err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }
    long brd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
    if (brd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibebooks: FAIL (bmp header invalid)\n");
        return 1;
    }

    vibe_print("vibebooks: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *file_arg = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            vb_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return vb_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibebooks: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vb_print_help();
            return 1;
        }
        file_arg = argv[i];
    }

    VbApp st;
    vu_memset(&st, 0, sizeof(st));
    if (vb_alloc_buffers(&st, 1) < 0) {
        vibe_print("vibebooks: failed to open 640x360 canvas\n");
        return 1;
    }

    st.theme = THEME_SEPIA;
    st.sidebar_vis = 1;
    st.cursor_on = 1;
    st.cur_match = -1;

    vb_load_latest_bookmarks(&st);

    if (file_arg) {
        ag_scpy(st.cli_path, file_arg, VB_PATH_MAX);
        if (vb_load_external_file(&st, file_arg) == 0) {
            vb_set_status2(&st, "Opened ", file_arg);
        } else {
            vb_load_handbook(&st);
            vb_set_status2(&st, "Could not open ", file_arg);
        }
    } else {
        vb_load_handbook(&st);
        vb_set_status(&st,
            "A/D/Space:Page  T:TOC  1-3/C:Theme  B:Bookmark  /:Find  O:Notes  S:BMP");
    }

    int dirty = 1;
    int quit = 0;

    for (;;) {
        if (st.search_open) {
            long ms = vibe_clock_ms();
            int phase = (ms >= 0) ? (int)(((unsigned long)ms / 450ul) & 1ul) : 1;
            if (phase != st.cursor_on) {
                st.cursor_on = phase;
                dirty = 1;
            }
        }

        if (dirty) {
            int want_bmp = 0;
            vb_render(&st, 0, 0, 0, &quit, &want_bmp);
            if (want_bmp) {
                vb_export_bmp(&st);
                vb_render(&st, 0, 0, 0, &quit, (int *)0);
            }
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

            if (st.search_open) {
                if (k == '\n' || k == '\r') {
                    vb_step_match(&st, 1);
                    dirty = 1;
                } else if (k == '\t') {
                    vb_step_match(&st, -1);
                    dirty = 1;
                } else if (k == 24) { /* Ctrl+X closes search */
                    st.search_open = 0;
                    vb_reflow(&st, 1);
                    dirty = 1;
                } else if (k == '\b' || k == 127) {
                    int ql = ag_slen(st.query);
                    if (ql > 0) {
                        st.query[ql - 1] = 0;
                        vb_run_search(&st, 1);
                    } else {
                        st.search_open = 0;
                        vb_reflow(&st, 1);
                    }
                    st.cursor_on = 1;
                    dirty = 1;
                } else if (k >= 32 && k <= 126) {
                    int ql = ag_slen(st.query);
                    if (ql < VB_QUERY_MAX - 1) {
                        st.query[ql] = (char)k;
                        st.query[ql + 1] = 0;
                        vb_run_search(&st, 1);
                        st.cursor_on = 1;
                        dirty = 1;
                    }
                }
                continue;
            }

            /* Normal reader controls */
            if (k == 'q' || k == 'Q') {
                quit = 1;
                break;
            } else if (k == 'd' || k == 'D' || k == ' ' || k == ']' || k == '>' || k == 'l' || k == 'L') {
                if (st.cur_page + 1 < st.page_count) {
                    st.cur_page++;
                    dirty = 1;
                }
            } else if (k == 'a' || k == 'A' || k == '\b' || k == '[' || k == '<' || k == 'h' || k == 'H') {
                if (st.cur_page > 0) {
                    st.cur_page--;
                    dirty = 1;
                }
            } else if (k == 't' || k == 'T') {
                st.sidebar_vis = !st.sidebar_vis;
                vb_reflow(&st, 1);
                vb_set_status(&st, st.sidebar_vis ? "TOC Sidebar enabled"
                                                  : "Full-screen reading mode");
                dirty = 1;
            } else if (k == '1') {
                st.theme = THEME_SEPIA;
                vb_set_status(&st, "Theme: Warm Sepia");
                dirty = 1;
            } else if (k == '2') {
                st.theme = THEME_PAPER;
                vb_set_status(&st, "Theme: Crisp Paper");
                dirty = 1;
            } else if (k == '3') {
                st.theme = THEME_NIGHT;
                vb_set_status(&st, "Theme: OLED Night");
                dirty = 1;
            } else if (k == 'c' || k == 'C') {
                st.theme = (st.theme + 1) % VB_THEME_COUNT;
                vb_set_status2(&st, "Theme: ", VB_THEMES[st.theme].name);
                dirty = 1;
            } else if (k == 'b' || k == 'B') {
                vb_toggle_bookmark_current(&st);
                dirty = 1;
            } else if (k == '/' || k == 'f' || k == 'F') {
                st.search_open = 1;
                st.cursor_on = 1;
                vb_reflow(&st, 1);
                vb_set_status(&st, "Live Search: type text, Enter:Next, ^X:Close");
                dirty = 1;
            } else if (k == 'n' || k == 'N') {
                if (st.match_count > 0) {
                    vb_step_match(&st, 1);
                    dirty = 1;
                }
            } else if (k == 'p' || k == 'P') {
                if (st.match_count > 0) {
                    vb_step_match(&st, -1);
                    dirty = 1;
                }
            } else if (k == 'g') {
                st.cur_page = 0;
                dirty = 1;
            } else if (k == 'G') {
                st.cur_page = ag_max(0, st.page_count - 1);
                dirty = 1;
            } else if (k == 'o' || k == 'O') {
                if (st.is_handbook) {
                    const char *target = st.cli_path[0] ? st.cli_path
                                                        : "/home/user/notes.txt";
                    if (vb_load_external_file(&st, target) == 0) {
                        vb_set_status2(&st, "Opened ", target);
                    } else {
                        vb_set_status2(&st, "Not found: ", target);
                    }
                } else {
                    vb_load_handbook(&st);
                    vb_set_status(&st, "Loaded VibeOS Systems Handbook");
                }
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                vb_export_bmp(&st);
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
            int want_bmp = 0;
            if (vb_render(&st, 1, (int)mx, (int)my, &quit, &want_bmp)) {
                if (want_bmp) vb_export_bmp(&st);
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
