/* System monitor, activity log, live performance dashboard, hardware/OS
 * diagnostics, and ring-3 job inspector sharing the live kernel registries. */

#ifndef DIAG_CHECK_COUNT
#define DIAG_CHECK_COUNT 10
#endif
static void diag_run_all(void);
static int diag_pass_count(void);
static void diag_format_row(int idx, char *out, int cap, int *passed_out);
static int diag_export_report(const char *path);

#define SYSTEM_EVENT_COUNT 12
#define SYSTEM_PAGES 6
#define SYSTEM_OVERVIEW_LINES 13
#define SYSTEM_MONITOR_STEPS 8

enum {
    SYSTEM_PAGE_OVERVIEW = 0,
    SYSTEM_PAGE_WINDOWS  = 1,
    SYSTEM_PAGE_EVENTS   = 2,
    SYSTEM_PAGE_MONITOR  = 3,
    SYSTEM_PAGE_DIAG     = 4,
    SYSTEM_PAGE_JOBS     = 5
};

static struct { char text[112]; unsigned at; } system_events[SYSTEM_EVENT_COUNT];
static int event_head, event_count;
static int system_page, system_row;
static int system_diag_init, system_diag_status;

static void activity_note(const char *message)
{
    if (!message || !*message) return;
    int last = (event_head + SYSTEM_EVENT_COUNT - 1) % SYSTEM_EVENT_COUNT;
    if (event_count && str_eq_ci(message, system_events[last].text)) return;
    str_copy(system_events[event_head].text, message, (int)sizeof(system_events[event_head].text));
    system_events[event_head].at = platform_ticks_ms() / 1000u;
    event_head = (event_head + 1) % SYSTEM_EVENT_COUNT;
    if (event_count < SYSTEM_EVENT_COUNT) event_count++;
}

static int system_window_list(int *list)
{
    int n = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].used && !windows[i].closed) list[n++] = i;
    return n;
}

static void build_label(char *out, int cap)
{
    extern const u8 __build_digest[];
    const char digits[] = "0123456789abcdef";
    char id[13];
    for (int i = 0; i < 6; i++) {
        id[2 * i] = digits[__build_digest[i] >> 4];
        id[2 * i + 1] = digits[__build_digest[i] & 15];
    }
    id[12] = 0;
    str_copy(out, native_ready ? "VibeOS 0.3 i386 + x64 / build " : "VibeOS 0.3 i386 / build ", cap);
    append_str(out, cap, id);
}

static void system_fs_usage(u32 *used_nodes_out, u32 *used_bytes_out)
{
    u32 used = 0, bytes = 0;
    if (fs_is_dir(FS_ROOT)) {
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (!fs_dir[i].used) continue;
            used++;
            if (fs_is_file(i)) bytes += fs_dir[i].size;
        }
    }
    if (used_nodes_out) *used_nodes_out = used;
    if (used_bytes_out) *used_bytes_out = bytes;
}

static void system_ensure_diag(void)
{
    if (!system_diag_init) {
        diag_run_all();
        system_diag_init = 1;
    }
}

static void system_diag_rerun(void)
{
    diag_run_all();
    system_diag_init = 1;
    system_diag_status = 3;
}

static void system_diag_export(void)
{
    int ok = diag_export_report("/home/user/diag.txt");
    system_diag_init = 1;
    system_diag_status = ok ? 1 : 2;
    activity_note(ok ? "Diagnostics exported to /home/user/diag.txt"
                     : "Failed to export /home/user/diag.txt");
}

