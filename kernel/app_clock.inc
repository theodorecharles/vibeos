/* Clock, World Clocks, Precision Stopwatch, and Background Countdown Timer.
 * Pure integer rendering (no libm, no libc, no 64-bit division). */

#define CLOCK_MODE_WORLD     0
#define CLOCK_MODE_STOPWATCH 1
#define CLOCK_MODE_TIMER     2

#define CLOCK_MAX_LAPS       8
#define CLOCK_WORLD_COUNT    6
#define CLOCK_TIMER_MIN_MS   1000u
#define CLOCK_TIMER_MAX_MS   5940000u /* 99 minutes */
#define CLOCK_TIMER_DEF_MS   60000u   /* 1 minute */

/* Static state (~80 bytes BSS/data, well under 1 KiB). */
static int clock_mode;
static int sw_running;
static u32 sw_start_ms;
static u32 sw_accum_ms;
static u32 sw_laps[CLOCK_MAX_LAPS];
static int sw_lap_count;
static int tm_running;
static u32 tm_duration_ms = CLOCK_TIMER_DEF_MS;
static u32 tm_remaining_ms = CLOCK_TIMER_DEF_MS;
static u32 tm_last_ms;
static int tm_done_alert;
static int clock_last_draw_sec = -1;
static u32 clock_last_sw_tick;

/* 60-entry sine lookup table scaled by 256: round(256 * sin(2*pi*i / 60)).
 * Cosine is clock_sin60[(i + 15) % 60]. */
static const short clock_sin60[60] = {
       0,   27,   53,   79,  104,  128,  150,  171,  190,  207,
     222,  234,  243,  250,  255,  256,  255,  250,  243,  234,
     222,  207,  190,  171,  150,  128,  104,   79,   53,   27,
       0,  -27,  -53,  -79, -104, -128, -150, -171, -190, -207,
    -222, -234, -243, -250, -255, -256, -255, -250, -243, -234,
    -222, -207, -190, -171, -150, -128, -104,  -79,  -53,  -27,
};

struct ClockCity {
    const char *name;
    const char *zone;
    int offset_h;
};

static const struct ClockCity clock_cities[CLOCK_WORLD_COUNT] = {
    { "UTC",      "UTC+0",   0 },
    { "New York", "UTC-5",  -5 },
    { "London",   "UTC+0",   0 },
    { "Berlin",   "UTC+1",   1 },
    { "Tokyo",    "UTC+9",   9 },
    { "Sydney",   "UTC+10", 10 },
};

static const u32 clock_timer_presets[4] = {
    10000u, 60000u, 300000u, 600000u
};

static const char *const clock_timer_preset_labels[4] = {
    "10s", "1m", "5m", "10m"
};

struct ClockRect {
    int x, y, w, h;
};

struct ClockLayout {
    int cx, cy, outer_w, outer_h;
    int x, y, cw, ch;
    int body_y, body_h;
    int has_status, status_y;
    int compact;
    struct ClockRect tabs[3];
    struct ClockRect sw_btns[3];
    struct ClockRect sw_top_card;
    struct ClockRect sw_lap_card;
    struct ClockRect tm_top_card;
    struct ClockRect tm_ctrl_card;
    struct ClockRect tm_presets[4];
    struct ClockRect tm_adjust[3];
    struct ClockRect tm_actions[2];
};

static int clock_wrap60(int idx)
{
    idx %= 60;
    if (idx < 0) idx += 60;
    return idx;
}

static int clock_round_div256(int v)
{
    return v >= 0 ? (v + 128) / 256 : -((-v + 128) / 256);
}

static void clock_polar(int cx, int cy, int r, int idx60, int *ox, int *oy)
{
    int i = clock_wrap60(idx60);
    int s = (int)clock_sin60[i];
    int c = (int)clock_sin60[(i + 15) % 60];
    *ox = cx + clock_round_div256(r * s);
    *oy = cy - clock_round_div256(r * c);
}

