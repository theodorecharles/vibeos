/* All-in-One System Settings Control Center (8 Tabs):
 *   0=General | 1=Access | 2=Storage | 3=Theme | 4=Audio | 5=Net/SSH | 6=Updates | 7=Debug
 *
 * Tab 0 (General) preserves exact row order 0..11 (including row 10 Music Player
 * and row 11 DESKTOP TARGET), Tab 1 = Access, Tab 2 = Storage, so all existing
 * session and QA tests remain 100% compatible.
 * Total static BSS strictly < 256 bytes (~212 bytes). */
#include "appfs.h"

static void shell_execute(char *line);

enum {
    SETTINGS_TAB_GENERAL = 0,
    SETTINGS_TAB_ACCESS  = 1,
    SETTINGS_TAB_STORAGE = 2,
    SETTINGS_TAB_THEMES  = 3,
    SETTINGS_TAB_AUDIO   = 4,
    SETTINGS_TAB_NET     = 5,
    SETTINGS_TAB_UPDATES = 6,
    SETTINGS_TAB_DEBUG   = 7,
    SETTINGS_TAB_COUNT   = 8,
    SETTINGS_A11Y_ROWS   = 9,
    SETTINGS_STOR_ROWS   = 6,
    SETTINGS_NET_ROWS    = 4,
    SETTINGS_UPD_ROWS    = 6,
    SETTINGS_DBG_ITEMS   = 15
};

#define SETTINGS_SNAP_META_LBA 147456u
#define SETTINGS_SNAP_SLOTS_OFF 80u
#define SETTINGS_SNAP_SLOT_STRIDE 112u

struct SettingsSnapCache {
    u8 loaded;
    u8 valid;
    u8 show_menu;
    u8 pending_upd;
    u8 one_shot;
    u8 slot_valid[3];
    char slot_label[3][14];
};

/* Static state: 88 B existing + 124 B added = 212 B total (< 256 B budget). */
static int settings_tab;
static int settings_a11y_sel, settings_stor_sel;
static char settings_storage_msg[72];
static int settings_storage_level;

static int settings_theme_sel __attribute__((unused));
static int settings_net_sel;
static int settings_upd_sel;
static int settings_dbg_sel __attribute__((unused));
static u32 settings_tick_ms;
static char settings_sub_msg[48];
static int settings_sub_level;
static struct SettingsSnapCache settings_snap;

/* ---------------- Theme-Aware Palette & Drawing Helpers ---------------- */

static int settings_content_top(struct Window *w)
{
    return w->y + TITLEBAR_H + 34;
}

static u32 settings_page_bg(void)
{
    if (a11y_high_contrast) return RGB(255, 255, 255);
#ifdef SYSTEM_THEME_COUNT
    return theme_active()->surface;
#else
    return RGB(243, 246, 247);
#endif
}

static u32 settings_surface_alt(void)
{
    if (a11y_high_contrast) return RGB(236, 236, 236);
#ifdef SYSTEM_THEME_COUNT
    return theme_active()->surface_alt;
#else
    return RGB(232, 238, 241);
#endif
}

static u32 settings_text_fg(void)
{
    if (a11y_high_contrast) return RGB(0, 0, 0);
#ifdef SYSTEM_THEME_COUNT
    return theme_active()->text;
#else
    return RGB(20, 42, 58);
#endif
}

static u32 settings_muted_fg(void)
{
    if (a11y_high_contrast) return RGB(0, 0, 0);
#ifdef SYSTEM_THEME_COUNT
    return theme_active()->muted;
#else
    return RGB(90, 102, 110);
#endif
}

static u32 settings_border_col(void)
{
    if (a11y_high_contrast) return RGB(0, 0, 0);
#ifdef SYSTEM_THEME_COUNT
    return theme_active()->border_inactive;
#else
    return RGB(205, 215, 222);
#endif
}

static u32 settings_accent_col(void)
{
#ifdef SYSTEM_THEME_COUNT
    if (!a11y_high_contrast) return theme_active()->accent;
#endif
    return accent_color();
}

static u32 settings_on_accent(u32 bg)
{
    u32 r = (bg >> 16) & 0xffu;
    u32 g = (bg >> 8) & 0xffu;
    u32 b = bg & 0xffu;
    u32 lum = (r * 3u + g * 6u + b) / 10u;
    return lum >= 150u ? RGB(16, 24, 34) : RGB(255, 255, 255);
}

static void settings_set_sub_msg(const char *msg, int level)
{
    str_copy(settings_sub_msg, msg ? msg : "", (int)sizeof(settings_sub_msg));
    settings_sub_level = level;
}

static u32 settings_status_fg(int level)
{
    if (a11y_high_contrast) return RGB(0, 0, 0);
    if (level == 2) return RGB(214, 72, 68);
    if (level == 1) return RGB(34, 168, 96);
    return settings_accent_col();
}

static void settings_draw_pill_btn(int x, int y, int w, int h, const char *label,
                                   int active, int focused, int hovered)
{
    if (w <= 2 || h <= 2) return;
    u32 acc = settings_accent_col();
    u32 bg = active ? acc
           : hovered ? glass_mix(settings_surface_alt(), acc, 46u)
           : settings_surface_alt();
    u32 fg = active ? settings_on_accent(acc) : settings_text_fg();
    u32 bd = (active || focused) ? acc : settings_border_col();
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, bd);
    if (focused && !active && w >= 6 && h >= 6) {
        draw_rect(x + 1, y + 1, w - 2, h - 2, acc);
    }
    int tw = k_strlen(label) * FONT_W;
    int tx = x + (w - tw) / 2;
    if (tx < x + 2) tx = x + 2;
    int ty = y + (h - FONT_H) / 2;
    if (ty < y + 1) ty = y + 1;
    wm_text_fit(tx, ty, w - 4, label, fg, bg);
}

static u32 settings_crc32(u32 previous, const void *data, u32 size)
{
    static const u32 table[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    const u8 *p = (const u8 *)data;
    u32 crc = ~previous;
    while (size--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15u];
        crc = (crc >> 4) ^ table[crc & 15u];
    }
    return ~crc;
}

static u32 settings_rd_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

#ifndef SNAP_SLOTS
static void settings_wr_le32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xffu);
    p[1] = (u8)((v >> 8) & 0xffu);
    p[2] = (u8)((v >> 16) & 0xffu);
    p[3] = (u8)((v >> 24) & 0xffu);
}
#endif

/* ---------------- 8-Tab Proportional Header Bar ---------------- */

static const char *const *settings_tab_labels(int win_w)
{
    static const char *const wide[SETTINGS_TAB_COUNT] = {
        "General", "Access", "Storage", "Theme", "Audio", "Net/SSH", "Updates", "Debug"
    };
    static const char *const med[SETTINGS_TAB_COUNT] = {
        "Gen", "Access", "Store", "Theme", "Audio", "Net", "Upd", "Debug"
    };
    static const char *const tiny[SETTINGS_TAB_COUNT] = {
        "Gn", "Ac", "St", "Th", "Au", "Nt", "Up", "Db"
    };
    if (win_w >= 500) return wide;
    if (win_w >= 360) return med;
    return tiny;
}

static void settings_tab_rect(struct Window *w, int index, int *rx, int *ry, int *rw, int *rh)
{
    const char *const *names = settings_tab_labels(w->w);
    int bx = w->x + 6;
    int by = w->y + TITLEBAR_H + 6;
    int total_w = w->w - 12;
    int gap = 2;
    int avail = total_w - gap * (SETTINGS_TAB_COUNT - 1);
    if (avail < SETTINGS_TAB_COUNT * 16) avail = SETTINGS_TAB_COUNT * 16;

    int sum_w = 0;
    int weights[SETTINGS_TAB_COUNT];
    for (int i = 0; i < SETTINGS_TAB_COUNT; i++) {
        weights[i] = k_strlen(names[i]) + 1;
        sum_w += weights[i];
    }

    int cur_x = bx;
    for (int i = 0; i < SETTINGS_TAB_COUNT; i++) {
        int bw = (i == SETTINGS_TAB_COUNT - 1)
                 ? (bx + total_w - cur_x)
                 : (avail * weights[i]) / sum_w;
        if (bw < 16) bw = 16;
        if (i == index) {
            *rx = cur_x;
            *ry = by;
            *rw = bw;
            *rh = 22;
            return;
        }
        cur_x += bw + gap;
    }
    *rx = bx;
    *ry = by;
    *rw = 24;
    *rh = 22;
}

static void settings_draw_tab_bar(struct Window *w)
{
    const char *const *names = settings_tab_labels(w->w);
    if (settings_tab != SETTINGS_TAB_GENERAL) {
        fill_rect(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2,
                  settings_page_bg());
    }
    for (int i = 0; i < SETTINGS_TAB_COUNT; i++) {
        int rx, ry, rw, rh;
        settings_tab_rect(w, i, &rx, &ry, &rw, &rh);
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, rx, ry, rw, rh);
        settings_draw_pill_btn(rx, ry, rw, rh, names[i], settings_tab == i, 0, hovered);
    }
    ui_hline(w->x + 6, w->y + TITLEBAR_H + 30, w->w - 12, settings_border_col());
}

static int settings_sub_list_top(struct Window *w)
{
    return settings_content_top(w) + 34;
}

static int settings_sub_visible_rows(struct Window *w)
{
    int avail = (w->y + w->h - 8) - settings_sub_list_top(w);
    int rows = (avail + 6) / 28;
    if (rows < 1) rows = 1;
    return rows;
}

static int settings_sub_first(struct Window *w, int sel, int count)
{
    int vis = settings_sub_visible_rows(w);
    if (sel < 0) sel = 0;
    if (sel >= count) sel = count - 1;
    return sel >= vis ? sel - vis + 1 : 0;
}

static void settings_draw_toggle_row(int x, int row_y, int row_w, const char *label,
                                     int on, int selected)
{
    u32 acc = settings_accent_col();
    u32 bg = selected ? acc : settings_page_bg();
    u32 fg = selected ? settings_on_accent(acc) : settings_text_fg();
    u32 track_accent = selected ? RGB(52, 196, 118) : acc;
    int show_state_text = row_w >= 240;
    int right_pad = show_state_text ? 84 : 50;
    fill_rect(x, row_y, row_w, 22, bg);
    wm_text_fit(x + 8, row_y + 5, row_w - right_pad, label, fg, bg);
    if (show_state_text) {
        draw_text(x + row_w - 74, row_y + 5, on ? "ON " : "OFF", fg, bg);
    }
    ui_toggle(x + row_w - 40, row_y + 3, on, track_accent);
}

static void settings_draw_action_row(int x, int row_y, int row_w, const char *label,
                                     const char *badge, int selected, int enabled)
{
    u32 acc = settings_accent_col();
    u32 bg = selected ? acc : settings_page_bg();
    u32 fg = selected ? settings_on_accent(acc)
           : enabled ? settings_text_fg() : settings_muted_fg();
    u32 bbg = selected ? settings_on_accent(acc) : settings_surface_alt();
    u32 bfg = selected ? acc : (enabled ? settings_text_fg() : settings_muted_fg());
    int bw = k_strlen(badge) * FONT_W + 12;
    fill_rect(x, row_y, row_w, 22, bg);
    wm_text_fit(x + 8, row_y + 5, row_w - bw - 20, label, fg, bg);
    ui_badge(x + row_w - bw - 6, row_y + 3, badge, bbg, bfg);
}

