/* VibeUI immediate-mode widget library.
 * Depends on kernel/ui/core.inc and VibeOS kernel graphics primitives.
 * Zero static BSS storage: all widget state is passed by caller or tracked
 * in core.inc's bounded per-window control pool. */

/* ---- Internal helpers ---- */

static void vui_format_int(char *out, int cap, int value)
{
    if (cap <= 0) return;
    int pos = 0;
    u32 mag;
    if (value < 0) {
        if (pos < cap - 1) out[pos++] = '-';
        mag = (u32)(-(value + 1)) + 1u;
    } else {
        mag = (u32)value;
    }
    char digits[12];
    int n = 0;
    do {
        digits[n++] = (char)('0' + (mag % 10u));
        mag /= 10u;
    } while (mag && n < (int)sizeof(digits));
    while (n > 0 && pos < cap - 1) out[pos++] = digits[--n];
    out[pos] = 0;
}

VUI_API void vui_draw_text_fit(VuiRect r, const char *text, u32 fg, u32 bg, unsigned flags)
{
    if (!text || !*text || r.w < FONT_W || r.h <= 0) return;
    int max_chars = r.w / FONT_W;
    if (max_chars <= 0) return;

    int len = k_strlen(text);
    int ellipsis = 0;
    int draw_len = len;
    if (draw_len > max_chars) {
        if (max_chars >= 4) {
            draw_len = max_chars - 2;
            ellipsis = 1;
        } else {
            draw_len = max_chars;
        }
    }
    int total_px = (draw_len + (ellipsis ? 2 : 0)) * FONT_W;
    int x = r.x;
    if (flags & VUI_CENTER) x = r.x + (r.w - total_px) / 2;
    else if (flags & VUI_RIGHT) x = r.x + r.w - total_px;
    if (x < r.x) x = r.x;
    int y = r.y + (r.h > FONT_H ? (r.h - FONT_H) / 2 : 0);

    int saved_bold = a11y_bold_text;
    if (flags & VUI_BOLD) a11y_bold_text = 1;

    for (int i = 0; i < draw_len; i++) {
        draw_char(x + i * FONT_W, y, text[i], fg, bg);
    }
    if (ellipsis) {
        draw_char(x + draw_len * FONT_W, y, '.', fg, bg);
        draw_char(x + (draw_len + 1) * FONT_W, y, '.', fg, bg);
    }

    a11y_bold_text = saved_bold;
}

VUI_API void vui_draw_focus_ring(VuiRect r)
{
    if (r.w < 3 || r.h < 3) return;
    u32 ring = vui_color(VUI_FOCUS_RING);
    draw_rect(r.x, r.y, r.w, r.h, ring);
    if (vui_high_contrast()) {
        if (r.w >= 5 && r.h >= 5) draw_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, ring);
    } else if (r.w >= 6 && r.h >= 6) {
        u32 inner = vui_effective_theme() == VUI_DARK ? RGB(255, 255, 255) : vui_color(VUI_SURFACE);
        draw_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, glass_mix(inner, ring, 96));
    }
}

VUI_API void vui_icon(VuiRect r, int icon, u32 color)
{
    static const u16 glyphs[18][9] = {
        /* VUI_ICON_CLOSE */
        {0x000, 0x082, 0x0c6, 0x06c, 0x038, 0x06c, 0x0c6, 0x082, 0x000},
        /* VUI_ICON_CHECK */
        {0x000, 0x002, 0x006, 0x00c, 0x098, 0x0f0, 0x060, 0x020, 0x000},
        /* VUI_ICON_PLUS */
        {0x000, 0x010, 0x010, 0x010, 0x0fe, 0x010, 0x010, 0x010, 0x000},
        /* VUI_ICON_MINUS */
        {0x000, 0x000, 0x000, 0x000, 0x0fe, 0x000, 0x000, 0x000, 0x000},
        /* VUI_ICON_RIGHT */
        {0x000, 0x040, 0x060, 0x030, 0x018, 0x030, 0x060, 0x040, 0x000},
        /* VUI_ICON_LEFT */
        {0x000, 0x004, 0x00c, 0x018, 0x030, 0x018, 0x00c, 0x004, 0x000},
        /* VUI_ICON_UP */
        {0x000, 0x000, 0x010, 0x038, 0x06c, 0x0c6, 0x082, 0x000, 0x000},
        /* VUI_ICON_DOWN */
        {0x000, 0x000, 0x082, 0x0c6, 0x06c, 0x038, 0x010, 0x000, 0x000},
        /* VUI_ICON_FOLDER */
        {0x000, 0x0e0, 0x1fe, 0x102, 0x1fe, 0x1fe, 0x1fe, 0x1fe, 0x000},
        /* VUI_ICON_FILE */
        {0x0f8, 0x08c, 0x08e, 0x0b2, 0x082, 0x0ba, 0x082, 0x0fe, 0x000},
        /* VUI_ICON_SEARCH */
        {0x070, 0x088, 0x088, 0x088, 0x070, 0x008, 0x004, 0x002, 0x000},
        /* VUI_ICON_PLAY */
        {0x000, 0x040, 0x070, 0x07c, 0x07e, 0x07c, 0x070, 0x040, 0x000},
        /* VUI_ICON_PAUSE */
        {0x000, 0x0cc, 0x0cc, 0x0cc, 0x0cc, 0x0cc, 0x0cc, 0x0cc, 0x000},
        /* VUI_ICON_STOP */
        {0x000, 0x0fe, 0x0fe, 0x0fe, 0x0fe, 0x0fe, 0x0fe, 0x0fe, 0x000},
        /* VUI_ICON_MENU */
        {0x000, 0x0fe, 0x000, 0x000, 0x0fe, 0x000, 0x000, 0x0fe, 0x000},
        /* VUI_ICON_INFO */
        {0x07c, 0x092, 0x101, 0x111, 0x111, 0x111, 0x111, 0x082, 0x07c},
        /* VUI_ICON_WARN */
        {0x010, 0x028, 0x038, 0x054, 0x054, 0x092, 0x082, 0x111, 0x1ff},
        /* VUI_ICON_ALERT */
        {0x07c, 0x0ee, 0x1ef, 0x1ef, 0x1ef, 0x1ff, 0x1ef, 0x0fe, 0x07c}
    };
    if (icon < 0 || icon >= 18 || r.w < 5 || r.h < 5) return;
    int ox = r.x + (r.w - 9) / 2;
    int oy = r.y + (r.h - 9) / 2;
    const u16 *rows = glyphs[icon];
    for (int y = 0; y < 9; y++) {
        u16 bits = rows[y];
        if (!bits) continue;
        int py = oy + y;
        if (py < r.y || py >= r.y + r.h) continue;
        for (int x = 0; x < 9; x++) {
            if (bits & (0x100u >> x)) {
                int px = ox + x;
                if (px >= r.x && px < r.x + r.w) put_pixel(px, py, color);
            }
        }
    }
}

/* ---- Containers & chrome ---- */

