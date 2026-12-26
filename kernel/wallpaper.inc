/* VibeOS Wallpaper Engine:
 * - Zero-BSS streaming AppFS VWP1 (480x300 RGB565) loader with aspect-preserving
 *   center-crop & 2D bilinear upscaling into WALLPAPER_BASE (0x06800000..0x07000000).
 * - 5 background modes: Image (with themed Folds fallback), Gradient, Solid,
 *   Grid, and Catmull-Rom cubic Glass Folds.
 * - Automatic cache rebuild on resolution, theme, bg mode, a11y contrast,
 *   legacy setting_wallpaper, or explicit invalidation changes.
 * - Preserves desktop shortcuts, glyphs, and icon rendering. */

#include "appfs.h"

/* The curves give the projected x at five heights, in thousandths of
   screen width. Cubic interpolation preserves a smooth tangent at each knot. */
struct GlassFold {
    short x[5];
    u32 color[5];
};

static const struct GlassFold folds[] = {
    {{ -400,-400,-400,-400,-400 }, {0x070c20,0x101139,0x071429,0x101c45,0x152047}},
    {{ -90, 100, 140, -60,-320 }, {0x201742,0x141541,0x07224a,0x35298b,0x3581db}},
    {{  60, 305, 280,  80,-205 }, {0x271752,0x273891,0x125aac,0x172569,0x231a75}},
    {{ 164, 338, 303,  86,-196 }, {0x28166c,0x3429a5,0x1568c4,0x312c9c,0x2c1c79}},
    {{ 166, 340, 305,  88,-194 }, {0x381e92,0x483bb7,0x257de2,0x4135ab,0x3e2b91}},
    {{ 235, 396, 350, 114,-160 }, {0x371871,0x252687,0x1c84ef,0x182598,0x201867}},
    {{ 330, 470, 400, 158,-103 }, {0x212297,0x1e2da8,0x2b86ee,0x4e30bd,0x29256d}},
    {{ 412, 533, 456, 190, -70 }, {0x3945e2,0x3638b7,0x38abfb,0x725afc,0x6449ce}},
    {{ 450, 541, 461, 206, -55 }, {0x3a65ff,0x2439c5,0x369afa,0x7351ff,0x6770ed}},
    {{ 451, 542, 462, 207, -54 }, {0x6194ff,0x4573fc,0x71dcff,0x8f70fd,0x8976ff}},
    {{ 455, 549, 467, 211, -50 }, {0x4789ff,0x3669ff,0x2eb4ff,0x8059ff,0x8468f7}},
    {{ 484, 575, 492, 230, -22 }, {0x498bf5,0x4474ff,0x1daaf5,0xdb8eee,0xee8cce}},
    {{ 563, 610, 513, 278,  18 }, {0x2ad2ff,0x67d5ff,0x70e8ff,0x977cff,0xa869ed}},
    {{ 598, 632, 520, 297,  49 }, {0xc5fbff,0xb3faff,0xffffff,0xf3b9ff,0xffafae}},
    {{ 601, 635, 522, 299,  51 }, {0x99ddff,0x7ae9ff,0xb3eeff,0xd588fc,0xfb7a83}},
    {{ 612, 644, 531, 308,  64 }, {0x6883fc,0x426eec,0x2e53f8,0x5731c8,0xce3a6e}},
    {{ 640, 654, 548, 332,  88 }, {0x6554da,0x1935bf,0x241789,0x341076,0x68246c}},
    {{ 671, 666, 557, 341, 103 }, {0x4d3dea,0x4634ea,0x321cd2,0x3d107e,0x612473}},
    {{ 673, 668, 559, 343, 105 }, {0x331793,0x22168f,0x160765,0x2a0d5b,0x461856}},
    {{ 758, 691, 570, 360, 139 }, {0x251681,0x22187c,0x391164,0x291966,0x33235e}},
    {{ 902, 755, 616, 450, 262 }, {0x431993,0x7131c8,0x8d4bf1,0x2e39c8,0x2166f3}},
    {{ 950, 796, 643, 504, 311 }, {0xf675ce,0xa351e3,0x5a3ff9,0x1360f2,0x38aafa}},
    {{ 951, 797, 644, 505, 312 }, {0xda52ca,0x6432db,0x3517a3,0x123ee3,0x27a2f9}},
    {{ 974, 809, 662, 523, 334 }, {0xec7aca,0xcb73fe,0x5439ec,0x158deb,0x38aafa}},
    {{1012, 832, 703, 566, 420 }, {0xffb0de,0xa47df1,0x4b53ef,0x19a7ff,0x2474de}},
    {{1025, 840, 710, 571, 429 }, {0xffd7e1,0xffcaea,0x8d97ff,0xb1edff,0x4d99fe}},
    {{1027, 843, 712, 573, 431 }, {0x77336b,0x6f30af,0x2620b5,0x445eee,0x2b3c94}},
    {{1110, 901, 780, 641, 510 }, {0x331d5d,0x302177,0x191693,0x15319d,0x231d70}},
    {{1240,1030, 821, 660, 596 }, {0x33155a,0x1c0c45,0x111955,0x1e259c,0x332065}},
    {{1350,1080, 868, 708, 700 }, {0x081327,0x231575,0x182362,0x2452bd,0xa739c8}},
    {{1400,1170, 888, 729, 745 }, {0x081327,0x2a1f73,0x262783,0x3474fa,0xfa70d7}},
    {{1404,1172, 890, 731, 747 }, {0x081327,0x151b57,0x181849,0x2a2199,0xbf44ae}},
    {{1410,1180, 912, 811, 825 }, {0x081327,0x11105b,0x101543,0x180e66,0x4b1a84}},
    {{1530,1250,1040, 932, 960 }, {0x081327,0x08133a,0x091432,0x191647,0x161541}},
    {{1600,1270,1200,1150,1150 }, {0x081327,0x091e4c,0x1f2164,0x282669,0x192351}},
};