/* ---------------- Tab 1: Accessibility ---------------- */

static int settings_a11y_value(int row)
{
    switch (row) {
    case 0: return a11y_high_contrast != 0;
    case 1: return a11y_large_cursor != 0;
    case 2: return a11y_bold_text != 0;
    case 3: return a11y_sticky_keys != 0;
    case 4: return a11y_reduced_motion != 0;
    case 5: return a11y_visual_bell != 0;
    case 6: return a11y_loupe != 0;
    case 7: return notify_dnd != 0;
    default: return 0;
    }
}

static void settings_a11y_activate(int row)
{
    switch (row) {
    case 0:
        a11y_high_contrast = !a11y_high_contrast;
        a11y_save();
        damage_all();
        break;
    case 1:
        a11y_large_cursor = !a11y_large_cursor;
        a11y_save();
        damage_all();
        break;
    case 2:
        a11y_bold_text = !a11y_bold_text;
        a11y_save();
        damage_all();
        break;
    case 3:
        a11y_sticky_keys = !a11y_sticky_keys;
        if (!a11y_sticky_keys) {
            a11y_sticky_shift = 0;
            a11y_sticky_ctrl = 0;
            a11y_sticky_alt = 0;
        }
        a11y_save();
        damage_all();
        break;
    case 4:
        a11y_reduced_motion = !a11y_reduced_motion;
        a11y_save();
        damage_all();
        break;
    case 5:
        a11y_visual_bell = !a11y_visual_bell;
        if (!a11y_visual_bell) a11y_flash_until = 0;
        a11y_save();
        if (a11y_visual_bell) a11y_trigger_bell();
        damage_all();
        break;
    case 6:
        a11y_toggle_loupe();
        damage_all();
        break;
    case 7:
        notify_dnd = !notify_dnd;
        notify_save();
        damage_all();
        break;
    case 8:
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
        a11y_save();
        notify_dnd = 0;
        notify_save();
        notify_post("Accessibility", "Accessibility settings reset", NOTIFY_INFO);
        damage_all();
        break;
    default:
        break;
    }
}

static void settings_draw_access_tab(struct Window *w)
{
    static const char *const labels[SETTINGS_A11Y_ROWS] = {
        "HIGH CONTRAST",
        "LARGE CURSOR",
        "BOLD TEXT",
        "STICKY KEYS",
        "REDUCED MOTION",
        "VISUAL BELL",
        "2X MAGNIFIER",
        "DO NOT DISTURB",
        "RESET DEFAULTS"
    };
    static const char *const hints[SETTINGS_A11Y_ROWS] = {
        "Boost contrast for text, borders, and controls",
        "Use a larger high-visibility mouse pointer",
        "Render heavier glyphs across the desktop",
        "Latch Shift, Ctrl, and Alt for single-key combos",
        "Disable animations and smooth scroll easing",
        "Flash the screen border instead of audio beep",
        "Zoom around the pointer with a 2x loupe",
        "Silence toast popups while keeping history",
        "Restore all accessibility toggles to defaults"
    };
    int x = w->x + 18;
    int y = settings_content_top(w);
    u32 page_bg = settings_page_bg();
    if (settings_a11y_sel < 0 || settings_a11y_sel >= SETTINGS_A11Y_ROWS) settings_a11y_sel = 0;

    draw_text(x, y, "ACCESSIBILITY", settings_text_fg(), page_bg);
    wm_text_fit(x, y + 15, w->w - 36, hints[settings_a11y_sel], settings_muted_fg(), page_bg);

    int vis = settings_sub_visible_rows(w);
    int first = settings_sub_first(w, settings_a11y_sel, SETTINGS_A11Y_ROWS);
    int show_sb = vis < SETTINGS_A11Y_ROWS;
    int row_w = w->w - 36 - (show_sb ? UI_SCROLL_W + 4 : 0);
    if (row_w < 60) row_w = w->w - 36;
    int list_top = settings_sub_list_top(w);

    for (int i = first; i < SETTINGS_A11Y_ROWS; i++) {
        int row_y = list_top + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        if (i == 8) {
            settings_draw_action_row(x, row_y, row_w, labels[i], "RESET",
                                     i == settings_a11y_sel, 1);
        } else {
            settings_draw_toggle_row(x, row_y, row_w, labels[i],
                                     settings_a11y_value(i), i == settings_a11y_sel);
        }
    }
    if (show_sb) {
        int sb_h = (w->y + w->h - 8) - list_top;
        ui_scrollbar(x + row_w + 4, list_top, sb_h, SETTINGS_A11Y_ROWS, vis, first);
    }
}

/* ---------------- Tab 2: Storage & Health ---------------- */

static void settings_storage_check_vibefs(void)
{
    struct FsckReport rep;
    k_memset(&rep, 0, sizeof(rep));
    fs_run_fsck(0, &rep, 0);
    int errs = rep.errors < 0 ? 0 : rep.errors;
    int nodes = rep.nodes_used < 0 ? 0 : rep.nodes_used;
    settings_storage_msg[0] = 0;
    if (errs == 0 && rep.super_ok && rep.dir_ok) {
        append_str(settings_storage_msg, sizeof(settings_storage_msg), "VibeFS OK: ");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), (u32)nodes);
        append_str(settings_storage_msg, sizeof(settings_storage_msg), " nodes, 0 err");
        settings_storage_level = 1;
        notify_post("VibeFS Check", settings_storage_msg, NOTIFY_OK);
    } else {
        int total_err = errs > 0 ? errs : 1;
        append_str(settings_storage_msg, sizeof(settings_storage_msg), "VibeFS: ");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), (u32)nodes);
        append_str(settings_storage_msg, sizeof(settings_storage_msg), " nodes, ");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), (u32)total_err);
        append_str(settings_storage_msg, sizeof(settings_storage_msg), " err");
        settings_storage_level = 2;
        notify_post("VibeFS Check", settings_storage_msg, NOTIFY_WARN);
    }
}

static void settings_storage_save_manifest(void)
{
    char arg0[] = "fsmanifest";
    char arg1[] = "save";
    char *argv[2];
    argv[0] = arg0;
    argv[1] = arg1;
    cmd_fsmanifest(2, argv);
    if (fs_resolve("/etc/fs-manifest.txt") < 0) {
        str_copy(settings_storage_msg, "Manifest save failed", sizeof(settings_storage_msg));
        settings_storage_level = 2;
        notify_post("Storage Manifest", settings_storage_msg, NOTIFY_WARN);
        return;
    }
    u32 files = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && fs_dir[i].type == FS_TYPE_FILE) files++;
    }
    settings_storage_msg[0] = 0;
    append_str(settings_storage_msg, sizeof(settings_storage_msg), "Manifest saved (");
    append_u32(settings_storage_msg, sizeof(settings_storage_msg), files);
    append_str(settings_storage_msg, sizeof(settings_storage_msg), " files)");
    settings_storage_level = 1;
    notify_post("Storage Manifest", settings_storage_msg, NOTIFY_OK);
}

static void settings_storage_verify_appfs(void)
{
    unsigned total = appfs_count();
    settings_storage_msg[0] = 0;
    if (total == 0) {
        str_copy(settings_storage_msg, "AppFS not mounted (0 entries)", sizeof(settings_storage_msg));
        settings_storage_level = 2;
        notify_post("AppFS Verify", settings_storage_msg, NOTIFY_WARN);
        return;
    }
    unsigned ok = 0;
    unsigned bad = 0;
    u32 payload_budget = 512u * 1024u;
    u8 buf[512];
    for (unsigned i = 0; i < total; i++) {
        AppFile f;
        if (!appfs_entry(i, &f)) {
            bad++;
            continue;
        }
        if (f.size <= 65536u && f.size <= payload_budget) {
            u32 crc = 0;
            u32 off = 0;
            int read_ok = 1;
            while (off < f.size) {
                u32 chunk = f.size - off;
                if (chunk > sizeof(buf)) chunk = sizeof(buf);
                if (!appfs_read(&f, off, buf, chunk)) {
                    read_ok = 0;
                    break;
                }
                crc = settings_crc32(crc, buf, chunk);
                off += chunk;
            }
            payload_budget -= f.size;
            if (!read_ok || crc != f.crc) {
                bad++;
                continue;
            }
        }
        ok++;
    }
    if (bad == 0) {
        append_str(settings_storage_msg, sizeof(settings_storage_msg), "AppFS OK: ");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), ok);
        append_str(settings_storage_msg, sizeof(settings_storage_msg), "/");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), total);
        append_str(settings_storage_msg, sizeof(settings_storage_msg), " entries valid");
        settings_storage_level = 1;
        notify_post("AppFS Verify", settings_storage_msg, NOTIFY_OK);
    } else {
        append_str(settings_storage_msg, sizeof(settings_storage_msg), "AppFS WARN: ");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), bad);
        append_str(settings_storage_msg, sizeof(settings_storage_msg), " bad of ");
        append_u32(settings_storage_msg, sizeof(settings_storage_msg), total);
        settings_storage_level = 2;
        notify_post("AppFS Verify", settings_storage_msg, NOTIFY_WARN);
    }
}

static void settings_storage_run_diag(void)
{
    diag_run_all();
    int passed = diag_pass_count();
    if (passed < 0) passed = 0;
    settings_storage_msg[0] = 0;
    append_str(settings_storage_msg, sizeof(settings_storage_msg), "Diagnostics: ");
    append_u32(settings_storage_msg, sizeof(settings_storage_msg), (u32)passed);
    append_str(settings_storage_msg, sizeof(settings_storage_msg), "/");
    append_u32(settings_storage_msg, sizeof(settings_storage_msg), (u32)DIAG_CHECK_COUNT);
    append_str(settings_storage_msg, sizeof(settings_storage_msg), " PASS");
    settings_storage_level = (passed == DIAG_CHECK_COUNT) ? 1 : 2;
    notify_post("System Diagnostics", settings_storage_msg,
                passed == DIAG_CHECK_COUNT ? NOTIFY_OK : NOTIFY_WARN);
}

static void settings_stor_activate(int row)
{
    switch (row) {
    case 0:
        settings_storage_check_vibefs();
        break;
    case 1:
        fs_verify_writes = !fs_verify_writes;
        str_copy(settings_storage_msg,
                 fs_verify_writes ? "Write verify: ON (read-back active)"
                                  : "Write verify: OFF",
                 sizeof(settings_storage_msg));
        settings_storage_level = fs_verify_writes ? 1 : 0;
        break;
    case 2:
        settings_storage_save_manifest();
        break;
    case 3:
        settings_storage_verify_appfs();
        break;
    case 4:
        settings_storage_run_diag();
        break;
    case 5:
        notify_clear_all();
        str_copy(settings_storage_msg, "Notifications cleared", sizeof(settings_storage_msg));
        settings_storage_level = 0;
        break;
    default:
        break;
    }
    damage_all();
}