static int system_overview_line(int index, char *out, int cap)
{
    out[0] = 0;
    switch (index) {
    case 0:
        build_label(out, cap);
        break;
    case 1:
        rtc_refresh();
        str_copy(out, "RTC: ", cap);
        if (rtc_now.valid) {
            char iso[24];
            rtc_format_iso(iso, (int)sizeof(iso));
            append_str(out, cap, iso);
            append_str(out, cap, " UTC");
        } else {
            append_str(out, cap, "unavailable");
        }
        break;
    case 2:
        append_u32(out, cap, memory_bytes / 1048576u);
        append_str(out, cap, " MiB usable RAM");
        break;
    case 3: {
        if (!fs_is_dir(FS_ROOT)) {
            str_copy(out, "VibeFS: Storage unavailable", cap);
        } else {
            u32 used = 0, bytes = 0;
            u32 max_slots = (u32)(FS_MAX_NODES - 1);
            system_fs_usage(&used, &bytes);
            u32 free_slots = max_slots > used ? max_slots - used : 0u;
            str_copy(out, "VibeFS: ", cap);
            append_u32(out, cap, used);
            append_str(out, cap, "/");
            append_u32(out, cap, max_slots);
            append_str(out, cap, " slots (");
            append_u32(out, cap, free_slots);
            append_str(out, cap, " free, ");
            append_u32(out, cap, (bytes + 1023u) / 1024u);
            append_str(out, cap, " KiB)");
        }
        break;
    }
    case 4: {
        u32 apps = appfs_count();
        str_copy(out, "AppFS: ", cap);
        if (apps) {
            append_u32(out, cap, apps);
            append_str(out, cap, apps == 1u ? " installed file" : " installed files");
        } else {
            append_str(out, cap, "unavailable (0 files)");
        }
        break;
    }
    case 5: {
        str_copy(out, "ELF64: ", cap);
        if (native_ready) {
            u32 total = native_web_slot ? 2u : 1u;
            u32 busy = (processes[0].services ? 1u : 0u) +
                       (native_web_slot && processes[1].services ? 1u : 0u);
            append_u32(out, cap, busy);
            append_str(out, cap, "/");
            append_u32(out, cap, total);
            append_str(out, cap, total == 1u ? " slot active (ready)" : " slots active (ready)");
        } else {
            append_str(out, cap, "inactive (needs x64 + 256 MiB)");
        }
        break;
    }
    case 6:
        display_label(out, cap);
        append_str(out, cap, desktop_gpu ? " VirGL 3D" :
                   display_device == DISPLAY_VMWARE ? " VMware SVGA" :
                   display_device == DISPLAY_BOCHS ? " QEMU VGA" : " BIOS framebuffer");
        append_str(out, cap, " / ");
        append_u32(out, cap, pacing_rate());
        append_str(out, cap, " Hz target");
        break;
    case 7:
        str_copy(out, vmmouse_present ? "Absolute pointer / PS/2 keyboard"
                                      : "PS/2 mouse and keyboard", cap);
        break;
    case 8:
        str_copy(out, audio_output(), cap);
        break;
    case 9:
        str_copy(out, net_status(), cap);
        break;
    case 10: {
        int any = 0;
        str_copy(out, "Accessibility: ", cap);
        if (a11y_high_contrast)  { append_str(out, cap, any ? ", Contrast" : "Contrast"); any = 1; }
        if (a11y_large_cursor)   { append_str(out, cap, any ? ", Cursor"   : "Cursor");   any = 1; }
        if (a11y_bold_text)      { append_str(out, cap, any ? ", Bold"     : "Bold");     any = 1; }
        if (a11y_sticky_keys)    { append_str(out, cap, any ? ", Sticky"   : "Sticky");   any = 1; }
        if (a11y_reduced_motion) { append_str(out, cap, any ? ", Motion"   : "Motion");   any = 1; }
        if (a11y_visual_bell)    { append_str(out, cap, any ? ", Bell"     : "Bell");     any = 1; }
        if (a11y_loupe)          { append_str(out, cap, any ? ", Loupe"    : "Loupe");    any = 1; }
        if (!any) append_str(out, cap, "standard");
        break;
    }
    case 11:
        append_u32(out, cap, frame_count);
        append_str(out, cap, frame_count == 1u ? " desktop frame / last " : " desktop frames / last ");
        append_u32(out, cap, frame_time_ms);
        append_str(out, cap, " ms");
        break;
    case 12:
        append_u32(out, cap, platform_ticks_ms() / 1000u);
        append_str(out, cap, " seconds since boot");
        break;
    default:
        return 0;
    }
    return 1;
}

static void system_line(int page, int row, char *out, int cap)
{
    out[0] = 0;
    if (page == SYSTEM_PAGE_OVERVIEW) {
        system_overview_line(row, out, cap);
    } else if (page == SYSTEM_PAGE_WINDOWS) {
        int list[MAX_WINDOWS], n = system_window_list(list);
        if (row < 0 || row >= n) return;
        struct Window *w = &windows[list[row]];
        str_copy(out, w->title, cap);
        append_str(out, cap, w->workspace ? "  Desk 2" : "  Desk 1");
        if (w->minimized) append_str(out, cap, "  Minimized");
        else if (w->app == APP_BROWSER &&
                 (web.state == WEB_DNS || web.state == WEB_CONNECT || web.state == WEB_RECEIVE))
            append_str(out, cap, "  Loading");
        else if (w->app == APP_EDITOR && editor_dirty)
            append_str(out, cap, "  Unsaved");
    } else if (page == SYSTEM_PAGE_EVENTS) {
        if (row < 0 || row >= event_count) return;
        int i = (event_head + SYSTEM_EVENT_COUNT - row - 1) % SYSTEM_EVENT_COUNT;
        append_u32(out, cap, system_events[i].at);
        append_str(out, cap, "s  ");
        append_str(out, cap, system_events[i].text);
    } else if (page == SYSTEM_PAGE_DIAG) {
        system_ensure_diag();
        diag_format_row(row, out, cap, NULL);
    } else if (page == SYSTEM_PAGE_JOBS) {
        if (row == 0) str_copy(out, job_name, cap);
        else if (row == 1) str_copy(out, job_message, cap);
        else if (row == 2) {
            append_u32(out, cap, job_slices);
            append_str(out, cap, " CPU dispatches / ring 3");
        }
    }
}