/* Catmull-Rom, t in [0, 1024). Keep four extra bits through the polynomial
   so a narrow highlight doesn't wobble by a pixel on a shallow curve. */
static int wallpaper_cubic(const short *v, int i, int t)
{
    int a = v[i] * 16, b = v[i + 1] * 16;
    int p = i ? v[i - 1] * 16 : 2 * a - b;
    int q = i < 3 ? v[i + 2] * 16 : 2 * b - a;
    int c = 3 * (a - b) + q - p;
    c = ((c * t) >> 10) + 2 * p - 5 * a + 4 * b - q;
    c = ((c * t) >> 10) + b - p;
    return (a * 2048 + c * t) >> 4;
}

/* Q4 channels with room for dithering and cubic overshoot. */
static int wallpaper_channel(const u32 *colors, int i, int t, int shift)
{
    short samples[5];
    for (int k = 0; k < 5; ++k) samples[k] = (colors[k] >> shift) & 255;
    int value = wallpaper_cubic(samples, i, t) >> 7;
    if (value < 2 * 16) return 2 * 16;
    if (value > 253 * 16) return 253 * 16;
    return value;
}

static void wallpaper_build(u32 *buf, int width, int height, int palette)
{
    u32 seed = 41;
    for (int y = 0; y < height; y++) {
        int f = y * 4096 / height, i = f >> 10, t = f & 1023;
        int x = 0, x0 = 0, r0 = 0, g0 = 0, b0 = 0;
        for (u32 k = 0; k < sizeof(folds) / sizeof(folds[0]) && x < width; k++) {
            const struct GlassFold *stop = &folds[k];
            /* The first stop is off the left edge, the last beyond the right.
               Positions use Q8 pixel units, even on a small VGA desktop. */
            int x1 = (wallpaper_cubic(stop->x, i, t) / 8) * width / 1000;
            int r1 = wallpaper_channel(stop->color, i, t, 16);
            int g1 = wallpaper_channel(stop->color, i, t, 8);
            int b1 = wallpaper_channel(stop->color, i, t, 0);
            if (palette == 1) { /* Forest */
                int green = g1;
                g1 = (7 * b1 + green) >> 3;
                b1 = (b1 + 3 * green) >> 2;
                r1 = (3 * r1 + green) >> 2;
            } else if (palette == 2) { /* Plum */
                int red = r1;
                r1 = (5 * b1 + 3 * red) >> 3;
                b1 = (5 * b1 + 3 * g1) >> 3;
                g1 = (5 * red + 3 * g1) >> 3;
            }
            if (k && x1 > x0 && x * 256 < x1) {
                /* Linear spans between the curves. All divides take place
                   at the stops, leaving just Q12 increments inside the span. */
                int delta = x1 - x0, offset = x * 256 - x0;
                int dr = (r1 - r0) * 65536 / delta;
                int dg = (g1 - g0) * 65536 / delta;
                int db = (b1 - b0) * 65536 / delta;
                int r = (r0 << 8) + ((dr * offset) >> 8);
                int g = (g0 << 8) + ((dg * offset) >> 8);
                int b = (b0 << 8) + ((db * offset) >> 8);
                while (x * 256 < x1 && x < width) {
                    seed = 1664525 * seed + 1013904223;
                    int grain = (int)(seed >> 18) - 6144;
                    *buf++ = RGB((r + grain) >> 12, (g + grain) >> 12, (b + grain) >> 12);
                    ++x;
                    r += dr;
                    g += dg;
                    b += db;
                }
            }
            x0 = x1;
            r0 = r1;
            g0 = g1;
            b0 = b1;
        }
    }
}