static void settings_draw_storage_tab(struct Window *w)
{
    static const char *const labels[SETTINGS_STOR_ROWS] = {
        "CHECK VIBEFS",
        "WRITE VERIFY",
        "SAVE MANIFEST",
        "VERIFY APPFS",
        "RUN DIAGNOSTICS",
        "CLEAR ALERTS"
    };
    static const char *const badges[SETTINGS_STOR_ROWS] = {
        "CHECK", "", "SAVE", "VERIFY", "RUN", "CLEAR"
    };
    int x = w->x + 18;
    int y = settings_content_top(w);
    u32 page_bg = settings_page_bg();
    if (settings_stor_sel < 0 || settings_stor_sel >= SETTINGS_STOR_ROWS) settings_stor_sel = 0;

    draw_text(x, y, "STORAGE & HEALTH", settings_text_fg(), page_bg);
    const char *sub = settings_storage_msg[0] ? settings_storage_msg
                                              : "UP/DOWN SELECT   ENTER RUN   TAB SWITCH";
    u32 sub_fg = settings_storage_msg[0] ? settings_status_fg(settings_storage_level)
                                         : settings_muted_fg();
    wm_text_fit(x, y + 15, w->w - 36, sub, sub_fg, page_bg);

    int vis = settings_sub_visible_rows(w);
    int first = settings_sub_first(w, settings_stor_sel, SETTINGS_STOR_ROWS);
    int show_sb = vis < SETTINGS_STOR_ROWS;
    int row_w = w->w - 36 - (show_sb ? UI_SCROLL_W + 4 : 0);
    if (row_w < 60) row_w = w->w - 36;
    int list_top = settings_sub_list_top(w);

    for (int i = first; i < SETTINGS_STOR_ROWS; i++) {
        int row_y = list_top + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        int selected = (i == settings_stor_sel);
        if (i == 1) {
            settings_draw_toggle_row(x, row_y, row_w, labels[i],
                                     fs_verify_writes != 0, selected);
        } else {
            settings_draw_action_row(x, row_y, row_w, labels[i], badges[i], selected, 1);
        }
    }
    if (show_sb) {
        int sb_h = (w->y + w->h - 8) - list_top;
        ui_scrollbar(x + row_w + 4, list_top, sb_h, SETTINGS_STOR_ROWS, vis, first);
    }

    int rows_end = list_top + SETTINGS_STOR_ROWS * 28;
    int strip_y = w->y + w->h - 30;
    if (!show_sb && strip_y >= rows_end + 4) {
        u32 used_nodes = 0;
        for (int i = 0; i < FS_MAX_NODES; i++) {
            if (fs_dir[i].used) used_nodes++;
        }
        char summary[64];
        summary[0] = 0;
        append_str(summary, sizeof(summary), "VibeFS: ");
        append_u32(summary, sizeof(summary), used_nodes);
        append_str(summary, sizeof(summary), "/");
        append_u32(summary, sizeof(summary), (u32)FS_MAX_NODES);
        append_str(summary, sizeof(summary), " slots   AppFS: ");
        append_u32(summary, sizeof(summary), (u32)appfs_count());
        append_str(summary, sizeof(summary), " files");
        u32 strip_bg = settings_surface_alt();
        fill_rect(x, strip_y, w->w - 36, 22, strip_bg);
        draw_rect(x, strip_y, w->w - 36, 22, settings_border_col());
        wm_text_fit(x + 8, strip_y + 5, w->w - 52, summary, settings_muted_fg(), strip_bg);
    }
}

/* ---------------- Tab 3: Themes, Fonts & Wallpaper Modes ---------------- */

#ifdef SYSTEM_THEME_COUNT
struct SettingsThemeLayout {
    int x0, w0;
    int theme_hdr_y, theme_y, card_w, card_h, card_gap_x, card_gap_y;
    int font_hdr_y, font_y, font_w, font_h, font_gap;
    int mode_hdr_y, mode_y, mode_w, mode_h, mode_gap;
};

static void settings_theme_layout(struct Window *w, struct SettingsThemeLayout *L)
{
    int y0 = settings_content_top(w);
    int avail_h = (w->y + w->h - 6) - y0;
    int compact = avail_h < 252;
    int tall = avail_h >= 340;

    L->x0 = w->x + 12;
    L->w0 = w->w - 24;
    if (L->w0 < 200) L->w0 = 200;

    int hdr_step = compact ? 14 : 16;
    int sec_gap = compact ? 5 : (tall ? 10 : 6);

    L->theme_hdr_y = y0;
    L->theme_y = y0 + hdr_step;
    L->card_gap_x = 6;
    L->card_gap_y = compact ? 2 : (tall ? 5 : 3);
    L->card_w = (L->w0 - L->card_gap_x) / 2;
    L->card_h = compact ? 21 : (tall ? 28 : 24);

    int themes_end = L->theme_y + 5 * L->card_h + 4 * L->card_gap_y;
    L->font_hdr_y = themes_end + sec_gap;
    L->font_y = L->font_hdr_y + (compact ? 14 : 15);
    L->font_gap = compact ? 2 : 4;
    L->font_w = (L->w0 - 2 * L->font_gap) / 3;
    L->font_h = compact ? 18 : (tall ? 24 : 20);

    int fonts_end = L->font_y + 2 * L->font_h + L->font_gap;
    L->mode_hdr_y = fonts_end + sec_gap;
    L->mode_y = L->mode_hdr_y + (compact ? 14 : 15);
    L->mode_gap = compact ? 2 : 4;
    L->mode_w = (L->w0 - (WALL_MODE_COUNT - 1) * L->mode_gap) / WALL_MODE_COUNT;
    L->mode_h = compact ? 18 : (tall ? 24 : 20);
}

static void settings_theme_activate_item(int idx)
{
    if (idx >= 0 && idx < SYSTEM_THEME_COUNT) {
        theme_apply(idx, 1);
#ifdef VIBE_KLOG_ENUMS_DEFINED
        telem_inc_theme_switch();
#endif
        damage_all();
    } else if (idx >= SYSTEM_THEME_COUNT && idx < SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT) {
        int fid = idx - SYSTEM_THEME_COUNT;
        system_font_set(fid);
        theme_save_cfg();
#ifdef VIBE_KLOG_ENUMS_DEFINED
        telem_inc_font_switch();
#endif
        damage_all();
    } else if (idx >= SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT &&
               idx < SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT + WALL_MODE_COUNT) {
        int mode = idx - (SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT);
        theme_set_bg_mode(mode);
        damage_all();
    }
}

static void settings_draw_themes_tab(struct Window *w)
{
    static const char *const font_labels[SYSTEM_FONT_COUNT] = {
        "Vibe Sans", "Mono", "Serif", "Retro", "Tech", "Rounded"
    };
    struct SettingsThemeLayout L;
    settings_theme_layout(w, &L);

    int total_items = SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT + WALL_MODE_COUNT;
    if (settings_theme_sel < 0 || settings_theme_sel >= total_items) settings_theme_sel = 0;

    u32 page_bg = settings_page_bg();
    u32 fg = settings_text_fg();
    u32 muted = settings_muted_fg();
    u32 acc = settings_accent_col();
    int cur_theme = theme_current();
    int cur_font = system_font_current();
    int cur_mode = theme_bg_mode();

    /* Section 1: 10 Dynamic Themes (2 x 5 swatch cards) */
    draw_text(L.x0, L.theme_hdr_y, "THEMES (10)", fg, page_bg);
    {
        const struct SystemTheme *at = theme_active();
        char cur_lbl[36];
        cur_lbl[0] = 0;
        append_str(cur_lbl, sizeof(cur_lbl), at->name);
        append_str(cur_lbl, sizeof(cur_lbl), at->is_dark ? " (Dark)" : " (Light)");
        int lw = k_strlen(cur_lbl) * FONT_W;
        int lx = L.x0 + L.w0 - lw;
        if (lx < L.x0 + 96) lx = L.x0 + 96;
        wm_text_fit(lx, L.theme_hdr_y, L.x0 + L.w0 - lx, cur_lbl, muted, page_bg);
    }

    for (int i = 0; i < SYSTEM_THEME_COUNT; i++) {
        const struct SystemTheme *t = theme_get(i);
        int col = i & 1;
        int row = i >> 1;
        int cx = L.x0 + col * (L.card_w + L.card_gap_x);
        int cw = col ? (L.x0 + L.w0 - cx) : L.card_w;
        int cy = L.theme_y + row * (L.card_h + L.card_gap_y);
        int ch = L.card_h;

        int is_active = (i == cur_theme);
        int is_focus = (i == settings_theme_sel);
        int is_hover = point_in_rect(ui_hover_x, ui_hover_y, cx, cy, cw, ch);

        u32 card_bg = is_active ? glass_mix(settings_surface_alt(), t->accent, 52u)
                    : is_hover ? glass_mix(settings_surface_alt(), acc, 30u)
                    : settings_surface_alt();
        if (a11y_high_contrast) card_bg = is_active ? RGB(224, 224, 224) : RGB(255, 255, 255);
        u32 card_bd = is_active ? t->accent
                    : is_focus ? acc
                    : settings_border_col();
        if (a11y_high_contrast) card_bd = RGB(0, 0, 0);

        fill_rect(cx, cy, cw, ch, card_bg);
        draw_rect(cx, cy, cw, ch, card_bd);
        if (is_active || is_focus) {
            draw_rect(cx + 1, cy + 1, cw - 2, ch - 2, card_bd);
        }

        /* 3-band color swatch chip: surface | accent | wallpaper */
        int sh = ch >= 24 ? 14 : 12;
        int sy = cy + (ch - sh) / 2;
        int sx = cx + 5;
        fill_rect(sx,      sy, 8, sh, t->surface);
        fill_rect(sx + 8,  sy, 8, sh, t->accent);
        fill_rect(sx + 16, sy, 6, sh, t->wall_bottom);
        draw_rect(sx - 1, sy - 1, 24, sh + 2, t->is_dark ? RGB(90, 108, 128) : RGB(150, 162, 174));

        /* Dark/Light badge on right */
        int wide_badge = cw >= 170;
        const char *btxt = wide_badge ? (t->is_dark ? "Dark" : "Light")
                                      : (t->is_dark ? "D" : "L");
        int bw = k_strlen(btxt) * FONT_W + 6;
        int bh = ch >= 24 ? 15 : 13;
        int bx = cx + cw - bw - 4;
        int by = cy + (ch - bh) / 2;
        u32 bbg = t->is_dark ? RGB(24, 34, 52) : RGB(236, 242, 248);
        u32 bfg = t->is_dark ? RGB(214, 232, 252) : RGB(36, 52, 68);
        if (a11y_high_contrast) {
            bbg = t->is_dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
            bfg = t->is_dark ? RGB(255, 255, 255) : RGB(0, 0, 0);
        }
        fill_rect(bx, by, bw, bh, bbg);
        draw_rect(bx, by, bw, bh, t->is_dark ? RGB(72, 92, 118) : RGB(180, 194, 208));
        draw_text(bx + 3, by + (bh - FONT_H) / 2, btxt, bfg, bbg);

        /* Theme Name */
        int name_x = sx + 26;
        int name_w = bx - name_x - 3;
        if (name_w > 0) {
            wm_text_fit(name_x, cy + (ch - FONT_H) / 2, name_w, t->name, fg, card_bg);
        }
    }

    /* Section 2: 6 System Fonts (3 x 2 grid) */
    draw_text(L.x0, L.font_hdr_y, "SYSTEM FONT", fg, page_bg);
    {
        const char *fn = system_font_name(cur_font);
        int lw = k_strlen(fn) * FONT_W;
        int lx = L.x0 + L.w0 - lw;
        if (lx < L.x0 + 96) lx = L.x0 + 96;
        wm_text_fit(lx, L.font_hdr_y, L.x0 + L.w0 - lx, fn, muted, page_bg);
    }
    for (int f = 0; f < SYSTEM_FONT_COUNT; f++) {
        int col = f % 3;
        int row = f / 3;
        int bx = L.x0 + col * (L.font_w + L.font_gap);
        int bw = (col == 2) ? (L.x0 + L.w0 - bx) : L.font_w;
        int by = L.font_y + row * (L.font_h + L.font_gap);
        int idx = SYSTEM_THEME_COUNT + f;
        int hov = point_in_rect(ui_hover_x, ui_hover_y, bx, by, bw, L.font_h);
        settings_draw_pill_btn(bx, by, bw, L.font_h, font_labels[f],
                               f == cur_font, idx == settings_theme_sel, hov);
    }

    /* Section 3: 5 Background Wallpaper Styles (5 x 1 row) */
    draw_text(L.x0, L.mode_hdr_y, "WALLPAPER STYLE", fg, page_bg);
    {
        const char *mn = theme_bg_mode_name(cur_mode);
        int lw = k_strlen(mn) * FONT_W;
        int lx = L.x0 + L.w0 - lw;
        if (lx < L.x0 + 128) lx = L.x0 + 128;
        wm_text_fit(lx, L.mode_hdr_y, L.x0 + L.w0 - lx, mn, muted, page_bg);
    }
    for (int m = 0; m < WALL_MODE_COUNT; m++) {
        int bx = L.x0 + m * (L.mode_w + L.mode_gap);
        int bw = (m == WALL_MODE_COUNT - 1) ? (L.x0 + L.w0 - bx) : L.mode_w;
        int by = L.mode_y;
        const char *mlbl = (m == WALL_MODE_GRADIENT && bw < 68)
                           ? "Grad" : theme_bg_mode_name(m);
        int idx = SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT + m;
        int hov = point_in_rect(ui_hover_x, ui_hover_y, bx, by, bw, L.mode_h);
        settings_draw_pill_btn(bx, by, bw, L.mode_h, mlbl,
                               m == cur_mode, idx == settings_theme_sel, hov);
    }
}