VUI_API void vui_panel_tinted(VuiRect r, u32 bg, u32 border, unsigned flags)
{
    if (vui_rect_empty(r)) return;
    int hc = vui_high_contrast();
    if ((flags & VUI_GLASS) && !hc) {
        glass_panel(r.x, r.y, r.w, r.h, 6, 6, bg, 188);
        return;
    }
    fill_rect(r.x, r.y, r.w, r.h, bg);
    if (!(flags & VUI_FLAT) || hc) {
        draw_rect(r.x, r.y, r.w, r.h, border);
        if (hc && (flags & VUI_ACTIVE) && r.w >= 4 && r.h >= 4) {
            draw_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, border);
        } else if (!hc && r.w >= 4 && r.h >= 4) {
            int theme = vui_effective_theme();
            u32 hilite = theme == VUI_DARK ? ui_shade(bg, 14) : ui_shade(bg, 18);
            fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, hilite);
        }
    }
}

VUI_API void vui_panel(VuiRect r, unsigned flags)
{
    if (vui_rect_empty(r)) return;
    u32 bg = (flags & VUI_GLASS) && !vui_high_contrast()
                 ? RGB(16, 30, 56)
                 : vui_color((flags & VUI_ACTIVE) ? VUI_SURFACE_ALT : VUI_BG);
    u32 border = vui_color((flags & VUI_ACTIVE) ? VUI_ACCENT : VUI_BORDER);
    vui_panel_tinted(r, bg, border, flags);
}

VUI_API VuiRect vui_card(VuiRect r, const char *title, unsigned flags)
{
    if (vui_rect_empty(r)) return vui_rect(r.x, r.y, 0, 0);
    int hc = vui_high_contrast();
    int theme = vui_effective_theme();
    u32 bg = vui_color(VUI_SURFACE);
    u32 border = vui_color((flags & VUI_ACTIVE) ? VUI_ACCENT : VUI_BORDER);

    if ((flags & VUI_GLASS) && !hc) {
        glass_panel(r.x, r.y, r.w, r.h, 8, 8, RGB(14, 28, 54), 192);
    } else {
        fill_rect(r.x, r.y, r.w, r.h, bg);
        draw_rect(r.x, r.y, r.w, r.h, border);
        if (hc) {
            if ((flags & VUI_ACTIVE) && r.w >= 4 && r.h >= 4) {
                draw_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, border);
            }
        } else if (r.w >= 4 && r.h >= 4) {
            if (theme == VUI_LIGHT) {
                fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, RGB(255, 255, 255));
                fill_rect(r.x + 1, r.y + r.h - 2, r.w - 2, 1, RGB(228, 234, 238));
            } else {
                fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ui_shade(bg, 16));
                fill_rect(r.x + 1, r.y + r.h - 2, r.w - 2, 1, ui_shade(bg, -12));
            }
        }
    }

    VuiRect inner = vui_inset(r, 8, 8);
    if (title && *title && r.h >= 28) {
        int hdr_h = 22;
        u32 hdr_fg = ((flags & VUI_GLASS) && !hc) ? RGB(255, 255, 255) : vui_color(VUI_TEXT);
        VuiRect hr = vui_rect(r.x + 8, r.y + 4, vui_max(0, r.w - 16), hdr_h);
        vui_draw_text_fit(hr, title, hdr_fg, GLASS_TEXT, VUI_BOLD);
        int sep_y = r.y + hdr_h + 5;
        if (sep_y < r.y + r.h - 2) {
            if ((flags & VUI_GLASS) && !hc) {
                glass_span(r.x + 8, sep_y, vui_max(0, r.w - 16), 0xcde7ff, 56);
            } else {
                fill_rect(r.x + 6, sep_y, vui_max(0, r.w - 12), 1, vui_color(VUI_BORDER));
            }
        }
        inner = vui_pad(r, 8, hdr_h + 10, 8, 8);
    }
    return inner;
}

VUI_API void vui_header(VuiRect r, const char *title, const char *subtitle, unsigned flags)
{
    if (vui_rect_empty(r)) return;
    int hc = vui_high_contrast();
    u32 accent = vui_color(VUI_ACCENT);
    u32 bg = vui_color(VUI_SURFACE_ALT);
    u32 border = vui_color(VUI_BORDER);
    u32 fg = vui_color(VUI_TEXT);
    u32 sub_fg = vui_color(VUI_MUTED);

    if ((flags & VUI_GLASS) && !hc) {
        glass_panel(r.x, r.y, r.w, r.h, 4, 4, RGB(18, 36, 62), 176);
        fg = RGB(255, 255, 255);
        sub_fg = 0xc8def4;
    } else if (!(flags & VUI_FLAT)) {
        fill_rect(r.x, r.y, r.w, r.h, bg);
        fill_rect(r.x, r.y + r.h - 1, r.w, 1, border);
    }

    if (r.w >= 6) fill_rect(r.x, r.y, 3, r.h, accent);

    VuiRect text_r = vui_pad(r, 9, 2, 8, 2);
    if (subtitle && *subtitle && text_r.w > 12 * FONT_W) {
        int sub_w = vui_min(k_strlen(subtitle) * FONT_W + 4, text_r.w / 2);
        VuiRect left_r = vui_rect(text_r.x, text_r.y, text_r.w - sub_w - 6, text_r.h);
        VuiRect right_r = vui_rect(text_r.x + text_r.w - sub_w, text_r.y, sub_w, text_r.h);
        vui_draw_text_fit(left_r, title, fg, GLASS_TEXT, flags | VUI_BOLD);
        vui_draw_text_fit(right_r, subtitle, sub_fg, GLASS_TEXT, VUI_RIGHT);
    } else {
        vui_draw_text_fit(text_r, title, fg, GLASS_TEXT, flags | VUI_BOLD);
    }
}

VUI_API void vui_separator(VuiRect r, unsigned flags)
{
    if (vui_rect_empty(r)) return;
    u32 line = vui_color(VUI_BORDER);
    int light = vui_effective_theme() == VUI_LIGHT && !(flags & VUI_FLAT);
    if (r.w >= r.h) {
        int y = r.y + r.h / 2;
        fill_rect(r.x, y, r.w, 1, line);
        if (light && y + 1 < r.y + r.h) fill_rect(r.x, y + 1, r.w, 1, RGB(255, 255, 255));
    } else {
        int x = r.x + r.w / 2;
        fill_rect(x, r.y, 1, r.h, line);
        if (light && x + 1 < r.x + r.w) fill_rect(x + 1, r.y, 1, r.h, RGB(255, 255, 255));
    }
}