/* Color-grade glass folds into a theme's (wall_top, wall_bottom, accent, wall_grid) ramp. */
static void wallpaper_build_themed_folds(u32 *buf, int width, int height,
                                         u32 wall_top, u32 wall_bottom,
                                         u32 accent, u32 wall_grid, int is_dark)
{
    wallpaper_build(buf, width, height, 0);
    u32 highlight = is_dark ? glass_mix(accent, 0xffffffu, 148) : 0xffffffu;
    u32 mid_alt = glass_mix(wall_bottom, wall_grid, 110);
    u32 total = (u32)width * (u32)height;
    for (u32 idx = 0; idx < total; idx++) {
        u32 p = buf[idx];
        u32 r = (p >> 16) & 255u;
        u32 g = (p >> 8) & 255u;
        u32 b = p & 255u;
        u32 lum = (r * 77u + g * 150u + b * 29u) >> 8;
        u32 c;
        if (lum < 128u) {
            c = glass_mix(wall_top, wall_bottom, lum << 1);
        } else {
            u32 mix_hi = (r > b) ? accent : mid_alt;
            c = glass_mix(wall_bottom, mix_hi, (lum - 128u) << 1);
        }
        if (lum > 184u) {
            u32 spec = (lum - 184u) * 2u;
            if (spec > 160u) spec = 160u;
            c = glass_mix(c, highlight, spec);
        }
        buf[idx] = c;
    }
}

static void wallpaper_build_solid(u32 *buf, int width, int height, u32 color)
{
    u32 count = (u32)width * (u32)height;
    u32 *dst = buf;
    __asm__ volatile ("rep stosl" : "+D"(dst), "+c"(count) : "a"(color) : "memory");
}

static void wallpaper_build_gradient(u32 *buf, int width, int height,
                                     u32 top, u32 bottom, u32 accent)
{
    u32 seed = 1337u;
    u32 x_step = width > 0 ? ((256u << 16) / (u32)width) : 0u;
    for (int y = 0; y < height; y++) {
        u32 ty = height > 1 ? ((u32)y * 256u / (u32)(height - 1)) : 0u;
        u32 base = glass_mix(top, bottom, ty);
        int dy = (int)ty - 72;
        int dy2 = dy * dy;
        u32 x_fp = 0;
        u32 *row = buf + (u32)y * (u32)width;
        for (int x = 0; x < width; x++) {
            int dx = (int)(x_fp >> 16) - 184;
            x_fp += x_step;
            int d2 = dx * dx + dy2;
            u32 col = base;
            if (d2 < 16384) {
                u32 glow = (u32)(16384 - d2) >> 9; /* 0..32 (~12% max) */
                col = glass_mix(col, accent, glow);
            }
            seed = 1664525u * seed + 1013904223u;
            int d = (int)((seed >> 29) & 3u) - 1;
            int r = (int)((col >> 16) & 255u) + d;
            int g = (int)((col >> 8) & 255u) + d;
            int b = (int)(col & 255u) + d;
            if (r < 0) r = 0; else if (r > 255) r = 255;
            if (g < 0) g = 0; else if (g > 255) g = 255;
            if (b < 0) b = 0; else if (b > 255) b = 255;
            row[x] = RGB(r, g, b);
        }
    }
}

