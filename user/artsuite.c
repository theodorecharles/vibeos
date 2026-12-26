/* ArtCraft Suite Launcher (artsuite) - Native x86-64 ELF64 Creative Catalog
 * Interactive 640x360 launcher & catalog showcasing all 19 VibeOS ArtCraft
 * Creative Suite applications with category filtering, bespoke procedural
 * icons, live /bin/<name> detection, pagination, detail drawer, and CLI modes.
 *
 * Freestanding x86-64 C99 - zero host libc dependencies. */

#include "vibe_util.h"
#include "art_gfx.h"

#define APP_COUNT       19
#define CAT_COUNT       5
#define CARDS_PER_PAGE  9

enum CategoryId {
    CAT_ALL    = 0,
    CAT_PAINT  = 1,
    CAT_VECTOR = 2,
    CAT_3D     = 3,
    CAT_OFFICE = 4
};

enum IconKind {
    ICON_ARTCRAFT = 0,
    ICON_PHOTOCRAFT,
    ICON_ANICRAFT,
    ICON_CRAFTANYTHING,
    ICON_VECTORCRAFT,
    ICON_FIGCRAFT,
    ICON_DESIGNCRAFT,
    ICON_CADCRAFT,
    ICON_SOLIDCRAFT,
    ICON_EFFECTCRAFT,
    ICON_LIGHTCRAFT,
    ICON_TEXTURECRAFT,
    ICON_MATERIALCRAFT,
    ICON_WORDCRAFT,
    ICON_GRIDCRAFT,
    ICON_DECKCRAFT,
    ICON_PDFCRAFT,
    ICON_SOUNDCRAFT,
    ICON_FILMCRAFT
};

struct AppEntry {
    const char *cmd;
    const char *title;
    int category;
    int icon;
    const char *tagline;
    const char *badge;
    unsigned accent;
    unsigned accent2;
    const char *summary;
    const char *features[4];
    const char *controls[3];
    const char *export_path;
};

struct CategoryInfo {
    const char *tab_label;
    const char *name;
    const char *short_name;
    unsigned accent;
    int tab_x;
    int tab_w;
};

static const struct CategoryInfo CATEGORIES[CAT_COUNT] = {
    { "1 All (19)",        "All Applications", "All",          0x38bdf8u,   6,  82 },
    { "2 Paint & Photo",   "Paint & Photo",    "Paint/Photo",  0xf472b6u,  92, 118 },
    { "3 Vector & Design", "Vector & Design",  "Vector/UI",    0x22d3eeu, 214, 128 },
    { "4 3D & Shaders",    "3D & Shaders",     "3D & Shaders", 0xc084fcu, 346, 112 },
    { "5 Office & Media",  "Office & Media",   "Office/Media", 0x22c55eu, 462, 114 }
};

static const struct AppEntry APPS[APP_COUNT] = {
    /* Paint & Photo (4) */
    {
        "artcraft", "ArtCraft", CAT_PAINT, ICON_ARTCRAFT,
        "Digital Paint & Art", "BMP", 0x38bdf8u, 0xf43f5eu,
        "Multi-brush raster paint studio with color wheel & layers.",
        {
            "Soft/hard brush, spray & fill",
            "HSV color wheel & eyedropper",
            "Multi-layer blend & undo stack",
            "24-bit BMP artwork export"
        },
        {
            "Click: Paint   1-5: Tools",
            "[/]: Brush sz  u: Undo stroke",
            "s: Save BMP    q/Esc: Quit"
        },
        "/home/user/artcraft.bmp"
    },
    {
        "photocraft", "PhotoCraft", CAT_PAINT, ICON_PHOTOCRAFT,
        "Photo Lab & Grading", "BMP", 0xfb923cu, 0x38bdf8u,
        "Non-destructive photo lab with tone curves & RGB histogram.",
        {
            "Exposure, contrast & saturation",
            "Live RGB histogram & vignette",
            "Sharpen, blur & film presets",
            "BMP import & graded BMP export"
        },
        {
            "Click: Sliders 1-6: Presets",
            "c: Compare     r: Reset grade",
            "s: Export BMP  q/Esc: Quit"
        },
        "/home/user/photocraft.bmp"
    },
    {
        "anicraft", "AniCraft", CAT_PAINT, ICON_ANICRAFT,
        "Frame & Sprite Anim", "BMP", 0xf472b6u, 0xfacc15u,
        "2D frame animator with onion skin, timeline & sprite sheets.",
        {
            "Multi-frame timeline & playback",
            "Onion-skin prev/next ghosts",
            "Adjustable FPS & loop scrub",
            "Sprite-strip BMP sheet export"
        },
        {
            "Click: Draw    Space: Play",
            "a/d: Frame     o: Onion skin",
            "s: Sheet BMP   q/Esc: Quit"
        },
        "/home/user/anicraft.bmp"
    },
    {
        "craftanything", "CraftAnything", CAT_PAINT, ICON_CRAFTANYTHING,
        "Procedural Art Lab", "BMP", 0xa855f7u, 0x2dd4bfu,
        "Generative studio with symmetry, cellular & fractal engines.",
        {
            "Kaleidoscope & mirror brushes",
            "Mandelbrot, plasma & automata",
            "Seeded noise & palette cycling",
            "High-contrast BMP image export"
        },
        {
            "Click: Seed    1-6: Engines",
            "m: Mirror mode r: Randomize",
            "s: Export BMP  q/Esc: Quit"
        },
        "/home/user/craftgen.bmp"
    },

    /* Vector & Design (3) */
    {
        "vectorcraft", "VectorCraft", CAT_VECTOR, ICON_VECTORCRAFT,
        "Bezier Vector Studio", "SVG", 0x22d3eeu, 0x818cf8u,
        "Crisp Bezier curve editor with shape fills & SVG output.",
        {
            "Cubic Bezier pen & nodes",
            "Shapes, stroke width & fills",
            "Grid snap & transform handles",
            "Clean SVG & BMP raster export"
        },
        {
            "Click: Nodes   1-5: Shapes",
            "g: Grid snap   d: Delete node",
            "s: Export SVG  q/Esc: Quit"
        },
        "/home/user/vectorcraft.svg"
    },
    {
        "figcraft", "FigCraft", CAT_VECTOR, ICON_FIGCRAFT,
        "UI Wireframe & Kits", "VIBE", 0x60a5fau, 0x34d399u,
        "Component UI design board with frames, grids & color tokens.",
        {
            "Artboards, buttons & card kits",
            "Auto-layout alignment guides",
            "Design tokens & inspector pane",
            "VIBE UI spec & BMP mockup save"
        },
        {
            "Click: Place   1-5: Widgets",
            "g: Layout grid c: Duplicate",
            "s: Save VIBE   q/Esc: Quit"
        },
        "/home/user/figcraft.vibe"
    },
    {
        "designcraft", "DesignCraft", CAT_VECTOR, ICON_DESIGNCRAFT,
        "Brand & Poster Lab", "BMP", 0xfb7185u, 0xfbbf24u,
        "Print, poster & identity layout workbench with type grids.",
        {
            "Poster templates & golden grid",
            "Color harmony & swatch cards",
            "Layered badges, banners & type",
            "Print-ready BMP sheet export"
        },
        {
            "Click: Edit    1-4: Templates",
            "p: Palette     t: Cycle theme",
            "s: Export BMP  q/Esc: Quit"
        },
        "/home/user/designcraft.bmp"
    },

    /* 3D & Shaders (6) */
    {
        "cadcraft", "CADCraft", CAT_3D, ICON_CADCRAFT,
        "2D/3D Precision CAD", "OBJ", 0x38bdf8u, 0x94a3b8u,
        "Orthographic & isometric CAD drafter with Wavefront OBJ out.",
        {
            "Ortho & isometric wireframe",
            "Dimension callouts & grid snap",
            "Extrude, revolve & primitives",
            "Wavefront OBJ 3D mesh export"
        },
        {
            "WASD: Orbit    +/-: Zoom",
            "1-5: Solids    g: Snap grid",
            "s: Export OBJ  q/Esc: Quit"
        },
        "/home/user/cadcraft.obj"
    },
    {
        "solidcraft", "SolidCraft", CAT_3D, ICON_SOLIDCRAFT,
        "CSG 3D Solid Modeler", "OBJ", 0x14b8a6u, 0xf59e0bu,
        "Parametric CSG solid modeler with shaded 3D viewport.",
        {
            "Box, cylinder, sphere & torus",
            "Union, subtract & intersect",
            "Z-buffered shaded 3D preview",
            "Watertight Wavefront OBJ save"
        },
        {
            "WASD: Rotate   1-4: Solids",
            "b: Boolean op  w: Wireframe",
            "s: Export OBJ  q/Esc: Quit"
        },
        "/home/user/solidcraft.obj"
    },
    {
        "effectcraft", "EffectCraft", CAT_3D, ICON_EFFECTCRAFT,
        "Real-Time Shader FX", "BMP", 0xc084fcu, 0x38bdf8u,
        "Real-time procedural VFX & post-processing shader studio.",
        {
            "Plasma, bloom, CRT & glitch FX",
            "Particle emitter & force field",
            "Live parameter tuning sliders",
            "Frame capture to 24-bit BMP"
        },
        {
            "1-6: FX Mode   Space: Pause",
            "Click: Field   Sliders: Tune",
            "s: Snap BMP    q/Esc: Quit"
        },
        "/home/user/effectcraft.bmp"
    },
    {
        "lightcraft", "LightCraft", CAT_3D, ICON_LIGHTCRAFT,
        "3D Lighting & Rays", "BMP", 0xfde047u, 0xfb923cu,
        "Interactive 3D light-rig studio with soft shadows & rays.",
        {
            "3-point key, fill & rim lights",
            "Real-time raytraced spheres",
            "Specular, fresnel & floor grid",
            "Rendered lighting BMP export"
        },
        {
            "Click: Key     1-4: Light rig",
            "WASD: Orbit    Sliders: Power",
            "s: Render BMP  q/Esc: Quit"
        },
        "/home/user/lightcraft.bmp"
    },
    {
        "texturecraft", "TextureCraft", CAT_3D, ICON_TEXTURECRAFT,
        "Seamless Texture Gen", "BMP", 0x4ade80u, 0x38bdf8u,
        "Tileable procedural texture synth with normal & height maps.",
        {
            "Brick, wood, marble & Voronoi",
            "Seamless 2x2 tile preview",
            "Normal, roughness & AO maps",
            "Tileable 24-bit BMP export"
        },
        {
            "1-6: Patterns  v: Map view",
            "r: New seed    Sliders: Scale",
            "s: Export BMP  q/Esc: Quit"
        },
        "/home/user/texture.bmp"
    },
    {
        "materialcraft", "MaterialCraft", CAT_3D, ICON_MATERIALCRAFT,
        "PBR Material Studio", "VIBE", 0xf97316u, 0xa855f7u,
        "Physically based metallic & roughness shader-ball author.",
        {
            "Metallic, roughness & coat",
            "Live shaded PBR preview orb",
            "Copper, gold, glass & ceramic",
            "VIBE material preset & BMP"
        },
        {
            "1-6: Presets   Click: Sliders",
            "l: Spin light  e: Env dome",
            "s: Save VIBE   q/Esc: Quit"
        },
        "/home/user/material.vibe"
    },

    /* Office & Media (6) */
    {
        "wordcraft", "WordCraft", CAT_OFFICE, ICON_WORDCRAFT,
        "Rich Document Writer", "MD", 0x60a5fau, 0xe2e8f0u,
        "Focused document writer with headings, outline & word stats.",
        {
            "Live Markdown & heading styles",
            "Word, char & line telemetry",
            "Page preview & cursor editing",
            "Markdown/text save to VibeFS"
        },
        {
            "Type: Edit     Enter: Newline",
            "Tab: Heading   1-3: Styles",
            "s: Save MD     q/Esc: Quit"
        },
        "/home/user/wordcraft.md"
    },
    {
        "gridcraft", "GridCraft", CAT_OFFICE, ICON_GRIDCRAFT,
        "Formula Spreadsheet", "CSV", 0x22c55eu, 0x86efacu,
        "Formula spreadsheet with SUM/AVG engine & live bar charts.",
        {
            "Editable A1..H12 cell matrix",
            "=SUM, =AVG, =MIN, =MAX engine",
            "Inline sparkline & bar chart",
            "Standard CSV table export"
        },
        {
            "WASD: Cell     0-9: Edit val",
            "f: Formula     c: Toggle chart",
            "s: Export CSV  q/Esc: Quit"
        },
        "/home/user/gridcraft.csv"
    },
    {
        "deckcraft", "DeckCraft", CAT_OFFICE, ICON_DECKCRAFT,
        "Slide Deck Presenter", "BMP", 0xf59e0bu, 0xef4444u,
        "Visual slide deck editor & presenter with themes & layouts.",
        {
            "Multi-slide filmstrip & sorter",
            "Title, split & chart layouts",
            "Dark/light studio slide themes",
            "Slide BMP capture & notes"
        },
        {
            "a/d: Slide     p: Present",
            "1-4: Layouts   t: Theme",
            "s: Export BMP  q/Esc: Quit"
        },
        "/home/user/deckcraft.bmp"
    },
    {
        "pdfcraft", "PDFCraft", CAT_OFFICE, ICON_PDFCRAFT,
        "PDF Writer & Viewer", "PDF", 0xef4444u, 0xfca5a5u,
        "Native PDF 1.4 composer & live visual page layout inspector.",
        {
            "Real PDF 1.4 binary writer",
            "Multi-page layout & templates",
            "Live visual page previewer",
            "Portable PDF export to VibeFS"
        },
        {
            "Click: Blocks  1-4: Templates",
            "a/d: Pages     z: Zoom view",
            "s: Export PDF  q/Esc: Quit"
        },
        "/home/user/pdfcraft.pdf"
    },
    {
        "soundcraft", "SoundCraft", CAT_OFFICE, ICON_SOUNDCRAFT,
        "Synth & Chiptune DAW", "WAV", 0xa855f7u, 0x22d3eeu,
        "Step sequencer & waveform synth with 8-bit PCM WAV export.",
        {
            "16-step pattern piano roll",
            "Sine, square, saw & noise osc",
            "Live oscilloscope & ADSR env",
            "8-bit mono PCM WAV export"
        },
        {
            "Click: Steps   1-4: Waveform",
            "Space: Play    +/-: Tempo BPM",
            "s: Export WAV  q/Esc: Quit"
        },
        "/home/user/soundcraft.wav"
    },
    {
        "filmcraft", "FilmCraft", CAT_OFFICE, ICON_FILMCRAFT,
        "NLE Video & Titles", "BMP", 0xec4899u, 0x38bdf8u,
        "Multi-track timeline editor with wipes, grading & titles.",
        {
            "Video, title & FX track lanes",
            "Fade, wipe & dissolve cuts",
            "Live program monitor preview",
            "Keyframe storyboard BMP save"
        },
        {
            "Space: Play    a/d: Scrub",
            "1-4: Cuts/FX   c: Split clip",
            "s: Frame BMP   q/Esc: Quit"
        },
        "/home/user/filmcraft.bmp"
    }
};