VUI_API int vui_badge(VuiRect r, const char *text, unsigned role, unsigned flags)
{
    if (!text) text = "";
    int hc = vui_high_contrast();
    int auto_w = k_strlen(text) * FONT_W + 12;
    int w = r.w > 0 ? r.w : auto_w;
    int h = r.h > 0 ? r.h : 16;
    if (w <= 0 || h <= 0) return 0;

    unsigned eff_role = role;
    if (eff_role == 0 || eff_role >= VUI_ROLE_COUNT) {
        eff_role = (flags & (VUI_ACTIVE | VUI_PRIMARY)) ? VUI_ACCENT : VUI_SURFACE_ALT;
    }
    u32 bg = vui_color(eff_role);
    if (!hc && vui_effective_theme() == VUI_DARK &&
        (eff_role == VUI_DANGER || eff_role == VUI_SUCCESS || eff_role == VUI_WARNING)) {
        bg = ui_shade(bg, -64);
    }
    u32 fg = (eff_role == VUI_ACCENT) ? vui_color(VUI_ON_ACCENT) : vui_text_on(bg);
    u32 border = hc ? vui_color(VUI_BORDER) : ui_shade(bg, -24);

    if ((flags & VUI_GLASS) && !hc) {
        glass_button(r.x, r.y, w, h, h / 2, bg, 212);
    } else {
        fill_rect(r.x, r.y, w, h, bg);
        if (!(flags & VUI_FLAT) || hc) draw_rect(r.x, r.y, w, h, border);
    }
    VuiRect tr = vui_rect(r.x + 4, r.y, vui_max(0, w - 8), h);
    vui_draw_text_fit(tr, text, fg, GLASS_TEXT, flags | VUI_CENTER);
    return w;
}

VUI_API void vui_label_role(VuiRect r, const char *text, unsigned role, unsigned flags)
{
    if (vui_rect_empty(r) || !text || !*text) return;
    u32 fg = (flags & VUI_DISABLED) ? vui_color(VUI_MUTED) : vui_color(role);
    vui_draw_text_fit(r, text, fg, GLASS_TEXT, flags);
}

VUI_API void vui_label(VuiRect r, const char *text, unsigned flags)
{
    unsigned role = (flags & VUI_DISABLED) ? VUI_MUTED
                  : (flags & (VUI_ACTIVE | VUI_PRIMARY)) ? VUI_ACCENT
                  : (flags & VUI_DESTRUCTIVE) ? VUI_DANGER
                  : VUI_TEXT;
    vui_label_role(r, text, role, flags);
}

/* ---- Buttons ---- */

VUI_API int vui_icon_button(int id, VuiRect r, int icon, const char *label, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    unsigned st = vui_register_ex(id, r, r, flags, VUI_ACTION, 0, 0, 1, 0);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int primary = (st & (VUI_PRIMARY | VUI_ACTIVE)) != 0;
    int danger = (st & VUI_DESTRUCTIVE) != 0;
    int flat = (st & VUI_FLAT) != 0;
    int hc = vui_high_contrast();
    int theme = vui_effective_theme();

    u32 bg, fg, border;
    if (disabled) {
        bg = vui_color(VUI_SURFACE_ALT);
        fg = vui_color(VUI_MUTED);
        border = vui_color(VUI_BORDER);
    } else if (danger) {
        u32 base = hc ? vui_color(VUI_DANGER) : RGB(186, 44, 54);
        bg = pressed ? ui_shade(base, -26) : hovered ? ui_shade(base, 18) : base;
        fg = hc ? RGB(0, 0, 0) : RGB(255, 255, 255);
        border = hc ? RGB(255, 255, 255) : ui_shade(base, -32);
    } else if (primary) {
        u32 base = vui_color(VUI_ACCENT);
        bg = pressed ? ui_shade(base, -24) : hovered ? ui_shade(base, 18) : base;
        fg = vui_color(VUI_ON_ACCENT);
        border = hc ? RGB(255, 255, 255) : ui_shade(base, -30);
    } else if (flat) {
        bg = pressed ? ui_shade(vui_color(VUI_HIGHLIGHT), -14)
           : hovered ? vui_color(VUI_HIGHLIGHT)
           : vui_color(VUI_BG);
        fg = vui_color(VUI_TEXT);
        border = (hovered || pressed || hc) ? vui_color(VUI_BORDER) : bg;
    } else {
        u32 surf = vui_color(VUI_SURFACE);
        bg = pressed ? ui_shade(surf, theme == VUI_DARK ? -14 : -22)
           : hovered ? vui_color(VUI_HIGHLIGHT)
           : surf;
        fg = vui_color(VUI_TEXT);
        border = (hovered || pressed) ? vui_color(VUI_ACCENT) : vui_color(VUI_BORDER);
    }

    if ((st & VUI_GLASS) && !hc) {
        u32 tint = disabled ? 0x607080 : (primary || danger) ? bg : 0xcde1f8;
        unsigned alpha = disabled ? 32 : (primary || danger) ? (pressed ? 245 : hovered ? 236 : 215)
                                                             : (pressed ? 112 : hovered ? 84 : 48);
        glass_button(r.x, r.y, r.w, r.h, 6, tint, alpha);
        if (!disabled && !primary && !danger) fg = RGB(255, 255, 255);
    } else if (!flat || hovered || pressed || hc) {
        fill_rect(r.x, r.y, r.w, r.h, bg);
        draw_rect(r.x, r.y, r.w, r.h, border);
        if (!hc && !disabled && !pressed && r.w >= 4 && r.h >= 4) {
            fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ui_shade(bg, 20));
        }
    }

    int dy = pressed ? 1 : 0;
    int has_icon = (icon >= 0);
    int has_label = (label && *label);
    if (has_icon && has_label) {
        int tw = k_strlen(label) * FONT_W;
        int total_w = 11 + 4 + tw;
        int start_x = r.x + vui_max(6, (r.w - total_w) / 2);
        vui_icon(vui_rect(start_x, r.y + dy, 11, r.h), icon, fg);
        VuiRect lr = vui_rect(start_x + 15, r.y + dy, vui_max(0, r.x + r.w - (start_x + 15) - 4), r.h);
        vui_draw_text_fit(lr, label, fg, GLASS_TEXT,
                          (st & ~(VUI_CENTER | VUI_RIGHT)) | (primary ? VUI_BOLD : 0));
    } else if (has_icon) {
        vui_icon(vui_rect(r.x, r.y + dy, r.w, r.h), icon, fg);
    } else if (has_label) {
        VuiRect lr = vui_rect(r.x + 6, r.y + dy, vui_max(0, r.w - 12), r.h);
        unsigned tflags = st;
        if (!(tflags & VUI_RIGHT)) tflags |= VUI_CENTER;
        if (primary) tflags |= VUI_BOLD;
        vui_draw_text_fit(lr, label, fg, GLASS_TEXT, tflags);
    }

    if (focused) vui_draw_focus_ring(r);

    if (!disabled && id > 0 && vui_owner >= 0 &&
        vui_consume_event(vui_owner, id, VUI_CLICK, NULL)) {
        return 1;
    }
    return 0;
}

VUI_API int vui_button(int id, VuiRect r, const char *label, unsigned flags)
{
    return vui_icon_button(id, r, VUI_ICON_NONE, label, flags);
}

/* ---- Toggle switch & checkbox ---- */