static void wallpaper_build_grid(u32 *buf, int width, int height,
                                 u32 top, u32 bottom, u32 grid_col, u32 accent)
{
    for (int y = 0; y < height; y++) {
        u32 ty = height > 1 ? ((u32)y * 256u / (u32)(height - 1)) : 0u;
        u32 base = glass_mix(top, bottom, ty);
        u32 minor_c = glass_mix(base, grid_col, 22u);
        u32 major_c = glass_mix(base, grid_col, 64u);
        u32 node_c  = glass_mix(base, accent, 152u);
        int y_major = (y & 63) == 0;
        int y_minor = (y & 15) == 0;
        u32 *row = buf + (u32)y * (u32)width;
        for (int x = 0; x < width; x++) {
            int x_major = (x & 63) == 0;
            int x_minor = (x & 15) == 0;
            if (x_major && y_major) {
                row[x] = node_c;
            } else if (x_major || y_major) {
                row[x] = major_c;
            } else if (x_minor || y_minor) {
                row[x] = minor_c;
            } else {
                row[x] = base;
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Zero-BSS streaming VWP1 ("VWP1" + u16 w + u16 h + RGB565[]) AppFS loader.
 * Uses only stack buffers (~10 KiB) for sector-aligned multi-sector reads
 * and two unpacked RGB888 scanlines for smooth 2D bilinear upscaling.
 * ------------------------------------------------------------------------- */
#define VWP_MAX_W 640
#define VWP_MAX_H 640
#define VWP_IO_CHUNK 512u

struct VwpReader {
    const AppFile *file;
    u32 file_off;
    u32 buf_pos;
    u32 buf_len;
    u8 *buf;
};

static int vwp_reader_read(struct VwpReader *r, void *out, u32 bytes)
{
    u8 *dst = (u8 *)out;
    while (bytes > 0) {
        if (r->buf_pos >= r->buf_len) {
            if (r->file_off >= r->file->size) return 0;
            u32 rem = r->file->size - r->file_off;
            u32 want = 4096u;
            /* Align the very first read to a 512-byte sector boundary so
               all subsequent reads hit appfs_read's multi-sector fast path. */
            u32 mis = r->file_off & 511u;
            if (mis) want = 512u - mis;
            if (want > rem) want = rem;
            if (!appfs_read(r->file, r->file_off, r->buf, want)) return 0;
            r->file_off += want;
            r->buf_pos = 0;
            r->buf_len = want;
        }
        u32 avail = r->buf_len - r->buf_pos;
        u32 take = bytes < avail ? bytes : avail;
        k_memcpy(dst, r->buf + r->buf_pos, take);
        r->buf_pos += take;
        dst += take;
        bytes -= take;
    }
    return 1;
}

static int vwp_read_row(struct VwpReader *r, int src_w, u32 *out_rgb, u8 *raw)
{
    if (!vwp_reader_read(r, raw, (u32)src_w * 2u)) return 0;
    for (int i = 0; i < src_w; i++) {
        u32 p = (u32)raw[i * 2] | ((u32)raw[i * 2 + 1] << 8);
        u32 r5 = (p >> 11) & 31u;
        u32 g6 = (p >> 5) & 63u;
        u32 b5 = p & 31u;
        u32 rr = (r5 << 3) | (r5 >> 2);
        u32 gg = (g6 << 2) | (g6 >> 4);
        u32 bb = (b5 << 3) | (b5 >> 2);
        out_rgb[i] = RGB(rr, gg, bb);
    }
    return 1;
}

static int wallpaper_load_vwp(u32 *cache, int dst_w, int dst_h, const char *path)
{
    if (!path || path[0] != '/' || dst_w <= 0 || dst_h <= 0) return 0;
    AppFile file;
    if (!appfs_open(path, &file) || file.size < 8u) return 0;

    u8 hdr[8];
    if (!appfs_read(&file, 0, hdr, 8)) return 0;
    if (hdr[0] != 'V' || hdr[1] != 'W' || hdr[2] != 'P' || hdr[3] != '1') return 0;

    int src_w = (int)((u32)hdr[4] | ((u32)hdr[5] << 8));
    int src_h = (int)((u32)hdr[6] | ((u32)hdr[7] << 8));
    if (src_w < 1 || src_w > VWP_MAX_W || src_h < 1 || src_h > VWP_MAX_H) return 0;
    u32 need = 8u + (u32)src_w * (u32)src_h * 2u;
    if (file.size < need) return 0;

    /* Aspect-preserving center-crop (cover mode). */
    int crop_x0 = 0, crop_y0 = 0, crop_w = src_w, crop_h = src_h;
    if (dst_w * src_h > dst_h * src_w) {
        crop_h = (src_w * dst_h) / dst_w;
        if (crop_h < 1) crop_h = 1;
        if (crop_h > src_h) crop_h = src_h;
        crop_y0 = (src_h - crop_h) / 2;
    } else if (dst_w * src_h < dst_h * src_w) {
        crop_w = (src_h * dst_w) / dst_h;
        if (crop_w < 1) crop_w = 1;
        if (crop_w > src_w) crop_w = src_w;
        crop_x0 = (src_w - crop_w) / 2;
    }

    /* Stage IO + row scratch in file_buf (unused during top-level render) to
       keep kernel stack frames < 256 bytes and BSS at 0 bytes. */
    struct VwpReader reader;
    reader.file = &file;
    reader.file_off = 8u + (u32)crop_y0 * (u32)src_w * 2u;
    reader.buf_pos = 0;
    reader.buf_len = 0;
    reader.buf = file_buf;

    u8 *raw_row = file_buf + 4096u;
    u32 *cur_row = (u32 *)(file_buf + 4096u + VWP_MAX_W * 2u);
    u32 *nxt_row = cur_row + VWP_MAX_W;
    int cur_y = crop_y0;

    if (!vwp_read_row(&reader, src_w, cur_row, raw_row)) return 0;
    if (cur_y + 1 < src_h) {
        if (!vwp_read_row(&reader, src_w, nxt_row, raw_row)) return 0;
    } else {
        k_memcpy(nxt_row, cur_row, (u32)src_w * sizeof(u32));
    }

    u32 step_x = (dst_w > 1 && crop_w > 1)
                 ? (((u32)(crop_w - 1) << 16) / (u32)(dst_w - 1)) : 0u;
    u32 step_y = (dst_h > 1 && crop_h > 1)
                 ? (((u32)(crop_h - 1) << 16) / (u32)(dst_h - 1)) : 0u;
    u32 x_start = (u32)crop_x0 << 16;

    for (int y = 0; y < dst_h; y++) {
        u32 y_fp = ((u32)crop_y0 << 16) + (u32)y * step_y;
        int sy0 = (int)(y_fp >> 16);
        u32 fy = (y_fp >> 8) & 255u;
        if (sy0 >= src_h - 1) {
            sy0 = src_h - 1;
            fy = 0u;
        }
        while (cur_y < sy0) {
            u32 *tmp = cur_row;
            cur_row = nxt_row;
            nxt_row = tmp;
            cur_y++;
            if (cur_y + 1 < src_h) {
                if (!vwp_read_row(&reader, src_w, nxt_row, raw_row)) return 0;
            } else {
                k_memcpy(nxt_row, cur_row, (u32)src_w * sizeof(u32));
            }
        }

        u32 inv_y = 256u - fy;
        u32 x_fp = x_start;
        u32 *dst = cache + (u32)y * (u32)dst_w;
        for (int x = 0; x < dst_w; x++) {
            u32 sx0 = x_fp >> 16;
            u32 fx = (x_fp >> 8) & 255u;
            u32 sx1 = (sx0 + 1u < (u32)src_w) ? (sx0 + 1u) : sx0;
            u32 inv_x = 256u - fx;

            u32 t0 = cur_row[sx0], t1 = cur_row[sx1];
            u32 b0 = nxt_row[sx0], b1 = nxt_row[sx1];

            u32 t_rb = ((t0 & 0xff00ffu) * inv_x + (t1 & 0xff00ffu) * fx) >> 8;
            u32 t_g  = ((t0 & 0x00ff00u) * inv_x + (t1 & 0x00ff00u) * fx) >> 8;
            u32 b_rb = ((b0 & 0xff00ffu) * inv_x + (b1 & 0xff00ffu) * fx) >> 8;
            u32 b_g  = ((b0 & 0x00ff00u) * inv_x + (b1 & 0x00ff00u) * fx) >> 8;

            u32 rb = (((t_rb & 0xff00ffu) * inv_y + (b_rb & 0xff00ffu) * fy) >> 8) & 0xff00ffu;
            u32 g  = (((t_g  & 0x00ff00u) * inv_y + (b_g  & 0x00ff00u) * fy) >> 8) & 0x00ff00u;
            dst[x] = rb | g;
            x_fp += step_x;
        }
    }
    return 1;
}

#define WALLPAPER_BASE 0x06800000u
#define WALLPAPER_END  0x07000000u

static int wallpaper_gen;

static __attribute__((unused)) void wallpaper_invalidate(void)
{
    wallpaper_gen++;
}

static void draw_wallpaper(void)
{
    static int available = -1;
    static int cached_theme = -1, cached_mode = -1, cached_legacy = -1;
    static int cached_hc = -1, cached_gen = -1;
    static u32 width, height;

    if (clip_x >= clip_right || clip_y >= clip_bottom) return;

#ifdef SYSTEM_THEME_COUNT
    int cur_theme = theme_current();
    int cur_mode = theme_bg_mode();
    const struct SystemTheme *th = theme_active();
    const char *vwp_path = a11y_high_contrast ? NULL : theme_wallpaper_path();
    u32 wall_top = th->wall_top;
    u32 wall_bottom = th->wall_bottom;
    u32 wall_grid = th->wall_grid;
    u32 wall_accent = th->accent;
    int is_dark = th->is_dark;
#else
    static const u32 legacy_top[] = {0x171643u, 0x0d3327u, 0x421339u};
    static const u32 legacy_bottom[] = {0x255fb0u, 0x148f70u, 0x99408cu};
    int cur_theme = 0;
    int cur_mode = 4; /* Folds */
    const char *vwp_path = NULL;
    int legacy_idx = setting_wallpaper % 3;
    u32 wall_top = a11y_high_contrast ? 0x000000u : legacy_top[legacy_idx];
    u32 wall_bottom = a11y_high_contrast ? 0x0a0a0au : legacy_bottom[legacy_idx];
    u32 wall_grid = 0x4ca6e8u;
    u32 wall_accent = 0x1b67b2u;
    int is_dark = 0;
#endif
    int legacy_pal = setting_wallpaper % 3;
    int hc = a11y_high_contrast ? 1 : 0;

    if (available < 0) available = memory_usable(WALLPAPER_BASE, WALLPAPER_END);
    if (!available || screen_w > MAX_SCREEN_W || screen_h > MAX_SCREEN_H ||
        screen_w * screen_h * sizeof(u32) > WALLPAPER_END - WALLPAPER_BASE) {
        /* Small VMs still get a clean theme-matched background, including under glass. */
        for (int y = clip_y; y < clip_bottom; y++) {
            u32 color = hc ? 0x000000u :
                        (cur_mode == 2) ? glass_mix(wall_top, wall_bottom, 48u) :
                        glass_mix(wall_top, wall_bottom, (u32)y * 256u / screen_h);
            fill_rect(clip_x, y, clip_right - clip_x, 1, color);
        }
        return;
    }

    u32 *cache = (u32 *)WALLPAPER_BASE;
    if (width != screen_w || height != screen_h ||
        cached_theme != cur_theme || cached_mode != cur_mode ||
        cached_legacy != legacy_pal || cached_hc != hc ||
        cached_gen != wallpaper_gen) {
        width = screen_w;
        height = screen_h;
        cached_theme = cur_theme;
        cached_mode = cur_mode;
        cached_legacy = legacy_pal;
        cached_hc = hc;
        cached_gen = wallpaper_gen;

        if (hc) {
            wallpaper_build_solid(cache, (int)width, (int)height, 0x000000u);
        } else if (cur_mode == 0) { /* WALL_MODE_IMAGE */
            if (!wallpaper_load_vwp(cache, (int)width, (int)height, vwp_path)) {
                if (cur_theme == 0) {
                    wallpaper_build(cache, (int)width, (int)height, legacy_pal);
                } else {
                    wallpaper_build_themed_folds(cache, (int)width, (int)height,
                                                 wall_top, wall_bottom,
                                                 wall_accent, wall_grid, is_dark);
                }
            }
        } else if (cur_mode == 1) { /* WALL_MODE_GRADIENT */
            wallpaper_build_gradient(cache, (int)width, (int)height,
                                     wall_top, wall_bottom, wall_accent);
        } else if (cur_mode == 2) { /* WALL_MODE_SOLID */
            wallpaper_build_solid(cache, (int)width, (int)height,
                                  glass_mix(wall_top, wall_bottom, 48u));
        } else if (cur_mode == 3) { /* WALL_MODE_GRID */
            wallpaper_build_grid(cache, (int)width, (int)height,
                                 wall_top, wall_bottom, wall_grid, wall_accent);
        } else { /* WALL_MODE_FOLDS */
            if (cur_theme == 0) {
                wallpaper_build(cache, (int)width, (int)height, legacy_pal);
            } else {
                wallpaper_build_themed_folds(cache, (int)width, (int)height,
                                             wall_top, wall_bottom,
                                             wall_accent, wall_grid, is_dark);
            }
        }
    }

    /* Ordinary frames only read the damaged pixels from the immutable cache. */
    for (int y = clip_y; y < clip_bottom; ++y) {
        u32 offset = (u32)y * width + (u32)clip_x;
        u32 *src = cache + offset, *dst = backbuffer + offset;
        u32 count = (u32)(clip_right - clip_x);
        __asm__ volatile ("rep movsl" : "+D"(dst), "+S"(src), "+c"(count) : : "memory");
    }
}

/* Draw, hover and launch from the same list. The last two shortcuts need
   enough room for their complete label above the taskbar. */
static const struct DesktopShortcut {
    int app, menu_id;
    u32 top, bottom;
} shortcuts[] = {
    {APP_TERMINAL, 0, 0x286285, 0x06132f},
    {APP_FILES,    1, 0x47d0ff, 0x1160d8},
    {APP_EDITOR,   2, 0xbb8cff, 0x613bcd},
    {APP_SETTINGS, 3, 0xabbfdb, 0x55719a},
    {APP_DOOM,     6, 0xff9653, 0xd21539},
    {APP_BROWSER,  7, 0x33e8c2, 0x0575a6}
};

static int shortcut_count(void)
{
    int h = (int)screen_h - TASKBAR_H;
    return h >= 438 ? 6 : h > 382 ? 5 : 4;
}

static int shortcut_y(int index) { return 66 + index * 62; }

/* The desktop shortcuts share one beveled, rounded tile. */
static void desktop_glyph(int app, int x, int y)
{
    switch (app) {
    case APP_TERMINAL:
        for (int i = 0; i <= 12; ++i) {
            int dx = i <= 6 ? i : 12 - i;
            fill_rect(x + 7 + dx, y + 11 + i, 4, 1, 0x85f8d0);
        }
        fill_rect(x + 17, y + 21, 10, 3, 0xffffff);
        break;
    case APP_FILES:
        glass_button(x + 5, y + 8, 11, 7, 2, 0xffd579, 256);
        glass_button(x + 5, y + 10, 24, 15, 2, 0xef9e34, 256);
        fill_rect(x + 7, y + 12, 20, 5, 0xffffed);
        glass_button(x + 4, y + 14, 26, 13, 3, 0xffcf63, 256);
        glass_span(x + 6, y + 14, 22, 0xfff8ae, 256);
        for (int i = 0; i < 9; i++)
            glass_span(x + 4, y + 16 + i, 26, 0xff9b35, 12 * i);
        break;
    case APP_EDITOR:
        glass_button(x + 8, y + 6, 18, 22, 2, 0xfffaff, 256);
        for (int i = 0; i < 4; i++)
            fill_rect(x + 11, y + 11 + 4 * i, i == 3 ? 6 : 12, 1, 0xa3a5c7);
        for (int i = 0; i < 11; i++) {
            fill_rect(x + 25 - i, y + 14 + i, 4, 1, i < 2 ? 0xfc7994 : 0xffad31);
            put_pixel(x + 24 - i, y + 14 + i, 0xffde6f);
            put_pixel(x + 29 - i, y + 14 + i, 0xb45656);
        }
        fill_rect(x + 14, y + 25, 3, 1, 0x373864);
        put_pixel(x + 14, y + 26, 0x373864);
        break;
    case APP_SETTINGS:
        for (int i = 0; i < 3; ++i) {
            int px = x + (i == 1 ? 20 : 9), py = y + 7 + i * 7;
            fill_rect(x + 6, py + 2, 22, 2, 0x273c62);
            glass_button(px, py, 6, 6, 3, 0xffffff, 256);
        }
        break;
    case APP_DOOM:
        glass_button(x + 5, y + 10, 24, 12, 5, 0xfff9ef, 256);
        glass_button(x + 4, y + 15, 8, 10, 4, 0xfff9ef, 256);
        glass_button(x + 22, y + 15, 8, 10, 4, 0xfff9ef, 256);
        fill_rect(x + 8, y + 15, 8, 2, 0xa02148);
        fill_rect(x + 11, y + 12, 2, 8, 0xa02148);
        glass_button(x + 19, y + 16, 3, 3, 1, 0xd53a57, 256);
        glass_button(x + 23, y + 13, 3, 3, 1, 0xd53a57, 256);
        break;
    case APP_BROWSER:
        /* A globe with a foreshortened meridian, in half-pixel units. */
        for (int j = 0; j < 24; j++) {
            int dy = 2 * j - 23;
            u32 ocean = glass_mix(0x23cbd5, 0x184acc, j * 11);
            for (int i = 0; i < 24; ++i) {
                int dx = 2 * i - 23;
                int radius = dx * dx + dy * dy;
                if (radius > 576) continue;
                int meridian = 4 * dx * dx + dy * dy;
                int line = (meridian >= 380 && meridian <= 575) ||
                           (dy >= -7 && dy <= -5) || (dy >= 5 && dy <= 7);
                int alpha = radius >= 425 ? 256 : line ? 220 : 0;
                put_pixel(x + 5 + i, y + 5 + j, glass_mix(ocean, 0xe4ffff, alpha));
            }
        }
        break;
    }
}

static void draw_desktop_icon(int index)
{
    const struct DesktopShortcut *icon = &shortcuts[index];
    const char *label = menu_label(icon->menu_id);
    int y = shortcut_y(index) + 4;
    const int x = 39, size = 34;
    if (clip_right <= 22 || clip_x >= 90 || clip_bottom <= y - 4 || clip_y >= y + 58) return;
    int hovered = !app_menu_open && point_in_rect(ui_hover_x, ui_hover_y, 22, y - 4, 68, 62) &&
                  top_window_at(ui_hover_x, ui_hover_y) < 0;
    if (hovered) glass_button(22, y - 4, 68, 58, 9, 0xb1dbfb, 45);
    if (setting_shadows) {
        glass_button(x - 1, y + 2, size + 2, size + 2, 10, 0x020825, 55);
        glass_button(x, y + 2, size, size, 9, 0x020825, 100);
    }
    for (int row = 0; row < size; row++) {
        int inset = glass_inset(row < 17 ? row : 33 - row, 9);
        int left = x + inset, w = size - 2 * inset;
        u32 face = glass_mix(icon->top, icon->bottom, row * 256 / 33);
        if (row < 14) face = glass_mix(face, 0xffffff, 38 - 2 * row);
        if (row == 0) face = glass_mix(face, 0xffffff, 126);
        if (hovered) face = glass_mix(face, 0xc8faff, 40);
        fill_rect(left, y + row, w, 1, face);
        glass_span(left, y + row, 1, 0xffffff, 68);
        glass_span(left + w - 1, y + row, 1, 0xffffff, 40);
    }
    desktop_glyph(icon->app, x, y);
    int tx = x + (size - k_strlen(label) * FONT_W) / 2;
    draw_text(tx, y + 40, label, 0x050d24, GLASS_TEXT);
    draw_text(tx, y + 39, label, 0xffffff, GLASS_TEXT);
}
