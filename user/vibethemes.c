/* VibeThemes -- Visual Theme, Nano Banana Wallpaper & System Font Gallery Studio
 * Native x86-64 ELF64 freestanding C99 graphical application (640x360) for VibeOS.
 *
 * Showcases all 10 VibeOS themes (exact palette parity with kernel/themes.inc)
 * and all 6 System Fonts (exact parity with kernel/fonts.inc):
 *   - Left scrollable/clickable theme list with colored Accent & Surface chips
 *   - Center Live Miniature Desktop Preview: loads real "VWP1" (480x300 RGB565)
 *     wallpapers directly from /share/wallpapers/<slug>.vwp via vibe_pread_file
 *     (with graceful scenic theme gradient fallback), supports all 5 background
 *     modes (Image, Gradient, Solid, Grid, Folds), and composites a live miniature
 *     VibeOS desktop (top bar, translucent VibeUI window with interactive widgets,
 *     focused Terminal preview, and glass taskbar)
 *   - Bottom System Font Gallery with procedural typography rendering for all 6 fonts
 *   - Right Inspector: full 6-color palette swatches (Accent, Surface, Text,
 *     Titlebar, Terminal, Editor) with exact #RRGGBB hex codes, paired default font
 *     badge, background mode selector, Save BMP preview ('s'), and
 *     "Print Apply Command & Exit" (Enter -> prints `theme set <slug>`).
 */

#include "art_gfx.h"
#include "vibe_util.h"

#define THEME_COUNT         10
#define FONT_COUNT          6
#define BG_MODE_COUNT       5
#define LIST_VISIBLE_ROWS   8

/* Miniature Desktop Preview dimensions (exact 16:10 match to 480x300 VWP1) */
#define PREV_X              167
#define PREV_Y              47
#define PREV_W              288
#define PREV_H              180

/* Studio panel coordinates (640x360) */
#define LEFT_X              6
#define LEFT_Y              28
#define LEFT_W              152
#define LEFT_H              310

#define CTR_X               162
#define CTR_W               298
#define PREV_CARD_Y         28
#define PREV_CARD_H         224
#define FONT_CARD_Y         256
#define FONT_CARD_H         82

#define RIGHT_X             464
#define RIGHT_Y             28
#define RIGHT_W             170
#define RIGHT_H             310

enum BgMode {
    BG_IMAGE    = 0,
    BG_GRADIENT = 1,
    BG_SOLID    = 2,
    BG_GRID     = 3,
    BG_FOLDS    = 4
};

enum SysFontId {
    FONT_SANS    = 0,
    FONT_MONO    = 1,
    FONT_SERIF   = 2,
    FONT_RETRO   = 3,
    FONT_TECH    = 4,
    FONT_ROUNDED = 5
};

typedef struct {
    const char *name;
    const char *slug;
    const char *style_tag;
    const char *sample;
} SysFont;

/* Exact mirror of struct SystemTheme in kernel/themes.inc */
typedef struct {
    const char *slug;
    const char *name;
    const char *wallpaper_path;
    int is_dark;
    int default_font;
    unsigned accent;
    unsigned bar_bg;
    unsigned bar_fg;
    unsigned title_active;
    unsigned title_inactive;
    unsigned title_fg;
    unsigned border_active;
    unsigned border_inactive;
    unsigned surface;
    unsigned surface_alt;
    unsigned text;
    unsigned muted;
    unsigned term_bg;
    unsigned term_fg;
    unsigned term_prompt;
    unsigned editor_bg;
    unsigned editor_fg;
    unsigned wall_top;
    unsigned wall_bottom;
    unsigned wall_grid;
} VibeTheme;

static const SysFont SYS_FONTS[FONT_COUNT] = {
    { "Vibe Sans",    "sans",    "Clean Geometric",  "AaBbCc 0123 VibeOS" },
    { "Vibe Mono",    "mono",    "Fixed Developer",  "AaBbCc 0123 VibeOS" },
    { "Vibe Serif",   "serif",   "Editorial Classic","AaBbCc 0123 VibeOS" },
    { "Vibe Retro",   "retro",   "Bold 8-Bit VGA",   "AaBbCc 0123 VibeOS" },
    { "Vibe Tech",    "tech",    "Sharp Cyber-HUD",  "AaBbCc 0123 VibeOS" },
    { "Vibe Rounded", "rounded", "Soft Friendly",    "AaBbCc 0123 VibeOS" }
};

static const char *const BG_MODE_NAMES[BG_MODE_COUNT] = {
    "Image", "Gradient", "Solid", "Grid", "Folds"
};

static const char *const BG_MODE_SLUGS[BG_MODE_COUNT] = {
    "image", "gradient", "solid", "grid", "folds"
};

/* 100% matched to kernel/themes.inc system_themes[10] */
static const VibeTheme THEMES[THEME_COUNT] = {
    /* 0: Glacier (Light, default VibeOS ice-blue) */
    {
        "glacier", "Glacier", "/share/wallpapers/glacier.vwp",
        0, FONT_SANS,
        0x1b67b2u,
        0x09122au, 0xffffffu,
        0x102854u, 0x2a3952u, 0xffffffu,
        0x7cb8eeu, 0xaabdd4u,
        0xf3f6f9u, 0xe5ecf2u,
        0x142a3au, 0x506172u,
        0x070f22u, 0xbcf3e7u, 0x8fe1ffu,
        0xfafcfdu, 0x142a3au,
        0x0d1b3eu, 0x2569b8u, 0x4ca6e8u
    },
    /* 1: Midnight (Dark, ocean slate + electric cyan) */
    {
        "midnight", "Midnight", "/share/wallpapers/midnight.vwp",
        1, FONT_MONO,
        0x22d3eeu,
        0x060b16u, 0xe6f6ffu,
        0x0c1a30u, 0x121d2eu, 0xeaf6ffu,
        0x22d3eeu, 0x2a3c56u,
        0x0f172au, 0x18243cu,
        0xe2eef8u, 0x8aa1bdu,
        0x070d19u, 0xc8f4ffu, 0x22d3eeu,
        0x0b1220u, 0xe2eef8u,
        0x040814u, 0x112b4au, 0x22d3eeu
    },
    /* 2: Synthwave (Dark, outrun neon magenta + violet) */
    {
        "synthwave", "Synthwave", "/share/wallpapers/synthwave.vwp",
        1, FONT_TECH,
        0xf43f9eu,
        0x140826u, 0xffe4f5u,
        0x2a104au, 0x1d1133u, 0xffe8f7u,
        0xf43f9eu, 0x4c2a70u,
        0x190e2eu, 0x251642u,
        0xf8e7ffu, 0xb591cfu,
        0x110722u, 0xffa8dfu, 0x38f2ffu,
        0x150a28u, 0xf8e7ffu,
        0x120428u, 0x6b145cu, 0xf43f9eu
    },
    /* 3: Sakura (Light, cherry blossom blush + serif editorial) */
    {
        "sakura", "Sakura", "/share/wallpapers/sakura.vwp",
        0, FONT_SERIF,
        0xd9467au,
        0x351427u, 0xfff2f7u,
        0x5c1d3eu, 0x664053u, 0xfff5f9u,
        0xe57aa0u, 0xd8bcc7u,
        0xfdf5f8u, 0xf5e5ecu,
        0x2f1824u, 0x7b5668u,
        0x21101au, 0xffd7e7u, 0xff7eb0u,
        0xfffafcu, 0x2f1824u,
        0x5c2242u, 0xe89eb8u, 0xd9467au
    },
    /* 4: Forest (Dark, deep pine + emerald aurora) */
    {
        "forest", "Forest", "/share/wallpapers/forest.vwp",
        1, FONT_ROUNDED,
        0x10b981u,
        0x071812u, 0xe6fff5u,
        0x0d2b20u, 0x14261fu, 0xe6fff5u,
        0x10b981u, 0x284b3eu,
        0x0d1f18u, 0x152e24u,
        0xe4f5eeu, 0x86b3a1u,
        0x07130eu, 0xbef5dbu, 0x34d399u,
        0x0a1813u, 0xe4f5eeu,
        0x061b14u, 0x135943u, 0x10b981u
    },
    /* 5: Amber Dusk (Light, sunlit parchment + golden amber) */
    {
        "amber", "Amber Dusk", "/share/wallpapers/amber.vwp",
        0, FONT_SERIF,
        0xd97706u,
        0x2e1a08u, 0xfff8ebu,
        0x5e340bu, 0x5c4734u, 0xfff7e6u,
        0xeb9b34u, 0xd6c3a8u,
        0xfcf8f0u, 0xf2e8d8u,
        0x2e1e0fu, 0x786048u,
        0x1d1208u, 0xffe4b5u, 0xf59e0bu,
        0xfffcf5u, 0x2e1e0fu,
        0x4a250bu, 0xd98a36u, 0xf59e0bu
    },
    /* 6: Cyberpunk (Dark, charcoal + high-voltage chrome yellow) */
    {
        "cyberpunk", "Cyberpunk", "/share/wallpapers/cyberpunk.vwp",
        1, FONT_RETRO,
        0xeab308u,
        0x0b0b12u, 0xfef08au,
        0x211e0au, 0x191a24u, 0xfef08au,
        0xeab308u, 0x3b3d52u,
        0x11121au, 0x1b1d29u,
        0xf4f4f8u, 0x9b9eb5u,
        0x090a0fu, 0xfef08au, 0x06e6ffu,
        0x0d0e16u, 0xf4f4f8u,
        0x0a0b14u, 0x2b240bu, 0xeab308u
    },
    /* 7: Nordic Frost (Light, Scandinavian fjord snow + sky blue) */
    {
        "nordic", "Nordic Frost", "/share/wallpapers/nordic.vwp",
        0, FONT_SANS,
        0x0284c7u,
        0x1a2634u, 0xf0f7fcu,
        0x263a4fu, 0x425263u, 0xf2f8fcu,
        0x38bdf8u, 0xc2d1deu,
        0xf2f6fau, 0xe4ecf4u,
        0x1d2b3au, 0x5c7185u,
        0x16202bu, 0xdbeeffu, 0x38bdf8u,
        0xf8fbfdu, 0x1d2b3au,
        0x1e3a52u, 0x7cb9dcu, 0x0284c7u
    },
    /* 8: Espresso (Dark, roasted mahogany + warm copper cream) */
    {
        "espresso", "Espresso", "/share/wallpapers/espresso.vwp",
        1, FONT_SERIF,
        0xea8c55u,
        0x140d09u, 0xf7e8dcu,
        0x2b1b12u, 0x211711u, 0xf7e8dcu,
        0xea8c55u, 0x4a3529u,
        0x1c130eu, 0x281c15u,
        0xf3e5d8u, 0xb29886u,
        0x120c08u, 0xf0d5beu, 0xea8c55u,
        0x18100cu, 0xf3e5d8u,
        0x140b07u, 0x4a2a1au, 0xea8c55u
    },
    /* 9: Paper Ink (Light, crisp drafting paper + cobalt ink) */
    {
        "paper", "Paper Ink", "/share/wallpapers/paper.vwp",
        0, FONT_MONO,
        0x2563ebu,
        0x18181bu, 0xfafafau,
        0x27272au, 0x52525bu, 0xfafafau,
        0x2563ebu, 0xd4d4d8u,
        0xfafaf8u, 0xefefebu,
        0x18181bu, 0x62626cu,
        0x141418u, 0xe4e4ecu, 0x60a5fau,
        0xffffffu, 0x18181bu,
        0xdbe2ecu, 0xf5f5f0u, 0x94a3b8u
    }
};