VUI_API int vui_toggle(int id, VuiRect r, const char *label, int *on, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    int val = (on && *on) ? 1 : 0;
    int changed = 0;
    if (!(flags & VUI_DISABLED) && id > 0 && vui_owner >= 0) {
        VuiEvent ev;
        if (vui_consume_event(vui_owner, id, VUI_CHANGE, &ev)) {
            val = ev.value ? 1 : 0;
            if (on) *on = val;
            changed = 1;
            vui_consume_event(vui_owner, id, VUI_CLICK, NULL);
        }
    }

    unsigned st = vui_register_ex(id, r, r, flags, VUI_SWITCH, val, 0, 1, 0);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int hc = vui_high_contrast();

    if (hovered && !(st & VUI_FLAT)) {
        fill_rect(r.x, r.y, r.w, r.h, vui_color(VUI_HIGHLIGHT));
    }

    int pill_w = 34, pill_h = 16;
    int px = (label && *label) ? (r.x + r.w - pill_w - 4) : (r.x + (r.w - pill_w) / 2);
    int py = r.y + (r.h - pill_h) / 2;
    if (px < r.x) px = r.x;

    if (label && *label && px > r.x + 8) {
        VuiRect lr = vui_rect(r.x + 4, r.y, px - r.x - 8, r.h);
        vui_draw_text_fit(lr, label, vui_color(disabled ? VUI_MUTED : VUI_TEXT), GLASS_TEXT, st);
    }

    u32 track;
    if (disabled) track = vui_color(VUI_BORDER);
    else if (val) track = pressed ? ui_shade(vui_color(VUI_ACCENT), -20) : vui_color(VUI_ACCENT);
    else track = hc ? RGB(0, 0, 0) : vui_color(VUI_BORDER);

    u32 track_border = hc ? vui_color(VUI_BORDER) : ui_shade(track, -26);
    fill_rect(px, py + 2, pill_w, 12, track);
    draw_rect(px, py + 2, pill_w, 12, track_border);

    int kx = val ? (px + pill_w - 14) : px;
    u32 knob = disabled ? vui_color(VUI_SURFACE_ALT)
             : (hc && val) ? RGB(0, 0, 0)
             : RGB(255, 255, 255);
    u32 knob_border = hc ? RGB(255, 255, 255)
                    : (hovered || pressed) ? vui_color(VUI_ACCENT)
                    : vui_color(VUI_BORDER);
    fill_rect(kx, py, 14, pill_h, knob);
    draw_rect(kx, py, 14, pill_h, knob_border);

    if (focused) vui_draw_focus_ring(r);
    return changed;
}

VUI_API int vui_checkbox(int id, VuiRect r, const char *label, int *checked, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    int val = (checked && *checked) ? 1 : 0;
    int changed = 0;
    if (!(flags & VUI_DISABLED) && id > 0 && vui_owner >= 0) {
        VuiEvent ev;
        if (vui_consume_event(vui_owner, id, VUI_CHANGE, &ev)) {
            val = ev.value ? 1 : 0;
            if (checked) *checked = val;
            changed = 1;
            vui_consume_event(vui_owner, id, VUI_CLICK, NULL);
        }
    }

    unsigned st = vui_register_ex(id, r, r, flags, VUI_SWITCH, val, 0, 1, 0);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int hc = vui_high_contrast();

    if (hovered && !(st & VUI_FLAT)) {
        fill_rect(r.x, r.y, r.w, r.h, vui_color(VUI_HIGHLIGHT));
    }

    int box = 14;
    int bx = r.x + 4;
    int by = r.y + (r.h - box) / 2;
    u32 fill = disabled ? vui_color(VUI_SURFACE_ALT)
             : val ? (pressed ? ui_shade(vui_color(VUI_ACCENT), -20) : vui_color(VUI_ACCENT))
             : vui_color(VUI_SURFACE);
    u32 border = disabled ? vui_color(VUI_BORDER)
               : (val || hovered || pressed) ? (hc ? RGB(255, 255, 255) : vui_color(VUI_ACCENT))
               : vui_color(VUI_BORDER);

    fill_rect(bx, by, box, box, fill);
    draw_rect(bx, by, box, box, border);
    if (val) {
        u32 mark = disabled ? vui_color(VUI_MUTED) : vui_color(VUI_ON_ACCENT);
        vui_icon(vui_rect(bx, by, box, box), VUI_ICON_CHECK, mark);
    }

    if (label && *label && r.w > box + 12) {
        VuiRect lr = vui_rect(bx + box + 6, r.y, r.x + r.w - (bx + box + 10), r.h);
        vui_draw_text_fit(lr, label, vui_color(disabled ? VUI_MUTED : VUI_TEXT), GLASS_TEXT, st);
    }

    if (focused) vui_draw_focus_ring(r);
    return changed;
}

/* ---- Slider (click, drag with capture, Left/Right/Home/End/PgUp/PgDn) ---- */