static void system_copy_report(void)
{
    char report[3072];
    char line[160];
    int list[MAX_WINDOWS];
    static const int pages[4] = {
        SYSTEM_PAGE_OVERVIEW, SYSTEM_PAGE_WINDOWS,
        SYSTEM_PAGE_EVENTS, SYSTEM_PAGE_JOBS
    };
    int counts[4];
    report[0] = 0;
    counts[0] = SYSTEM_OVERVIEW_LINES;
    counts[1] = system_window_list(list);
    counts[2] = event_count;
    counts[3] = job_state == JOB_EMPTY ? 0 : 3;
    for (int s = 0; s < 4; s++) {
        int page = pages[s];
        if (s == 1) {
            net_details(line, sizeof(line));
            append_str(report, (int)sizeof(report), line);
            append_str(report, (int)sizeof(report), "\nWindows\n");
        } else if (s == 2) {
            append_str(report, (int)sizeof(report), "Recent events\n");
        } else if (s == 3) {
            append_str(report, (int)sizeof(report), "Protected job\n");
        }
        for (int i = 0; i < counts[s]; i++) {
            system_line(page, i, line, (int)sizeof(line));
            append_str(report, (int)sizeof(report), line);
            append_str(report, (int)sizeof(report), "\n");
        }
    }
    clipboard_set(report, k_strlen(report));
    activity_note("System report copied to the desktop clipboard");
    system_page = SYSTEM_PAGE_EVENTS;
    system_row = 0;
}

static int system_count(void)
{
    int list[MAX_WINDOWS];
    switch (system_page) {
    case SYSTEM_PAGE_OVERVIEW: return SYSTEM_OVERVIEW_LINES;
    case SYSTEM_PAGE_WINDOWS:  return system_window_list(list);
    case SYSTEM_PAGE_EVENTS:   return event_count;
    case SYSTEM_PAGE_MONITOR:  return SYSTEM_MONITOR_STEPS;
    case SYSTEM_PAGE_DIAG:     return DIAG_CHECK_COUNT;
    case SYSTEM_PAGE_JOBS:     return job_state == JOB_EMPTY ? 0 : 3;
    default:                   return 0;
    }
}

static int system_list_top(const struct Window *w)
{
    int base = w->y + TITLEBAR_H + 5 + 28;
    if (system_page == SYSTEM_PAGE_EVENTS || system_page == SYSTEM_PAGE_DIAG) {
        return base + 22;
    }
    return base;
}

static int system_visible_rows(const struct Window *w)
{
    int bottom = w->y + w->h - 32;
    int top = system_list_top(w);
    int visible = (bottom - top) / 17;
    if (visible < 1) visible = 1;
    return visible;
}

static int system_first(struct Window *w)
{
    int n = system_count();
    int visible = system_visible_rows(w);
    if (system_row >= n) system_row = n ? n - 1 : 0;
    if (system_row < 0) system_row = 0;
    return system_row < visible ? 0 : system_row - visible + 1;
}

static void system_tab_rect(const struct Window *w, int index,
                            int *rx, int *ry, int *rw, int *rh)
{
    int x = w->x + 8;
    int y = w->y + TITLEBAR_H + 5;
    int width = w->w - 16;
    if (width < SYSTEM_PAGES * 12) width = SYSTEM_PAGES * 12;
    int bw = width / SYSTEM_PAGES;
    int tx = x + index * bw;
    int tw = (index == SYSTEM_PAGES - 1) ? (x + width - tx) : (bw - 2);
    if (tw < 10) tw = 10;
    *rx = tx;
    *ry = y;
    *rw = tw;
    *rh = 22;
}

static int system_diag_split(int width)
{
    if (width < 150) return width / 2 - 2;
    int lw = width * 30 / 100;
    if (lw < 66) lw = 66;
    if (lw > 108) lw = 108;
    if (lw > width - 64) lw = width - 64;
    return lw;
}

static void system_action(int close)
{
    if (system_page == SYSTEM_PAGE_JOBS && job_state == JOB_RUNNING) {
        job_cancel();
        return;
    }
    if (system_page == SYSTEM_PAGE_DIAG) {
        if (close) system_diag_export();
        else system_diag_rerun();
        return;
    }
    if (system_page != SYSTEM_PAGE_WINDOWS) {
        system_copy_report();
        return;
    }
    int list[MAX_WINDOWS], n = system_window_list(list);
    if (system_row >= 0 && system_row < n) {
        if (close) close_window(list[system_row]);
        else bring_to_front(list[system_row]);
    }
}

static void system_draw_button(int x, int y, int w, int h, const char *label,
                               int active, int hovered)
{
    if (!a11y_high_contrast) {
        ui_button(x, y, w, h, label, active, hovered);
        return;
    }
    u32 bg = active ? RGB(0, 0, 0) : RGB(255, 255, 255);
    u32 fg = active ? RGB(255, 255, 255) : RGB(0, 0, 0);
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, RGB(0, 0, 0));
    int tw = k_strlen(label) * FONT_W;
    int tx = x + (w - tw) / 2;
    if (tx < x + 2) tx = x + 2;
    wm_text_fit(tx, y + (h - FONT_H) / 2, w - 4, label, fg, bg);
}

static void system_draw_badge(int x, int y, const char *text, u32 bg, u32 fg)
{
    if (a11y_high_contrast) {
        ui_badge(x, y, text, RGB(0, 0, 0), RGB(255, 255, 255));
        return;
    }
    ui_badge(x, y, text, bg, fg);
}

static void system_draw_card(int x, int y, int w, int h)
{
    ui_card(x, y, w, h);
    if (a11y_high_contrast) {
        draw_rect(x, y, w, h, RGB(0, 0, 0));
    }
}

static void system_draw_progress(int x, int y, int w, int pct, u32 accent)
{
    if (w < 12) return;
    ui_progress(x, y, w, pct, a11y_high_contrast ? RGB(0, 0, 0) : accent);
    if (a11y_high_contrast) {
        draw_rect(x, y, w, 10, RGB(0, 0, 0));
    }
}