typedef struct {
    int sel_theme;
    int sel_font;
    int bg_mode;
    int scroll_top;
    int preview_slider;
    int preview_toggle;
    int sel_swatch;
    int save_seq;
    int wp_attempted_theme;
    int wp_loaded;
    int wp_src_w;
    int wp_src_h;
    unsigned wp_file_bytes;
    int print_apply_on_exit;
    char status[96];
} ThemeApp;

static unsigned *wp_cache = (unsigned *)0;

/* =========================================================================
 * String, Hex & Color Helpers (Freestanding, Pure Integer Math)
 * ========================================================================= */

static void sb_ch(char *dst, int *pos, int cap, char c) {
    if (*pos < cap - 1) {
        dst[(*pos)++] = c;
        dst[*pos] = 0;
    }
}

static void sb_str(char *dst, int *pos, int cap, const char *s) {
    while (s && *s && *pos < cap - 1) {
        dst[(*pos)++] = *s++;
    }
    if (cap > 0) dst[*pos] = 0;
}

static void sb_int(char *dst, int *pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_str(dst, pos, cap, tmp);
}

static void format_hex_rgb(char out[8], unsigned rgb) {
    static const char hex[] = "0123456789ABCDEF";
    out[0] = '#';
    out[1] = hex[(rgb >> 20) & 15u];
    out[2] = hex[(rgb >> 16) & 15u];
    out[3] = hex[(rgb >> 12) & 15u];
    out[4] = hex[(rgb >> 8) & 15u];
    out[5] = hex[(rgb >> 4) & 15u];
    out[6] = hex[rgb & 15u];
    out[7] = 0;
}

static int color_luma(unsigned rgb) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    return (77 * r + 150 * g + 29 * b) >> 8;
}

static unsigned contrast_text(unsigned bg) {
    return color_luma(bg) >= 145 ? 0x10141cu : 0xffffffu;
}

static unsigned rgb565_to_888(unsigned short p) {
    unsigned r5 = ((unsigned)p >> 11) & 31u;
    unsigned g6 = ((unsigned)p >> 5) & 63u;
    unsigned b5 = (unsigned)p & 31u;
    unsigned r = (r5 << 3) | (r5 >> 2);
    unsigned g = (g6 << 2) | (g6 >> 4);
    unsigned b = (b5 << 3) | (b5 >> 2);
    return (r << 16) | (g << 8) | b;
}

static int alloc_offscreen_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!wp_cache) {
        wp_cache = (unsigned *)vibe_alloc((unsigned)(PREV_W * PREV_H) * 4u);
        if (!wp_cache) return -VIBE_ENOMEM;
    }
    return 0;
}

/* =========================================================================
 * Real "VWP1" RGB565 Wallpaper Loader via vibe_pread_file
 * Binary format (scripts/build-wallpapers.py):
 *   bytes 0..3 : ASCII magic "VWP1"
 *   bytes 4..5 : uint16 little-endian width  (default 480)
 *   bytes 6..7 : uint16 little-endian height (default 300)
 *   bytes 8..  : width * height little-endian uint16 RGB565 pixels
 * ========================================================================= */

static int parse_vwp1_header(const unsigned char *hdr, unsigned long fsize,
                             int *out_w, int *out_h, unsigned *out_off) {
    if (fsize < 16ul) return 0;
    if (hdr[0] != 'V' || hdr[1] != 'W' || hdr[2] != 'P' || hdr[3] != '1') return 0;

    unsigned w16 = ag_rd16(hdr + 4);
    unsigned h16 = ag_rd16(hdr + 6);
    unsigned w32 = ag_rd32(hdr + 4);
    unsigned h32 = ag_rd32(hdr + 8);

    if (w16 >= 32u && w16 <= 4096u && h16 >= 32u && h16 <= 4096u) {
        unsigned long pay = (unsigned long)w16 * (unsigned long)h16 * 2ul;
        if (fsize == 8ul + pay)  { *out_w = (int)w16; *out_h = (int)h16; *out_off = 8u;  return 1; }
        if (fsize == 12ul + pay) { *out_w = (int)w16; *out_h = (int)h16; *out_off = 12u; return 1; }
        if (fsize == 16ul + pay) { *out_w = (int)w16; *out_h = (int)h16; *out_off = 16u; return 1; }
    }
    if (w32 >= 32u && w32 <= 4096u && h32 >= 32u && h32 <= 4096u) {
        unsigned long pay = (unsigned long)w32 * (unsigned long)h32 * 2ul;
        if (fsize == 12ul + pay) { *out_w = (int)w32; *out_h = (int)h32; *out_off = 12u; return 1; }
        if (fsize == 16ul + pay) { *out_w = (int)w32; *out_h = (int)h32; *out_off = 16u; return 1; }
    }
    return 0;
}

/* Stream and 2D box-downscale a "VWP1" RGB565 wallpaper into wp_cache using
 * bounded 64 KiB vibe_pread_file chunks so even large wallpapers use zero extra RAM. */
static int load_theme_vwp1(ThemeApp *st, int theme_idx) {
    if (theme_idx < 0 || theme_idx >= THEME_COUNT) return 0;
    if (st->wp_attempted_theme == theme_idx) return st->wp_loaded;

    st->wp_attempted_theme = theme_idx;
    st->wp_loaded = 0;
    st->wp_src_w = 0;
    st->wp_src_h = 0;
    st->wp_file_bytes = 0;

    if (!wp_cache || !ag_io_scratch) return 0;

    const char *path = THEMES[theme_idx].wallpaper_path;
    long fsize = vibe_file_size(path);
    if (fsize < 16) return 0;

    unsigned char hdr[16];
    long hgot = vibe_pread_file(path, hdr, 16u, 0u);
    if (hgot < 16) return 0;

    int src_w = 0, src_h = 0;
    unsigned data_off = 0;
    if (!parse_vwp1_header(hdr, (unsigned long)fsize, &src_w, &src_h, &data_off)) {
        return 0;
    }

    unsigned row_bytes = (unsigned)src_w * 2u;
    if (row_bytes == 0u || row_bytes > VIBE_IO_MAX) return 0;
    int rows_per_chunk = (int)(VIBE_IO_MAX / row_bytes);
    if (rows_per_chunk < 1) rows_per_chunk = 1;

    int chunk_y0 = -1;
    int chunk_rows = 0;

    for (int dy = 0; dy < PREV_H; ++dy) {
        int sy = (dy * src_h) / PREV_H;
        if (sy >= src_h) sy = src_h - 1;

        if (sy < chunk_y0 || sy >= chunk_y0 + chunk_rows) {
            int need = src_h - sy;
            if (need > rows_per_chunk) need = rows_per_chunk;
            unsigned want = (unsigned)need * row_bytes;
            unsigned off = data_off + (unsigned)sy * row_bytes;
            long got = vibe_pread_file(path, ag_io_scratch, want, off);
            if (got < (long)row_bytes) return 0;
            chunk_y0 = sy;
            chunk_rows = (int)((unsigned)got / row_bytes);
        }

        const unsigned char *r0 = ag_io_scratch + (unsigned)(sy - chunk_y0) * row_bytes;
        const unsigned char *r1 = (src_h > PREV_H && (sy + 1) < (chunk_y0 + chunk_rows))
                                      ? (r0 + row_bytes)
                                      : (const unsigned char *)0;
        unsigned *dst_row = wp_cache + dy * PREV_W;

        for (int dx = 0; dx < PREV_W; ++dx) {
            int sx0 = (dx * src_w) / PREV_W;
            int sx1 = ((dx + 1) * src_w) / PREV_W;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > src_w) sx1 = src_w;
            if (sx1 - sx0 > 6) sx1 = sx0 + 6;

            unsigned rsum = 0, gsum = 0, bsum = 0, cnt = 0;
            for (int sx = sx0; sx < sx1; ++sx) {
                unsigned short p0 = (unsigned short)ag_rd16(r0 + (unsigned)sx * 2u);
                unsigned c0 = rgb565_to_888(p0);
                rsum += (c0 >> 16) & 255u;
                gsum += (c0 >> 8) & 255u;
                bsum += c0 & 255u;
                ++cnt;
                if (r1) {
                    unsigned short p1 = (unsigned short)ag_rd16(r1 + (unsigned)sx * 2u);
                    unsigned c1 = rgb565_to_888(p1);
                    rsum += (c1 >> 16) & 255u;
                    gsum += (c1 >> 8) & 255u;
                    bsum += c1 & 255u;
                    ++cnt;
                }
            }
            dst_row[dx] = ag_rgb((int)(rsum / cnt), (int)(gsum / cnt), (int)(bsum / cnt));
        }
    }

    st->wp_loaded = 1;
    st->wp_src_w = src_w;
    st->wp_src_h = src_h;
    st->wp_file_bytes = (unsigned)fsize;
    return 1;
}

/* =========================================================================
 * 6-Style Procedural System Font Renderer
 * ========================================================================= */

static int sys_glyph_bit(char ch, int col, int row) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126 || col < 0 || col >= 5 || row < 0 || row >= 7) return 0;
    return (ag_font5x7[c - 32][col] >> row) & 1;
}

static int sys_char_advance(char ch, int font_id, int scale) {
    if (font_id == FONT_TECH) return 7 * scale;
    if (font_id == FONT_RETRO) return 6 * scale;
    if (font_id == FONT_MONO) return 6 * scale;
    if (font_id == FONT_SANS || font_id == FONT_ROUNDED) {
        if (ch == 'i' || ch == 'l' || ch == '!' || ch == '.' ||
            ch == ',' || ch == ':' || ch == ';' || ch == '|') {
            return 4 * scale;
        }
        if (ch == ' ') return 4 * scale;
    }
    return 6 * scale;
}

