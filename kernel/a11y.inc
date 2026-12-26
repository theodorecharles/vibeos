/* System-wide accessibility settings, sticky-key latch state, visual bell,
 * high-contrast helpers, large high-visibility pointer, and 2x screen loupe.
 * Persisted as a 12-byte versioned record in /etc/a11y.cfg. */

#define A11Y_CFG_PATH "/etc/a11y.cfg"
#define A11Y_CFG_VERSION 1
#define A11Y_BELL_MS 220u
#define A11Y_LOUPE_SRC_W 96
#define A11Y_LOUPE_SRC_H 64

static int a11y_high_contrast, a11y_large_cursor, a11y_bold_text, a11y_sticky_keys,
           a11y_reduced_motion, a11y_visual_bell, a11y_loupe;
static int a11y_sticky_shift, a11y_sticky_ctrl, a11y_sticky_alt;
static u32 a11y_flash_until;
static int a11y_save_error;
#if !__STDC_HOSTED__
static u32 a11y_loupe_buf[A11Y_LOUPE_SRC_W * A11Y_LOUPE_SRC_H];

static void term_print(const char *s);
static void term_println(const char *s);
static void draw_text(int x, int y, const char *s, u32 color, u32 bg);
#else
static u32 a11y_loupe_buf[A11Y_LOUPE_SRC_W * A11Y_LOUPE_SRC_H] __attribute__((unused));
#endif

static void a11y_load(void)
{
    u8 record[12];
    u32 size = 0;
    if (!fs_read_file(A11Y_CFG_PATH, record, sizeof(record), &size) ||
        size != sizeof(record)) {
        return;
    }
    if (record[0] != 'V' || record[1] != 'A' || record[2] != '1' ||
        record[3] != '1' || record[4] != A11Y_CFG_VERSION) {
        return;
    }
    for (int i = 5; i < 12; i++) {
        if (record[i] > 1) return;
    }
    a11y_high_contrast = record[5];
    a11y_large_cursor = record[6];
    a11y_bold_text = record[7];
    a11y_sticky_keys = record[8];
    a11y_reduced_motion = record[9];
    a11y_visual_bell = record[10];
    a11y_loupe = record[11];
    if (!a11y_sticky_keys) {
        a11y_sticky_shift = 0;
        a11y_sticky_ctrl = 0;
        a11y_sticky_alt = 0;
    }
    if (!a11y_visual_bell) {
        a11y_flash_until = 0;
    }
}

static int a11y_save(void)
{
    u8 record[12];
    record[0] = 'V';
    record[1] = 'A';
    record[2] = '1';
    record[3] = '1';
    record[4] = A11Y_CFG_VERSION;
    record[5] = (u8)(a11y_high_contrast ? 1 : 0);
    record[6] = (u8)(a11y_large_cursor ? 1 : 0);
    record[7] = (u8)(a11y_bold_text ? 1 : 0);
    record[8] = (u8)(a11y_sticky_keys ? 1 : 0);
    record[9] = (u8)(a11y_reduced_motion ? 1 : 0);
    record[10] = (u8)(a11y_visual_bell ? 1 : 0);
    record[11] = (u8)(a11y_loupe ? 1 : 0);
    int ok = fs_write_file(A11Y_CFG_PATH, record, sizeof(record));
    a11y_save_error = !ok;
    return ok;
}

static void a11y_trigger_bell(void)
{
    if (!a11y_visual_bell) return;
    u32 until = platform_ticks_ms() + A11Y_BELL_MS;
    if (!until) until = 1u;
    a11y_flash_until = until;
#if !__STDC_HOSTED__
    damage_rect(0, 0, (int)screen_w, 30);
#endif
}

static void a11y_toggle_loupe(void)
{
    a11y_loupe = !a11y_loupe;
    a11y_save();
#if !__STDC_HOSTED__
    damage_all();
#endif
}