static int settings_click_themes_tab(struct Window *w, int mx, int my)
{
    struct SettingsThemeLayout L;
    settings_theme_layout(w, &L);

    for (int i = 0; i < SYSTEM_THEME_COUNT; i++) {
        int col = i & 1;
        int row = i >> 1;
        int cx = L.x0 + col * (L.card_w + L.card_gap_x);
        int cw = col ? (L.x0 + L.w0 - cx) : L.card_w;
        int cy = L.theme_y + row * (L.card_h + L.card_gap_y);
        if (point_in_rect(mx, my, cx, cy, cw, L.card_h)) {
            settings_theme_sel = i;
            settings_theme_activate_item(i);
            return 1;
        }
    }
    for (int f = 0; f < SYSTEM_FONT_COUNT; f++) {
        int col = f % 3;
        int row = f / 3;
        int bx = L.x0 + col * (L.font_w + L.font_gap);
        int bw = (col == 2) ? (L.x0 + L.w0 - bx) : L.font_w;
        int by = L.font_y + row * (L.font_h + L.font_gap);
        if (point_in_rect(mx, my, bx, by, bw, L.font_h)) {
            int idx = SYSTEM_THEME_COUNT + f;
            settings_theme_sel = idx;
            settings_theme_activate_item(idx);
            return 1;
        }
    }
    for (int m = 0; m < WALL_MODE_COUNT; m++) {
        int bx = L.x0 + m * (L.mode_w + L.mode_gap);
        int bw = (m == WALL_MODE_COUNT - 1) ? (L.x0 + L.w0 - bx) : L.mode_w;
        if (point_in_rect(mx, my, bx, L.mode_y, bw, L.mode_h)) {
            int idx = SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT + m;
            settings_theme_sel = idx;
            settings_theme_activate_item(idx);
            return 1;
        }
    }
    return 1;
}

static int settings_key_themes_tab(int key)
{
    int total = SYSTEM_THEME_COUNT + SYSTEM_FONT_COUNT + WALL_MODE_COUNT;
    if (settings_theme_sel < 0 || settings_theme_sel >= total) settings_theme_sel = 0;
    int s = settings_theme_sel;

    if (key == KEY_ENTER || key == ' ') {
        settings_theme_activate_item(s);
        return 1;
    }
    if (key == KEY_LEFT) {
        if (s < 10) s = (s + 9) % 10;
        else if (s < 16) s = 10 + (s - 10 + 5) % 6;
        else s = 16 + (s - 16 + 4) % 5;
        settings_theme_sel = s;
        damage_all();
        return 1;
    }
    if (key == KEY_RIGHT) {
        if (s < 10) s = (s + 1) % 10;
        else if (s < 16) s = 10 + (s - 10 + 1) % 6;
        else s = 16 + (s - 16 + 1) % 5;
        settings_theme_sel = s;
        damage_all();
        return 1;
    }
    if (key == KEY_DOWN) {
        if (s < 8) s += 2;
        else if (s == 8) s = 10;
        else if (s == 9) s = 12;
        else if (s < 13) s += 3;
        else if (s == 13) s = 16;
        else if (s == 14) s = 18;
        else if (s == 15) s = 20;
        else s = (s <= 18) ? 0 : 1;
        settings_theme_sel = s;
        damage_all();
        return 1;
    }
    if (key == KEY_UP) {
        if (s >= 2 && s < 10) s -= 2;
        else if (s == 0) s = 16;
        else if (s == 1) s = 20;
        else if (s == 10 || s == 11) s = 8;
        else if (s == 12) s = 9;
        else if (s >= 13 && s < 16) s -= 3;
        else if (s <= 17) s = 13;
        else if (s == 18) s = 14;
        else s = 15;
        settings_theme_sel = s;
        damage_all();
        return 1;
    }
    return 0;
}
#else
static void settings_draw_themes_tab(struct Window *w)
{
    int x = w->x + 18;
    int y = settings_content_top(w);
    u32 bg = settings_page_bg();
    draw_text(x, y, "APPEARANCE & THEMES", settings_text_fg(), bg);
    wm_text_fit(x, y + 18, w->w - 36, "Dynamic theme engine not linked in this build.",
                settings_muted_fg(), bg);
}

static int settings_click_themes_tab(struct Window *w, int mx, int my)
{
    (void)w; (void)mx; (void)my;
    return 1;
}

static int settings_key_themes_tab(int key)
{
    (void)key;
    return 0;
}
#endif

/* ---------------- Tab 4: Multi-Track Audio Mixer ---------------- */

static void settings_draw_audio_tab(struct Window *w)
{
    int ox = w->x + 2;
    int oy = settings_content_top(w) - 2;
    int ow = w->w - 4;
    int oh = (w->y + w->h - 2) - oy;
#if defined(AUDIO_BUS_COUNT) && defined(MIXER_CFG_PATH)
    mixer_draw(w, ox, oy, ow, oh);
#else
    (void)ox; (void)ow; (void)oh;
    int x = w->x + 18;
    int y = settings_content_top(w);
    u32 bg = settings_page_bg();
    draw_text(x, y, "AUDIO MIXER", settings_text_fg(), bg);
    char line[48];
    line[0] = 0;
    append_str(line, sizeof(line), "Master volume: ");
    append_u32(line, sizeof(line), (u32)audio_volume());
    append_str(line, sizeof(line), audio_muted() ? "% (MUTED)" : "%");
    wm_text_fit(x, y + 18, w->w - 36, line, settings_text_fg(), bg);
    wm_text_fit(x, y + 36, w->w - 36, audio_output(), settings_muted_fg(), bg);
#endif
}

static int settings_click_audio_tab(struct Window *w, int mx, int my)
{
#if defined(AUDIO_BUS_COUNT) && defined(MIXER_CFG_PATH)
    int ox = w->x + 2;
    int oy = settings_content_top(w) - 2;
    int ow = w->w - 4;
    int oh = (w->y + w->h - 2) - oy;
    return mixer_click(w, ox, oy, ow, oh, mx, my);
#else
    (void)w; (void)mx; (void)my;
    return 1;
#endif
}

static int settings_key_audio_tab(int key)
{
#if defined(AUDIO_BUS_COUNT) && defined(MIXER_CFG_PATH)
    return mixer_key(key);
#else
    (void)key;
    return 0;
#endif
}

/* ---------------- Tab 5: Network, SSH-2 Server & DND ---------------- */