/* Runtime launcher state */
static int g_installed[APP_COUNT];
static unsigned long g_bin_size[APP_COUNT];
static int g_installed_total = 0;

static int g_cat = CAT_ALL;
static int g_filtered[APP_COUNT];
static int g_filtered_count = 0;
static int g_sel_pos = 0;

static char g_toast[96];
static long g_toast_until = 0;
static unsigned g_anim_tick = 0;

/* Layout constants (640 x 360) */
#define TOPBAR_H   25
#define TABBAR_Y   25
#define TABBAR_H   23
#define WORK_Y     48
#define DRAWER_X   428
#define DRAWER_W   (AG_W - DRAWER_X)
#define STATUS_Y   (AG_H - 18)

#define CARD_X0    7
#define CARD_Y0    55
#define CARD_W     134
#define CARD_H     82
#define CARD_GX    6
#define CARD_GY    6

#define SCAN_BTN_X 580
#define SCAN_BTN_Y 28
#define SCAN_BTN_W 54
#define SCAN_BTN_H 17

#define PREV_BTN_X 7
#define PREV_BTN_Y 318
#define PREV_BTN_W 66
#define PREV_BTN_H 19

#define NEXT_BTN_X 355
#define NEXT_BTN_Y 318
#define NEXT_BTN_W 66
#define NEXT_BTN_H 19

#define PAGE_PILL_X0 79
#define PAGE_PILL_Y  318
#define PAGE_PILL_W  20
#define PAGE_PILL_H  19
#define PAGE_PILL_G  4

#define LAUNCH_BTN_X 434
#define LAUNCH_BTN_Y 291
#define LAUNCH_BTN_W 200
#define LAUNCH_BTN_H 27

/* =========================================================================
 * String, formatting & filesystem helpers
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    int n = 0;
    while (n < cap - 1 && dst[n]) ++n;
    int i = 0;
    while (n < cap - 1 && src && src[i]) dst[n++] = src[i++];
    dst[n] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_cat(dst, cap, num);
}

static void format_size_short(char *out, int cap, unsigned long bytes) {
    out[0] = 0;
    if (bytes >= 1024ul) {
        unsigned long kb = (bytes + 512ul) / 1024ul;
        if (kb > 999ul) kb = 999ul;
        str_cat_int(out, cap, (long)kb);
        str_cat(out, cap, "K");
    } else if (bytes > 0ul) {
        str_cat_int(out, cap, (long)bytes);
        str_cat(out, cap, "B");
    } else {
        ag_scpy(out, "--", cap);
    }
}

static void build_bin_path(char *out, int cap, const char *cmd) {
    ag_scpy(out, "/bin/", cap);
    str_cat(out, cap, cmd);
}

static void scan_installed(void) {
    char path[64];
    g_installed_total = 0;
    for (int i = 0; i < APP_COUNT; ++i) {
        build_bin_path(path, (int)sizeof(path), APPS[i].cmd);
        long sz = vibe_file_size(path);
        if (sz > 0) {
            g_installed[i] = 1;
            g_bin_size[i] = (unsigned long)sz;
            ++g_installed_total;
        } else {
            g_installed[i] = 0;
            g_bin_size[i] = 0;
        }
    }
}

static void rebuild_filter(int keep_app_idx) {
    g_filtered_count = 0;
    for (int i = 0; i < APP_COUNT; ++i) {
        if (g_cat == CAT_ALL || APPS[i].category == g_cat) {
            g_filtered[g_filtered_count++] = i;
        }
    }
    if (g_filtered_count <= 0) {
        g_sel_pos = 0;
        return;
    }
    if (keep_app_idx >= 0) {
        for (int p = 0; p < g_filtered_count; ++p) {
            if (g_filtered[p] == keep_app_idx) {
                g_sel_pos = p;
                return;
            }
        }
    }
    if (g_sel_pos >= g_filtered_count) g_sel_pos = 0;
}

static int current_app_index(void) {
    if (g_filtered_count <= 0) return 0;
    int pos = ag_clamp(g_sel_pos, 0, g_filtered_count - 1);
    return g_filtered[pos];
}

static int total_pages(void) {
    if (g_filtered_count <= 0) return 1;
    return (g_filtered_count + CARDS_PER_PAGE - 1) / CARDS_PER_PAGE;
}

static int current_page(void) {
    return g_sel_pos / CARDS_PER_PAGE;
}

static int find_app_by_name(const char *name) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < APP_COUNT; ++i) {
        if (vu_stricmp(name, APPS[i].cmd) == 0 ||
            vu_stricmp(name, APPS[i].title) == 0) {
            return i;
        }
    }
    return -1;
}

static int load_last_selected(void) {
    char buf[64];
    long n = vibe_read_file("/home/user/.artsuite-last", buf, (unsigned)(sizeof(buf) - 1u));
    if (n <= 0) return -1;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        buf[--n] = 0;
    return find_app_by_name(buf);
}

static long save_last_selected(const char *cmd) {
    char buf[64];
    int n = 0;
    while (cmd && cmd[n] && n < 60) {
        buf[n] = cmd[n];
        ++n;
    }
    buf[n++] = '\n';
    return vibe_save_file("/home/user/.artsuite-last", buf, (unsigned)n);
}

static void print_padded(const char *s, int width) {
    int len = ag_slen(s);
    vibe_print(s);
    for (int i = len; i < width; ++i) vu_putc(' ');
}

static void print_launch_and_save(int app_idx) {
    const struct AppEntry *app = &APPS[app_idx];
    char bin_path[64];
    build_bin_path(bin_path, (int)sizeof(bin_path), app->cmd);

    long save_rc = save_last_selected(app->cmd);

    vibe_print("\n=== ArtCraft Suite Launcher ===\n");
    vibe_print("Selected: ");
    vibe_print(app->title);
    vibe_print(" (");
    vibe_print(CATEGORIES[app->category].name);
    vibe_print(")\n");

    vibe_print("Binary:   ");
    vibe_print(bin_path);
    if (g_installed[app_idx]) {
        vibe_print(" [installed, ");
        vibe_print_uint(g_bin_size[app_idx]);
        vibe_print(" bytes]\n");
    } else {
        vibe_print(" [not installed in /bin]\n");
    }

    vibe_print("Run in Terminal:\n  ");
    vibe_print(app->cmd);
    vibe_print("\n");
    vibe_print("  (or: run ");
    vibe_print(app->cmd);
    vibe_print(")\n");

    vibe_print("Export:   ");
    vibe_print(app->export_path);
    vibe_print(" [");
    vibe_print(app->badge);
    vibe_print("]\n");

    if (save_rc >= 0) {
        vibe_print("Saved:    /home/user/.artsuite-last\n");
    } else if (save_rc == -VIBE_EEXIST) {
        vibe_print("Note:     /home/user/.artsuite-last already exists (VibeFS no-overwrite).\n");
    }
    vibe_print("Tip:      Press Esc or 'q' inside any ArtCraft app to return to Terminal.\n");
}

/* =========================================================================
 * UI drawing primitives
 * ========================================================================= */

static void draw_chamfer_box(int x, int y, int w, int h, unsigned bg, unsigned border, unsigned outer) {
    ag_panel(x, y, w, h, bg, border);
    if (w >= 4 && h >= 4) {
        ag_px(x, y, outer);
        ag_px(x + w - 1, y, outer);
        ag_px(x, y + h - 1, outer);
        ag_px(x + w - 1, y + h - 1, outer);
        ag_px(x + 1, y + 1, border);
        ag_px(x + w - 2, y + 1, border);
        ag_px(x + 1, y + h - 2, border);
        ag_px(x + w - 2, y + h - 2, border);
    }
}

