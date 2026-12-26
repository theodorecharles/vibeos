/* Desktop Notification & Toast system.
 * Maintains a bounded circular history, persists Do-Not-Disturb in
 * /etc/notify.cfg, renders a top-bar pill (visible on both software and VirGL
 * compositors), a glass dropdown Notification Center, and a bottom-right
 * toast card on the software compositor. */

#define NOTIFY_MAX 16
#define NOTIFY_TOAST_MS 5000u

enum NotifyLevel {
    NOTIFY_INFO = 0,
    NOTIFY_OK = 1,
    NOTIFY_WARN = 2,
    NOTIFY_ALERT = 3
};

struct Notification {
    char title[32];
    char body[96];
    u32 time_s;
    u8 level;
    u8 unread;
};

static struct Notification notify_items[NOTIFY_MAX];
static int notify_head, notify_count, notify_unread_count;
static int notify_dnd, notify_panel_open;
static int notify_active_idx = -1;
static u32 notify_active_until;
static int notify_pill_x, notify_pill_w;

static const char *notify_level_tag(int level)
{
    switch (level) {
    case NOTIFY_OK:    return "OK";
    case NOTIFY_WARN:  return "WARN";
    case NOTIFY_ALERT: return "ALERT";
    default:           return "INFO";
    }
}

static void notify_append_2d(char *out, int cap, u32 val)
{
    char buf[3];
    buf[0] = (char)('0' + ((val / 10u) % 10u));
    buf[1] = (char)('0' + (val % 10u));
    buf[2] = 0;
    append_str(out, cap, buf);
}

static void notify_format_time(u32 time_s, char *out, int cap)
{
    u32 hrs = time_s / 3600u;
    u32 rem = time_s % 3600u;
    u32 mins = rem / 60u;
    u32 secs = rem % 60u;
    out[0] = 0;
    if (hrs > 0u) {
        append_u32(out, cap, hrs);
        append_str(out, cap, ":");
    }
    notify_append_2d(out, cap, mins);
    append_str(out, cap, ":");
    notify_append_2d(out, cap, secs);
}

static void notify_load(void)
{
    u8 rec[5];
    u32 size = 0;
    if (fs_read_file("/etc/notify.cfg", rec, sizeof(rec), &size) &&
        size == sizeof(rec) &&
        rec[0] == 'V' && rec[1] == 'N' && rec[2] == 'T' &&
        rec[3] == 1 && rec[4] <= 1) {
        notify_dnd = rec[4];
    }
}

static void notify_save(void)
{
    u8 rec[5];
    rec[0] = 'V';
    rec[1] = 'N';
    rec[2] = 'T';
    rec[3] = 1;
    rec[4] = (u8)(notify_dnd ? 1 : 0);
    (void)fs_write_file("/etc/notify.cfg", rec, sizeof(rec));
}

static void notify_init(void)
{
    notify_dnd = 0;
    notify_pill_x = 0;
    notify_pill_w = 0;
    notify_load();
}

static void notify_post(const char *title, const char *body, int level)
{
    if (!title || !*title) title = "Notice";
    if (!body) body = "";
    if (level < NOTIFY_INFO) level = NOTIFY_INFO;
    if (level > NOTIFY_ALERT) level = NOTIFY_ALERT;

    int slot = notify_head;
    if (notify_count == NOTIFY_MAX && notify_items[slot].unread && notify_unread_count > 0) {
        notify_unread_count--;
    }

    struct Notification *n = &notify_items[slot];
    u32 now = platform_ticks_ms();
    str_copy(n->title, title, (int)sizeof(n->title));
    str_copy(n->body, body, (int)sizeof(n->body));
    n->time_s = now / 1000u;
    n->level = (u8)level;
    n->unread = 1;

    notify_head = (notify_head + 1) % NOTIFY_MAX;
    if (notify_count < NOTIFY_MAX) notify_count++;
    notify_unread_count++;

    char summary[136];
    str_copy(summary, n->title, (int)sizeof(summary));
    if (n->body[0]) {
        append_str(summary, (int)sizeof(summary), ": ");
        append_str(summary, (int)sizeof(summary), n->body);
    }
    activity_note(summary);
    serial_puts("NOTIFY: ");
    serial_puts(summary);
    serial_puts("\n");

    if (!notify_dnd) {
        notify_active_idx = slot;
        notify_active_until = now + NOTIFY_TOAST_MS;
    } else if (notify_active_idx == slot) {
        notify_active_idx = -1;
    }

#if !__STDC_HOSTED__
    if (level >= NOTIFY_WARN) {
        a11y_trigger_bell();
    }
    damage_all();
#endif
}