static void draw_sys_char_clipped(int x, int y, int clip_x1, char ch,
                                  unsigned rgb, int font_id, int scale) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126 || scale < 1) return;

    unsigned shadow = ag_blend(rgb, 0x000000u, 175);

    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 7; ++j) {
            int on = sys_glyph_bit(ch, i, j);

            /* Vibe Mono: crisp programmer slashed zero & hooked 1 */
            if (font_id == FONT_MONO) {
                if (ch == '0' && i == 2 && j == 3) on = 1;
                if (ch == '1' && j == 6 && (i == 1 || i == 3)) on = 1;
            }

            if (!on) continue;

            int px = x + i * scale;
            int py = y + j * scale;
            if (px >= clip_x1) continue;

            if (font_id == FONT_RETRO) {
                /* Bold 8-bit VGA: subtle drop-shadow + thickened double-strike */
                if (px + scale <= clip_x1) {
                    ag_rect_a(px, py + scale, scale, scale, shadow, 120);
                }
                ag_rect(px, py, ag_min(scale, clip_x1 - px), scale, rgb);
                if (px + 1 < clip_x1) {
                    int bw = ag_min(scale, clip_x1 - (px + 1));
                    if (bw > 0) ag_rect_a(px + 1, py, bw, scale, rgb, 185);
                }
            } else if (font_id == FONT_SERIF) {
                /* Editorial Serif: crisp stems + horizontal serif feet */
                ag_rect(px, py, ag_min(scale, clip_x1 - px), scale, rgb);
                if (j == 0 && sys_glyph_bit(ch, i, 1)) {
                    if (i > 0 && !sys_glyph_bit(ch, i - 1, 0)) {
                        ag_rect_a(px - scale, py, scale, scale, rgb, 165);
                    }
                    if (i < 4 && !sys_glyph_bit(ch, i + 1, 0) && px + scale < clip_x1) {
                        ag_rect_a(px + scale, py, ag_min(scale, clip_x1 - (px + scale)),
                                  scale, rgb, 165);
                    }
                }
                if (j == 6 && sys_glyph_bit(ch, i, 5)) {
                    if (i > 0 && !sys_glyph_bit(ch, i - 1, 6)) {
                        ag_rect_a(px - scale, py, scale, scale, rgb, 185);
                    }
                    if (i < 4 && !sys_glyph_bit(ch, i + 1, 6) && px + scale < clip_x1) {
                        ag_rect_a(px + scale, py, ag_min(scale, clip_x1 - (px + scale)),
                                  scale, rgb, 185);
                    }
                }
            } else if (font_id == FONT_TECH) {
                /* Cyber-HUD Tech: wide angular letterforms + top/bottom bar flares */
                ag_rect(px, py, ag_min(scale, clip_x1 - px), scale, rgb);
                if ((j == 0 || j == 6) && px + scale < clip_x1) {
                    int ew = ag_min(scale, clip_x1 - (px + scale));
                    if (ew > 0) ag_rect_a(px + scale, py, ew, scale, rgb, 130);
                }
            } else if (font_id == FONT_ROUNDED) {
                /* Soft Rounded: softened stroke ends + inner L-corner rounding */
                int up = sys_glyph_bit(ch, i, j - 1);
                int dn = sys_glyph_bit(ch, i, j + 1);
                int lf = sys_glyph_bit(ch, i - 1, j);
                int rt = sys_glyph_bit(ch, i + 1, j);
                int deg = up + dn + lf + rt;
                int a = (deg <= 1) ? 190 : 255;
                ag_rect_a(px, py, ag_min(scale, clip_x1 - px), scale, rgb, a);
                if (up && rt && !sys_glyph_bit(ch, i + 1, j - 1) && px + scale < clip_x1) {
                    ag_rect_a(px + scale, py - scale, ag_min(scale, clip_x1 - (px + scale)),
                              scale, rgb, 75);
                }
                if (dn && lf && !sys_glyph_bit(ch, i - 1, j + 1) && px - scale >= 0) {
                    ag_rect_a(px - scale, py + scale, scale, scale, rgb, 75);
                }
            } else {
                ag_rect(px, py, ag_min(scale, clip_x1 - px), scale, rgb);
            }
        }
    }
}

static void draw_sys_text_clip(int x, int y, int max_w, const char *s,
                               unsigned rgb, int font_id, int scale) {
    if (!s || max_w <= 0 || scale < 1) return;
    int clip_x1 = x + max_w;
    int cx = x;
    while (*s && cx < clip_x1) {
        draw_sys_char_clipped(cx, y, clip_x1, *s, rgb, font_id, scale);
        cx += sys_char_advance(*s, font_id, scale);
        ++s;
    }
}

/* =========================================================================
 * Live Miniature Desktop Preview Renderer (288x180)
 * ========================================================================= */

static void draw_scenic_gradient_bg(int px, int py, int pw, int ph,
                                    const VibeTheme *t, int with_aurora) {
    unsigned mid = ag_blend(t->wall_top, t->wall_bottom, 128);
    for (int y = 0; y < ph; ++y) {
        unsigned base;
        int half = ph / 2;
        if (y < half) {
            int a = (y * 255) / ag_max(half, 1);
            base = ag_blend(t->wall_top, mid, a);
        } else {
            int a = ((y - half) * 255) / ag_max(ph - half, 1);
            base = ag_blend(mid, t->wall_bottom, a);
        }
        unsigned *row = ag_fb + (py + y) * AG_W + px;
        for (int x = 0; x < pw; ++x) {
            unsigned c = base;
            if (with_aurora) {
                int wave = ag_sin256((x * 2) + (y / 2));
                int band = y - (ph / 3) - (wave >> 4);
                int dist = ag_abs(band);
                if (dist < 28) {
                    int ga = ((28 - dist) * 58) / 28;
                    unsigned glow = (x < pw / 2) ? t->wall_grid : t->accent;
                    c = ag_blend(c, glow, ga);
                }
            } else {
                int dx = x - (pw * 3) / 4;
                int dy = y - ph / 4;
                int d2 = dx * dx + dy * dy;
                if (d2 < 8100) {
                    int ga = ((8100 - d2) * 52) / 8100;
                    c = ag_blend(c, t->wall_grid, ga);
                }
            }
            row[x] = c;
        }
    }
}

static void draw_grid_bg(int px, int py, int pw, int ph, const VibeTheme *t) {
    draw_scenic_gradient_bg(px, py, pw, ph, t, 0);
    for (int y = 0; y < ph; y += 12) {
        int major = (y % 36) == 0;
        ag_rect_a(px, py + y, pw, 1, t->wall_grid, major ? 92 : 42);
    }
    for (int x = 0; x < pw; x += 12) {
        int major = (x % 36) == 0;
        ag_rect_a(px + x, py, 1, ph, t->wall_grid, major ? 92 : 42);
    }
    for (int y = 0; y < ph; y += 36) {
        for (int x = 0; x < pw; x += 36) {
            ag_rect_a(px + x - 1, py + y - 1, 3, 3, t->accent, 150);
        }
    }
}

/* Procedural VibeOS Glass Folds ribbon background tinted by active theme */
static void draw_folds_bg(int px, int py, int pw, int ph, const VibeTheme *t) {
    unsigned stops[6];
    stops[0] = t->wall_top;
    stops[1] = ag_blend(t->wall_top, t->accent, 115);
    stops[2] = t->accent;
    stops[3] = ag_blend(t->wall_top, t->wall_bottom, 130);
    stops[4] = t->wall_grid;
    stops[5] = t->wall_bottom;

    for (int y = 0; y < ph; ++y) {
        int phase = (y * 260) / ph;
        int k0 = (pw * 12) / 100 + ((ag_sin256(phase + 20) * 26) >> 8);
        int k1 = (pw * 30) / 100 + ((ag_sin256(phase + 75) * 34) >> 8);
        int k2 = (pw * 50) / 100 + ((ag_sin256(phase + 135) * 30) >> 8);
        int k3 = (pw * 72) / 100 + ((ag_sin256(phase + 200) * 32) >> 8);
        int k4 = (pw * 90) / 100 + ((ag_sin256(phase + 260) * 22) >> 8);
        int knots[7] = { -16, k0, k1, k2, k3, k4, pw + 16 };
        unsigned *row = ag_fb + (py + y) * AG_W + px;

        int seg = 0;
        for (int x = 0; x < pw; ++x) {
            while (seg < 5 && x >= knots[seg + 1]) ++seg;
            int x0 = knots[seg], x1 = knots[seg + 1];
            int span = x1 - x0;
            if (span < 1) span = 1;
            int frac = ag_clamp(((x - x0) * 255) / span, 0, 255);
            unsigned c = ag_blend(stops[seg], stops[seg + 1], frac);
            int edge = ag_min(x - x0, x1 - x);
            if (edge >= 0 && edge < 3) {
                c = ag_blend(c, 0xffffffu, (3 - edge) * 36);
            }
            c = ag_blend(c, t->wall_bottom, (y * 56) / ph);
            row[x] = c;
        }
    }
}

static void draw_preview_background(int px, int py, int pw, int ph,
                                    const ThemeApp *st, const VibeTheme *t) {
    if (st->bg_mode == BG_IMAGE && st->wp_loaded && wp_cache &&
        pw == PREV_W && ph == PREV_H) {
        for (int y = 0; y < ph; ++y) {
            const unsigned *src = wp_cache + y * PREV_W;
            unsigned *dst = ag_fb + (py + y) * AG_W + px;
            for (int x = 0; x < pw; ++x) dst[x] = src[x];
        }
        return;
    }

    switch (st->bg_mode) {
    case BG_IMAGE:
        /* Graceful scenic gradient fallback when /share/wallpapers/<slug>.vwp is absent */
        draw_scenic_gradient_bg(px, py, pw, ph, t, 1);
        break;
    case BG_GRADIENT:
        draw_scenic_gradient_bg(px, py, pw, ph, t, 0);
        break;
    case BG_SOLID: {
        unsigned base = ag_blend(t->wall_top, t->wall_bottom, 96);
        ag_grad_v(px, py, pw, ph, base, ag_blend(base, t->wall_bottom, 32));
        break;
    }
    case BG_GRID:
        draw_grid_bg(px, py, pw, ph, t);
        break;
    case BG_FOLDS:
    default:
        draw_folds_bg(px, py, pw, ph, t);
        break;
    }
}