static u32 a11y_bg(u32 normal)
{
    if (!a11y_high_contrast) return normal;
    u32 r = (normal >> 16) & 0xffu;
    u32 g = (normal >> 8) & 0xffu;
    u32 b = normal & 0xffu;
    u32 lum = (r * 3u + g * 6u + b) / 10u;
    return lum < 80u ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

static u32 a11y_ink(u32 normal)
{
    if (!a11y_high_contrast) return normal;
    return RGB(0, 0, 0);
}

static void a11y_handle_modifier(int which, int pressed)
{
    if (!a11y_sticky_keys || !pressed) return;
    if (which == 0) a11y_sticky_shift ^= 1;
    else if (which == 1) a11y_sticky_ctrl ^= 1;
    else if (which == 2) a11y_sticky_alt ^= 1;
    else return;
#if !__STDC_HOSTED__
    damage_rect(0, 0, (int)screen_w, 30);
#endif
}

static void a11y_consume_sticky(void)
{
#if !__STDC_HOSTED__
    int had = a11y_sticky_shift | a11y_sticky_ctrl | a11y_sticky_alt;
#endif
    a11y_sticky_shift = 0;
    a11y_sticky_ctrl = 0;
    a11y_sticky_alt = 0;
#if !__STDC_HOSTED__
    if (had) damage_rect(0, 0, (int)screen_w, 30);
#endif
}

#if !__STDC_HOSTED__
static void a11y_draw_badge(int *right_x, const char *label, u32 bg, u32 fg, u32 border)
{
    int bw = k_strlen(label) * FONT_W + 6;
    int bx = *right_x - bw - 4;
    if (bx < 96) return;
    fill_rect(bx, 6, bw, 18, bg);
    draw_rect(bx, 6, bw, 18, border);
    draw_text(bx + 3, 9, label, fg, bg);
    *right_x = bx;
}

static void a11y_draw_top_indicators(int right_x)
{
    if (a11y_flash_until) {
        if ((int)(a11y_flash_until - platform_ticks_ms()) > 0) {
            fill_rect(0, 0, (int)screen_w, 4, RGB(255, 220, 60));
        } else {
            a11y_flash_until = 0;
        }
    }
    int rx = right_x;
    if (a11y_sticky_alt)
        a11y_draw_badge(&rx, "[AL]", RGB(255, 190, 60), RGB(0, 0, 0), RGB(48, 24, 0));
    if (a11y_sticky_ctrl)
        a11y_draw_badge(&rx, "[CT]", RGB(255, 190, 60), RGB(0, 0, 0), RGB(48, 24, 0));
    if (a11y_sticky_shift)
        a11y_draw_badge(&rx, "[SH]", RGB(255, 190, 60), RGB(0, 0, 0), RGB(48, 24, 0));
    if (a11y_loupe)
        a11y_draw_badge(&rx, "[2X]", RGB(80, 224, 255), RGB(0, 0, 0), RGB(0, 32, 48));
    if (a11y_high_contrast)
        a11y_draw_badge(&rx, "[HC]", RGB(255, 224, 64), RGB(0, 0, 0), RGB(0, 0, 0));
}

static int a11y_draw_large_cursor(void)
{
    if (!a11y_large_cursor) return 0;
    cursor_drawn_x = mouse_x;
    cursor_drawn_y = mouse_y;
    /* 13x17 high-contrast pointer: x in [mouse_x, mouse_x+12], y in [mouse_y, mouse_y+16].
     * Fits within the 22x26 VirGL hardware cursor sprite and VGA/SVGA restore box. */
    static const char *const shape[17] = {
        "KK...........",
        "KKK..........",
        "KKKK.........",
        "KKYKK........",
        "KKYYKK.......",
        "KKYYYKK......",
        "KKYYYYKK.....",
        "KKYYYYYKK....",
        "KKYYYYYYKK...",
        "KKYYYYYYYKK..",
        "KKYYYYYYYYKK.",
        "KKYYYYYKKKKKK",
        "KKYYKKYYKKKK.",
        "KKYKKKYYKK...",
        "KKKK.KKYYKK..",
        "KK....KKYYKK.",
        ".......KKKKK."
    };
    for (int y = 0; y < 17; y++) {
        for (int x = 0; x < 13; x++) {
            char c = shape[y][x];
            if (c == 'K') {
                fb_put_pixel(mouse_x + x, mouse_y + y, RGB(0, 0, 0));
            } else if (c == 'Y') {
                fb_put_pixel(mouse_x + x, mouse_y + y, RGB(255, 232, 32));
            }
        }
    }
    return 1;
}

static void a11y_loupe_plot(int x, int y, int ix, int iy, int iw, int ih, u32 color)
{
    if (x >= ix && x < ix + iw && y >= iy && y < iy + ih) {
        put_pixel(x, y, color);
    }
}

static void a11y_draw_loupe(void)
{
    if (!a11y_loupe || !backbuffer || screen_w < 320u || screen_h < 200u) return;

    int src_w = A11Y_LOUPE_SRC_W;
    int src_h = A11Y_LOUPE_SRC_H;
    int dst_w = src_w * 2;
    int dst_h = src_h * 2;
    int box_w = dst_w + 4;
    int box_h = dst_h + 4;
    int box_y = screen_h >= 240u ? 36 : 32;
    int right_box_x = (int)screen_w - box_w - 8;
    int box_x = right_box_x;
    if (mouse_x >= right_box_x - 32 && mouse_y < box_y + box_h + 32) {
        box_x = 8;
    }

    int sx = mouse_x - src_w / 2;
    int sy = mouse_y - src_h / 2;
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx + src_w > (int)screen_w) sx = (int)screen_w - src_w;
    if (sy + src_h > (int)screen_h) sy = (int)screen_h - src_h;

    for (int row = 0; row < src_h; row++) {
        const u32 *src = backbuffer + (u32)(sy + row) * screen_w + (u32)sx;
        u32 *dst = a11y_loupe_buf + row * src_w;
        for (int col = 0; col < src_w; col++) {
            dst[col] = src[col] & 0x00ffffffu;
        }
    }

    int ix = box_x + 2;
    int iy = box_y + 2;
    int cl = clip_x < 0 ? 0 : clip_x;
    int ct = clip_y < 0 ? 0 : clip_y;
    int cr = clip_right > (int)screen_w ? (int)screen_w : clip_right;
    int cb = clip_bottom > (int)screen_h ? (int)screen_h : clip_bottom;

    for (int row = 0; row < src_h; row++) {
        const u32 *src = a11y_loupe_buf + row * src_w;
        int dy0 = iy + row * 2;
        for (int sub = 0; sub < 2; sub++) {
            int py = dy0 + sub;
            if (py < ct || py >= cb) continue;
            u32 *dst = backbuffer + (u32)py * screen_w;
            for (int col = 0; col < src_w; col++) {
                u32 c = src[col];
                int px0 = ix + col * 2;
                if (px0 >= cl && px0 < cr) dst[px0] = c;
                if (px0 + 1 >= cl && px0 + 1 < cr) dst[px0 + 1] = c;
            }
        }
    }

    draw_rect(box_x, box_y, box_w, box_h, RGB(0, 0, 0));
    draw_rect(box_x + 1, box_y + 1, box_w - 2, box_h - 2, RGB(255, 224, 64));

    int mx = mouse_x - sx;
    int my = mouse_y - sy;
    if (mx < 0) mx = 0;
    if (mx >= src_w) mx = src_w - 1;
    if (my < 0) my = 0;
    if (my >= src_h) my = src_h - 1;
    int cx = ix + mx * 2;
    int cy = iy + my * 2;

    for (int d = 3; d <= 8; d++) {
        a11y_loupe_plot(cx - d, cy - 1, ix, iy, dst_w, dst_h, RGB(0, 0, 0));
        a11y_loupe_plot(cx - d, cy,     ix, iy, dst_w, dst_h, RGB(255, 224, 64));
        a11y_loupe_plot(cx - d, cy + 1, ix, iy, dst_w, dst_h, RGB(0, 0, 0));

        a11y_loupe_plot(cx + d + 1, cy - 1, ix, iy, dst_w, dst_h, RGB(0, 0, 0));
        a11y_loupe_plot(cx + d + 1, cy,     ix, iy, dst_w, dst_h, RGB(255, 224, 64));
        a11y_loupe_plot(cx + d + 1, cy + 1, ix, iy, dst_w, dst_h, RGB(0, 0, 0));

        a11y_loupe_plot(cx - 1, cy - d, ix, iy, dst_w, dst_h, RGB(0, 0, 0));
        a11y_loupe_plot(cx,     cy - d, ix, iy, dst_w, dst_h, RGB(255, 224, 64));
        a11y_loupe_plot(cx + 1, cy - d, ix, iy, dst_w, dst_h, RGB(0, 0, 0));

        a11y_loupe_plot(cx - 1, cy + d + 1, ix, iy, dst_w, dst_h, RGB(0, 0, 0));
        a11y_loupe_plot(cx,     cy + d + 1, ix, iy, dst_w, dst_h, RGB(255, 224, 64));
        a11y_loupe_plot(cx + 1, cy + d + 1, ix, iy, dst_w, dst_h, RGB(0, 0, 0));
    }
}
#endif