VUI_API int vui_slider(int id, VuiRect r, const char *label, int *value,
                       int min, int max, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    if (max < min) { int t = min; min = max; max = t; }
    int val = value ? vui_clamp(*value, min, max) : min;
    int changed = 0;

    if (!(flags & VUI_DISABLED) && id > 0 && vui_owner >= 0) {
        VuiEvent ev;
        if (vui_consume_event(vui_owner, id, VUI_CHANGE, &ev)) {
            int nv = vui_clamp(ev.value, min, max);
            if (!value || nv != *value) changed = 1;
            val = nv;
            if (value) *value = nv;
        }
    }

    int thumb_w = 12;
    int thumb_h = 16;
    int stacked = (label && *label && r.h >= 30);
    VuiRect track_area;
    if (stacked) {
        track_area = vui_rect(r.x + 4, r.y + FONT_H + 4, vui_max(0, r.w - 8),
                              vui_max(12, r.h - FONT_H - 6));
    } else if (label && *label && r.w >= 120) {
        int lw = vui_min(k_strlen(label) * FONT_W + 8, r.w / 2);
        track_area = vui_rect(r.x + lw + 4, r.y, vui_max(0, r.w - lw - 8), r.h);
    } else {
        track_area = vui_rect(r.x + 4, r.y, vui_max(0, r.w - 8), r.h);
    }

    VuiRect active_track = vui_rect(track_area.x + thumb_w / 2, track_area.y,
                                    vui_max(2, track_area.w - thumb_w), track_area.h);
    unsigned st = vui_register_ex(id, r, active_track, flags, VUI_RANGE, val, min, max, 0);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int hc = vui_high_contrast();

    if (label && *label) {
        u32 lfg = vui_color(disabled ? VUI_MUTED : VUI_TEXT);
        if (stacked) {
            char vbuf[16];
            vui_format_int(vbuf, (int)sizeof(vbuf), val);
            int vw = k_strlen(vbuf) * FONT_W + 4;
            vui_draw_text_fit(vui_rect(r.x + 4, r.y + 1, vui_max(0, r.w - vw - 10), FONT_H + 2),
                              label, lfg, GLASS_TEXT, st & ~VUI_RIGHT);
            vui_draw_text_fit(vui_rect(r.x + r.w - vw - 4, r.y + 1, vw, FONT_H + 2),
                              vbuf, vui_color(disabled ? VUI_MUTED : VUI_ACCENT), GLASS_TEXT,
                              VUI_RIGHT | VUI_BOLD);
        } else if (track_area.x > r.x + 8) {
            vui_draw_text_fit(vui_rect(r.x + 4, r.y, track_area.x - r.x - 8, r.h),
                              label, lfg, GLASS_TEXT, st);
        }
    }

    int groove_h = 6;
    int gy = track_area.y + (track_area.h - groove_h) / 2;
    u32 groove_bg = hc ? RGB(0, 0, 0) : vui_color(VUI_SURFACE_ALT);
    u32 groove_bd = vui_color(VUI_BORDER);
    u32 fill_col = disabled ? vui_color(VUI_MUTED) : vui_color(VUI_ACCENT);

    fill_rect(track_area.x, gy, track_area.w, groove_h, groove_bg);
    draw_rect(track_area.x, gy, track_area.w, groove_h, groove_bd);

    int span = max - min;
    int travel = vui_max(0, track_area.w - thumb_w);
    int rel = 0;
    if (span > 0 && travel > 0) {
        int off = val - min;
        if ((u32)span <= 1000000u) rel = (off * travel + span / 2) / span;
        else rel = off / vui_max(1, span / travel);
        rel = vui_clamp(rel, 0, travel);
    }

    int fill_w = rel + thumb_w / 2;
    if (fill_w > 1 && track_area.w > 2) {
        fill_rect(track_area.x + 1, gy + 1, vui_min(fill_w, track_area.w - 2), groove_h - 2, fill_col);
    }

    int tx = track_area.x + rel;
    int th = vui_min(thumb_h, vui_max(10, track_area.h - 2));
    int ty = track_area.y + (track_area.h - th) / 2;
    u32 thumb_bg = disabled ? vui_color(VUI_SURFACE_ALT)
                 : pressed ? vui_color(VUI_ACCENT)
                 : hovered ? vui_color(VUI_HIGHLIGHT)
                 : vui_color(VUI_SURFACE);
    u32 thumb_bd = disabled ? vui_color(VUI_BORDER)
                 : (pressed || hovered || focused || hc) ? vui_color(VUI_ACCENT)
                 : vui_color(VUI_BORDER);
    fill_rect(tx, ty, thumb_w, th, thumb_bg);
    draw_rect(tx, ty, thumb_w, th, thumb_bd);
    if (!disabled && thumb_w >= 8 && th >= 8) {
        u32 grip = pressed ? vui_color(VUI_ON_ACCENT) : thumb_bd;
        fill_rect(tx + thumb_w / 2 - 1, ty + 3, 2, th - 6, grip);
    }

    if (focused) vui_draw_focus_ring(r);
    return changed;
}

/* ---- Progress bar ---- */

VUI_API void vui_progress(VuiRect r, int value, int max, const char *label, unsigned flags)
{
    if (vui_rect_empty(r)) return;
    if (max <= 0) max = 100;
    int clamped = vui_clamp(value, 0, max);
    int hc = vui_high_contrast();

    u32 track_bg = hc ? RGB(0, 0, 0) : vui_color(VUI_SURFACE_ALT);
    u32 border = vui_color(VUI_BORDER);
    u32 fill_col = (flags & VUI_DESTRUCTIVE) ? vui_color(VUI_DANGER)
                 : (flags & VUI_TONE_SUCCESS) ? vui_color(VUI_SUCCESS)
                 : (flags & VUI_TONE_WARN) ? vui_color(VUI_WARNING)
                 : vui_color(VUI_ACCENT);

    fill_rect(r.x, r.y, r.w, r.h, track_bg);
    draw_rect(r.x, r.y, r.w, r.h, border);

    int inner_w = vui_max(0, r.w - 2);
    int inner_h = vui_max(0, r.h - 2);
    int fill_w = 0;
    if (inner_w > 0 && clamped > 0) {
        if ((u32)max <= 1000000u) fill_w = (inner_w * clamped + max / 2) / max;
        else fill_w = clamped / vui_max(1, max / inner_w);
        fill_w = vui_clamp(fill_w, 0, inner_w);
    }
    if (fill_w > 0 && inner_h > 0) {
        fill_rect(r.x + 1, r.y + 1, fill_w, inner_h, fill_col);
        if (!hc && inner_h >= 4) {
            fill_rect(r.x + 1, r.y + 1, fill_w, 1, ui_shade(fill_col, 24));
        }
    }

    char pct_buf[16];
    const char *text = label;
    if ((!text || !*text) && (flags & VUI_SHOW_VALUE)) {
        int pct = ((u32)max <= 1000000u) ? (clamped * 100 + max / 2) / max
                                         : clamped / vui_max(1, max / 100);
        vui_format_int(pct_buf, (int)sizeof(pct_buf) - 1, vui_clamp(pct, 0, 100));
        int l = k_strlen(pct_buf);
        if (l < (int)sizeof(pct_buf) - 1) {
            pct_buf[l] = '%';
            pct_buf[l + 1] = 0;
        }
        text = pct_buf;
    }

    if (text && *text && r.h >= FONT_H) {
        u32 fg = (fill_w > inner_w / 2) ? vui_text_on(fill_col) : vui_color(VUI_TEXT);
        vui_draw_text_fit(vui_inset(r, 4, 0), text, fg, GLASS_TEXT, VUI_CENTER | VUI_BOLD);
    }
}

/* ---- Tab & Tab bar ---- */

VUI_API int vui_tab(int id, VuiRect r, const char *label, int selected, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    unsigned reg_flags = flags | (selected ? VUI_ACTIVE : 0);
    unsigned st = vui_register_ex(id, r, r, reg_flags, VUI_TAB_CTRL, selected ? 1 : 0, 0, 1, 0);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int hc = vui_high_contrast();

    u32 accent = vui_color(VUI_ACCENT);
    u32 bg, fg;
    if (disabled) {
        bg = vui_color(VUI_SURFACE_ALT);
        fg = vui_color(VUI_MUTED);
    } else if (selected) {
        bg = hc ? accent : vui_color(VUI_SURFACE);
        fg = hc ? vui_color(VUI_ON_ACCENT) : vui_color(VUI_TEXT);
    } else {
        bg = (hovered || pressed) ? vui_color(VUI_HIGHLIGHT) : vui_color(VUI_SURFACE_ALT);
        fg = hovered ? vui_color(VUI_TEXT) : vui_color(VUI_MUTED);
    }

    if ((st & VUI_GLASS) && !hc) {
        glass_button(r.x, r.y, r.w, r.h, 5, selected ? accent : 0xcde1f8,
                     selected ? 216 : hovered ? 88 : 40);
        fg = RGB(255, 255, 255);
    } else {
        fill_rect(r.x, r.y, r.w, r.h, bg);
        if (selected) {
            if (hc) {
                draw_rect(r.x, r.y, r.w, r.h, vui_color(VUI_BORDER));
            } else {
                draw_rect(r.x, r.y, r.w, r.h, vui_color(VUI_BORDER));
                fill_rect(r.x + 1, r.y + r.h - 1, vui_max(0, r.w - 2), 1, bg);
                fill_rect(r.x, r.y, r.w, 2, accent);
            }
        } else {
            fill_rect(r.x, r.y + r.h - 1, r.w, 1, vui_color(VUI_BORDER));
        }
    }

    VuiRect lr = vui_rect(r.x + 4, r.y + (pressed ? 1 : 0), vui_max(0, r.w - 8), r.h);
    vui_draw_text_fit(lr, label, fg, GLASS_TEXT, VUI_CENTER | (selected ? VUI_BOLD : 0));

    if (focused) vui_draw_focus_ring(r);

    if (!disabled && id > 0 && vui_owner >= 0 &&
        vui_consume_event(vui_owner, id, VUI_CLICK, NULL)) {
        return 1;
    }
    return 0;
}