/* Composite the complete live miniature VibeOS desktop inside (px, py, pw, ph).
 * Returns 1 if an interactive preview control was clicked. */
static int draw_mini_desktop(int px, int py, int pw, int ph,
                             ThemeApp *st, const VibeTheme *t, int font_id,
                             int clicked, int mx, int my, int interactive) {
    int changed = 0;

    /* 1. Wallpaper / Background Layer */
    draw_preview_background(px, py, pw, ph, st, t);

    unsigned acc_fg = contrast_text(t->accent);

    /* 2. Miniature VibeOS Top Bar (h = 14) */
    ag_rect_a(px, py, pw, 14, t->bar_bg, 224);
    ag_rect_a(px, py + 13, pw, 1, t->border_inactive, 180);
    ag_rect(px + 4, py + 3, 7, 7, t->accent);
    ag_rect(px + 6, py + 5, 3, 3, acc_fg);
    draw_sys_text_clip(px + 14, py + 3, 48, "VibeOS", t->bar_fg, font_id, 1);
    ag_text_clip(px + 70, py + 3, 92, t->name, ag_blend(t->bar_fg, t->accent, 75));
    ag_text(px + pw - 38, py + 3, "12:45", t->bar_fg);
    ag_rect(px + pw - 46, py + 5, 4, 4, t->accent);
    ag_rect(px + pw - 53, py + 5, 4, 4, AG_OK);

    /* 3. Desktop Shortcut Tiles (left strip) */
    const unsigned icon_cols[3] = { t->term_bg, t->accent, t->editor_bg };
    const char *icon_lbls[3] = { "Term", "File", "Edit" };
    for (int i = 0; i < 3; ++i) {
        int ix = px + 5;
        int iy = py + 20 + i * 32;
        ag_rect_a(ix + 1, iy + 1, 18, 18, 0x000000u, 80);
        ag_rect_a(ix, iy, 18, 18, icon_cols[i], 236);
        ag_frame(ix, iy, 18, 18, ag_blend(t->border_active, 0xffffffu, 60));
        if (i == 0) {
            ag_text(ix + 3, iy + 5, ">_", t->term_prompt);
        } else if (i == 1) {
            ag_rect(ix + 3, iy + 4, 6, 3, acc_fg);
            ag_rect(ix + 3, iy + 7, 12, 7, acc_fg);
        } else {
            ag_rect(ix + 4, iy + 4, 10, 1, t->editor_fg);
            ag_rect(ix + 4, iy + 7, 8, 1, t->accent);
            ag_rect(ix + 4, iy + 10, 10, 1, t->editor_fg);
            ag_rect(ix + 4, iy + 13, 6, 1, t->muted);
        }
        ag_text(ix - 1, iy + 20, icon_lbls[i], 0x050810u);
        ag_text(ix - 2, iy + 19, icon_lbls[i], 0xf8fafcu);
    }

    /* 4. Translucent Window #1: VibeUI Widgets & Editor Snippet */
    int wx = px + 28, wy = py + 18, ww = 128, wh = 122;
    ag_rect_a(wx + 2, wy + 3, ww, wh, 0x000000u, 88);
    ag_rect_a(wx, wy + 15, ww, wh - 15, t->surface, 232);
    ag_rect_a(wx, wy, ww, 15, t->title_inactive, 240);
    ag_rect_a(wx + 1, wy + 1, ww - 2, 1, 0xffffffu, 45);
    ag_rect(wx + 1, wy + 14, ww - 2, 1, t->border_inactive);
    ag_frame(wx, wy, ww, wh, t->border_inactive);

    /* Traffic lights + title */
    ag_rect(wx + 5,  wy + 5, 4, 4, 0xef4444u);
    ag_rect(wx + 11, wy + 5, 4, 4, 0xf59e0bu);
    ag_rect(wx + 17, wy + 5, 4, 4, 0x22c55eu);
    draw_sys_text_clip(wx + 26, wy + 4, 96, "VibeUI", t->title_fg, font_id, 1);

    /* Inside VibeUI window */
    draw_sys_text_clip(wx + 6, wy + 19, ww - 12, t->name, t->text, font_id, 1);

    /* Mini Buttons */
    int b1x = wx + 6, b1y = wy + 30, b1w = 54, b1h = 14;
    ag_rect(b1x, b1y, b1w, b1h, t->accent);
    ag_rect_a(b1x + 1, b1y + 1, b1w - 2, 2, 0xffffffu, 55);
    ag_frame(b1x, b1y, b1w, b1h, ag_blend(t->accent, 0x000000u, 45));
    draw_sys_text_clip(b1x + 11, b1y + 4, b1w - 14, "Apply", acc_fg, font_id, 1);

    int b2x = wx + 64, b2y = wy + 30, b2w = 58, b2h = 14;
    ag_panel(b2x, b2y, b2w, b2h, t->surface_alt, t->border_inactive);
    draw_sys_text_clip(b2x + 8, b2y + 4, b2w - 10, "Reset", t->text, font_id, 1);

    /* Interactive Mini Slider */
    int slx = wx + 28, sly = wy + 50, slw = 94, slh = 10;
    if (interactive && clicked && ag_hit(mx, my, slx, sly - 2, slw, slh + 4)) {
        int nv = ((mx - slx) * 100) / ag_max(slw - 1, 1);
        st->preview_slider = ag_clamp(nv, 10, 100);
        changed = 1;
    }
    ag_text(wx + 6, wy + 51, "UI", t->muted);
    ag_panel(slx, sly + 2, slw, 6, t->surface_alt, t->border_inactive);
    int sfill = ((slw - 2) * st->preview_slider) / 100;
    if (sfill > 0) ag_rect(slx + 1, sly + 3, sfill, 4, t->accent);
    int thumb_x = ag_clamp(slx + sfill - 2, slx, slx + slw - 5);
    ag_panel(thumb_x, sly, 5, 10, 0xffffffu, t->accent);

    /* Mini Progress Bar + Interactive Toggle */
    int pbx = wx + 6, pby = wy + 66, pbw = 78;
    ag_panel(pbx, pby + 1, pbw, 8, t->surface_alt, t->border_inactive);
    int pfill = ((pbw - 2) * st->preview_slider) / 100;
    if (pfill > 0) ag_grad_h(pbx + 1, pby + 2, pfill, 6, t->accent, t->border_active);

    int tgx = wx + 90, tgy = wy + 66, tgw = 32, tgh = 11;
    if (interactive && clicked && ag_hit(mx, my, tgx, tgy, tgw, tgh)) {
        st->preview_toggle ^= 1;
        changed = 1;
    }
    unsigned tg_bg = st->preview_toggle ? t->accent : t->surface_alt;
    ag_panel(tgx, tgy, tgw, tgh, tg_bg,
             st->preview_toggle ? t->accent : t->border_inactive);
    if (st->preview_toggle) {
        ag_rect(tgx + tgw - 9, tgy + 2, 7, 7, acc_fg);
        ag_text(tgx + 4, tgy + 2, "ON", acc_fg);
    } else {
        ag_rect(tgx + 2, tgy + 2, 7, 7, t->muted);
        ag_text(tgx + 12, tgy + 2, "OF", t->muted);
    }

    /* Mini Editor Preview Box */
    int edx = wx + 6, edy = wy + 83, edw = 116, edh = 32;
    ag_panel(edx, edy, edw, edh, t->editor_bg, t->border_inactive);
    ag_rect(edx + 1, edy + 1, 13, edh - 2, t->surface_alt);
    ag_text(edx + 4, edy + 5, "1", t->muted);
    ag_text(edx + 4, edy + 18, "2", t->muted);
    ag_text(edx + 18, edy + 5, "let", t->accent);
    ag_text_clip(edx + 40, edy + 5, 78, "os=\"Vibe\"", t->editor_fg);
    ag_text(edx + 18, edy + 18, "fn", t->accent);
    ag_text_clip(edx + 34, edy + 18, 84, "draw_ui()", t->editor_fg);

    /* 5. Translucent Window #2: Focused Terminal Preview */
    int tx = px + 150, ty = py + 52, tw = 134, th = 104;
    ag_rect_a(tx + 2, ty + 3, tw, th, 0x000000u, 108);
    ag_rect_a(tx, ty + 15, tw, th - 15, t->term_bg, 240);
    ag_rect_a(tx, ty, tw, 15, t->title_active, 244);
    ag_rect(tx + 1, ty + 1, tw - 2, 2, t->accent);
    ag_rect(tx + 1, ty + 14, tw - 2, 1, t->border_active);
    ag_frame(tx, ty, tw, th, t->border_active);

    ag_rect(tx + 5,  ty + 5, 4, 4, 0xef4444u);
    ag_rect(tx + 11, ty + 5, 4, 4, 0xf59e0bu);
    ag_rect(tx + 17, ty + 5, 4, 4, 0x22c55eu);
    draw_sys_text_clip(tx + 26, ty + 4, 102, "Terminal", t->title_fg, font_id, 1);

    /* Terminal Lines */
    int ly = ty + 20;
    ag_text(tx + 5, ly, "$", t->term_prompt);
    ag_text_clip(tx + 14, ly, 60, "theme set", t->term_fg);
    ag_text_clip(tx + 72, ly, 58, t->slug, t->term_prompt);

    ly += 14;
    ag_text(tx + 5, ly, "Theme:", t->muted);
    draw_sys_text_clip(tx + 44, ly, 86, t->name, t->term_fg, font_id, 1);

    ly += 14;
    ag_text(tx + 5, ly, "Font:", t->muted);
    draw_sys_text_clip(tx + 38, ly, 92, SYS_FONTS[font_id].name, t->term_fg, font_id, 1);

    ly += 14;
    ag_text(tx + 5, ly, "BG:", t->muted);
    ag_text_clip(tx + 26, ly, 102, BG_MODE_NAMES[st->bg_mode], t->term_prompt);

    ly += 15;
    ag_text(tx + 5, ly, "$", t->term_prompt);
    ag_rect(tx + 15, ly, 6, 8, t->accent);

    /* 6. Miniature VibeOS Bottom Glass Taskbar (h = 16) */
    int tby = py + ph - 16;
    ag_rect_a(px, tby, pw, 16, t->bar_bg, 224);
    ag_rect_a(px, tby, pw, 1, t->border_inactive, 180);

    /* Start pill */
    ag_rect(px + 4, tby + 3, 34, 10, t->accent);
    ag_text(px + 9, tby + 4, "Apps", acc_fg);

    /* Taskbar window pills */
    ag_panel(px + 42, tby + 3, 46, 10, t->title_inactive, t->border_inactive);
    ag_text(px + 47, tby + 4, "VibeUI", t->title_fg);

    ag_panel(px + 92, tby + 3, 56, 10, t->title_active, t->border_active);
    ag_text(px + 97, tby + 4, "Terminal", t->title_fg);

    ag_text(px + pw - 42, tby + 4, "VibeOS", ag_blend(t->bar_fg, t->bar_bg, 90));

    /* Clicking unobstructed wallpaper area cycles Background Mode */
    if (interactive && clicked && !changed &&
        ag_hit(mx, my, px, py + 14, pw, ph - 30) &&
        !ag_hit(mx, my, wx, wy, ww, wh) &&
        !ag_hit(mx, my, tx, ty, tw, th)) {
        st->bg_mode = (st->bg_mode + 1) % BG_MODE_COUNT;
        int pos = 0;
        sb_str(st->status, &pos, (int)sizeof(st->status), "Background mode: ");
        sb_str(st->status, &pos, (int)sizeof(st->status), BG_MODE_NAMES[st->bg_mode]);
        changed = 1;
    }

    return changed;
}