static void draw_bold_text(int x, int y, const char *s, unsigned rgb) {
    /* Subtle 1px drop shadow for crisp, sharp 5x7 studio headlines */
    ag_text(x, y + 1, s, 0x070b14u);
    ag_text(x, y, s, rgb);
}

static void draw_wrapped_text(int x, int y, int max_w, int max_lines, int line_h,
                              const char *s, unsigned rgb) {
    if (!s || max_w < 6 || max_lines <= 0) return;
    int max_chars = max_w / 6;
    if (max_chars < 1) return;
    const char *p = s;
    for (int line = 0; line < max_lines && *p; ++line) {
        while (*p == ' ') ++p;
        if (!*p) break;
        int len = 0;
        int last_space = -1;
        while (p[len] && len < max_chars) {
            if (p[len] == ' ') last_space = len;
            ++len;
        }
        int take = len;
        if (p[len] && last_space > 0 && p[len] != ' ') {
            take = last_space;
        }
        for (int i = 0; i < take; ++i) {
            ag_char(x + i * 6, y + line * line_h, p[i], rgb, 1);
        }
        p += take;
    }
}

static void draw_section_header(int x, int y, int w, const char *label, unsigned accent) {
    ag_text(x, y, label, accent);
    int lw = ag_slen(label) * 6;
    int rx = x + lw + 6;
    int rw = (x + w) - rx;
    if (rw > 4) {
        ag_grad_h(rx, y + 3, rw, 1, ag_blend(AG_BORDER, accent, 120), AG_PANEL);
    }
}

static int draw_badge_pill(int x, int y, const char *text, unsigned accent, unsigned outer) {
    int tw = ag_slen(text) * 6;
    int w = tw + 8;
    int h = 11;
    unsigned bg = ag_blend(AG_WELL, accent, 58);
    unsigned bd = ag_blend(AG_BORDER, accent, 145);
    unsigned fg = ag_blend(accent, 0xffffffu, 110);
    draw_chamfer_box(x, y, w, h, bg, bd, outer);
    ag_text(x + 4, y + 2, text, fg);
    return w;
}

static void draw_suite_logo(int x, int y) {
    /* 16x16 ArtCraft 4-quadrant studio prism mark */
    ag_panel(x, y, 16, 16, 0x0b101bu, AG_BORDER2);
    ag_rect(x + 2, y + 2, 5, 5, 0x38bdf8u);
    ag_rect(x + 9, y + 2, 5, 5, 0xf472b6u);
    ag_rect(x + 2, y + 9, 5, 5, 0xa855f7u);
    ag_rect(x + 9, y + 9, 5, 5, 0x22c55eu);
    /* Central studio diamond */
    ag_tri(x + 8, y + 4, x + 12, y + 8, x + 8, y + 12, 0xffffffu);
    ag_tri(x + 8, y + 4, x + 4, y + 8, x + 8, y + 12, 0xe0f2feu);
    ag_rect(x + 7, y + 7, 2, 2, 0x0f172au);
}

/* =========================================================================
 * 19 Bespoke Procedural App Icons (scalable to 34x34 card & 44x44 hero)
 * ========================================================================= */

static inline int isx(int ix, int sz, int u) { return ix + (u * sz) / 32; }
static inline int isy(int iy, int sz, int v) { return iy + (v * sz) / 32; }
static inline int isr(int sz, int r)         { return ag_max(1, (r * sz) / 32); }