static void a11y_print_status(void)
{
    term_println("Accessibility:");
    term_print("  contrast : "); term_println(a11y_high_contrast ? "on  (high contrast)" : "off (high contrast)");
    term_print("  cursor   : "); term_println(a11y_large_cursor ? "on  (large cursor)" : "off (large cursor)");
    term_print("  bold     : "); term_println(a11y_bold_text ? "on  (bold text)" : "off (bold text)");
    term_print("  sticky   : "); term_println(a11y_sticky_keys ? "on  (sticky keys)" : "off (sticky keys)");
    term_print("  motion   : "); term_println(a11y_reduced_motion ? "on  (reduced motion)" : "off (reduced motion)");
    term_print("  bell     : "); term_println(a11y_visual_bell ? "on  (visual bell)" : "off (visual bell)");
    term_print("  loupe    : "); term_println(a11y_loupe ? "on  (2x screen magnifier)" : "off (2x screen magnifier)");
    if (a11y_save_error) {
        term_println("  warning  : failed to save /etc/a11y.cfg");
    }
}

static void a11y_cmd(int argc, char **argv)
{
    if (argc <= 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        a11y_print_status();
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "reset")) {
        a11y_high_contrast = 0;
        a11y_large_cursor = 0;
        a11y_bold_text = 0;
        a11y_sticky_keys = 0;
        a11y_reduced_motion = 0;
        a11y_visual_bell = 0;
        a11y_loupe = 0;
        a11y_sticky_shift = 0;
        a11y_sticky_ctrl = 0;
        a11y_sticky_alt = 0;
        a11y_flash_until = 0;
        int ok = a11y_save();
#if !__STDC_HOSTED__
        damage_all();
#endif
        term_println(ok ? "Accessibility settings reset to defaults."
                        : "Accessibility settings reset for this session; saving failed.");
        return;
    }

    static const struct {
        const char *name;
        const char *label;
        int *flag;
    } opts[] = {
        {"contrast", "High contrast",  &a11y_high_contrast},
        {"cursor",   "Large cursor",   &a11y_large_cursor},
        {"bold",     "Bold text",      &a11y_bold_text},
        {"sticky",   "Sticky keys",    &a11y_sticky_keys},
        {"motion",   "Reduced motion", &a11y_reduced_motion},
        {"bell",     "Visual bell",    &a11y_visual_bell},
        {"loupe",    "Screen loupe",   &a11y_loupe}
    };

    if (argc == 2 || argc == 3) {
        for (unsigned i = 0; i < sizeof(opts) / sizeof(opts[0]); i++) {
            if (!str_eq_ci(argv[1], opts[i].name)) continue;
            int next;
            if (argc == 2) {
                next = !(*opts[i].flag);
            } else if (str_eq_ci(argv[2], "on") || str_eq_ci(argv[2], "1")) {
                next = 1;
            } else if (str_eq_ci(argv[2], "off") || str_eq_ci(argv[2], "0")) {
                next = 0;
            } else {
                break;
            }
            *opts[i].flag = next;
            if (!a11y_sticky_keys) {
                a11y_sticky_shift = 0;
                a11y_sticky_ctrl = 0;
                a11y_sticky_alt = 0;
            }
            if (!a11y_visual_bell) {
                a11y_flash_until = 0;
            }
            int ok = a11y_save();
#if !__STDC_HOSTED__
            damage_all();
#endif
            term_print(opts[i].label);
            term_print(next ? ": on" : ": off");
            term_println(ok ? "" : " (saving failed)");
            return;
        }
    }

    term_println("Usage: a11y [status | reset]");
    term_println("       a11y <contrast|cursor|bold|sticky|motion|bell|loupe> [on|off]");
}