VUI_API int vui_tab_bar(int id_base, VuiRect r, const char *const *labels,
                        int count, int *active, unsigned flags)
{
    if (vui_rect_empty(r) || !labels || count <= 0) return 0;
    int cur = active ? vui_clamp(*active, 0, count - 1) : 0;
    int changed = 0;

    if (!(flags & VUI_GLASS) && !vui_high_contrast()) {
        fill_rect(r.x, r.y, r.w, r.h, vui_color(VUI_SURFACE_ALT));
        fill_rect(r.x, r.y + r.h - 1, r.w, 1, vui_color(VUI_BORDER));
    }

    VuiLayout row = vui_row(r, 2);
    for (int i = 0; i < count; i++) {
        VuiRect cell = vui_flex(&row, count - i);
        int tid = id_base > 0 ? (id_base + i) : 0;
        if (vui_tab(tid, cell, labels[i], i == cur, flags)) {
            if (i != cur) {
                cur = i;
                if (active) *active = i;
                changed = 1;
            }
        }
    }
    return changed;
}

/* ---- Selectable list row ---- */

VUI_API int vui_list_row(int id, VuiRect r, const char *primary, const char *secondary,
                         int icon, int selected, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    unsigned st = vui_register_ex(id, r, r, flags | (selected ? VUI_ACTIVE : 0),
                                  VUI_LIST_CTRL, selected ? 1 : 0, 0, 1, 0);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int hc = vui_high_contrast();

    u32 bg, fg, sub_fg, icon_col;
    if (disabled) {
        bg = vui_color((st & VUI_STRIPED) ? VUI_SURFACE_ALT : VUI_SURFACE);
        fg = vui_color(VUI_MUTED);
        sub_fg = fg;
        icon_col = fg;
    } else if (selected) {
        if (st & VUI_FLAT) {
            bg = vui_color(VUI_HIGHLIGHT);
            fg = vui_color(VUI_TEXT);
            sub_fg = vui_color(VUI_MUTED);
            icon_col = vui_color(VUI_ACCENT);
        } else {
            bg = pressed ? ui_shade(vui_color(VUI_ACCENT), -18) : vui_color(VUI_ACCENT);
            fg = vui_color(VUI_ON_ACCENT);
            sub_fg = hc ? fg : glass_mix(fg, bg, 48);
            icon_col = fg;
        }
    } else if (hovered || pressed) {
        bg = pressed ? ui_shade(vui_color(VUI_HIGHLIGHT), -12) : vui_color(VUI_HIGHLIGHT);
        fg = vui_color(VUI_TEXT);
        sub_fg = vui_color(VUI_MUTED);
        icon_col = vui_color(VUI_ACCENT);
    } else {
        bg = vui_color((st & VUI_STRIPED) ? VUI_SURFACE_ALT : VUI_SURFACE);
        fg = vui_color(VUI_TEXT);
        sub_fg = vui_color(VUI_MUTED);
        icon_col = vui_color(VUI_ACCENT);
    }

    fill_rect(r.x, r.y, r.w, r.h, bg);
    if (selected && (st & VUI_FLAT) && r.w >= 4) {
        fill_rect(r.x, r.y, 3, r.h, vui_color(VUI_ACCENT));
    }
    if (hc && selected) draw_rect(r.x, r.y, r.w, r.h, vui_color(VUI_BORDER));

    int lx = r.x + 6;
    if (icon >= 0 && r.w >= 24) {
        vui_icon(vui_rect(lx, r.y, 12, r.h), icon, icon_col);
        lx += 16;
    }

    int right_edge = r.x + r.w - 6;
    if (secondary && *secondary && right_edge - lx >= 10 * FONT_W) {
        int sw = vui_min(k_strlen(secondary) * FONT_W + 4, (right_edge - lx) / 2);
        VuiRect sr = vui_rect(right_edge - sw, r.y, sw, r.h);
        vui_draw_text_fit(sr, secondary, sub_fg, GLASS_TEXT, VUI_RIGHT);
        right_edge -= sw + 6;
    }

    if (primary && *primary && right_edge > lx) {
        vui_draw_text_fit(vui_rect(lx, r.y, right_edge - lx, r.h), primary, fg, GLASS_TEXT,
                          (st & ~(VUI_CENTER | VUI_RIGHT)) | (selected ? VUI_BOLD : 0));
    }

    if (focused) vui_draw_focus_ring(r);

    if (!disabled && id > 0 && vui_owner >= 0 &&
        vui_consume_event(vui_owner, id, VUI_CLICK, NULL)) {
        return 1;
    }
    return 0;
}

/* ---- Scrollbar (integrated with VuiScroll / scroll.inc metrics) ---- */