static void draw_app_icon(int kind, int ix, int iy, int sz,
                          unsigned accent, unsigned accent2, unsigned outer_bg) {
    /* Rich studio icon tile base */
    unsigned top_c = ag_blend(0x0d1320u, accent, 42);
    unsigned bot_c = ag_blend(0x080c15u, accent2, 26);
    ag_grad_v(ix, iy, sz, sz, top_c, bot_c);
    unsigned bd = ag_blend(AG_BORDER, accent, 105);
    ag_frame(ix, iy, sz, sz, bd);
    ag_rect_a(ix + 2, iy + 1, sz - 4, 1, 0xffffffu, 55);
    /* Crisp rounded corners */
    ag_px(ix, iy, outer_bg);
    ag_px(ix + sz - 1, iy, outer_bg);
    ag_px(ix, iy + sz - 1, outer_bg);
    ag_px(ix + sz - 1, iy + sz - 1, outer_bg);
    ag_px(ix + 1, iy + 1, bd);
    ag_px(ix + sz - 2, iy + 1, bd);
    ag_px(ix + 1, iy + sz - 2, bd);
    ag_px(ix + sz - 2, iy + sz - 2, bd);

    switch (kind) {
    case ICON_ARTCRAFT: {
        /* Painter's palette + colorful dabs + diagonal brush */
        int px = isx(ix, sz, 14), py = isy(iy, sz, 18), pr = isr(sz, 9);
        ag_fill_circle(px, py, pr, 0xd4a373u);
        ag_circle(px, py, pr, 0xfef3c7u);
        /* Thumb notch */
        ag_fill_circle(isx(ix, sz, 10), isy(iy, sz, 22), isr(sz, 3), bot_c);
        /* Paint pigment dabs */
        ag_fill_circle(isx(ix, sz, 10), isy(iy, sz, 14), isr(sz, 2), 0xf43f5eu);
        ag_fill_circle(isx(ix, sz, 15), isy(iy, sz, 12), isr(sz, 2), 0xfacc15u);
        ag_fill_circle(isx(ix, sz, 19), isy(iy, sz, 15), isr(sz, 2), 0x22c55eu);
        ag_fill_circle(isx(ix, sz, 18), isy(iy, sz, 21), isr(sz, 2), 0xa855f7u);
        /* Angled studio brush */
        ag_thick_line(isx(ix, sz, 26), isy(iy, sz, 6),
                      isx(ix, sz, 17), isy(iy, sz, 16), isr(sz, 1), 0xe2e8f0u);
        ag_thick_line(isx(ix, sz, 17), isy(iy, sz, 16),
                      isx(ix, sz, 13), isy(iy, sz, 20), isr(sz, 2), 0x38bdf8u);
        ag_px(isx(ix, sz, 12), isy(iy, sz, 21), 0xffffffu);
        break;
    }

    case ICON_PHOTOCRAFT: {
        /* Precision camera aperture iris & shutter accent */
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 17);
        ag_rect(isx(ix, sz, 21), isy(iy, sz, 4), isr(sz, 6), isr(sz, 2), 0xfb923cu);
        ag_fill_circle(cx, cy, isr(sz, 10), 0x334155u);
        ag_circle(cx, cy, isr(sz, 10), 0x94a3b8u);
        ag_fill_circle(cx, cy, isr(sz, 8), 0x0c192eu);
        /* 6 aperture iris blades */
        for (int k = 0; k < 6; ++k) {
            int a1 = k * 60;
            int a2 = a1 + 78;
            int r1 = isr(sz, 4), r2 = isr(sz, 8);
            int x1 = cx + (ag_cos256(a1) * r1) / 256;
            int y1 = cy + (ag_sin256(a1) * r1) / 256;
            int x2 = cx + (ag_cos256(a2) * r2) / 256;
            int y2 = cy + (ag_sin256(a2) * r2) / 256;
            ag_line(x1, y1, x2, y2, 0x38bdf8u);
        }
        ag_fill_circle(cx, cy, isr(sz, 3), 0x07111fu);
        ag_circle(cx, cy, isr(sz, 3), 0xfb923cu);
        ag_fill_circle(isx(ix, sz, 13), isy(iy, sz, 13), isr(sz, 2), 0x7dd3fcu);
        ag_px(isx(ix, sz, 12), isy(iy, sz, 12), 0xffffffu);
        break;
    }

    case ICON_ANICRAFT: {
        /* Onion-skin bouncing spheres + timeline keyframe bar */
        ag_rect(isx(ix, sz, 4), isy(iy, sz, 24), isr(sz, 24), isr(sz, 2), 0x334155u);
        /* Motion arc ghosts */
        ag_fill_circle(isx(ix, sz, 8),  isy(iy, sz, 18), isr(sz, 3), ag_blend(bot_c, 0xf472b6u, 80));
        ag_fill_circle(isx(ix, sz, 14), isy(iy, sz, 12), isr(sz, 4), ag_blend(bot_c, 0xf472b6u, 155));
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 11), isr(sz, 5), 0xf472b6u);
        ag_fill_circle(isx(ix, sz, 20), isy(iy, sz, 9),  isr(sz, 2), 0xfdf2f8u);
        /* Keyframe gold diamond on timeline */
        int kx = isx(ix, sz, 16), ky = isy(iy, sz, 25), kr = isr(sz, 3);
        ag_tri(kx, ky - kr, kx + kr, ky, kx, ky + kr, 0xfacc15u);
        ag_tri(kx, ky - kr, kx - kr, ky, kx, ky + kr, 0xfde047u);
        /* Top sprocket dots */
        for (int s = 5; s <= 25; s += 5) {
            ag_rect(isx(ix, sz, s), isy(iy, sz, 3), isr(sz, 2), isr(sz, 2), 0x475569u);
        }
        break;
    }

    case ICON_CRAFTANYTHING: {
        /* 8-point glowing kaleidoscope mandala crystal */
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        int r1 = isr(sz, 11), r2 = isr(sz, 8), r3 = isr(sz, 4);
        /* Outer diagonal diamond (teal) */
        ag_tri(cx, cy - r1, cx + r3, cy, cx, cy + r1, 0x2dd4bfu);
        ag_tri(cx, cy - r1, cx - r3, cy, cx, cy + r1, 0x14b8a6u);
        ag_tri(cx - r1, cy, cx, cy - r3, cx + r1, cy, 0xa855f7u);
        ag_tri(cx - r1, cy, cx, cy + r3, cx + r1, cy, 0x9333eau);
        /* Rotated inner star beams */
        for (int k = 0; k < 8; ++k) {
            int ang = k * 45;
            int tx = cx + (ag_cos256(ang) * r2) / 256;
            int ty = cy + (ag_sin256(ang) * r2) / 256;
            ag_line(cx, cy, tx, ty, (k & 1) ? 0x5eead4u : 0xe9d5ffu);
        }
        ag_fill_circle(cx, cy, isr(sz, 3), 0xffffffu);
        ag_fill_circle(isx(ix, sz, 7),  isy(iy, sz, 7),  isr(sz, 1), 0x2dd4bfu);
        ag_fill_circle(isx(ix, sz, 25), isy(iy, sz, 25), isr(sz, 1), 0xc084fcu);
        break;
    }

    case ICON_VECTORCRAFT: {
        /* Cubic Bezier curve + tangent handles + anchor nodes + nib */
        int p0x = isx(ix, sz, 5),  p0y = isy(iy, sz, 24);
        int p1x = isx(ix, sz, 7),  p1y = isy(iy, sz, 7);
        int p2x = isx(ix, sz, 25), p2y = isy(iy, sz, 7);
        int p3x = isx(ix, sz, 27), p3y = isy(iy, sz, 22);
        /* Tangent handle line across top */
        ag_line(isx(ix, sz, 7), isy(iy, sz, 11), isx(ix, sz, 25), isy(iy, sz, 11), 0x818cf8u);
        ag_fill_circle(isx(ix, sz, 7),  isy(iy, sz, 11), isr(sz, 2), 0x818cf8u);
        ag_fill_circle(isx(ix, sz, 25), isy(iy, sz, 11), isr(sz, 2), 0x818cf8u);
        /* Bezier curve */
        int prev_x = p0x, prev_y = p0y;
        for (int t = 1; t <= 20; ++t) {
            int u = 20 - t;
            int bx = (u*u*u*p0x + 3*u*u*t*p1x + 3*u*t*t*p2x + t*t*t*p3x) / 8000;
            int by = (u*u*u*p0y + 3*u*u*t*p1y + 3*u*t*t*p2y + t*t*t*p3y) / 8000;
            ag_line(prev_x, prev_y, bx, by, 0x22d3eeu);
            ag_line(prev_x, prev_y + 1, bx, by + 1, 0x67e8f9u);
            prev_x = bx;
            prev_y = by;
        }
        /* White anchor squares */
        int ns = isr(sz, 3);
        ag_panel(p0x - ns / 2, p0y - ns / 2, ns + 1, ns + 1, 0xffffffu, 0x0e7490u);
        ag_panel(isx(ix, sz, 16) - ns / 2, isy(iy, sz, 11) - ns / 2, ns + 1, ns + 1, 0xffffffu, 0x0e7490u);
        ag_panel(p3x - ns / 2, p3y - ns / 2, ns + 1, ns + 1, 0xffffffu, 0x0e7490u);
        /* Fountain pen nib */
        ag_tri(isx(ix, sz, 16), isy(iy, sz, 15),
               isx(ix, sz, 12), isy(iy, sz, 25),
               isx(ix, sz, 20), isy(iy, sz, 25), 0xe0f2feu);
        ag_line(isx(ix, sz, 16), isy(iy, sz, 15), isx(ix, sz, 16), isy(iy, sz, 21), 0x0f172au);
        break;
    }

    case ICON_FIGCRAFT: {
        /* Nested UI artboard wireframe + mint widget blocks + cursor */
        ag_panel(isx(ix, sz, 5), isy(iy, sz, 5), isr(sz, 17), isr(sz, 21), 0x162238u, 0x60a5fau);
        ag_rect(isx(ix, sz, 6), isy(iy, sz, 6), isr(sz, 15), isr(sz, 4), 0x3b82f6u);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 12), isr(sz, 12), isr(sz, 4), 0x34d399u);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 18), isr(sz, 6),  isr(sz, 5), 0x2563ebu);
        /* Floating overlay frame */
        ag_panel(isx(ix, sz, 14), isy(iy, sz, 14), isr(sz, 13), isr(sz, 12), 0x0f172au, 0x34d399u);
        ag_rect(isx(ix, sz, 16), isy(iy, sz, 16), isr(sz, 9), isr(sz, 2), 0x93c5fdu);
        ag_rect(isx(ix, sz, 16), isy(iy, sz, 20), isr(sz, 6), isr(sz, 2), 0x34d399u);
        /* Cursor triangle */
        ag_tri(isx(ix, sz, 21), isy(iy, sz, 19),
               isx(ix, sz, 27), isy(iy, sz, 23),
               isx(ix, sz, 23), isy(iy, sz, 27), 0xffffffu);
        break;
    }

    case ICON_DESIGNCRAFT: {
        /* Brand poster card + amber geometric shape + swatch dots */
        ag_panel(isx(ix, sz, 5), isy(iy, sz, 8), isr(sz, 12), isr(sz, 18), 0xfbbf24u, 0xf59e0bu);
        ag_panel(isx(ix, sz, 10), isy(iy, sz, 5), isr(sz, 16), isr(sz, 22), 0x1e1b2eu, 0xfb7185u);
        ag_grad_h(isx(ix, sz, 11), isy(iy, sz, 6), isr(sz, 14), isr(sz, 9), 0xfb7185u, 0xfbbf24u);
        ag_fill_circle(isx(ix, sz, 18), isy(iy, sz, 10), isr(sz, 3), 0xfff1f2u);
        ag_rect(isx(ix, sz, 12), isy(iy, sz, 17), isr(sz, 12), isr(sz, 2), 0xf8fafcu);
        ag_rect(isx(ix, sz, 12), isy(iy, sz, 21), isr(sz, 8),  isr(sz, 1), 0x94a3b8u);
        ag_fill_circle(isx(ix, sz, 13), isy(iy, sz, 24), isr(sz, 1), 0xfb7185u);
        ag_fill_circle(isx(ix, sz, 17), isy(iy, sz, 24), isr(sz, 1), 0xfbbf24u);
        ag_fill_circle(isx(ix, sz, 21), isy(iy, sz, 24), isr(sz, 1), 0x38bdf8u);
        break;
    }

    case ICON_CADCRAFT: {
        /* Blueprint grid + isometric wireframe cube + XYZ triad */
        for (int g = 8; g <= 24; g += 8) {
            ag_line(isx(ix, sz, g), isy(iy, sz, 3), isx(ix, sz, g), isy(iy, sz, 29), 0x162a42u);
            ag_line(isx(ix, sz, 3), isy(iy, sz, g), isx(ix, sz, 29), isy(iy, sz, g), 0x162a42u);
        }
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        int top_y = isy(iy, sz, 5), bot_y = isy(iy, sz, 27);
        int lx = isx(ix, sz, 6), rx = isx(ix, sz, 26);
        int u_y = isy(iy, sz, 11), l_y = isy(iy, sz, 21);
        /* Outer hexagon + visible edges */
        ag_line(cx, top_y, rx, u_y, 0x38bdf8u);
        ag_line(rx, u_y, rx, l_y, 0x38bdf8u);
        ag_line(rx, l_y, cx, bot_y, 0x38bdf8u);
        ag_line(cx, bot_y, lx, l_y, 0x38bdf8u);
        ag_line(lx, l_y, lx, u_y, 0x38bdf8u);
        ag_line(lx, u_y, cx, top_y, 0x38bdf8u);
        ag_line(lx, u_y, cx, cy, 0x7dd3fcu);
        ag_line(rx, u_y, cx, cy, 0x7dd3fcu);
        ag_line(cx, cy, cx, bot_y, 0x7dd3fcu);
        /* RGB axis triad at center */
        ag_line(cx, cy, isx(ix, sz, 21), isy(iy, sz, 19), 0xef4444u);
        ag_line(cx, cy, isx(ix, sz, 11), isy(iy, sz, 19), 0x22c55eu);
        ag_line(cx, cy, cx, isy(iy, sz, 10), 0x60a5fau);
        break;
    }

    case ICON_SOLIDCRAFT: {
        /* Shaded isometric solid cube + golden CSG boolean sphere */
        int cx = isx(ix, sz, 15), cy = isy(iy, sz, 17);
        int top_y = isy(iy, sz, 7), bot_y = isy(iy, sz, 27);
        int lx = isx(ix, sz, 6), rx = isx(ix, sz, 24);
        int u_y = isy(iy, sz, 12), l_y = isy(iy, sz, 22);
        /* Top face */
        ag_tri(cx, top_y, rx, u_y, cx, cy, 0x2dd4bfu);
        ag_tri(cx, top_y, lx, u_y, cx, cy, 0x2dd4bfu);
        /* Left face */
        ag_tri(lx, u_y, cx, cy, cx, bot_y, 0x0d9488u);
        ag_tri(lx, u_y, lx, l_y, cx, bot_y, 0x0d9488u);
        /* Right face */
        ag_tri(rx, u_y, cx, cy, cx, bot_y, 0x115e59u);
        ag_tri(rx, u_y, rx, l_y, cx, bot_y, 0x115e59u);
        /* CSG glowing amber sphere on top-right corner */
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 11), isr(sz, 5), 0xf59e0bu);
        ag_fill_circle(isx(ix, sz, 20), isy(iy, sz, 9),  isr(sz, 2), 0xfef08au);
        break;
    }

    case ICON_EFFECTCRAFT: {
        /* Concentric neon plasma shockwave + radial spark beams */
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        ag_circle(cx, cy, isr(sz, 11), 0x38bdf8u);
        ag_circle(cx, cy, isr(sz, 8),  0xc084fcu);
        ag_circle(cx, cy, isr(sz, 5),  0xf0abfcU);
        for (int k = 0; k < 8; ++k) {
            int ang = k * 45 + 15;
            int r1 = isr(sz, 4), r2 = isr(sz, 12);
            int x1 = cx + (ag_cos256(ang) * r1) / 256;
            int y1 = cy + (ag_sin256(ang) * r1) / 256;
            int x2 = cx + (ag_cos256(ang) * r2) / 256;
            int y2 = cy + (ag_sin256(ang) * r2) / 256;
            ag_line(x1, y1, x2, y2, (k & 1) ? 0x38bdf8u : 0xe879f9u);
        }
        ag_fill_circle(cx, cy, isr(sz, 4), 0xc084fcu);
        ag_fill_circle(cx, cy, isr(sz, 2), 0xffffffu);
        break;
    }

    case ICON_LIGHTCRAFT: {
        /* Radiant studio key sun + volumetric cone + ray-lit sphere */
        int sx0 = isx(ix, sz, 9), sy0 = isy(iy, sz, 8);
        /* Volumetric light cone */
        ag_line(sx0, sy0, isx(ix, sz, 12), isy(iy, sz, 24), ag_blend(bot_c, 0xfde047u, 110));
        ag_line(sx0, sy0, isx(ix, sz, 26), isy(iy, sz, 15), ag_blend(bot_c, 0xfde047u, 110));
        ag_line(sx0, sy0, isx(ix, sz, 20), isy(iy, sz, 20), ag_blend(bot_c, 0xfde047u, 150));
        /* Key sun */
        ag_fill_circle(sx0, sy0, isr(sz, 4), 0xfb923cu);
        ag_fill_circle(sx0, sy0, isr(sz, 3), 0xfef08au);
        ag_fill_circle(sx0, sy0, isr(sz, 1), 0xffffffu);
        /* Shaded target sphere */
        int ox = isx(ix, sz, 20), oy = isy(iy, sz, 20), r = isr(sz, 7);
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                int d2 = dx * dx + dy * dy;
                if (d2 > r * r) continue;
                int dz = (int)ag_isqrt((unsigned)(r * r - d2));
                int ndl = (-dx * 150 - dy * 150 + dz * 145) / (r > 0 ? r : 1);
                int diff = ag_clamp(ndl, 0, 256);
                unsigned col = ag_blend(0x1e293bu, 0xfef08au, 28 + (diff * 215) / 256);
                if (diff > 215) col = ag_blend(col, 0xffffffu, (diff - 215) * 6);
                ag_px(ox + dx, oy + dy, col);
            }
        }
        break;
    }

    case ICON_TEXTURECRAFT: {
        /* 2x2 seamless brick + blue-violet normal-map tiles */
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5);
        int hsz = isr(sz, 11);
        /* Top-left: emerald brick pattern */
        ag_panel(x0, y0, hsz, hsz, 0x14532du, 0x4ade80u);
        ag_rect(x0 + 1, y0 + hsz / 2, hsz - 2, 1, 0x86efacu);
        ag_rect(x0 + hsz / 2, y0 + 1, 1, hsz / 2, 0x86efacu);
        /* Top-right: normal map bevel */
        ag_panel(x0 + hsz, y0, hsz, hsz, 0x7c8cffu, 0x38bdf8u);
        ag_tri(x0 + hsz + 1, y0 + 1, x0 + 2 * hsz - 1, y0 + 1,
               x0 + hsz + hsz / 2, y0 + hsz / 2, 0x93c5fdu);
        ag_tri(x0 + 2 * hsz - 1, y0 + 1, x0 + 2 * hsz - 1, y0 + hsz - 1,
               x0 + hsz + hsz / 2, y0 + hsz / 2, 0xe879f9u);
        /* Bottom-left: normal map bevel */
        ag_panel(x0, y0 + hsz, hsz, hsz, 0x7c8cffu, 0x38bdf8u);
        ag_fill_circle(x0 + hsz / 2, y0 + hsz + hsz / 2, ag_max(2, hsz / 3), 0xa5b4fcu);
        ag_px(x0 + hsz / 2 - 1, y0 + hsz + hsz / 2 - 1, 0x38bdf8u);
        /* Bottom-right: emerald tile */
        ag_panel(x0 + hsz, y0 + hsz, hsz, hsz, 0x166534u, 0x4ade80u);
        ag_rect(x0 + hsz + 1, y0 + hsz + hsz / 2, hsz - 2, 1, 0x4ade80u);
        ag_rect(x0 + hsz + hsz / 3, y0 + hsz + hsz / 2, 1, hsz / 2, 0x4ade80u);
        break;
    }

    case ICON_MATERIALCRAFT: {
        /* Per-pixel PBR metallic copper-gold sphere with Fresnel violet rim */
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        int r = isr(sz, 10);
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                int d2 = dx * dx + dy * dy;
                if (d2 > r * r) continue;
                int dz = (int)ag_isqrt((unsigned)(r * r - d2));
                int ndl = (-dx * 120 - dy * 145 + dz * 175) / (r > 0 ? r : 1);
                int diff = ag_clamp(ndl, 0, 256);
                int ndh = ag_clamp((-dx * 64 - dy * 78 + dz * 234) / (r > 0 ? r : 1), 0, 256);
                int sp = (ndh * ndh) >> 8;
                sp = (sp * sp) >> 8;
                sp = (sp * sp) >> 8;
                int rim = 256 - (dz * 256) / (r > 0 ? r : 1);
                rim = (rim * rim) >> 8;
                int base_r = 42 + (diff * 208) / 256;
                int base_g = 20 + (diff * 112) / 256;
                int base_b = 14 + (diff * 46) / 256;
                unsigned col = ag_rgb(base_r, base_g, base_b);
                col = ag_blend(col, 0xc084fcu, (rim * 135) / 256);
                col = ag_blend(col, 0xfffbebu, ag_clamp(sp * 2, 0, 255));
                ag_px(cx + dx, cy + dy, col);
            }
        }
        break;
    }

    case ICON_WORDCRAFT: {
        /* Crisp document page with dog-ear corner, blue header & text lines */
        int x0 = isx(ix, sz, 7), y0 = isy(iy, sz, 4);
        int pw = isr(sz, 18), ph = isr(sz, 24);
        int fold = isr(sz, 5);
        ag_rect(x0, y0, pw, ph, 0xe2e8f0u);
        ag_frame(x0, y0, pw, ph, 0x94a3b8u);
        /* Folded dog-ear */
        ag_rect(x0 + pw - fold, y0, fold, fold, top_c);
        ag_tri(x0 + pw - fold, y0, x0 + pw - fold, y0 + fold, x0 + pw, y0 + fold, 0x60a5fau);
        /* Header bar & lines */
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 4), isr(sz, 8), isr(sz, 2), 0x2563ebu);
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 9),  isr(sz, 12), isr(sz, 1), 0x334155u);
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 12), isr(sz, 12), isr(sz, 1), 0x475569u);
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 15), isr(sz, 10), isr(sz, 1), 0x475569u);
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 18), isr(sz, 7),  isr(sz, 1), 0x334155u);
        /* Cyan live caret */
        ag_rect(x0 + isr(sz, 11), y0 + isr(sz, 17), isr(sz, 1), isr(sz, 4), 0x0284c7u);
        break;
    }

    case ICON_GRIDCRAFT: {
        /* Emerald spreadsheet matrix + active cell + mini bar chart */
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 5);
        int gw = isr(sz, 24), gh = isr(sz, 22);
        ag_panel(x0, y0, gw, gh, 0x0f1c18u, 0x22c55eu);
        ag_rect(x0 + 1, y0 + 1, gw - 2, isr(sz, 5), 0x16a34au);
        /* Grid lines */
        for (int c = 1; c <= 2; ++c) {
            ag_line(x0 + (gw * c) / 3, y0 + 1, x0 + (gw * c) / 3, y0 + gh - 2, 0x1e3a2fu);
        }
        for (int r = 1; r <= 3; ++r) {
            ag_line(x0 + 1, y0 + (gh * r) / 4, x0 + gw - 2, y0 + (gh * r) / 4, 0x1e3a2fu);
        }
        /* Highlighted cell */
        ag_frame(x0 + 1, y0 + gh / 4, gw / 3, gh / 4 + 1, 0x86efacu);
        /* Mini rising bar chart bottom-right */
        int by = y0 + gh - 2;
        ag_rect(isx(ix, sz, 15), by - isr(sz, 4), isr(sz, 3), isr(sz, 4), 0x4ade80u);
        ag_rect(isx(ix, sz, 19), by - isr(sz, 7), isr(sz, 3), isr(sz, 7), 0x22c55eu);
        ag_rect(isx(ix, sz, 23), by - isr(sz, 10), isr(sz, 3), isr(sz, 10), 0x86efacu);
        break;
    }

    case ICON_DECKCRAFT: {
        /* Widescreen presentation easel slide with title & pie chart */
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 6);
        int sw = isr(sz, 24), sh = isr(sz, 16);
        /* Easel legs */
        ag_line(isx(ix, sz, 16), y0 + sh, isx(ix, sz, 11), isy(iy, sz, 27), 0x94a3b8u);
        ag_line(isx(ix, sz, 16), y0 + sh, isx(ix, sz, 21), isy(iy, sz, 27), 0x94a3b8u);
        ag_line(isx(ix, sz, 16), y0 + sh, isx(ix, sz, 16), isy(iy, sz, 26), 0x64748bu);
        /* Slide screen */
        ag_panel(x0, y0, sw, sh, 0x1e2433u, 0xf59e0bu);
        ag_rect(x0 + 2, y0 + 2, sw - 4, isr(sz, 3), 0xf59e0bu);
        /* Left bullets */
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 13), isr(sz, 8), isr(sz, 1), 0xe2e8f0u);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 16), isr(sz, 6), isr(sz, 1), 0x94a3b8u);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 19), isr(sz, 7), isr(sz, 1), 0x94a3b8u);
        /* Mini pie/accent on right */
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 16), isr(sz, 4), 0xef4444u);
        ag_tri(isx(ix, sz, 22), isy(iy, sz, 16),
               isx(ix, sz, 22), isy(iy, sz, 12),
               isx(ix, sz, 26), isy(iy, sz, 16), 0xfde047u);
        break;
    }

    case ICON_PDFCRAFT: {
        /* Document sheet with bold crimson PDF ribbon & crisp lines */
        int x0 = isx(ix, sz, 7), y0 = isy(iy, sz, 4);
        int pw = isr(sz, 18), ph = isr(sz, 24);
        int fold = isr(sz, 5);
        ag_rect(x0, y0, pw, ph, 0xf1f5f9u);
        ag_frame(x0, y0, pw, ph, 0x94a3b8u);
        ag_rect(x0 + pw - fold, y0, fold, fold, top_c);
        ag_tri(x0 + pw - fold, y0, x0 + pw - fold, y0 + fold, x0 + pw, y0 + fold, 0xef4444u);
        /* Crimson PDF badge bar spanning slightly wider */
        int bx = isx(ix, sz, 5), by = isy(iy, sz, 11);
        int bw = isr(sz, 22), bh = isr(sz, 9);
        ag_panel(bx, by, bw, bh, 0xdc2626u, 0xfca5a5u);
        /* Crisp 5x7 "PDF" centered inside bar */
        int tx = bx + (bw - 17) / 2;
        int ty = by + (bh - 7) / 2;
        if (bw >= 19 && bh >= 9) {
            ag_text(tx, ty, "PDF", 0xffffffu);
        } else {
            ag_rect(bx + 3, by + bh / 2, bw - 6, 2, 0xffffffu);
        }
        /* Subtle footer lines */
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 19), isr(sz, 11), isr(sz, 1), 0x64748bu);
        ag_rect(x0 + isr(sz, 3), y0 + isr(sz, 22), isr(sz, 8),  isr(sz, 1), 0x94a3b8u);
        break;
    }

    case ICON_SOUNDCRAFT: {
        /* Synth oscilloscope well + EQ bars + glowing cyan sine wave */
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 5);
        int ow = isr(sz, 24), oh = isr(sz, 22);
        ag_panel(x0, y0, ow, oh, 0x090d18u, 0xa855f7u);
        /* 6 EQ bars */
        static const int eq_h[6] = { 5, 11, 8, 14, 9, 6 };
        for (int b = 0; b < 6; ++b) {
            int bx = x0 + 2 + (b * (ow - 4)) / 6;
            int bh = isr(sz, eq_h[b]);
            int bw = ag_max(2, (ow - 8) / 6);
            ag_grad_v(bx, y0 + oh - 2 - bh, bw, bh, 0xc084fcu, 0x4c1d95u);
        }
        /* Glowing cyan sine wave across center */
        int mid_y = y0 + oh / 2;
        int amp = ag_max(2, oh / 3);
        int px0 = x0 + 2;
        int py0 = mid_y;
        for (int s = 1; s <= ow - 4; ++s) {
            int ang = (s * 360) / ag_max(ow - 4, 1);
            int ny = mid_y - (ag_sin256(ang) * amp) / 256;
            ag_line(px0, py0, x0 + 2 + s, ny, 0x22d3eeu);
            px0 = x0 + 2 + s;
            py0 = ny;
        }
        break;
    }

    case ICON_FILMCRAFT:
    default: {
        /* Cinema clapperboard + monitor screen + play triangle */
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5);
        int fw = isr(sz, 22), cl_h = isr(sz, 5);
        /* Clapper hinge bar with diagonal pink/white stripes */
        ag_panel(x0, y0, fw, cl_h, 0x1e1b2eu, 0xec4899u);
        for (int s = 2; s < fw - 2; s += 5) {
            ag_line(x0 + s, y0 + cl_h - 2, x0 + s + 2, y0 + 1, 0xf9a8d4u);
            ag_line(x0 + s + 1, y0 + cl_h - 2, x0 + s + 3, y0 + 1, 0xffffffu);
        }
        /* Program monitor frame */
        int my = y0 + cl_h + 1;
        int mh = isr(sz, 16);
        ag_panel(x0, my, fw, mh, 0x0c192eu, 0x38bdf8u);
        /* Play triangle */
        ag_tri(isx(ix, sz, 13), my + isr(sz, 4),
               isx(ix, sz, 13), my + isr(sz, 12),
               isx(ix, sz, 21), my + isr(sz, 8), 0xffffffu);
        /* Bottom timeline scrub track */
        ag_rect(x0 + 2, my + mh - 3, fw - 4, 2, 0xec4899u);
        ag_rect(x0 + fw / 2, my + mh - 4, 2, 3, 0xfacc15u);
        break;
    }
    }
}