/* Pure integer Bresenham line helper. */
static void clock_line(int x0, int y0, int x1, int y1, u32 col)
{
    int dx = x1 - x0;
    int dy = y1 - y0;
    int sx = dx >= 0 ? 1 : -1;
    int sy = dy >= 0 ? 1 : -1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int err = dx - dy;
    for (;;) {
        put_pixel(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void clock_line_thick(int x0, int y0, int x1, int y1, u32 col, int weight)
{
    clock_line(x0, y0, x1, y1, col);
    if (weight <= 1) return;
    if (weight == 2) {
        int dx = x1 - x0;
        int dy = y1 - y0;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dy >= dx) clock_line(x0 + 1, y0, x1 + 1, y1, col);
        else clock_line(x0, y0 + 1, x1, y1 + 1, col);
        return;
    }
    clock_line(x0 + 1, y0, x1 + 1, y1, col);
    clock_line(x0 - 1, y0, x1 - 1, y1, col);
    clock_line(x0, y0 + 1, x1, y1 + 1, col);
    clock_line(x0, y0 - 1, x1, y1 - 1, col);
}

/* Pure integer midpoint circle outline. */
static void clock_circle(int cx, int cy, int r, u32 col)
{
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        put_pixel(cx + x, cy + y, col);
        put_pixel(cx + y, cy + x, col);
        put_pixel(cx - y, cy + x, col);
        put_pixel(cx - x, cy + y, col);
        put_pixel(cx - x, cy - y, col);
        put_pixel(cx - y, cy - x, col);
        put_pixel(cx + y, cy - x, col);
        put_pixel(cx + x, cy - y, col);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* O(r) pure integer filled circle using horizontal spans. */
static void clock_disc(int cx, int cy, int r, u32 col)
{
    if (r <= 0) return;
    int r2 = r * r;
    int dx = r;
    for (int dy = 0; dy <= r; dy++) {
        while (dx > 0 && dx * dx + dy * dy > r2) dx--;
        fill_rect(cx - dx, cy + dy, dx * 2 + 1, 1, col);
        if (dy > 0) fill_rect(cx - dx, cy - dy, dx * 2 + 1, 1, col);
    }
}

static void clock_draw_big_text(int x, int y, const char *s, u32 fg, u32 bg)
{
    while (*s) {
        draw_scaled_char(x, y, *s++, fg, bg, 1);
        x += FONT_W * 2;
    }
}

static void clock_draw_analog(int cx, int cy, int r, int hour, int minute, int second)
{
    if (r < 18) return;
    u32 accent = accent_color();
    u32 ink = RGB(20, 42, 58);

    /* Outer bezel, white face, crisp rim. */
    clock_disc(cx, cy, r + 2, RGB(178, 190, 200));
    clock_disc(cx, cy, r, RGB(255, 255, 255));
    clock_circle(cx, cy, r, RGB(74, 94, 112));
    clock_circle(cx, cy, r - 1, RGB(214, 224, 232));

    /* Subtle minute dots on medium/large dials. */
    if (r >= 44) {
        for (int i = 0; i < 60; i++) {
            if ((i % 5) == 0) continue;
            int px, py;
            clock_polar(cx, cy, r - 4, i, &px, &py);
            put_pixel(px, py, RGB(180, 192, 202));
        }
    }

    /* 12 hour tick marks. */
    for (int h = 0; h < 12; h++) {
        int idx = h * 5;
        int cardinal = (h % 3) == 0;
        int inner = r - (cardinal ? (r >= 44 ? 10 : 7) : (r >= 44 ? 7 : 5));
        int outer = r - 3;
        int x0, y0, x1, y1;
        clock_polar(cx, cy, inner, idx, &x0, &y0);
        clock_polar(cx, cy, outer, idx, &x1, &y1);
        clock_line_thick(x0, y0, x1, y1, cardinal ? ink : RGB(96, 114, 128), cardinal ? 2 : 1);
    }

    /* Cardinal hour numerals when dial has room. */
    if (r >= 52) {
        draw_text(cx - FONT_W, cy - r + 13, "12", RGB(52, 72, 88), GLASS_TEXT);
        draw_text(cx + r - 20, cy - FONT_H / 2, "3", RGB(52, 72, 88), GLASS_TEXT);
        draw_text(cx - FONT_W / 2, cy + r - 24, "6", RGB(52, 72, 88), GLASS_TEXT);
        draw_text(cx - r + 13, cy - FONT_H / 2, "9", RGB(52, 72, 88), GLASS_TEXT);
    }

    /* Hour hand: thick, dark ink, advances 5 ticks per hour smoothly. */
    int h_idx = ((hour % 12) * 5) + ((minute % 60) / 12);
    int hx, hy;
    clock_polar(cx, cy, (r * 52) / 100, h_idx, &hx, &hy);
    clock_line_thick(cx, cy, hx, hy, ink, r >= 36 ? 3 : 2);

    /* Minute hand: medium-thick slate. */
    int mx, my;
    clock_polar(cx, cy, (r * 74) / 100, minute % 60, &mx, &my);
    clock_line_thick(cx, cy, mx, my, RGB(46, 70, 90), 2);

    /* Second hand: crisp 1px accent color with counter-tail. */
    int sx, sy, tx, ty;
    clock_polar(cx, cy, (r * 82) / 100, second % 60, &sx, &sy);
    clock_polar(cx, cy, (r * 20) / 100, (second % 60) + 30, &tx, &ty);
    clock_line(tx, ty, sx, sy, accent);

    /* Center hub cap. */
    clock_disc(cx, cy, r >= 40 ? 4 : 3, ink);
    clock_disc(cx, cy, r >= 40 ? 2 : 1, accent);
}

static void clock_append_2d(char *out, int cap, u32 val)
{
    if (val < 10) append_str(out, cap, "0");
    append_u32(out, cap, val);
}

/* Pure 32-bit formatting of milliseconds:
 * mode 0 = MM:SS (or HH:MM:SS), mode 1 = MM:SS.t, mode 2 = MM:SS.cc. */
static void clock_format_ms(char *out, int cap, u32 ms, int frac_digits)
{
    u32 total_sec = ms / 1000u;
    u32 rem_ms = ms % 1000u;
    u32 hours = total_sec / 3600u;
    u32 mins = (total_sec % 3600u) / 60u;
    u32 secs = total_sec % 60u;
    out[0] = 0;
    if (hours > 0) {
        clock_append_2d(out, cap, hours);
        append_str(out, cap, ":");
    }
    clock_append_2d(out, cap, mins);
    append_str(out, cap, ":");
    clock_append_2d(out, cap, secs);
    if (frac_digits == 1) {
        append_str(out, cap, ".");
        append_u32(out, cap, rem_ms / 100u);
    } else if (frac_digits == 2) {
        append_str(out, cap, ".");
        clock_append_2d(out, cap, rem_ms / 10u);
    }
}

static u32 clock_sw_elapsed(u32 now)
{
    if (sw_running) return sw_accum_ms + (now - sw_start_ms);
    return sw_accum_ms;
}

static void clock_sw_toggle(u32 now)
{
    if (sw_running) {
        sw_accum_ms += now - sw_start_ms;
        sw_running = 0;
    } else {
        sw_start_ms = now;
        clock_last_sw_tick = now;
        sw_running = 1;
    }
}

static void clock_sw_lap(u32 now)
{
    u32 elapsed = clock_sw_elapsed(now);
    if (!sw_running && elapsed == 0) return;
    if (sw_lap_count < CLOCK_MAX_LAPS) {
        sw_laps[sw_lap_count++] = elapsed;
    }
}

static void clock_sw_reset(void)
{
    sw_running = 0;
    sw_start_ms = 0;
    sw_accum_ms = 0;
    sw_lap_count = 0;
}

static void clock_tm_set_preset(u32 ms)
{
    if (ms < CLOCK_TIMER_MIN_MS) ms = CLOCK_TIMER_MIN_MS;
    if (ms > CLOCK_TIMER_MAX_MS) ms = CLOCK_TIMER_MAX_MS;
    tm_running = 0;
    tm_done_alert = 0;
    tm_duration_ms = ms;
    tm_remaining_ms = ms;
}

static void clock_tm_adjust(int delta_sec)
{
    tm_done_alert = 0;
    u32 val = tm_remaining_ms;
    if (delta_sec < 0) {
        u32 sub = (u32)(-delta_sec) * 1000u;
        val = val > sub + CLOCK_TIMER_MIN_MS ? val - sub : CLOCK_TIMER_MIN_MS;
    } else {
        u32 add = (u32)delta_sec * 1000u;
        if (val > CLOCK_TIMER_MAX_MS - add) val = CLOCK_TIMER_MAX_MS;
        else val += add;
    }
    tm_remaining_ms = val;
    if (!tm_running || tm_remaining_ms > tm_duration_ms) {
        tm_duration_ms = tm_remaining_ms;
    }
}

static void clock_tm_toggle(u32 now)
{
    tm_done_alert = 0;
    if (tm_running) {
        u32 dt = now - tm_last_ms;
        tm_remaining_ms = dt >= tm_remaining_ms ? 0u : tm_remaining_ms - dt;
        tm_running = 0;
    } else {
        if (tm_remaining_ms == 0) {
            if (tm_duration_ms < CLOCK_TIMER_MIN_MS) tm_duration_ms = CLOCK_TIMER_DEF_MS;
            tm_remaining_ms = tm_duration_ms;
        }
        tm_last_ms = now;
        tm_running = 1;
    }
}

static void clock_tm_reset(void)
{
    tm_running = 0;
    tm_done_alert = 0;
    if (tm_duration_ms < CLOCK_TIMER_MIN_MS) tm_duration_ms = CLOCK_TIMER_DEF_MS;
    tm_remaining_ms = tm_duration_ms;
}

static void clock_compute_layout(int cx, int cy, int cw, int ch, struct ClockLayout *ly)
{
    k_memset(ly, 0, sizeof(*ly));
    ly->cx = cx;
    ly->cy = cy;
    ly->outer_w = cw;
    ly->outer_h = ch;

    int pad = cw >= 360 ? 6 : 4;
    ly->x = cx + pad;
    ly->y = cy + 4;
    ly->cw = cw - pad * 2;
    ly->ch = ch - 8;
    if (ly->cw < 100) ly->cw = 100;
    if (ly->ch < 80) ly->ch = 80;

    ly->has_status = ch >= 170;
    ly->status_y = cy + ch - UI_STATUS_H;

    int tab_h = ch >= 200 ? 24 : 21;
    int gap = 4;
    int tab_w = (ly->cw - gap * 2) / 3;
    for (int i = 0; i < 3; i++) {
        int tw = (i == 2) ? (ly->cw - 2 * (tab_w + gap)) : tab_w;
        ly->tabs[i] = (struct ClockRect){ ly->x + i * (tab_w + gap), ly->y, tw, tab_h };
    }

    ly->body_y = ly->y + tab_h + 6;
    ly->body_h = (ly->has_status ? (ly->status_y - ly->body_y - 6) : (cy + ch - ly->body_y - 4));
    if (ly->body_h < 60) ly->body_h = 60;
    ly->compact = ly->body_h < 230;

    /* Stopwatch layout */
    int sw_top_h = ly->compact ? 76 : 114;
    if (sw_top_h > ly->body_h) sw_top_h = ly->body_h;
    ly->sw_top_card = (struct ClockRect){ ly->x, ly->body_y, ly->cw, sw_top_h };
    int sw_btn_h = ly->compact ? 22 : 26;
    int sw_btn_w = (ly->cw - 36) / 3;
    if (sw_btn_w > 120) sw_btn_w = 120;
    if (sw_btn_w < 68) sw_btn_w = 68;
    int sw_row_w = sw_btn_w * 3 + 16;
    int sw_bx = ly->x + (ly->cw - sw_row_w) / 2;
    int sw_by = ly->sw_top_card.y + sw_top_h - sw_btn_h - (ly->compact ? 6 : 12);
    for (int i = 0; i < 3; i++) {
        ly->sw_btns[i] = (struct ClockRect){ sw_bx + i * (sw_btn_w + 8), sw_by, sw_btn_w, sw_btn_h };
    }
    int lap_y = ly->sw_top_card.y + sw_top_h + 8;
    int lap_h = ly->body_y + ly->body_h - lap_y;
    if (lap_h >= 40) {
        ly->sw_lap_card = (struct ClockRect){ ly->x, lap_y, ly->cw, lap_h };
    }

    /* Timer layout */
    if (ly->compact) {
        int top_h = 54;
        if (top_h > ly->body_h - 76) top_h = ly->body_h - 76;
        if (top_h < 38) top_h = 38;
        ly->tm_top_card = (struct ClockRect){ ly->x, ly->body_y, ly->cw, top_h };
        int cy = ly->body_y + top_h + 4;
        int bh = 21;
        int pw = (ly->cw - 12) / 4;
        for (int i = 0; i < 4; i++) {
            int w4 = (i == 3) ? (ly->cw - 3 * (pw + 4)) : pw;
            ly->tm_presets[i] = (struct ClockRect){ ly->x + i * (pw + 4), cy, w4, bh };
        }
        int aw = (ly->cw - 8) / 3;
        for (int i = 0; i < 3; i++) {
            int w3 = (i == 2) ? (ly->cw - 2 * (aw + 4)) : aw;
            ly->tm_adjust[i] = (struct ClockRect){ ly->x + i * (aw + 4), cy + bh + 4, w3, bh };
        }
        int act_w = (ly->cw - 6) / 2;
        ly->tm_actions[0] = (struct ClockRect){ ly->x, cy + (bh + 4) * 2, act_w, bh };
        ly->tm_actions[1] = (struct ClockRect){ ly->x + act_w + 6, cy + (bh + 4) * 2, ly->cw - act_w - 6, bh };
    } else {
        int ctrl_h = 136;
        int top_h = ly->body_h - ctrl_h - 8;
        if (top_h > 180) top_h = 180;
        if (top_h < 104) top_h = 104;
        ly->tm_top_card = (struct ClockRect){ ly->x, ly->body_y, ly->cw, top_h };
        ly->tm_ctrl_card = (struct ClockRect){ ly->x, ly->body_y + top_h + 8, ly->cw, ctrl_h };

        int ix = ly->tm_ctrl_card.x + 12;
        int iw = ly->tm_ctrl_card.w - 24;
        int iy = ly->tm_ctrl_card.y + 12;
        int label_w = iw >= 360 ? 74 : 0;
        int bx = ix + label_w;
        int bw = iw - label_w;
        int bh = 26;

        int pw = (bw - 18) / 4;
        for (int i = 0; i < 4; i++) {
            int w4 = (i == 3) ? (bw - 3 * (pw + 6)) : pw;
            ly->tm_presets[i] = (struct ClockRect){ bx + i * (pw + 6), iy, w4, bh };
        }
        int aw = (bw - 12) / 3;
        for (int i = 0; i < 3; i++) {
            int w3 = (i == 2) ? (bw - 2 * (aw + 6)) : aw;
            ly->tm_adjust[i] = (struct ClockRect){ bx + i * (aw + 6), iy + 36, w3, bh };
        }
        int act_w = (iw - 10) / 2;
        if (act_w > 180) act_w = 180;
        int act_total = act_w * 2 + 10;
        int act_x = ix + (iw - act_total) / 2;
        ly->tm_actions[0] = (struct ClockRect){ act_x, iy + 78, act_w, 30 };
        ly->tm_actions[1] = (struct ClockRect){ act_x + act_w + 10, iy + 78, act_w, 30 };
    }
}

static void clock_button(struct ClockRect r, const char *label, int active)
{
    if (r.w <= 0 || r.h <= 0) return;
    int hov = point_in_rect(ui_hover_x, ui_hover_y, r.x, r.y, r.w, r.h);
    ui_button(r.x, r.y, r.w, r.h, label, active, hov);
}

static int clock_hit(struct ClockRect r, int mx, int my)
{
    return r.w > 0 && r.h > 0 && point_in_rect(mx, my, r.x, r.y, r.w, r.h);
}

static void clock_draw_world_rows(int x, int y, int w, int h, int hour, int minute, int second)
{
    int header_h = h >= 140 ? 22 : 0;
    if (header_h) {
        ui_header_bar(x + 1, y + 1, w - 2, "WORLD CLOCKS", accent_color());
    }
    int list_y = y + header_h + 4;
    int list_h = h - header_h - 8;
    int row_h = list_h / CLOCK_WORLD_COUNT;
    if (row_h < 16) row_h = 16;
    if (row_h > 44) row_h = 44;

    int show_sec = w >= 200;
    int show_zone = w >= 270;

    for (int i = 0; i < CLOCK_WORLD_COUNT; i++) {
        int ry = list_y + i * row_h;
        if (ry + 14 > y + h - 2) break;
        const struct ClockCity *city = &clock_cities[i];
        u32 row_bg = (i & 1) ? RGB(246, 249, 251) : RGB(255, 255, 255);
        fill_rect(x + 2, ry, w - 4, row_h - 1, row_bg);
        if (i + 1 < CLOCK_WORLD_COUNT && ry + row_h < y + h - 3) {
            ui_hline(x + 8, ry + row_h - 1, w - 16, RGB(228, 234, 239));
        }

        int raw_h = hour + city->offset_h;
        int day_wrap = 0;
        if (raw_h < 0) {
            raw_h += 24;
            day_wrap = -1;
        } else if (raw_h >= 24) {
            raw_h -= 24;
            day_wrap = 1;
        }

        int ty = ry + (row_h - FONT_H) / 2;
        int is_day = (raw_h >= 6 && raw_h < 18);
        u32 dot_col = is_day ? RGB(232, 168, 42) : RGB(84, 110, 174);
        fill_rect(x + 10, ty + 3, 6, 6, dot_col);

        /* City name */
        int name_x = x + 22;
        int name_w = show_zone ? 80 : 76;
        wm_text_fit(name_x, ty, name_w, city->name, RGB(20, 42, 58), row_bg);

        /* Offset tag (UTC+0, UTC-5, ...) */
        if (show_zone) {
            wm_text_fit(name_x + 84, ty, 60, city->zone, RGB(104, 118, 130), row_bg);
        }

        /* Formatted city time */
        char tbuf[16];
        rtc_format_time(tbuf, sizeof(tbuf), raw_h, minute, second);
        if (!show_sec && k_strlen(tbuf) >= 5) {
            tbuf[5] = 0;
        }

        /* Day-wrap indicator (+1d / -1d) and time right-aligned */
        int right_edge = x + w - 10;
        if (day_wrap != 0) {
            const char *tag = day_wrap > 0 ? "+1d" : "-1d";
            u32 tag_bg = day_wrap > 0 ? RGB(214, 240, 224) : RGB(248, 228, 212);
            u32 tag_fg = day_wrap > 0 ? RGB(24, 108, 56) : RGB(154, 72, 22);
            int tw = 3 * FONT_W + 8;
            int bx = right_edge - tw;
            int by = ry + (row_h - 15) / 2;
            fill_rect(bx, by, tw, 15, tag_bg);
            draw_rect(bx, by, tw, 15, ui_shade(tag_bg, -24));
            draw_text(bx + 4, by + 2, tag, tag_fg, tag_bg);
            right_edge = bx - 8;
        } else if (w >= 240) {
            right_edge -= 40;
        }

        int time_w = k_strlen(tbuf) * FONT_W;
        draw_text(right_edge - time_w, ty, tbuf, RGB(20, 42, 58), row_bg);
    }
}

static void clock_draw_world_tab(const struct ClockLayout *ly)
{
    int valid = rtc_now.valid;
    int hour = valid ? (int)rtc_now.hour : 0;
    int minute = valid ? (int)rtc_now.minute : 0;
    int second = valid ? (int)rtc_now.second : 0;

    char time_buf[16];
    char date_buf[48];
    char iso_buf[24];

    if (valid) {
        rtc_format_time(time_buf, sizeof(time_buf), hour, minute, second);
        date_buf[0] = 0;
        append_str(date_buf, sizeof(date_buf), rtc_weekday_short((int)rtc_now.weekday));
        append_str(date_buf, sizeof(date_buf), ", ");
        append_str(date_buf, sizeof(date_buf), rtc_month_short((int)rtc_now.month));
        append_str(date_buf, sizeof(date_buf), " ");
        append_u32(date_buf, sizeof(date_buf), (u32)rtc_now.day);
        append_str(date_buf, sizeof(date_buf), ", ");
        append_u32(date_buf, sizeof(date_buf), (u32)rtc_now.year);
        rtc_format_date(iso_buf, sizeof(iso_buf), (int)rtc_now.year, (int)rtc_now.month, (int)rtc_now.day);
    } else {
        str_copy(time_buf, "--:--:--", sizeof(time_buf));
        str_copy(date_buf, "RTC syncing...", sizeof(date_buf));
        str_copy(iso_buf, "----/--/--", sizeof(iso_buf));
    }

    if (ly->cw >= 440) {
        int left_w = (ly->cw * 44) / 100;
        if (left_w < 196) left_w = 196;
        if (left_w > 380) left_w = 380;
        int right_x = ly->x + left_w + 10;
        int right_w = ly->cw - left_w - 10;

        /* Left card: Analog dial + digital time + date */
        ui_card(ly->x, ly->body_y, left_w, ly->body_h);
        int hdr_h = ly->body_h >= 160 ? 22 : 0;
        if (hdr_h) {
            ui_header_bar(ly->x + 1, ly->body_y + 1, left_w - 2, "LOCAL / UTC CLOCK", accent_color());
        }

        int show_iso = ly->body_h >= 245;
        int text_block = show_iso ? 66 : (ly->body_h >= 180 ? 48 : 30);
        int dial_avail_h = ly->body_h - hdr_h - text_block - 16;
        int dial_avail_w = left_w - 28;
        int r = dial_avail_h < dial_avail_w ? dial_avail_h / 2 : dial_avail_w / 2;
        if (r > 94) r = 94;

        int cx = ly->x + left_w / 2;
        int info_y;
        if (r >= 22) {
            int cy = ly->body_y + hdr_h + 10 + r;
            clock_draw_analog(cx, cy, r, hour, minute, second);
            info_y = cy + r + 10;
        } else {
            info_y = ly->body_y + hdr_h + 12;
        }

        int big_w = k_strlen(time_buf) * FONT_W * 2;
        if (big_w <= left_w - 12 && info_y + 24 <= ly->body_y + ly->body_h - 6) {
            clock_draw_big_text(cx - big_w / 2, info_y, time_buf, RGB(20, 42, 58), RGB(255, 255, 255));
            info_y += 28;
        } else {
            int tw = k_strlen(time_buf) * FONT_W;
            draw_text(cx - tw / 2, info_y, time_buf, RGB(20, 42, 58), RGB(255, 255, 255));
            info_y += 16;
        }

        if (info_y + FONT_H <= ly->body_y + ly->body_h - 4) {
            int dw = k_strlen(date_buf) * FONT_W;
            int dx = dw < left_w - 12 ? cx - dw / 2 : ly->x + 6;
            wm_text_fit(dx, info_y, left_w - 12, date_buf, RGB(76, 94, 108), RGB(255, 255, 255));
            info_y += 18;
        }

        if (show_iso && info_y + 16 <= ly->body_y + ly->body_h - 4) {
            int bw = k_strlen(iso_buf) * FONT_W + 12;
            ui_badge(cx - bw / 2, info_y, iso_buf, RGB(232, 239, 244), RGB(52, 72, 88));
        }

        /* Right card: World clocks */
        ui_card(right_x, ly->body_y, right_w, ly->body_h);
        clock_draw_world_rows(right_x, ly->body_y, right_w, ly->body_h, hour, minute, second);
    } else {
        /* Narrow window: compact top clock + world list below */
        int top_h = ly->body_h >= 210 ? 96 : 62;
        ui_card(ly->x, ly->body_y, ly->cw, top_h);
        int r = (top_h - 14) / 2;
        if (r > 38) r = 38;
        int text_x = ly->x + 12;
        if (r >= 20) {
            clock_draw_analog(ly->x + 12 + r, ly->body_y + top_h / 2, r, hour, minute, second);
            text_x = ly->x + 24 + r * 2;
        }
        int tw_avail = ly->x + ly->cw - text_x - 8;
        int ty = ly->body_y + (top_h >= 84 ? 18 : 10);
        if (tw_avail >= 8 * FONT_W * 2) {
            clock_draw_big_text(text_x, ty, time_buf, RGB(20, 42, 58), RGB(255, 255, 255));
            ty += 28;
        } else {
            wm_text_fit(text_x, ty, tw_avail, time_buf, RGB(20, 42, 58), RGB(255, 255, 255));
            ty += 16;
        }
        wm_text_fit(text_x, ty, tw_avail, date_buf, RGB(82, 98, 110), RGB(255, 255, 255));
        if (top_h >= 84) {
            wm_text_fit(text_x, ty + 16, tw_avail, iso_buf, RGB(112, 126, 138), RGB(255, 255, 255));
        }

        int wy = ly->body_y + top_h + 6;
        int wh = ly->body_y + ly->body_h - wy;
        if (wh >= 40) {
            ui_card(ly->x, wy, ly->cw, wh);
            clock_draw_world_rows(ly->x, wy, ly->cw, wh, hour, minute, second);
        }
    }
}

static void clock_draw_stopwatch_tab(const struct ClockLayout *ly)
{
    u32 now = platform_ticks_ms();
    u32 elapsed = clock_sw_elapsed(now);
    char disp[24];
    clock_format_ms(disp, sizeof(disp), elapsed, 2);

    /* Top readout + controls card */
    ui_card(ly->sw_top_card.x, ly->sw_top_card.y, ly->sw_top_card.w, ly->sw_top_card.h);

    if (!ly->compact) {
        const char *st = sw_running ? "RUNNING" : (sw_accum_ms > 0 ? "PAUSED" : "READY");
        u32 st_bg = sw_running ? accent_color() : (sw_accum_ms > 0 ? RGB(230, 168, 52) : RGB(226, 232, 238));
        u32 st_fg = (sw_running || sw_accum_ms > 0) ? RGB(255, 255, 255) : RGB(72, 88, 100);
        int bw = k_strlen(st) * FONT_W + 12;
        ui_badge(ly->sw_top_card.x + ly->sw_top_card.w - bw - 10, ly->sw_top_card.y + 10, st, st_bg, st_fg);
        draw_text(ly->sw_top_card.x + 12, ly->sw_top_card.y + 12, "PRECISION STOPWATCH", RGB(86, 100, 112), RGB(255, 255, 255));
    }

    int big_w = k_strlen(disp) * FONT_W * 2;
    int tx = ly->sw_top_card.x + (ly->sw_top_card.w - big_w) / 2;
    int ty = ly->sw_top_card.y + (ly->compact ? 10 : 34);
    clock_draw_big_text(tx, ty, disp, sw_running ? accent_color() : RGB(20, 42, 58), RGB(255, 255, 255));

    const char *start_lbl = sw_running ? "Pause" : (sw_accum_ms > 0 ? "Resume" : "Start");
    clock_button(ly->sw_btns[0], start_lbl, sw_running);
    clock_button(ly->sw_btns[1], "Lap", 0);
    clock_button(ly->sw_btns[2], "Reset", 0);

    /* Lap history card */
    if (ly->sw_lap_card.h < 40) return;
    ui_card(ly->sw_lap_card.x, ly->sw_lap_card.y, ly->sw_lap_card.w, ly->sw_lap_card.h);

    char hdr[32];
    str_copy(hdr, "LAPS (", sizeof(hdr));
    append_u32(hdr, sizeof(hdr), (u32)sw_lap_count);
    append_str(hdr, sizeof(hdr), " / 8)");
    ui_header_bar(ly->sw_lap_card.x + 1, ly->sw_lap_card.y + 1, ly->sw_lap_card.w - 2, hdr, accent_color());

    int col_y = ly->sw_lap_card.y + 23;
    int col_x = ly->sw_lap_card.x + 1;
    int col_w = ly->sw_lap_card.w - 2;
    ui_list_header(col_x, col_y, col_w);
    int c1 = col_x + 10;
    int c2 = col_x + col_w / 3;
    int c3 = col_x + (col_w * 2) / 3;
    draw_text(c1, col_y + 4, "LAP", RGB(76, 92, 106), RGB(232, 238, 241));
    draw_text(c2, col_y + 4, "SPLIT", RGB(76, 92, 106), RGB(232, 238, 241));
    draw_text(c3, col_y + 4, "TOTAL", RGB(76, 92, 106), RGB(232, 238, 241));

    int row_y = col_y + 22;
    int bottom = ly->sw_lap_card.y + ly->sw_lap_card.h - 4;
    if (sw_lap_count == 0) {
        wm_text_fit(c1, row_y + 8, col_w - 20, "Press Space to start, L to record a lap.", RGB(108, 120, 130), RGB(255, 255, 255));
        return;
    }

    int row_h = (bottom - row_y) / CLOCK_MAX_LAPS;
    if (row_h < 16) row_h = 16;
    if (row_h > 26) row_h = 26;

    /* Show newest lap at top so latest split is immediately visible. */
    for (int idx = 0; idx < sw_lap_count; idx++) {
        int lap_i = sw_lap_count - 1 - idx;
        int ry = row_y + idx * row_h;
        if (ry + 14 > bottom) break;
        u32 bg = (idx & 1) ? RGB(246, 249, 251) : RGB(255, 255, 255);
        fill_rect(col_x + 1, ry, col_w - 2, row_h, bg);

        u32 total = sw_laps[lap_i];
        u32 split = lap_i == 0 ? total : (total - sw_laps[lap_i - 1]);
        char num_buf[12], split_buf[20], total_buf[20];
        str_copy(num_buf, "#", sizeof(num_buf));
        append_u32(num_buf, sizeof(num_buf), (u32)(lap_i + 1));
        clock_format_ms(split_buf, sizeof(split_buf), split, 2);
        clock_format_ms(total_buf, sizeof(total_buf), total, 2);

        int rty = ry + (row_h - FONT_H) / 2;
        draw_text(c1, rty, num_buf, accent_color(), bg);
        wm_text_fit(c2, rty, c3 - c2 - 6, split_buf, RGB(58, 74, 88), bg);
        wm_text_fit(c3, rty, col_x + col_w - c3 - 6, total_buf, RGB(20, 42, 58), bg);
    }
}

static void clock_draw_timer_tab(const struct ClockLayout *ly)
{
    u32 rem = tm_remaining_ms;
    u32 dur = tm_duration_ms > 0 ? tm_duration_ms : CLOCK_TIMER_DEF_MS;

    int pct = 0;
    if (rem == 0) {
        pct = 100;
    } else if (rem < dur) {
        u32 elapsed = dur - rem;
        if (dur > 40000000u) {
            pct = (int)(((elapsed / 1000u) * 100u) / (dur / 1000u));
        } else {
            pct = (int)((elapsed * 100u) / dur);
        }
    }

    char disp[24];
    if (rem == 0) {
        str_copy(disp, "00:00", sizeof(disp));
    } else if (tm_running || (rem % 1000u) != 0) {
        clock_format_ms(disp, sizeof(disp), rem, 1);
    } else {
        clock_format_ms(disp, sizeof(disp), rem, 0);
    }

    u32 alert_col = RGB(212, 74, 48);
    u32 bar_col = tm_done_alert ? alert_col : accent_color();

    /* Top display card */
    ui_card(ly->tm_top_card.x, ly->tm_top_card.y, ly->tm_top_card.w, ly->tm_top_card.h);

    if (ly->compact) {
        int big_w = k_strlen(disp) * FONT_W * 2;
        int tx = ly->tm_top_card.x + (ly->tm_top_card.w - big_w) / 2;
        clock_draw_big_text(tx, ly->tm_top_card.y + 6, disp, tm_done_alert ? alert_col : RGB(20, 42, 58), RGB(255, 255, 255));
        ui_progress(ly->tm_top_card.x + 12, ly->tm_top_card.y + ly->tm_top_card.h - 16, ly->tm_top_card.w - 24, pct, bar_col);
    } else {
        if (tm_done_alert) {
            fill_rect(ly->tm_top_card.x + 1, ly->tm_top_card.y + 1, ly->tm_top_card.w - 2, 22, alert_col);
            wm_text_fit(ly->tm_top_card.x + 10, ly->tm_top_card.y + 6, ly->tm_top_card.w - 20,
                        "TIMER FINISHED - Countdown reached 00:00", RGB(255, 255, 255), alert_col);
        } else {
            const char *st = tm_running ? "RUNNING" : (rem < dur && rem > 0 ? "PAUSED" : "READY");
            u32 st_bg = tm_running ? accent_color() : (rem < dur ? RGB(230, 168, 52) : RGB(226, 232, 238));
            u32 st_fg = (tm_running || rem < dur) ? RGB(255, 255, 255) : RGB(72, 88, 100);
            int bw = k_strlen(st) * FONT_W + 12;
            ui_badge(ly->tm_top_card.x + ly->tm_top_card.w - bw - 10, ly->tm_top_card.y + 10, st, st_bg, st_fg);

            char target[32];
            char dur_str[16];
            clock_format_ms(dur_str, sizeof(dur_str), dur, 0);
            str_copy(target, "COUNTDOWN  Target ", sizeof(target));
            append_str(target, sizeof(target), dur_str);
            wm_text_fit(ly->tm_top_card.x + 12, ly->tm_top_card.y + 12,
                        ly->tm_top_card.w - bw - 28, target, RGB(86, 100, 112), RGB(255, 255, 255));
        }

        int big_w = k_strlen(disp) * FONT_W * 2;
        int tx = ly->tm_top_card.x + (ly->tm_top_card.w - big_w) / 2;
        int ty = ly->tm_top_card.y + (ly->tm_top_card.h - 24) / 2 - 4;
        if (ty < ly->tm_top_card.y + 28) ty = ly->tm_top_card.y + 28;
        clock_draw_big_text(tx, ty, disp, tm_done_alert ? alert_col : (tm_running ? accent_color() : RGB(20, 42, 58)), RGB(255, 255, 255));

        int bar_y = ly->tm_top_card.y + ly->tm_top_card.h - 22;
        int bar_w = ly->tm_top_card.w - 64;
        if (bar_w < 80) bar_w = ly->tm_top_card.w - 24;
        ui_progress(ly->tm_top_card.x + 12, bar_y, bar_w, pct, bar_col);
        if (ly->tm_top_card.w >= 160) {
            char pbuf[8];
            pbuf[0] = 0;
            append_u32(pbuf, sizeof(pbuf), (u32)pct);
            append_str(pbuf, sizeof(pbuf), "%");
            draw_text(ly->tm_top_card.x + 12 + bar_w + 8, bar_y - 1, pbuf, RGB(76, 92, 106), RGB(255, 255, 255));
        }
    }

    /* Controls card */
    if (!ly->compact && ly->tm_ctrl_card.h > 0) {
        ui_card(ly->tm_ctrl_card.x, ly->tm_ctrl_card.y, ly->tm_ctrl_card.w, ly->tm_ctrl_card.h);
        if (ly->tm_ctrl_card.w >= 384) {
            draw_text(ly->tm_ctrl_card.x + 12, ly->tm_presets[0].y + 7, "PRESETS", RGB(86, 100, 112), RGB(255, 255, 255));
            draw_text(ly->tm_ctrl_card.x + 12, ly->tm_adjust[0].y + 7, "ADJUST", RGB(86, 100, 112), RGB(255, 255, 255));
        }
    }

    for (int i = 0; i < 4; i++) {
        int active = !tm_running && !tm_done_alert &&
                     tm_duration_ms == clock_timer_presets[i] &&
                     tm_remaining_ms == clock_timer_presets[i];
        clock_button(ly->tm_presets[i], clock_timer_preset_labels[i], active);
    }

    clock_button(ly->tm_adjust[0], "-10s", 0);
    clock_button(ly->tm_adjust[1], "+10s", 0);
    clock_button(ly->tm_adjust[2], "+1m", 0);

    const char *act_lbl = tm_running ? "Pause" : (tm_remaining_ms < tm_duration_ms && tm_remaining_ms > 0 ? "Resume" : "Start");
    clock_button(ly->tm_actions[0], act_lbl, tm_running);
    clock_button(ly->tm_actions[1], "Reset", 0);
}

static void app_clock_init(void)
{
    clock_mode = CLOCK_MODE_WORLD;
    sw_running = 0;
    sw_start_ms = 0;
    sw_accum_ms = 0;
    sw_lap_count = 0;
    k_memset(sw_laps, 0, sizeof(sw_laps));
    tm_running = 0;
    tm_duration_ms = CLOCK_TIMER_DEF_MS;
    tm_remaining_ms = CLOCK_TIMER_DEF_MS;
    tm_last_ms = 0;
    tm_done_alert = 0;
    clock_last_draw_sec = -1;
    clock_last_sw_tick = 0;
}

__attribute__((unused))
static int app_clock_timer_active(void)
{
    return tm_running ? 1 : 0;
}

/* Returns:
 *   2 when background countdown timer expires (studio_tick ALWAYS redraws),
 *   1 when visible Clock view needs a refresh (studio_tick gates on visibility),
 *   0 when idle. */
static int app_clock_tick(u32 now)
{
    int dirty = 0;
    if (tm_running) {
        u32 dt = now - tm_last_ms;
        tm_last_ms = now;
        if (dt >= tm_remaining_ms) {
            tm_remaining_ms = 0;
            tm_running = 0;
            tm_done_alert = 1;
            notify_post("Timer Finished", "Countdown reached 00:00", NOTIFY_WARN);
            a11y_trigger_bell();
            if (audio_available() && !audio_muted() && audio_volume()) {
                audio_test();
            }
            return 2;
        }
        if (dt > 0) {
            u32 prev_tenth = tm_remaining_ms / 100u;
            u32 prev_sec = tm_remaining_ms / 1000u;
            tm_remaining_ms -= dt;
            if ((clock_mode == CLOCK_MODE_TIMER && (tm_remaining_ms / 100u) != prev_tenth) ||
                (tm_remaining_ms / 1000u) != prev_sec) {
                dirty = 1;
            }
        }
    }
    if (sw_running && (u32)(now - clock_last_sw_tick) >= 50u) {
        clock_last_sw_tick = now;
        if (clock_mode == CLOCK_MODE_STOPWATCH) {
            dirty = 1;
        }
    }
    if (rtc_now.valid && (int)rtc_now.second != clock_last_draw_sec) {
        clock_last_draw_sec = (int)rtc_now.second;
        if (clock_mode == CLOCK_MODE_WORLD) {
            dirty = 1;
        }
    }
    return dirty;
}

static void app_clock_draw(struct Window *w, int cx, int cy, int cw, int ch)
{
    (void)w;
    if (cw <= 0 || ch <= 0) return;

    struct ClockLayout ly;
    clock_compute_layout(cx, cy, cw, ch, &ly);
    if (rtc_now.valid) {
        clock_last_draw_sec = (int)rtc_now.second;
    }

    /* Sub-tab labels with live running indicators. */
    char tab1[24], tab2[24];
    const char *tab0 = ly.cw >= 400 ? "Clock & World" : "Clock";
    str_copy(tab1, sw_running ? "Stopwatch *" : "Stopwatch", sizeof(tab1));
    if (tm_running) {
        char trem[12];
        clock_format_ms(trem, sizeof(trem), ((tm_remaining_ms + 999u) / 1000u) * 1000u, 0);
        str_copy(tab2, "Timer ", sizeof(tab2));
        append_str(tab2, sizeof(tab2), trem);
    } else if (tm_done_alert) {
        str_copy(tab2, "Timer !", sizeof(tab2));
    } else {
        str_copy(tab2, "Timer", sizeof(tab2));
    }

    clock_button(ly.tabs[0], tab0, clock_mode == CLOCK_MODE_WORLD);
    clock_button(ly.tabs[1], tab1, clock_mode == CLOCK_MODE_STOPWATCH);
    clock_button(ly.tabs[2], tab2, clock_mode == CLOCK_MODE_TIMER);

    if (clock_mode == CLOCK_MODE_WORLD) {
        clock_draw_world_tab(&ly);
    } else if (clock_mode == CLOCK_MODE_STOPWATCH) {
        clock_draw_stopwatch_tab(&ly);
    } else {
        clock_draw_timer_tab(&ly);
    }

    if (ly.has_status) {
        const char *left = clock_mode == CLOCK_MODE_WORLD ? "Tab switch view" :
                           clock_mode == CLOCK_MODE_STOPWATCH ? "Space Start/Pause  L Lap  R Reset" :
                           "Space Start/Pause  R Reset  1-4 Presets";
        const char *right = tm_running ? "Timer active" :
                            tm_done_alert ? "Timer finished" :
                            (rtc_now.valid ? "CMOS RTC (UTC)" : "RTC unavailable");
        ui_statusbar(cx, ly.status_y, cw, left, right);
    }
}

static int app_clock_key(int key)
{
    u32 now = platform_ticks_ms();
    if (key == KEY_TAB) {
        clock_mode = (clock_mode + (keyboard_shift ? 2 : 1)) % 3;
        return 1;
    }
    if (clock_mode == CLOCK_MODE_STOPWATCH) {
        if (key == ' ' || key == KEY_ENTER) {
            clock_sw_toggle(now);
            return 1;
        }
        if (key == 'l' || key == 'L') {
            clock_sw_lap(now);
            return 1;
        }
        if (key == 'r' || key == 'R') {
            clock_sw_reset();
            return 1;
        }
        return 0;
    }
    if (clock_mode == CLOCK_MODE_TIMER) {
        if (key == ' ' || key == KEY_ENTER) {
            clock_tm_toggle(now);
            return 1;
        }
        if (key == 'r' || key == 'R') {
            clock_tm_reset();
            return 1;
        }
        if (key == '-') {
            clock_tm_adjust(-10);
            return 1;
        }
        if (key == '+' || key == '=') {
            clock_tm_adjust(10);
            return 1;
        }
        if (key == ']') {
            clock_tm_adjust(60);
            return 1;
        }
        if (key >= '1' && key <= '4') {
            clock_tm_set_preset(clock_timer_presets[key - '1']);
            return 1;
        }
        if (key == KEY_ESC && tm_done_alert) {
            tm_done_alert = 0;
            return 1;
        }
        return 0;
    }
    return 0;
}

static int app_clock_click(struct Window *w, int cx, int cy, int cw, int ch, int mx, int my)
{
    (void)w;
    if (cw <= 0 || ch <= 0) return 0;

    struct ClockLayout ly;
    clock_compute_layout(cx, cy, cw, ch, &ly);
    u32 now = platform_ticks_ms();

    for (int i = 0; i < 3; i++) {
        if (clock_hit(ly.tabs[i], mx, my)) {
            clock_mode = i;
            return 1;
        }
    }

    if (clock_mode == CLOCK_MODE_STOPWATCH) {
        if (clock_hit(ly.sw_btns[0], mx, my)) {
            clock_sw_toggle(now);
            return 1;
        }
        if (clock_hit(ly.sw_btns[1], mx, my)) {
            clock_sw_lap(now);
            return 1;
        }
        if (clock_hit(ly.sw_btns[2], mx, my)) {
            clock_sw_reset();
            return 1;
        }
    } else if (clock_mode == CLOCK_MODE_TIMER) {
        for (int i = 0; i < 4; i++) {
            if (clock_hit(ly.tm_presets[i], mx, my)) {
                clock_tm_set_preset(clock_timer_presets[i]);
                return 1;
            }
        }
        if (clock_hit(ly.tm_adjust[0], mx, my)) {
            clock_tm_adjust(-10);
            return 1;
        }
        if (clock_hit(ly.tm_adjust[1], mx, my)) {
            clock_tm_adjust(10);
            return 1;
        }
        if (clock_hit(ly.tm_adjust[2], mx, my)) {
            clock_tm_adjust(60);
            return 1;
        }
        if (clock_hit(ly.tm_actions[0], mx, my)) {
            clock_tm_toggle(now);
            return 1;
        }
        if (clock_hit(ly.tm_actions[1], mx, my)) {
            clock_tm_reset();
            return 1;
        }
        if (tm_done_alert && clock_hit(ly.tm_top_card, mx, my)) {
            tm_done_alert = 0;
            return 1;
        }
    }
    return 0;
}