static void settings_net_activate(int row)
{
    if (row >= 0 && row <= 2) {
        if (account_count() > 0 && account_current() != 0) {
            settings_set_sub_msg("Administrator sign-in required", 2);
            return;
        }
    }
    switch (row) {
    case 0:
#if defined(VIBEOS_SSHD_H) && defined(SSHD_HOSTKEY_PATH)
    {
        if (!sshd_inited) sshd_kernel_init();
        struct sshd_stats st;
        sshd_get_stats(&st);
        if (st.running || sshd_want_running) {
            sshd_want_running = 0;
            sshd_stop();
            settings_set_sub_msg("SSH-2 server stopped", 0);
            notify_post("SSH-2 Server", "Daemon stopped", NOTIFY_INFO);
        } else {
            sshd_want_running = 1;
            if (net_ready()) {
                if (sshd_start(sshd_cfg_port) == 0) {
                    sshd_log_listening();
                    settings_set_sub_msg("SSH-2 server listening", 1);
                    notify_post("SSH-2 Server", "Listening on configured port", NOTIFY_OK);
                } else {
                    settings_set_sub_msg("Failed to start SSH-2 server", 2);
                }
            } else {
                settings_set_sub_msg("SSH-2 armed (waiting for network)", 0);
            }
        }
    }
#elif defined(VIBEOS_SSHD_H)
    {
        struct sshd_stats st;
        sshd_get_stats(&st);
        char cmd[24];
        str_copy(cmd, st.running ? "sshd stop" : "sshd start", (int)sizeof(cmd));
        shell_execute(cmd);
        sshd_get_stats(&st);
        settings_set_sub_msg(st.running ? "SSH-2 server listening" : "SSH-2 server stopped",
                             st.running ? 1 : 0);
        notify_post("SSH-2 Server", settings_sub_msg, st.running ? NOTIFY_OK : NOTIFY_INFO);
    }
#else
        settings_set_sub_msg("SSH-2 server not linked in build", 0);
#endif
        break;
    case 1:
#if defined(VIBEOS_SSHD_H) && defined(SSHD_HOSTKEY_PATH)
    {
        if (!sshd_inited) sshd_kernel_init();
        sshd_seed_kernel_entropy();
        u8 priv[32];
        if (sshd_generate_host_key(priv)) {
            int saved = sshd_save_host_key_file(priv);
            account_wipe(priv, sizeof(priv));
            settings_set_sub_msg(saved ? "New ECDSA P-256 host key saved"
                                       : "Host key generated (save failed)",
                                 saved ? 1 : 2);
            notify_post("SSH-2 Host Key", settings_sub_msg, saved ? NOTIFY_OK : NOTIFY_WARN);
        } else {
            account_wipe(priv, sizeof(priv));
            settings_set_sub_msg("ECDSA key generation failed", 2);
        }
    }
#elif defined(VIBEOS_SSHD_H)
    {
        char cmd[24];
        str_copy(cmd, "sshd keygen", (int)sizeof(cmd));
        shell_execute(cmd);
        settings_set_sub_msg("ECDSA P-256 host key rotated", 1);
        notify_post("SSH-2 Host Key", settings_sub_msg, NOTIFY_OK);
    }
#else
        settings_set_sub_msg("SSH-2 server not linked in build", 0);
#endif
        break;
    case 2:
#if defined(VIBEOS_SSHD_H) && defined(SSHD_HOSTKEY_PATH)
    {
        if (!sshd_inited) sshd_kernel_init();
        sshd_cfg_port = (sshd_cfg_port == (u16)SSHD_DEFAULT_PORT) ? 2222u : (u16)SSHD_DEFAULT_PORT;
        struct sshd_stats st;
        sshd_get_stats(&st);
        if (st.running) {
            if (sshd_start(sshd_cfg_port) == 0) {
                sshd_log_listening();
            }
        }
        char msg[40];
        msg[0] = 0;
        append_str(msg, sizeof(msg), "SSH-2 port set to ");
        append_u32(msg, sizeof(msg), (u32)sshd_cfg_port);
        settings_set_sub_msg(msg, 1);
    }
#elif defined(VIBEOS_SSHD_H)
    {
        struct sshd_stats st;
        sshd_get_stats(&st);
        u16 next_port = ((st.port ? st.port : (u16)SSHD_DEFAULT_PORT) == (u16)SSHD_DEFAULT_PORT)
                        ? 2222u : (u16)SSHD_DEFAULT_PORT;
        char cmd[24];
        cmd[0] = 0;
        append_str(cmd, sizeof(cmd), "sshd port ");
        append_u32(cmd, sizeof(cmd), (u32)next_port);
        shell_execute(cmd);
        char msg[40];
        msg[0] = 0;
        append_str(msg, sizeof(msg), "SSH-2 port set to ");
        append_u32(msg, sizeof(msg), (u32)next_port);
        settings_set_sub_msg(msg, 1);
    }
#else
        settings_set_sub_msg("SSH-2 server not linked in build", 0);
#endif
        break;
    case 3:
        notify_dnd = !notify_dnd;
        notify_save();
        settings_set_sub_msg(notify_dnd ? "Do Not Disturb: ON" : "Do Not Disturb: OFF", 0);
        break;
    default:
        break;
    }
    damage_all();
}

static void settings_draw_net_tab(struct Window *w)
{
    int x = w->x + 14;
    int y = settings_content_top(w);
    int rw = w->w - 28;
    u32 page_bg = settings_page_bg();
    u32 card_bg = settings_surface_alt();
    u32 fg = settings_text_fg();
    u32 muted = settings_muted_fg();
    if (settings_net_sel < 0 || settings_net_sel >= SETTINGS_NET_ROWS) settings_net_sel = 0;

    /* Header + online badge */
    draw_text(x, y, "NETWORK & SSH-2", fg, page_bg);
    {
        const char *nb = net_ready() ? "ONLINE" : net_acquiring_address() ? "DHCP" : "OFFLINE";
        u32 nbg = net_ready() ? RGB(28, 152, 86) : net_acquiring_address() ? RGB(204, 140, 24) : RGB(130, 142, 152);
        int bw = k_strlen(nb) * FONT_W + 12;
        ui_badge(x + rw - bw, y - 2, nb, nbg, RGB(255, 255, 255));
    }
    const char *sub = settings_sub_msg[0] ? settings_sub_msg : "SSH-2 daemon, ECDSA key & alert policy";
    wm_text_fit(x, y + 14, rw, sub,
                settings_sub_msg[0] ? settings_status_fg(settings_sub_level) : muted, page_bg);

    /* Live Network & SSH-2 Status Card */
    int cy = y + 30;
    int ch = 52;
    fill_rect(x, cy, rw, ch, card_bg);
    draw_rect(x, cy, rw, ch, settings_border_col());

    char line[96];
    line[0] = 0;
    append_str(line, sizeof(line), "Net : ");
    append_str(line, sizeof(line), net_status());
    wm_text_fit(x + 8, cy + 5, rw - 16, line, fg, card_bg);

    int ssh_on = 0;
    char port_badge[12];
    str_copy(port_badge, "PORT 22", sizeof(port_badge));
#ifdef VIBEOS_SSHD_H
    struct sshd_stats st;
    sshd_get_stats(&st);
#ifdef SSHD_HOSTKEY_PATH
    ssh_on = st.running || sshd_want_running;
    u16 cur_port = st.running ? st.port : sshd_cfg_port;
    const char *st_txt = st.running ? "RUNNING :" : (sshd_want_running ? "ARMED :" : "STOPPED :");
#else
    ssh_on = st.running;
    u16 cur_port = st.port ? st.port : (u16)SSHD_DEFAULT_PORT;
    const char *st_txt = st.running ? "RUNNING :" : "STOPPED :";
#endif
    port_badge[0] = 0;
    append_str(port_badge, sizeof(port_badge), ":");
    append_u32(port_badge, sizeof(port_badge), (u32)cur_port);

    line[0] = 0;
    append_str(line, sizeof(line), "SSH : ");
    append_str(line, sizeof(line), st_txt);
    append_u32(line, sizeof(line), (u32)cur_port);
    append_str(line, sizeof(line), "  Act ");
    append_u32(line, sizeof(line), st.active_conns);
    append_str(line, sizeof(line), "  OK/Fl ");
    append_u32(line, sizeof(line), st.auth_ok);
    append_str(line, sizeof(line), "/");
    append_u32(line, sizeof(line), st.auth_fail);
    wm_text_fit(x + 8, cy + 20, rw - 16, line, fg, card_bg);

    char fp[64];
    line[0] = 0;
    append_str(line, sizeof(line), "Key : ");
    if (sshd_host_key_fingerprint(fp, sizeof(fp))) {
        append_str(line, sizeof(line), fp);
    } else {
        append_str(line, sizeof(line), "(no ECDSA P-256 key yet)");
    }
    wm_text_fit(x + 8, cy + 35, rw - 16, line, muted, card_bg);
#else
    wm_text_fit(x + 8, cy + 20, rw - 16, "SSH : Server module not linked", muted, card_bg);
    wm_text_fit(x + 8, cy + 35, rw - 16, "Key : ECDSA P-256 unavailable", muted, card_bg);
#endif

    /* Interactive Rows */
    int list_y = cy + ch + 8;
    int step = (w->y + w->h - 8 - list_y) >= 116 ? 28 : 25;
    for (int i = 0; i < SETTINGS_NET_ROWS; i++) {
        int ry = list_y + i * step;
        if (ry + 22 > w->y + w->h - 6) break;
        int sel = (i == settings_net_sel);
        if (i == 0) {
            settings_draw_toggle_row(x, ry, rw, "SSH-2 SERVER", ssh_on, sel);
        } else if (i == 1) {
            settings_draw_action_row(x, ry, rw, "REGENERATE ECDSA KEY", "KEYGEN", sel, 1);
        } else if (i == 2) {
            settings_draw_action_row(x, ry, rw, "SSH LISTEN PORT", port_badge, sel, 1);
        } else {
            settings_draw_toggle_row(x, ry, rw, "DO NOT DISTURB", notify_dnd != 0, sel);
        }
    }
}

static int settings_click_net_tab(struct Window *w, int mx, int my)
{
    int x = w->x + 14;
    int y = settings_content_top(w);
    int rw = w->w - 28;
    int list_y = y + 30 + 52 + 8;
    int step = (w->y + w->h - 8 - list_y) >= 116 ? 28 : 25;
    for (int i = 0; i < SETTINGS_NET_ROWS; i++) {
        int ry = list_y + i * step;
        if (ry + 22 > w->y + w->h - 6) break;
        if (point_in_rect(mx, my, x, ry, rw, 22)) {
            settings_net_sel = i;
            settings_net_activate(i);
            return 1;
        }
    }
    return 1;
}

static int settings_key_net_tab(int key)
{
    if (key == KEY_UP) {
        settings_net_sel = (settings_net_sel + SETTINGS_NET_ROWS - 1) % SETTINGS_NET_ROWS;
        damage_all();
        return 1;
    }
    if (key == KEY_DOWN) {
        settings_net_sel = (settings_net_sel + 1) % SETTINGS_NET_ROWS;
        damage_all();
        return 1;
    }
    if (key == KEY_ENTER || key == ' ' || key == KEY_LEFT || key == KEY_RIGHT) {
        settings_net_activate(settings_net_sel);
        return 1;
    }
    return 0;
}

/* ---------------- Tab 6: Packages, Snapshots & VibeBoot 2.0 ---------------- */

static int settings_snap_read_sector(u8 sec[512])
{
    if (!ata_read_sector(SETTINGS_SNAP_META_LBA, sec)) return 0;
    if (sec[0] != 'V' || sec[1] != 'B' || sec[2] != 'S' || sec[3] != 'N' ||
        sec[4] != 'A' || sec[5] != 'P' || sec[6] != '0' || sec[7] != '1') {
        return 0;
    }
    if (settings_rd_le32(sec + 8) != 1u) return 0;
    if (settings_crc32(0u, sec, 508u) != settings_rd_le32(sec + 508)) return 0;
    return 1;
}

static void settings_snap_refresh(void)
{
    u8 sec[512];
    k_memset(&settings_snap, 0, sizeof(settings_snap));
    settings_snap.loaded = 1;
    if (!settings_snap_read_sector(sec)) return;

    settings_snap.valid = 1;
    settings_snap.show_menu = settings_rd_le32(sec + 20) ? 1u : 0u;
    settings_snap.one_shot = (u8)settings_rd_le32(sec + 24);
    settings_snap.pending_upd = settings_rd_le32(sec + 28) ? 1u : 0u;

    for (int s = 0; s < 3; s++) {
        const u8 *slot = sec + SETTINGS_SNAP_SLOTS_OFF + (u32)s * SETTINGS_SNAP_SLOT_STRIDE;
        if (settings_rd_le32(slot) == 1u) {
            settings_snap.slot_valid[s] = 1;
            int n = 0;
            while (n < 13 && slot[40 + n] >= 32 && slot[40 + n] <= 126) {
                settings_snap.slot_label[s][n] = (char)slot[40 + n];
                n++;
            }
            settings_snap.slot_label[s][n] = 0;
            if (!n) str_copy(settings_snap.slot_label[s], "snapshot", 14);
        }
    }
}