static int notify_get(int rev_idx, struct Notification *out)
{
    if (rev_idx < 0 || rev_idx >= notify_count) return 0;
    int idx = (notify_head + NOTIFY_MAX - 1 - rev_idx) % NOTIFY_MAX;
    if (out) {
        str_copy(out->title, notify_items[idx].title, (int)sizeof(out->title));
        str_copy(out->body, notify_items[idx].body, (int)sizeof(out->body));
        out->time_s = notify_items[idx].time_s;
        out->level = notify_items[idx].level;
        out->unread = notify_items[idx].unread;
    }
    return 1;
}

static void notify_mark_read(void)
{
    for (int i = 0; i < NOTIFY_MAX; i++) {
        notify_items[i].unread = 0;
    }
    notify_unread_count = 0;
}

static void notify_clear_all(void)
{
    for (int i = 0; i < NOTIFY_MAX; i++) {
        notify_items[i].title[0] = 0;
        notify_items[i].body[0] = 0;
        notify_items[i].time_s = 0;
        notify_items[i].level = 0;
        notify_items[i].unread = 0;
    }
    notify_head = 0;
    notify_count = 0;
    notify_unread_count = 0;
    notify_active_idx = -1;
    notify_active_until = 0;
    notify_panel_open = 0;
#if !__STDC_HOSTED__
    damage_all();
#endif
}

static int notify_tick(u32 now)
{
    if (notify_active_idx >= 0 && (int)(now - notify_active_until) >= 0) {
        notify_active_idx = -1;
        return 1;
    }
    return 0;
}

#if !__STDC_HOSTED__

struct NotifyPanelRects {
    int x, y, w, h;
    int close_top_x, close_top_y, close_top_w, close_top_h;
    int dnd_x, dnd_y, dnd_w, dnd_h;
    int clear_x, clear_y, clear_w, clear_h;
    int close_x, close_y, close_w, close_h;
    int shown_rows;
};

static u32 notify_level_pill_color(int level)
{
    switch (level) {
    case NOTIFY_OK:    return RGB(26, 138, 88);
    case NOTIFY_WARN:  return RGB(184, 116, 18);
    case NOTIFY_ALERT: return RGB(188, 42, 48);
    default:           return RGB(36, 114, 212);
    }
}

static u32 notify_level_dot_color(int level)
{
    switch (level) {
    case NOTIFY_OK:    return RGB(104, 232, 168);
    case NOTIFY_WARN:  return RGB(255, 206, 92);
    case NOTIFY_ALERT: return RGB(255, 116, 116);
    default:           return RGB(98, 184, 255);
    }
}

static void notify_draw_bell(int x, int y, int muted, u32 color)
{
    static const u16 rows[2][12] = {
        {0x030, 0x078, 0x0cc, 0x084, 0x084, 0x084, 0x186, 0x102, 0x3ff, 0x000, 0x030, 0x000},
        {0x230, 0x178, 0x0ec, 0x0c4, 0x0a4, 0x094, 0x18e, 0x106, 0x3fd, 0x001, 0x030, 0x000},
    };
    const u16 *glyph = rows[muted ? 1 : 0];
    for (int j = 0; j < 12; j++) {
        for (int i = 0; i < 10; i++) {
            if (glyph[j] & (0x200u >> i)) put_pixel(x + i, y + j, color);
        }
    }
}

static void notify_truncate_text(char *out, int cap, const char *src, int max_px)
{
    int max_chars = max_px / FONT_W;
    if (max_chars < 0) max_chars = 0;
    if (max_chars > cap - 1) max_chars = cap - 1;
    int len = k_strlen(src);
    if (len <= max_chars) {
        str_copy(out, src, cap);
        return;
    }
    if (max_chars >= 4) {
        int keep = max_chars - 2;
        for (int i = 0; i < keep; i++) out[i] = src[i];
        out[keep] = '.';
        out[keep + 1] = '.';
        out[keep + 2] = 0;
    } else {
        for (int i = 0; i < max_chars; i++) out[i] = src[i];
        out[max_chars] = 0;
    }
}