/* =========================================================================
 * Full 640x360 Launcher Frame Renderer
 * ========================================================================= */

static void draw_header(void) {
    /* Studio dark gradient header */
    ag_grad_h(0, 0, AG_W, TOPBAR_H, 0x121929u, 0x1e2a45u);
    ag_rect(0, TOPBAR_H - 1, AG_W, 1, AG_BORDER);
    /* Subtle top accent shimmer */
    ag_grad_h(0, 0, AG_W, 1, 0x38bdf8u, 0xa855f7u);

    draw_suite_logo(7, 4);
    draw_bold_text(29, 9, "ARTCRAFT SUITE", 0xf8fafcu);
    ag_rect(120, 6, 1, 13, AG_BORDER2);
    ag_text(128, 9, "VibeOS Creative Launcher", AG_MUTED);

    /* Right telemetry pills */
    draw_chamfer_box(460, 4, 54, 17, 0x101726u, AG_BORDER, 0x1a243bu);
    ag_text(467, 9, "19 APPS", AG_ACCENT);

    char stat[32];
    ag_scpy(stat, "INSTALLED ", (int)sizeof(stat));
    str_cat_int(stat, (int)sizeof(stat), g_installed_total);
    str_cat(stat, (int)sizeof(stat), "/");
    str_cat_int(stat, (int)sizeof(stat), APP_COUNT);

    unsigned dot_c = g_installed_total == APP_COUNT ? AG_OK :
                     (g_installed_total > 0 ? AG_WARN : AG_MUTED);
    draw_chamfer_box(518, 4, 116, 17, 0x0b101au, AG_BORDER2, 0x1c2740u);
    ag_fill_circle(527, 12, 3, dot_c);
    ag_text(535, 9, stat, AG_TEXT);
}