static void system_draw_monitor(int x, int body_top, int width, int bottom)
{
    int view_h = bottom - body_top;
    if (view_h < 16 || width < 48) return;

    const int h0 = 84, h1 = 78, h2 = 62, h3 = 50, gap = 6;
    const int total_h = h0 + gap + h1 + gap + h2 + gap + h3;
    int max_scroll = total_h - view_h;
    int show_sb = max_scroll > 0 && width > UI_SCROLL_W + 64;
    int cw = show_sb ? (width - UI_SCROLL_W - 4) : width;

    int max_row = max_scroll > 0 ? (max_scroll + 35) / 36 : 0;
    if (max_row >= SYSTEM_MONITOR_STEPS) max_row = SYSTEM_MONITOR_STEPS - 1;
    if (system_row > max_row) system_row = max_row;
    if (system_row < 0) system_row = 0;

    int scroll_px = max_scroll > 0 ? system_row * 36 : 0;
    if (scroll_px > max_scroll) scroll_px = max_scroll;
    if (scroll_px < 0) scroll_px = 0;

    u32 ink = a11y_ink(RGB(20, 42, 58));
    u32 muted = a11y_ink(RGB(82, 98, 112));
    u32 card_bg = RGB(255, 255, 255);
    u32 ok_col = RGB(24, 138, 84);
    u32 warn_col = RGB(192, 122, 20);
    u32 fail_col = RGB(188, 46, 50);
    u32 idle_col = RGB(106, 120, 134);
    u32 acc = accent_color();

    /* Restrict painting strictly to the Monitor viewport while respecting existing damage clip. */
    int old_cx = clip_x, old_cy = clip_y, old_cr = clip_right, old_cb = clip_bottom;
    if (x > clip_x) clip_x = x;
    if (body_top > clip_y) clip_y = body_top;
    if (x + cw < clip_right) clip_right = x + cw;
    if (bottom < clip_bottom) clip_bottom = bottom;

    int cy = body_top - scroll_px;
    char buf[128], tag[32];

    /* Card 0: Live FPS, frame-time metrics & frame_history sparkline bar graph */
    if (cy + h0 > body_top && cy < bottom) {
        u32 now = platform_ticks_ms();
        u32 fps = pacing_fps(now);
        u32 target = pacing_rate();
        if (!target) target = 60u;
        u32 budget = 1000u / target;
        if (!budget) budget = 1u;

        system_draw_card(x, cy, cw, h0);

        tag[0] = 0;
        append_u32(tag, (int)sizeof(tag), fps);
        if (cw >= 176) {
            append_str(tag, (int)sizeof(tag), "/");
            append_u32(tag, (int)sizeof(tag), target);
        }
        append_str(tag, (int)sizeof(tag), " FPS");
        int bw = k_strlen(tag) * FONT_W + 12;
        int bx = x + cw - 8 - bw;
        u32 fps_col = (fps * 4u >= target * 3u) ? ok_col : (fps > 0u ? acc : idle_col);
        if (bx > x + 4) system_draw_badge(bx, cy + 5, tag, fps_col, RGB(255, 255, 255));
        wm_text_fit(x + 8, cy + 8, bx - x - 12, "Performance", ink, card_bg);

        buf[0] = 0;
        append_str(buf, (int)sizeof(buf), "Frame ");
        append_u32(buf, (int)sizeof(buf), frame_time_ms);
        append_str(buf, (int)sizeof(buf), "ms  Over ");
        append_u32(buf, (int)sizeof(buf), slow_frames);
        append_str(buf, (int)sizeof(buf), "  #");
        append_u32(buf, (int)sizeof(buf), frame_count);
        wm_text_fit(x + 8, cy + 23, cw - 16, buf, muted, card_bg);

        int fps_pct = (int)(fps * 100u / target);
        if (fps_pct > 100) fps_pct = 100;
        system_draw_progress(x + 8, cy + 37, cw - 16, fps_pct, fps_col);

        /* Sparkline bar graph of consecutive frame_history deltas */
        int gx = x + 8, gy = cy + 51, gw = cw - 16, gh = 27;
        if (gw >= 24) {
            u32 spark_bg = a11y_high_contrast ? RGB(255, 255, 255) : RGB(244, 247, 250);
            u32 spark_bd = a11y_high_contrast ? RGB(0, 0, 0) : RGB(204, 214, 222);
            u32 ref_col = a11y_high_contrast ? RGB(0, 0, 0) : RGB(180, 194, 206);
            fill_rect(gx, gy, gw, gh, spark_bg);
            draw_rect(gx, gy, gw, gh, spark_bd);

            u32 scale_ms = budget * 4u;
            if (scale_ms < 32u) scale_ms = 32u;
            int inner_h = gh - 4;
            int budget_y = gy + gh - 2 - (int)(budget * (u32)inner_h / scale_ms);
            if (budget_y > gy + 1 && budget_y < gy + gh - 2) {
                for (int dx = 2; dx < gw - 3; dx += 4) {
                    fill_rect(gx + dx, budget_y, 2, 1, ref_col);
                }
            }

            int avail = frame_count > 1u ? (int)((frame_count < 128u ? frame_count : 128u) - 1u) : 0;
            int step = (gw - 4) >= 48 ? 4 : 3;
            int bars = (gw - 4) / step;
            if (bars > 64) bars = 64;
            if (bars > avail) bars = avail;
            if (bars > 0) {
                int start_x = gx + gw - 2 - bars * step;
                for (int b = 0; b < bars; b++) {
                    u32 idx = frame_count - (u32)(bars - b);
                    u32 dt = frame_history[idx & 127u] - frame_history[(idx - 1u) & 127u];
                    u32 clamped = dt > scale_ms ? scale_ms : dt;
                    int bh = (int)((clamped * (u32)inner_h + scale_ms / 2u) / scale_ms);
                    if (bh < 2) bh = 2;
                    if (bh > inner_h) bh = inner_h;
                    u32 bcol = a11y_high_contrast ? RGB(0, 0, 0)
                             : (dt <= budget + 4u ? ok_col
                             : (dt <= budget * 2u + 8u ? warn_col : fail_col));
                    fill_rect(start_x + b * step, gy + gh - 2 - bh, step - 1, bh, bcol);
                }
            } else {
                wm_text_fit(gx + 4, gy + 7, gw - 8, "Waiting for frame history...", muted, spark_bg);
            }
        }
    }
    cy += h0 + gap;

    /* Card 1: RAM usable MiB, AppFS count, VibeFS slot & byte progress bars */
    if (cy + h1 > body_top && cy < bottom) {
        u32 ram_mib = memory_bytes / 1048576u;
        u32 apps = appfs_count();
        u32 used_nodes = 0, used_bytes = 0;
        u32 max_nodes = (u32)(FS_MAX_NODES - 1);
        u32 max_kib = max_nodes * (FS_FILE_MAX / 1024u);
        int fs_ok = fs_is_dir(FS_ROOT);
        system_fs_usage(&used_nodes, &used_bytes);
        u32 used_kib = (used_bytes + 1023u) / 1024u;
        int slot_pct = fs_ok ? (int)(used_nodes * 100u / max_nodes) : 0;
        int byte_pct = (fs_ok && max_kib) ? (int)(used_kib * 100u / max_kib) : 0;
        if (used_bytes > 0u && byte_pct == 0) byte_pct = 1;
        if (byte_pct > 100) byte_pct = 100;

        system_draw_card(x, cy, cw, h1);

        str_copy(tag, "AppFS: ", (int)sizeof(tag));
        append_u32(tag, (int)sizeof(tag), apps);
        int bw = k_strlen(tag) * FONT_W + 12;
        int bx = x + cw - 8 - bw;
        if (bx > x + 4) system_draw_badge(bx, cy + 5, tag, apps ? ok_col : fail_col, RGB(255, 255, 255));

        str_copy(buf, "RAM: ", (int)sizeof(buf));
        append_u32(buf, (int)sizeof(buf), ram_mib);
        append_str(buf, (int)sizeof(buf), " MiB usable");
        wm_text_fit(x + 8, cy + 8, bx - x - 12, buf, ink, card_bg);

        if (fs_ok) {
            str_copy(buf, "VibeFS slots: ", (int)sizeof(buf));
            append_u32(buf, (int)sizeof(buf), used_nodes);
            append_str(buf, (int)sizeof(buf), "/");
            append_u32(buf, (int)sizeof(buf), max_nodes);
        } else {
            str_copy(buf, "VibeFS: unavailable", (int)sizeof(buf));
        }
        wm_text_fit(x + 8, cy + 25, cw - 16, buf, muted, card_bg);
        system_draw_progress(x + 8, cy + 38, cw - 16, slot_pct, slot_pct >= 85 ? fail_col : acc);

        str_copy(buf, "VibeFS data: ", (int)sizeof(buf));
        append_u32(buf, (int)sizeof(buf), used_kib);
        append_str(buf, (int)sizeof(buf), "/");
        append_u32(buf, (int)sizeof(buf), max_kib);
        append_str(buf, (int)sizeof(buf), " KiB");
        wm_text_fit(x + 8, cy + 51, cw - 16, buf, muted, card_bg);
        system_draw_progress(x + 8, cy + 64, cw - 16, byte_pct, byte_pct >= 85 ? fail_col : ok_col);
    }
    cy += h1 + gap;

    /* Card 2: Native ELF64 Process Slots (processes[0], processes[1]) */
    if (cy + h2 > body_top && cy < bottom) {
        int max_slots = native_ready ? (native_web_slot ? 2 : 1) : 0;
        int active_slots = (native_ready && processes[0].services ? 1 : 0) +
                           (native_ready && native_web_slot && processes[1].services ? 1 : 0);

        system_draw_card(x, cy, cw, h2);

        if (!native_ready) {
            str_copy(tag, "INACTIVE", (int)sizeof(tag));
        } else {
            tag[0] = 0;
            append_u32(tag, (int)sizeof(tag), (u32)active_slots);
            append_str(tag, (int)sizeof(tag), "/");
            append_u32(tag, (int)sizeof(tag), (u32)max_slots);
            append_str(tag, (int)sizeof(tag), " RUN");
        }
        int bw = k_strlen(tag) * FONT_W + 12;
        int bx = x + cw - 8 - bw;
        if (bx > x + 4) {
            u32 sc = !native_ready ? idle_col : (active_slots ? ok_col : acc);
            system_draw_badge(bx, cy + 5, tag, sc, RGB(255, 255, 255));
        }
        wm_text_fit(x + 8, cy + 8, bx - x - 12, "ELF64 Processes", ink, card_bg);

        for (int s = 0; s < 2; s++) {
            int ry = cy + 25 + s * 18;
            int enabled = native_ready && (s == 0 || native_web_slot);
            int running = enabled && processes[s].services != NULL;
            const char *st = !enabled ? "OFF"
                           : !running ? "IDLE"
                           : processes[s].sleeping ? "SLP" : "RUN";
            u32 scol = !enabled ? idle_col
                     : !running ? idle_col
                     : processes[s].sleeping ? warn_col : ok_col;
            int sbw = k_strlen(st) * FONT_W + 12;
            system_draw_badge(x + 8, ry, st, scol, RGB(255, 255, 255));

            str_copy(buf, s == 0 ? "#0 " : "#1 ", (int)sizeof(buf));
            if (running) {
                append_str(buf, (int)sizeof(buf), processes[s].name);
                append_str(buf, (int)sizeof(buf), " (");
                append_u32(buf, (int)sizeof(buf), processes[s].ticks);
                append_str(buf, (int)sizeof(buf), "t/");
                append_u32(buf, (int)sizeof(buf), processes[s].calls);
                append_str(buf, (int)sizeof(buf), "s)");
            } else if (enabled) {
                append_str(buf, (int)sizeof(buf), s == 0 ? "Terminal slot idle" : "Browser slot idle");
            } else {
                append_str(buf, (int)sizeof(buf), s == 0 ? "Needs x64 + 256 MiB" : "Second slot unavailable");
            }
            wm_text_fit(x + 12 + sbw, ry + 3, cw - sbw - 20, buf, running ? ink : muted, card_bg);
        }
    }
    cy += h2 + gap;

    /* Card 3: Audio & Network Status */
    if (cy + h3 > body_top && cy < bottom) {
        system_draw_card(x, cy, cw, h3);

        /* Audio row */
        if (!audio_available()) {
            str_copy(tag, "NO HW", (int)sizeof(tag));
        } else if (audio_muted()) {
            str_copy(tag, "MUTE", (int)sizeof(tag));
        } else {
            tag[0] = 0;
            append_u32(tag, (int)sizeof(tag), (u32)audio_volume());
            append_str(tag, (int)sizeof(tag), "%");
        }
        u32 acol = !audio_available() ? idle_col : (audio_muted() ? warn_col : ok_col);
        int abw = k_strlen(tag) * FONT_W + 12;
        system_draw_badge(x + 8, cy + 7, tag, acol, RGB(255, 255, 255));
        wm_text_fit(x + 12 + abw, cy + 10, cw - abw - 20, audio_output(), ink, card_bg);

        /* Network row */
        const char *ntag = net_ready() ? "ONLINE" : (net_acquiring_address() ? "DHCP" : "OFFLINE");
        u32 ncol = net_ready() ? ok_col : (net_acquiring_address() ? warn_col : idle_col);
        int nbw = k_strlen(ntag) * FONT_W + 12;
        system_draw_badge(x + 8, cy + 27, ntag, ncol, RGB(255, 255, 255));
        wm_text_fit(x + 12 + nbw, cy + 30, cw - nbw - 20, net_status(), ink, card_bg);
    }

    clip_x = old_cx; clip_y = old_cy; clip_right = old_cr; clip_bottom = old_cb;

    if (show_sb) {
        ui_scrollbar(x + cw + 4, body_top, view_h, total_h, view_h, scroll_px);
    }
}