static void notify_panel_layout(struct NotifyPanelRects *r)
{
    int sw = (int)screen_w;
    int sh = (int)screen_h;
    int w = sw - 20;
    if (w > 360) w = 360;
    if (w < 200) w = sw > 8 ? sw - 8 : sw;
    int x = sw - w - 10;
    if (x < 4) x = 4;
    int y = 34;

    int avail_h = sh - TASKBAR_H - y - 10 - 84;
    int max_rows = avail_h / 36;
    if (max_rows > 8) max_rows = 8;
    if (max_rows < 1) max_rows = 1;
    int shown = notify_count < max_rows ? notify_count : max_rows;
    int body_h = shown > 0 ? shown * 36 : 56;
    int h = 40 + body_h + 44;
    if (y + h > sh - TASKBAR_H - 4 && sh > TASKBAR_H + y + 96) {
        h = sh - TASKBAR_H - 4 - y;
    }

    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
    r->shown_rows = shown;

    r->close_top_w = 22;
    r->close_top_h = 20;
    r->close_top_x = x + w - 12 - r->close_top_w;
    r->close_top_y = y + 7;

    int fy = y + h - 36;
    int fh = 26;
    int inner_w = w - 24;
    int gap = 8;
    int usable = inner_w - 2 * gap;
    if (usable < 60) usable = 60;
    int dnd_w = usable * 40 / 100;
    int clr_w = usable * 35 / 100;
    int cls_w = inner_w - dnd_w - clr_w - 2 * gap;
    if (cls_w < 36) cls_w = 36;

    r->dnd_x = x + 12;
    r->dnd_y = fy;
    r->dnd_w = dnd_w;
    r->dnd_h = fh;

    r->clear_x = r->dnd_x + dnd_w + gap;
    r->clear_y = fy;
    r->clear_w = clr_w;
    r->clear_h = fh;

    r->close_x = r->clear_x + clr_w + gap;
    r->close_y = fy;
    r->close_w = cls_w;
    r->close_h = fh;
}