static void draw_category_tabs(void) {
    ag_rect(0, TABBAR_Y, AG_W, TABBAR_H, 0x121825u);
    ag_rect(0, TABBAR_Y + TABBAR_H - 1, AG_W, 1, AG_BORDER);

    for (int i = 0; i < CAT_COUNT; ++i) {
        const struct CategoryInfo *c = &CATEGORIES[i];
        int active = (g_cat == i);
        unsigned bg = active ? ag_blend(AG_PANEL2, c->accent, 52) : 0x161e2eu;
        unsigned bd = active ? c->accent : AG_BORDER;
        unsigned fg = active ? 0xffffffu : AG_MUTED;

        draw_chamfer_box(c->tab_x, 28, c->tab_w, 17, bg, bd, 0x121825u);
        if (active) {
            ag_rect(c->tab_x + 2, 29, c->tab_w - 4, 2, c->accent);
        }
        int lw = ag_slen(c->tab_label) * 6;
        int tx = c->tab_x + (c->tab_w - lw) / 2;
        if (tx < c->tab_x + 3) tx = c->tab_x + 3;
        ag_text_clip(tx, 33, c->tab_w - 4, c->tab_label, fg);
    }

    /* Rescan /bin button on right */
    draw_chamfer_box(SCAN_BTN_X, SCAN_BTN_Y, SCAN_BTN_W, SCAN_BTN_H,
                     0x172033u, AG_BORDER2, 0x121825u);
    ag_text(SCAN_BTN_X + 4, SCAN_BTN_Y + 5, "[R]Scan", AG_ACCENT);
}

static void draw_app_card(int slot_idx, int app_idx, int selected) {
    const struct AppEntry *app = &APPS[app_idx];
    int col = slot_idx % 3;
    int row = slot_idx / 3;
    int cx = CARD_X0 + col * (CARD_W + CARD_GX);
    int cy = CARD_Y0 + row * (CARD_H + CARD_GY);

    unsigned bg = selected ? ag_blend(AG_PANEL, app->accent, 34) : 0x161d2bu;
    unsigned bd = selected ? app->accent : AG_BORDER;

    draw_chamfer_box(cx, cy, CARD_W, CARD_H, bg, bd, AG_BG);
    if (selected) {
        /* Subtle animated selection accent frame */
        unsigned glow = ag_blend(app->accent, app->accent2,
                                 ((g_anim_tick & 15u) < 8u) ? 45 : 135);
        ag_frame(cx + 1, cy + 1, CARD_W - 2, CARD_H - 2, glow);
        ag_grad_h(cx + 2, cy + 1, CARD_W - 4, 3, app->accent, app->accent2);
    } else {
        ag_grad_h(cx + 2, cy + 1, CARD_W - 4, 2,
                  ag_blend(bg, app->accent, 115), ag_blend(bg, app->accent2, 70));
    }

    /* Mini bespoke procedural icon (34x34) */
    draw_app_icon(app->icon, cx + 6, cy + 8, 34, app->accent, app->accent2, bg);

    /* Right of icon: Title, format badge + installed status, category */
    int tx = cx + 45;
    int tw = CARD_W - 50;
    ag_text_clip(tx, cy + 9, tw, app->title, selected ? 0xffffffu : AG_TEXT);

    int bw = draw_badge_pill(tx, cy + 20, app->badge, app->accent, bg);

    /* Live installed indicator beside format badge */
    int sx = tx + bw + 4;
    if (g_installed[app_idx]) {
        ag_fill_circle(sx + 3, cy + 25, 2, AG_OK);
        ag_text_clip(sx + 8, cy + 22, (cx + CARD_W - 5) - (sx + 8), "RDY", AG_OK);
    } else {
        ag_circle(sx + 3, cy + 25, 2, AG_MUTED);
        ag_text_clip(sx + 8, cy + 22, (cx + CARD_W - 5) - (sx + 8), "---", AG_MUTED);
    }

    ag_text_clip(tx, cy + 34, tw, CATEGORIES[app->category].short_name, AG_MUTED);

    /* Divider */
    ag_rect(cx + 6, cy + 45, CARD_W - 12, 1,
            selected ? ag_blend(AG_BORDER, app->accent, 80) : AG_BORDER);

    /* Tagline */
    ag_text_clip(cx + 7, cy + 49, CARD_W - 14, app->tagline,
                 selected ? 0xe2e8f0u : 0xb4c2d8u);

    /* Bottom recessed terminal command strip */
    unsigned well_bg = selected ? 0x0b111du : 0x0e1420u;
    ag_panel(cx + 6, cy + 61, CARD_W - 12, 16, well_bg,
             selected ? ag_blend(AG_BORDER2, app->accent, 75) : 0x222c42u);

    char cmd_str[24];
    ag_scpy(cmd_str, "$ ", (int)sizeof(cmd_str));
    str_cat(cmd_str, (int)sizeof(cmd_str), app->cmd);
    ag_text_clip(cx + 9, cy + 66, 94, cmd_str,
                 selected ? ag_blend(app->accent, 0xffffffu, 90) : AG_ACCENT);

    char sz_str[12];
    if (g_installed[app_idx]) {
        format_size_short(sz_str, (int)sizeof(sz_str), g_bin_size[app_idx]);
        int sw = ag_slen(sz_str) * 6;
        ag_text(cx + CARD_W - 9 - sw, cy + 66, sz_str, AG_OK);
    } else {
        ag_text(cx + CARD_W - 27, cy + 66, "OFF", 0x556480u);
    }
}

static void draw_suite_summary_strip(void) {
    /* Shown in unused bottom row when a category/page has <= 6 cards */
    int x = CARD_X0, y = 236, w = DRAWER_X - 14, h = 72;
    draw_chamfer_box(x, y, w, h, 0x131a28u, AG_BORDER, AG_BG);
    ag_grad_h(x + 2, y + 1, w - 4, 2, 0x38bdf8u, 0xa855f7u);

    draw_section_header(x + 10, y + 9, w - 20, "ARTCRAFT SUITE STATUS", AG_ACCENT);

    /* Count installed per category */
    int cat_inst[CAT_COUNT] = { 0, 0, 0, 0, 0 };
    int cat_tot[CAT_COUNT]  = { 0, 0, 0, 0, 0 };
    for (int i = 0; i < APP_COUNT; ++i) {
        int c = APPS[i].category;
        cat_tot[c]++;
        if (g_installed[i]) cat_inst[c]++;
    }

    int bx = x + 10;
    int bw = (w - 32) / 4;
    for (int c = 1; c < CAT_COUNT; ++c) {
        int cx = bx + (c - 1) * (bw + 4);
        ag_panel(cx, y + 22, bw, 26, AG_WELL, AG_BORDER);
        ag_rect(cx + 1, y + 23, 2, 24, CATEGORIES[c].accent);
        ag_text_clip(cx + 6, y + 25, bw - 8, CATEGORIES[c].short_name, AG_MUTED);

        char cnt[16];
        cnt[0] = 0;
        str_cat_int(cnt, (int)sizeof(cnt), cat_inst[c]);
        str_cat(cnt, (int)sizeof(cnt), "/");
        str_cat_int(cnt, (int)sizeof(cnt), cat_tot[c]);
        str_cat(cnt, (int)sizeof(cnt), " bin");
        ag_text(cx + 6, y + 36, cnt,
                cat_inst[c] == cat_tot[c] ? AG_OK : AG_TEXT);
    }

    ag_text_clip(x + 10, y + 55, w - 20,
                 "Tip: Press Enter or click Launch to print the Terminal command.",
                 AG_MUTED);
}

static void draw_pagination_bar(void) {
    int page = current_page();
    int pages = total_pages();

    ag_rect(0, 314, DRAWER_X, 1, AG_BORDER);

    /* Prev button */
    unsigned prev_fg = page > 0 ? AG_TEXT : 0x4b5a75u;
    draw_chamfer_box(PREV_BTN_X, PREV_BTN_Y, PREV_BTN_W, PREV_BTN_H,
                     page > 0 ? AG_PANEL2 : 0x131925u,
                     page > 0 ? AG_BORDER2 : AG_BORDER, AG_BG);
    ag_text(PREV_BTN_X + 14, PREV_BTN_Y + 6, "< Prev", prev_fg);

    /* Page number pills */
    for (int p = 0; p < pages && p < 4; ++p) {
        int px = PAGE_PILL_X0 + p * (PAGE_PILL_W + PAGE_PILL_G);
        int active = (p == page);
        draw_chamfer_box(px, PAGE_PILL_Y, PAGE_PILL_W, PAGE_PILL_H,
                         active ? ag_blend(AG_PANEL2, AG_ACCENT, 85) : 0x141b29u,
                         active ? AG_ACCENT : AG_BORDER, AG_BG);
        char num[4];
        num[0] = (char)('1' + p);
        num[1] = 0;
        ag_text(px + 7, PAGE_PILL_Y + 6, num, active ? 0xffffffu : AG_MUTED);
    }

    /* Item range label */
    int first = page * CARDS_PER_PAGE + 1;
    int last = ag_min((page + 1) * CARDS_PER_PAGE, g_filtered_count);
    char info[32];
    info[0] = 0;
    if (g_filtered_count > 0) {
        str_cat_int(info, (int)sizeof(info), first);
        str_cat(info, (int)sizeof(info), "-");
        str_cat_int(info, (int)sizeof(info), last);
        str_cat(info, (int)sizeof(info), " of ");
        str_cat_int(info, (int)sizeof(info), g_filtered_count);
        str_cat(info, (int)sizeof(info), "  (Pg ");
        str_cat_int(info, (int)sizeof(info), page + 1);
        str_cat(info, (int)sizeof(info), "/");
        str_cat_int(info, (int)sizeof(info), pages);
        str_cat(info, (int)sizeof(info), ")");
    }
    int tx = PAGE_PILL_X0 + pages * (PAGE_PILL_W + PAGE_PILL_G) + 8;
    ag_text_clip(tx, PREV_BTN_Y + 6, NEXT_BTN_X - tx - 6, info, AG_MUTED);

    /* Next button */
    unsigned next_fg = (page + 1 < pages) ? AG_TEXT : 0x4b5a75u;
    draw_chamfer_box(NEXT_BTN_X, NEXT_BTN_Y, NEXT_BTN_W, NEXT_BTN_H,
                     (page + 1 < pages) ? AG_PANEL2 : 0x131925u,
                     (page + 1 < pages) ? AG_BORDER2 : AG_BORDER, AG_BG);
    ag_text(NEXT_BTN_X + 15, NEXT_BTN_Y + 6, "Next >", next_fg);
}