VUI_API int vui_scrollbar(int id, VuiRect r, int total, int visible, int *offset, unsigned flags)
{
    if (vui_rect_empty(r) || r.w < 4 || r.h < 4) return 0;
    int vert = (flags & VUI_HORIZONTAL_BAR) ? 0 : (r.h >= r.w);
    int cur = offset ? vui_scroll_clamp(*offset, total, visible) : 0;
    int changed = 0;

    if (!(flags & VUI_DISABLED) && id > 0 && vui_owner >= 0) {
        VuiEvent ev;
        if (vui_consume_event(vui_owner, id, VUI_CHANGE, &ev)) {
            int nv = vui_scroll_clamp(ev.value, total, visible);
            if (!offset || nv != *offset) changed = 1;
            cur = nv;
            if (offset) *offset = nv;
        }
    }

    VuiRect track = vui_inset(r, 1, 1);
    u8 cflags = vert ? VUI_CTRL_VERT : 0;
    unsigned st = vui_register_ex(id, r, track, flags, VUI_SCROLL_CTRL,
                                  cur, visible, total, cflags);
    int disabled = (st & VUI_DISABLED) != 0 || total <= visible || visible <= 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int pressed = !disabled && (st & VUI_PRESSED) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;
    int hc = vui_high_contrast();

    u32 track_bg = hc ? RGB(0, 0, 0) : vui_color(VUI_SURFACE_ALT);
    u32 track_bd = vui_color(VUI_BORDER);
    fill_rect(r.x, r.y, r.w, r.h, track_bg);
    if (!(st & VUI_FLAT) || hc) draw_rect(r.x, r.y, r.w, r.h, track_bd);

    int track_len = vert ? track.h : track.w;
    if (track_len <= 2) return changed;

    int tpos = 0, tlen = 0;
    vui_scroll_thumb(track_len, total, visible, cur, 16, &tpos, &tlen);

    u32 thumb_bg;
    if (disabled) thumb_bg = hc ? RGB(40, 40, 40) : vui_color(VUI_BORDER);
    else if (pressed) thumb_bg = vui_color(VUI_ACCENT);
    else if (hovered) thumb_bg = hc ? vui_color(VUI_ACCENT) : ui_shade(vui_color(VUI_MUTED), -12);
    else thumb_bg = hc ? RGB(255, 255, 255) : vui_color(VUI_MUTED);

    VuiRect thumb = vert
        ? vui_rect(track.x + 1, track.y + tpos, vui_max(2, track.w - 2), tlen)
        : vui_rect(track.x + tpos, track.y + 1, tlen, vui_max(2, track.h - 2));

    fill_rect(thumb.x, thumb.y, thumb.w, thumb.h, thumb_bg);
    if (hc) {
        draw_rect(thumb.x, thumb.y, thumb.w, thumb.h,
                  (pressed || hovered) ? RGB(255, 255, 255) : vui_color(VUI_BORDER));
    } else if (!disabled && thumb.w >= 4 && thumb.h >= 6) {
        fill_rect(thumb.x, thumb.y, thumb.w, 1, ui_shade(thumb_bg, 26));
    }

    if (focused) vui_draw_focus_ring(r);
    return changed;
}

VUI_API int vui_scrollbar_metrics(int id, VuiRect r, VuiScroll *sc, unsigned flags)
{
    if (!sc) return 0;
    return vui_scrollbar(id, r, sc->total, sc->visible, &sc->offset, flags);
}

/* ---- Single-line text input box ---- */

VUI_API int vui_input_apply_key(int key, char *buf, int cap, int *cursor, unsigned flags)
{
    if (!buf || cap <= 1 || !key) return VUI_INPUT_NONE;
    buf[cap - 1] = 0;
    int len = k_strlen(buf);
    int cur = cursor ? vui_clamp(*cursor, 0, len) : len;
    int readonly = (flags & (VUI_READONLY | VUI_DISABLED)) != 0;

    if (key == KEY_ENTER) {
        if (cursor) *cursor = cur;
        return VUI_INPUT_SUBMIT;
    }
    if (key == KEY_LEFT) {
        if (cur > 0) cur--;
        if (cursor) *cursor = cur;
        return VUI_INPUT_NONE;
    }
    if (key == KEY_RIGHT) {
        if (cur < len) cur++;
        if (cursor) *cursor = cur;
        return VUI_INPUT_NONE;
    }
    if (key == KEY_HOME || key == 1) { /* Home or Ctrl+A */
        if (cursor) *cursor = 0;
        return VUI_INPUT_NONE;
    }
    if (key == KEY_END || key == 5) { /* End or Ctrl+E */
        if (cursor) *cursor = len;
        return VUI_INPUT_NONE;
    }
    if (readonly) {
        if (cursor) *cursor = cur;
        return VUI_INPUT_NONE;
    }
    if (key == 21) { /* Ctrl+U: clear to start */
        if (cur == 0) return VUI_INPUT_NONE;
        for (int i = cur; i <= len; i++) buf[i - cur] = buf[i];
        if (cursor) *cursor = 0;
        return VUI_INPUT_CHANGED;
    }
    if (key == 11) { /* Ctrl+K: clear to end */
        if (cur >= len) return VUI_INPUT_NONE;
        buf[cur] = 0;
        if (cursor) *cursor = cur;
        return VUI_INPUT_CHANGED;
    }
    if (key == KEY_BACKSPACE) {
        if (cur <= 0) return VUI_INPUT_NONE;
        for (int i = cur; i <= len; i++) buf[i - 1] = buf[i];
        cur--;
        if (cursor) *cursor = cur;
        return VUI_INPUT_CHANGED;
    }
    if (key == KEY_DELETE) {
        if (cur >= len) return VUI_INPUT_NONE;
        for (int i = cur; i < len; i++) buf[i] = buf[i + 1];
        if (cursor) *cursor = cur;
        return VUI_INPUT_CHANGED;
    }
    if (key >= 32 && key <= 126) {
        if (len >= cap - 1) return VUI_INPUT_NONE;
        for (int i = len; i >= cur; i--) buf[i + 1] = buf[i];
        buf[cur] = (char)key;
        cur++;
        if (cursor) *cursor = cur;
        return VUI_INPUT_CHANGED;
    }
    return VUI_INPUT_NONE;
}

VUI_API int vui_input_key(int index, int id, int key, char *buf, int cap,
                          int *cursor, unsigned flags)
{
    if (!vui_valid(index) || id <= 0 || vui_states[index].focus != id) return VUI_INPUT_NONE;
    int res = vui_input_apply_key(key, buf, cap, cursor, flags);
    VuiControl *c = vui_find(index, id);
    if (c) vui_invalidate(vui_target(index, c));
    return res;
}