static void notify_draw_topbar(int left_x, int max_w)
{
    notify_pill_x = 0;
    notify_pill_w = 0;
    if (left_x < 0) {
        max_w += left_x;
        left_x = 0;
    }
    if (max_w < 32) return;

    if (notify_active_idx >= 0 && notify_active_idx < NOTIFY_MAX) {
        const struct Notification *n = &notify_items[notify_active_idx];
        char full[140];
        char shown[140];
        str_copy(full, "[!] ", (int)sizeof(full));
        append_str(full, (int)sizeof(full), n->title);
        if (n->body[0]) {
            append_str(full, (int)sizeof(full), ": ");
            append_str(full, (int)sizeof(full), n->body);
        }
        int text_w = k_strlen(full) * FONT_W;
        int pw = text_w + 16;
        if (pw > max_w) pw = max_w;
        int px = left_x + max_w - pw;
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, px, 4, pw, 22);
        u32 tint = notify_level_pill_color(n->level);
        glass_button(px, 4, pw, 22, 7, tint, hovered ? 242 : 220);
        notify_truncate_text(shown, (int)sizeof(shown), full, pw - 16);
        wm_text_fit(px + 8, 9, pw - 16, shown, 0xffffff, GLASS_TEXT);
        notify_pill_x = px;
        notify_pill_w = pw;
        return;
    }

    char label[24];
    label[0] = 0;
    int with_icon = 1;
    int pw = 0;

    if (notify_dnd) {
        str_copy(label, "DND", (int)sizeof(label));
        if (max_w >= 52) {
            pw = 52;
        } else if (max_w >= 36) {
            with_icon = 0;
            pw = 36;
        } else {
            return;
        }
    } else if (notify_unread_count > 0) {
        str_copy(label, "Alerts: ", (int)sizeof(label));
        append_u32(label, (int)sizeof(label), (u32)notify_unread_count);
        int tw = k_strlen(label) * FONT_W;
        if (max_w >= tw + 26) {
            pw = tw + 26;
        } else if (max_w >= tw + 12) {
            with_icon = 0;
            pw = tw + 12;
        } else {
            str_copy(label, "!", (int)sizeof(label));
            append_u32(label, (int)sizeof(label), (u32)notify_unread_count);
            tw = k_strlen(label) * FONT_W;
            if (max_w >= tw + 26) {
                pw = tw + 26;
            } else if (max_w >= tw + 12) {
                with_icon = 0;
                pw = tw + 12;
            } else {
                return;
            }
        }
    } else {
        if (max_w < 72) return;
        str_copy(label, "Alerts", (int)sizeof(label));
        pw = max_w >= 76 ? 76 : 72;
    }

    if (pw > max_w) pw = max_w;
    int px = left_x + max_w - pw;
    int hovered = point_in_rect(ui_hover_x, ui_hover_y, px, 4, pw, 22);
    u32 tint;
    unsigned alpha;
    u32 fg = 0xffffff;
    u32 icon_col = 0xdceeff;

    if (notify_panel_open) {
        tint = accent_color();
        alpha = 196;
        icon_col = 0xffffff;
    } else if (notify_dnd) {
        tint = hovered ? RGB(120, 92, 160) : RGB(84, 68, 122);
        alpha = hovered ? 184 : 144;
        icon_col = 0xe4d4ff;
    } else if (notify_unread_count > 0) {
        tint = accent_color();
        alpha = hovered ? 224 : 184;
        icon_col = 0xffffff;
    } else {
        tint = 0xdcf1ff;
        alpha = hovered ? 72 : 34;
        fg = 0xdceeff;
    }

    glass_button(px, 4, pw, 22, 7, tint, alpha);
    int pad_l = with_icon ? (pw >= 76 || pw < 72 ? 7 : 6) : 6;
    int text_x = px + pad_l;
    if (with_icon) {
        notify_draw_bell(px + pad_l, 9, notify_dnd, icon_col);
        text_x += 14;
    }
    wm_text_fit(text_x, 9, px + pw - text_x - 3, label, fg, GLASS_TEXT);
    notify_pill_x = px;
    notify_pill_w = pw;
}

static int notify_topbar_click(int x, int y)
{
    if (y >= 0 && y < 30 && notify_pill_w > 0 &&
        x >= notify_pill_x && x < notify_pill_x + notify_pill_w) {
        if (notify_active_idx >= 0) {
            notify_active_idx = -1;
        }
        notify_panel_open = !notify_panel_open;
        if (notify_panel_open) {
            tray_open = 0;
            app_menu_open = 0;
            notify_mark_read();
        }
        damage_all();
        return 1;
    }

    if (!notify_panel_open) return 0;

    struct NotifyPanelRects r;
    notify_panel_layout(&r);
    if (point_in_rect(x, y, r.x, r.y, r.w, r.h)) {
        if (point_in_rect(x, y, r.dnd_x, r.dnd_y, r.dnd_w, r.dnd_h)) {
            notify_dnd = !notify_dnd;
            if (notify_dnd) notify_active_idx = -1;
            notify_save();
            damage_all();
        } else if (point_in_rect(x, y, r.clear_x, r.clear_y, r.clear_w, r.clear_h)) {
            notify_clear_all();
        } else if (point_in_rect(x, y, r.close_x, r.close_y, r.close_w, r.close_h) ||
                   point_in_rect(x, y, r.close_top_x, r.close_top_y, r.close_top_w, r.close_top_h)) {
            notify_panel_open = 0;
            damage_all();
        }
        return 1;
    }

    notify_panel_open = 0;
    damage_all();
    return 1;
}

static void notify_draw_panel_button(int x, int y, int w, int h, const char *label,
                                     u32 tint, unsigned alpha)
{
    glass_button(x, y, w, h, 7, tint, alpha);
    int tw = k_strlen(label) * FONT_W;
    int tx = x + (w - tw) / 2;
    if (tx < x + 4) tx = x + 4;
    wm_text_fit(tx, y + (h - FONT_H) / 2, w - 8, label, 0xffffff, GLASS_TEXT);
}