/* =========================================================================
 * Theme Selection, /etc/theme.cfg Reader & BMP Preview Export
 * ========================================================================= */

static int find_theme_by_slug(const char *arg) {
    for (int i = 0; i < THEME_COUNT; ++i) {
        if (vu_stricmp(THEMES[i].slug, arg) == 0 ||
            vu_stricmp(THEMES[i].name, arg) == 0) {
            return i;
        }
    }
    return -1;
}

static int find_font_by_slug(const char *arg) {
    for (int i = 0; i < FONT_COUNT; ++i) {
        if (vu_stricmp(SYS_FONTS[i].slug, arg) == 0 ||
            vu_stricmp(SYS_FONTS[i].name, arg) == 0) {
            return i;
        }
    }
    return -1;
}

static int find_bg_mode_by_slug(const char *arg) {
    for (int i = 0; i < BG_MODE_COUNT; ++i) {
        if (vu_stricmp(BG_MODE_SLUGS[i], arg) == 0 ||
            vu_stricmp(BG_MODE_NAMES[i], arg) == 0) {
            return i;
        }
    }
    return -1;
}

static void select_theme(ThemeApp *st, int idx, int sync_font) {
    if (idx < 0) idx = THEME_COUNT - 1;
    if (idx >= THEME_COUNT) idx = 0;
    st->sel_theme = idx;
    if (sync_font) {
        st->sel_font = THEMES[idx].default_font;
    }
    if (st->sel_theme < st->scroll_top) {
        st->scroll_top = st->sel_theme;
    }
    if (st->sel_theme >= st->scroll_top + LIST_VISIBLE_ROWS) {
        st->scroll_top = st->sel_theme - LIST_VISIBLE_ROWS + 1;
    }
    int max_scroll = THEME_COUNT - LIST_VISIBLE_ROWS;
    if (st->scroll_top < 0) st->scroll_top = 0;
    if (st->scroll_top > max_scroll) st->scroll_top = max_scroll;

    load_theme_vwp1(st, idx);

    int pos = 0;
    sb_str(st->status, &pos, (int)sizeof(st->status), THEMES[idx].name);
    sb_str(st->status, &pos, (int)sizeof(st->status), " (");
    sb_str(st->status, &pos, (int)sizeof(st->status), THEMES[idx].slug);
    sb_str(st->status, &pos, (int)sizeof(st->status), ") - ");
    if (st->wp_loaded) {
        sb_str(st->status, &pos, (int)sizeof(st->status), "VWP1 ");
        sb_int(st->status, &pos, (int)sizeof(st->status), st->wp_src_w);
        sb_ch(st->status, &pos, (int)sizeof(st->status), 'x');
        sb_int(st->status, &pos, (int)sizeof(st->status), st->wp_src_h);
    } else {
        sb_str(st->status, &pos, (int)sizeof(st->status), "gradient fallback");
    }
}

/* Optionally sync initial selection with live /etc/theme.cfg if present */
static void load_active_theme_cfg(int *theme_out, int *font_out, int *bg_out) {
    char raw[256];
    long n = vibe_read_file("/etc/theme.cfg", raw, (unsigned)sizeof(raw) - 1u);
    if (n <= 0) return;
    raw[n] = 0;

    long pos = 0;
    while (pos < n) {
        char line[96];
        int len = 0;
        while (pos < n && raw[pos] != '\n') {
            if (raw[pos] != '\r' && len < (int)sizeof(line) - 1) {
                line[len++] = raw[pos];
            }
            ++pos;
        }
        if (pos < n && raw[pos] == '\n') ++pos;
        line[len] = 0;

        char *eq = line;
        while (*eq && *eq != '=') ++eq;
        if (*eq != '=') continue;
        *eq = 0;
        char *key = line;
        char *val = eq + 1;
        while (*key == ' ' || *key == '\t') ++key;
        while (*val == ' ' || *val == '\t') ++val;
        if (!*key || !*val) continue;

        if (vu_stricmp(key, "theme") == 0) {
            int id = find_theme_by_slug(val);
            if (id >= 0) *theme_out = id;
        } else if (vu_stricmp(key, "font") == 0) {
            int fid = find_font_by_slug(val);
            if (fid >= 0) *font_out = fid;
        } else if (vu_stricmp(key, "bg") == 0 || vu_stricmp(key, "mode") == 0) {
            int m = find_bg_mode_by_slug(val);
            if (m >= 0) *bg_out = m;
        }
    }
}

static void save_preview_bmp_interactive(ThemeApp *st) {
    char path[64];
    long rc = -VIBE_EEXIST;

    for (int attempt = 0; attempt < 32; ++attempt) {
        int pos = 0;
        if (st->save_seq == 0 && attempt == 0) {
            sb_str(path, &pos, (int)sizeof(path), "/home/user/theme-preview.bmp");
        } else {
            int num = st->save_seq + attempt + 1;
            sb_str(path, &pos, (int)sizeof(path), "/home/user/theme-preview-");
            sb_int(path, &pos, (int)sizeof(path), num);
            sb_str(path, &pos, (int)sizeof(path), ".bmp");
        }
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) break;
    }

    int pos = 0;
    if (rc > 0) {
        st->save_seq++;
        sb_str(st->status, &pos, (int)sizeof(st->status), "Saved ");
        sb_str(st->status, &pos, (int)sizeof(st->status), path);
        sb_str(st->status, &pos, (int)sizeof(st->status), " (");
        sb_int(st->status, &pos, (int)sizeof(st->status), rc);
        sb_str(st->status, &pos, (int)sizeof(st->status), " B)");
    } else {
        sb_str(st->status, &pos, (int)sizeof(st->status), "BMP save failed (err ");
        sb_int(st->status, &pos, (int)sizeof(st->status), rc < 0 ? -rc : rc);
        sb_str(st->status, &pos, (int)sizeof(st->status), ")");
    }
}

/* =========================================================================
 * Complete Studio Frame Renderer & Immediate-Mode Hit Testing
 * ========================================================================= */