static void draw_detail_drawer(void) {
    int app_idx = current_app_index();
    const struct AppEntry *app = &APPS[app_idx];

    /* Drawer background & crisp vertical divider */
    ag_rect(DRAWER_X, WORK_Y, DRAWER_W, STATUS_Y - WORK_Y, 0x141b28u);
    ag_rect(DRAWER_X, WORK_Y, 1, STATUS_Y - WORK_Y, AG_BORDER2);

    int dx = DRAWER_X + 8;
    int dw = DRAWER_W - 16; /* 196 px */

    /* 1. Hero Header Card (434, 54, 200, 56) */
    unsigned h0 = ag_blend(0x182133u, app->accent, 38);
    unsigned h1 = ag_blend(0x131a29u, app->accent2, 26);
    ag_grad_h(434, 54, 200, 56, h0, h1);
    ag_frame(434, 54, 200, 56, ag_blend(AG_BORDER2, app->accent, 110));
    ag_grad_h(435, 55, 198, 2, app->accent, app->accent2);

    /* Large 44x44 bespoke procedural icon */
    draw_app_icon(app->icon, 440, 60, 44, app->accent, app->accent2, h0);

    /* Title, category, format badge + installed size, binary path */
    draw_bold_text(490, 60, app->title, 0xffffffu);
    ag_text_clip(490, 72, 140, CATEGORIES[app->category].name, app->accent);

    int bw = draw_badge_pill(490, 83, app->badge, app->accent, h1);
    int st_x = 490 + bw + 5;
    if (g_installed[app_idx]) {
        char st[20];
        ag_scpy(st, "OK ", (int)sizeof(st));
        char szs[10];
        format_size_short(szs, (int)sizeof(szs), g_bin_size[app_idx]);
        str_cat(st, (int)sizeof(st), szs);
        draw_badge_pill(st_x, 83, st, AG_OK, h1);
    } else {
        draw_badge_pill(st_x, 83, "MISSING", AG_WARN, h1);
    }

    char bin_path[48];
    build_bin_path(bin_path, (int)sizeof(bin_path), app->cmd);
    ag_text_clip(490, 98, 140, bin_path, AG_MUTED);

    /* 2. Summary (2 clean wrapped lines) */
    draw_wrapped_text(dx, 115, dw, 2, 10, app->summary, 0xcbd5e1u);

    /* 3. Features list */
    draw_section_header(dx, 138, dw, "FEATURES", app->accent);
    for (int f = 0; f < 4; ++f) {
        int fy = 149 + f * 10;
        ag_rect(dx + 1, fy + 2, 3, 3, app->accent);
        ag_text_clip(dx + 8, fy, dw - 8, app->features[f], AG_TEXT);
    }

    /* 4. Key Controls box */
    draw_section_header(dx, 192, dw, "KEY CONTROLS", app->accent);
    ag_panel(434, 202, 200, 33, AG_WELL, AG_BORDER);
    for (int k = 0; k < 3; ++k) {
        ag_text_clip(439, 206 + k * 9, 190, app->controls[k], 0xb8c7deu);
    }

    /* 5. Export Path & Terminal Launch Box */
    draw_section_header(dx, 240, dw, "EXPORT & LAUNCH", app->accent);
    ag_text(dx, 251, "Out:", AG_MUTED);
    ag_text_clip(dx + 28, 251, dw - 28, app->export_path, AG_TEXT);

    /* Terminal command preview box */
    ag_panel(434, 263, 200, 23, 0x080c14u, AG_BORDER2);
    ag_text(440, 271, "$", AG_OK);
    ag_text_clip(451, 271, 140, app->cmd, 0xffffffu);
    ag_text(596, 271, "ELF64", AG_MUTED);

    /* Primary Launch CTA Button */
    unsigned btn_l = ag_blend(0x16243au, app->accent, 175);
    unsigned btn_r = ag_blend(0x1e1b38u, app->accent2, 165);
    ag_grad_h(LAUNCH_BTN_X, LAUNCH_BTN_Y, LAUNCH_BTN_W, LAUNCH_BTN_H, btn_l, btn_r);
    ag_frame(LAUNCH_BTN_X, LAUNCH_BTN_Y, LAUNCH_BTN_W, LAUNCH_BTN_H,
             ag_blend(app->accent, 0xffffffu, 90));
    ag_rect_a(LAUNCH_BTN_X + 2, LAUNCH_BTN_Y + 1, LAUNCH_BTN_W - 4, 2, 0xffffffu, 80);
    /* Crisp corner rounding on CTA button */
    ag_px(LAUNCH_BTN_X, LAUNCH_BTN_Y, 0x141b28u);
    ag_px(LAUNCH_BTN_X + LAUNCH_BTN_W - 1, LAUNCH_BTN_Y, 0x141b28u);
    ag_px(LAUNCH_BTN_X, LAUNCH_BTN_Y + LAUNCH_BTN_H - 1, 0x141b28u);
    ag_px(LAUNCH_BTN_X + LAUNCH_BTN_W - 1, LAUNCH_BTN_Y + LAUNCH_BTN_H - 1, 0x141b28u);

    const char *cta = "Print Launch Cmd & Exit";
    int cta_w = ag_slen(cta) * 6;
    draw_bold_text(LAUNCH_BTN_X + (LAUNCH_BTN_W - cta_w) / 2,
                   LAUNCH_BTN_Y + 10, cta, 0xffffffu);

    ag_text(450, 324, "[Enter] Launch  [Q/Esc] Quit", AG_MUTED);
}

static void render_frame(long now_ms) {
    ag_clear(AG_BG);

    draw_header();
    draw_category_tabs();

    /* Left card grid */
    int page = current_page();
    int start = page * CARDS_PER_PAGE;
    int end = ag_min(start + CARDS_PER_PAGE, g_filtered_count);
    int visible_count = end - start;

    for (int i = start; i < end; ++i) {
        draw_app_card(i - start, g_filtered[i], i == g_sel_pos);
    }

    if (visible_count <= 6) {
        draw_suite_summary_strip();
    }

    draw_pagination_bar();
    draw_detail_drawer();

    /* Bottom status bar */
    const char *left = (g_toast[0] && now_ms < g_toast_until)
        ? g_toast
        : "WASD/hjkl: Move  1-5/Tab: Tabs  P/N: Page  Enter: Launch  R: Scan  Q: Quit";

    int app_idx = current_app_index();
    char right[32];
    right[0] = 0;
    if (app_idx + 1 < 10) str_cat(right, (int)sizeof(right), "0");
    str_cat_int(right, (int)sizeof(right), app_idx + 1);
    str_cat(right, (int)sizeof(right), "/19  ");
    str_cat(right, (int)sizeof(right), APPS[app_idx].cmd);

    ag_statusbar(left, right);
}

/* =========================================================================
 * Navigation & Input Handling
 * ========================================================================= */

static void set_toast(const char *msg, long now_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_until = now_ms + 2600;
}

static void nav_up(void) {
    if (g_filtered_count <= 1) return;
    if (g_sel_pos >= 3) {
        g_sel_pos -= 3;
    } else {
        int col = g_sel_pos % 3;
        int last_base = ((g_filtered_count - 1) / 3) * 3;
        int target = last_base + col;
        if (target >= g_filtered_count) {
            target = (last_base >= 3) ? (last_base - 3 + col) : (g_filtered_count - 1);
        }
        g_sel_pos = ag_clamp(target, 0, g_filtered_count - 1);
    }
}

static void nav_down(void) {
    if (g_filtered_count <= 1) return;
    if (g_sel_pos + 3 < g_filtered_count) {
        g_sel_pos += 3;
    } else {
        g_sel_pos = ag_min(g_sel_pos % 3, g_filtered_count - 1);
    }
}

static void nav_left(void) {
    if (g_filtered_count <= 1) return;
    g_sel_pos = (g_sel_pos > 0) ? (g_sel_pos - 1) : (g_filtered_count - 1);
}

static void nav_right(void) {
    if (g_filtered_count <= 1) return;
    g_sel_pos = (g_sel_pos + 1 < g_filtered_count) ? (g_sel_pos + 1) : 0;
}

static void nav_prev_page(void) {
    int pages = total_pages();
    if (pages <= 1) return;
    int np = current_page() > 0 ? current_page() - 1 : pages - 1;
    g_sel_pos = ag_clamp(np * CARDS_PER_PAGE, 0, g_filtered_count - 1);
}

static void nav_next_page(void) {
    int pages = total_pages();
    if (pages <= 1) return;
    int np = (current_page() + 1 < pages) ? current_page() + 1 : 0;
    g_sel_pos = ag_clamp(np * CARDS_PER_PAGE, 0, g_filtered_count - 1);
}

static void select_category(int new_cat) {
    if (new_cat < 0 || new_cat >= CAT_COUNT) return;
    int keep = current_app_index();
    g_cat = new_cat;
    rebuild_filter(keep);
}