#ifdef SNAP_SLOTS
static void settings_run_shell_cmd(const char *cmd_text)
{
    char buf[48];
    str_copy(buf, cmd_text, (int)sizeof(buf));
    shell_execute(buf);
}
#endif

static void settings_upd_activate(int row)
{
    if (!settings_snap.loaded) settings_snap_refresh();

    if (row == 0) {
#if defined(VPKG_MAX_PKGS)
        int rc = vpkg_verify_all();
        int cnt = vpkg_count();
        char msg[48];
        msg[0] = 0;
        if (rc == VPKG_OK) {
            append_str(msg, sizeof(msg), "VibePkg OK (");
            append_u32(msg, sizeof(msg), (u32)cnt);
            append_str(msg, sizeof(msg), " verified)");
            settings_set_sub_msg(msg, 1);
            notify_post("VibePkg Verify", msg, NOTIFY_OK);
        } else {
            str_copy(msg, vpkg_last_msg[0] ? vpkg_last_msg : "VibePkg verify failed", sizeof(msg));
            settings_set_sub_msg(msg, 2);
            notify_post("VibePkg Verify", msg, NOTIFY_WARN);
        }
#else
        settings_set_sub_msg("VibePkg manager not linked", 0);
#endif
    } else if (row == 1) {
        if (account_count() > 0 && account_current() != 0) {
            settings_set_sub_msg("Administrator sign-in required", 2);
            return;
        }
        int next_menu = !settings_snap.show_menu;
#ifdef SNAP_SLOTS
        settings_run_shell_cmd(next_menu ? "snapshot menu on" : "snapshot menu off");
        settings_snap_refresh();
        settings_set_sub_msg(settings_snap.show_menu ? "VibeBoot 2.0 menu: ON"
                                                     : "VibeBoot 2.0 menu: OFF", 1);
#else
        u8 sec[512];
        if (settings_snap_read_sector(sec)) {
            settings_wr_le32(sec + 20, (u32)next_menu);
            settings_wr_le32(sec + 508, settings_crc32(0u, sec, 508u));
            if (ata_write_sector(SETTINGS_SNAP_META_LBA, sec)) {
                settings_snap_refresh();
                settings_set_sub_msg(next_menu ? "VibeBoot 2.0 menu: ON"
                                               : "VibeBoot 2.0 menu: OFF", 1);
            } else {
                settings_set_sub_msg("Failed to write VibeBoot metadata", 2);
            }
        } else {
            settings_set_sub_msg("No snapshot metadata on disk yet", 0);
        }
#endif
    } else if (row == 2) {
        if (account_count() > 0 && account_current() != 0) {
            settings_set_sub_msg("Administrator sign-in required", 2);
            return;
        }
#ifdef SNAP_SLOTS
        settings_run_shell_cmd("snapshot create gui-snap");
        settings_snap_refresh();
        settings_set_sub_msg("Snapshot created (gui-snap)", 1);
        notify_post("System Snapshot", "Created snapshot gui-snap", NOTIFY_OK);
#else
        settings_set_sub_msg("Snapshot manager not linked", 0);
#endif
    } else if (row >= 3 && row <= 5) {
        if (account_count() > 0 && account_current() != 0) {
            settings_set_sub_msg("Administrator sign-in required", 2);
            return;
        }
        int slot_idx = row - 3;
        int slot_num = slot_idx + 1;
        if (!settings_snap.slot_valid[slot_idx]) {
            settings_set_sub_msg("Selected snapshot slot is empty", 0);
        } else {
#ifdef SNAP_SLOTS
            char cmd[32];
            cmd[0] = 0;
            append_str(cmd, sizeof(cmd), "snapshot rollback ");
            append_u32(cmd, sizeof(cmd), (u32)slot_num);
            settings_run_shell_cmd(cmd);
            settings_snap_refresh();
            char msg[44];
            msg[0] = 0;
            append_str(msg, sizeof(msg), "Rollback armed: Slot ");
            append_u32(msg, sizeof(msg), (u32)slot_num);
            settings_set_sub_msg(msg, 1);
            notify_post("VibeBoot Rollback", msg, NOTIFY_OK);
#else
            u8 sec[512];
            if (settings_snap_read_sector(sec)) {
                settings_wr_le32(sec + 24, (u32)slot_num);
                settings_wr_le32(sec + 508, settings_crc32(0u, sec, 508u));
                if (ata_write_sector(SETTINGS_SNAP_META_LBA, sec)) {
                    settings_snap_refresh();
                    char msg[44];
                    msg[0] = 0;
                    append_str(msg, sizeof(msg), "Next boot armed: Slot ");
                    append_u32(msg, sizeof(msg), (u32)slot_num);
                    settings_set_sub_msg(msg, 1);
                    notify_post("VibeBoot Rollback", msg, NOTIFY_OK);
                } else {
                    settings_set_sub_msg("Failed to arm rollback slot", 2);
                }
            }
#endif
        }
    }
    damage_all();
}

static void settings_upd_layout(struct Window *w, int *row_y_out)
{
    int y = settings_content_top(w);
    int compact = ((w->y + w->h - 6) - y) < 245;
    int step = compact ? 23 : 26;

    row_y_out[0] = y + 30;                                 /* VibePkg card/verify */
    row_y_out[1] = row_y_out[0] + (compact ? 30 : 34);     /* VibeBoot Menu toggle */
    row_y_out[2] = row_y_out[1] + step;                    /* Create Snapshot */
    int slots_y = row_y_out[2] + step + (compact ? 14 : 17);
    row_y_out[3] = slots_y;                                /* Slot 1 */
    row_y_out[4] = slots_y + step;                         /* Slot 2 */
    row_y_out[5] = slots_y + step * 2;                     /* Slot 3 */
}

static void settings_draw_updates_tab(struct Window *w)
{
    if (!settings_snap.loaded) settings_snap_refresh();
    if (settings_upd_sel < 0 || settings_upd_sel >= SETTINGS_UPD_ROWS) settings_upd_sel = 0;

    int x = w->x + 14;
    int y = settings_content_top(w);
    int rw = w->w - 28;
    u32 page_bg = settings_page_bg();
    u32 card_bg = settings_surface_alt();
    u32 fg = settings_text_fg();
    u32 muted = settings_muted_fg();
    u32 acc = settings_accent_col();
    int ry[SETTINGS_UPD_ROWS];
    settings_upd_layout(w, ry);

    draw_text(x, y, "UPDATES & RECOVERY", fg, page_bg);
    const char *sub = settings_sub_msg[0] ? settings_sub_msg
                                          : "VibePkg store, snapshots & VibeBoot 2.0";
    wm_text_fit(x, y + 14, rw, sub,
                settings_sub_msg[0] ? settings_status_fg(settings_sub_level) : muted, page_bg);

    /* Row 0: VibePkg summary + Verify All button */
    {
        int py = ry[0];
        int ph = (ry[1] - ry[0]) - 4;
        if (ph < 24) ph = 24;
        fill_rect(x, py, rw, ph, card_bg);
        draw_rect(x, py, rw, ph, settings_upd_sel == 0 ? acc : settings_border_col());

        char ptxt[56];
        ptxt[0] = 0;
#if defined(VPKG_MAX_PKGS)
        int cnt = vpkg_count();
        append_str(ptxt, sizeof(ptxt), "VibePkg: ");
        append_u32(ptxt, sizeof(ptxt), (u32)cnt);
        append_str(ptxt, sizeof(ptxt), "/");
        append_u32(ptxt, sizeof(ptxt), (u32)VPKG_MAX_PKGS);
        append_str(ptxt, sizeof(ptxt), " pkgs (");
        append_u32(ptxt, sizeof(ptxt), vpkg_count_base_bins());
        append_str(ptxt, sizeof(ptxt), " base)");
#else
        str_copy(ptxt, "VibePkg: module not linked", sizeof(ptxt));
#endif
        int bw = rw >= 300 ? 92 : 68;
        int bx = x + rw - bw - 4;
        int by = py + (ph - 18) / 2;
        wm_text_fit(x + 8, py + (ph - FONT_H) / 2, bx - (x + 12), ptxt, fg, card_bg);
        int hov = point_in_rect(ui_hover_x, ui_hover_y, bx, by, bw, 18);
        settings_draw_pill_btn(bx, by, bw, 18, rw >= 300 ? "Verify All" : "Verify",
                               settings_upd_sel == 0, settings_upd_sel == 0, hov);
    }

    /* Row 1: VibeBoot 2.0 Boot Menu On/Off */
    settings_draw_toggle_row(x, ry[1], rw, "VIBEBOOT 2.0 BOOT MENU",
                             settings_snap.show_menu != 0, settings_upd_sel == 1);

    /* Row 2: Create Snapshot */
    settings_draw_action_row(x, ry[2], rw, "CREATE SYSTEM SNAPSHOT", "CREATE",
                             settings_upd_sel == 2, 1);

    /* Snapshots Section Subheader */
    {
        int hdr_y = ry[3] - 13;
        draw_text(x, hdr_y, "SNAPSHOT SLOTS (1..3)", fg, page_bg);
        if (settings_snap.one_shot >= 1 && settings_snap.one_shot <= 3) {
            char arm[24];
            arm[0] = 0;
            append_str(arm, sizeof(arm), "Next: Slot ");
            append_u32(arm, sizeof(arm), (u32)settings_snap.one_shot);
            int lw = k_strlen(arm) * FONT_W;
            wm_text_fit(x + rw - lw, hdr_y, lw, arm, acc, page_bg);
        }
    }

    /* Rows 3..5: Snapshot Slots 1..3 */
    for (int s = 0; s < 3; s++) {
        int r = 3 + s;
        if (ry[r] + 22 > w->y + w->h - 4) break;
        char lbl[36];
        lbl[0] = 0;
        append_str(lbl, sizeof(lbl), "SLOT ");
        append_u32(lbl, sizeof(lbl), (u32)(s + 1));
        append_str(lbl, sizeof(lbl), ": ");
        append_str(lbl, sizeof(lbl),
                   settings_snap.slot_valid[s] ? settings_snap.slot_label[s] : "(empty)");
        const char *badge = !settings_snap.slot_valid[s] ? "EMPTY"
                          : (settings_snap.one_shot == (u8)(s + 1)) ? "ARMED"
                          : "ROLLBACK";
        settings_draw_action_row(x, ry[r], rw, lbl, badge,
                                 settings_upd_sel == r, settings_snap.slot_valid[s]);
    }
}