static void draw_system_content(struct Window *w)
{
    int x = w->x + 8, y = w->y + TITLEBAR_H + 5, width = w->w - 16;
    int bottom = w->y + w->h - 32;
    u32 page_bg = a11y_bg(RGB(243, 246, 247));
    u32 ink = a11y_ink(RGB(20, 42, 58));
    u32 muted = a11y_ink(RGB(82, 98, 112));

    if (a11y_high_contrast) {
        fill_rect(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2, page_bg);
    }

    int bw = width / SYSTEM_PAGES;
    const char *pages[SYSTEM_PAGES];
    if (bw >= 70) {
        pages[0] = "Overview"; pages[1] = "Windows"; pages[2] = "Events";
        pages[3] = "Monitor";  pages[4] = "Diag";    pages[5] = "Jobs";
    } else if (bw >= 62) {
        pages[0] = "Info";     pages[1] = "Apps";    pages[2] = "Events";
        pages[3] = "Monitor";  pages[4] = "Diag";    pages[5] = "Jobs";
    } else if (bw >= 54) {
        pages[0] = "Info";     pages[1] = "Apps";    pages[2] = "Events";
        pages[3] = "Mon";      pages[4] = "Diag";    pages[5] = "Jobs";
    } else if (bw >= 38) {
        pages[0] = "Info";     pages[1] = "Win";     pages[2] = "Evts";
        pages[3] = "Mon";      pages[4] = "Diag";    pages[5] = "Jobs";
    } else {
        pages[0] = "Inf";      pages[1] = "Win";     pages[2] = "Evt";
        pages[3] = "Mon";      pages[4] = "Dig";     pages[5] = "Job";
    }

    for (int i = 0; i < SYSTEM_PAGES; i++) {
        int rx, ry, rw, rh;
        system_tab_rect(w, i, &rx, &ry, &rw, &rh);
        int hot = point_in_rect(ui_hover_x, ui_hover_y, rx, ry, rw, rh);
        system_draw_button(rx, ry, rw, rh, pages[i], system_page == i, hot);
    }

    if (system_page == SYSTEM_PAGE_MONITOR) {
        system_draw_monitor(x, y + 28, width, bottom);
    } else {
        if (system_page == SYSTEM_PAGE_EVENTS) {
            char badge[24];
            str_copy(badge, "Alerts: ", (int)sizeof(badge));
            append_u32(badge, (int)sizeof(badge), notify_count > 0 ? (u32)notify_count : 0u);
            int badge_w = k_strlen(badge) * FONT_W + 12;
            int badge_x = x + width - badge_w;
            u32 bcol = notify_count > 0 ? accent_color() : RGB(112, 126, 138);
            if (badge_x > x + 4) {
                system_draw_badge(badge_x, y + 29, badge, bcol, RGB(255, 255, 255));
            }
            wm_text_fit(x + 2, y + 32, badge_x - x - 6, "Recent activity", ink, page_bg);
            ui_hline(x, y + 48, width, a11y_high_contrast ? RGB(0, 0, 0) : RGB(205, 215, 222));
        } else if (system_page == SYSTEM_PAGE_DIAG) {
            system_ensure_diag();
            int passed = diag_pass_count();
            char badge[24];
            badge[0] = 0;
            append_u32(badge, (int)sizeof(badge), (u32)passed);
            append_str(badge, (int)sizeof(badge), "/");
            append_u32(badge, (int)sizeof(badge), (u32)DIAG_CHECK_COUNT);
            append_str(badge, (int)sizeof(badge), " PASS");
            int badge_w = k_strlen(badge) * FONT_W + 12;
            u32 bcol = (passed == DIAG_CHECK_COUNT) ? RGB(24, 138, 84) : RGB(188, 46, 50);
            system_draw_badge(x, y + 29, badge, bcol, RGB(255, 255, 255));

            const char *note = system_diag_status == 1 ? "Saved /home/user/diag.txt"
                             : system_diag_status == 2 ? "Export failed"
                             : system_diag_status == 3 ? "Diagnostics refreshed"
                             : "Hardware & OS health";
            u32 nfg = a11y_high_contrast ? RGB(0, 0, 0)
                    : system_diag_status == 1 ? RGB(20, 120, 68)
                    : system_diag_status == 2 ? RGB(176, 36, 40) : muted;
            wm_text_fit(x + badge_w + 6, y + 32, width - badge_w - 6, note, nfg, page_bg);
            ui_hline(x, y + 48, width, a11y_high_contrast ? RGB(0, 0, 0) : RGB(205, 215, 222));
        }

        int n = system_count();
        int visible = system_visible_rows(w);
        int first = system_first(w);
        int list_top = system_list_top(w);
        int show_sb = n > visible && width > UI_SCROLL_W + 48;
        int row_w = show_sb ? (width - UI_SCROLL_W - 4) : width;

        for (int i = first, py = list_top; i < n && py + 16 <= bottom; i++, py += 17) {
            int selected = (i == system_row);
            u32 bg = selected
                   ? (a11y_high_contrast ? RGB(0, 0, 0) : RGB(218, 232, 242))
                   : page_bg;
            u32 fg = selected
                   ? (a11y_high_contrast ? RGB(255, 255, 255) : RGB(20, 42, 58))
                   : ink;
            fill_rect(x, py, row_w, 16, bg);

            if (system_page == SYSTEM_PAGE_DIAG) {
                char line[160];
                int passed = 0;
                diag_format_row(i, line, (int)sizeof(line), &passed);
                u32 strip = a11y_high_contrast
                          ? (selected ? RGB(255, 255, 255) : RGB(0, 0, 0))
                          : (passed ? RGB(24, 146, 86) : RGB(194, 46, 50));
                fill_rect(x, py, 3, 16, strip);
                if (row_w > 6 * FONT_W + 16 && k_strlen(line) >= 6 && line[0] == '[' && line[5] == ']') {
                    char prefix[7];
                    for (int k = 0; k < 6; k++) prefix[k] = line[k];
                    prefix[6] = 0;
                    u32 pfg = a11y_high_contrast ? fg
                            : (passed ? RGB(18, 120, 68) : RGB(178, 36, 40));
                    draw_text(x + 5, py + 2, prefix, pfg, bg);
                    wm_text_fit(x + 5 + 6 * FONT_W, py + 2, row_w - (7 + 6 * FONT_W), line + 6, fg, bg);
                } else {
                    wm_text_fit(x + 5, py + 2, row_w - 8, line, fg, bg);
                }
            } else {
                char line[160];
                system_line(system_page, i, line, (int)sizeof(line));
                wm_text_fit(x + 4, py + 2, row_w - 8, line, fg, bg);
            }
        }

        if (show_sb && bottom > list_top + 16) {
            ui_scrollbar(x + row_w + 4, list_top, bottom - list_top, n, visible, first);
        }

        if (!n) {
            const char *empty_msg = system_page == SYSTEM_PAGE_JOBS
                                  ? "Select a file in Files and press Ctrl+I."
                                  : "No events this session";
            wm_text_fit(x + 4, list_top + 4, width - 8, empty_msg, ink, page_bg);
        }
    }

    int fy = bottom + 3, fh = 23;
    if (system_page == SYSTEM_PAGE_WINDOWS) {
        int lw = width / 2 - 3;
        int rx = x + width / 2;
        int rw = width - width / 2;
        system_draw_button(x, fy, lw, fh, "Switch", 0,
                           point_in_rect(ui_hover_x, ui_hover_y, x, fy, lw, fh));
        system_draw_button(rx, fy, rw, fh, rw >= 104 ? "Close window" : "Close", 0,
                           point_in_rect(ui_hover_x, ui_hover_y, rx, fy, rw, fh));
    } else if (system_page == SYSTEM_PAGE_DIAG) {
        int lw = system_diag_split(width);
        int rx = x + lw + 4;
        int rw = width - lw - 4;
        const char *exp_label = rw >= 216 ? "Export /home/user/diag.txt"
                              : rw >= 132 ? "Export diag.txt"
                              : "Export";
        system_draw_button(x, fy, lw, fh, "Run All", 0,
                           point_in_rect(ui_hover_x, ui_hover_y, x, fy, lw, fh));
        system_draw_button(rx, fy, rw, fh, exp_label, 0,
                           point_in_rect(ui_hover_x, ui_hover_y, rx, fy, rw, fh));
    } else {
        const char *label = (system_page == SYSTEM_PAGE_JOBS && job_state == JOB_RUNNING)
                          ? "Cancel job" : "Copy system report";
        system_draw_button(x, fy, width, fh, label, 0,
                           point_in_rect(ui_hover_x, ui_hover_y, x, fy, width, fh));
    }
}