VUI_API int vui_input_box(int id, VuiRect r, char *buf, int cap,
                          const char *placeholder, int *cursor, unsigned flags)
{
    if (vui_rect_empty(r) || !buf || cap <= 1) return VUI_INPUT_NONE;
    buf[cap - 1] = 0;
    int len = k_strlen(buf);
    int cur = cursor ? vui_clamp(*cursor, 0, len) : len;
    int result = VUI_INPUT_NONE;

    int pad_l = (flags & VUI_INPUT_SEARCH) ? 20 : 7;
    int pad_r = 7;
    int text_w = vui_max(0, r.w - pad_l - pad_r);
    int vis_chars = text_w / FONT_W;
    if (vis_chars < 1) vis_chars = 1;

    if (!(flags & VUI_DISABLED) && id > 0 && vui_owner >= 0) {
        VuiEvent ev;
        /* Position caret on click inside the field. */
        while (vui_consume_event(vui_owner, id, VUI_CLICK, &ev)) {
            int click_scroll = ev.value > 0 ? ev.value : 0;
            int col = (ev.x - (r.x + pad_l) + FONT_W / 2) / FONT_W;
            cur = vui_clamp(click_scroll + col, 0, len);
        }
        /* Apply queued keyboard editing events from vui_key(). */
        while (vui_consume_event(vui_owner, id, VUI_KEY_EVENT, &ev)) {
            int rcode = vui_input_apply_key(ev.value, buf, cap, &cur, flags);
            if (rcode == VUI_INPUT_SUBMIT) result = VUI_INPUT_SUBMIT;
            else if (rcode == VUI_INPUT_CHANGED && result == VUI_INPUT_NONE) {
                result = VUI_INPUT_CHANGED;
            }
            len = k_strlen(buf);
        }
        vui_consume_event(vui_owner, id, VUI_SUBMIT, NULL);
    }

    if (cursor) *cursor = cur;
    int scroll_col = 0;
    if (cur >= vis_chars) scroll_col = cur - vis_chars + 1;
    if (scroll_col < 0) scroll_col = 0;

    u8 cflags = (flags & VUI_READONLY) ? VUI_CTRL_READONLY : 0;
    unsigned st = vui_register_ex(id, r, r, flags, VUI_INPUT_CTRL,
                                  scroll_col, 0, cap - 1, cflags);
    int disabled = (st & VUI_DISABLED) != 0;
    int hovered = !disabled && (st & VUI_HOVER) != 0;
    int focused = !disabled && (st & VUI_FOCUS) != 0;

    u32 bg = disabled ? vui_color(VUI_SURFACE_ALT) : vui_color(VUI_SURFACE);
    u32 border = focused ? vui_color(VUI_FOCUS_RING)
               : hovered ? vui_color(VUI_ACCENT)
               : vui_color(VUI_BORDER);

    fill_rect(r.x, r.y, r.w, r.h, bg);
    draw_rect(r.x, r.y, r.w, r.h, border);
    if (focused && r.w >= 4 && r.h >= 4) {
        draw_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, border);
    }

    if (flags & VUI_INPUT_SEARCH) {
        vui_icon(vui_rect(r.x + 4, r.y, 14, r.h), VUI_ICON_SEARCH,
                 vui_color(focused ? VUI_ACCENT : VUI_MUTED));
    }

    int tx = r.x + pad_l;
    int ty = r.y + (r.h > FONT_H ? (r.h - FONT_H) / 2 : 0);
    if (len > 0) {
        u32 fg = vui_color(disabled ? VUI_MUTED : VUI_TEXT);
        int saved_bold = a11y_bold_text;
        if (st & VUI_BOLD) a11y_bold_text = 1;
        for (int i = 0; i < vis_chars && scroll_col + i < len; i++) {
            draw_char(tx + i * FONT_W, ty, buf[scroll_col + i], fg, GLASS_TEXT);
        }
        a11y_bold_text = saved_bold;
    } else if (placeholder && *placeholder) {
        vui_draw_text_fit(vui_rect(tx, r.y, text_w, r.h), placeholder,
                          vui_color(VUI_MUTED), GLASS_TEXT, 0);
    }

    if (focused && !(flags & VUI_READONLY)) {
        int show_caret = a11y_reduced_motion || (((platform_ticks_ms() / 530u) & 1u) == 0u);
        if (show_caret) {
            int cx = tx + (cur - scroll_col) * FONT_W;
            if (cx >= r.x + 2 && cx + 2 <= r.x + r.w - 2) {
                u32 caret_col = vui_color(VUI_ACCENT);
                int ch = vui_min(FONT_H + 2, vui_max(4, r.h - 4));
                int cy = r.y + (r.h - ch) / 2;
                fill_rect(cx, cy, 2, ch, caret_col);
            }
        }
    }

    return result;
}

/* ---- Toast notification card ---- */

static int vui_toast_icon_for_role(unsigned role)
{
    if (role == VUI_SUCCESS) return VUI_ICON_CHECK;
    if (role == VUI_WARNING) return VUI_ICON_WARN;
    if (role == VUI_DANGER) return VUI_ICON_ALERT;
    return VUI_ICON_INFO;
}

VUI_API void vui_toast_card(VuiRect r, const char *title, const char *body,
                            unsigned role, unsigned flags)
{
    if (vui_rect_empty(r)) return;
    int hc = vui_high_contrast();
    unsigned eff_role = (role > 0 && role < VUI_ROLE_COUNT) ? role : VUI_ACCENT;
    u32 stripe = vui_color(eff_role);
    u32 fg, body_fg;

    if ((flags & VUI_GLASS) && !hc) {
        glass_shadow(r.x, r.y, r.w, r.h);
        glass_panel(r.x, r.y, r.w, r.h, 9, 9, RGB(12, 24, 50), 198);
        fg = RGB(255, 255, 255);
        body_fg = 0xcde3fa;
    } else {
        u32 bg = vui_color(VUI_SURFACE);
        u32 border = vui_color(VUI_BORDER);
        fill_rect(r.x, r.y, r.w, r.h, bg);
        draw_rect(r.x, r.y, r.w, r.h, border);
        if (hc && r.w >= 4 && r.h >= 4) {
            draw_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, border);
        }
        fg = vui_color(VUI_TEXT);
        body_fg = vui_color(VUI_MUTED);
    }

    if (r.w >= 14 && r.h >= 16) {
        fill_rect(r.x + 6, r.y + 6, 3, r.h - 12, stripe);
    }

    int tx = r.x + 15;
    int right_pad = (flags & VUI_ACTIVE) ? 26 : 10;
    if (r.w >= 48) {
        vui_icon(vui_rect(tx, r.y + 7, 11, FONT_H), vui_toast_icon_for_role(eff_role), stripe);
        tx += 15;
    }
    int tw = vui_max(0, r.x + r.w - right_pad - tx);
    if (title && *title && tw >= FONT_W) {
        vui_draw_text_fit(vui_rect(tx, r.y + 7, tw, FONT_H + 2), title, fg, GLASS_TEXT, VUI_BOLD);
    }

    if (body && *body && tw >= FONT_W && r.h >= 34) {
        int line1_y = r.y + 23;
        int max_chars = tw / FONT_W;
        int blen = k_strlen(body);
        if (r.h >= 54 && blen > max_chars && max_chars >= 4) {
            int split = max_chars;
            while (split > 1 && body[split] != ' ') split--;
            if (split <= 1) split = max_chars;
            char line1[64];
            int take = vui_min(split, (int)sizeof(line1) - 1);
            for (int i = 0; i < take; i++) line1[i] = body[i];
            line1[take] = 0;
            vui_draw_text_fit(vui_rect(tx, line1_y, tw, FONT_H + 2), line1, body_fg, GLASS_TEXT, 0);
            const char *rest = body + split;
            while (*rest == ' ') rest++;
            if (*rest) {
                vui_draw_text_fit(vui_rect(tx, line1_y + FONT_H + 2, tw, FONT_H + 2),
                                  rest, body_fg, GLASS_TEXT, 0);
            }
        } else {
            vui_draw_text_fit(vui_rect(tx, line1_y, tw, FONT_H + 2), body, body_fg, GLASS_TEXT, 0);
        }
    }
}

VUI_API int vui_toast_card_dismissible(int id, VuiRect r, const char *title, const char *body,
                                       unsigned role, unsigned flags)
{
    if (vui_rect_empty(r)) return 0;
    vui_toast_card(r, title, body, role, flags | VUI_ACTIVE);
    if (id <= 0 || r.w < 44 || r.h < 24) return 0;
    VuiRect close_r = vui_rect(r.x + r.w - 22, r.y + 5, 16, 16);
    unsigned btn_flags = (flags & VUI_GLASS) ? VUI_GLASS : VUI_FLAT;
    return vui_icon_button(id, close_r, VUI_ICON_CLOSE, NULL, btn_flags);
}