static int render_studio(ThemeApp *st, int clicked, int mx, int my, int *quit) {
    int dirty = 0;
    const VibeTheme *t = &THEMES[st->sel_theme];
    const SysFont *f = &SYS_FONTS[st->sel_font];

    if (st->wp_attempted_theme != st->sel_theme) {
        load_theme_vwp1(st, st->sel_theme);
    }

    ag_clear(AG_BG);

    /* ---- Top Studio Bar (0..23) ---- */
    char top_badge[32];
    {
        int p = 0;
        if (st->bg_mode == BG_IMAGE && st->wp_loaded) {
            sb_str(top_badge, &p, (int)sizeof(top_badge), "VWP1 ");
            sb_int(top_badge, &p, (int)sizeof(top_badge), st->wp_src_w);
            sb_ch(top_badge, &p, (int)sizeof(top_badge), 'x');
            sb_int(top_badge, &p, (int)sizeof(top_badge), st->wp_src_h);
        } else {
            sb_str(top_badge, &p, (int)sizeof(top_badge), "10 THEMES | 6 FONTS");
        }
    }
    ag_topbar("VibeThemes", "Wallpaper & System Font Studio", top_badge);
    ag_rect(6, 5, 4, 14, t->accent);

    /* =====================================================================
     * LEFT PANEL: Scrollable/Clickable 10-Theme List with Accent & Surface Chips
     * ===================================================================== */
    ag_panel(LEFT_X, LEFT_Y, LEFT_W, LEFT_H, AG_PANEL, AG_BORDER);
    ag_rect(LEFT_X + 1, LEFT_Y + 1, LEFT_W - 2, 17, AG_PANEL2);
    ag_rect(LEFT_X + 1, LEFT_Y + 18, LEFT_W - 2, 1, AG_BORDER);
    ag_text(LEFT_X + 7, LEFT_Y + 6, "THEMES", AG_TEXT);
    {
        char cnt[16];
        int p = 0;
        sb_int(cnt, &p, (int)sizeof(cnt), st->sel_theme + 1);
        sb_str(cnt, &p, (int)sizeof(cnt), "/10");
        ag_text(LEFT_X + LEFT_W - ag_slen(cnt) * 6 - 7, LEFT_Y + 6, cnt, t->accent);
    }

    int list_x = LEFT_X + 4;
    int list_y = LEFT_Y + 21;
    int list_w = LEFT_W - 16;
    int row_h = 30;
    int row_stride = 32;

    for (int i = 0; i < LIST_VISIBLE_ROWS; ++i) {
        int idx = st->scroll_top + i;
        if (idx >= THEME_COUNT) break;
        const VibeTheme *item = &THEMES[idx];
        int ry = list_y + i * row_stride;
        int selected = (idx == st->sel_theme);

        unsigned rbg = selected ? ag_blend(AG_PANEL2, item->accent, 52) : AG_WELL;
        unsigned rbd = selected ? item->accent : AG_BORDER;
        ag_panel(list_x, ry, list_w, row_h, rbg, rbd);

        if (selected) {
            ag_rect(list_x + 1, ry + 1, 3, row_h - 2, item->accent);
        }

        /* Colored Accent chip + Surface chip */
        ag_rect(list_x + 6, ry + 5, 10, 20, item->accent);
        ag_frame(list_x + 6, ry + 5, 10, 20, selected ? 0xffffffu : AG_BORDER2);

        ag_rect(list_x + 18, ry + 5, 10, 20, item->surface);
        ag_frame(list_x + 18, ry + 5, 10, 20, item->border_inactive);

        /* Theme Name & slug + Dark/Light tag */
        ag_text_clip(list_x + 32, ry + 5, list_w - 36, item->name,
                     selected ? 0xffffffu : AG_TEXT);
        ag_text_clip(list_x + 32, ry + 17, list_w - 64, item->slug,
                     selected ? AG_TEXT : AG_MUTED);
        ag_text(list_x + list_w - 30, ry + 17,
                item->is_dark ? "DARK" : "LGHT",
                item->is_dark ? AG_MUTED : AG_WARN);

        if (clicked && ag_hit(mx, my, list_x, ry, list_w, row_h)) {
            select_theme(st, idx, 1);
            dirty = 1;
        }
    }

    /* Clickable vertical scrollbar track */
    int sb_x = LEFT_X + LEFT_W - 10;
    int sb_y = list_y;
    int sb_w = 6;
    int sb_h = LIST_VISIBLE_ROWS * row_stride - 2;
    ag_panel(sb_x, sb_y, sb_w, sb_h, AG_WELL, AG_BORDER);
    {
        int thumb_h = (sb_h * LIST_VISIBLE_ROWS) / THEME_COUNT;
        int max_scroll = THEME_COUNT - LIST_VISIBLE_ROWS;
        int travel = sb_h - thumb_h - 2;
        int thumb_y = sb_y + 1 + (max_scroll > 0 ? (travel * st->scroll_top) / max_scroll : 0);
        ag_rect(sb_x + 1, thumb_y, sb_w - 2, thumb_h, t->accent);
        if (clicked && ag_hit(mx, my, sb_x - 2, sb_y, sb_w + 4, sb_h)) {
            int rel = my - sb_y;
            int ns = (rel * (max_scroll + 1)) / ag_max(sb_h, 1);
            st->scroll_top = ag_clamp(ns, 0, max_scroll);
            dirty = 1;
        }
    }

    /* Footer scroll/navigation buttons */
    int nav_y = LEFT_Y + LEFT_H - 27;
    if (ag_button(LEFT_X + 4, nav_y, 70, 22, "^ Prev", 0, t->accent, clicked, mx, my)) {
        select_theme(st, st->sel_theme - 1, 1);
        dirty = 1;
    }
    if (ag_button(LEFT_X + 78, nav_y, 70, 22, "v Next", 0, t->accent, clicked, mx, my)) {
        select_theme(st, st->sel_theme + 1, 1);
        dirty = 1;
    }

    /* =====================================================================
     * CENTER TOP CARD: Live Miniature Desktop Preview (288x180)
     * ===================================================================== */
    ag_panel(CTR_X, PREV_CARD_Y, CTR_W, PREV_CARD_H, AG_PANEL, AG_BORDER);
    ag_rect(CTR_X + 1, PREV_CARD_Y + 1, CTR_W - 2, 16, AG_PANEL2);
    ag_rect(CTR_X + 1, PREV_CARD_Y + 17, CTR_W - 2, 1, AG_BORDER);
    ag_text(CTR_X + 7, PREV_CARD_Y + 5, "LIVE DESKTOP PREVIEW", AG_TEXT);

    {
        char mode_tag[24];
        int p = 0;
        sb_str(mode_tag, &p, (int)sizeof(mode_tag), "BG: ");
        sb_str(mode_tag, &p, (int)sizeof(mode_tag), BG_MODE_NAMES[st->bg_mode]);
        int mw = ag_slen(mode_tag) * 6;
        ag_text(CTR_X + CTR_W - mw - 8, PREV_CARD_Y + 5, mode_tag, t->accent);
    }

    ag_frame(PREV_X - 1, PREV_Y - 1, PREV_W + 2, PREV_H + 2, t->border_active);
    if (draw_mini_desktop(PREV_X, PREV_Y, PREV_W, PREV_H, st, t, st->sel_font,
                          clicked, mx, my, 1)) {
        dirty = 1;
    }

    /* Preview Footer: exact /share/wallpapers/<slug>.vwp path + load status */
    int pfy = PREV_Y + PREV_H + 6;
    ag_text_clip(CTR_X + 7, pfy, 198, t->wallpaper_path, AG_MUTED);
    {
        const char *tag;
        unsigned tag_col;
        if (st->bg_mode == BG_IMAGE) {
            if (st->wp_loaded) {
                tag = "VWP1 LOADED";
                tag_col = AG_OK;
            } else {
                tag = "GRAD FALLBACK";
                tag_col = AG_WARN;
            }
        } else {
            tag = BG_MODE_NAMES[st->bg_mode];
            tag_col = t->accent;
        }
        int tw = ag_slen(tag) * 6;
        ag_text(CTR_X + CTR_W - tw - 8, pfy, tag, tag_col);
    }

    /* =====================================================================
     * CENTER BOTTOM CARD: System Fonts Gallery (All 6 System Fonts)
     * ===================================================================== */
    ag_panel(CTR_X, FONT_CARD_Y, CTR_W, FONT_CARD_H, AG_PANEL, AG_BORDER);
    ag_text(CTR_X + 7, FONT_CARD_Y + 5, "SYSTEM FONTS (6)", AG_TEXT);
    {
        int sw = ag_slen(f->style_tag) * 6;
        ag_text(CTR_X + CTR_W - sw - 8, FONT_CARD_Y + 5, f->style_tag, t->accent);
    }

    /* 6 Clickable Font Pills (3 columns x 2 rows) */
    for (int i = 0; i < FONT_COUNT; ++i) {
        int col = i % 3;
        int row = i / 3;
        int bx = CTR_X + 6 + col * 96;
        int by = FONT_CARD_Y + 16 + row * 18;
        int bw = 92;
        int bh = 16;
        int active = (i == st->sel_font);
        int is_def = (i == t->default_font);

        char lbl[24];
        int p = 0;
        if (is_def) sb_str(lbl, &p, (int)sizeof(lbl), "* ");
        sb_str(lbl, &p, (int)sizeof(lbl), SYS_FONTS[i].name);

        if (ag_button(bx, by, bw, bh, lbl, active, t->accent, clicked, mx, my)) {
            st->sel_font = i;
            int sp = 0;
            sb_str(st->status, &sp, (int)sizeof(st->status), "Font: ");
            sb_str(st->status, &sp, (int)sizeof(st->status), SYS_FONTS[i].name);
            sb_str(st->status, &sp, (int)sizeof(st->status), " (");
            sb_str(st->status, &sp, (int)sizeof(st->status), SYS_FONTS[i].style_tag);
            sb_str(st->status, &sp, (int)sizeof(st->status), ")");
            dirty = 1;
        }
    }

    /* Live 2x Procedural Font Specimen Box in Active Theme Colors */
    int spx = CTR_X + 6;
    int spy = FONT_CARD_Y + 54;
    int spw = CTR_W - 12;
    int sph = 23;
    ag_panel(spx, spy, spw, sph, t->surface, t->border_inactive);
    draw_sys_text_clip(spx + 7, spy + 5, spw - 14, f->sample, t->text, st->sel_font, 2);

    /* =====================================================================
     * RIGHT PANEL: Theme Inspector (Palette Swatches, Default Font, BG Mode, CTA)
     * ===================================================================== */
    ag_panel(RIGHT_X, RIGHT_Y, RIGHT_W, RIGHT_H, AG_PANEL, AG_BORDER);
    ag_rect(RIGHT_X + 1, RIGHT_Y + 1, RIGHT_W - 2, 17, AG_PANEL2);
    ag_rect(RIGHT_X + 1, RIGHT_Y + 18, RIGHT_W - 2, 1, AG_BORDER);
    ag_text(RIGHT_X + 7, RIGHT_Y + 6, "INSPECTOR", AG_TEXT);

    /* Dark / Light pill badge */
    {
        const char *kind = t->is_dark ? "DARK" : "LIGHT";
        unsigned kbg = t->is_dark ? 0x1e293bu : 0xe5eef6u;
        unsigned kfg = t->is_dark ? 0xe2e8f0u : 0x10141cu;
        ag_panel(RIGHT_X + RIGHT_W - 42, RIGHT_Y + 3, 36, 13, kbg, AG_BORDER2);
        ag_text(RIGHT_X + RIGHT_W - 39, RIGHT_Y + 6, kind, kfg);
    }

    /* Selected Theme Name + Accent Rule */
    ag_text_clip(RIGHT_X + 6, RIGHT_Y + 23, 120, t->name, 0xffffffu);
    ag_text_clip(RIGHT_X + RIGHT_W - ag_slen(t->slug) * 6 - 6, RIGHT_Y + 23, 60,
                 t->slug, AG_MUTED);
    ag_rect(RIGHT_X + 6, RIGHT_Y + 33, RIGHT_W - 12, 2, t->accent);

    /* Full Theme Palette Swatches (6 roles with exact #RRGGBB hex codes) */
    ag_text(RIGHT_X + 6, RIGHT_Y + 38, "PALETTE SWATCHES", AG_MUTED);
    {
        const char *const roles[6] = {
            "Accent", "Surface", "Text", "Titlebar", "Terminal", "Editor"
        };
        const unsigned cols[6] = {
            t->accent, t->surface, t->text, t->title_active, t->term_bg, t->editor_bg
        };

        for (int i = 0; i < 6; ++i) {
            int sx = RIGHT_X + 5;
            int sy = RIGHT_Y + 49 + i * 18;
            int sw = RIGHT_W - 10;
            int sh = 16;
            int is_sel = (st->sel_swatch == i);

            ag_panel(sx, sy, sw, sh, is_sel ? AG_PANEL2 : AG_WELL,
                     is_sel ? t->accent : AG_BORDER);
            ag_rect(sx + 3, sy + 2, 16, 12, cols[i]);
            ag_frame(sx + 3, sy + 2, 16, 12, AG_BORDER2);
            ag_text(sx + 23, sy + 4, roles[i], AG_TEXT);

            char hex[8];
            format_hex_rgb(hex, cols[i]);
            ag_text(sx + sw - 45, sy + 4, hex, is_sel ? 0xffffffu : AG_MUTED);

            if (clicked && ag_hit(mx, my, sx, sy, sw, sh)) {
                st->sel_swatch = i;
                int p = 0;
                sb_str(st->status, &p, (int)sizeof(st->status), roles[i]);
                sb_str(st->status, &p, (int)sizeof(st->status), " ");
                sb_str(st->status, &p, (int)sizeof(st->status), hex);
                sb_str(st->status, &p, (int)sizeof(st->status), "  RGB(");
                sb_int(st->status, &p, (int)sizeof(st->status), (cols[i] >> 16) & 255u);
                sb_ch(st->status, &p, (int)sizeof(st->status), ',');
                sb_int(st->status, &p, (int)sizeof(st->status), (cols[i] >> 8) & 255u);
                sb_ch(st->status, &p, (int)sizeof(st->status), ',');
                sb_int(st->status, &p, (int)sizeof(st->status), cols[i] & 255u);
                sb_ch(st->status, &p, (int)sizeof(st->status), ')');
                dirty = 1;
            }
        }
    }

    /* Paired Default Font Badge */
    {
        int fx = RIGHT_X + 5;
        int fy = RIGHT_Y + 160;
        int fw = RIGHT_W - 10;
        int fh = 24;
        int matched = (st->sel_font == t->default_font);
        ag_panel(fx, fy, fw, fh, AG_PANEL2, matched ? t->accent : AG_BORDER);
        ag_text(fx + 4, fy + 3, "PAIRED FONT", AG_MUTED);
        ag_text_clip(fx + 4, fy + 13, 108, SYS_FONTS[t->default_font].name, AG_TEXT);
        if (matched) {
            ag_text(fx + fw - 38, fy + 8, "ACTIVE", AG_OK);
        } else {
            ag_panel(fx + fw - 34, fy + 4, 30, 15, t->accent, t->accent);
            ag_text(fx + fw - 28, fy + 8, "Use", contrast_text(t->accent));
            if (clicked && ag_hit(mx, my, fx, fy, fw, fh)) {
                st->sel_font = t->default_font;
                int p = 0;
                sb_str(st->status, &p, (int)sizeof(st->status), "Paired font: ");
                sb_str(st->status, &p, (int)sizeof(st->status),
                       SYS_FONTS[t->default_font].name);
                dirty = 1;
            }
        }
    }

    /* Background Mode Selector (Image, Gradient, Solid, Grid, Folds) */
    {
        int by0 = RIGHT_Y + 189;
        ag_text(RIGHT_X + 6, by0, "BACKGROUND MODE", AG_MUTED);
        const int bx[5] = { RIGHT_X + 5,  RIGHT_X + 56, RIGHT_X + 119,
                            RIGHT_X + 5,  RIGHT_X + 87 };
        const int by[5] = { by0 + 11, by0 + 11, by0 + 11,
                            by0 + 32, by0 + 32 };
        const int bw[5] = { 48, 60, 46, 79, 78 };

        for (int m = 0; m < BG_MODE_COUNT; ++m) {
            if (ag_button(bx[m], by[m], bw[m], 18, BG_MODE_NAMES[m],
                          st->bg_mode == m, t->accent, clicked, mx, my)) {
                st->bg_mode = m;
                if (m == BG_IMAGE) load_theme_vwp1(st, st->sel_theme);
                int p = 0;
                sb_str(st->status, &p, (int)sizeof(st->status), "Background mode: ");
                sb_str(st->status, &p, (int)sizeof(st->status), BG_MODE_NAMES[m]);
                dirty = 1;
            }
        }
    }

    /* Action Button 1: Save BMP Preview ('s') */
    if (ag_button(RIGHT_X + 5, RIGHT_Y + 245, RIGHT_W - 10, 22,
                  "Save Preview BMP [s]", 0, t->accent, clicked, mx, my)) {
        save_preview_bmp_interactive(st);
        dirty = 1;
    }

    /* Action Button 2: Print Apply Command & Exit (Enter) */
    {
        int cx = RIGHT_X + 5;
        int cy = RIGHT_Y + 271;
        int cw = RIGHT_W - 10;
        int ch = 34;
        unsigned cta_fg = contrast_text(t->accent);
        ag_rect(cx, cy, cw, ch, t->accent);
        ag_rect_a(cx + 1, cy + 1, cw - 2, 2, 0xffffffu, 70);
        ag_frame(cx, cy, cw, ch, ag_blend(t->accent, 0xffffffu, 75));

        const char *l1 = "Print Apply Command";
        const char *l2 = "& Exit  [Enter]";
        ag_text(cx + (cw - ag_slen(l1) * 6) / 2, cy + 7, l1, cta_fg);
        ag_text(cx + (cw - ag_slen(l2) * 6) / 2, cy + 19, l2, cta_fg);

        if (clicked && ag_hit(mx, my, cx, cy, cw, ch)) {
            st->print_apply_on_exit = 1;
            *quit = 1;
            dirty = 1;
        }
    }

    /* ---- Bottom Studio Status Bar (342..359) ---- */
    {
        char cmd_hint[40];
        int p = 0;
        sb_str(cmd_hint, &p, (int)sizeof(cmd_hint), "theme set ");
        sb_str(cmd_hint, &p, (int)sizeof(cmd_hint), t->slug);
        ag_statusbar(st->status, cmd_hint);
    }

    return dirty;
}