static void notify_draw_overlay(void)
{
    if (tray_open) {
        notify_panel_open = 0;
    }

    if (notify_panel_open) {
        struct NotifyPanelRects r;
        notify_panel_layout(&r);
        glass_dialog(r.x, r.y, r.w, r.h);

        char hdr[40];
        str_copy(hdr, "Notifications", (int)sizeof(hdr));
        if (notify_count > 0) {
            append_str(hdr, (int)sizeof(hdr), " (");
            append_u32(hdr, (int)sizeof(hdr), (u32)notify_count);
            append_str(hdr, (int)sizeof(hdr), ")");
        }
        wm_text_fit(r.x + 14, r.y + 11, r.close_top_x - (r.x + 18), hdr, 0xffffff, GLASS_TEXT);

        int close_top_hot = point_in_rect(ui_hover_x, ui_hover_y,
                                          r.close_top_x, r.close_top_y,
                                          r.close_top_w, r.close_top_h);
        notify_draw_panel_button(r.close_top_x, r.close_top_y, r.close_top_w, r.close_top_h,
                                 "X", close_top_hot ? RGB(188, 52, 58) : 0xbcdcff,
                                 close_top_hot ? 224 : 44);

        glass_span(r.x + 12, r.y + 34, r.w - 24, 0xcde7ff, 55);

        if (r.shown_rows == 0) {
            const char *empty_msg = "No notifications";
            int ew = k_strlen(empty_msg) * FONT_W;
            draw_text(r.x + (r.w - ew) / 2, r.y + 52, empty_msg, 0xc8def4, GLASS_TEXT);
            if (notify_dnd) {
                const char *dnd_msg = "Do Not Disturb is active";
                int dw = k_strlen(dnd_msg) * FONT_W;
                draw_text(r.x + (r.w - dw) / 2, r.y + 70, dnd_msg, 0x9bb8d8, GLASS_TEXT);
            }
        } else {
            for (int i = 0; i < r.shown_rows; i++) {
                struct Notification item;
                if (!notify_get(i, &item)) break;
                int ry = r.y + 40 + i * 36;
                glass_button(r.x + 10, ry, r.w - 20, 34, 6, 0xbcdcff, 26);

                u32 dot = notify_level_dot_color(item.level);
                fill_rect(r.x + 19, ry + 7, 4, 6, dot);
                fill_rect(r.x + 18, ry + 8, 6, 4, dot);

                char tbuf[16];
                notify_format_time(item.time_s, tbuf, (int)sizeof(tbuf));
                int tw = k_strlen(tbuf) * FONT_W;
                draw_text(r.x + r.w - 18 - tw, ry + 4, tbuf, 0x9bb8d8, GLASS_TEXT);

                int title_max = r.w - 56 - tw;
                if (title_max > 0) {
                    wm_text_fit(r.x + 30, ry + 4, title_max, item.title, 0xffffff, GLASS_TEXT);
                }
                if (item.body[0]) {
                    wm_text_fit(r.x + 30, ry + 18, r.w - 48, item.body, 0xc8def4, GLASS_TEXT);
                } else {
                    wm_text_fit(r.x + 30, ry + 18, r.w - 48,
                                notify_level_tag(item.level), 0x8ea9c8, GLASS_TEXT);
                }
            }
        }

        glass_span(r.x + 12, r.y + r.h - 43, r.w - 24, 0xcde7ff, 55);

        int dnd_hot = point_in_rect(ui_hover_x, ui_hover_y, r.dnd_x, r.dnd_y, r.dnd_w, r.dnd_h);
        int clr_hot = point_in_rect(ui_hover_x, ui_hover_y, r.clear_x, r.clear_y, r.clear_w, r.clear_h);
        int cls_hot = point_in_rect(ui_hover_x, ui_hover_y, r.close_x, r.close_y, r.close_w, r.close_h);

        notify_draw_panel_button(r.dnd_x, r.dnd_y, r.dnd_w, r.dnd_h,
                                 notify_dnd ? "DND: On" : "DND: Off",
                                 notify_dnd ? RGB(132, 92, 184) : (dnd_hot ? accent_color() : 0xbcdcff),
                                 notify_dnd ? (dnd_hot ? 240 : 210) : (dnd_hot ? 228 : 48));
        notify_draw_panel_button(r.clear_x, r.clear_y, r.clear_w, r.clear_h,
                                 r.clear_w >= 82 ? "Clear All" : "Clear",
                                 clr_hot ? RGB(188, 52, 58) : 0xbcdcff,
                                 clr_hot ? 228 : 48);
        notify_draw_panel_button(r.close_x, r.close_y, r.close_w, r.close_h,
                                 "Close",
                                 cls_hot ? accent_color() : 0xbcdcff,
                                 cls_hot ? 228 : 48);
        return;
    }

    if (notify_active_idx >= 0 && notify_active_idx < NOTIFY_MAX && !desktop_gpu) {
        const struct Notification *n = &notify_items[notify_active_idx];
        int tw = 300;
        if (tw > (int)screen_w - 20) tw = (int)screen_w - 20;
        if (tw < 120) return;
        int th = 50;
        int tx = (int)screen_w - tw - 10;
        int ty = (int)screen_h - TASKBAR_H - 58;
        if (ty < 34) ty = 34;

        glass_shadow(tx, ty, tw, th);
        glass_panel(tx, ty, tw, th, 9, 9, RGB(12, 24, 50), 196);
        u32 dot = notify_level_dot_color(n->level);
        fill_rect(tx + 8, ty + 8, 3, th - 16, dot);
        wm_text_fit(tx + 18, ty + 9, tw - 28, n->title, 0xffffff, GLASS_TEXT);
        if (n->body[0]) {
            wm_text_fit(tx + 18, ty + 26, tw - 28, n->body, 0xcde3fa, GLASS_TEXT);
        } else {
            wm_text_fit(tx + 18, ty + 26, tw - 28, notify_level_tag(n->level), dot, GLASS_TEXT);
        }
    }
}