static void system_scroll(int delta)
{
    int n = system_count();
    system_row += delta;
    if (system_row >= n) system_row = n - 1;
    if (system_row < 0) system_row = 0;
}

static int system_key(int key)
{
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        system_page = (system_page + (key == KEY_LEFT ? SYSTEM_PAGES - 1 : 1)) % SYSTEM_PAGES;
        system_row = 0;
        if (system_page == SYSTEM_PAGE_DIAG) system_ensure_diag();
    } else if (key == KEY_TAB) {
        system_page = (system_page + (keyboard_shift ? SYSTEM_PAGES - 1 : 1)) % SYSTEM_PAGES;
        system_row = 0;
        if (system_page == SYSTEM_PAGE_DIAG) system_ensure_diag();
    } else if (key == KEY_UP || key == KEY_DOWN) {
        system_scroll(key == KEY_UP ? -1 : 1);
    } else if (key == KEY_PGUP || key == KEY_PGDOWN) {
        system_scroll(key == KEY_PGUP ? -4 : 4);
    } else if (key == KEY_HOME || key == KEY_END) {
        int n = system_count();
        system_row = (key == KEY_HOME || n <= 0) ? 0 : n - 1;
    } else if (key == 3) {
        system_copy_report();
    } else if (system_page == SYSTEM_PAGE_DIAG && (key == 'r' || key == 'R')) {
        system_diag_rerun();
    } else if (system_page == SYSTEM_PAGE_DIAG && (key == 'e' || key == 'E')) {
        system_diag_export();
    } else if (key == KEY_ENTER ||
               (key == KEY_DELETE &&
                (system_page == SYSTEM_PAGE_WINDOWS || system_page == SYSTEM_PAGE_JOBS))) {
        system_action(key == KEY_DELETE);
    } else {
        return 0;
    }
    return 1;
}