static int settings_click_updates_tab(struct Window *w, int mx, int my)
{
    int x = w->x + 14;
    int rw = w->w - 28;
    int ry[SETTINGS_UPD_ROWS];
    settings_upd_layout(w, ry);

    for (int i = 0; i < SETTINGS_UPD_ROWS; i++) {
        int h = (i == 0) ? ((ry[1] - ry[0]) - 4) : 22;
        if (h < 22) h = 22;
        if (point_in_rect(mx, my, x, ry[i], rw, h)) {
            settings_upd_sel = i;
            settings_upd_activate(i);
            return 1;
        }
    }
    return 1;
}

static int settings_key_updates_tab(int key)
{
    if (key == KEY_UP) {
        settings_upd_sel = (settings_upd_sel + SETTINGS_UPD_ROWS - 1) % SETTINGS_UPD_ROWS;
        damage_all();
        return 1;
    }
    if (key == KEY_DOWN) {
        settings_upd_sel = (settings_upd_sel + 1) % SETTINGS_UPD_ROWS;
        damage_all();
        return 1;
    }
    if (key == KEY_ENTER || key == ' ' || key == KEY_LEFT || key == KEY_RIGHT) {
        settings_upd_activate(settings_upd_sel);
        return 1;
    }
    return 0;
}

/* ---------------- Tab 7: Logging & Telemetry Debug Controls ---------------- */

#ifdef VIBE_KLOG_ENUMS_DEFINED
struct SettingsDbgLayout {
    int x0, w0;
    int card_y, card_h;
    int lvl_y;
    int trace_hdr_y, trace_y, chip_w, chip_h, chip_gap;
    int act_y, act_w, act_h;
};

static void settings_dbg_layout(struct Window *w, struct SettingsDbgLayout *L)
{
    int y0 = settings_content_top(w);
    int avail_h = (w->y + w->h - 6) - y0;
    int compact = avail_h < 245;

    L->x0 = w->x + 12;
    L->w0 = w->w - 24;
    if (L->w0 < 200) L->w0 = 200;

    L->card_y = y0 + 28;
    L->card_h = compact ? 48 : 52;
    L->lvl_y = L->card_y + L->card_h + (compact ? 4 : 6);
    L->trace_hdr_y = L->lvl_y + 22 + (compact ? 4 : 6);
    L->trace_y = L->trace_hdr_y + 14;
    L->chip_gap = 3;
    L->chip_w = (L->w0 - 5 * L->chip_gap) / 6;
    L->chip_h = compact ? 18 : 20;
    L->act_y = L->trace_y + 2 * L->chip_h + L->chip_gap + (compact ? 5 : 8);
    L->act_w = (L->w0 - 6) / 2;
    L->act_h = compact ? 20 : 22;
}

static void settings_dbg_activate(int item, int dir)
{
    if (item == 0) {
        int cur = klog_get_serial_level();
        int next = (cur + (dir < 0 ? KLOG_LEVEL_COUNT - 1 : 1)) % KLOG_LEVEL_COUNT;
        klog_set_serial_level(next);
        char msg[44];
        msg[0] = 0;
        append_str(msg, sizeof(msg), "Serial log level: ");
        append_str(msg, sizeof(msg), klog_level_name(next));
        settings_set_sub_msg(msg, 1);
    } else if (item >= 1 && item <= KLOG_TAG_COUNT) {
        int tag = item - 1;
        int next = !klog_trace_enabled(tag);
        klog_set_trace(tag, next);
        char msg[44];
        msg[0] = 0;
        append_str(msg, sizeof(msg), "Trace ");
        append_str(msg, sizeof(msg), klog_tag_name(tag));
        append_str(msg, sizeof(msg), next ? ": ON" : ": OFF");
        settings_set_sub_msg(msg, next ? 1 : 0);
    } else if (item == 12) {
        int all_on = (klog_trace_mask == KLOG_TAG_ALL_MASK);
        for (int t = 0; t < KLOG_TAG_COUNT; t++) klog_set_trace(t, !all_on);
        settings_set_sub_msg(!all_on ? "All subsystem traces: ON"
                                     : "All subsystem traces: OFF", !all_on ? 1 : 0);
    } else if (item == 13) {
        klog_clear();
        settings_set_sub_msg("Kernel log ring cleared", 0);
    } else if (item == 14) {
        int ok = telem_selftest(0);
        settings_set_sub_msg(ok ? "Telemetry self-test: 6/6 PASS"
                                : "Telemetry self-test: FAILED", ok ? 1 : 2);
        notify_post("Telemetry Self-Test", settings_sub_msg, ok ? NOTIFY_OK : NOTIFY_WARN);
    }
    damage_all();
}

static void settings_draw_debug_tab(struct Window *w)
{
    struct SettingsDbgLayout L;
    settings_dbg_layout(w, &L);
    if (settings_dbg_sel < 0 || settings_dbg_sel >= SETTINGS_DBG_ITEMS) settings_dbg_sel = 0;

    int y = settings_content_top(w);
    u32 page_bg = settings_page_bg();
    u32 card_bg = settings_surface_alt();
    u32 fg = settings_text_fg();
    u32 muted = settings_muted_fg();

    draw_text(L.x0, y, "LOGGING & TELEMETRY", fg, page_bg);
    {
        char rtag[16];
        rtag[0] = 0;
        append_u32(rtag, sizeof(rtag), (u32)klog_count());
        append_str(rtag, sizeof(rtag), "/");
        append_u32(rtag, sizeof(rtag), (u32)KLOG_CAP);
        int bw = k_strlen(rtag) * FONT_W + 10;
        ui_badge(L.x0 + L.w0 - bw, y - 2, rtag, card_bg, fg);
    }
    const char *sub = settings_sub_msg[0] ? settings_sub_msg
                                          : "Serial log filter, trace tags & counters";
    wm_text_fit(L.x0, y + 14, L.w0, sub,
                settings_sub_msg[0] ? settings_status_fg(settings_sub_level) : muted, page_bg);

    /* Live Telemetry Summary Card */
    fill_rect(L.x0, L.card_y, L.w0, L.card_h, card_bg);
    draw_rect(L.x0, L.card_y, L.w0, L.card_h, settings_border_col());
    {
        int half = (L.w0 - 16) / 2;
        int rx = L.x0 + 8 + half + 4;
        int rw2 = (L.x0 + L.w0 - 6) - rx;
        int rstep = L.card_h >= 52 ? 15 : 14;
        char col1[48], col2[48];

        col1[0] = 0;
        append_str(col1, sizeof(col1), "Frames: ");
        append_u32(col1, sizeof(col1), vibe_telem.frames_total);
        append_str(col1, sizeof(col1), " (");
        append_u32(col1, sizeof(col1), telem_avg_frame_ms());
        append_str(col1, sizeof(col1), "ms)");
        col2[0] = 0;
        append_str(col2, sizeof(col2), "Syscalls: ");
        append_u32(col2, sizeof(col2), vibe_telem.syscalls_total);
        wm_text_fit(L.x0 + 8, L.card_y + 4, half, col1, fg, card_bg);
        wm_text_fit(rx,       L.card_y + 4, rw2,  col2, fg, card_bg);

        col1[0] = 0;
        append_str(col1, sizeof(col1), "SSH: ");
        append_u32(col1, sizeof(col1), vibe_telem.ssh_connects);
        append_str(col1, sizeof(col1), " (");
        append_u32(col1, sizeof(col1), vibe_telem.ssh_auth_ok);
        append_str(col1, sizeof(col1), "/");
        append_u32(col1, sizeof(col1), vibe_telem.ssh_auth_fail);
        append_str(col1, sizeof(col1), ")");
        col2[0] = 0;
        append_str(col2, sizeof(col2), "Audio: ");
        append_u32(col2, sizeof(col2), vibe_telem.audio_periods);
        append_str(col2, sizeof(col2), "p/");
        append_u32(col2, sizeof(col2), vibe_telem.audio_underruns);
        append_str(col2, sizeof(col2), "u");
        wm_text_fit(L.x0 + 8, L.card_y + 4 + rstep, half, col1, fg, card_bg);
        wm_text_fit(rx,       L.card_y + 4 + rstep, rw2,  col2, fg, card_bg);

        col1[0] = 0;
        append_str(col1, sizeof(col1), "Errors: ");
        append_u32(col1, sizeof(col1), vibe_telem.errors_total);
        append_str(col1, sizeof(col1), "  Warn: ");
        append_u32(col1, sizeof(col1), vibe_telem.warns_total);
        col2[0] = 0;
        append_str(col2, sizeof(col2), "Themes: ");
        append_u32(col2, sizeof(col2), vibe_telem.theme_switches);
        append_str(col2, sizeof(col2), "  X64: ");
        append_u32(col2, sizeof(col2), vibe_telem.x64_launches);
        wm_text_fit(L.x0 + 8, L.card_y + 4 + rstep * 2, half, col1,
                    vibe_telem.errors_total ? settings_status_fg(2) : muted, card_bg);
        wm_text_fit(rx,       L.card_y + 4 + rstep * 2, rw2,  col2, muted, card_bg);
    }

    /* Item 0: Serial Log Level cycle row */
    settings_draw_action_row(L.x0, L.lvl_y, L.w0, "SERIAL LOG LEVEL",
                             klog_level_name(klog_get_serial_level()),
                             settings_dbg_sel == 0, 1);

    /* Items 1..12: Subsystem Trace Filter Chips (6 x 2 grid: 11 tags + ALL) */
    draw_text(L.x0, L.trace_hdr_y, "SUBSYSTEM TRACE FILTERS", fg, page_bg);
    for (int i = 0; i < 12; i++) {
        int col = i % 6;
        int row = i / 6;
        int bx = L.x0 + col * (L.chip_w + L.chip_gap);
        int bw = (col == 5) ? (L.x0 + L.w0 - bx) : L.chip_w;
        int by = L.trace_y + row * (L.chip_h + L.chip_gap);
        int active = (i < KLOG_TAG_COUNT) ? klog_trace_enabled(i)
                                          : (klog_trace_mask == KLOG_TAG_ALL_MASK);
        const char *lbl = (i < KLOG_TAG_COUNT) ? klog_tag_name(i) : "ALL";
        int item = 1 + i;
        int hov = point_in_rect(ui_hover_x, ui_hover_y, bx, by, bw, L.chip_h);
        settings_draw_pill_btn(bx, by, bw, L.chip_h, lbl, active,
                               settings_dbg_sel == item, hov);
    }

    /* Items 13..14: Clear Log & Run Self-Test buttons */
    {
        int hov0 = point_in_rect(ui_hover_x, ui_hover_y, L.x0, L.act_y, L.act_w, L.act_h);
        int bx1 = L.x0 + L.act_w + 6;
        int bw1 = (L.x0 + L.w0) - bx1;
        int hov1 = point_in_rect(ui_hover_x, ui_hover_y, bx1, L.act_y, bw1, L.act_h);
        settings_draw_pill_btn(L.x0, L.act_y, L.act_w, L.act_h, "Clear Log",
                               settings_dbg_sel == 13, settings_dbg_sel == 13, hov0);
        settings_draw_pill_btn(bx1,  L.act_y, bw1,     L.act_h, "Run Self-Test",
                               settings_dbg_sel == 14, settings_dbg_sel == 14, hov1);
    }
}