#endif /* !__STDC_HOSTED__ */

static void notify_cmd(int argc, char **argv)
{
    if (argc < 2) {
        term_println("USAGE: notify <title> [message...] | list | clear | dnd [on|off]");
        return;
    }

    if (argc == 2 && str_eq_ci(argv[1], "list")) {
        if (notify_count == 0) {
            term_println("No notifications.");
            return;
        }
        for (int i = 0; i < notify_count; i++) {
            struct Notification item;
            if (!notify_get(i, &item)) break;
            char tbuf[16];
            char line[160];
            notify_format_time(item.time_s, tbuf, (int)sizeof(tbuf));
            line[0] = 0;
            append_str(line, (int)sizeof(line), "[");
            append_str(line, (int)sizeof(line), tbuf);
            append_str(line, (int)sizeof(line), "] [");
            append_str(line, (int)sizeof(line), notify_level_tag(item.level));
            append_str(line, (int)sizeof(line), "] ");
            append_str(line, (int)sizeof(line), item.title);
            if (item.body[0]) {
                append_str(line, (int)sizeof(line), ": ");
                append_str(line, (int)sizeof(line), item.body);
            }
            term_println(line);
        }
        return;
    }

    if (argc == 2 && str_eq_ci(argv[1], "clear")) {
        notify_clear_all();
        term_println("Notifications cleared.");
        return;
    }

    if (str_eq_ci(argv[1], "dnd")) {
        if (argc == 2) {
            term_println(notify_dnd ? "Do Not Disturb: ON" : "Do Not Disturb: OFF");
            return;
        }
        if (argc == 3 && (str_eq_ci(argv[2], "on") || str_eq_ci(argv[2], "1"))) {
            notify_dnd = 1;
            notify_active_idx = -1;
            notify_save();
#if !__STDC_HOSTED__
            damage_all();
#endif
            term_println("Do Not Disturb: ON");
            return;
        }
        if (argc == 3 && (str_eq_ci(argv[2], "off") || str_eq_ci(argv[2], "0"))) {
            notify_dnd = 0;
            notify_save();
#if !__STDC_HOSTED__
            damage_all();
#endif
            term_println("Do Not Disturb: OFF");
            return;
        }
        term_println("USAGE: notify dnd [on|off]");
        return;
    }

    char body[96];
    body[0] = 0;
    for (int i = 2; i < argc; i++) {
        if (i > 2) append_str(body, (int)sizeof(body), " ");
        append_str(body, (int)sizeof(body), argv[i]);
    }
    notify_post(argv[1], body, NOTIFY_INFO);
    term_println("NOTIFICATION POSTED");
}