/* =========================================================================
 * CLI Helpers & Self-Test Suite
 * ========================================================================= */

static void print_usage(void) {
    vibe_print("VibeThemes -- Theme, Nano Banana Wallpaper & System Font Studio\n");
    vibe_print("Usage:\n");
    vibe_print("  vibethemes [slug]       Launch 640x360 visual theme studio\n");
    vibe_print("  vibethemes --list       List all 10 themes and 6 system fonts\n");
    vibe_print("  vibethemes --self-test  Verify metadata & export Glacier+Synthwave BMP\n");
    vibe_print("  vibethemes --help       Show this help text\n\n");
    vibe_print("Interactive controls:\n");
    vibe_print("  j/k or n/p or 1-9,0     Select theme\n");
    vibe_print("  f / F / d               Cycle system font / match paired default\n");
    vibe_print("  b / m / Tab             Cycle background mode (Image/Gradient/Solid/Grid/Folds)\n");
    vibe_print("  s                       Save /home/user/theme-preview.bmp\n");
    vibe_print("  Enter                   Print `theme set <slug>` and exit\n");
    vibe_print("  q / Esc                 Quit cleanly\n");
}

static void print_catalog_list(void) {
    vibe_print("VibeOS Themes (10):\n");
    for (int i = 0; i < THEME_COUNT; ++i) {
        const VibeTheme *t = &THEMES[i];
        char hex[8];
        format_hex_rgb(hex, t->accent);
        vibe_print("  ");
        vibe_print_uint((unsigned long)(i + 1));
        vibe_print(i < 9 ? ".  " : ". ");
        vibe_print(t->name);
        for (int pad = ag_slen(t->name); pad < 14; ++pad) vu_putc(' ');
        vibe_print(t->slug);
        for (int pad = ag_slen(t->slug); pad < 11; ++pad) vu_putc(' ');
        vibe_print(hex);
        vibe_print(t->is_dark ? "  DARK   " : "  LIGHT  ");
        vibe_print(SYS_FONTS[t->default_font].name);
        vibe_print("  ");
        vibe_print(t->wallpaper_path);
        vibe_print("\n");
    }
    vibe_print("\nVibeOS System Fonts (6):\n");
    for (int i = 0; i < FONT_COUNT; ++i) {
        vibe_print("  ");
        vibe_print_uint((unsigned long)(i + 1));
        vibe_print(". ");
        vibe_print(SYS_FONTS[i].name);
        for (int pad = ag_slen(SYS_FONTS[i].name); pad < 14; ++pad) vu_putc(' ');
        vibe_print("(");
        vibe_print(SYS_FONTS[i].slug);
        vibe_print(") - ");
        vibe_print(SYS_FONTS[i].style_tag);
        vibe_print("\n");
    }
}

static int str_starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s++ != *prefix++) return 0;
    }
    return 1;
}

static int str_ends_with(const char *s, const char *suffix) {
    unsigned long sl = vu_strlen(s);
    unsigned long xl = vu_strlen(suffix);
    if (xl > sl) return 0;
    return vu_strcmp(s + (sl - xl), suffix) == 0;
}

static unsigned sample_fb_checksum_step(int x0, int y0, int w, int h, int step) {
    unsigned hval = 2166136261u;
    if (step < 1) step = 1;
    for (int y = y0; y < y0 + h; y += step) {
        for (int x = x0; x < x0 + w; x += step) {
            hval ^= ag_getpx(x, y);
            hval *= 16777619u;
        }
    }
    return hval;
}

static unsigned sample_fb_checksum(int x0, int y0, int w, int h) {
    return sample_fb_checksum_step(x0, y0, w, h, 4);
}

static int verify_metadata(void) {
    /* Verify all 10 themes */
    for (int i = 0; i < THEME_COUNT; ++i) {
        const VibeTheme *t = &THEMES[i];
        if (!t->name || !t->name[0] || !t->slug || !t->slug[0] ||
            !t->wallpaper_path || !t->wallpaper_path[0]) {
            return 0;
        }
        if (!str_starts_with(t->wallpaper_path, "/share/wallpapers/") ||
            !str_ends_with(t->wallpaper_path, ".vwp")) {
            return 0;
        }
        if (t->default_font < 0 || t->default_font >= FONT_COUNT) return 0;
        if (t->accent > 0xffffffu || t->surface > 0xffffffu ||
            t->text > 0xffffffu || t->title_active > 0xffffffu ||
            t->term_bg > 0xffffffu || t->editor_bg > 0xffffffu) {
            return 0;
        }
        if (ag_abs(color_luma(t->surface) - color_luma(t->text)) < 120) {
            return 0;
        }
        for (int j = i + 1; j < THEME_COUNT; ++j) {
            if (vu_strcmp(t->slug, THEMES[j].slug) == 0 ||
                vu_strcmp(t->name, THEMES[j].name) == 0) {
                return 0;
            }
        }
    }

    /* Verify all 6 system fonts */
    for (int i = 0; i < FONT_COUNT; ++i) {
        const SysFont *f = &SYS_FONTS[i];
        if (!f->name || !f->name[0] || !f->slug || !f->slug[0] ||
            !f->style_tag || !f->style_tag[0] || !f->sample || !f->sample[0]) {
            return 0;
        }
        for (int j = i + 1; j < FONT_COUNT; ++j) {
            if (vu_strcmp(f->slug, SYS_FONTS[j].slug) == 0 ||
                vu_strcmp(f->name, SYS_FONTS[j].name) == 0) {
                return 0;
            }
        }
    }

    /* Verify RGB565 decoder & VWP1 480x300 header parser */
    if (rgb565_to_888(0xf800u) != 0xff0000u ||
        rgb565_to_888(0x07e0u) != 0x00ff00u ||
        rgb565_to_888(0x001fu) != 0x0000ffu ||
        rgb565_to_888(0xffffu) != 0xffffffu ||
        rgb565_to_888(0x0000u) != 0x000000u) {
        return 0;
    }
    unsigned char hdr8[16];
    vu_memset(hdr8, 0, sizeof(hdr8));
    hdr8[0] = 'V'; hdr8[1] = 'W'; hdr8[2] = 'P'; hdr8[3] = '1';
    ag_wr16(hdr8 + 4, 480u);
    ag_wr16(hdr8 + 6, 300u);
    int tw = 0, th = 0;
    unsigned toff = 0;
    if (!parse_vwp1_header(hdr8, 8ul + 480ul * 300ul * 2ul, &tw, &th, &toff) ||
        tw != 480 || th != 300 || toff != 8u) {
        return 0;
    }

    return 1;
}