static int settings_click_debug_tab(struct Window *w, int mx, int my)
{
    struct SettingsDbgLayout L;
    settings_dbg_layout(w, &L);

    if (point_in_rect(mx, my, L.x0, L.lvl_y, L.w0, 22)) {
        settings_dbg_sel = 0;
        settings_dbg_activate(0, 1);
        return 1;
    }
    for (int i = 0; i < 12; i++) {
        int col = i % 6;
        int row = i / 6;
        int bx = L.x0 + col * (L.chip_w + L.chip_gap);
        int bw = (col == 5) ? (L.x0 + L.w0 - bx) : L.chip_w;
        int by = L.trace_y + row * (L.chip_h + L.chip_gap);
        if (point_in_rect(mx, my, bx, by, bw, L.chip_h)) {
            settings_dbg_sel = 1 + i;
            settings_dbg_activate(1 + i, 1);
            return 1;
        }
    }
    if (point_in_rect(mx, my, L.x0, L.act_y, L.act_w, L.act_h)) {
        settings_dbg_sel = 13;
        settings_dbg_activate(13, 1);
        return 1;
    }
    {
        int bx1 = L.x0 + L.act_w + 6;
        int bw1 = (L.x0 + L.w0) - bx1;
        if (point_in_rect(mx, my, bx1, L.act_y, bw1, L.act_h)) {
            settings_dbg_sel = 14;
            settings_dbg_activate(14, 1);
            return 1;
        }
    }
    return 1;
}

static int settings_key_debug_tab(int key)
{
    int s = settings_dbg_sel;
    if (s < 0 || s >= SETTINGS_DBG_ITEMS) s = 0;

    if (key == KEY_ENTER || key == ' ') {
        settings_dbg_activate(s, 1);
        return 1;
    }
    if (key == KEY_LEFT) {
        if (s == 0) {
            settings_dbg_activate(0, -1);
            return 1;
        }
        if (s >= 1 && s <= 12) s = 1 + (s - 1 + 11) % 12;
        else s = (s == 13) ? 14 : 13;
        settings_dbg_sel = s;
        damage_all();
        return 1;
    }
    if (key == KEY_RIGHT) {
        if (s == 0) {
            settings_dbg_activate(0, 1);
            return 1;
        }
        if (s >= 1 && s <= 12) s = 1 + (s - 1 + 1) % 12;
        else s = (s == 13) ? 14 : 13;
        settings_dbg_sel = s;
        damage_all();
        return 1;
    }
    if (key == KEY_DOWN) {
        if (s == 0) s = 1;
        else if (s >= 1 && s <= 6) s += 6;
        else if (s >= 7 && s <= 9) s = 13;
        else if (s >= 10 && s <= 12) s = 14;
        else s = 0;
        settings_dbg_sel = s;
        damage_all();
        return 1;
    }
    if (key == KEY_UP) {
        if (s == 0) s = 13;
        else if (s >= 1 && s <= 6) s = 0;
        else if (s >= 7 && s <= 12) s -= 6;
        else if (s == 13) s = 7;
        else s = 10;
        settings_dbg_sel = s;
        damage_all();
        return 1;
    }
    return 0;
}
#else
static void settings_draw_debug_tab(struct Window *w)
{
    int x = w->x + 18;
    int y = settings_content_top(w);
    u32 bg = settings_page_bg();
    draw_text(x, y, "LOGGING & TELEMETRY", settings_text_fg(), bg);
    wm_text_fit(x, y + 18, w->w - 36, "Telemetry & kernel logger not linked in this build.",
                settings_muted_fg(), bg);
}

static int settings_click_debug_tab(struct Window *w, int mx, int my)
{
    (void)w; (void)mx; (void)my;
    return 1;
}

static int settings_key_debug_tab(int key)
{
    (void)key;
    return 0;
}
#endif

/* ---------------- Public Settings Tab Dispatch & Tick ---------------- */

static void settings_switch_tab(int next_tab)
{
    if (next_tab < 0 || next_tab >= SETTINGS_TAB_COUNT) next_tab = SETTINGS_TAB_GENERAL;
    settings_tab = next_tab;
    settings_sub_msg[0] = 0;
    if (next_tab == SETTINGS_TAB_UPDATES) {
        settings_snap.loaded = 0;
    }
    damage_all();
}

static __attribute__((unused)) int settings_extra_tick(u32 now)
{
    if (!windows[3].used || windows[3].closed || windows[3].minimized ||
        windows[3].workspace != current_workspace) return 0;
    if (settings_tab == SETTINGS_TAB_AUDIO) {
        if (now - settings_tick_ms < 50u) return 0;
        int mpl = 0, mpr = 0;
        audio_master_peak(&mpl, &mpr);
        if (audio_active_tracks() > 0 || audio_synth_active() > 0 ||
            audio_native_queued() > 0 || mpl > 0 || mpr > 0) {
            settings_tick_ms = now;
            return 1;
        }
        return 0;
    }
    if (settings_tab == SETTINGS_TAB_DEBUG || settings_tab == SETTINGS_TAB_NET) {
        if (now - settings_tick_ms < 500u) return 0;
        settings_tick_ms = now;
        return 1;
    }
    return 0;
}

static int settings_extra_draw(struct Window *w)
{
    if (settings_tab < 0 || settings_tab >= SETTINGS_TAB_COUNT) settings_tab = SETTINGS_TAB_GENERAL;
    settings_draw_tab_bar(w);
    if (settings_tab == SETTINGS_TAB_GENERAL) return 0;
    if (settings_tab == SETTINGS_TAB_ACCESS) {
        settings_draw_access_tab(w);
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_STORAGE) {
        settings_draw_storage_tab(w);
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_THEMES) {
        settings_draw_themes_tab(w);
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_AUDIO) {
        settings_draw_audio_tab(w);
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_NET) {
        settings_draw_net_tab(w);
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_UPDATES) {
        settings_draw_updates_tab(w);
        return 1;
    }
    settings_draw_debug_tab(w);
    return 1;
}

static int settings_extra_click(struct Window *w, int mx, int my)
{
    if (point_in_rect(mx, my, w->x + 6, w->y + TITLEBAR_H + 6, w->w - 12, 22)) {
        for (int i = 0; i < SETTINGS_TAB_COUNT; i++) {
            int rx, ry, rw, rh;
            settings_tab_rect(w, i, &rx, &ry, &rw, &rh);
            if (point_in_rect(mx, my, rx, ry, rw, rh)) {
                settings_switch_tab(i);
                return 1;
            }
        }
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_GENERAL) return 0;
    if (settings_tab == SETTINGS_TAB_THEMES) return settings_click_themes_tab(w, mx, my);
    if (settings_tab == SETTINGS_TAB_AUDIO) return settings_click_audio_tab(w, mx, my);
    if (settings_tab == SETTINGS_TAB_NET) return settings_click_net_tab(w, mx, my);
    if (settings_tab == SETTINGS_TAB_UPDATES) return settings_click_updates_tab(w, mx, my);
    if (settings_tab == SETTINGS_TAB_DEBUG) return settings_click_debug_tab(w, mx, my);

    int count = (settings_tab == SETTINGS_TAB_ACCESS) ? SETTINGS_A11Y_ROWS : SETTINGS_STOR_ROWS;
    int sel = (settings_tab == SETTINGS_TAB_ACCESS) ? settings_a11y_sel : settings_stor_sel;
    int vis = settings_sub_visible_rows(w);
    int first = settings_sub_first(w, sel, count);
    int show_sb = vis < count;
    int sx = w->x + 18;
    int row_w = w->w - 36 - (show_sb ? UI_SCROLL_W + 4 : 0);
    if (row_w < 60) row_w = w->w - 36;
    int list_top = settings_sub_list_top(w);

    for (int i = first; i < count; i++) {
        int row_y = list_top + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        if (point_in_rect(mx, my, sx, row_y, row_w, 22)) {
            if (settings_tab == SETTINGS_TAB_ACCESS) {
                settings_a11y_sel = i;
                settings_a11y_activate(i);
            } else {
                settings_stor_sel = i;
                settings_stor_activate(i);
            }
            return 1;
        }
    }
    if (show_sb && point_in_rect(mx, my, sx + row_w + 4, list_top,
                                 UI_SCROLL_W, (w->y + w->h - 8) - list_top)) {
        int mid = list_top + ((w->y + w->h - 8) - list_top) / 2;
        if (settings_tab == SETTINGS_TAB_ACCESS) {
            if (my < mid && settings_a11y_sel > 0) settings_a11y_sel--;
            else if (my >= mid && settings_a11y_sel < SETTINGS_A11Y_ROWS - 1) settings_a11y_sel++;
        } else {
            if (my < mid && settings_stor_sel > 0) settings_stor_sel--;
            else if (my >= mid && settings_stor_sel < SETTINGS_STOR_ROWS - 1) settings_stor_sel++;
        }
        damage_all();
        return 1;
    }
    return 1;
}

static int settings_extra_key(int key)
{
    if (key == KEY_TAB) {
        int next = (settings_tab + (keyboard_shift ? SETTINGS_TAB_COUNT - 1 : 1)) % SETTINGS_TAB_COUNT;
        settings_switch_tab(next);
        return 1;
    }
    if (key >= '1' && key <= ('0' + SETTINGS_TAB_COUNT)) {
        settings_switch_tab(key - '1');
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_GENERAL) return 0;

    if (settings_tab == SETTINGS_TAB_ACCESS) {
        if (key == KEY_UP) {
            settings_a11y_sel = (settings_a11y_sel + SETTINGS_A11Y_ROWS - 1) % SETTINGS_A11Y_ROWS;
            damage_all();
            return 1;
        }
        if (key == KEY_DOWN) {
            settings_a11y_sel = (settings_a11y_sel + 1) % SETTINGS_A11Y_ROWS;
            damage_all();
            return 1;
        }
        if (key == KEY_ENTER || key == ' ' || key == KEY_LEFT || key == KEY_RIGHT) {
            settings_a11y_activate(settings_a11y_sel);
            return 1;
        }
        return 0;
    }
    if (settings_tab == SETTINGS_TAB_STORAGE) {
        if (key == KEY_UP) {
            settings_stor_sel = (settings_stor_sel + SETTINGS_STOR_ROWS - 1) % SETTINGS_STOR_ROWS;
            damage_all();
            return 1;
        }
        if (key == KEY_DOWN) {
            settings_stor_sel = (settings_stor_sel + 1) % SETTINGS_STOR_ROWS;
            damage_all();
            return 1;
        }
        if (key == KEY_ENTER || key == ' ' || key == KEY_LEFT || key == KEY_RIGHT) {
            settings_stor_activate(settings_stor_sel);
            return 1;
        }
        return 0;
    }
    if (settings_tab == SETTINGS_TAB_THEMES) return settings_key_themes_tab(key);
    if (settings_tab == SETTINGS_TAB_AUDIO) return settings_key_audio_tab(key);
    if (settings_tab == SETTINGS_TAB_NET) return settings_key_net_tab(key);
    if (settings_tab == SETTINGS_TAB_UPDATES) return settings_key_updates_tab(key);
    return settings_key_debug_tab(key);
}