static int system_click(struct Window *w, int mx, int my)
{
    int x = w->x + 8, y = w->y + TITLEBAR_H + 5, width = w->w - 16;
    if (mx < x || mx >= x + width) return 0;

    if (my >= y && my < y + 22) {
        for (int i = 0; i < SYSTEM_PAGES; i++) {
            int rx, ry, rw, rh;
            system_tab_rect(w, i, &rx, &ry, &rw, &rh);
            if (mx >= rx && mx < rx + rw) {
                system_page = i;
                system_row = 0;
                if (system_page == SYSTEM_PAGE_DIAG) system_ensure_diag();
                return 1;
            }
        }
        return 1;
    }

    if (my >= w->y + w->h - 29 && my < w->y + w->h - 6) {
        if (system_page == SYSTEM_PAGE_DIAG) {
            int lw = system_diag_split(width);
            if (mx < x + lw) system_diag_rerun();
            else if (mx >= x + lw + 4) system_diag_export();
        } else {
            system_action(mx - x >= width / 2);
        }
        return 1;
    }

    int list_top = system_list_top(w);
    int bottom = w->y + w->h - 32;
    if (my >= list_top && my < bottom) {
        if (system_page == SYSTEM_PAGE_MONITOR) {
            if (mx >= x + width - UI_SCROLL_W) {
                system_scroll(my < list_top + (bottom - list_top) / 2 ? -1 : 1);
            }
        } else {
            int row = system_first(w) + (my - list_top) / 17;
            if (row >= 0 && row < system_count()) system_row = row;
        }
        return 1;
    }
    return 1;
}