static int run_self_test(void) {
    if (alloc_offscreen_buffers() < 0) {
        vibe_print("vibethemes: FAIL (alloc)\n");
        return 1;
    }

    if (!verify_metadata()) {
        vibe_print("vibethemes: FAIL (metadata)\n");
        return 1;
    }

    /* Exercise all 6 procedural system fonts on offscreen canvas */
    ag_clear(AG_BG);
    unsigned font_hashes[FONT_COUNT];
    for (int i = 0; i < FONT_COUNT; ++i) {
        ag_rect(0, 0, 260, 24, AG_BG);
        draw_sys_text_clip(4, 4, 250, SYS_FONTS[i].sample, 0xffffffu, i, 2);
        font_hashes[i] = sample_fb_checksum_step(0, 0, 260, 24, 1);
        for (int j = 0; j < i; ++j) {
            if (font_hashes[i] == font_hashes[j]) {
                vibe_print("vibethemes: FAIL (font render)\n");
                return 1;
            }
        }
    }

    /* Exercise full studio render for Glacier (0) and Synthwave (2) */
    ThemeApp st;
    vu_memset(&st, 0, sizeof(st));
    st.preview_slider = 72;
    st.preview_toggle = 1;
    st.sel_swatch = -1;
    st.wp_attempted_theme = -1;
    st.bg_mode = BG_IMAGE;

    int dummy_quit = 0;
    select_theme(&st, 0, 1); /* Glacier */
    render_studio(&st, 0, 0, 0, &dummy_quit);
    unsigned glacier_hash = sample_fb_checksum(0, 0, AG_W, AG_H);

    select_theme(&st, 2, 1); /* Synthwave */
    render_studio(&st, 0, 0, 0, &dummy_quit);
    unsigned synth_hash = sample_fb_checksum(0, 0, AG_W, AG_H);

    if (glacier_hash == synth_hash) {
        vibe_print("vibethemes: FAIL (identical theme renders)\n");
        return 1;
    }

    /* Render dual Glacier + Synthwave showcase onto 640x360 canvas for test BMP */
    ag_clear(AG_BG);
    ag_topbar("VibeThemes", "Glacier + Synthwave Self-Test Showcase", "10 THEMES | 6 FONTS");

    /* Left showcase card: Glacier (index 0) */
    ag_panel(8, 30, 308, 306, AG_PANEL, THEMES[0].accent);
    ag_text(16, 38, "GLACIER", THEMES[0].border_active);
    ag_text(216, 38, SYS_FONTS[THEMES[0].default_font].name, AG_MUTED);
    select_theme(&st, 0, 1);
    draw_mini_desktop(18, 52, PREV_W, PREV_H, &st, &THEMES[0], THEMES[0].default_font,
                      0, 0, 0, 0);
    for (int c = 0; c < 6; ++c) {
        unsigned swc[6] = {
            THEMES[0].accent, THEMES[0].surface, THEMES[0].text,
            THEMES[0].title_active, THEMES[0].term_bg, THEMES[0].editor_bg
        };
        ag_rect(18 + c * 48, 240, 42, 18, swc[c]);
        ag_frame(18 + c * 48, 240, 42, 18, AG_BORDER2);
    }
    ag_panel(18, 266, 288, 28, THEMES[0].surface, THEMES[0].border_inactive);
    draw_sys_text_clip(26, 273, 272, SYS_FONTS[THEMES[0].default_font].sample,
                       THEMES[0].text, THEMES[0].default_font, 2);
    ag_text(18, 304, "theme set glacier", THEMES[0].border_active);
    ag_text(18, 318, THEMES[0].wallpaper_path, AG_MUTED);

    /* Right showcase card: Synthwave (index 2) */
    ag_panel(324, 30, 308, 306, AG_PANEL, THEMES[2].accent);
    ag_text(332, 38, "SYNTHWAVE", THEMES[2].accent);
    ag_text(532, 38, SYS_FONTS[THEMES[2].default_font].name, AG_MUTED);
    select_theme(&st, 2, 1);
    draw_mini_desktop(334, 52, PREV_W, PREV_H, &st, &THEMES[2], THEMES[2].default_font,
                      0, 0, 0, 0);
    for (int c = 0; c < 6; ++c) {
        unsigned swc[6] = {
            THEMES[2].accent, THEMES[2].surface, THEMES[2].text,
            THEMES[2].title_active, THEMES[2].term_bg, THEMES[2].editor_bg
        };
        ag_rect(334 + c * 48, 240, 42, 18, swc[c]);
        ag_frame(334 + c * 48, 240, 42, 18, AG_BORDER2);
    }
    ag_panel(334, 266, 288, 28, THEMES[2].surface, THEMES[2].border_inactive);
    draw_sys_text_clip(342, 273, 272, SYS_FONTS[THEMES[2].default_font].sample,
                       THEMES[2].text, THEMES[2].default_font, 2);
    ag_text(334, 304, "theme set synthwave", THEMES[2].accent);
    ag_text(334, 318, THEMES[2].wallpaper_path, AG_MUTED);

    ag_statusbar("VibeThemes Self-Test: Glacier + Synthwave verified", "vibethemes: OK");

    unsigned left_half = sample_fb_checksum(18, 52, PREV_W, PREV_H);
    unsigned right_half = sample_fb_checksum(334, 52, PREV_W, PREV_H);
    if (left_half == right_half) {
        vibe_print("vibethemes: FAIL (dual preview identical)\n");
        return 1;
    }

    const char *bmp_path = "/home/user/vibethemes-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibethemes: FAIL (existing test bmp invalid)\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibethemes: FAIL (bmp save err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }

    vibe_print("vibethemes: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    int start_theme = -1;

    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--list") == 0) {
            print_catalog_list();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibethemes: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        int found = find_theme_by_slug(argv[i]);
        if (found < 0) {
            vibe_print("vibethemes: unknown theme '");
            vibe_print(argv[i]);
            vibe_print("' (try 'vibethemes --list')\n");
            return 1;
        }
        start_theme = found;
    }

    if (alloc_offscreen_buffers() < 0 || ag_init() < 0) {
        vibe_print("vibethemes: failed to open 640x360 canvas\n");
        return 1;
    }

    ThemeApp st;
    vu_memset(&st, 0, sizeof(st));
    st.bg_mode = BG_IMAGE;
    st.preview_slider = 72;
    st.preview_toggle = 1;
    st.sel_swatch = -1;
    st.wp_attempted_theme = -1;

    if (start_theme >= 0) {
        select_theme(&st, start_theme, 1);
    } else {
        int cfg_theme = 0;
        int cfg_font = -1;
        int cfg_bg = BG_IMAGE;
        load_active_theme_cfg(&cfg_theme, &cfg_font, &cfg_bg);
        st.bg_mode = cfg_bg;
        select_theme(&st, cfg_theme, 1);
        if (cfg_font >= 0 && cfg_font < FONT_COUNT) {
            st.sel_font = cfg_font;
        }
    }

    int dirty = 1;
    int quit = 0;

    for (;;) {
        if (dirty) {
            render_studio(&st, 0, 0, 0, &quit);
            if (quit || ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 27 || k == 'q' || k == 'Q') {
                quit = 1;
                break;
            } else if (k == '\n' || k == '\r') {
                st.print_apply_on_exit = 1;
                quit = 1;
                break;
            } else if (k == 'j' || k == 'n' || k == ']') {
                select_theme(&st, st.sel_theme + 1, 1);
                dirty = 1;
            } else if (k == 'k' || k == 'p' || k == '[') {
                select_theme(&st, st.sel_theme - 1, 1);
                dirty = 1;
            } else if (k >= '1' && k <= '9') {
                select_theme(&st, (int)(k - '1'), 1);
                dirty = 1;
            } else if (k == '0') {
                select_theme(&st, 9, 1);
                dirty = 1;
            } else if (k == 'f') {
                st.sel_font = (st.sel_font + 1) % FONT_COUNT;
                int p = 0;
                sb_str(st.status, &p, (int)sizeof(st.status), "Font: ");
                sb_str(st.status, &p, (int)sizeof(st.status), SYS_FONTS[st.sel_font].name);
                dirty = 1;
            } else if (k == 'F') {
                st.sel_font = (st.sel_font + FONT_COUNT - 1) % FONT_COUNT;
                int p = 0;
                sb_str(st.status, &p, (int)sizeof(st.status), "Font: ");
                sb_str(st.status, &p, (int)sizeof(st.status), SYS_FONTS[st.sel_font].name);
                dirty = 1;
            } else if (k == 'd' || k == 'D') {
                st.sel_font = THEMES[st.sel_theme].default_font;
                int p = 0;
                sb_str(st.status, &p, (int)sizeof(st.status), "Paired font: ");
                sb_str(st.status, &p, (int)sizeof(st.status), SYS_FONTS[st.sel_font].name);
                dirty = 1;
            } else if (k == 'b' || k == 'B' || k == 'm' || k == 'M' || k == '\t') {
                st.bg_mode = (st.bg_mode + 1) % BG_MODE_COUNT;
                if (st.bg_mode == BG_IMAGE) load_theme_vwp1(&st, st.sel_theme);
                int p = 0;
                sb_str(st.status, &p, (int)sizeof(st.status), "Background mode: ");
                sb_str(st.status, &p, (int)sizeof(st.status), BG_MODE_NAMES[st.bg_mode]);
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                render_studio(&st, 0, 0, 0, &quit);
                save_preview_bmp_interactive(&st);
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
            if (render_studio(&st, 1, (int)mx, (int)my, &quit)) {
                dirty = 1;
            }
            if (quit) break;
        }
        if (quit) break;

        if (!dirty) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    if (st.print_apply_on_exit) {
        vibe_print("theme set ");
        vibe_print(THEMES[st.sel_theme].slug);
        vibe_print("\n");
    }

    return 0;
}