/* =========================================================================
 * CLI Modes: --help, --list, --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print(
        "ArtCraft Suite Launcher (artsuite) - VibeOS Creative Catalog\n"
        "\n"
        "Usage:\n"
        "  artsuite              Launch interactive 640x360 suite catalog\n"
        "  artsuite <app>        Open catalog pre-selecting <app>\n"
        "  artsuite --list       List all 19 suite apps & live /bin status\n"
        "  artsuite --self-test  Verify catalog & render offscreen BMP test\n"
        "  artsuite --help       Show this help message\n"
        "\n"
        "Interactive Controls:\n"
        "  1-5 / Tab       Filter tabs (All, Paint, Vector, 3D, Office)\n"
        "  WASD / hjkl     Navigate app cards\n"
        "  P/N or [ / ]    Previous / next catalog page\n"
        "  Click           Select card, switch tab, paginate, or launch\n"
        "  Enter / Space   Print launch command to Terminal & exit\n"
        "  R               Rescan /bin/<name> installed status\n"
        "  Q / Esc         Exit launcher\n"
    );
}

static int run_list(void) {
    scan_installed();
    vibe_print("ArtCraft Creative Suite - 19 Native Applications\n");
    vibe_print("----------------------------------------------------------------------------\n");
    vibe_print("#  Command        Title          Category         Fmt   Status\n");
    vibe_print("----------------------------------------------------------------------------\n");
    for (int i = 0; i < APP_COUNT; ++i) {
        const struct AppEntry *app = &APPS[i];
        if (i + 1 < 10) vu_putc('0');
        vibe_print_uint((unsigned long)(i + 1));
        vu_putc(' ');
        print_padded(app->cmd, 15);
        print_padded(app->title, 15);
        print_padded(CATEGORIES[app->category].name, 17);
        print_padded(app->badge, 6);
        if (g_installed[i]) {
            vibe_print("[INSTALLED ");
            vibe_print_uint(g_bin_size[i]);
            vibe_print(" B]\n");
        } else {
            vibe_print("[not installed]\n");
        }
    }
    vibe_print("----------------------------------------------------------------------------\n");
    vibe_print("Installed: ");
    vibe_print_uint((unsigned long)g_installed_total);
    vibe_print("/");
    vibe_print_uint((unsigned long)APP_COUNT);
    vibe_print("   Run any app by name in Terminal (e.g. 'artcraft').\n");
    return 0;
}

static int init_offscreen(void) {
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

static int run_self_test(void) {
    /* 1. Verify exact catalog metadata integrity (19 entries across 4 categories) */
    int cat_counts[CAT_COUNT] = { 0, 0, 0, 0, 0 };
    for (int i = 0; i < APP_COUNT; ++i) {
        const struct AppEntry *a = &APPS[i];
        if (!a->cmd || !a->cmd[0] || !a->title || !a->title[0] ||
            !a->tagline || !a->tagline[0] || !a->badge || !a->badge[0] ||
            !a->summary || !a->summary[0] || !a->export_path || !a->export_path[0]) {
            vibe_print("artsuite: FAIL empty catalog metadata\n");
            return 1;
        }
        if (a->category < CAT_PAINT || a->category > CAT_OFFICE || a->accent == 0u) {
            vibe_print("artsuite: FAIL invalid category or accent\n");
            return 1;
        }
        for (int f = 0; f < 4; ++f) {
            if (!a->features[f] || !a->features[f][0]) {
                vibe_print("artsuite: FAIL empty feature\n");
                return 1;
            }
        }
        for (int c = 0; c < 3; ++c) {
            if (!a->controls[c] || !a->controls[c][0]) {
                vibe_print("artsuite: FAIL empty control\n");
                return 1;
            }
        }
        /* Ensure unique command names */
        for (int j = i + 1; j < APP_COUNT; ++j) {
            if (vu_stricmp(a->cmd, APPS[j].cmd) == 0) {
                vibe_print("artsuite: FAIL duplicate command name\n");
                return 1;
            }
        }
        cat_counts[a->category]++;
    }

    if (cat_counts[CAT_PAINT] != 4 || cat_counts[CAT_VECTOR] != 3 ||
        cat_counts[CAT_3D] != 6 || cat_counts[CAT_OFFICE] != 6 ||
        (cat_counts[CAT_PAINT] + cat_counts[CAT_VECTOR] +
         cat_counts[CAT_3D] + cat_counts[CAT_OFFICE]) != 19) {
        vibe_print("artsuite: FAIL category count mismatch\n");
        return 1;
    }

    /* 2. Verify filter & pagination counts across all 5 tabs */
    static const int expected_tab_counts[CAT_COUNT] = { 19, 4, 3, 6, 6 };
    for (int c = 0; c < CAT_COUNT; ++c) {
        g_cat = c;
        rebuild_filter(-1);
        if (g_filtered_count != expected_tab_counts[c]) {
            vibe_print("artsuite: FAIL tab filter mismatch\n");
            return 1;
        }
    }

    /* 3. Allocate offscreen 640x360 framebuffer & probe /bin binaries */
    if (init_offscreen() < 0) {
        vibe_print("artsuite: FAIL offscreen alloc\n");
        return 1;
    }
    scan_installed();

    /* 4. Render all 3 pages of All (19) offscreen to exercise all 19 icons,
     *    finishing on Page 1 with ArtCraft selected for the exported BMP. */
    g_cat = CAT_ALL;
    rebuild_filter(-1);
    g_sel_pos = 18;
    render_frame(0);
    g_sel_pos = 9;
    render_frame(0);
    g_sel_pos = 0;
    render_frame(0);

    /* Verify non-blank rich framebuffer */
    unsigned non_bg = 0;
    for (int i = 0; i < AG_W * AG_H; i += 7) {
        if (ag_fb[i] != AG_BG) ++non_bg;
    }
    if (non_bg < 5000u) {
        vibe_print("artsuite: FAIL framebuffer appears blank\n");
        return 1;
    }

    /* 5. Save rendered launcher screenshot to /home/user/artsuite-test.bmp */
    const char *out_path = "/home/user/artsuite-test.bmp";
    long rc = ag_save_bmp_region(out_path, 0, 0, AG_W, AG_H);
    if (rc < 0) {
        if (rc == -VIBE_EEXIST) {
            if (vibe_file_size(out_path) < 54) {
                vibe_print("artsuite: FAIL existing test BMP invalid\n");
                return 1;
            }
        } else {
            vibe_print("artsuite: FAIL save BMP\n");
            return 1;
        }
    }

    vibe_print("artsuite: OK\n");
    return 0;
}

/* =========================================================================
 * Interactive Graphical Main Loop
 * ========================================================================= */

static int run_gui(int initial_app) {
    if (ag_init() < 0) {
        vibe_print("artsuite: cannot open 640x360 canvas.\n");
        return 1;
    }

    scan_installed();
    g_cat = CAT_ALL;
    rebuild_filter(-1);

    if (initial_app >= 0 && initial_app < APP_COUNT) {
        g_sel_pos = initial_app;
    } else {
        int last = load_last_selected();
        if (last >= 0 && last < APP_COUNT) g_sel_pos = last;
    }

    int running = 1;
    int launch_requested = 0;
    int dirty = 1;
    int last_click_slot = -1;
    long last_click_ms = -10000;
    long last_present_ms = 0;

    while (running) {
        long now = vibe_clock_ms();

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            dirty = 1;
            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '5') {
                select_category((int)(k - '1'));
            } else if (k == '\t') {
                select_category((g_cat + 1) % CAT_COUNT);
            } else if (k == 'w' || k == 'W' || k == 'k' || k == 'K') {
                nav_up();
            } else if (k == 's' || k == 'S' || k == 'j' || k == 'J') {
                nav_down();
            } else if (k == 'a' || k == 'A' || k == 'h' || k == 'H') {
                nav_left();
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                nav_right();
            } else if (k == 'p' || k == 'P' || k == '[' || k == ',') {
                nav_prev_page();
            } else if (k == 'n' || k == 'N' || k == ']' || k == '.') {
                nav_next_page();
            } else if (k == 'r' || k == 'R') {
                scan_installed();
                char msg[64];
                ag_scpy(msg, "Rescanned /bin/*: ", (int)sizeof(msg));
                str_cat_int(msg, (int)sizeof(msg), g_installed_total);
                str_cat(msg, (int)sizeof(msg), "/19 apps installed.");
                set_toast(msg, now);
            } else if (k == '\n' || k == '\r' || k == ' ') {
                launch_requested = 1;
                running = 0;
                break;
            }
        }
        if (!running) break;

        /* Drain mouse click queue */
        for (;;) {
            long ev = vibe_click();
            if (ev < 0) { running = 0; break; }
            if (ev == 0) break;

            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            dirty = 1;

            /* Category tabs */
            int handled = 0;
            for (int c = 0; c < CAT_COUNT; ++c) {
                if (ag_hit(mx, my, CATEGORIES[c].tab_x, 28, CATEGORIES[c].tab_w, 17)) {
                    select_category(c);
                    last_click_slot = -1;
                    handled = 1;
                    break;
                }
            }
            if (handled) continue;

            /* [R] Scan button */
            if (ag_hit(mx, my, SCAN_BTN_X, SCAN_BTN_Y, SCAN_BTN_W, SCAN_BTN_H)) {
                scan_installed();
                char msg[64];
                ag_scpy(msg, "Rescanned /bin/*: ", (int)sizeof(msg));
                str_cat_int(msg, (int)sizeof(msg), g_installed_total);
                str_cat(msg, (int)sizeof(msg), "/19 apps installed.");
                set_toast(msg, now);
                continue;
            }

            /* Pagination buttons */
            if (ag_hit(mx, my, PREV_BTN_X, PREV_BTN_Y, PREV_BTN_W, PREV_BTN_H)) {
                nav_prev_page();
                last_click_slot = -1;
                continue;
            }
            if (ag_hit(mx, my, NEXT_BTN_X, NEXT_BTN_Y, NEXT_BTN_W, NEXT_BTN_H)) {
                nav_next_page();
                last_click_slot = -1;
                continue;
            }
            int pages = total_pages();
            for (int p = 0; p < pages && p < 4; ++p) {
                int px = PAGE_PILL_X0 + p * (PAGE_PILL_W + PAGE_PILL_G);
                if (ag_hit(mx, my, px, PAGE_PILL_Y, PAGE_PILL_W, PAGE_PILL_H)) {
                    g_sel_pos = ag_clamp(p * CARDS_PER_PAGE, 0, g_filtered_count - 1);
                    last_click_slot = -1;
                    handled = 1;
                    break;
                }
            }
            if (handled) continue;

            /* Detail drawer "Print Launch Cmd & Exit" button */
            if (ag_hit(mx, my, LAUNCH_BTN_X, LAUNCH_BTN_Y, LAUNCH_BTN_W, LAUNCH_BTN_H)) {
                launch_requested = 1;
                running = 0;
                break;
            }

            /* App card grid hit test */
            int start = current_page() * CARDS_PER_PAGE;
            int end = ag_min(start + CARDS_PER_PAGE, g_filtered_count);
            for (int i = start; i < end; ++i) {
                int slot = i - start;
                int cx = CARD_X0 + (slot % 3) * (CARD_W + CARD_GX);
                int cy = CARD_Y0 + (slot / 3) * (CARD_H + CARD_GY);
                if (ag_hit(mx, my, cx, cy, CARD_W, CARD_H)) {
                    if (g_sel_pos == i && last_click_slot == i && (now - last_click_ms) < 450) {
                        /* Double-click on selected card triggers launch */
                        launch_requested = 1;
                        running = 0;
                    } else {
                        g_sel_pos = i;
                        last_click_slot = i;
                        last_click_ms = now;
                    }
                    break;
                }
            }
        }
        if (!running) break;

        /* Refresh frame on change or gentle 5 Hz pulse (also polls Esc close) */
        if (dirty || (now - last_present_ms) >= 200) {
            ++g_anim_tick;
            render_frame(now);
            if (ag_present() < 0) {
                running = 0;
                break;
            }
            dirty = 0;
            last_present_ms = now;
        }

        vibe_sleep(20);
    }

    if (launch_requested) {
        print_launch_and_save(current_app_index());
    }
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc >= 2) {
        const char *arg = argv[1];
        if (vu_strcmp(arg, "--help") == 0 || vu_strcmp(arg, "-h") == 0) {
            print_help();
            return 0;
        }
        if (vu_strcmp(arg, "--list") == 0 || vu_strcmp(arg, "-l") == 0) {
            return run_list();
        }
        if (vu_strcmp(arg, "--self-test") == 0) {
            return run_self_test();
        }
        if (arg[0] == '-') {
            vibe_print("artsuite: unknown option: ");
            vibe_print(arg);
            vibe_print("\n\n");
            print_help();
            return 1;
        }
        int found = find_app_by_name(arg);
        if (found < 0) {
            vibe_print("artsuite: unknown app '");
            vibe_print(arg);
            vibe_print("' (try 'artsuite --list')\n");
            return 1;
        }
        return run_gui(found);
    }
    return run_gui(-1);
}
